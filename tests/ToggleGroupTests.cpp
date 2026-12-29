/* Ported from crates/base/src/toggle_group.rs. */

#include "Test.h"

namespace {

struct ToggleChange {
    int ix = 0;
    bool pressed = false;
};

struct ToggleFocusHarness {
    Axis axis = Axis::Horizontal;
    bool pressed[4] = {};
    bool disabled[4] = {};
    bool optedOut[4] = {};
    ToggleChange changes[8] = {};
    int nChanges = 0;
    FocusHandle before = {};
    FocusHandle toggles[4] = {};
    FocusHandle after = {};

    static void OnChange(ToggleFocusHarness* self, Ctx* cx, const ClickEvent*,
                         int64_t pressed) {
        int ix = -1;
        for (int i = 0; i < 4; i++) {
            if (FocusHandleIsFocused(cx->win, self->toggles[i])) ix = i;
        }
        if (ix < 0) return;
        if (self->nChanges < 8) {
            self->changes[self->nChanges++] = ToggleChange{ix, pressed != 0};
        }
        self->pressed[ix] = pressed != 0;
        Notify(cx);
    }

    static El* Render(ToggleFocusHarness* self, Ctx* cx) {
        static const char* ids[] = {"toggle-0", "toggle-1", "toggle-2",
                                    "toggle-3"};
        El* wrap = Div(cx->a);
        for (int ix = 0; ix < 4; ix++) {
            wrap->Child(Toggle::New(cx, Str(ids[ix]), self->pressed[ix],
                                    self->disabled[ix], Listen(cx, &OnChange),
                                    nullptr, nullptr, 5, !self->optedOut[ix],
                                    self->toggles[ix])
                            ->W(20)
                            ->H(20));
        }
        return Div(cx->a)
            ->Child(Div(cx->a)
                        ->Id(StrL("before"))
                        ->W(10)
                        ->H(10)
                        ->TrackFocus(self->before)
                        ->TabStop(true))
            ->Child(ToggleGroup::New(cx, StrL("group"), self->axis)
                        ->Child(wrap))
            ->Child(Div(cx->a)
                        ->Id(StrL("after"))
                        ->W(10)
                        ->H(10)
                        ->TrackFocus(self->after)
                        ->TabStop(true));
    }
};

struct ToggleFixture {
    App* app = nullptr;
    Window* win = nullptr;
    Entity<ToggleFocusHarness> view = {};

    ToggleFocusHarness* State() { return view.Get(app); }

    void Draw() {
        TestRunUntilParked(app);
        TestDraw(win);
    }

    void Tab() {
        FocusNext(win, 0, false);
        Draw();
    }

    void ShiftTab() {
        FocusNext(win, 0, true);
        Draw();
    }

    void Focus(int ix) {
        TestFocus(win, State()->toggles[ix]);
        Draw();
    }

    int Focused() {
        ToggleFocusHarness* state = State();
        for (int i = 0; i < 4; i++) {
            if (FocusHandleIsFocused(win, state->toggles[i])) return i;
        }
        return -1;
    }

    int FocusAfter(const char* keys) {
        TestSimulateKeystrokes(win, keys);
        Draw();
        return Focused();
    }

