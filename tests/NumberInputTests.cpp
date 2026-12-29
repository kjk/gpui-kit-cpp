/* Ported from crates/base/src/number_input.rs step_value.
 *
 * Rust's own mod tests there is all #[gpui::test]: they drive step buttons
 * through a window to check that a press never moves focus off the editor.
 * step_value itself is pure, and it is where the behavior worth pinning is —
 * the precision it keeps, the range it clamps into, and its refusal to report
 * a step that did not move. */

#include "Test.h"

static Str Stepped(const char* value, StepAction action, double step) {
    return NumberStepValueTemp(Str(value), action, step, false, 0, false, 0);
}

static void AStepKeepsTheTextsPrecision() {
    // The integer stays an integer, and the two decimals stay two.
    utassert(base::StrEqI(Stepped("1", StepAction::Increment, 1), "2"));
    utassert(base::StrEqI(Stepped("1.50", StepAction::Increment, 1), "2.50"));
    utassert(base::StrEqI(Stepped("1.5", StepAction::Decrement, 1), "0.5"));
    // Spaces around the typed value do not add fraction digits.
    utassert(base::StrEqI(Stepped(" 1.5 ", StepAction::Increment, 1), "2.5"));
    // A fractional step widens an integer to the step's own precision.
    utassert(base::StrEqI(Stepped("1", StepAction::Increment, 0.01), "1.01"));
    utassert(base::StrEqI(Stepped("1234.56", StepAction::Decrement, 0.01),
                          "1234.55"));
}

static void TextThatIsNotANumberStepsFromZero() {
    // Rust's `current.unwrap_or(0.)`, and with no current there is nothing to
    // compare against, so the step always reports.
    utassert(base::StrEqI(Stepped("", StepAction::Increment, 1), "1"));
    utassert(base::StrEqI(Stepped("abc", StepAction::Decrement, 1), "-1"));
    // Trailing junk is not a number: parse::<f64>() refuses it.
    utassert(base::StrEqI(Stepped("12px", StepAction::Increment, 1), "1"));
}

static void TheRangeClampsAndWidens() {
    TempStr out = NumberStepValueTemp(StrL("9"), StepAction::Increment, 5,
                                      false, 0, true, 10.5);
    utassert(out);
    // Clamped to the max, whose own precision widens the result.
    utassert(StrEqI(out, "10.5"));

    out = NumberStepValueTemp(StrL("1"), StepAction::Decrement, 5, true, 0.25,
                              false, 0);
    utassert(out && StrEqI(out, "0.25"));

    // Increment starts an empty value inside the range. Decrement needs a
    // value when there is a minimum.
    out = NumberStepValueTemp(Str{}, StepAction::Increment, 1, true, 10, false,
                              0);
    utassert(out && StrEqI(out, "10"));
    utassert(!NumberStepValueTemp(Str{}, StepAction::Decrement, 1, true, 10,
                                  false, 0));
    utassert(!NumberStepValueTemp(Str{}, StepAction::Decrement, 1, true, -10,
                                  false, 0));
    utassert(!NumberStepValueTemp(StrL("-"), StepAction::Decrement, 1, true, 0,
                                  false, 0));
    // A value outside the range may move only in the pressed direction.
    utassert(!NumberStepValueTemp(StrL("5"), StepAction::Decrement, 1, true, 10,
                                  false, 0));
    utassert(!NumberStepValueTemp(StrL("1000"), StepAction::Increment, 1, false,
                                  0, true, 100));
    out = NumberStepValueTemp(StrL("1000"), StepAction::Decrement, 1, false, 0,
                              true, 100);
    utassert(out && StrEqI(out, "100"));
}

static void AStepThatDoesNotMoveIsNoStep() {
    // Already at the max: the clamp puts it back where it started.
    utassert(!NumberStepValueTemp(StrL("10"), StepAction::Increment, 1, false,
                                  0, true, 10));
    utassert(!NumberStepValueTemp(StrL("0"), StepAction::Decrement, 1, true, 0,
                                  false, 0));
    // A zero step moves nothing in either direction.
    utassert(!NumberStepValueTemp(StrL("3"), StepAction::Increment, 0, false, 0,
                                  false, 0));
}

