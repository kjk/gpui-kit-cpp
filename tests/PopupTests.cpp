/* Ported from crates/base/src/popup.rs and crates/component/src/popover.rs.
 *
 * resolved_corner is still public upstream, with its deliberately unusual
 * `origin.y - height` bottom arithmetic; placement itself now goes through
 * anchor_position, the trigger's opposite edge. */

#include "Test.h"

// A trigger at (100, 50), 80 wide and 20 tall.
static const Bounds kTrigger = {100, 50, 80, 20};

static void TheTopAnchorsTakeTheTopEdge() {
    Point p = PopupResolvedCorner(PopupAnchor::TopLeft, kTrigger);
    utassertnear(p.x, 100.f);
    utassertnear(p.y, 50.f);

    p = PopupResolvedCorner(PopupAnchor::TopCenter, kTrigger);
    utassertnear(p.x, 140.f);
    utassertnear(p.y, 50.f);

    p = PopupResolvedCorner(PopupAnchor::TopRight, kTrigger);
    utassertnear(p.x, 180.f);
    utassertnear(p.y, 50.f);
}

static void TheBottomAnchorsMatchUpstreamsSubtractedHeight() {
    Point p = PopupResolvedCorner(PopupAnchor::BottomLeft, kTrigger);
    utassertnear(p.x, 100.f);
    utassertnear(p.y, 30.f);

    p = PopupResolvedCorner(PopupAnchor::BottomCenter, kTrigger);
    utassertnear(p.x, 140.f);
    utassertnear(p.y, 30.f);

    p = PopupResolvedCorner(PopupAnchor::BottomRight, kTrigger);
    utassertnear(p.x, 180.f);
    utassertnear(p.y, 30.f);
}

static void PopupContentUsesThePinnedCornerMarginAndDeferredLayer() {
    Arena* a = ArenaNew();
    PaintCtx ctx = {};
    ctx.viewW = 400;
    ctx.viewH = 300;

    El* root = Div(a)->FlexCol()->W(400)->H(300);
    root->Child(Div(a)->H(100));
    El* trigger = Div(a)->W(80)->H(20);
    El* content = Div(a)->W(30)->H(10);
    PopupPlaceContent(content, PopupAnchor::BottomRight);
    trigger->Child(content);
    root->Child(trigger);

    LayoutEl(&ctx, root, 0, 0, 400, 300, 14, Rgba{});
    utassert(content->style.deferred);
    utassert(content->style.fixed);
    utassertnear(content->style.anchorMargin, kPopupWindowMargin);
    // Trigger is (0, 100, 80, 20). anchor_position puts BottomRight on the
    // trigger's top-right, (80, 100), and the content's BottomRight corner
    // lands there.
    utassertnear(content->x, 50.f);
    utassertnear(content->y, 90.f);
    int priority = kPopupPriority;
    utassert(priority == 100);
    ArenaDelete(a);
}

// A popup built while a dialog layer is current joins that layer. One built
// outside stays on the window popup layer, under every dialog.
static void APopupInsideADialogJoinsThatDialogsLayer() {
    Arena* a = ArenaNew();
    El* inside = Div(a)->W(10)->H(10);
    PushDialogLayer(2);
    PopupPlaceContent(inside, PopupAnchor::BottomRight);
    PopDialogLayer();
    utassert(inside->style.deferredLayer == (uint8_t)DialogHostLayer(2));
    utassert(inside->style.zIndex == kPopupPriority);
    El* outside = Div(a)->W(10)->H(10);
    PopupPlaceContent(outside, PopupAnchor::BottomRight);
    utassert(outside->style.deferredLayer == (uint8_t)kPaintLayerPopup);
    utassert(outside->style.zIndex == kPopupPriority);
    ArenaDelete(a);
}

// popup.rs a_closed_popup_asks_for_no_frame_and_opens_at_once: a closed
// popup notes its trigger and asks for no frame. Opened on a later build,
// the content is a child of that build.
static void AClosedPopupAsksForNoFrameAndOpensAtOnce() {
    App app;
    Window* win = new Window();
    Arena* a = ArenaNew();
    win->app = &app;
    Ctx cx = {&app, win, a, {}};

    Popup* closed = Popup::New(&cx, StrL("popup"), Div(a)->W(100)->H(100));
    El* closedRoot = closed->Content(nullptr)->IntoEl();
    utassert(closedRoot->first != nullptr);
    utassert(closedRoot->first->next == nullptr);
    utassert(!win->animFrame);

    Arena* b = ArenaNew();
    cx.a = b;
    El* content = Div(b)->W(20)->H(20);
    Popup* open = Popup::New(&cx, StrL("popup"), Div(b)->W(100)->H(100));
    El* openRoot = open->Content(content)->IntoEl();
    utassert(openRoot->first != nullptr);
    utassert(openRoot->first->next == content);
    utassert(!win->animFrame);

    WindowKeyedFree(win);
    delete win;
    ArenaDelete(a);
    ArenaDelete(b);
}

// popup.rs popups_extend_beyond_their_window_unless_turned_off.
static void PopupsExtendBeyondTheirWindowUnlessTurnedOff() {
    App app;
    App other;
    utassert(PopupsBeyondWindow(&app));
    SetPopupsBeyondWindow(false, &app);
    utassert(!PopupsBeyondWindow(&app));
    utassert(PopupsBeyondWindow(&other));
    SetPopupsBeyondWindow(true, &app);
    utassert(PopupsBeyondWindow(&app));
    AppGlobalClear(&app);
}

struct PopupPreferenceWindow {
    Bounds content;

    static El* Render(PopupPreferenceWindow* self, Ctx* cx) {
        return Div(cx->a)->SizeFull()->Child(
            Popup::New(cx, StrL("popup"), Div(cx->a)->W(100)->H(100))
                ->Content(Div(cx->a)->W(20)->H(80)->BoundsOut(&self->content))
                ->IntoEl());
    }
};

// popup.rs
// a_popup_stays_in_its_window_when_the_application_turns_extending_off.
static void APopupStaysInItsWindowWhenTheApplicationTurnsExtendingOff() {
    App* app = TestAppNew();
    SetPopupsBeyondWindow(false, app);
    auto view = EntityNew<PopupPreferenceWindow>(app);
    auto otherView = EntityNew<PopupPreferenceWindow>(app);
    Window* win = TestWindowOpen(app, view, 300, 150);
    Window* other = TestWindowOpen(app, otherView, 300, 150);
    TestDraw(win);
    TestDraw(other);
    float clampedTop = 150.f - kPopupWindowMargin - 80.f;
    utassertnear(view.Get(app)->content.y, clampedTop);

    auto invalidations = win->invalidations;
    auto otherInvalidations = other->invalidations;
    SetPopupsBeyondWindow(false, app);
    utassert(win->invalidations == invalidations);
    utassert(other->invalidations == otherInvalidations);
    SetPopupsBeyondWindow(true, app);
    utassert(win->invalidations == invalidations + 1);
    utassert(other->invalidations == otherInvalidations + 1);
    TestDraw(win);
    TestDraw(other);
    // The preference changes independently of the current in-window host.
    utassertnear(view.Get(app)->content.y, clampedTop);
    SetPopupsBeyondWindow(false, app);
    TestDraw(win);
    utassertnear(view.Get(app)->content.y, clampedTop);
    TestAppFree(app);
}

static void TriggerCaptureEnablesContentOnTheNextFrame() {
    App app;
    Window* win = new Window();
    Arena* a = ArenaNew();
    win->app = &app;
    Ctx cx = {&app, win, a, {}};

    Popup* first = Popup::New(&cx, StrL("capture"), Div(a)->W(100)->H(100));
    El* firstRoot = first->Content(Div(a)->W(20)->H(20))->IntoEl();
    utassert(firstRoot->first != nullptr);
    utassert(firstRoot->first->next == nullptr);
    utassert(win->animFrame);

    Popup* second = Popup::New(&cx, StrL("capture"), Div(a)->W(100)->H(100));
    El* secondRoot = second->Content(Div(a)->W(20)->H(20))->IntoEl();
    utassert(secondRoot->first != nullptr);
    utassert(secondRoot->first->next != nullptr);
    utassert(secondRoot->first->next->style.deferred);

    WindowKeyedFree(win);
    delete win;
    ArenaDelete(a);
}

static void PopoverOpenStateOwnsItsDeferredRegistration() {
    App app;
    Window win;
    win.app = &app;
    Ctx cx = {&app, &win, nullptr, {}};
    BaseGlobalStateInit(&app);
    Entity<PopoverState> state = EntityNewState<PopoverState>(&app);

    PopoverSetOpen(&cx, state, true);
    utassert(PopoverIsOpen(&cx, state));
    utassert(BaseIsInDeferredContext(&app));
    PopoverSetOpen(&cx, state, false);
    utassert(!PopoverIsOpen(&cx, state));
    utassert(!BaseIsInDeferredContext(&app));

    // Rust's DeferredPopover is dropped with element state. The C++ global
    // stores the generational handle and sweeps it as soon as it goes stale.
    PopoverSetOpen(&cx, state, true);
    utassert(BaseIsInDeferredContext(&app));
    EntityDrop(&app, state.id);
    utassert(!BaseIsInDeferredContext(&app));
    AppGlobalClear(&app);
}

