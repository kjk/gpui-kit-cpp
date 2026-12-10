#ifndef GPUI_GPUI_ACCESSIBILITY_ROLES_H_
#define GPUI_GPUI_ACCESSIBILITY_ROLES_H_

#include "gpui/gpui.h"

namespace gpui {

// AccessKit variant names as consecutive NUL-terminated strings. The first
// name is AccessibilityRole::Unknown.
const char* AccessibilityRoleVariants();
Str AccessibilityRoleVariantName(AccessibilityRole role);

} // namespace gpui

#endif // GPUI_GPUI_ACCESSIBILITY_ROLES_H_
