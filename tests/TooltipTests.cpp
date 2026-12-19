/* Ported from crates/component/src/tooltip.rs.
 *
 * A pending or visible tooltip used to stay up when its trigger left the
 * tree without a pointer event. The frame that no longer paints that
 * trigger cancels it. A later trigger, and one that is still there, keep
 * theirs. */

#include "Test.h"

struct TipButtons {
    bool shown[2] = {true, false};
    int delay = 0;
    uint32_t action = 0;
    int rootNotifies = 0;

    static void OnRootNotify(TipButtons* self, Ctx*, const EntityId*) {
        self->rootNotifies++;
    }

    static El* Render(TipButtons* self, Ctx* cx) {
        // Absolute, as in tooltip.rs Buttons: removing one does not slide
        // the other out from under the pointer.
        El* row = Div(cx->a)->W(400)->H(200);
        if (self->shown[0]) {
            row->Child(component::Button::New(cx, StrL("a"))
                           ->Label(StrL("A"))
                           ->TooltipWithAction(StrL("First"), self->action,
                                               "TipButtons")
                           ->TooltipShowDelay(self->delay)
                           ->IntoEl()
                           ->Absolute()
                           ->Left(10)
                           ->Top(10)
                           ->W(80)
                           ->H(30));
        }
        if (self->shown[1]) {
            row->Child(component::Button::New(cx, StrL("b"))
                           ->Label(StrL("B"))
                           ->Tooltip(StrL("Second"))
                           ->TooltipShowDelay(self->delay)
                           ->IntoEl()
                           ->Absolute()
                           ->Left(110)
                           ->Top(10)
                           ->W(80)
                           ->H(30));
        }
        return row;
    }
};

static Window* OpenTips(App* app, Entity<TipButtons> buttons) {
    Window* win = TestWindowOpen(app, buttons, 400, 200);
    TestDraw(win);
    return win;
}

static bool TipVisible(Window* win);

struct SwitchTooltip {
    El* root = nullptr;
    static El* Render(SwitchTooltip* self, Ctx* cx) {
        self->root = component::Switch::New(cx, StrL("switch"))
                         ->Label(StrL("Airplane mode"))
                         ->Tooltip(StrL("Explain the switch"))
                         ->IntoEl();
        return Div(cx->a)->Pad(20)->Child(self->root);
    }
};

// switch.rs the_tooltip_covers_the_whole_switch_including_its_label.
static void TheTooltipCoversTheWholeSwitchIncludingItsLabel() {
    App* app = TestAppNew();
    component::Init(app);
    MotionSetReduced(true, app);
    auto view = EntityNew<SwitchTooltip>(app);
    Window* win = TestWindowOpen(app, view, 400, 200);
    TestDraw(win);
    El* root = view.Get(app)->root;
    El* track = root ? root->first : nullptr;
    El* label = track ? track->next : nullptr;
    utassert(label != nullptr);
    if (!label) {
        TestAppFree(app);
        return;
    }
    Bounds box = label->Bounds();
    TestSimulateMouseMove(win, {box.x + box.w / 2.f, box.y + box.h / 2.f});
    TestAdvanceClock(app, kTooltipShowDelayMs + 50);
    utassert(TipVisible(win));
    TestAppFree(app);
}

static bool TipVisible(Window* win) {
    const TooltipOverlay* overlay = TooltipShowing(win);
    return overlay && overlay->hasContent;
}

static bool TipPending(Window* win) {
    const TooltipOverlay* overlay = TooltipShowing(win);
    return overlay && overlay->hasPending;
}

struct MovingTooltipTrigger {
    float left = 10;
    static El* Render(MovingTooltipTrigger* self, Ctx* cx) {
        return Div(cx->a)->SizeFull()->Child(Div(cx->a)
                                                 ->PathClick(StrL("trigger"))
                                                 ->Absolute()
                                                 ->Left(self->left)
                                                 ->Top(10)
                                                 ->W(100)
                                                 ->H(30)
                                                 ->Tip(StrL("tip")));
    }
};