    void Press(const char* key, int vk) {
        TestSimulateKeystrokes(win, key);
        WindowKeyUp(win, vk, false, false, false, false, false);
        Draw();
    }
};

static ToggleFixture OpenToggleFixture(Axis axis, const int* pressed,
                                       int nPressed, const int* disabled,
                                       int nDisabled, const int* optedOut,
                                       int nOptedOut) {
    ToggleFixture f;
    f.app = TestAppNew();
    f.view = EntityNew<ToggleFocusHarness>(f.app);
    ToggleFocusHarness* state = f.view.Get(f.app);
    state->axis = axis;
    for (int i = 0; i < nPressed; i++) state->pressed[pressed[i]] = true;
    for (int i = 0; i < nDisabled; i++) state->disabled[disabled[i]] = true;
    for (int i = 0; i < nOptedOut; i++) state->optedOut[optedOut[i]] = true;
    state->before = FocusHandleNew(f.app);
    state->after = FocusHandleNew(f.app);
    for (int i = 0; i < 4; i++) state->toggles[i] = FocusHandleNew(f.app);
    f.win = TestWindowOpen(f.app, f.view, 240, 80, 1);
    TestFocus(f.win, state->before);
    f.Draw();
    return f;
}

static ToggleFixture OpenToggleFixture(Axis axis, const int* pressed,
                                       int nPressed, const int* disabled,
                                       int nDisabled) {
    return OpenToggleFixture(axis, pressed, nPressed, disabled, nDisabled,
                             nullptr, 0);
}

// toggle_group.rs tab_enters_on_the_pressed_toggle_and_leaves_with_one_press.
static void TabEntersOnThePressedToggleAndLeavesWithOnePress() {
    int pressed[] = {1, 3};
    ToggleFixture f =
        OpenToggleFixture(Axis::Horizontal, pressed, 2, nullptr, 0);
    f.Tab();
    utassert(f.Focused() == 1);
    f.Tab();
    utassert(FocusHandleIsFocused(f.win, f.State()->after));
    f.ShiftTab();
    utassert(f.Focused() == 1);
    f.ShiftTab();
    utassert(FocusHandleIsFocused(f.win, f.State()->before));
    TestAppFree(f.app);
}

// toggle_group.rs
// without_a_pressed_toggle_the_first_enabled_toggle_is_the_stop.
static void WithoutAPressedToggleTheFirstEnabledToggleIsTheStop() {
    int disabled[] = {0};
    ToggleFixture f =
        OpenToggleFixture(Axis::Horizontal, nullptr, 0, disabled, 1);
    f.Tab();
    utassert(f.Focused() == 1);
    f.Tab();
    utassert(FocusHandleIsFocused(f.win, f.State()->after));
    TestAppFree(f.app);
}

// toggle_group.rs a_disabled_pressed_toggle_is_not_the_stop.
static void ADisabledPressedToggleIsNotTheStop() {
    int pressed[] = {2};
    int disabled[] = {2};
    ToggleFixture f =
        OpenToggleFixture(Axis::Horizontal, pressed, 1, disabled, 1);
    f.Tab();
    utassert(f.Focused() == 0);
    f.Tab();
    utassert(FocusHandleIsFocused(f.win, f.State()->after));
    TestAppFree(f.app);
}

// toggle_group.rs a_toggle_that_opts_out_is_never_the_stop.
static void AToggleThatOptsOutIsNeverTheStop() {
    int pressed[] = {0};
    int opted[] = {0, 1};
    ToggleFixture f =
        OpenToggleFixture(Axis::Horizontal, pressed, 1, nullptr, 0, opted, 2);
    f.Tab();
    utassert(f.Focused() == 2);
    utassert(f.FocusAfter("left") == 1);
    f.Tab();
    utassert(f.Focused() == 2);
    f.Tab();
    utassert(FocusHandleIsFocused(f.win, f.State()->after));
    TestAppFree(f.app);
}

// toggle_group.rs a_group_of_toggles_that_opt_out_is_no_tab_stop.
static void AGroupOfTogglesThatOptOutIsNoTabStop() {
    int pressed[] = {1};
    int opted[] = {0, 1, 2, 3};
    ToggleFixture f =
        OpenToggleFixture(Axis::Horizontal, pressed, 1, nullptr, 0, opted, 4);
    f.Tab();
    utassert(FocusHandleIsFocused(f.win, f.State()->after));
    f.ShiftTab();
    utassert(FocusHandleIsFocused(f.win, f.State()->before));
    f.Focus(1);
    f.Tab();
    utassert(FocusHandleIsFocused(f.win, f.State()->after));
    f.ShiftTab();
    utassert(FocusHandleIsFocused(f.win, f.State()->before));
    TestAppFree(f.app);
}

// toggle_group.rs arrows_move_focus_skip_disabled_toggles_and_wrap.
static void ArrowsMoveFocusSkipDisabledTogglesAndWrap() {
    int pressed[] = {0};
    int disabled[] = {2};
    ToggleFixture f =
        OpenToggleFixture(Axis::Horizontal, pressed, 1, disabled, 1);
    f.Focus(0);
    utassert(f.FocusAfter("right") == 1);
    utassert(f.FocusAfter("right") == 3);
    utassert(f.FocusAfter("right") == 0);
    utassert(f.FocusAfter("left") == 3);
    utassert(f.FocusAfter("left") == 1);
    utassert(f.FocusAfter("down") == 1);
    utassert(f.FocusAfter("up") == 1);
    TestAppFree(f.app);
}

// toggle_group.rs moving_inside_the_group_keeps_it_a_single_stop.
static void MovingInsideTheGroupKeepsItASingleStop() {
    int pressed[] = {1};
    ToggleFixture f =
        OpenToggleFixture(Axis::Horizontal, pressed, 1, nullptr, 0);
    f.Tab();
    utassert(f.FocusAfter("right") == 2);
    f.ShiftTab();
    utassert(FocusHandleIsFocused(f.win, f.State()->before));
    f.Tab();
    utassert(f.FocusAfter("left") == 0);
    f.Tab();
    utassert(FocusHandleIsFocused(f.win, f.State()->after));
    TestAppFree(f.app);
}

// toggle_group.rs moving_focus_does_not_press_but_enter_and_space_do.
static void MovingFocusDoesNotPressButEnterAndSpaceDo() {
    int pressed[] = {0};
    ToggleFixture f =
        OpenToggleFixture(Axis::Horizontal, pressed, 1, nullptr, 0);
    f.Focus(0);
    utassert(f.FocusAfter("right") == 1);
    utassert(f.FocusAfter("end") == 3);
    utassert(f.FocusAfter("home left left") == 2);
    utassert(f.State()->nChanges == 0);
    f.Press("space", KeySpace);
    f.Press("enter", KeyReturn);
    ToggleFocusHarness* state = f.State();
    utassert(state->nChanges == 2);
    utassert(state->changes[0].ix == 2 && state->changes[0].pressed);
    utassert(state->changes[1].ix == 2 && !state->changes[1].pressed);
    utassert(f.Focused() == 2);
    TestAppFree(f.app);
}

// toggle_group.rs home_and_end_reach_the_outer_enabled_toggles.
static void HomeAndEndReachTheOuterEnabledToggles() {
    int pressed[] = {1};
    int disabled[] = {0};
    ToggleFixture f =
        OpenToggleFixture(Axis::Horizontal, pressed, 1, disabled, 1);
    f.Focus(1);
    utassert(f.FocusAfter("end") == 3);
    utassert(f.FocusAfter("home") == 1);
    TestAppFree(f.app);
}

// toggle_group.rs a_vertical_group_moves_with_up_and_down.
static void AVerticalGroupMovesWithUpAndDown() {
    int pressed[] = {0};
    ToggleFixture f = OpenToggleFixture(Axis::Vertical, pressed, 1, nullptr, 0);
    f.Focus(0);
    utassert(f.FocusAfter("down") == 1);
    utassert(f.FocusAfter("up up") == 3);
    utassert(f.FocusAfter("left") == 3);
    utassert(f.FocusAfter("right") == 3);
    TestAppFree(f.app);
}

// toggle_group.rs left_and_right_follow_the_global_rtl_direction.
static void LeftAndRightFollowTheGlobalRtlDirection() {
    int pressed[] = {0};
    ToggleFixture f =
        OpenToggleFixture(Axis::Horizontal, pressed, 1, nullptr, 0);
    LayoutDirectionSetGlobal(f.app, LayoutDirection::Rtl);
    f.Focus(0);
    utassert(f.FocusAfter("left") == 1);
    utassert(f.FocusAfter("right") == 0);
    TestAppFree(f.app);
}

// toggle_group.rs keys_with_modifiers_are_left_alone.
static void KeysWithModifiersAreLeftAlone() {
    int pressed[] = {1};
    ToggleFixture f =
        OpenToggleFixture(Axis::Horizontal, pressed, 1, nullptr, 0);
    f.Focus(1);
    const char* keys[] = {"shift-right", "ctrl-right", "alt-left", "cmd-end"};
    for (const char* key : keys) {
        utassert(f.FocusAfter(key) == 1);
    }
    utassert(f.FocusAfter("right") == 2);
    TestAppFree(f.app);
}

struct ToolbarToggleHarness {
    FocusHandle leading = {};
    FocusHandle toggles[4] = {};
    FocusHandle trailing = {};