// crates/base/src/number_input.rs::tests::step_is_at_bound_when_it_cannot_move_the_value
static void StepIsAtBoundWhenItCannotMoveTheValue() {
    InputState state;
    InputSetNumberMin(&state, true, 0, nullptr);
    InputSetNumberMax(&state, true, 10, nullptr);
    const struct {
        const char* text;
        bool atMin;
        bool atMax;
    } cases[] = {
        {"10", false, true},
        {"10.0", false, true},
        {"1000", false, true},
        {"0", true, false},
        {"-5", true, false},
        {"9.5", false, false},
        {"0.1", false, false},
        {"", true, false},
        {"-", true, false},
        {"10x", true, false},
        {"0x10", true, false},
        {"\xC2\xA0"
         "10"
         "\xC2\xA0",
         false, true},
        {"  10  ", false, true},
    };
    for (const auto& test : cases) {
        InputSetValue(&state, Str(test.text));
        utassert(NumberInputStepAtBound(&state, StepAction::Decrement) ==
                 test.atMin);
        utassert(NumberInputStepAtBound(&state, StepAction::Increment) ==
                 test.atMax);
    }
    InputSetNumberMax(&state, true, 1000, nullptr);
    InputSetMaskPattern(&state, MaskPatternNumber(','));
    InputSetValue(&state, StrL("1000"));
    utassert(StrEqI(InputValue(&state), "1,000"));
    utassert(NumberInputStepAtBound(&state, StepAction::Increment));
    InputSetNumberMax(&state, false, 0, nullptr);
    utassert(!NumberInputStepAtBound(&state, StepAction::Increment));
}

static double BoundaryStep(double current, StepAction action, App*,
                           int64_t scale) {
    double fineStep = (double)scale / 100.0;
    if (action == StepAction::Increment) {
        return current < 1 ? fineStep : 0.5;
    }
    return current <= 1 ? fineStep : 0.5;
}

static void FixedAndValueDependentStrategiesMatchRustsEnum() {
    NumberStep fixed = NumberStep::Fixed(2.5);
    utassert(fixed.kind == NumberStepKind::Fixed);
    utassert(fixed.Value(100, StepAction::Decrement, nullptr) == 2.5);

    NumberStep dynamic = NumberStep::ByValue(&BoundaryStep, 10);
    utassert(dynamic.kind == NumberStepKind::ByValue);
    utassert(dynamic.Value(0.5, StepAction::Increment, nullptr) == 0.1);
    utassert(dynamic.Value(1.0, StepAction::Increment, nullptr) == 0.5);
    utassert(dynamic.Value(1.0, StepAction::Decrement, nullptr) == 0.1);
}

struct NumberEventSink {
    int count = 0;
    StepAction last = StepAction::Increment;

    static void OnStep(NumberEventSink* self, Ctx*,
                       const NumberInputEvent* ev) {
        self->count++;
        self->last = ev->action;
    }

    static El* Render(NumberEventSink*, Ctx* cx) { return Div(cx->a); }
};

static bool RejectFour(Str value, int64_t) {
    return !StrEqI(value, "4");
}

static void ApplyStepValidatesAndFallsBackToTheStepEvent() {
    App app;
    InputState state;
    InputSetValue(&state, StrL("3"));
    NumberStep one = NumberStep::Fixed(1);
    Entity<NumberEventSink> sink = EntityNew<NumberEventSink>(&app);
    Listener onStep = ListenTo(sink, &NumberEventSink::OnStep);

    NumberStepTarget target = {};
    target.state = &state;
    target.step = one;
    target.hasStep = true;

    state.validate = &RejectFour;
    utassert(NumberInputApplyStep(target, &app, nullptr, StepAction::Increment,
                                  onStep));
    utassert(StrEqI(InputValue(&state), "3"));
    utassert(sink.Get(&app)->count == 1);
    utassert(sink.Get(&app)->last == StepAction::Increment);

    state.validate = nullptr;
    target.hasMin = true;
    utassert(NumberInputApplyStep(target, &app, nullptr, StepAction::Decrement,
                                  onStep));
    utassert(StrEqI(InputValue(&state), "2"));
    utassert(sink.Get(&app)->count == 1);
    utassert(state.maskPattern.kind == MaskKind::Number);
    utassert(!state.maskPatternSet);

    InputSetNumberMax(&state, true, 2, nullptr);
    utassert(!NumberInputApplyStep(target, &app, nullptr, StepAction::Increment,
                                   onStep));
    utassert(StrEqI(InputValue(&state), "2"));

    InputSetValue(&state, Str{});
    utassert(!NumberInputApplyStep(target, &app, nullptr, StepAction::Decrement,
                                   onStep));
    utassert(len(InputValue(&state)) == 0);
    utassert(sink.Get(&app)->count == 1);

    state.disabled = true;
    target.hasMin = false;
    InputSetValue(&state, StrL("2"));
    utassert(!NumberInputApplyStep(target, &app, nullptr, StepAction::Increment,
                                   onStep));
    utassert(StrEqI(InputValue(&state), "2"));
    EntityDropAll(&app);
}

