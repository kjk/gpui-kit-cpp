/* The rule GPUI's on_click follows, which crates/base's controls are all
 * written against: the click comes from the release, not the press.
 *
 * Interactivity holds the press as `pending_mouse_down` and fires the click
 * from its mouse-up handler, where the button has to match and the pointer
 * has to still be over the element that took the press. checkbox.rs's
 * `enter_and_space_each_emit_once` and the button tests both lean on it —
 * a reader who presses a control and slides off has not clicked it. */

#include "Test.h"

static void AReleaseOnTheElementThatTookThePressIsAClick() {
    utassert(ClickFromRelease(true, 7, MouseButton::Left, false, 7,
                              MouseButton::Left));
    // The page itself is an element too: press and release on nothing is the
    // outside click an overlay dismisses on.
    utassert(ClickFromRelease(true, 0, MouseButton::Left, false, 0,
                              MouseButton::Left));
}

static void APressThatSlidOffIsNoClick() {
    // Off the button and onto the page.
    utassert(!ClickFromRelease(true, 7, MouseButton::Left, false, 0,
                               MouseButton::Left));
    // Onto a different element.
    utassert(!ClickFromRelease(true, 7, MouseButton::Left, false, 8,
                               MouseButton::Left));
    // And the other way about: a press on the page that came up over a button
    // does not click the button.
    utassert(!ClickFromRelease(true, 0, MouseButton::Left, false, 7,
                               MouseButton::Left));
}

// GPUI checks `event.button == mouse_down.button`, so a chord — one button
// down, the other released — is not a click for either of them.
static void OnlyTheButtonThatWentDownMakesTheClick() {
    utassert(!ClickFromRelease(true, 7, MouseButton::Left, false, 7,
                               MouseButton::Right));
    utassert(!ClickFromRelease(true, 7, MouseButton::Right, false, 7,
                               MouseButton::Left));
    utassert(ClickFromRelease(true, 7, MouseButton::Right, false, 7,
                              MouseButton::Right));
}

// A drag takes the release: GPUI hands the up to the drop and the click never
// runs, so dropping a tab where it came from is not also a click on it.
static void ADragTakesTheReleaseFromTheClick() {
    utassert(!ClickFromRelease(true, 7, MouseButton::Left, true, 7,
                               MouseButton::Left));
}

// pending_mouse_down being None: the scrollbar, the inspector and a
// non-focusing press each take the press for themselves, and the release that
// follows is nobody's click.
static void AReleaseWithNoPressWaitingIsNothing() {
    utassert(!ClickFromRelease(false, 7, MouseButton::Left, false, 7,
                               MouseButton::Left));
    utassert(!ClickFromRelease(false, 0, MouseButton::Left, false, 0,
                               MouseButton::Left));
}

// The keyboard half of the same rule, which div.rs arms on the enter or space
// key down and fires from the key up. `enter_and_space_use_one_native_keyboard
// _click_each` in button.rs sends each keystroke as a down and an up and
// expects one click out of the pair.
static void TheReleaseOfEnterOrSpaceOnTheFocusedElementIsAClick() {
    utassert(ClickFromKeyRelease(true, 3, 3, KeyReturn, false));
    utassert(ClickFromKeyRelease(true, 3, 3, KeySpace, false));
    // Nothing armed the press — the focused field ate the space as text, or
    // the chord ran an action — so the release makes nothing.
    utassert(!ClickFromKeyRelease(false, 3, 3, KeyReturn, false));
}

// A key that does not activate anything, coming up mid-press: GPUI treats
// that as an unclean activation and drops the pending press.
static void AnotherKeyComingUpIsNoClick() {
    utassert(!ClickFromKeyRelease(true, 3, 3, KeyEscape, false));
    utassert(!ClickFromKeyRelease(true, 3, 3, KeyTab, false));
}