    static El* Render(ToolbarToggleHarness* self, Ctx* cx) {
        Toolbar* bar = Toolbar::New(cx, StrL("toolbar"));
        bar->Child(Div(cx->a)
                       ->Id(StrL("leading"))
                       ->W(10)
                       ->H(10)
                       ->TrackFocus(self->leading)
                       ->TabStop(true));
        El* group = ToggleGroup::New(cx, StrL("group"));
        for (int ix = 0; ix < 4; ix++) {
            static const char* ids[] = {"toggle-0", "toggle-1", "toggle-2",
                                        "toggle-3"};
            group->Child(Toggle::New(cx, Str(ids[ix]), ix == 1, ix == 2, {},
                                     nullptr, nullptr, 0, true,
                                     self->toggles[ix])
                             ->W(20)
                             ->H(20));
        }
        bar->Child(group);
        bar->Child(Div(cx->a)
                       ->Id(StrL("trailing"))
                       ->W(10)
                       ->H(10)
                       ->TrackFocus(self->trailing)
                       ->TabStop(true));
        return bar->IntoEl();
    }
};

static const char* ToolbarFocused(Window* win, ToolbarToggleHarness* state) {
    if (FocusHandleIsFocused(win, state->leading)) return "leading";
    if (FocusHandleIsFocused(win, state->toggles[0])) return "toggle 0";
    if (FocusHandleIsFocused(win, state->toggles[1])) return "toggle 1";
    if (FocusHandleIsFocused(win, state->toggles[3])) return "toggle 3";
    if (FocusHandleIsFocused(win, state->trailing)) return "trailing";
    return nullptr;
}

// toggle_group.rs a_toolbar_moves_through_the_group_and_past_it.
static void AToolbarMovesThroughTheGroupAndPastIt() {
    App* app = TestAppNew();
    Entity<ToolbarToggleHarness> view = EntityNew<ToolbarToggleHarness>(app);
    ToolbarToggleHarness* state = view.Get(app);
    state->leading = FocusHandleNew(app);
    state->trailing = FocusHandleNew(app);
    for (int i = 0; i < 4; i++) state->toggles[i] = FocusHandleNew(app);
    Window* win = TestWindowOpen(app, view, 280, 80, 1);
    TestFocus(win, state->leading);
    TestDraw(win);
    const char* right[] = {"toggle 0", "toggle 1", "toggle 3", "trailing",
                           "leading"};
    for (const char* expected : right) {
        TestSimulateKeystrokes(win, "right");
        TestDraw(win);
        utassert(StrEq(Str(ToolbarFocused(win, state)), Str(expected)));
    }
    const char* left[] = {"trailing", "toggle 3", "toggle 1", "toggle 0",
                          "leading"};
    for (const char* expected : left) {
        TestSimulateKeystrokes(win, "left");
        TestDraw(win);
        utassert(StrEq(Str(ToolbarFocused(win, state)), Str(expected)));
    }
    TestAppFree(app);
}

struct GroupView {
    FocusHandle toggles[3] = {};