static El* FindNamed(El* root, const char* name) {
    if (!root) {
        return nullptr;
    }
    if (root->id.s && base::StrEqI(root->id, name)) {
        return root;
    }
    for (El* c = root->first; c; c = c->next) {
        if (El* hit = FindNamed(c, name)) {
            return hit;
        }
    }
    return nullptr;
}

static void ThemedDefaultUsesOneSharedSemanticStep() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    win->frameArena = a;
    Ctx cx = {};
    cx.app = &app;
    cx.win = win;
    cx.a = a;

    InputState state;
    InputSetValue(&state, StrL("3.5"));
    El* root = component::NumberInput::New(&cx, StrL("quantity"), &state)
                   ->Step(0.5)
                   ->Max(4)
                   ->IntoEl();
    El* inc = FindNamed(root, "increment");
    El* dec = FindNamed(root, "decrement");
    El* semantic = root->first;
    utassert(inc && inc->onClick.IsValid());
    utassert(dec && dec->onClick.IsValid());
    utassert(semantic && semantic->accessibilityIncrementDirect.IsValid());
    utassert(semantic->accessibilityDecrementDirect.IsValid());

    inc->onClick.Call();
    utassert(StrEqI(InputValue(&state), "4.0"));
    utassert(state.focused && win->input == &state);
    // At the bound the operation is still the spinbutton's, but its text is
    // not rewritten to a differently formatted copy of the same value.
    semantic->accessibilityIncrementDirect.Call();
    utassert(StrEqI(InputValue(&state), "4.0"));
    dec->onClick.Call();
    utassert(StrEqI(InputValue(&state), "3.5"));

    IdsCollect(root);
    FocusCollect(win, root);
    int editorFocus = 0;
    for (int i = 0; i < len(win->focusEls); i++) {
        if (win->focusEls[i].accessibilityIncrementDirect.IsValid()) {
            editorFocus = win->focusEls[i].id;
            break;
        }
    }
    utassert(editorFocus != 0);
    WindowSetFocusId(win, editorFocus);
    WindowKeyDown(win, KeyUp, false, false, false, false);
    utassert(StrEqI(InputValue(&state), "4.0"));

    NumberInputText* text = NumberInputText::New(&cx);
    El* child = Div(a);
    El* region = text->Child(child)->IntoEl();
    utassert(region->style.minW == 0);
    utassert(region->style.flexGrow == 1);
    utassert(region->first == child);

    El* rightDec = Div(a);
    El* rightInput = Div(a);
    El* rightInc = Div(a);
    El* stacked =
        gpui::NumberInput::Compose(&cx, StrL("stacked"), &state, false,
                                   rightDec, rightInput, rightInc, true);
    utassert(stacked->first && stacked->first->first == rightInput);
    El* controls = stacked->first->next;
    utassert(controls && controls->first == rightInc);
    utassert(controls->first->next == rightDec);
    utassert(rightInc->style.flexGrow == 1 && rightDec->style.flexGrow == 1);

    InputBlur(&state, &app, win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

// `InputBase::new(("number-input", state.entity_id()))` wrapping
// `Button::new("decrement")` and `Button::new("increment")`: the step buttons
// are named only among their siblings, and the frame is what tells one
// spinbutton's from another's. The port spelled the caller's id into each
// button instead; now the frame carries it and the fold does the rest.
static void TwoSpinbuttonsHaveTwoIncrements() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.app = &app;
    cx.win = win;
    cx.a = a;

    InputState one;
    InputState two;
    El* page = Div(a);
    page->Child(component::NumberInput::New(&cx, StrL("first"), &one)
                    ->IntoEl());
    page->Child(component::NumberInput::New(&cx, StrL("second"), &two)
                    ->IntoEl());
    IdsCollect(page);

    El* incOne = FindNamed(page->first, "increment");
    El* incTwo = FindNamed(page->first->next, "increment");
    utassert(incOne && incTwo);
    utassert(incOne->clickId != 0 && incTwo->clickId != 0);
    utassert(incOne->clickId != incTwo->clickId);
    // And the two buttons of one frame are not each other.
    El* decOne = FindNamed(page->first, "decrement");
    utassert(decOne && decOne->clickId != incOne->clickId);

    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

// crates/component/src/input/number_input.rs::interaction_tests
struct NumberInputStepperProbe {
    InputState input;
    bool showStepper = true;
    bool hasDecrement = false;
    bool hasIncrement = false;
    Bounds incrementBounds = {};
    bool bounded = false;
    bool disabled = false;
    bool customIncrement = false;
    int increments = 0;
    int notifications = 0;
    Rgba incrementForeground = {};

    static void OnIncrement(NumberInputStepperProbe* self, Ctx*,
                            const ClickEvent*) {
        self->increments++;
    }

    static void OnNotify(NumberInputStepperProbe* self, Ctx*, const EntityId*) {
        self->notifications++;
    }

    static El* Render(NumberInputStepperProbe* self, Ctx* cx) {
        auto* input = component::NumberInput::New(cx, &self->input);
        if (!self->showStepper) {
            input->Stepper(false);
        }
        if (self->bounded) {
            input->Min(0)->Max(10);
        }
        if (self->customIncrement) {
            input->OnInc(Listen(cx, &OnIncrement));
        }
        El* el = input->Disabled(self->disabled)->IntoEl();
        self->hasDecrement = FindNamed(el, "decrement") != nullptr;
        El* increment = FindNamed(el, "increment");
        self->hasIncrement = increment != nullptr;
        if (increment) {
            increment->BoundsOut(&self->incrementBounds);
            self->incrementForeground = increment->first->style.color;
        }
        return el;
    }
};

static void HiddenStepperKeepsKeyboardStepping() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<NumberInputStepperProbe>(app);
    auto* probe = view.Get(app);
    InputSetValue(&probe->input, StrL("3"));
    Window* win = TestWindowOpen(app, view);
    utassert(probe->hasDecrement && probe->hasIncrement);

    probe->showStepper = false;
    TestDraw(win);
    utassert(!probe->hasDecrement && !probe->hasIncrement);
    InputFocus(&probe->input, app, win);
    TestDraw(win);
    TestSimulateKeystrokes(win, "up");
    utassert(StrEqI(InputValue(&probe->input), "4"));
    TestSimulateKeystrokes(win, "down");
    utassert(StrEqI(InputValue(&probe->input), "3"));
    TestAppFree(app);
}

