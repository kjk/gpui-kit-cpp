#ifndef GPUI_GPUI_PLATFORM_H_
#define GPUI_GPUI_PLATFORM_H_
/* The seam between the portable window logic (WindowCommon.cpp) and the OS
   window (Window_win.cpp / Window_linux.cpp).

   The platform file owns the message loop and translates native events into
   the Window* calls below; everything those calls do — hit-testing, focus,
   listener dispatch, drawing — is shared. */

#include "gpui/gpui.h"

#if GPUI_OS_WINDOWS
struct IDataObject;
#endif

namespace gpui {

// ─── called by the platform window ───────────────────────────────────────

// Build, lay out and paint one frame onto `native` — the HDC on Windows, the
// cairo surface on Linux.
void WindowDrawFrame(Window* win, void* native, int pxW, int pxH, float dipW,
                     float dipH);
// The same frame with no target: the test platform's (gpui/test_app.h).
// Everything but the drawing happens — the tree is built, laid out and
// painted, hit rects, focus and every state an element writes back are
// filled — and each backend call finds no surface bound and draws nothing.
void WindowDrawFrameHeadless(Window* win, float dipW, float dipH);

// WindowCapturePngTemp's success answer; `scale` is device pixels per DIP.
TempStr WindowCaptureOkTemp(int pxW, int pxH, float scale, int windows,
                            int webviews);

// One WindowPrompt, with its strings on the heap. A platform that takes it
// calls PromptFinish exactly once, which answers (unless the window's close
// already answered -1) and frees it.
struct PromptRequest {
    App* app = nullptr;
    // Null once the window has closed.
    Window* win = nullptr;
    Listener onAnswer = {};
    PromptLevel level = PromptLevel::Info;
    Str message = {};
    Str detail = {};
    PromptButton* answers = nullptr;
    int n = 0;
    PromptOptions opts = {};
    bool answered = false;
    // The platform's dialog (macOS: the retained NSAlert).
    void* plat = nullptr;
};
void PromptFinish(PromptRequest* req, int ix);
// The window is closing: every prompt still pending answers -1, as Rust's
// receivers are canceled when the window drops them.
void PromptsWindowClosed(Window* win);

// PlatformWindow::prompt: false when the platform has no dialog of its own,
// and the fallback renderer draws it instead. PlatPromptAbort takes down a
// dialog whose window is closing; it then reaches PromptFinish as usual.
#if GPUI_OS_WINDOWS || GPUI_OS_MAC
bool PlatWindowPrompt(Window* win, PromptRequest* req);
#else
inline bool PlatWindowPrompt(Window* win, PromptRequest* req) {
    (void)win, (void)req;
    return false;
}
#endif
#if GPUI_OS_MAC
void PlatPromptAbort(Window* win, PromptRequest* req);
#else
// Windows destroys a task dialog with its owner, which ends its loop.
inline void PlatPromptAbort(Window* win, PromptRequest* req) {
    (void)win, (void)req;
}
#endif

// The test platform's prompt queue (gpui/test_app.h): true when a test app
// is installed and has taken `req`.
bool TestPlatformPrompt(PromptRequest* req);

// One WindowStartDragOut, its payload copied to the heap (`data` points into
// the copies). A platform that takes it calls DragOutFinish exactly once.
struct DragOutRequest {
    App* app = nullptr;
    // Null once the window has closed.
    Window* win = nullptr;
    Listener onEnd = {};
    DragOutData data = {};
    // The platform's drag (macOS: the retained source object).
    void* plat = nullptr;
};
// Runs `onEnd`, sends the window the mouse up the drag ate, and frees `req`.
void DragOutFinish(DragOutRequest* req, DragOutResult result);

// What a drag out offers, in the order a platform lists it.
enum class DragOutFormat : uint8_t {
    Text,
    Paths,
    ImageFile
};
// Fills `out` (room for 3) with the formats `data` has; returns how many.
int DragOutFormats(const DragOutData& data, DragOutFormat* out);
// The image's virtual file name: imageName, or "image.png".
Str DragOutImageName(const DragOutData& data);

// The drag preview of an image of imgW x imgH pixels, `scale` pixels per
// dip: its size and the pointer's place on it, in pixels. Zero size: none.
struct DragOutPreview {
    int w = 0;
    int h = 0;
    int hotX = 0;
    int hotY = 0;
};
DragOutPreview DragOutPreviewSize(const DragOutData& data, int imgW, int imgH,
                                  float scale);
// Composites premultiplied BGRA (or RGBA) pixels over white and draws the
// preview's 1px border, in place; `stride` is in bytes.
void DragOutPreviewFrame(uint8_t* px, int w, int h, int stride);

#if GPUI_OS_WINDOWS || GPUI_OS_MAC
// False when the platform cannot start it; the caller then finishes it.
bool PlatStartDragOut(Window* win, DragOutRequest* req);
inline bool PlatCanDragOut() {
    return true;
}
#else
inline bool PlatStartDragOut(Window* win, DragOutRequest* req) {
    (void)win, (void)req;
    return false;
}
inline bool PlatCanDragOut() {
    return false;
}
#endif
// The test platform is installed (gpui/test_app.h).
bool TestPlatformOn();
// The test platform's drag out (gpui/test_app.h): true when a test app is
// installed and has taken `req`.
bool TestPlatformDragOut(DragOutRequest* req);

#if GPUI_OS_WINDOWS
// The IDataObject a Windows drag out hands DoDragDrop, with one reference;
// exposed for tests. Null for an empty payload.
::IDataObject* DragOutDataObjectNew(const DragOutData& data);
// Drop targets in other processes may read the last drag's data after
// DoDragDrop returns, so it stays connected until the next drag or exit.
void DragOutDisconnectLast();
#endif

// Primary locale preferred by the platform or browser.
TempStr PlatPreferredLocaleTemp();
// sys_locale::get_locales: every locale the user prefers, most preferred
// first, one a line, in the platform's spelling ("de_DE.UTF-8" from $LANG).
TempStr PlatPreferredLocalesTemp();
// One more line of that list, unless it is empty or already there.
void PlatLocaleListAdd(StrBuilder* out, Str locale);

#if GPUI_OS_WINDOWS || GPUI_OS_MAC
bool PlatAutoHideScrollbars();
#else
inline bool PlatAutoHideScrollbars() {
    return base::kPlatFacts.autoHideScrollbars;
}
#endif

// cx.reduce_motion(): whether the desktop has asked for less animation.
// Windows and macOS each have a switch to read; Linux answers through the
// XDG desktop portal asynchronously (PlatReduceMotionKnown is then false).
bool PlatReduceMotion();
// True when the platform has a synchronous reading, written into `out`.
// Subscribe to live changes. `onChange` is posted to the main thread.
// Safe to call more than once; only the first starts the listener.
// Linux is the one platform with an asynchronous answer to follow; every
// other one reads its switch synchronously and follows nothing.
#if GPUI_OS_LINUX
bool PlatReduceMotionKnown(bool* out);
void PlatReduceMotionFollow(void (*onChange)(bool reduce));
#else
inline bool PlatReduceMotionKnown(bool* out) {
    if (out) {
        *out = PlatReduceMotion();
    }
    return true;
}
inline void PlatReduceMotionFollow(void (*onChange)(bool reduce)) {
    (void)onChange;
}
#endif

// `key` is one of the Key* codes in Gpui.h.
// `platform` is Command on macOS and the Windows/Super key elsewhere. It
// is a modifier of its own: macOS binds ctrl- and cmd- chords to
// different actions in the same context, so folding them would lose one.
// Answers whether GPUI kept the keystroke. Windows needs the answer for
// WM_SYSKEYDOWN: an unhandled Alt chord must still reach DefWindowProc for
// system behavior such as Alt+F4 and menu activation.
// `flags` is the rest of GPUI's KeyDownEvent, as much as the platform knows:
// Win32 reads the repeat from lParam and the character from ToUnicode, X11
// pairs the release and press auto-repeat sends, macOS asks the NSEvent and
// the input context, the browser the KeyboardEvent; a mobile host that
// passes none sends fresh presses.
struct KeyDownFlags {
    bool held = false;
    bool preferCharacterInput = false;
    bool imeInProgress = false;
};
// Continue key dispatch once the focused input has seen the action.
bool WindowDispatchActionAfterInput(Window* win, uint32_t action, int64_t arg);
bool WindowKeyDown(Window* win, int key, bool shift, bool ctrl, bool alt,
                   bool platform = false, bool function = false,
                   KeyDownFlags flags = {});
// The release of one. Only Enter and Space do anything with it — they make
// the click on a focused element from the release, the way a mouse click is
// made from the button coming back up — so a platform that has no key-up to
// give loses nothing else.
void WindowKeyUp(Window* win, int key, bool shift, bool ctrl, bool alt,
                 bool platform = false, bool function = false);
// The modifiers now held, after a key went down or up: window.modifiers()
// takes them, and a change is dispatched as ModifiersChanged to the
// El::OnModifiersChanged listeners on the focus path.
void WindowModifiersChanged(Window* win, Modifiers modifiers);
// Editor pointer shortcuts may need the keyboard state of an inactive window.
Modifiers WindowPointerModifiers(const Window* win, Modifiers event);
// A typed character, already decoded to a codepoint.
void WindowChar(Window* win, uint32_t ch, bool ctrl, bool alt);
// GPUI's Window::dispatch_event: every mouse event the platform produces
// arrives here, and everything it then does — hit-testing, focus, listener
// dispatch — is shared. Each press comes through whatever its click count: a
// double click is two presses, the way GPUI delivers two MouseDownEvents with
// click_count 1 then 2.
void WindowDispatchInput(Window* win, const PlatformInput* input);

// The tuple-variant constructors, which Rust writes as
// PlatformInput::MouseDown(MouseDownEvent { .. }). A platform builds one and
// hands it straight to WindowDispatchInput.
PlatformInput InputMouseDown(MouseButton button, float x, float y,
                             Modifiers modifiers, int clickCount,
                             bool firstMouse);
PlatformInput InputMouseUp(MouseButton button, float x, float y,
                           Modifiers modifiers, int clickCount);
PlatformInput InputMouseMove(float x, float y, bool pressed,
                             MouseButton pressedButton, Modifiers modifiers);
PlatformInput InputMouseExited(float x, float y, bool pressed,
                               MouseButton pressedButton, Modifiers modifiers);
// The wheel set to one screen a notch: `pagesX` / `pagesY` count the steps,
// with InputScrollWheel's signs.
PlatformInput InputScrollWheelPages(App* app, float x, float y, float pagesX,
                                    float pagesY, Modifiers modifiers);
PlatformInput InputScrollWheel(float x, float y, float deltaX, float deltaY,
                               bool precise, Modifiers modifiers,
                               TouchPhase phase);
PlatformInput InputTouchDrag(TouchPhase phase, Point start, Point position);
PlatformInput InputLongPress(TouchPhase phase, Point start, Point position);
// PlatformInput::FileDrop. `paths` is read only for Entered.
PlatformInput InputFileDrop(FileDropPhase phase, float x, float y, Str paths);
// The same for an ExternalText drag: `text` and `url` are read for Entered.
PlatformInput InputTextDrop(FileDropPhase phase, float x, float y, Str text,
                            Str url);
PlatformInput InputPinch(float x, float y, float delta, Modifiers modifiers,
                         TouchPhase phase);
#if GPUI_OS_WINDOWS
// Transform updates from the Windows precision-touchpad viewport, in DIPs.
struct WinTouchpadTransform {
    enum class Kind {
        None,
        Scroll,
        Pinch
    };