// `!stroke.modifiers.modified()`: Ctrl-Enter is a shortcut, not the button
// being pressed.
static void AModifierMakesItAShortcutRatherThanAnActivation() {
    utassert(!ClickFromKeyRelease(true, 3, 3, KeyReturn, true));
    utassert(!ClickFromKeyRelease(true, 3, 3, KeySpace, true));
}

// The focus generation, which is what GPUI stamps the pending press with
// rather than the focus handle: focus that moved between the two halves — even
// away and back to the same element — leaves the release with no click to
// make.
static void FocusThatMovedBetweenTheHalvesTakesTheClick() {
    utassert(!ClickFromKeyRelease(true, 3, 4, KeyReturn, false));
    utassert(!ClickFromKeyRelease(true, 4, 3, KeySpace, false));
}

namespace {
struct MouseDownRecorder {
    int calls = 0;

    static void OnDown(MouseDownRecorder* self, Ctx*, const MouseDownEvent*) {
        self->calls++;
    }
};
} // namespace

// Tab::render and a disabled Toggle install a left-button mouse-down handler
// that only calls cx.stop_propagation(). The port represents that handler on
// the hitbox so it does not need to invent a widget-owned callback entity.
static void AControlCanOwnThePressWithoutACallback() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Entity<MouseDownRecorder> recorder =
        EntityNewState<MouseDownRecorder>(&app);

    HitRect outer = {};
    outer.bounds = {0, 0, 100, 100};
    outer.onMouseDown = ListenTo(recorder, &MouseDownRecorder::OnDown);
    VecAppend(win->paint.hits, outer);

    HitRect inner = {};
    inner.bounds = {10, 10, 50, 50};
    inner.parent = 0;
    inner.stopMouseDown = true;
    VecAppend(win->paint.hits, inner);

    PlatformInput press = {};
    press.kind = PlatformInputKind::MouseDown;
    press.mouseDown.button = MouseButton::Left;
    press.mouseDown.x = 20;
    press.mouseDown.y = 20;
    WindowDispatchInput(win, &press);
    utassert(recorder.Get(&app)->calls == 0);

    // Rust registers the barrier for MouseButton::Left, not every pointer
    // button. A right press still bubbles to the enclosing element.
    press.mouseDown.button = MouseButton::Right;
    WindowDispatchInput(win, &press);
    utassert(recorder.Get(&app)->calls == 1);

    VecReset(win->paint.hits);
    delete win;
    EntityDropAll(&app);
}

// CheckboxState::activated: mixed follows unchecked rather than cycling
// through a third value.
static void CheckboxActivationProducesTheControlledNextState() {
    utassert(CheckboxActivated(CheckboxState::Unchecked) ==
             CheckboxState::Checked);
    utassert(CheckboxActivated(CheckboxState::Indeterminate) ==
             CheckboxState::Checked);
    utassert(CheckboxActivated(CheckboxState::Checked) ==
             CheckboxState::Unchecked);
}

// Switch::on_change receives the next controlled bool, and a disabled switch
// owns the press so an enclosing settings row cannot activate instead.
static void SwitchActivationProducesTheControlledNextValue() {
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    Listener change =
        Listen(&cx, +[](void*, Ctx*, const ClickEvent*, int64_t) {});
    El* off = Switch::New(&cx, StrL("off"), false, false, change);
    El* on = Switch::New(&cx, StrL("on"), true, false, change);
    El* disabled = Switch::New(&cx, StrL("disabled"), false, true, change);
    utassert(off->listener.IsValid() && off->listener.HasArg() &&
             off->listener.arg == 1);
    utassert(on->listener.IsValid() && on->listener.HasArg() &&
             on->listener.arg == 0);
    utassert(!disabled->listener.IsValid() && disabled->stopMouseDown);
    ArenaDelete(a);
}

