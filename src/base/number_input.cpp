#include "base/number_input.h"

#include <math.h>
#include <stdlib.h>

namespace gpui {

NumberStep NumberStep::Fixed(double value) {
    NumberStep step;
    step.fixed = value;
    return step;
}

NumberStep NumberStep::ByValue(NumberStepByValueFn fn, int64_t value) {
    NumberStep step;
    step.kind = NumberStepKind::ByValue;
    step.byValue = fn;
    step.arg = value;
    return step;
}

double NumberStep::Value(double current, StepAction action, App* app) const {
    if (kind == NumberStepKind::ByValue) {
        return byValue ? byValue(current, action, app, arg) : 0;
    }
    return fixed;
}

// The digits after the decimal point in a number written out as text; the
// spaces around a typed value are not digits.
static int FractionDigits(Str s) {
    int i = 0;
    while (i < len(s) && s.s[i] != '.') {
        i++;
    }
    int digits = 0;
    for (i++; i < len(s) && s.s[i] >= '0' && s.s[i] <= '9'; i++) {
        digits++;
    }
    return digits;
}

// Rust reads the fraction width off `step.to_string()` / `min.to_string()`,
// which print a float without trailing zeros. "%g" is the same shape, and it
// is only ever asked about the small, exact numbers a step and a bound are.
static int FractionDigitsOf(double v) {
    return FractionDigits(fmt("%g", v));
}

// The leading number in the text, or false if there is not one. Rust is
// `value.trim().parse::<f64>().ok()`, which refuses trailing junk, so a
// partial parse does not count.
bool NumberParseValue(Str value, double* out) {
    value = StrTrim(value);
    if (!len(value)) {
        return false;
    }
    int sign = *value.s == '+' || *value.s == '-' ? 1 : 0;
    if (StrStartsWithI(Str(value.s + sign, len(value) - sign), "0x")) {
        return false;
    }
    TempStr buf = StrDupTemp(value);
    char* end = nullptr;
    double v = strtod(buf.s, &end);
    if (end != buf.s + len(value)) {
        return false;
    }
    *out = v;
    return true;
}

TempStr NumberStepValueTemp(Str value, StepAction action, double step,
                            bool hasMin, double min, bool hasMax, double max) {
    double current = 0;
    bool haveCurrent = NumberParseValue(value, &current);
    if (!haveCurrent && action == StepAction::Decrement && hasMin) {
        return {};
    }
    double next = action == StepAction::Increment
                      ? (haveCurrent ? current : 0) + step
                      : (haveCurrent ? current : 0) - step;
    int digits = FractionDigits(value);
    int stepDigits = FractionDigitsOf(step);
    if (stepDigits > digits) {
        digits = stepDigits;
    }
    if (hasMin && next < min) {
        next = min;
        int d = FractionDigitsOf(min);
        if (d > digits) {
            digits = d;
        }
    }
    if (hasMax && next > max) {
        next = max;
        int d = FractionDigitsOf(max);
        if (d > digits) {
            digits = d;
        }
    }
    // A step that did not move the value is not a step: at a bound the field
    // keeps what it had rather than being rewritten to the same number.
    if (haveCurrent) {
        bool moved =
            action == StepAction::Increment ? next > current : next < current;
        if (!moved) {
            return {};
        }
    }
    TempStr format = fmt("%%.%df", digits);
    return fmt(format.s, next);
}

void InputSetNumberMin(InputState* state, bool hasBound, double bound,
                       Ctx* cx) {
    state->numberHasMin = hasBound;
    state->numberMin = bound;
    state->numberMinSet = true;
    Notify(cx);
}

void InputSetNumberMax(InputState* state, bool hasBound, double bound,
                       Ctx* cx) {
    state->numberHasMax = hasBound;
    state->numberMax = bound;
    state->numberMaxSet = true;
    Notify(cx);
}

void InputSetNumberStep(InputState* state, bool hasFixed, double fixed,
                        Ctx* cx) {
    if (!state) return;
    state->numberStepSet = true;
    state->numberHasFixedStep = hasFixed;
    state->numberFixedStep = fixed;
    Notify(cx);
}

bool NumberInputStepAtBound(const InputState* state, StepAction action) {
    bool increment = action == StepAction::Increment;
    if (!state || !(increment ? state->numberHasMax : state->numberHasMin)) {
        return false;
    }
    double current = 0;
    if (!NumberParseValue(InputUnmaskValue(GetTempArena(), state), &current)) {
        return !increment;
    }
    return increment ? current >= state->numberMax
                     : current <= state->numberMin;
}

bool NumberStepForKey(int key, StepAction* out, int* steps) {
    int n = 1;
    if (key == KeyUp) {
        *out = StepAction::Increment;
    } else if (key == KeyDown) {
        *out = StepAction::Decrement;
    } else if (key == KeyPageUp) {
        *out = StepAction::Increment;
        n = kNumberPageSteps;
    } else if (key == KeyPageDown) {
        *out = StepAction::Decrement;
        n = kNumberPageSteps;
    } else {
        return false;
    }
    if (steps) {
        *steps = n;
    }
    return true;
}

void NumberInputEnsureMask(InputState* state) {
    if (!state || state->maskPatternSet ||
        state->maskPattern.kind == MaskKind::Number) {
        return;
    }
    MaskPatternFree(&state->maskPattern);
    state->maskPattern = MaskPatternNumber(0);
}

static bool NumberInputCandidateValid(const InputState* state, Str value) {
    if (!state || len(value) == 0) {
        return true;
    }
    if (state->validate && !state->validate(value, state->validateArg)) {
        return false;
    }
    return MaskIsValid(state->maskPattern, value);
}

bool NumberInputApplyStep(const NumberStepTarget& target, App* app, Window* win,
                          StepAction action, Listener onStep, int steps) {
    InputState* state = target.state;
    if (!state || target.disabled || state->disabled) {
        return false;
    }
    if (steps < 1) {
        steps = 1;
    }
    InputFocus(state, app, win);
    NumberInputEnsureMask(state);
    if (target.hasStep) {
        // The next candidate is a TempStr, so the running value has to live
        // outside the temp arena that formats it.
        StrBuilder value;
        value.Append(InputUnmaskValue(GetTempArena(), state));
        bool hasMin = state->numberMinSet ? state->numberHasMin : target.hasMin;
        bool hasMax = state->numberMaxSet ? state->numberHasMax : target.hasMax;
        double min = state->numberMinSet ? state->numberMin : target.min;
        double max = state->numberMaxSet ? state->numberMax : target.max;
        bool moved = false;
        bool rejected = false;
        for (int i = 0; i < steps; i++) {
            Str currentText = Str(value.els, len(value));
            double current = 0;
            NumberParseValue(currentText, &current);
            double amount = target.step.Value(current, action, app);
            TempStr next = NumberStepValueTemp(currentText, action, amount,
                                               hasMin, min, hasMax, max);
            if (!next) {
                break;
            }
            if (!NumberInputCandidateValid(state, next)) {
                rejected = true;
                break;
            }
            value.Reset(next);
            moved = true;
        }
        if (moved) {
            // replace_text_in_range_silent: a step is not typing, so it
            // skips completion, but the replacement is still one change.
            InputReplaceAll(state, app, win, Str(value.els, len(value)));
            if (win) {
                AppInvalidate(win);
            }
            return true;
        }
        if (!rejected) {
            return false;
        }
    }
    if (onStep.IsValid()) {
        NumberInputEvent ev;
        ev.action = action;
        for (int i = 0; i < steps; i++) {
            ListenerCall(app, win, onStep, &ev);
        }
        return true;
    }
    return false;
}

struct NumberInputStepCall {
    App* app = nullptr;
    Window* win = nullptr;
    NumberStepTarget target = {};
    Listener onStep = {};
    StepAction action = StepAction::Increment;
};

static void NumberInputRunStep(NumberInputStepCall* call) {
    NumberInputApplyStep(call->target, call->app, call->win, call->action,
                         call->onStep);
}

Func0 NumberInputStepCallback(Ctx* cx, const NumberStepTarget& target,
                              StepAction action, Listener onStep) {
    NumberInputStepCall* call = ArenaNew<NumberInputStepCall>(cx->a);
    call->app = cx->app;
    call->win = cx->win;
    call->target = target;
    call->onStep = onStep;
    call->action = action;
    return MkFunc0(&NumberInputRunStep, call);
}

NumberInputText* NumberInputText::New(Ctx* cx) {
    NumberInputText* text = ArenaNew<NumberInputText>(cx->a);
    text->root = Div(cx->a)->MinW(0)->Flex1();
    return text;
}

NumberInputText* NumberInputText::Child(El* el) {
    root->Child(el);
    return this;
}

El* NumberInputText::IntoEl() {
    return root;
}

El* NumberInput::New(Ctx* cx, Str id) {
    Arena* a = cx->a;
    return Div(a)->Id(id)->Role(AccessibilityRole::SpinButton);
}

El* NumberInput::New(Ctx* cx, Str id, InputState* state) {
    NumberInputEnsureMask(state);
    return New(cx, id);
}

static void FocusNumberInputEditor(void*, Ctx* cx, const MouseDownEvent* ev,
                                   int64_t arg) {
    InputState* state = (InputState*)(intptr_t)arg;
    if (!ev->IsFocusing() || WindowDefaultPrevented(cx->win)) {
        return;
    }
    InputFocus(state, cx);
    WindowPreventDefault(cx);
}

static void DisableNumberStepButton(El* button) {
    if (!button) return;
    button->AriaDisabled();
    button->buttonDisabled = true;
    button->onClick = {};
    button->listener = {};
    button->clickAction = 0;
}

El* NumberInput::Compose(Ctx* cx, Str id, InputState* state, bool disabled,
                         El* decrement, El* input, El* increment,
                         bool controlsRight, El* children, bool stepper) {
    Arena* a = cx->a;
    El* root = New(cx, id, state)
                   ->AriaDisabled(disabled)
                   ->FlexRow()
                   ->ItemsCenter()
                   ->W(kFill)
                   ->H(kFill);
    if (state && !disabled) {
        // The editor owns the handle. Frame presses can focus it without
        // registering a second focus target for accessibility.
        root->OnMouseDown(
            Listen(cx, &FocusNumberInputEditor, (int64_t)(intptr_t)state));
    }
    NumberInputText* text = NumberInputText::New(cx)->Child(input);
    if (children) {
        text->Child(children);
    }
    if (!stepper) {
        return root->Child(text->IntoEl());
    }
    if (disabled || NumberInputStepAtBound(state, StepAction::Decrement)) {
        DisableNumberStepButton(decrement);
    }
    if (disabled || NumberInputStepAtBound(state, StepAction::Increment)) {
        DisableNumberStepButton(increment);
    }
    if (controlsRight) {
        decrement->Flex1()->MinH(0);
        increment->Flex1()->MinH(0);
        root->Child(text->IntoEl())
            ->Child(Div(a)->FlexCol()->H(kFill)->Child(increment)->Child(
                decrement));
    } else {
        root->Child(decrement)->Child(text->IntoEl())->Child(increment);
    }
    return root;
}
} // namespace gpui