// crates/component/src/tooltip.rs:
// moving_a_hovered_trigger_dismisses_its_tooltip.
static void MovingAHoveredTriggerDismissesItsTooltip() {
    App* app = TestAppNew();
    component::Init(app);
    MotionSetReduced(true, app);
    auto view = EntityNew<MovingTooltipTrigger>(app);
    Window* win = TestWindowOpen(app, view, 400, 220);
    TestSimulateMouseMove(win, {50, 25});
    TestAdvanceClock(app, kTooltipShowDelayMs + 50);
    utassert(TipVisible(win));
    view.Get(app)->left = 20;
    TestDraw(win);
    TestRunUntilParked(app);
    utassert(!TipVisible(win));
    TestAppFree(app);
}

// moving_a_hovered_trigger_away_from_the_pointer_dismisses_its_tooltip.
// The pointer stays in the bounds the tooltip was anchored to.
static void MovingAHoveredTriggerAwayDismissesItsTooltip() {
    App* app = TestAppNew();
    component::Init(app);
    MotionSetReduced(true, app);
    auto view = EntityNew<MovingTooltipTrigger>(app);
    Window* win = TestWindowOpen(app, view, 400, 220);
    TestSimulateMouseMove(win, {50, 25});
    TestAdvanceClock(app, kTooltipShowDelayMs + 50);
    utassert(TipVisible(win));
    view.Get(app)->left = 200;
    TestDraw(win);
    TestRunUntilParked(app);
    utassert(!TipVisible(win));
    TestAppFree(app);
}

// removing_button_hides_visible_tooltip. A redraw while the button is
// still there keeps the tooltip. Removing the button drops it.
static void RemovingButtonHidesVisibleTooltip() {
    App* app = TestAppNew();
    component::Init(app);
    Entity<TipButtons> buttons = EntityNew<TipButtons>(app);
    Window* win = OpenTips(app, buttons);
    TestSimulateMouseMove(win, {20, 15});
    TestDraw(win);
    utassert(TipVisible(win));
    TestDraw(win);
    utassert(TipVisible(win));
    buttons.Get(app)->shown[0] = false;
    NotifyEntity(app, buttons.id, win);
    TestDraw(win);
    utassert(!TipVisible(win));
    TestAppFree(app);
}

// removing_button_cancels_pending_tooltip. The delay has not elapsed, so
// the removed trigger never builds a tooltip.
static void RemovingButtonCancelsPendingTooltip() {
    App* app = TestAppNew();
    component::Init(app);
    Entity<TipButtons> buttons = EntityNew<TipButtons>(app);
    buttons.Get(app)->delay = 500;
    Window* win = OpenTips(app, buttons);
    TestSimulateMouseMove(win, {20, 15});
    TestDraw(win);
    utassert(TipPending(win));
    utassert(!TipVisible(win));
    buttons.Get(app)->shown[0] = false;
    NotifyEntity(app, buttons.id, win);
    TestDraw(win);
    TestAdvanceClock(app, 500);
    TestDraw(win);
    utassert(!TipVisible(win));
    utassert(!TipPending(win));
    TestAppFree(app);
}

// pending_button_shows_after_deferred_work_drains. A trigger that stays
// builds its tooltip when the delay elapses.
static void PendingButtonShowsAfterTheDelay() {
    App* app = TestAppNew();
    component::Init(app);
    Entity<TipButtons> buttons = EntityNew<TipButtons>(app);
    buttons.Get(app)->delay = 500;
    Window* win = OpenTips(app, buttons);
    TestSimulateMouseMove(win, {20, 15});
    TestDraw(win);
    utassert(TipPending(win));
    TestAdvanceClock(app, 500);
    TestDraw(win);
    utassert(TipVisible(win));
    TestAppFree(app);
}

