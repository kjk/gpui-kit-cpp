/* cairo + Pango backend for Paint.h.

   cairo's user space is y-down with clockwise-increasing angles, the same
   convention the element tree uses, so nothing here flips coordinates. */

#include "base/text_boundary.h"
#include "gpui/paint.h"
#include "gpui/paint_backend.h"
#include "gpui/scene.h"

#include <math.h>
#include <cairo/cairo.h>
#include <cairo/cairo-xlib.h>
#include <pango/pangocairo.h>
#define GLIB_DISABLE_DEPRECATION_WARNINGS
#include <gdk-pixbuf/gdk-pixbuf.h>

namespace gpui {

static bool gOffscreenWasRecording = false;
static bool gNoSceneBegin = false;

struct PaintApp {
    // A cairo-backed font map context, so a layout can be shaped and measured
    // without a target bound.
    PangoContext* pango = nullptr;
    // The same, with a fixed base direction: Pango reads a layout's direction
    // from its context, not the layout, for a run that sets one (TextDir).
    PangoContext* pangoLtr = nullptr;
    PangoContext* pangoRtl = nullptr;
};

static PangoContext* PangoContextNew(PangoFontMap* map, PangoDirection dir) {
    PangoContext* c = pango_font_map_create_context(map);
    if (!c) {
        return nullptr;
    }
    pango_context_set_base_dir(c, dir);
    // Grayscale AA, not the fontconfig default of subpixel: a frame is drawn
    // into an image surface and blitted, so LCD filtering would bake color
    // fringes into text that DirectWrite does not produce.
    cairo_font_options_t* fo = cairo_font_options_create();
    cairo_font_options_set_antialias(fo, CAIRO_ANTIALIAS_GRAY);
    cairo_font_options_set_hint_style(fo, CAIRO_HINT_STYLE_SLIGHT);
    cairo_font_options_set_hint_metrics(fo, CAIRO_HINT_METRICS_OFF);
    pango_cairo_context_set_font_options(c, fo);
    cairo_font_options_destroy(fo);
    // Sizes are set in absolute device units, so keep the context at 1:1.
    pango_cairo_context_set_resolution(c, 96.0);
    return c;
}

struct PaintTarget {
    cairo_t* cr = nullptr;
#if defined(GPUI_HAVE_X11_NATIVE_OVERLAY)
    cairo_t* overlay = nullptr;
    bool overlayDirect = false;
#endif
};

// ─── lifecycle ────────────────────────────────────────────────────────────

PaintApp* PaintAppNew() {
    auto* pa = new PaintApp();
    PangoFontMap* map = pango_cairo_font_map_get_default();
    if (!map) {
        delete pa;
        return nullptr;
    }
    pa->pango = PangoContextNew(map, PANGO_DIRECTION_LTR);
    if (!pa->pango) {
        delete pa;
        return nullptr;
    }
    pa->pangoLtr = PangoContextNew(map, PANGO_DIRECTION_LTR);
    pa->pangoRtl = PangoContextNew(map, PANGO_DIRECTION_RTL);
    return pa;
}

void PaintAppFree(PaintApp* pa) {
    if (!pa) {
        return;
    }
    PangoContext* contexts[] = {pa->pango, pa->pangoLtr, pa->pangoRtl};
    for (PangoContext* c : contexts) {
        if (c) {
            g_object_unref(c);
        }
    }
    delete pa;
}

void PaintListInstalledFonts(PaintApp* pa, Vec<Str>* out) {
    (void)pa;
    PangoFontMap* map = pango_cairo_font_map_get_default();
    PangoFontFamily** families = nullptr;
    int count = 0;
    if (map) {
        pango_font_map_list_families(map, &families, &count);
    }
    for (int i = 0; i < count; i++) {
        const char* name = pango_font_family_get_name(families[i]);
        if (name && name[0]) {
            VecAppend(*out, StrDup(Str(name)));
        }
    }
    g_free(families);
}

Str PaintSystemUIFontMappedFamily() {
    // CosmicTextSystem::new("IBM Plex Sans"): the Linux mapping of
    // `.SystemUIFont`, which most desktops do not ship.
    return StrL("IBM Plex Sans");
}

bool PaintFontFamilyHasBoldFace(PaintApp* pa, Str name) {
    if (!pa || len(name) == 0) return false;
    PangoFontMap* map = pango_context_get_font_map(pa->pango);
    if (!map) return false;
    PangoFontFamily** families = nullptr;
    int count = 0;
    pango_font_map_list_families(map, &families, &count);
    bool bold = false;
    for (int i = 0; i < count && !bold; i++) {
        const char* fam = pango_font_family_get_name(families[i]);
        if (!fam || !StrEqI(Str(fam), name)) continue;
        PangoFontFace** faces = nullptr;
        int nFaces = 0;
        pango_font_family_list_faces(families[i], &faces, &nFaces);
        bool regular = false;
        bool heavy = false;
        for (int f = 0; f < nFaces; f++) {
            PangoFontDescription* desc = pango_font_face_describe(faces[f]);
            int weight = pango_font_description_get_weight(desc);
            if (weight >= 600) heavy = true;
            if (weight > 0 && weight <= 500) regular = true;
            pango_font_description_free(desc);
        }
        g_free(faces);
        // One face answers both weights, including a variable font listed as
        // a single face. A bold face of its own is a second, heavier face.
        bold = regular && heavy;
    }
    g_free(families);
    return bold;
}

bool PaintFontFamilyInstalled(PaintApp* pa, Str name) {
    if (!pa || len(name) == 0) return false;
    PangoFontMap* map = pango_context_get_font_map(pa->pango);
    if (!map) return false;

    PangoFontDescription* request = pango_font_description_new();
    pango_font_description_set_family(request, StrDup(GetTempArena(), name).s);
    pango_font_description_set_size(request, 12 * PANGO_SCALE);
    PangoFont* font = pango_font_map_load_font(map, pa->pango, request);
    pango_font_description_free(request);
    if (!font) return false;

    PangoFontDescription* resolved = pango_font_describe(font);
    bool found = resolved &&
                 StrEqI(Str(pango_font_description_get_family(resolved)), name);
    if (resolved) pango_font_description_free(resolved);
    g_object_unref(font);
    return found;
}

void PaintTargetDestroy(PaintTarget* rt) {
#if defined(GPUI_HAVE_X11_NATIVE_OVERLAY)
    if (rt->overlay) cairo_destroy(rt->overlay);
#endif
    if (rt->cr) {
        cairo_destroy(rt->cr);
    }
    delete rt;
}

// `native` is the window's cairo_surface_t; the context is per-frame because
// an XCB/Xlib surface is resized under us between expose events.
bool PaintTargetBegin(PaintCtx* ctx, void* native, int, int) {
    if (!PaintTargetReplace(ctx, native)) {
        return false;
    }
    auto* t = new PaintTarget();
    t->cr = cairo_create((cairo_surface_t*)native);
    if (!t->cr || cairo_status(t->cr) != CAIRO_STATUS_SUCCESS) {
        if (t->cr) {
            cairo_destroy(t->cr);
        }
        delete t;
        return false;
    }
    ctx->rt = t;
    cairo_set_antialias(t->cr, CAIRO_ANTIALIAS_DEFAULT);
    if (SceneOn() && !gNoSceneBegin) {
        scene::FrameBegin(ctx);
    }
    return true;
}

// The offscreen target: an image surface rather than the window's, kept here
// until the pixels are read back out of it.
static cairo_surface_t* gOffscreenSurface = nullptr;

bool PaintTargetBeginOffscreen(PaintCtx* ctx, int pxW, int pxH) {
    return PaintTargetBeginOffscreenScaled(ctx, pxW, pxH, 1.f);
}

bool PaintTargetBeginOffscreenScaled(PaintCtx* ctx, int pxW, int pxH,
                                     float scale) {
    gOffscreenWasRecording = scene::SuspendBegin();
    if (!ctx || !ctx->pa || pxW <= 0 || pxH <= 0) {
        scene::SuspendEnd(gOffscreenWasRecording);
        return false;
    }
    cairo_surface_t* surf =
        cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pxW, pxH);
    if (!surf || cairo_surface_status(surf) != CAIRO_STATUS_SUCCESS) {
        if (surf) {
            cairo_surface_destroy(surf);
        }
        scene::SuspendEnd(gOffscreenWasRecording);
        return false;
    }
    gNoSceneBegin = true;
    if (!PaintTargetBegin(ctx, surf, pxW, pxH)) {
        gNoSceneBegin = false;
        cairo_surface_destroy(surf);
        scene::SuspendEnd(gOffscreenWasRecording);
        return false;
    }
    gNoSceneBegin = false;
    cairo_scale(ctx->rt->cr, scale, scale);
    gOffscreenSurface = surf;
    return true;
}

