#include "gpui/driver_transport.h"

#include <process.h>
#include <sddl.h>

namespace gpui {

enum class DriverTransportIo {
    Read,
    Write,
    Connect,
    Disconnect,
    Stop
};

struct DriverTransport {
    bool pipe = false;
    bool connected = false;
    HANDLE input = nullptr;
    HANDLE output = nullptr;
    HANDLE request = nullptr;
    HANDLE done = nullptr;
    HANDLE thread = nullptr;
    DriverTransportIo op = DriverTransportIo::Read;
    Str payload = {};
    Str path = {};
    wchar_t* pipeName = nullptr;
    DWORD transferred = 0;
    DWORD lastError = 0;
    BOOL ok = FALSE;
    DriverTransportInput in = {};
    DriverTransportStop stop = {};
};

// Inherited handles can use synchronous I/O, including anonymous pipes and
// console input. Keep blocking calls on a thread the driver worker can cancel.
static unsigned __stdcall DriverTransportIoLoop(void* data) {
    auto* transport = (DriverTransport*)data;
    while (WaitForSingleObject(transport->request, INFINITE) == WAIT_OBJECT_0) {
        if (transport->op == DriverTransportIo::Stop) break;
        transport->transferred = 0;
        transport->lastError = 0;
        if (transport->op == DriverTransportIo::Read) {
            transport->ok = ReadFile(transport->input, transport->in.bytes,
                                     sizeof(transport->in.bytes),
                                     &transport->transferred, nullptr);
        } else if (transport->op == DriverTransportIo::Write) {
            transport->ok = WriteFile(transport->output, transport->payload.s,
                                      (DWORD)len(transport->payload),
                                      &transport->transferred, nullptr);
        } else if (transport->op == DriverTransportIo::Connect) {
            BOOL called = ConnectNamedPipe(transport->input, nullptr);
            transport->lastError = GetLastError();
            transport
                ->ok = called || transport->lastError == ERROR_PIPE_CONNECTED;
        } else if (transport->op == DriverTransportIo::Disconnect) {
            transport->ok = DisconnectNamedPipe(transport->input);
            transport->lastError = GetLastError();
        }
        if (!transport->ok && transport->lastError == 0) {
            transport->lastError = GetLastError();
        }
        SetEvent(transport->done);
    }
    return 0;
}

static bool DriverTransportRequestIo(DriverTransport* transport,
                                     DriverTransportIo op, Str payload = {}) {
    transport->op = op;
    transport->payload = payload;
    SetEvent(transport->request);
    DWORD wait;
    while ((wait = WaitForSingleObject(transport->done, 40)) == WAIT_TIMEOUT) {
        if (transport->stop.Requested()) {
            // Retry while waiting for completion in case the I/O thread had
            // not entered its system call when cancellation was requested.
            CancelSynchronousIo(transport->thread);
        }
    }
    return wait == WAIT_OBJECT_0 && transport->ok &&
           !transport->stop.Requested();
}

int DriverPipeName(Str path, wchar_t* out, int cap) {
    const wchar_t prefix[] = L"\\\\.\\pipe\\";
    const int prefixLen = (int)(sizeof(prefix) / sizeof(wchar_t) - 1);
    if (!out || cap < prefixLen + 2 || len(path) <= 0) {
        return 0;
    }
    int chars = MultiByteToWideChar(CP_UTF8, 0, path.s, len(path), nullptr, 0);
    if (chars <= 0 || prefixLen + chars >= cap) {
        return 0;
    }
    memcpy(out, prefix, prefixLen * sizeof(wchar_t));
    MultiByteToWideChar(CP_UTF8, 0, path.s, len(path), out + prefixLen, chars);
    for (int i = 0; i < chars; i++) {
        if (out[prefixLen + i] == L'\\') {
            out[prefixLen + i] = L'/';
        }
    }
    out[prefixLen + chars] = 0;
    return prefixLen + chars;
}

static bool DriverPipeServed(const wchar_t* name) {
    if (WaitNamedPipeW(name, 0)) {
        return true;
    }
    return GetLastError() != ERROR_FILE_NOT_FOUND;
}

static bool DriverPipeSecurity(SECURITY_ATTRIBUTES* attributes,
                               PSECURITY_DESCRIPTOR* descriptor,
                               StrBuilder* error) {
    *descriptor = nullptr;
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        if (error) {
            error->Append(StrL("cannot read the current user"));
        }
        return false;
    }
    DWORD length = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &length);
    int words = (int)((length + sizeof(uint64_t) - 1) / sizeof(uint64_t));
    uint64_t* buffer = words > 0 ? new uint64_t[words] : nullptr;
    bool read = buffer &&
                GetTokenInformation(token, TokenUser, buffer, length, &length);
    CloseHandle(token);
    if (!read) {
        delete[] buffer;
        if (error) {
            error->Append(StrL("cannot read the current user"));
        }
        return false;
    }
    LPWSTR sid = nullptr;
    auto* user = (TOKEN_USER*)buffer;
    BOOL converted = ConvertSidToStringSidW(user->User.Sid, &sid);
    delete[] buffer;
    if (!converted || !sid) {
        if (error) {
            error->Append(StrL("cannot read the current user"));
        }
        return false;
    }
    wchar_t sddl[256];
    int wrote = swprintf(sddl, 256, L"D:P(A;;GA;;;%s)", sid);
    LocalFree(sid);
    if (wrote <= 0 || wrote >= 256) {
        if (error) {
            error->Append(StrL("cannot restrict the pipe to the current user"));
        }
        return false;
    }
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            sddl, SDDL_REVISION_1, descriptor, nullptr)) {
        if (error) {
            error->Append(StrL("cannot restrict the pipe to the current user"));
        }
        return false;
    }
    *attributes = {};
    attributes->nLength = sizeof(*attributes);
    attributes->lpSecurityDescriptor = *descriptor;
    attributes->bInheritHandle = FALSE;
    return true;
}