    static El* Render(GroupView* self, Ctx* cx) {
        El* group = ToggleGroup::New(cx, StrL("group"));
        for (int ix = 0; ix < 3; ix++) {
            static const char* ids[] = {"toggle-0", "toggle-1", "toggle-2"};
            group
                ->Child(Toggle::New(cx, Str(ids[ix]), false, false, {}, nullptr,
                                    nullptr, 0, true, self->toggles[ix])
                            ->W(20)
                            ->H(20));
        }
        return group;
    }
};

struct CachedToolbarHarness {
    FocusHandle leading = {};
    Entity<GroupView> group = {};
    FocusHandle trailing = {};

    static El* Render(CachedToolbarHarness* self, Ctx* cx) {
        Toolbar* bar = Toolbar::New(cx, StrL("toolbar"));
        bar->Child(Div(cx->a)
                       ->Id(StrL("leading"))
                       ->W(10)
                       ->H(10)
                       ->TrackFocus(self->leading)
                       ->TabStop(true));
        // The view cache is not ported, so the group is a child view that
        // this frame builds with the toolbar. The toolbar still has to walk
        // through it.
        bar->Child(EntityRender(cx->app, cx->win, cx->a, self->group.id));
        bar->Child(Div(cx->a)
                       ->Id(StrL("trailing"))
                       ->W(10)
                       ->H(10)
                       ->TrackFocus(self->trailing)
                       ->TabStop(true));
        return bar->IntoEl();
    }
};

// toggle_group.rs a_toolbar_moves_through_a_group_in_a_cached_view.
static void AToolbarMovesThroughAGroupInACachedView() {
    App* app = TestAppNew();
    Entity<CachedToolbarHarness> view = EntityNew<CachedToolbarHarness>(app);
    CachedToolbarHarness* state = view.Get(app);
    state->leading = FocusHandleNew(app);
    state->trailing = FocusHandleNew(app);
    state->group = EntityNew<GroupView>(app);
    GroupView* group = state->group.Get(app);
    for (int i = 0; i < 3; i++) group->toggles[i] = FocusHandleNew(app);
    Window* win = TestWindowOpen(app, view, 280, 80, 1);
    TestFocus(win, state->leading);
    TestDraw(win);
    FocusHandle stops[5] = {state->leading, group->toggles[0],
                            group->toggles[1], group->toggles[2],
                            state->trailing};
    int right[] = {1, 2, 3, 4, 0, 1};
    int left[] = {0, 4, 3, 2, 1, 0};
    for (int expected : right) {
        TestSimulateKeystrokes(win, "right");
        TestDraw(win);
        int focused = -1;
        for (int i = 0; i < 5; i++) {
            if (FocusHandleIsFocused(win, stops[i])) focused = i;
        }
        utassert(focused == expected);
    }
    for (int expected : left) {
        TestSimulateKeystrokes(win, "left");
        TestDraw(win);
        int focused = -1;
        for (int i = 0; i < 5; i++) {
            if (FocusHandleIsFocused(win, stops[i])) focused = i;
        }
        utassert(focused == expected);
    }
    TestAppFree(app);
}

struct StandaloneHarness {
    FocusHandle first = {};
    FocusHandle second = {};
    FocusHandle third = {};

