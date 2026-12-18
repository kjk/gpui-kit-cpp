#include "base/slider.h"
#include "base/element_ext.h"

#include <math.h>

namespace gpui {

SliderValue SliderValueClamp(SliderValue v, float min, float max) {
    v.hi = ClampF(v.hi, min, max);
    if (v.range) {
        v.lo = ClampF(v.lo, min, max);
    }
    return v;
}

void SliderValueSetStart(SliderValue* v, float value) {
    if (v->range) {
        v->lo = value < v->hi ? value : v->hi;
    } else {
        v->hi = value;
    }
}

void SliderValueSetEnd(SliderValue* v, float value) {
    if (v->range) {
        v->hi = value > v->lo ? value : v->lo;
    } else {
        v->hi = value;
    }
}

// A logarithmic scale divides by `min` and takes a log of `max / min`, so both
// have to be positive and apart. Rust asserts; here the pair is nudged to the
// nearest one that works, which keeps the widget drawing.
static void FixLogLimits(SliderState* s) {
    if (!s->mapping.IsLogarithmic()) {
        return;
    }
    if (s->min <= 0) {
        s->min = 0.0001f;
    }
    if (s->max <= s->min) {
        s->max = s->min * 2.f;
    }
}

SliderState SliderStateNew(float min, float max, SliderValue value, float step,
                           ValueMapping mapping) {
    SliderState s = {};
    s.min = min;
    s.max = max;
    s.step = step;
    s.mapping = mapping;
    FixLogLimits(&s);
    s.value = value;
    SliderUpdateThumbPos(&s);
    return s;
}

static ValueMapping SliderMappingForScale(SliderScale scale) {
    return scale == SliderScale::Logarithmic ? ValueMapping::Logarithmic
                                             : ValueMapping::Linear;
}

SliderState SliderStateNew(float min, float max, SliderValue value, float step,
                           SliderScale scale) {
    return SliderStateNew(min, max, value, step, SliderMappingForScale(scale));
}

void SliderSetLimits(SliderState* s, float min, float max) {
    s->min = min;
    s->max = max;
    FixLogLimits(s);
    SliderUpdateThumbPos(s);
}

void SliderSetMin(SliderState* s, float min, Ctx* cx) {
    SliderSetLimits(s, min, s->max);
    if (cx) Notify(cx);
}

void SliderSetMax(SliderState* s, float max, Ctx* cx) {
    SliderSetLimits(s, s->min, max);
    if (cx) Notify(cx);
}

void SliderSetStep(SliderState* s, float step, Ctx* cx) {
    s->step = step;
    if (cx) Notify(cx);
}

void SliderSetMapping(SliderState* s, ValueMapping mapping) {
    s->mapping = mapping;
    FixLogLimits(s);
    SliderUpdateThumbPos(s);
}

void SliderSetScale(SliderState* s, SliderScale scale) {
    SliderSetMapping(s, SliderMappingForScale(scale));
}

void SliderSetValue(SliderState* s, SliderValue v) {
    s->value = v;
    SliderUpdateThumbPos(s);
}

// Min followed by max also works while a builder has set min above max.
static float BoundThumb(float value, float min, float max) {
    return fmaxf(fminf(value, max), min);
}

float SliderPctToValue(const SliderState* s, float pct) {
    const ValueMapping& mapping = s->mapping;
    if (mapping.IsLinear()) {
        return s->min + (s->max - s->min) * pct;
    }
    if (mapping.IsLogarithmic()) {
        // The clamp accounts for rounding at the ends of the track.
        float base = s->max / s->min;
        return ClampF(powf(base, pct) * s->min, s->min, s->max);
    }
    if (!mapping.fromNormalized) return s->min;
    float position = isfinite(pct) ? ClampF(pct, 0.f, 1.f) : 0.f;
    float value = mapping.fromNormalized(position, mapping.data);
    return isfinite(value) ? BoundThumb(value, s->min, s->max) : s->min;
}

float SliderValueToPct(const SliderState* s, float value) {
    const ValueMapping& mapping = s->mapping;
    if (mapping.IsLinear()) {
        float range = s->max - s->min;
        if (range <= 0) {
            return 0;
        }
        return (value - s->min) / range;
    }
    if (mapping.IsLogarithmic()) {
        // ::logf, because gpui::logf is this tree's logging call.
        float base = s->max / s->min;
        float logBase = ::logf(base);
        if (logBase == 0 || value <= 0) return 0;
        return ClampF(::logf(value / s->min) / logBase, 0.f, 1.f);
    }
    if (!mapping.toNormalized) return 0;
    value = isfinite(value) ? BoundThumb(value, s->min, s->max) : s->min;
    float pct = mapping.toNormalized(value, mapping.data);
    return isfinite(pct) ? ClampF(pct, 0.f, 1.f) : 0.f;
}

void SliderUpdateThumbPos(SliderState* s) {
    if (!s->value.range) {
        s->pctLo = 0;
        s->pctHi = SliderValueToPct(s, BoundThumb(s->value.hi, s->min, s->max));
        return;
    }
    s->pctLo = SliderValueToPct(s, BoundThumb(s->value.lo, s->min, s->max));
    s->pctHi = SliderValueToPct(s, BoundThumb(s->value.hi, s->min, s->max));
}

// The press as a fraction of the track: along x for a horizontal slider, and
// up from the bottom for a vertical one.
static float PctAt(const SliderState* s, Axis axis, Point pos, bool rtl) {
    float inner = AxisIsHorizontal(axis)
                      ? (rtl ? s->bounds.Right() - pos.x : pos.x - s->bounds.x)
                      : s->bounds.Bottom() - pos.y;
    float total = AxisIsHorizontal(axis) ? s->bounds.w : s->bounds.h;
    if (total <= 0) {
        return 0;
    }
    return ClampF(inner, 0.f, total) / total;
}

bool SliderIsStartAt(const SliderState* s, Axis axis, Point pos, bool rtl) {
    if (!s->value.range) {
        return false;
    }
    float center = (s->pctHi - s->pctLo) * 0.5f + s->pctLo;
    return PctAt(s, axis, pos, rtl) < center;
}

static bool SliderIsStep(float step) {
    return step > 0.f && isfinite(step);
}

float SliderSnapToStep(float value, float min, float max, float step) {
    if (!SliderIsStep(step)) {
        return value;
    }
    // An end stays an end even when the grid counted from min does not
    // land on it. Rounding max down would leave it unreachable, and a
    // range narrower than one step would never leave min.
    if (value <= min || value >= max) {
        return fmaxf(fminf(value, max), min);
    }
    float snapped = min + roundf((value - min) / step) * step;
    return fmaxf(fminf(snapped, max), min);
}

float SliderAccessibilityStep(const SliderState* s) {
    return SliderIsStep(s->step) ? s->step : (s->max - s->min) / 100.f;
}

bool SliderSetThumbValue(SliderState* s, bool isStart, float target) {
    if (!s || !(s->min <= s->max)) {
        return false;
    }
    SliderValue value = s->value;
    if (isnan(value.Start()) || isnan(value.End()) ||
        (value.range && value.Start() > value.End())) {
        return false;
    }
    bool movesStart = isStart && value.range;
    float next = SliderSnapToStep(target, s->min, s->max, s->step);
    next = fmaxf(fminf(next, s->max), s->min);
    if (movesStart) {
        SliderValueSetStart(&value, next);
    } else {
        SliderValueSetEnd(&value, next);
    }
    if (value.Start() == s->value.Start() && value.End() == s->value.End()) {
        return false;
    }
    SliderSetValue(s, value);
    return true;
}

bool SliderStepThumb(SliderState* s, bool isStart, float delta) {
    if (!s) return false;
    float current =
        isStart && s->value.range ? s->value.Start() : s->value.End();
    return SliderSetThumbValue(s, isStart, current + delta);
}

bool SliderUpdateByPosition(SliderState* s, Axis axis, Point pos, bool isStart,
                            bool rtl) {
    s->dragging = true;
    float pct = PctAt(s, axis, pos, rtl);
    pct = isStart ? ClampF(pct, 0.f, s->pctHi) : ClampF(pct, s->pctLo, 1.f);

    float value = SliderPctToValue(s, pct);
    value = SliderSnapToStep(value, s->min, s->max, s->step);

    SliderValue before = s->value;
    if (isStart) {
        SliderValueSetStart(&s->value, value);
    } else {
        SliderValueSetEnd(&s->value, value);
    }
    // The thumb stands at the value, on its step, not at the pointer.
    SliderUpdateThumbPos(s);
    return s->value.lo != before.lo || s->value.hi != before.hi;
}

bool SliderStepBy(SliderState* s, int dir, bool isStart) {
    if (!s || dir == 0) {
        return false;
    }
    // A slider with no step of its own moves by a hundredth of its range,
    // which is what a percentage slider's arrow is worth.
    float step = s->step > 0 ? s->step : (s->max - s->min) / 100.f;
    if (step <= 0) {
        return false;
    }
    float from = isStart ? s->value.Start() : s->value.End();
    return SliderMoveTo(s, from + step * (float)dir, isStart);
}

bool SliderMoveTo(SliderState* s, float want, bool isStart) {
    if (!s) {
        return false;
    }
    float from = isStart ? s->value.Start() : s->value.End();
    // The same clamp a drag gets: an end never crosses the other one.
    float lo = isStart ? s->min : SliderPctToValue(s, s->pctLo);
    float hi = isStart ? SliderPctToValue(s, s->pctHi) : s->max;
    want = ClampF(want, lo, hi);
    if (want == from) {
        return false;
    }
    if (isStart) {
        SliderValueSetStart(&s->value, want);
    } else {
        SliderValueSetEnd(&s->value, want);
    }
    SliderUpdateThumbPos(s);
    return true;
}

bool SliderKeyMove(SliderState* s, int key, bool isStart, Axis axis, bool rtl,
                   bool* moved) {
    if (!s) {
        return false;
    }
    float step = SliderAccessibilityStep(s);
    float range = s->max - s->min;
    float horizontal = AxisIsHorizontal(axis) && rtl ? -step : step;
    constexpr float kPageSteps = 10.f;
    float delta = 0;
    switch (key) {
        case KeyRight:
            delta = horizontal;
            break;
        case KeyUp:
            delta = step;
            break;
        case KeyLeft:
            delta = -horizontal;
            break;
        case KeyDown:
            delta = -step;
            break;
        case KeyPageUp:
            delta = step * kPageSteps;
            break;
        case KeyPageDown:
            delta = -step * kPageSteps;
            break;
        case KeyHome:
            delta = -range;
            break;
        case KeyEnd:
            delta = range;
            break;
        default:
            return false;
    }
    bool changed = SliderStepThumb(s, isStart, delta);
    if (moved) *moved = changed;
    return true;
}

bool SliderHandleRelease(SliderState* s) {
    if (!s->dragging) {
        return false;
    }
    s->dragging = false;
    // Which end the press took lives in Rust's DragThumb payload and goes
    // with the drag. Left set, a later keyboard step would move the start
    // thumb; slider.rs's Increment and Decrement always move the end.
    s->dragStart = false;
    return true;
}

El* Slider::New(Ctx* cx, SliderState* state, Axis axis, int clickId,
                Str accessibilityLabel) {
    Arena* a = cx->a;
    El* e = UiRoot(a, StrL("example-slider"), clickId)
                ->Role(AccessibilityRole::Slider)
                ->AriaOrientation(axis == Axis::Vertical
                                      ? AccessibilityOrientation::Vertical
                                      : AccessibilityOrientation::Horizontal);
    if (accessibilityLabel) {
        e->AriaLabel(accessibilityLabel);
    }
    if (state) {
        e->slider = state;
        e->sliderAxis = axis;
        e->AriaNumericValue(state->value.End())
            ->AriaMinNumericValue(state->min)
            ->AriaMaxNumericValue(state->max)
            ->AriaNumericValueStep(SliderAccessibilityStep(state));
    }
    return e;
}
El* SliderTrack::New(Ctx* cx, SliderState* state, Axis axis) {
    Arena* a = cx->a;
    El* e = Div(a);
    if (state) {
        e->BindSlider(state, axis);
    }
    return e;
}
El* SliderIndicator::New(Ctx* cx, SliderState* state) {
    Arena* a = cx->a;
    El* e = Div(a);
    if (state) {
        e->BindSliderBounds(state);
    }
    return e;
}
El* SliderThumb::New(Ctx* cx) {
    Arena* a = cx->a;
    return Div(a);
}

SliderThumb* SliderThumb::New(Ctx* cx, SliderState* state) {
    SliderThumb* t = ArenaNew<SliderThumb>(cx->a);
    t->cx = cx;
    t->state = state;
    return t;
}

SliderThumb* SliderThumb::Disabled(bool value) {
    disabled = value;
    return this;
}

El* SliderThumb::IntoEl() {
    // A caller can give a thumb a role of its own, as for a range's thumbs.
    // a11y_disabled sets the flag only while disabled, so an enabled thumb
    // stays unmarked rather than reporting disabled: false.
    El* e = Div(cx->a);
    if (disabled) {
        e->AriaDisabled(true);
    }
    (void)state;
    return e;
}
} // namespace gpui
