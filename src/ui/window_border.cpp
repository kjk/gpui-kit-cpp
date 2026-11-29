#include "ui/window_border.h"

namespace gpui {

namespace component {

Corners WindowCornerRadii(float radius, bool clientDecorated,
                          WindowTiling tiling) {
    if (!clientDecorated) {
        return {};
    }
    return {tiling.top || tiling.left ? 0.f : radius,
            tiling.top || tiling.right ? 0.f : radius,
            tiling.bottom || tiling.right ? 0.f : radius,
            tiling.bottom || tiling.left ? 0.f : radius};
}

Corners WindowCornerRadii(Window* window, const App* app) {
    if (!WindowClientDecorated(window) || window->maximized) {
        return {};
    }
    return WindowCornerRadii(ThemeNow(app).windowRadius, true, window->tiling);
}


Edges WindowPaddings(Window* window) {
    if (!window || !WindowClientDecorated(window)) {
        return {};
    }
    float shadow =
        window->clientInset >= 0 ? window->clientInset : WindowShadowSize();
    return WindowBorderInsets(shadow, window->tiling);
}

Edges WindowContentInsets(Window* window) {
    if (!window || !WindowClientDecorated(window)) {
        return {};
    }
    float shadow =
        window->clientInset >= 0 ? window->clientInset : WindowShadowSize();
    Edges insets = WindowBorderInsets(shadow, window->tiling);
    const WindowTiling& tiling = window->tiling;
    if (!tiling.top) {
        insets.top += kWindowBorderSize;
    }
    if (!tiling.bottom) {
        insets.bottom += kWindowBorderSize;
    }
    if (!tiling.left) {
        insets.left += kWindowBorderSize;
    }
    if (!tiling.right) {
        insets.right += kWindowBorderSize;
    }
    return insets;
}

Edges WindowSafeInsets(Window* window) {
    if (!window) {
        return {};
    }
    WinSize view = WindowSize(window);
    Bounds visible = WindowFullyVisibleBounds(window);
    Edges insets = {};
    insets.top = visible.y;
    insets.left = visible.x;
    insets.right = view.dipW - visible.Right();
    insets.bottom = view.dipH - visible.Bottom();
    return insets;
}


WindowBorder* WindowBorder::New(Ctx* cx) {
    Arena* a = cx->a;
    WindowBorder* w = ArenaNew<WindowBorder>(a);
    w->a = a;
    w->cx = cx;
    return w;
}
WindowBorder* WindowBorder::Child(El* e) {
    child = e;
    return this;
}
WindowBorder* WindowBorder::ShadowSize(float v) {
    shadowSize = v;
    return this;
}
WindowBorder* WindowBorder::ResizeHitSize(float v) {
    resizeHitSize = v;
    return this;
}
WindowBorder* WindowBorder::Tiling(WindowTiling v) {
    tiling = v;
    hasTiling = true;
    return this;
}

El* WindowBorder::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    bool clientDecorated = !cx->win || WindowClientDecorated(cx->win);
    WindowTiling effectiveTiling =
        hasTiling || !cx->win ? tiling : cx->win->tiling;
    if (!hasTiling && cx->win && cx->win->maximized) {
        effectiveTiling.top = effectiveTiling.bottom = true;
        effectiveTiling.left = effectiveTiling.right = true;
    }
    // window.set_client_inset(platform_inset). Rust keeps the full platform
    // inset even when tiling suppresses the visual shadow on one or all
    // edges, so Positioner never places a popup under the resize frame.
    if (cx->win) {
        cx->win->paint.clientInset = shadowSize;
        cx->win->clientInset = shadowSize;
        cx->win->tiling = effectiveTiling;
        cx->win->resizeHitSize = resizeHitSize;
    }
    // uses_client_border: a server-decorated window's platform owns the
    // frame, border and shadow. The wrapper stays, with the same
    // window-backdrop id as the client frame: decorations can change while
    // the window is open, and an id that appears or disappears would drop
    // keyed state under the root.
    if (!clientDecorated) {
        if (cx->win) {
            cx->win->paint.clientInset = 0;
            cx->win->clientInset = 0;
        }
        El* backdrop = Div(a)->PathClick(StrL("window-backdrop"))->SizeFull();
        if (child) backdrop->Child(child);
        return backdrop;
    }
    // A window tiled on every side keeps its platform inset but draws no
    // shadow: there is nothing for one to fall on.
    float visualShadow = effectiveTiling.AllTiled() ? 0.f : shadowSize;
    Edges insets = WindowBorderInsets(visualShadow, effectiveTiling);
    // GPUI reports these to the compositor on Wayland. The Linux port
    // uses X11, so the radii are applied to the drawn surfaces here.
    Corners corners = WindowCornerRadii(th.windowRadius, true, effectiveTiling);

    El* backdrop = Div(a)
                       ->PathClick(StrL("window-backdrop"))
                       ->FlexCol()
                       ->SizeFull()
                       ->ClipX()
                       ->ClipY()
                       ->Corners(corners.tl, corners.tr, corners.br, corners.bl)
                       ->Bg(Rgba8(0, 0, 0, 0));
    if (insets.top > 0) {
        backdrop->PadT(insets.top);
    }
    if (insets.bottom > 0) {
        backdrop->PadB(insets.bottom);
    }
    if (insets.left > 0) {
        backdrop->PadL(insets.left);
    }
    if (insets.right > 0) {
        backdrop->PadR(insets.right);
    }

    // The frame itself: a one-pixel border on every side the window is not
    // tiled against. Only the shadow dims while the window is inactive.
    El* frame = Div(a)
                    ->FlexCol()
                    ->Flex1()
                    ->MinW(0)
                    ->MinH(0)
                    ->W(kFill)
                    ->ClipX()
                    ->ClipY()
                    ->Corners(corners.tl, corners.tr, corners.br, corners.bl)
                    ->Bg(Rgba8(0, 0, 0, 0));
    Rgba border = th.windowBorder;
    float activeOpacity = WindowIsActive(cx) ? 1.f : 0.7f;
    if (!effectiveTiling.top) {
        frame->BorderT(kWindowBorderSize, border);
    }
    if (!effectiveTiling.bottom) {
        frame->BorderB(kWindowBorderSize, border);
    }
    if (!effectiveTiling.left) {
        frame->BorderL(kWindowBorderSize, border);
    }
    if (!effectiveTiling.right) {
        frame->BorderR(kWindowBorderSize, border);
    }
    if (!effectiveTiling.IsTiled() && shadowSize > 0) {
        // The exact two layers from window_border.rs: ambient first, contact
        // second. El copies them into the frame arena.
        BoxShadow shadows[2] = {
            {0, 2, 10, -1, Rgba8(0, 0, 0, (uint8_t)(46 * activeOpacity)),
             false},
            {0, 1, 3, 0, Rgba8(0, 0, 0, (uint8_t)(46 * activeOpacity)), false},
        };
        frame->Shadows(shadows, 2);
    }
    if (child) {
        frame->Child(child);
    }
    backdrop->Child(frame);
    return backdrop;
}

} // namespace component
} // namespace gpui