static void ActionTooltipKeepsTheShortcutThroughTheDelay() {
    App* app = TestAppNew();
    component::Init(app);
    uint32_t action = ActionOf(StrL("test::TooltipAction"));
    const KeyBinding bindings[] = {{"secondary-b", action, "TipButtons"}};
    KeymapBind(bindings, dimofi(bindings));
    auto buttons = EntityNew<TipButtons>(app);
    buttons.Get(app)->action = action;
    buttons.Get(app)->delay = 500;
    Window* win = OpenTips(app, buttons);
    TestSimulateMouseMove(win, {20, 15});
    TestDraw(win);
    utassert(TipPending(win));
    TestAdvanceClock(app, 500);
    TestDraw(win);
    const TooltipOverlay* overlay = TooltipShowing(win);
    utassert(overlay && overlay->hasContent &&
             StrEq(overlay->content.text, StrL("First")) &&
             StrEq(overlay->content.shortcut, PlatSecondaryIsCommand()
                                                  ? StrL("\u2318B")
                                                  : StrL("Ctrl+B")));
    TestAppFree(app);
    KeymapClear();
}

// removing_old_button_preserves_new_tooltip. The pointer has moved to the
// second button. Removing the first does not take the second's tooltip.
static void RemovingOldButtonPreservesNewTooltip() {
    App* app = TestAppNew();
    component::Init(app);
    Entity<TipButtons> buttons = EntityNew<TipButtons>(app);
    buttons.Get(app)->shown[1] = true;
    Window* win = OpenTips(app, buttons);
    TestSimulateMouseMove(win, {20, 15});
    TestDraw(win);
    utassert(TipVisible(win));
    TestSimulateMouseMove(win, {120, 15});
    TestDraw(win);
    utassert(TipVisible(win));
    utassert(StrEq(TooltipShowing(win)->content.text, StrL("Second")));
    buttons.Get(app)->shown[0] = false;
    NotifyEntity(app, buttons.id, win);
    TestDraw(win);
    utassert(TipVisible(win));
    utassert(StrEq(TooltipShowing(win)->content.text, StrL("Second")));
    TestAppFree(app);
}

// tooltip.rs: a_press_and_its_end_do_not_notify_the_window_state. The
// component window state lives on the Root plugin here.
static void APressAndItsEndDoNotNotifyTheWindowState() {
    App* app = TestAppNew();
    component::Init(app);
    auto buttons = EntityNew<TipButtons>(app);
    auto root = gpui::Root::New(app, nullptr, buttons.id);
    Window* win = TestWindowOpen(app, root, 400, 400);
    const Point at = {50, 25};
    const Point drift = {51, 25};
    TestSimulateMouseMove(win, at);
    TestAdvanceClock(app, 1000);
    TestDraw(win);
    utassert(TipVisible(win));

    ObserveTo(app, root, buttons, &TipButtons::OnRootNotify);
    TestSimulateMouseDown(win, at);
    TestSimulateMouseMove(win, drift, true, MouseButton::Left);
    TestSimulateMouseUp(win, drift);
    TestSimulateMouseMove(win, {300, 300});
    utassert(buttons.Get(app)->rootNotifies == 0);

    TestSimulateMouseMove(win, at);
    TestAdvanceClock(app, 1000);
    TestDraw(win);
    utassert(TipVisible(win));
    TestAppFree(app);
}

struct WrappingTooltip {
    Str text;
    Bounds surface;

    static El* Build(Ctx* cx, void* data) {
        auto* self = (WrappingTooltip*)data;
        El* tooltip =
            component::Tooltip::New(cx, self->text)->MaxW(200)->IntoEl();
        tooltip->first->BoundsOut(&self->surface);
        return tooltip;
    }

    static El* Render(WrappingTooltip*, Ctx* cx) {
        return Div(cx->a)->SizeFull();
    }
};

