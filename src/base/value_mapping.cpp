#include "base/value_mapping.h"

namespace gpui {

const ValueMapping ValueMapping::Linear = {};
const ValueMapping ValueMapping::Logarithmic = {ValueMappingKind::Logarithmic};

ValueMapping ValueMapping::Custom(ValueMappingFn toNormalized,
                                  ValueMappingFn fromNormalized,
                                  const void* data) {
    return {ValueMappingKind::Custom, toNormalized, fromNormalized, data};
}

} // namespace gpui