namespace {

struct TooltipRecorder {
    int builds = 0;
    int renders = 0;
    TooltipTransition transition = {};

    static El* Build(Ctx* cx, void* data) {
        TooltipRecorder* self = (TooltipRecorder*)data;
        self->builds++;
        return Div(cx->a)->W(40)->H(18)->AriaLabel(StrL("custom tip"));
    }

    static El* Render(Ctx* cx, El* view, const TooltipTransition& transition,
                      void* data) {
        TooltipRecorder* self = (TooltipRecorder*)data;
        self->renders++;
        self->transition = transition;
        return Div(cx->a)->Child(view);
    }
};

} // namespace

static void TooltipOverlayOwnsRequestsTransitionsAndPositioning() {
    App app;
    Window* win = new Window();
    Arena* a = ArenaNew();
    win->app = &app;
    Entity<TooltipOverlay> entity = EntityNew<TooltipOverlay>(&app);
    TooltipOverlay* overlay = entity.Get(&app);
    Ctx cx = {&app, win, a, entity.id};
    TooltipRecorder recorder;

    overlay->RenderWith(&TooltipRecorder::Render, &recorder);
    overlay->hadRecentTooltip = true;
    Bounds first = {10, 20, 30, 40};
    TooltipRequest request =
        TooltipRequest::New(first, &TooltipRecorder::Build, &recorder);
    request.Placement(Placement::Right);
    overlay->RequestShow(request, win, &cx);
    utassert(overlay->hasContent);
    utassert(!overlay->hasPending);
    utassert(!overlay->isSwitching);
    utassert(overlay->content.hasPreferredPlacement);
    utassert(overlay->content.preferredPlacement == Placement::Right);

    El* enter = TooltipOverlay::Render(overlay, &cx);
    utassert(enter && enter->style.explicitPositioner);
    utassert(enter->style.deferred);
    utassert(enter->style.deferredLayer == kPaintLayerTooltip);
    utassert(enter->style.positionerPlacement == (int8_t)Placement::Right);
    utassert(recorder.builds == 1 && recorder.renders == 1);
    utassert(recorder.transition.kind == TooltipTransitionKind::Enter);

    Bounds second = {80, 20, 30, 40};
    TooltipRequest next =
        TooltipRequest::New(second, &TooltipRecorder::Build, &recorder);
    overlay->RequestShow(next, win, &cx);
    utassert(overlay->isSwitching && overlay->hasPreviousBounds);
    El* switched = TooltipOverlay::Render(overlay, &cx);
    utassert(switched != nullptr);
    utassert(recorder.transition.kind == TooltipTransitionKind::Switch);
    utassertnear(recorder.transition.previous.x, first.x);
    utassertnear(recorder.transition.current.x, second.x);

    overlay->RequestHide(win, &cx);
    utassert(overlay->hadRecentTooltip && overlay->hideTask != 0);
    overlay->Hide(&cx);
    utassert(!overlay->hasContent && !overlay->hadRecentTooltip);
    utassert(overlay->hideTask == 0);

    EntityDrop(&app, entity.id);
    WindowKeyedFree(win);
    delete win;
    ArenaDelete(a);
}

// crates/base/src/tooltip.rs: request offsets reach the measured popup.
static void TooltipRequestOffsetAffectsPopupBounds() {
    struct PlacementCase {
        Bounds trigger;
        Placement placement;
        float offset;
        Point expected;
    };
    const PlacementCase cases[] = {
        {{100, 100, 40, 20}, Placement::Top, 0, {100, 76}},
        {{100, 100, 40, 20}, Placement::Top, 4, {100, 72}},
        {{100, 100, 40, 20}, Placement::Bottom, 8, {100, 128}},
        {{100, 100, 40, 20}, Placement::Left, 4, {56, 98}},
        {{100, 100, 40, 20}, Placement::Right, 8, {148, 98}},
        {{100, 4, 40, 20}, Placement::Top, 4, {100, 28}},
        {{100, 376, 40, 20}, Placement::Bottom, 4, {100, 348}},
        {{0, 100, 20, 20}, Placement::Top, 8, {4, 68}},
    };
    struct Host {
        static El* Render(Host*, Ctx* cx) { return Div(cx->a)->SizeFull(); }
    };
    App* app = TestAppNew();
    Window* win = TestWindowOpen(app, EntityNew<Host>(app), 500, 400);
    auto entity = EntityNew<TooltipOverlay>(app);
    win->tooltip = entity.id;
    auto* overlay = entity.Get(app);
    overlay->enabled = true;
    Ctx cx = {app, win, win->frameArena, entity.id};
    auto build = [](Ctx* frame, void* output) -> El* {
        return Div(frame->a)->W(40)->H(24)->BoundsOut((Bounds*)output);
    };
    Bounds actual = {};
    for (const PlacementCase& test : cases) {
        actual = {};
        auto request = TooltipRequest::New(test.trigger, build, &actual);
        request.WithPlacement(test.placement).WithShowDelay(0);
        if (test.offset != 0) {
            request.WithOffset(test.offset);
        }
        overlay->RequestShow(request, win, &cx);
        TestDraw(win);
        utassertnear(actual.x, test.expected.x);
        utassertnear(actual.y, test.expected.y);
        utassertnear(actual.w, 40.f);
        utassertnear(actual.h, 24.f);
    }
    TestAppFree(app);
}

static void TooltipDelayOwnsAndCancelsPendingText() {
    App app;
    Window* win = new Window();
    Arena* a = ArenaNew();
    win->app = &app;
    Entity<TooltipOverlay> entity = EntityNew<TooltipOverlay>(&app);
    TooltipOverlay* overlay = entity.Get(&app);
    Ctx cx = {&app, win, a, entity.id};

    TooltipRequest request =
        TooltipRequest::Text({2, 4, 20, 10}, StrL("delayed"));
    overlay->RequestShow(request, win, &cx);
    utassert(!overlay->hasContent && overlay->hasPending);
    utassert(overlay->showTask != 0);
    utassert(base::StrEq(overlay->pending.text, StrL("delayed")));
    utassert(overlay->pending.text.s != request.text.s);
    overlay->RequestHide(win, &cx);
    utassert(!overlay->hasPending && overlay->showTask == 0);

    EntityDrop(&app, entity.id);
    WindowKeyedFree(win);
    delete win;
    ArenaDelete(a);
}

struct TipHost {
    static El* Render(TipHost*, Ctx* cx) { return Div(cx->a); }
};

// tooltip.rs show_delay_follows_defaults_and_request_override.
static void ShowDelayFollowsDefaultsAndRequestOverride() {
    App* app = TestAppNew();
    Entity<TooltipOverlay> entity = EntityNew<TooltipOverlay>(app);
    Window* win = TestWindowOpen(app, EntityNew<TipHost>(app));
    Arena* a = ArenaNew();
    Ctx cx = {app, win, a, entity.id};
    TooltipOverlay* overlay = entity.Get(app);
    TooltipDefaults::New().WithShowDelay(100).Install(app);

    TooltipRequest request = TooltipRequest::Text({0, 0, 20, 20}, StrL("x"));
    overlay->RequestShow(request, win, &cx);
    utassert(!overlay->hasContent && overlay->showTask != 0);
    TestAdvanceClock(app, 99);
    utassert(!overlay->hasContent);
    TestAdvanceClock(app, 1);
    utassert(overlay->hasContent && overlay->showTask == 0);

    overlay->Hide(&cx);
    request.WithShowDelay(0);
    overlay->RequestShow(request, win, &cx);
    utassert(overlay->hasContent && overlay->showTask == 0);

    component::Button* button = component::Button::New(&cx, StrL("save"))
                                    ->Tooltip(StrL("Click to save"))
                                    ->TooltipShowDelay(100);
    utassert(button && button->tooltipShowDelayMs == 100);

    ArenaDelete(a);
    TestAppFree(app);
}

static void DisabledTooltipOverlayIgnoresEveryShowPath() {
    App app;
    Window* win = new Window();
    Arena* a = ArenaNew();
    win->app = &app;
    Entity<TooltipOverlay> entity = EntityNew<TooltipOverlay>(&app);
    TooltipOverlay* overlay = entity.Get(&app);
    Ctx cx = {&app, win, a, entity.id};
    TooltipRecorder recorder;
    TooltipRequest request =
        TooltipRequest::New({2, 4, 20, 10}, &TooltipRecorder::Build, &recorder);
    overlay->enabled = false;

    overlay->RequestShow(request, win, &cx);
    utassert(!overlay->hasContent && !overlay->hasPending);
    utassert(overlay->showTask == 0 && overlay->hideTask == 0);
    overlay->hadRecentTooltip = true;
    overlay->RequestShow(request, win, &cx);
    utassert(!overlay->hasContent && !overlay->hasPending);
    utassert(overlay->showTask == 0 && overlay->hideTask == 0);
    utassert(recorder.builds == 0);

    EntityDrop(&app, entity.id);
    WindowKeyedFree(win);
    delete win;
    ArenaDelete(a);
}

