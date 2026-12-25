#ifndef GPUI_SRC_UI_WINDOW_BORDER_H_
#define GPUI_SRC_UI_WINDOW_BORDER_H_
/* Window border — crates/ui/src/window_border.rs

   A client-decorated window draws its own frame: a band of shadow padding
   around it, a one-pixel border inside that, and a resize hit band along the
   inner frame. A server-decorated one — which is what Windows and macOS give
   us — draws none of it, and `WindowBorderInsets` answers zero. */

#include "ui/sizing.h"

namespace gpui {

namespace component {

// SHADOW_SIZE: the padding a client-decorated window keeps around its frame
// for the shadow. Zero on the platforms whose window manager draws one.
inline float WindowShadowSize() {
    return PlatWindowShadowSize();
}
const float kWindowBorderSize = 1;
// Half the width of the band a press counts as a resize, either side of the
// visible frame.
const float kWindowResizeHitSize = 4;
// Compatibility spelling retained for callers of the earlier port. The
// state itself belongs to the platform window, as gpui::Tiling does in Rust.
using WindowTiling = gpui::Tiling;

// Child clipping is rectangular. A background that touches the frame
// should use the same rounding on its adjoining corners.
Corners WindowCornerRadii(float radius, bool clientDecorated,
                          WindowTiling tiling);
Corners WindowCornerRadii(Window* window, const App* app);

// window_paddings: visible-frame insets for fixed overlays. Server-decorated
// windows have none; client decorations use the stable inset WindowBorder
// installed, or the platform default before its first render.
Edges WindowPaddings(Window* window);

// window_frame_bounds: the visible frame, in window coordinates. This is the
// window without its shadow, which takes no pointer input, so nothing
// interactive may be placed there.
Bounds WindowVisibleFrame(Window* window);

// input_region: the part of the window that takes pointer input. It is the
// visible frame, `insets` in from the window's edges, grown by `hitSize` on
// each side that has a shadow so the resize band outside the frame still
// works. False, the whole window, when no side has a shadow.
bool WindowInputRegion(Size window, Edges insets, float hitSize, Bounds* out);

// window_content_insets: the per-side inset from the window bounds to the
// visible frame's content area. This is WindowPaddings plus the frame's own
// border, which the window wrapper draws on every side it is not tiled
// against, and it is what lays an element flush against the inside of the
// frame rather than a border's width out from it.
Edges WindowContentInsets(Window* window);

// window_safe_insets: the per-side inset from the window bounds to the
// part that is fully visible, under no system bar, cutout or keyboard.
// Zero on desktop.
Edges WindowSafeInsets(Window* window);

// client_frame_insets, resize_edge and its ResizeEdge are the runtime's
// (gpui.h, beside gpui::Tiling): the platform window hit-tests its frame with
// them. These keep the component spellings.
using ::gpui::WindowBorderInsets;
using ::gpui::WindowBorderOffersResize;
using ::gpui::WindowEdge;
using ::gpui::WindowResizeEdge;

// Window-coordinate clips for the frame shadow: four bands and up to four
// squares where the frame's rounded corners curve away.
int WindowShadowRegions(Size window, Edges insets, Corners radii,
                        Bounds (&regions)[8]);

struct WindowBorder {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    El* child = nullptr;
    float shadowSize = WindowShadowSize();
    float resizeHitSize = kWindowResizeHitSize;
    WindowTiling tiling = {};
    bool hasTiling = false;

    static WindowBorder* New(Ctx* cx);
    WindowBorder* Child(El* e);
    WindowBorder* ShadowSize(float v);
    WindowBorder* ResizeHitSize(float v);
    WindowBorder* Tiling(WindowTiling v);
    El* IntoEl();
};

} // namespace component
} // namespace gpui
#endif // GPUI_SRC_UI_WINDOW_BORDER_H_
