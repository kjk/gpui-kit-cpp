/* Ported from crates/component/src/root.rs and crates/base/src/root.rs.
 *
 * Base's Root captures the registered plugins once per window, so
 * registering the same plugin twice mounts it once and each window gets an
 * instance of its own; its surface puts every plugin's overlay above the
 * content and lets the plugins decorate it.
 *
 * Root's own rules about the layers over the page: `render_dialog_layer`
 * walks the open dialogs and lets the last one that wants an overlay show it,
 * so a stack of them tints the page once; `render_notification_layer` insets
 * the notifications by the room an open sheet takes on its own edge. */

#include "Test.h"

using namespace gpui::component;

namespace {
int gLayersBuilt = 0;
struct LayerState {
    int id = 0;
};
void* BuildLayer(Window*, App*) {
    LayerState* s = new LayerState();
    s->id = ++gLayersBuilt;
    return s;
}
void DropLayer(void* p) {
    delete (LayerState*)p;
}
El* RenderLayer(void*, Ctx* cx) {
    return Div(cx->a)->Id(StrL("layer"));
}
El* DecorateLayer(void*, El* surface, const gpui::Root*, Ctx* cx) {
    return Div(cx->a)->Id(StrL("decoration"))->Child(surface);
}
const RootPlugin kLayer = {&BuildLayer, &DropLayer,     nullptr,
                           nullptr,     &DecorateLayer, &RenderLayer};

struct Content {
    static El* Render(Content*, Ctx* cx) {
        return Div(cx->a)->Id(StrL("content"));
    }
};
} // namespace

// base root.rs: plugin_registration_is_idempotent_and_state_is_per_window.
static void PluginRegistrationIsIdempotentAndStateIsPerWindow() {
    App app;
    gpui::Root::RegisterPlugin(&app, &kLayer);
    gpui::Root::RegisterPlugin(&app, &kLayer);
    Window* wins[2] = {};
    void* states[2] = {};
    for (int i = 0; i < 2; i++) {
        wins[i] = new Window();
        wins[i]->app = &app;
        Entity<Content> content = EntityNew<Content>(&app);
        Entity<gpui::Root> root = gpui::Root::New(&app, wins[i], content.id);
        wins[i]->root = root.id;
        const gpui::Root* read = gpui::Root::Read(wins[i]);
        utassert(read && read->View() == content.id);
        utassert(read && len(read->plugins) == 1);
        states[i] = read ? read->Plugin(&kLayer) : nullptr;
        utassert(states[i] != nullptr);
    }
    utassert(states[0] != states[1]);
    utassert(((LayerState*)states[0])->id != ((LayerState*)states[1])->id);

    // The surface: content first, the plugin's overlay above it, and the
    // plugin's decoration around the lot.
    Arena* arena = ArenaNew();
    Ctx cx = {&app, wins[0], arena, {}};
    El* surface = gpui::Root::Render(gpui::Root::Read(wins[0]), &cx);
    utassert(surface && base::StrEq(surface->id, StrL("decoration")));

    for (int i = 0; i < 2; i++) {
        WindowKeyedFree(wins[i]);
        delete wins[i];
    }
    ArenaDelete(arena);
    EntityDropAll(&app);
}

static El* FindRootId(El* e, Str id) {
    if (!e) {
        return nullptr;
    }
    if (e->id.s && base::StrEq(e->id, id)) {
        return e;
    }
    for (El* c = e->first; c; c = c->next) {
        if (El* found = FindRootId(c, id)) {
            return found;
        }
    }
    return nullptr;
}