static const AccessibilityNode* FindNumberStepButton(Window* win, Str name) {
    for (const AccessibilityNode& node : win->accessibility) {
        if (node.info.role == AccessibilityRole::Button &&
            StrEq(node.info.PlatformName(), name)) {
            return &node;
        }
    }
    return nullptr;
}

static void CheckNumberStepButton(Window* win, Str name, bool disabled) {
    const AccessibilityNode* button = FindNumberStepButton(win, name);
    utassert(button);
    if (!button) return;
    utassert((button->info.disabled != 0) == disabled);
    utassert(((button->actions & AccessibilityActionDefault) == 0) == disabled);
}

static void ClickNumberStepButton(Window* win, Str name) {
    const AccessibilityNode* button = FindNumberStepButton(win, name);
    utassert(button);
    if (!button) return;
    TestSimulateClick(win,
                      {button->bounds.CenterX(), button->bounds.CenterY()});
    TestDraw(win);
}

// crates/component/src/input/number_input.rs::interaction_tests::step_buttons_disable_at_bounds
static void StepButtonsDisableAtBounds() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<NumberInputStepperProbe>(app);
    auto* probe = view.Get(app);
    probe->bounded = true;
    InputSetValue(&probe->input, StrL("10"));
    Window* win = TestWindowOpen(app, view);
    Str inc = component::Tr("Input.Increment");
    Str dec = component::Tr("Input.Decrement");
    const auto& theme = ThemeNow(app);

    CheckNumberStepButton(win, inc, true);
    CheckNumberStepButton(win, dec, false);
    utassert(RgbaEq(probe->incrementForeground,
                    RgbaOpacity(theme.secondaryFg, 0.5f)));
    ClickNumberStepButton(win, inc);
    utassert(StrEqI(InputValue(&probe->input), "10"));

    ClickNumberStepButton(win, dec);
    utassert(StrEqI(InputValue(&probe->input), "9"));
    CheckNumberStepButton(win, inc, false);
    CheckNumberStepButton(win, dec, false);
    utassert(RgbaEq(probe->incrementForeground, theme.secondaryFg));

    InputSetValue(&probe->input, StrL("0"));
    TestDraw(win);
    CheckNumberStepButton(win, dec, true);
    CheckNumberStepButton(win, inc, false);

    ObserveTo(app, view, view, &NumberInputStepperProbe::OnNotify);
    Ctx cx = {app, win, win->frameArena, view.id};
    InputSetNumberMin(&probe->input, true, -5, &cx);
    InputSetNumberMax(&probe->input, true, 0, &cx);
    utassert(probe->notifications == 2 && win->dirty);
    TestDraw(win);
    CheckNumberStepButton(win, dec, false);
    CheckNumberStepButton(win, inc, true);

    InputFocus(&probe->input, app, win);
    TestSimulateKeystrokes(win, "down down down down down");
    TestDraw(win);
    utassert(StrEqI(InputValue(&probe->input), "-5"));
    CheckNumberStepButton(win, dec, true);
    CheckNumberStepButton(win, inc, false);

    probe->customIncrement = true;
    InputSetValue(&probe->input, StrL("0"));
    TestDraw(win);
    CheckNumberStepButton(win, inc, true);
    const AccessibilityNode* button = FindNumberStepButton(win, inc);
    utassert(button && !WindowAccessibilityPerform(
                           win, button->id, AccessibilityAction::Default));
    ClickNumberStepButton(win, inc);
    utassert(probe->increments == 0);
    InputSetNumberMax(&probe->input, false, 0, &cx);
    TestDraw(win);
    CheckNumberStepButton(win, inc, false);
    ClickNumberStepButton(win, inc);
    utassert(probe->increments == 1);

    // A disabled field fades its step buttons with the rest of the control.
    probe->disabled = true;
    TestDraw(win);
    CheckNumberStepButton(win, inc, true);
    CheckNumberStepButton(win, dec, true);
    utassert(RgbaEq(probe->incrementForeground,
                    RgbaOpacity(theme.secondaryFg, 0.5f)));
    TestAppFree(app);
}

