/* Core Graphics + Core Text backend for Paint.h. Objective-C++: compiled with
   -x objective-c++, which is how the mac half of the amalgam is built.

   The view is flipped (GpuiView.isFlipped), so the context handed to a frame
   is already y-down with the origin top-left, matching the element tree. Only
   glyphs need the text matrix flipped back. */

#include "gpui/paint.h"
#include "gpui/paint_backend.h"
#include "gpui/scene.h"

#import <AppKit/AppKit.h>
#import <CoreText/CoreText.h>
#import <ImageIO/ImageIO.h>

#include <math.h>

namespace gpui {

static bool gOffscreenWasRecording = false;
static bool gNoSceneBegin = false;

// A resolved font, keyed by the size and weight word the element tree asks
// for. Small and linear: a frame uses a handful of distinct fonts.
struct FontSlot {
    float size = 0;
    uint16_t weight = 0;
    CTFontRef font = nullptr;
};

enum {
    kFontCacheCap = 32
};

struct PaintApp {
    FontSlot fonts[kFontCacheCap] = {};
    int nFonts = 0;
};

struct PaintTarget {
    CGContextRef cg = nullptr;
    CGContextRef overlay = nullptr;
    bool overlayDirect = false;
    int pxW = 0;
    int pxH = 0;
};

// ─── lifecycle ────────────────────────────────────────────────────────────

PaintApp* PaintAppNew() {
    return new PaintApp();
}

void PaintAppFree(PaintApp* pa) {
    if (!pa) {
        return;
    }
    for (int i = 0; i < pa->nFonts; i++) {
        if (pa->fonts[i].font) {
            CFRelease(pa->fonts[i].font);
        }
    }
    delete pa;
}

void PaintListInstalledFonts(PaintApp* pa, Vec<Str>* out) {
    (void)pa;
    CFArrayRef names = CTFontManagerCopyAvailableFontFamilyNames();
    if (names) {
        CFIndex count = CFArrayGetCount(names);
        for (CFIndex i = 0; i < count; i++) {
            auto cf = (CFStringRef)CFArrayGetValueAtIndex(names, i);
            if (!cf) {
                continue;
            }
            char utf8[256];
            if (CFStringGetCString(cf, utf8, sizeof(utf8),
                                   kCFStringEncodingUTF8) &&
                utf8[0]) {
                VecAppend(*out, StrDup(Str(utf8)));
            }
        }
        CFRelease(names);
    }
}

Str PaintSystemUIFontMappedFamily() {
    return StrL(".AppleSystemUIFont");
}

bool PaintFontFamilyInstalled(PaintApp* pa, Str name) {
    if (!pa || len(name) == 0) return false;
    if (StrEq(name, PaintSystemUIFontMappedFamily())) return true;
    NSString* family = [[NSString alloc] initWithBytes:name.s
                                                length:(NSUInteger)len(name)
                                              encoding:NSUTF8StringEncoding];
    if (!family) return false;
    NSString* attribute = (__bridge NSString*)kCTFontFamilyNameAttribute;
    CTFontDescriptorRef query = CTFontDescriptorCreateWithAttributes(
        (__bridge CFDictionaryRef) @{attribute : family});
    if (!query) return false;
    CTFontDescriptorRef match = CTFontDescriptorCreateMatchingFontDescriptor(
        query, (__bridge CFSetRef)[NSSet setWithObject:attribute]);
    CFRelease(query);
    if (!match) return false;
    CFRelease(match);
    return true;
}

void PaintTargetDestroy(PaintTarget* rt) {
    if (rt && rt->overlay) CGContextRelease(rt->overlay);
    delete rt;
}

// `native` is the CGContextRef the view's drawRect handed us. It is only
// valid for this frame, so the target is rebuilt every time.
bool PaintTargetBegin(PaintCtx* ctx, void* native, int pxW, int pxH) {
    if (!PaintTargetReplace(ctx, native)) {
        return false;
    }
    auto* t = new PaintTarget();
    t->cg = (CGContextRef)native;
    t->pxW = pxW;
    t->pxH = pxH;
    ctx->rt = t;
    CGContextSetShouldAntialias(t->cg, true);
    // Upright glyphs in a y-down space.
    CGContextSetTextMatrix(t->cg, CGAffineTransformMakeScale(1, -1));
    if (SceneOn() && !gNoSceneBegin) {
        scene::FrameBegin(ctx);
    }
    return true;
}

// The offscreen target: a bitmap context rather than the window's, kept here
// until the pixels are read back out of it.
static CGContextRef PaintMacFlippedBitmap(int pxW, int pxH) {
    if (pxW <= 0 || pxH <= 0) return nullptr;
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGBitmapInfo bitmapInfo =
        (CGBitmapInfo)((uint32_t)kCGImageAlphaPremultipliedFirst |
                       (uint32_t)kCGBitmapByteOrder32Little);
    CGContextRef cg =
        CGBitmapContextCreate(nullptr, (size_t)pxW, (size_t)pxH, 8,
                              (size_t)pxW * 4, space, bitmapInfo);
    CGColorSpaceRelease(space);
    if (!cg) return nullptr;
    // The window's view is flipped, so an offscreen target is flipped too and
    // everything drawn into it lands the same way up.
    CGContextTranslateCTM(cg, 0, (CGFloat)pxH);
    CGContextScaleCTM(cg, 1, -1);
    return cg;
}

static CGContextRef gOffscreenCg = nullptr;
static int gOffscreenW = 0;
static int gOffscreenH = 0;

bool PaintTargetBeginOffscreen(PaintCtx* ctx, int pxW, int pxH) {
    return PaintTargetBeginOffscreenScaled(ctx, pxW, pxH, 1.f);
}

bool PaintTargetBeginOffscreenScaled(PaintCtx* ctx, int pxW, int pxH,
                                     float scale) {
    gOffscreenWasRecording = scene::SuspendBegin();
    CGContextRef cg =
        ctx && ctx->pa ? PaintMacFlippedBitmap(pxW, pxH) : nullptr;
    if (!cg) {
        scene::SuspendEnd(gOffscreenWasRecording);
        return false;
    }
    gNoSceneBegin = true;
    if (!PaintTargetBegin(ctx, cg, pxW, pxH)) {
        gNoSceneBegin = false;
        CGContextRelease(cg);
        scene::SuspendEnd(gOffscreenWasRecording);
        return false;
    }
    gNoSceneBegin = false;
    CGContextScaleCTM(cg, scale, scale);
    gOffscreenCg = cg;
    gOffscreenW = pxW;
    gOffscreenH = pxH;
    return true;
}

bool PaintTargetEndOffscreen(PaintCtx* ctx, uint8_t* outBgra) {
    if (!ctx || !gOffscreenCg) {
        return false;
    }
    if (outBgra) {
        const uint8_t* src =
            (const uint8_t*)CGBitmapContextGetData(gOffscreenCg);
        size_t stride = CGBitmapContextGetBytesPerRow(gOffscreenCg);
        if (src) {
            PaintCopyBgraRows(outBgra, (size_t)gOffscreenW * 4, src, stride,
                              gOffscreenW, gOffscreenH);
        }
    }
    PaintTargetFree(ctx);
    CGContextRelease(gOffscreenCg);
    gOffscreenCg = nullptr;
    gOffscreenW = 0;
    gOffscreenH = 0;
    scene::SuspendEnd(gOffscreenWasRecording);
    return true;
}

static bool PrepareNativeOverlayTarget(PaintCtx* ctx) {
    if (!ctx || !ctx->window || !ctx->rt || ctx->viewW <= 0.f ||
        ctx->viewH <= 0.f)
        return false;
    PaintTarget* target = ctx->rt;
    if (target->overlay) return true;
    CGContextRef overlay = PaintMacFlippedBitmap(target->pxW, target->pxH);
    if (!overlay) return false;
    CGContextClearRect(overlay, CGRectMake(0, 0, target->pxW, target->pxH));
    CGContextScaleCTM(overlay, target->pxW / ctx->viewW,
                      target->pxH / ctx->viewH);
    CGContextSetTextMatrix(overlay, CGAffineTransformMakeScale(1, -1));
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
    std::swap(tree->cg, tree->overlay);
    return tree;
}

void PaintEndDirectNativeOverlay(PaintCtx*, PaintTarget* tree) {
    std::swap(tree->cg, tree->overlay);
}

bool PaintTargetEnd(PaintCtx* ctx) {
    // Skip means "the last present is still on screen". This context is the
    // window itself, and AppKit may already have cleared it, so an identical
    // frame still has to be painted or the area flashes.
    if (!ctx || !ctx->rt) {
        return false;
    }
    CGImageRef overlay = nullptr;
    PaintTarget* target = ctx->rt;
    if (target->overlay) {
        if (!target->overlayDirect) {
            scene::FrameEnd(ctx, nullptr);
            scene::Replay(ctx, nullptr, scene::ReplayLayers::Tree);
            std::swap(target->cg, target->overlay);
            scene::Replay(ctx, nullptr, scene::ReplayLayers::Deferred);
            std::swap(target->cg, target->overlay);
        }
        overlay = CGBitmapContextCreateImage(target->overlay);
    } else {
        PaintSceneFinish(ctx, true);
    }
    MacWindowPresentNativeOverlay(ctx->window, overlay);
    if (overlay) CGImageRelease(overlay);
    PaintTargetFree(ctx);
    return true;
}

// ─── canvas ───────────────────────────────────────────────────────────────

static CGContextRef Cg(PaintCtx* ctx) {
    return (ctx && ctx->rt) ? ctx->rt->cg : nullptr;
}

// element_opacity: both colour seams fade what they are given by the opacity
// in force, which is where GPUI applies it too.
static void SetFill(PaintCtx* ctx, CGContextRef cg, Rgba c) {
    c = PaintFade(ctx, c);
    CGContextSetRGBFillColor(cg, c.r / 255.0, c.g / 255.0, c.b / 255.0,
                             c.a / 255.0);
}

static void SetStroke(PaintCtx* ctx, CGContextRef cg, Rgba c) {
    c = PaintFade(ctx, c);
    CGContextSetRGBStrokeColor(cg, c.r / 255.0, c.g / 255.0, c.b / 255.0,
                               c.a / 255.0);
}

// D2D measures a dash pattern in stroke widths; Core Graphics in user units.
static void SetDash(CGContextRef cg, const float* dash, float stroke) {
    if (!dash) {
        CGContextSetLineDash(cg, 0, nullptr, 0);
        return;
    }
    CGFloat d[2] = {dash[0] * stroke, dash[1] * stroke};
    CGContextSetLineDash(cg, 0, d, 2);
}

static CGPathRef RoundRectPath(float x, float y, float w, float h, float r) {
    CGRect rect = CGRectMake(x, y, w, h);
    float rmax = (w < h ? w : h) * 0.5f;
    if (r > rmax) {
        r = rmax;
    }
    if (r <= 0) {
        return CGPathCreateWithRect(rect, nullptr);
    }
    return CGPathCreateWithRoundedRect(rect, r, r, nullptr);
}

void PaintBackendCanvasClear(PaintCtx* ctx, Rgba c) {
    CGContextRef cg = Cg(ctx);
    if (!cg) {
        return;
    }
    SetFill(ctx, cg, c);
    CGContextFillRect(cg, CGContextGetClipBoundingBox(cg));
}

void PaintBackendCanvasFillRect(PaintCtx* ctx, float x, float y, float w,
                                float h, Rgba c) {
    CGContextRef cg = Cg(ctx);
    if (!cg || w <= 0 || h <= 0 || c.a == 0) {
        return;
    }
    SetFill(ctx, cg, c);
    CGContextFillRect(cg, CGRectMake(x, y, w, h));
}

void PaintBackendCanvasFillRound(PaintCtx* ctx, float x, float y, float w,
                                 float h, float r, Rgba c) {
    CGContextRef cg = Cg(ctx);
    if (!cg || w <= 0 || h <= 0 || c.a == 0) {
        return;
    }
    CGPathRef path = RoundRectPath(x, y, w, h, r);
    SetFill(ctx, cg, c);
    CGContextAddPath(cg, path);
    CGContextFillPath(cg);
    CGPathRelease(path);
}

void PaintBackendCanvasStrokeRound(PaintCtx* ctx, float x, float y, float w,
                                   float h, float r, float stroke, Rgba c,
                                   const float* dash) {
    CGContextRef cg = Cg(ctx);
    if (!cg || stroke <= 0 || w <= 0 || h <= 0) {
        return;
    }
    // Inset by half the stroke: Core Graphics, like D2D, centers it.
    CGPathRef path = RoundRectPath(x + stroke * 0.5f, y + stroke * 0.5f,
                                   w - stroke, h - stroke, r);
    SetStroke(ctx, cg, c);
    CGContextSetLineWidth(cg, stroke);
    SetDash(cg, dash, stroke);
    CGContextAddPath(cg, path);
    CGContextStrokePath(cg);
    CGContextSetLineDash(cg, 0, nullptr, 0);
    CGPathRelease(path);
}

void PaintBackendCanvasLine(PaintCtx* ctx, float x1, float y1, float x2,
                            float y2, float stroke, Rgba c, const float* dash) {
    CGContextRef cg = Cg(ctx);
    if (!cg) {
        return;
    }
    SetStroke(ctx, cg, c);
    CGContextSetLineWidth(cg, stroke);
    SetDash(cg, dash, stroke);
    CGContextBeginPath(cg);
    CGContextMoveToPoint(cg, x1, y1);
    CGContextAddLineToPoint(cg, x2, y2);
    CGContextStrokePath(cg);
    CGContextSetLineDash(cg, 0, nullptr, 0);
}

void PaintBackendCanvasEllipse(PaintCtx* ctx, float cx, float cy, float rx,
                               float ry, float stroke, Rgba c) {
    CGContextRef cg = Cg(ctx);
    if (!cg || rx <= 0 || ry <= 0) {
        return;
    }
    CGRect box = CGRectMake(cx - rx, cy - ry, rx * 2, ry * 2);
    CGContextBeginPath(cg);
    CGContextAddEllipseInRect(cg, box);
    if (stroke > 0) {
        SetStroke(ctx, cg, c);
        CGContextSetLineWidth(cg, stroke);
        CGContextStrokePath(cg);
    } else {
        SetFill(ctx, cg, c);
        CGContextFillPath(cg);
    }
}

void PaintBackendCanvasPushClip(PaintCtx* ctx, float x, float y, float w,
                                float h) {
    CGContextRef cg = Cg(ctx);
    if (!cg) {
        return;
    }
    CGContextSaveGState(cg);
    CGContextClipToRect(cg, CGRectMake(x, y, w, h));
}

void PaintBackendCanvasPopClip(PaintCtx* ctx) {
    CGContextRef cg = Cg(ctx);
    if (cg) {
        CGContextRestoreGState(cg);
    }
}

// ─── paths ────────────────────────────────────────────────────────────────

struct Path {
    PathHead head;
    CGMutablePathRef path = nullptr;
    float cx = 0, cy = 0; // current point, for the arc-without-a-figure case
};

Path* PathAlloc() {
    auto* p = new Path();
    p->path = CGPathCreateMutable();
    return p;
}

void PathDestroy(Path* p) {
    if (!p) {
        return;
    }
    if (p->path) {
        CGPathRelease(p->path);
    }
    delete p;
}

void PathEmitMove(Path* p, float x, float y) {
    CGPathMoveToPoint(p->path, nullptr, x, y);
    p->cx = x;
    p->cy = y;
}

void PathEmitLine(Path* p, float x, float y) {
    CGPathAddLineToPoint(p->path, nullptr, x, y);
    p->cx = x;
    p->cy = y;
}

void PathEmitCubic(Path* p, float x1, float y1, float x2, float y2, float x,
                   float y) {
    CGPathAddCurveToPoint(p->path, nullptr, x1, y1, x2, y2, x, y);
    p->cx = x;
    p->cy = y;
}

void PathEmitArc(Path* p, float cx, float cy, float r, float a0, float a1,
                 bool clockwise) {
    // CGPathAddArc sweeps toward increasing angle when its `clockwise` flag is
    // false. Our angles grow clockwise on screen because this space is y-down,
    // so the flag is inverted.
    CGPathAddArc(p->path, nullptr, cx, cy, r, a0, a1, !clockwise);
    p->cx = cx + r * cosf(a1);
    p->cy = cy + r * sinf(a1);
}

void PathEmitClose(Path* p) {
    CGPathCloseSubpath(p->path);
}

// The context a path draws into, or null when there is none or the path is
// empty.
static CGContextRef PathCg(PaintCtx* ctx, Path* p) {
    CGContextRef cg = Cg(ctx);
    return cg && p && !CGPathIsEmpty(p->path) ? cg : nullptr;
}

void PaintBackendPathFill(PaintCtx* ctx, Path* p, Rgba c, float dx, float dy) {
    CGContextRef cg = PathCg(ctx, p);
    if (!cg) {
        return;
    }
    CGContextSaveGState(cg);
    CGContextTranslateCTM(cg, dx, dy);
    SetFill(ctx, cg, c);
    CGContextAddPath(cg, p->path);
    if (p->head.winding) {
        CGContextFillPath(cg);
    } else {
        CGContextEOFillPath(cg);
    }
    CGContextRestoreGState(cg);
}

void PathFillGradientV(PaintCtx* ctx, Path* p, float y0, float y1, Rgba top,
                       Rgba bot) {
    PathFillGradient(ctx, p, 0, y0, 0, y1, top, bot);
}

// The gradient PathFillGradient and PathStrokeGradient draw: `from` at 0 and
// `to` at 1, in device RGB. The caller releases it.
static CGGradientRef TwoStopGradient(Rgba from, Rgba to) {
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGFloat comps[8] = {from.r / 255.0, from.g / 255.0, from.b / 255.0,
                        from.a / 255.0, to.r / 255.0,   to.g / 255.0,
                        to.b / 255.0,   to.a / 255.0};
    CGFloat stops[2] = {0.0, 1.0};
    CGGradientRef grad =
        CGGradientCreateWithColorComponents(space, comps, stops, 2);
    CGColorSpaceRelease(space);
    return grad;
}

// The two stops faded for the current layer (written back: a caller that
// cannot get a gradient falls back to the faded `from`), as a gradient.
static CGGradientRef FadedGradient(PaintCtx* ctx, Rgba* from, Rgba* to) {
    *from = PaintFade(ctx, *from);
    *to = PaintFade(ctx, *to);
    return TwoStopGradient(*from, *to);
}

void PaintBackendPathFillGradient(PaintCtx* ctx, Path* p, float x0, float y0,
                                  float x1, float y1, Rgba from, Rgba to,
                                  float dx, float dy) {
    CGContextRef cg = PathCg(ctx, p);
    if (!cg) {
        return;
    }
    CGGradientRef grad = FadedGradient(ctx, &from, &to);
    if (!grad) {
        PathFill(ctx, p, from, dx, dy);
        return;
    }
    CGContextSaveGState(cg);
    CGContextTranslateCTM(cg, dx, dy);
    CGContextAddPath(cg, p->path);
    if (p->head.winding) {
        CGContextClip(cg);
    } else {
        CGContextEOClip(cg);
    }
    CGContextDrawLinearGradient(
        cg, grad, CGPointMake(x0, y0), CGPointMake(x1, y1),
        kCGGradientDrawsBeforeStartLocation | kCGGradientDrawsAfterEndLocation);
    CGContextRestoreGState(cg);
    CGGradientRelease(grad);
}

void PaintBackendPathStroke(PaintCtx* ctx, Path* p, float stroke, Rgba c,
                            bool roundCaps, float dx, float dy) {
    CGContextRef cg = PathCg(ctx, p);
    if (!cg) {
        return;
    }
    CGContextSaveGState(cg);
    CGContextTranslateCTM(cg, dx, dy);
    SetStroke(ctx, cg, c);
    CGContextSetLineWidth(cg, stroke);
    CGContextSetLineCap(cg, roundCaps ? kCGLineCapRound : kCGLineCapButt);
    CGContextSetLineJoin(cg, roundCaps ? kCGLineJoinRound : kCGLineJoinMiter);
    CGContextAddPath(cg, p->path);
    CGContextStrokePath(cg);
    CGContextSetLineCap(cg, kCGLineCapButt);
    CGContextSetLineJoin(cg, kCGLineJoinMiter);
    CGContextRestoreGState(cg);
}

void PaintBackendPathStrokeGradient(PaintCtx* ctx, Path* p, float stroke,
                                    float x0, float y0, float x1, float y1,
                                    Rgba from, Rgba to, bool roundCaps,
                                    float dx, float dy) {
    CGContextRef cg = PathCg(ctx, p);
    if (!cg) {
        return;
    }
    CGGradientRef grad = FadedGradient(ctx, &from, &to);
    if (!grad) {
        PathStroke(ctx, p, stroke, from, roundCaps, dx, dy);
        return;
    }
    // Core Graphics strokes with a colour, not a gradient: turn the stroke
    // into the area it covers, clip to that, and lay PathFillGradient's
    // gradient over it.
    CGContextSaveGState(cg);
    CGContextTranslateCTM(cg, dx, dy);
    CGContextSetLineWidth(cg, stroke);
    CGContextSetLineCap(cg, roundCaps ? kCGLineCapRound : kCGLineCapButt);
    CGContextSetLineJoin(cg, roundCaps ? kCGLineJoinRound : kCGLineJoinMiter);
    CGContextAddPath(cg, p->path);
    CGContextReplacePathWithStrokedPath(cg);
    CGContextClip(cg);
    CGContextDrawLinearGradient(
        cg, grad, CGPointMake(x0, y0), CGPointMake(x1, y1),
        kCGGradientDrawsBeforeStartLocation | kCGGradientDrawsAfterEndLocation);
    CGContextRestoreGState(cg);
    CGGradientRelease(grad);
}

// ─── images ───────────────────────────────────────────────────────────────
//
// NSBitmapImageRep decodes everything the system has a codec for — PNG,
// JPEG, GIF, TIFF, HEIC — and hands out a CGImage, so this needs no
// framework the build does not already link. ImageIO would do the same job
// one layer down.

void ImageFrameFree(ImageFrame* frame) {
    if (frame->image) {
        CGImageRelease(frame->image);
    }
    if (frame->grayImage) {
        CGImageRelease(frame->grayImage);
    }
}

static double CfSeconds(CFDictionaryRef dict, CFStringRef key) {
    if (!dict || !key) {
        return 0;
    }
    CFNumberRef n = (CFNumberRef)CFDictionaryGetValue(dict, key);
    double v = 0;
    if (n) {
        CFNumberGetValue(n, kCFNumberDoubleType, &v);
    }
    return v;
}

static int ImageIOFrameDurationMs(CGImageSourceRef src, size_t index) {
    CFDictionaryRef props =
        CGImageSourceCopyPropertiesAtIndex(src, index, nullptr);
    if (!props) {
        return 100;
    }
    CFDictionaryRef gif = (CFDictionaryRef)CFDictionaryGetValue(
        props, kCGImagePropertyGIFDictionary);
    double sec = CfSeconds(gif, kCGImagePropertyGIFUnclampedDelayTime);
    if (sec <= 0) {
        sec = CfSeconds(gif, kCGImagePropertyGIFDelayTime);
    }
    if (sec <= 0) {
        CFDictionaryRef png = (CFDictionaryRef)CFDictionaryGetValue(
            props, kCGImagePropertyPNGDictionary);
        sec = CfSeconds(png, kCGImagePropertyAPNGUnclampedDelayTime);
        if (sec <= 0) {
            sec = CfSeconds(png, kCGImagePropertyAPNGDelayTime);
        }
    }
    CFRelease(props);
    if (sec <= 0) {
        return 100;
    }
    int ms = (int)(sec * 1000.0 + 0.5);
    return ms < 10 ? 100 : ms;
}

RenderImage* RenderImageDecode(PaintApp* pa, const uint8_t* bytes, int len) {
    (void)pa;
    if (!bytes || len <= 0) {
        return nullptr;
    }
    CFDataRef data = CFDataCreate(kCFAllocatorDefault, bytes, (CFIndex)len);
    if (!data) {
        return nullptr;
    }
    CGImageSourceRef src = CGImageSourceCreateWithData(data, nullptr);
    CFRelease(data);
    if (!src) {
        return nullptr;
    }
    size_t count = CGImageSourceGetCount(src);
    auto* img = RenderImageAlloc(RenderImageStatus::Ready);
    for (size_t i = 0; i < count; i++) {
        CGImageRef cg = CGImageSourceCreateImageAtIndex(src, i, nullptr);
        if (!cg) {
            continue;
        }
        ImageFrame frame = {};
        frame.image = cg;
        frame.w = (int)CGImageGetWidth(cg);
        frame.h = (int)CGImageGetHeight(cg);
        frame.durationMs = ImageIOFrameDurationMs(src, i);
        VecAppend(img->frames, frame);
    }
    CFRelease(src);
    if (img->frames.len == 0) {
        delete img;
        return nullptr;
    }
    return img;
}

static void ReleaseRawImageData(void*, const void* data, size_t) {
    Free(nullptr, (void*)data);
}

RenderImage* RenderImageFromBgra(PaintApp* pa, const uint8_t* bgra, int w,
                                 int h) {
    (void)pa;
    if (!bgra || w <= 0 || h <= 0 || w > 0x7fffffff / 4 / h) return nullptr;
    size_t bytes = (size_t)w * (size_t)h * 4;
    uint8_t* copy = (uint8_t*)Alloc(nullptr, (int)bytes);
    if (!copy) return nullptr;
    memcpy(copy, bgra, bytes);
    CGDataProviderRef provider =
        CGDataProviderCreateWithData(nullptr, copy, bytes, ReleaseRawImageData);
    if (!provider) {
        Free(nullptr, copy);
        return nullptr;
    }
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGBitmapInfo bitmapInfo =
        (CGBitmapInfo)((uint32_t)kCGImageAlphaPremultipliedFirst |
                       (uint32_t)kCGBitmapByteOrder32Little);
    CGImageRef cg = space ? CGImageCreate(w, h, 8, 32, (size_t)w * 4, space,
                                          bitmapInfo, provider, nullptr, false,
                                          kCGRenderingIntentDefault)
                          : nullptr;
    if (space) CGColorSpaceRelease(space);
    CGDataProviderRelease(provider);
    if (!cg) return nullptr;
    ImageFrame frame = {};
    frame.image = cg;
    frame.w = w;
    frame.h = h;
    return RenderImageWithFrame(frame);
}

static CGImageRef ImageForDraw(ImageFrame* frame, bool grayscale) {
    if (!grayscale || frame->grayImage) {
        return grayscale ? frame->grayImage : frame->image;
    }
    size_t bytesPerRow = (size_t)frame->w * 2;
    size_t bytes = bytesPerRow * (size_t)frame->h;
    uint8_t* pixels = AllocArray<uint8_t>(bytes);
    CGColorSpaceRef space = CGColorSpaceCreateDeviceGray();
    CGContextRef cg =
        pixels && space
            ? CGBitmapContextCreate(pixels, (size_t)frame->w, (size_t)frame->h,
                                    8, bytesPerRow, space,
                                    kCGImageAlphaPremultipliedLast)
            : nullptr;
    if (cg) {
        CGContextDrawImage(cg, CGRectMake(0, 0, frame->w, frame->h),
                           frame->image);
        frame->grayImage = CGBitmapContextCreateImage(cg);
        CGContextRelease(cg);
    }
    if (space) {
        CGColorSpaceRelease(space);
    }
    Free(nullptr, pixels);
    return frame->grayImage;
}

void PaintBackendRenderImageDraw(PaintCtx* ctx, RenderImage* img, Bounds bounds,
                                 Bounds imageBounds, int frameIndex,
                                 float radius, bool grayscale) {
    CGContextRef cg = Cg(ctx);
    if (!cg || !img || img->frames.len <= 0 || bounds.w <= 0 || bounds.h <= 0 ||
        imageBounds.w <= 0 || imageBounds.h <= 0) {
        return;
    }
    frameIndex = RenderImageFrameIndex(img, frameIndex);
    CGImageRef image = ImageForDraw(&img->frames[frameIndex], grayscale);
    if (!image) {
        return;
    }
    CGContextSaveGState(cg);
    if (ctx->opacity < 1.f) {
        CGContextSetAlpha(cg, ctx->opacity < 0 ? 0 : ctx->opacity);
    }
    if (radius > 0) {
        // Clipped in the caller's coordinates, before the flip below.
        float half = (bounds.w < bounds.h ? bounds.w : bounds.h) * 0.5f;
        CGFloat r = radius > half ? half : radius;
        CGPathRef path = CGPathCreateWithRoundedRect(
            CGRectMake(bounds.x, bounds.y, bounds.w, bounds.h), r, r, nullptr);
        CGContextAddPath(cg, path);
        CGContextClip(cg);
        CGPathRelease(path);
    } else {
        CGContextClipToRect(cg,
                            CGRectMake(bounds.x, bounds.y, bounds.w, bounds.h));
    }
    // The context is y-down for everything else here, and CGContextDrawImage
    // is the one call that reads y-up, so the box is flipped about itself.
    CGContextTranslateCTM(cg, imageBounds.x, imageBounds.y + imageBounds.h);
    CGContextScaleCTM(cg, 1, -1);
    CGContextDrawImage(cg, CGRectMake(0, 0, imageBounds.w, imageBounds.h),
                       image);
    CGContextRestoreGState(cg);
}

// ─── shaped text ──────────────────────────────────────────────────────────

struct MacLine {
    CTLineRef line = nullptr;
    int start = 0; // UTF-16 index into the whole string
    int len = 0;
    float width = 0;
    // text_align: where the line starts inside the layout's box.
    float dx = 0;
    int firstCaret = 0;
    int caretCount = 0;
};

struct MacCaretSpan {
    int start;
    int end;
    float leading;
    float trailing;
};

struct TextLayout {
    TextLayoutHead head;
    CFAttributedStringRef attr = nullptr;
    MacLine* lines = nullptr;
    int nLines = 0;
    Vec<MacCaretSpan> carets;
    // GPUI's line box and where the baseline sits inside it.
    float box = 0;
    float baseline = 0;
    float width = 0;
    // Core Text knows kCTUnderlineStyleAttributeName and nothing else: the
    // strikethrough attribute is AppKit's, and CTLineDraw ignores it. So the
    // rule is drawn here, from the font's own metrics — its offset above the
    // baseline and its thickness, which is what DirectWrite and Pango use for
    // theirs.
    bool strike = false;
    float strikeOff = 0;
    float strikeThick = 1;
};

struct MacCaretEdges {
    float leading;
    float trailing;
};

static void CollectMacCaretSpans(TextLayout* layout) {
    Vec<MacCaretEdges> edges;
    for (int row = 0; row < layout->nLines; row++) {
        MacLine& line = layout->lines[row];
        CFArrayRef runs = CTLineGetGlyphRuns(line.line);
        bool bidi = false;
        for (CFIndex i = 0; i < CFArrayGetCount(runs); i++) {
            auto run = (CTRunRef)CFArrayGetValueAtIndex(runs, i);
            bidi |= (CTRunGetStatus(run) & kCTRunStatusRightToLeft) != 0;
        }
        if (!bidi || !line.len || !VecResize(edges, line.len)) continue;
        for (MacCaretEdges& edge : edges) edge = {NAN, NAN};

        // Core Text enumerates in visual order. A leading index starts its
        // cluster and a trailing index names the last UTF-16 unit in it.
        MacCaretEdges* dest = edges.els;
        int firstUnit = line.start;
        int unitCount = line.len;
        CTLineEnumerateCaretOffsets(line.line, ^(double x, CFIndex index,
                                                 bool leading, bool*) {
          CFIndex local = index - firstUnit;
          if (local >= 0 && local < unitCount) {
              (leading ? dest[local].leading : dest[local].trailing) = (float)x;
          }
        });

        int firstCaret = len(layout->carets);
        int start = 0;
        for (int i = 0; i < unitCount; i++) {
            if (i != start && !isnan(edges[i].leading)) break;
            if (isnan(edges[i].trailing)) continue;
            if (isnan(edges[start].leading) ||
                !VecAppend(
                    layout->carets,
                    MacCaretSpan{firstUnit + start, firstUnit + i + 1,
                                 edges[start].leading, edges[i].trailing})) {
                break;
            }
            start = i + 1;
        }
        if (start == unitCount) {
            line.firstCaret = firstCaret;
            line.caretCount = len(layout->carets) - firstCaret;
        } else {
            VecResize(layout->carets, firstCaret);
        }
    }
}

bool TextLayoutClusterWidths(TextLayout* tl, Str s, float* widths) {
    if (!tl || tl->nLines != 1) return false;
    const MacLine& line = tl->lines[0];
    Vec<float> byUtf16;
    if (!VecAppendBlanks(byUtf16, line.len)) return false;
    memset(byUtf16.els, 0, (size_t)line.len * sizeof(float));
    CFArrayRef runs = CTLineGetGlyphRuns(line.line);
    Vec<CFIndex> indices;
    Vec<CGSize> advances;
    for (CFIndex i = 0; i < CFArrayGetCount(runs); i++) {
        auto run = (CTRunRef)CFArrayGetValueAtIndex(runs, i);
        CFIndex count = CTRunGetGlyphCount(run);
        if (!count) continue;
        VecClear(indices);
        VecClear(advances);
        if (!VecAppendBlanks(indices, (int)count) ||
            !VecAppendBlanks(advances, (int)count))
            return false;
        CFRange range = CFRangeMake(0, count);
        CTRunGetStringIndices(run, range, indices.els);
        CTRunGetAdvances(run, range, advances.els);
        for (int g = 0; g < len(indices); g++) {
            CFIndex at = indices[g] - line.start;
            if (at < 0 || at >= line.len) return false;
            byUtf16[(int)at] += (float)advances[g].width;
        }
    }
    int utf16 = 0;
    for (int at = 0; at < len(s);) {
        uint32_t codepoint;
        int size = Utf8At(s, at, &codepoint);
        int units = codepoint > 0xffff ? 2 : 1;
        if (utf16 + units > line.len) return false;
        widths[at] = byUtf16[utf16];
        if (units == 2) widths[at] += byUtf16[utf16 + 1];
        utf16 += units;
        at += size;
    }
    return utf16 == line.len;
}

static NSFontWeight WeightFor(uint16_t weight, float fontSize) {
    switch (weight & kFontWeightMask) {
        case kFontWeightThin:
            return NSFontWeightThin;
        case kFontWeightExtraLight:
            return NSFontWeightUltraLight;
        case kFontWeightLight:
            return NSFontWeightLight;
        case kFontWeightExplicitNormal:
            return NSFontWeightRegular;
        case kFontWeightMedium:
            return NSFontWeightMedium;
        case kFontWeightSemibold:
            return NSFontWeightSemibold;
        case kFontWeightBold:
            return NSFontWeightBold;
        case kFontWeightExtraBold:
            return NSFontWeightHeavy;
        case kFontWeightBlack:
            return NSFontWeightBlack;
        default:
            break;
    }
    // The 20 px and 24 px DirectWrite formats are created semibold, and a run
    // that asks for no weight of its own inherits that. Match it.
    return fontSize >= 18.f ? NSFontWeightSemibold : NSFontWeightRegular;
}

static CTFontRef FontFor(PaintApp* pa, float fontSize, uint16_t weight) {
    for (int i = 0; i < pa->nFonts; i++) {
        if (pa->fonts[i].size == fontSize && pa->fonts[i].weight == weight) {
            return pa->fonts[i].font;
        }
    }
    NSFontWeight w = WeightFor(weight, fontSize);
    NSFont* font = nil;
    // font_family: the named family at the run's weight, when NSFontManager
    // has it; otherwise the run's default face below. The cache above keys
    // on the whole weight word, family bits included.
    Str family = FontFamilyName(FontFamilyOf(weight));
    if (len(family) > 0) {
        NSString* name = [[NSString alloc] initWithBytes:family.s
                                                  length:(NSUInteger)len(family)
                                                encoding:NSUTF8StringEncoding];
        if (name) {
            // NSFontManager's weight scale runs 0-15 with 5 regular and 9
            // bold; NSFontWeight runs -1 to 1 with 0 regular.
            NSInteger managerWeight =
                ClampI((int)lround(5.0 + (double)w * 8.0), 0, 15);
            font =
                [[NSFontManager sharedFontManager] fontWithFamily:name
                                                           traits:0
                                                           weight:managerWeight
                                                             size:fontSize];
        }
    }
    if (!font && (weight & kFontMono)) {
        if (@available(macOS 10.15, *)) {
            font = [NSFont monospacedSystemFontOfSize:fontSize weight:w];
        }
        if (!font) {
            font = [NSFont fontWithName:@"Menlo" size:fontSize];
        }
    } else if (!font) {
        font = [NSFont systemFontOfSize:fontSize weight:w];
    }
    if (!font) {
        font = [NSFont systemFontOfSize:fontSize];
    }
    if ((weight & kFontItalic) && font) {
        NSFont* italic =
            [[NSFontManager sharedFontManager] convertFont:font
                                               toHaveTrait:NSItalicFontMask];
        if (italic) {
            font = italic;
        }
    }
    // font_features: gpui_macos sets a run's features on the font's
    // descriptor as kCTFontFeatureSettingsAttribute, one OpenType tag and
    // value per feature.
    if ((weight & kFontTabularNums) && font) {
        NSDictionary* tnum = @{
            (__bridge id)kCTFontOpenTypeFeatureTag : @"tnum",
            (__bridge id)kCTFontOpenTypeFeatureValue : @1,
        };
        NSFontDescriptor* desc =
            [font.fontDescriptor fontDescriptorByAddingAttributes:@{
                (__bridge id)kCTFontFeatureSettingsAttribute : @[ tnum ]
            }];
        NSFont* tabular = [NSFont fontWithDescriptor:desc size:fontSize];
        if (tabular) {
            font = tabular;
        }
    }
    if (!font) {
        return nullptr;
    }
    auto ct = (CTFontRef)CFBridgingRetain(font);
    FontFallbackList list = FontFamilyFallbacks(FontFamilyOf(weight));
    if (list.count) {
        NSMutableArray* cascade = [NSMutableArray array];
        for (int i = 0; i < list.count; i++) {
            Str familyName = list.families[i];
            if (!len(familyName)) continue;
            NSString* name =
                [[NSString alloc] initWithBytes:familyName.s
                                         length:(NSUInteger)len(familyName)
                                       encoding:NSUTF8StringEncoding];
            if (name) {
                [cascade addObject:[NSFontDescriptor
                                       fontDescriptorWithFontAttributes:@{
                                           (__bridge id)
                                           kCTFontFamilyNameAttribute : name,
                                       }]];
            }
        }
        if (cascade.count) {
            NSArray* system =
                CFBridgingRelease(CTFontCopyDefaultCascadeListForLanguages(
                    ct, (__bridge CFArrayRef)[NSLocale preferredLanguages]));
            if (system) [cascade addObjectsFromArray:system];
            NSDictionary* attributes = @{
                (__bridge id)kCTFontCascadeListAttribute : cascade,
            };
            CTFontDescriptorRef descriptor =
                CTFontDescriptorCreateWithAttributes(
                    (__bridge CFDictionaryRef)attributes);
            if (descriptor) {
                CTFontRef refined =
                    CTFontCreateCopyWithAttributes(ct, 0, nullptr, descriptor);
                CFRelease(descriptor);
                if (refined) {
                    CFRelease(ct);
                    ct = refined;
                }
            }
        }
    }
    if (pa->nFonts >= kFontCacheCap) {
        // The cache is a fixed set of sizes in practice; if it ever fills up,
        // drop the oldest rather than growing without bound.
        CFRelease(pa->fonts[0].font);
        for (int i = 1; i < kFontCacheCap; i++) {
            pa->fonts[i - 1] = pa->fonts[i];
        }
        pa->nFonts = kFontCacheCap - 1;
    }
    pa->fonts[pa->nFonts].size = fontSize;
    pa->fonts[pa->nFonts].weight = weight;
    pa->fonts[pa->nFonts].font = ct;
    pa->nFonts++;
    return ct;
}

TextLayout* TextLayoutShape(PaintCtx* ctx, Str s, float fontSize, float maxW,
                            bool wrap, uint16_t weight, float lineH,
                            Size* outSize, TextAlign align) {
    CTFontRef font = FontFor(ctx->pa, fontSize, weight);
    if (!font) {
        return nullptr;
    }
    CFStringRef text = CFStringCreateWithBytes(
        nullptr, (const UInt8*)s.s, len(s), kCFStringEncodingUTF8, false);
    if (!text) {
        return nullptr;
    }
    CFIndex u16Len = CFStringGetLength(text);
    if (u16Len <= 0) {
        CFRelease(text);
        return nullptr;
    }

    CFMutableDictionaryRef attrs =
        CFDictionaryCreateMutable(nullptr, 4, &kCFTypeDictionaryKeyCallBacks,
                                  &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(attrs, kCTFontAttributeName, font);
    // CTLine otherwise supplies its default black foreground and ignores the
    // CGContext fill color selected by TextLayoutDraw.
    CFDictionarySetValue(attrs, kCTForegroundColorFromContextAttributeName,
                         kCFBooleanTrue);
    if (weight & kFontUnderline) {
        int32_t style = kCTUnderlineStyleSingle;
        CFNumberRef n = CFNumberCreate(nullptr, kCFNumberSInt32Type, &style);
        CFDictionarySetValue(attrs, kCTUnderlineStyleAttributeName, n);
        CFRelease(n);
    }
    // A run that sets its direction (TextDir) gives it to the typesetter as
    // the paragraph's base direction; the others find their own.
    TextDir dir = ctx->textFontRanges.dir;
    if (dir != TextDir::Auto) {
        CTWritingDirection base = dir == TextDir::Rtl
                                      ? kCTWritingDirectionRightToLeft
                                      : kCTWritingDirectionLeftToRight;
        CTParagraphStyleSetting setting = {
            kCTParagraphStyleSpecifierBaseWritingDirection, sizeof(base),
            &base};
        if (CTParagraphStyleRef ps = CTParagraphStyleCreate(&setting, 1)) {
            CFDictionarySetValue(attrs, kCTParagraphStyleAttributeName, ps);
            CFRelease(ps);
        }
    }
    CFAttributedStringRef attr = CFAttributedStringCreate(nullptr, text, attrs);
    CFRelease(attrs);
    CFRelease(text);
    if (!attr) {
        return nullptr;
    }
    const TextFontRanges& fonts = ctx->textFontRanges;
    if (fonts.count) {
        auto shaped = CFAttributedStringCreateMutableCopy(nullptr, 0, attr);
        CFRelease(attr);
        if (!shaped) return nullptr;
        attr = shaped;
        for (int i = 0; i < fonts.count; i++) {
            const TextFontRange& span = fonts.ranges[i];
            int lo = Utf8OffsetToUtf16(s, span.lo);
            int hi = Utf8OffsetToUtf16(s, span.hi);
            if (hi <= lo) continue;
            uint16_t bits = weight;
            if (span.weight) bits = (bits & ~kFontWeightMask) | span.weight;
            if (span.style != HighlightFontStyle::Inherit) {
                bits &= ~kFontItalic;
                if (span.style != HighlightFontStyle::Normal)
                    bits |= kFontItalic;
            }
            if (CTFontRef run = FontFor(ctx->pa, fontSize, bits)) {
                CFAttributedStringSetAttribute(shaped, CFRangeMake(lo, hi - lo),
                                               kCTFontAttributeName, run);
            }
        }
    }

    CTTypesetterRef ts = CTTypesetterCreateWithAttributedString(attr);
    if (!ts) {
        CFRelease(attr);
        return nullptr;
    }

    // Hard newlines split paragraphs; inside a paragraph the typesetter picks
    // the break. Both the DirectWrite and Pango backends behave this way.
    auto* lines = (MacLine*)AllocArray<MacLine>((int)u16Len + 2);
    int nLines = 0;
    float width = 0;
    CFIndex pos = 0;
    UniChar buf[1];
    while (pos < u16Len) {
        CFIndex paraEnd = pos;
        while (paraEnd < u16Len) {
            CFStringGetCharacters(CFAttributedStringGetString(attr),
                                  CFRangeMake(paraEnd, 1), buf);
            if (buf[0] == '\n') {
                break;
            }
            paraEnd++;
        }
        CFIndex lineStart = pos;
        do {
            CFIndex count = paraEnd - lineStart;
            if (wrap && maxW > 0 && count > 0) {
                CFIndex fits =
                    CTTypesetterSuggestLineBreak(ts, lineStart, maxW);
                if (fits > 0 && fits < count) {
                    count = fits;
                }
            }
            // A range of length 0 asks the typesetter for everything up to
            // the end of the text, so an empty paragraph ("a\n\nb") gets a
            // line of its own with nothing in it.
            CTLineRef line = nullptr;
            if (count > 0) {
                line =
                    CTTypesetterCreateLine(ts, CFRangeMake(lineStart, count));
            } else if (CFAttributedStringRef empty = CFAttributedStringCreate(
                           nullptr, CFSTR(""), nullptr)) {
                line = CTLineCreateWithAttributedString(empty);
                CFRelease(empty);
            }
            if (line) {
                CGFloat asc = 0, desc = 0, lead = 0;
                double w = CTLineGetTypographicBounds(line, &asc, &desc, &lead);
                lines[nLines] = {line, (int)lineStart, (int)count, (float)w};
                if ((float)w > width) {
                    width = (float)w;
                }
                nLines++;
            }
            lineStart += count;
            // An empty paragraph still contributes one (empty) line.
        } while (lineStart < paraEnd);
        pos = paraEnd + 1;
    }
    CFRelease(ts);

    if (nLines == 0) {
        Free(nullptr, lines);
        CFRelease(attr);
        return nullptr;
    }

    auto* tl = new TextLayout();
    tl->attr = attr;
    tl->lines = lines;
    tl->nLines = nLines;
    CollectMacCaretSpans(tl);
    tl->width = width;
    tl->box = fontSize * (lineH > 0 ? lineH : kLineHeight);
    // gpui text_system centers the glyphs in the box: half the leftover goes
    // above the ascent.
    CGFloat ascent = CTFontGetAscent(font);
    CGFloat descent = CTFontGetDescent(font);
    tl->baseline = (float)ascent + (tl->box - (float)(ascent + descent)) * 0.5f;
    if (weight & kFontStrike) {
        tl->strike = true;
        // The rule sits just under a third of the ascent above the baseline —
        // about the x-height's middle for a text face — and is as thick as
        // the font's underline. A face that reports no thickness (some bitmap
        // and fallback faces do not) gets one device-independent pixel.
        tl->strikeThick = (float)CTFontGetUnderlineThickness(font);
        if (tl->strikeThick <= 0) {
            tl->strikeThick = 1;
        }
        tl->strikeOff = (float)ascent * 0.31f;
    }

    Size size = {width, tl->box * (float)nLines};
    tl->head.cover = size;
    // GPUI's aligned_origin_x, per line: inside the box the run was laid out
    // in, or inside the widest line when it had none.
    if (align != TextAlign::Left) {
        float alignW = maxW > 0 ? maxW : width;
        float f = align == TextAlign::Center ? 0.5f : 1.f;
        for (int i = 0; i < nLines; i++) {
            lines[i].dx = (alignW - lines[i].width) * f;
            float right = lines[i].dx + lines[i].width;
            tl->head.cover.w = std::max(tl->head.cover.w, right);
        }
    }
    if (outSize) {
        *outSize = size;
    }
    return tl;
}

void TextLayoutDestroy(TextLayout* tl) {
    for (int i = 0; i < tl->nLines; i++) {
        if (tl->lines[i].line) {
            CFRelease(tl->lines[i].line);
        }
    }
    Free(nullptr, tl->lines);
    if (tl->attr) {
        CFRelease(tl->attr);
    }
    delete tl;
}

void PaintBackendTextLayoutDraw(PaintCtx* ctx, TextLayout* tl, float x, float y,
                                Rgba c, bool clip, float clipW) {
    // No ellipsis here yet: Core Text truncates through
    // CTLineCreateTruncatedLine, which means re-typesetting the line rather
    // than setting a mode on the layout, so a truncated run is cut at the box
    // edge on macOS where Windows and Linux end it in one.
    (void)clipW;
    CGContextRef cg = Cg(ctx);
    if (!cg || !tl) {
        return;
    }
    if (clip) {
        // Horizontally only: a descender's ink runs below a line box of
        // relative 1.0, so clipping to that box cut the tails of "g" and "y"
        // — the `overflow_hidden` upstream dropped while keeping the
        // ellipsis.
        float boxH = tl->box * (float)tl->nLines;
        CGContextSaveGState(cg);
        CGContextClipToRect(
            cg, CGRectMake(x, y - boxH, tl->head.cover.w, boxH * 3.f));
    }
    SetFill(ctx, cg, c);
    CGContextSetTextMatrix(cg, CGAffineTransformMakeScale(1, -1));
    for (int i = 0; i < tl->nLines; i++) {
        float base = y + (float)i * tl->box + tl->baseline;
        float lx = x + tl->lines[i].dx;
        CGContextSetTextPosition(cg, lx, base);
        CTLineDraw(tl->lines[i].line, cg);
        if (tl->strike && tl->lines[i].width > 0) {
            CGContextFillRect(
                cg, CGRectMake(lx, base - tl->strikeOff, tl->lines[i].width,
                               tl->strikeThick));
        }
    }
    if (clip) {
        CGContextRestoreGState(cg);
    }
}

int TextLayoutHitPoint(TextLayout* tl, Str s, float relX, float relY) {
    if (!tl || tl->nLines == 0) {
        return 0;
    }
    int row = tl->box > 0 ? (int)(relY / tl->box) : 0;
    if (row < 0) {
        row = 0;
    }
    if (row >= tl->nLines) {
        row = tl->nLines - 1;
    }
    const MacLine& ml = tl->lines[row];
    // an empty line's CTLine indexes its own empty string, not ours
    if (ml.len == 0) {
        return Utf16OffsetToUtf8(s, ml.start);
    }
    CFIndex idx =
        CTLineGetStringIndexForPosition(ml.line, CGPointMake(relX - ml.dx, 0));
    if (idx == kCFNotFound) {
        idx = ml.start + ml.len;
    }
    return Utf16OffsetToUtf8(s, (int)idx);
}

float TextLayoutBaseline(TextLayout* tl) {
    return tl ? tl->baseline : 0.f;
}

// The first caret span whose source range ends after `at`.
static int FindMacCaretSpan(const TextLayout* tl, const MacLine& line, int at) {
    int lo = line.firstCaret;
    int hi = lo + line.caretCount;
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (tl->carets[mid].end <= at)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

bool TextLayoutCaretPoint(TextLayout* tl, Str text, int offset, bool trailing,
                          float* x, float* y, float* height) {
    if (!tl || !len(tl->carets)) return false;
    offset = ClampI(offset, 0, len(text));
    trailing = trailing && offset > 0;
    int at =
        Utf8OffsetToUtf16(text, trailing ? Utf8Prev(text, offset) : offset);
    for (int row = 0; row < tl->nLines; row++) {
        const MacLine& line = tl->lines[row];
        if (!line.caretCount || at < line.start || at >= line.start + line.len)
            continue;
        const auto& span = tl->carets[FindMacCaretSpan(tl, line, at)];
        *x = (trailing ? span.trailing : span.leading) + line.dx;
        *y = (float)row * tl->box;
        *height = tl->box;
        return true;
    }
    return false;
}

static int MacBidiRangeRects(const TextLayout* tl, const MacLine& line, int row,
                             int lo, int hi, Bounds* out, int max) {
    int i = FindMacCaretSpan(tl, line, lo);
    int end = line.firstCaret + line.caretCount;
    float left = 0, right = 0;
    bool haveRange = false;
    Vec<Bounds> separated;
    float y = (float)row * tl->box;
    for (; i < end && tl->carets[i].start < hi; i++) {
        const auto& span = tl->carets[i];
        float a = std::min(span.leading, span.trailing) + line.dx;
        float b = std::max(span.leading, span.trailing) + line.dx;
        if (haveRange && a <= right && b >= left) {
            left = std::min(left, a);
            right = std::max(right, b);
            continue;
        }
        if (haveRange &&
            !VecAppend(separated, Bounds{left, y, right - left, tl->box})) {
            return -1;
        }
        left = a;
        right = b;
        haveRange = true;
    }
    if (!haveRange) return 0;
    Bounds last = {left, y, right - left, tl->box};
    if (!len(separated)) {
        *out = last;
        return 1;
    }
    if (!VecAppend(separated, last)) return -1;
    qsort(separated.els, (size_t)len(separated), sizeof(last),
          [](const void* a, const void* b) {
              float left = static_cast<const Bounds*>(a)->x;
              float right = static_cast<const Bounds*>(b)->x;
              return (left > right) - (left < right);
          });
    int n = 0;
    for (Bounds range : separated) {
        if (n > 0 && range.x <= out[n - 1].Right()) {
            Bounds& r = out[n - 1];
            r.w = std::max(r.Right(), range.Right()) - r.x;
        } else {
            if (n == max) break;
            out[n++] = range;
        }
    }
    return n;
}

int TextLayoutRangeRects(TextLayout* tl, Str s, int u8a, int u8b, Bounds* out,
                         int max) {
    if (!tl || !out || max <= 0 || u8a >= u8b) {
        return 0;
    }
    // Str is UTF-8 and Core Text indexes UTF-16.
    int a = Utf8OffsetToUtf16(s, u8a);
    int b = Utf8OffsetToUtf16(s, u8b);
    int n = 0;
    for (int i = 0; i < tl->nLines && n < max; i++) {
        const MacLine& ml = tl->lines[i];
        int lo = a > ml.start ? a : ml.start;
        int hi = b < ml.start + ml.len ? b : ml.start + ml.len;
        if (lo >= hi) {
            continue;
        }
        if (ml.caretCount) {
            int got = MacBidiRangeRects(tl, ml, i, lo, hi, out + n, max - n);
            if (got >= 0) {
                n += got;
                continue;
            }
        }
        CGFloat x0 = CTLineGetOffsetForStringIndex(ml.line, lo, nullptr);
        CGFloat x1 = CTLineGetOffsetForStringIndex(ml.line, hi, nullptr);
        if (x1 < x0) {
            CGFloat t = x0;
            x0 = x1;
            x1 = t;
        }
        out[n].x = (float)x0 + ml.dx;
        out[n].y = (float)i * tl->box;
        out[n].w = (float)(x1 - x0);
        out[n].h = tl->box;
        n++;
    }
    return n;
}

} // namespace gpui
