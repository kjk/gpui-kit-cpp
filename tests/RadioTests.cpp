/* Ported from the Radio tests in crates/kit/tests/controls.rs.
 *
 * Rust drives the group through its test window (`window.within("plan")
 * .click(ix)`); this goes through the headless test platform and clicks the
 * row the group laid out for that radio. */

#include "Test.h"

struct Plans {
    bool groupDisabled = false;
    int selected = -1;
    // The column the group lays its radios out in, from the last frame.
    // Frame-arena memory, read only between frames.
    El* column = nullptr;

    static void OnPick(Plans* self, Ctx* cx, const ClickEvent*, int64_t ix) {
        self->selected = (int)ix;
        Notify(cx);
    }

    static El* Render(Plans* self, Ctx* cx) {
        El* group = component::RadioGroup::Vertical(cx, StrL("plan"))
                        ->Disabled(self->groupDisabled)
                        ->Selected(self->selected)
                        ->Child(component::Radio::New(cx, StrL("free"))
                                    ->Label(StrL("Free")))
                        ->Child(component::Radio::New(cx, StrL("pro"))
                                    ->Label(StrL("Pro"))
                                    ->Disabled(true))
                        ->OnClick(Listen(cx, &Plans::OnPick))
                        ->IntoEl();
        self->column = group->first;
        return group;
    }
};

// `window.within("plan").click(ix)`.
static void ClickRadio(Window* win, Plans* plans, int ix) {
    El* row = plans->column ? plans->column->first : nullptr;
    for (int i = 0; row && i < ix; i++) {
        row = row->next;
    }
    utassert(row != nullptr);
    if (!row) {
        return;
    }
    Bounds b = row->Bounds();
    TestSimulateClick(win, Point{b.x + 8.f, b.y + b.h / 2.f});
}

// radio_group_keeps_a_disabled_item_disabled.
static void RadioGroupKeepsADisabledItemDisabled() {
    App* app = TestAppNew();
    component::Init(app);
    Entity<Plans> view = EntityNew<Plans>(app);
    Window* win = TestWindowOpen(app, view, 320, 240);
    TestRunUntilParked(app);
    TestDraw(win);
    Plans* plans = view.Get(app);

    ClickRadio(win, plans, 1);
    // "a disabled item inside an enabled group"
    utassert(plans->selected == -1);

    TestDraw(win);
    ClickRadio(win, plans, 0);
    utassert(plans->selected == 0);

    // A disabled group still disables every item.
    plans->groupDisabled = true;
    plans->selected = -1;
    AppInvalidate(win);
    TestFlushEffects(app);
    TestDraw(win);
    ClickRadio(win, plans, 0);
    // "an enabled item inside a disabled group"
    utassert(plans->selected == -1);
    TestAppFree(app);
}

// Keyboard fixtures from crates/base/src/radio_group.rs.
struct RadioKeyboardView {
    Axis axis = Axis::Vertical;
    int checked = -1;
    int changed = -1;
    int changeCount = 0;
    bool acceptChange = true;
    bool preventArrows = false;
    FocusHandle before;
    FocusHandle after;
    FocusHandle radio[4];

    template <int Index>
    static void OnChange(RadioKeyboardView* self, Ctx* cx,
                         const ClickEvent* event, int64_t checked) {
        utassert(checked == 1 && event->keyboard);
        self->changed = Index;
        ++self->changeCount;
        if (self->acceptChange) {
            self->checked = Index;
            Notify(cx);
        }
    }

    static void Capture(RadioKeyboardView* self, Ctx* cx,
                        const KeyEvent* event) {
        if (self->preventArrows && event->vk == KeyRight) {
            WindowPreventDefault(cx);
        }
    }

    static El* Render(RadioKeyboardView* self, Ctx* cx) {
        El* group = gpui::RadioGroup::New(cx, StrL("group"), self->axis);
        const Listener changes[] = {
            Listen(cx, &OnChange<0>),
            Listen(cx, &OnChange<1>),
            Listen(cx, &OnChange<2>),
            Listen(cx, &OnChange<3>),
        };
        for (int i = 0; i < 4; ++i) {
            El* radio =
                gpui::Radio::New(cx, StrDup(cx->a, fmt("radio-%d", i)),
                                 self->checked == i, i == 2, changes[i],
                                 nullptr, nullptr, 5, true, self->radio[i])
                    ->W(20)
                    ->H(20);
            group->Child(radio);
        }
        return Div(cx->a)
            ->FlexCol()
            ->CaptureKeyDown(Listen(cx, &Capture))
            ->Child(Div(cx->a)->W(10)->H(10)->TrackFocus(self->before))
            ->Child(group)
            ->Child(Div(cx->a)->W(10)->H(10)->TrackFocus(self->after));
    }
};

struct RadioKeyboardFixture {
    App* app = nullptr;
    Window* win = nullptr;
    RadioKeyboardView* view = nullptr;

