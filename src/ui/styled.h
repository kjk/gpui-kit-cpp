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

// `shadows` at `strength` of their own ink, for a surface that fades in or
// out. A surface that is still translucent does not hide its own shadow, so
// the ink fades faster than the surface.
inline void FadedShadow(BoxShadow* shadows, int count, float strength) {
    if (!shadows || count <= 0) {
        return;
    }
    if (strength < 0.f) {
        strength = 0.f;
    }
    if (strength > 1.f) {
        strength = 1.f;
    }
    for (int i = 0; i < count; i++) {
        float a = (float)shadows[i].color.a * strength;
        shadows[i].color.a = (uint8_t)(a + 0.5f);
    }
}

// shadcn/ui's `shadow-lg`, the elevation it lifts a toast to. The radii are
// Tailwind's halved: CSS blur is twice the gaussian deviation GPUI paints.
inline void ToastShadow(BoxShadow out[2]) {
    Rgba ink = RgbaHsla(0, 0, 0, 0.1f);
    out[0] = {0, 10, 7.5f, -3, ink, false};
    out[1] = {0, 4, 3.f, -4, ink, false};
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
