/* The window-level overlay host — ported from crates/shell/src/root.rs.
 *
 * Upstream's `#[gpui::test]`s drive a ShellRoot in a real window. What stands
 * in here is a window struct with no OS window behind it, the root rendered
 * into a frame arena, and the root's own entry points — the same calls the
 * script bindings make. The tests that need input through a laid-out frame --
 * the two background presses and Escape on the stack -- open a test-platform
 * window instead. The toast clock is driven through ShellRootAdvanceToasts
 * where Rust advances the executor's clock. */

#include "Test.h"

namespace {

struct RootTestContent {
    static El* Render(RootTestContent*, Ctx* cx) { return Div(cx->a); }
};

// shell_root(cx): a window whose first view is a ShellRoot around plain
// content, rendered once so the window knows its root.
struct RootFixture {
    App app;
    Window window;
    Arena* frame = nullptr;
    Entity<ShellRoot> root = {};
    Ctx cx = {};

    RootFixture() {
        window.app = &app;
        BaseInit(&app);
        frame = ArenaNew();
        window.frameArena = frame;
        root = ShellRoot::New(&app, EntityNew<RootTestContent>(&app).id);
        window.root = root.id;
        cx = {&app, &window, frame, root.id};
        Draw();
    }

    ~RootFixture() {
        EntityDropAll(&app);
        ArenaDelete(frame);
        AppGlobalClear(&app);
    }

    El* Draw() {
        frame->Reset();
        return EntityRender(&app, &window, frame, root.id);
    }

    // view(cx): a fresh piece of content for an overlay.
    EntityId View() { return EntityNew<RootTestContent>(&app).id; }

    // A focus handle the window can restore to, as a frame's FocusCollect
    // would have left it, focused.
    FocusHandle FocusSomething() {
        FocusHandle handle = FocusHandleNew(&app);
        FocusRect rect;
        rect.id = handle.id;
        VecAppend(window.focusEls, rect);
        FocusHandleFocus(&window, handle);
        return handle;
    }

    ShellRoot* State() { return root.Get(&app); }
};

} // namespace

// root.rs Field: a focusable box in the top-left corner; everything else in
// the window is background that wants nothing.
struct RootFieldContent {
    FocusHandle handle = {};

    static El* Render(RootFieldContent* self, Ctx* cx) {
        if (!self->handle.IsValid()) self->handle = FocusHandleNew(cx->app);
        return Div(cx->a)->SizeFull()->Child(Div(cx->a)
                                                 ->PathClick(StrL("field"))
                                                 ->TrackFocus(self->handle)
                                                 ->FocusOnPress()
                                                 ->W(100)
                                                 ->H(50));
    }
};

// shell_root_with_field / shell_root: a test-platform window whose first
// view is a ShellRoot around `content`.
struct RootWindow {
    App* app = nullptr;
    Window* win = nullptr;
    Entity<ShellRoot> root = {};
    EntityId content = {};

    explicit RootWindow(bool field) {
        app = TestAppNew();
        BaseInit(app);
        content = field ? EntityNew<RootFieldContent>(app).id
                        : EntityNew<RootTestContent>(app).id;
        root = ShellRoot::New(app, content);
        win = TestWindowOpen(app, root, 800, 600);
        TestDraw(win);
    }
    ~RootWindow() { TestAppFree(app); }

    FocusHandle Field() {
        RootFieldContent* f = Entity<RootFieldContent>{content}.Get(app);
        return f ? f->handle : FocusHandle{};
    }
    Ctx Cx() { return Ctx{app, win, win->frameArena, root.id}; }
};

// root.rs a_press_on_the_background_clears_the_keyboard.
static void APressOnTheBackgroundClearsTheKeyboard() {
    RootWindow w(true);
    FocusHandle field = w.Field();
    FocusHandleFocus(w.win, field);
    TestDraw(w.win);
    utassert(FocusHandleIsFocused(w.win, field));
    // Well clear of the field, on nothing that tracks focus.
    TestSimulateClick(w.win, {400, 400});
    // "a press on the background must not leave a caret blinking in a field
    // the pointer has left"
    utassert(!FocusHandleIsFocused(w.win, field));
}