// switch.rs: long_labels_preserve_track_size_in_narrow_containers. In a
// 160px row a long label shrinks and wraps; the track keeps its size, and the
// label stays between the track and the container's edge.
static void LongLabelsPreserveTrackSizeInNarrowContainers() {
    App app;
    component::Init(&app);
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    const RuntimeStyle& th = RuntimeStyleNow(&app);
    struct Case {
        UiSize size;
        float w, h;
    };
    const Case cases[] = {{UiSize::Small, 28, 16},
                          {UiSize::Medium, 36, 20},
                          {UiSize::Large, 44, 24}};
    for (const Case& c : cases) {
        for (int checked = 0; checked < 2; checked++) {
            for (int disabled = 0; disabled < 2; disabled++) {
                El* sw = component::Switch::New(&cx, StrL("switch"))
                             ->WithSize(c.size)
                             ->Checked(checked != 0)
                             ->Disabled(disabled != 0)
                             ->Label(StrL("Automatically transcribe "
                                          "downloaded episodes"))
                             ->IntoEl();
                El* container = Div(a)->W(160)->Child(sw);
                LayoutEl(&win->paint, container, 0, 0, 400, 400, th.fontSize,
                         th.foreground);
                El* track = sw->first;
                El* label = track ? track->next : nullptr;
                utassert(track && label);
                if (!track || !label) continue;
                utassertnear(track->w, c.w);
                utassertnear(track->h, c.h);
                utassert(label->x >= track->x + track->w);
                utassert(label->x + label->w <=
                         container->x + container->w + 0.5f);
            }
        }
    }
    WindowKeyedFree(win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    delete win;
    ArenaDelete(a);
}

struct SwitchLabelSides {
    Bounds track[3] = {};
    Bounds label[3] = {};

    static El* Render(SwitchLabelSides* self, Ctx* cx) {
        component::Switch* switches[] = {
            component::Switch::New(cx, StrL("switch-default")),
            component::Switch::New(cx, StrL("switch-right"))
                ->LabelSide(Side::Right),
            component::Switch::New(cx, StrL("switch-left"))
                ->LabelSide(Side::Left),
        };
        El* root = Div(cx->a)->W(240)->FlexCol();
        for (int i = 0; i < dimofi(switches); i++) {
            El* control = switches[i]->Label(StrL("Airplane mode"))->IntoEl();
            control->first->BoundsOut(&self->track[i]);
            control->last->BoundsOut(&self->label[i]);
            root->Child(control);
        }
        return root;
    }
};

// switch.rs label_side_places_label_before_or_after_track.
static void LabelSidePlacesLabelBeforeOrAfterTrack() {
    for (bool rtl : {false, true}) {
        App* app = TestAppNew();
        component::Init(app);
        LayoutDirectionSetGlobal(
            app, rtl ? LayoutDirection::Rtl : LayoutDirection::Ltr);
        auto view = EntityNew<SwitchLabelSides>(app);
        TestWindowOpen(app, view, 400, 200);
        const SwitchLabelSides* state = view.Get(app);
        for (int i = 0; i < dimofi(state->track); i++) {
            const Bounds& track = state->track[i];
            const Bounds& label = state->label[i];
            utassert(track.w > 0 && label.w > 0);
            bool labelOnLeft = (i == 2) != rtl;
            utassert(labelOnLeft ? label.Right() <= track.x
                                 : label.x >= track.Right());
        }
        TestAppFree(app);
    }
}

struct DisabledSwitchMotionView {
    Bounds thumb = {};
    bool disabled = false;
    bool checked = false;

    static El* Render(DisabledSwitchMotionView* self, Ctx* cx) {
        El* control = component::Switch::New(cx, StrL("switch"))
                          ->Disabled(self->disabled)
                          ->Checked(self->checked)
                          ->IntoEl();
        control->first->first->BoundsOut(&self->thumb);
        return Div(cx->a)->Child(control);
    }
};

// switch.rs a_disabled_switch_adopts_the_new_thumb_position_without_animating.
static void DisabledSwitchSnapsToItsNewThumbPosition() {
    for (bool disabled : {false, true}) {
        App* app = TestAppNew();
        component::Init(app);
        MotionSetReduced(false, app);
        auto entity = EntityNew<DisabledSwitchMotionView>(app);
        auto* view = entity.Get(app);
        Window* win = TestWindowOpen(app, entity, 200, 100);
        // The absolute thumb's origin includes the C++ track border. The
        // intended travel from the unchecked position is 16 DIP.
        float targetX = view->thumb.x + 16.f;
        view->disabled = disabled;
        view->checked = true;
        TestDraw(win);
        utassert(view->thumb.w > 0);
        if (disabled) {
            utassertnear(view->thumb.x, targetX);
            view->disabled = false;
            TestDraw(win);
            utassertnear(view->thumb.x, targetX);
        } else {
            utassert(view->thumb.x < targetX);
        }
        TestAppFree(app);
    }
}

// switch.rs the_thumb_eases_all_the_way_to_its_resting_place.
static void TheSwitchThumbEasesAllTheWayToItsRestingPlace() {
    for (float rem : {16.f, 24.f}) {
        App* app = TestAppNew();
        component::Init(app);
        MotionSetReduced(false, app);
        auto entity = EntityNew<DisabledSwitchMotionView>(app);
        auto* view = entity.Get(app);
        Window* win = TestWindowOpen(app, entity, 200, 100, 1);
        WindowSetRemSize(win, rem);
        TestDraw(win);
        utassertnear(view->thumb.w, rem);
        utassertnear(view->thumb.h, rem);
        float rest = view->thumb.x + rem;
        view->checked = true;
        float last = 0;
        float beforeRest = 0;
        for (int i = 0; i < 240; i++) {
            TestDraw(win);
            last = view->thumb.x;
            float off = last - rest;
            if (off > 0.001f || off < -0.001f) beforeRest = last;
            TestAdvanceClock(app, 4);
        }
        utassertnear(last, rest);
        // The thumb must not jump to its resting place.
        float jump = rest - beforeRest;
        utassert(jump <= 0.5f && jump >= -0.5f);
        TestAppFree(app);
    }
}

// button.rs disabling_focused_button_preserves_bidirectional_traversal.
// Three buttons in paint order. The middle one disables itself on click.
struct DisableDuringFocus {
    bool disabled = false;
    int activations = 0;

    static void OnDisable(DisableDuringFocus* self, Ctx* cx,
                          const ClickEvent*) {
        self->disabled = true;
        self->activations++;
        Notify(cx);
    }

    static El* Render(DisableDuringFocus* self, Ctx* cx) {
        return Div(cx->a)
            ->SizeFull()
            ->Flex()
            ->Gap(8)
            ->Child(Button::New(cx, StrL("before"))->W(80)->H(28))
            ->Child(Button::New(cx, StrL("disable-self"), self->disabled,
                                Listen(cx, &DisableDuringFocus::OnDisable))
                        ->W(80)
                        ->H(28))
            ->Child(Button::New(cx, StrL("after"))->W(80)->H(28));
    }
};

struct FocusRingCapture {
    Rgba ink;
    Bounds first;
    int count = 0;

    static void Visit(FocusRingCapture* self,
                      const scene::PaintedShape& shape) {
        if (RgbaEq(shape.color, self->ink)) {
            if (self->count == 0) self->first = shape.bounds;
            self->count++;
        }
    }
};

int TestPaintFocusRings(Window* win, Bounds* first) {
    scene::FrameBegin(&win->paint);
    TestDraw(win);
    scene::FrameEnd(&win->paint, nullptr);
    FocusRingCapture capture = {};
    capture.ink = RgbaOpacity(RuntimeStyleNow(win->app).ring, 0.5f);
    scene::VisitPaintedShapes(
        &win->paint, MkFunc1(&FocusRingCapture::Visit, &capture), true);
    if (first) *first = capture.first;
    return capture.count;
}

struct SwitchFocusRingView {
    Bounds track;
    Bounds label;
    bool checked = false;
    bool showRing = true;
    int changes = 0;

    static void OnChange(SwitchFocusRingView* self, Ctx* cx, const ClickEvent*,
                         int64_t checked) {
        self->checked = checked != 0;
        self->changes++;
        Notify(cx);
    }

    static El* Render(SwitchFocusRingView* self, Ctx* cx) {
        El* control = component::Switch::New(cx, StrL("switch"))
                          ->Label(StrL("Airplane mode"))
                          ->Checked(self->checked)
                          ->FocusRing(self->showRing)
                          ->OnChange(Listen(cx, &SwitchFocusRingView::OnChange))
                          ->IntoEl();
        control->first->BoundsOut(&self->track);
        control->last->BoundsOut(&self->label);
        return Div(cx->a)->SizeFull()->Pad(24)->FlexCol()->ItemsStart()->Child(
            control);
    }
};

// switch.rs focus_not_from_the_keyboard_draws_no_ring,
// focus_ring_hugs_the_track_when_the_switch_is_focused, and
// focus_ring_can_be_turned_off.
static void SwitchPaintsItsTrackRingOnlyInKeyboardModality() {
    App* app = TestAppNew();
    component::Init(app);
    LayoutDirectionSetGlobal(app, LayoutDirection::Ltr);
    auto entity = EntityNew<SwitchFocusRingView>(app);
    auto* view = entity.Get(app);
    Window* win = TestWindowOpen(app, entity, 300, 180);
    utassert(TestPaintFocusRings(win) == 0);

    int focus = FocusNext(win, 0, false);
    utassert(focus != 0 && WindowFocusedId(win) == focus);
    utassert(!WindowLastInputWasKeyboard(win));
    utassert(TestPaintFocusRings(win) == 0);

    TestSimulateKeystrokes(win, "tab");
    utassert(WindowLastInputWasKeyboard(win) && WindowFocusedId(win) == focus);
    Bounds ring;
    utassert(TestPaintFocusRings(win, &ring) == 1);
    utassertnear(ring.x, view->track.x - kFocusRingWidth);
    utassertnear(ring.w, view->track.w + 2 * kFocusRingWidth);
    utassert(ring.Right() < view->label.x);

    TestSimulateClick(win, {view->track.CenterX(), view->track.CenterY()});
    utassert(view->checked && view->changes == 1);
    utassert(!WindowLastInputWasKeyboard(win) && WindowFocusedId(win) == focus);
    utassert(TestPaintFocusRings(win) == 0);

    TestSimulateKeystrokes(win, "tab");
    utassert(TestPaintFocusRings(win) == 1);
    view->showRing = false;
    utassert(TestPaintFocusRings(win) == 0);
    utassert(WindowFocusedId(win) == focus);
    TestAppFree(app);
}

static void PressTransitionKey(Window* win, int key, bool shift) {
    WindowKeyDown(win, key, shift, false, false);
    WindowKeyUp(win, key, shift, false, false);
    TestDraw(win);
}

static void DisablingFocusedButtonPreservesBidirectionalTraversal() {
    struct Dir {
        bool shift;
        int expected;
        bool backShift;
        int opposite;
    };
    // tab -> after, shift-tab skips back to before; and the reverse.
    const Dir dirs[] = {{false, 2, true, 0}, {true, 0, false, 2}};
    for (const Dir& dir : dirs) {
        App* app = TestAppNew();
        Entity<DisableDuringFocus> controls =
            EntityNew<DisableDuringFocus>(app);
        Window* win = TestWindowOpen(app, controls);
        utassert(len(win->focusEls) == 3);
        int ids[3] = {win->focusEls[0].id, win->focusEls[1].id,
                      win->focusEls[2].id};
        WindowSetFocusId(win, ids[0]);
        TestDraw(win);
        utassert(win->focusId == ids[0]);
        PressTransitionKey(win, KeyTab, false);
        utassert(win->focusId == ids[1]);
        PressTransitionKey(win, KeySpace, false);
        DisableDuringFocus* self = controls.Get(app);
        utassert(self && self->disabled && self->activations == 1);
        utassert(win->focusId == ids[1]);
        utassert(len(win->focusEls) == 3 && !win->focusEls[1].tabStop);
        PressTransitionKey(win, KeyReturn, false);
        PressTransitionKey(win, KeySpace, false);
        utassert(controls.Get(app)->activations == 1);
        PressTransitionKey(win, KeyTab, dir.shift);
        utassert(win->focusId == ids[dir.expected]);
        PressTransitionKey(win, KeyTab, dir.backShift);
        utassert(win->focusId == ids[dir.opposite]);
        self = controls.Get(app);
        self->disabled = false;
        NotifyEntity(app, controls.id, win);
        TestDraw(win);
        utassert(len(win->focusEls) == 3 && win->focusEls[1].tabStop);
        PressTransitionKey(win, KeyTab, dir.shift);
        utassert(win->focusId == ids[1]);
        TestAppFree(app);
    }
}

// A listener's argument is 64 bits on every target: a page or a count past
// 2^31 that a component hands it arrives whole, wasm32 included.
static void AListenerArgumentIsSixtyFourBits() {
    static_assert(sizeof(Listener{}.arg) == 8, "listener argument width");
    Listener l;
    l.SetFn(&AListenerArgumentIsSixtyFourBits);
    Listener bound = ListenerArg(l, 5000000000LL);
    utassert(bound.arg == 5000000000LL && bound.ArgBound());
}

// checkbox.rs: the_check_mark_asks_the_icon_resolver_for_its_path. The
// tick is an IconEl, not component::Icon, so only the paint-time ask
// proves the check went through the hook.
struct CheckAsked {
    Str paths[32] = {};
    int n = 0;
    Arena* a = nullptr;
};

static bool CheckResolverRecords(Str path, const App*, void* user, Str*) {
    CheckAsked* asked = (CheckAsked*)user;
    if (asked->n < 32) {
        asked->paths[asked->n++] = StrDup(asked->a, path);
    }
    return false;
}

struct CheckedHarness {
    static El* Render(CheckedHarness*, Ctx* cx) {
        return component::Checkbox::New(cx, StrL("checked"))
            ->Checked(true)
            ->IntoEl();
    }
};

static bool CheckAskedContains(const CheckAsked& asked, Str path) {
    for (int i = 0; i < asked.n; i++) {
        if (base::StrEq(asked.paths[i], path)) {
            return true;
        }
    }
    return false;
}

static void TheCheckMarkAsksTheIconResolverForItsPath() {
    bool wasReduced = MotionReduced();
    MotionSetReduced(true);
    App* app = TestAppNew();
    utassert(app);
    if (!app) {
        MotionSetReduced(wasReduced);
        return;
    }
    component::Init(app);
    Arena* a = ArenaNew();
    CheckAsked asked = {};
    asked.a = a;
    component::SetIconResolver(app, &CheckResolverRecords, &asked);
    Entity<CheckedHarness> view = EntityNew<CheckedHarness>(app);
    Window* win = TestWindowOpen(app, view);
    TestDraw(win);
    utassert(CheckAskedContains(asked, IconNamePath(IconName::Check)));
    TestAppFree(app);
    ArenaDelete(a);
    MotionSetReduced(wasReduced);
}

struct ButtonSecondaryPressView {
    FocusHandle button;
    int parentPresses = 0;

    static void OnPress(ButtonSecondaryPressView* self, Ctx*,
                        const MouseDownEvent* ev) {
        if (ev->button == MouseButton::Right ||
            ev->button == MouseButton::Middle) {
            self->parentPresses++;
        }
    }

    static El* Render(ButtonSecondaryPressView* self, Ctx* cx) {
        if (!self->button.IsValid()) self->button = FocusHandleNew(cx);
        return Div(cx->a)
            ->W(100)
            ->H(100)
            ->OnMouseDown(Listen(cx, &ButtonSecondaryPressView::OnPress))
            ->Child(component::Button::New(cx, StrL("non-left"))
                        ->TrackFocus(self->button)
                        ->IntoEl()
                        ->SizeFull());
    }
};

// button/button.rs non_left_press_does_not_focus_button.
static void NonLeftPressDoesNotFocusButton() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<ButtonSecondaryPressView>(app);
    Window* win = TestWindowOpen(app, view, 200, 100, 1);
    auto* self = view.Get(app);
    const MouseButton buttons[] = {MouseButton::Right, MouseButton::Middle};
    for (MouseButton button : buttons) {
        TestSimulateMouseDown(win, {10, 10}, button);
        TestSimulateMouseUp(win, {10, 10}, button);
        utassert(!FocusHandleIsFocused(win, self->button));
    }
    utassert(self->parentPresses == 2);
    TestAppFree(app);
}