static bool DriverTransportStartThread(DriverTransport* transport,
                                       StrBuilder* error) {
    transport->request = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    transport->done = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (transport->request && transport->done) {
        transport->thread = (HANDLE)_beginthreadex(
            nullptr, 0, DriverTransportIoLoop, transport, 0, nullptr);
    }
    if (!transport->thread) {
        if (error) {
            error->Append(StrL("cannot start the driver I/O thread"));
        }
        return false;
    }
    return true;
}

static void DriverPipeFail(StrBuilder* error, Str path, const wchar_t* name,
                           DWORD code) {
    if (!error) {
        return;
    }
    if (name && DriverPipeServed(name)) {
        error->Append(path);
        error->Append(StrL(" is in use by another process"));
        return;
    }
    error->Append(StrL("cannot listen on "));
    error->Append(path);
    error->Append(StrL(": Windows error "));
    char number[16];
    snprintf(number, sizeof(number), "%lu", (unsigned long)code);
    error->Append(Str(number));
}

DriverTransport* DriverTransportOpen(Str mode, StrBuilder* error) {
    if (!StrEq(mode, "stdin")) {
        const Str prefix = StrL("socket:");
        if (!StrStartsWith(mode, prefix) || len(mode) == len(prefix)) {
            if (error) {
                error->Append(StrL("the driver needs stdin or socket:<path>"));
            }
            return nullptr;
        }
        Str path(mode.s + len(prefix), len(mode) - len(prefix));
        wchar_t* name = new wchar_t[256];
        if (!DriverPipeName(path, name, 256)) {
            delete[] name;
            if (error) {
                error->Append(StrL("invalid socket path "));
                error->Append(path);
            }
            return nullptr;
        }
        SECURITY_ATTRIBUTES security;
        PSECURITY_DESCRIPTOR descriptor = nullptr;
        if (!DriverPipeSecurity(&security, &descriptor, error)) {
            delete[] name;
            return nullptr;
        }
        HANDLE pipe = CreateNamedPipeW(
            name, PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT |
                PIPE_REJECT_REMOTE_CLIENTS,
            1, 64 * 1024, 64 * 1024, 0, &security);
        DWORD code = GetLastError();
        if (descriptor) {
            LocalFree(descriptor);
        }
        if (pipe == INVALID_HANDLE_VALUE) {
            DriverPipeFail(error, path, name, code);
            delete[] name;
            return nullptr;
        }
        auto* transport = new DriverTransport();
        transport->pipe = true;
        transport->input = pipe;
        transport->output = pipe;
        transport->pipeName = name;
        transport->path = StrDup(path);
        if (!DriverTransportStartThread(transport, error)) {
            DriverTransportClose(transport);
            return nullptr;
        }
        return transport;
    }
    auto* transport = new DriverTransport();
    transport->input = GetStdHandle(STD_INPUT_HANDLE);
    transport->output = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!transport->input || transport->input == INVALID_HANDLE_VALUE ||
        !transport->output || transport->output == INVALID_HANDLE_VALUE) {
        if (error)
            error->Append(StrL("the driver needs stdin and stdout handles"));
        DriverTransportClose(transport);
        return nullptr;
    }
    transport->request = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    transport->done = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (transport->request && transport->done) {
        transport->thread = (HANDLE)_beginthreadex(
            nullptr, 0, DriverTransportIoLoop, transport, 0, nullptr);
    }
    if (!transport->thread) {
        if (error) error->Append(StrL("cannot start the driver I/O thread"));
        DriverTransportClose(transport);
        return nullptr;
    }
    return transport;
}