// crates/component/src/input/number_input.rs::interaction_tests
static void StepButtonKeepsTheEditorFocused() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<NumberInputStepperProbe>(app);
    auto* probe = view.Get(app);
    InputSetValue(&probe->input, StrL("3"));
    Window* win = TestWindowOpen(app, view);
    InputFocus(&probe->input, app, win);
    TestDraw(win);
    int tracked = 0;
    for (const FocusRect& rect : win->focusEls) {
        tracked += rect.id == probe->input.focus.id;
    }
    utassert(tracked == 1);

    Point center = {probe->incrementBounds.CenterX(), probe->incrementBounds
                                                          .CenterY()};
    TestSimulateMouseMove(win, center);
    TestSimulateMouseDown(win, center);
    utassert(probe->input.focused &&
             FocusHandleIsFocused(win, probe->input.focus));
    utassert(StrEqI(InputValue(&probe->input), "3"));
    TestSimulateMouseUp(win, center);
    utassert(probe->input.focused &&
             FocusHandleIsFocused(win, probe->input.focus));
    utassert(StrEqI(InputValue(&probe->input), "4"));
    TestSimulateKeystrokes(win, "up up down");
    utassert(StrEqI(InputValue(&probe->input), "5"));
    TestAppFree(app);
}

// crates/component/src/input/number_input.rs::interaction_tests::empty_value_with_min_cannot_be_decremented
static void EmptyValueWithMinCannotBeDecremented() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<NumberInputStepperProbe>(app);
    auto* probe = view.Get(app);
    InputSetNumberMin(&probe->input, true, 0, nullptr);
    Window* win = TestWindowOpen(app, view);
    Str inc = component::Tr("Input.Increment");
    Str dec = component::Tr("Input.Decrement");

    CheckNumberStepButton(win, dec, true);
    CheckNumberStepButton(win, inc, false);
    ClickNumberStepButton(win, dec);
    utassert(len(InputValue(&probe->input)) == 0);

    InputFocus(&probe->input, app, win);
    TestSimulateKeystrokes(win, "down");
    TestDraw(win);
    utassert(len(InputValue(&probe->input)) == 0);

    ClickNumberStepButton(win, inc);
    utassert(StrEqI(InputValue(&probe->input), "1"));
    CheckNumberStepButton(win, dec, false);

    InputSetValue(&probe->input, Str{});
    TestDraw(win);
    CheckNumberStepButton(win, dec, true);

    InputSetNumberMin(&probe->input, false, 0, nullptr);
    TestDraw(win);
    CheckNumberStepButton(win, dec, false);
    ClickNumberStepButton(win, dec);
    utassert(StrEqI(InputValue(&probe->input), "-1"));
    TestAppFree(app);
}