// base root.rs render: the surface is `div().id("root")`, and component
// root.rs WindowState::prepare sets the window's rem size from the theme
// before anything is built.
static void TheSurfaceIsRootAndTheRemSizeIsTheThemes() {
    App app;
    component::Init(&app);
    ThemeSetFontSize(&app, 18);
    Window* win = new Window();
    win->app = &app;
    Entity<Content> content = EntityNew<Content>(&app);
    Entity<gpui::Root> root = gpui::Root::New(&app, win, content.id);
    win->root = root.id;
    utassert(WindowRemSize(win) == 16.f);
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    El* surface = gpui::Root::Render(root.Get(&app), &cx);
    El* rootEl = FindRootId(surface, StrL("root"));
    utassert(rootEl && FindRootId(rootEl, StrL("content")));
    utassert(WindowRemSize(win) == 18.f);
    ArenaDelete(arena);
    EntityDropAll(&app);
    WindowKeyedFree(win);
    delete win;
    AppGlobalClear(&app);
}

static void TheLastDialogThatWantsAnOverlayShowsIt() {
    const bool three[] = {true, false, true};
    utassert(RootDialogOverlayIndex(three, 3) == 2);
    // Only the first asked, so the overlay is under the first.
    const bool first[] = {true, false, false};
    utassert(RootDialogOverlayIndex(first, 3) == 0);
    // None of them asked, and none is shown.
    const bool none[] = {false, false};
    utassert(RootDialogOverlayIndex(none, 2) == -1);
    utassert(RootDialogOverlayIndex(nullptr, 0) == -1);
    // Closing the top hands the dim back to the dialog that is still open.
    const bool stacked[] = {true, true};
    const bool topLeaving[] = {false, true};
    utassert(RootDialogOverlayIndex(stacked, topLeaving, 2) == 0);
    // With nothing still open, the newest leaving dialog keeps the dim.
    const bool bothLeaving[] = {true, true};
    utassert(RootDialogOverlayIndex(stacked, bothLeaving, 2) == 1);
}

static void AnOpenSheetPushesTheNotificationsIn() {
    Edges e = RootNotificationInsets(true, SheetPlacement::Right, 350);
    utassertnear(e.right, 350.f);
    utassertnear(e.left, 0.f);
    utassertnear(e.top, 0.f);
    utassertnear(e.bottom, 0.f);

    e = RootNotificationInsets(true, SheetPlacement::Left, 350);
    utassertnear(e.left, 350.f);
    e = RootNotificationInsets(true, SheetPlacement::Top, 200);
    utassertnear(e.top, 200.f);
    e = RootNotificationInsets(true, SheetPlacement::Bottom, 200);
    utassertnear(e.bottom, 200.f);

    // With no sheet open they fill the window.
    e = RootNotificationInsets(false, SheetPlacement::Right, 350);
    utassertnear(e.right, 0.f);
    utassertnear(e.HorizontalAxisSum(), 0.f);
    utassertnear(e.VerticalAxisSum(), 0.f);
}

struct RootBottomBarView {
    Bounds bar;

    static El* Render(RootBottomBarView* self, Ctx* cx) {
        return Div(cx->a)
            ->FlexCol()
            ->SizeFull()
            ->Child(Div(cx->a)->Flex1())
            ->Child(
                Div(cx->a)->H(40)->W(kFill)->FlexNone()->BoundsOut(&self->bar));
    }
};

// Base and Component root.rs: size_full_view_fills_window_height.
static void SizeFullViewFillsWindowHeight(bool themed) {
    App* app = TestAppNew();
    if (themed) {
        component::Init(app);
    }
    auto view = EntityNew<RootBottomBarView>(app);
    Window* win = TestWindowOpen(app, view, 800, 600, 1);
    win->root = gpui::Root::New(app, win, view.id).id;
    TestDraw(win);
    Bounds bar = view.Get(app)->bar;
    utassertnear(bar.h, 40.f);
    utassertnear(bar.Bottom(), 600.f);
    TestAppFree(app);
}

struct RootTraversalView {
    bool showMiddle = true;
    FocusHandle stops[3];

    static El* Render(RootTraversalView* self, Ctx* cx) {
        El* row = Div(cx->a)->FlexRow();
        const char* names[] = {"First", "Middle", "Last"};
        for (int i = 0; i < 3; i++) {
            if (i == 1 && !self->showMiddle) continue;
            row->Child(component::Button::New(cx, Str(names[i]))
                           ->Label(Str(names[i]))
                           ->TrackFocus(self->stops[i])
                           ->IntoEl());
        }
        return row;
    }
};