bool PaintTargetEndOffscreen(PaintCtx* ctx, uint8_t* outBgra) {
    if (!ctx || !ctx->rt || !gOffscreenSurface) {
        scene::SuspendEnd(gOffscreenWasRecording);
        return false;
    }
    cairo_surface_flush(gOffscreenSurface);
    if (outBgra) {
        int w = cairo_image_surface_get_width(gOffscreenSurface);
        int h = cairo_image_surface_get_height(gOffscreenSurface);
        int stride = cairo_image_surface_get_stride(gOffscreenSurface);
        const uint8_t* src = cairo_image_surface_get_data(gOffscreenSurface);
        // CAIRO_FORMAT_ARGB32 is already premultiplied BGRA on a little
        // endian machine; the rows are copied without their padding.
        PaintCopyBgraRows(outBgra, (size_t)w * 4, src, (size_t)stride, w, h);
    }
    PaintTargetFree(ctx);
    cairo_surface_destroy(gOffscreenSurface);
    gOffscreenSurface = nullptr;
    scene::SuspendEnd(gOffscreenWasRecording);
    return true;
}

#if defined(GPUI_HAVE_X11_NATIVE_OVERLAY)
static bool PrepareNativeOverlayTarget(PaintCtx* ctx) {
    if (!ctx || !ctx->rt) return false;
    PaintTarget* target = ctx->rt;
    if (target->overlay) return true;
    cairo_surface_t* surface = LinuxWindowNativeOverlay(ctx->window);
    if (!surface) return false;
    cairo_t* overlay = cairo_create(surface);
    if (cairo_status(overlay) != CAIRO_STATUS_SUCCESS) {
        cairo_destroy(overlay);
        return false;
    }
    cairo_set_operator(overlay, CAIRO_OPERATOR_CLEAR);
    cairo_paint(overlay);
    cairo_set_operator(overlay, CAIRO_OPERATOR_OVER);
    target->overlay = overlay;
    return true;
}

bool PaintEnableNativeOverlay(PaintCtx* ctx) {
    if (ctx && ctx->rt && ctx->rt->overlay) return true;
    return scene::Recording() && PrepareNativeOverlayTarget(ctx);
}

PaintTarget* PaintBeginDirectNativeOverlay(PaintCtx* ctx) {
    if (!PrepareNativeOverlayTarget(ctx)) return nullptr;
    auto* tree = ctx->rt;
    tree->overlayDirect = true;
    std::swap(tree->cr, tree->overlay);
    return tree;
}

void PaintEndDirectNativeOverlay(PaintCtx*, PaintTarget* tree) {
    std::swap(tree->cr, tree->overlay);
}
#endif

bool PaintTargetEnd(PaintCtx* ctx) {
    if (!ctx || !ctx->rt || !ctx->rt->cr) {
        return false;
    }
#if defined(GPUI_HAVE_X11_NATIVE_OVERLAY)
    auto* target = ctx->rt;
    if (cairo_t* overlay = target->overlay) {
        if (!target->overlayDirect) {
            scene::FrameEnd(ctx, nullptr);
            scene::Replay(ctx, nullptr, scene::ReplayLayers::Tree);
            std::swap(target->cr, target->overlay);
            scene::Replay(ctx, nullptr, scene::ReplayLayers::Deferred);
            std::swap(target->cr, target->overlay);
        }
        cairo_surface_flush(cairo_get_target(overlay));
        LinuxWindowNativeOverlayReady(ctx->window);
    } else {
        PaintSceneFinish(ctx, LinuxWindowHadNativeOverlay(ctx->window));
    }
#else
    PaintSceneFinish(ctx, false);
#endif
    cairo_surface_t* surf = cairo_get_target(ctx->rt->cr);
    if (surf) {
        cairo_surface_flush(surf);
    }
    PaintTargetFree(ctx);
    return true;
}

// ─── canvas ───────────────────────────────────────────────────────────────

static cairo_t* Cr(PaintCtx* ctx) {
    return (ctx && ctx->rt) ? ctx->rt->cr : nullptr;
}

// element_opacity: the colour is faded by the opacity in force on its way to
// cairo, which is the one place every colour passes through.
static void SetColor(PaintCtx* ctx, cairo_t* cr, Rgba c) {
    c = PaintFade(ctx, c);
    cairo_set_source_rgba(cr, c.r / 255.0, c.g / 255.0, c.b / 255.0,
                          c.a / 255.0);
}

// D2D measures a dash pattern in stroke widths; cairo in user units.
static void SetDash(cairo_t* cr, const float* dash, float stroke) {
    if (!dash) {
        cairo_set_dash(cr, nullptr, 0, 0);
        return;
    }
    double d[2] = {dash[0] * stroke, dash[1] * stroke};
    cairo_set_dash(cr, d, 2, 0);
}

static void RoundRectPath(cairo_t* cr, float x, float y, float w, float h,
                          float r) {
    float rmax = (w < h ? w : h) * 0.5f;
    if (r > rmax) {
        r = rmax;
    }
    if (r <= 0) {
        cairo_rectangle(cr, x, y, w, h);
        return;
    }
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -kPi / 2, 0);
    cairo_arc(cr, x + w - r, y + h - r, r, 0, kPi / 2);
    cairo_arc(cr, x + r, y + h - r, r, kPi / 2, kPi);
    cairo_arc(cr, x + r, y + r, r, kPi, 3 * kPi / 2);
    cairo_close_path(cr);
}

void PaintBackendCanvasClear(PaintCtx* ctx, Rgba c) {
    cairo_t* cr = Cr(ctx);
    if (!cr) {
        return;
    }
    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    SetColor(ctx, cr, c);
    cairo_paint(cr);
    cairo_restore(cr);
}

void PaintBackendCanvasFillRect(PaintCtx* ctx, float x, float y, float w,
                                float h, Rgba c) {
    cairo_t* cr = Cr(ctx);
    if (!cr || w <= 0 || h <= 0 || c.a == 0) {
        return;
    }
    SetColor(ctx, cr, c);
    cairo_rectangle(cr, x, y, w, h);
    cairo_fill(cr);
}