static void DriverPipeDropClient(DriverTransport* transport) {
    if (!transport->connected) {
        return;
    }
    DriverTransportRequestIo(transport, DriverTransportIo::Disconnect);
    transport->connected = false;
    transport->in.start = transport->in.end = 0;
}

static bool DriverPipeAccept(DriverTransport* transport) {
    while (!transport->stop.Requested()) {
        if (DriverTransportRequestIo(transport, DriverTransportIo::Connect)) {
            transport->connected = true;
            transport->in.start = transport->in.end = 0;
            return true;
        }
        if (transport->stop.Requested()) {
            return false;
        }
        DWORD reason = transport->lastError;
        DriverTransportRequestIo(transport, DriverTransportIo::Disconnect);
        if (reason != ERROR_NO_DATA) {
            for (int i = 0; i < 3 && !transport->stop.Requested(); i++) {
                Sleep(40);
            }
        }
    }
    return false;
}

bool DriverTransportReadLine(DriverTransport* transport, StrBuilder* line,
                             DriverTransportStopping stopping, void* data) {
    transport->stop = {stopping, data};
    line->Reset();
    while (!transport->stop.Requested()) {
        if (transport->pipe && !transport->connected &&
            !DriverPipeAccept(transport)) {
            return false;
        }
        auto& input = transport->in;
        if (input.start < input.end) {
            bool complete = false;
            if (!input.Drain(line, &complete)) return false;
            if (complete) return true;
        }
        if (!DriverTransportRequestIo(transport, DriverTransportIo::Read) ||
            transport->transferred == 0) {
            if (transport->pipe) {
                DriverPipeDropClient(transport);
                if (len(*line) > 0) {
                    return true;
                }
                continue;
            }
            return !transport->stop.Requested() && len(*line) > 0;
        }
        input.start = 0;
        input.end = (int)transport->transferred;
    }
    return false;
}

static bool DriverTransportWrite(DriverTransport* transport, Str data) {
    for (int written = 0; written < len(data);) {
        Str rest(data.s + written, len(data) - written);
        if (!DriverTransportRequestIo(transport, DriverTransportIo::Write,
                                      rest) ||
            transport->transferred == 0) {
            return false;
        }
        written += (int)transport->transferred;
    }
    return true;
}

bool DriverTransportWriteLine(DriverTransport* transport, Str line) {
    if (transport->pipe && !transport->connected) {
        return false;
    }
    bool ok = DriverTransportWrite(transport, line) &&
              DriverTransportWrite(transport, StrL("\n"));
    if (!ok && transport->pipe) {
        DriverPipeDropClient(transport);
    }
    return ok;
}

void DriverTransportClose(DriverTransport* transport) {
    if (!transport) return;
    if (transport->thread) {
        transport->op = DriverTransportIo::Stop;
        SetEvent(transport->request);
        CancelSynchronousIo(transport->thread);
        WaitForSingleObject(transport->thread, INFINITE);
        CloseHandle(transport->thread);
    }
    if (transport->pipe && transport->input) {
        CloseHandle(transport->input);
    }
    if (transport->request) CloseHandle(transport->request);
    if (transport->done) CloseHandle(transport->done);
    StrFree(transport->path);
    delete[] transport->pipeName;
    delete transport;
}

} // namespace gpui