// root.rs a_press_on_a_focusable_element_does_not_clear_it.
static void APressOnAFocusableElementDoesNotClearIt() {
    RootWindow w(true);
    FocusHandle field = w.Field();
    // Pressing the field focuses it, and pressing it again while it is
    // already focused must not blur and refocus it.
    TestSimulateClick(w.win, {10, 10});
    utassert(FocusHandleIsFocused(w.win, field));
    TestSimulateClick(w.win, {20, 20});
    // "the root must leave focus alone when the press landed on something
    // that took it"
    utassert(FocusHandleIsFocused(w.win, field));
}

// root.rs escape_closes_only_the_topmost_dialog.
static void EscapeClosesOnlyTheTopmostDialog() {
    RootWindow w(false);
    Ctx cx = w.Cx();
    EntityId first = EntityNew<RootTestContent>(w.app).id;
    EntityId second = EntityNew<RootTestContent>(w.app).id;
    ShellRootOpenDialogView(&cx, first);
    ShellRootOpenDialogView(&cx, second);
    TestDraw(w.win);
    TestSimulateKeystrokes(w.win, "escape");
    utassert(ShellRootDialogCount(&cx) == 1);
    utassert(ShellRootTopmostDialog(&cx) == first);
}

// root.rs a_dialog_that_refuses_escape_stays_open.
static void ADialogThatRefusesEscapeStaysOpen() {
    RootWindow w(false);
    Ctx cx = w.Cx();
    EntityId content = EntityNew<RootTestContent>(w.app).id;
    ShellRootOpenDialogView(&cx, content,
                            DialogOptions{}.EscapeDismissable(false));
    TestDraw(w.win);
    TestSimulateKeystrokes(w.win, "escape");
    utassert(ShellRootDialogCount(&cx) == 1);
}

// Two tooltip triggers: one a script drew, whose tooltip is the shell
// root's, and one any other view drew, whose tooltip is the window's.
struct RootTipContent {
    static El* Render(RootTipContent*, Ctx* cx) {
        El* script = Div(cx->a)
                         ->PathClick(StrL("script-tip"))
                         ->W(100)
                         ->H(40)
                         ->Tip(StrL("from a script"));
        script->rootTooltip = true;
        El* other = Div(cx->a)
                        ->PathClick(StrL("other-tip"))
                        ->W(100)
                        ->H(40)
                        ->Tip(StrL("from elsewhere"));
        return Div(cx->a)->SizeFull()->Child(script)->Child(other);
    }
};

// ShellRoot::tooltip_overlay: a script's tooltip shows in the root's own
// layer, with its look, and any other tooltip in the window's.
static void AScriptTooltipShowsInTheRootsOwnLayer() {
    App* app = TestAppNew();
    BaseInit(app);
    Entity<ShellRoot> root =
        ShellRoot::New(app, EntityNew<RootTipContent>(app).id);
    Window* win = TestWindowOpen(app, root, 800, 600);
    TestDraw(win);
    ShellRoot* shell = root.Get(app);
    utassert(shell && win->rootTooltip == shell->tooltipOverlay);

    TestSimulateMouseMove(win, {20, 20});
    TestAdvanceClock(app, kTooltipShowDelayMs + 50);
    const TooltipOverlay* showing = TooltipShowing(win);
    utassert(showing && showing->hasContent &&
             base::StrEq(showing->content.text, StrL("from a script")));
    utassert(showing == EntityGet(app, shell->tooltipOverlay));

    TestSimulateMouseMove(win, {20, 60});
    TestAdvanceClock(app, kTooltipShowDelayMs + 50);
    showing = TooltipShowing(win);
    utassert(showing && showing->hasContent &&
             base::StrEq(showing->content.text, StrL("from elsewhere")));
    utassert(showing == EntityGet(app, win->tooltip));
    TestAppFree(app);
}

static void ClosingTheTopDialogLeavesTheOneBelow() {
    RootFixture f;
    EntityId first = f.View();
    EntityId second = f.View();
    utassert(ShellRootOpenDialogView(&f.cx, first) == 1);
    utassert(ShellRootOpenDialogView(&f.cx, second) == 2);
    utassert(ShellRootDialogCount(&f.cx) == 2);

    utassert(ShellRootCloseDialog(&f.cx));
    utassert(ShellRootDialogCount(&f.cx) == 1);
    utassert(ShellRootTopmostDialog(&f.cx) == first);
    // The closed dialog's content went with it.
    utassert(EntityGet(&f.app, second) == nullptr);

    // The stack empties one dialog per close, and reports when it is done.
    utassert(ShellRootCloseDialog(&f.cx));
    utassert(!ShellRootCloseDialog(&f.cx));
}