// kit/tests/integration/root_focus.rs: a blank window accepts either Tab
// direction, including after a focused control is removed.
static void UnfocusedRootTabsStartAtTheWindowEdge() {
    for (bool backward : {false, true}) {
        App* app = TestAppNew();
        component::Init(app);
        auto content = EntityNew<RootTraversalView>(app);
        auto* view = content.Get(app);
        for (auto& stop : view->stops) stop = FocusHandleNew(app);
        Window* win = TestWindowOpen(app, content, 400, 200, 1);
        win->root = gpui::Root::New(app, win, content.id).id;
        TestDraw(win);
        utassert(win->focusId == 0);
        TestSimulateKeystrokes(win, "ctrl-tab");
        utassert(win->focusId == 0);
        TestSimulateKeystrokes(win, backward ? "shift-tab" : "tab");
        utassert(FocusHandleIsFocused(win, view->stops[backward ? 2 : 0]));
        TestSimulateKeystrokes(win, backward ? "shift-tab" : "tab");
        utassert(FocusHandleIsFocused(win, view->stops[1]));
        view->showMiddle = false;
        Ctx cx = {app, win, win->frameArena, content.id};
        Notify(&cx);
        TestDraw(win);
        utassert(win->focusId == 0);
        TestSimulateKeystrokes(win, "tab");
        utassert(FocusHandleIsFocused(win, view->stops[0]));
        TestAppFree(app);
    }
}

struct RootInspectorTarget {
    static El* Render(RootInspectorTarget*, Ctx* cx) {
        return Div(cx->a)->PathClick(StrL("pick-target"))->SizeFull();
    }
};

// component/root.rs inspector_picks_content_below_idle_layers.
static void InspectorPicksContentBelowIdleLayers() {
    App* app = TestAppNew();
    component::Init(app);
    const RootPlugin idleLayer = {
        .render =
            [](void*, Ctx* cx) {
                return Div(cx->a)->PathClick(StrL("idle-layer"))->SizeFull();
            },
        .hasOpenLayers = [](void*, Ctx*) { return false; },
    };
    gpui::Root::RegisterPlugin(app, &idleLayer);
    auto content = EntityNew<RootInspectorTarget>(app);
    Window* win = TestWindowOpen(app, content, 800, 600, 1);
    win->root = gpui::Root::New(app, win, content.id).id;
    TestDraw(win);

    WindowToggleInspector(win);
    TestSimulateMouseMove(win, {100, 310});
    TestDraw(win);
    utassert(win->paint.pickHit);
    utassert(StrEq(win->paint.pick.elId, StrL("pick-target")));
    TestSimulateClick(win, {100, 310});
    utassert(win->inspector.hasPick);
    utassert(StrEq(win->inspector.pick.elId, StrL("pick-target")));
    TestAppFree(app);
}

struct RootDialogFocusHost {
    FocusHandle focus;

    static El* Render(RootDialogFocusHost* self, Ctx* cx) {
        return Div(cx->a)->SizeFull()->TrackFocus(self->focus);
    }
};

struct RootDialogFocusPane {
    FocusHandle focus;

    static El* Render(RootDialogFocusPane* self, Ctx* cx) {
        return component::Dialog::New(cx)
            ->Open(true)
            ->Entrance(DialogEntrance::Fade)
            ->Title(StrL("Dialog"))
            ->Body(Div(cx->a)->W(64)->H(28)->TrackFocus(self->focus))
            ->IntoEl(WindowSize(cx->win));
    }
};

struct RootDialogStack {
    App* app;
    Window* win;
    Ctx cx;
    FocusHandle base;
    FocusHandle top;
    DialogId lower;
    DialogId upper;
};

