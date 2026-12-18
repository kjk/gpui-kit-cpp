#include "base/combobox.h"

namespace gpui {

El* Combobox::New(Ctx* cx, Str id, bool open, bool disabled,
                  Str accessibilityLabel, Listener onOpenChange,
                  Str accessibilityValue) {
    return Select::New(cx, id, open, disabled, accessibilityLabel, onOpenChange,
                       accessibilityValue);
}
} // namespace gpui
