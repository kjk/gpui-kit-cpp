#ifndef GPUI_SRC_UI_STYLED_H_
#define GPUI_SRC_UI_STYLED_H_
/* UI styled extensions — crates/ui/src/styled.rs. */

#include "base/styled.h"
#include "ui/sizing.h"

namespace gpui::component {

// is_focus_visible for click-driven controls. Paint reads the resolved
// focus ID after layout, so a path-derived handle works here too.
inline El* KeyboardFocusRing(El* element, bool enabled = true) {
    element->focusRingKeyboardOnly = true;
    return element->FocusRing(enabled);
}

// Corner radius for a surface nested `inset` inside a frame of radius
// `outer`, so the band between them stays even: max(0, outer - gap).
inline float ConcentricRadius(float outer, float inset) {
    float r = outer - inset;
    return r > 0.f ? r : 0.f;
}

// shadcn/ui's shadow-sm for a control raised inside its container. GPUI's
// blur radius is the gaussian deviation, half the CSS blur radius.
inline El* RaisedShadow(El* element) {
    if (!element) {
        return nullptr;
    }
    Rgba ink = Rgba8(0, 0, 0, 26);
    BoxShadow shadows[] = {
        {0, 1, 1.5f, 0, ink, false},
        {0, 1, 1.f, -1.f, ink, false},
    };
    return element->Shadows(shadows, 2);
}

} // namespace gpui::component
#endif // GPUI_SRC_UI_STYLED_H_
