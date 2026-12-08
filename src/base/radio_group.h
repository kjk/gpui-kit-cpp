#ifndef GPUI_BASE_RADIO_GROUP_H_
#define GPUI_BASE_RADIO_GROUP_H_
/* Unstyled radio group — crates/base/src/radio_group.rs */

#include "gpui/gpui.h"

namespace gpui {

// The group has one tab stop. Arrows focus and activate enabled radios
// in tree order, with wraparound. The caller owns selection and layout.
// The axis sets the orientation announced by assistive technology.
struct RadioGroup {
    static El* New(Ctx* cx, Str id, Axis axis = Axis::Horizontal);
};

// Resolve grouped radio tab stops after element IDs are assigned.
void RadiosPrepareFocus(Window* win, El* root);
} // namespace gpui
#endif // GPUI_BASE_RADIO_GROUP_H_