    static El* Render(StandaloneHarness* self, Ctx* cx) {
        return Div(cx->a)
            ->Child(Toggle::New(cx, StrL("first"), false, false, {}, nullptr,
                                nullptr, 0, true, self->first)
                        ->W(20)
                        ->H(20))
            ->Child(ToggleGroup::New(cx, StrL("group"))
                        ->Child(Toggle::New(cx, StrL("grouped"), false, true)
                                    ->W(20)
                                    ->H(20)))
            ->Child(Toggle::New(cx, StrL("second"), false, false, {}, nullptr,
                                nullptr, 0, true, self->second)
                        ->W(20)
                        ->H(20))
            ->Child(Toggle::New(cx, StrL("third"), false, false, {}, nullptr,
                                nullptr, 0, false, self->third)
                        ->W(20)
                        ->H(20));
    }
};

// toggle_group.rs toggles_outside_a_group_keep_their_own_tab_stops.
static void TogglesOutsideAGroupKeepTheirOwnTabStops() {
    App* app = TestAppNew();
    Entity<StandaloneHarness> view = EntityNew<StandaloneHarness>(app);
    StandaloneHarness* state = view.Get(app);
    state->first = FocusHandleNew(app);
    state->second = FocusHandleNew(app);
    state->third = FocusHandleNew(app);
    Window* win = TestWindowOpen(app, view, 240, 80, 1);
    TestFocus(win, state->first);
    TestDraw(win);
    const char* keys[] = {"right", "left", "down", "up", "home", "end"};
    for (const char* key : keys) {
        TestSimulateKeystrokes(win, key);
        TestDraw(win);
        utassert(FocusHandleIsFocused(win, state->first));
    }
    FocusNext(win, 0, false);
    utassert(FocusHandleIsFocused(win, state->second));
    FocusNext(win, 0, false);
    utassert(!FocusHandleIsFocused(win, state->third));
    utassert(FocusHandleIsFocused(win, state->first));
    TestAppFree(app);
}

} // namespace

void TestToggleGroup() {
    TestSuite("toggle_group");
    TabEntersOnThePressedToggleAndLeavesWithOnePress();
    WithoutAPressedToggleTheFirstEnabledToggleIsTheStop();
    ADisabledPressedToggleIsNotTheStop();
    AToggleThatOptsOutIsNeverTheStop();
    AGroupOfTogglesThatOptOutIsNoTabStop();
    ArrowsMoveFocusSkipDisabledTogglesAndWrap();
    MovingInsideTheGroupKeepsItASingleStop();
    MovingFocusDoesNotPressButEnterAndSpaceDo();
    HomeAndEndReachTheOuterEnabledToggles();
    AVerticalGroupMovesWithUpAndDown();
    LeftAndRightFollowTheGlobalRtlDirection();
    KeysWithModifiersAreLeftAlone();
    AToolbarMovesThroughTheGroupAndPastIt();
    AToolbarMovesThroughAGroupInACachedView();
    TogglesOutsideAGroupKeepTheirOwnTabStops();
}
