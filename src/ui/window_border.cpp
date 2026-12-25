#include "ui/window_border.h"
#include "gpui/platform.h"

namespace gpui {

namespace component {

int WindowShadowRegions(Size window, Edges insets, Corners radii,
                        Bounds (&regions)[8]) {
    Bounds frame = Bounds{0, 0, window.w, window.h}.Inset(insets);
    float right = frame.Right();
    float bottom = frame.Bottom();
    const Bounds candidates[] = {
        {0, 0, window.w, frame.y},
        {0, bottom, window.w, window.h - bottom},
        {0, frame.y, frame.x, frame.h},
        {right, frame.y, window.w - right, frame.h},
        {frame.x, frame.y, radii.tl, radii.tl},
        {right - radii.tr, frame.y, radii.tr, radii.tr},
        {frame.x, bottom - radii.bl, radii.bl, radii.bl},
        {right - radii.br, bottom - radii.br, radii.br, radii.br},
    };
    int count = 0;
    for (Bounds region : candidates) {
        if (region.w > 0 && region.h > 0) regions[count++] = region;
    }
    return count;
}

static void AddFrameShadow(El* backdrop, Size window, Edges insets,
                           Corners radii, float opacity) {
    Bounds frame = Bounds{0, 0, window.w, window.h}.Inset(insets);
    if (frame.w <= 0 || frame.h <= 0) return;
    // Keep the original ambient and contact layers. The caster sits behind
    // the frame, clipped to bands outside it and to its rounded corners.
    Rgba ink = Rgba8(0, 0, 0, (uint8_t)(46 * opacity));
    const BoxShadow shadows[] = {{0, 2, 10, -1, ink, false},
                                 {0, 1, 3, 0, ink, false}};
    Bounds regions[8];
    int count = WindowShadowRegions(window, insets, radii, regions);
    Arena* a = backdrop->arena;
    El* shadow = Div(a)->Absolute()->Left(0)->Top(0)->W(window.w)->H(window.h);
    for (int i = 0; i < count; ++i) {
        Bounds region = regions[i];
        El* caster = Div(a)
                         ->Absolute()
                         ->Left(frame.x - region.x)
                         ->Top(frame.y - region.y)
                         ->W(frame.w)
                         ->H(frame.h)
                         ->Corners(radii.tl, radii.tr, radii.br, radii.bl)
                         ->Shadows(shadows, 2);
        shadow->Child(Div(a)
                          ->Absolute()
                          ->Left(region.x)
                          ->Top(region.y)
                          ->W(region.w)
                          ->H(region.h)
                          ->ClipX()
                          ->ClipY()
                          ->Child(caster));
    }
    backdrop->Child(shadow);
}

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

Bounds WindowVisibleFrame(Window* window) {
    if (!window) {
        return {};
    }
    WinSize view = WindowSize(window);
    return Bounds{0, 0, view.dipW, view.dipH}.Inset(WindowPaddings(window));
}

bool WindowInputRegion(Size window, Edges insets, float hitSize, Bounds* out) {
    if (insets.top == 0 && insets.bottom == 0 && insets.left == 0 &&
        insets.right == 0) {
        return false;
    }
    Edges outer = Edges::New(std::max(0.f, insets.left - hitSize),
                             std::max(0.f, insets.right - hitSize),
                             std::max(0.f, insets.top - hitSize),
                             std::max(0.f, insets.bottom - hitSize));
    *out = Bounds{0, 0, window.w, window.h}.Inset(outer);
    return true;
}

// sync_input_region: gives the platform the region when it differs from the
// one last given. Rust defers this until the frame is presented, since on
// Wayland it commits the surface; an X11 shape has no such tie to a frame.
static void SyncInputRegion(Window* window, bool has, Bounds region) {
    const Bounds& last = window->inputRegion;
    if (window->hasInputRegion == has &&
        (!has || (last.x == region.x && last.y == region.y &&
                  last.w == region.w && last.h == region.h))) {
        return;
    }
    window->hasInputRegion = has;
    window->inputRegion = has ? region : Bounds{};
    PlatSetInputRegion(window, has ? &region : nullptr);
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
            SyncInputRegion(cx->win, false, {});
        }
        El* backdrop = Div(a)->PathClick(StrL("window-backdrop"))->SizeFull();
        if (child) backdrop->Child(child);
        return backdrop;
    }
    // A window tiled on every side keeps its platform inset but draws no
    // shadow: there is nothing for one to fall on.
    float visualShadow = effectiveTiling.AllTiled() ? 0.f : shadowSize;
    Edges insets = WindowBorderInsets(visualShadow, effectiveTiling);
    // The shadow is part of the window. Without an input region a click on it
    // would focus this window instead of reaching the one below.
    if (cx->win) {
        WinSize size = WindowSize(cx->win);
        Bounds region;
        bool has = WindowInputRegion(
            {size.dipW, size.dipH}, insets,
            cx->win->opts.resizable ? resizeHitSize : 0.f, &region);
        SyncInputRegion(cx->win, has, region);
    }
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

    if (!effectiveTiling.IsTiled() && shadowSize > 0) {
        WinSize window = WindowSize(cx->win);
        float opacity = WindowIsActive(cx) ? 1.f : 0.7f;
        AddFrameShadow(backdrop, {window.dipW, window.dipH}, insets, corners,
                       opacity);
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
    if (child) {
        frame->Child(child);
    }
    backdrop->Child(frame);
    return backdrop;
}

} // namespace component
} // namespace gpui