static double StepByOne(double, StepAction, App*, int64_t) {
    return 1;
}

// number_input.rs projects_the_value_range_and_step_to_accessibility.
static void ProjectsTheValueRangeAndStepToAccessibility() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    auto spin = [](El* root) -> El* { return root ? root->first : nullptr; };

    InputState bounded;
    InputSetValue(&bounded, StrL("4"));
    InputSetNumberMin(&bounded, true, 0, &cx);
    InputSetNumberMax(&bounded, true, 10, &cx);
    El* ranged =
        spin(component::NumberInput::New(&cx, &bounded)->Step(2)->IntoEl());
    utassert(ranged);
    if (ranged) {
        utassert(ranged->accessibility.hasNumericValue &&
                 ranged->accessibility.numericValue == 4.f);
        utassert(ranged->accessibility.hasMinNumericValue &&
                 ranged->accessibility.minNumericValue == 0.f);
        utassert(ranged->accessibility.hasMaxNumericValue &&
                 ranged->accessibility.maxNumericValue == 10.f);
        utassert(ranged->accessibility.hasNumericValueStep &&
                 ranged->accessibility.numericValueStep == 2.f);
    }

    // No bounds are reported where none are set, and no step where it
    // depends on the value.
    InputState open;
    El* variable = spin(
        component::NumberInput::New(&cx, &open)->StepBy(StepByOne)->IntoEl());
    utassert(variable);
    if (variable) {
        utassert(!variable->accessibility.hasMinNumericValue);
        utassert(!variable->accessibility.hasMaxNumericValue);
        utassert(!variable->accessibility.hasNumericValueStep);
    }

    // A step that cannot move the value is not reported, and a step set
    // after construction is.
    InputState later;
    El* stuck =
        spin(component::NumberInput::New(&cx, &later)->Step(0)->IntoEl());
    utassert(stuck && !stuck->accessibility.hasNumericValueStep);
    InputSetNumberStep(&later, true, 0.5, &cx);
    El* moved = spin(component::NumberInput::New(&cx, &later)->IntoEl());
    utassert(moved && moved->accessibility.hasNumericValueStep &&
             moved->accessibility.numericValueStep == 0.5f);

    // A thousands-separator mask still reports the number it shows.
    InputState masked;
    MaskPattern pattern = MaskPatternNumber(',');
    pattern.fraction = 2;
    InputSetMaskPattern(&masked, pattern);
    InputSetValue(&masked, StrL("1234.56"));
    utassert(StrEqI(InputValue(&masked), "1,234.56"));
    El* shown = spin(component::NumberInput::New(&cx, &masked)->IntoEl());
    utassert(shown && shown->accessibility.hasNumericValue &&
             shown->accessibility.numericValue == 1234.56f);

    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

// number_input.rs the_placeholder_reaches_the_input: the placeholder of the
// element is the one the input shows, and leaving it out keeps the one of
// the state.
static void ThePlaceholderReachesTheInput() {
    struct Placeholders {
        InputState named;
        InputState plain;

        static El* Render(Placeholders* self, Ctx* cx) {
            return Div(cx->a)
                ->Child(
                    component::NumberInput::New(cx, StrL("named"), &self->named)
                        ->Placeholder(StrL("Enter a number"))
                        ->IntoEl())
                ->Child(
                    component::NumberInput::New(cx, StrL("plain"), &self->plain)
                        ->IntoEl());
        }
    };
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<Placeholders>(app);
    Placeholders* fields = view.Get(app);
    InputSetPlaceholder(&fields->plain, StrL("From the state"));
    Window* win = TestWindowOpen(app, view, 400, 200);
    TestDraw(win);
    utassert(StrEq(fields->named.placeholder, StrL("Enter a number")));
    utassert(StrEq(fields->plain.placeholder, StrL("From the state")));
    TestAppFree(app);
}