namespace {

struct PopoverRecorder {
    int changes = 0;
    bool lastOpen = false;
    int dismisses = 0;
    float dismissX = 0;

    static void OnOpenChange(PopoverRecorder* self, Ctx*,
                             const PopoverOpenChangeEvent* ev) {
        self->changes++;
        self->lastOpen = ev->open;
    }

    static void OnDismiss(PopoverRecorder* self, Ctx*, const ClickEvent* ev) {
        self->dismisses++;
        self->dismissX = ev->x;
    }
};

} // namespace

// unstyled_popover_owns_pointer_open_and_outside_dismiss: a popover opened
// with nothing focused blurs on close, rather than keeping its own handle.
static void ClosingAPopoverBlursWhenNothingWasFocused() {
    App app;
    Window* win = new Window();
    Arena* a = ArenaNew();
    win->app = &app;
    Ctx cx = {&app, win, a, {}};
    PopoverState state;
    state.focus = FocusHandleNew(&cx);
    utassert(WindowFocusedId(win) == 0);
    PopoverSetOpenFocused(&state, &cx, true);
    utassert(WindowFocusedId(win) == state.focus.id);
    PopoverSetOpenFocused(&state, &cx, false);
    utassert(WindowFocusedId(win) == 0);

    FocusHandle other = FocusHandleNew(&cx);
    PopoverSetOpenFocused(&state, &cx, true);
    WindowSetFocusId(win, other.id);
    PopoverSetOpenFocused(&state, &cx, false);
    utassert(WindowFocusedId(win) == other.id);
    delete win;
    ArenaDelete(a);
}

static void PopoverOwnsOpenCallbacksAndOutsideDismissal() {
    App app;
    Window* win = new Window();
    Arena* a = ArenaNew();
    win->app = &app;
    win->frameArena = a;
    BaseGlobalStateInit(&app);
    Entity<PopoverState> state = EntityNewState<PopoverState>(&app);
    Entity<PopoverRecorder> recorder = EntityNewState<PopoverRecorder>(&app);
    Ctx cx = {&app, win, a, recorder.id};

    El* trigger = Div(a)->W(50)->H(20);
    El* content = Div(a)->W(100)->H(100);
    gpui::Popover::New(&cx, StrL("lifecycle"), state)
        ->OnOpenChange(Listen(&cx, &PopoverRecorder::OnOpenChange))
        ->OnDismiss(Listen(&cx, &PopoverRecorder::OnDismiss))
        ->Trigger(trigger)
        ->Content(content)
        ->IntoEl();
    utassert(content->onMouseDownOut.IsValid());

    MouseDownEvent triggerPress = {};
    triggerPress.button = MouseButton::Left;
    ListenerCall(&app, win, trigger->onMouseDown, &triggerPress);
    PopoverRecorder* seen = recorder.Get(&app);
    utassert(PopoverIsOpen(&cx, state));
    utassert(seen->changes == 1 && seen->lastOpen);

    // Feed the runtime a currently rendered content hitbox. A press anywhere
    // outside it reaches the per-element on_mouse_down_out listener even
    // though no ordinary element handled that location.
    HitRect hr = {};
    hr.bounds = {0, 0, 100, 100};
    hr.onMouseDownOut = content->onMouseDownOut;
    VecAppend(win->paint.hits, hr);
    PlatformInput outside = {};
    outside.kind = PlatformInputKind::MouseDown;
    outside.mouseDown.x = 240;
    outside.mouseDown.y = 180;
    outside.mouseDown.button = MouseButton::Left;
    WindowDispatchInput(win, &outside);
    utassert(!PopoverIsOpen(&cx, state));
    utassert(seen->changes == 2 && !seen->lastOpen);
    utassert(seen->dismisses == 1);
    utassertnear(seen->dismissX, 240.f);

    // The trigger is outside the popup content. Its ordinary mouse-down must
    // toggle first; the content's mouse-down-out then sees the already closed
    // state and does not turn the same press into a second dismissal.
    VecClear(win->paint.hits);
    El* closeTrigger = Div(a)->W(50)->H(20);
    El* closeContent = Div(a)->W(100)->H(100);
    gpui::Popover::New(&cx, StrL("lifecycle"), state)
        ->OnOpenChange(Listen(&cx, &PopoverRecorder::OnOpenChange))
        ->OnDismiss(Listen(&cx, &PopoverRecorder::OnDismiss))
        ->Trigger(closeTrigger)
        ->Content(closeContent);
    ListenerCall(&app, win, closeTrigger->onMouseDown, &triggerPress);
    utassert(PopoverIsOpen(&cx, state));
    HitRect openContent = {};
    openContent.bounds = {100, 100, 100, 100};
    openContent.onMouseDownOut = closeContent->onMouseDownOut;
    VecAppend(win->paint.hits, openContent);
    HitRect openTrigger = {};
    openTrigger.bounds = {0, 0, 50, 20};
    openTrigger.onMouseDown = closeTrigger->onMouseDown;
    VecAppend(win->paint.hits, openTrigger);
    PlatformInput triggerAgain = {};
    triggerAgain.kind = PlatformInputKind::MouseDown;
    triggerAgain.mouseDown.x = 10;
    triggerAgain.mouseDown.y = 10;
    triggerAgain.mouseDown.button = MouseButton::Left;
    WindowDispatchInput(win, &triggerAgain);
    utassert(!PopoverIsOpen(&cx, state));
    utassert(seen->changes == 4 && !seen->lastOpen);
    utassert(seen->dismisses == 1);

    // overlay_closable(false) omits the observer rather than occupying a
    // global slot with a handler which has to branch at dispatch time.
    El* fixed = Div(a)->W(100)->H(100);
    gpui::Popover::New(&cx, StrL("fixed"), state)
        ->OverlayClosable(false)
        ->Content(fixed);
    utassert(!fixed->onMouseDownOut.IsValid());

    // Enter and Space are Confirm in the Popover context. The action lives on
    // Popup's wrapper, so a focused trigger finds it along its focus path.
    El* keyboardContent = Div(a)->W(100)->H(100);
    El* keyboardRoot =
        gpui::Popover::New(&cx, StrL("keyboard"), state)
            ->OnOpenChange(Listen(&cx, &PopoverRecorder::OnOpenChange))
            ->Trigger(Div(a)->W(50)->H(20))
            ->Content(keyboardContent)
            ->IntoEl();
    utassert(keyboardRoot->style.keyContext == KeyContextOf(StrL("Popover")));
    utassert(keyboardContent->style
                 .keyContext == KeyContextOf(StrL("PopoverContent")));
    ActionSlot* confirm = keyboardRoot->actions;
    while (confirm && confirm->action != action::Confirm()) {
        confirm = confirm->next;
    }
    utassert(confirm && confirm->fn.IsValid());
    ActionEvent ev = {action::Confirm()};
    ListenerCall(&app, win, confirm->fn, &ev);
    utassert(PopoverIsOpen(&cx, state));
    utassert(seen->changes == 5 && seen->lastOpen);

    // Content keeps Escape and leaves Enter and Space to the focused control.
    uint32_t stack[2] = {KeyContextOf(StrL("PopoverContent")),
                         KeyContextOf(StrL("Popover"))};
    KeyChord enter;
    KeyChord space;
    KeyChord escape;
    utassert(KeyChordParse(StrL("enter"), &enter));
    utassert(KeyChordParse(StrL("space"), &space));
    utassert(KeyChordParse(StrL("escape"), &escape));
    utassert(KeymapMatch(enter, stack, 2).action == action::NoAction());
    utassert(KeymapMatch(space, stack, 2).action == action::NoAction());
    utassert(KeymapMatch(escape, stack, 2).action == action::Cancel());
    uint32_t triggerOnly = KeyContextOf(StrL("Popover"));
    utassert(KeymapMatch(enter, &triggerOnly, 1).action == action::Confirm());
    utassert(KeymapMatch(space, &triggerOnly, 1).action == action::Confirm());

    VecReset(win->paint.hits);
    AppGlobalClear(&app);
    WindowKeyedFree(win);
    delete win;
    ArenaDelete(a);
    EntityDropAll(&app);
}

