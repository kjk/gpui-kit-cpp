/* gpui's TestAppContext and VisualTestContext, over no OS window. See
   test_app.h. Portable: everything here goes through platform.h's shared
   half and the two test hooks every platform's clock and clipboard ask. */

#include "gpui/test_app.h"

#include <stdlib.h>

#include "gpui/keymap.h"
#include "gpui/platform.h"
#include "sys/executor.h"
#include "base/input_keys.h"

namespace gpui {

// The test platform's clock and clipboard. A real instant is never 0, and a
// handful of fields use 0 for "never", so the clock starts well clear of it.
struct TestPlatform {
    bool on = false;
    double now = 0;
    Str clipboard = {};
    // ClipboardSetPaths' files, in place of the text
    Str clipboardPaths = {};
    bool clipboardCut = false;
};

static TestPlatform gTestPlatform;
// Whether the executor was running when the test app was made. Freeing an
// App stops it (AppRelease's ExecShutdown), and the tests after this one --
// a plain `App` that drains what it posts -- want it as they left it.
static bool gTestExecWasRunning = false;
static const double kTestClockStart = 1000.0;
// A run that has not settled after this many rounds is a frame or a timer
// asking for itself forever, which no test means to wait out.
static const int kMaxParkRounds = 1000;

bool TestPlatformNow(double* out) {
    if (!gTestPlatform.on) {
        return false;
    }
    if (out) {
        *out = gTestPlatform.now;
    }
    return true;
}

bool TestPlatformClipboardWrite(Str text) {
    if (!gTestPlatform.on) {
        return false;
    }
    StrFree(gTestPlatform.clipboard);
    StrFree(gTestPlatform.clipboardPaths);
    gTestPlatform.clipboardPaths = {};
    gTestPlatform.clipboardCut = false;
    gTestPlatform.clipboard = len(text) > 0 ? StrDup(text) : Str{};
    return true;
}

bool TestPlatformClipboardWritePaths(Str paths, bool cut) {
    if (!gTestPlatform.on) {
        return false;
    }
    StrFree(gTestPlatform.clipboard);
    StrFree(gTestPlatform.clipboardPaths);
    gTestPlatform.clipboard = {};
    gTestPlatform.clipboardPaths = len(paths) > 0 ? StrDup(paths) : Str{};
    gTestPlatform.clipboardCut = cut && len(paths) > 0;
    return true;
}

bool TestPlatformClipboardRead(Arena* a, ClipboardItem* out) {
    if (!gTestPlatform.on) {
        return false;
    }
    if (out) {
        *out = ClipboardItem{};
        if (len(gTestPlatform.clipboard) > 0) {
            out->text = StrDup(a, gTestPlatform.clipboard);
        }
        if (len(gTestPlatform.clipboardPaths) > 0) {
            out->externalPaths = StrDup(a, gTestPlatform.clipboardPaths);
            out->externalPathsCut = gTestPlatform.clipboardCut;
        }
    }
    return true;
}

void TestMoveClock(double ms) {
    gTestPlatform.now += ms / 1000.0;
}

double TestClockNow() {
    return gTestPlatform.now;
}

// TestPlatform::prompts.multiple_choice: prompts waiting for a test's answer,
// oldest first. Freed unanswered with the test app, as Rust drops them.
static Vec<PromptRequest*> gTestPrompts;

static void TestPromptsDrop() {
    for (int i = 0; i < len(gTestPrompts); i++) {
        PromptRequest* req = gTestPrompts[i];
        req->app = nullptr;
        PromptFinish(req, -1);
    }
    VecReset(gTestPrompts);
}

bool TestPlatformPrompt(PromptRequest* req) {
    if (!gTestPlatform.on || !req) {
        return false;
    }
    VecAppend(gTestPrompts, req);
    return true;
}

bool TestHasPendingPrompt() {
    return len(gTestPrompts) > 0;
}

bool TestPendingPrompt(Str* message, Str* detail) {
    if (len(gTestPrompts) == 0) {
        return false;
    }
    if (message) {
        *message = gTestPrompts[0]->message;
    }
    if (detail) {
        *detail = gTestPrompts[0]->detail;
    }
    return true;
}

bool TestSimulatePromptAnswer(Str response) {
    if (len(gTestPrompts) == 0) {
        return false;
    }
    PromptRequest* req = gTestPrompts[0];
    int ix = -1;
    for (int i = 0; i < req->n && ix < 0; i++) {
        if (StrEq(req->answers[i].label, response)) {
            ix = i;
        }
    }
    if (ix < 0) {
        return false;
    }
    VecRemoveAt(gTestPrompts, 0);
    App* app = req->app;
    PromptFinish(req, ix);
    TestRunUntilParked(app);
    return true;
}

// The drag out a test has not finished yet: one at a time, as on a desktop.
static DragOutRequest* gTestDragOut = nullptr;

static void TestDragOutDrop() {
    DragOutRequest* req = gTestDragOut;
    gTestDragOut = nullptr;
    if (req) {
        if (req->win && req->win->dragOut == req) {
            req->win->dragOut = nullptr;
        }
        req->win = nullptr;
        DragOutFinish(req, DragOutResult::Canceled);
    }
}

bool TestPlatformOn() {
    return gTestPlatform.on;
}

bool TestPlatformDragOut(DragOutRequest* req) {
    if (!gTestPlatform.on || !req || gTestDragOut) {
        return false;
    }
    gTestDragOut = req;
    return true;
}

bool TestPendingDragOut(DragOutData* out) {
    if (!gTestDragOut) {
        return false;
    }
    if (out) {
        *out = gTestDragOut->data;
    }
    return true;
}

bool TestFinishDragOut(DragOutResult result) {
    DragOutRequest* req = gTestDragOut;
    if (!req) {
        return false;
    }
    gTestDragOut = nullptr;
    App* app = req->app;
    DragOutFinish(req, result);
    TestRunUntilParked(app);
    return true;
}

RenderImage* TestMakeSizedImage(PaintApp* paint, int width, int height) {
    if (width <= 0 || height <= 0 || height > INT32_MAX / 4 / width) {
        return nullptr;
    }
    const int pixelCount = width * height;
    Vec<uint8_t> pixels;
    VecResize(pixels, 4 * pixelCount);
    for (int i = 0; i < pixelCount; i++) {
        uint8_t* bgra = pixels.els + i * 4;
        bgra[0] = 40;
        bgra[1] = 40;
        bgra[2] = 190;
        bgra[3] = 255;
    }
    return RenderImageFromBgra(paint, pixels.els, width, height);
}

ImageSource TestSizedImageSource(Str, void* bitmap) {
    return ImageSource::FromRender((RenderImage*)bitmap);
}

App* TestAppNew() {
    gTestExecWasRunning = ExecOnMainThread();
    App* app = AppNewHeadless();
    if (!app) {
        return nullptr;
    }
    StrFree(gTestPlatform.clipboard);
    StrFree(gTestPlatform.clipboardPaths);
    TestPromptsDrop();
    TestDragOutDrop();
    gTestPlatform = TestPlatform{};
    gTestPlatform.on = true;
    gTestPlatform.now = kTestClockStart;
    return app;
}

void TestAppFree(App* app) {
    TestPromptsDrop();
    TestDragOutDrop();
    AppFreeHeadless(app);
    StrFree(gTestPlatform.clipboard);
    StrFree(gTestPlatform.clipboardPaths);
    gTestPlatform = TestPlatform{};
    if (gTestExecWasRunning) {
        ExecInit();
    }
}

Window* TestWindowOpen(App* app, EntityId root, float w, float h, float scale) {
    if (!app) {
        return nullptr;
    }
    Window* win = WindowAlloc(app, WinOpts{});
    if (!win) {
        return nullptr;
    }
    win->root = root;
    win->paint.dpi = 96.f * (scale > 0 ? scale : 1.f);
    win->paint.viewW = w;
    win->paint.viewH = h;
    // A window that has never drawn is dirty: opening one ends with its
    // first frame, as the update that opened it flushes.
    TestDraw(win);
    return win;
}

void TestDraw(Window* win) {
    if (!win) {
        return;
    }
    WindowDrawFrameHeadless(win, win->paint.viewW, win->paint.viewH);
}

bool TestElementSnapshot::NumericValue(double* value) const {
    if (!semantic || !semantic->info.hasNumericValue) return false;
    if (value) *value = semantic->info.numericValue;
    return true;
}

Str TestElementSnapshot::AuthorId() const {
    return semantic ? semantic->info.authorId : Str{};
}

Str TestElementSnapshot::Value() const {
    return semantic ? semantic->info.value : Str{};
}

bool TestElementSnapshot::TryFocused(const Window* win, bool* observed,
                                     bool* focused, StrBuilder* error) const {
    bool hasBinding = semantic && semantic->focusId != 0;
    if (observed) *observed = hasBinding;
    if (focused)
        *focused = hasBinding && win && win->focusId == semantic->focusId;
    if (!hasBinding && semantic &&
        (semantic->actions & AccessibilityActionFocus)) {
        if (error) error->Append(StrL("focus binding was not observed"));
        return false;
    }
    return true;
}

static int CompareTestSnapshotOrigins(const void* a, const void* b) {
    const Bounds& left = ((const TestElementSnapshot*)a)->target->bounds;
    const Bounds& right = ((const TestElementSnapshot*)b)->target->bounds;
    if (left.y != right.y) return left.y < right.y ? -1 : 1;
    if (left.x != right.x) return left.x < right.x ? -1 : 1;
    return 0;
}

bool TestTryFindAll(const Window* win, Str accessibilityId,
                    Vec<TestElementSnapshot>* matches, StrBuilder* error,
                    Str semanticOwnerId) {
    VecClear(*matches);
    if (!win) return true;
    const AccessibilityNode* owner = nullptr;
    if (semanticOwnerId) {
        for (const AccessibilityNode& node : win->accessibility) {
            if (StrEq(node.info.authorId, semanticOwnerId)) {
                owner = &node;
                break;
            }
        }
    }
    for (const AccessibilityNode& node : win->accessibility) {
        if (accessibilityId && !StrEq(node.info.authorId, accessibilityId))
            continue;
        if (semanticOwnerId && !owner) {
            if (error)
                error->Append(
                    fmt("semantic owner %s was not observed", semanticOwnerId));
            return false;
        }
        VecAppend(*matches, TestElementSnapshot{&node, owner ? owner : &node});
    }
    if (len(*matches) > 1) {
        qsort(matches->els, len(*matches), sizeof(TestElementSnapshot),
              CompareTestSnapshotOrigins);
    }
    return true;
}

int TestSimulateNextFrame(Window* win) {
    return WindowFlushImeCoordinates(win);
}

static bool DrawDirty(App* app) {
    bool drew = false;
    for (int i = 0; i < len(app->windows); i++) {
        Window* win = app->windows[i];
        // A window WindowClosed has let go of — window.remove_window() —
        // draws no more frames.
        if (win && win->running && win->invalidations > 0) {
            TestDraw(win);
            drew = true;
        }
    }
    return drew;
}

void TestFlushEffects(App* app) {
    if (!app) {
        return;
    }
    // Drawing can invalidate another window (an observer of something a view
    // read), so a pass that drew is followed by another until none does.
    for (int round = 0; round < kMaxParkRounds && DrawDirty(app); round++) {
    }
}

void TestSimulateResize(Window* win, float w, float h) {
    if (!win) {
        return;
    }
    if (win->modifiers.alt) {
        win->altUsed = true;
    }
    win->paint.viewW = w;
    win->paint.viewH = h;
    TestDraw(win);
    TestFlushEffects(win->app);
}

void TestSetWindowActive(Window* win, bool active) {
    if (!win) {
        return;
    }
    WindowSetActive(win, active);
    TestFlushEffects(win->app);
    TestRunUntilParked(win->app);
}

// The soonest instant something on `win` wants the clock to reach, or -1.
// The same deadlines WindowTimerMs reads, without its rounding to whole
// milliseconds: the simulated clock steps onto a deadline exactly.
static double NextDeadline(Window* win) {
    double soonest = WindowTimersDue(win);
    double due = WindowFrameDue(win);
    if (due >= 0 && (soonest < 0 || due < soonest)) {
        soonest = due;
    }
    return soonest;
}

static bool FireDueTimers(App* app) {
    bool fired = false;
    double now = gTestPlatform.now;
    for (int i = 0; i < len(app->windows); i++) {
        Window* win = app->windows[i];
        if (!win) {
            continue;
        }
        double due = NextDeadline(win);
        if (due > 0 && due <= now) {
            uint64_t before = win->invalidations;
            int timersBefore = len(win->timers);
            WindowTimerTick(win);
            // A tick that only re-armed an animation frame nothing is
            // waiting on has done nothing a test could see.
            if (win->invalidations != before ||
                len(win->timers) != timersBefore || NextDeadline(win) != due) {
                fired = true;
            }
        }
    }
    return fired;
}

void TestRunUntilParked(App* app) {
    if (!app) {
        return;
    }
    for (int round = 0; round < kMaxParkRounds; round++) {
        bool busy = false;
        if (ExecDrain() > 0) {
            busy = true;
        }
        if (ExecPending() > 0) {
            ExecWaitIdle(10000);
            busy = true;
        }
        if (FireDueTimers(app)) {
            busy = true;
        }
        if (DrawDirty(app)) {
            busy = true;
        }
        if (!busy && ExecQueued() == 0) {
            return;
        }
    }
}

void TestAdvanceClock(App* app, double ms) {
    if (!app) {
        return;
    }
    TestRunUntilParked(app);
    double target = gTestPlatform.now + ms / 1000.0;
    // Step from deadline to deadline, so each timer fires at its own instant
    // and sees the clock where it expected it.
    for (int round = 0; round < kMaxParkRounds * 10; round++) {
        double soonest = -1;
        for (int i = 0; i < len(app->windows); i++) {
            Window* win = app->windows[i];
            if (!win) {
                continue;
            }
            double due = NextDeadline(win);
            if (due > 0 && (soonest < 0 || due < soonest)) {
                soonest = due;
            }
        }
        if (soonest < 0 || soonest > target) {
            break;
        }
        if (soonest > gTestPlatform.now) {
            gTestPlatform.now = soonest;
        }
        TestRunUntilParked(app);
        // A deadline that did not move after its turn would hold the clock
        // where it is; step past it.
        double after = -1;
        for (int i = 0; i < len(app->windows); i++) {
            Window* win = app->windows[i];
            double due = win ? NextDeadline(win) : -1;
            if (due > 0 && (after < 0 || due < after)) {
                after = due;
            }
        }
        if (after > 0 && after <= gTestPlatform.now) {
            break;
        }
    }
    gTestPlatform.now = target;
    TestRunUntilParked(app);
}

// ─── keyboard ─────────────────────────────────────────────────────────────

// The character a keystroke types under Rust's with_simulated_ime: the key
// itself when it is one character (upper case under shift), a space for
// "space", and nothing for any other named key or for a chord.
static uint32_t TypedChar(Str key, const KeyChord& chord) {
    if (chord.ctrl || chord.alt || chord.platform || chord.function) {
        return 0;
    }
    if (base::StrEq(key, "space")) {
        return ' ';
    }
    if (len(key) != 1) {
        return 0;
    }
    char c = key.s[0];
    if (chord.shift && c >= 'a' && c <= 'z') {
        c = (char)(c - 'a' + 'A');
    }
    return (uint32_t)(uint8_t)c;
}

// Window::dispatch_keystroke: the key down, and then the character it types
// through the input handler, which is the order a platform delivers them.
static void PressKeystroke(Window* win, Str stroke) {
    int n = len(stroke);
    if (n == 0 || n > 48) {
        return;
    }
    // The key is what follows the last `-`, unless the stroke ends in one,
    // in which case the key is `-` itself.
    int keyAt = 0;
    for (int i = 0; i < n - 1; i++) {
        if (stroke.s[i] == '-') {
            keyAt = i + 1;
        }
    }
    // Keystroke::parse reads a lone capital as shift plus the lowercase key.
    char spec[64];
    int at = 0;
    char last = stroke.s[n - 1];
    bool upper = keyAt == n - 1 && last >= 'A' && last <= 'Z';
    if (upper) {
        memcpy(spec, "shift-", 6);
        at = 6;
    }
    memcpy(spec + at, stroke.s, (size_t)n);
    at += n;
    if (upper) {
        spec[at - 1] = (char)(last - 'A' + 'a');
    }
    spec[at] = 0;
    KeyChord chord;
    if (!KeyChordParse(Str(spec, at), &chord)) {
        // A key no binding could name: a character an input method types
        // with no key of its own behind it.
        uint32_t cp = 0;
        if (keyAt == 0 && Utf8At(stroke, 0, &cp) == n) {
            WindowChar(win, cp, false, false);
        }
        return;
    }
    uint32_t ch = TypedChar(Str(spec + at - (n - keyAt), n - keyAt), chord);
    WindowKeyDown(win, chord.vk, chord.shift, chord.ctrl, chord.alt,
                  chord.platform, chord.function);
    if (ch) {
        WindowChar(win, ch, false, false);
    }
}

void TestSimulateKeystrokes(Window* win, const char* keystrokes) {
    if (!win || !keystrokes) {
        return;
    }
    const char* p = keystrokes;
    while (*p) {
        while (*p == ' ') {
            p++;
        }
        const char* start = p;
        while (*p && *p != ' ') {
            p++;
        }
        if (p > start) {
            PressKeystroke(win, Str(start, (int)(p - start)));
            TestFlushEffects(win->app);
        }
    }
    TestRunUntilParked(win->app);
}

void TestSimulateInput(Window* win, Str text) {
    if (!win) {
        return;
    }
    int i = 0;
    while (i < len(text)) {
        uint32_t cp = 0;
        int step = Utf8At(text, i, &cp);
        if (step <= 0) {
            break;
        }
        Str one = Str(text.s + i, step);
        i += step;
        if (cp < 0x80 && cp > ' ' && cp != 0x7f) {
            PressKeystroke(win, one);
        } else if (cp == ' ') {
            PressKeystroke(win, StrL("space"));
        } else {
            WindowChar(win, cp, false, false);
        }
        TestFlushEffects(win->app);
    }
    TestRunUntilParked(win->app);
}

// ─── mouse ────────────────────────────────────────────────────────────────

static void Simulate(Window* win, const PlatformInput& input) {
    if (!win) {
        return;
    }
    WindowDispatchInput(win, &input);
    TestFlushEffects(win->app);
    TestRunUntilParked(win->app);
}

void TestSimulateMouseMove(Window* win, Point position, bool pressed,
                           MouseButton button, Modifiers modifiers) {
    Simulate(win, InputMouseMove(position.x, position.y, pressed, button,
                                 modifiers));
}

void TestSimulateMouseDown(Window* win, Point position, MouseButton button,
                           Modifiers modifiers, int clickCount) {
    Simulate(win, InputMouseDown(button, position.x, position.y, modifiers,
                                 clickCount, false));
}

void TestSimulateMouseUp(Window* win, Point position, MouseButton button,
                         Modifiers modifiers, int clickCount) {
    Simulate(win, InputMouseUp(button, position.x, position.y, modifiers,
                               clickCount));
}

void TestSimulateScrollWheel(Window* win, Point position, Point delta,
                             Modifiers modifiers) {
    Simulate(win, InputScrollWheel(position.x, position.y, delta.x, delta.y,
                                   true, modifiers, TouchPhase::Moved));
}

void TestSimulatePinch(Window* win, Point position, float delta,
                       TouchPhase phase, Modifiers modifiers) {
    Simulate(win, InputPinch(position.x, position.y, delta, modifiers, phase));
}

void TestSimulateGesture(Window* win, const GestureEvent& ev) {
    Simulate(win, InputGesture(ev));
}

void TestSimulateTouch(Window* win, const TouchEvent& ev) {
    Simulate(win, InputTouch(ev));
}

void TestSimulateClick(Window* win, Point position, Modifiers modifiers) {
    TestSimulateMouseDown(win, position, MouseButton::Left, modifiers);
    TestSimulateMouseUp(win, position, MouseButton::Left, modifiers);
}

void TestSimulateModifiersChange(Window* win, Modifiers modifiers) {
    if (!win) {
        return;
    }
    WindowModifiersChanged(win, modifiers);
    TestFlushEffects(win->app);
    TestRunUntilParked(win->app);
}

// ─── actions, clipboard, focus ────────────────────────────────────────────

void TestDispatchInputRaw(Window* win, const PlatformInput& input) {
    if (!win) {
        return;
    }
    WindowDispatchInput(win, &input);
}

bool TestDispatchAction(Window* win, uint32_t action, int64_t arg) {
    if (!win || !action) {
        return false;
    }
    bool taken = false;
    // The focused field's own handlers are the innermost on the chain, as
    // they are for a keystroke bound to the action (WindowKeyDown).
    if (win->input && win->input->focused) {
        InputAction act = InputActionOf(action, arg);
        if (act != InputAction::None && act != InputAction::Undo &&
            act != InputAction::Redo) {
            bool shift = act == InputAction::Enter && InputEnterShift(arg);
            bool secondary =
                act == InputAction::Enter && InputEnterSecondary(arg);
            taken =
                InputPerform(win->input, win->app, win, act, shift, secondary);
        }
    }
    if (!taken) {
        taken = WindowDispatchAction(win, action, arg);
    }
    TestFlushEffects(win->app);
    TestRunUntilParked(win->app);
    return taken;
}

void TestWriteToClipboard(Str text) {
    TestPlatformClipboardWrite(text);
}

Str TestReadFromClipboard(Arena* a) {
    ClipboardItem item;
    if (!TestPlatformClipboardRead(a, &item)) {
        return {};
    }
    return item.text;
}

void TestFocus(Window* win, FocusHandle handle) {
    if (!win) {
        return;
    }
    FocusHandleFocus(win, handle);
    AppInvalidate(win);
    TestFlushEffects(win->app);
}

} // namespace gpui