static Bounds WrappingTooltipBounds(Str text) {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<WrappingTooltip>(app);
    auto* self = view.Get(app);
    self->text = text;
    Window* win = TestWindowOpen(app, view, 500, 400);
    auto entity = EntityNew<TooltipOverlay>(app);
    win->tooltip = entity.id;
    Ctx cx = {app, win, win->frameArena, entity.id};
    auto request =
        TooltipRequest::New({10, 10, 100, 30}, &WrappingTooltip::Build, self);
    request.WithShowDelay(0);
    auto* overlay = entity.Get(app);
    overlay->enabled = true;
    overlay->RequestShow(request, win, &cx);
    TestDraw(win);
    Bounds surface = self->surface;
    TestAppFree(app);
    return surface;
}

static void LongTextWrapsWithinTheTooltipWidth() {
    Bounds shortTip = WrappingTooltipBounds(StrL("tip"));
    Bounds longTip =
        WrappingTooltipBounds(StrL("Band AD_WBGT_20240621T00-20240621T23 - "
                                   "WBGT [time=477499] with a few more words"));
    utassert(shortTip.h > 0.f && shortTip.w < 200.f);
    utassertnear(longTip.w, 200.f);
    utassert(longTip.h > shortTip.h * 2.f);
}

// kit/tests/integration/painted_text.rs rich_tooltips_paint_parsed_text.
static void RichTooltipsPaintParsedText() {
    struct RichTooltipView {
        bool html = false;

        static El* Render(RichTooltipView*, Ctx* cx) {
            return Div(cx->a)->SizeFull();
        }

        static El* Build(Ctx* cx, void* data) {
            auto* self = (RichTooltipView*)data;
            TextView* view =
                self->html
                    ? HtmlView(
                          cx,
                          StrL("<p><strong>Rendered HTML tooltip</strong></p>"))
                    : MarkdownView(cx, StrL("**Rendered Markdown tooltip**"));
            return component::Tooltip::New(cx, Text::FromView(view))->IntoEl();
        }
    };

    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<RichTooltipView>(app);
    auto* self = entity.Get(app);
    Window* win = TestWindowOpen(app, entity, 500, 300);
    auto overlay = EntityNew<TooltipOverlay>(app);
    win->tooltip = overlay.id;
    overlay.Get(app)->enabled = true;
    Ctx cx = {app, win, win->frameArena, overlay.id};
    for (bool html : {false, true}) {
        self->html = html;
        Bounds trigger = {10, html ? 120.f : 50.f, 100, 30};
        auto request =
            TooltipRequest::New(trigger, &RichTooltipView::Build, self);
        request.WithShowDelay(0);
        overlay.Get(app)->RequestShow(request, win, &cx);
        TestDraw(win);
        TestAdvanceClock(app, 1000);
        TestDraw(win);
        Str expected = html ? StrL("Rendered HTML tooltip")
                            : StrL("Rendered Markdown tooltip");
        StrBuilder visible;
        for (const TextHit& hit : win->paint.texts) {
            if (hit.contentMask
                    .Contains({hit.bounds.CenterX(), hit.bounds.CenterY()}))
                visible.Append(hit.text);
        }
        Str painted = visible.TakeStr();
        utassert(StrEq(painted, expected));
        StrFree(painted);
    }
    TestAppFree(app);
}

struct NestedTooltipTriggers {
    static El* Render(NestedTooltipTriggers*, Ctx* cx) {
        El* inner = component::Button::New(cx, StrL("inner"))
                        ->Label(StrL("Inner"))
                        ->Tooltip(StrL("inner tooltip"))
                        ->IntoEl()
                        ->Absolute()
                        ->Left(100)
                        ->Top(20)
                        ->W(100)
                        ->H(30);
        inner->rootTooltip = true;
        return Div(cx->a)->SizeFull()->Child(Div(cx->a)
                                                 ->PathClick(StrL("outer"))
                                                 ->W(300)
                                                 ->H(100)
                                                 ->Tip(StrL("outer tooltip"))
                                                 ->Child(inner));
    }
};