void PaintBackendCanvasFillRound(PaintCtx* ctx, float x, float y, float w,
                                 float h, float r, Rgba c) {
    cairo_t* cr = Cr(ctx);
    if (!cr || w <= 0 || h <= 0 || c.a == 0) {
        return;
    }
    SetColor(ctx, cr, c);
    RoundRectPath(cr, x, y, w, h, r);
    cairo_fill(cr);
}

void PaintBackendCanvasStrokeRound(PaintCtx* ctx, float x, float y, float w,
                                   float h, float r, float stroke, Rgba c,
                                   const float* dash) {
    cairo_t* cr = Cr(ctx);
    if (!cr || stroke <= 0 || w <= 0 || h <= 0) {
        return;
    }
    SetColor(ctx, cr, c);
    cairo_set_line_width(cr, stroke);
    SetDash(cr, dash, stroke);
    // Inset by half the stroke: cairo, like D2D, centers it on the path.
    RoundRectPath(cr, x + stroke * 0.5f, y + stroke * 0.5f, w - stroke,
                  h - stroke, r);
    cairo_stroke(cr);
    cairo_set_dash(cr, nullptr, 0, 0);
}

void PaintBackendCanvasLine(PaintCtx* ctx, float x1, float y1, float x2,
                            float y2, float stroke, Rgba c, const float* dash) {
    cairo_t* cr = Cr(ctx);
    if (!cr) {
        return;
    }
    SetColor(ctx, cr, c);
    cairo_set_line_width(cr, stroke);
    SetDash(cr, dash, stroke);
    cairo_move_to(cr, x1, y1);
    cairo_line_to(cr, x2, y2);
    cairo_stroke(cr);
    cairo_set_dash(cr, nullptr, 0, 0);
}

void PaintBackendCanvasEllipse(PaintCtx* ctx, float cx, float cy, float rx,
                               float ry, float stroke, Rgba c) {
    cairo_t* cr = Cr(ctx);
    if (!cr || rx <= 0 || ry <= 0) {
        return;
    }
    SetColor(ctx, cr, c);
    cairo_save(cr);
    cairo_translate(cr, cx, cy);
    cairo_scale(cr, rx, ry);
    cairo_new_sub_path(cr);
    cairo_arc(cr, 0, 0, 1, 0, 2 * kPi);
    cairo_restore(cr);
    if (stroke > 0) {
        cairo_set_line_width(cr, stroke);
        cairo_stroke(cr);
    } else {
        cairo_fill(cr);
    }
}

void PaintBackendCanvasPushClip(PaintCtx* ctx, float x, float y, float w,
                                float h) {
    cairo_t* cr = Cr(ctx);
    if (!cr) {
        return;
    }
    cairo_save(cr);
    cairo_rectangle(cr, x, y, w, h);
    cairo_clip(cr);
}

void PaintBackendCanvasPopClip(PaintCtx* ctx) {
    cairo_t* cr = Cr(ctx);
    if (cr) {
        cairo_restore(cr);
    }
}

// ─── paths ────────────────────────────────────────────────────────────────
//
// cairo builds its path on the context, but Paint.h hands a Path around
// before there is anything to draw it on, so the ops are recorded and
// replayed at fill / stroke time.

enum PathCmd : uint8_t {
    kPathMove,
    kPathLine,
    kPathCubic,
    kPathArc,
    kPathClose
};

struct CairoPathOp {
    PathCmd cmd = kPathMove;
    bool clockwise = false;
    float a = 0, b = 0, c = 0, d = 0, e = 0, f = 0;
};

struct Path {
    PathHead head;
    Vec<CairoPathOp> ops;
};

Path* PathAlloc() {
    return new Path();
}

void PathDestroy(Path* p) {
    delete p;
}

static void Push(Path* p, const CairoPathOp& op) {
    if (p) {
        VecAppend(p->ops, op);
    }
}

void PathEmitMove(Path* p, float x, float y) {
    CairoPathOp op;
    op.cmd = kPathMove;
    op.a = x;
    op.b = y;
    Push(p, op);
}

void PathEmitLine(Path* p, float x, float y) {
    CairoPathOp op;
    op.cmd = kPathLine;
    op.a = x;
    op.b = y;
    Push(p, op);
}

void PathEmitCubic(Path* p, float x1, float y1, float x2, float y2, float x,
                   float y) {
    CairoPathOp op;
    op.cmd = kPathCubic;
    op.a = x1;
    op.b = y1;
    op.c = x2;
    op.d = y2;
    op.e = x;
    op.f = y;
    Push(p, op);
}

// cairo_arc draws a line from the current point to the arc start, which is
// why an arc opens a figure the same way a move does.
void PathEmitArc(Path* p, float cx, float cy, float r, float a0, float a1,
                 bool clockwise) {
    CairoPathOp op;
    op.cmd = kPathArc;
    op.clockwise = clockwise;
    op.a = cx;
    op.b = cy;
    op.c = r;
    op.d = a0;
    op.e = a1;
    Push(p, op);
}

void PathEmitClose(Path* p) {
    CairoPathOp op;
    op.cmd = kPathClose;
    Push(p, op);
}

static bool Replay(cairo_t* cr, Path* p) {
    if (!cr || !p || len(p->ops) == 0) {
        return false;
    }
    cairo_new_path(cr);
    cairo_set_fill_rule(cr, p->head.winding ? CAIRO_FILL_RULE_WINDING
                                            : CAIRO_FILL_RULE_EVEN_ODD);
    for (int i = 0; i < len(p->ops); i++) {
        const CairoPathOp& o = p->ops[i];
        switch (o.cmd) {
            case kPathMove:
                cairo_move_to(cr, o.a, o.b);
                break;
            case kPathLine:
                cairo_line_to(cr, o.a, o.b);
                break;
            case kPathCubic:
                cairo_curve_to(cr, o.a, o.b, o.c, o.d, o.e, o.f);
                break;
            case kPathArc:
                if (o.clockwise) {
                    cairo_arc(cr, o.a, o.b, o.c, o.d, o.e);
                } else {
                    cairo_arc_negative(cr, o.a, o.b, o.c, o.d, o.e);
                }
                break;
            case kPathClose:
                cairo_close_path(cr);
                break;
        }
    }
    return true;
}

// Every path draw starts here: save the state, move the retained geometry to
// (dx, dy) and build it in `cr`. False, with the state restored, when there
// is nothing to draw; otherwise the caller draws and restores.
static bool BeginPathDraw(cairo_t* cr, Path* p, float dx, float dy) {
    cairo_save(cr);
    cairo_translate(cr, dx, dy);
    if (!Replay(cr, p)) {
        cairo_restore(cr);
        return false;
    }
    return true;
}

void PaintBackendPathFill(PaintCtx* ctx, Path* p, Rgba c, float dx, float dy) {
    cairo_t* cr = Cr(ctx);
    if (!cr || !BeginPathDraw(cr, p, dx, dy)) {
        return;
    }
    SetColor(ctx, cr, c);
    cairo_fill(cr);
    cairo_restore(cr);
}

void PathFillGradientV(PaintCtx* ctx, Path* p, float y0, float y1, Rgba top,
                       Rgba bot) {
    PathFillGradient(ctx, p, 0, y0, 0, y1, top, bot);
}

