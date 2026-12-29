#ifndef GPUI_BASE_TOGGLE_GROUP_H_
#define GPUI_BASE_TOGGLE_GROUP_H_
/* Unstyled toggle group — crates/base/src/toggle_group.rs */

#include "gpui/gpui.h"

namespace gpui {

// A container for a set of toggles. The group is one tab stop. Left and
// Right, or Up and Down when the axis is vertical, move focus between the
// enabled toggles and wrap. Home and End go to the first and last. Moving
// focus does not press a toggle. The axis also states the orientation to
// assistive technology; the caller still lays the children out.
//
// Inside a toolbar the toolbar owns the arrow keys, so the group leaves
// each toggle its own tab stop.
struct ToggleGroup {
    static El* New(Ctx* cx, Str id, Axis axis = Axis::Horizontal);
};

// Resolve grouped toggle tab stops after element IDs are assigned.
void ToggleGroupsPrepareFocus(Window* win, El* root);
} // namespace gpui
#endif // GPUI_BASE_TOGGLE_GROUP_H_