static void ClosingADialogRestoresThePreviousFocus() {
    RootFixture f;
    FocusHandle before = f.FocusSomething();
    ShellRootOpenDialogView(&f.cx, f.View());
    utassert(WindowFocused(&f.window) != before);

    ShellRootCloseDialog(&f.cx);
    utassert(WindowFocused(&f.window) == before);
}

static void ANestedDialogRestoresFocusToTheOneBelow() {
    RootFixture f;
    ShellRootOpenDialogView(&f.cx, f.View());
    FocusHandle outer = WindowFocused(&f.window);
    // The first dialog's own handle is a place focus can return to once its
    // surface has been drawn.
    FocusRect rect;
    rect.id = outer.id;
    VecAppend(f.window.focusEls, rect);

    ShellRootOpenDialogView(&f.cx, f.View());
    ShellRootCloseDialog(&f.cx);
    utassert(WindowFocused(&f.window) == outer);
}

static void ClosingAllDialogsRestoresTheFocusTheStackStartedFrom() {
    RootFixture f;
    FocusHandle before = f.FocusSomething();
    ShellRootOpenDialogView(&f.cx, f.View());
    ShellRootOpenDialogView(&f.cx, f.View());
    utassert(ShellRootCloseAllDialogs(&f.cx) == 2);

    utassert(ShellRootDialogCount(&f.cx) == 0);
    utassert(WindowFocused(&f.window) == before);
}

static void ASheetIsReplacedRatherThanStacked() {
    RootFixture f;
    FocusHandle before = f.FocusSomething();
    EntityId first = f.View();
    EntityId second = f.View();
    utassert(ShellRootOpenSheetView(&f.cx, first, Placement::Right));
    utassert(ShellRootOpenSheetView(&f.cx, second, Placement::Left));
    utassert(ShellRootSheet(&f.cx) == second);
    utassert(EntityGet(&f.app, first) == nullptr);

    // The replacement inherited the first sheet's restore target, so one
    // close returns to the window rather than to the sheet it replaced.
    utassert(ShellRootCloseSheet(&f.cx));
    utassert(WindowFocused(&f.window) == before);
    utassert(!ShellRootCloseSheet(&f.cx));
}

// Every layer painting at once is the case the stacking order exists for.
static void EveryLayerDrawsTogether() {
    RootFixture f;
    ShellRootOpenSheetView(&f.cx, f.View(), Placement::Right);
    ShellRootOpenDialogView(&f.cx, f.View());
    ShellRootOpenDialogView(&f.cx, f.View());
    ToastRequest saved;
    saved.title = StrL("Saved");
    utassert(ShellRootPushToast(&f.cx, saved));

    El* root = f.Draw();
    utassert(root != nullptr);
    utassert(ShellRootDialogCount(&f.cx) == 2);
    utassert(ShellRootSheet(&f.cx).IsValid());
    utassert(ShellRootToastCount(&f.cx) == 1);
    // Back to front: the selection layer, the content, the sheet, the two
    // dialogs and the toast stack — the overlays deferred, the dialogs over
    // the sheet and the toasts over every dialog.
    El* children[8] = {};
    int count = 0;
    for (El* c = root ? root->first : nullptr; c && count < 8; c = c->next)
        children[count++] = c;
    utassert(count == 6);
    if (count == 6) {
        utassert(children[2]->style.deferred);
        utassert(children[3]->style.deferred &&
                 children[3]->style.zIndex == 10 &&
                 children[3]->style.deferredLayer == kPaintLayerDialog);
        utassert(children[4]->style.deferred &&
                 children[4]->style.zIndex == 10 &&
                 children[4]->style.deferredLayer == kPaintLayerDialog + 1);
        utassert(children[5]->style.deferred &&
                 children[5]->style.deferredLayer > children[4]
                                                        ->style.deferredLayer);
    }
}