// The two stops of a PathFillGradient / PathStrokeGradient pattern, faded for
// the current layer.
static void AddStops(PaintCtx* ctx, cairo_pattern_t* pat, Rgba from, Rgba to) {
    from = PaintFade(ctx, from);
    to = PaintFade(ctx, to);
    cairo_pattern_add_color_stop_rgba(pat, 0, from.r / 255.0, from.g / 255.0,
                                      from.b / 255.0, from.a / 255.0);
    cairo_pattern_add_color_stop_rgba(pat, 1, to.r / 255.0, to.g / 255.0,
                                      to.b / 255.0, to.a / 255.0);
}

// Stroke the path in `cr` with its source, joined and capped round or square,
// and put the caps back for the next draw.
static void StrokeCurrentPath(cairo_t* cr, float stroke, bool roundCaps) {
    cairo_set_line_width(cr, stroke);
    cairo_set_line_cap(cr,
                       roundCaps ? CAIRO_LINE_CAP_ROUND : CAIRO_LINE_CAP_BUTT);
    cairo_set_line_join(
        cr, roundCaps ? CAIRO_LINE_JOIN_ROUND : CAIRO_LINE_JOIN_MITER);
    cairo_stroke(cr);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_MITER);
}

void PaintBackendPathFillGradient(PaintCtx* ctx, Path* p, float x0, float y0,
                                  float x1, float y1, Rgba from, Rgba to,
                                  float dx, float dy) {
    cairo_t* cr = Cr(ctx);
    if (!cr || !BeginPathDraw(cr, p, dx, dy)) {
        return;
    }
    cairo_pattern_t* pat = cairo_pattern_create_linear(x0, y0, x1, y1);
    if (!pat) {
        SetColor(ctx, cr, from);
        cairo_fill(cr);
        cairo_restore(cr);
        return;
    }
    AddStops(ctx, pat, from, to);
    cairo_set_source(cr, pat);
    cairo_fill(cr);
    cairo_pattern_destroy(pat);
    cairo_restore(cr);
}

void PaintBackendPathStroke(PaintCtx* ctx, Path* p, float stroke, Rgba c,
                            bool roundCaps, float dx, float dy) {
    cairo_t* cr = Cr(ctx);
    if (!cr || !BeginPathDraw(cr, p, dx, dy)) {
        return;
    }
    SetColor(ctx, cr, c);
    StrokeCurrentPath(cr, stroke, roundCaps);
    cairo_restore(cr);
}

void PaintBackendPathStrokeGradient(PaintCtx* ctx, Path* p, float stroke,
                                    float x0, float y0, float x1, float y1,
                                    Rgba from, Rgba to, bool roundCaps,
                                    float dx, float dy) {
    cairo_t* cr = Cr(ctx);
    if (!cr) {
        return;
    }
    cairo_pattern_t* pat = cairo_pattern_create_linear(x0, y0, x1, y1);
    if (!pat) {
        PathStroke(ctx, p, stroke, from, roundCaps, dx, dy);
        return;
    }
    if (!BeginPathDraw(cr, p, dx, dy)) {
        cairo_pattern_destroy(pat);
        return;
    }
    // PathFillGradient's pattern as the source of PathStroke's stroke.
    AddStops(ctx, pat, from, to);
    cairo_set_source(cr, pat);
    StrokeCurrentPath(cr, stroke, roundCaps);
    cairo_pattern_destroy(pat);
    cairo_restore(cr);
}

// ─── images ───────────────────────────────────────────────────────────────
//
// gdk-pixbuf is the system decoder (PNG, JPEG, GIF, WebP when the loader is
// installed), the way WIC is on Windows and ImageIO on macOS. cairo still
// paints the pixels. Animation walks GdkPixbufAnimationIter once, copying
// each frame because the iterator reuses its pixbuf.

static cairo_surface_t* SurfaceFromPixbuf(GdkPixbuf* pix) {
    if (!pix) {
        return nullptr;
    }
    int w = gdk_pixbuf_get_width(pix);
    int h = gdk_pixbuf_get_height(pix);
    if (w <= 0 || h <= 0) {
        return nullptr;
    }
    cairo_surface_t* surface =
        cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    if (!surface || cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        if (surface) {
            cairo_surface_destroy(surface);
        }
        return nullptr;
    }
    unsigned char* dst = cairo_image_surface_get_data(surface);
    int dstStride = cairo_image_surface_get_stride(surface);
    const guint8* src = gdk_pixbuf_get_pixels(pix);
    int srcStride = gdk_pixbuf_get_rowstride(pix);
    int nch = gdk_pixbuf_get_n_channels(pix);
    bool alpha = gdk_pixbuf_get_has_alpha(pix) ? true : false;
    for (int y = 0; y < h; y++) {
        const guint8* srow = src + y * srcStride;
        unsigned char* drow = dst + y * dstStride;
        for (int x = 0; x < w; x++) {
            const guint8* s = srow + x * nch;
            uint8_t r = s[0];
            uint8_t g = nch > 1 ? s[1] : r;
            uint8_t b = nch > 2 ? s[2] : r;
            uint8_t a = alpha && nch > 3 ? s[3] : 255;
            // cairo ARGB32 is native-endian premultiplied; little-endian BGRA.
            uint32_t pr = ((uint32_t)r * a + 127) / 255;
            uint32_t pg = ((uint32_t)g * a + 127) / 255;
            uint32_t pb = ((uint32_t)b * a + 127) / 255;
            drow[x * 4 + 0] = (unsigned char)pb;
            drow[x * 4 + 1] = (unsigned char)pg;
            drow[x * 4 + 2] = (unsigned char)pr;
            drow[x * 4 + 3] = a;
        }
    }
    cairo_surface_mark_dirty(surface);
    return surface;
}

static uint64_t HashPixbuf(GdkPixbuf* pix) {
    if (!pix) {
        return 0;
    }
    int w = gdk_pixbuf_get_width(pix);
    int h = gdk_pixbuf_get_height(pix);
    int stride = gdk_pixbuf_get_rowstride(pix);
    const guint8* src = gdk_pixbuf_get_pixels(pix);
    uint64_t hash = kFnv1aBasis64;
    hash ^= (uint64_t)w;
    hash *= 1099511628211ull;
    hash ^= (uint64_t)h;
    hash *= 1099511628211ull;
    hash = Fnv1a64(hash, src, (size_t)stride * (size_t)h);
    return hash ? hash : 1;
}

static bool AppendPixbufFrame(RenderImage* img, GdkPixbuf* pix, int delayMs) {
    cairo_surface_t* surface = SurfaceFromPixbuf(pix);
    if (!surface) {
        return false;
    }
    ImageFrame frame = {};
    frame.surface = surface;
    frame.w = cairo_image_surface_get_width(surface);
    frame.h = cairo_image_surface_get_height(surface);
    frame.durationMs = delayMs > 0 ? delayMs : 100;
    VecAppend(img->frames, frame);
    return true;
}

void ImageFrameFree(ImageFrame* frame) {
    if (!frame) {
        return;
    }
    if (frame->surface) {
        cairo_surface_destroy(frame->surface);
    }
    if (frame->graySurface) {
        cairo_surface_destroy(frame->graySurface);
    }
    *frame = {};
}