struct CheckboxLineHeightHarness {
    Bounds lines[4];
    Bounds rows[4];
    static El* Render(CheckboxLineHeightHarness* self, Ctx* cx) {
        El* root = Div(cx->a)->FlexCol();
        const UiSize sizes[] = {UiSize::XSmall, UiSize::Small, UiSize::Medium,
                                UiSize::Large};
        for (int i = 0; i < dimofi(sizes); i++) {
            El* line = TextEl(cx->a, StrL("Remember me"))
                           ->Font(UiInputFontPx(sizes[i]))
                           ->LineHeight(1.25f);
            line->boundsOut = &self->lines[i];
            root->Child(line);
            El* row = component::Checkbox::New(cx, fmt("check-%d", i))
                          ->Label(StrL("Remember me"))
                          ->WithSize(sizes[i])
                          ->IntoEl();
            row->boundsOut = &self->rows[i];
            root->Child(row);
        }
        return root;
    }
};

// crates/component/src/checkbox.rs:
// a_checkbox_row_is_no_taller_than_its_label_line.
static void ACheckboxRowIsNoTallerThanItsLabelLine() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<CheckboxLineHeightHarness>(app);
    TestWindowOpen(app, view, 400, 250);
    auto* self = view.Get(app);
    for (int i = 0; i < dimofi(self->rows); i++) {
        utassert(self->lines[i].h > 0);
        utassertnear(self->rows[i].h, self->lines[i].h);
    }
    TestAppFree(app);
}

