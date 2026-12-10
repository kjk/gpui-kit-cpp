#include "gpui/driver_transport.h"

#if !GPUI_DRIVER_TRANSPORT_SUPPORTED
namespace gpui {

DriverTransport* DriverTransportOpen(Str, StrBuilder* error) {
    if (error)
        error->Append(StrL("the driver transport needs a desktop platform"));
    return nullptr;
}

bool DriverTransportReadLine(DriverTransport*, StrBuilder*,
                             DriverTransportStopping, void*) {
    return false;
}

bool DriverTransportWriteLine(DriverTransport*, Str) {
    return false;
}

void DriverTransportClose(DriverTransport*) {}

} // namespace gpui
#endif