static void TheSideAnchorsFallBackToTheOrigin() {
    // Rust hands back the origin for both: a popup anchored sideways is
    // placed by the positioner rather than by a corner.
    Point p = PopupResolvedCorner(PopupAnchor::LeftCenter, kTrigger);
    utassertnear(p.x, 100.f);
    utassertnear(p.y, 50.f);

    p = PopupResolvedCorner(PopupAnchor::RightCenter, kTrigger);
    utassertnear(p.x, 100.f);
    utassertnear(p.y, 50.f);
}

// the_popup_surface_blocks_the_panel_it_covers.
//
// A caller that styles its own surface — a hover card, a dropdown — does not
// have to remember to block the mouse. The host does it, so the panel a popup
// covers stops reacting to a pointer that is over the popup. Rust inserts a
// BlockMouse hitbox at the resolved bounds during prepaint; here the surface
// says it stops the press, which is what the dispatch chain reads.
static void ThePopupSurfaceBlocksThePanelItCovers() {
    App app;
    Window* win = new Window();
    Arena* a = ArenaNew();
    win->app = &app;
    win->frameArena = a;
    BaseGlobalStateInit(&app);
    Ctx cx = {&app, win, a, {}};

    El* trigger = Div(a)->W(100)->H(100);
    El* content = Div(a)->W(40)->H(40);
    // The first frame captures the trigger; the second is the one that
    // carries the content, which is where the occlusion lands.
    Popup::New(&cx, StrL("occlusion"), trigger)->Content(content)->IntoEl();
    El* laterContent = Div(a)->W(40)->H(40);
    Popup::New(&cx, StrL("occlusion"), Div(a)->W(100)->H(100))
        ->Content(laterContent)
        ->IntoEl();

    // The surface blocks what is behind it, and it is the surface itself that
    // does so — the content inside it is an ordinary child.
    utassert(laterContent->stopMouseDown);
    utassert(!content->stopMouseDown);

    // A tooltip shares the positioner and must not occlude: one that swallowed
    // the pointer would un-hover the very trigger keeping it open.
    Positioner* tip = Positioner::Corner(&cx, Anchor::TopLeft, {0, 0});
    utassert(!tip->occlude);
    utassert(!tip->Child(Div(a))->IntoEl()->stopMouseDown);
    // An interactive surface asks for it explicitly.
    utassert(Positioner::Corner(&cx, Anchor::TopLeft, {0, 0})
                 ->Occlude()
                 ->Child(Div(a))
                 ->IntoEl()
                 ->stopMouseDown);

    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

// The element whose child `child` is, found under `root`.
static El* ParentOf(El* root, El* child) {
    for (El* c = root ? root->first : nullptr; c; c = c->next) {
        if (c == child) {
            return root;
        }
        if (El* found = ParentOf(c, child)) {
            return found;
        }
    }
    return nullptr;
}

// crates/component/src/popover.rs, mod tests: the AnchorHarness. A 40 px
// trigger in an absolutely placed box at `origin`, a 60 px surface, and the
// popover open by default. The first frame captures the trigger; the second
// carries the content, which is what is measured. `offset` < 0 leaves
// Popover::offset unset.
static Bounds PositionedContent(PopupAnchor anchor, float offset, Point origin,
                                bool arrow, bool* hasArrowCanvas = nullptr) {
    App app;
    Window* win = new Window();
    Arena* a = ArenaNew();
    win->app = &app;
    win->frameArena = a;
    BaseGlobalStateInit(&app);
    component::Init(&app);
    Ctx cx = {&app, win, a, {}};
    PaintCtx ctx = {};
    ctx.viewW = 1024;
    ctx.viewH = 768;
    El* content = nullptr;
    El* root = nullptr;
    for (int frame = 0; frame < 2; frame++) {
        content = Div(a)->W(60)->H(60);
        component::Popover* popover =
            component::Popover::New(&cx, StrL("positioned-popover"))
                ->DefaultOpen(true)
                ->Appearance(false)
                ->Arrow(arrow)
                ->Anchor(anchor)
                ->Trigger(Div(a)->W(40)->H(40))
                ->Child(content);
        if (offset >= 0) {
            popover->Offset(offset);
        }
        root = Div(a)->W(1024)->H(768)->Child(
            Div(a)->Absolute()->Left(origin.x)->Top(origin.y)->Child(
                popover->IntoEl()));
    }
    LayoutEl(&ctx, root, 0, 0, 1024, 768, 14, Rgba{});
    Bounds out = {content->x, content->y, content->w, content->h};
    if (hasArrowCanvas) {
        // The arrow's canvas is the surface's last child, after the content.
        El* surface = ParentOf(root, content);
        *hasArrowCanvas =
            surface && surface->last && surface->last->customPaint;
    }
    WindowKeyedFree(win);
    delete win;
    ArenaDelete(a);
    EntityDropAll(&app);
    return out;
}

// popover.rs trigger_style_is_applied_to_the_trigger_container: the style
// lands on the container the parent lays out and the popup is anchored to,
// so a full width stretches it across its row and the popup follows the
// container's right edge rather than the 40px trigger's.
static Bounds TriggerStyledContent(bool styled) {
    App app;
    Window* win = new Window();
    Arena* a = ArenaNew();
    win->app = &app;
    win->frameArena = a;
    BaseGlobalStateInit(&app);
    component::Init(&app);
    Ctx cx = {&app, win, a, {}};
    PaintCtx ctx = {};
    ctx.viewW = 1024;
    ctx.viewH = 768;
    El* content = nullptr;
    El* root = nullptr;
    for (int frame = 0; frame < 2; frame++) {
        content = Div(a)->W(20)->H(20);
        component::Popover* popover =
            component::Popover::New(&cx, StrL("trigger-style-popover"))
                ->DefaultOpen(true)
                ->Appearance(false)
                ->Offset(0)
                ->Anchor(PopupAnchor::TopRight)
                ->Trigger(Div(a)->W(40)->H(40))
                ->Child(content);
        if (styled) {
            Style full;
            full.width = kFill;
            popover->TriggerStyle(full, StyleFieldWidth);
        }
        root = Div(a)->W(1024)->H(768)->Child(
            Div(a)->Absolute()->Left(100)->Top(100)->W(200)->FlexRow()->Child(
                popover->IntoEl()));
    }
    LayoutEl(&ctx, root, 0, 0, 1024, 768, 14, Rgba{});
    Bounds out = {content->x, content->y, content->w, content->h};
    WindowKeyedFree(win);
    delete win;
    ArenaDelete(a);
    EntityDropAll(&app);
    return out;
}

// popover.rs Popover::render: the surface is a v_flex that takes
// popover_style().p_3() while `appearance` is on, holds the content and the
// children in that order, and takes the caller's refinement last; the arrow
// fills with the refined background and is outlined only with appearance.
static void TheSurfaceTakesAppearanceChildrenAndStyle() {
    App app;
    Window* win = new Window();
    Arena* a = ArenaNew();
    win->app = &app;
    win->frameArena = a;
    BaseGlobalStateInit(&app);
    component::Init(&app);
    Ctx cx = {&app, win, a, {}};
    PaintCtx ctx = {};
    ctx.viewW = 1024;
    ctx.viewH = 768;
    for (int pass = 0; pass < 2; pass++) {
        bool appearance = pass == 0;
        El* content = nullptr;
        El* child = nullptr;
        El* root = nullptr;
        // The first frame captures the trigger; the second carries the
        // surface.
        for (int frame = 0; frame < 2; frame++) {
            content = Div(a)->W(10)->H(10);
            child = Div(a)->W(20)->H(20);
            Style refined;
            refined.width = 300;
            refined.hasBg = true;
            refined.bg = Rgba8(1, 2, 3, 255);
            root = Div(a)->W(1024)->H(768)->Child(
                component::Popover::New(
                    &cx, appearance ? StrL("styled") : StrL("bare"))
                    ->DefaultOpen(true)
                    ->Appearance(appearance)
                    ->Arrow(true)
                    ->Trigger(Div(a)->W(40)->H(40))
                    ->Content(content)
                    ->Child(child)
                    ->Refine(refined, StyleFieldWidth | StyleFieldBg)
                    ->IntoEl());
        }
        LayoutEl(&ctx, root, 0, 0, 1024, 768, 14, Rgba{});
        El* surface = ParentOf(root, content);
        utassert(surface != nullptr);
        if (!surface) {
            continue;
        }
        utassert(surface->first == content && content->next == child);
        utassert(surface->style.dir == FlexDir::Col);
        utassertnear(surface->w, 300.f);
        utassert(surface->style.bg.color.r == 1);
        // p_3 and the popover ring come with appearance, and only with it.
        utassertnear(content->x - surface->x, appearance ? 12.f : 0.f);
        utassert((surface->style.shadowCount > 0) == appearance);
        El* canvas = surface->last;
        utassert(canvas && canvas->customPaint);
    }
    WindowKeyedFree(win);
    delete win;
    ArenaDelete(a);
    EntityDropAll(&app);
}

static void TriggerStyleIsAppliedToTheTriggerContainer() {
    // Unstyled: the container wraps the 40px trigger, so the content's right
    // edge meets the trigger's right edge at 140.
    Bounds plain = TriggerStyledContent(false);
    utassertnear(plain.x, 120.f);
    utassertnear(plain.y, 140.f);
    // A full width stretches the container across the 200px row, and the
    // popup follows its right edge at 300.
    Bounds styled = TriggerStyledContent(true);
    utassertnear(styled.x, 280.f);
    utassertnear(styled.y, 140.f);
}
// anchor_and_offset_position_the_surface_on_each_trigger_edge.
static void AnchorAndOffsetPositionTheSurfaceOnEachTriggerEdge() {
    // Legacy TopLeft means below the trigger, including the default 0.25rem
    // gap.
    Bounds legacy =
        PositionedContent(PopupAnchor::TopLeft, -1, {200, 200}, false);
    utassertnear(legacy.x, 200.f);
    utassertnear(legacy.y, 244.f);

    struct {
        PopupAnchor anchor;
        float x, y;
    } cases[] = {
        {PopupAnchor::BottomLeft, 200, 128},
        {PopupAnchor::BottomCenter, 190, 128},
        {PopupAnchor::BottomRight, 180, 128},
        {PopupAnchor::TopLeft, 200, 252},
        {PopupAnchor::TopCenter, 190, 252},
        {PopupAnchor::TopRight, 180, 252},
        {PopupAnchor::RightCenter, 128, 190},
        {PopupAnchor::LeftCenter, 252, 190},
    };
    for (auto& c : cases) {
        Bounds b = PositionedContent(c.anchor, 12, {200, 200}, false);
        utassertnear(b.x, c.x);
        utassertnear(b.y, c.y);
    }
    // Current-frame trigger bounds are used after the owner moves.
    Bounds moved =
        PositionedContent(PopupAnchor::LeftCenter, 12, {260, 240}, false);
    utassertnear(moved.x, 312.f);
    utassertnear(moved.y, 230.f);
}

// arrow_reserves_space_without_changing_anchor_alignment.
static void ArrowReservesSpaceWithoutChangingAnchorAlignment() {
    bool canvas = false;
    // Bottom edge 48 + tip gap 12 + arrow depth 6.
    Bounds b =
        PositionedContent(PopupAnchor::TopLeft, 12, {200, 8}, true, &canvas);
    utassertnear(b.x, 200.f);
    utassertnear(b.y, 66.f);
    utassert(canvas);
    b = PositionedContent(PopupAnchor::TopRight, 12, {200, 8}, false, &canvas);
    utassertnear(b.x, 180.f);
    utassertnear(b.y, 60.f);
    utassert(!canvas);
}

// anchor_does_not_flip_when_offset_or_arrow_is_enabled.
static void AnchorDoesNotFlipWhenOffsetOrArrowIsEnabled() {
    // Clamp to the window margin instead of flipping below the trigger.
    Bounds b = PositionedContent(PopupAnchor::BottomCenter, 12, {200, 8}, true);
    utassertnear(b.y, 8.f);
}

// arrow_alignment_uses_the_anchor_instead_of_trigger_center.
static void ArrowAlignmentUsesTheAnchorInsteadOfTriggerCenter() {
    using gpui::Placement;
    Bounds trigger = {120, 120, 40, 20};
    struct {
        PopupAnchor anchor;
        Placement side;
        float x, y;
    } cases[] = {
        {PopupAnchor::TopLeft, Placement::Bottom, 120, 140},
        {PopupAnchor::TopCenter, Placement::Bottom, 140, 140},
        {PopupAnchor::TopRight, Placement::Bottom, 160, 140},
        {PopupAnchor::BottomLeft, Placement::Top, 120, 120},
        {PopupAnchor::BottomCenter, Placement::Top, 140, 120},
        {PopupAnchor::BottomRight, Placement::Top, 160, 120},
        {PopupAnchor::LeftCenter, Placement::Right, 160, 130},
        {PopupAnchor::RightCenter, Placement::Left, 120, 130},
    };
    for (auto& c : cases) {
        component::PopoverArrowAnchor at =
            component::ArrowAnchor(c.anchor, trigger);
        utassert(at.side == c.side);
        utassertnear(at.target.x, c.x);
        utassertnear(at.target.y, c.y);
    }
}

// arrows_point_toward_the_trigger_on_every_resolved_side.
static void ArrowsPointTowardTheTriggerOnEveryResolvedSide() {
    using gpui::Placement;
    Bounds surface = {100, 100, 80, 60};
    struct {
        Placement side;
        Bounds trigger;
        float x, y;
    } cases[] = {
        {Placement::Bottom, {120, 50, 40, 20}, 140, 94},
        {Placement::Top, {120, 180, 40, 20}, 140, 166},
        {Placement::Right, {40, 120, 40, 20}, 94, 130},
        {Placement::Left, {200, 120, 40, 20}, 186, 130},
    };
    Point points[3];
    for (auto& c : cases) {
        component::ArrowPoints(surface, c.trigger, c.side, 6, 4, points);
        utassertnear(points[1].x, c.x);
        utassertnear(points[1].y, c.y);
    }
    component::ArrowPoints(surface, {0, 50, 20, 20}, Placement::Bottom, 6, 4,
                           points);
    utassertnear(points[0].x, 104.f);
    utassertnear(points[0].y, 100.f);
    utassertnear(points[1].x, 110.f);
    utassertnear(points[1].y, 94.f);
}

// arrow_join_covers_both_sides_of_the_surface_edge.
static void ArrowJoinCoversBothSidesOfTheSurfaceEdge() {
    using gpui::Placement;
    Bounds surface = {100, 100, 80, 60};
    Bounds trigger = {120, 120, 40, 20};
    struct {
        Placement side;
        Bounds expected;
    } cases[] = {
        {Placement::Bottom, {135, 99, 10, 2}},
        {Placement::Top, {135, 159, 10, 2}},
        {Placement::Right, {99, 125, 2, 10}},
        {Placement::Left, {179, 125, 2, 10}},
    };
    for (auto& c : cases) {
        Point points[3];
        component::ArrowPoints(surface, trigger, c.side, 6, 4, points);
        Bounds join = component::ArrowJoinBounds(points, c.side, 1);
        utassertnear(join.x, c.expected.x);
        utassertnear(join.y, c.expected.y);
        utassertnear(join.w, c.expected.w);
        utassertnear(join.h, c.expected.h);
    }
}

// tooltip.rs: a trigger that removes itself when clicked, like a button
// that replaces the view it sits in.
struct TipProbe {
    bool shown = true;
    bool removes = false;

    static void OnClick(TipProbe* self, Ctx* cx, const ClickEvent*) {
        if (self->removes) {
            self->shown = false;
        }
        Notify(cx);
    }

    static El* Render(TipProbe* self, Ctx* cx) {
        El* page = Div(cx->a)->SizeFull();
        if (!self->shown) {
            return page;
        }
        return page->Child(Div(cx->a)
                               ->PathClick(StrL("trigger"))
                               ->Absolute()
                               ->Left(10)
                               ->Top(10)
                               ->W(100)
                               ->H(30)
                               ->Tip(StrL("tip"))
                               ->OnClick(Listen(cx, &TipProbe::OnClick)));
    }
};

struct TipWindow {
    App* app = nullptr;
    Window* win = nullptr;
    TipProbe* probe = nullptr;
};

static TipWindow OpenTipProbe(bool removes) {
    TipWindow w;
    w.app = TestAppNew();
    BaseInit(w.app);
    Entity<TipProbe> root = EntityNew<TipProbe>(w.app);
    w.probe = root.Get(w.app);
    w.probe->removes = removes;
    w.win = TestWindowOpen(w.app, root, 400, 300);
    return w;
}

static bool TooltipIsShowing(Window* win) {
    const TooltipOverlay* showing = TooltipShowing(win);
    return showing && (showing->hasContent || showing->hasPending);
}

static void HoverTipUntilShown(TipWindow* w, Point at) {
    TestSimulateMouseMove(w->win, at);
    TestAdvanceClock(w->app, kTooltipShowDelayMs + 50);
    TestDraw(w->win);
}

// Presses at `at` and releases a pixel away, as most real clicks do.
static void ClickTipWithDrift(Window* win, Point at) {
    Point drift = {at.x + 1, at.y};
    TestSimulateMouseDown(win, at);
    TestSimulateMouseMove(win, drift, true);
    TestSimulateMouseUp(win, drift);
}

// tooltip.rs a_press_dismisses_the_tooltip_until_the_pointer_leaves.
static void APressDismissesTheTooltipUntilThePointerLeaves() {
    TipWindow w = OpenTipProbe(false);
    Point at = {50, 25};
    HoverTipUntilShown(&w, at);
    utassert(TooltipIsShowing(w.win));

    ClickTipWithDrift(w.win, at);
    TestSimulateMouseMove(w.win, {52, 25});
    TestAdvanceClock(w.app, kTooltipShowDelayMs + 50);
    TestDraw(w.win);
    utassert(!TooltipIsShowing(w.win));

    TestSimulateMouseMove(w.win, {300, 300});
    TestAdvanceClock(w.app, kTooltipShowDelayMs + 50);
    TestSimulateMouseMove(w.win, at);
    TestAdvanceClock(w.app, kTooltipShowDelayMs + 50);
    TestDraw(w.win);
    utassert(TooltipIsShowing(w.win));
    TestAppFree(w.app);
}

// tooltip.rs escape_dismisses_the_tooltip_until_the_pointer_leaves. Escape
// dismisses a tooltip shown on hover, which WCAG 1.4.13 asks for, and it stays
// away while the pointer rests on its trigger.
static void EscapeDismissesTheTooltipUntilThePointerLeaves() {
    TipWindow w = OpenTipProbe(false);
    Point at = {50, 25};
    HoverTipUntilShown(&w, at);
    utassert(TooltipIsShowing(w.win));

    TestSimulateKeystrokes(w.win, "escape");
    // At once, without the grace period another key leaves it.
    utassert(!TooltipIsShowing(w.win));
    HoverTipUntilShown(&w, {60, 25});
    utassert(!TooltipIsShowing(w.win));

    TestSimulateMouseMove(w.win, {300, 300});
    TestAdvanceClock(w.app, kTooltipShowDelayMs + 50);
    HoverTipUntilShown(&w, at);
    utassert(TooltipIsShowing(w.win));
    TestAppFree(w.app);
}

// tooltip.rs clicking_a_trigger_away_does_not_leave_its_tooltip.
static void ClickingATriggerAwayDoesNotLeaveItsTooltip() {
    TipWindow w = OpenTipProbe(true);
    Point at = {50, 25};
    HoverTipUntilShown(&w, at);
    utassert(TooltipIsShowing(w.win));

    TestSimulateMouseDown(w.win, at);
    TestSimulateMouseMove(w.win, {51, 25}, true);
    // One update, so no frame is drawn between the release and the move
    // that follows it. The test platform otherwise draws after every event.
    PlatformInput up = InputMouseUp(MouseButton::Left, 51, 25, {}, 1);
    PlatformInput move = InputMouseMove(52, 25, false, MouseButton::Left, {});
    WindowDispatchInput(w.win, &up);
    WindowDispatchInput(w.win, &move);
    TestDraw(w.win);
    TestAdvanceClock(w.app, kTooltipShowDelayMs + 50);
    TestDraw(w.win);
    utassert(!TooltipIsShowing(w.win));
    utassert(!w.probe->shown);
    TestAppFree(w.app);
}

// tooltip.rs tooltips_switch_in_both_directions and
// leaving_a_trigger_does_not_cancel_the_next_tooltip_delay.
// Two triggers, 100 by 30, at x = 10 and x = 110. The points are the
// centers Rust uses: 50 and 150.
struct AdjacentTipProbe {
    static El* Render(AdjacentTipProbe*, Ctx* cx) {
        return Div(cx->a)
            ->SizeFull()
            ->Child(Div(cx->a)
                        ->PathClick(StrL("trigger-0"))
                        ->Absolute()
                        ->Left(10)
                        ->Top(10)
                        ->W(100)
                        ->H(30)
                        ->Tip(StrL("tip-0")))
            ->Child(Div(cx->a)
                        ->PathClick(StrL("trigger-1"))
                        ->Absolute()
                        ->Left(110)
                        ->Top(10)
                        ->W(100)
                        ->H(30)
                        ->Tip(StrL("tip-1")));
    }
};

static TipWindow OpenAdjacentTips() {
    TipWindow w;
    w.app = TestAppNew();
    BaseInit(w.app);
    Entity<AdjacentTipProbe> root = EntityNew<AdjacentTipProbe>(w.app);
    w.win = TestWindowOpen(w.app, root, 400, 300);
    TestDraw(w.win);
    return w;
}

static bool TooltipContentIs(Window* win, Str text) {
    const TooltipOverlay* showing = TooltipShowing(win);
    return showing && showing->hasContent && StrEq(showing->content.text, text);
}

static Point AdjacentTipAt(int index) {
    return {50.f + (float)index * 100.f, 25.f};
}

static void TooltipsSwitchInBothDirections() {
    TipWindow w = OpenAdjacentTips();
    const int order[] = {0, 1, 0};
    for (int step = 0; step < 3; step++) {
        int index = order[step];
        TestSimulateMouseMove(w.win, AdjacentTipAt(index));
        if (step > 0) {
            TestDraw(w.win);
            utassert(TooltipContentIs(
                w.win, index == 0 ? StrL("tip-0") : StrL("tip-1")));
        }
        TestAdvanceClock(w.app, kTooltipShowDelayMs + 50);
        TestDraw(w.win);
        utassert(TooltipContentIs(w.win,
                                  index == 0 ? StrL("tip-0") : StrL("tip-1")));
        // Rebuilding the triggers must keep the visible tooltip.
        TestDraw(w.win);
        utassert(TooltipContentIs(w.win,
                                  index == 0 ? StrL("tip-0") : StrL("tip-1")));
    }
    TestSimulateMouseMove(w.win, {300, 300});
    TestAdvanceClock(w.app, kTooltipShowDelayMs + 50);
    TestDraw(w.win);
    utassert(!TooltipContentIs(w.win, StrL("tip-0")));
    utassert(!TooltipContentIs(w.win, StrL("tip-1")));
    TestAppFree(w.app);
}

struct ResizingTipProbe {
    const Bounds* drawn = nullptr;

    static El* Capture(Ctx* cx, El* view, const TooltipTransition& transition,
                       void* data) {
        El* el = TooltipRenderAnimated(cx, view, transition, data);
        AppGlobalEnsure<ResizingTipProbe>(cx->app)->drawn = el->boundsOut;
        return el;
    }

    static El* Render(ResizingTipProbe*, Ctx* cx) {
        El* root = Div(cx->a)->SizeFull();
        const Str labels[] = {StrL("Cancel"), StrL("Do something awesome")};
        for (int i = 0; i < 2; i++) {
            root->Child(Div(cx->a)
                            ->PathClick(fmt("resizing-tooltip-%d", i))
                            ->Absolute()
                            ->Left(80.f + i * 100.f)
                            ->Top(10)
                            ->W(100)
                            ->H(30)
                            ->Tip(labels[i]));
        }
        return root;
    }
};

// tooltip.rs switching_tooltips_animates_the_width and
// switching_tooltips_without_the_move_transition_shows_the_new_width_at_once.
static void SwitchingTooltipsUsesTheConfiguredMoveTransition(bool enabled) {
    App* app = TestAppNew();
    component::Init(app);
    if (!enabled) {
        TooltipDefaults::New().WithMoveTransition(false).Install(app);
    }
    utassert(TooltipDefaults::Global(app).MoveTransition() == enabled);
    TooltipInstallRenderer(app, &ResizingTipProbe::Capture);
    auto view = EntityNew<ResizingTipProbe>(app);
    Window* win = TestWindowOpen(app, view, 480, 300);
    auto width = [&]() {
        // Sample a newly drawn frame at the current animation time.
        AppInvalidate(win);
        TestDraw(win);
        auto* probe = AppGlobalGet<ResizingTipProbe>(app);
        return probe && probe->drawn ? probe->drawn->w : 0.f;
    };
    TestSimulateMouseMove(win, {110, 24});
    TestAdvanceClock(app, kTooltipShowDelayMs + 160);
    float shortWidth = width();
    utassert(shortWidth > 0);

    TestSimulateMouseMove(win, {230, 24});
    float start = width();
    TestAdvanceClock(app, 100);
    float middle = width();
    TestAdvanceClock(app, 120);
    float longWidth = width();
    utassert(shortWidth < longWidth);
    if (enabled) {
        utassertnear(start, shortWidth);
        utassert(shortWidth < middle && middle < longWidth);
    } else {
        utassertnear(start, longWidth);
        utassertnear(middle, longWidth);
    }
    TestAppFree(app);
}

static void LeavingATriggerDoesNotCancelTheNextTooltipDelay() {
    const int pairs[][2] = {{0, 1}, {1, 0}};
    for (auto& pair : pairs) {
        TipWindow w = OpenAdjacentTips();
        TestSimulateMouseMove(w.win, AdjacentTipAt(pair[0]));
        TestAdvanceClock(w.app, 100);
        utassert(!TooltipContentIs(w.win, StrL("tip-0")));
        utassert(!TooltipContentIs(w.win, StrL("tip-1")));
        TestSimulateMouseMove(w.win, AdjacentTipAt(pair[1]));
        TestAdvanceClock(w.app, kTooltipShowDelayMs + 50);
        TestDraw(w.win);
        utassert(TooltipContentIs(
            w.win, pair[1] == 0 ? StrL("tip-0") : StrL("tip-1")));
        TestAppFree(w.app);
    }
}

// tooltip.rs a_press_on_a_removed_trigger_ends_when_the_pointer_moves_away.
static void APressOnARemovedTriggerEndsWhenThePointerMovesAway() {
    TipWindow w = OpenTipProbe(true);
    Point at = {50, 25};
    HoverTipUntilShown(&w, at);

    TestSimulateClick(w.win, at);
    TestAdvanceClock(w.app, kTooltipShowDelayMs + 50);
    TestSimulateMouseMove(w.win, {300, 300});
    TestAdvanceClock(w.app, kTooltipShowDelayMs + 50);

    w.probe->shown = true;
    TestDraw(w.win);
    TestSimulateMouseMove(w.win, at);
    TestAdvanceClock(w.app, kTooltipShowDelayMs + 50);
    TestDraw(w.win);
    utassert(TooltipIsShowing(w.win));
    TestAppFree(w.app);
}

// Enter on a focused child of open popover content activates that child
// and leaves the popover open. The trigger's Confirm binding used to win
// first and toggle the popover instead.
struct PopoverKeyView {
    int applied = 0;
    FocusHandle applyFocus = {};
    Entity<PopoverState> pop = {};

    static void OnApply(PopoverKeyView* self, Ctx* cx, const ClickEvent*) {
        self->applied++;
        Notify(cx);
    }

    static El* Render(PopoverKeyView* self, Ctx* cx) {
        if (!self->applyFocus.IsValid()) {
            self->applyFocus = FocusHandleNew(cx);
        }
        if (!self->pop.IsValid()) {
            self->pop = EntityNewState<PopoverState>(cx->app);
        }
        El* apply = Button::New(cx, StrL("keyboard-apply"), false,
                                Listen(cx, &PopoverKeyView::OnApply))
                        ->W(120)
                        ->H(28)
                        ->TrackFocus(self->applyFocus);
        El* content = Div(cx->a)
                          ->Id(StrL("keyboard-content"))
                          ->W(280)
                          ->H(80)
                          ->Child(apply);
        El* trigger = Div(cx->a)->Id(StrL("keyboard-trigger"))->W(80)->H(28);
        return gpui::Popover::New(cx, StrL("keyboard-popover"), self->pop)
            ->Trigger(trigger)
            ->Content(content)
            ->IntoEl();
    }
};

static void EnterInPopoverContentActivatesTheChild() {
    App* app = TestAppNew();
    auto view = EntityNew<PopoverKeyView>(app);
    Window* win = TestWindowOpen(app, view, 600, 400, 1);
    PopoverKeyView* self = view.Get(app);
    // The first frame only captures the trigger. The next one mounts content.
    TestDraw(win);
    Ctx cx = {app, win, win->frameArena, view.id};
    PopoverSetOpen(&cx, self->pop, true);
    TestDraw(win);
    TestRunUntilParked(app);
    TestFocus(win, self->applyFocus);
    utassert(win->focusId == self->applyFocus.id);
    TestSimulateKeystrokes(win, "enter");
    WindowKeyUp(win, KeyReturn, false, false, false, false, false);
    TestFlushEffects(app);
    utassert(self->applied == 1);
    utassert(PopoverIsOpen(&cx, self->pop));
    TestSimulateKeystrokes(win, "space");
    WindowKeyUp(win, KeySpace, false, false, false, false, false);
    TestFlushEffects(app);
    utassert(self->applied == 2);
    utassert(PopoverIsOpen(&cx, self->pop));
    TestAppFree(app);
}

struct NestedPopoverView {
    Entity<PopoverState> outer = {};
    Entity<PopoverState> inner = {};

    static El* Render(NestedPopoverView* self, Ctx* cx) {
        if (!self->outer.IsValid()) {
            self->outer = EntityNewState<PopoverState>(cx->app);
            self->inner = EntityNewState<PopoverState>(cx->app);
        }
        El* outerContent = nullptr;
        if (PopoverIsOpen(cx, self->outer)) {
            El* innerContent = PopoverIsOpen(cx, self->inner)
                                   ? Div(cx->a)->W(120)->H(120)
                                   : nullptr;
            El* inner = gpui::Popover::New(cx, StrL("inner"), self->inner)
                            ->Trigger(Div(cx->a)->W(20)->H(20))
                            ->Content(innerContent)
                            ->IntoEl();
            outerContent = Div(cx->a)->W(40)->H(40)->Child(inner);
        }
        return gpui::Popover::New(cx, StrL("outer"), self->outer)
            ->Trigger(Div(cx->a)->W(40)->H(40))
            ->Content(outerContent)
            ->IntoEl();
    }
};

static Bounds PopoverSurfaceBounds(Window* win, Entity<PopoverState> state) {
    int focus = state.Get(win->app)->focus.id;
    for (const HitRect& hit : win->paint.hits) {
        if (hit.focusId == focus) return hit.bounds;
    }
    return {};
}

// popover.rs a_press_in_a_nested_popup_keeps_the_popover_open.
static void APressInANestedPopupKeepsThePopoverOpen() {
    App* app = TestAppNew();
    auto view = EntityNew<NestedPopoverView>(app);
    Window* win = TestWindowOpen(app, view, 600, 400, 1);
    NestedPopoverView* self = view.Get(app);
    TestDraw(win);
    TestSimulateClick(win, {20, 10});
    TestDraw(win);
    Bounds outer = PopoverSurfaceBounds(win, self->outer);
    utassert(outer.w == 40);
    TestSimulateClick(win, {outer.x + 10, outer.y + 10});
    TestDraw(win);
    Bounds inner = PopoverSurfaceBounds(win, self->inner);
    utassert(inner.w == 120);
    Point innerOnly = {inner.Right() - 2, inner.y + 2};
    utassert(!outer.Contains(innerOnly));
    TestSimulateClick(win, innerOnly);
    TestDraw(win);
    utassert(PopoverSurfaceBounds(win, self->outer).w == 40);
    utassert(PopoverSurfaceBounds(win, self->inner).w == 120);

    TestSimulateClick(win, {300, 300});
    TestDraw(win);
    utassert(!self->outer.Get(app)->open);
    utassert(!self->inner.Get(app)->open);
    TestAppFree(app);
}

// popover.rs: a default-open popover is an open popup before its content
// builds, so a press in a nested popup outside its bounds leaves it open.
struct DefaultOpenNestedView {
    Entity<PopoverState> outer = {};
    Entity<PopoverState> inner = {};
    bool sawDeferred = false;

    static El* InnerContent(void*, Ctx* cx) {
        return Div(cx->a)->W(200)->H(200);
    }

    static El* OuterContent(void* user, Ctx* cx) {
        auto* self = (DefaultOpenNestedView*)user;
        self->sawDeferred = BaseIsInDeferredContext(cx->app);
        self->outer = component::PopoverStateOf(cx, StrL("default-open-outer"));
        El* inner =
            component::Popover::New(cx, StrL("default-open-inner"))
                ->Appearance(false)
                ->Offset(0)
                ->Trigger(Div(cx->a)->W(20)->H(20))
                ->ContentBuilder(&DefaultOpenNestedView::InnerContent, nullptr)
                ->IntoEl();
        self->inner = component::PopoverStateOf(cx, StrL("default-open-inner"));
        return Div(cx->a)->W(40)->H(40)->Child(inner);
    }

    static El* Render(DefaultOpenNestedView* self, Ctx* cx) {
        return component::Popover::New(cx, StrL("default-open-outer"))
            ->DefaultOpen(true)
            ->Appearance(false)
            ->Offset(0)
            ->Trigger(Div(cx->a)->W(40)->H(40))
            ->ContentBuilder(&DefaultOpenNestedView::OuterContent, self)
            ->IntoEl();
    }
};

static void APressInADefaultOpenNestedPopupKeepsItOpen() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<DefaultOpenNestedView>(app);
    Window* win = TestWindowOpen(app, view, 600, 400, 1);
    TestDraw(win);
    TestDraw(win);
    DefaultOpenNestedView* self = view.Get(app);
    utassert(self->sawDeferred);
    Bounds outer = PopoverSurfaceBounds(win, self->outer);
    utassert(outer.w == 40);
    TestSimulateClick(win, {outer.x + 10, outer.y + 10});
    TestDraw(win);
    Bounds inner = PopoverSurfaceBounds(win, self->inner);
    utassert(inner.w == 200);
    Point innerOnly = {inner.Right() - 2, inner.y + 2};
    utassert(!outer.Contains(innerOnly));
    TestSimulateClick(win, innerOnly);
    TestDraw(win);
    utassert(PopoverSurfaceBounds(win, self->outer).w == 40);
    utassert(PopoverSurfaceBounds(win, self->inner).w == 200);
    TestAppFree(app);
}