static RootDialogStack OpenRootDialogStack(bool animate) {
    App* app = TestAppNew();
    component::Init(app);
    MotionSetReduced(false, app);
    ThemeUpdate(app, [animate](Theme* theme) {
        theme->motion.durationNormalMs = animate ? 180.f : 0.f;
    });
    auto content = EntityNew<RootDialogFocusHost>(app);
    FocusHandle base = FocusHandleNew(app);
    content.Get(app)->focus = base;
    Window* win = WindowAlloc(app, WinOpts{});
    win->paint.dpi = 96;
    win->paint.viewW = 800;
    win->paint.viewH = 600;
    win->root = gpui::Root::New(app, win, content.id).id;
    TestDraw(win);
    TestFocus(win, base);

    Ctx cx = {app, win, nullptr, content.id};
    auto lower = EntityNew<RootDialogFocusPane>(app);
    FocusHandle lowerFocus = FocusHandleNew(app);
    lower.Get(app)->focus = lowerFocus;
    DialogId lowerId = WindowOpenDialog(&cx, lower);
    utassert(lowerId.IsValid() && WindowOpenDialog(&cx, lower) == lowerId);
    TestDraw(win);
    TestAdvanceClock(app, 1000);
    TestFocus(win, lowerFocus);

    auto upper = EntityNew<RootDialogFocusPane>(app);
    FocusHandle upperFocus = FocusHandleNew(app);
    upper.Get(app)->focus = upperFocus;
    DialogId upperId = WindowOpenAlertDialog(&cx, upper);
    utassert(upperId.IsValid() && upperId != lowerId);
    TestDraw(win);
    TestAdvanceClock(app, 1000);
    TestFocus(win, upperFocus);
    return {app, win, cx, base, upperFocus, lowerId, upperId};
}

// root.rs closing_a_buried_dialog_keeps_focus_above_it.
static void ClosingABuriedDialogKeepsFocusAboveIt() {
    RootDialogStack stack = OpenRootDialogStack(false);
    utassert(WindowDialogCount(&stack.cx) == 2);
    utassert(FocusHandleIsFocused(stack.win, stack.top));

    WindowCloseDialogById(&stack.cx, stack.lower);
    TestDraw(stack.win);
    utassert(WindowDialogCount(&stack.cx) == 1);
    utassert(FocusHandleIsFocused(stack.win, stack.top));

    WindowCloseDialogById(&stack.cx, stack.lower);
    utassert(WindowDialogCount(&stack.cx) == 1);
    utassert(FocusHandleIsFocused(stack.win, stack.top));

    WindowCloseDialogById(&stack.cx, stack.upper);
    TestDraw(stack.win);
    utassert(WindowDialogCount(&stack.cx) == 0);
    utassert(FocusHandleIsFocused(stack.win, stack.base));
    TestAppFree(stack.app);
}

// root.rs active_dialog_is_the_top_one_even_if_the_lower_one_has_focus.
static void ActiveDialogIsTheTopOneEvenIfAnotherHasFocus() {
    RootDialogStack stack = OpenRootDialogStack(false);
    utassert(WindowActiveDialog(&stack.cx) == stack.upper);
    FocusHandleFocus(stack.win, stack.base);
    utassert(WindowActiveDialog(&stack.cx) == stack.upper);
    WindowCloseDialog(&stack.cx);
    utassert(WindowActiveDialog(&stack.cx) == stack.lower);
    WindowCloseDialog(&stack.cx);
    utassert(!WindowActiveDialog(&stack.cx).IsValid());
    TestAppFree(stack.app);
}

// root.rs dialog_ids_are_not_reused_or_shared_between_windows.
static void DialogIdsAreNotReusedOrSharedBetweenWindows() {
    RootDialogStack stack = OpenRootDialogStack(false);
    App* app = stack.app;
    auto content = EntityNew<RootDialogFocusHost>(app);
    content.Get(app)->focus = FocusHandleNew(app);
    Window* win = WindowAlloc(app, WinOpts{});
    win->paint.dpi = 96;
    win->paint.viewW = 800;
    win->paint.viewH = 600;
    win->root = gpui::Root::New(app, win, content.id).id;
    TestDraw(win);
    Ctx cx = {app, win, nullptr, content.id};
    // The first dialog of either window.
    DialogId id = WindowOpenDialog(&cx, EntityNew<RootDialogFocusPane>(app));
    utassert(id != stack.lower);
    WindowCloseDialogById(&cx, stack.lower);
    utassert(WindowActiveDialog(&cx) == id);
    WindowCloseDialog(&cx);

    DialogId next = WindowOpenDialog(&cx, EntityNew<RootDialogFocusPane>(app));
    utassert(next != id);
    WindowCloseDialogById(&cx, id);
    utassert(WindowActiveDialog(&cx) == next);
    TestAppFree(app);
}

