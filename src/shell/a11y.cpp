#include "shell/a11y.h"
#include "gpui/accessibility_roles.h"

namespace gpui::shell {

static bool RoleNameMatches(Str snake, const char* variantName) {
    if (!snake || !variantName) return false;
    int at = 0;
    for (int i = 0; variantName[i]; i++) {
        char ch = variantName[i];
        if (ch >= 'A' && ch <= 'Z') {
            if (i > 0) {
                if (at >= len(snake) || snake.s[at] != '_') return false;
                at++;
            }
            ch = (char)(ch - 'A' + 'a');
        }
        if (at >= len(snake) || snake.s[at] != ch) return false;
        at++;
    }
    return at == len(snake);
}

AccessibilityRole AccessibilityRoleFromName(Str name) {
    if (!name) return AccessibilityRole::None;
    int role = 1;
    for (const char* at = AccessibilityRoleVariants(); *at;
         at += strlen(at) + 1, role++) {
        if (RoleNameMatches(name, at)) return (AccessibilityRole)role;
    }
    return AccessibilityRole::None;
}

int AccessibilityRoleNameCount() {
    int count = 0;
    for (const char* at = AccessibilityRoleVariants(); *at;
         at += strlen(at) + 1) {
        count++;
    }
    return count;
}

} // namespace gpui::shell