static void ADismissedToastIsUnmountedOnceItsExitCompletes() {
    RootFixture f;
    ToastRequest saved;
    saved.title = StrL("Saved");
    saved.hasId = true;
    saved.id = StrL("saved");
    utassert(ShellRootPushToast(&f.cx, saved));
    utassert(ShellRootToastCount(&f.cx) == 1);

    utassert(ShellRootRemoveToast(&f.cx, StrL("saved")));
    // Still mounted: dismissal starts the exit transition.
    utassert(ShellRootToastCount(&f.cx) == 1);

    ShellRootAdvanceToasts(&f.cx, ShellRootNowMs() + 1000);
    utassert(ShellRootToastCount(&f.cx) == 0);
    // Nothing left to retire, so the clock is off.
    utassert(f.State() && f.State()->toastTimer == 0);
}

// a_toast_retires_itself_when_its_timeout_elapses, and its twin for a window
// in the background: the clock does not care whether the window is active.
static void AToastRetiresItselfWhenItsTimeoutElapses() {
    RootFixture f;
    ToastRequest saved;
    saved.title = StrL("Saved");
    saved.timeoutMs = 1000;
    utassert(ShellRootPushToast(&f.cx, saved));
    utassert(f.State() && f.State()->toastTimer != 0);
    int64_t now = ShellRootNowMs();
    // Entering, then present, then past its timeout, then gone.
    ShellRootAdvanceToasts(&f.cx, now + 500);
    ShellRootAdvanceToasts(&f.cx, now + 1600);
    ShellRootAdvanceToasts(&f.cx, now + 2000);
    utassert(ShellRootToastCount(&f.cx) == 0);
}

// root.rs the_toast_clock_runs_only_while_a_toast_is_mounted.
static void TheToastClockRunsOnlyWhileAToastIsMounted() {
    RootWindow w(false);
    Ctx cx = w.Cx();
    TestAdvanceClock(w.app, 1000);
    int idleTimers = len(w.win->timers);
    utassert(!ShellRootToastClockRunning(&cx));

    ToastRequest toast;
    toast.title = StrL("Saved");
    toast.timeoutMs = 1000;
    utassert(ShellRootPushToast(&cx, toast));
    toast.title = StrL("Copied");
    utassert(ShellRootPushToast(&cx, toast));
    utassert(ShellRootToastClockRunning(&cx));
    utassert(len(w.win->timers) == idleTimers + 1);

    TestAdvanceClock(w.app, 3000);
    utassert(ShellRootToastCount(&cx) == 0);
    utassert(!ShellRootToastClockRunning(&cx));
    utassert(len(w.win->timers) == idleTimers);
    TestAdvanceClock(w.app, 10000);
    utassert(!ShellRootToastClockRunning(&cx));
    utassert(len(w.win->timers) == idleTimers);

    toast.title = StrL("Again");
    utassert(ShellRootPushToast(&cx, toast));
    utassert(ShellRootToastClockRunning(&cx));
}

static void APersistentToastStaysUntilDismissed() {
    RootFixture f;
    ToastRequest saved;
    saved.title = StrL("Saved");
    saved.hasTimeout = false;
    utassert(ShellRootPushToast(&f.cx, saved));
    int64_t now = ShellRootNowMs();
    ShellRootAdvanceToasts(&f.cx, now + 500);
    ShellRootAdvanceToasts(&f.cx, now + 60000);
    utassert(ShellRootToastCount(&f.cx) == 1);
    ShellRootClearToasts(&f.cx);
    ShellRootAdvanceToasts(&f.cx, now + 61000);
    utassert(ShellRootToastCount(&f.cx) == 0);
}

static void PushingTheSameToastIdReplacesIt() {
    RootFixture f;
    for (int i = 0; i < 3; i++) {
        ToastRequest saved;
        saved.title = StrL("Saved");
        saved.hasId = true;
        saved.id = StrL("saved");
        utassert(ShellRootPushToast(&f.cx, saved));
    }
    utassert(ShellRootToastCount(&f.cx) == 1);
}

static void ToastsPushedWithoutAnIdStack() {
    RootFixture f;
    for (int i = 0; i < 3; i++) {
        ToastRequest saved;
        saved.title = StrL("Saved");
        utassert(ShellRootPushToast(&f.cx, saved));
    }
    utassert(ShellRootToastCount(&f.cx) == 3);
}

static void ScriptFacingNamesRoundTrip() {
    const ToastLevel levels[] = {ToastLevel::Info, ToastLevel::Success,
                                 ToastLevel::Warning, ToastLevel::Error};
    for (ToastLevel level : levels) {
        ToastLevel parsed = ToastLevel::Info;
        utassert(ToastLevelFromName(Str(ToastLevelName(level)), &parsed));
        utassert(parsed == level);
    }
    ToastLevel fatal = ToastLevel::Info;
    utassert(!ToastLevelFromName(StrL("fatal"), &fatal));
}

