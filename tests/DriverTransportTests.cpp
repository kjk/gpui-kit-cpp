// crates/kit/src/driver/runtime.rs: replaces_only_a_stale_socket.

#include "Test.h"

#if GPUI_DRIVER_UNIX_TRANSPORT

#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

static void ReplacesOnlyAStaleSocket() {
    char directory[] = "/tmp/gpui-driver-test-XXXXXX";
    if (!mkdtemp(directory)) {
        utassert(false);
        return;
    }
    sockaddr_un address = {};
    address.sun_family = AF_UNIX;
    int pathLength = snprintf(address.sun_path, sizeof(address.sun_path),
                              "%s/app.sock", directory);
    auto addressBytes =
        (socklen_t)(offsetof(sockaddr_un, sun_path) + pathLength + 1);
    Str path(address.sun_path);
    StrBuilder mode;
    mode.Append(StrL("socket:"));
    mode.Append(path);
    Str transportMode(mode.els, len(mode));
    StrBuilder error;

    DriverTransport* live = DriverTransportOpen(transportMode, &error);
    utassert(live);
    if (live) {
        DriverTransport* competing = DriverTransportOpen(transportMode, &error);
        utassert(!competing);
        utassert(StrContains(Str(error.els, len(error)), StrL("in use")));
        int client = socket(AF_UNIX, SOCK_STREAM, 0);
        utassert(client >= 0);
        if (client >= 0) {
            utassert(connect(client, (sockaddr*)&address, addressBytes) == 0);
            close(client);
        }
        DriverTransportClose(competing);
        DriverTransportClose(live);
    }

    int stale = socket(AF_UNIX, SOCK_STREAM, 0);
    utassert(stale >= 0);
    if (stale >= 0) {
        utassert(bind(stale, (sockaddr*)&address, addressBytes) == 0);
        close(stale);
        error.Reset();
        DriverTransport* replaced = DriverTransportOpen(transportMode, &error);
        utassert(replaced);
        if (replaced) {
            struct stat info;
            utassert(lstat(path.s, &info) == 0 && S_ISSOCK(info.st_mode) &&
                     (info.st_mode & 0777) == 0600);
        }
        DriverTransportClose(replaced);
    }

    FILE* file = PlatFileOpen(path, "wb");
    utassert(file);
    if (file) {
        fputs("keep", file);
        fclose(file);
        error.Reset();
        DriverTransport* rejected = DriverTransportOpen(transportMode, &error);
        utassert(!rejected);
        utassert(StrContains(Str(error.els, len(error)), StrL("not a socket")));
        file = PlatFileOpen(path, "rb");
        utassert(file);
        if (file) {
            char contents[5] = {};
            utassert(fread(contents, 1, 4, file) == 4 &&
                     StrEq(Str(contents), "keep"));
            fclose(file);
        }
        DriverTransportClose(rejected);
    }
    PlatFileRemove(path);
    rmdir(directory);
    VecReset(mode);
    VecReset(error);
}

#endif

#if GPUI_OS_WINDOWS

static void NamesThePipeAfterThePath() {
    wchar_t name[256];
    utassert(DriverPipeName(StrL("C:\\tmp\\app.sock"), name, 256) > 0);
    utassert(wcscmp(name, L"\\\\.\\pipe\\C:/tmp/app.sock") == 0);
    utassert(DriverPipeName(StrL("/tmp/app.sock"), name, 256) > 0);
    utassert(wcscmp(name, L"\\\\.\\pipe\\/tmp/app.sock") == 0);
    utassert(DriverPipeName(StrL("app.sock"), name, 256) > 0);
    utassert(wcscmp(name, L"\\\\.\\pipe\\app.sock") == 0);
}

static void RefusesANameInUseAndServesAFreeOne() {
    char path[96];
    snprintf(path, sizeof(path), "C:\\gpui-kit-driver-test-%lu.sock",
             (unsigned long)GetCurrentProcessId());
    StrBuilder mode;
    mode.Append(StrL("socket:"));
    mode.Append(Str(path));
    Str transportMode(mode.els, len(mode));
    StrBuilder error;
    DriverTransport* first = DriverTransportOpen(transportMode, &error);
    utassert(first);
    if (!first) {
        VecReset(mode);
        VecReset(error);
        return;
    }
    error.Reset();
    DriverTransport* competing = DriverTransportOpen(transportMode, &error);
    utassert(!competing);
    utassert(StrContains(Str(error.els, len(error)), StrL("in use")));
    DriverTransportClose(competing);
    DriverTransportClose(first);

    error.Reset();
    DriverTransport* second = DriverTransportOpen(transportMode, &error);
    utassert(second);
    if (second) {
        wchar_t name[256];
        utassert(DriverPipeName(Str(path), name, 256) > 0);
        HANDLE client = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0,
                                    nullptr, OPEN_EXISTING, 0, nullptr);
        utassert(client != INVALID_HANDLE_VALUE);
        if (client != INVALID_HANDLE_VALUE) {
            CloseHandle(client);
        }
        DriverTransportClose(second);
    }
    VecReset(mode);
    VecReset(error);
}

#endif

void TestDriverTransport() {
    TestSuite("driver transport");
#if GPUI_DRIVER_UNIX_TRANSPORT
    ReplacesOnlyAStaleSocket();
#endif
#if GPUI_OS_WINDOWS
    NamesThePipeAfterThePath();
    RefusesANameInUseAndServesAFreeOne();
#endif
}
