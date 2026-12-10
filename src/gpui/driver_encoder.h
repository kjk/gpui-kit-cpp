#ifndef GPUI_DRIVER_ENCODER_H_
#define GPUI_DRIVER_ENCODER_H_

#include "base.h"

#define GPUI_DRIVER_ENCODER_SUPPORTED (GPUI_OS_MAC || GPUI_OS_LINUX)

namespace gpui {

using namespace base;

struct DriverEncoder;

// Runs ffmpeg against a file path and consumes fixed-size BGRA frames.
// A single worker owns an encoder. Finish and Cancel reap it and consume it.
DriverEncoder* DriverEncoderOpen(Str path, int width, int height, int fps,
                                 StrBuilder* error);
bool DriverEncoderWrite(DriverEncoder* encoder, const uint8_t* bgra,
                        int byteCount);
bool DriverEncoderFinish(DriverEncoder* encoder, StrBuilder* error);
void DriverEncoderCancel(DriverEncoder* encoder);

} // namespace gpui
#endif // GPUI_DRIVER_ENCODER_H_