RenderImage* RenderImageDecode(PaintApp* pa, const uint8_t* bytes, int len) {
    (void)pa;
    if (!bytes || len <= 0) {
        return nullptr;
    }
    GError* err = nullptr;
    GdkPixbufLoader* loader = gdk_pixbuf_loader_new();
    if (!loader) {
        return nullptr;
    }
    if (!gdk_pixbuf_loader_write(loader, bytes, (gsize)len, &err) ||
        !gdk_pixbuf_loader_close(loader, &err)) {
        if (err) {
            g_error_free(err);
        }
        g_object_unref(loader);
        return nullptr;
    }
    // GdkPixbuf's animation API still takes GTimeVal and is deprecated in
    // newer headers without a compatible replacement for frame iteration.
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    GdkPixbufAnimation* anim = gdk_pixbuf_loader_get_animation(loader);
    if (!anim) {
        g_object_unref(loader);
        return nullptr;
    }
    auto* img = RenderImageAlloc(RenderImageStatus::Ready);
    if (gdk_pixbuf_animation_is_static_image(anim)) {
        AppendPixbufFrame(img, gdk_pixbuf_animation_get_static_image(anim), 0);
    } else {
        GTimeVal time = {};
        GdkPixbufAnimationIter* iter =
            gdk_pixbuf_animation_get_iter(anim, &time);
        uint64_t firstHash = 0;
        for (int n = 0; iter && n < 256; n++) {
            GdkPixbuf* pix = gdk_pixbuf_animation_iter_get_pixbuf(iter);
            uint64_t hash = HashPixbuf(pix);
            if (n == 0) {
                firstHash = hash;
            } else if (hash == firstHash) {
                break;
            }
            int delay = gdk_pixbuf_animation_iter_get_delay_time(iter);
            GdkPixbuf* copy = pix ? gdk_pixbuf_copy(pix) : nullptr;
            AppendPixbufFrame(img, copy ? copy : pix, delay);
            if (copy) {
                g_object_unref(copy);
            }
            if (delay < 0) {
                break;
            }
            g_time_val_add(&time, delay * 1000);
            if (!gdk_pixbuf_animation_iter_advance(iter, &time)) {
                break;
            }
        }
        if (iter) {
            g_object_unref(iter);
        }
    }
    G_GNUC_END_IGNORE_DEPRECATIONS
    g_object_unref(loader);
    if (img->frames.len == 0) {
        delete img;
        return nullptr;
    }
    return img;
}

RenderImage* RenderImageFromBgra(PaintApp* pa, const uint8_t* bgra, int w,
                                 int h) {
    (void)pa;
    if (!bgra || w <= 0 || h <= 0 || w > 0x7fffffff / 4 / h) return nullptr;
    cairo_surface_t* surface =
        cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    if (!surface || cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        if (surface) cairo_surface_destroy(surface);
        return nullptr;
    }
    uint8_t* dst = cairo_image_surface_get_data(surface);
    int stride = cairo_image_surface_get_stride(surface);
    PaintCopyBgraRows(dst, (size_t)stride, bgra, (size_t)w * 4, w, h);
    cairo_surface_mark_dirty(surface);
    ImageFrame frame = {};
    frame.surface = surface;
    frame.w = w;
    frame.h = h;
    return RenderImageWithFrame(frame);
}

bool LinuxMovePixels(PaintCtx* ctx, Bounds clip, float dx, float dy) {
    if (!ctx || !ctx->rt || !ctx->rt->cr || dx != 0 || dy == 0) return false;
    auto* target = cairo_get_target(ctx->rt->cr);
    double xUiScale, sy;
    cairo_surface_get_device_scale(target, &xUiScale, &sy);
    if (xUiScale != sy) return false;
    int x = (int)roundf(clip.x * xUiScale), y = (int)roundf(clip.y * xUiScale);
    int w = (int)roundf(clip.w * xUiScale), h = (int)roundf(clip.h * xUiScale);
    int shift = (int)roundf(dy * xUiScale);
    if (fabsf(shift - dy * xUiScale) > .001f || !shift || abs(shift) >= h ||
        x < 0 || y < 0 || w <= 0 || x + w > roundf(ctx->viewW * xUiScale) ||
        y + h > roundf(ctx->viewH * xUiScale))
        return false;
    int from = y + (shift < 0 ? -shift : 0), to = from + shift,
        n = h - abs(shift);
    cairo_surface_flush(target);
    if (cairo_surface_get_type(target) == CAIRO_SURFACE_TYPE_XLIB) {
        auto* display = cairo_xlib_surface_get_display(target);
        auto drawable = cairo_xlib_surface_get_drawable(target);
        XGCValues v = {};
        v.graphics_exposures = False;
        GC gc = XCreateGC(display, drawable, GCGraphicsExposures, &v);
        if (!gc) return false;
        XCopyArea(display, drawable, drawable, gc, x, from, w, n, x, to);
        XFreeGC(display, gc);
    } else if (cairo_surface_get_type(target) == CAIRO_SURFACE_TYPE_IMAGE) {
        int stride = cairo_image_surface_get_stride(target);
        auto* buf = cairo_image_surface_get_data(target) + 4 * x;
        for (int i = 0; i < n; i++) {
            int j = shift > 0 ? n - 1 - i : i;
            memmove(buf + (to + j) * stride, buf + (from + j) * stride, 4 * w);
        }
    } else
        return false;
    cairo_surface_mark_dirty_rectangle(target, x, to, w, n);
    return true;
}

bool LinuxOpaqueImage(RenderImage* img) {
    if (!img || len(img->frames) != 1) return false;
    auto* surf = img->frames[0].surface;
    if (!surf || cairo_surface_get_type(surf) != CAIRO_SURFACE_TYPE_IMAGE ||
        cairo_image_surface_get_format(surf) != CAIRO_FORMAT_ARGB32)
        return false;
    static cairo_user_data_key_t opaqueKey;
    static int yes = 1, no = 0;
    if (void* cached = cairo_surface_get_user_data(surf, &opaqueKey))
        return cached == &yes;
    cairo_surface_flush(surf);
    const auto* data = cairo_image_surface_get_data(surf);
    int stride = cairo_image_surface_get_stride(surf);
    bool solid = true;
    for (int y = 0; solid && y < img->frames[0].h; y++) {
        const auto* row = (const uint32_t*)(data + y * stride);
        for (int x = 0; x < img->frames[0].w; x++)
            if ((row[x] >> 24) != 255) {
                solid = false;
                break;
            }
    }
    cairo_surface_set_user_data(surf, &opaqueKey, solid ? &yes : &no, nullptr);
    return solid;
}

static cairo_surface_t* ImageSurface(ImageFrame* frame, bool grayscale) {
    if (!frame || !frame->surface) {
        return nullptr;
    }
    if (!grayscale || frame->graySurface) {
        return grayscale ? frame->graySurface : frame->surface;
    }
    cairo_surface_flush(frame->surface);
    unsigned char* src = cairo_image_surface_get_data(frame->surface);
    int srcStride = cairo_image_surface_get_stride(frame->surface);
    cairo_surface_t* gray =
        cairo_image_surface_create(CAIRO_FORMAT_ARGB32, frame->w, frame->h);
    if (!src || cairo_surface_status(gray) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(gray);
        return nullptr;
    }
    unsigned char* dst = cairo_image_surface_get_data(gray);
    int dstStride = cairo_image_surface_get_stride(gray);
    PaintGrayBgraRows(dst, (size_t)dstStride, src, (size_t)srcStride, frame->w,
                      frame->h);
    cairo_surface_mark_dirty(gray);
    frame->graySurface = gray;
    return gray;
}