// tooltip.rs: a_managed_tooltip_hides_the_native_tooltip_around_it.
static void AManagedTooltipHidesTheNativeTooltipAroundIt() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<NestedTooltipTriggers>(app);
    auto root = ShellRoot::New(app, view.id);
    Window* win = TestWindowOpen(app, root, 400, 220);
    TestDraw(win);
    TestSimulateMouseMove(win, {20, 20});
    TestAdvanceClock(app, kTooltipShowDelayMs + 50);
    auto* outer = (TooltipOverlay*)EntityGet(app, win->tooltip);
    utassert(outer && outer->hasContent &&
             StrEq(outer->content.text, "outer tooltip"));
    TestSimulateMouseMove(win, {120, 30});
    TestAdvanceClock(app, kTooltipShowDelayMs + 50);
    auto* inner = (TooltipOverlay*)EntityGet(app, win->rootTooltip);
    utassert(inner && inner->hasContent &&
             StrEq(inner->content.text, "inner tooltip"));
    utassert(outer && !outer->hasContent && !outer->hasPending);
    utassert(TooltipShowing(win) == inner);
    TestSimulateMouseMove(win, {20, 20});
    TestAdvanceClock(app, kTooltipShowDelayMs + 50);
    utassert(outer && outer->hasContent);
    utassert(inner && !inner->hasContent && !inner->hasPending);
    TestAppFree(app);
}

// tooltip.rs a_press_away_dismisses_the_tooltip_during_its_grace_period and
// a_right_press_dismisses_the_tooltip.
static void AnyMousePressDismissesTheTooltip() {
    for (MouseButton button : {MouseButton::Left, MouseButton::Right}) {
        App* app = TestAppNew();
        component::Init(app);
        auto buttons = EntityNew<TipButtons>(app);
        auto root = gpui::Root::New(app, nullptr, buttons.id);
        Window* win = TestWindowOpen(app, root, 400, 400);
        Point at = {50, 25};
        TestSimulateMouseMove(win, at);
        TestAdvanceClock(app, 1000);
        TestDraw(win);
        utassert(TipVisible(win));
        if (button == MouseButton::Left) {
            at = {300, 300};
            TestSimulateMouseMove(win, at);
            TestDraw(win);
            utassert(TipVisible(win));
        }
        TestSimulateMouseDown(win, at, button);
        TestDraw(win);
        utassert(!TipVisible(win));
        TestAppFree(app);
    }
}

// Not in tooltip.rs: a finger's tap leaves the pointer resting on the
// trigger, and that shows no tooltip. The mouse moving brings them back.
static void AFingerShowsNoHoverTooltip() {
    App* app = TestAppNew();
    component::Init(app);
    Entity<TipButtons> buttons = EntityNew<TipButtons>(app);
    Window* win = OpenTips(app, buttons);
    win->pointerFromTouch = true;
    TestSimulateMouseMove(win, {20, 15});
    TestDraw(win);
    utassert(!TipVisible(win));
    utassert(!TipPending(win));
    win->pointerFromTouch = false;
    TestSimulateMouseMove(win, {300, 150});
    TestSimulateMouseMove(win, {20, 15});
    TestDraw(win);
    utassert(TipVisible(win));
    TestAppFree(app);
}

void TestTooltip() {
    TestSuite("tooltip");
    RemovingButtonHidesVisibleTooltip();
    MovingAHoveredTriggerDismissesItsTooltip();
    MovingAHoveredTriggerAwayDismissesItsTooltip();
    RemovingButtonCancelsPendingTooltip();
    PendingButtonShowsAfterTheDelay();
    ActionTooltipKeepsTheShortcutThroughTheDelay();
    RemovingOldButtonPreservesNewTooltip();
    APressAndItsEndDoNotNotifyTheWindowState();
    AnyMousePressDismissesTheTooltip();
    LongTextWrapsWithinTheTooltipWidth();
    RichTooltipsPaintParsedText();
    AManagedTooltipHidesTheNativeTooltipAroundIt();
    TheTooltipCoversTheWholeSwitchIncludingItsLabel();
    AFingerShowsNoHoverTooltip();
}
