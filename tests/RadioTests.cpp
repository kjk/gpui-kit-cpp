/* Ported from the Radio tests in crates/kit/tests/controls.rs.
 *
 * Rust drives the group by each radio's caller-provided id. This uses the
 * laid-out elements with those ids and clicks through the headless window. */

#include "Test.h"

static El* FindRadio(El* group, Str id) {
    for (El* row = group ? group->first : nullptr; row; row = row->next) {
        if (StrEq(row->id, id)) return row;
    }
    return nullptr;
}

struct Plans {
    bool groupDisabled = false;
    int selected = -1;
    El* group = nullptr; // frame element, read between frames

    static void OnPick(Plans* self, Ctx* cx, const ClickEvent*, int64_t ix) {
        self->selected = (int)ix;
        Notify(cx);
    }

    static El* Render(Plans* self, Ctx* cx) {
        self->group = component::RadioGroup::Vertical(cx, StrL("plan"))
                          ->Disabled(self->groupDisabled)
                          ->Selected(self->selected)
                          ->Child(component::Radio::New(cx, StrL("free"))
                                      ->Label(StrL("Free")))
                          ->Child(component::Radio::New(cx, StrL("pro"))
                                      ->Label(StrL("Pro"))
                                      ->Disabled(true))
                          ->OnClick(Listen(cx, &Plans::OnPick))
                          ->IntoEl();
        return self->group;
    }
};

// `window.within("plan").click(id)`.
static void ClickRadio(Window* win, Plans* plans, Str id) {
    El* row = FindRadio(plans->group, id);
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

    ClickRadio(win, plans, StrL("pro"));
    // "a disabled item inside an enabled group"
    utassert(plans->selected == -1);

    TestDraw(win);
    ClickRadio(win, plans, StrL("free"));
    utassert(plans->selected == 0);

    // A disabled group still disables every item.
    plans->groupDisabled = true;
    plans->selected = -1;
    AppInvalidate(win);
    TestFlushEffects(app);
    TestDraw(win);
    ClickRadio(win, plans, StrL("free"));
    // "an enabled item inside a disabled group"
    utassert(plans->selected == -1);
    TestAppFree(app);
}

struct DeliveryRadioIds {
    El* delivery = nullptr;
    El* other = nullptr;

    static El* Render(DeliveryRadioIds* self, Ctx* cx) {
        auto group = [&](Str id, int selected) {
            return component::RadioGroup::Vertical(cx, id)
                ->Selected(selected)
                ->Child(component::Radio::New(cx, StrL("standard"))
                            ->Label(StrL("Standard")))
                ->Child(component::Radio::New(cx, StrL("express"))
                            ->Label(StrL("Express")))
                ->IntoEl();
        };
        self->delivery = group(StrL("delivery"), 1);
        self->other = group(StrL("other"), 0);
        return Div(cx->a)->FlexCol()->Child(self->delivery)->Child(self->other);
    }
};

// crates/component/src/radio.rs radios_in_a_group_keep_their_ids.
static void RadiosInAGroupKeepTheirIds() {
    App* app = TestAppNew();
    MotionSetReduced(false, app);
    Entity<DeliveryRadioIds> view = EntityNew<DeliveryRadioIds>(app);
    TestWindowOpen(app, view, 320, 240);
    const auto* self = view.Get(app);
    const El* standard = FindRadio(self->delivery, StrL("standard"));
    const El* express = FindRadio(self->delivery, StrL("express"));
    const El* otherStandard = FindRadio(self->other, StrL("standard"));
    const El* otherExpress = FindRadio(self->other, StrL("express"));
    utassert(standard && express && otherStandard && otherExpress);
    if (standard && express && otherStandard && otherExpress) {
        utassert(standard->accessibility
                     .toggled == AccessibilityToggled::False);
        utassert(express->accessibility.toggled == AccessibilityToggled::True);
        utassert(standard->accessibility.positionInSet == 1);
        utassert(express->accessibility.positionInSet == 2);
        utassert(!standard->accessibility.hasSizeOfSet);
        utassert(!express->accessibility.hasSizeOfSet);
        utassert(self->delivery->accessibility.hasSizeOfSet &&
                 self->delivery->accessibility.sizeOfSet == 2);
        utassert(standard->clickId != otherStandard->clickId);
        utassert(express->style.focusId != otherExpress->style.focusId);

        utassert(standard->first->first == nullptr);
        utassert(express->first->first != nullptr);
        utassert(otherStandard->first->first != nullptr);
        utassert(otherExpress->first->first == nullptr);
    }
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

struct HorizontalRadioGroupLayout {
    El* group = nullptr;

    static El* Render(HorizontalRadioGroupLayout* self, Ctx* cx) {
        self->group = component::RadioGroup::Horizontal(cx, StrL("billing"))
                          ->Child(component::Radio::New(cx, StrL("monthly"))
                                      ->Label(StrL("Monthly")))
                          ->Child(component::Radio::New(cx, StrL("yearly"))
                                      ->Label(StrL("Yearly")))
                          ->IntoEl()
                          ->W(300)
                          ->JustifyBetween();
        return self->group;
    }
};

// crates/component/src/radio.rs:
// a_horizontal_group_lays_out_its_radios_with_its_own_styles.
static void AHorizontalGroupLaysOutItsRadiosWithItsOwnStyles() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<HorizontalRadioGroupLayout>(app);
    TestWindowOpen(app, view, 400, 200);
    El* yearly = FindRadio(view.Get(app)->group, StrL("yearly"));
    utassert(yearly && yearly->Bounds().Right() >= 299.f);
    TestAppFree(app);
}

