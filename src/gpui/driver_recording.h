#ifndef GPUI_GPUI_DRIVER_RECORDING_H_
#define GPUI_GPUI_DRIVER_RECORDING_H_

#include "gpui/driver.h"

namespace gpui {

struct DriverRecording;
struct JsonWriter;

#if GPUI_DRIVER_RECORDING
const char* DriverRecordingStart(DriverSession* session, Window* win, Str path,
                                 int fps, JsonWriter* reply);
const char* DriverRecordingStop(DriverSession* session, JsonWriter* reply);
void DriverRecordingCancel(DriverSession* session);
#else
inline const char* DriverRecordingStart(DriverSession*, Window*, Str, int,
                                        JsonWriter*) {
    return "window recording is available on Linux and macOS";
}
inline const char* DriverRecordingStop(DriverSession*, JsonWriter*) {
    return "no recording is active";
}
inline void DriverRecordingCancel(DriverSession*) {}
#endif

} // namespace gpui

#endif // GPUI_GPUI_DRIVER_RECORDING_H_