void PaintBackendRenderImageDraw(PaintCtx* ctx, RenderImage* img, Bounds bounds,
                                 Bounds imageBounds, int frameIndex,
                                 float radius, bool grayscale) {
    cairo_t* cr = Cr(ctx);
    if (!cr || !img || len(img->frames) <= 0 || bounds.w <= 0 ||
        bounds.h <= 0 || imageBounds.w <= 0 || imageBounds.h <= 0) {
        return;
    }
    frameIndex = RenderImageFrameIndex(img, frameIndex);
    ImageFrame* frame = &img->frames[frameIndex];
    cairo_surface_t* surface = ImageSurface(frame, grayscale);
    // Upload large immutable tiles once per RenderImage, keeping the cached
    // server pixmap alive exactly as long as its source surface.
    static cairo_user_data_key_t tileKey;
    cairo_surface_t* dest = cairo_get_target(cr);
    if (ctx->retained && surface && frame->w >= 256 && frame->h >= 256 &&
        frame->w <= 8192 && frame->h <= 8192 &&
        cairo_surface_get_type(dest) == CAIRO_SURFACE_TYPE_XLIB) {
        auto* tile =
            (cairo_surface_t*)cairo_surface_get_user_data(surface, &tileKey);
        if (!tile) {
            tile = cairo_surface_create_similar(dest, CAIRO_CONTENT_COLOR_ALPHA,
                                                frame->w, frame->h);
            cairo_surface_set_device_scale(tile, 1, 1);
            cairo_t* upload = cairo_create(tile);
            cairo_set_operator(upload, CAIRO_OPERATOR_SOURCE);
            cairo_set_source_surface(upload, surface, 0, 0);
            cairo_paint(upload);
            bool ok = cairo_status(upload) == CAIRO_STATUS_SUCCESS;
            cairo_destroy(upload);
            if (!ok || cairo_surface_set_user_data(
                           surface, &tileKey, tile, [](void* p) {
                               cairo_surface_destroy((cairo_surface_t*)p);
                           }) != CAIRO_STATUS_SUCCESS) {
                cairo_surface_destroy(tile);
                tile = nullptr;
            }
        }
        if (tile) surface = tile;
    }
    if (!surface || frame->w <= 0 || frame->h <= 0) {
        return;
    }
    cairo_save(cr);
    if (radius > 0) {
        // The rounded box is in the caller's coordinates, so it goes on
        // before the scale that maps the picture onto it.
        float half = (bounds.w < bounds.h ? bounds.w : bounds.h) * 0.5f;
        double r = radius > half ? half : radius;
        cairo_new_path(cr);
        cairo_arc(cr, bounds.x + bounds.w - r, bounds.y + r, r, -kPi / 2, 0);
        cairo_arc(cr, bounds.x + bounds.w - r, bounds.y + bounds.h - r, r, 0,
                  kPi / 2);
        cairo_arc(cr, bounds.x + r, bounds.y + bounds.h - r, r, kPi / 2, kPi);
        cairo_arc(cr, bounds.x + r, bounds.y + r, r, kPi, kPi * 1.5);
        cairo_close_path(cr);
        cairo_clip(cr);
    } else {
        cairo_rectangle(cr, bounds.x, bounds.y, bounds.w, bounds.h);
        cairo_clip(cr);
    }
    cairo_translate(cr, imageBounds.x, imageBounds.y);
    cairo_scale(cr, imageBounds.w / (double)frame->w,
                imageBounds.h / (double)frame->h);
    cairo_set_source_surface(cr, surface, 0, 0);
    // Avoid blending adjacent glyph pixels on near-1:1 HiDPI page tiles.
    double sx, sy;
    cairo_surface_get_device_scale(cairo_get_target(cr), &sx, &sy);
    bool native = sx > 1 && fabs(imageBounds.w * sx - frame->w) <= 2 &&
                  fabs(imageBounds.h * sy - frame->h) <= 2;
    // During zoom-out the cached larger PDF tile is a temporary preview.
    // Avoid Cairo's expensive convolution fallback for server-side downscaling.
    bool preview = frame->w >= 256 && frame->h >= 256 &&
                   cairo_surface_get_type(surface) == CAIRO_SURFACE_TYPE_XLIB &&
                   imageBounds.w * sx < frame->w &&
                   imageBounds.h * sy < frame->h;
    cairo_pattern_set_filter(cairo_get_source(cr), native ? CAIRO_FILTER_NEAREST
                                                   : preview
                                                       ? CAIRO_FILTER_BILINEAR
                                                       : CAIRO_FILTER_GOOD);
    cairo_rectangle(cr, 0, 0, frame->w, frame->h);
    cairo_clip(cr);
    cairo_paint_with_alpha(cr, ctx->opacity < 0 ? 0 : ctx->opacity);
    cairo_restore(cr);
}

// ─── shaped text ──────────────────────────────────────────────────────────
//
// Pango indexes by UTF-8 byte, which is what Str carries, so unlike the
// DirectWrite backend nothing has to convert offsets.

struct TextLayout {
    TextLayoutHead head;
    PangoLayout* layout = nullptr;
    // GPUI's line box (fontSize * phi) and what Pango would use on its own.
    float box = 0;
    float natural = 0;
    int lines = 1;
    // text_align. A wrapping run aligns its lines inside the width Pango
    // wraps at. A run that does not wrap has no width to Pango (setting one
    // would wrap it), so Pango aligns its lines inside the widest and `dx`
    // moves that block into the box it was given.
    float dx = 0;
    // The width Pango was given, restored after an ellipsized draw.
    int width = -1;
};

bool TextLayoutClusterWidths(TextLayout* tl, Str s, float* widths) {
    if (!tl || !tl->layout || tl->lines != 1) return false;
    PangoLayoutLine* line = pango_layout_get_line_readonly(tl->layout, 0);
    if (!line || line->length != len(s)) return false;
    for (GSList* each = line->runs; each; each = each->next) {
        auto* run = static_cast<PangoGlyphItem*>(each->data);
        bool rtl = (run->item->analysis.level & 1) != 0;
        PangoGlyphItemIter cluster;
        for (bool valid = pango_glyph_item_iter_init_start(&cluster, run, s.s);
             valid; valid = pango_glyph_item_iter_next_cluster(&cluster)) {
            int first = rtl ? cluster.end_glyph + 1 : cluster.start_glyph;
            int end = rtl ? cluster.start_glyph + 1 : cluster.end_glyph;
            int advance = 0;
            for (int g = first; g < end; g++) {
                advance += run->glyphs->glyphs[g].geometry.width;
            }
            widths[cluster.start_index] += (float)advance / PANGO_SCALE;
        }
    }
    return true;
}

// DirectWrite gets "Segoe UI" and "Consolas"; fontconfig resolves these two
// generic families to whatever the distro ships.
static const char* kSans = "Sans";
static const char* kMono = "Monospace";

