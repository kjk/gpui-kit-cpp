#include "gpui/driver_encoder.h"

#if !GPUI_DRIVER_ENCODER_SUPPORTED

namespace gpui {

DriverEncoder* DriverEncoderOpen(Str, int, int, int, StrBuilder* error) {
    if (error)
        error
            ->Append(StrL("recording encoder is unavailable on this platform"));
    return nullptr;
}

bool DriverEncoderWrite(DriverEncoder*, const uint8_t*, int) {
    return false;
}

bool DriverEncoderFinish(DriverEncoder*, StrBuilder*) {
    return false;
}

void DriverEncoderCancel(DriverEncoder*) {}

} // namespace gpui

#endif // !GPUI_DRIVER_ENCODER_SUPPORTED