struct ControlledPopoverFocusView {
    Entity<PopoverState> state;
    FocusHandle outside;
    FocusHandle inside;
    bool open = false;

    static El* Render(ControlledPopoverFocusView* self, Ctx* cx) {
        PopoverSetOpen(cx, self->state, self->open);
        El* trigger = Div(cx->a)->Id(StrL("trigger"))->W(100)->H(28);
        El* content = Div(cx->a)->W(160)->H(40)->TrackFocus(self->inside);
        El* popup = gpui::Popover::New(cx, StrL("controlled"), self->state)
                        ->TrackedFocus(self->inside)
                        ->Trigger(trigger)
                        ->Content(content)
                        ->IntoEl();
        return Div(cx->a)
            ->FlexCol()
            ->Child(Div(cx->a)->W(100)->H(28)->TrackFocus(self->outside))
            ->Child(popup);
    }
};

// kit/tests/integration/popover_a11y.rs: synchronize the controlled flag
// during render, then publish the focus transition through the window queue.
static void ControlledPopoverMovesFocusAfterDrawing() {
    App* app = TestAppNew();
    BaseGlobalStateInit(app);
    auto entity = EntityNew<ControlledPopoverFocusView>(app);
    auto* view = entity.Get(app);
    view->state = EntityNewState<PopoverState>(app);
    view->outside = FocusHandleNew(app);
    view->inside = FocusHandleNew(app);
    Window* win = TestWindowOpen(app, entity, 420, 250);
    Ctx cx = {app, win, win->frameArena, entity.id};
    TestFocus(win, view->outside);
    view->open = true;
    Notify(&cx);
    TestDraw(win);
    utassert(FocusHandleIsFocused(win, view->outside));
    TestRunUntilParked(app);
    utassert(FocusHandleIsFocused(win, view->inside));

    view->open = false;
    Notify(&cx);
    TestDraw(win);
    utassert(!FocusHandleIsFocused(win, view->outside));
    TestRunUntilParked(app);
    utassert(FocusHandleIsFocused(win, view->outside));

    view->open = true;
    Notify(&cx);
    TestDraw(win);
    view->open = false;
    Notify(&cx);
    TestDraw(win);
    TestRunUntilParked(app);
    utassert(FocusHandleIsFocused(win, view->outside));
    TestAppFree(app);
}