static PangoWeight PangoWeightFor(uint16_t weight, float fontSize) {
    switch (weight & kFontWeightMask) {
        case kFontWeightThin:
            return PANGO_WEIGHT_THIN;
        case kFontWeightExtraLight:
            return PANGO_WEIGHT_ULTRALIGHT;
        case kFontWeightLight:
            return PANGO_WEIGHT_LIGHT;
        case kFontWeightExplicitNormal:
            return PANGO_WEIGHT_NORMAL;
        case kFontWeightMedium:
            return PANGO_WEIGHT_MEDIUM;
        case kFontWeightSemibold:
            return PANGO_WEIGHT_SEMIBOLD;
        case kFontWeightBold:
            return PANGO_WEIGHT_BOLD;
        case kFontWeightExtraBold:
            return PANGO_WEIGHT_ULTRABOLD;
        case kFontWeightBlack:
            return PANGO_WEIGHT_HEAVY;
        default:
            break;
    }
    // The 20 px and 24 px DirectWrite formats are created semibold, and a run
    // that asks for no weight of its own inherits that. Match it.
    return fontSize >= 18.f ? PANGO_WEIGHT_SEMIBOLD : PANGO_WEIGHT_NORMAL;
}

TextLayout* TextLayoutShape(PaintCtx* ctx, Str s, float fontSize, float maxW,
                            bool wrap, uint16_t weight, float lineH,
                            Size* outSize, TextAlign align) {
    if (!ctx->pa->pango) {
        return nullptr;
    }
    // A run that sets its direction takes it from a context fixed to it;
    // the others find their own (auto_dir), as before.
    TextDir dir = ctx->textFontRanges.dir;
    PangoContext* pc = dir == TextDir::Rtl   ? ctx->pa->pangoRtl
                       : dir == TextDir::Ltr ? ctx->pa->pangoLtr
                                             : nullptr;
    PangoLayout* l = pango_layout_new(pc ? pc : ctx->pa->pango);
    if (!l) {
        return nullptr;
    }
    if (pc) {
        pango_layout_set_auto_dir(l, FALSE);
    }
    PangoFontDescription* fd = pango_font_description_new();
    Str face((weight & kFontMono) ? kMono : kSans);
    uint8_t id = FontFamilyOf(weight);
    Str family = FontFamilyName(id);
    FontFallbackList list = FontFamilyFallbacks(id);
    StrBuilder families;
    if (len(family) || list.count) {
        families.Append(len(family) ? family : face);
        for (int i = 0; i < list.count; i++) {
            if (!len(list.families[i])) continue;
            families.AppendChar(',');
            families.Append(list.families[i]);
        }
        if (len(family)) {
            families.AppendChar(',');
            families.Append(face);
        }
        if (families.els) face = Str(families.els, len(families));
    }
    pango_font_description_set_family(fd, face.s);
    pango_font_description_set_weight(fd, PangoWeightFor(weight, fontSize));
    if (weight & kFontItalic) {
        pango_font_description_set_style(fd, PANGO_STYLE_ITALIC);
    }
    pango_font_description_set_absolute_size(fd,
                                             (double)fontSize * PANGO_SCALE);
    pango_layout_set_font_description(l, fd);
    pango_font_description_free(fd);

    const TextFontRanges& fonts = ctx->textFontRanges;
    if ((weight & (kFontUnderline | kFontStrike | kFontTabularNums)) ||
        fonts.count) {
        PangoAttrList* attrs = pango_attr_list_new();
        if (weight & kFontUnderline) {
            pango_attr_list_insert(
                attrs, pango_attr_underline_new(PANGO_UNDERLINE_SINGLE));
        }
        if (weight & kFontStrike) {
            pango_attr_list_insert(attrs, pango_attr_strikethrough_new(TRUE));
        }
        // font_features: gpui_linux hands a run's features to its shaper as
        // OpenType settings; Pango takes them as HarfBuzz feature strings.
        if (weight & kFontTabularNums) {
            pango_attr_list_insert(attrs,
                                   pango_attr_font_features_new("tnum=1"));
        }
        for (int i = 0; i < fonts.count; i++) {
            const TextFontRange& span = fonts.ranges[i];
            if (span.weight) {
                PangoAttribute* attr = pango_attr_weight_new(
                    PangoWeightFor(span.weight, fontSize));
                attr->start_index = (guint)span.lo;
                attr->end_index = (guint)span.hi;
                pango_attr_list_insert(attrs, attr);
            }
            if (span.style != HighlightFontStyle::Inherit) {
                PangoStyle style = PANGO_STYLE_NORMAL;
                if (span.style == HighlightFontStyle::Italic)
                    style = PANGO_STYLE_ITALIC;
                if (span.style == HighlightFontStyle::Oblique)
                    style = PANGO_STYLE_OBLIQUE;
                PangoAttribute* attr = pango_attr_style_new(style);
                attr->start_index = (guint)span.lo;
                attr->end_index = (guint)span.hi;
                pango_attr_list_insert(attrs, attr);
            }
        }
        pango_layout_set_attributes(l, attrs);
        pango_attr_list_unref(attrs);
    }

    pango_layout_set_text(l, s.s, len(s));
    if (wrap && maxW > 0) {
        pango_layout_set_width(l, (int)(maxW * PANGO_SCALE));
        pango_layout_set_wrap(l, PANGO_WRAP_WORD_CHAR);
    } else {
        pango_layout_set_width(l, -1);
    }
    if (align != TextAlign::Left) {
        pango_layout_set_alignment(l, align == TextAlign::Center
                                          ? PANGO_ALIGN_CENTER
                                          : PANGO_ALIGN_RIGHT);
    }

    auto* tl = new TextLayout();
    tl->width = pango_layout_get_width(l);
    tl->layout = l;
    tl->lines = pango_layout_get_line_count(l);
    if (tl->lines < 1) {
        tl->lines = 1;
    }
    int pw = 0, ph = 0;
    pango_layout_get_pixel_size(l, &pw, &ph);
    tl->natural = (float)ph / (float)tl->lines;
    tl->box = fontSize * (lineH > 0 ? lineH : kLineHeight);
    // Pango's spacing only goes between lines, so the extra half-box above the
    // first line and below the last is added by the caller-visible height and
    // by the draw offset in TextLayoutDraw.
    if (tl->lines > 1) {
        pango_layout_set_spacing(l,
                                 (int)((tl->box - tl->natural) * PANGO_SCALE));
        pango_layout_get_pixel_size(l, &pw, &ph);
    }
    Size size = {(float)pw, tl->box * (float)tl->lines};
    tl->head.cover = size;
    if (align != TextAlign::Left) {
        if (tl->width < 0 && maxW > (float)pw) {
            float f = align == TextAlign::Center ? 0.5f : 1.f;
            tl->dx = (maxW - (float)pw) * f;
        }
        PangoRectangle logical = {};
        pango_layout_get_pixel_extents(l, nullptr, &logical);
        float right = tl->dx + (float)(logical.x + logical.width);
        tl->head.cover.w = std::max(tl->head.cover.w, right);
    }
    if (outSize) {
        *outSize = size;
    }
    return tl;
}

void TextLayoutDestroy(TextLayout* tl) {
    if (tl->layout) {
        g_object_unref(tl->layout);
    }
    delete tl;
}

// Where the glyphs sit inside the phi-tall line box.
static float BoxPad(TextLayout* tl) {
    return (tl->box - tl->natural) * 0.5f;
}