    Kind kind = Kind::None;
    float scale = 1.f;
    Point offset = {};

    void End(Point at, Modifiers mods, Vec<PlatformInput>* events);
    void Apply(float nextScale, Point nextOffset, Point at, Modifiers mods,
               Vec<PlatformInput>* events);
};
#endif
PlatformInput InputGesture(const GestureEvent& ev);
PlatformInput InputTouch(const TouchEvent& ev);
// Whether a handler kept the live contact `pointerId` (TouchEvent).
bool WindowTouchKept(Window* win, uint32_t pointerId);

// The touch a platform's gestures belong to began at (x, y) or ended. While
// it lasts, its pinches and gestures go to the elements where it began.
void WindowGestureBegin(Window* win, float x, float y);
void WindowGestureEnd(Window* win);
// True when an element under (x, y) takes GestureEvent (El::OnGesture).
bool WindowWantsGestures(Window* win, float x, float y);

// A touch zoom reports the distance between the fingers; PinchEvent wants
// deltas that add up to the scale since it began: (distance - last) / first.
struct TouchZoom {
    float first = 0;
    float last = 0;
};
// A change without a Started starts one and answers 0.
float TouchZoomDelta(TouchZoom* z, float distance, TouchPhase phase);

// XInput2 lists a tablet's pen and eraser as slave pointers of their own:
// xf86-input-libinput's "<tablet> Pen (0x..)" / "<tablet> Eraser (0x..)",
// wacom's "<tablet> stylus" / "<tablet> eraser", Xwayland's
// "xwayland-tablet stylus" / "xwayland-tablet eraser". A pen axis means a
// pressure valuator ("Abs Pressure"); a touch screen, which may have one
// too, is not a pen.
enum class PenTool : uint8_t {
    NotPen,
    Pen,
    Eraser
};
PenTool PenToolOf(Str deviceName, bool hasTouch, bool hasPressure);

// gpui_linux's ScrollAxisState. An XInput2 scroll valuator reports a running
// position, and `increment` of it is a wheel notch, negative on an axis that
// runs the other way. `last` holds only while `known`.
struct ScrollAxisState {
    double increment = 0;
    double last = 0;
    bool known = false;
};
// The notches from the last position to `value`, positive up and left. Zero
// when the last position is not known: missing one step is better than a jump
// over everything scrolled elsewhere.
float ScrollAxisNotches(ScrollAxisState* axis, double value);

// The X11 pen contact. XInput2 reports the tip press on the pen's slave
// device just before the core press made of it, with the same time; the
// core events that follow, which an implicit grab keeps on the window,
// carry the contact. PenContactTip marks the press to come.
struct PenContact {
    bool pending = false;
    bool eraser = false;
    // a handler kept the contact: its core events are not mouse input
    bool down = false;
    uint32_t pointerId = 0;
    uint32_t time = 0;
};
void PenContactTip(PenContact* pc, uint32_t pointerId, bool eraser,
                   uint32_t time);
// A core left press (Started, with its time), move or left release as the
// pen's TouchEvent. True when it belongs to a kept contact: it must not
// become mouse input.
bool PenContactCore(Window* win, PenContact* pc, TouchPhase phase,
                    uint32_t time, float x, float y, Modifiers mods);

// text/uri-list, the payload an X11 file drag offers, as newline-separated
// filesystem paths. file URIs are percent-decoded; any other scheme is
// skipped. The result lives in `a`.
Str FileUriListToPaths(Arena* a, Str list);

// A host-owned iOS/Android view forwards each finger as these. They
// classify the gesture and emit LongPress, TouchDrag (scrollbar or
// selection-handle), or a TouchPhase ScrollWheel stream — the events
// WindowDispatchInput already understands. `Poll` is the clock:
// WindowTimerTick calls it; tests pass a later `now` to fire the
// long-press timer without sleeping.
void WindowTouchBegin(Window* win, float x, float y);
void WindowTouchMove(Window* win, float x, float y);
void WindowTouchEnd(Window* win, float x, float y);
void WindowTouchCancel(Window* win);
void WindowTouchPoll(Window* win, double now);

// Apply a wheel-shaped delta to the scrolled box under (x, y). True when
// the offset moved. ScrollBounce uses this for the reverse-drag remainder.
bool WindowScrollApply(Window* win, float x, float y, float dx, float dy);
// The user is scrolling this area: its next change of offset shows the bar.
void WindowScrollNoteUser(Window* win, int id);

// Count this press against the run before it and answer 1, 2, 3… Called once
// per press, before the platform decides what the press means — the title bar
// has to tell a drag from a zoom, and only the count separates them. Windows
// calls it for WM_LBUTTONDBLCLK too: that message replaces the second
// WM_LBUTTONDOWN of a run, and there is no message at all for the third.
int WindowClickCount(Window* win, float x, float y, MouseButton button);
// The count of the run in progress, for the release that ends it: a
// MouseUpEvent carries the click_count of the press it completes.
int WindowCurrentClickCount(Window* win);
// The timer fired: run whatever is due — the caret flip and any armed
// timers — repaint if that changed anything, and re-arm through PlatSetTimer
// for the next deadline. The platform never computes an interval itself.
void WindowTimerTick(Window* win);
// The display starts a frame: the same as the timer, with the animation frame
// due now whatever the clock says. For a window that is displayPaced.
void WindowFrameTick(Window* win);
// Whether something in the window asks for a frame after this one.
bool WindowWantsFrames(const Window* win);
// When the timer draws that frame, as a TimeNow() instant; -1 for none.
double WindowFrameDue(const Window* win);
// PlatSetTimer's first step on a platform that calls WindowFrameTick: turn
// that on or off, and answer the `ms` to wait now.
int WindowSetDisplayPaced(Window* win, bool on, int ms);
// For a platform whose display does not announce its frames: the next one
// after `now` on an even grid of `period` seconds, or of 60 Hz when the period
// is not known (0).
double DisplayGridNext(double now, double period);
// The window chrome under the cursor: ClickWinMin / Max / Close / Caption, or
// 0 for ordinary content. Windows answers WM_NCHITTEST with it; X11 uses it
// to route a press on the custom title bar.
int WindowChromeHit(Window* win, float x, float y);
// The compositor took the press. Release its state without clicking or
// dropping.
void WindowCancelPointerGesture(Window* win);

// Milliseconds until the window next wants waking, or 0 if nothing does.
int WindowTimerMs(Window* win);
// The soonest of the window's armed timers and a pending scroll-drag notify,
// as a TimeNow() instant, or -1 when neither is waiting. WindowTimerMs and
// the test platform's simulated clock add the animation frame to it.
double WindowTimersDue(const Window* win);

// The OS window went away. Frees the paint target and clears `plat`.
void WindowClosed(Window* win);
bool WindowShouldClose(Window* win);
bool AppAnyWindowOpen(App* app);
// Allocate and register the Window, minus its OS half. WindowOpen fills in
// `plat` and shows it.
Window* WindowAlloc(App* app, WinOpts opts);
// AppNew and AppFree without the platform's halves — no PlatInit, no
// PlatShutdown, no wake for a worker to call. The test platform's app
// (gpui/test_app.h), whose windows have no OS window behind them.
App* AppNewHeadless();
void AppFreeHeadless(App* app);
// Cap a requested window size at 85% of the display, the way Rust's
// create_new_window_with_size does. Each WindowOpen calls it with the metrics
// its platform reports.
void WindowClampToDisplay(int* dipW, int* dipH, int screenW, int screenH);

// -gpui-inspector opens the inspector panel on the first frame, so a
// screenshot harness can reach a panel whose only other way in is a chord.
// -gpui-window=X,Y,W,H asks for a window at an exact place and size, in the
// coordinates the platform's own create call takes -- on Windows the outer
// window rect, the one GetWindowRect reports. cmd/shot.ts passes it so a
// window opens at the size it will be photographed at, rather than being moved
// there afterwards and laying out twice. False when the flag was not given.
// Applied on Windows; the other platforms accept the flag and ignore it.
bool WindowGeomRequested(int* x, int* y, int* w, int* h);
// Takes runtime-owned flags out of argv before the app parses it, so an
// example that reads argv[1] never sees one: `__layout_reuse=off|on` and
// `__scene=off|on`. Returns the argument count that is left.
int GpuiTakeRuntimeArgs(int argc, char** argv);

// ─── window frame (gpui.h's WindowFrameBounds and the rest) ───────────────

// Native windows to frame, place, own and make modal. Elsewhere
// window_frame_unsupported.cpp answers for the public functions.
#if GPUI_OS_WINDOWS || GPUI_OS_MAC || GPUI_OS_LINUX
#define GPUI_WINDOW_FRAME_UNSUPPORTED 0
// Show or hide the native window; WindowSetVisible has done the modal part.
void PlatWindowShow(Window* win, bool visible, bool activate);
// Attach `win` above `parent`, or detach it for null.
void PlatWindowSetParent(Window* win, Window* parent);
// The dialog `dlg` takes (`on`) or gives back the input of `parent`.
void PlatWindowSetModal(Window* dlg, Window* parent, bool on);
#else
#define GPUI_WINDOW_FRAME_UNSUPPORTED 1
inline void PlatWindowShow(Window* win, bool visible, bool activate) {
    (void)win, (void)visible, (void)activate;
}
inline void PlatWindowSetParent(Window* win, Window* parent) {
    (void)win, (void)parent;
}
inline void PlatWindowSetModal(Window* dlg, Window* parent, bool on) {
    (void)dlg, (void)parent, (void)on;
}
#endif
// A Dialog that is being shown takes its parent's input; one being hidden
// or closed gives it back, and the parent is activated if the dialog was the
// active window. The platform calls the release before its window goes, so
// the system never hands the activation to another application.
void WindowModalTake(Window* dlg);
void WindowModalRelease(Window* dlg);
// The platform reporting a move, resize or the end of one.
void WindowBoundsNotify(Window* win, WindowBoundsEvent ev);
// Whether the platform draws a caption for a window opened with `opts`: not
// frameless, nor one whose caption the view draws.
inline bool WindowOptsTitled(const WinOpts& opts) {
    return !opts.frameless && !opts.borderless && !opts.clientTitleBar;
}

// ─── implemented per platform ────────────────────────────────────────────

// Process-wide setup: DPI awareness and the window class on Windows, the X11
// display on Linux. False aborts AppNew.
bool PlatInit(App* app);
void PlatShutdown(App* app);
// Restart the window's repeating timer at `ms`; 0 stops it.
void PlatSetTimer(Window* win, int ms);
// update_ime_position. PlatInit installs the platform's push; a host with
// none leaves the caret where the system last asked for it.
void PlatInstallImePositionUpdate(void (*update)(Window* win));
// Get the event loop to come back and drain the main-thread queue
// (sys/executor.h). Called from any thread, including a worker, so each
// platform picks the one wake its loop can take from outside: a posted
// message on Windows, a byte down a pipe on X11, a block on the main dispatch
// queue on macOS. AppNew installs it with ExecSetWake and nothing else calls
// it.
void PlatWake(App* app);
// AppInvalidate's platform half, after it has counted the call and marked
// `win->dirty`: Windows asks for a WM_PAINT; the Linux, macOS and browser
// loops repaint a dirty window on their next pass and need nothing more.
// window_common.cpp defines AppInvalidate for these four; iOS and Android
// leave it to the host adapter.
#if GPUI_OS_WINDOWS || GPUI_OS_LINUX || GPUI_OS_MAC || GPUI_OS_WASM
#define GPUI_WINDOW_IN_TREE 1
#else
#define GPUI_WINDOW_IN_TREE 0
#endif
#if GPUI_WINDOW_IN_TREE
// The clipboard's platform halves. window_common.cpp's ClipboardSetText,
// GetText and GetItem answer from the test platform's clipboard when it is
// installed, drop an empty write, and otherwise call these.
void PlatClipboardSetText(Window* win, Str text);
bool PlatClipboardSetImage(Window* win, const uint8_t* png, int pngLen);
bool PlatClipboardSetPaths(Window* win, Str paths, bool cut);
bool PlatClipboardHasPaths(Window* win);
bool PlatClipboardHasImage(Window* win);
void PlatClipboardClear(Window* win);
// AppWindowAppearance's platform half. PlatWatchWindowAppearance starts
// telling AppWindowAppearanceChanged about changes, where the platform has to
// ask for that (macOS); it is called once, when an observer is installed.
WindowAppearance PlatWindowAppearance();
void PlatWatchWindowAppearance();
// a platform calls it when the system may have switched: tells the observer
// if the appearance is not the one it was last told of
void AppWindowAppearanceChanged(App* app);
Str PlatClipboardGetText(Arena* a, Window* win);
ClipboardItem PlatClipboardGetItem(Arena* a, Window* win);
#else
// Mobile hosts own appearance notifications and have no native driver loop.
inline void AppWindowAppearanceChanged(App*) {}
#endif
#if GPUI_OS_WINDOWS
void PlatInvalidate(Window* win);
#else
inline void PlatInvalidate(Window* win) {
    (void)win;
}
#endif

// A second event loop sharing the main thread with the platform's own. The
// one there is is GLib's main context, which WebKitGTK (src/wry/wry_linux.cpp)
// runs on: the X11 loop asks `prepare` for the descriptors to watch and the
// longest it may sleep (-1: no limit of its own), polls them beside its own,
// fills in each `revents`, and then calls `dispatch`. `prepare` may answer 0
// descriptors. One source at most; adding the same pair again does nothing.
//
// Windows', macOS's and the browser's loops already turn everything the OS
// webview needs, so on every other platform this is a no-op.
struct PlatPollFd {
    int fd;
    uint16_t events;  // poll(2) bits
    uint16_t revents; // written by the platform before `dispatch`
};
using PlatLoopPrepare = int (*)(PlatPollFd** fds, int* timeoutMs);
using PlatLoopDispatch = void (*)();
#if GPUI_OS_LINUX
void PlatAddLoopSource(PlatLoopPrepare prepare, PlatLoopDispatch dispatch);
#else
inline void PlatAddLoopSource(PlatLoopPrepare prepare,
                              PlatLoopDispatch dispatch) {
    (void)prepare, (void)dispatch;
}
#endif
// CursorImageNew's pixels and the OS cursor made from them. The platform
// makes `plat` the first time a window shows the image (`platScale` is the
// scale it was made for) and sets `platFree`, which CursorImageFree calls.
struct CursorImage {
    App* app = nullptr;
    uint8_t* rgba = nullptr;
    int w = 0;
    int h = 0;
    int hotX = 0;
    int hotY = 0;
    void* plat = nullptr;
    float platScale = 0;
    void (*platFree)(void* plat) = nullptr;
};

// Ask the OS for a pointer shape. Only called when it changes. The platform
// shows win->cursorImage instead when it is set and can draw it.
void PlatSetCursor(Window* win, CursorKind kind);
// Window::set_input_region: the part of the window that takes pointer input,
// in window coordinates, or null for all of it. A press anywhere else goes to
// the window below. Only X11 windows have a shadow of ours to leave out.
#if GPUI_OS_LINUX
void PlatSetInputRegion(Window* win, const Bounds* region);
#else
inline void PlatSetInputRegion(Window* win, const Bounds* region) {
    (void)win, (void)region;
}
#endif
// GPUI holds the pointer for the length of a press, so a drag that leaves the
// window still delivers its moves and, above all, its release. Windows has
// SetCapture, X11 an active pointer grab; Cocoa already sends dragged and up
// to the window the press went to, so its half has nothing to do. Called with
// true as a press is taken and false as it is let go, never nested.
void PlatSetMouseCapture(Window* win, bool capture);
// The longest pause the OS allows inside one multi-click run, in ms:
// GetDoubleClickTime() on Windows, [NSEvent doubleClickInterval] on macOS. X11
// has no such setting, so Linux answers with the 400 ms every toolkit picks.
int PlatDoubleClickMs();

// `Window::display()`: the display the window is on, as the platform names
// it — GPUI's `DisplayId`, which is the HMONITOR on Windows and the
// CGDirectDisplayID on macOS. The number changes when the window moves to
// another monitor and means nothing else; 0 is a platform with no answer.
uint64_t PlatWindowDisplay(Window* win);
// crates/fps/src/refresh.rs: the period between refreshes of that display, in
// seconds, when the platform reports one. Asked of the platform rather than
// inferred from the frames a window presented: those gaps are whole multiples
// of the panel's period, so they bound it from below and never from above —
// 41.7ms is six refreshes at 144Hz and one at 24Hz, and nothing in the timing
// says which. 0 means nobody could say — a platform without a query here, a
// virtual display, or a panel with no fixed rate — and the caller shows an
// uncapped reading rather than one held to a guess. EnumDisplaySettingsW on
// Windows, CGDisplayCopyDisplayMode on macOS, RandR's mode on X11 (upstream's
// HUD asks Wayland only); the browser answers 0.
double PlatDisplayRefreshPeriod(uint64_t display);

// GPUI's `Window::window_handle()`, which Rust answers as a
// `raw_window_handle::RawWindowHandle`. One thing needs it: a webview is an
// OS control parented into the window it sits in, so `src/webview` has to
// name the window the way the OS does. The HWND on Windows, the X11 Window
// as an integer on Linux, the NSView* on macOS, null in the browser.
void* PlatWindowHandle(Window* win);

#if GPUI_OS_MAC
// Modifier flags of a borrowed AppKit NSEvent.
Modifiers MacEventModifiers(void* event);
#endif

// crates/base/src/macos_accessibility.rs. VoiceOver hit-tests the window, and
// AppKit's NSWindow answers for itself rather than asking the view that drew
// everything, so nothing inside is reachable. This adds an
// accessibilityHitTest: install the native adapter that publishes the
// portable semantic tree. Windows answers WM_GETOBJECT, macOS publishes
// NSAccessibility elements, and Linux serves AT-SPI over its private D-Bus.
// wasm is the intentional no-op: a canvas has no native accessibility API.
// C++ portable spelling of Base's public
// `install_window_hit_test_forwarder`; the macOS implementation is the source
// operation and the other platform definitions are intentional no-ops.
void PlatInstallAccessibilityHitTest(Window* win);
bool AccessibilityRoleIsSelectionContainer(AccessibilityRole role);
// The portable tree is live data; native accessibility clients need change
// notifications beside their queries. The focus id is GPUI's internal id,
// which the adapter resolves back to the semantic node that exposes it.
void PlatAccessibilityTreeChanged(Window* win);
void PlatAccessibilityFocusChanged(Window* win, int focusId);
// AT-SPI emits per-object BoundsChanged on movement within the window.
#if GPUI_OS_LINUX
// AT-SPI exposes one named top-level object per native window.
void PlatAccessibilityAddWindowRoot(Window* win);
inline constexpr bool kPlatAccessibilityTracksBounds = true;
#else
inline void PlatAccessibilityAddWindowRoot(Window*) {}
inline constexpr bool kPlatAccessibilityTracksBounds = false;
#endif
// Whether anything would read the portable tree: an automation client is
// listening, or one has asked this window for it. While nothing would, a
// frame does not collect or hash it — that walk is a cost of every frame
// otherwise. Windows answers from UIA, Linux from AT-SPI, and browser
// windows publish the tree as canvas fallback content.
bool PlatAccessibilityWanted(Window* win);
// Keep the initial macOS tree available for AppKit's unannounced queries.
#if GPUI_OS_MAC
bool PlatAccessibilityLabelsWanted(Window* win);
#else
inline bool PlatAccessibilityLabelsWanted(Window* win) {
    return PlatAccessibilityWanted(win);
}
#endif

// ─── OS popup menus (crates/ui/src/native_menu) ──────────────────────────

// One row of a menu the OS draws. A row with no label is a separator, and a
// row with rows under it opens onto them rather than reporting anything
// itself.
struct PlatMenuItem {
    const char* label = nullptr;
    // What choosing this row reports. The caller numbers them; 0 is a row
    // that cannot be chosen at all.
    int id = 0;
    bool separator = false;
    bool disabled = false;
    bool checked = false;
    // The icon beside the label, as an asset path — Rust hands the platform
    // the icon's path too, and each backend turns it into whatever kind of
    // bitmap its menus take.
    const char* iconPath = nullptr;
    // Or as SVG source (`Icon::data`), which wins over the path: an icon
    // embedded in the binary is rasterized from its bytes with no asset
    // lookup.
    const char* iconSvg = nullptr;
    int iconSvgLen = 0;
    const PlatMenuItem* submenu = nullptr;
    int submenuN = 0;
    // The chord the row fires on, for the menus the OS keeps open across
    // keystrokes: a menu bar's rows work whether their menu is showing or
    // not, so the shortcut is the OS's to match rather than a hint drawn
    // beside the label. `key` is the key's name as a binding spells it — "s",
    // "z", "left" — and null is a row with no shortcut, which is every row of
    // a popup menu: those are chosen with the pointer, and the keystroke that
    // would have reached the same action never goes through the menu at all.
    const char* key = nullptr;
    Modifiers keyMods = {};
    MenuRole role = MenuRole::None;
};

// Whether this platform has a popup menu of its own. False sends the caller
// to a drawn menu instead, which is Rust's FallbackMenuOverlay. Rust pops an
// OS menu on macOS and Windows only. X11 has no popup menu of its own — a
// toolkit draws its own — and a page has none either, so Linux and the
// browser draw it, as iOS and Android do, and a host adapter has nothing to
// supply.
//
// PlatShowMenu shows `items` at (x, y) in the window's client area, in
// logical pixels, and answers the id of the row that was chosen — 0 for a
// menu dismissed without choosing one. The OS runs the tracking loop, so it
// returns once the menu is gone. `dark` asks for the dark rendering where the
// OS can be told.
#if GPUI_OS_WINDOWS || GPUI_OS_MAC
bool PlatHasMenu();
int PlatShowMenu(Window* win, const PlatMenuItem* items, int n, float x,
                 float y, bool dark);
#else
inline bool PlatHasMenu() {
    return false;
}
inline int PlatShowMenu(Window* win, const PlatMenuItem* items, int n, float x,
                        float y, bool dark) {
    (void)win, (void)items, (void)n, (void)x, (void)y, (void)dark;
    return 0;
}
#endif

// ─── the application menu bar (App::set_menus) ───────────────────────────

// Whether this platform draws the application's menus itself. macOS does:
// the front application's menus live at the top of the screen and not in any
// of its windows, so a Mac application that draws its own has two copies of
// them. Nothing else here does — Windows and X11 leave a menu bar to the
// application, which is what component::AppMenuBar draws, and a browser tab
// has nowhere to put one. (A Linux desktop can export a window's menus to a
// panel over dbus — Unity's appmenu, KDE's global menu — but that is a
// protocol and a service, not an X11 call, and a window whose menus went
// unexported would be left with none at all.) iOS and Android leave all
// three to the host adapter.
bool PlatHasAppMenu();

// Install `items` as the application's menu bar, replacing whatever was
// there. Every top-level row is a submenu, because a menu bar has no bare
// rows, and the first one is the application menu — macOS titles that one
// after the process whatever it is called here, and adds its own rows to it.
// The rows are numbered the way PlatShowMenu's are, and a row that is chosen
// is reported by AppMenuChosen(id) rather than returned: the OS holds the
// menu bar for the life of the process and reports a choice whenever one is
// made, on the main thread.
//
// `items` and everything they point at belong to the caller and are not kept
// past the call; a platform that needs the labels later copies them, which
// AppKit does for itself.
void PlatSetAppMenu(App* app, const PlatMenuItem* items, int n);

// Show or hide the menu bar the platform drew. A no-op where the application
// draws its own bar.
void PlatSetMenuBarVisible(bool visible);

// AppSetOsFullScreenMenuItem.
void PlatSetOsFullScreenMenuItem(bool shown);

// Make the top-level menu named `name` the one macOS keeps the open windows
// in. Nothing happens when the bar has no such menu. No other platform has a
// Window menu, so there is nothing for a host adapter to supply.
#if GPUI_OS_MAC
void PlatSetWindowMenu(Str name);
#else
inline void PlatSetWindowMenu(Str name) {
    (void)name;
}
#endif

// The three where the application draws its own bar: nothing to install.
#if GPUI_OS_WINDOWS || GPUI_OS_LINUX || GPUI_OS_WASM
inline bool PlatHasAppMenu() {
    return false;
}
inline void PlatSetAppMenu(App* app, const PlatMenuItem* items, int n) {
    (void)app, (void)items, (void)n;
}
inline void PlatSetMenuBarVisible(bool visible) {
    (void)visible;
}
inline void PlatSetOsFullScreenMenuItem(bool shown) {
    (void)shown;
}
#endif

// The platform reporting which row of the application menu bar was chosen.
// Implemented in WindowCommon.cpp: the id is looked up in the table the last
// AppSetMenus built and the row's action is dispatched to the front window.
void AppMenuChosen(int id);
bool AppMenuActionAvailable(int id);

// ─── path prompts (PathFilter, NewPathPrompt) ──────────────────────────────

// Appends the extensions `patterns` names ("*.pdf;*.xps": "pdf", "xps"), as
// slices of it. False, with nothing appended, when a pattern takes any file
// ("*", "*.*"). A pattern that is a whole name ("read.me") adds nothing.
bool PathPatternExts(Str patterns, Vec<Str>* exts);
// `path` with "." + `ext` added when its file name has no extension.
TempStr PathWithDefaultExtTemp(Str path, Str ext);

Str PathFileName(Str path);
// Rust's macOS Sequoia workaround (zed#16969): the save panel sometimes adds
// an extension again, "a.sql" becoming "a.sql.s"; a name of three parts whose
// second starts with its third loses the third.
TempStr PathDropRepeatedExtTemp(Str path);

} // namespace gpui
#endif // GPUI_GPUI_PLATFORM_H_