struct FocusRestoreHarness {
    Entity<PopoverState> state;
    FocusHandle root;
    FocusHandle opener;
    FocusHandle inner;
    bool showOpener = true;
    // Whether `open` drives the popover, or its trigger does.
    bool controlled = false;
    bool open = false;

    static void OnFocusLost(FocusRestoreHarness* self, Ctx* cx,
                            const FocusLostEvent*) {
        FocusHandleFocus(cx->win, self->root);
    }

    static El* Render(FocusRestoreHarness* self, Ctx* cx) {
        if (self->controlled) {
            PopoverSetOpen(cx, self->state, self->open);
        }
        // Only an open popover mounts its content, as Rust's does.
        El* content = nullptr;
        if (PopoverIsOpen(cx, self->state)) {
            El* inner = Div(cx->a)->W(40)->H(40)->TrackFocus(self->inner);
            content = Div(cx->a)->Child(inner);
        }
        El* popup =
            gpui::Popover::New(cx, StrL("focus-restore-popover"), self->state)
                ->TrackedFocus(self->inner)
                ->Trigger(Div(cx->a)->Id(StrL("trigger"))->W(40)->H(20))
                ->Content(content)
                ->IntoEl();
        El* root = Div(cx->a)->SizeFull()->TrackFocus(self->root)->Child(popup);
        if (self->showOpener) {
            root->Child(Div(cx->a)->W(20)->H(20)->TrackFocus(self->opener));
        }
        return root;
    }
};