struct RadioLineHeightHarness {
    Bounds lines[4];
    Bounds rows[4];
    static El* Render(RadioLineHeightHarness* self, Ctx* cx) {
        El* root = Div(cx->a)->FlexCol();
        const UiSize sizes[] = {UiSize::XSmall, UiSize::Small, UiSize::Medium,
                                UiSize::Large};
        for (int i = 0; i < dimofi(sizes); i++) {
            El* line = TextEl(cx->a, StrL("Choose one"))
                           ->Font(UiInputFontPx(sizes[i]))
                           ->LineHeight(1.25f);
            line->boundsOut = &self->lines[i];
            root->Child(line);
            El* row = component::Radio::New(cx, fmt("radio-%d", i))
                          ->Label(StrL("Choose one"))
                          ->WithSize(sizes[i])
                          ->IntoEl();
            row->boundsOut = &self->rows[i];
            root->Child(row);
        }
        return root;
    }
};

// radio.rs a_radio_row_is_no_taller_than_its_label_line.
static void ARadioRowIsNoTallerThanItsLabelLine() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<RadioLineHeightHarness>(app);
    TestWindowOpen(app, view, 400, 250);
    auto* self = view.Get(app);
    for (int i = 0; i < dimofi(self->rows); i++) {
        utassert(self->lines[i].h > 0);
        utassertnear(self->rows[i].h, self->lines[i].h);
    }
    TestAppFree(app);
}

// radio_group.rs radios_report_positions_and_group_size, and
// radio.rs standalone_radio_keeps_its_set_size. Positions stay 1-based:
// that is the value Windows and AT-SPI announce. AccessKit stores one less.
struct RadioSetSizeHost {
    static El* Render(RadioSetSizeHost*, Ctx* cx) {
        El* alone = gpui::Radio::New(cx, StrL("alone"))
                        ->AriaPositionInSet(3)
                        ->AriaSizeOfSet(3);
        El* group = gpui::RadioGroup::New(cx, StrL("group"), Axis::Vertical)
                        ->Child(gpui::Radio::New(cx, StrL("last"))
                                    ->AriaPositionInSet(3)
                                    ->AriaSizeOfSet(3));
        return Div(cx->a)->Child(alone)->Child(group);
    }
};

static void RadiosReportPositionsAndGroupSize() {
    App* app = TestAppNew();
    auto host = EntityNew<RadioSetSizeHost>(app);
    Window* win = TestWindowOpen(app, host, 320, 200);
    int alone = 0;
    int grouped = 0;
    int groups = 0;
    for (const AccessibilityNode& node : win->accessibility) {
        if (node.info.role == AccessibilityRole::RadioButton &&
            node.info.positionInSet == 3) {
            if (node.info.hasSizeOfSet && node.info.sizeOfSet == 3) alone++;
            if (!node.info.hasSizeOfSet) grouped++;
        }
        if (node.info.role == AccessibilityRole::RadioGroup &&
            node.info.hasSizeOfSet && node.info.sizeOfSet == 3) {
            groups++;
        }
    }
    utassert(alone == 1 && grouped == 1 && groups == 1);
    TestAppFree(app);
}

void TestRadio() {
    TestSuite("radio");
    RadioGroupKeepsADisabledItemDisabled();
    ARadioRowIsNoTallerThanItsLabelLine();
    AHorizontalGroupLaysOutItsRadiosWithItsOwnStyles();
    RadiosInAGroupKeepTheirIds();
    RadiosReportPositionsAndGroupSize();
    TabEntersOnTheCheckedRadioAndLeavesWithOnePress();
    WithoutACheckedRadioTheFirstEnabledRadioIsTheStop();
    ArrowsMoveCheckSkipDisabledRadiosAndWrap();
    AHorizontalGroupUsesAllFourArrows();
    LeftAndRightFollowTheGlobalRtlDirection();
    OnlyOneRadioIsATabStop();
    RadioFocusMovesWithoutChangingTheCallersSelection();
}