    ~RadioKeyboardFixture() { TestAppFree(app); }

    void Open(Axis axis, int checked) {
        app = TestAppNew();
        component::Init(app);
        auto entity = EntityNew<RadioKeyboardView>(app);
        view = entity.Get(app);
        view->axis = axis;
        view->checked = checked;
        view->before = FocusHandleNew(app);
        view->after = FocusHandleNew(app);
        for (FocusHandle& focus : view->radio) {
            focus = FocusHandleNew(app);
        }
        win = TestWindowOpen(app, entity, 320, 240);
        TestFocus(win, view->before);
        TestDraw(win);
        Press("tab");
    }

    void Press(const char* keys) { TestSimulateKeystrokes(win, keys); }

    int ActivateFocusedRadio() {
        view->checked = -1;
        view->changed = -1;
        TestDraw(win);
        Press("space");
        WindowKeyUp(win, KeySpace, false, false, false);
        return view->changed;
    }
};

static void TabEntersOnTheCheckedRadioAndLeavesWithOnePress() {
    RadioKeyboardFixture f;
    f.Open(Axis::Vertical, 1);
    utassert(f.ActivateFocusedRadio() == 1);
    f.Press("tab");
    utassert(FocusHandleIsFocused(f.win, f.view->after));
}

static void WithoutACheckedRadioTheFirstEnabledRadioIsTheStop() {
    RadioKeyboardFixture f;
    f.Open(Axis::Vertical, -1);
    utassert(f.ActivateFocusedRadio() == 0);
}

static void ArrowsMoveCheckSkipDisabledRadiosAndWrap() {
    RadioKeyboardFixture f;
    f.Open(Axis::Vertical, 0);
    f.Press("down");
    utassert(f.view->changeCount == 1 && f.view->changed == 1);
    utassert(f.view->checked == 1);
    TestDraw(f.win);
    f.Press("down");
    utassert(f.view->checked == 3);
    TestDraw(f.win);
    f.Press("right");
    utassert(f.view->checked == 0);
    TestDraw(f.win);
    f.Press("left");
    utassert(f.view->checked == 3);
    TestDraw(f.win);
    f.Press("up");
    utassert(f.view->checked == 1);
    utassert(f.ActivateFocusedRadio() == 1);
    f.Press("tab");
    utassert(FocusHandleIsFocused(f.win, f.view->after));
}

static void AHorizontalGroupUsesAllFourArrows() {
    RadioKeyboardFixture f;
    f.Open(Axis::Horizontal, 0);
    f.Press("right");
    utassert(f.view->checked == 1);
    TestDraw(f.win);
    f.Press("up");
    utassert(f.view->checked == 0);
}

static void LeftAndRightFollowTheGlobalRtlDirection() {
    RadioKeyboardFixture f;
    f.Open(Axis::Horizontal, 0);
    LayoutDirectionSetGlobal(f.app, LayoutDirection::Rtl);
    f.Press("left");
    utassert(f.view->checked == 1);
    TestDraw(f.win);
    f.Press("right");
    utassert(f.view->checked == 0);
}

static void OnlyOneRadioIsATabStop() {
    RadioKeyboardFixture f;
    f.Open(Axis::Vertical, 3);
    f.Press("tab");
    utassert(FocusHandleIsFocused(f.win, f.view->after));
    f.Press("shift-tab");
    utassert(FocusHandleIsFocused(f.win, f.view->radio[3]));
    f.Press("shift-tab");
    utassert(FocusHandleIsFocused(f.win, f.view->before));
}

static void RadioFocusMovesWithoutChangingTheCallersSelection() {
    RadioKeyboardFixture f;
    f.Open(Axis::Vertical, 0);
    f.view->acceptChange = false;
    f.view->preventArrows = true;
    f.Press("right ctrl-down");
    utassert(f.view->changeCount == 0);
    utassert(FocusHandleIsFocused(f.win, f.view->radio[0]));
    f.Press("down");
    utassert(f.view->changed == 1 && f.view->checked == 0);
    utassert(FocusHandleIsFocused(f.win, f.view->radio[1]));
    f.Press("tab");
    utassert(FocusHandleIsFocused(f.win, f.view->after));
    TestDraw(f.win);
    f.Press("shift-tab");
    utassert(FocusHandleIsFocused(f.win, f.view->radio[0]));
}

void TestRadio() {
    TestSuite("radio");
    RadioGroupKeepsADisabledItemDisabled();
    TabEntersOnTheCheckedRadioAndLeavesWithOnePress();
    WithoutACheckedRadioTheFirstEnabledRadioIsTheStop();
    ArrowsMoveCheckSkipDisabledRadiosAndWrap();
    AHorizontalGroupUsesAllFourArrows();
    LeftAndRightFollowTheGlobalRtlDirection();
    OnlyOneRadioIsATabStop();
    RadioFocusMovesWithoutChangingTheCallersSelection();
}