// Closes a popover whose opener left the tree while it was open, or that
// opened with nothing focused. The root, which is what the focus-lost listener
// focuses, has focus afterwards when `recover` installs that listener, and
// nothing has it otherwise.
static void CheckFocusAfterClose(bool controlled, bool openerFocused,
                                 bool recover) {
    App* app = TestAppNew();
    BaseInit(app);
    auto entity = EntityNew<FocusRestoreHarness>(app);
    FocusRestoreHarness* view = entity.Get(app);
    view->state = EntityNewState<PopoverState>(app);
    view->root = FocusHandleNew(app);
    view->opener = FocusHandleNew(app);
    view->inner = FocusHandleNew(app);
    view->controlled = controlled;
    Window* win = TestWindowOpen(app, entity, 400, 300);
    if (recover) {
        win->onFocusLost = ListenTo(entity, &FocusRestoreHarness::OnFocusLost);
    }
    Ctx cx = {app, win, win->frameArena, entity.id};
    auto update = [&]() {
        Notify(&cx);
        TestDraw(win);
        TestRunUntilParked(app);
        TestDraw(win);
    };
    update();
    if (openerFocused) {
        TestFocus(win, view->opener);
        update();
    }
    if (controlled) {
        view->open = true;
    } else {
        TestSimulateClick(win, {20, 10});
    }
    update();
    utassert(FocusHandleIsFocused(win, view->inner));

    if (openerFocused) {
        view->showOpener = false;
        update();
    }
    if (controlled) {
        view->open = false;
    } else {
        TestSimulateKeystrokes(win, "escape");
    }
    update();
    utassert(!view->state.Get(app)->open);
    utassert(FocusHandleIsFocused(win, view->root) == recover);
    utassert(WindowFocused(win).IsValid() == recover);
    TestAppFree(app);
}

