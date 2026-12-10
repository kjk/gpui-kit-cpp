#include "gpui/driver_transport.h"

#include <process.h>

namespace gpui {

enum class DriverTransportIo {
    Read,
    Write,
    Stop
};

struct DriverTransport {
    HANDLE input = nullptr;
    HANDLE output = nullptr;
    HANDLE request = nullptr;
    HANDLE done = nullptr;
    HANDLE thread = nullptr;
    DriverTransportIo op = DriverTransportIo::Read;
    Str payload = {};
    DWORD transferred = 0;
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
        if (transport->op == DriverTransportIo::Read) {
            transport->ok = ReadFile(transport->input, transport->in.bytes,
                                     sizeof(transport->in.bytes),
                                     &transport->transferred, nullptr);
        } else {
            transport->ok = WriteFile(transport->output, transport->payload.s,
                                      (DWORD)len(transport->payload),
                                      &transport->transferred, nullptr);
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

DriverTransport* DriverTransportOpen(Str mode, StrBuilder* error) {
    if (!StrEq(mode, "stdin")) {
        if (error)
            error
                ->Append(StrL("the socket transport needs a Unix platform; use "
                              "GPUI_KIT_DRIVER=stdin"));
        return nullptr;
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

bool DriverTransportReadLine(DriverTransport* transport, StrBuilder* line,
                             DriverTransportStopping stopping, void* data) {
    transport->stop = {stopping, data};
    line->Reset();
    while (!transport->stop.Requested()) {
        auto& input = transport->in;
        if (input.start < input.end) {
            bool complete = false;
            if (!input.Drain(line, &complete)) return false;
            if (complete) return true;
        }
        if (!DriverTransportRequestIo(transport, DriverTransportIo::Read) ||
            transport->transferred == 0) {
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
    return DriverTransportWrite(transport, line) &&
           DriverTransportWrite(transport, StrL("\n"));
}

void DriverTransportClose(DriverTransport* transport) {
    if (!transport) return;
    if (transport->thread) {
        transport->op = DriverTransportIo::Stop;
        SetEvent(transport->request);
        WaitForSingleObject(transport->thread, INFINITE);
        CloseHandle(transport->thread);
    }
    if (transport->request) CloseHandle(transport->request);
    if (transport->done) CloseHandle(transport->done);
    delete transport;
}

} // namespace gpui