void PaintBackendTextLayoutDraw(PaintCtx* ctx, TextLayout* tl, float x, float y,
                                Rgba c, bool clip, float clipW) {
    cairo_t* cr = Cr(ctx);
    if (!cr || !tl || !tl->layout) {
        return;
    }
    // GPUI's `truncate()` is `text_overflow: Ellipsis`. Pango does the whole
    // of it — a width to cut at and an ellipsize mode — and both are set here
    // rather than when the run was shaped, because a non-wrapping run is
    // shaped unconstrained and does not know the box it lands in.
    bool ellipsized = false;
    // An ellipsized draw gives Pango the box, which it then aligns inside
    // itself, so the shift for a non-wrapping run is not added on top.
    float dx = tl->dx;
    if (clip && clipW > 0) {
        dx = 0;
        pango_layout_set_width(tl->layout, (int)(clipW * PANGO_SCALE));
        pango_layout_set_ellipsize(tl->layout, PANGO_ELLIPSIZE_END);
        ellipsized = true;
    }
    if (clip) {
        int pw = 0, ph = 0;
        pango_layout_get_pixel_size(tl->layout, &pw, &ph);
        int w = pango_layout_get_width(tl->layout);
        float boxW = w > 0 ? (float)w / PANGO_SCALE : (float)pw;
        // The width is the cut; the height is not. A descender's ink runs
        // below a line box of relative 1.0, and clipping to it is what hid
        // the tails of "g" and "y" — the `overflow_hidden` upstream dropped
        // while keeping the ellipsis.
        float boxH = tl->box * (float)tl->lines;
        cairo_save(cr);
        cairo_rectangle(cr, x, y - boxH, boxW + dx, boxH * 3.f);
        cairo_clip(cr);
    }
    SetColor(ctx, cr, c);
    cairo_move_to(cr, x + dx, y + BoxPad(tl));
    pango_cairo_show_layout(cr, tl->layout);
    if (clip) {
        cairo_restore(cr);
    }
    // The layout is cached and may be drawn again somewhere that does not
    // truncate, so it goes back the way it was found.
    if (ellipsized) {
        pango_layout_set_ellipsize(tl->layout, PANGO_ELLIPSIZE_NONE);
        pango_layout_set_width(tl->layout, tl->width);
    }
}

// Line `lineNo`'s logical rect in layout coordinates.
static PangoRectangle LineExtents(PangoLayout* l, int lineNo) {
    PangoRectangle logical = {};
    PangoLayoutIter* iter = pango_layout_get_iter(l);
    if (!iter) {
        return logical;
    }
    for (int i = 0; i < lineNo && pango_layout_iter_next_line(iter); i++) {
    }
    pango_layout_iter_get_line_extents(iter, nullptr, &logical);
    pango_layout_iter_free(iter);
    return logical;
}

int TextLayoutHitPoint(TextLayout* tl, Str s, float relX, float relY) {
    if (!tl || !tl->layout) {
        return 0;
    }
    int index = 0;
    int trailing = 0;
    int px = (int)((relX - tl->dx) * PANGO_SCALE);
    bool inside = pango_layout_xy_to_index(
        tl->layout, px, (int)((relY - BoxPad(tl)) * PANGO_SCALE), &index,
        &trailing);
    // A point past a wrapped row belongs to its end, including a trailing
    // space at the wrap. Use the selected row's reading direction to tell
    // which visual edge starts or ends that row.
    if (!inside) {
        int lineNo = 0;
        int lineX = 0;
        pango_layout_index_to_line_x(tl->layout, index, FALSE, &lineNo, &lineX);
        PangoLayoutLine* line =
            pango_layout_get_line_readonly(tl->layout, lineNo);
        if (line) {
            // In layout coordinates, so an aligned line is measured where
            // it was put rather than from the layout's left edge.
            PangoRectangle logical = LineExtents(tl->layout, lineNo);
            bool left = px <= logical.x;
            bool right = px >= logical.x + logical.width;
            bool rtl = line->resolved_dir == PANGO_DIRECTION_RTL;
            if (rtl ? right : left) {
                index = line->start_index;
                trailing = 0;
            } else if (rtl ? left : right) {
                index = line->start_index + line->length;
                trailing = 0;
            }
        }
    }
    // `trailing` counts characters past `index` the point fell after.
    const char* text = pango_layout_get_text(tl->layout);
    while (trailing > 0 && text && text[index]) {
        index = (int)(g_utf8_next_char(text + index) - text);
        trailing--;
    }
    index = ClampI(index, 0, len(s));
    return index;
}

bool TextLayoutCaretPoint(TextLayout* tl, Str text, int offset, bool trailing,
                          float* x, float* y, float* height) {
    if (!tl || !tl->layout) return false;
    offset = Utf8ClipLeft(text, ClampI(offset, 0, len(text)));
    trailing = trailing && offset > 0;
    int at = trailing ? Utf8Prev(text, offset) : offset;
    PangoRectangle pos = {};
    pango_layout_index_to_pos(tl->layout, at, &pos);
    int row = 0;
    pango_layout_index_to_line_x(tl->layout, at, trailing, &row, nullptr);
    *x = (float)(pos.x + (trailing ? pos.width : 0)) / PANGO_SCALE + tl->dx;
    *y = (float)row * tl->box;
    *height = tl->box;
    return true;
}

float TextLayoutBaseline(TextLayout* tl) {
    if (!tl || !tl->layout) {
        return 0;
    }
    // pango_layout_get_baseline is measured from the Pango layout's top,
    // which TextLayoutDraw places a half-leading below the line box's top.
    // Like DirectWrite and Core Text, report it from the line box's top.
    float fromTop = (float)pango_layout_get_baseline(tl->layout) / PANGO_SCALE;
    return fromTop + BoxPad(tl);
}

int TextLayoutRangeRects(TextLayout* tl, Str s, int u8a, int u8b, Bounds* out,
                         int max) {
    if (!tl || !tl->layout || !out || max <= 0 || u8a >= u8b) {
        return 0;
    }
    (void)s;
    int n = 0;
    int lineNo = 0;
    PangoLayoutIter* iter = pango_layout_get_iter(tl->layout);
    if (!iter) {
        return 0;
    }
    do {
        // Count every line, including ones the range misses, so a later
        // line's box starts at its own multiple of the line height.
        int thisLine = lineNo++;
        PangoLayoutLine* line = pango_layout_iter_get_line_readonly(iter);
        if (!line) {
            continue;
        }
        int lineStart = line->start_index;
        int lineEnd = lineStart + line->length;
        int lo = u8a > lineStart ? u8a : lineStart;
        int hi = u8b < lineEnd ? u8b : lineEnd;
        if (lo >= hi) {
            continue;
        }
        // Pango returns visual ranges in layout coordinates. Merge touching
        // ranges on the same row, keeping gaps caused by bidi reordering.
        int* ranges = nullptr;
        int count = 0;
        pango_layout_line_get_x_ranges(line, lo, hi, &ranges, &count);
        for (int i = 0; i < count && n < max;) {
            int left = ranges[2 * i];
            int right = ranges[2 * i + 1];
            ++i;
            while (i < count && ranges[2 * i] <= right) {
                right = std::max(right, ranges[2 * i + 1]);
                ++i;
            }
            out[n++] = {(float)left / PANGO_SCALE + tl->dx,
                        (float)thisLine * tl->box,
                        (float)(right - left) / PANGO_SCALE, tl->box};
        }
        g_free(ranges);
    } while (n < max && pango_layout_iter_next_line(iter));
    pango_layout_iter_free(iter);
    return n;
}

} // namespace gpui