// A handle outside the tree drops every key event, so focus must not go back
// to an opener that is gone, nor stay on the closed popover.
static void ClosingDoesNotRestoreFocusToARemovedOpener() {
    CheckFocusAfterClose(false, true, false);
    CheckFocusAfterClose(true, true, false);
}

// A controlled popover moves focus after the frame that dropped its content,
// when a focus-lost listener has already found focus a new place.
static void ClosingKeepsTheFocusAFocusLostListenerRecovered() {
    CheckFocusAfterClose(false, false, true);
    CheckFocusAfterClose(false, true, true);
    CheckFocusAfterClose(true, false, true);
    CheckFocusAfterClose(true, true, true);
}

void TestPopup() {
    TestSuite("popup");
    ClosingDoesNotRestoreFocusToARemovedOpener();
    ClosingKeepsTheFocusAFocusLostListenerRecovered();
    ControlledPopoverMovesFocusAfterDrawing();
    APressDismissesTheTooltipUntilThePointerLeaves();
    EscapeDismissesTheTooltipUntilThePointerLeaves();
    ClickingATriggerAwayDoesNotLeaveItsTooltip();
    APressOnARemovedTriggerEndsWhenThePointerMovesAway();
    TooltipsSwitchInBothDirections();
    SwitchingTooltipsUsesTheConfiguredMoveTransition(true);
    SwitchingTooltipsUsesTheConfiguredMoveTransition(false);
    LeavingATriggerDoesNotCancelTheNextTooltipDelay();
    ThePopupSurfaceBlocksThePanelItCovers();
    TheTopAnchorsTakeTheTopEdge();
    TheBottomAnchorsMatchUpstreamsSubtractedHeight();
    TheSideAnchorsFallBackToTheOrigin();
    PopupContentUsesThePinnedCornerMarginAndDeferredLayer();
    APopupInsideADialogJoinsThatDialogsLayer();
    AnchorAndOffsetPositionTheSurfaceOnEachTriggerEdge();
    TheSurfaceTakesAppearanceChildrenAndStyle();
    TriggerStyleIsAppliedToTheTriggerContainer();
    ArrowReservesSpaceWithoutChangingAnchorAlignment();
    AnchorDoesNotFlipWhenOffsetOrArrowIsEnabled();
    ArrowAlignmentUsesTheAnchorInsteadOfTriggerCenter();
    ArrowsPointTowardTheTriggerOnEveryResolvedSide();
    ArrowJoinCoversBothSidesOfTheSurfaceEdge();
    AClosedPopupAsksForNoFrameAndOpensAtOnce();
    PopupsExtendBeyondTheirWindowUnlessTurnedOff();
    APopupStaysInItsWindowWhenTheApplicationTurnsExtendingOff();
    TriggerCaptureEnablesContentOnTheNextFrame();
    PopoverOpenStateOwnsItsDeferredRegistration();
    ClosingAPopoverBlursWhenNothingWasFocused();
    PopoverOwnsOpenCallbacksAndOutsideDismissal();
    EnterInPopoverContentActivatesTheChild();
    APressInANestedPopupKeepsThePopoverOpen();
    APressInADefaultOpenNestedPopupKeepsItOpen();
    TooltipOverlayOwnsRequestsTransitionsAndPositioning();
    TooltipRequestOffsetAffectsPopupBounds();
    TooltipDelayOwnsAndCancelsPendingText();
    ShowDelayFollowsDefaultsAndRequestOverride();
    DisabledTooltipOverlayIgnoresEveryShowPath();
}
