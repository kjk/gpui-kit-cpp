#ifndef GPUI_GPUI_DRIVER_H_
#define GPUI_GPUI_DRIVER_H_

// gpui-kit/src/driver. The session runs on the window thread; transports
// submit one line at a time and write its reply after that line completes.
#include "gpui/platform.h"

namespace gpui {

struct DriverRecording;

struct DriverPacedStep {
    PlatformInput input = {};
    uint32_t character = 0;
    int delayMs = 0;
    bool text = false;
    bool release = false;
};

struct DriverSession {
    App* app = nullptr;
    Window* target = nullptr;
    Window* pointerWindow = nullptr;
    Point lastClick = {};
    double lastClickAt = -1;
    MouseButton lastButton = MouseButton::Left;
    MouseButton pressedButton = MouseButton::Left;
    int clickCount = 0;
    int nextWindowId = 0;
    int waitMs = 0;
    Vec<DriverPacedStep> pacedSteps;
    int pacedAt = 0;
    int pacedWindowId = 0;
    DriverRecording* recording = nullptr;
    bool waitingForRecording = false;
    bool pressed = false;
    bool pace = false;
    bool quit = false;
    bool failed = false;

    // Completes the next frame before writing the JSON reply. Blank lines
    // and comments leave reply empty.
    void Execute(Str command, StrBuilder* reply);
    // -1 when complete, -2 when the target closed, or milliseconds until
    // the next step. The transport worker waits while the UI keeps drawing.
    int RunPacedStep();
    ~DriverSession();
};

#if !defined(NDEBUG) && (GPUI_OS_WINDOWS || GPUI_OS_LINUX || GPUI_OS_MAC)
#define GPUI_DRIVER_RUNTIME 1
#else
#define GPUI_DRIVER_RUNTIME 0
#endif

#if GPUI_DRIVER_RUNTIME
bool DriverBackgroundRequested();
void DriverPrepareWindow(int* w, int* h, WinOpts* options);
void DriverWindowReady(Window* win, Str title, int width, int height);
void DriverStop(App* app);
#else
inline bool DriverBackgroundRequested() {
    return false;
}
inline void DriverPrepareWindow(int*, int*, WinOpts*) {}
inline void DriverWindowReady(Window*, Str, int, int) {}
inline void DriverStop(App*) {}
#endif

#if GPUI_DRIVER_RUNTIME && GPUI_OS_MAC
bool DriverSetBackground(bool background);
#else
inline bool DriverSetBackground(bool) {
    return false;
}
#endif

#if GPUI_DRIVER_RUNTIME && (GPUI_OS_MAC || GPUI_OS_LINUX)
#define GPUI_DRIVER_RECORDING 1
#else
#define GPUI_DRIVER_RECORDING 0
#endif

#if GPUI_DRIVER_RECORDING
bool DriverCaptureFrame(Window* win, int pxW, int pxH, uint8_t* bgra);
#endif

} // namespace gpui

#endif // GPUI_GPUI_DRIVER_H_