// toast_request_builder_keeps_every_field: the request is a plain struct
// here, so what is left to pin is the default timeout.
static void AToastRequestDefaultsToTheStandardTimeout() {
    ToastRequest toast;
    utassert(toast.hasTimeout && toast.timeoutMs == kToastDefaultTimeoutMs);
    static_assert(kToastDefaultTimeoutMs == 5000,
                  "ToastRequest::DEFAULT_TIMEOUT");
    utassert(toast.level == ToastLevel::Info && !toast.hasId);
}

static void DialogOptionsDefaultToDismissable() {
    DialogOptions options;
    utassert(options.escapeDismissable && options.backdropDismissable);
    options.EscapeDismissable(false).BackdropDismissable(false);
    utassert(!options.escapeDismissable && !options.backdropDismissable);
}

// The bare runtime's window has no Root around the ShellRoot, and the root
// draws its own surface: the semantic background, not a component library's.
static void TheRootReadsOnlyBaseTokens() {
    RootFixture f;
    BaseTheme theme;
    theme.tokens.colors.background = Rgba8(1, 2, 3, 255);
    BaseThemeSet(&f.app, theme);
    El* root = f.Draw();
    utassert(root && root->style.bg.color.r == 1 &&
             root->style.bg.color.g == 2 && root->style.bg.color.b == 3);
}

struct FittedShellContent {
    static El* Render(FittedShellContent*, Ctx* cx) {
        return Div(cx->a)->W(120)->H(40);
    }
};

struct FittedShellHost {
    Entity<ShellRoot> root;
    Bounds below;
    static El* Render(FittedShellHost* self, Ctx* cx) {
        El* marker = Div(cx->a)->W(10)->H(10)->Shrink0();
        marker->boundsOut = &self->below;
        return Div(cx->a)
            ->FlexCol()
            ->W(400)
            ->H(300)
            ->Child(EntityRender(cx->app, cx->win, cx->a, self->root.id))
            ->Child(marker);
    }
};

// root.rs a_fitted_root_takes_its_contents_size.
static void AFittedRootTakesItsContentsSize() {
    App* app = TestAppNew();
    BaseInit(app);
    Entity<FittedShellHost> host = EntityNew<FittedShellHost>(app);
    FittedShellHost* self = host.Get(app);
    self->root = ShellRoot::New(app, EntityNew<FittedShellContent>(app).id);
    Window* win = TestWindowOpen(app, host, 400, 300);
    utassertnear(self->below.y, 290.f);
    Ctx cx = {app, win, win->frameArena, self->root.id};
    ShellRoot* root = self->root.Get(app);
    root->SetFitContent(true, &cx);
    TestRunUntilParked(app);
    utassert(root->FitsContent());
    utassertnear(self->below.y, 40.f);
    TestAppFree(app);
}

void TestShellRoot() {
    TestSuite("shell_root");
    AFittedRootTakesItsContentsSize();
    APressOnTheBackgroundClearsTheKeyboard();
    APressOnAFocusableElementDoesNotClearIt();
    EscapeClosesOnlyTheTopmostDialog();
    ADialogThatRefusesEscapeStaysOpen();
    AScriptTooltipShowsInTheRootsOwnLayer();
    ClosingTheTopDialogLeavesTheOneBelow();
    ClosingADialogRestoresThePreviousFocus();
    ANestedDialogRestoresFocusToTheOneBelow();
    ClosingAllDialogsRestoresTheFocusTheStackStartedFrom();
    ASheetIsReplacedRatherThanStacked();
    EveryLayerDrawsTogether();
    ADismissedToastIsUnmountedOnceItsExitCompletes();
    AToastRetiresItselfWhenItsTimeoutElapses();
    TheToastClockRunsOnlyWhileAToastIsMounted();
    APersistentToastStaysUntilDismissed();
    PushingTheSameToastIdReplacesIt();
    ToastsPushedWithoutAnIdStack();
    ScriptFacingNamesRoundTrip();
    AToastRequestDefaultsToTheStandardTimeout();
    DialogOptionsDefaultToDismissable();
    TheRootReadsOnlyBaseTokens();
}