// root.rs active_dialog_skips_exiting_dialogs.
static void ActiveDialogSkipsExitingDialogs() {
    RootDialogStack stack = OpenRootDialogStack(true);
    utassert(WindowActiveDialog(&stack.cx) == stack.upper);
    WindowCloseDialog(&stack.cx);
    WindowLayers* layers = WindowLayersOf(stack.win);
    utassert(len(layers->dialogs) == 2 && layers->dialogs[1].closing);
    utassert(WindowActiveDialog(&stack.cx) == stack.lower);
    WindowCloseDialog(&stack.cx);
    utassert(!WindowActiveDialog(&stack.cx).IsValid());
    utassert(!WindowHasActiveDialog(&stack.cx));
    TestAppFree(stack.app);
}

// root.rs a_buried_dialog_plays_its_exit_transition.
static void ABuriedDialogPlaysItsExitTransition() {
    RootDialogStack stack = OpenRootDialogStack(true);
    WindowCloseDialogById(&stack.cx, stack.lower);
    TestDraw(stack.win);
    WindowLayers* layers = WindowLayersOf(stack.win);
    utassert(len(layers->dialogs) == 2);
    if (len(layers->dialogs) == 2) {
        utassert(layers->dialogs[0].closing && !layers->dialogs[1].closing);
    }
    WindowCloseDialogById(&stack.cx, stack.lower);
    utassert(len(layers->dialogs) == 2);
    utassert(FocusHandleIsFocused(stack.win, stack.top));

    TestAdvanceClock(stack.app, 1000);
    TestDraw(stack.win);
    utassert(len(layers->dialogs) == 1);
    utassert(FocusHandleIsFocused(stack.win, stack.top));
    TestAppFree(stack.app);
}

// component/root.rs a_replaced_root_keeps_its_window_state. The new root
// is built before the old one is released. Its window state is its own
// plugin, so releasing the old root must not take the new one's dialogs.
static void AReplacedRootKeepsItsWindowState() {
    App* app = TestAppNew();
    component::Init(app);
    auto first = EntityNew<Content>(app);
    Window* win = TestWindowOpen(app, first, 400, 300, 1);
    EntityId previous = gpui::Root::New(app, win, first.id).id;
    win->root = previous;
    TestDraw(win);

    auto second = EntityNew<Content>(app);
    win->root = gpui::Root::New(app, win, second.id).id;
    EntityDrop(app, previous);
    TestDraw(win);

    Ctx cx = {app, win};
    WindowOpenDialog(&cx, EntityNew<Content>(app));
    TestDraw(win);
    utassert(WindowDialogCount(&cx) == 1);
    TestAppFree(app);
}

void TestRoot() {
    TestSuite("root");
    UnfocusedRootTabsStartAtTheWindowEdge();
    PluginRegistrationIsIdempotentAndStateIsPerWindow();
    TheLastDialogThatWantsAnOverlayShowsIt();
    ClosingABuriedDialogKeepsFocusAboveIt();
    ActiveDialogIsTheTopOneEvenIfAnotherHasFocus();
    DialogIdsAreNotReusedOrSharedBetweenWindows();
    ActiveDialogSkipsExitingDialogs();
    ABuriedDialogPlaysItsExitTransition();
    AnOpenSheetPushesTheNotificationsIn();
    TheSurfaceIsRootAndTheRemSizeIsTheThemes();
    SizeFullViewFillsWindowHeight(false);
    SizeFullViewFillsWindowHeight(true);
    InspectorPicksContentBelowIdleLayers();
    AReplacedRootKeepsItsWindowState();
}