void TestClick() {
    TestSuite("click");
    NonLeftPressDoesNotFocusButton();
    AReleaseOnTheElementThatTookThePressIsAClick();
    APressThatSlidOffIsNoClick();
    OnlyTheButtonThatWentDownMakesTheClick();
    ADragTakesTheReleaseFromTheClick();
    AReleaseWithNoPressWaitingIsNothing();
    TheReleaseOfEnterOrSpaceOnTheFocusedElementIsAClick();
    AnotherKeyComingUpIsNoClick();
    AModifierMakesItAShortcutRatherThanAnActivation();
    FocusThatMovedBetweenTheHalvesTakesTheClick();
    AControlCanOwnThePressWithoutACallback();
    CheckboxActivationProducesTheControlledNextState();
    ACheckboxRowIsNoTallerThanItsLabelLine();
    TheCheckMarkAsksTheIconResolverForItsPath();
    SwitchActivationProducesTheControlledNextValue();
    LongLabelsPreserveTrackSizeInNarrowContainers();
    LabelSidePlacesLabelBeforeOrAfterTrack();
    DisabledSwitchSnapsToItsNewThumbPosition();
    TheSwitchThumbEasesAllTheWayToItsRestingPlace();
    SwitchPaintsItsTrackRingOnlyInKeyboardModality();
    DisablingFocusedButtonPreservesBidirectionalTraversal();
    AListenerArgumentIsSixtyFourBits();
}