static double FineThenCoarse(double value, StepAction, App*, int64_t) {
    return value < 10 ? 1 : 10;
}

static bool AtMostEight(Str value, int64_t) {
    double n = 0;
    return NumberParseValue(value, &n) && n <= 8;
}

// crates/base/src/number_input.rs::tests keyboard harness: a focused number
// input around the editor, whose own Page Up and Page Down must not keep
// the keys from the frame.
struct NumberKeyboardProbe {
    InputState input;
    bool disabled = false;
    bool ranged = false;
    bool fractional = false;
    bool varying = false;
    bool boundedValid = false;
    bool callerSteps = false;
    int changes = 0;
    int stepCalls = 0;
    StepAction lastStep = StepAction::Increment;
    StepAction seen[16] = {};
    int seenCount = 0;

    static void OnChange(NumberKeyboardProbe* self, Ctx*,
                         const InputEvent* ev) {
        if (ev->kind == InputEventKind::Change) {
            self->changes++;
        }
    }

    static void OnStep(NumberKeyboardProbe* self, Ctx*,
                       const NumberInputEvent* ev) {
        self->stepCalls++;
        self->lastStep = ev->action;
        if (self->seenCount < 16) {
            self->seen[self->seenCount++] = ev->action;
        }
    }

    static El* Render(NumberKeyboardProbe* self, Ctx* cx) {
        auto* input = component::NumberInput::New(cx, &self->input);
        if (self->ranged) {
            input->Step(2)->Min(0)->Max(100);
        }
        if (self->fractional) {
            input->Step(0.07);
        }
        if (self->varying) {
            input->StepBy(&FineThenCoarse);
        }
        if (self->callerSteps) {
            input->NoStep()->OnStep(Listen(cx, &OnStep));
        }
        return input->Disabled(self->disabled)->IntoEl();
    }
};

static Window* OpenNumberKeyboard(App* app, Entity<NumberKeyboardProbe> view) {
    Window* win = TestWindowOpen(app, view);
    NumberKeyboardProbe* probe = view.Get(app);
    probe->input.onChange = ListenTo(view, &NumberKeyboardProbe::OnChange);
    if (probe->boundedValid) {
        probe->input.validate = &AtMostEight;
    }
    InputFocus(&probe->input, app, win);
    TestDraw(win);
    return win;
}

static Str NumberKeyboardValue(NumberKeyboardProbe* probe) {
    return InputUnmaskValue(GetTempArena(), &probe->input);
}

static void PressNumberKeys(Window* win, const char* keys) {
    TestSimulateKeystrokes(win, keys);
    TestDraw(win);
}

// crates/base/src/number_input.rs::tests::page_keys_take_ten_steps_within_the_range
static void PageKeysTakeTenStepsWithinTheRange() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<NumberKeyboardProbe>(app);
    NumberKeyboardProbe* probe = view.Get(app);
    probe->ranged = true;
    InputSetValue(&probe->input, StrL("50"));
    Window* win = OpenNumberKeyboard(app, view);

    PressNumberKeys(win, "pageup");
    utassert(StrEqI(NumberKeyboardValue(probe), "70"));
    PressNumberKeys(win, "pagedown");
    utassert(StrEqI(NumberKeyboardValue(probe), "50"));
    PressNumberKeys(win, "up");
    utassert(StrEqI(NumberKeyboardValue(probe), "52"));
    PressNumberKeys(win, "pageup pageup pageup");
    utassert(StrEqI(NumberKeyboardValue(probe), "100"));
    PressNumberKeys(win, "pageup");
    utassert(StrEqI(NumberKeyboardValue(probe), "100"));
    PressNumberKeys(win, "pagedown down");
    utassert(StrEqI(NumberKeyboardValue(probe), "78"));
    PressNumberKeys(win, "pagedown pagedown");
    utassert(StrEqI(NumberKeyboardValue(probe), "38"));
    PressNumberKeys(win, "pagedown pagedown");
    utassert(StrEqI(NumberKeyboardValue(probe), "0"));
    PressNumberKeys(win, "pagedown");
    utassert(StrEqI(NumberKeyboardValue(probe), "0"));

    probe->disabled = true;
    TestDraw(win);
    PressNumberKeys(win, "pageup");
    utassert(StrEqI(NumberKeyboardValue(probe), "0"));
    TestAppFree(app);
}

