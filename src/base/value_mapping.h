#ifndef GPUI_BASE_VALUE_MAPPING_H_
#define GPUI_BASE_VALUE_MAPPING_H_
/* Slider value mappings from crates/base/src/value_mapping.rs. */

#include "base.h"

namespace gpui {

enum class ValueMappingKind : uint8_t {
    Linear,
    Logarithmic,
    Custom
};

using ValueMappingFn = float (*)(float value, const void* data);

struct ValueMapping {
    ValueMappingKind kind = ValueMappingKind::Linear;
    ValueMappingFn toNormalized = nullptr;
    ValueMappingFn fromNormalized = nullptr;
    const void* data = nullptr;

    static const ValueMapping Linear;
    static const ValueMapping Logarithmic;

    // Both functions are monotonic and inverse to each other. The slider
    // clamps their inputs and outputs, and falls back to the low end for
    // non-finite results. Caller-owned data must stay live with the slider.
    static ValueMapping Custom(ValueMappingFn toNormalized,
                               ValueMappingFn fromNormalized,
                               const void* data = nullptr);
    bool IsLinear() const { return kind == ValueMappingKind::Linear; }
    bool IsLogarithmic() const { return kind == ValueMappingKind::Logarithmic; }
};

} // namespace gpui
#endif // GPUI_BASE_VALUE_MAPPING_H_
