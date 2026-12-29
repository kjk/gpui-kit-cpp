#ifndef GPUI_BASE_NUMBER_INPUT_H_
#define GPUI_BASE_NUMBER_INPUT_H_
/* Unstyled number input — crates/base/src/number_input.rs */

#include "gpui/gpui.h"

namespace gpui {

// Rust's StepAction: which way a step goes.
enum class StepAction : uint8_t {
    Decrement,
    Increment
};

// Rust's NumberStep is a data-carrying enum. A tagged POD is its C++ shape:
// either one fixed amount, or a retained function that can choose an amount
// from the current value and direction (a logarithmic or boundary-sensitive
// editor is the reason the second variant exists).
enum class NumberStepKind : uint8_t {
    Fixed,
    ByValue
};

using NumberStepByValueFn = double (*)(double current, StepAction action,
                                       App* app, int64_t arg);

struct NumberStep {
    NumberStepKind kind = NumberStepKind::Fixed;
    double fixed = 1;
    NumberStepByValueFn byValue = nullptr;
    int64_t arg = 0;

    static NumberStep Fixed(double value);
    static NumberStep ByValue(NumberStepByValueFn fn, int64_t arg = 0);
    double Value(double current, StepAction action, App* app) const;
};

// The one EventEmitter value from number_input.rs. C++ represents the Rust
// `Step(StepAction)` variant as its payload record rather than an enum with
// hidden storage.
enum class NumberInputEventKind : uint8_t {
    Step
};

struct NumberInputEvent {
    NumberInputEventKind kind = NumberInputEventKind::Step;
    StepAction action = StepAction::Increment;
};

// step_value: step a numeric *string*, preserving the decimal precision the
// text already had and clamping into the range.
//
// Working on the text rather than a double is the point. "1.50" stepped by
// one is "2.50", not "2.5", because the field is what the reader is looking
// at; the digit count is the widest of the value's, the step's, and — where a
// bound is what the result landed on — that bound's.
//
// Returns an empty string when the step cannot move the value, including
// decrementing empty or unparsable text with a minimum. `hasMin` / `hasMax`
// are Rust's Option.
TempStr NumberStepValueTemp(Str value, StepAction action, double step,
                            bool hasMin, double min, bool hasMax, double max);
// The same strict parser NumberInput uses before it steps, exposed so the
// themed wrapper can project its numeric accessibility value.
bool NumberParseValue(Str value, double* out);

// InputState::set_min and set_max retain the new bounds across renders.
// Pass hasBound=false to remove the bound, and the input owner's context
// to notify it of the change.
void InputSetNumberMin(InputState* state, bool hasBound, double bound, Ctx* cx);
void InputSetNumberMax(InputState* state, bool hasBound, double bound, Ctx* cx);
// InputState::set_step. `hasFixed` false clears the step. A by-value step
// is not stored: it has no single size to report.
void InputSetNumberStep(InputState* state, bool hasFixed, double fixed,
                        Ctx* cx);
bool NumberInputStepAtBound(const InputState* state, StepAction action);

// Steps Page Up and Page Down take, as on a slider.
const int kNumberPageSteps = 10;

// The key table: crates/base/src/number_input.rs binds up to Increment,
// down to Decrement, pageup to ten increments and pagedown to ten
// decrements in the "NumberInput" context. Answers false for anything
// else, which is a key the field itself should keep. `steps` is 1 or
// kNumberPageSteps.
bool NumberStepForKey(int key, StepAction* out, int* steps = nullptr);

// Rust's `min: Option<f64>` and `max: Option<f64>` of a numeric field.
struct NumberRange {
    bool hasMin = false;
    double min = 0;
    bool hasMax = false;
    double max = 0;
};

// What a step works on besides its direction: the field, the step policy
// (Rust's Option<NumberStep>, set when `hasStep`), the range, and whether the
// control is disabled.
struct NumberStepTarget : NumberRange {
    InputState* state = nullptr;
    NumberStep step = {};
    bool hasStep = false;
    bool disabled = false;
};

// InputState::apply_number_steps. The default themed control focuses the
// editor, applies `steps` of `step` as one edit when a step is supplied,
// and sends onStep once per step only when stepping is caller-controlled
// or the first candidate fails validation. The steps stop at the last
// value the range and the validation accept. A disabled control consumes
// nothing and never focuses. `hasMin`/`hasMax` are Rust's Option<f64>.
bool NumberInputApplyStep(const NumberStepTarget& target, App* app, Window* win,
                          StepAction action, Listener onStep = {},
                          int steps = 1);

// A frame-local closure over the same operation. This is what the built-in
// buttons, accessibility actions and inherited arrow-key behavior share.
Func0 NumberInputStepCallback(Ctx* cx, const NumberStepTarget& target,
                              StepAction action, Listener onStep = {});

// ensure_number_mask: a NumberInput supplies the ungrouped numeric mask only
// until the caller explicitly selected a mask of its own.
void NumberInputEnsureMask(InputState* state);

// The fixed text region in NumberInput's three-part composition.
struct NumberInputText {
    El* root = nullptr;

    static NumberInputText* New(Ctx* cx);
    NumberInputText* Child(El* el);
    El* IntoEl();
};

// The frame around the editor and its two step buttons. Identity only; the
// caller owns the parts, and the step buttons are Buttons that decline focus
// so a press on one leaves the editor focused. `InputBase::new(("number-
// input", state.entity_id()))`: the frame names itself so that "decrement"
// and "increment" under it are one spinbutton's and not another's — the id
// the caller passes is what stands in for the state's entity id here.
struct NumberInput {
    static El* New(Ctx* cx, Str id);
    static El* New(Ctx* cx, Str id, InputState* state);
    // NumberInput::render: the semantic root owns the fixed composition while
    // callers decorate the three supplied parts. With controlsRight both
    // buttons stack increment-over-decrement beside the text region. Turn
    // off stepper to compose only the text region.
    static El* Compose(Ctx* cx, Str id, InputState* state, bool disabled,
                       El* decrement, El* input, El* increment,
                       bool controlsRight = false, El* children = nullptr,
                       bool stepper = true);
};
} // namespace gpui
#endif // GPUI_BASE_NUMBER_INPUT_H_