// crates/base/src/number_input.rs::tests::a_page_key_keeps_the_precision_and_is_one_change
static void APageKeyKeepsThePrecisionAndIsOneChange() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<NumberKeyboardProbe>(app);
    NumberKeyboardProbe* probe = view.Get(app);
    probe->fractional = true;
    InputSetValue(&probe->input, StrL("0"));
    Window* win = OpenNumberKeyboard(app, view);
    probe->changes = 0;

    PressNumberKeys(win, "pageup");
    utassert(StrEqI(NumberKeyboardValue(probe), "0.70"));
    utassert(probe->changes == 1);
    TestAppFree(app);
}

// crates/base/src/number_input.rs::tests::a_page_key_follows_a_step_that_varies_with_the_value
static void APageKeyFollowsAStepThatVariesWithTheValue() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<NumberKeyboardProbe>(app);
    NumberKeyboardProbe* probe = view.Get(app);
    probe->varying = true;
    InputSetValue(&probe->input, StrL("5"));
    Window* win = OpenNumberKeyboard(app, view);

    // Five steps of 1 up to 10, then five of 10.
    PressNumberKeys(win, "pageup");
    utassert(StrEqI(NumberKeyboardValue(probe), "60"));
    TestAppFree(app);
}

// crates/base/src/number_input.rs::tests::a_page_key_stops_at_the_last_valid_value
static void APageKeyStopsAtTheLastValidValue() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<NumberKeyboardProbe>(app);
    NumberKeyboardProbe* probe = view.Get(app);
    probe->boundedValid = true;
    InputSetValue(&probe->input, StrL("5"));
    Window* win = OpenNumberKeyboard(app, view);

    PressNumberKeys(win, "pageup");
    utassert(StrEqI(NumberKeyboardValue(probe), "8"));
    TestAppFree(app);
}

// crates/base/src/number_input.rs::tests::a_page_key_hands_ten_steps_to_a_caller_that_steps
static void APageKeyHandsTenStepsToACallerThatSteps() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<NumberKeyboardProbe>(app);
    NumberKeyboardProbe* probe = view.Get(app);
    probe->callerSteps = true;
    InputSetValue(&probe->input, StrL("5"));
    Window* win = OpenNumberKeyboard(app, view);

    // Without a step the input only reports the steps. C++ delivers those
    // through OnStep, which is also the caller's handler.
    PressNumberKeys(win, "pageup");
    utassert(StrEqI(NumberKeyboardValue(probe), "5"));
    utassert(probe->stepCalls == 10);
    for (int i = 0; i < 10; i++) {
        utassert(probe->seen[i] == StepAction::Increment);
    }

    probe->stepCalls = 0;
    probe->seenCount = 0;
    PressNumberKeys(win, "pagedown");
    utassert(StrEqI(NumberKeyboardValue(probe), "5"));
    utassert(probe->stepCalls == 10);
    for (int i = 0; i < 10; i++) {
        utassert(probe->seen[i] == StepAction::Decrement);
    }
    TestAppFree(app);
}

void TestNumberInput() {
    TestSuite("number_input");
    TwoSpinbuttonsHaveTwoIncrements();
    AStepKeepsTheTextsPrecision();
    TextThatIsNotANumberStepsFromZero();
    TheRangeClampsAndWidens();
    AStepThatDoesNotMoveIsNoStep();
    StepIsAtBoundWhenItCannotMoveTheValue();
    FixedAndValueDependentStrategiesMatchRustsEnum();
    ApplyStepValidatesAndFallsBackToTheStepEvent();
    ThemedDefaultUsesOneSharedSemanticStep();
    ProjectsTheValueRangeAndStepToAccessibility();
    HiddenStepperKeepsKeyboardStepping();
    StepButtonKeepsTheEditorFocused();
    StepButtonsDisableAtBounds();
    EmptyValueWithMinCannotBeDecremented();
    ThePlaceholderReachesTheInput();
    PageKeysTakeTenStepsWithinTheRange();
    APageKeyKeepsThePrecisionAndIsOneChange();
    APageKeyFollowsAStepThatVariesWithTheValue();
    APageKeyStopsAtTheLastValidValue();
    APageKeyHandsTenStepsToACallerThatSteps();
}
