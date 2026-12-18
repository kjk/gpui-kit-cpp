#ifndef GPUI_DRIVER_TRANSPORT_H_
#define GPUI_DRIVER_TRANSPORT_H_

#include "base.h"

#define GPUI_DRIVER_UNIX_TRANSPORT (GPUI_OS_LINUX || GPUI_OS_MAC)
#define GPUI_DRIVER_TRANSPORT_SUPPORTED \
    (GPUI_OS_WINDOWS || GPUI_DRIVER_UNIX_TRANSPORT)

namespace gpui {

using namespace base;

struct DriverTransport;
using DriverTransportStopping = bool (*)(void*);

// Open, read, write and close on the driver worker. A read returns false on
// shutdown, fatal I/O or stdin EOF. Socket client EOF accepts the next client.
DriverTransport* DriverTransportOpen(Str mode, StrBuilder* error);
bool DriverTransportReadLine(DriverTransport* transport, StrBuilder* line,
                             DriverTransportStopping stopping, void* data);
// Append LF. A socket write failure drops that client; the listener stays up.
bool DriverTransportWriteLine(DriverTransport* transport, Str line);
void DriverTransportClose(DriverTransport* transport);

#if GPUI_DRIVER_UNIX_TRANSPORT
bool DriverTransportPublishSocket(Str staged, Str path);
bool DriverTransportPeerIsOwner(int peer);
#endif

#if GPUI_OS_WINDOWS
// `\\.\pipe\` plus `path`, with every backslash turned into a slash.
// Returns the character count, excluding the NUL. 0 when it does not fit.
int DriverPipeName(Str path, wchar_t* out, int cap);
#endif

struct DriverTransportInput {
    char bytes[4096];
    int start = 0;
    int end = 0;

    bool Drain(StrBuilder* line, bool* complete) {
        int first = start;
        while (start < end && bytes[start] != '\n') {
            start++;
        }
        if (!line->Append(Str(bytes + first, start - first))) {
            return false;
        }
        *complete = start < end;
        if (*complete) {
            start++;
            if (line->LastChar() == '\r') line->RemoveLast();
        }
        return true;
    }
};

struct DriverTransportStop {
    DriverTransportStopping fn = nullptr;
    void* data = nullptr;

    bool Requested() const { return fn && fn(data); }
};

} // namespace gpui
#endif // GPUI_DRIVER_TRANSPORT_H_
