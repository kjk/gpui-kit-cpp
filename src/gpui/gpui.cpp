#include "gpui/gpui.h"
#include "gpui/keymap.h"
#include "base/input.h"
#include "base/input_keys.h"
#include "base/motion.h"
#include "base/scrollbar.h"
#include "base/state_style.h"
#include "base/text_selection.h"
#include "gpui/image.h"
#include "gpui/paint.h"
#include "gpui/paint_backend.h"
#include "gpui/scene.h"
#include "gpui/platform.h"
#include "base/positioner.h"
#include "base/text_boundary.h"
#include "gpui/svg.h"
#include "taffy/compute.h"

#include <ctype.h>
#include <math.h>

// ─── color / theme ────────────────────────────────────────────────────────

namespace gpui {

// The palette and paint paths store channels as bytes and truncate when
// converting from floats. Hex output uses rounded HSL conversion when it
// starts from floats and writes the stored channels when it has bytes.
static uint8_t ToByte(float v01) {
    if (v01 <= 0) {
        return 0;
    }
    return v01 >= 1.f ? 255 : (uint8_t)(v01 * 255.f);
}

Rgba RgbaOpacity(Rgba c, float a01) {
    a01 = ClampF(a01, 0, 1);
    c.a = (uint8_t)((float)c.a * a01);
    return c;
}

Rgba RgbaMix(Rgba a, Rgba b, float t) {
    t = ClampF(t, 0, 1);
    Rgba o;
    o.r = (uint8_t)lroundf((float)a.r * t + (float)b.r * (1 - t));
    o.g = (uint8_t)lroundf((float)a.g * t + (float)b.g * (1 - t));
    o.b = (uint8_t)lroundf((float)a.b * t + (float)b.b * (1 - t));
    o.a = (uint8_t)lroundf((float)a.a * t + (float)b.a * (1 - t));
    return o;
}

static float Clamp01(float v) {
    if (v < 0) {
        return 0;
    }
    return v > 1 ? 1 : v;
}

// gpui::hsla().
Hsla HslaNew(float h, float s, float l, float a) {
    return Hsla{Clamp01(h), Clamp01(s), Clamp01(l), Clamp01(a)};
}

// `impl From<Hsla> for Rgba`, channel for channel. The branch is Rust's match
// on `(h * 6.).floor()`, including the arm that catches a hue of exactly 1
// and one that came out negative, and the clamp is Rust's — on the way out,
// not on the way in.
static void HslaFloats(Hsla c, float* r, float* g, float* b) {
    float h = c.h, s = c.s, l = c.l;
    float k = (1.f - fabsf(2.f * l - 1.f)) * s;
    float x = k * (1.f - fabsf(fmodf(h * 6.f, 2.f) - 1.f));
    float m = l - k * 0.5f;
    float km = k + m;
    float xm = x + m;
    float rr = 0, gg = 0, bb = 0;
    switch ((int)floorf(h * 6.f)) {
        case 0:
        case 6:
            rr = km, gg = xm, bb = m;
            break;
        case 1:
            rr = xm, gg = km, bb = m;
            break;
        case 2:
            rr = m, gg = km, bb = xm;
            break;
        case 3:
            rr = m, gg = xm, bb = km;
            break;
        case 4:
            rr = xm, gg = m, bb = km;
            break;
        default:
            rr = km, gg = m, bb = xm;
            break;
    }
    *r = rr;
    *g = gg;
    *b = bb;
}

// Colorize::to_hex clamps each float channel and rounds to the nearest byte.
static uint8_t RoundByte(float v01) {
    if (!(v01 > 0.f)) {
        return 0;
    }
    if (v01 >= 1.f) {
        return 255;
    }
    return (uint8_t)roundf(v01 * 255.f);
}

Rgba HslaToRgba(Hsla c) {
    float r = 0, g = 0, b = 0;
    HslaFloats(c, &r, &g, &b);
    return Rgba{ToByte(Clamp01(r)), ToByte(Clamp01(g)), ToByte(Clamp01(b)),
                ToByte(c.a)};
}

Rgba HslaToRgbaRounded(Hsla c) {
    float r = 0, g = 0, b = 0;
    HslaFloats(c, &r, &g, &b);
    return Rgba{RoundByte(Clamp01(r)), RoundByte(Clamp01(g)),
                RoundByte(Clamp01(b)), RoundByte(Clamp01(c.a))};
}

// `impl From<Rgba> for Hsla`.
Hsla HslaFromRgba(Rgba c) {
    float r = (float)c.r / 255.f, g = (float)c.g / 255.f,
          b = (float)c.b / 255.f;
    float mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
    float mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    float delta = mx - mn;
    float l = (mx + mn) * 0.5f;
    float s = 0;
    if (l != 0.f && l != 1.f) {
        s = l < 0.5f ? delta / (2.f * l) : delta / (2.f - 2.f * l);
    }
    float h = 0;
    if (delta != 0.f) {
        if (mx == r) {
            // rem_euclid, which is not fmod: a negative remainder comes back
            // on the positive side of the circle.
            h = fmodf((g - b) / delta, 6.f);
            if (h < 0) {
                h += 6.f;
            }
            h /= 6.f;
        } else if (mx == g) {
            h = ((b - r) / delta + 2.f) / 6.f;
        } else {
            h = ((r - g) / delta + 4.f) / 6.f;
        }
    }
    return Hsla{h, s, l, (float)c.a / 255.f};
}

Rgba RgbaHsla(float h, float s, float l, float a01) {
    return HslaToRgba(HslaNew(h, s, l, a01));
}

// Colorize::mix, which is bevy's HSL mix: the hue takes the shorter arc, the
// other three interpolate straight, and `factor` weights the second color.
Rgba RgbaMixHsl(Rgba a, Rgba b, float factor) {
    factor = Clamp01(factor);
    float inv = 1.f - factor;
    Hsla x = HslaFromRgba(a);
    Hsla y = HslaFromRgba(b);
    // lerp_hue, in Rust's degrees: the difference brought into -180..180 so
    // the walk is the short way round, and the result back onto 0..360.
    float d = fmodf(y.h * 360.f - x.h * 360.f + 180.f, 360.f);
    if (d < 0) {
        d += 360.f;
    }
    d -= 180.f;
    float h = fmodf(x.h * 360.f + d * factor, 360.f);
    if (h < 0) {
        h += 360.f;
    }
    return HslaToRgba(Hsla{h / 360.f, x.s * inv + y.s * factor,
                           x.l * inv + y.l * factor, x.a * inv + y.a * factor});
}

Rgba RgbaWithHue(Rgba c, float h01) {
    Hsla hsl = HslaFromRgba(c);
    hsl.h = Clamp01(h01);
    return HslaToRgba(hsl);
}

// ─── background ───────────────────────────────────────────────────────────

Background BackgroundLinear(float angle, ColorStop from, ColorStop to) {
    Background b;
    // try_parse_theme_color: the flat colour a gradient stands in for is its
    // first stop, so a caller that only wants one colour gets a sensible one.
    b.color = from.color;
    b.from = from;
    b.to = to;
    b.angle = angle;
    b.gradient = true;
    return b;
}

Background BackgroundOpacity(Background b, float factor) {
    // RgbaOpacity scales what is already there, the way Colorize::opacity
    // does, so the two stops keep their ratio.
    b.color = RgbaOpacity(b.color, factor);
    if (b.gradient) {
        b.from.color = RgbaOpacity(b.from.color, factor);
        b.to.color = RgbaOpacity(b.to.color, factor);
    }
    return b;
}

// Hsla::alpha(a.min(max)): a ceiling, not a scale.
static Rgba CapAlpha(Rgba c, float max) {
    uint8_t cap = ToByte(max);
    if (c.a > cap) {
        c.a = cap;
    }
    return c;
}

Background BackgroundClampAlpha(Background b, float max) {
    b.color = CapAlpha(b.color, max);
    if (b.gradient) {
        b.from.color = CapAlpha(b.from.color, max);
        b.to.color = CapAlpha(b.to.color, max);
    }
    return b;
}

void BackgroundLine(const Background& b, Bounds box, Point* p0, Point* p1) {
    if (!p0 || !p1) {
        return;
    }
    float rad = b.angle * (kPi / 180.f);
    // CSS measures from "to top" and turns clockwise; y grows downward here,
    // so the direction the gradient runs in is (sin, -cos).
    float dx = sinf(rad);
    float dy = -cosf(rad);
    // The line is long enough for the corners to fall on its ends: the box
    // projected onto the direction.
    float len = fabsf(box.w * dx) + fabsf(box.h * dy);
    float cx = box.CenterX(), cy = box.CenterY();
    float sx = cx - dx * len * 0.5f, sy = cy - dy * len * 0.5f;
    p0->x = sx + dx * len * b.from.percentage;
    p0->y = sy + dy * len * b.from.percentage;
    p1->x = sx + dx * len * b.to.percentage;
    p1->y = sy + dy * len * b.to.percentage;
}

// ─── Colorize — crates/ui/src/theme/color.rs ─────────────────────────────

// gpui::transparent_black(), which every `mix_oklab` toward nothing takes.
Rgba RgbaTransparent() {
    return Rgba8(0, 0, 0, 0);
}

// gpui::Hsla::blend: `over` composited onto `base` by its own alpha. The
// result keeps the base's alpha, which is why `background.blend(x)` is opaque
// however faint `x` is.
Rgba RgbaBlend(Rgba base, Rgba over) {
    if (over.a >= 255) {
        return over;
    }
    if (over.a == 0) {
        return base;
    }
    float f = (float)over.a / 255.f;
    auto mix = [&](uint8_t b, uint8_t o) {
        return (uint8_t)((float)b * (1.f - f) + (float)o * f);
    };
    return Rgba8(mix(base.r, over.r), mix(base.g, over.g), mix(base.b, over.b),
                 base.a);
}

// Colorize::lighten / ::darken, which scale the HSL lightness rather than
// mixing toward white or black.
static Rgba ScaleLightness(Rgba c, float factor) {
    Hsla hsl = HslaFromRgba(c);
    hsl.l = Clamp01(hsl.l * factor);
    return HslaToRgba(hsl);
}

Rgba RgbaLighten(Rgba c, float amount) {
    return ScaleLightness(c, 1.f + Clamp01(amount));
}

Rgba RgbaDarken(Rgba c, float amount) {
    return ScaleLightness(c, 1.f - Clamp01(amount));
}

Rgba RgbaInvert(Rgba c) {
    // Rust turns the hue half way round and mirrors the lightness of its
    // Hsla, which is this on the channels themselves.
    return Rgba{(uint8_t)(255 - c.r), (uint8_t)(255 - c.g),
                (uint8_t)(255 - c.b), c.a};
}

static float ToLinear(float c) {
    return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
}

static float FromLinear(float c) {
    return c <= 0.0031308f ? c * 12.92f : 1.055f * powf(c, 1.f / 2.4f) - 0.055f;
}

static void RgbToOklab(Rgba c, float* L, float* A, float* B) {
    float lr = ToLinear((float)c.r / 255.f);
    float lg = ToLinear((float)c.g / 255.f);
    float lb = ToLinear((float)c.b / 255.f);
    float l = 0.4122214708f * lr + 0.5363325363f * lg + 0.0514459929f * lb;
    float m = 0.2119034982f * lr + 0.6806995451f * lg + 0.1073969566f * lb;
    float s = 0.0883024619f * lr + 0.2817188376f * lg + 0.6299787005f * lb;
    float l_ = cbrtf(l), m_ = cbrtf(m), s_ = cbrtf(s);
    *L = 0.2104542553f * l_ + 0.7936177850f * m_ - 0.0040720468f * s_;
    *A = 1.9779984951f * l_ - 2.4285922050f * m_ + 0.4505937099f * s_;
    *B = 0.0259040371f * l_ + 0.7827717662f * m_ - 0.8086757660f * s_;
}

static Rgba OklabToRgb(float L, float A, float B, float alpha) {
    float l_ = L + 0.3963377774f * A + 0.2158037573f * B;
    float m_ = L - 0.1055613458f * A - 0.0638541728f * B;
    float s_ = L - 0.0894841775f * A - 1.2914855480f * B;
    float l = l_ * l_ * l_, m = m_ * m_ * m_, s = s_ * s_ * s_;
    float lr = 4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s;
    float lg = -1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s;
    float lb = -0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s;
    auto b8 = [](float v) { return ToByte(FromLinear(v)); };
    return Rgba8(b8(lr), b8(lg), b8(lb), ToByte(alpha));
}

Rgba RgbaOklch(float lightness, float chroma, float hueDegrees) {
    float radians = hueDegrees * 3.14159265358979323846f / 180.f;
    return OklabToRgb(lightness, chroma * cosf(radians), chroma * sinf(radians),
                      1.f);
}

// Colorize::mix_oklab, which is CSS `color-mix(in oklab, a factor%, b)`: the
// alpha is interpolated first and the Oklab channels are premultiplied by it,
// so mixing toward transparent fades without dragging the hue to black.
Rgba RgbaMixOklab(Rgba a, Rgba b, float factor) {
    factor = Clamp01(factor);
    float inv = 1.f - factor;
    float aa = (float)a.a / 255.f, ab = (float)b.a / 255.f;
    float alpha = aa * factor + ab * inv;
    if (alpha <= 0) {
        return RgbaTransparent();
    }
    // When one side is fully transparent it contributes nothing to the
    // premultiplied sum, so the mix is the other side's colour exactly and
    // only the alpha moves. Rust keeps its channels in f32 and never notices;
    // an `Rgba` here is eight bits a channel, so the `* aa * factor / alpha`
    // round trip through Oklab and back can land a channel on the far side of
    // a rounding boundary — which is a byte of drift that depends on the
    // platform's `cbrtf` and `powf`, not on the colour. Say what the maths
    // says instead.
    if (ab <= 0) {
        return Rgba8(a.r, a.g, a.b, ToByte(alpha));
    }
    if (aa <= 0) {
        return Rgba8(b.r, b.g, b.b, ToByte(alpha));
    }
    float l1, a1, b1, l2, a2, b2;
    RgbToOklab(a, &l1, &a1, &b1);
    RgbToOklab(b, &l2, &a2, &b2);
    float L = (l1 * aa * factor + l2 * ab * inv) / alpha;
    float A = (a1 * aa * factor + a2 * ab * inv) / alpha;
    float B = (b1 * aa * factor + b2 * ab * inv) / alpha;
    return OklabToRgb(L, A, B, alpha);
}

Str RgbaToHex(Arena* a, Rgba c, bool upper) {
    if (c.a < 255) {
        return StrDup(a, upper ? fmt("#%02X%02X%02X%02X", c.r, c.g, c.b, c.a)
                               : fmt("#%02x%02x%02x%02x", c.r, c.g, c.b, c.a));
    }
    return StrDup(a, upper ? fmt("#%02X%02X%02X", c.r, c.g, c.b)
                           : fmt("#%02x%02x%02x", c.r, c.g, c.b));
}

struct RuntimeStyleState {
    RuntimeStyle style = {};
};

const RuntimeStyle& RuntimeStyleNow(const App* app) {
    static const RuntimeStyle fallback = {};
    RuntimeStyleState* state = AppGlobalEnsure<RuntimeStyleState>((App*)app);
    return state ? state->style : fallback;
}

void RuntimeStyleInstall(App* app, const RuntimeStyle& style) {
    RuntimeStyleState* state = AppGlobalEnsure<RuntimeStyleState>(app);
    if (state) {
        state->style = style;
    }
}

// ─── element builders ─────────────────────────────────────────────────────

static El* NewEl(Arena* a, ElKind k) {
    El* e = ArenaNew<El>(a);
    e->arena = a;
    e->kind = k;
    return e;
}

El* Div(Arena* a, const char* file, int line, int column) {
    El* e = NewEl(a, ElKind::Div);
#ifndef NDEBUG
    e->sourceFile = file;
    e->sourceLine = line;
    e->sourceColumn = column;
#else
    (void)file;
    (void)line;
    (void)column;
#endif
    return e;
}

namespace {
struct ElementIdRec {
    const char* s = nullptr;
    int kind = 0;
    int nameLen = 0;
};
// Only a debug build fills it, and a frame's worth at most: a run with no
// frames (a test building trees) starts over once it holds this many.
Vec<ElementIdRec> gElementIds;
#ifndef NDEBUG
const int kElementIdCap = 8192;
#endif
} // namespace

static void ElementIdRemember(Str id, int kind, int nameLen) {
#ifndef NDEBUG
    if (len(gElementIds) >= kElementIdCap) {
        VecClear(gElementIds);
    }
    ElementIdRec rec;
    rec.s = id.s;
    rec.kind = kind;
    rec.nameLen = nameLen;
    VecAppend(gElementIds, rec);
#else
    (void)id;
    (void)kind;
    (void)nameLen;
#endif
}

Str ElementIdNamed(Arena* a, Str name, uint64_t ix) {
    Str id = StrDup(a, fmt("%s-%llu", name, (unsigned long long)ix));
    ElementIdRemember(id, 2, len(name));
    return id;
}

Str ElementIdInteger(Arena* a, uint64_t ix) {
    Str id = StrDup(a, fmt("%llu", (unsigned long long)ix));
    ElementIdRemember(id, 1, 0);
    return id;
}

int ElementIdKindOf(Str id, int* nameLen) {
    for (int i = len(gElementIds) - 1; id.s && i >= 0; i--) {
        if (gElementIds[i].s == id.s) {
            if (nameLen) {
                *nameLen = gElementIds[i].nameLen;
            }
            return gElementIds[i].kind;
        }
    }
    return 0;
}

void ElementIdFrameBegin() {
    VecClear(gElementIds);
}

Str DebugSourceMessage(Arena* a, Str cwd, const char* file, int line,
                       int column) {
    Str f = Str(file ? file : "");
    bool absolute = len(f) > 0 && (f.s[0] == '/' || f.s[0] == '\\' ||
                                   (len(f) > 1 && f.s[1] == ':'));
    if (absolute || len(cwd) == 0) {
        return StrDup(
            a, fmt("This element was created at:\n%s:%d:%d", f, line, column));
    }
    return StrDup(a, fmt("This element was created at:\n%s/%s:%d:%d", cwd, f,
                         line, column));
}

El* TextEl(Arena* a, Str s) {
    El* e = NewEl(a, ElKind::Text);
    e->text = s;
    return e;
}

El* IconEl(Arena* a, IconName name) {
    El* e = NewEl(a, ElKind::Icon);
    e->icon = name;
    e->iconPath = IconNamePath(name);
    e->style.flexShrink = 0;
    return e;
}

El* IconEl(Arena* a, IconName name, float size) {
    El* e = IconEl(a, name);
    e->style.width = size;
    e->style.height = size;
    return e;
}

// Private, the way IconResolver is: the public surface is the setter and
// the lookup. One hook per App, replaced wholesale by the next set.
struct IconPathHook {
    IconPathResolveFn fn = nullptr;
    void* user = nullptr;
};

void IconPathResolverSet(App* app, IconPathResolveFn fn, void* user) {
    if (!app) {
        return;
    }
    IconPathHook* hook = AppGlobalEnsure<IconPathHook>(app);
    hook->fn = fn;
    hook->user = user;
}

Str IconPathResolve(Str path, const App* app, Arena* a) {
    if (!path.s || len(path) == 0 || !app) {
        return path;
    }
    IconPathHook* hook = AppGlobalGet<IconPathHook>(app);
    if (!hook || !hook->fn) {
        return path;
    }
    Str out = {};
    if (!hook->fn(path, app, hook->user, &out)) {
        return path;
    }
    if (!a) {
        return out;
    }
    return out.s ? StrDup(a, out) : Str{};
}

El* ImageEl(Arena* a, Str src, Str alt) {
    return ImageEl(a, ImageSource::FromResource(src), alt);
}

El* ImageEl(Arena* a, ImageSource source, Str alt) {
    El* e = NewEl(a, ElKind::Image);
    e->imageSource = source;
    e->text = alt;
    e->style.flexShrink = 0;
    return e;
}

ImageSource ImageSource::FromResource(Str resource) {
    ImageSource source;
    source.kind = ImageSourceKind::Resource;
    source.resource = resource;
    return source;
}

ImageSource ImageSource::FromRender(RenderImage* image) {
    ImageSource source;
    source.kind = ImageSourceKind::Render;
    source.render = image;
    return source;
}

ImageSource ImageSource::FromImage(const uint8_t* bytes, int len, uint64_t id) {
    ImageSource source;
    source.kind = ImageSourceKind::Image;
    source.bytes = bytes;
    source.bytesLen = len;
    source.imageId = id;
    return source;
}

ImageSource ImageSource::FromCustom(ImageSourceLoader loader, void* user) {
    ImageSource source;
    source.kind = ImageSourceKind::Custom;
    source.loader = loader;
    source.user = user;
    return source;
}

Bounds ObjectFitBounds(ObjectFit fit, Bounds bounds, Size imageSize) {
    if (bounds.w <= 0 || bounds.h <= 0 || imageSize.w <= 0 ||
        imageSize.h <= 0) {
        return {};
    }
    if (fit == ObjectFit::Fill) {
        return bounds;
    }
    float sx = bounds.w / imageSize.w;
    float sy = bounds.h / imageSize.h;
    float scale = 1.f;
    if (fit == ObjectFit::Cover) {
        scale = sx > sy ? sx : sy;
    } else if (fit == ObjectFit::Contain) {
        scale = sx < sy ? sx : sy;
    } else if (fit == ObjectFit::ScaleDown) {
        scale = sx < sy ? sx : sy;
        if (scale > 1.f) {
            scale = 1.f;
        }
    }
    float w = imageSize.w * scale;
    float h = imageSize.h * scale;
    return {bounds.x + (bounds.w - w) * 0.5f, bounds.y + (bounds.h - h) * 0.5f,
            w, h};
}

El* ButtonEl(Arena* a, int clickId, Str label, BtnKind kind) {
    return ButtonSmall(a, clickId, label, kind, false);
}

El* ButtonSmall(Arena* a, int clickId, Str label, BtnKind kind, bool selected) {
    // Legacy arena-only helper: without an App it uses the runtime's neutral
    // light defaults. The component Button has the full active palette.
    const RuntimeStyle& th = RuntimeStyleNow(nullptr);
    El* b = Div(a)
                ->ItemsCenter()
                ->JustifyCenter()
                ->Radius(th.radius)
                ->Click(clickId)
                ->FocusId(clickId)
                ->FocusRing(true);
    if (kind == BtnKind::Primary) {
        b->PadX(16)
            ->PadY(8)
            ->Bg(th.legacyPrimary)
            ->HoverBg(th.legacyPrimaryHover);
        b->Child(TextEl(a, label)->Font(14)->Fg(th.legacyPrimaryForeground));
    } else if (kind == BtnKind::Outline) {
        b->PadX(16)->PadY(8)->Border(1, th.border)->HoverBg(th.legacyMuted);
        b->Child(TextEl(a, label)->Font(14)->Fg(th.foreground));
    } else {
        b->PadX(12)
            ->PadY(6)
            ->Bg(selected ? th.legacySecondaryActive : th.legacySecondary)
            ->HoverBg(th.legacySecondaryHover);
        b->Child(TextEl(a, label)
                     ->Font(selected ? 13.f : 14.f)
                     ->Fg(th.legacySecondaryForeground));
    }
    return b;
}

El* ProgressEl(Arena* a, float value01to100, float barW, float barH) {
    El* e = NewEl(a, ElKind::Progress);
    e->progress = value01to100;
    e->progress = ClampF(e->progress, 0, 100);
    e->style.width = barW;
    e->style.height = barH;
    e->style.flexShrink = 0;
    e->style.radius = barH * 0.5f;
    return e;
}

El* CanvasEl(Arena* a, CanvasPaintFn paint, void* data) {
    El* e = NewEl(a, ElKind::Canvas);
    ElCanvas* canvas = ArenaNew<ElCanvas>(a);
    canvas->paint = paint;
    canvas->data = data;
    e->canvas = ArenaPtrOf(a, canvas);
    return e;
}

void* CanvasData(const El* e, CanvasPaintFn paint) {
    if (!e || !paint || e->kind != ElKind::Canvas) {
        return nullptr;
    }
    const ElCanvas* canvas = ArenaPtrGet(e->arena, e->canvas);
    return canvas && canvas->paint == paint ? canvas->data : nullptr;
}

// The flex model is on for a box that says so, and for one that sets an
// alignment, a justification or a gap. Rust does not do the second half —
// `div().items_center()` there is a block container with a property that does
// nothing — but Rust callers write `h_flex()` when they mean a row, and this
// tree's callers wrote the alignment because until now every box was a flex
// container. Reading the intent from the alignment keeps those calls meaning
// what the person who wrote them saw, and leaves a bare `Div()` as the block
// container `div()` is.
El* El::Flex() {
    style.display = Display::Flex;
    return this;
}
El* El::FlexRow() {
    style.display = Display::Flex;
    style.dir = FlexDir::Row;
    return this;
}
El* El::FlexCol() {
    style.display = Display::Flex;
    style.dir = FlexDir::Col;
    return this;
}
El* El::FlexRowReverse() {
    style.display = Display::Flex;
    style.dir = FlexDir::RowReverse;
    return this;
}
El* El::FlexColReverse() {
    style.display = Display::Flex;
    style.dir = FlexDir::ColReverse;
    return this;
}
El* El::FlexWrap() {
    style.display = Display::Flex;
    style.flexWrap = true;
    return this;
}
El* El::Grow(float g) {
    style.flexGrow = g;
    return this;
}
El* El::Shrink0() {
    style.flexShrink = 0;
    return this;
}
El* El::Flex1() {
    style.flexGrow = 1;
    style.flexShrink = 1;
    style.flexBasis = 0;
    style.flexBasisPercent = false;
    return this;
}
El* El::Flex1Rel() {
    style.flexGrow = 1;
    style.flexShrink = 1;
    style.flexBasis = 0;
    style.flexBasisFrac = 0;
    style.flexBasisPercent = true;
    return this;
}
El* El::FlexAuto() {
    style.flexGrow = 1;
    style.flexShrink = 1;
    style.flexBasis = kAuto;
    style.flexBasisFrac = 0;
    style.flexBasisPercent = false;
    return this;
}
El* El::FlexNone() {
    style.flexGrow = 0;
    style.flexShrink = 0;
    style.flexBasis = kAuto;
    style.flexBasisFrac = 0;
    style.flexBasisPercent = false;
    return this;
}
El* El::Basis(float v) {
    style.flexBasis = v;
    style.flexBasisPercent = false;
    return this;
}
El* El::BasisFrac(float f) {
    style.flexBasisFrac = f;
    return this;
}
El* El::Shrink(float f) {
    style.flexShrink = f;
    return this;
}
El* El::W(float v) {
    style.width = v;
    return this;
}
El* El::WFrac(float f) {
    style.widthFrac = f;
    return this;
}
El* El::H(float v) {
    style.height = v;
    style.relLengths &= (uint16_t)~kRelTextLineH;
    return this;
}
El* El::HTextLine() {
    style.relLengths |= kRelTextLineH;
    return this;
}
El* El::SizeFull() {
    style.width = kFill;
    H(kFill);
    style.flexGrow = 1;
    return this;
}
El* El::MinH(float v) {
    style.minH = v;
    style.relLengths &= (uint16_t)~kRelMinH;
    return this;
}
El* El::MinW(float v) {
    style.minW = v;
    style.relLengths &= (uint16_t)~kRelMinW;
    return this;
}
El* El::MaxW(float v) {
    style.maxW = v;
    return this;
}
El* El::MaxWFrac(float f) {
    style.maxWFrac = f;
    return this;
}
El* El::Aspect(float ratio) {
    style.aspect = ratio;
    return this;
}
El* El::MaxH(float v) {
    style.maxH = v;
    style.relLengths &= (uint16_t)~kRelMaxH;
    return this;
}
El* El::Gap(float v) {
    style.display = Display::Flex;
    style.gapX = v;
    style.gapY = v;
    style.relLengths &= (uint16_t)~kRelGap;
    return this;
}
El* El::GapX(float v) {
    style.display = Display::Flex;
    style.gapX = v;
    style.relLengths &= (uint16_t)~kRelGapX;
    return this;
}
El* El::GapY(float v) {
    style.display = Display::Flex;
    style.gapY = v;
    style.relLengths &= (uint16_t)~kRelGapY;
    return this;
}
El* El::Pad(float v) {
    style.pad = {v, v, v, v};
    style.relLengths &= (uint16_t)~kRelPad;
    return this;
}
El* El::PadX(float v) {
    style.pad.left = style.pad.right = v;
    style.relLengths &= (uint16_t)~(kRelPadL | kRelPadR);
    return this;
}
El* El::PadY(float v) {
    style.pad.top = style.pad.bottom = v;
    style.relLengths &= (uint16_t)~(kRelPadT | kRelPadB);
    return this;
}
El* El::PadL(float v) {
    style.pad.left = v;
    style.relLengths &= (uint16_t)~kRelPadL;
    return this;
}
El* El::PadR(float v) {
    style.pad.right = v;
    style.relLengths &= (uint16_t)~kRelPadR;
    return this;
}
El* El::PadT(float v) {
    style.pad.top = v;
    style.relLengths &= (uint16_t)~kRelPadT;
    return this;
}
El* El::PadB(float v) {
    style.pad.bottom = v;
    style.relLengths &= (uint16_t)~kRelPadB;
    return this;
}
El* El::Margin(float v) {
    style.margin = {v, v, v, v};
    style.relLengths &= (uint16_t)~kRelMargin;
    style.marginAuto = 0;
    return this;
}
El* El::MarginX(float v) {
    style.margin.left = style.margin.right = v;
    style.relLengths &= (uint16_t)~(kRelMarginL | kRelMarginR);
    style.marginAuto &= (uint8_t)~(kMarginAutoL | kMarginAutoR);
    return this;
}
El* El::MarginY(float v) {
    style.margin.top = style.margin.bottom = v;
    style.relLengths &= (uint16_t)~(kRelMarginT | kRelMarginB);
    style.marginAuto &= (uint8_t)~(kMarginAutoT | kMarginAutoB);
    return this;
}
El* El::MarginL(float v) {
    style.margin.left = v;
    style.relLengths &= (uint16_t)~kRelMarginL;
    style.marginAuto &= (uint8_t)~kMarginAutoL;
    return this;
}
El* El::MarginR(float v) {
    style.margin.right = v;
    style.relLengths &= (uint16_t)~kRelMarginR;
    style.marginAuto &= (uint8_t)~kMarginAutoR;
    return this;
}
El* El::MarginT(float v) {
    style.margin.top = v;
    style.relLengths &= (uint16_t)~kRelMarginT;
    style.marginAuto &= (uint8_t)~kMarginAutoT;
    return this;
}
El* El::MarginB(float v) {
    style.margin.bottom = v;
    style.relLengths &= (uint16_t)~kRelMarginB;
    style.marginAuto &= (uint8_t)~kMarginAutoB;
    return this;
}
El* El::MlAuto() {
    style.margin.left = 0;
    style.marginAuto |= kMarginAutoL;
    style.relLengths &= (uint16_t)~kRelMarginL;
    return this;
}
El* El::ItemsCenter() {
    style.display = Display::Flex;
    style.align = FlexAlign::Center;
    return this;
}
El* El::ItemsStart() {
    style.display = Display::Flex;
    style.align = FlexAlign::Start;
    return this;
}
El* El::ItemsEnd() {
    style.display = Display::Flex;
    style.align = FlexAlign::End;
    return this;
}
El* El::ItemsStretch() {
    style.display = Display::Flex;
    style.align = FlexAlign::Stretch;
    return this;
}
El* El::SelfStart() {
    style.alignSelf = FlexAlign::Start;
    style.hasAlignSelf = true;
    return this;
}
El* El::SelfEnd() {
    style.alignSelf = FlexAlign::End;
    style.hasAlignSelf = true;
    return this;
}
El* El::SelfCenter() {
    style.alignSelf = FlexAlign::Center;
    style.hasAlignSelf = true;
    return this;
}
El* El::JustifyBetween() {
    style.display = Display::Flex;
    style.justify = Justify::SpaceBetween;
    return this;
}
El* El::JustifyAround() {
    style.display = Display::Flex;
    style.justify = Justify::SpaceAround;
    return this;
}
El* El::JustifyCenter() {
    style.display = Display::Flex;
    style.justify = Justify::Center;
    return this;
}
El* El::JustifyEnd() {
    style.display = Display::Flex;
    style.justify = Justify::End;
    return this;
}
El* El::JustifyStart() {
    style.display = Display::Flex;
    style.justify = Justify::Start;
    return this;
}
El* El::JustifyFlexStart() {
    style.display = Display::Flex;
    style.justify = Justify::FlexStart;
    return this;
}
El* El::JustifyFlexEnd() {
    style.display = Display::Flex;
    style.justify = Justify::FlexEnd;
    return this;
}
El* El::Bg(Background c) {
    style.bg = c;
    style.hasBg = true;
    return this;
}
El* El::Border(float width, Rgba c) {
    style.border = width;
    style.borderColor = c;
    return this;
}
El* El::BorderT(float width, Rgba c) {
    style.borderT = width;
    style.borderColor = c;
    return this;
}
El* El::BorderB(float width, Rgba c) {
    style.borderB = width;
    style.borderColor = c;
    return this;
}
El* El::BorderL(float width, Rgba c) {
    style.borderL = width;
    style.borderColor = c;
    return this;
}
El* El::BorderR(float width, Rgba c) {
    style.borderR = width;
    style.borderColor = c;
    return this;
}
El* El::Shadows(const BoxShadow* values, int count) {
    style.shadows = nullptr;
    style.shadowCount = 0;
    if (!values || count <= 0 || !arena ||
        count > 0x7fffffff / (int)sizeof(BoxShadow)) {
        return this;
    }
    BoxShadow* copy = (BoxShadow*)Alloc(arena, count * (int)sizeof(BoxShadow));
    if (!copy) {
        return this;
    }
    memcpy(copy, values, (size_t)count * sizeof(BoxShadow));
    style.shadows = copy;
    style.shadowCount = count;
    return this;
}
El* El::DashArray(float on, float off) {
    style.dashOn = on;
    style.dashOff = off;
    return this;
}
El* El::Radius(float r) {
    style.radius = r;
    return this;
}
El* El::Corners(float tl, float tr, float br, float bl) {
    style.corners = {tl, tr, br, bl};
    style.hasCorners = true;
    // `radius` stays what the uniform case reads, so anything that only knows
    // about one number — the focus ring's own corners — still lands near it.
    style.radius = tl > tr ? tl : tr;
    return this;
}
El* El::Fg(Rgba c) {
    style.color = c;
    style.hasColor = true;
    return this;
}
El* El::Font(float px) {
    style.fontSize = px;
    return this;
}
El* El::LineHeight(float mult) {
    style.lineHeight = mult;
    return this;
}
El* El::TextAlignment(TextAlign align) {
    style.textAlign = (uint8_t)((uint8_t)align + 1);
    return this;
}
El* El::FontFeatures(gpui::FontFeatures features) {
    style.fontFeatures = (uint8_t)((uint8_t)features + 1);
    return this;
}
El* El::Truncate() {
    style.truncate = true;
    return this;
}
El* El::ClipY() {
    style.overflowY = Overflow::Hidden;
    return this;
}
El* El::ScrollY(float off) {
    style.overflowY = Overflow::Scroll;
    scrollY = off;
    return this;
}
El* El::ScrollX(float off) {
    style.overflowX = Overflow::Scroll;
    scrollX = off;
    return this;
}
El* El::PaintOffset(float dx, float dy) {
    paintDx = dx;
    paintDy = dy;
    return this;
}
El* El::ClipX() {
    style.overflowX = Overflow::Hidden;
    return this;
}
// The bar an element shows: its own when it named one, the theme's default
// otherwise.
static ScrollbarMode ElScrollMode(const El* e, const App* app) {
    return e->scrollModeSet ? e->scrollMode
                            : RuntimeStyleNow(app).scrollbarMode;
}

// The thumb's colour: `thumb_hover` under the pointer or in a drag, `thumb`
// otherwise, faded by however far through the Scrolling fade the bar is.
static Background ScrollbarThumbBg(const RuntimeStyle& th, bool hot,
                                   float alpha) {
    Background c = hot ? th.scrollbarThumbHover : th.scrollbarThumb;
    return alpha >= 1.f ? c : BackgroundOpacity(c, alpha);
}

enum class ScrollbarPaintState : uint8_t {
    Normal,
    HoverBar,
    HoverThumb,
    Active,
};

static Background ScrollbarThumbBg(const El* e, const RuntimeStyle& th,
                                   ScrollbarPaintState state, float alpha) {
    if (!e->scrollThemeSet) {
        return ScrollbarThumbBg(th,
                                state == ScrollbarPaintState::HoverThumb ||
                                    state == ScrollbarPaintState::Active,
                                alpha);
    }
    Background c =
        state == ScrollbarPaintState::Active
            ? e->scrollThumbActive
            : (state == ScrollbarPaintState::HoverThumb ? e->scrollThumbHover
                                                        : e->scrollThumb);
    return alpha >= 1.f ? c : BackgroundOpacity(c, alpha);
}

// The track behind it — `scrollbar.background`, which both default themes
// leave transparent.
static Background ScrollbarBarBg(const RuntimeStyle& th, float alpha) {
    Background c = th.scrollbarTrack;
    return alpha >= 1.f ? c : BackgroundOpacity(c, alpha);
}

static Background ScrollbarBarBg(const El* e, const RuntimeStyle& th,
                                 ScrollbarPaintState state, float alpha) {
    if (!e->scrollThemeSet) {
        return ScrollbarBarBg(th, alpha);
    }
    Background c =
        state == ScrollbarPaintState::Active ||
                state == ScrollbarPaintState::HoverThumb
            ? e->scrollTrackActive
            : (state == ScrollbarPaintState::HoverBar ? e->scrollTrackHover
                                                      : e->scrollTrack);
    return alpha >= 1.f ? c : BackgroundOpacity(c, alpha);
}

// clamp_thumb_radius: the theme's radius, never more than half the thumb.
static float ThumbRadius(const RuntimeStyle& th, float thumbW) {
    float r = th.radius;
    return r > thumbW * 0.5f ? thumbW * 0.5f : r;
}

static float ThumbRadius(const El* e, const RuntimeStyle& th,
                         ScrollbarPaintState state, float thumbW,
                         float thumbLength) {
    if (!e->scrollThemeSet) {
        float r = ThumbRadius(th, thumbW);
        return r > thumbLength * .5f ? thumbLength * .5f : r;
    }
    float r = state == ScrollbarPaintState::Active
                  ? e->scrollThumbActiveRadius
                  : (state == ScrollbarPaintState::HoverThumb
                         ? e->scrollThumbHoverRadius
                         : e->scrollThumbRadius);
    float max = thumbW < thumbLength ? thumbW * .5f : thumbLength * .5f;
    return r > max ? max : r;
}

static float ScrollbarTrackWidth(const El* e) {
    return e->scrollThemeSet ? e->scrollTrackWidth : kScrollbarBandW;
}

static float ScrollbarThumbWidth(const El* e, ScrollbarPaintState state) {
    if (!e->scrollThemeSet) {
        return state == ScrollbarPaintState::HoverThumb ||
                       state == ScrollbarPaintState::Active
                   ? kScrollbarThumbActiveW
                   : kScrollbarThumbW;
    }
    return state == ScrollbarPaintState::Active
               ? e->scrollThumbActiveWidth
               : (state == ScrollbarPaintState::HoverThumb
                      ? e->scrollThumbHoverWidth
                      : e->scrollThumbWidth);
}

static float ScrollbarThumbInset(const El* e, ScrollbarPaintState state) {
    if (!e->scrollThemeSet) return kScrollbarThumbMargin;
    return state == ScrollbarPaintState::Active
               ? e->scrollThumbActiveInset
               : (state == ScrollbarPaintState::HoverThumb
                      ? e->scrollThumbHoverInset
                      : e->scrollThumbInset);
}

static Edges EditorHorizontalScrollbarInsets(const El* e) {
    InputState* s = e->input;
    if (!s || s->gutterLaneW <= 0) {
        return {};
    }
    if (s->gutterSide == Side::Right) {
        return Edges::New(
            0, std::min(e->w, e->style.pad.right + s->gutterLaneW), 0, 0);
    }
    return Edges::New(ScrollbarIsLeft(s->scrollbarPlacement)
                          ? 0.f
                          : std::min(e->w, e->style.pad.left + s->gutterLaneW),
                      0, 0, 0);
}

static float ScrollbarThumbMinLength(const El* e, ScrollbarPaintState state) {
    if (!e->scrollThemeSet) return 48.f;
    return state == ScrollbarPaintState::Active
               ? e->scrollThumbActiveMinLength
               : (state == ScrollbarPaintState::HoverThumb
                      ? e->scrollThumbHoverMinLength
                      : e->scrollThumbMinLength);
}

// Which of the four styles one axis's bar paints in: Active while that axis is
// being dragged, HoverThumb with the pointer on the resting thumb, HoverBar
// with it elsewhere on the bar. origin/length/viewport/content/marginEnd/
// scroll lay the thumb out along the axis; crossDistance is the pointer's
// distance from the outer edge, alongPointer the pointer along the track.
static ScrollbarPaintState ScrollbarAxisPaintState(
    const El* e, float origin, float length, float viewport, float content,
    float scroll, bool onBar, float crossDistance, float alongPointer,
    bool axisDragging) {
    if (axisDragging) {
        return ScrollbarPaintState::Active;
    }
    float normalInset = ScrollbarThumbInset(e, ScrollbarPaintState::Normal);
    ScrollbarThumbGeometry normal = ScrollbarGeometry(
        origin, length, viewport, content, 0, normalInset,
        ScrollbarThumbMinLength(e, ScrollbarPaintState::Normal));
    float normalStart = normal.Start(scroll);
    bool pointerOnThumb = onBar && crossDistance >= normalInset &&
                          alongPointer >= normalStart &&
                          alongPointer < normalStart + normal.length;
    if (pointerOnThumb) {
        return ScrollbarPaintState::HoverThumb;
    }
    return onBar ? ScrollbarPaintState::HoverBar : ScrollbarPaintState::Normal;
}

// ─── the scrollbar's motion — crates/base/src/scrollbar.rs ───────────────
//
// A scrollbar appears and disappears rather than blinking: it fades in over
// `enter` with its position eased, holds for `idle`, and slides and fades out
// over `exit`. An interruption reverses from wherever it had got to, and the
// leg is shortened by the distance left to cover so it keeps its speed. The
// layout, the band and the press geometry never move — only what is painted.
//
// Rust keeps this in the scrollbar element's own keyed state; the tree here is
// rebuilt every frame, so it lives beside the tree and is found again by
// `El::ScrollId`. One entry per scroll area that has ever been drawn — a
// gallery has a handful — and they are dropped with the app.

// `ScalarTransition<T>`: a value on its way from `from` to `target`.
struct ScalarTransition {
    float from = 0;
    float target = 0;
    double startedAt = 0;
    float duration = 0;
};

// The two easings scrollbar.rs imports from `animation`. They are written out
// rather than reached for, because src/base sits above this file.
static float ScrollEaseOutCubic(float t) {
    float u = 1.f - t;
    return 1.f - u * u * u;
}

static float ScrollEaseInCubic(float t) {
    return t * t * t;
}

enum class ScrollCurve : uint8_t {
    Linear,
    InCubic,
    OutCubic
};

static float TransitionSample(const ScalarTransition& tr, double now,
                              ScrollCurve curve, bool* running) {
    if (tr.from == tr.target || tr.duration <= 0) {
        return tr.target;
    }
    float linear = (float)((now - tr.startedAt) / (double)tr.duration);
    if (linear >= 1.f) {
        return tr.target;
    }
    if (linear < 0) {
        linear = 0;
    }
    float f = linear;
    if (curve == ScrollCurve::InCubic) {
        f = ScrollEaseInCubic(linear);
    } else if (curve == ScrollCurve::OutCubic) {
        f = ScrollEaseOutCubic(linear);
    }
    if (running) {
        *running = true;
    }
    return tr.from + (tr.target - tr.from) * f;
}

static void TransitionStart(ScalarTransition* tr, float from, float target,
                            float duration, double now) {
    tr->from = from;
    tr->target = target;
    tr->startedAt = now;
    tr->duration = duration;
}

static void TransitionSettle(ScalarTransition* tr, float target, double now) {
    TransitionStart(tr, target, target, 0, now);
}

struct ScrollFade {
    int id = 0;
    // The window's frameSeq when this bar was last painted or asked about.
    uint64_t frame = 0;
    float y = 0;
    float x = 0;
    // user_scrolled: a wheel or touch scroll, or a press on the track,
    // reached the bar since the last paint, so the next change of the offset
    // is the user's.
    bool userScrolled = false;
    // last_scroll_time: TimeNow() when the user last moved the offset, or
    // when the pointer last held the bar up. Unset until something scrolls,
    // which is what keeps a page from flashing every bar on it as it opens.
    double at = 0;
    bool hasLast = false;
    // VisibilityAnimation: what is drawn, and where it is drawn from.
    ScalarTransition opacity;
    ScalarTransition position;
    ScrollbarEntrance entrance = ScrollbarEntrance::Fade;
    // WidthAnimation, one per axis: the thumb growing to its hovered width
    // and settling back.
    ScalarTransition widthY;
    ScalarTransition widthX;
    bool widthYSet = false;
    bool widthXSet = false;
};

// A bar no frame has asked about for this many frames is gone; the same
// retention the virtual-row layout caches use.
static constexpr uint64_t kScrollFadeKeepFrames = 240;

static ScrollFade* ScrollFadeFor(Window* win, int id, float y, float x) {
    if (!win) {
        // Nothing to remember it in: a fresh state each time.
        static ScrollFade scratch;
        scratch = ScrollFade();
        scratch.id = id;
        scratch.y = y;
        scratch.x = x;
        return &scratch;
    }
    if (!win->scrollFades) {
        win->scrollFades = new Vec<ScrollFade>();
    }
    Vec<ScrollFade>& fades = *win->scrollFades;
    for (int i = 0; i < len(fades); i++) {
        if (fades[i].id == id) {
            fades[i].frame = win->frameSeq;
            return &fades[i];
        }
    }
    ScrollFade f;
    f.id = id;
    f.y = y;
    f.x = x;
    f.frame = win->frameSeq;
    VecAppend(fades, f);
    return &fades[len(fades) - 1];
}

void WindowScrollNoteUser(Window* win, int id) {
    if (!win || !win->scrollFades || id == 0) {
        return;
    }
    Vec<ScrollFade>& fades = *win->scrollFades;
    for (int i = 0; i < len(fades); i++) {
        if (fades[i].id == id) {
            fades[i].userScrolled = true;
            return;
        }
    }
}

void WindowScrollFadeSweep(Window* win) {
    if (!win || !win->scrollFades) {
        return;
    }
    Vec<ScrollFade>& fades = *win->scrollFades;
    int keep = 0;
    for (int i = 0; i < len(fades); i++) {
        if (fades[i].frame + kScrollFadeKeepFrames >= win->frameSeq) {
            fades[keep++] = fades[i];
        }
    }
    fades.len = keep;
}

void WindowScrollFadeFree(Window* win) {
    if (!win || !win->scrollFades) {
        return;
    }
    VecReset(*win->scrollFades);
    delete win->scrollFades;
    win->scrollFades = nullptr;
}

static void ReduceScrollbarMotion(ScrollbarMotion* motion) {
    motion->enter = 0;
    motion->exit = 0;
    motion->expand = 0;
}

ScrollbarMotion ScrollbarMotionFor(ScrollbarMode mode, bool reduced, float fast,
                                   float normal) {
    ScrollbarMotion m;
    // SCROLLBAR_IDLE: not motion, so no token names it.
    m.idle = 2.f;
    m.enter = fast;
    m.exit = normal;
    m.expand = normal;
    // `with_thumb_hover_entrance`: hover mode slides, the other two fade.
    m.thumbHoverEntrance = mode == ScrollbarMode::Hover
                               ? ScrollbarEntrance::SlideAndFade
                               : ScrollbarEntrance::Fade;
    if (reduced) {
        ReduceScrollbarMotion(&m);
    }
    return m;
}

ScrollbarMotion ScrollbarMotionFor(ScrollbarMode mode) {
    return ScrollbarMotionFor(mode, MotionReduced());
}

// `VisibilityAnimation::sample`. Entering, the opacity is linear and the
// position eases out; leaving, both ease in.
static ScrollbarVisibility VisibilitySample(const ScrollFade* f, double now) {
    ScrollbarVisibility out;
    bool entering = f->opacity.target > f->opacity.from ||
                    f->position.target > f->position.from;
    out.opacity = TransitionSample(
        f->opacity, now, entering ? ScrollCurve::Linear : ScrollCurve::InCubic,
        &out.running);
    out.position = TransitionSample(
        f->position, now,
        entering ? ScrollCurve::OutCubic : ScrollCurve::InCubic, &out.running);
    return out;
}

// `VisibilityAnimation::set_visible`: reverse or start a leg toward `visible`.
// The leg runs for `enter` or `exit` scaled by the distance still to cover, so
// an interrupted transition keeps its speed instead of restarting.
static void VisibilitySetVisible(ScrollFade* f, bool visible,
                                 ScrollbarEntrance entrance, float enter,
                                 float exit, double now) {
    float target = visible ? 1.f : 0.f;
    float full = visible ? enter : exit;
    if (full <= 0) {
        TransitionSettle(&f->opacity, target, now);
        TransitionSettle(&f->position, target, now);
        f->entrance = entrance;
        return;
    }
    if (f->opacity.target == target && f->position.target == target &&
        f->entrance == entrance) {
        return;
    }
    ScrollbarVisibility s = VisibilitySample(f, now);
    // A fade entrance starts where a fade ends: fully in place, so only the
    // opacity moves.
    float fromPosition =
        (visible && entrance == ScrollbarEntrance::Fade) ? 1.f : s.position;
    float d1 = target - s.opacity;
    float d2 = target - fromPosition;
    d1 = d1 < 0 ? -d1 : d1;
    d2 = d2 < 0 ? -d2 : d2;
    float distance = d1 > d2 ? d1 : d2;
    float duration = full * distance;
    TransitionStart(&f->opacity, s.opacity, target, duration, now);
    TransitionStart(&f->position, fromPosition, target, duration, now);
    f->entrance = entrance;
}

void ScrollbarVisibilitySet(Window* win, int scrollId, bool visible,
                            ScrollbarEntrance entrance, float enter, float exit,
                            double now) {
    ScrollFade* f = ScrollFadeFor(win, scrollId, 0, 0);
    VisibilitySetVisible(f, visible, entrance, enter, exit, now);
}

ScrollbarVisibility ScrollbarVisibilityAt(Window* win, int scrollId,
                                          double now) {
    return VisibilitySample(ScrollFadeFor(win, scrollId, 0, 0), now);
}

float ScrollbarSlideOffset(float trackWidth, float position) {
    float p = position < 0 ? 0 : (position > 1 ? 1 : position);
    return trackWidth * (1.f - p);
}

// `WidthAnimation::set_target`, which eases out toward the width the state
// asks for. The first frame settles rather than animating, so a bar does not
// grow out of nothing the first time it is drawn.
static float WidthTarget(ScalarTransition* tr, bool* initialized, float target,
                         float duration, double now, bool* running) {
    if (duration <= 0 || !*initialized) {
        TransitionSettle(tr, target, now);
        *initialized = true;
    } else if (tr->target != target) {
        float from = TransitionSample(*tr, now, ScrollCurve::OutCubic, nullptr);
        TransitionStart(tr, from, target, duration, now);
    }
    return TransitionSample(*tr, now, ScrollCurve::OutCubic, running);
}

// `wants_visible`: an always-on bar, a drag, a hover in hover mode, or a
// scroll inside the idle hold.
static bool ScrollbarWantsVisible(ScrollbarMode mode, bool hovered,
                                  bool dragging, const ScrollFade* f,
                                  float idle, double now) {
    if (mode == ScrollbarMode::Always || dragging) {
        return true;
    }
    if (mode == ScrollbarMode::Hover && hovered) {
        return true;
    }
    return f->hasLast && (now - f->at) < (double)idle;
}

// `hover_keeps_visible`: the pointer holds a bar up in hover mode, and in
// scrolling mode only while it is already up.
static bool ScrollbarHoverKeepsVisible(ScrollbarMode mode, bool hovered,
                                       bool visible) {
    if (!hovered) {
        return false;
    }
    return mode == ScrollbarMode::Hover ||
           (mode == ScrollbarMode::Scrolling && visible);
}

// ─── the inspector's live style overrides ────────────────────────────────

struct StyleOverride {
    int clickId = 0;
    uint32_t fields = 0;
    Style style = {};
};

static Vec<StyleOverride> gStyleOverrides;

void StyleOverrideSet(int clickId, uint32_t fields, const Style& style) {
    if (clickId == 0) {
        return;
    }
    if (fields == 0) {
        StyleOverrideClear(clickId);
        return;
    }
    for (int i = 0; i < len(gStyleOverrides); i++) {
        if (gStyleOverrides[i].clickId == clickId) {
            gStyleOverrides[i].fields = fields;
            gStyleOverrides[i].style = style;
            return;
        }
    }
    StyleOverride o;
    o.clickId = clickId;
    o.fields = fields;
    o.style = style;
    VecAppend(gStyleOverrides, o);
}

void StyleOverrideClear(int clickId) {
    for (int i = 0; i < len(gStyleOverrides); i++) {
        if (gStyleOverrides[i].clickId == clickId) {
            for (int j = i + 1; j < len(gStyleOverrides); j++) {
                gStyleOverrides[j - 1] = gStyleOverrides[j];
            }
            gStyleOverrides.len--;
            return;
        }
    }
}

void StyleOverrideClearAll() {
    VecReset(gStyleOverrides);
}

void StyleApplyFields(Style* into, const Style& over, uint32_t fields) {
    if (!into || fields == 0) {
        return;
    }
    if (fields & StyleFieldBg) {
        into->bg = over.bg;
        into->hasBg = true;
    }
    if (fields & StyleFieldShadow) {
        into->shadows = over.shadows;
        into->shadowCount = over.shadowCount;
    }
    if (fields & StyleFieldColor) {
        into->color = over.color;
        into->hasColor = true;
    }
    if (fields & StyleFieldBorderColor) {
        into->borderColor = over.borderColor;
    }
    // A fraction travels with the edges it is in.
    auto rel = [&](uint16_t bits) {
        into->relLengths =
            (uint16_t)((into->relLengths & ~bits) | (over.relLengths & bits));
    };
    if (fields & StyleFieldPad) {
        into->pad = over.pad;
        rel(kRelPad);
    }
    if (fields & StyleFieldMargin) {
        into->margin = over.margin;
        into->marginAuto = over.marginAuto;
        rel(kRelMargin);
    }
    if (fields & StyleFieldGap) {
        into->gapX = over.gapX;
        into->gapY = over.gapY;
        rel(kRelGap);
    }
    if (fields & StyleFieldRadius) {
        into->radius = over.radius;
    }
    if (fields & StyleFieldBorder) {
        into->border = over.border;
    }
    if (fields & StyleFieldBorderT) {
        into->borderT = over.borderT;
    }
    if (fields & StyleFieldBorderB) {
        into->borderB = over.borderB;
    }
    if (fields & StyleFieldBorderL) {
        into->borderL = over.borderL;
    }
    if (fields & StyleFieldBorderR) {
        into->borderR = over.borderR;
    }
    if (fields & StyleFieldFontSize) {
        into->fontSize = over.fontSize;
    }
    if (fields & StyleFieldFontWeight) {
        into->fontWeight = over.fontWeight;
        into->fontBold = over.fontBold;
        into->fontSemibold = over.fontSemibold;
        into->fontMedium = over.fontMedium;
    }
    if (fields & StyleFieldFontMono) {
        into->fontMono = over.fontMono;
    }
    if (fields & StyleFieldFontFamily) {
        into->fontFamily = over.fontFamily;
    }
    if (fields & StyleFieldFontFallbacks) {
        into->fontFallbacks = over.fontFallbacks;
    }
    if (fields & StyleFieldFontFeatures) {
        into->fontFeatures = over.fontFeatures;
    }
    if (fields & StyleFieldItalic) {
        into->italic = over.italic;
    }
    if (fields & StyleFieldUnderline) {
        into->underline = over.underline;
        into->underlineSet = over.underlineSet;
        into->underlineThickness = over.underlineThickness;
        into->underlineWavy = over.underlineWavy;
    }
    if (fields & StyleFieldStrike) {
        into->strike = over.strike;
    }
    if (fields & StyleFieldWidth) {
        into->width = over.width;
    }
    if (fields & StyleFieldHeight) {
        into->height = over.height;
        rel(kRelTextLineH);
    }
    if (fields & StyleFieldMinWidth) {
        into->minW = over.minW;
        rel(kRelMinW);
    }
    if (fields & StyleFieldMinHeight) {
        into->minH = over.minH;
        rel(kRelMinH);
    }
    if (fields & StyleFieldMaxWidth) {
        into->maxW = over.maxW;
        into->maxWFrac = over.maxWFrac;
    }
    if (fields & StyleFieldMaxHeight) {
        into->maxH = over.maxH;
        rel(kRelMaxH);
    }
    if (fields & StyleFieldOpacity) {
        into->opacity = over.opacity;
    }
    if (fields & StyleFieldHoverBg) {
        into->hoverBg = over.hoverBg;
        into->hasHoverBg = true;
    }
    if (fields & StyleFieldHoverFg) {
        into->hoverFg = over.hoverFg;
        into->hasHoverFg = true;
    }
    if (fields & StyleFieldActiveBg) {
        into->activeBg = over.activeBg;
        into->hasActiveBg = true;
    }
}

void StyleOverrideApply(El* e) {
    // Nothing picked, nothing edited: the common case costs one compare.
    if (len(gStyleOverrides) == 0 || !e || e->clickId == 0) {
        return;
    }
    for (int i = 0; i < len(gStyleOverrides); i++) {
        const StyleOverride& o = gStyleOverrides[i];
        if (o.clickId != e->clickId) {
            continue;
        }
        StyleApplyFields(&e->style, o.style, o.fields);
        return;
    }
}

// How opaque a Scrolling bar is right now, and whether the window has to come
// back for the rest of the fade. `held` is the pointer resting on the bar,
// which Rust answers by stamping the time again.
El* El::AnchorFlip(bool on) {
    style.anchorFlip = on;
    return this;
}

El* El::Rotate(float turns) {
    style.rotate = turns;
    return this;
}

El* El::HideScrollbar() {
    noScrollbar = true;
    return this;
}

El* El::HideScrollbarX() {
    noScrollbarX = true;
    return this;
}

El* El::HideScrollbarY() {
    noScrollbarY = true;
    return this;
}

El* El::ScrollMask(Axis axis) {
    scrollMaskAxes |= axis == Axis::Horizontal ? 1 : 2;
    return this;
}

El* El::Opacity(float f) {
    style.opacity = f < 0 ? 0 : (f > 1 ? 1 : f);
    return this;
}

El* El::Grayscale(bool grayscale) {
    imageGrayscale = grayscale;
    return this;
}

El* El::ObjectFitMode(gpui::ObjectFit fit) {
    objectFit = fit;
    return this;
}

El* El::WithLoading(El* loading) {
    if (kind == ElKind::Image) imagePlaceholders.loading = loading;
    return this;
}

El* El::WithFallback(El* fallback) {
    if (kind == ElKind::Image) imagePlaceholders.fallback = fallback;
    return this;
}

El* El::WithImageCache(EntityId cache) {
    imageCache = cache;
    return this;
}

El* El::WithPlotAppearScope(uint32_t key) {
    plotAppearScope = key;
    return this;
}

El* El::ScrollMode(ScrollbarMode m) {
    scrollModeSet = true;
    scrollMode = m;
    return this;
}
El* El::ScrollPlacement(ScrollbarPlacement placement) {
    scrollbarPlacement = placement;
    return this;
}
El* El::ScrollId(int v) {
    scrollId = v;
    scrollFromPath = false;
    return this;
}
El* El::ScrollFromPath() {
    scrollFromPath = true;
    return this;
}
void LayoutMarkOwnScrollExtent(PaintCtx* ctx, const El* e) {
    if (!ctx || !e) return;
    for (int i = 0; i < len(ctx->ownScrollExtent); i++) {
        if (ctx->ownScrollExtent[i] == e) return;
    }
    VecAppend(ctx->ownScrollExtent, e);
}

bool LayoutOwnsScrollExtent(PaintCtx* ctx, const El* e) {
    if (!ctx || !e) return false;
    for (int i = 0; i < len(ctx->ownScrollExtent); i++) {
        if (ctx->ownScrollExtent[i] == e) return true;
    }
    return false;
}
El* El::Click(int v) {
    clickId = v;
    clickFromPath = false;
    return this;
}
El* El::Role(AccessibilityRole role) {
    accessibility.role = role;
    return this;
}
El* El::AccessibilityId(Str authorId) {
    accessibility.authorId = authorId;
    return this;
}
El* El::AriaLabel(Str label) {
    accessibility.label = label;
    return this;
}
El* El::AriaLive(AccessibilityLive live) {
    accessibility.live = live;
    return this;
}
El* El::AccessibilityDocument(const AccessibilityDocumentSource& source) {
    if (!lifecycle) lifecycle = ArenaNew<ElLifecycle>(arena);
    auto* copy = ArenaNew<AccessibilityDocumentSource>(arena);
    *copy = source;
    lifecycle->documentSource = copy;
    accessibility.role = AccessibilityRole::Document;
    return this;
}
El* El::AriaValue(Str value) {
    accessibility.value = value;
    return this;
}
El* El::AriaDescription(Str description) {
    accessibility.description = description;
    return this;
}
El* El::AriaModal(bool modal) {
    accessibility.modal = modal;
    return this;
}

El* El::AriaPlaceholder(Str placeholder) {
    accessibility.placeholder = placeholder;
    return this;
}
El* El::AriaDisabled(bool disabled) {
    accessibility.disabled = disabled;
    return this;
}
El* El::AriaToggled(AccessibilityToggled toggled) {
    accessibility.toggled = toggled;
    return this;
}
El* El::AriaSelected(bool selected) {
    accessibility.selected = selected;
    accessibility.hasSelected = true;
    return this;
}
El* El::AriaExpanded(bool expanded) {
    accessibility.expanded = expanded;
    accessibility.hasExpanded = true;
    return this;
}
El* El::AriaActiveDescendant(bool active) {
    accessibility.activeDescendant = active;
    return this;
}
El* El::AriaNumericValue(float value) {
    accessibility.numericValue = value;
    accessibility.hasNumericValue = true;
    return this;
}
El* El::AriaMinNumericValue(float value) {
    accessibility.minNumericValue = value;
    accessibility.hasMinNumericValue = true;
    return this;
}
El* El::AriaMaxNumericValue(float value) {
    accessibility.maxNumericValue = value;
    accessibility.hasMaxNumericValue = true;
    return this;
}
El* El::AriaNumericValueStep(float value) {
    accessibility.numericValueStep = value;
    accessibility.hasNumericValueStep = true;
    return this;
}
El* El::AriaOrientation(AccessibilityOrientation orientation) {
    accessibility.orientation = orientation;
    return this;
}
El* El::AriaPositionInSet(int position) {
    accessibility.positionInSet = position;
    accessibility.hasPositionInSet = true;
    return this;
}
El* El::AriaSizeOfSet(int size) {
    accessibility.sizeOfSet = size;
    accessibility.hasSizeOfSet = true;
    return this;
}
El* El::AriaRowCount(int count) {
    accessibility.rowCount = count;
    accessibility.hasRowCount = true;
    return this;
}
El* El::AriaColumnCount(int count) {
    accessibility.columnCount = count;
    accessibility.hasColumnCount = true;
    return this;
}
El* El::AriaRowIndex(int index) {
    accessibility.rowIndex = index;
    accessibility.hasRowIndex = true;
    return this;
}
El* El::AriaColumnIndex(int index) {
    accessibility.columnIndex = index;
    accessibility.hasColumnIndex = true;
    return this;
}
El* El::AriaLevel(int level) {
    accessibility.level = level;
    accessibility.hasLevel = true;
    return this;
}
El* El::OnAccessibilityDefault(Listener fn) {
    accessibilityDefault = fn;
    return this;
}
El* El::OnAccessibilityIncrement(Listener fn) {
    accessibilityIncrement = fn;
    return this;
}
El* El::OnAccessibilityDecrement(Listener fn) {
    accessibilityDecrement = fn;
    return this;
}
El* El::OnAccessibilityIncrement(Func0 fn) {
    accessibilityIncrementDirect = fn;
    return this;
}
El* El::OnAccessibilityDecrement(Func0 fn) {
    accessibilityDecrementDirect = fn;
    return this;
}
El* El::PathId(Str name) {
    Id(name);
    clickFromPath = true;
    style.focusFromPath = true;
    return this;
}
El* El::PathClick(Str name) {
    Id(name);
    clickFromPath = true;
    return this;
}
El* El::PathClick(Str name, uint64_t number) {
    if (kind == ElKind::Image) {
        return PathClick(ElementIdNamed(arena, name, number));
    }
    PathClick(name);
    numericId = {(uint32_t)number, (uint32_t)(number >> 32)};
    idHasNumber = true;
    return this;
}
El* El::PathFocus(Str name) {
    Id(name);
    style.focusFromPath = true;
    return this;
}
El* El::OnClick(Func0 fn) {
    onClick = fn;
    return this;
}
El* El::OnClick(Listener l) {
    listener = l;
    return this;
}
El* El::AuxiliaryClick(bool right) {
    if (!lifecycle) lifecycle = ArenaNew<ElLifecycle>(arena);
    lifecycle->auxiliaryClick = true;
    lifecycle->auxiliaryRightClick = right;
    return this;
}

El* El::OnScroll(Listener l) {
    onScroll = l;
    return this;
}
El* El::OnHover(Listener l) {
    onHover = l;
    return this;
}
El* El::OnMouseMove(Listener l) {
    onMouseMove = l;
    return this;
}
El* El::OnLongPress(Listener l) {
    onLongPress = l;
    return this;
}
El* El::OnMouseDown(Listener l, DispatchPhase phase) {
    onMouseDown = l;
    mouseDownPhase = phase;
    return this;
}
El* El::OnMouseUp(Listener l, DispatchPhase phase) {
    onMouseUp = l;
    mouseUpPhase = phase;
    return this;
}
El* El::OnDragMove(Listener l) {
    onDragMove = l;
    return this;
}
El* El::OnDrag(Str dragKind, int ix, void* data) {
    drag.kind = dragKind;
    drag.ix = ix;
    drag.data = data;
    return this;
}
El* El::OnMouseDownOut(Listener l) {
    onMouseDownOut = l;
    return this;
}
El* El::StopClick() {
    stopClick = true;
    return this;
}
El* El::StopMouseDown() {
    stopMouseDown = true;
    return this;
}
El* El::SuppressTextSelection() {
    suppressTextSelection = true;
    return this;
}
El* El::KeepTextSelection() {
    keepTextSelection = true;
    return this;
}
El* El::ContainTextSelection(Str name) {
    if (!lifecycle) lifecycle = ArenaNew<ElLifecycle>(arena);
    lifecycle->selectionContainmentName = name;
    return this;
}
El* El::OnMouseUpOut(Listener l) {
    onMouseUpOut = l;
    return this;
}
El* El::OnDrop(Str acceptKind, Listener l, Str alternateKind) {
    dropKind = acceptKind;
    if (alternateKind || lifecycle) {
        if (!lifecycle) lifecycle = ArenaNew<ElLifecycle>(arena);
        lifecycle->alternateDropKind = alternateKind;
    }
    onDrop = l;
    return this;
}
ElStyleStates* El::StyleStates() {
    return ArenaPtrGet(arena, styleStates);
}
const ElStyleStates* El::StyleStates() const {
    return ArenaPtrGet(arena, styleStates);
}
ElStyleStates* El::EnsureStyleStates() {
    ElStyleStates* states = StyleStates();
    if (!states) {
        states = ArenaNew<ElStyleStates>(arena);
        styleStates = ArenaPtrOf(arena, states);
    }
    return states;
}
El* El::Hover(const StateStyle& s) {
    if (s.set) {
        ElStyleStates* states = EnsureStyleStates();
        StyleApplyFields(&states->hover, s.style, s.set);
        states->hoverSet |= s.set;
    }
    return this;
}

El* El::Active(const StateStyle& s) {
    if (s.set) {
        ElStyleStates* states = EnsureStyleStates();
        StyleApplyFields(&states->active, s.style, s.set);
        states->activeSet |= s.set;
    }
    return this;
}

El* El::Focus(const StateStyle& s) {
    if (s.set) {
        ElStyleStates* states = EnsureStyleStates();
        StyleApplyFields(&states->focus, s.style, s.set);
        states->focusSet |= s.set;
    }
    return this;
}
El* El::DragOver(Str dragKind, const StateStyle& s) {
    if (s.set) {
        ElStyleStates* states = EnsureStyleStates();
        states->dragOverKind = ArenaStrDup(arena, dragKind);
        StyleApplyFields(&states->dragOver, s.style, s.set);
        states->dragOverSet |= s.set;
    }
    return this;
}
El* El::Refine(const Style& s, uint32_t fields) {
    if (fields == 0) {
        return this;
    }
    // Two refinements on one element merge, the way StyleRefinement::refine
    // does: the second names what it names and leaves the rest.
    ElStyleStates* states = EnsureStyleStates();
    StyleApplyFields(&states->refine, s, fields);
    states->refineSet |= fields;
    return this;
}

El* El::BoundsOut(gpui::Bounds* out) {
    boundsOut = out;
    return this;
}
El* El::ReportLineSpan(float lineHeight) {
    lineSpan = true;
    lineSpanHeight = lineHeight;
    return this;
}
El* El::LineClamp(float cap, Listener onChange) {
    lineClamp = true;
    lineClampCap = cap > 0 ? cap : 0;
    onLineClamp = onChange;
    style.maxH = lineClampCap;
    style.overflowX = Overflow::Hidden;
    style.overflowY = Overflow::Hidden;
    return this;
}
El* El::Cursor(CursorKind c) {
    cursor = c;
    return this;
}
El* El::CustomCursor(CursorImage* img) {
    if (!img && !lifecycle) return this;
    if (!lifecycle) lifecycle = ArenaNew<ElLifecycle>(arena);
    lifecycle->cursorImage = img;
    return this;
}
El* El::BindSlider(SliderState* s, Axis axis) {
    slider = s;
    sliderAxis = axis;
    return this;
}
El* El::BindSliderBounds(SliderState* s) {
    sliderBounds = s;
    return this;
}
El* El::BindInput(InputState* s) {
    input = s;
    // InputState::key_context: every binding state.rs installs is scoped to
    // it, so a field's own chords only resolve while a field has the
    // keyboard. Declared here rather than by each caller, since an element
    // bound to an InputState is the field.
    if (s) {
        if (style.focusId != 0) {
            // An explicitly named test/adapter handle is authoritative and
            // becomes the state's handle too.
            s->focus.id = style.focusId;
        } else if (!s->focus.IsValid()) {
            s->focus = FocusHandleNew((App*)nullptr);
        }
        InputInitKeys();
        // EditorMode::render adds `mode=editor` so a host can bind
        // ShowCompletions to `Input && mode == editor` without catching
        // every field. The context name stays Input, so the shared chords
        // still resolve.
        KeyContext(s->kind == InputKind::Editor ? StrL("Input mode=editor")
                                                : InputContext());
        // A press on a field focuses it — `InputState::on_mouse_down` calls
        // `focus_handle.focus(window, cx)` — and focus is what stacks the
        // "Input" context over the keystroke, so every chord state.rs binds
        // resolves. Without it a clicked field took the characters (they go
        // to the focused InputState) but not the arrows, the escape or the
        // backspace, which are actions and so want the context.
        if (style.focusId == 0) {
            TrackFocus(s->focus);
        }
        // A disabled field shows no caret, so Tab goes past it. A read-only
        // one keeps its place: its text can be selected and copied.
        if (s->disabled) {
            TabStop(false);
        }
        FocusOnPress();
    }
    return this;
}
El* El::BindInputText(InputState* s) {
    input = s;
    return this;
}

// InputElement paints the selection as a quad under the run and the caret as
// one on top of it. Both are measured against the shaped line, so a caret
// appearing and disappearing cannot shift the glyphs beside it.
El* El::SelRange(int lo, int hi, Rgba color) {
    selLo = lo;
    selHi = hi;
    selColor = color;
    return this;
}

El* El::ExtraSelRanges(const Selection* ranges, int n) {
    extraSels = ranges;
    nExtraSels = n;
    return this;
}

El* El::ExtraCarets(const int* offsets, int n, Rgba color) {
    extraCarets = offsets;
    nExtraCarets = n;
    caretColor = color;
    return this;
}

El* El::CaretOut(float* outX, float* outY) {
    caretOutX = outX;
    caretOutY = outY;
    return this;
}
El* El::RangeOut(int lo, int hi, gpui::Bounds* out) {
    rangeOutLo = lo;
    rangeOutHi = hi;
    rangeOut = out;
    return this;
}
El* El::Washes(const TextSpan* runs, int n) {
    washes = runs;
    nWashes = n;
    return this;
}
El* El::Underlines(const TextSpan* runs, int n) {
    underlines = runs;
    nUnderlines = n;
    return this;
}
El* El::Fades(const TextFade* runs, int n) {
    fades = {};
    if (!runs || n <= 0 || !arena) {
        return this;
    }
    TextFade* copy = (TextFade*)Alloc(arena, (n + 1) * (int)sizeof(TextFade));
    if (!copy) {
        return this;
    }
    memcpy(copy, runs, (size_t)n * sizeof(TextFade));
    copy[n] = TextFade{0, 0, 0};
    fades = ArenaPtrOf(arena, copy);
    return this;
}
const TextFade* El::FadesGet(int* n) const {
    *n = 0;
    const TextFade* runs = arena ? ArenaPtrGet(arena, fades) : nullptr;
    if (!runs) {
        return nullptr;
    }
    while (runs[*n].hi > runs[*n].lo) {
        (*n)++;
    }
    return runs;
}
El* El::Whitespaces(Rgba color) {
    whitespaceColor = color;
    return this;
}
El* El::IndentGuides(Rgba color, int indentCount, int tabSize) {
    if (indentCount <= 0 || tabSize <= 0) {
        return this;
    }
    indentGuideColor = color;
    indentGuideCount = (int16_t)std::min(indentCount, 32767);
    indentGuideTab = (uint8_t)std::min(tabSize, 255);
    return this;
}
El* El::Spans(const TextSpan* runs, int n) {
    spans = runs;
    nSpans = n;
    return this;
}

El* El::Highlights(const TextHighlight* runs, int n) {
    if (!runs || n <= 0 || len(text) <= 0) {
        if (lifecycle) {
            lifecycle->highlights = nullptr;
            lifecycle->highlightCount = 0;
            lifecycle->fontRanges = {nullptr, 0, lifecycle->fontRanges.dir};
        }
        return this;
    }
    int cap = std::min(n, len(text));
    if (cap > INT32_MAX / (int)sizeof(TextHighlight)) return this;
    auto* valid =
        (TextHighlight*)Alloc(arena, cap * (int)sizeof(TextHighlight));
    auto* fonts =
        (TextFontRange*)Alloc(arena, cap * (int)sizeof(TextFontRange));
    if (!valid || !fonts) return this;
    int count = 0;
    int fontCount = 0;
    int end = 0;
    for (int i = 0; i < n; i++) {
        const TextHighlight& run = runs[i];
        if (run.lo < end || run.hi <= run.lo || run.hi > len(text) ||
            !Utf8IsCharBoundary(text, run.lo) ||
            !Utf8IsCharBoundary(text, run.hi)) {
            continue;
        }
        valid[count++] = run;
        end = run.hi;
        uint16_t weight = FontWeightBits(run.style.weight, 0);
        if (weight || run.style.fontStyle != HighlightFontStyle::Inherit) {
            if (fontCount > 0 && fonts[fontCount - 1].hi == run.lo &&
                fonts[fontCount - 1].weight == weight &&
                fonts[fontCount - 1].style == run.style.fontStyle) {
                fonts[fontCount - 1].hi = run.hi;
            } else {
                fonts[fontCount++] = {run.lo, run.hi, weight,
                                      run.style.fontStyle};
            }
        }
    }
    if (!lifecycle) lifecycle = ArenaNew<ElLifecycle>(arena);
    lifecycle->highlights = valid;
    lifecycle->highlightCount = count;
    lifecycle->fontRanges = {fonts, fontCount, lifecycle->fontRanges.dir};
    return this;
}

El* El::TextDirection(TextDir dir) {
    if (!lifecycle) {
        if (dir == TextDir::Auto) return this;
        lifecycle = ArenaNew<ElLifecycle>(arena);
    }
    lifecycle->fontRanges.dir = dir;
    return this;
}
int Utf8OffsetToUtf16(Str s, int u8) {
    if (u8 > len(s)) {
        u8 = len(s);
    }
    int u16 = 0;
    int i = 0;
    while (i < u8) {
        unsigned char c = (unsigned char)s.s[i];
        int len = Utf8LeadLen(c);
        // Everything outside the basic plane is a surrogate pair over there.
        u16 += len == 4 ? 2 : 1;
        i += len;
    }
    return u16;
}

int Utf16OffsetToUtf8(Str s, int u16) {
    int at = 0;
    int i = 0;
    while (i < len(s) && at < u16) {
        unsigned char c = (unsigned char)s.s[i];
        int len = Utf8LeadLen(c);
        at += len == 4 ? 2 : 1;
        i += len;
    }
    return i;
}

El* El::MarkRange(int lo, int hi) {
    markLo = lo;
    markHi = hi;
    return this;
}
El* El::Caret(int off, Rgba color, float width, bool lineEndAffinity) {
    caretOff = off;
    caretColor = color;
    caretW = width;
    caretLineEndAffinity = lineEndAffinity;
    return this;
}

BoxFill BoxFillFor(bool hasActiveBg, bool hasHoverBg, int clickId, int activeId,
                   int hoverId) {
    if (clickId == 0) {
        return BoxFill::Base;
    }
    if (hasActiveBg && clickId == activeId) {
        return BoxFill::Active;
    }
    if (hasHoverBg && clickId == hoverId) {
        return BoxFill::Hover;
    }
    return BoxFill::Base;
}

bool ClickFromRelease(bool pending, int pressedId, MouseButton pressedButton,
                      bool dragged, int upId, MouseButton upButton) {
    if (!pending) {
        return false;
    }
    if (dragged) {
        return false;
    }
    if (upButton != pressedButton) {
        return false;
    }
    return upId == pressedId;
}

bool ClickFromKeyRelease(bool pending, int pendingGen, int focusGen, int key,
                         bool modified) {
    if (!pending || modified) {
        return false;
    }
    if (key != KeyReturn && key != KeySpace) {
        return false;
    }
    // The focus moved between the two halves, so the element that would take
    // the click is not the one the key went down on.
    return pendingGen == focusGen;
}

uint32_t Fnv1a32(uint32_t h, const void* p, size_t n) {
    const uint8_t* b = (const uint8_t*)p;
    for (size_t i = 0; i < n; i++) {
        h ^= b[i];
        h *= 16777619u;
    }
    return h;
}

uint64_t Fnv1a64(uint64_t h, const void* p, size_t n) {
    const uint8_t* b = (const uint8_t*)p;
    for (size_t i = 0; i < n; i++) {
        h ^= b[i];
        h *= 1099511628211ull;
    }
    return h;
}

int HashClickId(Str s) {
    uint32_t h = kFnv1aBasis32;
    if (s.s) {
        h = Fnv1a32(h, s.s, (size_t)len(s));
    }
    int id = (int)(h & 0x3fffffff);
    // Zero is what "nothing is hovered", "nothing is focused" and "no hit"
    // are spelled as, so it can never be an element's id. Nothing else is
    // reserved: this used to bump anything under 1000 clear of a band of
    // hand-assigned constants, and there are none left.
    if (id == 0) {
        id = 1;
    }
    return id;
}
El* El::Bold() {
    style.fontBold = true;
    style.fontWeight = (uint16_t)FontWeight::Bold;
    return this;
}
El* El::Semibold() {
    style.fontSemibold = true;
    style.fontWeight = (uint16_t)FontWeight::Semibold;
    return this;
}
El* El::Medium() {
    style.fontMedium = true;
    style.fontWeight = (uint16_t)FontWeight::Medium;
    return this;
}
El* El::Weight(FontWeight value) {
    style.fontWeight = (uint16_t)value;
    style.fontBold = value == FontWeight::Bold;
    style.fontSemibold = value == FontWeight::Semibold;
    style.fontMedium = value == FontWeight::Medium;
    return this;
}
El* El::Mono() {
    style.fontMono = true;
    return this;
}
El* El::FontFamily(Str name) {
    style.fontFamily = FontFamilyIntern(name);
    return this;
}
El* El::FontFamilyId(uint8_t family) {
    style.fontFamily = family;
    return this;
}
El* El::FontFallbacks(const Str* families, int count) {
    style.fontFallbacks = FontFallbacksIntern(families, count);
    return this;
}
El* El::Underline() {
    style.underline = true;
    return this;
}
El* El::Strikethrough() {
    style.strike = true;
    return this;
}
El* El::Italic() {
    style.italic = true;
    return this;
}
El* El::Selectable() {
    selectable = true;
    return this;
}
El* El::GlyphSelection() {
    glyphSelection = true;
    return this;
}
El* El::BlockPluginSelection(Str plain) {
    selectable = true;
    selBlockPlugin = true;
    text = plain;
    return this;
}
El* El::SelectionOwner(EntityId owner) {
    selectionOwner = owner;
    return this;
}
El* El::SelSrc(const SelSource* s, bool join) {
    selSrc = s;
    selJoin = join;
    return this;
}
El* El::SelMap(const SelSourceMap* m) {
    selMap = m;
    return this;
}
El* El::Wrap() {
    style.wrap = true;
    return this;
}
El* El::Dashed() {
    style.borderDashed = true;
    return this;
}
El* El::Absolute() {
    style.absolute = true;
    return this;
}
El* El::Fixed() {
    style.absolute = true;
    style.fixed = true;
    return this;
}
El* El::Deferred(bool outsideParent) {
    style.deferred = true;
    if (outsideParent) {
        if (!lifecycle) lifecycle = ArenaNew<ElLifecycle>(arena);
        lifecycle->deferOutsideParent = true;
    }
    return this;
}
El* El::DeferredLayer(int layer) {
    style.deferred = true;
    style.deferredLayer = (uint8_t)(layer > 0 ? layer : 0);
    return this;
}
El* El::ZIndex(int z) {
    style.zIndex = (int16_t)(z < -32768 ? -32768 : (z > 32767 ? 32767 : z));
    return this;
}
El* El::AnchorBelow(float gap) {
    style.absolute = true;
    style.anchorBelow = true;
    style.anchorGap = gap;
    return this;
}
El* El::AnchorAbove(float gap) {
    style.absolute = true;
    style.anchorAbove = true;
    style.anchorGap = gap;
    return this;
}
El* El::AnchorCenterX() {
    style.absolute = true;
    style.anchorCenterX = true;
    return this;
}

El* El::AnchorCorner(Anchor anchor, float margin, float offset) {
    style.absolute = true;
    style.fixed = true;
    style.anchorCorner = true;
    style.anchor = anchor;
    style.anchorMargin = margin > 0 ? margin : 0;
    style.anchorGap = offset;
    return this;
}
El* El::Top(float v) {
    style.absTop = v;
    return this;
}
El* El::LeftRel(float frac) {
    style.absLeftRel = frac;
    return this;
}
El* El::RightRel(float frac) {
    style.absRightRel = frac;
    return this;
}
El* El::TopRel(float frac) {
    style.absTopRel = frac;
    return this;
}
El* El::BottomRel(float frac) {
    style.absBottomRel = frac;
    return this;
}
El* El::Left(float v) {
    style.absLeft = v;
    return this;
}
El* El::Inset0() {
    return Top(0)->Right(0)->Bottom(0)->Left(0);
}
El* El::Bottom(float v) {
    style.absBottom = v;
    return this;
}
El* El::Right(float v) {
    style.absRight = v;
    return this;
}
El* El::HoverBg(Background c) {
    style.hoverBg = c;
    style.hasHoverBg = true;
    return this;
}
El* El::HoverFg(Rgba c) {
    style.hoverFg = c;
    style.hasHoverFg = true;
    return this;
}
El* El::ActiveBg(Background c) {
    style.activeBg = c;
    style.hasActiveBg = true;
    return this;
}

El* El::FocusOnPress(bool v) {
    style.focusOnPress = v;
    return this;
}

El* El::Group() {
    style.group = true;
    return this;
}

El* El::Group(Str name) {
    if (len(name) == 0) return this;
    EnsureStyleStates()->groupName = ArenaStrDup(arena, name);
    return this;
}

El* El::GroupHover(const StateStyle& s, Str name) {
    // A second call replaces the first, as a second hover does. An empty
    // name would match no group, so it records nothing.
    if (!s.set || len(name) == 0) return this;
    ElStyleStates* states = EnsureStyleStates();
    states->groupHover = {};
    states->groupHoverSet = 0;
    StyleApplyFields(&states->groupHover, s.style, s.set);
    states->groupHoverSet = s.set;
    states->groupHoverName = ArenaStrDup(arena, name);
    return this;
}

El* El::GroupActive(const StateStyle& s, Str name) {
    if (!s.set || len(name) == 0) return this;
    ElStyleStates* states = EnsureStyleStates();
    StateStyle* active = ArenaNew<StateStyle>(arena);
    *active = s;
    states->groupActive = active;
    states->groupActiveName = ArenaStrDup(arena, name);
    return this;
}

El* El::GroupHoverBg(Background c) {
    style.groupHoverBg = c;
    style.hasGroupHoverBg = true;
    return this;
}
El* El::GroupHoverBorder(Rgba c) {
    style.groupHoverBorder = true;
    style.groupHoverBg.color = c;
    return this;
}
El* El::GroupHoverVisible() {
    style.groupHoverVisible = true;
    return this;
}
El* El::FocusId(int v) {
    style.focusId = v;
    style.focusFromPath = false;
    return this;
}
El* El::TrackFocus(FocusHandle handle) {
    revealTarget = true;
    return FocusId(handle.id);
}
El* El::KeyContext(Str name) {
    style.keyContext = KeyContextOf(name);
    return this;
}
El* El::OnKeyDown(Listener fn) {
    return OnAction(ActionOf(StrL("gpui::KeyDown")), fn);
}
El* El::CaptureKeyDown(Listener fn) {
    return OnAction(ActionOf(StrL("gpui::CaptureKeyDown")), fn);
}
El* El::OnKeyUp(Listener fn) {
    return OnAction(ActionOf(StrL("gpui::KeyUp")), fn);
}
El* El::OnModifiersChanged(Listener fn) {
    return OnAction(ActionOf(StrL("gpui::ModifiersChanged")), fn);
}
El* El::OnScrollWheel(Listener fn, bool wheelHitOnly) {
    onScrollWheel = fn;
    if (wheelHitOnly) {
        if (!lifecycle) lifecycle = ArenaNew<ElLifecycle>(arena);
        lifecycle->wheelHitOnly = true;
    }
    return this;
}
El* El::CaptureScrollWheel(Listener fn) {
    if (!lifecycle) lifecycle = ArenaNew<ElLifecycle>(arena);
    lifecycle->captureScrollWheel = fn;
    return this;
}
El* El::OnPinch(Listener fn) {
    if (!lifecycle) lifecycle = ArenaNew<ElLifecycle>(arena);
    lifecycle->onPinch = fn;
    return this;
}
El* El::OnGesture(Listener fn) {
    if (!lifecycle) lifecycle = ArenaNew<ElLifecycle>(arena);
    lifecycle->onGesture = fn;
    return this;
}
El* El::OnTouch(Listener fn) {
    if (!lifecycle) lifecycle = ArenaNew<ElLifecycle>(arena);
    lifecycle->onTouch = fn;
    return this;
}

El* El::OnClickAction(uint32_t action, int64_t arg) {
    clickAction = action;
    clickActionArg = arg;
    clickActionFocusId = 0;
    return this;
}
El* El::OnClickActionAt(uint32_t action, FocusHandle focus, int64_t arg) {
    clickAction = action;
    clickActionArg = arg;
    clickActionFocusId = focus.id;
    return this;
}

El* El::OnAction(uint32_t action, Listener fn) {
    if (!action || !fn.IsValid()) {
        return this;
    }
    // Newest first, which reads the same way as adding a handler to a builder
    // and having it seen before the ones already there.
    ActionSlot* slot = ArenaNew<ActionSlot>(arena);
    slot->action = action;
    slot->fn = fn;
    slot->next = actions;
    actions = slot;
    return this;
}
El* El::TabIndex(int v) {
    style.tabIndex = v;
    return this;
}
El* El::TabGroup() {
    style.tabGroup = true;
    return this;
}
El* El::TabStop(bool v) {
    style.tabStop = v;
    return this;
}
El* El::FocusRing(bool v) {
    style.focusRing = v;
    return this;
}
El* El::FocusLineStyle(FocusLine line) {
    style.focusLine = (uint8_t)line;
    return this;
}
#ifndef NDEBUG
El* El::Debug() {
    debug = true;
    return this;
}
El* El::DebugBelow() {
    debugBelow = true;
    return this;
}
#endif

El* El::FocusLineStyle(FocusLine line, Rgba color) {
    FocusLineStyle(line);
    style.focusLineColor = color;
    style.hasFocusLineColor = true;
    return this;
}
El* El::TrapId(int v) {
    style.trapId = v;
    return this;
}
El* El::Tip(Str s, Str shortcut) {
    style.tooltip = s;
    if (shortcut.s && !lifecycle) lifecycle = ArenaNew<ElLifecycle>(arena);
    if (lifecycle) lifecycle->tooltipShortcut = shortcut;
    return this;
}
El* El::TipPlacement(int placement) {
    style.tooltipPlacement =
        placement >= 0 && placement <= 3 ? (int8_t)placement : (int8_t)-1;
    return this;
}
El* El::TipShowDelay(int ms) {
    style.tooltipShowDelayMs = ms;
    return this;
}
El* El::Id(Str s) {
    id = s;
    if (idHasNumber) {
        imagePlaceholders = {};
        idHasNumber = false;
    }
    return this;
}
El* El::Child(El* c) {
    if (!c) {
        return this;
    }
    c->next = nullptr;
    if (last) {
        last->next = c;
    } else {
        first = c;
    }
    last = c;
    return this;
}

// ─── measure / layout ─────────────────────────────────────────────────────

float PxToDip(PaintCtx* ctx, int px) {
    return (float)px * 96.f / (ctx->dpi > 0 ? ctx->dpi : 96.f);
}
int DipToPx(PaintCtx* ctx, float dip) {
    return (int)lroundf(dip * (ctx->dpi > 0 ? ctx->dpi : 96.f) / 96.f);
}

// Key wrap width: 0 = unconstrained. Round to 1 DIP so tiny parent-size
// jitter from extra layout passes still hits.
// An aligned run that does not wrap still keys on its width: its lines are
// placed inside it (TextMeasLayout).
static float MeasKeyMaxW(float maxW, bool wrap, uint8_t align) {
    if ((!wrap && align == 0) || maxW <= 0) {
        return 0;
    }
    return floorf(maxW + 0.5f);
}

static float MeasKeyFont(float fontSize) {
    if (fontSize <= 0) {
        return 16.f;
    }
    return floorf(fontSize * 4.f + 0.5f) / 4.f;
}

static uint32_t MurmurHash2(const void* key, int n) {
    if (n <= 0) {
        return 0;
    }
    const uint32_t m = 0x5bd1e995;
    const int r = 24;
    uint32_t h = 5381u ^ (uint32_t)n;
    const uint8_t* data = (const uint8_t*)key;
    while (n >= 4) {
        uint32_t k = *(uint32_t*)data;
        k *= m;
        k ^= k >> r;
        k *= m;
        h *= m;
        h ^= k;
        data += 4;
        n -= 4;
    }
    switch (n) {
        case 3:
            h ^= data[2] << 16;
            [[fallthrough]];
        case 2:
            h ^= data[1] << 8;
            [[fallthrough]];
        case 1:
            h ^= data[0];
            h *= m;
            break;
        default:
            break;
    }
    h ^= h >> 13;
    h *= m;
    h ^= h >> 15;
    return h;
}

static uint32_t MurmurHash2(Str s) {
    return MurmurHash2(s.s, len(s));
}

struct TextMeasSlot {
    char* text = nullptr;
    int len = 0;
    uint32_t hash = 0;
    float fontSize = 0;
    float maxW = 0;
    // Line height multiplier; 0 = the default phi box (see kLineHeight).
    float lineH = 0;
    float w = 0;
    float h = 0;
    uint32_t lastUsed = 0;
    TextLayout* layout = nullptr;
    uint8_t wrap = 0;
    uint16_t bold = 0;
    uint8_t occupied = 0;
    TextFontRanges fonts;
};

static int FontRangeBytes(TextFontRanges fonts) {
    return fonts.count * (int)sizeof(TextFontRange);
}

static uint32_t TextMeasHash(Str s, float fontSize, float maxW, bool wrap,
                             uint16_t weight, float lineH, uint8_t align,
                             TextFontRanges fonts) {
    uint32_t h = MurmurHash2(s);
    uint32_t fs = 0;
    uint32_t mw = 0;
    uint32_t lh = 0;
    memcpy(&fs, &fontSize, sizeof(fs));
    memcpy(&mw, &maxW, sizeof(mw));
    memcpy(&lh, &lineH, sizeof(lh));
    h ^= fs * 0x9e3779b9u;
    h ^= mw * 0x85ebca6bu;
    h ^= lh * 0xc2b2ae35u;
    if (wrap) {
        h ^= 0x165667b1u;
    }
    if (weight) {
        h ^= 0x27d4eb2fu * (uint32_t)weight;
    }
    if (align) {
        h ^= 0x3c6ef372u * (uint32_t)align;
    }
    if (fonts.count) {
        h ^= MurmurHash2(fonts.ranges, FontRangeBytes(fonts));
    }
    if (fonts.dir != TextDir::Auto) {
        h ^= 0x61c88647u * (uint32_t)fonts.dir;
    }
    return h;
}

// `wrap` in a slot holds the wrap bit and, above it, the TextAlign.
static uint8_t MeasKeyFlags(bool wrap, uint8_t align) {
    return (uint8_t)((wrap ? 1 : 0) | (align << 1));
}

static bool TextMeasKeyEq(const TextMeasSlot* sl, uint32_t hash, Str s,
                          float fontSize, float maxW, bool wrap,
                          uint16_t weight, float lineH, uint8_t align,
                          TextFontRanges fonts) {
    if (!sl->occupied || sl->hash != hash || sl->len != len(s)) {
        return false;
    }
    if (sl->fontSize != fontSize || sl->maxW != maxW || sl->lineH != lineH ||
        sl->wrap != MeasKeyFlags(wrap, align) || sl->bold != weight) {
        return false;
    }
    if (sl->fonts.count != fonts.count || sl->fonts.dir != fonts.dir ||
        (fonts.count && memcmp(sl->fonts.ranges, fonts.ranges,
                               (size_t)FontRangeBytes(fonts)))) {
        return false;
    }
    return StrEq(Str(sl->text, len(s)), s);
}

// font_family's names. One table for the process, not per window or app:
// the id is part of the weight word every shaped-text cache keys on, and a
// family means the same face whichever window draws it. Ids are handed out
// once and never reused, so a reader holding one never sees it change.
struct RegisteredFontFamily {
    Str name;
    uint8_t fallbacks = 0;
};
static RegisteredFontFamily gFontFamilies[128];
static int gFontFamilyCount = 1; // id 0 is "unset"
static FontFallbackList gFontFallbacks[256];
static int gFontFallbackCount = 2; // unset, then explicitly empty

static uint8_t RegisterFontFamily(Str name, uint8_t fallbacks,
                                  uint8_t defaultId) {
    if (!len(name) && !fallbacks) return 0;
    for (int i = 1; i < gFontFamilyCount; i++) {
        const auto& family = gFontFamilies[i];
        if (family.fallbacks == fallbacks && StrEq(family.name, name)) {
            return (uint8_t)i;
        }
    }
    if (gFontFamilyCount >= dimofi(gFontFamilies)) return defaultId;
    if (!defaultId && len(name)) name = StrDup(name);
    gFontFamilies[gFontFamilyCount] = {name, fallbacks};
    return (uint8_t)gFontFamilyCount++;
}

uint8_t FontFamilyIntern(Str name) {
    return RegisterFontFamily(name, 0, 0);
}

Str FontFamilyName(uint8_t id) {
    if (id == 0 || id >= gFontFamilyCount) {
        return {};
    }
    return gFontFamilies[id].name;
}

uint8_t FontFallbacksIntern(const Str* families, int count) {
    if (!families || count <= 0) return 1;
    for (int i = 2; i < gFontFallbackCount; i++) {
        const auto& list = gFontFallbacks[i];
        if (list.count != count) continue;
        int j = 0;
        while (j < count && StrEq(list.families[j], families[j])) j++;
        if (j == count) return (uint8_t)i;
    }
    if (gFontFallbackCount >= dimofi(gFontFallbacks) ||
        count > INT_MAX / (int)sizeof(Str))
        return 0;
    auto* copy = AllocArray<Str>(count);
    if (!copy) return 0;
    for (int i = 0; i < count; i++) copy[i] = StrDup(families[i]);
    gFontFallbacks[gFontFallbackCount] = {copy, count};
    return (uint8_t)gFontFallbackCount++;
}

FontFallbackList FontFamilyFallbacks(uint8_t family) {
    if (!family || family >= gFontFamilyCount) return {};
    return gFontFallbacks[gFontFamilies[family].fallbacks];
}

uint8_t FontWeightBits(FontWeight weight, uint8_t unknown) {
    switch (weight) {
        case FontWeight::Thin:
            return kFontWeightThin;
        case FontWeight::ExtraLight:
            return kFontWeightExtraLight;
        case FontWeight::Light:
            return kFontWeightLight;
        case FontWeight::Normal:
            return kFontWeightExplicitNormal;
        case FontWeight::Medium:
            return kFontWeightMedium;
        case FontWeight::Semibold:
            return kFontWeightSemibold;
        case FontWeight::Bold:
            return kFontWeightBold;
        case FontWeight::ExtraBold:
            return kFontWeightExtraBold;
        case FontWeight::Black:
            return kFontWeightBlack;
        default:
            return unknown;
    }
}

uint16_t StyleFontWeightBits(const Style& s, uint16_t unset) {
    if (uint8_t w = FontWeightBits((FontWeight)s.fontWeight, 0)) {
        return w;
    }
    if (s.fontBold) {
        return kFontWeightBold;
    }
    if (s.fontSemibold) {
        return kFontWeightSemibold;
    }
    if (s.fontMedium) {
        return kFontWeightMedium;
    }
    return unset;
}

uint16_t ElTextWeight(const El* e) {
    uint16_t w = StyleFontWeightBits(e->style, kFontWeightNormal);
    if (e->style.fontMono) {
        w |= kFontMono;
    }
    // A script's underline is painted with its own thickness and wave
    // (PaintScriptTextDecoration); the font draws only a native one.
    if (e->style.underline && !e->style.underlineSet) {
        w |= kFontUnderline;
    }
    if (e->style.strike) {
        w |= kFontStrike;
    }
    if (e->style.italic) {
        w |= kFontItalic;
    }
    if (e->style
            .fontFeatures == 1 + (uint8_t)gpui::FontFeatures::TabularFigures) {
        w |= kFontTabularNums;
    }
    uint8_t family = e->style.fontFamily;
    uint8_t fallbacks = e->style.fontFallbacks;
    if (fallbacks >= 2 && fallbacks < gFontFallbackCount) {
        family = RegisterFontFamily(FontFamilyName(family), fallbacks, family);
    }
    w |= FontFamilyBits(family);
    return w;
}

// The run's text_align, resolved by PrepareEl's cascade. Unset is Left.
static TextAlign ElTextAlign(const El* e) {
    return e->style.textAlign ? (TextAlign)(e->style.textAlign - 1)
                              : TextAlign::Left;
}

static TextFontRanges ElTextFontRanges(const El* e) {
    return e->lifecycle ? e->lifecycle->fontRanges : TextFontRanges{};
}

static void TextMeasFreeSlot(TextMeasSlot* sl) {
    if (!sl) {
        return;
    }
    if (sl->text) {
        StrFree(Str{sl->text, sl->len});
        sl->text = nullptr;
    }
    if (sl->layout) {
        TextLayoutRelease(sl->layout);
        sl->layout = nullptr;
    }
    Free(nullptr, (void*)sl->fonts.ranges);
    sl->fonts = {};
    sl->occupied = 0;
    sl->len = 0;
}

// Linear probing from the key's hash: the slot holding that key, or the empty
// one where it would go, or null when the table is full or not yet made.
static TextMeasSlot* TextMeasProbe(TextMeasCache* c, uint32_t hash, Str s,
                                   float keyFont, float keyMaxW, bool wrap,
                                   uint16_t weight, float lineH, uint8_t align,
                                   TextFontRanges fonts) {
    if (!c->slots || c->cap <= 0) {
        return nullptr;
    }
    int mask = c->cap - 1;
    int i = (int)(hash & (uint32_t)mask);
    for (int n = 0; n < c->cap; n++) {
        TextMeasSlot* sl = &((TextMeasSlot*)c->slots)[i];
        if (!sl->occupied || TextMeasKeyEq(sl, hash, s, keyFont, keyMaxW, wrap,
                                           weight, lineH, align, fonts)) {
            return sl;
        }
        i = (i + 1) & mask;
    }
    return nullptr;
}

static TextMeasSlot* TextMeasFind(TextMeasCache* c, Str s, float fontSize,
                                  float maxW, bool wrap, uint16_t weight,
                                  float lineH, uint32_t* outHash,
                                  uint8_t align = 0,
                                  TextFontRanges fonts = {}) {
    float keyFont = MeasKeyFont(fontSize);
    float keyMaxW = MeasKeyMaxW(maxW, wrap, align);
    uint32_t hash =
        TextMeasHash(s, keyFont, keyMaxW, wrap, weight, lineH, align, fonts);
    if (outHash) {
        *outHash = hash;
    }
    TextMeasSlot* sl = TextMeasProbe(c, hash, s, keyFont, keyMaxW, wrap, weight,
                                     lineH, align, fonts);
    return sl && sl->occupied ? sl : nullptr;
}

static void TextMeasInsertMove(TextMeasCache* c, TextMeasSlot* src);

static void TextMeasGrow(TextMeasCache* c, int minCap) {
    int cap = c->cap > 0 ? c->cap : 256;
    while (cap < minCap) {
        cap *= 2;
    }
    TextMeasSlot* old = (TextMeasSlot*)c->slots;
    int oldCap = c->cap;
    TextMeasSlot* neu = AllocArray<TextMeasSlot>(cap);
    if (!neu) {
        return;
    }
    c->slots = neu;
    c->cap = cap;
    c->used = 0;
    if (old) {
        for (int i = 0; i < oldCap; i++) {
            if (old[i].occupied) {
                TextMeasInsertMove(c, &old[i]);
            }
        }
        Free(nullptr, old);
    }
}

static void TextMeasInsertMove(TextMeasCache* c, TextMeasSlot* src) {
    if (!c->slots || c->cap <= 0) {
        return;
    }
    int mask = c->cap - 1;
    int i = (int)(src->hash & (uint32_t)mask);
    for (int n = 0; n < c->cap; n++) {
        TextMeasSlot* sl = &((TextMeasSlot*)c->slots)[i];
        if (!sl->occupied) {
            *sl = *src;
            sl->occupied = 1;
            c->used++;
            src->text = nullptr;
            src->layout = nullptr;
            src->fonts = {};
            src->occupied = 0;
            return;
        }
        i = (i + 1) & mask;
    }
    TextMeasFreeSlot(src);
}

static TextMeasSlot* TextMeasInsert(PaintCtx* ctx, Str s, float fontSize,
                                    float maxW, bool wrap, uint16_t weight,
                                    float lineH, float w, float h,
                                    TextLayout* layout, uint8_t align,
                                    TextFontRanges fonts) {
    TextMeasCache* c = &ctx->textCache;
    float keyFont = MeasKeyFont(fontSize);
    float keyMaxW = MeasKeyMaxW(maxW, wrap, align);
    uint32_t hash =
        TextMeasHash(s, keyFont, keyMaxW, wrap, weight, lineH, align, fonts);
    if (c->cap == 0 || (c->used + 1) * 10 > c->cap * 6) {
        TextMeasGrow(c, c->cap > 0 ? c->cap * 2 : 256);
    }
    TextMeasSlot* sl = TextMeasProbe(c, hash, s, keyFont, keyMaxW, wrap, weight,
                                     lineH, align, fonts);
    if (!sl) {
        return nullptr;
    }
    if (!sl->occupied) {
        Str copy = StrDup(s);
        if (!copy.s) {
            return nullptr;
        }
        if (fonts.count) {
            int bytes = FontRangeBytes(fonts);
            auto* ranges = (TextFontRange*)Alloc(nullptr, bytes);
            if (!ranges) {
                StrFree(copy);
                return nullptr;
            }
            memcpy(ranges, fonts.ranges, (size_t)bytes);
            sl->fonts = {ranges, fonts.count};
        }
        sl->fonts.dir = fonts.dir;
        sl->text = copy.s;
        sl->len = len(copy);
        sl->hash = hash;
        sl->fontSize = keyFont;
        sl->maxW = keyMaxW;
        sl->lineH = lineH;
        sl->wrap = MeasKeyFlags(wrap, align);
        sl->bold = weight;
        sl->occupied = 1;
        c->used++;
    }
    sl->w = w;
    sl->h = h;
    sl->lastUsed = c->frame;
    if (layout && sl->layout != layout) {
        if (sl->layout) {
            TextLayoutRelease(sl->layout);
        }
        TextLayoutAddRef(layout);
        sl->layout = layout;
    }
    return sl;
}

void TextMeasBeginFrame(PaintCtx* ctx) {
    if (!ctx) {
        return;
    }
    if (ctx->textCache.dpi != ctx->dpi) {
        TextMeasClear(ctx);
        ctx->textCache.dpi = ctx->dpi;
    }
    ctx->textCache.frame++;
    if (ctx->textCache.frame == 0) {
        ctx->textCache.frame = 1;
    }
}

void TextMeasEndFrame(PaintCtx* ctx) {
    if (!ctx) {
        return;
    }
    TextMeasCache* c = &ctx->textCache;
    if (!c->slots || c->cap <= 0) {
        return;
    }
    uint32_t frame = c->frame;
    TextMeasSlot* slots = (TextMeasSlot*)c->slots;
    int cap = c->cap;

    // DirectWrite IDWriteTextLayout COM objects consume ~20 KB each of private
    // heap memory. Keeping thousands of them for off-screen rows wastes tens of
    // megabytes. We keep at most 256 active layout objects and release any
    // that have not been drawn in the last 30 frames (0.5s at 60 FPS).
    // The slot itself (string text, width, and height) remains intact in the
    // cache so MeasureText and subsequent layout passes continue to hit.
    const uint32_t kLayoutKeepFrames = 30;
    const int kMaxLiveLayouts = 256;
    int liveLayouts = 0;
    for (int i = 0; i < cap; i++) {
        if (!slots[i].occupied || !slots[i].layout) {
            continue;
        }
        if (frame > kLayoutKeepFrames &&
            slots[i].lastUsed + kLayoutKeepFrames < frame) {
            TextLayoutRelease(slots[i].layout);
            slots[i].layout = nullptr;
        } else {
            liveLayouts++;
        }
    }
    if (liveLayouts > kMaxLiveLayouts) {
        for (int i = 0; i < cap && liveLayouts > kMaxLiveLayouts; i++) {
            if (slots[i].occupied && slots[i].layout &&
                slots[i].lastUsed < frame) {
                TextLayoutRelease(slots[i].layout);
                slots[i].layout = nullptr;
                liveLayouts--;
            }
        }
    }

    TextMeasSlot* old = slots;
    int oldCap = cap;
    // Do not rebuild the table until it is large. Compacting every frame
    // that aged one slot out of a 90-frame window was the hitch on editor
    // scroll-back: alloc, rehash, and Release of every line just left, then
    // CreateTextLayout of the same lines on the way up. 4096 unique runs is
    // a long document's visible band visited several times over.
    const int kMaxKeep = 4096;
    if (c->used <= kMaxKeep) {
        return;
    }
    const uint32_t kKeep = 90;
    int keep = 0;
    int keepNow = 0;
    for (int i = 0; i < oldCap; i++) {
        if (!old[i].occupied) {
            continue;
        }
        if (old[i].lastUsed == frame) {
            keepNow++;
        }
        if (old[i].lastUsed + kKeep >= frame) {
            keep++;
        }
    }
    // A burst that filled the table in fewer than 90 frames still has to
    // shed something; keep only this frame's runs rather than none.
    uint32_t minKeep = (keep > kMaxKeep && keepNow > 0)
                           ? frame
                           : (frame > kKeep ? frame - kKeep : 1);
    if (minKeep == frame) {
        keep = keepNow;
    }
    if (keep == c->used) {
        return;
    }
    int newCap = c->cap;
    if (keep * 4 < newCap && newCap > 256) {
        newCap = 256;
        while (newCap < keep * 2) {
            newCap *= 2;
        }
    }
    TextMeasSlot* neu = AllocArray<TextMeasSlot>(newCap);
    if (!neu) {
        return;
    }
    c->slots = neu;
    c->cap = newCap;
    c->used = 0;
    for (int i = 0; i < oldCap; i++) {
        if (!old[i].occupied) {
            continue;
        }
        if (old[i].lastUsed < minKeep) {
            TextMeasFreeSlot(&old[i]);
            continue;
        }
        TextMeasInsertMove(c, &old[i]);
    }
    Free(nullptr, old);
}

void TextMeasClear(PaintCtx* ctx) {
    if (!ctx) {
        return;
    }
    TextMeasCache* c = &ctx->textCache;
    TextMeasSlot* slots = (TextMeasSlot*)c->slots;
    if (slots) {
        for (int i = 0; i < c->cap; i++) {
            if (slots[i].occupied) {
                TextMeasFreeSlot(&slots[i]);
            }
        }
        Free(nullptr, slots);
    }
    c->slots = nullptr;
    c->cap = 0;
    c->used = 0;
    c->frame = 0;
}

// Create or reuse a cached shaped run. Caller must TextLayoutRelease.
// `outCached` says whether the cache took a reference of its own, i.e. whether
// the run outlives the caller's; see El::laidLayout.
// `align` is the run's text_align; a run that does not wrap keeps `maxW`
// when it has one, since that is the box its line is aligned in.
static TextLayout* TextMeasLayout(PaintCtx* ctx, Str s, float fontSize,
                                  float maxW, bool wrap, uint16_t weight,
                                  float lineH, Size* outSize,
                                  bool* outCached = nullptr,
                                  TextAlign align = TextAlign::Left,
                                  TextFontRanges fonts = {}) {
    if (outCached) {
        *outCached = false;
    }
    if (outSize) {
        outSize->w = 0;
        outSize->h =
            fontSize > 0 ? fontSize * (lineH > 0 ? lineH : kLineHeight) : 16.f;
    }
    if (!ctx || !ctx->pa || !s.s || len(s) <= 0) {
        return nullptr;
    }
    // A run that does not wrap is the same size whatever width it was
    // measured against, which is why the cache key drops maxW for one. The
    // shaped run is not: the platform lays it out inside a box of that width
    // and draws it clipped to the box. Shaping it unconstrained is what makes
    // the key's premise true — a table cell whose min-content width was asked
    // for at one pixel would otherwise keep the one-pixel run it was given,
    // and paint a one-pixel smear where its text belongs. `truncate` does its
    // own cutting at paint time, against the box layout settled on.
    uint8_t alignKey = (uint8_t)align;
    if (!wrap && align == TextAlign::Left) {
        maxW = 0;
    }
    TextMeasCache* c = &ctx->textCache;
    TextMeasSlot* hit = TextMeasFind(c, s, fontSize, maxW, wrap, weight, lineH,
                                     nullptr, alignKey, fonts);
    if (hit && hit->layout) {
        hit->lastUsed = c->frame;
        if (outCached) {
            *outCached = true;
        }
        if (outSize) {
            outSize->w = hit->w;
            outSize->h = hit->h;
        }
        TextLayoutAddRef(hit->layout);
        return hit->layout;
    }
    Size size = {};
    TextFontRanges previousFonts = ctx->textFontRanges;
    ctx->textFontRanges = fonts;
    TextLayout* layout = TextLayoutNew(ctx, s, fontSize, maxW, wrap, weight,
                                       lineH, &size, align);
    ctx->textFontRanges = previousFonts;
    if (!layout) {
        return nullptr;
    }
    if (outSize) {
        *outSize = size;
    }
    TextMeasSlot* sl =
        TextMeasInsert(ctx, s, fontSize, maxW, wrap, weight, lineH, size.w,
                       size.h, layout, alignKey, fonts);
    if (outCached) {
        *outCached = sl != nullptr;
    }
    return layout;
}

// The size alone, which is all the layout pass ever wants. Going through
// TextMeasLayout for it took a reference on the shaped run and gave it back
// one line later, and an IDWriteTextLayout's AddRef/Release pair is two
// interlocked ops on a shared cache line — 3% of a story frame, because
// taffy asks a text leaf for its size several times per pass and there are
// hundreds of them. On a cache hit the slot already holds the answer.
Size MeasureText(PaintCtx* ctx, Str s, float fontSize, float maxW, bool wrap,
                 int weight, float lineH) {
    Size size = {};
    size.h = fontSize > 0 ? fontSize * (lineH > 0 ? lineH : kLineHeight) : 16.f;
    if (!ctx || !ctx->pa || !s.s || len(s) <= 0) {
        return size;
    }
    // Same premise as TextMeasLayout: a run that does not wrap measures the
    // same whatever width it was asked about, so the key drops maxW for one.
    if (!wrap) {
        maxW = 0;
    }
    TextMeasCache* c = &ctx->textCache;
    TextMeasSlot* hit = TextMeasFind(c, s, fontSize, maxW, wrap,
                                     (uint16_t)weight, lineH, nullptr);
    if (hit) {
        hit->lastUsed = c->frame;
        size.w = hit->w;
        size.h = hit->h;
        return size;
    }
    TextLayout* layout = TextMeasLayout(ctx, s, fontSize, maxW, wrap,
                                        (uint16_t)weight, lineH, &size);
    if (layout) {
        TextLayoutRelease(layout);
    }
    return size;
}

bool TextMeasureAdvance(PaintCtx* ctx, Str text, float fontSize, uint16_t font,
                        float* out, TextFontRanges fonts) {
    if (!len(text)) {
        *out = 0.f;
        return true;
    }
    Size size = {};
    TextLayout* layout = TextMeasLayout(ctx, text, fontSize, 0, false, font, 0,
                                        &size, nullptr, TextAlign::Left, fonts);
    if (!layout) return false;
    TextLayoutRelease(layout);
    *out = size.w;
    return true;
}

bool TextPointAt(PaintCtx* ctx, Str s, float fontSize, float maxW, bool wrap,
                 int off, float* outX, float* outY, float* outH, uint16_t font,
                 float lineHeight, bool lineEndAffinity) {
    if (!ctx) {
        return false;
    }
    // An empty line has no layout to measure, and asking for one would fail;
    // the only point in it is its start.
    if (len(s) <= 0) {
        *outX = 0;
        *outY = 0;
        *outH = fontSize;
        return true;
    }
    uint16_t weight = font;
    off = ClampI(off, 0, len(s));
    TextLayout* tl = TextMeasLayout(ctx, s, fontSize, maxW, wrap, weight,
                                    lineHeight, nullptr);
    if (!tl) {
        return false;
    }
    bool ok =
        TextLayoutPointAt(tl, s, wrap, off, outX, outY, outH, lineEndAffinity);
    TextLayoutRelease(tl);
    return ok;
}

bool TextLayoutPointAt(TextLayout* tl, Str s, bool wrap, int off, float* outX,
                       float* outY, float* outH, bool lineEndAffinity) {
    if (TextLayoutCaretPoint(tl, s, off, lineEndAffinity || off == len(s), outX,
                             outY, outH)) {
        return true;
    }
    Bounds r[32] = {};
    bool ok = false;
    if (off > 0 && (lineEndAffinity || off == len(s))) {
        // The trailing edge of everything before it, the way the caret is
        // placed.
        // Limit a wrapped run's query to its final character so the caret
        // can reach rows beyond the rectangle buffer.
        int start = wrap ? Utf8Prev(s, off) : 0;
        int n = TextLayoutRangeRects(tl, s, start, off, r, 32);
        if (n == 0 && start > 0) {
            n = TextLayoutRangeRects(tl, s, 0, off, r, 32);
        }
        if (n > 0) {
            *outX = r[n - 1].x + r[n - 1].w;
            *outY = r[n - 1].y;
            *outH = r[n - 1].h;
            ok = true;
        }
    } else {
        // The leading edge of what follows. At a soft-wrap boundary this is
        // the start of the next visual row; the prefix branch above is the
        // trailing edge of the previous one.
        int n = TextLayoutRangeRects(tl, s, off, len(s), r, 32);
        if (n > 0) {
            *outX = r[0].x;
            *outY = r[0].y;
            *outH = r[0].h;
            ok = true;
        }
    }
    return ok;
}

int TextIndexAt(PaintCtx* ctx, Str s, float fontSize, float maxW, bool wrap,
                float relX, float relY, uint16_t font, float lineHeight,
                TextAlign align) {
    TextLayout* layout = TextMeasLayout(ctx, s, fontSize, maxW, wrap, font,
                                        lineHeight, nullptr, nullptr, align);
    if (!layout) {
        return 0;
    }
    int off = TextLayoutHitPoint(layout, s, relX, relY);
    TextLayoutRelease(layout);
    return off;
}

// The marked range's underline: the same rects the selection quad is built
// from, one device pixel tall at the bottom of each. Rust hands the run an
// UnderlineStyle instead, which the shaper draws; the rects land in the same
// place and cost no new text machinery.
// The squiggle a wavy underline is: GPUI's underline shader draws a sine
// across a box three thicknesses tall, WAVE_FREQUENCY 2 and WAVE_HEIGHT_RATIO
// 0.8 — a period of 9 thicknesses and an amplitude of 0.8 of one — stroked
// at the thickness. Here it is a polyline through that sine, one path so the
// joins are the stroke's own. `y` is the centre line of the wave.
static void PaintWavyRun(PaintCtx* ctx, float x, float y, float w, Rgba color,
                         float thickness = 1.f) {
    const float kPeriod = 9.f * thickness;
    const float kAmp = 0.8f * thickness;
    if (w <= 0 || thickness <= 0) {
        return;
    }
    Path* p = PathNew(ctx, false);
    if (!p) {
        return;
    }
    // A sample a pixel apart follows the curve closely enough at any
    // thickness a text decoration has.
    const float kTwoPi = 6.28318530718f;
    PathMoveTo(p, x, y);
    for (float at = 1.f;; at += 1.f) {
        float t = at < w ? at : w;
        PathLineTo(p, x + t, y + kAmp * sinf(kTwoPi * t / kPeriod));
        if (!(at < w)) {
            break;
        }
    }
    PathStroke(ctx, p, thickness, color);
    PathFree(p);
}

void PaintTextUnderline(PaintCtx* ctx, Str s, float fontSize, float maxW,
                        bool wrap, uint16_t weight, float lineH, float x,
                        float y, int u8a, int u8b, Rgba color, bool wavy,
                        TextAlign align, float thickness,
                        TextFontRanges fonts) {
    // A zero thickness is no line, as GPUI's snap_stroke keeps zero at zero.
    if (!ctx || !ctx->rt || color.a == 0 || u8a >= u8b || thickness <= 0) {
        return;
    }
    TextLayout* layout = TextMeasLayout(ctx, s, fontSize, maxW, wrap, weight,
                                        lineH, nullptr, nullptr, align, fonts);
    if (!layout) {
        return;
    }
    Bounds rects[32] = {};
    int n = TextLayoutRangeRects(layout, s, u8a, u8b, rects, 32);
    // Just under the glyphs rather than at the foot of the line box, which is
    // where a shaper puts an underline and where the leading would otherwise
    // drop it out of the field altogether.
    float baseline = TextLayoutBaseline(layout);
    for (int i = 0; i < n; i++) {
        float ux = x + rects[i].x;
        float uy = y + rects[i].y + baseline + 1.f;
        if (wavy) {
            // underline_bounds: a wavy line's box is three thicknesses tall
            // from where a solid one starts, and the wave runs along its
            // middle.
            PaintWavyRun(ctx, ux, uy + 1.5f * thickness, rects[i].w, color,
                         thickness);
        } else {
            CanvasFillRect(ctx, ux, uy, rects[i].w, thickness, color);
        }
    }
    TextLayoutRelease(layout);
}

int WhitespaceMarksVisit(Str s, float spaceMarkW, WhitespaceRectsFn rects,
                         WhitespaceMarkFn emit, void* ud) {
    if (!s.s || !rects) {
        return 0;
    }
    int n = 0;
    for (int i = 0; i < len(s); i++) {
        char c = s.s[i];
        if (c != ' ' && c != '\t') {
            continue;
        }
        Bounds r = {};
        if (rects(ud, i, i + 1, &r, 1) <= 0) {
            continue;
        }
        WhitespaceMark m;
        m.off = i;
        m.tab = c == '\t';
        m.tabWidth = m.tab ? r.w : 0.f;
        // (start_x + end_x).half() - space.width.half() for a space; start_x
        // for a tab.
        m.x = m.tab ? r.x : r.x + r.w * 0.5f - spaceMarkW * 0.5f;
        // The mark is centred in the character's line box. A range rect's y
        // is where the hit test put the glyph run's top, which DirectWrite
        // puts below the box's top by the leading; the lines of one run are
        // all one height, so the box is the one that y falls in.
        m.h = r.h;
        m.y = r.h > 0 ? floorf((r.y + 0.01f) / r.h) * r.h : r.y;
        if (emit) {
            emit(ud, &m);
        }
        n++;
    }
    return n;
}

int IndentGuideXs(float indentWidth, int indentCount, int tabSize, float* out,
                  int max) {
    if (tabSize <= 0 || indentCount <= 0) {
        return 0;
    }
    int n = 0;
    for (int offset = 0; offset < indentCount && n < max; offset += tabSize) {
        out[n++] = indentWidth * (float)offset / (float)tabSize;
    }
    return n;
}

// indent_guides over a painted run: a one-pixel line one line box tall at
// each guide, Rust's PathBuilder::stroke(px(1.)) from the line's top to
// `line_height` below it.
static void PaintTextIndentGuides(PaintCtx* ctx, El* e, float font) {
    int tab = e->indentGuideTab;
    if (!ctx || !ctx->rt || tab <= 0 || e->indentGuideCount <= 0) {
        return;
    }
    // measure_indent_width: `tab_size` spaces, shaped in the run's font.
    char spaces[256];
    memset(spaces, ' ', (size_t)tab);
    TextLayout* layout =
        TextMeasLayout(ctx, Str(spaces, tab), font, 0, false, ElTextWeight(e),
                       e->style.lineHeight, nullptr);
    if (!layout) {
        return;
    }
    Size sz = TextLayoutSize(layout);
    TextLayoutRelease(layout);
    float xs[64];
    int n = IndentGuideXs(sz.w, e->indentGuideCount, tab, xs, 64);
    for (int i = 0; i < n; i++) {
        CanvasFillRect(ctx, e->x + xs[i], e->y, 1, sz.h, e->indentGuideColor);
    }
}

struct WhitespacePaint {
    PaintCtx* ctx;
    TextLayout* layout;
    Str text;
    float x, y;
    float font;
    int weight;
    Rgba color;
};

static int WhitespacePaintRects(void* ud, int lo, int hi, Bounds* out,
                                int max) {
    auto* p = (WhitespacePaint*)ud;
    return TextLayoutRangeRects(p->layout, p->text, lo, hi, out, max);
}

static void WhitespacePaintMark(void* ud, const WhitespaceMark* m) {
    auto* p = (WhitespacePaint*)ud;
    // input/element.rs layout_whitespace_indicators: "•" at half the text
    // size, "→" at the text size, each painted into the character's line box
    // (ShapedLine::paint centres a glyph in the line height it is given).
    float font = m->tab ? p->font : p->font * 0.5f;
    Str mark = m->tab ? StrL("\xE2\x86\x92") : StrL("\xE2\x80\xA2");
    float mult = m->h > 0 && font > 0 ? m->h / font : 0.f;
    float x = p->x + m->x;
    float y = p->y + m->y;
    if (m->tab) {
        if (m->tabWidth <= 0.f) return;
        CanvasPushClip(p->ctx, x, y, m->tabWidth, m->h);
    }
    DrawTextAt(p->ctx, mark, x, y, 0, m->h, font, p->color, false, false, -1.f,
               p->weight, mult);
    if (m->tab) CanvasPopClip(p->ctx);
}

// show_whitespaces over a painted run: LineLayout::paint's second half.
static void PaintTextWhitespaces(PaintCtx* ctx, Str s, float fontSize,
                                 float maxW, bool wrap, uint16_t weight,
                                 float lineH, float x, float y, Rgba color,
                                 TextAlign align) {
    if (!ctx || !ctx->rt || color.a == 0 || !s.s || len(s) <= 0) {
        return;
    }
    TextLayout* layout = TextMeasLayout(ctx, s, fontSize, maxW, wrap, weight,
                                        lineH, nullptr, nullptr, align);
    if (!layout) {
        return;
    }
    // indicators.space.width: the shaped mark's advance, which is what
    // centres it in the space.
    float spaceMarkW = 0;
    TextLayout* dot = TextMeasLayout(ctx, StrL("\xE2\x80\xA2"), fontSize * 0.5f,
                                     0, false, weight, 0, nullptr);
    if (dot) {
        spaceMarkW = TextLayoutSize(dot).w;
        TextLayoutRelease(dot);
    }
    WhitespacePaint p = {ctx, layout, s, x, y, fontSize, weight, color};
    WhitespaceMarksVisit(s, spaceMarkW, WhitespacePaintRects,
                         WhitespacePaintMark, &p);
    TextLayoutRelease(layout);
}

void PaintTextRange(PaintCtx* ctx, Str s, float fontSize, float maxW, bool wrap,
                    uint16_t weight, float lineH, float x, float y, int u8a,
                    int u8b, Rgba color, TextAlign align) {
    if (!ctx || !ctx->rt || color.a == 0) {
        return;
    }
    if (u8a > u8b) {
        int t = u8a;
        u8a = u8b;
        u8b = t;
    }
    if (u8a == u8b) {
        return;
    }
    TextLayout* layout = TextMeasLayout(ctx, s, fontSize, maxW, wrap, weight,
                                        lineH, nullptr, nullptr, align);
    if (!layout) {
        return;
    }
    // One rect per line the selection covers; 32 is more lines than any
    // selectable text block here has.
    Bounds rects[32] = {};
    int n = TextLayoutRangeRects(layout, s, u8a, u8b, rects, 32);
    for (int i = 0; i < n; i++) {
        CanvasFillRect(ctx, x + rects[i].x, y + rects[i].y, rects[i].w,
                       rects[i].h, color);
    }
    TextLayoutRelease(layout);
}

float TextAlignedRowLeft(TextAlign align, float alignWidth, float width) {
    switch (align) {
        case TextAlign::Center:
            return (alignWidth - width) / 2.f;
        case TextAlign::Right:
            return alignWidth - width;
        default:
            return 0.f;
    }
}

int TextGlyphBoxes(TextLayout* layout, Str text, Vec<TextGlyphBox>* out) {
    if (!out) {
        return 0;
    }
    int before = len(out);
    if (!layout) {
        return 0;
    }
    // Each character's box as the backend shaped it -- aligned already, since
    // the layout was made with its alignment. A row index is the line the
    // glyph stands on, counting empty lines, which is top / line height:
    // distinct tops would collapse "aa\\n\\nbb" onto two rows.
    float lineH = 0;
    for (int at = 0; at < len(text);) {
        uint32_t cp = 0;
        int bytes = Utf8At(text, at, &cp);
        bytes = bytes > 0 ? bytes : 1;
        Bounds rect = {};
        int n = TextLayoutRangeRects(layout, text, at, at + bytes, &rect, 1);
        if (n < 1 || rect.w <= 0) {
            // A line break belongs to the copy range and to no glyph. Other
            // text with no glyph of its own is drawn by the glyph before it.
            bool lineBreak = cp == '\n' || cp == '\r';
            if (!lineBreak && len(out) > before) {
                (*out)[len(out) - 1].hi = at + bytes;
            }
            at += bytes;
            continue;
        }
        if (!(lineH > 0) && rect.h > 0) {
            lineH = rect.h;
        }
        TextGlyphBox g;
        g.lo = at;
        g.hi = at + bytes;
        g.row = 0;
        g.left = rect.x;
        g.right = rect.x + rect.w;
        g.top = rect.y;
        g.h = rect.h;
        VecAppend(*out, g);
        at += bytes;
    }
    if (lineH > 0) {
        for (int i = before; i < len(out); i++) {
            (*out)[i].row = (int)floorf(((*out)[i].top / lineH) + 0.5f);
        }
    }
    return len(out) - before;
}

int TextRangeBoxes(const TextGlyphBox* glyphs, int n, int lo, int hi,
                   Vec<TextGlyphBox>* out) {
    if (!out) {
        return 0;
    }
    int before = len(out);
    for (int i = 0; i < n; i++) {
        const TextGlyphBox& g = glyphs[i];
        if (g.hi > lo && g.lo < hi) {
            VecAppend(*out, g);
        }
    }
    TextGlyphBox* hits = out->els + before;
    int nHits = len(out) - before;
    // By row, then left to right, which is how right-to-left text that paints
    // in the reverse order of its text joins up.
    for (int i = 1; i < nHits; i++) {
        TextGlyphBox key = hits[i];
        int j = i - 1;
        while (j >= 0 && (hits[j].row > key.row || (hits[j].row == key.row &&
                                                    hits[j].left > key.left))) {
            hits[j + 1] = hits[j];
            j--;
        }
        hits[j + 1] = key;
    }
    int write = 0;
    for (int i = 0; i < nHits; i++) {
        if (write > 0 && hits[write - 1].row == hits[i].row &&
            hits[i].left <= hits[write - 1].right) {
            TextGlyphBox& last = hits[write - 1];
            last.right = std::max(last.right, hits[i].right);
            last.lo = std::min(last.lo, hits[i].lo);
            last.hi = std::max(last.hi, hits[i].hi);
            continue;
        }
        hits[write++] = hits[i];
    }
    out->len = before + write;
    return write;
}

void PaintTextRangeBoxes(PaintCtx* ctx, Str s, float fontSize, float maxW,
                         bool wrap, uint16_t weight, float lineH, float x,
                         float y, int lo, int hi, Rgba color, TextAlign align) {
    if (!ctx || !ctx->rt || color.a == 0 || hi <= lo) {
        return;
    }
    TextLayout* layout = TextMeasLayout(ctx, s, fontSize, maxW, wrap, weight,
                                        lineH, nullptr, nullptr, align);
    if (!layout) {
        return;
    }
    Vec<TextGlyphBox> glyphs;
    Vec<TextGlyphBox> boxes;
    TextGlyphBoxes(layout, s, &glyphs);
    TextRangeBoxes(glyphs.els, len(glyphs), lo, hi, &boxes);
    for (int i = 0; i < len(boxes); i++) {
        const TextGlyphBox& b = boxes[i];
        CanvasFillRect(ctx, x + b.left, y + b.top, b.right - b.left, b.h,
                       color);
    }
    TextLayoutRelease(layout);
}

// ─── layout ───────────────────────────────────────────────────────────────
//
// The element tree is laid out by src/taffy — the C++ port of the taffy crate
// GPUI itself uses — rather than by an engine of its own. Each frame the El
// tree is translated into a taffy tree, taffy computes it, and the results
// are written back onto the El nodes.
//
// What taffy does not model, and this layer still does:
//
//   - `fixed`: out-of-flow in *window* coordinates. Those elements are
//     re-parented onto the root taffy node as absolutely positioned children,
//     so their insets resolve against the window rather than their El parent.
//   - `anchorBelow` / `anchorAbove` / `anchorCenterX` and the `relative(f)`
//     halves of `left` / `right`: positioning rules gpui-kit has and CSS
//     does not. They move an already-laid-out subtree afterwards, which is
//     what the old engine did too.
//   - `scrollX` / `scrollY`: taffy lays a scroll container's content out at
//     the origin and reports how big it is; the offset is applied to the
//     in-flow children as their absolute positions are accumulated.
//   - text, icon, image and progress sizing, which reach the port through a
//     taffy measure function the way Rust's `request_measured_layout` does.
//
// Two deliberate differences from what `Style::to_taffy` does in Rust, both
// of them recorded in port-status.md:
//
//   - `border` is not given to taffy, so a border still paints over the box
//     rather than reserving space inside it. That is what this tree's widgets
//     were built against; giving taffy the widths would move content by the
//     border width everywhere at the same time as the engine changed.
//   - `maxW` / `maxH` are plain floats whose default of 1e9 means "unset" and
//     maps to auto. `minW` / `minH` default to kAuto, so an element that
//     names no minimum gets CSS's content-based automatic minimum size and an
//     element that says `MinW(0)` gets the zero it asked for.

// ─── the layout cache ────────────────────────────────────────────────────
//
// The taffy tree is kept between frames and reconciled against the element
// tree rather than rebuilt from nothing, because taffy's own per-node cache
// is the thing worth keeping: a node whose style and content are the ones it
// had last frame answers `PerformChildLayout` out of that cache and its
// subtree is not walked at all. Rebuilding the tree threw the cache away
// every frame, which is why 66% of a story frame was inside
// `ComputeRootLayout` with nothing on the page having changed.
//
// The element tree has no identity to key on — an `El` is built afresh out of
// the frame arena every frame and `El::Click(id)` names only the handful of
// boxes that hit-test — so the key is position: the nth child of the nth
// child is the same node as last frame if the kinds still match. Where they
// do not, that subtree is dropped and built again, which is what a page
// switch does.
//
// What makes a node dirty, and nothing else does:
//
//   - its `taffy::Style` differs from the one the node carries (`operator==`
//     on Style is the derive Rust has and this port had left out), or
//   - it is a measured leaf whose measurement inputs differ — the text, the
//     font, the weight, the line height, the wrap, an image's natural size.
//     A hover that only recolours a box changes neither, so a hovered row
//     costs no layout at all.
//
// `__layout_reuse=off` (or `GPUI_LAYOUT_REUSE=off`) turns it back into the
// old behaviour by resetting the cache every frame, which is the first
// thing to try if a frame ever comes out laid out stale.

// What a node needs to know about its element, kept beside taffy rather than
// in it: `SetNodeContext` marks a node dirty, so handing taffy this frame's
// `El*` would undo the caching it is there to protect. The record is the
// node's context, set once when the node is made, and its fields are updated
// in place.
// One question taffy asked a measured leaf, and the answer it was given.
struct LayoutMeasureAsked {
    taffy::SizeFOpt known;
    taffy::SizeAvail avail;
    // A text run's measured width (TextMeasureWidth), which with `known` is
    // all its answer depends on; two text questions compare on these alone.
    // `avail` is still kept whole, to ask the question again.
    float textW = 0;
    bool text = false;
    taffy::SizeF size;
};

// A leaf is asked a handful of things per pass (min-content, max-content,
// the definite width), and the same ones frame after frame.
static const int kLayoutMeasureLog = 4;

struct LayoutNode {
    El* el = nullptr;
    // What the measure function last read off the element. Zero for a node
    // that is not a measured leaf.
    uint64_t measKey = 0;
    uint8_t kind = 0;
    // Every distinct question answered since the node was last dirtied:
    // whatever taffy cached for it, and for the nodes above it, was built
    // from these answers and no others. When the content changes, the new
    // content is asked the same questions; if it gives the same answers the
    // node stays clean (gpui-fast's retained layout keeps a price ticking
    // in a table cell from laying out the table). More questions than the
    // log holds and nothing can be proved, so the node is dirtied.
    LayoutMeasureAsked asked[kLayoutMeasureLog];
    uint8_t askedCount = 0;
    bool askedOverflow = false;
    uint8_t askedFlags = 0;
    bool hasBaseline = false;
};

static void LayoutMeasureLogReset(LayoutNode* rec) {
    rec->askedCount = 0;
    rec->askedOverflow = false;
}

struct LayoutCache {
    taffy::TaffyTree tree;
    bool ready = false;
    taffy::NodeId root = {};
    bool hasRoot = false;
    float dpi = 0;
    // Every record ever made, and the ones ready to be handed out again.
    Vec<LayoutNode*> pool;
    Vec<LayoutNode*> spare;
    // What the last reconcile did, for GPUI_FRAME_BENCH.
    LayoutCacheStats stats;
};

// The fixed elements found while building this frame's tree, which are
// re-parented onto the root.
static Vec<El*> gLayoutFixed;

// The tree a MeasureEl runs in. It is reset per call — a measure builds an
// element tree of its own that has nothing to do with the last one — so it
// keeps the node slots and the records and nothing else.
static LayoutCache gMeasureCache;

// How many passes over gMeasureCache are under way. An element that rebuilds
// part of itself at prepaint lays it out in that cache, and so must not do it
// from inside a pass that is already using it.
static int gMeasureDepth = 0;
// LayoutElIn calls, outermost included. A virtual list lays its rows out
// from prepaint, inside the frame's layout; only the outermost pass publishes
// the named-group boxes the next frame reads.
static int gLayoutDepth = 0;

static uint64_t MixGroupPath(uint64_t path, int index) {
    uint64_t mixed =
        path ^ ((uint64_t)(uint32_t)index + 1) * 0x9E3779B185EBCA87ull;
    mixed *= 1099511628211ull;
    return mixed ? mixed : 1;
}

static uint32_t GroupIdHash(Str id) {
    if (!id.s || len(id) == 0) return 0;
    uint32_t h = Fnv1a32(kFnv1aBasis32, id.s, (size_t)len(id));
    return h ? h : 1;
}

bool LayoutInScratchPass() {
    return gMeasureDepth > 0;
}

// Move a laid-out subtree without re-running layout. Positions are absolute,
// so shifting the origin shifts every descendant by the same delta; sizes are
// unaffected.
static void TranslateSubtree(El* e, float dx, float dy) {
    for (El* c = e->first; c; c = c->next) {
        // A fixed element was placed against the window, not against whatever
        // holds it, so sliding an ancestor into place must leave it where it
        // is — and its own subtree with it.
        if (c->style.fixed) {
            continue;
        }
        c->x += dx;
        c->y += dy;
        TranslateSubtree(c, dx, dy);
    }
}

// Move an element that has already been laid out to a new origin.
void LayoutMoveEl(El* c, float cx, float cy) {
    float dx = cx - c->x;
    float dy = cy - c->y;
    if (dx == 0 && dy == 0) {
        return;
    }
    c->x = cx;
    c->y = cy;
    TranslateSubtree(c, dx, dy);
}

// gpui img(..): the box an image takes. Its own pixels are the natural size,
// at one DIP per pixel; a width or a height given by the document wins and the
// other side follows the aspect ratio, which is what html.rs reads out of the
// width / height attributes. Wider than the space it has, it shrinks to fit —
// max_w(relative(1.)) with object_fit(Contain), the pair node.rs gives a
// markdown image.
//
// An image with no size to measure is its alt text instead, measured here so
// the line it sits in is the right height for it.

// The picture's own size, whichever of the two kinds it is: a bitmap's pixels
// or a vector's viewBox. Zero when there is nothing to measure — a fetch
// still running, a missing asset, a format the platform does not read.
static Size ImageNaturalSize(PaintCtx* ctx, El* e) {
    ImageLookup lookup = ImageLookup::Of(ctx, e ? e->imageCache : EntityId{});
    RenderImage* img = ImageForSource(lookup, e->imageSource);
    if (img) {
        return RenderImageSizePx(img);
    }
    int opsLen = 0;
    const uint8_t* ops = ImageVectorForSource(lookup, e->imageSource, &opsLen);
    Size vb = {};
    if (ops && DrawOpsViewBox(ops, opsLen, &vb)) {
        return vb;
    }
    return {};
}

Size InlineImageExtent(Size intrinsic, float lineH, float wrapW) {
    if (intrinsic.w <= 0 || intrinsic.h <= 0) {
        float side = lineH * 0.75f;
        if (side < 1.f) {
            side = 1.f;
        }
        return {side, side};
    }
    float w = intrinsic.w;
    float h = intrinsic.h;
    if (wrapW > 0 && w > wrapW) {
        h *= wrapW / w;
        w = wrapW;
    }
    return {w, h};
}

static Size LayoutImageSize(PaintCtx* ctx, El* e, float wSpec, float hSpec,
                            float availW, float font) {
    Size px = ImageNaturalSize(ctx, e);
    float lineH = font > 0 ? font * kLineHeight : 0;
    // inline_flow.rs layout_measured_flow: a width in percent is of the wrap.
    // Without a wrap the fraction is unset, and the picture keeps its own
    // size. A height in percent stays of the line, as image_size does.
    if (wSpec <= 0 && e->style.widthFrac > 0 && availW > 0) {
        wSpec = availW * e->style.widthFrac;
    }
    if (hSpec <= 0 && e->style.heightFrac > 0 && lineH > 0) {
        hSpec = lineH * e->style.heightFrac;
    }
    if (wSpec <= 0 && hSpec <= 0 && e->imageUnsized) {
        return InlineImageExtent(px, lineH, availW);
    }
    if (px.w <= 0 || px.h <= 0) {
        if (e->imageLoadState == ImageLoadState::Loading) {
            float w = wSpec > 0 ? wSpec : 0;
            float h = hSpec > 0 ? hSpec : 0;
            // image_size: one named side and no intrinsic size uses the line
            // for the other, so a loading picture with a width is as tall as
            // its line rather than empty.
            if (w > 0 && h <= 0) h = lineH;
            if (h > 0 && w <= 0) w = h;
            return {w, h};
        }
        Size text =
            MeasureText(ctx, e->text, font, availW > 0 ? availW : 0,
                        e->style.wrap, ElTextWeight(e), e->style.lineHeight);
        float w = wSpec > 0 ? wSpec : text.w;
        float h = hSpec > 0 ? hSpec : text.h;
        if (wSpec > 0 && hSpec <= 0) h = lineH > 0 ? lineH : h;
        if (hSpec > 0 && wSpec <= 0) w = hSpec;
        return {w, h};
    }
    float aspect = px.h / px.w;
    float w = wSpec > 0 ? wSpec : (hSpec > 0 ? hSpec / aspect : px.w);
    if (wSpec <= 0 && availW > 0 && w > availW) {
        w = availW;
    }
    float h = hSpec > 0 ? hSpec : w * aspect;
    if (wSpec > 0 && hSpec > 0) {
        h = hSpec;
    }
    if (availW > 0 && w > availW) {
        h *= availW / w;
        w = availW;
    }
    return {w, h};
}

// ─── style translation ───────────────────────────────────────────────────

// A gpui length: kAuto means "as big as the content", kFill means "as big as
// the box holding it" (a full-width percentage), anything else is DIPs.
static taffy::Dimension ToDim(float v, float frac) {
    if (frac > 0) {
        return taffy::Dimension::Percent(frac);
    }
    if (v == kFill) {
        return taffy::Dimension::Percent(1.0f);
    }
    if (v == kAuto || v < 0) {
        return taffy::Dimension::Auto();
    }
    return taffy::Dimension::Length(v);
}

// A min-width / min-height: kAuto is the content-based automatic minimum,
// anything else is the length it says, zero included.
static taffy::Dimension ToMinDim(float v) {
    // kFill is `min_w_full()`: relative(1.), as it is for a width.
    return ToDim(v, 0);
}

static taffy::LengthPercentageAuto ToInset(float v, float rel) {
    // The pixel and the `relative(f)` halves of one inset cannot both reach
    // taffy without a calc() node, so a mixed pair is finished off by
    // PlaceAnchored below and only the plain cases are handed over here. A
    // `relative(f)` with no pixels beside it is a plain percentage, and has
    // to reach taffy as one: a box inset on both sides by them is sized by
    // the pair, which a move after layout cannot do.
    if (rel != 0) {
        if (v == kAuto || v == 0) {
            return taffy::LengthPercentageAuto::Percent(rel);
        }
        return taffy::LengthPercentageAuto::Auto();
    }
    if (v == kAuto) {
        return taffy::LengthPercentageAuto::Auto();
    }
    return taffy::LengthPercentageAuto::Length(v);
}

// A top or bottom inset. PlaceAnchored only finishes the horizontal
// `relative(f)` halves, so a vertical one with no pixel part beside it —
// `top_1_2()`, `bottom(relative(f))` — goes to taffy as the percentage it
// is, which resolves against the parent's height as gpui's does.
static taffy::LengthPercentageAuto ToInsetY(float v, float rel) {
    if (rel != 0 && (v == kAuto || v == 0)) {
        return taffy::LengthPercentageAuto::Percent(rel);
    }
    return ToInset(v, rel);
}

static taffy::Overflow ToTaffyOverflow(Overflow o) {
    switch (o) {
        case Overflow::Hidden:
            return taffy::Overflow::Hidden;
        case Overflow::Scroll:
            return taffy::Overflow::Scroll;
        default:
            return taffy::Overflow::Visible;
    }
}

// `items_start` / `items_end` are FlexStart / FlexEnd in gpui's Styled,
// while `self_start` / `self_end` are Start / End; the two differ in a
// wrap-reverse line, so the item-level ones say which they are.
static taffy::AlignItems ToTaffyAlignItems(FlexAlign a, bool self) {
    using K = taffy::AlignItemsKeyword;
    switch (a) {
        case FlexAlign::Start:
            return taffy::AlignItems{self ? K::Start : K::FlexStart};
        case FlexAlign::Center:
            return taffy::AlignItems{K::Center};
        case FlexAlign::End:
            return taffy::AlignItems{self ? K::End : K::FlexEnd};
        case FlexAlign::Baseline:
            return taffy::AlignItems{K::Baseline};
        case FlexAlign::Stretch:
            return taffy::AlignItems{K::Stretch};
        default:
            // Unset is normal, so taffy applies the layout mode's default
            // rather than an explicit stretch.
            return taffy::AlignItems{K::Normal};
    }
}

static taffy::FlexDirection ToTaffyFlexDir(FlexDir d) {
    switch (d) {
        case FlexDir::Col:
            return taffy::FlexDirection::Column;
        case FlexDir::RowReverse:
            return taffy::FlexDirection::RowReverse;
        case FlexDir::ColReverse:
            return taffy::FlexDirection::ColumnReverse;
        default:
            return taffy::FlexDirection::Row;
    }
}

static taffy::AlignContent ToTaffyJustify(Justify j) {
    using K = taffy::AlignContentKeyword;
    switch (j) {
        case Justify::Center:
            return taffy::AlignContent{K::Center};
        case Justify::End:
            return taffy::AlignContent{K::End};
        case Justify::SpaceBetween:
            return taffy::AlignContent{K::SpaceBetween};
        case Justify::SpaceAround:
            return taffy::AlignContent{K::SpaceAround};
        case Justify::SpaceEvenly:
            return taffy::AlignContent{K::SpaceEvenly};
        case Justify::Start:
            return taffy::AlignContent{K::Start};
        case Justify::FlexStart:
            return taffy::AlignContent{K::FlexStart};
        case Justify::FlexEnd:
            return taffy::AlignContent{K::FlexEnd};
        default:
            // Unset is normal, not start: a grid's normal stretches its
            // auto tracks and a reversed flex line packs at its far end,
            // which an explicit Start would undo in both.
            return taffy::AlignContent{K::Normal};
    }
}

// Rust's `Style::to_taffy`, for the subset of CSS this tree's Style carries.
static taffy::Style ToTaffyStyle(const El* e) {
    const Style& s = e->style;
    taffy::Style t;
    switch (s.display) {
        case Display::Flex:
            t.display = taffy::Display::Flex;
            break;
        case Display::Grid:
            t.display = taffy::Display::Grid;
            break;
        case Display::None:
            t.display = taffy::Display::None;
            break;
        default:
            t.display = taffy::Display::Block;
            break;
    }
    t.flexDirection = ToTaffyFlexDir(s.dir);
    t.flexWrap = !s.flexWrap         ? taffy::FlexWrap::NoWrap
                 : s.flexWrapReverse ? taffy::FlexWrap::WrapReverse
                                     : taffy::FlexWrap::Wrap;
    if (s.alignContent != 0) {
        t.alignContent = taffy::AlignContent{
            (taffy::AlignContentKeyword)(s.alignContent - 1)};
    }
    t.alignItems = ToTaffyAlignItems(s.align, false);
    if (s.hasAlignSelf) {
        t.alignSelf = taffy::OptAlignSelf(ToTaffyAlignItems(s.alignSelf, true));
    }
    t.justifyContent = ToTaffyJustify(s.justify);
    t.overflow = {ToTaffyOverflow(s.overflowX), ToTaffyOverflow(s.overflowY)};
    // col_span_full and its kin: grid lines 1 and -1, or auto.
    auto line = [](bool set, int16_t index) {
        return set ? taffy::GridPlacement::FromLineIndex(index)
                   : taffy::GridPlacement::Auto();
    };
    t.gridColumn = {line(s.gridColStartLine, 1), line(s.gridColEndLine, -1)};
    t.gridRow = {line(s.gridRowStartLine, 1), line(s.gridRowEndLine, -1)};

    // An image's percent width is of the text wrap, not of the shrink-wrapped
    // group around it. Measure resolves that fraction once the wrap is known.
    float widthFrac = e->kind == ElKind::Image ? 0 : s.widthFrac;
    float heightFrac = e->kind == ElKind::Image ? 0 : s.heightFrac;
    t.size = {ToDim(s.width, widthFrac), ToDim(s.height, heightFrac)};
    if (s.relLengths & kRelTextLineH) {
        float lineHeight = s.lineHeight > 0 ? s.lineHeight : kLineHeight;
        t.size.height = taffy::Dimension::Length(e->laidFont * lineHeight);
    }
    if (s.aspect > 0) {
        t.aspectRatio = taffy::Some(s.aspect);
    }
    // An unset min is `auto`: a flex item may not shrink below its own
    // content, which is CSS's default and Rust's. An explicit zero is the
    // opposite instruction — `min_w_0()`, "this may shrink past its content"
    // — and it is what a pane holding something wider than the window says so
    // the window's width still wins.
    //
    // A fraction other than the whole — `min_w_1_2`, `min_h("25%")` — is
    // flagged in relLengths and resolved by taffy against the parent, as
    // relative(f) is upstream.
    auto rel = [&](uint16_t bit) { return (s.relLengths & bit) != 0; };
    t.minSize = {
        rel(kRelMinW) ? taffy::Dimension::Percent(s.minW) : ToMinDim(s.minW),
        rel(kRelMinH) ? taffy::Dimension::Percent(s.minH) : ToMinDim(s.minH)};
    // Through ToDim rather than straight to Length: kFill in a max is
    // `max_w(relative(1.))` -- a hundred percent of what holds it, which is
    // how node.rs keeps a picture inside its column -- and a length of -2 is
    // a max of nothing at all, which collapses the box.
    t.maxSize = {s.maxWFrac > 0 ? taffy::Dimension::Percent(s.maxWFrac)
                                : (s.maxW < 1e9f ? ToDim(s.maxW, 0)
                                                 : taffy::Dimension::Auto()),
                 rel(kRelMaxH)   ? taffy::Dimension::Percent(s.maxH)
                 : s.maxH < 1e9f ? ToDim(s.maxH, 0)
                                 : taffy::Dimension::Auto()};

    t.flexGrow = s.flexGrow;
    t.flexShrink = s.flexShrink;
    if (e->lifecycle) {
        t.flexHangEnd = e->lifecycle->inlineHangEnd;
    }
    // An auto basis makes the main size the item's own size style, which is
    // what a plain `W()` means. `flex_1()` names zero instead, and taffy then
    // splits the whole line by the grow factors rather than only the slack.
    t.flexBasis =
        s.flexBasisFrac > 0 || s.flexBasisPercent
            ? taffy::Dimension::Percent(s.flexBasisFrac)
            : (s.flexBasis == kAuto ? taffy::Dimension::Auto()
                                    : taffy::Dimension::Length(s.flexBasis));

    auto lp = [&](float v, uint16_t bit) {
        return rel(bit) ? taffy::LengthPercentage::Percent(v)
                        : taffy::LengthPercentage::Length(v);
    };
    t.padding = {lp(s.pad.left, kRelPadL), lp(s.pad.right, kRelPadR),
                 lp(s.pad.top, kRelPadT), lp(s.pad.bottom, kRelPadB)};
    // ml_auto and its siblings are CSS's `margin: auto`, which taffy has.
    auto margin = [&](float v, uint8_t bit, uint16_t relBit) {
        return (s.marginAuto & bit) ? taffy::LengthPercentageAuto::Auto()
               : rel(relBit)        ? taffy::LengthPercentageAuto::Percent(v)
                                    : taffy::LengthPercentageAuto::Length(v);
    };
    t.margin = {margin(s.margin.left, kMarginAutoL, kRelMarginL),
                margin(s.margin.right, kMarginAutoR, kRelMarginR),
                margin(s.margin.top, kMarginAutoT, kRelMarginT),
                margin(s.margin.bottom, kMarginAutoB, kRelMarginB)};
    t.gap = {lp(s.gapX, kRelGapX), lp(s.gapY, kRelGapY)};
    // GPUI hands `Style::border_widths` straight to taffy, so a border takes
    // room the way CSS says it does: the box keeps its size and the content
    // inside it moves in by the width. This tree drew the border inside the
    // box and reserved nothing, which made every bordered box its border
    // narrower and shorter than upstream's.
    //
    // `border` is the all-round width and `borderT`/`B`/`L`/`R` are the
    // per-edge ones, and the two are independent — paint draws the rounded
    // rect for the first and a line per edge for the second, so an element
    // carrying both draws both. An edge therefore reserves the larger of the
    // two rather than their sum.
    auto edge = [](float all, float one) {
        return taffy::LengthPercentage::Length(one > all ? one : all);
    };
    t.border = {edge(s.border, s.borderL), edge(s.border, s.borderR),
                edge(s.border, s.borderT), edge(s.border, s.borderB)};

    if (s.absolute || s.fixed) {
        t.position = taffy::Position::Absolute;
        t.inset = {ToInset(s.absLeft, s.absLeftRel),
                   ToInset(s.absRight, s.absRightRel),
                   ToInsetY(s.absTop, s.absTopRel),
                   ToInsetY(s.absBottom, s.absBottomRel)};
    } else {
        // An element's `absolute` child is positioned against that element.
        // Taffy claims absolute descendants only for a positioned box, and
        // leaves a static parent's insets to resolve against the root. Relative
        // with the default auto inset is a zero offset and keeps the parent
        // as the containing block. Fixed stays reparented onto the root.
        t.position = taffy::Position::Relative;
    }
    return t;
}

// ─── measurement ─────────────────────────────────────────────────────────

// What a leaf's measure function is handed, beyond the node itself.
struct LayoutMeasureCtx {
    PaintCtx* ctx;
    taffy::CalcResolver calc;
};

// The width a text run may use: a known width wins, then a definite
// constraint if the run wraps or truncates, else unconstrained.
static float TextMeasureWidth(const El* e, taffy::SizeFOpt known,
                              taffy::SizeAvail avail) {
    if (taffy::IsSome(known.w)) {
        // A known width is the box's, padding and border included; the
        // constraint is the same width without them, which the run gets.
        if (avail.width.IsDefinite() && avail.width.value > 0 &&
            avail.width.value < known.w) {
            return avail.width.value;
        }
        return known.w;
    }
    if (!(e->style.wrap || e->style.truncate)) {
        return 0.0f;
    }
    if (avail.width.IsDefinite()) {
        return avail.width.value > 0 ? avail.width.value : 0.0f;
    }
    // A min-content constraint asks for the narrowest the run can be, which
    // for wrapped text is its longest word — what a one-pixel wrap box gives.
    // A run that only truncates cannot break, so its narrowest is its whole
    // width, which is what an unconstrained measure answers.
    if (avail.width.kind == taffy::AvailableSpace::Kind::MinContent &&
        e->style.wrap) {
        return 1.0f;
    }
    return 0.0f;
}

// Not snapped. gpui ceils what a leaf measures to the device pixel grid
// (`snap_measured_size_to_device_pixels`), and it is tempting to read the raw
// float handed over here as the sub-pixel drift between this tree and that
// one. It is not: gpui runs the *whole* layout in device pixels — available
// space multiplied by the scale factor on the way in, every authored length
// rounded in `to_taffy`, bounds divided back out on the way to paint — and
// ceiling the measure alone imports a quarter of that model. Measured against
// the engine this port replaced, over all 65 story pages, doing so moved
// every one of them further away and tripled the pixels that differ, because
// it quantises text boxes while the padding, gaps and borders around them
// stay where they were. Whole model or none of it; the numbers are in the
// paragraph above.
struct LayoutMeasureSizeCtx {
    LayoutMeasureCtx* mc;
    LayoutNode* rec;
};

static taffy::SizeF LayoutMeasureSizeOf(taffy::SizeFOpt known,
                                        taffy::SizeAvail avail,
                                        LayoutMeasureSizeCtx* sc);

// What decides a measured leaf's answer. A text run's is the width it is
// measured at plus the dimensions taffy already knows, which pass straight
// through: a run that neither wraps nor truncates is measured unconstrained
// whatever space it is offered, so the eight or so questions a flex pass asks
// it are two or three questions. Anything else is keyed on what it was asked.
static LayoutMeasureAsked LayoutMeasureQuestion(const El* e,
                                                taffy::SizeFOpt known,
                                                taffy::SizeAvail avail) {
    LayoutMeasureAsked q;
    q.known = known;
    q.avail = avail;
    if (e && e->kind == ElKind::Text) {
        q.text = true;
        q.textW = TextMeasureWidth(e, known, avail);
    }
    return q;
}

static bool LayoutMeasureSameQuestion(const LayoutMeasureAsked& a,
                                      const LayoutMeasureAsked& b) {
    // Bitwise: an unknown dimension is a NaN, which == never matches.
    if (memcmp(&a.known, &b.known, sizeof(a.known)) != 0 || a.text != b.text) {
        return false;
    }
    if (a.text) {
        return a.textW == b.textW;
    }
    return a.avail.width.kind == b.avail.width.kind &&
           a.avail.width.value == b.avail.width.value &&
           a.avail.height.kind == b.avail.height.kind &&
           a.avail.height.value == b.avail.height.value;
}

// The flags TextMeasureWidth reads off the element. The log's questions were
// folded together under them, so content measured under others cannot be
// checked against it.
static uint8_t LayoutMeasureFlags(const El* e) {
    return (uint8_t)((e->style.wrap ? 1 : 0) | (e->style.truncate ? 2 : 0));
}

static taffy::SizeF LayoutMeasureSize(taffy::SizeFOpt known,
                                      taffy::SizeAvail avail, void* user) {
    LayoutMeasureSizeCtx* sc = (LayoutMeasureSizeCtx*)user;
    taffy::SizeF size = LayoutMeasureSizeOf(known, avail, sc);
    LayoutNode* rec = sc->rec;
    if (rec && rec->el && !rec->askedOverflow) {
        LayoutMeasureAsked q = LayoutMeasureQuestion(rec->el, known, avail);
        if (rec->askedCount == 0) {
            rec->askedFlags = LayoutMeasureFlags(rec->el);
        }
        bool seen = false;
        for (int i = 0; i < rec->askedCount; i++) {
            if (LayoutMeasureSameQuestion(rec->asked[i], q)) {
                seen = true;
                break;
            }
        }
        if (!seen) {
            if (rec->askedCount < kLayoutMeasureLog) {
                q.size = size;
                rec->asked[rec->askedCount++] = q;
            } else {
                rec->askedOverflow = true;
            }
        }
    }
    return size;
}

// Whether this frame's element answers every question the node was asked
// since it was last dirtied the way last frame's did. Called before the
// layout pass, once the element's measurement inputs have moved. A node never
// asked anything was sized by its style alone (both dimensions known), so
// its content cannot have moved it.
static bool LayoutMeasureStillHolds(PaintCtx* ctx, LayoutNode* rec) {
    if (!rec || !rec->el || rec->askedOverflow) {
        return false;
    }
    if (rec->askedCount == 0) {
        return true;
    }
    if (LayoutMeasureFlags(rec->el) != rec->askedFlags) {
        return false;
    }
    LayoutMeasureCtx mc = {ctx, taffy::CalcResolver{}};
    LayoutMeasureSizeCtx sc = {&mc, rec};
    for (int i = 0; i < rec->askedCount; i++) {
        const LayoutMeasureAsked& q = rec->asked[i];
        taffy::SizeF now = LayoutMeasureSizeOf(q.known, q.avail, &sc);
        if (now.w != q.size.w || now.h != q.size.h) {
            return false;
        }
    }
    return true;
}
static taffy::SizeF LayoutMeasureSizeOf(taffy::SizeFOpt known,
                                        taffy::SizeAvail avail,
                                        LayoutMeasureSizeCtx* sc) {
    // The context is the cache's record for this node, not the element:
    // telling taffy about a new El* would mark the node dirty, which is the
    // one thing the cache is there to avoid.
    LayoutNode* rec = sc->rec;
    El* e = rec ? rec->el : nullptr;
    LayoutMeasureCtx* mc = sc->mc;
    if (!e) {
        return taffy::SizeF::Zero();
    }
    PaintCtx* ctx = mc ? mc->ctx : nullptr;
    float font = e->laidFont;

    if (e->lifecycle && e->lifecycle->layoutMeasureSize) {
        Size named{taffy::UnwrapOr(known.w, kAuto),
                   taffy::UnwrapOr(known.h, kAuto)};
        Size offered{avail.width.IsDefinite() ? avail.width.value : kAuto,
                     avail.height.IsDefinite() ? avail.height.value : kAuto};
        Size size = e->lifecycle->layoutMeasureSize(ctx, e, named, offered);
        return {taffy::UnwrapOr(known.w, size.w),
                taffy::UnwrapOr(known.h, size.h)};
    }

    switch (e->kind) {
        case ElKind::Text: {
            float measW = TextMeasureWidth(e, known, avail);
            Size text = {};
            int slot = -1;
            for (int i = 0; i < e->measCount; i++) {
                if (e->measKeyW[i] == measW) {
                    slot = i;
                    break;
                }
            }
            if (slot >= 0) {
                text = e->measSize[slot];
            } else if (TextFontRangesShape(ElTextFontRanges(e))) {
                TextLayout* layout = TextMeasLayout(
                    ctx, e->text, font, measW, e->style.wrap, ElTextWeight(e),
                    e->style.lineHeight, &text, nullptr, TextAlign::Left,
                    ElTextFontRanges(e));
                TextLayoutRelease(layout);
            } else {
                text = MeasureText(ctx, e->text, font, measW, e->style.wrap,
                                   ElTextWeight(e), e->style.lineHeight);
            }
            if (slot < 0) {
                // Four widths, oldest out. A leaf asked about more than four
                // in one pass simply measures again.
                int at = e->measCount < 4 ? e->measCount++ : e->measNext;
                e->measNext = (uint8_t)((e->measNext + 1) & 3);
                e->measKeyW[at] = measW;
                e->measSize[at] = text;
            }
            return {taffy::UnwrapOr(known.w, text.w),
                    taffy::UnwrapOr(known.h, text.h)};
        }
        case ElKind::Icon: {
            // svg().size(window.text_style().font_size): an icon that names
            // no size follows the text size inherited from its container.
            float size = font > 0 ? font : 16.0f;
            return {taffy::UnwrapOr(known.w, size),
                    taffy::UnwrapOr(known.h, size)};
        }
        case ElKind::Progress:
            return {taffy::UnwrapOr(known.w, 48.0f),
                    taffy::UnwrapOr(known.h, 8.0f)};
        case ElKind::Image: {
            float availW = avail.width.IsDefinite() ? avail.width.value : 0.0f;
            // An unsized inline image answers with its own pixels. A known
            // cross size from stretch would turn that into a larger width
            // on the next pass.
            float wSpec =
                e->imageUnsized ? 0.0f : taffy::UnwrapOr(known.w, 0.0f);
            float hSpec =
                e->imageUnsized ? 0.0f : taffy::UnwrapOr(known.h, 0.0f);
            Size sz = LayoutImageSize(ctx, e, wSpec, hSpec, availW, font);
            return {sz.w, sz.h};
        }
        default:
            return taffy::SizeF::Zero();
    }
}

// The tree no longer wraps a measure in ComputeLeafLayout. This one still
// wants padding, border and min/max, so it calls that itself around the
// content size.
static taffy::LayoutOutput LayoutMeasure(const taffy::LayoutInput& inputs,
                                         taffy::NodeId node, void* nodeContext,
                                         const taffy::Style* nodeStyle,
                                         void* userData) {
    (void)node;
    LayoutMeasureSizeCtx sc = {(LayoutMeasureCtx*)userData,
                               (LayoutNode*)nodeContext};
    taffy::CalcResolver calc = sc.mc ? sc.mc->calc : taffy::CalcResolver{};
    return taffy::ComputeLeafLayout(inputs, *nodeStyle, calc, LayoutMeasureSize,
                                    &sc);
}

static bool HasLayoutBaseline(const El* e) {
    return e->lifecycle && (e->lifecycle->layoutTextBaseline ||
                            e->lifecycle->layoutBaselineFraction >= 0);
}

static taffy::Optf LayoutFirstBaseline(void* nodeContext, taffy::SizeF size,
                                       void* user) {
    const auto* node = static_cast<const LayoutNode*>(nodeContext);
    if (!node || !node->hasBaseline) return taffy::None();
    const El* e = node->el;
    const ElLifecycle& lifecycle = *e->lifecycle;
    if (!lifecycle.layoutTextBaseline) {
        return taffy::Some(
            std::max(0.f, lifecycle.layoutBaselineOffset +
                              size.h * lifecycle.layoutBaselineFraction));
    }
    float top = e->style.pad.top + std::max(e->style.border, e->style.borderT);
    float width = size.w - e->style.pad.left - e->style.pad.right -
                  std::max(e->style.border, e->style.borderL) -
                  std::max(e->style.border, e->style.borderR);
    auto* ctx = static_cast<LayoutMeasureCtx*>(user);
    TextLayout* layout =
        TextMeasLayout(ctx->ctx, e->text, e->laidFont, std::max(0.f, width),
                       e->style.wrap, ElTextWeight(e), e->style.lineHeight,
                       nullptr, nullptr, ElTextAlign(e), ElTextFontRanges(e));
    if (!layout) return taffy::None();
    float baseline = TextLayoutBaseline(layout);
    TextLayoutRelease(layout);
    return taffy::Some(top + baseline);
}

// A childless Div is still a box with a size; only these kinds have content
// of their own to measure.
static bool ElIsMeasured(const El* e) {
    if (e->lifecycle && e->lifecycle->layoutMeasureSize) return true;
    if (e->kind == ElKind::Image && e->imageReplacement &&
        e->style.widthFrac <= 0 && e->style.heightFrac <= 0) {
        return false;
    }
    switch (e->kind) {
        case ElKind::Text:
        case ElKind::Icon:
        case ElKind::Progress:
        case ElKind::Image:
            return true;
        default:
            return false;
    }
}

// ─── building the taffy tree ─────────────────────────────────────────────

// gpui's `img()` does not measure: `Img::request_layout` reads the decoded
// bitmap's size, stamps an aspect ratio on the style, and fills in whichever
// of width and height was auto — from the other one when that one is an
// absolute length, from the bitmap otherwise. Doing the same here is not a
// tidiness: an image left as a measured leaf is asked for its size with the
// cross axis already known, answers with the width that height implies, and
// that width becomes the flex base size the next pass stretches again. A run
// of markdown with a picture in it grew a little on every pass.
//
// An image that cannot be decoded — a remote URL, a format the platform does
// not read — has no size to resolve and stays a measured leaf, so its alt
// text is measured as the text it is. That is our stand-in for gpui's
// `fallback` element.
static void ResolveImageStyle(PaintCtx* ctx, El* e) {
    Size px = ImageNaturalSize(ctx, e);
    Style& s = e->style;
    // The size is the measure's answer: the picture's own pixels, narrowed
    // to the wrap. Writing them here would freeze the unwrapped size, and
    // max-width would then clip the width without the height.
    if (e->imageUnsized && s.width == kAuto && s.height == kAuto) {
        if (s.aspect <= 0 && px.w > 0 && px.h > 0) s.aspect = px.w / px.h;
        return;
    }
    // A percent is settled at measure, once the wrap and the line are known.
    // Freezing the intrinsic pixels here would ignore the fraction.
    if (s.widthFrac > 0 || s.heightFrac > 0) {
        if (s.aspect <= 0 && px.w > 0 && px.h > 0) s.aspect = px.w / px.h;
        return;
    }
    if (px.w <= 0 || px.h <= 0) {
        return;
    }
    // The intrinsic ratio is a default. A caller can lay out a square
    // viewport around a portrait source and cover it during paint.
    if (s.aspect <= 0) s.aspect = px.w / px.h;
    // An absolute length is the only thing the other axis can be derived
    // from; kFill and the fractional widths are a share of a box that is not
    // settled yet.
    auto absolute = [](float v) { return v != kAuto && v != kFill && v >= 0; };
    if (s.width == kAuto) {
        s.width = absolute(s.height) ? s.height * s.aspect : px.w;
    }
    if (s.height == kAuto) {
        s.height =
            (absolute(s.width) && s.widthFrac == 0) ? s.width / s.aspect : px.h;
    }
}

static void ResolveImageReplacement(PaintCtx* ctx, El* e) {
    double loadingSeconds = 0;
    e->imageLoadState = ImageSourceState(ImageLookup::Of(ctx, e->imageCache),
                                         e->imageSource, &loadingSeconds);
    if (e->imageLoadState == ImageLoadState::Loading) {
        // GPUI waits 200 ms before showing the loading element, avoiding a
        // flash for images already close to ready.
        if (e->imagePlaceholders.loading && loadingSeconds >= 0.2) {
            e->imageReplacement = e->imagePlaceholders.loading;
        } else if (e->imagePlaceholders.loading && ctx) {
            ctx->wantsAnimFrame = true;
        }
    } else if (e->imageLoadState == ImageLoadState::Failed) {
        e->imageReplacement = e->imagePlaceholders.fallback;
    }
    if (e->imageReplacement) {
        e->imageReplacement->next = nullptr;
        e->first = e->imageReplacement;
        e->last = e->imageReplacement;
    }
}

bool TextLayoutRangeClusterWidths(TextLayout* layout, Str text, float* widths) {
    if (!layout || !len(text) || !widths) return false;
    memset(widths, 0, (size_t)len(text) * sizeof(*widths));
    float total = 0.f;
    Bounds previous = {};
    for (int start = 0; start < len(text);) {
        int end = TextNextGraphemeBoundary(text, start);
        Bounds rects[8];
        int count = TextLayoutRangeRects(layout, text, start, end, rects,
                                         dimofi(rects));
        if (count == dimofi(rects)) return false;
        float advance = 0.f;
        for (int i = 0; i < count; i++) {
            const Bounds& rect = rects[i];
            if (rect.w <= 0.f) continue;
            // Some hosts return the same full ligature box for successive
            // graphemes in that cluster. Only the first owns its advance.
            if (rect.x != previous.x || rect.y != previous.y ||
                rect.w != previous.w) {
                advance += rect.w;
            }
            previous = rect;
        }
        widths[start] = advance;
        total += advance;
        start = end;
    }
    // A host may omit whitespace or provide only visible glyph bounds.
    // Keep the fragment fallback if its ranges cannot account for the line.
    float lineWidth = TextLayoutSize(layout).w;
    return (total > 0.f || lineWidth == 0.f) && fabsf(lineWidth - total) <= 1.f;
}

static float* InlineTextPositions(Arena* arena, TextLayout* layout, Str text) {
    int n = len(text);
    if (n >= INT_MAX / (int)sizeof(float)) return nullptr;
    int bytes = (n + 1) * (int)sizeof(float);
    auto* positions = (float*)Alloc(arena, bytes);
    if (!positions) return nullptr;
    memset(positions, 0, (size_t)bytes);
    if (TextLayoutClusterWidths(layout, text, positions) ||
        TextLayoutRangeClusterWidths(layout, text, positions)) {
        // Each cluster contributes its in-context advance in logical order,
        // independent of the visual caret positions around bidi boundaries.
        float x = 0.f;
        for (int i = 0; i < n; i++) {
            float width = positions[i];
            positions[i] = x;
            x += width;
        }
        positions[n] = x;
        return positions;
    }
    // A host that omits advances may still expose unambiguous leading
    // edges for a left-to-right line.
    Vec<TextGlyphBox> glyphs;
    TextGlyphBoxes(layout, text, &glyphs);
    for (int i = 0; i <= n; i++) positions[i] = -1.f;
    positions[0] = 0.f;
    float previous = 0.f;
    for (const TextGlyphBox& glyph : glyphs) {
        if (glyph.left < previous) return nullptr;
        previous = glyph.left;
        positions[glyph.lo] = glyph.left;
    }
    positions[n] = TextLayoutSize(layout).w;
    return positions;
}

static void PrepareInlineTextFragment(PaintCtx* ctx, El* element) {
    if (!element->lifecycle || !element->lifecycle->inlineTextFragment ||
        element->style.wrap || element->style.truncate)
        return;
    const InlineTextFragment& fragment = *element->lifecycle
                                              ->inlineTextFragment;
    InlineTextAdvances& advances = *fragment.advances;
    if (!advances.prepared) {
        advances.prepared = true;
        TextLayout* layout =
            TextMeasLayout(ctx, advances.text, element->laidFont, 0, false,
                           ElTextWeight(element), element->style.lineHeight,
                           nullptr, nullptr, TextAlign::Left, advances.fonts);
        if (!layout) return;
        advances.positions =
            InlineTextPositions(element->arena, layout, advances.text);
        TextLayoutRelease(layout);
    }
    if (advances.positions) {
        float start = advances.positions[fragment.start];
        float end = advances.positions[fragment.end];
        if (start >= 0 && end >= start) {
            element->style.width = end - start;
            return;
        }
    }
    Size size;
    TextLayout* layout =
        TextMeasLayout(ctx, element->text, element->laidFont, 0, false,
                       ElTextWeight(element), element->style.lineHeight, &size,
                       nullptr, TextAlign::Left, ElTextFontRanges(element));
    if (layout) TextLayoutRelease(layout);
    if (size.w > 0) element->style.width = size.w;
}

// The width of the spaces ending an inline flow's word, or a group's last
// word, which hang past the end of a line (ElLifecycle::inlineHangSpaces).
// Word by word, a line would otherwise break one word earlier than the same
// text laid out whole, where the platform's line breaking lets them hang.
static void PrepareInlineHang(PaintCtx* ctx, El* e) {
    if (!ctx || !e->lifecycle || !e->lifecycle->inlineHangSpaces) return;
    e->lifecycle->inlineHangEnd = 0;
    El* word = e->lifecycle->inlineTextGroup ? e->last : e;
    if (!word || word->kind != ElKind::Text || !word->text.s) return;
    int end = len(word->text);
    int trimmed = end;
    while (trimmed > 0 && word->text.s[trimmed - 1] == ' ') trimmed--;
    if (trimmed == end) return;
    TextLayout* layout =
        TextMeasLayout(ctx, word->text, word->laidFont, 0, false,
                       ElTextWeight(word), word->style.lineHeight, nullptr,
                       nullptr, TextAlign::Left, ElTextFontRanges(word));
    if (!layout) return;
    float endX = 0, endY = 0, trimmedX = 0, trimmedY = 0, h = 0;
    bool measured = TextLayoutPointAt(layout, word->text, false, end, &endX,
                                      &endY, &h, true) &&
                    TextLayoutPointAt(layout, word->text, false, trimmed,
                                      &trimmedX, &trimmedY, &h, true);
    TextLayoutRelease(layout);
    if (measured && endY == trimmedY && endX > trimmedX) {
        e->lifecycle->inlineHangEnd = endX - trimmedX;
    }
}

// Resolve style refinements, inspector edits and inherited typography before
// measuring the element.
static void PrepareEl(PaintCtx* ctx, El* e, float inheritFont, Rgba inheritFg,
                      uint64_t path, bool groups) {
    // The element's own refinement first — a semantic state, which is meant
    // to win over whatever the caller chained on — and then the inspector's
    // live edit, which wins over everything.
    ElStyleStates* states = e->StyleStates();
    if (states && states->refineSet) {
        StyleApplyFields(&e->style, states->refine, states->refineSet);
        states->refineSet = 0;
    }
    // Then the two that hold only while something is true of the pointer.
    // Both need a click id of their own, for the same reason HoverBg does:
    // without one the element would match a hoverId of 0, which is what
    // "nothing is hovered" is spelled as.
    if (!e->buttonDisabled && states && states->hoverSet && e->clickId && ctx &&
        e->clickId == ctx->hoverId) {
        StyleApplyFields(&e->style, states->hover, states->hoverSet);
    }
    if (states && states->focusSet && e->style.focusId && ctx &&
        e->style.focusId == ctx->focusId) {
        StyleApplyFields(&e->style, states->focus, states->focusSet);
    }
    if (states && states->dragOverSet && e->clickId && ctx &&
        e->clickId == ctx->dragOverId &&
        base::StrEq(ArenaStrGet(e->arena, states->dragOverKind),
                    ctx->dragKind)) {
        StyleApplyFields(&e->style, states->dragOver, states->dragOverSet);
    }
    // group(name) / group_hover(name). Min-content measurement does not follow
    // the pointer. The group's box is the one the previous frame laid out
    // (or, for a row built at prepaint, the box recorded under its id).
    int namedMark = ctx ? ctx->namedGroupDepth : 0;
    if (groups && states && ctx && ctx->window) {
        Str hoverName = ArenaStrGet(e->arena, states->groupHoverName);
        if (!e->buttonDisabled && states->groupHoverSet && len(hoverName)) {
            for (int i = ctx->namedGroupDepth - 1; i >= 0; i--) {
                if (!StrEq(ctx->namedGroups[i].name, hoverName)) continue;
                if (ctx->namedGroups[i].hovered) {
                    StyleApplyFields(&e->style, states->groupHover,
                                     states->groupHoverSet);
                }
                break;
            }
        }
        if (!e->buttonDisabled && states->groupActive) {
            Str activeName = ArenaStrGet(e->arena, states->groupActiveName);
            for (int i = ctx->namedGroupDepth - 1; i >= 0; i--) {
                if (!StrEq(ctx->namedGroups[i].name, activeName)) continue;
                if (ctx->namedGroups[i].active) {
                    const StateStyle& style = *states->groupActive;
                    StyleApplyFields(&e->style, style.style, style.set);
                }
                break;
            }
        }
        Str groupName = ArenaStrGet(e->arena, states->groupName);
        if (len(groupName) && ctx->namedGroupDepth < kNamedGroupCap) {
            Window* win = ctx->window;
            uint32_t idHash = GroupIdHash(e->id);
            NamedGroupFrame frame{groupName};
            for (int i = 0; i < win->prevNamedGroupCount; i++) {
                const NamedGroupBound& was = win->prevNamedGroups[i];
                bool same = idHash ? was.idHash == idHash
                                   : was.idHash == 0 && was.path == path;
                if (!same) continue;
                Bounds box = {was.x, was.y, was.w, was.h};
                if (box.w > 0 && box.h > 0) {
                    frame.hovered = box.Contains({ctx->mouseX, ctx->mouseY});
                    frame.active = win->mouseDown &&
                                   box.Contains({win->pressedX, win->pressedY});
                }
                break;
            }
            ctx->namedGroups[ctx->namedGroupDepth++] = frame;
        }
    }
    if (!e->buttonDisabled && states && states->activeSet && e->clickId &&
        ctx && e->clickId == ctx->activeId) {
        StyleApplyFields(&e->style, states->active, states->activeSet);
    }
    StyleOverrideApply(e);
    if (e->lifecycle && e->lifecycle->prepareStyle) {
        e->lifecycle->prepareStyle(ctx, e, inheritFg, e->lifecycle->user);
    }
    if (e->kind == ElKind::Image) {
        ResolveImageReplacement(ctx, e);
    }
    if (e->buttonDisabled) {
        e->style.hasHoverBg = false;
        e->style.hasHoverFg = false;
        e->style.hasActiveBg = false;
        e->style.hasGroupHoverBg = false;
        e->style.groupHoverBorder = false;
        e->style.groupHoverVisible = false;
    }

    // An explicit size is in DIPs at a 16 px rem and scales with the
    // window's rem size; an inherited one has been scaled already, by the
    // root or by whichever ancestor set it. Laid out with no window, the
    // theme's font size stands for the rem.
    float rem = ctx && ctx->window
                    ? WindowRemSize(ctx->window)
                    : RuntimeStyleNow(ctx ? ctx->app : nullptr).fontSize;
    float font =
        e->style.fontSize > 0 ? e->style.fontSize * (rem / 16.f) : inheritFont;
    Rgba fg = e->style.hasColor ? e->style.color : inheritFg;
    // Like HoverBg, this needs a click id of its own: without one the element
    // would match hoverId 0, which means nothing is hovered.
    if (e->style.hasHoverFg && e->clickId && ctx &&
        e->clickId == ctx->hoverId) {
        fg = e->style.hoverFg;
    }
    // `text_color` cascades in GPUI, and this is where. A Text or an Icon
    // resolves its colour when it paints, and what it used to resolve to
    // when it named none was `theme.foreground` — so a container that set a
    // colour coloured its icons and nothing else. An Alert's title is the
    // plainest case: `h_flex().text_color(variant.fg(cx))` around it, and the
    // port drew it black inside a blue box.
    e->style.color = fg;
    e->style.hasColor = true;
    // An input's bound run has its whole text style by now: its parent
    // pushed the cascade onto it before preparing it. That word, not the one
    // the field's own style names, is what the run is shaped and painted
    // with, so it is what a press must be measured against — a view root's
    // font_family("Microsoft YaHei") or font_weight otherwise puts the caret
    // further from the click the further along the line it is. Render read
    // last frame's answer; when this one differs, the rows it measured
    // (tab stops, the wrap map) were in the wrong face, so draw once more.
    if (e->input && e->kind == ElKind::Text) {
        uint16_t word = ElTextWeight(e);
        e->input->cascadeFontWord = word;
        if (e->input->lastFontWord != word) {
            e->input->lastFontWord = word;
            if (ctx && ctx->window) {
                WindowRequestAnimationFrame(ctx->window);
            }
        }
    }
    // font_family inherits. Pushing the flag one level down here cascades it
    // through the subtree, since every child is prepared the same way.
    if (e->style.fontMono) {
        for (El* c = e->first; c; c = c->next) {
            c->style.fontMono = true;
        }
    }
    // font_weight inherits the same way — GPUI's `font_medium()` on a row is
    // what makes the string inside it medium, and an accordion's title is one
    // of those. A child that names a weight of its own keeps it; a child that
    // names none takes the one above.
    if (e->style.fontWeight || e->style.fontBold || e->style.fontSemibold ||
        e->style.fontMedium) {
        for (El* c = e->first; c; c = c->next) {
            if (c->style.fontWeight || c->style.fontBold ||
                c->style.fontSemibold || c->style.fontMedium) {
                continue;
            }
            c->style.fontWeight = e->style.fontWeight;
            c->style.fontBold = e->style.fontBold;
            c->style.fontSemibold = e->style.fontSemibold;
            c->style.fontMedium = e->style.fontMedium;
        }
    }
    // GPUI's line_height is inherited by text inside a styled div. Shell's
    // quote labels set it on the div around the text leaf; losing it at that
    // boundary makes each scripted row use the taller default line box.
    if (e->style.lineHeight > 0) {
        for (El* c = e->first; c; c = c->next) {
            if (c->style.lineHeight <= 0)
                c->style.lineHeight = e->style.lineHeight;
        }
    }
    // text_align is part of the text style, so it cascades the same way: a
    // Marker's `text_center()` on the content div centres the wrapped lines
    // of the text run inside it.
    if (e->style.textAlign) {
        for (El* c = e->first; c; c = c->next) {
            if (!c->style.textAlign) c->style.textAlign = e->style.textAlign;
        }
    }
    // white_space and text_overflow cascade as well, from an element that
    // named them: a shell `truncate()` on the div around a string is what
    // puts the ellipsis on the string.
    if (e->style.whiteSpaceSet) {
        for (El* c = e->first; c; c = c->next) {
            if (c->style.whiteSpaceSet) continue;
            c->style.wrap = e->style.wrap;
            c->style.truncate = e->style.truncate;
            c->style.textOverflow = e->style.textOverflow;
            c->style.whiteSpaceSet = true;
        }
    }
    // text_bg and a script's underline are GPUI text style as well. A child
    // that named its own keeps it; `text_decoration_none` names none, so it
    // takes the one above, as clearing a refinement does upstream.
    if (e->style.hasTextBg) {
        for (El* c = e->first; c; c = c->next) {
            if (c->style.hasTextBg) continue;
            c->style.textBg = e->style.textBg;
            c->style.hasTextBg = true;
        }
    }
    if (e->style.underlineSet) {
        for (El* c = e->first; c; c = c->next) {
            if (c->style.underlineSet) continue;
            c->style.underline = e->style.underline;
            c->style.underlineThickness = e->style.underlineThickness;
            c->style.underlineWavy = e->style.underlineWavy;
            c->style.underlineSet = true;
        }
    }
    // font_family names a face rather than the flag fontMono is, and
    // cascades the same way.
    if (e->style.fontFamily || e->style.fontFallbacks) {
        for (El* c = e->first; c; c = c->next) {
            if (!c->style.fontFamily) {
                c->style.fontFamily = e->style.fontFamily;
            }
            if (!c->style.fontFallbacks) {
                c->style.fontFallbacks = e->style.fontFallbacks;
            }
        }
    }
    // font_features too: TimeField's `font_features(tabular_figures())` on
    // its row is what the digits inside it are shaped with.
    if (e->style.fontFeatures) {
        for (El* c = e->first; c; c = c->next) {
            if (!c->style.fontFeatures) {
                c->style.fontFeatures = e->style.fontFeatures;
            }
        }
    }
    e->laidFont = font;
    PrepareInlineTextFragment(ctx, e);
    if (e->kind == ElKind::Icon && e->style.width == kAuto &&
        e->style.height == kAuto) {
        // Icon::render asks the inherited text style for its pixel size and
        // writes that into both SVG dimensions before layout. Leaving this
        // solely to intrinsic measurement would let align-stretch supply a
        // known cross size and turn the icon into a tall flex item.
        e->style.width = font > 0 ? font : 16.f;
        e->style.height = font > 0 ? font : 16.f;
    }
    if (e->kind == ElKind::Image && !e->imageReplacement) {
        ResolveImageStyle(ctx, e);
    }

    bool pushed = e->kind != ElKind::Image && e->imageCache.IsValid() && ctx &&
                  ctx->window;
    if (pushed) {
        VecAppend(ctx->window->imageCacheStack, e->imageCache);
    }
    int childIndex = 0;
    for (El* c = e->first; c; c = c->next, childIndex++) {
        PrepareEl(ctx, c, font, fg, MixGroupPath(path, childIndex), groups);
    }
    // After the children: a group hangs its last word's spaces.
    PrepareInlineHang(ctx, e);
    if (ctx) ctx->namedGroupDepth = namedMark;
    if (pushed) {
        ctx->window->imageCacheStack.len--;
    }
}

// ─── reconciling the tree ────────────────────────────────────────────────

// __layout_reuse=off rebuilds the tree every frame, which is what layout
// did before the cache. It is the first thing to try if a frame ever comes
// out laid out stale, and what the two are measured against. Argv wins;
// GPUI_LAYOUT_REUSE is the same switch if nothing on the command line set it.
static int gLayoutReuse = -1;

bool LayoutReuseTakeArg(Str arg) {
    const Str k = StrL("__layout_reuse=");
    if (!base::StrStartsWith(arg, k)) {
        return false;
    }
    Str value(arg.s + len(k), len(arg) - len(k));
    if (base::StrEqI(value, "off") || base::StrEq(value, StrL("0"))) {
        gLayoutReuse = 0;
        logf("layout: reuse off (__layout_reuse=off), rebuilding every frame");
    } else if (base::StrEqI(value, "on") || base::StrEq(value, StrL("1"))) {
        gLayoutReuse = 1;
    }
    return true;
}

bool LayoutReuseOn() {
    if (gLayoutReuse >= 0) {
        return gLayoutReuse != 0;
    }
    gLayoutReuse = 1;
    const char* env = getenv("GPUI_LAYOUT_REUSE");
    if (env && env[0] &&
        (base::StrEqI(Str(env), "0") || base::StrEqI(Str(env), "off"))) {
        gLayoutReuse = 0;
        logf("layout: reuse off (GPUI_LAYOUT_REUSE), rebuilding every frame");
    }
    return gLayoutReuse != 0;
}

static LayoutNode* LayoutNodeTake(LayoutCache* lc, El* e) {
    LayoutNode* n = nullptr;
    if (len(lc->spare) > 0) {
        n = lc->spare[len(lc->spare) - 1];
        lc->spare.len--;
    } else {
        n = new LayoutNode();
        VecAppend(lc->pool, n);
    }
    n->el = e;
    n->measKey = 0;
    n->kind = (uint8_t)e->kind;
    n->hasBaseline = HasLayoutBaseline(e);
    LayoutMeasureLogReset(n);
    return n;
}

static void LayoutNodeGiveBack(LayoutCache* lc, LayoutNode* n) {
    if (!n) {
        return;
    }
    n->el = nullptr;
    VecAppend(lc->spare, n);
}

// Everything a measured leaf's size depends on that its style does not say.
// A text run is its bytes, the font it was prepared with, its weight, its
// line height and whether it wraps; an image is its own pixels, which arrive
// after the load and change the answer when they do.
static uint64_t LayoutMeasureKey(PaintCtx* ctx, El* e) {
    bool baseline = HasLayoutBaseline(e);
    if (!baseline && !ElIsMeasured(e)) {
        return 0;
    }
    // FNV-1a over the bytes that decide the size.
    uint64_t h = kFnv1aBasis64;
    uint8_t kind = (uint8_t)e->kind;
    h = Fnv1a64(h, &kind, 1);
    if (baseline) {
        const auto& lifecycle = *e->lifecycle;
        h = Fnv1a64(h, &lifecycle.layoutTextBaseline,
                    sizeof(lifecycle.layoutTextBaseline));
        h = Fnv1a64(h, &lifecycle.layoutBaselineOffset, sizeof(float));
        h = Fnv1a64(h, &lifecycle.layoutBaselineFraction, sizeof(float));
    }
    if (e->lifecycle && e->lifecycle->layoutMeasureSize) {
        const auto& measure = *e->lifecycle;
        h = Fnv1a64(h, &measure.layoutMeasureSize,
                    sizeof(measure.layoutMeasureSize));
        return Fnv1a64(h, &measure.layoutMeasureKey,
                       sizeof(measure.layoutMeasureKey));
    }
    if (e->kind == ElKind::Progress) {
        // Progress answers with a constant, so nothing about it moves it.
        return h;
    }
    if (len(e->text) > 0 && e->text.s) {
        h = Fnv1a64(h, e->text.s, (size_t)len(e->text));
    }
    h = Fnv1a64(h, &e->laidFont, sizeof(e->laidFont));
    uint16_t weight = ElTextWeight(e);
    h = Fnv1a64(h, &weight, sizeof(weight));
    TextFontRanges fonts = ElTextFontRanges(e);
    if (fonts.count) {
        h = Fnv1a64(h, fonts.ranges, (size_t)FontRangeBytes(fonts));
    }
    h = Fnv1a64(h, &fonts.dir, sizeof(fonts.dir));
    h = Fnv1a64(h, &e->style.lineHeight, sizeof(e->style.lineHeight));
    uint8_t flags =
        (uint8_t)((e->style.wrap ? 1 : 0) | (e->style.truncate ? 2 : 0));
    h = Fnv1a64(h, &flags, 1);
    if (e->kind == ElKind::Image) {
        Size px = ImageNaturalSize(ctx, e);
        h = Fnv1a64(h, &px.w, sizeof(px.w));
        h = Fnv1a64(h, &px.h, sizeof(px.h));
    }
    return h;
}

static void LayoutDropSubtree(LayoutCache* lc, taffy::NodeId id) {
    // Backwards, so detaching a child never shifts the ones still to go.
    for (int i = lc->tree.ChildCount(id) - 1; i >= 0; i--) {
        LayoutDropSubtree(lc, lc->tree.ChildAtIndex(id, i));
    }
    LayoutNodeGiveBack(lc, (LayoutNode*)lc->tree.GetNodeContext(id));
    lc->tree.Remove(id);
    lc->stats.dropped++;
}

static void LayoutDropUnreachable(taffy::NodeId id, void* user) {
    LayoutDropSubtree((LayoutCache*)user, id);
}

// The root's own style is stretched to fill the space it was given — Rust's
// `stretch_auto_size_to_fill` — and that has to happen before the comparison
// below, or the root would differ from itself every frame.
static void StretchRootStyle(taffy::Style* ts, const El* e, float availW,
                             float availH) {
    if (ts->size.width.IsAuto() && availW > 0) {
        ts->size.width = taffy::Dimension::Length(availW);
    }
    bool intrinsicHeight = e->lifecycle && e->lifecycle->layoutIntrinsicHeight;
    if (!intrinsicHeight && ts->size.height.IsAuto() && availH > 0) {
        ts->size.height = taffy::Dimension::Length(availH);
    }
}

struct LayoutSyncCtx {
    LayoutCache* lc;
    PaintCtx* ctx;
    float availW;
    float availH;
    bool hasBaseline = false;
};

static taffy::NodeId LayoutSync(LayoutSyncCtx* sc, El* e, taffy::NodeId prev,
                                bool havePrev, bool isRoot);

// Drop extra children of every reused node before LayoutSync builds
// anything. Sync is left-to-right: scrolling a virtualized list back to
// the top turns the spacer at index 0 into a row (LayoutBuild its guts)
// before the row at the other end becomes a spacer and is dropped, so
// InsertNode sees an empty free list and `new NodeData` on every scroll-up.
static void LayoutShrink(LayoutSyncCtx* sc, El* e, taffy::NodeId prev,
                         bool isRoot) {
    LayoutCache* lc = sc->lc;
    LayoutNode* rec = (LayoutNode*)lc->tree.GetNodeContext(prev);
    if (!rec || rec->kind != (uint8_t)e->kind) {
        return;
    }
    int want = 0;
    for (El* c = e->first; c; c = c->next) {
        if (!c->style.fixed) {
            want++;
        }
    }
    if (!isRoot) {
        bool dropped = false;
        for (int j = lc->tree.ChildCount(prev) - 1; j >= want; j--) {
            LayoutDropSubtree(lc, lc->tree.ChildAtIndex(prev, j));
            dropped = true;
        }
        // taffy's Remove does not dirty the parent, so a node that only
        // lost a child would keep the layout it had when the child was
        // still there. LayoutSync used to MarkDirty after its own
        // drop-first; shrink now does that drop, so it has to say so.
        if (dropped) {
            lc->tree.MarkDirty(prev);
        }
    }
    int i = 0;
    for (El* c = e->first; c; c = c->next) {
        if (c->style.fixed) {
            continue;
        }
        if (i < lc->tree.ChildCount(prev)) {
            taffy::NodeId old = lc->tree.ChildAtIndex(prev, i);
            LayoutNode* oldRec = (LayoutNode*)lc->tree.GetNodeContext(old);
            if (oldRec && oldRec->kind == (uint8_t)c->kind) {
                LayoutShrink(sc, c, old, false);
            }
        }
        i++;
    }
}

// A node and its subtree, made from nothing.
static taffy::NodeId LayoutBuild(LayoutSyncCtx* sc, El* e, bool isRoot) {
    LayoutCache* lc = sc->lc;
    taffy::Style ts = ToTaffyStyle(e);
    if (isRoot) {
        StretchRootStyle(&ts, e, sc->availW, sc->availH);
    }
    LayoutNode* rec = LayoutNodeTake(lc, e);
    sc->hasBaseline |= rec->hasBaseline;
    taffy::NodeId id = lc->tree.NewLeafWithContext(ts, rec);
    rec->measKey = LayoutMeasureKey(sc->ctx, e);
    e->layoutNode = id.raw;
    lc->stats.made++;
    lc->stats.nodes++;

    for (El* c = e->first; c; c = c->next) {
        if (c->style.fixed) {
            // Placed against the window, so it hangs off the root instead.
            VecAppend(gLayoutFixed, c);
            continue;
        }
        lc->tree.AddChild(id, LayoutBuild(sc, c, false));
    }
    return id;
}

// `prev` is the node this element had last frame, if the tree still has one
// in that position. Answers the node the element has now, which is `prev`
// whenever it could be kept.
static taffy::NodeId LayoutSync(LayoutSyncCtx* sc, El* e, taffy::NodeId prev,
                                bool havePrev, bool isRoot) {
    LayoutCache* lc = sc->lc;
    LayoutNode* rec =
        havePrev ? (LayoutNode*)lc->tree.GetNodeContext(prev) : nullptr;
    // A node made for one kind of element cannot stand in for another: a
    // measured leaf and a box are not the same node even when their styles
    // agree.
    if (!rec || rec->kind != (uint8_t)e->kind) {
        // The old node stays where it is. Its caller holds an index into the
        // parent's child list and is about to put this new node there, and
        // taffy's Remove — Rust's too — takes a node *out* of that list,
        // which shifts every sibling after it: the replace would then land on
        // the wrong child, or past the end of a list that has just become
        // shorter, in which case the new subtree is never attached at all and
        // nothing lays it out. Dropping is the caller's, once the swap is
        // done. It is also Rust's order — `replace_child_at_index` and then
        // `remove`.
        return LayoutBuild(sc, e, isRoot);
    }

    lc->stats.nodes++;
    rec->el = e;
    e->layoutNode = prev.raw;

    taffy::Style ts = ToTaffyStyle(e);
    if (isRoot) {
        StretchRootStyle(&ts, e, sc->availW, sc->availH);
    }
    bool restyled = false;
    if (!(ts == lc->tree.GetStyle(prev))) {
        lc->tree.SetStyle(prev, ts);
        lc->stats.restyled++;
        restyled = true;
        // SetStyle dirtied the node and cleared what taffy cached for it.
        LayoutMeasureLogReset(rec);
    }

    uint64_t key = LayoutMeasureKey(sc->ctx, e);
    bool hadBaseline = rec->hasBaseline;
    rec->hasBaseline = HasLayoutBaseline(e);
    sc->hasBaseline |= rec->hasBaseline;
    if (key != rec->measKey) {
        rec->measKey = key;
        if (!restyled && !hadBaseline && !rec->hasBaseline &&
            LayoutMeasureStillHolds(sc->ctx, rec)) {
            // New content, same answers: what taffy cached still holds.
            lc->stats.remeasureHeld++;
        } else {
            lc->tree.MarkDirty(prev);
            LayoutMeasureLogReset(rec);
            lc->stats.remeasured++;
        }
    }

    // The children, in order. A `fixed` child is not one of this node's — it
    // hangs off the root — so it is collected and skipped here, and the index
    // only counts the ones that stay.
    //
    // Drop whatever this node has past the new child count *before* making
    // anything, so InsertNode recycles. LayoutShrink already did this for
    // every reused node; keeping it here covers a kind-mismatch replace
    // that shrink skipped. Skip that on the root: its taffy children
    // include last frame's `fixed` overlays, which the pass below reuses;
    // treating them as extras rebuilt every popover on every frame.
    int want = 0;
    for (El* c = e->first; c; c = c->next) {
        if (!c->style.fixed) {
            want++;
        }
    }
    bool dropped = false;
    if (!isRoot) {
        for (int j = lc->tree.ChildCount(prev) - 1; j >= want; j--) {
            LayoutDropSubtree(lc, lc->tree.ChildAtIndex(prev, j));
            dropped = true;
        }
    }
    int i = 0;
    for (El* c = e->first; c; c = c->next) {
        if (c->style.fixed) {
            VecAppend(gLayoutFixed, c);
            continue;
        }
        int had = lc->tree.ChildCount(prev);
        if (i < had) {
            taffy::NodeId old = lc->tree.ChildAtIndex(prev, i);
            LayoutNode* oldRec = (LayoutNode*)lc->tree.GetNodeContext(old);
            if (oldRec && oldRec->kind == (uint8_t)c->kind) {
                taffy::NodeId now = LayoutSync(sc, c, old, true, false);
                if (now != old) {
                    lc->tree.ReplaceChildAtIndex(prev, i, now);
                    LayoutDropSubtree(lc, old);
                }
            } else {
                // Kind mismatch: recycle the old subtree before building
                // so InsertNode does not `new NodeData` while the old
                // slots are still live.
                lc->tree.RemoveChildAtIndex(prev, i);
                LayoutDropSubtree(lc, old);
                taffy::NodeId now = LayoutBuild(sc, c, false);
                lc->tree.InsertChildAtIndex(prev, i, now);
            }
        } else {
            lc->tree.AddChild(prev, LayoutBuild(sc, c, false));
        }
        i++;
    }
    // taffy's Remove does not dirty the parent — Rust's does not either,
    // because Rust's callers reach for `set_children`, which does. A node
    // that lost a child and changed in no other way would otherwise keep the
    // layout it had when the child was still there.
    if (dropped) {
        lc->tree.MarkDirty(prev);
    }
    return prev;
}

// Everything in the cache goes back, so the next pass builds from nothing.
static void LayoutCacheReset(LayoutCache* lc) {
    lc->tree.Clear();
    lc->spare.len = 0;
    for (int i = 0; i < len(lc->pool); i++) {
        lc->pool[i]->el = nullptr;
        VecAppend(lc->spare, lc->pool[i]);
    }
    lc->hasRoot = false;
    lc->root = taffy::NodeId{};
}

// ─── writing the result back ─────────────────────────────────────────────

static void WriteBackEl(LayoutCache* lc, PaintCtx* ctx, El* e, float originX,
                        float originY);
// The caret's window position, measured the way paint measures it. Called
// from write-back so a later sibling's prepaint — a completion menu — sees
// this frame's caret. Defined beside PaintCaretAt.
static void PublishCaretGeometry(PaintCtx* ctx, El* e);

static void ShiftElTree(El* e, float dx, float dy) {
    if (!e || (dx == 0 && dy == 0)) {
        return;
    }
    e->x += dx;
    e->y += dy;
    for (El* c = e->first; c; c = c->next) {
        ShiftElTree(c, dx, dy);
    }
}

static void WriteBackChildren(LayoutCache* lc, PaintCtx* ctx, El* e) {
    // A scrolled box slides its in-flow content; an out-of-flow child is
    // pinned to the box and does not move with it, which is what the old
    // engine's PlaceOutOfFlow did. The parent is position:relative in taffy,
    // so this child's location is already in the parent's border box.
    float inFlowX = e->x - e->PhysicalScrollX(ctx);
    float inFlowY = e->y - e->PhysicalScrollY(ctx);
    for (El* c = e->first; c; c = c->next) {
        if (c->style.fixed) {
            continue;
        }
        if (c->style.absolute) {
            WriteBackEl(lc, ctx, c, e->x, e->y);
        } else {
            WriteBackEl(lc, ctx, c, inFlowX, inFlowY);
        }
    }
}

void LayoutSetScrollY(PaintCtx* ctx, El* e, float offset) {
    float oldScroll = e->PhysicalScrollY(ctx);
    e->scrollY = offset;
    float delta = oldScroll - e->PhysicalScrollY(ctx);
    if (delta == 0) return;
    for (El* child = e->first; child; child = child->next) {
        if (!child->style.fixed && !child->style.absolute)
            LayoutMoveEl(child, child->x, child->y + delta);
    }
}

// Padding, margin and gap that were relative(f) become the DIPs taffy
// resolved them to, so what reads the box after layout — anchored overlays
// and inputs read its padding — reads pixels. Taffy reports padding and
// margin; a gap resolves against the container's own content box, per axis.
static void ResolveRelLengths(El* e, const taffy::Layout& l) {
    Style& s = e->style;
    uint16_t bits = s.relLengths & (uint16_t)(kRelPad | kRelMargin | kRelGap);
    if (!bits) {
        return;
    }
    if (bits & kRelPad) {
        s.pad = {l.padding.left, l.padding.right, l.padding.top,
                 l.padding.bottom};
    }
    if (bits & kRelMargin) {
        s.margin = {l.margin.left, l.margin.right, l.margin.top,
                    l.margin.bottom};
    }
    if (bits & kRelGapX) {
        s.gapX *= l.ContentBoxWidth();
    }
    if (bits & kRelGapY) {
        s.gapY *= l.ContentBoxHeight();
    }
    s.relLengths &= (uint16_t)~bits;
}

// The left edge of every character boundary of `text`, in the font of `e`, and
// the run's width at len(text). Bytes inside a character are -1.
static float* TextRunEdges(PaintCtx* ctx, const El* e, Str text) {
    TextLayout* whole =
        TextMeasLayout(ctx, text, e->laidFont, 0, false, ElTextWeight(e),
                       e->style.lineHeight, nullptr, nullptr, TextAlign::Left);
    if (!whole) return nullptr;
    int n = len(text);
    float* edge =
        (float*)Alloc(e->arena, (int)(sizeof(float) * (size_t)(n + 1)));
    for (int i = 0; i <= n; i++) {
        edge[i] = -1;
    }
    for (int i = 0; i < n;) {
        int next = i + 1;
        while (next < n && ((uint8_t)text.s[next] & 0xc0) == 0x80) {
            next++;
        }
        // Text of both directions has more than one rectangle.
        Bounds rects[16];
        int count =
            i > 0 ? TextLayoutRangeRects(whole, text, 0, i, rects, 16) : 0;
        edge[i] = 0;
        for (int r = 0; r < std::min(count, 16); r++) edge[i] += rects[r].w;
        i = next;
    }
    edge[n] = TextLayoutSize(whole).w;
    TextLayoutRelease(whole);
    return edge;
}

static float TextRunWidth(PaintCtx* ctx, const El* e, Str text) {
    if (len(text) == 0) return 0;
    TextLayout* tl =
        TextMeasLayout(ctx, text, e->laidFont, 0, false, ElTextWeight(e),
                       e->style.lineHeight, nullptr, nullptr, TextAlign::Left);
    if (!tl) return 0;
    float width = TextLayoutSize(tl).w;
    TextLayoutRelease(tl);
    return width;
}

// line_wrapper.rs trim_truncation_end: how much of `text` is left without the
// whitespace and the ASCII punctuation at its end.
static int TrimTruncationEnd(Str text) {
    int end = len(text);
    while (end > 0) {
        int at = Utf8Prev(text, end);
        uint32_t c = 0;
        if (Utf8At(text, at, &c) <= 0) break;
        bool punctuation = c < 128 && ispunct((int)c);
        if (!punctuation && !IsUnicodeWhitespace(c)) break;
        end = at;
    }
    return end;
}

void ElShortenLines(PaintCtx* ctx, El* e, Str text, float width) {
    if (e->kind != ElKind::Text || !e->arena) return;
    Str ellipsis = StrL("\xe2\x80\xa6");
    StrBuilder out;
    float widest = 0;
    bool shortened = false;
    for (int at = 0; at <= len(text);) {
        Str line = Str(text.s + at, len(text) - at);
        int newline = StrFind(line, StrL("\n"));
        if (newline >= 0) line.len = newline;
        if (at > 0) out.AppendChar('\n');
        at += len(line) + 1;
        // Single characters can add up to more than the shaped line (joined
        // Arabic letters), so only a line that is too wide is cut.
        float lineWidth = TextRunWidth(ctx, e, line);
        int keep = 0;
        if (len(line) > 0 && floorf(lineWidth) > width) {
            // should_truncate_line, TruncateFrom::End: what is kept ends before
            // the last character that still left room for the ellipsis.
            const float* edge = TextRunEdges(ctx, e, line);
            float suffix = TextRunWidth(ctx, e, ellipsis);
            for (int i = 0; edge && i < len(line); i++) {
                if (edge[i] < 0) continue;
                if (edge[i] + suffix < width) keep = i;
            }
            keep = TrimTruncationEnd(Str(line.s, keep));
        }
        // shape_placeholder_line: where only the ellipsis would be left, as of
        // a pattern such as `(___) ___-____`, the line stays whole and the edge
        // cuts it.
        if (keep > 0) {
            line.len = keep;
            shortened = true;
            out.Append(line);
            out.Append(ellipsis);
            Str kept = Str(out.els + len(out) - keep - len(ellipsis),
                           keep + len(ellipsis));
            lineWidth = TextRunWidth(ctx, e, kept);
        } else {
            out.Append(line);
        }
        widest = std::max(widest, lineWidth);
    }
    Str shown = shortened ? StrDup(e->arena, Str(out.els, len(out))) : text;
    if (StrEq(shown, e->text)) return;
    e->text = shown;
    e->w = widest;
    e->laidMaxW = 0;
    bool cached = false;
    TextLayout* tl =
        TextMeasLayout(ctx, e->text, e->laidFont, 0, false, ElTextWeight(e),
                       e->style.lineHeight, nullptr, &cached, ElTextAlign(e),
                       ElTextFontRanges(e));
    e->laidLayout = cached ? tl : nullptr;
    if (tl) TextLayoutRelease(tl);
}

// LineWrapper::truncate_line for TruncateFrom::Start and ::Middle, which
// the paint backend's own ellipsis cannot draw: once the box is known, a run
// that does not fit it is replaced by the kept part and the ellipsis, the
// string GPUI shapes in its place. Character widths are read off the shaped
// run (the gap between one character's left edge and the next's), where
// Rust sums each character's advance, which differs only by kerning.
static void TruncateTextStartOrMiddle(PaintCtx* ctx, El* e) {
    const Style& s = e->style;
    if (!s.truncate || s.wrap || s.textOverflow == 0 || e->nSpans > 0 ||
        !e->arena || len(e->text) <= 0 || e->w <= 0) {
        return;
    }
    Str text = e->text;
    const float* edge = TextRunEdges(ctx, e, text);
    if (!edge) return;
    int n = len(text);
    float total = edge[n];
    Str ellipsis = StrL("\xe2\x80\xa6");
    float suffixWidth = TextRunWidth(ctx, e, ellipsis);
    float truncateWidth = e->w;
    auto charWidth = [&](int at) {
        int next = at + 1;
        while (next < n && edge[next] < 0) {
            next++;
        }
        return edge[next] - edge[at];
    };
    int keepFrom = -1;
    int keepTo = -1;
    if (s.textOverflow == 1) {
        // should_truncate_line, TruncateFrom::Start: walk back from the end;
        // the kept tail starts after the last character that still left
        // room for the ellipsis.
        float width = 0;
        int truncateIx = 0;
        bool truncated = false;
        for (int i = n - 1; i >= 0; i--) {
            if (edge[i] < 0) continue;
            if (width + suffixWidth < truncateWidth) truncateIx = i;
            width += charWidth(i);
            if (floorf(width) > truncateWidth) {
                truncated = true;
                break;
            }
        }
        if (!truncated) return;
        // ceil_char_boundary(truncate_ix + 1)
        int from = truncateIx + 1;
        while (from < n && edge[from] < 0) from++;
        keepFrom = from;
    } else {
        // should_truncate_line_middle: two thirds of the room for the
        // front, the rest for the back, the ellipsis between.
        if (total <= truncateWidth) return;
        float budget = truncateWidth - suffixWidth;
        int frontEnd = 0;
        int backStart = n;
        if (budget > 0) {
            float frontBudget = budget * (2.f / 3.f);
            float backBudget = budget - frontBudget;
            float front = 0;
            for (int i = 0; i < n; i++) {
                if (edge[i] < 0) continue;
                float w = charWidth(i);
                if (front + w > frontBudget) break;
                front += w;
                frontEnd = i + 1;
                while (frontEnd < n && edge[frontEnd] < 0) frontEnd++;
            }
            float back = 0;
            for (int i = n - 1; i >= 0; i--) {
                if (edge[i] < 0) continue;
                float w = charWidth(i);
                if (back + w > backBudget) break;
                back += w;
                backStart = i;
            }
        }
        if (budget <= 0 || frontEnd >= backStart) {
            frontEnd = 0;
            backStart = n;
        }
        keepTo = frontEnd;
        keepFrom = backStart;
    }
    StrBuilder out;
    if (keepTo > 0) out.Append(Str(text.s, keepTo));
    out.Append(ellipsis);
    if (keepFrom < n) out.Append(Str(text.s + keepFrom, n - keepFrom));
    e->text = StrDup(e->arena, Str(out.els, len(out)));
    // The run now fits, and the backend's own end ellipsis would only get
    // in its way.
    e->style.truncate = false;
}

static void WriteBackEl(LayoutCache* lc, PaintCtx* ctx, El* e, float originX,
                        float originY) {
    const taffy::Layout& l = lc->tree.GetLayout(taffy::NodeId{e->layoutNode});
    e->x = originX + l.location.x;
    e->y = originY + l.location.y;
    e->w = l.size.w;
    e->h = l.size.h;
    // A collapsed reveal does not paint its child, which is where BoundsOut
    // is otherwise copied. Layout has the measurement either way.
    if (e->boundsOut) {
        *e->boundsOut = e->Bounds();
    }
    // Keep the content extent in logical scroll units. A reversed origin
    // increases the reachable range toward the physical left or top.
    auto reversed = l.scrollableOverflowRect.Reversed();
    e->scrollOriginReversedX = reversed.x;
    e->scrollOriginReversedY = reversed.y;
    e->contentW =
        reversed.x ? e->w + l.ScrollWidth() : l.scrollableOverflowRect.Right();
    e->contentH = reversed.y ? e->h + l.ScrollHeight()
                             : l.scrollableOverflowRect.Bottom();
    // An empty field lays the placeholder out, and that run is not
    // scrollable content (element.rs widest_laid_out_line).
    if (e->input && e->style.overflowX == Overflow::Scroll &&
        len(e->input->text) == 0 && e->contentW > e->w) {
        e->contentW = e->w;
    }
    ResolveRelLengths(e, l);

    // The rows of an auto-grow field are laid out next, and scroll within
    // what the box leaves them. The builder knows only the height it asked for.
    if (e->input && e->input->mode.kind == LayoutModeKind::AutoGrow &&
        e->style.overflowY == Overflow::Scroll && !LayoutInScratchPass()) {
        bool asBuilt = e->style.height > 0 && e->h >= e->style.height - 0.01f;
        e->input->limitedViewH =
            asBuilt ? 0 : e->h - e->style.pad.VerticalAxisSum();
    }

    // The virtualized column chooses its rows in prepaint. Give an explicit
    // scroll request the final viewport, including for a relative height.
    bool inputScrollRequested = e->input && e->input->hasDeferredScroll &&
                                e->style.overflowY == Overflow::Scroll &&
                                !LayoutInScratchPass();
    if (inputScrollRequested) {
        e->input->viewH = e->h - e->style.pad.VerticalAxisSum();
    }

    // Use the new scroll extent before positioning rows and carets. A stale
    // offset can point beyond the last glyph after an edit or a resize.
    bool hasScrollX = e->style.overflowX == Overflow::Scroll;
    if (e->input && InputIsMultiLine(e->input) && !LayoutInScratchPass() &&
        (hasScrollX ||
         (e->input->softWrap && e->style.overflowY == Overflow::Scroll))) {
        float padding = e->style.pad.HorizontalAxisSum();
        float viewW = e->w - padding;
        float contentW = hasScrollX ? e->contentW - padding : viewW;
        float wantX = e->input->hasDeferredScroll ? e->input->deferredScrollX
                      : hasScrollX                ? e->scrollX
                                                  : e->input->scrollX;
        e->scrollX = InputClampHorizontalScrollOffset(wantX, contentW, viewW,
                                                      e->input->align != 0);
        e->input->contentW = contentW;
        e->input->scrollX = e->scrollX;
        if (inputScrollRequested || hasScrollX) {
            e->input->viewW = viewW;
        }
    }

    // The shaped run paint wants, taken from the text cache at the size
    // layout settled on. Releasing our reference is safe because a cached run
    // belongs to the cache until TextMeasEndFrame, well after paint.
    if (e->kind == ElKind::Text) {
        // An aligned run is laid out in its box even when it does not wrap,
        // since that box is what its line is aligned inside.
        TruncateTextStartOrMiddle(ctx, e);
        bool constrain = e->style.wrap || e->style.truncate ||
                         ElTextAlign(e) != TextAlign::Left;
        // Wrapped leaves shape at their inner width, matching the
        // constraint taffy passed to the measure callback.
        float measW =
            e->style.wrap ? l.ContentBoxWidth() : (constrain ? e->w : 0.0f);
        e->laidMaxW = measW;
        bool cached = false;
        TextLayout* tl =
            TextMeasLayout(ctx, e->text, e->laidFont, measW, e->style.wrap,
                           ElTextWeight(e), e->style.lineHeight, nullptr,
                           &cached, ElTextAlign(e), ElTextFontRanges(e));
        e->laidLayout = cached ? tl : nullptr;
        if (tl) {
            TextLayoutRelease(tl);
        }
    }

    // GPUI clamps the offset on the scroll handle while laying its box out
    // (`clamp_scroll_position`): the bounds may have grown past the content
    // since the offset was set, and a stale offset would show the middle of a
    // box that no longer scrolls, with no bar left to get back to the top.
    // The view that owns the offset hears the corrected value after this frame
    // paints, the same way a scrollbar drag reports its offset.
    if (!e->input && !LayoutOwnsScrollExtent(ctx, e) &&
        (e->style.overflowX == Overflow::Scroll ||
         e->style.overflowY == Overflow::Scroll)) {
        float mostY = e->contentH - e->h;
        float mostX = e->contentW - e->w;
        if (mostY < 0) mostY = 0;
        if (mostX < 0) mostX = 0;
        float offY = e->scrollY;
        float offX = e->scrollX;
        if (e->style.overflowY == Overflow::Scroll && offY > mostY) {
            offY = mostY;
        }
        if (e->style.overflowX == Overflow::Scroll && offX > mostX) {
            offX = mostX;
        }
        if (offY < 0) offY = 0;
        if (offX < 0) offX = 0;
        if (offY != e->scrollY || offX != e->scrollX) {
            e->scrollY = offY;
            e->scrollX = offX;
            Window* win = ctx ? ctx->window : nullptr;
            if (win && !LayoutInScratchPass() && e->onScroll.IsValid()) {
                // Element pointers are valid through delivery in this frame.
                // Distinct boxes can share a scroll ID, including zero.
                auto& notes = win->scrollClampNotes;
                Window::ScrollClampNote note{
                    e, e->onScroll, {e->scrollId, offY, offX}};
                int i = 0;
                while (i < len(notes) && notes[i].element != e) {
                    i++;
                }
                if (i == len(notes)) {
                    VecAppend(notes, note);
                } else {
                    notes[i] = note;
                }
            }
        }
    }

    WriteBackChildren(lc, ctx, e);
    if (inputScrollRequested) {
        e->scrollY = InputLayoutScrollY(e->input);
        e->scrollX = e->input->scrollX;
        if (hasScrollX) {
            e->contentW = e->input->contentW + e->style.pad.HorizontalAxisSum();
        }
    }
    // GPUI Element::prepaint: the box is final. A virtual list binds visible
    // rows here from the laid-out viewport, as layout_as_root / prepaint_at.
    if (e->prePaint) {
        e->prePaint(ctx, e, e->customUser);
    }
    if (e->lifecycle && e->lifecycle->afterLayout) {
        e->lifecycle->afterLayout(ctx, e, e->lifecycle->user);
    }
    if (e->lifecycle && e->lifecycle->observeSize.IsValid() && ctx->window) {
        Size size = {e->w, e->h};
        ListenerCall(ctx->app, ctx->window, e->lifecycle->observeSize, &size);
    }
    // After prepaint, so a column that rebuilds its rows there (soft wrap)
    // has already written the caret run back. Fixed menus are written back
    // after the whole tree, and read this.
    PublishCaretGeometry(ctx, e);
}

static float PositionMax(float a, float b) {
    return a > b ? a : b;
}

static Bounds AnchoredClamp(Bounds b, Size view, Edges margin) {
    float rightLimit = PositionMax(view.w - margin.right, margin.left);
    float bottomLimit = PositionMax(view.h - margin.bottom, margin.top);
    if (b.Right() > rightLimit) {
        b.x -= b.Right() - rightLimit;
    }
    if (b.x < margin.left) {
        b.x = margin.left;
    }
    if (b.Bottom() > bottomLimit) {
        b.y -= b.Bottom() - bottomLimit;
    }
    if (b.y < margin.top) {
        b.y = margin.top;
    }
    return b;
}

AnchoredPosition AnchoredSideResolve(Bounds trigger, Size popup, Size view,
                                     float margin, int preferred, int align,
                                     float offset) {
    return AnchoredSideResolve(trigger, popup, view, EdgesAll(margin),
                               preferred, align, offset);
}

AnchoredPosition AnchoredSideResolve(Bounds trigger, Size popup, Size view,
                                     Edges margin, int preferred, int align,
                                     float offset) {
    float rightLimit = PositionMax(view.w - margin.right, margin.left);
    float bottomLimit = PositionMax(view.h - margin.bottom, margin.top);
    float availLeft = PositionMax(trigger.x - margin.left, 0.f);
    float availRight = PositionMax(rightLimit - trigger.Right(), 0.f);
    float availAbove = PositionMax(trigger.y - margin.top, 0.f);
    float availBelow = PositionMax(bottomLimit - trigger.Bottom(), 0.f);

    // A side fits when it has room for the popup and the `offset` gap before
    // it.
    float needW = popup.w + offset;
    float needH = popup.h + offset;

    // Placement ordinals: Top 0, Bottom 1, Left 2, Right 3. The arms are in
    // positioner.rs order: preferred, opposite, then the roomier side.
    int placed = 0;
    if (preferred == 3) {
        placed =
            needW <= availRight
                ? 3
                : (needW <= availLeft ? 2 : (availRight >= availLeft ? 3 : 2));
    } else if (preferred == 2) {
        placed =
            needW <= availLeft
                ? 2
                : (needW <= availRight ? 3 : (availLeft >= availRight ? 2 : 3));
    } else if (preferred == 1) {
        placed =
            needH <= availBelow
                ? 1
                : (needH <= availAbove ? 0
                                       : (availBelow >= availAbove ? 1 : 0));
    } else {
        placed =
            needH <= availAbove
                ? 0
                : (needH <= availBelow ? 1
                                       : (availBelow >= availAbove ? 1 : 0));
    }

    float alignedX = trigger.x;
    float alignedY = trigger.y;
    if (align == 1) { // Center
        alignedX = trigger.CenterX() - popup.w * 0.5f;
        alignedY = trigger.CenterY() - popup.h * 0.5f;
    } else if (align == 2) { // End
        alignedX = trigger.Right() - popup.w;
        alignedY = trigger.Bottom() - popup.h;
    }

    Bounds bounds = {0, 0, popup.w, popup.h};
    if (placed == 0) {
        bounds.x = alignedX;
        bounds.y = trigger.y - popup.h - offset;
    } else if (placed == 1) {
        bounds.x = alignedX;
        bounds.y = trigger.Bottom() + offset;
    } else if (placed == 2) {
        bounds.x = trigger.x - popup.w - offset;
        bounds.y = alignedY;
    } else {
        bounds.x = trigger.Right() + offset;
        bounds.y = alignedY;
    }

    AnchoredPosition out = {};
    out.bounds = AnchoredClamp(bounds, view, margin);
    out.placement = (int8_t)placed;
    return out;
}

Point AnchorPosition(Anchor anchor, Bounds t, float offset) {
    switch (anchor) {
        case Anchor::TopLeft:
            return {t.x, t.y + t.h + offset};
        case Anchor::TopCenter:
            return {t.x + t.w * 0.5f, t.y + t.h + offset};
        case Anchor::TopRight:
            return {t.x + t.w, t.y + t.h + offset};
        case Anchor::BottomLeft:
            return {t.x, t.y - offset};
        case Anchor::BottomCenter:
            return {t.x + t.w * 0.5f, t.y - offset};
        case Anchor::BottomRight:
            return {t.x + t.w, t.y - offset};
        case Anchor::LeftCenter:
            return {t.x + t.w + offset, t.y + t.h * 0.5f};
        case Anchor::RightCenter:
            return {t.x - offset, t.y + t.h * 0.5f};
    }
    return {t.x, t.y};
}

AnchoredPosition AnchoredCornerResolve(Anchor anchor, Point at, Size popup,
                                       Size view, float margin) {
    return AnchoredCornerResolve(anchor, at, popup, view, EdgesAll(margin));
}

AnchoredPosition AnchoredCornerResolve(Anchor anchor, Point at, Size popup,
                                       Size view, Edges margin) {
    Bounds bounds = BoundsAt(at, popup);
    if (anchor == Anchor::TopCenter || anchor == Anchor::BottomCenter) {
        bounds.x -= popup.w * 0.5f;
    } else if (anchor == Anchor::TopRight || anchor == Anchor::BottomRight ||
               anchor == Anchor::RightCenter) {
        bounds.x -= popup.w;
    }
    if (anchor == Anchor::BottomLeft || anchor == Anchor::BottomCenter ||
        anchor == Anchor::BottomRight) {
        bounds.y -= popup.h;
    } else if (anchor == Anchor::LeftCenter || anchor == Anchor::RightCenter) {
        bounds.y -= popup.h * 0.5f;
    }
    AnchoredPosition out = {};
    out.bounds = AnchoredClamp(bounds, view, margin);
    return out;
}

// The positioning rules gpui-kit has and CSS does not: an overlay
// anchored under or over its trigger, one centred on it, and the
// `relative(f)` half of a left/right inset. Each moves a subtree that taffy
// has already sized and placed.
struct LayoutAttachment {
    El* popup;
    const El* parent;
};

static void PlaceAnchored(El* e, float viewW, float viewH, Edges frame,
                          Vec<LayoutAttachment>& attachments) {
    for (El* c = e->first; c; c = c->next) {
        bool attached = c->lifecycle && c->lifecycle->anchorAttachment;
        if (attached) VecAppend(attachments, LayoutAttachment{c, e});
        PlaceAnchored(c, viewW, viewH, frame, attachments);
        if (attached) continue;
        const Style& s = c->style;
        bool anchored = s.anchorBelow || s.anchorAbove || s.anchorCenterX ||
                        s.anchorCorner || s.explicitPositioner;
        if (!anchored && (c->style.fixed || !c->style.absolute)) {
            continue;
        }
        // Only a mixed inset — pixels and `relative(f)` together — is left
        // for this pass; a plain percentage went to taffy (ToInset).
        bool mixedLeft =
            s.absLeftRel != 0 && s.absLeft != kAuto && s.absLeft != 0;
        bool mixedRight =
            s.absRightRel != 0 && s.absRight != kAuto && s.absRight != 0;
        if (!anchored && !mixedLeft && !mixedRight) {
            continue;
        }
        float innerW = e->w - e->style.pad.HorizontalAxisSum();
        if (innerW < 0) {
            innerW = 0;
        }
        float ax = c->x;
        float ay = c->y;
        // A `fixed` popup was laid out against the window — which is the
        // point, since that is the width its content had to shape against,
        // the way Rust's Positioner sits in the deferred layer rather than
        // inside the trigger. Where it goes is still the trigger's business,
        // so the inset it named is read off the trigger's box here.
        if (s.fixed && anchored) {
            ax = e->x + (s.absLeft == kAuto ? 0.f : s.absLeft);
            if (s.absRight != kAuto) {
                ax = e->x + e->w - s.absRight - c->w;
            }
            ay = e->y;
        }
        if (mixedLeft) {
            float absL = (s.absLeft == kAuto ? 0.f : s.absLeft);
            ax = e->x + e->style.pad.left + absL + innerW * s.absLeftRel;
        }
        if (mixedRight) {
            float absR = (s.absRight == kAuto ? 0.f : s.absRight);
            ax = e->x + e->w - e->style.pad.right - absR -
                 innerW * s.absRightRel - c->w;
        }
        bool below = s.anchorBelow;
        if ((s.anchorBelow || s.anchorAbove) && s.anchorFlip && viewH > 0) {
            // `Positioner::side`, written where the anchor is applied: the
            // requested side if the popup fits there, the opposite side if it
            // fits and the first does not, and the roomier of the two when
            // neither does. The clamp below is what runs afterwards either
            // way, which is the order positioner.rs places and then clamps in.
            float roomBelow =
                viewH - (e->y + e->h) - s.anchorGap - s.anchorMargin;
            float roomAbove = e->y - s.anchorGap - s.anchorMargin;
            float want = below ? roomBelow : roomAbove;
            float other = below ? roomAbove : roomBelow;
            if (want < c->h) {
                below = other >= c->h ? !below : roomBelow >= roomAbove;
            }
        }
        if (s.anchorBelow || s.anchorAbove) {
            ay = below ? (e->y + e->h + s.anchorGap)
                       : (e->y - c->h - s.anchorGap);
        }
        if (s.anchorCenterX) {
            ax = e->x + (e->w - c->w) * 0.5f;
        }
        if (s.anchorCorner) {
            // popup.rs anchor_position followed by
            // Bounds::from_anchor_and_size: the popup's named anchor goes on
            // the trigger's opposite edge, `anchorGap` further out.
            Point at = AnchorPosition(s.anchor, Bounds{e->x, e->y, e->w, e->h},
                                      s.anchorGap);
            ax = at.x;
            ay = at.y;
            if (s.anchor == Anchor::TopCenter ||
                s.anchor == Anchor::BottomCenter) {
                ax -= c->w * 0.5f;
            } else if (s.anchor == Anchor::TopRight ||
                       s.anchor == Anchor::BottomRight ||
                       s.anchor == Anchor::RightCenter) {
                ax -= c->w;
            }
            if (s.anchor == Anchor::BottomLeft ||
                s.anchor == Anchor::BottomCenter ||
                s.anchor == Anchor::BottomRight) {
                ay -= c->h;
            } else if (s.anchor == Anchor::LeftCenter ||
                       s.anchor == Anchor::RightCenter) {
                ay -= c->h * 0.5f;
            }
            // top_1 / bottom_1 on the surface itself: a relative inset, so
            // it moves the box from where the anchor put it.
            if (s.absTop != kAuto) {
                ay += s.absTop;
            } else if (s.absBottom != kAuto) {
                ay -= s.absBottom;
            }
        }
        Edges margin = Edges::New(
            frame.left + s.anchorMargin, frame.right + s.anchorMargin,
            frame.top + s.anchorMargin, frame.bottom + s.anchorMargin);
        if (c->lifecycle && c->lifecycle->anchorBoundary) {
            margin = PositionerBoundaryMargin(
                margin, *c->lifecycle->anchorBoundary, {viewW, viewH});
        }
        int8_t placedSide = -1;
        if (s.anchorBelow || s.anchorAbove) {
            placedSide = (int8_t)(below ? Placement::Bottom : Placement::Top);
        }
        if (s.explicitPositioner) {
            AnchoredPosition resolved =
                s.positionerCorner
                    ? AnchoredCornerResolve(s.anchor, s.positionerPoint,
                                            {c->w, c->h}, {viewW, viewH},
                                            margin)
                    : AnchoredSideResolve(s.positionerTrigger, {c->w, c->h},
                                          {viewW, viewH}, margin,
                                          s.positionerPlacement,
                                          s.positionerAlign, s.anchorGap);
            ax = resolved.bounds.x;
            ay = resolved.bounds.y;
            placedSide = resolved.placement;
        }
        // positioner.rs `clamp`: whatever the corner worked out, the popup is
        // then pulled back inside the viewport with WINDOW_MARGIN to spare.
        // It never flips — that is the side strategy's job — so a popup with
        // nowhere to go simply sits against the edge. The client inset is
        // kept only on untiled edges of a client-decorated window.
        if (anchored && viewW > 0 && viewH > 0) {
            float rightLimit = viewW - margin.right > margin.left
                                   ? viewW - margin.right
                                   : margin.left;
            float bottomLimit = viewH - margin.bottom > margin.top
                                    ? viewH - margin.bottom
                                    : margin.top;
            if (ax + c->w > rightLimit) {
                ax = rightLimit - c->w;
            }
            if (ax < margin.left) {
                ax = margin.left;
            }
            if (ay + c->h > bottomLimit) {
                ay = bottomLimit - c->h;
            }
            if (ay < margin.top) {
                ay = margin.top;
            }
        }
        if (s.explicitPositioner) {
            // positioner.rs rounds the offset it installs for prepaint. The
            // C++ element itself is moved instead, so rounding its resolved
            // window origin is the equivalent for this absolute group.
            ax = roundf(ax);
            ay = roundf(ay);
        }
        LayoutMoveEl(c, ax, ay);
        if (c->onPlaced && anchored) {
            Bounds trigger = s.explicitPositioner && !s.positionerCorner
                                 ? s.positionerTrigger
                                 : Bounds{e->x, e->y, e->w, e->h};
            AnchoredPosition placed = {Bounds{ax, ay, c->w, c->h}, placedSide};
            c->onPlaced->fn(c->onPlaced->user, placed, trigger);
        }
    }
}

// Walks in the same child order PrepareEl does, so a path recorded here is
// the path the next prepare looks up.
static void RecordNamedGroups(Window* win, El* e, uint64_t path) {
    if (!win || !e) return;
    const ElStyleStates* states = e->StyleStates();
    if (states && len(ArenaStrGet(e->arena, states->groupName)) &&
        win->namedGroupCount < kNamedGroupCap) {
        NamedGroupBound& bound = win->namedGroups[win->namedGroupCount++];
        bound.path = path;
        bound.idHash = GroupIdHash(e->id);
        bound.x = e->x;
        bound.y = e->y;
        bound.w = e->w;
        bound.h = e->h;
    }
    int childIndex = 0;
    for (El* c = e->first; c; c = c->next, childIndex++) {
        RecordNamedGroups(win, c, MixGroupPath(path, childIndex));
    }
}

// The one layout pass, with the space it is run in left to the caller: the
// frame runs it against the viewport, a measure runs it against MinContent.
static void LayoutElIn(LayoutCache* lc, PaintCtx* ctx, El* e, float x, float y,
                       float availW, float availH, bool minContent,
                       float inheritFont, Rgba inheritFg) {
    if (!e || !lc) {
        return;
    }
    gLayoutDepth++;
    bool outer = gLayoutDepth == 1 && gMeasureDepth == 0;
    if (outer && ctx) ctx->namedGroupDepth = 0;
    if (!lc->ready) {
        lc->tree.Init(256);
        // GPUI calls `taffy.disable_rounding()`; everything above paint here
        // is DIPs, and the backends snap to the pixel grid themselves.
        lc->tree.DisableRounding();
        lc->ready = true;
    }
    float dpi = ctx ? ctx->dpi : 0.0f;
    if (!LayoutReuseOn() || lc->dpi != dpi) {
        LayoutCacheReset(lc);
        lc->dpi = dpi;
    }
    gLayoutFixed.len = 0;
    lc->stats = LayoutCacheStats{};
    lc->tree.allocs = 0;

    PrepareEl(ctx, e, inheritFont, inheritFg, 1, !minContent);

    LayoutSyncCtx sc = {lc, ctx, availW, availH};
    // Recycle a root of a different kind before building, so InsertNode
    // reuses its slots. A child in a list cannot be dropped first — that
    // shifts the indices the caller is walking.
    if (lc->hasRoot) {
        LayoutNode* rec = (LayoutNode*)lc->tree.GetNodeContext(lc->root);
        if (!rec || rec->kind != (uint8_t)e->kind) {
            LayoutDropSubtree(lc, lc->root);
            lc->hasRoot = false;
            lc->root = taffy::NodeId{};
        }
    }
    if (lc->hasRoot) {
        LayoutShrink(&sc, e, lc->root, true);
    }
    // Rust's `stretch_auto_size_to_fill` is applied to the root's style
    // inside the sync, so that the style the node carries is the one the
    // next frame compares against.
    taffy::NodeId root = LayoutSync(&sc, e, lc->root, lc->hasRoot, true);
    if (lc->hasRoot && root != lc->root) {
        LayoutDropSubtree(lc, lc->root);
    }
    lc->root = root;
    lc->hasRoot = true;

    // A `fixed` element resolves its insets against the window, so it hangs
    // off the root rather than off whatever built it. They come after the
    // root's own children, in the order the walk found them, which is what
    // makes the position they are matched by stable.
    int own = 0;
    for (El* c = e->first; c; c = c->next) {
        if (!c->style.fixed) {
            own++;
        }
    }
    int wantFixed = own + len(gLayoutFixed);
    bool droppedFixed = false;
    for (int j = lc->tree.ChildCount(root) - 1; j >= wantFixed; j--) {
        LayoutDropSubtree(lc, lc->tree.ChildAtIndex(root, j));
        droppedFixed = true;
    }
    for (int i = 0; i < len(gLayoutFixed); i++) {
        El* f = gLayoutFixed[i];
        int at = own + i;
        bool had = at < lc->tree.ChildCount(root);
        if (!had) {
            lc->tree.AddChild(root, LayoutBuild(&sc, f, false));
            continue;
        }
        taffy::NodeId old = lc->tree.ChildAtIndex(root, at);
        LayoutNode* oldRec = (LayoutNode*)lc->tree.GetNodeContext(old);
        if (oldRec && oldRec->kind == (uint8_t)f->kind) {
            taffy::NodeId now = LayoutSync(&sc, f, old, true, false);
            if (now != old) {
                lc->tree.ReplaceChildAtIndex(root, at, now);
                LayoutDropSubtree(lc, old);
            }
        } else {
            lc->tree.RemoveChildAtIndex(root, at);
            LayoutDropSubtree(lc, old);
            lc->tree.InsertChildAtIndex(root, at, LayoutBuild(&sc, f, false));
        }
    }
    if (droppedFixed) {
        lc->tree.MarkDirty(root);
    }

    lc->tree.EachUnreachable(root, LayoutDropUnreachable, lc);

    // This pass's own copy of the fixed elements. A measure during the layout
    // and a virtual list binding its rows at prepaint, in the write-back
    // below, both run a layout of their own, which starts the shared list
    // over — and a dialog opened over a page with a list in it then never
    // had its box written back, so it was not drawn.
    Vec<El*> fixed;
    if (len(gLayoutFixed) > 0) {
        fixed = gLayoutFixed;
    }

    taffy::SizeAvail space;
    if (minContent) {
        space.width = taffy::AvailableSpace::MinContent();
        space.height = taffy::AvailableSpace::MinContent();
    } else {
        space.width = availW > 0 ? taffy::AvailableSpace::Definite(availW)
                                 : taffy::AvailableSpace::MaxContent();
        space.height = availH > 0 ? taffy::AvailableSpace::Definite(availH)
                                  : taffy::AvailableSpace::MaxContent();
    }

    LayoutMeasureCtx mc = {ctx, lc->tree.calc};
    lc->tree.ComputeLayoutWithMeasure(
        root, space, LayoutMeasure, &mc,
        sc.hasBaseline ? LayoutFirstBaseline : nullptr);

    WriteBackEl(lc, ctx, e, x, y);
    // The fixed elements are laid out as children of the root, so their boxes
    // come out in window coordinates already.
    for (int i = 0; i < len(fixed); i++) {
        WriteBackEl(lc, ctx, fixed[i], 0, 0);
    }
    Edges frame = {};
    if (ctx) {
        if (ctx->window) {
            frame =
                PositionerFrameInsets(WindowClientDecorated(ctx->window),
                                      ctx->window->tiling, ctx->clientInset);
        } else {
            frame = EdgesAll(ctx->clientInset);
        }
    }
    Size view = {ctx ? ctx->viewW : 0.f, ctx ? ctx->viewH : 0.f};
    LayoutAttachment nearby[8];
    Vec<LayoutAttachment> attachments;
    VecUseExternalBuffer(attachments, nearby);
    PlaceAnchored(e, view.w, view.h, frame, attachments);
    // Attachments use the final parent position, including parents that are
    // themselves anchored, and are collected in parent-first order.
    for (const LayoutAttachment& entry : attachments) {
        El* popup = entry.popup;
        const AnchoredSideAttachment& attachment = *popup->lifecycle
                                                        ->anchorAttachment;
        Bounds parent = entry.parent->Bounds();
        Bounds target = PositionerOutset(parent, attachment.outsets);
        float pad = attachment.margin;
        Edges margin = Edges::New(frame.left + pad, frame.right + pad,
                                  frame.top + pad, frame.bottom + pad);
        auto placed = PositionSideWithin(
            target, {popup->w, popup->h}, {0, 0, view.w, view.h}, margin,
            (Placement)attachment.placement, Align::Start);
        LayoutMoveEl(popup, placed.bounds.x, placed.bounds.y);
        if (popup->onPlaced) {
            popup->onPlaced
                ->fn(popup->onPlaced->user,
                     {placed.bounds, (int8_t)placed.placement}, parent);
        }
    }
    VecReset(attachments);
    if (outer && !minContent && ctx && ctx->window) {
        Window* win = ctx->window;
        win->namedGroupCount = 0;
        RecordNamedGroups(win, e, 1);
        win->prevNamedGroupCount = win->namedGroupCount;
        for (int i = 0; i < win->namedGroupCount; i++) {
            win->prevNamedGroups[i] = win->namedGroups[i];
        }
    }
    lc->stats.allocs = lc->tree.allocs;
    gLayoutDepth--;
}

void LayoutEl(PaintCtx* ctx, El* e, float x, float y, float availW,
              float availH, float inheritFont, Rgba inheritFg,
              LayoutCache* lc) {
    if (!lc) {
        LayoutCacheReset(&gMeasureCache);
        lc = &gMeasureCache;
    }
    bool scratch = lc == &gMeasureCache;
    gMeasureDepth += scratch ? 1 : 0;
    LayoutElIn(lc, ctx, e, x, y, availW, availH, false, inheritFont, inheritFg);
    gMeasureDepth -= scratch ? 1 : 0;
}

Size MeasureEl(PaintCtx* ctx, El* e, float inheritFont, Rgba inheritFg) {
    if (!e) {
        return Size{0, 0};
    }
    // A measure builds an element tree of its own that has nothing to do with
    // the last one, so its cache keeps the node slots and the records and
    // starts over on the tree.
    LayoutCacheReset(&gMeasureCache);
    gMeasureDepth++;
    LayoutElIn(&gMeasureCache, ctx, e, 0, 0, 0, 0, true, inheritFont,
               inheritFg);
    gMeasureDepth--;
    return Size{e->w, e->h};
}

Size MeasureElAtWidth(PaintCtx* ctx, El* e, float width) {
    if (!e) return Size{0, 0};
    LayoutCacheReset(&gMeasureCache);
    gMeasureDepth++;
    LayoutElIn(&gMeasureCache, ctx, e, 0, 0, width, 0, false, 0, {});
    gMeasureDepth--;
    return Size{e->w, e->h};
}

LayoutCache* LayoutCacheNew() {
    return new LayoutCache();
}

// gpui-fast keeps a row's nodes for 240 frames after it leaves the viewport,
// so scrolling back over it reuses them. Past the cap the least recently
// claimed goes first: a fling through a long list must not keep a cache per
// row it passed.
static const uint64_t kRowLayoutKeepFrames = 240;
static const int kRowLayoutCap = 256;

static void LayoutRowCacheSweep(Window* win) {
    uint64_t now = win->frameSeq;
    int keep = 0;
    for (int i = 0; i < len(win->rowLayouts); i++) {
        Window::RowLayout r = win->rowLayouts[i];
        if (now > r.lastFrame + kRowLayoutKeepFrames) {
            LayoutCacheFree(r.cache);
            continue;
        }
        win->rowLayouts[keep++] = r;
    }
    win->rowLayouts.len = keep;
}

LayoutCache* LayoutRowCache(PaintCtx* ctx, uint64_t list, int index) {
    Window* win = ctx ? ctx->window : nullptr;
    if (!win || LayoutInScratchPass()) {
        return nullptr;
    }
    uint64_t now = win->frameSeq;
    if (win->rowLayoutSweptAt != now) {
        win->rowLayoutSweptAt = now;
        LayoutRowCacheSweep(win);
    }
    int oldest = -1;
    for (int i = 0; i < len(win->rowLayouts); i++) {
        Window::RowLayout& r = win->rowLayouts[i];
        if (r.list == list && r.index == index) {
            r.lastFrame = now;
            return r.cache;
        }
        if (oldest < 0 || r.lastFrame < win->rowLayouts[oldest].lastFrame) {
            oldest = i;
        }
    }
    if (len(win->rowLayouts) >= kRowLayoutCap && oldest >= 0) {
        Window::RowLayout& r = win->rowLayouts[oldest];
        if (r.lastFrame == now) {
            // Every cache is this frame's: more rows on screen than the cap.
            return nullptr;
        }
        LayoutCacheFree(r.cache);
        win->rowLayouts[oldest] = win->rowLayouts[len(win->rowLayouts) - 1];
        win->rowLayouts.len--;
    }
    Window::RowLayout r;
    r.list = list;
    r.index = index;
    r.lastFrame = now;
    r.cache = LayoutCacheNew();
    VecAppend(win->rowLayouts, r);
    return r.cache;
}

void LayoutRowCachesFree(Window* win) {
    if (!win) {
        return;
    }
    for (int i = 0; i < len(win->rowLayouts); i++) {
        LayoutCacheFree(win->rowLayouts[i].cache);
    }
    VecReset(win->rowLayouts);
    win->rowLayoutSweptAt = 0;
}

void LayoutCacheFree(LayoutCache* lc) {
    if (!lc) {
        return;
    }
    for (int i = 0; i < len(lc->pool); i++) {
        delete lc->pool[i];
    }
    VecReset(lc->pool);
    VecReset(lc->spare);
    lc->tree.Free();
    delete lc;
}

LayoutCacheStats LayoutCacheLastStats(const LayoutCache* lc) {
    return lc ? lc->stats : LayoutCacheStats{};
}

int LayoutCacheNodeCount(const LayoutCache* lc) {
    return lc ? lc->tree.TotalNodeCount() : 0;
}

int LayoutCacheSlotCount(const LayoutCache* lc) {
    return lc ? lc->tree.SlotCount() : 0;
}

// The scratch cache is a static, so the app's teardown is what gives its
// records and its node slots back — the way ImageCacheClear and the rest of
// AppFree's list do.
void LayoutScratchFree() {
    for (int i = 0; i < len(gMeasureCache.pool); i++) {
        delete gMeasureCache.pool[i];
    }
    VecReset(gMeasureCache.pool);
    VecReset(gMeasureCache.spare);
    gMeasureCache.tree.Free();
    gMeasureCache.ready = false;
    gMeasureCache.hasRoot = false;
    gMeasureCache.root = taffy::NodeId{};
}

// ─── paint ────────────────────────────────────────────────────────────────

// No corner larger than half the shorter side, which is how Rust clamps a
// radius and what CornersPath already did for the per-corner path. A backend
// that takes one radius hands it to an API that clamps each axis on its own —
// D2D's rounded rect does — so a 4-tall rail asked for `radius_full` would
// come out a lens rather than a pill without this.
// The four corners of a box, as one path: a quarter turn at each corner that
// asked for one and a plain corner where it did not. Built here rather than in
// the two backends because the path API is already portable and a rounded box
// is nothing but four arcs — D2D's own rounded rectangle takes one radius, and
// so does cairo's and Core Graphics'.
static void CornersPath(Path* p, float x, float y, float w, float h,
                        const Corners& c) {
    // No corner larger than half the box, the way Rust clamps a radius.
    float lim = (w < h ? w : h) * 0.5f;
    float tl = c.tl < lim ? c.tl : lim;
    float tr = c.tr < lim ? c.tr : lim;
    float br = c.br < lim ? c.br : lim;
    float bl = c.bl < lim ? c.bl : lim;
    float r = x + w;
    float b = y + h;
    PathMoveTo(p, x + tl, y);
    PathLineTo(p, r - tr, y);
    if (tr > 0) {
        PathArcTo(p, r - tr, y + tr, tr, -kPi * 0.5f, 0.f, true);
    }
    PathLineTo(p, r, b - br);
    if (br > 0) {
        PathArcTo(p, r - br, b - br, br, 0.f, kPi * 0.5f, true);
    }
    PathLineTo(p, x + bl, b);
    if (bl > 0) {
        PathArcTo(p, x + bl, b - bl, bl, kPi * 0.5f, kPi, true);
    }
    PathLineTo(p, x, y + tl);
    if (tl > 0) {
        PathArcTo(p, x + tl, y + tl, tl, kPi, kPi * 1.5f, true);
    }
    PathClose(p);
}

// The same two calls as FillRound / DrawRoundStroke, for a box whose corners
// differ. `Style::hasCorners` is what picks between them.
static void FillCorners(PaintCtx* ctx, float x, float y, float w, float h,
                        const Corners& c, Rgba col) {
    if (w <= 0 || h <= 0) {
        return;
    }
    if (c.IsUniform()) {
        CanvasFillRound(ctx, x, y, w, h, ClampRadius(c.tl, w, h), col);
        return;
    }
    Path* p = PathNew(ctx, true);
    CornersPath(p, x, y, w, h, c);
    PathFill(ctx, p, col);
    PathFree(p);
}

// The same two, for a fill that may be a gradient. A gradient is painted as
// a path rather than a rectangle because the path API already carries one on
// all three backends — D2D's linear-gradient brush, cairo's linear pattern,
// Core Graphics' CGGradient — and a rounded box is nothing but four arcs. A
// solid Background takes the rectangle route it always did.
static void FillBackground(PaintCtx* ctx, float x, float y, float w, float h,
                           float r, const Corners* c, const Background& bg) {
    if (w <= 0 || h <= 0) {
        return;
    }
    if (!bg.gradient) {
        if (c) {
            FillCorners(ctx, x, y, w, h, *c, bg.color);
        } else {
            FillRound(ctx, x, y, w, h, r, bg.color);
        }
        return;
    }
    Point p0 = {}, p1 = {};
    BackgroundLine(bg, Bounds{x, y, w, h}, &p0, &p1);
    // Two stops at the same place have no line to run along; the first stop
    // is what the whole box would be anyway.
    if (fabsf(p1.x - p0.x) < 1e-4f && fabsf(p1.y - p0.y) < 1e-4f) {
        if (c) {
            FillCorners(ctx, x, y, w, h, *c, bg.from.color);
        } else {
            FillRound(ctx, x, y, w, h, r, bg.from.color);
        }
        return;
    }
    Corners uniform = {r, r, r, r};
    Path* p = PathNew(ctx, true);
    CornersPath(p, x, y, w, h, c ? *c : uniform);
    PathFillGradient(ctx, p, p0.x, p0.y, p1.x, p1.y, bg.from.color,
                     bg.to.color);
    PathFree(p);
}

void CanvasEllipseGradient(PaintCtx* ctx, float cx, float cy, float rx,
                           float ry, float x0, float y0, float x1, float y1,
                           Rgba from, Rgba to) {
    if (rx <= 0 || ry <= 0) {
        return;
    }
    Path* p = PathNew(ctx, true);
    if (!p) {
        return;
    }
    // Four quarter arcs as cubics, the control points kappa of the radius
    // out along each tangent.
    const float k = 0.5522847498f;
    float kx = rx * k;
    float ky = ry * k;
    PathMoveTo(p, cx + rx, cy);
    PathCubicTo(p, cx + rx, cy + ky, cx + kx, cy + ry, cx, cy + ry);
    PathCubicTo(p, cx - kx, cy + ry, cx - rx, cy + ky, cx - rx, cy);
    PathCubicTo(p, cx - rx, cy - ky, cx - kx, cy - ry, cx, cy - ry);
    PathCubicTo(p, cx + kx, cy - ry, cx + rx, cy - ky, cx + rx, cy);
    PathClose(p);
    PathFillGradient(ctx, p, x0, y0, x1, y1, from, to);
    PathFree(p);
}

static void StrokeCorners(PaintCtx* ctx, float x, float y, float w, float h,
                          const Corners& c, float stroke, Rgba col) {
    if (w <= 0 || h <= 0) {
        return;
    }
    if (c.IsUniform()) {
        CanvasStrokeRound(ctx, x, y, w, h, ClampRadius(c.tl, w, h), stroke,
                          col);
        return;
    }
    Path* p = PathNew(ctx, true);
    CornersPath(p, x, y, w, h, c);
    PathStroke(ctx, p, stroke, col);
    PathFree(p);
}

// styled.rs FOCUS_RING_WIDTH and FOCUS_RING_OPACITY.
static const float kFocusRingOpacity = 0.5f;

struct FocusRingLayer {
    Bounds bounds;
    float radius = 0;
    float opacity = 0;
};

static void PaintFocusBand(PaintCtx* ctx, Bounds bounds, float radius) {
    DrawRoundStroke(
        ctx, bounds.x, bounds.y, bounds.w, bounds.h, radius, kFocusRingWidth,
        RgbaOpacity(RuntimeStyleNow(ctx->app).ring, kFocusRingOpacity));
}

static void PaintFocusRingLayer(PaintCtx* ctx, El*, void* data) {
    auto* ring = (FocusRingLayer*)data;
    if (ring->opacity <= 0.f) {
        return;
    }
    float opacity = ctx->opacity;
    ctx->opacity = ring->opacity;
    PaintFocusBand(ctx, ring->bounds, ring->radius);
    ctx->opacity = opacity;
    ring->opacity = 0.f;
}

void PaintChildFocusRingsAbove(El* group) {
    Arena* a = group->arena;
    auto* layer = ArenaNew<FocusRingLayer>(a);
    for (El* child = group->first; child; child = child->next) {
        if (!child->lifecycle) {
            child->lifecycle = ArenaNew<ElLifecycle>(a);
        }
        child->lifecycle->focusRingLayer = layer;
    }
    if (!group->lifecycle) {
        group->lifecycle = ArenaNew<ElLifecycle>(a);
    }
    group->lifecycle->afterPaint = &PaintFocusRingLayer;
    group->lifecycle->user = layer;
}

// GPUI's renderer blurs an alpha mask for a box shadow. The portable paint
// seam has no filter primitive, so approximate the same Gaussian falloff by
// painting nested rounded masks from the blur's outside edge inward. Each
// mask adds only the delta to the target opacity at that distance; unlike a
// handful of arbitrary outlines this retains the declared blur radius,
// spread, offset, colour and multiple-shadow ordering on every backend.
static void PaintBoxShadow(PaintCtx* ctx, const El* e,
                           const BoxShadow& shadow) {
    if (shadow.inset || shadow.color.a == 0) {
        // PaintInsetShadow draws these, over the background.
        return;
    }
    float x = e->x + shadow.x - shadow.spread;
    float y = e->y + shadow.y - shadow.spread;
    float w = e->w + shadow.spread * 2.f;
    float h = e->h + shadow.spread * 2.f;
    if (w <= 0 || h <= 0) {
        return;
    }
    float radius = e->style.radius + shadow.spread;
    if (radius < 0) {
        radius = 0;
    }
    float blur = shadow.blur > 0 ? shadow.blur : 0;
    if (blur <= 0.01f) {
        FillRound(ctx, x, y, w, h, radius, shadow.color);
        return;
    }
    int steps = (int)ceilf(blur);
    steps = ClampI(steps, 2, 32);
    float previous = 0;
    for (int i = steps; i >= 0; i--) {
        float distance = blur * (float)i / (float)steps;
        float unit = distance / blur;
        // Half of an opaque half-plane contributes at its edge. The
        // exp(-2x^2) tail is visually close to the source Gaussian while
        // remaining expressible through the existing rounded-fill seam.
        float target = 0.5f * expf(-2.f * unit * unit);
        float delta = target - previous;
        previous = target;
        if (delta <= 0.0001f) {
            continue;
        }
        Rgba color = RgbaOpacity(shadow.color, delta);
        FillRound(ctx, x - distance, y - distance, w + distance * 2.f,
                  h + distance * 2.f, radius + distance, color);
    }
}

// An inset shadow goes over the background and under the children. This is
// its spread, a band inside the edge that follows the corners, which is what
// a ring such as the tab's asks for. The offset and the blur are not drawn.
static void PaintInsetShadow(PaintCtx* ctx, const El* e,
                             const BoxShadow& shadow) {
    if (!shadow.inset || shadow.color.a == 0 || shadow.spread <= 0) {
        return;
    }
    float half = shadow.spread * 0.5f;
    Bounds band = e->Bounds().Inset(half);
    auto shrink = [&](float r) { return std::max(r - half, 0.f); };
    Corners c = {};
    if (e->style.hasCorners) {
        c = e->style.corners;
    } else {
        float r = ClampRadius(e->style.radius, e->w, e->h);
        c = {r, r, r, r};
    }
    c = {shrink(c.tl), shrink(c.tr), shrink(c.br), shrink(c.bl)};
    StrokeCorners(ctx, band.x, band.y, band.w, band.h, c, shadow.spread,
                  shadow.color);
}

// Layout lands on fractions of a pixel, which spreads a hairline over two
// rows however it is inset. A border line is snapped to the nearest device
// pixel center so it covers exactly one.
static float EdgeLine(PaintCtx* ctx, float v) {
    float scale = ctx->dpi > 0 ? (float)ctx->dpi / 96.f : 1.f;
    float px = v * scale;
    return (floorf(px) + 0.5f) / scale;
}

// The ends of a border line, snapped to the pixel boundary: a dash pattern
// starts at the path's start, so a fractional one smears every dash.
static float EdgeEnd(PaintCtx* ctx, float v) {
    float scale = ctx->dpi > 0 ? (float)ctx->dpi / 96.f : 1.f;
    return floorf(v * scale + 0.5f) / scale;
}

// util.rs round_to_device_pixel: half-way rounds toward zero.
float SnapToDevice(float v, float scale) {
    float px = v * scale;
    // A float this large is whole, and the half added below would move it.
    if (fabsf(px) >= 8388608.f) return v;
    float r = px >= 0 ? ceilf(px - 0.5f) : floorf(px + 0.5f);
    return r / scale;
}

float ScrollPainted(const PaintCtx* ctx, float offset) {
    if (!ctx) return offset;
    float scale = ctx->dpi > 0 ? (float)ctx->dpi / 96.f : 1.f;
    // On macOS dpi stays 96 on a Retina display, and the drawable says how
    // many pixels a point has.
    if (scale == 1.f && ctx->deviceScale > 0) scale = ctx->deviceScale;
    return SnapToDevice(offset, scale);
}

float El::PaintedScrollX(const PaintCtx* ctx) const {
    return input || scrollExact ? scrollX : ScrollPainted(ctx, scrollX);
}

float El::PaintedScrollY(const PaintCtx* ctx) const {
    return input || scrollExact ? scrollY : ScrollPainted(ctx, scrollY);
}

float El::PhysicalScrollX(const PaintCtx* ctx) const {
    float painted = PaintedScrollX(ctx);
    return scrollOriginReversedX ? -painted : painted;
}

float El::PhysicalScrollY(const PaintCtx* ctx) const {
    float painted = PaintedScrollY(ctx);
    return scrollOriginReversedY ? -painted : painted;
}

// Window::snap_bounds, which paint_quad puts every element's quad through:
// each edge on its own rounded to a device pixel. Two boxes that meet at a
// fractional x — the halves of a split button — then meet on one pixel
// boundary rather than both antialiasing the pixel between them, which left
// a seam of the background showing through.
static Bounds SnapQuad(PaintCtx* ctx, Bounds b) {
    float scale = ctx->dpi > 0 ? (float)ctx->dpi / 96.f : 1.f;
    float l = SnapToDevice(b.x, scale);
    float t = SnapToDevice(b.y, scale);
    float r = std::max(SnapToDevice(b.x + b.w, scale), l);
    float bt = std::max(SnapToDevice(b.y + b.h, scale), t);
    return Bounds{l, t, r - l, bt - t};
}

static void DrawLine(PaintCtx* ctx, float x1, float y1, float x2, float y2,
                     float stroke, Rgba c) {
    CanvasLine(ctx, x1, y1, x2, y2, stroke, c);
}

void DrawTextAt(PaintCtx* ctx, Str s, float x, float y, float w, float h,
                float fontSize, Rgba c, bool truncate, bool wrap,
                float measMaxW, int weight, float lineH) {
    if (!s.s || len(s) <= 0 || !ctx->pa) {
        return;
    }
    (void)w;
    (void)h;
    // A wrapping run is shaped to the width it wraps at; a truncating one is
    // shaped to the width it is cut at, which is what gives the backend
    // something to put the ellipsis against. Everything else is unconstrained.
    float keyW = wrap ? (measMaxW >= 0 ? measMaxW : (w > 0 ? w : 0))
                      : (truncate && w > 0 ? w : 0);
    TextLayout* layout = TextMeasLayout(ctx, s, fontSize, keyW, wrap,
                                        (uint16_t)weight, lineH, nullptr);
    if (!layout) {
        return;
    }
    TextLayoutDraw(ctx, layout, x, y, c, truncate, truncate ? keyW : 0.f);
    TextLayoutRelease(layout);
}

void DrawTextBaseline(PaintCtx* ctx, Str s, float x, float baselineY,
                      float fontSize, Rgba color, int weight) {
    if (!s.s || len(s) <= 0 || !ctx || !ctx->pa) {
        return;
    }
    TextLayout* layout = TextMeasLayout(ctx, s, fontSize, 0, false,
                                        (uint16_t)weight, 0, nullptr);
    if (!layout) {
        return;
    }
    TextLayoutDraw(ctx, layout, x, baselineY - TextLayoutBaseline(layout),
                   color, false);
    TextLayoutRelease(layout);
}

static Bounds* TextRangeRectsFull(TextLayout* layout, Str text, int lo, int hi,
                                  Bounds (&stack)[32], int* count) {
    Bounds* rects = stack;
    int capacity = dimofi(stack);
    // A returned rect covers at least one byte in the requested range.
    int bytes = std::min(hi, len(text)) - std::max(lo, 0);
    int maxRects = std::min(bytes, INT32_MAX / (int)sizeof(Bounds));
    *count = TextLayoutRangeRects(layout, text, lo, hi, rects, capacity);
    while (*count == capacity && capacity < maxRects) {
        capacity = std::min(capacity * 2, maxRects);
        auto* larger =
            (Bounds*)Alloc(GetTempArena(), capacity * (int)sizeof(Bounds));
        if (!larger) break;
        rects = larger;
        *count = TextLayoutRangeRects(layout, text, lo, hi, rects, capacity);
    }
    return rects;
}

void TextLayoutDrawSpans(PaintCtx* ctx, TextLayout* layout, Str text, float x,
                         float y, Rgba base, const TextSpan* spans, int n) {
    if (PaintTextLayoutSpans(ctx, layout, text, x, y, base, spans, n)) return;
    Bounds stack[32];
    int at = 0;
    for (int i = 0; i <= n; i++) {
        int lo = i < n ? spans[i].lo : len(text);
        int hi = i < n ? spans[i].hi : len(text);
        if (lo > at) {
            int count = 0;
            Bounds* rects =
                TextRangeRectsFull(layout, text, at, lo, stack, &count);
            for (int r = 0; r < count; r++) {
                CanvasPushClip(ctx, x + rects[r].x, y + rects[r].y, rects[r].w,
                               rects[r].h);
                TextLayoutDraw(ctx, layout, x, y, base, false);
                CanvasPopClip(ctx);
            }
        }
        if (i >= n || hi <= lo) {
            at = lo > at ? lo : at;
            continue;
        }
        int count = 0;
        Bounds* rects = TextRangeRectsFull(layout, text, lo, hi, stack, &count);
        for (int r = 0; r < count; r++) {
            CanvasPushClip(ctx, x + rects[r].x, y + rects[r].y, rects[r].w,
                           rects[r].h);
            TextLayoutDraw(ctx, layout, x, y, spans[i].color, false);
            CanvasPopClip(ctx);
        }
        at = hi;
    }
}

Rgba TextFadeColor(Rgba c, float fadeOut) {
    float keep = 1.f - (fadeOut < 0.f ? 0.f : (fadeOut > 1.f ? 1.f : fadeOut));
    c.a = (uint8_t)((float)c.a * keep + 0.5f);
    return c;
}

int TextFadeSpans(Arena* a, int textLen, Rgba base, const TextSpan* spans,
                  int nSpans, const TextFade* fades, int nFades,
                  const TextSpan** out) {
    *out = spans;
    if (nFades <= 0 || !a) {
        return nSpans;
    }
    // Every place a span or a fade starts or ends cuts the run; each piece
    // then has at most one span and one fade over it.
    int cap = 2 * (nSpans + nFades) + 2;
    int* cuts = (int*)Alloc(a, cap * (int)sizeof(int));
    TextSpan* runs = (TextSpan*)Alloc(a, cap * (int)sizeof(TextSpan));
    if (!cuts || !runs) {
        return nSpans;
    }
    int nCuts = 0;
    cuts[nCuts++] = 0;
    cuts[nCuts++] = textLen;
    for (int i = 0; i < nSpans; i++) {
        cuts[nCuts++] = spans[i].lo;
        cuts[nCuts++] = spans[i].hi;
    }
    for (int i = 0; i < nFades; i++) {
        cuts[nCuts++] = fades[i].lo;
        cuts[nCuts++] = fades[i].hi;
    }
    std::sort(cuts, cuts + nCuts);
    int n = 0;
    int si = 0;
    int fi = 0;
    for (int c = 0; c + 1 < nCuts; c++) {
        int lo = std::max(cuts[c], 0);
        int hi = std::min(cuts[c + 1], textLen);
        if (hi <= lo) {
            continue;
        }
        while (si < nSpans && spans[si].hi <= lo) {
            si++;
        }
        while (fi < nFades && fades[fi].hi <= lo) {
            fi++;
        }
        bool inSpan = si < nSpans && spans[si].lo <= lo;
        float fade = fi < nFades && fades[fi].lo <= lo ? fades[fi].fadeOut : 0;
        if (!inSpan && fade <= 0) {
            continue;
        }
        TextSpan run = inSpan ? spans[si] : TextSpan{};
        if (!inSpan) {
            run.color = base;
        }
        run.lo = lo;
        run.hi = hi;
        if (fade > 0) {
            run.color = TextFadeColor(run.color, fade);
            run.bg = TextFadeColor(run.bg, fade);
        }
        runs[n++] = run;
    }
    *out = runs;
    return n;
}

static void PaintGlyphStrike(PaintCtx* ctx, float x, float y,
                             const Bounds& glyphs, float baseline,
                             float thickness, Rgba color) {
    CanvasFillRect(ctx, x + glyphs.x, y + glyphs.y + baseline * 0.65f, glyphs.w,
                   thickness, color);
}

// Recolor the glyphs inside the hovered link, keeping each run's own alpha
// (including its streamed fade) and the existing decoration colors.
void HoveredLinkSpans(Arena* a, TextSpan hover, Rgba base,
                      const TextSpan** spans, int* count) {
    if (hover.lo >= hover.hi) return;
    ArenaVec<TextSpan> recolored;
    int at = hover.lo;
    auto append = [&](int lo, int hi, Rgba color) {
        if (lo < hi) recolored.Append(a, {lo, hi, color});
    };
    auto tint = [&](Rgba color) {
        return RgbaOpacity(hover.color, (float)color.a / 255.f);
    };
    for (int i = 0; i < *count; i++) {
        const TextSpan& span = (*spans)[i];
        if (span.hi <= hover.lo) {
            recolored.Append(a, span);
            continue;
        }
        int lo = std::max(span.lo, hover.lo);
        int hi = std::min(span.hi, hover.hi);
        if (span.lo >= hover.hi) {
            append(at, hover.hi, tint(base));
            at = hover.hi;
            recolored.Append(a, span);
            continue;
        }
        append(span.lo, lo, span.color);
        append(at, lo, tint(base));
        append(lo, hi, tint(span.color));
        append(hi, span.hi, span.color);
        at = hi;
    }
    append(at, hover.hi, tint(base));
    *spans = recolored.Flatten(a);
    *count = len(recolored);
}

// One shaped layout: backgrounds first, foreground colors through the
// backend's single pass or range-clip fallback, then decorations.
static void PaintTextSpans(PaintCtx* ctx, El* e, float font, Rgba base,
                           TextSpan hover) {
    // fade_highlights: the fades layered over the highlights, so a faded
    // byte paints its own colour — or the run's — that much lighter.
    const TextSpan* spans = nullptr;
    int nFades = 0;
    const TextFade* fades = e->FadesGet(&nFades);
    int nSpans = TextFadeSpans(e->arena, len(e->text), base, e->spans,
                               e->nSpans, fades, nFades, &spans);
    float maxW = e->laidMaxW > 0 ? e->laidMaxW : e->w;
    TextLayout* layout =
        TextMeasLayout(ctx, e->text, font, maxW, e->style.wrap, ElTextWeight(e),
                       e->style.lineHeight, nullptr, nullptr, ElTextAlign(e),
                       ElTextFontRanges(e));
    if (!layout) {
        DrawTextAt(ctx, e->text, e->x, e->y, e->w, e->h, font, base,
                   e->style.truncate, e->style.wrap, e->laidMaxW,
                   ElTextWeight(e), e->style.lineHeight);
        return;
    }
    Bounds rects[32] = {};
    // The washes go under every glyph, so they all go down first. This is
    // also the editor's decoration-background pass: an editor row hands its
    // composed spans over here, so a decoration carrying a background paints
    // under the indent guides, the selection and the text without a pass of
    // its own. Rust needs `LineLayout::paint_background` and a per-line
    // `has_background` flag because gpui's `ShapedLine::paint` draws only
    // glyphs, underlines and strikethroughs; the equivalent early-out here is
    // the per-span alpha test below, which costs nothing on a line with no
    // highlight.
    for (int i = 0; i < nSpans; i++) {
        const TextSpan& sp = spans[i];
        if (sp.bg.a == 0 || sp.hi <= sp.lo) {
            continue;
        }
        int n = TextLayoutRangeRects(layout, e->text, sp.lo, sp.hi, rects, 32);
        for (int r = 0; r < n; r++) {
            CanvasFillRect(ctx, e->x + rects[r].x, e->y + rects[r].y,
                           rects[r].w, rects[r].h, sp.bg);
        }
    }
    const TextSpan* colors = spans;
    int colorCount = nSpans;
    HoveredLinkSpans(e->arena, hover, base, &colors, &colorCount);
    TextLayoutDrawSpans(ctx, layout, e->text, e->x, e->y, base, colors,
                        colorCount);
    // The rules last, so nothing paints over them.
    for (int i = 0; i < nSpans; i++) {
        const TextSpan& sp = spans[i];
        if (!sp.underline || sp.hi <= sp.lo) {
            continue;
        }
        PaintTextUnderline(ctx, e->text, font, maxW, e->style.wrap,
                           ElTextWeight(e), e->style.lineHeight, e->x, e->y,
                           sp.lo, sp.hi, sp.color, sp.wavy, ElTextAlign(e));
    }
    TextLayoutRelease(layout);
}

Str PaintIdChainDebug(Arena* a, const PaintIdLink* chain) {
    const PaintIdLink* ids[64];
    int n = 0;
    for (const PaintIdLink* l = chain; l && n < 64; l = l->parent) {
        ids[n++] = l;
    }
    StrBuilder b(a);
    b.Append(StrL("GlobalElementId(["));
    for (int i = n - 1; i >= 0; i--) {
        if (ids[i]->view.IsValid()) {
            // ElementId::View(EntityId), whose Debug is the slotmap key's
            // `{index}v{version}`.
            b.Append(Str(fmt("View(EntityId(%dv%u))", ids[i]->view.index,
                             ids[i]->view.gen)));
        } else if (ids[i]->idHasNumber) {
            b.Append(fmt("NamedInteger(\"%s\", %llu)", ids[i]->id,
                         (unsigned long long)ids[i]->idNumber));
        } else {
            // ElementId's Debug: Integer(3), NamedInteger("row", 3) or
            // Name("row").
            Str id = ids[i]->id;
            int nameLen = 0;
            int kind = ElementIdKindOf(id, &nameLen);
            if (kind == 1) {
                b.Append(StrL("Integer("));
                b.Append(id);
                b.Append(StrL(")"));
            } else if (kind == 2 && nameLen < len(id)) {
                b.Append(StrL("NamedInteger(\""));
                b.Append(Str{id.s, nameLen});
                b.Append(StrL("\", "));
                b.Append(Str{id.s + nameLen + 1, len(id) - nameLen - 1});
                b.Append(StrL(")"));
            } else {
                b.Append(StrL("Name(\""));
                b.Append(id);
                b.Append(StrL("\")"));
            }
        }
        if (i > 0) {
            b.Append(StrL(", "));
        }
    }
    b.Append(StrL("])"));
    return b.TakeStr();
}

#ifndef NDEBUG
// Interactivity::paint_debug_info: a debug element with an id, while its
// hitbox is hovered, prints its GlobalElementId at its origin in 10 px red
// on white. Hovered is what last frame's hit test found under the pointer,
// as GPUI's Hitbox::is_hovered reads it, and nothing in keyboard modality.
static void PaintDebugInfo(PaintCtx* ctx, const El* e) {
    if (!e->debug && ctx->debugBelow == 0) {
        return;
    }
    Window* win = ctx->window;
    if (!win || win->lastInputKeyboard || !e->pathId) {
        return;
    }
    bool hovered = false;
    for (int i = 0; i < len(win->debugHoveredPaths) && !hovered; i++) {
        hovered = win->debugHoveredPaths[i] == e->pathId;
    }
    if (!hovered) {
        return;
    }
    const float kFontSize = 10.f;
    Str text = PaintIdChainDebug(GetTempArena(), ctx->idChain);
    Size size = MeasureText(ctx, text, kFontSize, 100000.f);
    CanvasFillRect(ctx, e->x, e->y, size.w, kFontSize, Rgb(255, 255, 255));
    DrawTextAt(ctx, text, e->x, e->y, size.w, kFontSize, kFontSize,
               Rgb(255, 0, 0), false, false, -1.f, 0, kFontSize);
    win->debugLabelShown = true;
    // With the secondary modifier held over the label, it is underlined and
    // a press on it prints where div() was called (DispatchMouseDown).
    Bounds textBounds = {e->x, e->y, size.w, kFontSize};
    if (e->sourceFile && win->modifiers.Secondary() &&
        textBounds.Contains({ctx->mouseX, ctx->mouseY})) {
        CanvasFillRect(ctx, e->x, e->y + kFontSize - 2.f, size.w, 1.f,
                       Rgb(255, 0, 0));
        win->hasDebugSource = true;
        win->debugSourceBounds = textBounds;
        win->debugSourceFile = e->sourceFile;
        win->debugSourceLine = e->sourceLine;
        win->debugSourceColumn = e->sourceColumn;
    }
}
#endif

static void PaintElNode(PaintCtx* ctx, El* e, bool skipOverlay,
                        bool isDeferredRoot = false);

bool LineSafeClipBottom(const LineSpan* spans, int count, float boxBottom,
                        float contentBottom, float* outBottom) {
    const float epsilon = 1.f;
    float clip = boxBottom;
    for (int i = 0; spans && i < count; i++) {
        const LineSpan& span = spans[i];
        if (span.lineHeight <= 0 || span.top >= boxBottom ||
            span.bottom <= boxBottom + epsilon) {
            continue;
        }
        float wholeLines = floorf((boxBottom - span.top) / span.lineHeight);
        float lineTop = span.top + span.lineHeight * wholeLines;
        // A line beginning on the box edge is below it, not straddling it.
        if (lineTop < boxBottom - epsilon && lineTop < clip) {
            clip = lineTop;
        }
    }

    bool found = false;
    float lastBottom = 0;
    float lastHeight = 0;
    for (int i = 0; spans && i < count; i++) {
        const LineSpan& span = spans[i];
        if (span.lineHeight <= 0) {
            continue;
        }
        float bottom = span.top + span.lineHeight;
        while (bottom <= span.bottom + epsilon) {
            if (bottom <= clip + epsilon && (!found || bottom > lastBottom)) {
                found = true;
                lastBottom = bottom;
                lastHeight = span.lineHeight;
            }
            bottom += span.lineHeight;
        }
        // A platform shaper can make the final row a little taller than the
        // regular leading. Inline's own bottom is that row's safe boundary.
        if (span.bottom <= clip + epsilon &&
            (!found || span.bottom > lastBottom)) {
            found = true;
            lastBottom = span.bottom;
            lastHeight = span.lineHeight;
        }
    }
    if (!found) {
        // A first line taller than the whole budget keeps the part that fits;
        // an empty clamp looks broken where a cut one reads as more to come.
        return false;
    }
    if (contentBottom > boxBottom + epsilon) {
        float strip = clip - lastBottom;
        if (strip > epsilon && strip < lastHeight) {
            clip = lastBottom;
        }
    }
    if (clip >= boxBottom - epsilon) {
        return false;
    }
    if (outBottom) {
        *outBottom = clip;
    }
    return true;
}

Bounds BoundsIntersect(Bounds a, Bounds b) {
    float x = a.x > b.x ? a.x : b.x;
    float y = a.y > b.y ? a.y : b.y;
    float right = a.Right() < b.Right() ? a.Right() : b.Right();
    float bottom = a.Bottom() < b.Bottom() ? a.Bottom() : b.Bottom();
    return {x, y, right > x ? right - x : 0.f, bottom > y ? bottom - y : 0.f};
}

static Bounds HitMaskedBounds(PaintCtx* ctx, Bounds bounds) {
    return ctx->hasHitMask ? BoundsIntersect(bounds, ctx->hitMask) : bounds;
}

void PaintInlineLinkHit(PaintCtx* ctx, const El* link, Bounds bounds,
                        uint32_t path) {
    Bounds visible = HitMaskedBounds(ctx, bounds);
    if (visible.w <= 0 || visible.h <= 0) return;
    HitRect hit;
    hit.pathId = path;
    hit.id = (int)(path & 0x3fffffff);
    if (!hit.id) hit.id = 1;
    hit.bounds = visible;
    hit.parent = ctx->hitParent;
    hit.popupDismissScope = ctx->popupDismissScope;
    hit.paintLayer = ctx->paintLayer;
    hit.sceneContext = scene::CurrentContext(ctx);
    hit.cursor = link->cursor;
    hit.onClick = link->onClick;
    hit.listener = link->listener;
    hit.linkTooltip = link->lifecycle ? link->lifecycle->linkTooltip : nullptr;
    hit.linkHoverUrl = {};
    hit.linkHoverOwner = {};
    if (link->lifecycle) {
        hit.linkHoverUrl = link->lifecycle->linkHoverUrl;
        hit.linkHoverOwner = link->lifecycle->linkHoverOwner;
    }
    ctx->hasLinkTooltipHits |= hit.linkTooltip != nullptr;
    hit.linkHoverId = link->lifecycle ? link->lifecycle->linkHoverId : 0;
    ctx->hasLinkHoverColorHits |= hit.linkHoverId != 0;
    VecAppend(ctx->hits, hit);
}

static void LineClampCollect(El* e, Vec<LineSpan>* spans,
                             float* contentBottom) {
    if (!e) {
        return;
    }
    if (e->lineSpan && e->lineSpanHeight > 0) {
        VecAppend(*spans, LineSpan{e->y, e->y + e->h, e->lineSpanHeight});
    }
    for (El* c = e->first; c; c = c->next) {
        // Deferred controls over a code block and window-level overlays are
        // not document content. Rust's TextView state bounds excludes both.
        if (c->style.absolute || c->style.fixed) {
            continue;
        }
        float bottom = c->y + c->h;
        if (bottom > *contentBottom) {
            *contentBottom = bottom;
        }
        LineClampCollect(c, spans, contentBottom);
    }
}

static bool ResolveLineClamp(PaintCtx* ctx, El* e, float* clipBottom) {
    if (!e->lineClamp) {
        return false;
    }
    Vec<LineSpan> spans;
    float contentBottom = e->y + e->h;
    LineClampCollect(e, &spans, &contentBottom);
    float boxBottom = e->y + e->h;
    bool clamped = contentBottom > boxBottom + 1.f;
    if (e->onLineClamp.IsValid()) {
        LineClampEvent ev = {clamped};
        ListenerCall(ctx->app, ctx->window, e->onLineClamp, &ev);
    }
    bool tighter =
        clamped && LineSafeClipBottom(spans.els, len(spans), boxBottom,
                                      contentBottom, clipBottom);
    VecReset(spans);
    return tighter;
}

// A text run's shaped layout, as the painter measured it: the width it was
// laid out at and the font it was drawn in.
TextLayout* ElTextLayout(PaintCtx* ctx, const El* e) {
    if (!ctx || !e || e->kind != ElKind::Text || !e->text.s) {
        return nullptr;
    }
    float font = e->laidFont > 0
                     ? e->laidFont
                     : (e->style.fontSize > 0 ? e->style.fontSize : 14.f);
    return TextMeasLayout(ctx, e->text, font,
                          e->laidMaxW > 0 ? e->laidMaxW : e->w, e->style.wrap,
                          ElTextWeight(e), e->style.lineHeight, nullptr,
                          nullptr, ElTextAlign(e), ElTextFontRanges(e));
}

Bounds ElTextRangeBounds(PaintCtx* ctx, const El* e, int lo, int hi) {
    Bounds rects[8];
    TextLayout* layout = ElTextLayout(ctx, e);
    if (!layout) return {};
    int count = TextLayoutRangeRects(layout, e->text, lo, hi, rects, 8);
    TextLayoutRelease(layout);
    if (count <= 0) return {};
    const Bounds& first = rects[0];
    return {e->x + first.x, e->y + first.y, first.w, first.h};
}

static void PaintHighlightWash(PaintCtx* ctx, const El* e, TextLayout* layout,
                               int lo, int hi, Rgba color) {
    if (color.a == 0 || hi <= lo) return;
    Bounds stack[32];
    int count = 0;
    Bounds* rects = TextRangeRectsFull(layout, e->text, lo, hi, stack, &count);
    for (int i = 0; i < count; i++) {
        const Bounds& r = rects[i];
        CanvasFillRect(ctx, e->x + r.x, e->y + r.y, r.w, r.h, color);
    }
}

static void PaintHighlightStrokes(PaintCtx* ctx, const El* e,
                                  TextLayout* layout, const TextHighlight& run,
                                  Rgba color) {
    const HighlightStyle& style = run.style;
    if (!(style.underline.thickness > 0 || style.strike.thickness > 0)) return;
    Bounds stack[32];
    int count = 0;
    Bounds* rects =
        TextRangeRectsFull(layout, e->text, run.lo, run.hi, stack, &count);
    float baseline = TextLayoutBaseline(layout);
    for (int i = 0; i < count; i++) {
        const Bounds& r = rects[i];
        float x = e->x + r.x;
        float y = e->y + r.y;
        if (style.underline.thickness > 0) {
            float thickness = style.underline.thickness;
            Rgba ink = style.underline.hasColor ? style.underline.color : color;
            ink = TextFadeColor(ink, style.fade);
            if (style.wavy) {
                PaintWavyRun(ctx, x, y + baseline + 1.f + 1.5f * thickness, r.w,
                             ink, thickness);
            } else {
                CanvasFillRect(ctx, x, y + baseline + 1.f, r.w, thickness, ink);
            }
        }
        if (style.strike.thickness > 0) {
            Rgba ink = style.strike.hasColor ? style.strike.color : color;
            PaintGlyphStrike(ctx, e->x, e->y, r, baseline,
                             style.strike.thickness,
                             TextFadeColor(ink, style.fade));
        }
    }
}

static void PaintHighlightedText(PaintCtx* ctx, const El* e, TextLayout* layout,
                                 Rgba foreground, TextSpan hover) {
    const ElLifecycle* state = e->lifecycle;
    auto* colors = (TextSpan*)Alloc(
        e->arena, state->highlightCount * (int)sizeof(TextSpan));
    int colorCount = 0;
    for (int i = 0; i < state->highlightCount; i++) {
        const TextHighlight& run = state->highlights[i];
        const HighlightStyle& style = run.style;
        // StyledText draws a highlight background over the selection wash.
        PaintHighlightWash(ctx, e, layout, run.lo, run.hi,
                           TextFadeColor(style.background, style.fade));
        if (colors && (style.hasColor || style.fade > 0)) {
            Rgba color = style.hasColor ? style.color : foreground;
            colors[colorCount++] = {run.lo, run.hi,
                                    TextFadeColor(color, style.fade)};
        }
    }
    const TextSpan* ink = colors;
    HoveredLinkSpans(e->arena, hover, foreground, &ink, &colorCount);
    if (colorCount > 0) {
        TextLayoutDrawSpans(ctx, layout, e->text, e->x, e->y, foreground, ink,
                            colorCount);
    } else {
        TextLayoutDraw(ctx, layout, e->x, e->y, foreground, e->style.truncate,
                       e->laidMaxW);
    }
    for (int i = 0; i < state->highlightCount; i++) {
        const TextHighlight& run = state->highlights[i];
        PaintHighlightStrokes(
            ctx, e, layout, run,
            run.style.hasColor ? run.style.color : foreground);
    }
}

static void PaintTextStrikes(PaintCtx* ctx, const El* e, TextLayout* layout,
                             const TextFade* fades, int fadeCount) {
    float baseline = TextLayoutBaseline(layout);
    for (int i = 0; i < e->lifecycle->strikeCount; i++) {
        const auto& strike = e->lifecycle->strikes[i];
        const TextSpan* parts;
        int count = TextFadeSpans(e->arena, strike.hi, strike.color, &strike, 1,
                                  fades, fadeCount, &parts);
        for (int p = 0; p < count; p++) {
            int lo = std::max(strike.lo, parts[p].lo);
            if (lo >= parts[p].hi || !parts[p].color.a) continue;
            Bounds stack[32];
            int n = 0;
            Bounds* rects =
                TextRangeRectsFull(layout, e->text, lo, parts[p].hi, stack, &n);
            for (int r = 0; r < n; r++)
                PaintGlyphStrike(ctx, e->x, e->y, rects[r], baseline, 1.f,
                                 parts[p].color);
        }
    }
}

Bounds ElTextContentBounds(const El* e) {
    Bounds box = e->Bounds();
    if (e->lifecycle && e->lifecycle->inlineCodeBox) {
        const Style& s = e->style;
        float left = s.pad.left + std::max(s.border, s.borderL);
        float right = s.pad.right + std::max(s.border, s.borderR);
        float top = s.pad.top + std::max(s.border, s.borderT) +
                    e->lifecycle->inlineCodeDrop;
        float bottom = s.pad.bottom + std::max(s.border, s.borderB);
        box.x += left;
        box.y += top;
        box.w = std::max(0.f, box.w - left - right);
        box.h = std::max(0.f, box.h - top - bottom);
    }
    return box;
}

int ElTextRangeRects(PaintCtx* ctx, const El* e, int lo, int hi, Bounds* out,
                     int cap) {
    if (!out || cap <= 0 || hi <= lo) {
        return 0;
    }
    TextLayout* tl = ElTextLayout(ctx, e);
    if (!tl) {
        return 0;
    }
    int n = TextLayoutRangeRects(tl, e->text, lo, hi, out, cap);
    Bounds content = ElTextContentBounds(e);
    for (int i = 0; i < n; i++) {
        out[i].x += content.x;
        out[i].y += content.y;
    }
    TextLayoutRelease(tl);
    return n;
}

float ElTextSpaceWidth(PaintCtx* ctx, const El* e) {
    if (!ctx || !e) {
        return 0;
    }
    float font = e->laidFont > 0
                     ? e->laidFont
                     : (e->style.fontSize > 0 ? e->style.fontSize : 14.f);
    TextLayout* tl =
        TextMeasLayout(ctx, StrL(" "), font, -1.f, false, ElTextWeight(e),
                       e->style.lineHeight, nullptr);
    if (!tl) {
        return 0;
    }
    float w = TextLayoutSize(tl).w;
    TextLayoutRelease(tl);
    return w;
}

static bool IsOverlay(El* e) {
    return e->style.fixed || e->style.deferred;
}

// GPUI paints deferred elements after the tree they came from, so a dialog or
// an open dropdown covers the page instead of being covered by the siblings
// that follow it. Painting last also hit-tests first: HitTestRect walks the
// rects backwards.
// InputElement's cursor_bounds: where the caret sits inside the run.
// Rust measures it in prepaint from the shaped line and paints a quad
// there. The same measurement runs at write-back, so a menu whose prepaint
// follows this element anchors to this frame, and again here so paint still
// publishes it. A run with no text puts the caret at its left edge, which
// is where an empty field with a placeholder shows it.
struct CaretPlace {
    float x = 0;
    float y = 0;
    float h = 0;
};

static CaretPlace MeasureCaretPlace(PaintCtx* ctx, const El* e, float font,
                                    int off, bool lineEndAffinity) {
    CaretPlace place;
    place.x = e->x;
    place.y = e->y;
    place.h = e->h;
    if (e->input && len(InputValue(e->input)) == 0) {
        // A caret at the far right is drawn inside the field.
        place.x +=
            std::max(0.f, std::min(e->input->emptyCaretX, e->w - e->caretW));
        return place;
    }
    if (!e->text.s || len(e->text) <= 0) {
        return place;
    }
    float maxW = e->laidMaxW > 0 ? e->laidMaxW : e->w;
    // The weight and line height the run was drawn with, or the rects
    // come back measured against a different font -- the mono family is a
    // weight sentinel -- and the caret drifts further from the glyphs the
    // further along the line it stands.
    TextLayout* tl =
        TextMeasLayout(ctx, e->text, font, maxW, e->style.wrap, ElTextWeight(e),
                       e->style.lineHeight, nullptr, nullptr, ElTextAlign(e),
                       ElTextFontRanges(e));
    if (!tl) {
        return place;
    }
    Bounds r[32] = {};
    if (off > len(e->text)) {
        off = len(e->text);
    }
    if (TextLayoutCaretPoint(tl, e->text, off,
                             lineEndAffinity || off == len(e->text), &place.x,
                             &place.y, &place.h)) {
        place.x += e->x;
        place.y += e->y;
        TextLayoutRelease(tl);
        return place;
    }
    int n = 0;
    if (off > 0 && (lineEndAffinity || off == len(e->text))) {
        // The trailing edge of everything before it.
        n = TextLayoutRangeRects(tl, e->text, 0, off, r, 32);
        if (n > 0) {
            place.x = e->x + r[n - 1].x + r[n - 1].w;
            place.y = e->y + r[n - 1].y;
            place.h = r[n - 1].h;
        }
    } else {
        // The leading edge of what follows. At a wrap boundary this
        // puts a no-affinity caret on the next row.
        n = TextLayoutRangeRects(tl, e->text, off, len(e->text), r, 32);
        if (n > 0) {
            place.x = e->x + r[0].x;
            place.y = e->y + r[0].y;
            place.h = r[0].h;
        }
    }
    TextLayoutRelease(tl);
    return place;
}

Point ElTextCaretPoint(PaintCtx* ctx, const El* e, int offset,
                       bool lineEndAffinity) {
    CaretPlace place =
        MeasureCaretPlace(ctx, e, e->laidFont, offset, lineEndAffinity);
    return {place.x, place.y};
}

// last_layout: where the caret ended up inside the run. caretWinY is the
// window-space bottom of the glyph, which is what a menu adds 4px to.
static void ApplyPrimaryCaret(El* e, CaretPlace place) {
    if (e->input) {
        e->input->caretX = place.x - e->x;
    }
    if (e->caretOutX) {
        *e->caretOutX = place.x;
    }
    if (e->caretOutY) {
        *e->caretOutY = place.y + place.h;
    }
}

static void PublishCaretGeometry(PaintCtx* ctx, El* e) {
    if (!ctx || !e || e->caretOff < 0) {
        return;
    }
    if (!e->caretOutX && !e->caretOutY && !e->input) {
        return;
    }
    float font = e->laidFont > 0
                     ? e->laidFont
                     : (e->style.fontSize > 0 ? e->style.fontSize : 14.f);
    ApplyPrimaryCaret(e, MeasureCaretPlace(ctx, e, font, e->caretOff,
                                           e->caretLineEndAffinity));
}

// One caret. `primary` is the active cursor's, the one last_layout and a
// completion menu's anchor are measured from; the others only paint.
static void PaintCaretAt(PaintCtx* ctx, El* e, float font, int off,
                         bool lineEndAffinity, bool primary) {
    CaretPlace place = MeasureCaretPlace(ctx, e, font, off, lineEndAffinity);
    if (primary) {
        ApplyPrimaryCaret(e, place);
        if (e->input && ctx && ctx->window) {
            e->input->caretGeomFrame = ctx->window->frameSeq;
        }
    }
    if (e->caretColor.a != 0) {
        // element.rs snap_caret_to_device_pixels. The layout position stays
        // where the text measured it; only the painted quad moves. y and
        // height are left alone.
        float x = place.x;
        float w = e->caretW;
        float scale = ctx && ctx->dpi > 0 ? ctx->dpi / 96.f : 1.f;
        if (!(scale > 0.f)) {
            scale = 1.f;
        }
        x = (float)lroundf(x * scale) / scale;
        float px = (float)lroundf(w * scale);
        if (px < 1.f) {
            px = 1.f;
        }
        w = px / scale;
        CanvasFillRect(ctx, x, place.y, w, place.h, e->caretColor);
    }
}

// layout_cursors paints every cursor's caret; the active one first. A
// transparent caret with somewhere to report to is measured and not drawn:
// Rust lays the cursor out whether or not this half of the blink shows it,
// and last_layout.cursor_bounds is read off that.
static void PaintCaret(PaintCtx* ctx, El* e, float font) {
    if (e->caretColor.a == 0 && !e->caretOutX && !e->caretOutY) {
        return;
    }
    if (e->caretOff >= 0) {
        PaintCaretAt(ctx, e, font, e->caretOff, e->caretLineEndAffinity, true);
    }
    for (int i = 0; i < e->nExtraCarets; i++) {
        PaintCaretAt(ctx, e, font, e->extraCarets[i], false, false);
    }
}

void PaintEl(PaintCtx* ctx, El* e) {
    VecClear(ctx->deferredPaint);
    VecClear(ctx->textContainmentRegions);
    VecClear(ctx->nativeSurfacePaints);
    VecClear(ctx->nativeOverlayBounds);
    PaintElNode(ctx, e, true);
    auto& overlays = ctx->deferredPaint;
    // Paint and hit records follow the same layer/z order with scene on or
    // off. The scene keeps each overlay as one context under the root.
    auto orderOverlay = [&](int i, int first) {
        PaintCtx::DeferredPaint entry = overlays[i];
        El* item = entry.element;
        int layer = item->style.deferredLayer ? item->style.deferredLayer
                                              : kPaintLayerPopup;
        int at = i;
        while (at > first) {
            El* prev = overlays[at - 1].element;
            int prevLayer = prev->style.deferredLayer
                                ? prev->style.deferredLayer
                                : kPaintLayerPopup;
            if (prevLayer < layer || (prevLayer == layer &&
                                      prev->style.zIndex <= item->style.zIndex))
                break;
            overlays[at] = overlays[at - 1];
            at--;
        }
        overlays[at] = entry;
    };
    for (int i = 1; i < len(overlays); i++) orderOverlay(i, 0);
#if GPUI_PAINT_NATIVE_OVERLAY
    PaintTarget* tree = nullptr;
    if (!SceneOn() && len(overlays) && len(ctx->nativeSurfacePaints)) {
        tree = PaintBeginDirectNativeOverlay(ctx);
    }
#endif
    for (int i = 0; i < len(overlays); i++) {
        PaintCtx::DeferredPaint entry = overlays[i];
        int previousCount = len(overlays);
        El* overlay = entry.element;
        ctx->paintLayer = overlay->style.deferredLayer
                              ? overlay->style.deferredLayer
                              : kPaintLayerPopup;
        int parent = scene::ContextPush(ctx, ctx->paintLayer);
        ctx->dismissScope = entry.dismissScope;
        ctx->selectionParagraph = entry.paragraph;
        ctx->selectionHardLine = entry.hardLine;
        ctx->textContainment = entry.containment;
        ctx->textContainmentDepth = entry.containmentDepth;
        PaintElNode(ctx, overlay, false, true);
        scene::ContextPop(ctx, parent);
        // Window-wide popups discovered inside this overlay follow it and
        // are ordered with the remaining deferred elements.
        for (int j = previousCount; j < len(overlays); j++)
            orderOverlay(j, i + 1);
    }
#if GPUI_PAINT_NATIVE_OVERLAY
    if (tree) PaintEndDirectNativeOverlay(ctx, tree);
#endif
    for (const auto& surface : ctx->nativeSurfacePaints) {
        const int count = len(ctx->nativeOverlayBounds) - surface.firstOverlay;
        const Bounds* boxes =
            count > 0 ? ctx->nativeOverlayBounds.els + surface.firstOverlay
                      : nullptr;
        surface.finish(surface.user, boxes, count);
    }
    VecClear(ctx->nativeSurfacePaints);
    VecClear(ctx->nativeOverlayBounds);
    VecClear(overlays);
    ctx->dismissScope = nullptr;
    ctx->selectionParagraph = nullptr;
    ctx->textContainment = 0;
    ctx->textContainmentDepth = 0;
    ctx->paintLayer = kPaintLayerTree;
}

// Per-side border widths on a box with rounded corners: GPUI's quad draws
// them as one shape, the rounded box less its content box — each side as
// wide as its own width, each inner corner the outer radius less the wider
// of the two sides that meet there — so a side with no border tapers off
// round the corner instead of the corner going square. That is how the two
// halves of a split button and the ends of a button group keep their outer
// corners. The plain lines below stay for a box with square corners, where
// they can land on whole device pixels. False when there is nothing round
// to follow.
static bool PaintRoundEdgeBorder(PaintCtx* ctx, El* e, Bounds box) {
    const Style& s = e->style;
    if (s.borderT <= 0 && s.borderB <= 0 && s.borderL <= 0 && s.borderR <= 0) {
        return false;
    }
    Corners c = s.hasCorners ? s.corners
                             : Corners{s.radius, s.radius, s.radius, s.radius};
    if (c.tl <= 0 && c.tr <= 0 && c.br <= 0 && c.bl <= 0) {
        return false;
    }
    Bounds q = SnapQuad(ctx, box);
    float x = q.x, y = q.y, w = q.w, h = q.h;
    if (w <= 0 || h <= 0) {
        return true;
    }
    float lim = (w < h ? w : h) * 0.5f;
    c.tl = std::min(c.tl, lim);
    c.tr = std::min(c.tr, lim);
    c.br = std::min(c.br, lim);
    c.bl = std::min(c.bl, lim);
    float t = s.borderT, b = s.borderB, l = s.borderL, r = s.borderR;
    float iw = w - l - r, ih = h - t - b;
    Path* p = PathNew(ctx, false);
    CornersPath(p, x, y, w, h, c);
    if (iw > 0 && ih > 0) {
        Corners in = {std::max(0.f, c.tl - std::max(l, t)),
                      std::max(0.f, c.tr - std::max(r, t)),
                      std::max(0.f, c.br - std::max(r, b)),
                      std::max(0.f, c.bl - std::max(l, b))};
        CornersPath(p, x + l, y + t, iw, ih, in);
    }
    PathFill(ctx, p, s.borderColor);
    PathFree(p);
    return true;
}

// The border quad of Style::paint. GPUI paints it after the continuation —
// the children, under the element's content mask — so it lands over them: a
// child whose background runs to the box's edge does not hide its parent's
// border or the border's rounded corners.
static void PaintElBorder(PaintCtx* ctx, El* e, Bounds box) {
    Rgba savedBorder = e->style.borderColor;
    if (e->style.groupHoverBorder && ctx->groupHovered) {
        e->style.borderColor = e->style.groupHoverBg.color;
    }
    if (e->style.border > 0) {
        if (e->style.borderDashed) {
            // In stroke widths; the default is what GPUI's border_dashed
            // draws. D2D's own DASH style is 2/2 and reads too sparse.
            const float dash[2] = {e->style.dashOn, e->style.dashOff};
            float half = e->style.border * 0.5f;
            if (e->style.radius <= 0) {
                // Square corners: stroke each side on its own, so both the
                // line and the dashes along it can land on whole pixels.
                float l = EdgeLine(ctx, box.x + half);
                float r = EdgeLine(ctx, box.x + box.w - half);
                float t = EdgeLine(ctx, box.y + half);
                float b = EdgeLine(ctx, box.y + box.h - half);
                float x0 = EdgeEnd(ctx, box.x);
                float x1 = EdgeEnd(ctx, box.x + box.w);
                float y0 = EdgeEnd(ctx, box.y);
                float y1 = EdgeEnd(ctx, box.y + box.h);
                Rgba bc = e->style.borderColor;
                float bw = e->style.border;
                CanvasLine(ctx, x0, t, x1, t, bw, bc, dash);
                CanvasLine(ctx, x0, b, x1, b, bw, bc, dash);
                CanvasLine(ctx, l, y0, l, y1, bw, bc, dash);
                CanvasLine(ctx, r, y0, r, y1, bw, bc, dash);
            } else {
                Bounds q = SnapQuad(ctx, box);
                CanvasStrokeRound(ctx, q.x, q.y, q.w, q.h,
                                  ClampRadius(e->style.radius, q.w, q.h),
                                  e->style.border, e->style.borderColor, dash);
            }
        } else {
            Bounds q = SnapQuad(ctx, box);
            if (e->style.hasCorners) {
                StrokeCorners(ctx, q.x, q.y, q.w, q.h, e->style.corners,
                              e->style.border, e->style.borderColor);
            } else {
                DrawRoundStroke(ctx, q.x, q.y, q.w, q.h, e->style.radius,
                                e->style.border, e->style.borderColor);
            }
        }
    }
    if (e->style.border <= 0 && PaintRoundEdgeBorder(ctx, e, box)) {
        e->style.borderColor = savedBorder;
        return;
    }
    // An edge border sits inside the box and covers whole pixels: the line
    // goes half a stroke in from the edge, and lands on a device pixel.
    if (e->style.borderT > 0) {
        float y = EdgeLine(ctx, box.y + e->style.borderT * 0.5f);
        DrawLine(ctx, box.x, y, box.x + box.w, y, e->style.borderT,
                 e->style.borderColor);
    }
    if (e->style.borderB > 0) {
        float y = EdgeLine(ctx, box.y + box.h - e->style.borderB * 0.5f);
        DrawLine(ctx, box.x, y, box.x + box.w, y, e->style.borderB,
                 e->style.borderColor);
    }
    if (e->style.borderL > 0) {
        float x = EdgeLine(ctx, box.x + e->style.borderL * 0.5f);
        DrawLine(ctx, x, box.y, x, box.y + box.h, e->style.borderL,
                 e->style.borderColor);
    }
    if (e->style.borderR > 0) {
        float x = EdgeLine(ctx, box.x + box.w - e->style.borderR * 0.5f);
        DrawLine(ctx, x, box.y, x, box.y + box.h, e->style.borderR,
                 e->style.borderColor);
    }
    e->style.borderColor = savedBorder;
}

int InlineCodeLineBoxes(Bounds* rects, int count, Bounds box, Bounds content) {
    // Range geometry can split a bidi line into several visual intervals.
    // The code span paints a single box for that line.
    int lines = 0;
    for (int i = 0; i < count; i++) {
        Bounds rect = rects[i];
        if (lines > 0 && rects[lines - 1].y == rect.y) {
            Bounds& line = rects[lines - 1];
            float end = std::max(line.Right(), rect.Right());
            line.x = std::min(line.x, rect.x);
            line.w = end - line.x;
            line.h = std::max(line.h, rect.h);
        } else {
            rects[lines++] = rect;
        }
    }
    if (lines <= 1) return 0;

    float left = content.x - box.x;
    float right = box.Right() - content.Right();
    for (int i = 0; i < lines; i++) {
        Bounds& line = rects[i];
        float x = std::max(box.x, line.x - left);
        float end = std::min(box.Right(), line.Right() + right);
        line.x = x;
        line.w = std::max(0.f, end - x);
    }
    rects[0].h += rects[0].y - box.y;
    rects[0].y = box.y;
    Bounds& last = rects[lines - 1];
    last.h = std::max(last.h, box.Bottom() - last.y);
    return lines;
}

static int InlineCodeQuads(PaintCtx* ctx, const El* e, Vec<Bounds>& quads) {
    if (!e->lifecycle || !e->lifecycle->inlineCodeBox || !e->style.wrap ||
        len(e->text) < 2) {
        return 0;
    }
    int capacity = std::min(8, len(e->text));
    int count = 0;
    for (;;) {
        Bounds* buf = VecReserve(quads, capacity);
        if (!buf) return 0;
        count = ElTextRangeRects(ctx, e, 0, len(e->text), buf, capacity);
        if (count < capacity || capacity == len(e->text)) break;
        capacity += std::min(capacity, len(e->text) - capacity);
    }
    return InlineCodeLineBoxes(quads.els, count, e->Bounds(),
                               ElTextContentBounds(e));
}

static void PaintElNodeInner(PaintCtx* ctx, El* e, bool skipOverlay);

// The selection scope a run painting now belongs to: the innermost
// text_selection_scope around it (current_text_selection_scope), as the
// runtime int TextSelectionScopeId::RuntimeScope makes of it, or else the
// focus trap it is in, which is what confines a dialog's text that names no
// scope of its own.
static int ElSelectionScope(PaintCtx* ctx, const El* e) {
    Window* win = ctx ? ctx->window : nullptr;
    if (win && len(win->textSelectionScopes) > 0) {
        uint64_t raw =
            win->textSelectionScopes[len(win->textSelectionScopes) - 1];
        return (int)(raw & 0x7fffffffU);
    }
    return e->style.trapId;
}

// The selectable run e records at docOff in the document order: its box, who
// owns it and where its source comes from, the trap it sits in — a dialog, a
// sheet — which is the TextSelectionScopeId a gesture inside it stays within,
// its paint layer, and the table cell it is in. Callers add what kind of run
// it is.
static TextHit ElTextHit(PaintCtx* ctx, const El* e, int docOff) {
    TextHit th;
    th.bounds = ElTextContentBounds(e);
    th.contentMask =
        ctx->hasHitMask ? ctx->hitMask : Bounds{0, 0, ctx->viewW, ctx->viewH};
    if (e->lifecycle && e->lifecycle->inlineSelectionRow) {
        const Bounds& row = *e->lifecycle->inlineSelectionRow;
        float top = std::min(th.bounds.y, row.y);
        float bottom = std::max(th.bounds.Bottom(), row.Bottom());
        th.selectionBounds = {th.bounds.x, top, th.bounds.w, bottom - top};
    }
    // inline.rs cursor_bounds: the fragment's share of the line, padding
    // and full line height included. A paragraph without a flow leaves this
    // empty and the I-beam stays on the glyphs.
    if (e->lifecycle && e->lifecycle->inlineFlowFragment) {
        Bounds box = e->Bounds();
        if (e->lifecycle->inlineSelectionRow) {
            const Bounds& row = *e->lifecycle->inlineSelectionRow;
            float top = std::min(box.y, row.y);
            float bottom = std::max(box.Bottom(), row.Bottom());
            box.y = top;
            box.h = bottom - top;
        }
        th.cursorBounds = box;
    }
    if (TextFontRangesShape(ElTextFontRanges(e))) th.highlightedElement = e;
    th.docOff = docOff;
    th.owner = e->selectionOwner;
    th.pathId = e->pathId;
    th.clickId = e->clickId;
    th.idNode = ctx->textIdNode;
    th.box = ctx->selectionParagraph ? ctx->selectionParagraph->Bounds()
                                     : e->Bounds();
    th.paragraph = ctx->selectionParagraph;
    th.hardLine = ctx->selectionHardLine;
    th.src = e->selSrc;
    th.map = e->selMap;
    th.scope = ElSelectionScope(ctx, e);
    th.containment = ctx->textContainment;
    th.paintLayer = ctx->paintLayer;
    if (ctx->tableCellDepth > 0) {
        th.inCell = true;
        th.cell = ctx->tableCell;
    }
    return th;
}

static void RecordTextSourceHit(PaintCtx* ctx, const TextHit& hit) {
    if (ctx->textSourceView < 0 || !hit.map || hit.map->count == 0) return;
    if (ctx->textSourceViews[ctx->textSourceView].owner != hit.owner) return;
    VecAppend(ctx->textSourceHits, hit);
}

// with_element_opacity: the opacity in force while this element and its
// children paint is the one around it times its own, and it goes back to what
// it was afterwards.
static void PaintElNode(PaintCtx* ctx, El* e, bool skipOverlay,
                        bool isDeferredRoot) {
    if (!e || !ctx) {
        return;
    }
    if (IsOverlay(e) && (skipOverlay || (!isDeferredRoot && e->lifecycle &&
                                         e->lifecycle->deferOutsideParent))) {
        VecAppend(ctx->deferredPaint,
                  PaintCtx::DeferredPaint{
                      e, ctx->dismissScope, ctx->selectionParagraph,
                      ctx->selectionHardLine, ctx->textContainment,
                      ctx->textContainmentDepth});
        return;
    }
    int outerIdNode = ctx->textIdNode;
    if (e->pathId &&
        (outerIdNode < 0 || ctx->textIds[outerIdNode].path != e->pathId)) {
        TextIdNode node{
            e->pathId, outerIdNode,
            outerIdNode < 0 ? 1 : ctx->textIds[outerIdNode].depth + 1};
        if (VecAppend(ctx->textIds, node))
            ctx->textIdNode = len(ctx->textIds) - 1;
    }
    const El* outerParagraph = ctx->selectionParagraph;
    const El* outerHardLine = ctx->selectionHardLine;
    if (e->selectionParagraph) ctx->selectionParagraph = e;
    if (e->lifecycle && e->lifecycle->selectionHardLine) {
        ctx->selectionHardLine = e;
    }
    int outerContainment = ctx->textContainment;
    bool marksContainment = e->lifecycle && e->lifecycle
                                                ->selectionContainmentName.s;
    if (marksContainment) {
        uint32_t folded = IdFoldName(e->pathId ^ (uint32_t)outerContainment,
                                     e->lifecycle->selectionContainmentName);
        ctx->textContainment = (int)(folded & 0x7fffffffu);
        if (!ctx->textContainment) ctx->textContainment = 1;
        ctx->textContainmentDepth++;
    }
    const PaintDismissScope* outerDismissScope = ctx->dismissScope;
    const PaintDismissScope* outerPopupDismissScope = ctx->popupDismissScope;
    if (e->style.deferred) {
        ctx->popupDismissScope = ctx->dismissScope;
    }
    if (e->style.focusId && e->onMouseDownOut.IsValid()) {
        auto* scope = ArenaNew<PaintDismissScope>(e->arena);
        scope->focusId = e->style.focusId;
        scope->parent = ctx->dismissScope;
        ctx->dismissScope = scope;
    }
    int z = e->style.zIndex;
    if (scene::CurrentContext(ctx) == 0 && z == 0) z = ctx->paintLayer;
    int parentContext = scene::ContextPush(ctx, z);
    // `group("")`: what a descendant's group_hover asks about is the pointer
    // being in this box, which is not the same question as `hoverId` — the
    // close button drawn over a card takes the hover away from the card, and
    // Rust's group hitbox does not care.
    bool prevGroup = ctx->groupHovered;
    if (e->style.group) {
        ctx->groupHovered = e->w > 0 && e->h > 0 &&
                            e->Bounds().Contains({ctx->mouseX, ctx->mouseY});
    }
    // PlotAppearScope::paint: the element and what it holds paint with the
    // scope innermost, and the scope's memory is kept alive for the frame.
    bool appearScope = e->plotAppearScope && ctx->window;
    if (appearScope) {
        (void)WindowPlotAppearScopeToken(ctx->window, e->plotAppearScope);
        VecAppend(ctx->window->plotAppearScopes, e->plotAppearScope);
    }
    // with_text_selection_scope around the element's whole paint.
    bool selectionScope = e->selectionScope != 0 && ctx->window;
    if (selectionScope) {
        VecAppend(ctx->window->textSelectionScopes, e->selectionScope);
    }
    auto addSourceBlock = [&](Str source, int blockIndex) {
        int index = len(ctx->selectionSourceBlocks);
        SelectionSourceBlock block{
            source,          e->selectionOwner, ElSelectionScope(ctx, e),
            len(ctx->texts), len(ctx->texts),   ctx->textDocLen,
            ctx->textDocLen, blockIndex,        ctx->textContainment};
        return VecAppend(ctx->selectionSourceBlocks, block) ? index : -1;
    };
    int sourceBlock = -1;
    int previousSelectionStart = ctx->selA;
    int previousSelectionEnd = ctx->selB;
    int previousSelectionScope = ctx->selScope;
    int previousSelectionContainment = ctx->selContainment;
    if (e->lifecycle) {
        if (const auto* prefix = e->lifecycle->selectionBlockPrefix) {
            for (Str source : *prefix) addSourceBlock(source, -1);
        }
        Str source = e->lifecycle->selectionBlockSource;
        int blockIndex = e->lifecycle->selectionBlockIndex;
        if (source.s || blockIndex >= 0)
            sourceBlock = addSourceBlock(source, blockIndex);
        int scope = ElSelectionScope(ctx, e);
        if (WindowSelectionBlockRange(ctx, e->selectionOwner, blockIndex, scope,
                                      &ctx->selA, &ctx->selB)) {
            ctx->selScope = scope;
            ctx->selContainment = ctx->textContainment;
        }
    }
#ifndef NDEBUG
    // debug_below sets DebugBelow for as long as the element and what it
    // holds paint, and takes it away again after.
    if (e->debugBelow) {
        ctx->debugBelow++;
    }
    // with_element_id: an element with an id is on the stack while it and
    // what it holds paint.
    const PaintIdLink* outerIdChain = ctx->idChain;
    PaintIdLink viewLink;
    if (ctx->window) {
        const Vec<Window::DebugViewRoot>& views = ctx->window->debugViewRoots;
        for (int i = 0; i < len(views); i++) {
            if (views[i].el == e) {
                viewLink.view = views[i].view;
                viewLink.parent = ctx->idChain;
                ctx->idChain = &viewLink;
                break;
            }
        }
    }
    PaintIdLink idLink;
    if (e->id.s) {
        idLink.id = e->id;
        idLink.idHasNumber = e->idHasNumber;
        if (e->idHasNumber) idLink.idNumber = e->IdNumber();
        idLink.parent = ctx->idChain;
        ctx->idChain = &idLink;
    }
#endif
    const Bounds* paintMask = e->lifecycle ? e->lifecycle->paintMask : nullptr;
    Bounds previousMask = ctx->hitMask;
    bool hadMask = ctx->hasHitMask;
    if (paintMask) {
        ctx->hitMask = HitMaskedBounds(ctx, *paintMask);
        ctx->hasHitMask = true;
        CanvasPushClip(ctx, paintMask->x, paintMask->y, paintMask->w,
                       paintMask->h);
    }
    int parentSourceView = ctx->textSourceView;
    bool sourceRoot = e->lifecycle && e->lifecycle->textSourceRevision != 0;
    if (sourceRoot) {
        int first = len(ctx->textSourceHits);
        PaintedTextSourceView view = {
            e->selectionOwner, e->lifecycle->textSourceRevision,
            HitMaskedBounds(ctx, e->Bounds()), first, first};
        ctx->textSourceView = len(ctx->textSourceViews);
        if (!VecAppend(ctx->textSourceViews, view)) ctx->textSourceView = -1;
    }
    if (e->style.opacity >= 1.f) {
        PaintElNodeInner(ctx, e, skipOverlay);
    } else {
        float prev = ctx->opacity;
        ctx->opacity = prev * e->style.opacity;
        PaintElNodeInner(ctx, e, skipOverlay);
        ctx->opacity = prev;
    }
    if (sourceRoot) {
        if (ctx->textSourceView >= 0)
            ctx->textSourceViews[ctx->textSourceView]
                .end = len(ctx->textSourceHits);
        ctx->textSourceView = parentSourceView;
    }
    if (marksContainment) {
        // A child painted inside the region can occlude its siblings. Only
        // occluders painted after this region can cover the region itself.
        VecAppend(ctx->textContainmentRegions,
                  TextContainmentRegion{
                      HitMaskedBounds(ctx, e->Bounds()), ctx->textContainment,
                      ctx->textContainmentDepth, len(ctx->hits)});
        ctx->textContainmentDepth--;
    }
    if (paintMask) {
        CanvasPopClip(ctx);
        ctx->hitMask = previousMask;
        ctx->hasHitMask = hadMask;
    }
    if (sourceBlock >= 0) {
        auto& block = ctx->selectionSourceBlocks[sourceBlock];
        block.endHit = len(ctx->texts);
        block.end = ctx->textDocLen;
    }
    ctx->textIdNode = outerIdNode;
    ctx->selA = previousSelectionStart;
    ctx->selB = previousSelectionEnd;
    ctx->selScope = previousSelectionScope;
    ctx->selContainment = previousSelectionContainment;
#ifndef NDEBUG
    if (e->debugBelow) {
        ctx->debugBelow--;
    }
    ctx->idChain = outerIdChain;
#endif
    if (appearScope) {
        ctx->window->plotAppearScopes.len--;
    }
    if (selectionScope) {
        ctx->window->textSelectionScopes.len--;
    }
    ctx->groupHovered = prevGroup;
    ctx->dismissScope = outerDismissScope;
    ctx->popupDismissScope = outerPopupDismissScope;
    ctx->selectionParagraph = outerParagraph;
    ctx->selectionHardLine = outerHardLine;
    ctx->textContainment = outerContainment;
    scene::ContextPop(ctx, parentContext);
}

// element.rs paint: a focused field tells the platform when its caret
// anchor moves. The anchor is the field's origin plus the caret point.
// Blur drops it, so the next focus reports the caret again.
static void InputNoteImeAnchor(InputState* s, El* e, Window* win) {
    if (!s || !e || !win) {
        return;
    }
    if (!s->focused || s->focusWin != win) {
        s->imeAnchorValid = false;
        return;
    }
    float ox = e->x;
    float oy = e->y;
    float cx = s->caretWinX;
    float cy = s->caretWinY;
    float rel = s->caretX;
    bool moved = !s->imeAnchorValid || s->imeAnchorOriginX != ox ||
                 s->imeAnchorOriginY != oy || s->imeAnchorCaretX != cx ||
                 s->imeAnchorCaretY != cy || s->imeAnchorCaretRelX != rel;
    s->imeAnchorValid = true;
    s->imeAnchorOriginX = ox;
    s->imeAnchorOriginY = oy;
    s->imeAnchorCaretX = cx;
    s->imeAnchorCaretY = cy;
    s->imeAnchorCaretRelX = rel;
    if (moved) {
        WindowInvalidateCharacterCoordinates(win);
    }
}

static void PaintElNodeInner(PaintCtx* ctx, El* e, bool skipOverlay) {
    if (!e || (!ctx->rt && !ctx->headless)) {
        return;
    }
    // `.invisible()` until the group is hovered. The box was laid out either
    // way; this only stops it being drawn.
    if (e->style.groupHoverVisible && !ctx->groupHovered) {
        return;
    }
    // `invisible()` keeps its box and draws nothing; `hidden()` has no box
    // to draw into. Neither paints what it holds.
    if (e->style.invisible || e->style.display == Display::None) {
        return;
    }
    // A fully collapsed reveal keeps its child for measurement and does not
    // paint it, so the hidden content is not hit-testable.
    if (e->style.revealCollapsed) {
        return;
    }
    // Pops a reveal scroller pushed below, including on any later return.
    struct RevealPop {
        Window* win = nullptr;
        int mark = -1;
        Window* frameWin = nullptr;
        RevealFrame outerFrame;
        ~RevealPop() {
            if (win && mark >= 0) {
                win->revealStack.len = mark;
            }
            if (frameWin) {
                frameWin->revealFrame = outerFrame;
            }
        }
    } revealPop;
    if (ctx->window &&
        (e->revealFrame || (e->revealTarget && e->style.focusId))) {
        Window* win = ctx->window;
        Bounds clip = ctx->hasHitMask ? ctx->hitMask
                                      : Bounds{0, 0, ctx->viewW, ctx->viewH};
        if (e->revealTarget && e->style.focusId) {
            // a11y_disabled.rs paint: the innermost control on the focus path
            // supplies the bounds. A text field is no control in Rust, the
            // InputBase around it is. A field with no frame uses its own box;
            // Rust reveals nothing for one.
            const RevealFrame& frame = win->revealFrame;
            if (e->input && frame.set) {
                WindowNoteRevealTarget(win, e->style.focusId, frame.bounds,
                                       frame.clip, frame.scrollCount);
            } else {
                WindowNoteRevealTarget(win, e->style.focusId, e->Bounds(),
                                       clip);
            }
        }
        if (e->revealFrame) {
            revealPop.frameWin = win;
            revealPop.outerFrame = win->revealFrame;
            win->revealFrame = {true, e->Bounds(), clip, len(win->revealStack)};
        }
    }
    if (e->lifecycle && e->lifecycle->animationDeadline > 0) {
        WindowRequestAnimationFrameAt(ctx->window, e->lifecycle
                                                       ->animationDeadline);
    }
    // SliderIndicator::on_prepaint. Layout is over by the time an element
    // paints, so its box is final and the slider can map a position onto it.
    if (e->sliderBounds) {
        SliderSetBounds(e->sliderBounds, e->Bounds());
    }
    if (e->boundsOut) {
        *e->boundsOut = e->Bounds();
    }
    float paintDx = e->paintDx;
    float paintDy = e->paintDy;
    if (paintDx != 0 || paintDy != 0) {
        ShiftElTree(e, paintDx, paintDy);
    }
    if (e->lifecycle && (e->lifecycle->observeMouseMove.IsValid() ||
                         e->lifecycle->observeMouseUp.IsValid())) {
        VecAppend(
            ctx->mouseObservers,
            PaintCtx::MouseObserver{e->Bounds(), e->lifecycle->observeMouseMove,
                                    e->lifecycle->observeMouseUp});
    }
    // The inspector picking an element. GPUI offers the topmost *hitbox*
    // under the pointer; the nearest thing to a hitbox here is an element
    // that draws something or answers to an id, which is what keeps an
    // invisible layout container — or the full-window layer the overlays are
    // painted into, which goes down after everything else — from standing in
    // front of the button you aimed at. Among those, the deepest wins, and a
    // tie goes to the one painted later.
    int tier = e->clickId != 0 ? 2
                               : (e->style.hasBg || e->style.border > 0 ||
                                          e->kind != ElKind::Div
                                      ? 1
                                      : 0);
    bool better = !ctx->pickHit || tier > ctx->pickTier ||
                  (tier == ctx->pickTier && ctx->paintDepth >= ctx->pick.depth);
    Bounds maskedBounds = HitMaskedBounds(ctx, e->Bounds());
    const Background& background = e->style.bg;
    bool paintsBackground =
        e->style.hasBg &&
        (background.gradient ? background.from.color.a || background.to.color.a
                             : background.color.a);
    if (ctx->paintLayer > kPaintLayerTree && len(ctx->nativeSurfacePaints) &&
        maskedBounds.w > 0.f && maskedBounds.h > 0.f &&
        (e->stopMouseDown ||
         (ctx->opacity > 0.f &&
          (paintsBackground || e->kind != ElKind::Div || e->customPaint)))) {
        VecAppend(ctx->nativeOverlayBounds, maskedBounds);
    }
    if (ctx->picking && tier > 0 && better && maskedBounds.w > 0 &&
        maskedBounds.h > 0 &&
        maskedBounds.Contains({ctx->mouseX, ctx->mouseY})) {
        InspectorPick p;
        p.id = e->clickId;
        p.elId = e->id;
        p.style = e->style;
        p.bounds = maskedBounds;
        p.kind = (int)e->kind;
        p.hasBg = e->style.hasBg;
        p.bg = e->style.bg.color;
        p.pad = e->style.pad.left;
        p.gap = e->style.gapX;
        p.radius = e->style.radius;
        p.border = e->style.border;
        p.row = e->style.dir == FlexDir::Row;
        p.font = e->style.fontSize;
        p.text = e->text;
        if (len(e->id) && e->accessibility.role != AccessibilityRole::None) {
            p.accessibilityPath = e->pathId;
        }
        p.depth = ctx->paintDepth;
        ctx->pick = p;
        ctx->pickTier = tier;
        ctx->pickHit = true;
    }
    // What this element's children name as their ancestor: this element if it
    // recorded a hit rect, and whatever was around it if it did not.
    int outerHitParent = ctx->hitParent;
    bool hasHitbox =
        e->clickId || e->onClick.IsValid() || e->listener.IsValid() ||
        e->clickAction || e->onHover.IsValid() || e->onMouseMove.IsValid() ||
        e->onMouseDown.IsValid() || e->onMouseUp.IsValid() ||
        e->onLongPress.IsValid() || e->onDragMove.IsValid() ||
        e->onMouseDownOut.IsValid() || e->onMouseUpOut.IsValid() ||
        e->onScrollWheel.IsValid() ||
        (e->lifecycle &&
         (e->lifecycle->captureScrollWheel.IsValid() ||
          e->lifecycle->onPinch.IsValid() ||
          e->lifecycle->onGesture.IsValid() ||
          e->lifecycle->onTouch.IsValid() || e->lifecycle->cursorImage ||
          e->lifecycle->preventDefaultOnMouseDown)) ||
        e->drag.IsValid() || e->onDrop.IsValid() ||
        e->cursor != CursorKind::Arrow || e->slider || e->stopMouseDown ||
        e->suppressTextSelection || e->keepTextSelection ||
        e->textHoverCursor || e->scrollMaskAxes;
    bool pressFocusInside = !hasHitbox && e->lifecycle &&
                            e->lifecycle->pressFocusInside && e->style.focusId;
    if (hasHitbox || pressFocusInside) {
        HitRect hr;
        hr.popupDismissScope = ctx->popupDismissScope;
        hr.id = e->clickId;
        hr.focusId = e->style.focusId;
        hr.pathId = e->pathId;
        hr.bounds = maskedBounds;
        hr.onClick = e->onClick;
        hr.clickAction = e->clickAction;
        hr.clickActionArg = e->clickActionArg;
        hr.clickActionFocusId = e->clickActionFocusId;
        hr.listener = e->listener;
        hr.onHover = e->onHover;
        hr.onMouseMove = e->onMouseMove;
        hr.tooltip = e->style.tooltip;
        hr.tooltipShortcut =
            e->lifecycle ? e->lifecycle->tooltipShortcut : Str{};
        hr.tooltipPlacement = e->style.tooltipPlacement;
        hr.tooltipShowDelayMs = e->style.tooltipShowDelayMs;
        hr.rootTooltip = e->rootTooltip;
        hr.linkTooltip = e->lifecycle ? e->lifecycle->linkTooltip : nullptr;
        hr.linkHoverUrl = {};
        hr.linkHoverOwner = {};
        if (e->lifecycle) {
            hr.linkHoverUrl = e->lifecycle->linkHoverUrl;
            hr.linkHoverOwner = e->lifecycle->linkHoverOwner;
        }
        ctx->hasLinkTooltipHits |= hr.linkTooltip != nullptr;
        hr.linkHoverId = e->lifecycle ? e->lifecycle->linkHoverId : 0;
        ctx->hasLinkHoverColorHits |= hr.linkHoverId != 0;
        hr.onMouseDown = e->onMouseDown;
        hr.onMouseUp = e->onMouseUp;
        hr.onLongPress = e->onLongPress;
        hr.mouseDownPhase = e->mouseDownPhase;
        hr.mouseUpPhase = e->mouseUpPhase;
        // StopMouseDown is the occluding hitbox: the pointer is on this box,
        // so nothing behind it, its own container included, stays hovered.
        hr.parent = e->stopMouseDown ? -1 : ctx->hitParent;
        hr.onDragMove = e->onDragMove;
        hr.drag = e->drag;
        hr.onMouseDownOut = e->onMouseDownOut;
        hr.onMouseUpOut = e->onMouseUpOut;
        hr.onScrollWheel = e->onScrollWheel;
        if (e->lifecycle) {
            hr.captureScrollWheel = e->lifecycle->captureScrollWheel;
        }
        hr.onPinch = e->lifecycle ? e->lifecycle->onPinch : Listener{};
        hr.onGesture = e->lifecycle ? e->lifecycle->onGesture : Listener{};
        hr.onTouch = e->lifecycle ? e->lifecycle->onTouch : Listener{};
        hr.dropKind = e->dropKind;
        if (e->lifecycle)
            hr.alternateDropKind = e->lifecycle->alternateDropKind;
        hr.onDrop = e->onDrop;
        hr.cursor = e->cursor;
        hr.cursorImage = e->lifecycle ? e->lifecycle->cursorImage : nullptr;
        hr.slider = e->slider;
        hr.sliderAxis = e->sliderAxis;
        hr.input = e->input;
        hr.stopClick = e->stopClick;
        if (e->lifecycle) {
            hr.auxiliaryClick = e->lifecycle->auxiliaryClick;
            hr.auxiliaryRightClick = e->lifecycle->auxiliaryRightClick;
            hr.preventDefaultOnMouseDown = e->lifecycle
                                               ->preventDefaultOnMouseDown;
        }
        hr.stopMouseDown = e->stopMouseDown;
        hr.focusOnMouseDownBubble = e->focusOnMouseDownBubble;
        hr.suppressTextSelection = e->suppressTextSelection;
        hr.wheelHitOnly =
            pressFocusInside || (e->lifecycle && e->lifecycle->wheelHitOnly);
        hr.keepTextSelection = e->keepTextSelection;
        hr.textHoverCursor = e->textHoverCursor;
        hr.paintLayer = ctx->paintLayer;
        hr.sceneContext = scene::CurrentContext(ctx);
        VecAppend(ctx->hits, hr);
        // Everything under this element names it as the ancestor its events
        // pass through, which is the chain the two phases walk.
        ctx->hitParent = len(ctx->hits) - 1;
    }
    int scrollSlot = -1;
    if (e->style.overflowY == Overflow::Scroll ||
        e->style.overflowX == Overflow::Scroll) {
        ScrollRect sr;
        sr.id = e->scrollId;
        sr.bounds = e->Bounds();
        sr.contentH = e->contentH;
        sr.scrollY = e->scrollY;
        sr.contentW = e->contentW;
        sr.scrollX = e->scrollX;
        sr.placement =
            e->input ? e->input->scrollbarPlacement : e->scrollbarPlacement;
        Edges barInsets = EditorHorizontalScrollbarInsets(e);
        sr.horizontalBarInset = barInsets.left;
        sr.horizontalBarEndInset = barInsets.right;
        // EditorScrollbarLayout::scroll_viewport_size. The field's document
        // and its unpadded viewport are the range; the bar is painted on the
        // padded element. Ordinary boxes leave both at the track.
        if (e->input && e->style.overflowY == Overflow::Scroll &&
            e->input->contentH > 0 && e->input->viewH > 0) {
            sr.contentH = (float)e->input->contentH;
            sr.scrollY = (float)e->input->scrollY;
            sr.viewportH = e->input->viewH;
        }
        sr.mode = ElScrollMode(e, ctx->app);
        sr.barX = !e->noScrollbar && !e->noScrollbarX;
        sr.barY = !e->noScrollbar && !e->noScrollbarY;
        if (e->scrollThemeSet) {
            sr.trackWidth = e->scrollTrackWidth;
            sr.thumbWidth = e->scrollThumbWidth;
            sr.thumbHoverWidth = e->scrollThumbHoverWidth;
            sr.thumbActiveWidth = e->scrollThumbActiveWidth;
            sr.thumbInset = e->scrollThumbInset;
            sr.thumbHoverInset = e->scrollThumbHoverInset;
            sr.thumbActiveInset = e->scrollThumbActiveInset;
            sr.thumbMinLength = e->scrollThumbMinLength;
            sr.thumbHoverMinLength = e->scrollThumbHoverMinLength;
            sr.thumbActiveMinLength = e->scrollThumbActiveMinLength;
        }
        sr.maskAxes = e->scrollMaskAxes;
        if (e->lifecycle) {
            sr.virtualListWheelAxis = e->lifecycle->virtualListWheelAxis;
            sr.virtualListScrollKey = e->lifecycle->virtualListScrollKey;
        }
        sr.maskHit = e->scrollMaskAxes ? ctx->hitParent : -1;
        sr.ownerHit = ctx->hitParent;
        sr.onScroll = e->onScroll;
        sr.input = e->input;
        scrollSlot = len(ctx->scrolls);
        VecAppend(ctx->scrolls, sr);
        if (e->revealFocus && ctx->window) {
            revealPop.win = ctx->window;
            revealPop.mark = len(ctx->window->revealStack);
            RevealScrollSlot slot;
            slot.scrollIndex = scrollSlot;
            if (e->revealAxisSet) {
                slot.axisX = e->revealAxisX;
                slot.axisY = e->revealAxisY;
            } else {
                slot.axisX = e->style.overflowX == Overflow::Scroll ? 1 : 0;
                slot.axisY = e->style.overflowY == Overflow::Scroll ? 1 : 0;
            }
            VecAppend(ctx->window->revealStack, slot);
        }
    }

    // focus_ring_style: a focused control that explicitly opted in has its
    // own border take the ring colour.
    // That is the half of the focus appearance that costs no room, and the
    // half Rust keeps when a theme turns the ring off. The element is this
    // frame's arena copy, so writing the colour onto it is what Rust's
    // `.border_color(cx.theme().ring)` does to the style it is building.
    // `.when(is_focused && self.focus_ring_enabled, ..)`: the control's own
    // opt-out drops the whole focus appearance, both halves of it.
    // A frame whose handle contains the focused one reads as focused too,
    // which is how input.rs's frame shows the ring for its editor.
    bool focused = false;
    if (e->style.focusRing) {
        bool directFocus = e->style.focusId && e->style.focusId == ctx->focusId;
        if (e->focusRingKeyboardOnly) {
            focused = directFocus && WindowLastInputWasKeyboard(ctx->window);
        } else {
            focused = e->focusRingVisible || directFocus ||
                      (e->style.focusId && ctx->focusId &&
                       WindowFocusContains(ctx->window, e->style.focusId,
                                           ctx->focusId));
        }
    }
    if (focused) {
        e->style.borderColor = RuntimeStyleNow(ctx->app).ring;
    }

#ifndef NDEBUG
    // Style::paint under debug_assertions: `debug`, or any element painted
    // while a debug_below one is, is outlined in red -- a 1px border inside
    // its bounds, before its background, which covers it where it fills.
    if (e->debug || ctx->debugBelow > 0) {
        Rgba red = Rgb(255, 0, 0);
        Bounds b = e->Bounds();
        CanvasFillRect(ctx, b.x, b.y, b.w, 1.f, red);
        CanvasFillRect(ctx, b.x, b.y + b.h - 1.f, b.w, 1.f, red);
        CanvasFillRect(ctx, b.x, b.y, 1.f, b.h, red);
        CanvasFillRect(ctx, b.x + b.w - 1.f, b.y, 1.f, b.h, red);
    }
#endif
    BoxFill fill = BoxFillFor(e->style.hasActiveBg, e->style.hasHoverBg,
                              e->clickId, ctx->activeId, ctx->hoverId);
    // The group's hover is asked only when the element's own state has
    // nothing to say, which is the order the two refinements are applied in.
    bool groupFill =
        fill == BoxFill::Base && e->style.hasGroupHoverBg && ctx->groupHovered;
    Bounds inlineQuads[8];
    Vec<Bounds> codeQuads;
    VecUseExternalBuffer(codeQuads, inlineQuads);
    int codeQuadCount = InlineCodeQuads(ctx, e, codeQuads);
    for (int i = 0; i < e->style.shadowCount; i++) {
        PaintBoxShadow(ctx, e, e->style.shadows[i]);
    }
    if (fill != BoxFill::Base || groupFill || e->style.hasBg) {
        const Background& b = fill == BoxFill::Active  ? e->style.activeBg
                              : fill == BoxFill::Hover ? e->style.hoverBg
                              : groupFill              ? e->style.groupHoverBg
                                                       : e->style.bg;
        for (int i = 0; i < std::max(1, codeQuadCount); i++) {
            Bounds box = codeQuadCount ? codeQuads.els[i] : e->Bounds();
            Bounds q = SnapQuad(ctx, box);
            FillBackground(ctx, q.x, q.y, q.w, q.h, e->style.radius,
                           e->style.hasCorners ? &e->style.corners : nullptr,
                           b);
        }
    }
    for (int i = 0; i < e->style.shadowCount; i++) {
        PaintInsetShadow(ctx, e, e->style.shadows[i]);
    }
    // Style::overflow_mask: what the children paint under is the box less its
    // border widths, when the border has a colour — the border is painted
    // over them afterwards, and nothing of theirs shows under or outside it.
    // GPUI insets the axes as it does below: with only one axis hidden, it is
    // the *other* axis that loses the border widths, and this copies that.
    bool clipX = e->style.overflowX != Overflow::Visible;
    bool clipY = e->style.overflowY != Overflow::Visible;
    bool clip = clipX || clipY;
    Bounds clipBox = e->Bounds();
    if (clip && e->style.borderColor.a != 0) {
        auto widest = [](float all, float one) {
            return one > all ? one : all;
        };
        float l = widest(e->style.border, e->style.borderL);
        float r = widest(e->style.border, e->style.borderR);
        float t = widest(e->style.border, e->style.borderT);
        float b = widest(e->style.border, e->style.borderB);
        if (clipY) {
            clipBox.x += l;
            clipBox.w -= l + r;
        }
        if (clipX) {
            clipBox.y += t;
            clipBox.h -= t + b;
        }
    }
    float clipBottom = e->y + e->h;
    ResolveLineClamp(ctx, e, &clipBottom);
    if (clipBottom < clipBox.y + clipBox.h) {
        clipBox.h = clipBottom - clipBox.y;
    }
    if (clipBox.w < 0) clipBox.w = 0;
    if (clipBox.h < 0) clipBox.h = 0;
    if (clip) {
        CanvasPushClip(ctx, clipBox.x, clipBox.y, clipBox.w, clipBox.h);
        if (e->style.overflowX == Overflow::Scroll ||
            e->style.overflowY == Overflow::Scroll) {
            scene::RecScroll(ctx, clipBox.x, clipBox.y, clipBox.w, clipBox.h,
                             e->PhysicalScrollX(ctx), e->PhysicalScrollY(ctx));
        }
    }

    Bounds previousHitMask = ctx->hitMask;
    bool previousHasHitMask = ctx->hasHitMask;
    if (clip) {
        Bounds ownMask = clipBox;
        ctx->hitMask = previousHasHitMask
                           ? BoundsIntersect(previousHitMask, ownMask)
                           : ownMask;
        ctx->hasHitMask = true;
    }

    // InputElement's input_bounds: the box a press maps against. The
    // outermost binding of the frame wins, so the themed field's whole
    // bordered box counts and not just the run inside it.
    bool recordedInput = false;
    if (e->input && e->kind != ElKind::Text) {
        bool seen = false;
        for (int i = 0; i < len(ctx->inputs) && !seen; i++) {
            seen = ctx->inputs[i] == e->input;
        }
        if (!seen) {
            recordedInput = true;
            e->input->inputBounds = e->Bounds();
            float clearance = 0;
            if (e->style.overflowY == Overflow::Scroll &&
                ScrollbarIsLeft(e->input->scrollbarPlacement)) {
                constexpr auto active = ScrollbarPaintState::Active;
                float width = std::max(ScrollbarTrackWidth(e),
                                       ScrollbarThumbWidth(e, active) +
                                           ScrollbarThumbInset(e, active));
                clearance = std::max(10.f, width - e->style.pad.left);
            }
            if (e->input->scrollbarClearance != clearance) {
                e->input->scrollbarClearance = clearance;
                AppInvalidate(ctx->window);
            }
            // The box the field scrolls inside, less what it pads by.
            float viewW = e->w - e->style.pad.HorizontalAxisSum();
            float viewH = e->input->viewH;
            // The viewport is the clipping/scrolling box. An inner content
            // column laid out to the document height must not replace it —
            // that made the next frame treat every line as visible.
            if (e->style.overflowY == Overflow::Scroll ||
                e->style.overflowY == Overflow::Hidden) {
                float vh = e->h - e->style.pad.VerticalAxisSum();
                if (vh > 0) {
                    viewH = vh;
                }
            }
            // layout_cursors: a focused caret that was on screen stays on
            // screen when this box changes size. Vertical only.
            if (viewH > 0 && e->input->contentH > viewH) {
                e->input->contentH = InputFitContentHeightF64(
                    e->input->contentH, viewH, ctx->dpi);
                if (e->input->contentH == viewH) {
                    e->input->scrollY = 0;
                }
            }
            float lineH = e->input->lastLineH;
            InputRevealCaretOnResize(e->input, viewW, viewH, lineH);
            e->input->viewW = viewW;
            if (viewH > 0 && (e->style.overflowY == Overflow::Scroll ||
                              e->style.overflowY == Overflow::Hidden)) {
                e->input->viewH = viewH;
            }
            InputRememberCaretGeometry(e->input);
            e->input->hasDeferredScroll = false;
            // The scroll rect was recorded before this viewport existed.
            // A padded field's range is the document inside that viewport;
            // the bar stays on the padded track.
            if (scrollSlot >= 0 && e->style.overflowY == Overflow::Scroll &&
                e->input->contentH > 0 && e->input->viewH > 0) {
                ctx->scrolls[scrollSlot].contentH = (float)e->input->contentH;
                ctx->scrolls[scrollSlot].scrollY = (float)e->input->scrollY;
                ctx->scrolls[scrollSlot].viewportH = e->input->viewH;
            }
            if (ctx->window && ctx == &ctx->window->paint) {
                WindowListPaintedInput(ctx->window, e->input);
            } else {
                VecAppend(ctx->inputs, e->input);
            }
        }
    }
    // An inline image takes a place in the document order without taking any
    // text: node.rs's ImageNode has no selection of its own, and
    // `selected_source` emits its `![alt](url)` when the selection runs into
    // it. The copier walks runs, so the image registers one — empty, and
    // carrying the Markdown on the SelSource beside it.
    // node.rs CustomBlockElement: one hit for the whole plugin box. The
    // copy decides later, from the drag points, whether it was selected.
    int pluginOffset = -1;
    bool sourceHit = ctx->textSourceView >= 0 && e->selMap != nullptr;
    if (sourceHit && e->selMap->atomic && e->kind != ElKind::Image &&
        !e->selBlockPlugin && ctx->blockPluginDepth == 0) {
        TextHit th = ElTextHit(ctx, e, ctx->textDocLen);
        th.bounds = e->Bounds();
        th.atom = true;
        RecordTextSourceHit(ctx, th);
    }
    if (e->selBlockPlugin && (e->selectable || sourceHit)) {
        TextHit th = ElTextHit(ctx, e, ctx->textDocLen);
        th.text = e->text;
        th.blockPlugin = !e->selInlinePlugin;
        th.inlinePlugin = e->selInlinePlugin;
        th.join = e->selJoin;
        if (sourceHit) RecordTextSourceHit(ctx, th);
        if (e->selectable) {
            pluginOffset = ctx->textDocLen;
            VecAppend(ctx->texts, th);
            ctx->textDocLen += th.inlinePlugin ? len(th.text) + 1 : 1;
        }
    }
    if (e->kind == ElKind::Image &&
        ((e->selectable && e->selSrc) || sourceHit) && !e->selBlockPlugin &&
        ctx->blockPluginDepth == 0) {
        TextHit th = ElTextHit(ctx, e, ctx->textDocLen);
        th.join = e->selJoin;
        th.atom = true;
        if (sourceHit) RecordTextSourceHit(ctx, th);
        if (e->selectable && e->selSrc) {
            VecAppend(ctx->texts, th);
            ctx->textDocLen += 1;
        }
    }
    if (e->kind == ElKind::Text && !e->selBlockPlugin &&
        ctx->blockPluginDepth == 0) {
        float font = e->laidFont > 0
                         ? e->laidFont
                         : (e->style.fontSize > 0 ? e->style.fontSize : 14.f);
        if (e->input) {
            e->input->lastBounds = e->Bounds();
            e->input->lastFont = font;
        }
        Rgba c = e->style.hasColor ? e->style.color
                                   : RuntimeStyleNow(ctx->app).foreground;
        TextLayout* highlightLayout = nullptr;
        bool hasHighlights = e->lifecycle && e->lifecycle->highlightCount > 0;
        bool hasStrikes = e->lifecycle && e->lifecycle->strikeCount > 0;
        if (hasHighlights || hasStrikes ||
            TextFontRangesShape(ElTextFontRanges(e))) {
            highlightLayout = ElTextLayout(ctx, e);
        }
        int lo = e->selLo;
        int hi = e->selHi;
        if ((e->selectable || sourceHit) && e->text.s) {
            int docOff = ctx->textDocLen;
            TextHit th = ElTextHit(ctx, e, docOff);
            th.text = e->text;
            th.font = font;
            th.weight = ElTextWeight(e);
            th.lineH = e->style.lineHeight;
            th.maxW = e->laidMaxW > 0 ? e->laidMaxW : e->w;
            th.wrap = e->style.wrap;
            th.align = ElTextAlign(e);
            th.join = e->selJoin;
            if (e->lifecycle && e->lifecycle->selectionDocumentOrderSet) {
                th.explicitDocumentOrder = true;
                th.documentOrder = e->lifecycle->selectionDocumentOrder;
            }
            if (sourceHit && !e->selMap->atomic) RecordTextSourceHit(ctx, th);
            if (e->selectable) {
                VecAppend(ctx->texts, th);
                ctx->textDocLen += len(e->text) + 1;
            }
            int a = e->selectable ? ctx->selA : -1;
            int b = e->selectable ? ctx->selB : -1;
            if ((ctx->selScope >= 0 &&
                 ctx->selScope != ElSelectionScope(ctx, e)) ||
                (ctx->selContainment >= 0 &&
                 ctx->selContainment != ctx->textContainment)) {
                a = -1;
                b = -1;
            }
            if (a >= 0 && b >= 0 && a != b) {
                if (a > b) {
                    int t = a;
                    a = b;
                    b = t;
                }
                int tlo = 0;
                int thi = 0;
                if (TextHitSelected(ctx, a, b, docOff, len(e->text), &tlo,
                                    &thi)) {
                    lo = tlo - docOff;
                    hi = thi - docOff;
                }
            }
        }
        Bounds outerTextBox = e->Bounds();
        Bounds ink = ElTextContentBounds(e);
        e->x = ink.x;
        e->y = ink.y;
        e->w = ink.w;
        e->h = ink.h;
        // truncate: a run that does not wrap is the same size whatever width
        // it was measured against, so the shaped run is cached without one and
        // the box it was drawn for cannot do the cutting. This can.
        //
        // Horizontally only. GPUI's `truncate()` is `overflow_hidden` *and*
        // `text_ellipsis`, and the first of those cut the glyphs of "g" and
        // "y" off at the line box, because a line box of relative 1.0 is the
        // font size while the ink of a descender runs below it. Upstream
        // dropped the `overflow_hidden` and kept the ellipsis; the same split
        // here is a clip that still ends the run at its width but leaves a
        // line box of slack above and below for the ink to finish in.
        // indent_guides: behind the washes and the glyphs.
        if (e->indentGuideColor.a != 0) {
            PaintTextIndentGuides(ctx, e, font);
        }
        bool clipText = e->style.truncate && e->laidMaxW > 0;
        if (clipText) {
            CanvasPushClip(ctx, e->x, e->y - e->h, e->laidMaxW, e->h * 3.f);
        }
        // text_bg: the run's background_color, behind everything the run
        // paints, one rect per line as GPUI paints a run's background.
        if (e->style.hasTextBg && e->style.textBg.a != 0 && len(e->text) > 0) {
            if (highlightLayout) {
                PaintHighlightWash(ctx, e, highlightLayout, 0, len(e->text),
                                   e->style.textBg);
            } else {
                PaintTextRange(
                    ctx, e->text, font, e->laidMaxW > 0 ? e->laidMaxW : e->w,
                    e->style.wrap, ElTextWeight(e), e->style.lineHeight, e->x,
                    e->y, 0, len(e->text), e->style.textBg, ElTextAlign(e));
            }
        }
        // Under the selection quad as well as under the glyphs: a match the
        // caret happens to be inside still reads as selected.
        int nFades = 0;
        const TextFade* fades = e->FadesGet(&nFades);
        for (int i = 0; i < e->nWashes; i++) {
            const TextSpan& w = e->washes[i];
            if (w.bg.a == 0 || w.hi <= w.lo) {
                continue;
            }
            // A wash fades with the text over it, as fade_highlights fades
            // a highlight's background: the wash through the fades, as runs.
            const TextSpan* parts = &w;
            int nParts = 1;
            if (nFades > 0) {
                TextSpan whole = w;
                whole.color = w.bg;
                nParts = TextFadeSpans(e->arena, w.hi, w.bg, &whole, 1, fades,
                                       nFades, &parts);
            }
            for (int p = 0; p < nParts; p++) {
                if (parts[p].hi <= w.lo) {
                    continue;
                }
                int from = std::max(parts[p].lo, w.lo);
                if (e->glyphWashes && highlightLayout) {
                    PaintHighlightWash(ctx, e, highlightLayout, from,
                                       parts[p].hi, parts[p].bg);
                    continue;
                }
                auto paint =
                    e->glyphWashes ? &PaintTextRangeBoxes : &PaintTextRange;
                paint(ctx, e->text, font, e->laidMaxW > 0 ? e->laidMaxW : e->w,
                      e->style.wrap, ElTextWeight(e), e->style.lineHeight, e->x,
                      e->y, from, parts[p].hi, parts[p].bg, ElTextAlign(e));
            }
        }
        if (lo >= 0 && hi > lo) {
            // selection_paint::visit on a TextView inline. An editor row
            // still covers the rest of a line the selection continues past.
            if (highlightLayout) {
                PaintHighlightWash(ctx, e, highlightLayout, lo, hi,
                                   e->selColor);
            } else {
                auto paintSel =
                    e->glyphSelection ? &PaintTextRangeBoxes : &PaintTextRange;
                paintSel(ctx, e->text, font,
                         e->laidMaxW > 0 ? e->laidMaxW : e->w, e->style.wrap,
                         ElTextWeight(e), e->style.lineHeight, e->x, e->y, lo,
                         hi, e->selColor, ElTextAlign(e));
            }
        }
        // The other cursors' selections, in the same wash.
        for (int i = 0; i < e->nExtraSels; i++) {
            const Selection& r = e->extraSels[i];
            if (r.end > r.start) {
                PaintTextRange(
                    ctx, e->text, font, e->laidMaxW > 0 ? e->laidMaxW : e->w,
                    e->style.wrap, ElTextWeight(e), e->style.lineHeight, e->x,
                    e->y, r.start, r.end, e->selColor, ElTextAlign(e));
            }
        }
        if (e->markLo >= 0 && e->markHi > e->markLo) {
            PaintTextUnderline(
                ctx, e->text, font, e->laidMaxW > 0 ? e->laidMaxW : e->w,
                e->style.wrap, ElTextWeight(e), e->style.lineHeight, e->x, e->y,
                e->markLo, e->markHi, c, false, ElTextAlign(e));
        }
        TextSpan hover;
        if (ctx->hoveredTextLink && e->lifecycle) {
            const ElLifecycle& state = *e->lifecycle;
            if (state.linkHoverId == ctx->hoveredTextLink) {
                hover = {0, len(e->text), state.linkHoverColor};
            } else if (state.hoveredLinkSpan) {
                hover = state.hoveredLinkSpan(ctx, state.user);
            }
        }
        if (hasHighlights && highlightLayout) {
            PaintHighlightedText(ctx, e, highlightLayout, c, hover);
        } else if ((e->nSpans > 0 || nFades > 0 || hover.hi > hover.lo) &&
                   e->text.s) {
            PaintTextSpans(ctx, e, font, c, hover);
        } else if (highlightLayout) {
            TextLayoutDraw(ctx, highlightLayout, e->x, e->y, c,
                           e->style.truncate, e->laidMaxW);
        } else if (e->laidLayout) {
            TextLayoutDraw(ctx, e->laidLayout, e->x, e->y, c, e->style.truncate,
                           e->laidMaxW);
        } else if (ElTextAlign(e) != TextAlign::Left) {
            // DrawTextAt knows nothing of alignment; shape the run the way
            // every hit test of it does.
            if (TextLayout* tl = ElTextLayout(ctx, e)) {
                TextLayoutDraw(ctx, tl, e->x, e->y, c, e->style.truncate,
                               e->laidMaxW);
                TextLayoutRelease(tl);
            }
        } else {
            DrawTextAt(ctx, e->text, e->x, e->y, e->w, e->h, font, c,
                       e->style.truncate, e->style.wrap, e->laidMaxW,
                       ElTextWeight(e), e->style.lineHeight);
        }
        // show_whitespaces: over the glyphs, as LineLayout::paint has it.
        if (e->whitespaceColor.a != 0) {
            PaintTextWhitespaces(
                ctx, e->text, font, e->laidMaxW > 0 ? e->laidMaxW : e->w,
                e->style.wrap, ElTextWeight(e), e->style.lineHeight, e->x, e->y,
                e->whitespaceColor, ElTextAlign(e));
        }
        // range_to_bounds: where a named run of this text landed, for a
        // caller that hit-tests against it on a later frame.
        if (e->rangeOut && e->rangeOutHi > e->rangeOutLo) {
            *e->rangeOut =
                ElTextRangeBounds(ctx, e, e->rangeOutLo, e->rangeOutHi);
        }
        // A script's UnderlineStyle, under the whole run in the text's own
        // colour: its thickness, and a wave three thicknesses tall.
        if (e->style.underline && e->style.underlineSet && len(e->text) > 0) {
            PaintTextUnderline(
                ctx, e->text, font, e->laidMaxW > 0 ? e->laidMaxW : e->w,
                e->style.wrap, ElTextWeight(e), e->style.lineHeight, e->x, e->y,
                0, len(e->text), c, e->style.underlineWavy, ElTextAlign(e),
                (float)e->style.underlineThickness, ElTextFontRanges(e));
        }
        // The rules a diagnostic asked for, over whatever drew the glyphs.
        for (int i = 0; i < e->nUnderlines; i++) {
            const TextSpan& u = e->underlines[i];
            if (u.hi <= u.lo || u.color.a == 0) {
                continue;
            }
            // The rule fades with the glyphs it is under.
            const TextSpan* parts = &u;
            int nParts = 1;
            if (nFades > 0) {
                nParts = TextFadeSpans(e->arena, u.hi, u.color, &u, 1, fades,
                                       nFades, &parts);
            }
            for (int p = 0; p < nParts; p++) {
                if (parts[p].hi <= u.lo) {
                    continue;
                }
                PaintTextUnderline(
                    ctx, e->text, font, e->laidMaxW > 0 ? e->laidMaxW : e->w,
                    e->style.wrap, ElTextWeight(e), e->style.lineHeight, e->x,
                    e->y, std::max(parts[p].lo, u.lo), parts[p].hi,
                    parts[p].color, u.wavy, ElTextAlign(e), 1.f,
                    ElTextFontRanges(e));
            }
        }
        if (highlightLayout && hasStrikes)
            PaintTextStrikes(ctx, e, highlightLayout, fades, nFades);
        if (clipText) {
            CanvasPopClip(ctx);
        }
        PaintCaret(ctx, e, font);
        if (highlightLayout) TextLayoutRelease(highlightLayout);
        e->x = outerTextBox.x;
        e->y = outerTextBox.y;
        e->w = outerTextBox.w;
        e->h = outerTextBox.h;
    } else if (e->kind == ElKind::Image && !e->imageReplacement) {
        // image.h resolves the src: the asset an application shipped, the
        // data: URI, or the body a worker thread fetched. PrepareEl has
        // already selected a delayed loading view or a failed-load fallback;
        // only the ready image reaches this branch.
        ImageLookup lookup = ImageLookup::Of(ctx, e->imageCache);
        RenderImage* img = ImageForSource(lookup, e->imageSource);
        int opsLen = 0;
        const uint8_t* ops =
            img ? nullptr
                : ImageVectorForSource(lookup, e->imageSource, &opsLen);
        Bounds bounds = e->Bounds();
        bool drewSvg = false;
        if (img) {
            bool wantsAnimation = false;
            int frameIndex =
                ImageFrameIndex(img, MotionReduced(ctx->app), &wantsAnimation);
            if (wantsAnimation) {
                ctx->wantsAnimFrame = true;
            }
            Bounds imageBounds = ObjectFitBounds(
                e->objectFit, bounds, RenderImageSizePx(img, frameIndex));
            RenderImageDraw(ctx, img, bounds, imageBounds, frameIndex,
                            e->style.radius, e->imageGrayscale);
        } else if (ops) {
            Size imageSize = {};
            if (DrawOpsViewBox(ops, opsLen, &imageSize)) {
                Bounds imageBounds =
                    ObjectFitBounds(e->objectFit, bounds, imageSize);
                CanvasPushClip(ctx, bounds.x, bounds.y, bounds.w, bounds.h);
                drewSvg = SvgDrawOps(
                    ctx, ops, opsLen, imageBounds.x, imageBounds.y,
                    imageBounds.w, imageBounds.h,
                    e->style.hasColor ? e->style.color
                                      : RuntimeStyleNow(ctx->app).foreground,
                    0, e->imageGrayscale);
                CanvasPopClip(ctx);
            }
        }
        if (drewSvg) {
            // An SVG is not a bitmap for any of the three backends to decode;
            // it is the vector the icon renderer already walks, and a picture
            // with colours of its own keeps them.
        } else if (!img && e->imageLoadState == ImageLoadState::Failed &&
                   e->text.s && len(e->text) > 0) {
            // The alt text, in the color the text around it uses.
            float font =
                e->laidFont > 0
                    ? e->laidFont
                    : (e->style.fontSize > 0 ? e->style.fontSize : 14.f);
            Rgba c = e->style.hasColor
                         ? e->style.color
                         : RuntimeStyleNow(ctx->app).mutedForeground;
            DrawTextAt(ctx, e->text, e->x, e->y, e->w, e->h, font, c, false,
                       e->style.wrap, e->laidMaxW, ElTextWeight(e),
                       e->style.lineHeight);
        }
    } else if (e->kind == ElKind::Icon) {
        Rgba c = e->style.hasColor ? e->style.color
                                   : RuntimeStyleNow(ctx->app).foreground;
        float s = e->w > 0 ? e->w : 16;
        // Every lucide icon is compiled in as draw-op bytecode
        // (asset_icons.cpp), so this reads no file; an application's own
        // `.svg` is converted to the same bytecode the first time it is
        // asked for.
        if (e->iconSvg.s) {
            // `Icon::data`: the SVG source itself, converted once and kept.
            // It is not an asset path, so the resolver is not asked.
            SvgDrawXml(ctx, e->iconSvg, e->x, e->y, s, c, e->style.rotate);
        } else {
            Str path = e->iconPath.s ? e->iconPath : IconNamePath(e->icon);
            // Every path icon, including a checkbox, radio or questionnaire
            // check that Rust draws with svg() beside Icon. Icon::IntoEl
            // may already have stored a resolved path; a hook that only
            // rewrites its own paths leaves that one alone. A native menu
            // does not come through here.
            path = IconPathResolve(path, ctx->app, e->arena);
            const ElLifecycle* animation = e->lifecycle;
            if (animation && animation->iconRotationMs > 0 && ctx->window) {
                Window* win = ctx->window;
                bool retain = SceneOn() && animation->retainIconRotation &&
                              *animation->retainIconRotation;
                double due = win->frameNow + scene::kSvgSpinStep;
                bool drawn = false;
                if (retain && scene::Recording()) {
                    drawn = scene::RecSpinningSvg(ctx, path, e->x, e->y, s, c,
                                                  animation->iconRotationMs,
                                                  animation->iconRotationEpoch);
                } else if (ctx->headless) {
                    int opsLen = 0;
                    drawn = maskedBounds.w > 0 && maskedBounds.h > 0 &&
                            SvgDrawOpsFor(path, &opsLen) && opsLen > 0;
                } else if (!retain || !scene::Recording()) {
                    double elapsed = std::max(
                        win->frameNow - animation->iconRotationEpoch, 0.0);
                    float turns = (float)(fmod(elapsed * 1000,
                                               animation->iconRotationMs) /
                                          animation->iconRotationMs);
                    drawn = maskedBounds.w > 0 && maskedBounds.h > 0 &&
                            SvgDraw(ctx, path, e->x, e->y, s, c, turns);
                    retain = false;
                }
                if (drawn) {
                    if (retain)
                        WindowRequestSceneAnimationFrameAt(win, due);
                    else
                        WindowRequestAnimationFrameAt(win, due);
                }
            } else {
                SvgDraw(ctx, path, e->x, e->y, s, c, e->style.rotate);
            }
        }
    } else if (e->kind == ElKind::Progress) {
        const RuntimeStyle& th = RuntimeStyleNow(ctx->app);
        Background track = BackgroundOpacity(th.progress, 0.2f);
        FillBackground(ctx, e->x, e->y, e->w, e->h, e->style.radius, nullptr,
                       track);
        float fw = e->w * (e->progress / 100.f);
        if (fw > 0) {
            FillBackground(ctx, e->x, e->y, fw, e->h, e->style.radius, nullptr,
                           th.progress);
        }
    } else if (e->kind == ElKind::Canvas) {
        const ElCanvas* canvas = ArenaPtrGet(e->arena, e->canvas);
        if (canvas && canvas->paint) {
            canvas->paint(ctx, e, canvas->data);
        }
    }
    if (e->kind != ElKind::Text) {
        PaintCaret(ctx, e, e->laidFont > 0 ? e->laidFont : 14.f);
    }
    if (e->customPaint) {
        e->customPaint(ctx, e, e->customUser);
    }
#ifndef NDEBUG
    if (hasHitbox && e->id.s) {
        PaintDebugInfo(ctx, e);
    }
#endif

    ctx->paintDepth++;
    bool pushed =
        e->kind != ElKind::Image && e->imageCache.IsValid() && ctx->window;
    if (pushed) {
        VecAppend(ctx->window->imageCacheStack, e->imageCache);
    }
    bool sorted = false;
    if (e->selBlockPlugin) {
        ctx->blockPluginDepth++;
    }
    Bounds savedTableCell = ctx->tableCell;
    int savedTableCellDepth = ctx->tableCellDepth;
    if (e->selTableCell) {
        VecAppend(ctx->tableCells, e->Bounds());
        ctx->tableCell = e->Bounds();
        ctx->tableCellDepth++;
    }
    for (El* c = e->first; c; c = c->next) {
        if (c->style.zIndex != 0) {
            sorted = true;
            break;
        }
    }
    if (sorted) {
        Vec<El*> children;
        for (El* c = e->first; c; c = c->next) VecAppend(children, c);
        for (int i = 1; i < len(children); i++) {
            El* c = children[i];
            int at = i;
            while (at > 0 && children[at - 1]->style.zIndex > c->style.zIndex) {
                children[at] = children[at - 1];
                at--;
            }
            children[at] = c;
        }
        for (El* c : children) PaintElNode(ctx, c, skipOverlay);
        VecReset(children);
    } else {
        for (El* c = e->first; c; c = c->next) PaintElNode(ctx, c, skipOverlay);
    }
    // request_reveal runs after the caret has been painted, and before an
    // ancestor list's after-paint takes the request.
    if (recordedInput) {
        InputRequestReveal(e->input, ctx->window);
        InputNoteImeAnchor(e->input, e, ctx->window);
    }
    if (pushed) {
        ctx->window->imageCacheStack.len--;
    }
    if (e->selBlockPlugin) {
        ctx->blockPluginDepth--;
    }
    ctx->tableCell = savedTableCell;
    ctx->tableCellDepth = savedTableCellDepth;
    // The selection wash goes over the plugin, as CustomBlockElement paints
    // its quad after the content.
    if (pluginOffset >= 0 && ctx->selA != ctx->selB &&
        (ctx->selContainment < 0 ||
         ctx->selContainment == ctx->textContainment)) {
        Point start = {ctx->selX0, ctx->selY0};
        Point end = {ctx->selX1, ctx->selY1};
        bool selected = ctx->selPoints
                            ? CustomBlockIsSelected(e->Bounds(), start, end)
                            : ctx->paintVirtualSelection && ctx->selA >= 0 &&
                                  ctx->selA <= pluginOffset &&
                                  ctx->selB > pluginOffset;
        if (selected) {
            CanvasFillRect(ctx, e->x, e->y, e->w, e->h, e->selColor);
        }
    }
    if (e->lifecycle && e->lifecycle->afterPaint) {
        e->lifecycle->afterPaint(ctx, e, e->lifecycle->user);
    }
    ctx->hitMask = previousHitMask;
    ctx->hasHitMask = previousHasHitMask;
    ctx->hitParent = outerHitParent;
    ctx->paintDepth--;

    if (clip) {
        CanvasPopClip(ctx);
    }

    // Style::paint's border quad, after the continuation and outside the
    // content mask the continuation painted under. A built-in scrollbar is
    // gpui-kit's Scrollable overlay, a later sibling of the bordered
    // element, so it goes over the border below.
    for (int i = 0; i < std::max(1, codeQuadCount); i++) {
        PaintElBorder(ctx, e, codeQuadCount ? codeQuads.els[i] : e->Bounds());
    }
    if (e->lifecycle) {
        for (int i = 0; i < e->lifecycle->paintOverlayCount; i++) {
            CanvasFillRect(ctx, e->x, e->y, e->w, e->h,
                           e->lifecycle->paintOverlays[i]);
        }
    }

    if (paintDx != 0 || paintDy != 0) {
        ShiftElTree(e, -paintDx, -paintDy);
    }

    // `wants_visible` and the visibility animation under it: an always-on bar,
    // a drag, a hover in hover mode, or a scroll inside the idle hold puts the
    // bar up; anything else takes it away over `exit`. What moves is what is
    // painted — the band, the press geometry and the layout stay where they
    // are, which is what keeps a bar that is sliding out from swallowing a
    // click meant for the page.
    ScrollbarMode barMode = ElScrollMode(e, ctx->app);
    bool overBox = e->Bounds().Contains({ctx->mouseX, ctx->mouseY});
    bool covered = false;
    if (e->scrollId != 0 && ctx->window) {
        for (int i = 0; i < len(ctx->window->scrollbarOccluded); i++) {
            if (ctx->window->scrollbarOccluded[i] == e->scrollId) {
                covered = true;
                break;
            }
        }
    }
    bool dragging = ctx->scrollDragId != 0 && ctx->scrollDragId == e->scrollId;
    ScrollbarMotion barMotion =
        e->scrollThemeSet
            ? e->scrollMotion
            : ScrollbarMotionFor(barMode, false,
                                 RuntimeStyleNow(ctx->app).motionFast,
                                 RuntimeStyleNow(ctx->app).motionNormal);
    if (MotionReduced(ctx->app)) {
        ReduceScrollbarMotion(&barMotion);
    }
    float trackW = ScrollbarTrackWidth(e);
    if (trackW < 0) trackW = 0;
    // Same split as the ScrollRect above: a textarea's range is the field's
    // document inside the unpadded viewport, not the padded track.
    float scrollContentH = e->contentH;
    float logicalScrollY = e->scrollY;
    float scrollViewportH = e->h;
    if (e->input && e->style.overflowY == Overflow::Scroll &&
        e->input->contentH > 0 && e->input->viewH > 0) {
        scrollContentH = (float)e->input->contentH;
        logicalScrollY = (float)e->input->scrollY;
        scrollViewportH = e->input->viewH;
    }
    bool canVertical = !e->noScrollbarY &&
                       e->style.overflowY == Overflow::Scroll &&
                       scrollContentH > scrollViewportH + 1.f && e->h > 0;
    ScrollbarPlacement placement =
        e->input ? e->input->scrollbarPlacement : e->scrollbarPlacement;
    bool left = ScrollbarIsLeft(placement);
    bool top = ScrollbarIsTop(placement);
    Edges barInsets = EditorHorizontalScrollbarInsets(e);
    float horizontalInset = barInsets.HorizontalAxisSum();
    bool canHorizontal = !e->noScrollbarX &&
                         e->style.overflowX == Overflow::Scroll &&
                         e->contentW > e->w + 1.f && e->w > horizontalInset;
    Bounds vertical =
        ScrollbarTrackBounds(e->Bounds(), Axis::Vertical, placement, trackW);
    Bounds horizontal = ScrollbarTrackBounds(
        e->Bounds(), Axis::Horizontal, placement, trackW, barInsets.left,
        canVertical ? trackW : 0, barInsets.right);
    Point mouse = {ctx->mouseX, ctx->mouseY};
    bool onVerticalBand = canVertical && vertical.Contains(mouse);
    bool onHorizontalBand = canHorizontal && horizontal.Contains(mouse);
    // An occluder above the bar is not a hover on the bar. The drag still
    // holds it up: that press started on the bar itself.
    bool onBand = overBox && !covered && (onVerticalBand || onHorizontalBand);
    bool barVisible = !e->noScrollbar;
    float barAlpha = 1.f;
    float barSlide = 0.f;
    if (barVisible && e->scrollId == 0) {
        // No ScrollId is no state: the area cannot be found again next frame,
        // so it keeps the bar rather than animating it from nothing every
        // time. Rust's state is keyed the same way, off the element id.
        barVisible = barMode == ScrollbarMode::Always || onBand;
    } else if (barVisible) {
        // is_hovered_on_bar: the pointer resting inside the band the thumb
        // runs down. It holds the bar up in hover mode, and in scrolling mode
        // only while the bar is already up — `hover_keeps_visible`.
        double now = TimeNow();
        ScrollFade* f =
            ScrollFadeFor(ctx->window, e->scrollId, logicalScrollY, e->scrollX);
        bool wasVisible = f->opacity.target > 0.f;
        // Only a scroll the user makes reveals the bar: a wheel or touch
        // scroll, a drag, a press on the track. The first frame adopts the
        // offset the content opens at, and the application's own scrolls (a
        // list scrolled to an item, following a growing one, rows measured
        // again) move the thumb without showing it, as AppKit's overlay
        // scrollers do.
        bool moved = f->y != logicalScrollY || f->x != e->scrollX;
        bool byUser = f->userScrolled && moved;
        f->y = logicalScrollY;
        f->x = e->scrollX;
        f->userScrolled = false;
        if (byUser || dragging ||
            ScrollbarHoverKeepsVisible(barMode, onBand, wasVisible)) {
            f->at = now;
            f->hasLast = true;
        }
        bool want = ScrollbarWantsVisible(barMode, onBand, dragging, f,
                                          barMotion.idle, now);
        // `entrance_for`: only a hover mode bar under the pointer's own thumb
        // slides; everything else fades in place.
        ScrollbarEntrance entrance = (barMode == ScrollbarMode::Hover && onBand)
                                         ? barMotion.thumbHoverEntrance
                                         : barMotion.entrance;
        float enter = barMode == ScrollbarMode::Always ? 0 : barMotion.enter;
        float exit = barMode == ScrollbarMode::Always ? 0 : barMotion.exit;
        VisibilitySetVisible(f, want, entrance, enter, exit, now);
        ScrollbarVisibility vis = VisibilitySample(f, now);
        barAlpha = vis.opacity;
        // `visibility_translation`: the bar sits `track_width` off its edge at
        // the start of the slide and arrives as the progress reaches 1.
        barSlide = ScrollbarSlideOffset(trackW, vis.position);
        barVisible = barAlpha > 0.f;
        if (vis.running) {
            ctx->wantsAnimFrame = true;
        }
        // Come back when the idle hold ends, so the bar leaves without
        // another event. Only a scrollbar that hides has to draw again then.
        if (ctx->window && barMode != ScrollbarMode::Always && want &&
            !onBand && !dragging && f->hasLast) {
            // A moment past the end, so that frame finds the hold over.
            WindowRequestAnimationFrameAt(
                ctx->window, f->at + (double)barMotion.idle + 0.001);
        }
    }
    // A bar nobody can see is a bar nobody can grab: the ScrollRect this frame
    // recorded says so, and ScrollbarAt skips it.
    if (e->scrollId != 0) {
        for (int i = len(ctx->scrolls) - 1; i >= 0; i--) {
            if (ctx->scrolls[i].id == e->scrollId) {
                ctx->scrolls[i].barVisible = barVisible;
                break;
            }
        }
    }
    // Children are already painted. Hits from here on are above the bar.
    if (scrollSlot >= 0 && scrollSlot < len(ctx->scrolls)) {
        ctx->scrolls[scrollSlot].barHit = len(ctx->hits);
    }
    // style_for_normal / style_for_hovered_bar / style_for_hovered_thumb /
    // style_for_active. Hovering the track keeps the normal thumb style;
    // hovering the thumb or dragging selects its own full style tuple.
    ScrollFade* barState = e->scrollId != 0
                               ? ScrollFadeFor(ctx->window, e->scrollId,
                                               logicalScrollY, e->scrollX)
                               : nullptr;
    // The thumb's radius is `theme.radius`, clamped to half the thumb — a
    // wider thumb rounds more, which is what `clamp_thumb_radius` says.
    const RuntimeStyle& barTheme = RuntimeStyleNow(ctx->app);
    bool hasVertical = barVisible && canVertical;
    bool hasHorizontal = barVisible && canHorizontal;
    if (hasVertical) {
        bool onBar = overBox && !covered && onVerticalBand;
        float distance = left ? mouse.x - e->x : e->Bounds().Right() - mouse.x;
        ScrollbarPaintState state = ScrollbarAxisPaintState(
            e, e->y, e->h, scrollViewportH, scrollContentH, logicalScrollY,
            onBar, distance, ctx->mouseY,
            dragging && !ctx->scrollDragHorizontal);
        float inset = ScrollbarThumbInset(e, state);
        ScrollbarThumbGeometry geometry =
            ScrollbarGeometry(e->y, e->h, scrollViewportH, scrollContentH, 0,
                              inset, ScrollbarThumbMinLength(e, state));
        float thumbH = geometry.length;
        float wantW = ScrollbarThumbWidth(e, state);
        float thumbW = wantW;
        if (barState) {
            thumbW =
                WidthTarget(&barState->widthY, &barState->widthYSet, wantW,
                            barMotion.expand, TimeNow(), &ctx->wantsAnimFrame);
        }
        float thumbX =
            left ? vertical.x + inset : vertical.Right() - thumbW - inset;
        float thumbY = geometry.Start(logicalScrollY);
        // Overview ruler marks sit under the scrollbar, so they stay visible
        // while the thumb fades. The track is the theme's scrollbar width.
        if (e->input && e->input->overviewDecorations) {
            float padTop = e->input->editorPaddingsSet
                               ? e->input->editorPaddings.top
                               : e->style.pad.top;
            float viewport = e->input->viewH > 0.f ? e->input->viewH : e->h;
            double contentHeight = e->input->contentH + e->h - viewport;
            float lineH =
                e->input->lastLineH > 0.f ? e->input->lastLineH : 20.f;
            InputPaintOverviewRuler(e->input, ctx, vertical.x, e->y, trackW,
                                    e->h, contentHeight, padTop, lineH);
        }
        float slide = left ? -barSlide : barSlide;
        FillBackground(ctx, vertical.x + slide, e->y, trackW, e->h, 0, nullptr,
                       ScrollbarBarBg(e, barTheme, state, barAlpha));
        FillBackground(ctx, thumbX + slide, thumbY, thumbW, thumbH,
                       ThumbRadius(e, barTheme, state, thumbW, thumbH), nullptr,
                       ScrollbarThumbBg(e, barTheme, state, barAlpha));
    }
    if (hasHorizontal) {
        // The horizontal bar is the same arithmetic along the other axis,
        // which is how Rust writes it: one path, `is_vertical` picking the
        // pair of numbers it reads.
        float viewportW = e->w - horizontalInset;
        float contentW = e->contentW - horizontalInset;
        bool onBar = overBox && !covered && onHorizontalBand;
        float distance = top ? mouse.y - e->y : e->Bounds().Bottom() - mouse.y;
        ScrollbarPaintState state = ScrollbarAxisPaintState(
            e, horizontal.x, horizontal.w, viewportW, contentW, e->scrollX,
            onBar, distance, ctx->mouseX,
            dragging && ctx->scrollDragHorizontal);
        float inset = ScrollbarThumbInset(e, state);
        ScrollbarThumbGeometry geometry =
            ScrollbarGeometry(horizontal.x, horizontal.w, viewportW, contentW,
                              0, inset, ScrollbarThumbMinLength(e, state));
        float thumbW = geometry.length;
        float wantH = ScrollbarThumbWidth(e, state);
        float thumbH = wantH;
        if (barState) {
            thumbH =
                WidthTarget(&barState->widthX, &barState->widthXSet, wantH,
                            barMotion.expand, TimeNow(), &ctx->wantsAnimFrame);
        }
        float thumbY =
            top ? horizontal.y + inset : horizontal.Bottom() - thumbH - inset;
        float thumbX = geometry.Start(e->scrollX);
        float slide = top ? -barSlide : barSlide;
        FillBackground(ctx, horizontal.x, horizontal.y + slide, horizontal.w,
                       trackW, 0, nullptr,
                       ScrollbarBarBg(e, barTheme, state, barAlpha));
        FillBackground(ctx, thumbX, thumbY + slide, thumbW, thumbH,
                       ThumbRadius(e, barTheme, state, thumbH, thumbW), nullptr,
                       ScrollbarThumbBg(e, barTheme, state, barAlpha));
    }

    bool hasBorder = e->style.border > 0 || e->style.borderT > 0 ||
                     e->style.borderB > 0 || e->style.borderL > 0 ||
                     e->style.borderR > 0;
    if (focused && !RuntimeStyleNow(ctx->app).focusRing && !hasBorder) {
        // focus_style: with the outer ring off, an element with no border to
        // tint (a ghost, text, link or filled button) draws a 1px line where
        // its FocusLine says — on its edge in the ring colour, FOCUS_LINE_GAP
        // (0.125rem) inside it in the given colour, or that far outside it
        // in the ring colour — with its own corner radii shrunk or grown by
        // the same amount so the line stays concentric. Rust hangs it off
        // the element as its last absolute child, so it paints over the
        // content, as it does here.
        const float kFocusLineGap = 16.f * 0.125f;
        // button.rs FOCUS_LINE_OPACITY: an Inside line given no colour is the
        // element's own foreground at this much.
        const float kFocusLineOpacity = 0.6f;
        Rgba color = RuntimeStyleNow(ctx->app).ring;
        float inset = 0;
        if ((FocusLine)e->style.focusLine == FocusLine::Inside) {
            color = e->style.hasFocusLineColor
                        ? e->style.focusLineColor
                        : RgbaOpacity(e->style.color, kFocusLineOpacity);
            inset = kFocusLineGap;
        } else if ((FocusLine)e->style.focusLine == FocusLine::Outside) {
            inset = -kFocusLineGap;
        }
        auto shrink = [&](float r) { return r - inset > 0 ? r - inset : 0.f; };
        float lx = e->x + inset;
        float ly = e->y + inset;
        float lw = e->w - inset * 2.f;
        float lh = e->h - inset * 2.f;
        if (e->style.hasCorners) {
            Corners c = e->style.corners;
            c.tl = shrink(c.tl);
            c.tr = shrink(c.tr);
            c.br = shrink(c.br);
            c.bl = shrink(c.bl);
            StrokeCorners(ctx, lx, ly, lw, lh, c, 1.f, color);
        } else {
            DrawRoundStroke(ctx, lx, ly, lw, lh, shrink(e->style.radius), 1.f,
                            color);
        }
    }
    if (focused && RuntimeStyleNow(ctx->app).focusRing) {
        // The other half of focus_ring_style: FOCUS_RING_WIDTH of the ring
        // colour at FOCUS_RING_OPACITY, in the three DIPs immediately outside
        // the element's border, with the corners widened to match. Rust
        // paints it as an absolutely placed child of the focused control,
        // where an ancestor's clip can cut it off.
        // Which is why `Theme::focus_ring` exists: an application that clips
        // its containers turns the ring off and keeps the border above.
        Bounds ring = e->Bounds().Inset(-kFocusRingWidth);
        float radius = e->style.radius + kFocusRingWidth;
        FocusRingLayer* layer =
            e->lifecycle ? e->lifecycle->focusRingLayer : nullptr;
        if (layer) {
            *layer = {ring, radius, ctx->opacity};
        } else {
            PaintFocusBand(ctx, ring, radius);
        }
    }
}

const HitRect* HitTestRect(PaintCtx* ctx, float x, float y) {
    for (int i = len(ctx->hits) - 1; i >= 0; i--) {
        const HitRect& h = ctx->hits[i];
        if (!h.wheelHitOnly && h.bounds.Contains({x, y})) {
            return &ctx->hits[i];
        }
    }
    return nullptr;
}

const HitRect* HitTestDrop(PaintCtx* ctx, float x, float y, Str kind) {
    if (kind.s == nullptr) {
        return nullptr;
    }
    for (int i = len(ctx->hits) - 1; i >= 0; i--) {
        const HitRect& h = ctx->hits[i];
        if (!h.onDrop.IsValid() || h.dropKind.s == nullptr) {
            continue;
        }
        if (!base::StrEq(h.dropKind, kind) &&
            !base::StrEq(h.alternateDropKind, kind)) {
            continue;
        }
        if (h.bounds.Contains({x, y})) {
            return &ctx->hits[i];
        }
    }
    return nullptr;
}

InputState* InputAtPosition(PaintCtx* ctx, float x, float y) {
    for (int i = len(ctx->inputs) - 1; i >= 0; i--) {
        InputState* s = ctx->inputs[i];
        if (s->inputBounds.Contains({x, y})) {
            return s;
        }
    }
    return nullptr;
}

int HitTest(PaintCtx* ctx, float x, float y) {
    const HitRect* h = HitTestRect(ctx, x, y);
    return h ? h->id : 0;
}

static float DistToInterval(float v, float lo, float hi) {
    if (v < lo) {
        return lo - v;
    }
    if (v > hi) {
        return v - hi;
    }
    return 0.f;
}

// The selectable run under (x, y), plus where inside it the point landed.
// `nearest` widens the search to the closest run when none contains the point,
// which is what a drag past the end of a paragraph needs.
// `scope` is a TextSelectionScopeId — the trap the run sits in — and -1 is
// every one of them. A drag that began inside a dialog cannot reach the page
// behind it, which is what Rust's activate_scope arranges.
static bool TextHitInCell(const TextHit& hit, const Bounds* cell) {
    if (!cell) {
        return true;
    }
    return hit.inCell && hit.cell.x == cell->x && hit.cell.y == cell->y &&
           hit.cell.w == cell->w && hit.cell.h == cell->h;
}

static const TextHit* TextHitFind(PaintCtx* ctx, float x, float y, bool nearest,
                                  Point* outRel, int scope = -1,
                                  int minLayer = 0,
                                  const Bounds* cell = nullptr,
                                  int containment = -1,
                                  const SelRange* within = nullptr) {
    if (!ctx) {
        return nullptr;
    }
    const TextHit* best = nullptr;
    float bestScore = 1e9f;
    for (int i = len(ctx->texts) - 1; i >= 0; i--) {
        const TextHit& h = ctx->texts[i];
        if (h.paintLayer < minLayer) {
            continue;
        }
        if ((scope >= 0 && h.scope != scope) ||
            (containment >= 0 && h.containment != containment)) {
            continue;
        }
        if (!TextHitInCell(h, cell)) {
            continue;
        }
        if (within && (h.docOff < within->lo || h.docOff > within->hi)) {
            continue;
        }
        // A run scrolled out of its clip is not under the pointer.
        Bounds target = h.selectionBounds.h > 0 ? h.selectionBounds : h.bounds;
        if (target.Contains({x, y}) && h.contentMask.Contains({x, y})) {
            best = &h;
            nearest = false;
            break;
        }
        if (!nearest) {
            continue;
        }
        float dy = DistToInterval(y, h.bounds.y, h.bounds.Bottom());
        float dx = DistToInterval(x, h.bounds.x, h.bounds.Right());
        float score = dy * 1000.f + dx;
        if (score < bestScore) {
            bestScore = score;
            best = &h;
        }
    }
    if (!best || !best->text.s) {
        return nullptr;
    }
    Point rel = {x - best->bounds.x, y - best->bounds.y};
    if (!nearest && best->selectionBounds.h > 0 &&
        (rel.y < 0 || rel.y > best->bounds.h)) {
        // The native layout still measures offsets in the original glyph box.
        rel.y = best->bounds.h * 0.5f;
    }
    if (nearest) {
        if (rel.x < 0) {
            rel.x = 0;
        }
        if (rel.y < 0) {
            rel.y = 0;
        }
        if (rel.x > best->bounds.w) {
            rel.x = best->bounds.w;
        }
        if (rel.y > best->bounds.h) {
            rel.y = best->bounds.h;
        }
    }
    *outRel = rel;
    return best;
}

// The byte offset inside `h` that `rel` points at, clamped into it.
int TextHitLocal(PaintCtx* ctx, const TextHit* h, Point rel) {
    if (h->inlinePlugin) {
        return rel.x < h->bounds.w * 0.5f ? 0 : len(h->text);
    }
    if (h->highlightedElement) {
        if (TextLayout* layout = ElTextLayout(ctx, h->highlightedElement)) {
            int local = TextLayoutHitPoint(layout, h->text, rel.x, rel.y);
            TextLayoutRelease(layout);
            return ClampI(local, 0, len(h->text));
        }
    }
    int local =
        TextIndexAt(ctx, h->text, h->font, h->maxW > 0 ? h->maxW : h->bounds.w,
                    h->wrap, rel.x, rel.y, h->weight, h->lineH, h->align);
    local = ClampI(local, 0, len(h->text));
    return local;
}

Bounds TextHitCaretBounds(PaintCtx* ctx, const TextHit& hit, int offset,
                          bool trailing) {
    TextLayout* layout =
        hit.highlightedElement
            ? ElTextLayout(ctx, hit.highlightedElement)
            : TextMeasLayout(ctx, hit.text, hit.font,
                             hit.maxW > 0 ? hit.maxW : hit.bounds.w, hit.wrap,
                             hit.weight, hit.lineH, nullptr, nullptr,
                             hit.align);
    float x = 0, y = 0, height = 0;
    bool measured =
        layout && TextLayoutPointAt(layout, hit.text, hit.wrap, offset, &x, &y,
                                    &height, trailing);
    if (layout) TextLayoutRelease(layout);
    if (measured) return {hit.bounds.x + x, hit.bounds.y + y, 0, height};
    float fraction = len(hit.text) ? (float)offset / len(hit.text) : 0;
    return {hit.bounds.x + fraction * hit.bounds.w, hit.bounds.y, 0,
            hit.bounds.h};
}

Point TextHitCaretPoint(PaintCtx* ctx, const TextHit& hit, int offset,
                        bool trailing) {
    Bounds caret = TextHitCaretBounds(ctx, hit, offset, trailing);
    return {caret.x, caret.CenterY()};
}

bool TextTableCellAt(const PaintCtx* ctx, float x, float y, Bounds* out) {
    if (!ctx || !out) {
        return false;
    }
    for (int i = len(ctx->tableCells) - 1; i >= 0; i--) {
        if (ctx->tableCells[i].Contains({x, y})) {
            *out = ctx->tableCells[i];
            return true;
        }
    }
    return false;
}

bool TextPointerOverText(PaintCtx* ctx, float x, float y, int minLayer) {
    if (!ctx) return false;
    Point at = {x, y};
    for (int i = len(ctx->texts) - 1; i >= 0; i--) {
        const TextHit& h = ctx->texts[i];
        if (h.paintLayer < minLayer || !h.text.s || len(h.text) <= 0) continue;
        if (h.contentMask.w > 0 && !h.contentMask.Contains(at)) continue;
        // An inline-flow fragment puts the I-beam on its share of the line,
        // which covers inline code's padding and the taller line around it.
        if (h.cursorBounds.w > 0 && h.cursorBounds.h > 0) {
            if (h.cursorBounds.Contains(at)) return true;
            continue;
        }
        if (!h.bounds.Contains(at)) continue;
        TextLayout* layout =
            h.highlightedElement
                ? ElTextLayout(ctx, h.highlightedElement)
                : TextMeasLayout(ctx, h.text, h.font,
                                 h.maxW > 0 ? h.maxW : h.bounds.w, h.wrap,
                                 h.weight, h.lineH, nullptr, nullptr, h.align);
        if (!layout) continue;
        Bounds stack[32];
        int count = 0;
        Point rel = {x - h.bounds.x, y - h.bounds.y};
        Bounds* rects =
            TextRangeRectsFull(layout, h.text, 0, len(h.text), stack, &count);
        bool on = false;
        for (int r = 0; r < count && !on; r++) on = rects[r].Contains(rel);
        TextLayoutRelease(layout);
        if (on) return true;
    }
    return false;
}

int TextHitOffsetAt(PaintCtx* ctx, float x, float y, bool nearest) {
    return TextHitOffsetIn(ctx, x, y, nearest, -1, nullptr);
}

int TextHitOffsetIn(PaintCtx* ctx, float x, float y, bool nearest, int scope,
                    int* outScope, int minLayer, const Bounds* cell,
                    int containment, int* outContainment) {
    Point rel = {};
    const TextHit* h = TextHitFind(ctx, x, y, nearest, &rel, scope, minLayer,
                                   cell, containment);
    if (!h) {
        return -1;
    }
    if (outScope) {
        *outScope = h->scope;
    }
    if (outContainment) *outContainment = h->containment;
    return h->docOff + TextHitLocal(ctx, h, rel);
}

int TextHitOffsetWithin(PaintCtx* ctx, Point at, SelRange within) {
    Point rel = {};
    const TextHit* h =
        TextHitFind(ctx, at.x, at.y, true, &rel, -1, 0, nullptr, -1, &within);
    return h ? h->docOff + TextHitLocal(ctx, h, rel) : -1;
}

// A double or triple click beside a line, or just above or below it, still
// belongs to that line. A press far from every run does not.
static bool TextHitNearPress(const TextHit& h, float x, float y) {
    Point point = {x, y};
    if (h.paragraph && h.paragraph->Bounds().Contains(point) &&
        h.contentMask.Contains(point)) {
        return true;
    }
    Bounds box = h.selectionBounds.h > 0 ? h.selectionBounds : h.bounds;
    float pad = box.h > 12.f ? box.h : 12.f;
    if (y < box.y - pad || y > box.Bottom() + pad) return false;
    if (h.contentMask.w > 0 && h.contentMask.h > 0) {
        return h.contentMask.Contains(point);
    }
    return true;
}

bool TextMultiClickRange(PaintCtx* ctx, float x, float y, int clickCount,
                         int* outA, int* outB) {
    return TextMultiClickRangeIn(ctx, x, y, clickCount, -1, outA, outB,
                                 nullptr);
}

bool TextMultiClickRangeIn(PaintCtx* ctx, float x, float y, int clickCount,
                           int scope, int* outA, int* outB, int* outScope,
                           Point* paragraphEnds, int containment) {
    if (clickCount < 2) {
        return false;
    }
    Point rel = {};
    bool beside = false;
    const TextHit* h =
        TextHitFind(ctx, x, y, false, &rel, scope, 0, nullptr, containment);
    if (!h) {
        // Past a line's end, in padding, or between paragraphs: the nearest
        // run, as a browser selects.
        const TextHit* nearest =
            TextHitFind(ctx, x, y, true, &rel, scope, 0, nullptr, containment);
        if (nearest && TextHitNearPress(*nearest, x, y)) {
            h = nearest;
            beside = true;
        }
    }
    if (!h) {
        return false;
    }
    if (clickCount >= 3 && h->paragraph) {
        // The line between hard breaks, across the rows it wraps to. A
        // paragraph with no hard break is one line, so this is all of it.
        const El* line = h->hardLine;
        const TextHit* first = h;
        const TextHit* last = h;
        for (const TextHit& run : ctx->texts) {
            if (run.paragraph != h->paragraph || run.scope != h->scope ||
                run.containment != h->containment) {
                continue;
            }
            if (line && run.hardLine != line) {
                continue;
            }
            if (run.docOff < first->docOff) first = &run;
            if (run.docOff >= last->docOff) last = &run;
        }
        if (outScope) *outScope = h->scope;
        *outA = first->docOff;
        *outB = last->docOff + (last->atom ? 1 : len(last->text));
        if (paragraphEnds) {
            paragraphEnds[0] = {first->bounds.x, first->bounds.CenterY()};
            paragraphEnds[1] = {last->bounds.Right(), last->bounds.CenterY()};
        }
        return *outB > *outA;
    }
    if (h->inlinePlugin) {
        if (outScope) *outScope = h->scope;
        *outA = h->docOff;
        *outB = h->docOff + len(h->text);
        return *outB > *outA;
    }
    int local = 0;
    TextLayout* layout =
        h->highlightedElement
            ? ElTextLayout(ctx, h->highlightedElement)
            : TextMeasLayout(ctx, h->text, h->font,
                             h->maxW > 0 ? h->maxW : h->bounds.w, h->wrap,
                             h->weight, h->lineH, nullptr, nullptr, h->align);
    if (layout) {
        Bounds stack[32];
        int count = 0;
        Bounds* rects =
            TextRangeRectsFull(layout, h->text, 0, len(h->text), stack, &count);
        bool onText = false;
        for (int i = 0; i < count && !onText; i++) {
            onText = rects[i].Contains(rel);
        }
        local = ClampI(TextLayoutHitPoint(layout, h->text, rel.x, rel.y), 0,
                       len(h->text));
        if (beside || !onText) {
            local = TextOffsetBesideText(h->text, local);
        }
        TextLayoutRelease(layout);
    } else {
        local = TextHitLocal(ctx, h, rel);
        if (beside) local = TextOffsetBesideText(h->text, local);
    }
    int a = 0;
    int b = 0;
    if (clickCount == 2) {
        if (!TextWordRangeAt(h->text, local, &a, &b)) {
            return false;
        }
    } else {
        TextLineRangeAt(h->text, local, &a, &b);
    }
    if (a >= b) {
        return false;
    }
    if (outScope) {
        *outScope = h->scope;
    }
    *outA = h->docOff + a;
    *outB = h->docOff + b;
    return true;
}

int CopyTextHits(PaintCtx* ctx, int a, int b, char* out, int cap) {
    return CopyTextHitsIn(ctx, a, b, -1, out, cap);
}

// The copier's output cursor. Every piece goes through Put, so the cap is
// shared by fixed-buffer callers and the growing clipboard writer.
struct CopyOut {
    char* buf = nullptr;
    int cap = 0;
    int n = 0;
    StrBuilder* grow = nullptr;
    bool failed = false;

    bool Full() const { return failed || (!grow && n >= cap - 1); }

    void TrimNewlines() {
        while (n > 0 && buf[n - 1] == '\n') {
            n--;
            if (grow) grow->RemoveLast();
        }
    }
};

static void CopyPut(CopyOut* o, Str s) {
    if (len(s) <= 0 || !s.s) {
        return;
    }
    if (o->grow) {
        if (o->failed || len(s) > INT_MAX - 1 - o->n || !o->grow->Append(s)) {
            o->failed = true;
        } else {
            o->buf = o->grow->els;
            o->n = len(*o->grow);
        }
        return;
    }
    int take = std::min(len(s), o->cap - 1 - o->n);
    if (take <= 0) {
        return;
    }
    memcpy(o->buf + o->n, s.s, (size_t)take);
    o->n += take;
}

// The block of `to`'s innermost quote that `from` is in as well, when the two
// are in different blocks of it.
static const SelQuoteChild* SelQuoteBreak(const SelBlock* from,
                                          const SelBlock* to) {
    for (const SelQuoteChild* q = to->quote; q; q = q->outer) {
        for (const SelQuoteChild* p = from->quote; p; p = p->outer) {
            if (p->quote == q->quote) return p == q ? nullptr : q;
        }
    }
    return nullptr;
}

// table_selected_source writes `\|` for a pipe that belongs to the cell.
// The painted text still holds the bare pipe; the escape is only for the
// Markdown row a multi-cell copy reconstructs.
static Str EscapeTableCellPipes(Str s) {
    int pipes = 0;
    for (int i = 0; i < len(s); i++) {
        pipes += s.s[i] == '|' ? 1 : 0;
    }
    if (pipes == 0 || !s.s) {
        return s;
    }
    char* buf = (char*)Alloc(GetTempArena(), len(s) + pipes + 1);
    if (!buf) {
        return s;
    }
    int at = 0;
    for (int i = 0; i < len(s); i++) {
        if (s.s[i] == '|') {
            buf[at++] = '\\';
        }
        buf[at++] = s.s[i];
    }
    buf[at] = 0;
    return Str(buf, at);
}

// The same, with every newline inside `s` followed by `linePre` — the `> ` a
// blockquote puts on each of its lines, applied to a run that carries its own
// line breaks (an unhighlighted code block is one such run).
static void CopyPutLines(CopyOut* o, Str s, Str linePre) {
    if (len(linePre) <= 0) {
        CopyPut(o, s);
        return;
    }
    int at = 0;
    for (int i = 0; i < len(s); i++) {
        if (s.s[i] != '\n') {
            continue;
        }
        CopyPut(o, Str(s.s + at, i + 1 - at));
        CopyPut(o, linePre);
        at = i + 1;
    }
    CopyPut(o, Str(s.s + at, len(s) - at));
}

// Whether the selection has run into the inline image registered at `i`.
//
// node.rs walks a paragraph as the runs *between* its images and emits an
// image when the selection runs into it: the run before it was selected and
// selected to its end (`selected.emitted && selected.at_end`), and the run
// after it is selected from its beginning — `at_start` is what flushes the
// images the walk has queued. A paragraph that begins or ends with an image
// has no run on that side, and that counts as reaching it: a drag that stops
// at the last word before a trailing picture still takes the picture, and so
// does selecting the sentence after a leading one.
//
// The run before ends one byte before the image's own place in the document
// order, and the run after starts one past it — the gap of one the
// registration leaves between runs.
static bool TextHitOwnerMatches(const TextHit& hit, EntityId owner) {
    return !owner.IsValid() || hit.owner == owner;
}

// inline.rs point_in_text_selection, with the block standing in for one
// character as wide as the box and as tall as it.
static bool PointInTextSelection(Point pos, float charWidth, Point start,
                                 Point end, float lineHeight) {
    auto inLine = [&](Point p) {
        return p.y >= pos.y && p.y < pos.y + lineHeight;
    };
    float top = start.y < end.y ? start.y : end.y;
    float bottom = start.y > end.y ? start.y : end.y;
    float x = pos.x + charWidth * 0.5f;
    if (pos.y + lineHeight <= top || pos.y > bottom) {
        return false;
    }
    if (inLine(start) && inLine(end)) {
        float left = start.x < end.x ? start.x : end.x;
        float right = start.x > end.x ? start.x : end.x;
        return x >= left && x <= right;
    }
    Point topPoint = start.y < end.y ? start : end;
    Point bottomPoint = start.y < end.y ? end : start;
    if (inLine(topPoint)) {
        return x >= topPoint.x;
    }
    if (inLine(bottomPoint)) {
        return x <= bottomPoint.x;
    }
    return true;
}

static bool BoundsContain(Bounds b, Point p) {
    return p.x >= b.x && p.x < b.x + b.w && p.y >= b.y && p.y < b.y + b.h;
}

bool CustomBlockIsSelected(Bounds bounds, Point start, Point end) {
    // A block is atomic. The selection takes it once a gesture crosses an
    // edge, and never when both endpoints stay inside. A click on a card
    // often travels a few pixels, and that must not paint the block.
    if (start.x == end.x && start.y == end.y) {
        return false;
    }
    if (bounds.w <= 0 || bounds.h <= 0) {
        return false;
    }
    bool startInside = BoundsContain(bounds, start);
    bool endInside = BoundsContain(bounds, end);
    if (startInside && endInside) {
        return false;
    }
    return startInside || endInside ||
           PointInTextSelection({bounds.x, bounds.y}, bounds.w, start, end,
                                bounds.h);
}

static bool BlockPluginHitSelected(const PaintCtx* ctx, const TextHit& t, int a,
                                   int b) {
    if (!t.blockPlugin || a == b) {
        return false;
    }
    if (ctx && ctx->selRanges) {
        int lo = 0;
        int hi = 0;
        return TextHitSelected(ctx, a, b, t.docOff, 1, &lo, &hi);
    }
    if (ctx && ctx->selPoints) {
        return CustomBlockIsSelected(t.bounds, {ctx->selX0, ctx->selY0},
                                     {ctx->selX1, ctx->selY1});
    }
    return a <= t.docOff && b > t.docOff;
}

static bool AtomReached(const PaintCtx* ctx, int i, int a, int b,
                        EntityId owner) {
    const TextHit& t = ctx->texts[i];
    const SelBlock* blk = t.src ? t.src->block : nullptr;
    const TextHit* prev = i > 0 ? &ctx->texts[i - 1] : nullptr;
    const TextHit* next =
        i + 1 < len(ctx->texts) ? &ctx->texts[i + 1] : nullptr;
    if (prev && (!TextHitOwnerMatches(*prev, owner) ||
                 prev->containment != t.containment))
        prev = nullptr;
    if (next && (!TextHitOwnerMatches(*next, owner) ||
                 next->containment != t.containment))
        next = nullptr;
    // Only a run of the same block is a run of this paragraph.
    if (prev && (!prev->src || prev->src->block != blk)) {
        prev = nullptr;
    }
    if (next && (!next->src || next->src->block != blk)) {
        next = nullptr;
    }
    int pos = t.docOff;
    if (!prev && !next) {
        // A paragraph that is nothing but the picture. Rust emits nothing for
        // it — the paragraph's own `source` is empty — and it is the document
        // walk that takes it when the blocks either side are selected. Here
        // that is the selection having run past the place it sits in.
        return a <= pos && b > pos;
    }
    if (!prev) {
        // Nothing before it to reach it from, so what says the selection got
        // there is the run after: selected, and from its beginning.
        return a <= next->docOff && b > next->docOff;
    }
    // The run before it, selected and to its end. A selection that starts
    // after the picture fails this, which is Rust dropping the queued image
    // when the run it flushes against is not selected at_start.
    return a < pos - 1 && b >= pos - 1;
}

// SelectionFormat::SourceAcrossStyles. One style is one block and one mark
// group, and no inline object: that copies as the rendered text. A second
// block, a second mark group, or an object copies as source. A block that
// never painted is not in this list; source copy is the non-scrollable path,
// where every block the selection covers has painted.
bool TextHitsUseSourceAcrossStyles(const PaintCtx* ctx, int a, int b, int scope,
                                   EntityId owner, int containment) {
    const SelSource* grp = nullptr;
    bool saw = false;
    auto anotherGroup = [&](const SelSource* mark) {
        bool different = saw && mark != grp;
        saw = true;
        grp = mark;
        return different;
    };
    for (int i = 0; i < len(ctx->texts); i++) {
        const TextHit& t = ctx->texts[i];
        if ((scope >= 0 && t.scope != scope) ||
            (containment >= 0 && t.containment != containment) ||
            !TextHitOwnerMatches(t, owner)) {
            continue;
        }
        if (t.blockPlugin) {
            if (BlockPluginHitSelected(ctx, t, a, b)) return true;
            continue;
        }
        if (t.atom && t.src && AtomReached(ctx, i, a, b, owner)) return true;
        int lo = std::max(0, a - t.docOff);
        int hi = std::min(len(t.text), b - t.docOff);
        if (lo >= hi || !t.text.s) continue;
        if (t.inlinePlugin) return true;
        if (t.map && t.map->spans) {
            for (int j = 0; j < t.map->spanCount; j++) {
                const SelSourceSpan& span = t.map->spans[j];
                if (lo < span.end && hi > span.start &&
                    anotherGroup(span.source)) {
                    return true;
                }
            }
        } else if (anotherGroup(t.src)) {
            return true;
        }
    }
    return false;
}

static bool MarkLayerOn(const MarkLayerPiece& p, int layer) {
    switch (layer) {
        case 0:
            return (p.marks & MdLink) != 0;
        case 1:
            return (p.marks & MdHighlight) != 0;
        case 2:
            return (p.marks & MdUnderline) != 0;
        case 3:
            return p.script != 0;
        case 4:
            return (p.marks & MdDel) != 0;
        case 5:
            return (p.marks & MdBold) != 0;
        case 6:
            return (p.marks & MdItalic) != 0;
        case 7:
            return (p.marks & MdCode) != 0;
        default:
            return false;
    }
}

static bool MarkLayerSame(const MarkLayerPiece& first, const MarkLayerPiece& p,
                          int layer) {
    if (!MarkLayerOn(p, layer)) {
        return false;
    }
    if (layer == 0 &&
        (!StrEq(first.href, p.href) || !StrEq(first.linkTitle, p.linkTitle))) {
        return false;
    }
    if (layer == 3 && first.script != p.script) {
        return false;
    }
    return true;
}

static void MarkLayerClear(MarkLayerPiece* p, int layer) {
    switch (layer) {
        case 0:
            p->marks = (uint8_t)(p->marks & ~MdLink);
            break;
        case 1:
            p->marks = (uint8_t)(p->marks & ~MdHighlight);
            break;
        case 2:
            p->marks = (uint8_t)(p->marks & ~MdUnderline);
            break;
        case 3:
            p->script = 0;
            break;
        case 4:
            p->marks = (uint8_t)(p->marks & ~MdDel);
            break;
        case 5:
            p->marks = (uint8_t)(p->marks & ~MdBold);
            break;
        case 6:
            p->marks = (uint8_t)(p->marks & ~MdItalic);
            break;
        case 7:
            p->marks = (uint8_t)(p->marks & ~MdCode);
            break;
        default:
            break;
    }
}

int LongestBacktickRun(Str code) {
    int longest = 0;
    int run = 0;
    for (int i = 0; i < len(code); i++) {
        run = code.s[i] == '`' ? run + 1 : 0;
        longest = std::max(longest, run);
    }
    return longest;
}

void AppendCodeSpan(StrBuilder* out, Str code) {
    int ticks = LongestBacktickRun(code) + 1;
    bool pad =
        len(code) > 0 && (code.s[0] == '`' || code.s[len(code) - 1] == '`');
    for (int i = 0; i < ticks; i++) out->AppendChar('`');
    if (pad) out->AppendChar(' ');
    out->Append(code);
    if (pad) out->AppendChar(' ');
    for (int i = 0; i < ticks; i++) out->AppendChar('`');
}

static void MarkLayerWrap(StrBuilder* out, Str inner, int layer, uint8_t script,
                          Str href, Str linkTitle) {
    if (len(inner) <= 0) {
        return;
    }
    switch (layer) {
        case 7:
            AppendCodeSpan(out, inner);
            break;
        case 6:
            out->AppendChar('*');
            out->Append(inner);
            out->AppendChar('*');
            break;
        case 5:
            out->Append(StrL("**"));
            out->Append(inner);
            out->Append(StrL("**"));
            break;
        case 4:
            out->Append(StrL("~~"));
            out->Append(inner);
            out->Append(StrL("~~"));
            break;
        case 3:
            out->Append(script == 2 ? StrL("<sub>") : StrL("<sup>"));
            out->Append(inner);
            out->Append(script == 2 ? StrL("</sub>") : StrL("</sup>"));
            break;
        case 2:
            out->Append(StrL("<u>"));
            out->Append(inner);
            out->Append(StrL("</u>"));
            break;
        case 1:
            out->Append(StrL("=="));
            out->Append(inner);
            out->Append(StrL("=="));
            break;
        case 0:
            out->AppendChar('[');
            out->Append(inner);
            out->Append(StrL("]("));
            out->Append(href);
            if (len(linkTitle) > 0) {
                out->Append(StrL(" \""));
                out->Append(linkTitle);
                out->AppendChar('"');
            }
            out->AppendChar(')');
            break;
        default:
            out->Append(inner);
            break;
    }
}

static void WriteMarkLayers(StrBuilder* out, MarkLayerPiece* pieces, int n) {
    int offset = 0;
    while (offset < n) {
        int best = -1;
        int bestCount = 0;
        for (int layer = 0; layer < 8; layer++) {
            if (!MarkLayerOn(pieces[offset], layer)) {
                continue;
            }
            int count = 0;
            while (
                offset + count < n &&
                MarkLayerSame(pieces[offset], pieces[offset + count], layer)) {
                count++;
            }
            if (count > bestCount) {
                bestCount = count;
                best = layer;
            }
        }
        if (best < 0) {
            out->Append(pieces[offset].text);
            offset++;
            continue;
        }
        uint8_t script = pieces[offset].script;
        Str href = pieces[offset].href;
        Str title = pieces[offset].linkTitle;
        for (int i = 0; i < bestCount; i++) {
            MarkLayerClear(&pieces[offset + i], best);
        }
        StrBuilder inner(out->a);
        WriteMarkLayers(&inner, pieces + offset, bestCount);
        MarkLayerWrap(out, inner.TakeStr(), best, script, href, title);
        offset += bestCount;
    }
}

Str MarkLayersSource(Arena* a, MarkLayerPiece* pieces, int n) {
    if (n <= 0) {
        return {};
    }
    StrBuilder out(a);
    WriteMarkLayers(&out, pieces, n);
    return out.TakeStr();
}

bool TextHitSelected(const PaintCtx* ctx, int a, int b, int docOff, int size,
                     int* lo, int* hi) {
    *lo = std::max(a, docOff);
    *hi = std::min(b, docOff + size);
    const Vec<SelRange>* ranges = ctx->selRanges;
    if (!ranges) return *lo < *hi;
    // An end of the selection may be anywhere in the text it is in, and the
    // ranges say which side of it is selected.
    if (a <= std::min(ctx->selA, ctx->selB)) *lo = docOff;
    if (b >= std::max(ctx->selA, ctx->selB)) *hi = docOff + size;
    int first = 0;
    int last = len(*ranges);
    while (first < last) {
        int mid = first + (last - first) / 2;
        if ((*ranges)[mid].hi <= *lo)
            first = mid + 1;
        else
            last = mid;
    }
    if (first == len(*ranges)) {
        *hi = *lo;
        return false;
    }
    *lo = std::max(*lo, (*ranges)[first].lo);
    *hi = std::min(*hi, (*ranges)[first].hi);
    return *lo < *hi;
}

static int CopyTextHitsFiltered(PaintCtx* ctx, int a, int b, int scope,
                                EntityId owner, char* out, int cap,
                                SelectionFormat fmt, const Bounds* cell,
                                int containment, StrBuilder* grow = nullptr) {
    if (!grow && (!out || cap <= 0)) {
        return 0;
    }
    if (grow)
        grow->Reset();
    else
        out[0] = 0;
    if (!ctx || a < 0 || b < 0 || a == b) {
        return 0;
    }
    if (a > b) {
        int t = a;
        a = b;
        b = t;
    }
    // SelectableText::DocumentOrder. Every run in the range named an order,
    // and none is a styled TextView run, so the copy is those slices in
    // reading order. A paint-order range stays on the walk below.
    if (fmt == SelectionFormat::Plain && !cell && !owner.IsValid()) {
        int idx[64];
        int n = 0;
        bool named = false;
        bool plain = true;
        for (int i = 0; i < len(ctx->texts); i++) {
            const TextHit& t = ctx->texts[i];
            if ((scope >= 0 && t.scope != scope) ||
                (containment >= 0 && t.containment != containment)) {
                continue;
            }
            int plen = t.atom ? 1 : len(t.text);
            if (t.docOff >= b || t.docOff + plen <= a) continue;
            if (!t.explicitDocumentOrder || t.src || t.map || t.join ||
                t.atom || t.blockPlugin || t.inlinePlugin || !t.text.s ||
                n >= 64) {
                plain = false;
                break;
            }
            named = true;
            idx[n++] = i;
        }
        if (named && plain) {
            for (int i = 1; i < n; i++) {
                int v = idx[i];
                int j = i;
                while (j > 0) {
                    const TextHit& prev = ctx->texts[idx[j - 1]];
                    const TextHit& cur = ctx->texts[v];
                    bool before = cur.documentOrder < prev.documentOrder ||
                                  (cur.documentOrder == prev.documentOrder &&
                                   v < idx[j - 1]);
                    if (!before) break;
                    idx[j] = idx[j - 1];
                    j--;
                }
                idx[j] = v;
            }
            CopyOut o = {out, cap, 0, grow};
            bool any = false;
            for (int k = 0; k < n && !o.Full(); k++) {
                const TextHit& t = ctx->texts[idx[k]];
                int lo = a > t.docOff ? a : t.docOff;
                int hi =
                    b < t.docOff + len(t.text) ? b : t.docOff + len(t.text);
                if (lo >= hi) continue;
                if (any) CopyPut(&o, StrL("\n"));
                CopyPut(&o, Str(t.text.s + (lo - t.docOff), hi - lo));
                any = true;
            }
            if (o.failed) {
                if (grow) grow->Reset();
                return 0;
            }
            if (!grow) out[o.n] = 0;
            return o.n;
        }
    }
    if (fmt == SelectionFormat::SourceAcrossStyles) {
        fmt =
            TextHitsUseSourceAcrossStyles(ctx, a, b, scope, owner, containment)
                ? SelectionFormat::Source
                : SelectionFormat::Plain;
    }
    bool src = fmt == SelectionFormat::Source;
    CopyOut o = {out, cap, 0, grow};
    // The block the selection is inside right now, so entering and leaving
    // one can emit its fences, and the mark group whose closing affix is
    // still owed. Both null until the first run that names one.
    const SelBlock* blk = nullptr;
    const SelSource* grp = nullptr;
    bool any = false;
    // Whether the selection has run through the gap between two registered
    // runs and so owes a separator. Reading the gap rather than "has anything
    // been emitted yet" is what keeps a drag that ends exactly at the start of
    // the next run reaching into it.
    bool sep = false;
    bool afterSourceBlock = false;
    auto sourceBlockBreak = [&]() {
        o.TrimNewlines();
        CopyPut(&o, StrL("\n\n"));
    };
    auto emit = [&](Str piece, const SelSource* s, bool join) {
        if (afterSourceBlock) {
            sourceBlockBreak();
            afterSourceBlock = false;
            sep = false;
        }
        // A selection confined to one table cell only copies that cell's
        // source. The pipes and the delimiter row stay on the block.
        const SelBlock* want = (cell || !s) ? nullptr : s->block;
        if (!(src && s && s == grp && join)) {
            if (src && grp) {
                CopyPut(&o, grp->post);
                grp = nullptr;
            }
            if (want != blk) {
                if (src && blk) CopyPut(&o, blk->post);
                bool blockBreak = sep;
                if (sep) {
                    bool cont = want && want->join;
                    CopyPut(&o,
                            cont ? (src ? Str{} : Str(" ", 1)) : Str("\n", 1));
                    sep = false;
                }
                if (src && want && blk && blockBreak) {
                    if (const SelQuoteChild* q = SelQuoteBreak(blk, want)) {
                        CopyPut(&o, q->blank);
                        CopyPut(&o, Str("\n", 1));
                    }
                }
                if (src && want) {
                    Str prevSurface = blk ? blk->surfacePre : Str{};
                    if (len(want->surfacePre) > 0 &&
                        (want->surfacePre.s != prevSurface.s ||
                         len(want->surfacePre) != len(prevSurface))) {
                        CopyPut(&o, want->surfacePre);
                    }
                    CopyPut(&o, want->pre);
                }
                blk = want;
            } else if (!join && sep) {
                CopyPut(&o, Str("\n", 1));
                if (src && blk) CopyPut(&o, blk->linePre);
                sep = false;
            }
            if (src && s) {
                CopyPut(&o, s->pre);
                grp = s;
            }
        }
        Str written = piece;
        if (src && !cell && blk && blk->tableCell) {
            written = EscapeTableCellPipes(piece);
        }
        CopyPutLines(&o, written, (src && blk) ? blk->linePre : Str{});
        any = true;
    };
    Vec<MarkLayerPiece> markPieces;
    const SelBlock* markBlock = nullptr;
    bool markJoin = false;
    // `sep` is the gap before the next run. A layered run is held until the
    // following run decides whether it continues the same marks, so the gap
    // that belonged in front of the held run has to be remembered separately
    // from the gap the loop records after it.
    bool markSep = false;
    auto flushMarks = [&]() {
        if (len(markPieces) == 0) {
            return;
        }
        Str built =
            MarkLayersSource(GetTempArena(), markPieces.els, len(markPieces));
        bool after = sep;
        sep = markSep;
        SelSource shell = {};
        shell.block = markBlock;
        emit(built, &shell, markJoin);
        if (grp == &shell) {
            grp = nullptr;
        }
        sep = after;
        markPieces.len = 0;
    };
    auto emitOrLayer = [&](Str piece, const SelSource* s, bool join) {
        if (src && s && s->layered && len(piece) > 0) {
            if (len(markPieces) > 0 && (!join || s->block != markBlock)) {
                flushMarks();
            }
            if (len(markPieces) == 0) {
                markBlock = s->block;
                markJoin = join;
                markSep = sep;
                sep = false;
            }
            MarkLayerPiece lp;
            lp.text = piece;
            lp.marks = s->marks;
            lp.script = s->script;
            lp.href = s->href;
            lp.linkTitle = s->linkTitle;
            VecAppend(markPieces, lp);
            return;
        }
        flushMarks();
        emit(piece, s, join);
    };
    auto emitSourceBlock = [&](Str piece) {
        flushMarks();
        int end = len(piece);
        while (end > 0 && piece.s[end - 1] == '\n') end--;
        if (!end) return;
        if (grp) CopyPut(&o, grp->post);
        if (blk) CopyPut(&o, blk->post);
        grp = nullptr;
        blk = nullptr;
        if (any) sourceBlockBreak();
        CopyPut(&o, Str(piece.s, end));
        any = true;
        afterSourceBlock = true;
        sep = false;
    };
    int blockIx = 0;
    for (int i = 0; i < len(ctx->texts) && !o.Full(); i++) {
        while (src && !cell && blockIx < len(ctx->selectionSourceBlocks)) {
            const auto& block = ctx->selectionSourceBlocks[blockIx];
            if (block.firstHit > i) break;
            blockIx++;
            int blockLo = 0;
            int blockHi = 0;
            if (ctx->selRanges &&
                (!TextHitSelected(ctx, a, b, block.start,
                                  block.end - block.start, &blockLo,
                                  &blockHi) ||
                 blockLo > block.start || blockHi < block.end - 1))
                continue;
            if (!block.source.s || block.firstHit != i || block.start <= a ||
                block.end >= b || (scope >= 0 && block.scope != scope) ||
                (containment >= 0 && block.containment != containment) ||
                (owner.IsValid() && block.owner != owner)) {
                continue;
            }
            emitSourceBlock(block.source);
            i = block.endHit;
        }
        if (i >= len(ctx->texts) || o.Full()) break;
        const TextHit& t = ctx->texts[i];
        if ((scope >= 0 && t.scope != scope) ||
            (containment >= 0 && t.containment != containment) ||
            !TextHitOwnerMatches(t, owner) || !TextHitInCell(t, cell)) {
            continue;
        }
        if (t.blockPlugin) {
            if (!BlockPluginHitSelected(ctx, t, a, b)) {
                continue;
            }
            Str piece = src && t.src ? t.src->pre : t.text;
            if (src) {
                emitSourceBlock(piece);
                continue;
            }
            if (!len(piece)) continue;
            if (any && o.n > 0 && o.buf[o.n - 1] != '\n')
                CopyPut(&o, StrL("\n"));
            CopyPut(&o, piece);
            if (piece.s[len(piece) - 1] != '\n') {
                CopyPut(&o, StrL("\n"));
            }
            any = true;
            sep = false;
            continue;
        }
        int pos = t.docOff;
        int plen = len(t.text);
        int lo = 0;
        int hi = 0;
        bool selected = TextHitSelected(ctx, a, b, pos, plen, &lo, &hi);
        int gap = pos + plen;
        // A blank press below a run anchors at its last caret. The first
        // copied character then belongs to the next intersected run.
        bool followsText =
            ctx->selAnchorFollowsText && std::min(ctx->selA, ctx->selB) == a;
        bool spansGap = i + 1 < len(ctx->texts) && b > gap &&
                        (a < gap || (a == gap && !followsText));
        // Each text beside the drag stands on lines of its own.
        if (ctx->selRanges) spansGap = any || selected;
        // An inline image: no text to slice, so what says the selection has
        // reached it is the runs either side of it (AtomReached above). It
        // carries its whole `![alt](url)` in the group's `pre`, which the
        // block walk below emits; the piece of text after it is empty. Plain
        // skips it: `Paragraph::text` lays the children's text end to end and
        // an image child has none.
        bool atom = t.atom && src && t.src && AtomReached(ctx, i, a, b, owner);
        if (atom && ctx->selRanges)
            atom = TextHitSelected(ctx, a, b, pos, 1, &lo, &hi);
        if ((lo >= hi || !t.text.s) && !atom) {
            sep = sep || spansGap;
            continue;
        }
        Str piece =
            (lo < hi && t.text.s) ? Str(t.text.s + (lo - pos), hi - lo) : Str{};
        // Which run continues which line is the document's shape and holds in
        // both formats — a paragraph is one `InlineState.text` in Rust
        // however it is copied. Only the affixes are Markdown, and only
        // Source emits them.
        const SelSource* s = t.src;
        if (t.inlinePlugin) {
            piece = src && s && s->inlineSource.s ? s->inlineSource : t.text;
        }
        if (src && t.map && t.map->spans) {
            bool join = t.join;
            for (int j = 0; j < t.map->spanCount && !o.Full(); j++) {
                const SelSourceSpan& span = t.map->spans[j];
                int start = std::max(lo - pos, span.start);
                int end = std::min(hi - pos, span.end);
                if (start >= end) continue;
                emitOrLayer(Str(t.text.s + start, end - start), span.source,
                            join);
                join = true;
            }
        } else {
            emitOrLayer(piece, s, t.join);
        }
        sep = spansGap;
    }
    flushMarks();
    VecReset(markPieces);
    if (src && grp) {
        CopyPut(&o, grp->post);
    }
    if (src && blk) {
        CopyPut(&o, blk->post);
    }
    // A selection that ran past the last run it took text from ends at the
    // line break it reached into.
    if (any && sep && !ctx->selRanges) {
        CopyPut(&o, Str("\n", 1));
    }
    if (cell && fmt == SelectionFormat::Source && any && o.n > 0 &&
        o.buf[o.n - 1] != '\n') {
        CopyPut(&o, Str("\n", 1));
    }
    if (o.failed) {
        grow->Reset();
        return 0;
    }
    if (!grow) out[o.n] = 0;
    return o.n;
}

int CopyTextHitsIn(PaintCtx* ctx, int a, int b, int scope, char* out, int cap,
                   SelectionFormat fmt, const Bounds* cell, int containment) {
    return CopyTextHitsFiltered(ctx, a, b, scope, {}, out, cap, fmt, cell,
                                containment);
}

int CopyTextHitsIn(PaintCtx* ctx, int a, int b, int scope, StrBuilder* out,
                   SelectionFormat fmt, const Bounds* cell, int containment) {
    return CopyTextHitsFiltered(ctx, a, b, scope, {}, nullptr, 0, fmt, cell,
                                containment, out);
}

int CopyTextHitsInEntity(PaintCtx* ctx, int a, int b, int scope, EntityId owner,
                         char* out, int cap, SelectionFormat fmt,
                         const Bounds* cell, int containment,
                         StrBuilder* builder) {
    return CopyTextHitsFiltered(ctx, a, b, scope, owner, out, cap, fmt, cell,
                                containment, builder);
}

// A trap is a property of the container, the way Rust hangs it off the one
// focus handle the dialog tracks, so it reaches every focusable below it. The
// resolved id is written back onto the element: the focus ring paints from it,
// and nothing else has the tree to work it out again.
static void CollectFocus(El* e, Window* win, int trap, Listener increment,
                         Listener decrement, Func0 incrementDirect,
                         Func0 decrementDirect, int depth, const int* tabPath,
                         int tabPathLen) {
    if (!e || e->style.revealCollapsed) {
        return;
    }
    if (e->style.trapId) {
        trap = e->style.trapId;
    }
    // A tab group pushes its index before the container's own handle, the
    // way GPUI inserts that handle inside with_tab_group. Children then
    // append their own indexes, so a suffix at the default index stays
    // with the field that named the group.
    int path[kFocusTabPathMax];
    int pathLen = tabPathLen;
    if (pathLen > kFocusTabPathMax) {
        pathLen = kFocusTabPathMax;
    }
    for (int i = 0; i < pathLen; i++) {
        path[i] = tabPath[i];
    }
    if (e->style.tabGroup && pathLen < kFocusTabPathMax) {
        path[pathLen++] = e->style.tabIndex;
    }
    // text_selection_scope covers the subtree it wraps, so a selectable run
    // anywhere under a trap is in that trap's TextSelectionScopeId — the
    // scope its TextHit is collected with when the run paints, which this
    // walk comes before.
    if (e->selectable && trap) {
        e->style.trapId = trap;
    }
    if (e->accessibilityIncrement.IsValid()) {
        increment = e->accessibilityIncrement;
    }
    if (e->accessibilityDecrement.IsValid()) {
        decrement = e->accessibilityDecrement;
    }
    if (e->accessibilityIncrementDirect.IsValid()) {
        incrementDirect = e->accessibilityIncrementDirect;
    }
    if (e->accessibilityDecrementDirect.IsValid()) {
        decrementDirect = e->accessibilityDecrementDirect;
    }
    // The context comes before this element's own handlers, so a walk out
    // from here finds the handlers first and then the context they sit in,
    // which is the order Rust reads them.
    int first = len(win->dispatch);
    if (e->style.keyContext) {
        DispatchNode n;
        n.context = e->style.keyContext;
        n.depth = depth;
        VecAppend(win->dispatch, n);
    }
    for (ActionSlot* slot = e->actions; slot; slot = slot->next) {
        DispatchNode n;
        n.action = slot->action;
        n.fn = slot->fn;
        n.depth = depth;
        VecAppend(win->dispatch, n);
    }
    if (e->style.focusId) {
        e->style.trapId = trap;
        FocusRect fr;
        fr.id = e->style.focusId;
        fr.trapId = trap;
        fr.tabIndex = e->style.tabIndex;
        fr.tabPathLen = pathLen;
        for (int i = 0; i < pathLen; i++) {
            fr.tabPath[i] = path[i];
        }
        if (fr.tabPathLen < kFocusTabPathMax) {
            fr.tabPath[fr.tabPathLen++] = e->style.tabIndex;
        }
        fr.tabStop = e->style.tabStop;
        fr.focusOnPress = e->style.focusOnPress;
        if (e->input && e->input->focus.id == e->style.focusId) {
            fr.input = e->input;
        }
        // A marker of its own, so the element has a position inside its own
        // subtree whether or not it declared a context or a handler. Without
        // one, an element that declares neither would share an index with the
        // end of the subtree beside it and pick up that sibling's context.
        DispatchNode marker;
        marker.depth = depth;
        fr.dispatchIx = len(win->dispatch);
        VecAppend(win->dispatch, marker);
        fr.bounds = e->Bounds();
        fr.accessibilityIncrement = increment;
        fr.accessibilityDecrement = decrement;
        fr.accessibilityIncrementDirect = incrementDirect;
        fr.accessibilityDecrementDirect = decrementDirect;
        VecAppend(win->focusEls, fr);
    }
    for (El* c = e->first; c; c = c->next) {
        CollectFocus(c, win, trap, increment, decrement, incrementDirect,
                     decrementDirect, depth + 1, path, pathLen);
    }
    // The subtree is closed: everything from here down was written between
    // `first` and now, so anything focused in it sits inside this span.
    for (int i = first; i < len(win->dispatch); i++) {
        if (win->dispatch[i].subtreeEnd == 0) {
            win->dispatch[i].subtreeEnd = len(win->dispatch);
        }
    }
}

// --- action dispatch ------------------------------------------------------
//
// Rust walks the focused handle's ancestry twice: once up, gathering the key
// contexts a keystroke is matched against, and once down again, offering the
// action to each `on_action` until one keeps it. The tree here is gone by the
// time a key arrives, so `win->dispatch` is that walk recorded in tree order
// with a depth on every node: the ancestors of a node are the ones before it
// with a strictly smaller depth, taken smallest-so-far first.

// cx.on_action's table. Small and fixed: these are the framework's own
// handlers, not an application's, which hangs its own off its elements.
struct AppAction {
    uint32_t action = 0;
    ActionFn fn = nullptr;
};

static const int kMaxAppActions = 32;
static AppAction gAppActions[kMaxAppActions];
static int gNAppActions = 0;

void AppOnAction(uint32_t action, ActionFn fn) {
    if (!action || !fn) {
        return;
    }
    for (int i = 0; i < gNAppActions; i++) {
        if (gAppActions[i].action == action && gAppActions[i].fn == fn) {
            return;
        }
    }
    if (gNAppActions >= kMaxAppActions) {
        return;
    }
    gAppActions[gNAppActions].action = action;
    gAppActions[gNAppActions].fn = fn;
    gNAppActions++;
}

// inspector::init. Rust registers this from `gpui_component::init(cx)`, which
// an application calls once; there is no such call here, so the framework's
// own bindings go in the first time a keystroke looks for one.
static void ToggleInspectorAction(Window* win, ActionEvent*) {
    WindowToggleInspector(win);
}

#ifdef __APPLE__
static void QuitAction(Window* win, ActionEvent*) {
    if (win && win->app) {
        AppQuitAll(win->app);
    }
}
#endif

static void KeymapDefaults() {
    static uint32_t done = 0;
    if (done == KeymapGeneration()) {
        return;
    }
    done = KeymapGeneration();
    uint32_t toggle = ActionOf(StrL("inspector::ToggleInspector"));
#ifdef __APPLE__
    uint32_t quit = ActionOf(StrL("gpui::Quit"));
    KeyBinding bindings[] = {
        {"cmd-alt-i", toggle, nullptr},
        // ⌘Q is the platform Quit chord. Examples that never call set_menus
        // still need it; a menu row that names its own Quit action keeps
        // that binding too, and the last one for the chord wins.
        {"cmd-q", quit, nullptr},
    };
#else
    KeyBinding bindings[] = {
        {"ctrl-shift-i", toggle, nullptr},
    };
#endif
    KeymapBind(bindings, (int)(sizeof(bindings) / sizeof(bindings[0])));
    AppOnAction(toggle, &ToggleInspectorAction);
#ifdef __APPLE__
    AppOnAction(quit, &QuitAction);
#endif
}

// Where in the dispatch list the focused element sits. Nothing focused is
// just after the root's own nodes — the window itself — so a menu action
// with no focused field (⌘Q, Quit) still reaches the root's on_action.
static int DispatchAnchor(Window* win) {
    if (win->focusId) {
        for (int i = 0; i < len(win->focusEls); i++) {
            if (win->focusEls[i].id == win->focusId) {
                return win->focusEls[i].dispatchIx;
            }
        }
    }
    // CollectFocus closes every subtree, so standing at `len` is past every
    // exclusive end and skipped the root too. Depth 0 is the window's own
    // nodes; stand just after them, the way a focused root would.
    int n = len(win->dispatch);
    int i = 0;
    while (i < n && win->dispatch[i].depth == 0) {
        i++;
    }
    return i;
}

// The key contexts stacked over dispatch entry ix, innermost first, into
// contexts (kMaxContextDepth of them at most); returns how many.
static int DispatchContextsOver(Window* win, int ix, uint32_t* contexts) {
    int n = 0;
    for (int i = ix - 1; i >= 0 && n < kMaxContextDepth; i--) {
        if (win->dispatch[i].subtreeEnd <= ix || !win->dispatch[i].context) {
            continue;
        }
        contexts[n++] = win->dispatch[i].context;
    }
    return n;
}

// Whether dispatch entry i is a live handler for action on the path to the
// entry at ix — an ancestor of it whose subtree reaches past ix.
static bool DispatchHandlerOnPath(Window* win, int i, int ix, uint32_t action) {
    return win->dispatch[i].subtreeEnd > ix &&
           win->dispatch[i].action == action && win->dispatch[i].fn.IsValid();
}

static int DispatchAnchorForFocus(Window* win, FocusHandle focus) {
    if (!win || !focus.IsValid()) {
        return -1;
    }
    for (int i = 0; i < len(win->focusEls); i++) {
        if (win->focusEls[i].id == focus.id) {
            return win->focusEls[i].dispatchIx;
        }
    }
    return -1;
}

static bool ActionAvailableOnPath(Window* win, int ix, uint32_t action) {
    for (int i = ix - 1; i >= 0; i--) {
        if (DispatchHandlerOnPath(win, i, ix, action)) {
            return true;
        }
    }
    for (int i = 0; i < gNAppActions; i++) {
        if (gAppActions[i].action == action) {
            return true;
        }
    }
    return false;
}

bool WindowIsActionAvailable(Window* win, uint32_t action) {
    return win && action &&
           ActionAvailableOnPath(win, DispatchAnchor(win), action);
}

bool WindowIsActionAvailableIn(Window* win, uint32_t action,
                               FocusHandle focus) {
    int ix = DispatchAnchorForFocus(win, focus);
    return ix >= 0 && action && ActionAvailableOnPath(win, ix, action);
}

int WindowBindingForActionAtFocus(Window* win, uint32_t action,
                                  FocusHandle focus, KeyChord* out, int cap) {
    if (!win || !focus.IsValid() || !action || !out) {
        return 0;
    }
    int ix = DispatchAnchorForFocus(win, focus);
    if (ix < 0) {
        return 0;
    }
    uint32_t contexts[kMaxContextDepth];
    int nContexts = DispatchContextsOver(win, ix, contexts);
    return KeymapBindingForAction(action, contexts, nContexts, out, cap);
}

// The reserved action a raw key listener is recorded under. No chord resolves
// to it, so the keymap never reaches these; only WindowDispatchKeyEvent does.
static uint32_t KeyDownAction() {
    return ActionOf(StrL("gpui::KeyDown"));
}

// The same, for the release half. GPUI's `on_key_up` walks the same focus
// path; nothing resolves to this action either.
static uint32_t KeyUpAction() {
    return ActionOf(StrL("gpui::KeyUp"));
}

// The capture half of a key down. Outermost first: the Capture phase walks
// the path from the root in.
static uint32_t CaptureKeyDownAction() {
    return ActionOf(StrL("gpui::CaptureKeyDown"));
}

// Runs the key listeners recorded under action on the focus path, innermost
// first (bubble) or outermost first (capture), until one stops propagation.
static bool DispatchKeyChain(Window* win, KeyEvent* ev, uint32_t action,
                             bool capture) {
    int ix = DispatchAnchor(win);
    for (int k = 0; k < ix; k++) {
        int i = capture ? k : ix - 1 - k;
        if (!DispatchHandlerOnPath(win, i, ix, action)) {
            continue;
        }
        ev->propagate = true;
        ListenerCall(win->app, win, win->dispatch[i].fn, ev);
        if (!ev->propagate) {
            return true;
        }
    }
    return false;
}

bool WindowDispatchKeyEvent(Window* win, KeyEvent* ev) {
    if (!win || !ev) {
        return false;
    }
    return DispatchKeyChain(win, ev, KeyDownAction(), false);
}

bool WindowDispatchKeyUpEvent(Window* win, KeyEvent* ev) {
    if (!win || !ev) {
        return false;
    }
    return DispatchKeyChain(win, ev, KeyUpAction(), false);
}

void WindowDispatchModifiersChanged(Window* win,
                                    const ModifiersChangedEvent* ev) {
    if (!win || !ev) {
        return;
    }
    // Window::dispatch_modifiers_changed_event: every listener on the focus
    // path, innermost first. The handlers are copied out first: one of them
    // can rebuild the frame the dispatch entries live in.
    uint32_t action = ActionOf(StrL("gpui::ModifiersChanged"));
    int ix = DispatchAnchor(win);
    const int kMaxHeard = 16;
    Listener heard[kMaxHeard];
    int n = 0;
    for (int k = 0; k < ix && n < kMaxHeard; k++) {
        int i = ix - 1 - k;
        if (DispatchHandlerOnPath(win, i, ix, action)) {
            heard[n++] = win->dispatch[i].fn;
        }
    }
    for (int i = 0; i < n; i++) {
        ModifiersChangedEvent copy = *ev;
        ListenerCall(win->app, win, heard[i], &copy);
    }
}

bool WindowDispatchKeyCaptureEvent(Window* win, KeyEvent* ev) {
    if (!win || !ev) {
        return false;
    }
    return DispatchKeyChain(win, ev, CaptureKeyDownAction(), true);
}

bool WindowRunKeystrokeInterceptors(Window* win, KeystrokeEvent* ev) {
    if (!win || !win->app || !ev) {
        return true;
    }
    // Copy first: a handler may add or drop an interceptor.
    Vec<Listener> heard;
    for (int i = 0; i < len(win->app->keystrokeInterceptors); i++) {
        VecAppend(heard, win->app->keystrokeInterceptors[i]);
    }
    bool stopped = false;
    for (int i = 0; i < len(heard); i++) {
        KeystrokeEvent copy = *ev;
        copy.propagate = true;
        ListenerCall(win->app, win, heard[i], &copy);
        if (!copy.propagate) {
            stopped = true;
        }
    }
    VecReset(heard);
    if (stopped) {
        ev->propagate = false;
    }
    return !stopped;
}

uint32_t WindowInnermostKeyContext(Window* win) {
    if (!win) {
        return 0;
    }
    uint32_t contexts[kMaxContextDepth];
    int n = DispatchContextsOver(win, DispatchAnchor(win), contexts);
    return n > 0 ? contexts[0] : 0;
}

int WindowResolveKeyActions(Window* win, int vk, bool shift, bool ctrl,
                            bool alt, bool platform, bool function,
                            uint32_t* actions, int64_t* args, int max,
                            bool* pending) {
    if (pending) {
        *pending = false;
    }
    if (!win || !vk || !actions || max <= 0) {
        return 0;
    }
    int ix = DispatchAnchor(win);

    // The contexts stacked over the focused element, innermost first; the
    // keymap reads as deep a stack as kMaxContextDepth.
    uint32_t contexts[kMaxContextDepth];
    int nContexts = DispatchContextsOver(win, ix, contexts);

    KeymapDefaults();
    KeyChord chord;
    chord.vk = vk;
    chord.shift = shift;
    chord.ctrl = ctrl;
    chord.alt = alt;
    chord.platform = platform;
    chord.function = function;
    KeyMatchList matched = KeymapMatchAll(chord, contexts, nContexts);
    if (matched.pending) {
        // Half of a sequence. Rust holds the keystroke on the matcher and
        // dispatches nothing; here that is "eaten", so nothing under the
        // keymap sees it either.
        if (pending) {
            *pending = true;
        }
        return 0;
    }
    int n = matched.n < max ? matched.n : max;
    for (int i = 0; i < n; i++) {
        actions[i] = matched.action[i];
        if (args) {
            args[i] = matched.arg[i];
        }
    }
    return n;
}

uint32_t WindowResolveKeyAction(Window* win, int vk, bool shift, bool ctrl,
                                bool alt, bool platform, bool function,
                                int64_t* arg, bool* pending) {
    if (arg) {
        *arg = 0;
    }
    uint32_t action = 0;
    int64_t one = 0;
    if (WindowResolveKeyActions(win, vk, shift, ctrl, alt, platform, function,
                                &action, &one, 1, pending) <= 0) {
        return 0;
    }
    if (arg) {
        *arg = one;
    }
    return action;
}

bool WindowDispatchKeyAction(Window* win, int vk, bool shift, bool ctrl,
                             bool alt, bool platform, bool function) {
    int64_t arg = 0;
    bool pending = false;
    uint32_t action = WindowResolveKeyAction(
        win, vk, shift, ctrl, alt, platform, function, &arg, &pending);
    if (pending) {
        return true;
    }
    if (!action) {
        return false;
    }
    return WindowDispatchAction(win, action, arg);
}

// The handler half on its own: the chain over the focused element, then the
// application's. Rust's `window.dispatch_action(Box::new(Cancel), cx)` — a
// button that runs the same thing the escape key does, without a keystroke to
// resolve first.
static bool WindowDispatchActionFrom(Window* win, int ix, uint32_t action,
                                     int64_t arg, bool tryInput = true) {
    if (tryInput && (action == input::Undo() || action == input::Redo())) {
        InputAction edit =
            action == input::Undo() ? InputAction::Undo : InputAction::Redo;
        for (const FocusRect& focus : win->focusEls) {
            if (focus.dispatchIx != ix || !focus.input) continue;
            if (InputPerform(focus.input, win->app, win, edit, false)) {
                return true;
            }
            break;
        }
    }

    // A handler that propagates lets the search carry on outwards.
    for (int i = ix - 1; i >= 0; i--) {
        if (!DispatchHandlerOnPath(win, i, ix, action)) {
            continue;
        }
        ActionEvent ev;
        ev.action = action;
        ev.arg = arg;
        ListenerCall(win->app, win, win->dispatch[i].fn, &ev);
        if (!ev.propagate) {
            return true;
        }
    }
    // Then the application's own, which is where the framework keeps the
    // handlers that belong to no element.
    for (int i = gNAppActions - 1; i >= 0; i--) {
        if (gAppActions[i].action != action) {
            continue;
        }
        ActionEvent ev;
        ev.action = action;
        ev.arg = arg;
        gAppActions[i].fn(win, &ev);
        if (!ev.propagate) {
            return true;
        }
    }
    // Bound but unhandled. Rust leaves the keystroke to whatever is under the
    // action dispatch, and so does this: the caller carries on.
    return false;
}

bool WindowDispatchAction(Window* win, uint32_t action, int64_t arg) {
    if (!win || !action) {
        return false;
    }
    return WindowDispatchActionFrom(win, DispatchAnchor(win), action, arg);
}

bool WindowDispatchActionAfterInput(Window* win, uint32_t action, int64_t arg) {
    if (!win || !action) return false;
    return WindowDispatchActionFrom(win, DispatchAnchor(win), action, arg,
                                    false);
}

bool WindowDispatchActionAtFocus(Window* win, FocusHandle focus,
                                 uint32_t action, int64_t arg) {
    if (!win || !action) {
        return false;
    }
    int ix = DispatchAnchorForFocus(win, focus);
    if (ix < 0) {
        return WindowDispatchAction(win, action, arg);
    }
    return WindowDispatchActionFrom(win, ix, action, arg);
}

// GlobalElementId, folded. Rust pushes an ElementId per named element and
// compares the whole stack; a hit rect here is one int, so the stack is a
// rolling hash instead — the same FNV-1a `HashClickId` uses, so a name at the
// root hashes to what `HashClickId(name)` always gave it.
//
// An element with no name of its own inherits its parent's, which is what
// GPUI's `with_id` does by pushing nothing for an element that declared no
// ElementId.
static uint32_t IdFold(uint32_t parent, Str name) {
    uint32_t h = parent ? parent : kFnv1aBasis32;
    // The separator is what keeps "ab"+"c" apart from "a"+"bc".
    h = Fnv1a32(h, "/", 1);
    if (name.s) {
        h = Fnv1a32(h, name.s, (size_t)len(name));
    }
    return h;
}

uint32_t IdFoldName(uint32_t parent, Str name) {
    return IdFold(parent, name);
}

static int IdToClick(uint32_t h) {
    int id = (int)(h & 0x3fffffff);
    // Zero is "nothing hovered / nothing focused / no hit".
    return id ? id : 1;
}

static void IdCollect(El* e, uint32_t parent) {
    uint32_t here = parent;
    if (e->id.s && len(e->id) > 0) {
        here = IdFold(parent, e->id);
        if (e->idHasNumber) {
            // Distinguish the numeric component from a suffix in a name.
            here = Fnv1a32(here, "\0", 1);
            here = Fnv1a32(here, &e->numericId, sizeof(e->numericId));
        }
    }
    e->pathId = here;
    if (e->clickFromPath) {
        e->clickId = IdToClick(here);
    }
    // A focus handle is not a hit target: `track_focus` without `.id()` is
    // an element the keyboard can reach and the mouse cannot.
    if (e->style.focusFromPath) {
        e->style.focusId = IdToClick(here);
    }
    if (e->scrollFromPath) {
        e->scrollId = IdToClick(here);
    } else if (e->scrollId == 0 && e->id.s && len(e->id) > 0 &&
               (e->style.overflowY == Overflow::Scroll ||
                e->style.overflowX == Overflow::Scroll)) {
        // A named scroll box has to be findable next frame, or a thumb
        // grab sets scrollDragId to 0 and the move handler treats that as
        // "not dragging". PathId fills clickId and leaves scrollId alone;
        // the highlighter's editor was the one that hit it.
        e->scrollId = IdToClick(here);
    }
    for (El* c = e->first; c; c = c->next) {
        IdCollect(c, here);
    }
}

// GPUI_ID_CHECK=1 reports every id two elements in one frame share. Rust
// cannot have this problem — it compares whole id paths, never a hash of one
// — so it is worth being able to ask whether this tree does. Two elements
// deliberately sharing an id (a tooltip and the trigger it stays open over)
// show up here too; the point is the ones that are a surprise.
static bool IdCheckOn() {
    static int on = -1;
    if (on >= 0) {
        return on != 0;
    }
    const char* env = getenv("GPUI_ID_CHECK");
    on = (env && env[0] && env[0] != '0') ? 1 : 0;
    return on != 0;
}

struct IdSeen {
    int id;
    Str name;
};

// A hit rect is found by `clickId` and a focus rect by `style.focusId`, and
// the two are one space rather than two: a press hands the *hit* id to
// WindowSetFocusId, so an element whose two ids disagree cannot be focused by
// pressing it. Both go in.
static void IdCheckCollect(El* e, Vec<IdSeen>* seen) {
    if (e->clickId > 0) {
        IdSeen s = {e->clickId, e->id};
        VecAppend(*seen, s);
    }
    if (e->style.focusId > 0 && e->style.focusId != e->clickId) {
        IdSeen s = {e->style.focusId, e->id};
        VecAppend(*seen, s);
    }
    for (El* c = e->first; c; c = c->next) {
        IdCheckCollect(c, seen);
    }
}

static void IdCheck(El* root) {
    Vec<IdSeen> seen;
    IdCheckCollect(root, &seen);
    int dups = 0;
    for (int i = 0; i < len(seen); i++) {
        for (int j = i + 1; j < len(seen); j++) {
            if (seen[i].id != seen[j].id) {
                continue;
            }
            dups++;
            Str a = seen[i].name.s ? seen[i].name : StrL("(unnamed)");
            Str b = seen[j].name.s ? seen[j].name : StrL("(unnamed)");
            logf("id-check: %d shared by \"%s\" and \"%s\"", seen[i].id, a, b);
        }
    }
    logf("id-check: %d ids, %d shared", len(seen), dups);
    VecReset(seen);
}

void IdsCollect(El* root) {
    if (!root) {
        return;
    }
    IdCollect(root, 0);
    if (IdCheckOn()) {
        IdCheck(root);
    }
}

void IdsCollectChildren(El* e) {
    if (!e) {
        return;
    }
    for (El* c = e->first; c; c = c->next) {
        IdCollect(c, e->pathId);
    }
}

static SliderState* AccessibilitySlider(El* e) {
    if (!e) {
        return nullptr;
    }
    if (e->slider) {
        return e->slider;
    }
    for (El* child = e->first; child; child = child->next) {
        if (SliderState* slider = AccessibilitySlider(child)) {
            return slider;
        }
    }
    return nullptr;
}

static InputState* AccessibilityInput(El* e) {
    if (!e) {
        return nullptr;
    }
    if (e->input) {
        return e->input;
    }
    for (El* child = e->first; child; child = child->next) {
        if (InputState* input = AccessibilityInput(child)) {
            return input;
        }
    }
    return nullptr;
}

static int AccessibilityVisualFocus(El* e, bool root = true) {
    if (!e || (!root && e->accessibility.role != AccessibilityRole::None)) {
        return 0;
    }
    if (e->style.focusId) {
        return e->style.focusId;
    }
    for (El* child = e->first; child; child = child->next) {
        if (int focus = AccessibilityVisualFocus(child, false)) {
            return focus;
        }
    }
    return 0;
}

static int AccessibilityInputFocus(El* e, InputState* input) {
    if (!e || !input) {
        return 0;
    }
    if (e->input == input && e->style.focusId) {
        return e->style.focusId;
    }
    for (El* child = e->first; child; child = child->next) {
        if (int focus = AccessibilityInputFocus(child, input)) {
            return focus;
        }
    }
    return 0;
}

bool AccessibilityRoleIsTextField(AccessibilityRole role) {
    switch (role) {
        case AccessibilityRole::EditableComboBox:
        case AccessibilityRole::DateInput:
        case AccessibilityRole::DateTimeInput:
        case AccessibilityRole::EmailInput:
        case AccessibilityRole::MultilineTextInput:
        case AccessibilityRole::PasswordInput:
        case AccessibilityRole::PhoneNumberInput:
        case AccessibilityRole::TextInput:
        case AccessibilityRole::UrlInput:
            return true;
        default:
            return false;
    }
}

bool AccessibilityRoleIsSelectionContainer(AccessibilityRole role) {
    switch (role) {
        case AccessibilityRole::ComboBox:
        case AccessibilityRole::EditableComboBox:
        case AccessibilityRole::Grid:
        case AccessibilityRole::ListBox:
        case AccessibilityRole::ListGrid:
        case AccessibilityRole::Menu:
        case AccessibilityRole::MenuBar:
        case AccessibilityRole::MenuListPopup:
        case AccessibilityRole::RadioGroup:
        case AccessibilityRole::TabList:
        case AccessibilityRole::Toolbar:
        case AccessibilityRole::Tree:
        case AccessibilityRole::TreeGrid:
            return true;
        default:
            return false;
    }
}

bool AccessibilityRoleTakesText(AccessibilityRole role) {
    switch (role) {
        case AccessibilityRole::MonthInput:
        case AccessibilityRole::NumberInput:
        case AccessibilityRole::SearchInput:
        case AccessibilityRole::TimeInput:
        case AccessibilityRole::WeekInput:
            return true;
        default:
            return AccessibilityRoleIsTextField(role);
    }
}

static bool AccessibilityRoleCanFocus(AccessibilityRole role) {
    if (AccessibilityRoleIsTextField(role)) {
        return true;
    }
    switch (role) {
        case AccessibilityRole::Button:
        case AccessibilityRole::CheckBox:
        case AccessibilityRole::ComboBox:
        case AccessibilityRole::Link:
        case AccessibilityRole::ListBoxOption:
        case AccessibilityRole::MenuItem:
        case AccessibilityRole::RadioButton:
        case AccessibilityRole::Slider:
        case AccessibilityRole::SpinButton:
        case AccessibilityRole::Switch:
        case AccessibilityRole::Tab:
            return true;
        default:
            return false;
    }
}

// AccessKit derives an accessible name from text descendants when a node has
// no explicit aria label. Keep the same useful default, but stop at another
// semantic node: its text names that child, not its parent. All text runs are
// joined in document order rather than silently taking only the first one.
static int AccessibilityTextSize(El* e, int* pieces, bool root = true) {
    if (!e || !pieces || *pieces < 0) {
        return 0;
    }
    if (!root && e->accessibility.role != AccessibilityRole::None) {
        return 0;
    }
    if (e->text.s && len(e->text) > 0) {
        (*pieces)++;
        return len(e->text);
    }
    int size = 0;
    for (El* child = e->first; child; child = child->next) {
        int n = AccessibilityTextSize(child, pieces, false);
        if (n > 0) {
            if (size > INT_MAX - n) {
                *pieces = -1;
                return 0;
            }
            size += n;
        }
    }
    return size;
}

static void AccessibilityTextWrite(El* e, char* out, int* at, bool* wrote,
                                   bool root = true) {
    if (!e || (!root && e->accessibility.role != AccessibilityRole::None)) {
        return;
    }
    if (e->text.s && len(e->text) > 0) {
        if (*wrote) {
            out[(*at)++] = ' ';
        }
        memcpy(out + *at, e->text.s, (size_t)len(e->text));
        *at += len(e->text);
        *wrote = true;
        return;
    }
    for (El* child = e->first; child; child = child->next) {
        AccessibilityTextWrite(child, out, at, wrote, false);
    }
}

static Str AccessibilityText(El* e) {
    int pieces = 0;
    int textSize = AccessibilityTextSize(e, &pieces);
    if (!e || !e->arena || textSize <= 0 || pieces <= 0 ||
        textSize > INT_MAX - (pieces - 1)) {
        return {};
    }
    int size = textSize + pieces - 1;
    char* out = (char*)Alloc(e->arena, size);
    if (!out) {
        return {};
    }
    int at = 0;
    bool wrote = false;
    AccessibilityTextWrite(e, out, &at, &wrote);
    return Str(out, at);
}

static bool AccessibilityNameFromContents(AccessibilityRole role) {
    if (AccessibilityRoleIsTextField(role)) {
        return false;
    }
    switch (role) {
        case AccessibilityRole::Dialog:
        case AccessibilityRole::AlertDialog:
        case AccessibilityRole::Document:
        case AccessibilityRole::ComboBox:
        case AccessibilityRole::ProgressIndicator:
        case AccessibilityRole::Slider:
        case AccessibilityRole::SpinButton:
            return false;
        default:
            return true;
    }
}

// The window keeps its nodes until the next frame and assistive technology
// reads them in between, but an element's strings may belong to its state
// (an input's placeholder), which the app can replace before then.
static void AccessibilityInfoOwnStrings(Arena* a, AccessibilityInfo* info) {
    // One frame-owned copy keeps the accessible value valid across edits.
    info->authorId = StrDup(a, info->authorId);
    info->label = StrDup(a, info->label);
    info->description = StrDup(a, info->description);
    info->value = StrDup(a, info->value);
    info->placeholder = StrDup(a, info->placeholder);
}

static void AccessibilityCaptureInputText(Arena* a, AccessibilityNode* node) {
    if (!node->input) {
        return;
    }
    node->textGivenRevision = node->input->docVersion;
    node->textGivenFoldKey = InputAccessibilityFoldKey(node->input);
    if (!node->info.value.s || InputExposesFullAccessibilityText(node->input)) {
        return;
    }
    constexpr int kExcerptBytes = 4 * 1024;
    Str text = InputValue(node->input);
    // Excerpt offsets count in the visible text, so a fold before the caret
    // does not pull hidden lines into the excerpt.
    auto clip = [&](int offset, Bias bias) {
        int buffer = InputAccessibilityBufferOffset(node->input, offset);
        int clipped = RopeClipOffset(text, buffer, bias);
        return clipped - (buffer - offset);
    };
    int focus = clip(
        InputAccessibilityVisibleOffset(node->input, InputCursor(node->input)),
        Bias::Left);
    int before = kExcerptBytes / 2;
    // Start on a step, so that the excerpt keeps its place while the caret
    // moves inside it.
    int step = std::max(1, before / 2);
    int raw = std::max(0, focus - before);
    int start = raw % step == 0 ? raw : raw + (step - raw % step);
    start = clip(start, Bias::Right);
    int end = clip(focus + (kExcerptBytes - before), Bias::Left);
    node->info.value = {};
    node->textExcerpt =
        StrDup(a, InputAccessibilityVisibleSlice(a, node->input, start, end));
    node->textExcerptStart = start;
}

// select.rs editable_trigger: the first single-line editor of a select root
// that can take its semantics. An editor with a list of its own already is a
// combo box and keeps it. A popup's search field is not the root's trigger:
// a popup is a child of the root here as it is in Rust, deferred or placed by
// a Positioner, and select.rs outside_triggers hides the root from it.
static El* AccessibilityEditableTrigger(El* e) {
    for (El* child = e->first; child; child = child->next) {
        if (child->style.deferred || child->style.explicitPositioner) {
            continue;
        }
        // A nested select root is the trigger scope of its own children.
        if (child->accessibility.yieldsToEditor) {
            continue;
        }
        const InputState* input = child->input;
        if (input && input->accessibilitySet &&
            !child->accessibility.disabled && InputIsEditable(input) &&
            !child->accessibility.hasExpanded &&
            child->accessibility
                    .role != AccessibilityRole::MultilineTextInput) {
            return child;
        }
        if (El* found = AccessibilityEditableTrigger(child)) {
            return found;
        }
    }
    return nullptr;
}

// TriggerScope in select.rs. The editor claims the root's semantics while it
// renders and the root follows on the next frame. The whole tree is built
// before it is collected here, so both change in the same frame.
static void AccessibilityYieldToEditor(El* root) {
    AccessibilityInfo& from = root->accessibility;
    if (from.disabled) {
        return;
    }
    El* editor = AccessibilityEditableTrigger(root);
    if (!editor) {
        return;
    }
    AccessibilityInfo& to = editor->accessibility;
    to.role = AccessibilityRole::EditableComboBox;
    to.hasExpanded = true;
    to.expanded = from.expanded;
    to.expandCollapse = from.expandCollapse;
    if (!to.label.s) {
        to.label = from.label;
    }
    // The combo box takes over an editor without a role of its own, so the
    // editor has a node after all, and the node has its text.
    if (editor->input && !to.value.s &&
        editor->input->accessibilityValueExposed && !editor->input->masked) {
        int visible = InputAccessibilityVisibleOffset(
            editor->input, len(InputValue(editor->input)));
        Str text = InputAccessibilityVisibleSlice(editor->arena, editor->input,
                                                  0, visible);
        to.value = text.s ? text : StrL("");
    }
    editor->accessibilityDefault = root->accessibilityDefault;
    from = {};
    root->accessibilityDefault = {};
}

static constexpr uint64_t kAccessibilityIdentitySeed = 0xcbf29ce484222325ull;

static void AccessibilityCollectNode(El* e, Vec<AccessibilityNode>* out,
                                     int semanticParent, uint32_t* nextId,
                                     uint64_t parentKey, int position,
                                     bool includePaths, const PaintIdLink* path,
                                     bool inspectorChrome) {
    if (!e || !out || !nextId || e->style.revealCollapsed) {
        return;
    }
    inspectorChrome |= e->lifecycle && e->lifecycle->inspectorChrome;
    // A named element anchors its subtree to the same path when siblings
    // are moved. Unnamed siblings inherit the anchor and use their order
    // among other unnamed siblings.
    bool named = len(e->id) && e->pathId;
    if (includePaths && named) {
        auto* entry = ArenaNew<PaintIdLink>(e->arena);
        entry->parent = path;
        entry->id = e->id;
        path = entry;
    }
    uint64_t key = named ? Fnv1a64(kAccessibilityIdentitySeed, &e->pathId,
                                   sizeof(e->pathId))
                         : Fnv1a64(parentKey, &position, sizeof(position));
    int childParent = semanticParent;
    if (e->accessibility.yieldsToEditor) {
        AccessibilityYieldToEditor(e);
    }
    if (e->accessibility.role != AccessibilityRole::None) {
        AccessibilityNode node;
        node.id = (*nextId)++;
        node.parent = semanticParent;
        node.bounds = e->Bounds();
        node.info = e->accessibility;
        node.elementName = includePaths ? e->id : Str{};
        node.driverPath = path;
        node.elementPath = e->pathId;
        node.inspectorChrome = inspectorChrome;
        node.input = e->input;
        if (!node.input && node.info.role != AccessibilityRole::Document) {
            node.input = AccessibilityInput(e);
        }
        AccessibilityCaptureInputText(e->arena, &node);
        AccessibilityInfoOwnStrings(e->arena, &node.info);
        AccessibilityDocumentText document;
        if (e->lifecycle && e->lifecycle->accessibilityDocument) {
            document = e->lifecycle->accessibilityDocument(
                e->lifecycle->accessibilityDocumentData);
            if (document.text.s) {
                node.info.value = StrDup(e->arena, document.text);
                if (document.selectAll) {
                    node.textSelectionStart = 0;
                    node.textSelectionEnd = len(document.text);
                }
            }
        }
        if (e->lifecycle && e->lifecycle->documentSource) {
            node.document = *e->lifecycle->documentSource;
        }
        bool labelHasValue =
            node.info.role == AccessibilityRole::Label && node.info.value.s;
        if (!node.info.label.s && !labelHasValue &&
            AccessibilityNameFromContents(node.info.role)) {
            node.info.label = AccessibilityText(e);
        }
        node.clickId = e->clickId;
        node.focusId = e->style.focusId;
        // A component input's frame tracks a handle of its own; its node is
        // the text field, and focusing that focuses the editor.
        if (e->input && e->input->focus.IsValid()) {
            node.focusId = e->input->focus.id;
        }
        node.onClick = e->onClick;
        node.listener = e->listener;
        node.accessibilityDefault = e->accessibilityDefault;
        node.accessibilityIncrement = e->accessibilityIncrement;
        node.accessibilityDecrement = e->accessibilityDecrement;
        node.accessibilityIncrementDirect = e->accessibilityIncrementDirect;
        node.accessibilityDecrementDirect = e->accessibilityDecrementDirect;
        node.clickAction = e->clickAction;
        node.clickActionArg = e->clickActionArg;
        node.clickActionFocusId = e->clickActionFocusId;
        node.slider = e->slider;
        if (!node.slider && node.info.role == AccessibilityRole::Slider) {
            // The semantic slider wraps its visual track; the track owns the
            // state that mouse dragging needs. AccessKit puts the actions on
            // the wrapper, so find that same state below it.
            node.slider = AccessibilitySlider(e);
        }
        if (!node.focusId && AccessibilityRoleCanFocus(node.info.role)) {
            node.focusId =
                node.info.role == AccessibilityRole::SpinButton && node.input
                    ? AccessibilityInputFocus(e, node.input)
                    : AccessibilityVisualFocus(e);
        }
        uint64_t semanticKey = key;
        if (!named && len(node.info.authorId)) {
            semanticKey = Fnv1a64(kAccessibilityIdentitySeed ^ 1, &e->pathId,
                                  sizeof(e->pathId));
            semanticKey = Fnv1a64(semanticKey, node.info.authorId.s,
                                  (size_t)len(node.info.authorId));
        } else if (!named && node.focusId) {
            semanticKey = Fnv1a64(kAccessibilityIdentitySeed ^ 2, &node.focusId,
                                  sizeof(node.focusId));
        } else if (!named) {
            semanticKey =
                Fnv1a64(semanticKey, &node.info.role, sizeof(node.info.role));
        }
        node.identity = semanticKey;
        if (!node.info.disabled &&
            (node.onClick.IsValid() || node.listener.IsValid() ||
             node.accessibilityDefault.IsValid() || node.clickAction)) {
            node.actions |= AccessibilityActionDefault;
        }
        if (!node.info.disabled && node.info.expandCollapse) {
            node.actions |=
                AccessibilityActionExpand | AccessibilityActionCollapse;
        }
        if (!node.info.disabled &&
            (node.slider || node.accessibilityIncrement.IsValid() ||
             node.accessibilityIncrementDirect.IsValid())) {
            node.actions |= AccessibilityActionIncrement;
        }
        if (!node.info.disabled &&
            (node.slider || node.accessibilityDecrement.IsValid() ||
             node.accessibilityDecrementDirect.IsValid())) {
            node.actions |= AccessibilityActionDecrement;
        }
        if (!node.info.disabled && node.focusId) {
            node.actions |= AccessibilityActionFocus;
        }
        if (!node.info.disabled && node.input && !node.input->disabled &&
            !node.input->readonly &&
            InputAllowsAccessibilitySetValue(node.input)) {
            node.actions |= AccessibilityActionSetValue;
        }
        VecAppend(*out, node);
        childParent = len(out) - 1;
        if (node.info.value.s) {
            for (int i = 0; i < document.lineCount; i++) {
                Str line = document.lines[i];
                AccessibilityNode run;
                run.id = (*nextId)++;
                run.parent = childParent;
                run.info.role = AccessibilityRole::TextRun;
                run.inspectorChrome = inspectorChrome;
                run.identity = Fnv1a64(node.identity ^ 3, &i, sizeof(i));
                run.info.value = Str(
                    node.info.value.s + (line.s - document.text.s), len(line));
                run.info.label = run.info.value;
                VecAppend(*out, run);
            }
        }
    }
    int unnamed = 0;
    for (El* child = e->first; child; child = child->next) {
        int at = len(child->id) && child->pathId ? 0 : unnamed++;
        AccessibilityCollectNode(child, out, childParent, nextId, key, at,
                                 includePaths, path, inspectorChrome);
    }
}

void AccessibilityCollect(El* root, Vec<AccessibilityNode>* out,
                          bool includePaths) {
    if (!out) {
        return;
    }
    VecClear(*out);
    uint32_t nextId = 1;
    AccessibilityCollectNode(root, out, -1, &nextId, kAccessibilityIdentitySeed,
                             0, includePaths, nullptr, false);
}

static bool FocusIdCollected(const Window* win, int id) {
    for (const FocusRect& stop : win->focusEls) {
        if (stop.id == id) {
            return true;
        }
    }
    return false;
}

// True when `a` sorts after `b` in tab-path order. Equal paths keep paint
// order, which the insertion sort preserves by not moving them.
static bool FocusTabPathAfter(const FocusRect& a, const FocusRect& b) {
    int n = a.tabPathLen < b.tabPathLen ? a.tabPathLen : b.tabPathLen;
    for (int i = 0; i < n; i++) {
        if (a.tabPath[i] != b.tabPath[i]) {
            return a.tabPath[i] > b.tabPath[i];
        }
    }
    return a.tabPathLen > b.tabPathLen;
}

void FocusCollect(Window* win, El* root, FocusLostEvent* lost) {
    if (lost) *lost = {};
    int focused = win->focusId;
    // Window::draw compares the focus path of the last frame with this one's,
    // so a focus that was blurred since then is lost as well.
    int before = focused ? focused : (lost ? win->collectedFocus : 0);
    int oldDispatch = -1;
    bool wasTracked = false;
    if (before) {
        for (const FocusRect& stop : win->focusEls) {
            if (stop.id == before) {
                wasTracked = true;
                oldDispatch = stop.dispatchIx;
                break;
            }
        }
    }

    struct FocusAncestor {
        int id;
        int dispatchIx;
    };
    FocusAncestor nearby[8];
    Vec<FocusAncestor> ancestors;
    VecUseExternalBuffer(ancestors, nearby);
    if (lost && oldDispatch >= 0 && oldDispatch < len(win->dispatch)) {
        for (const FocusRect& stop : win->focusEls) {
            int ix = stop.dispatchIx;
            if (ix >= 0 && ix < oldDispatch &&
                win->dispatch[ix].subtreeEnd > oldDispatch) {
                VecAppend(ancestors, FocusAncestor{stop.id, ix});
            }
        }
    }
    VecClear(win->focusEls);
    VecClear(win->dispatch);
    CollectFocus(root, win, 0, {}, {}, {}, {}, 0, nullptr, 0);
    // TabStopMap orders by the tab path, then by paint order. A stop with
    // no group is a path of one index, which is the old index-then-paint
    // order. The sort stays stable: an insertion sort over a list this
    // size, where almost every element is already index zero.
    for (int i = 1; i < len(win->focusEls); i++) {
        FocusRect fr = win->focusEls[i];
        int j = i - 1;
        while (j >= 0 && FocusTabPathAfter(win->focusEls[j], fr)) {
            win->focusEls[j + 1] = win->focusEls[j];
            j--;
        }
        win->focusEls[j + 1] = fr;
    }
    // When the focused control disappears, the next Tab starts at the
    // window edge. A fresh handle can still be focused before its first draw.
    // An input the window is still focused on is the exception: a virtual
    // list stops drawing its row without the focus leaving, and clearing
    // the focus would drop the reveal cache so the list jumps back when
    // the row is drawn again (upstream 02f0ec75).
    if (wasTracked && win->focusId == focused) {
        bool rendered = focused && FocusIdCollected(win, focused);
        bool inputKept =
            focused && win->input && win->input->focus.id == focused;
        if (!rendered && !inputKept) {
            if (lost) {
                lost->lost = FocusHandle{before};
                int closest = -1;
                for (const FocusRect& stop : win->focusEls) {
                    for (const FocusAncestor& ancestor : ancestors) {
                        if (ancestor.id == stop.id &&
                            ancestor.dispatchIx > closest) {
                            closest = ancestor.dispatchIx;
                            lost->restoreTarget = FocusHandle{stop.id};
                        }
                    }
                }
            }
            WindowSetFocusId(win, 0);
        }
    }
    win->collectedFocus =
        FocusIdCollected(win, win->focusId) ? win->focusId : 0;
    VecReset(ancestors);
}

// The on_blur listeners of the handle that just lost the focus, oldest first
// and over a copy of the ids: a listener may move the focus again, which
// fires this afresh, or subscribe and unsubscribe.
static void WindowFireBlur(Window* win, int was) {
    if (!was || win->focusId == was || !win->app || len(win->blurSubs) == 0) {
        return;
    }
    for (int i = len(win->blurSubs) - 1; i >= 0; i--) {
        if (!EntityGet(win->app, win->blurSubs[i].handler.view)) {
            VecRemoveAt(win->blurSubs, i);
        }
    }
    int ids[16];
    int n = 0;
    for (int i = 0; i < len(win->blurSubs) && n < 16; i++) {
        if (win->blurSubs[i].focusId == was) {
            ids[n++] = win->blurSubs[i].id;
        }
    }
    FocusHandle lost;
    lost.id = was;
    for (int k = 0; k < n; k++) {
        for (int i = 0; i < len(win->blurSubs); i++) {
            if (win->blurSubs[i].id == ids[k]) {
                Listener l = win->blurSubs[i].handler;
                ListenerCall(win->app, win, l, &lost);
                break;
            }
        }
    }
}

// InputState's on_focus / on_blur, which GPUI runs off the state's handle:
// the field that had the keyboard lets go of it when the focus leaves its
// handle, and the field whose handle the focus reached -- by Tab, say --
// takes it. InputFocus and InputBlur point win->input before they move the
// focus, so their own moves find nothing to hand over.
static void WindowSyncFocusedInput(Window* win, int id) {
    if (win->input && win->input->focus.id != id) {
        InputBlur(win->input, win->app, win);
    }
    if (!id || win->input) {
        return;
    }
    for (int i = 0; i < len(win->focusEls); i++) {
        InputState* s = win->focusEls[i].input;
        if (win->focusEls[i].id == id && s && !s->disabled) {
            InputFocus(s, win->app, win);
            return;
        }
    }
}

void WindowSetFocusId(Window* win, int id) {
    if (!win || win->focusId == id) {
        return;
    }
    int was = win->focusId;
    win->focusId = id;
    // focus_generation: what a pending keystroke is stamped with, so the move
    // is what tells it the element under it changed.
    win->focusGen++;
    PlatAccessibilityFocusChanged(win, id);
    WindowFireBlur(win, was);
    WindowSyncFocusedInput(win, id);
}

Subscription WindowOnBlur(Window* win, FocusHandle h, Listener handler) {
    Subscription sub;
    if (!win || !h.IsValid() || !handler.IsValid()) {
        return sub;
    }
    WindowBlurSub s;
    s.id = win->nextBlurSubId++;
    s.focusId = h.id;
    s.handler = handler;
    VecAppend(win->blurSubs, s);
    sub.id = s.id;
    return sub;
}

void WindowUnsubscribeBlur(Window* win, Subscription sub) {
    if (!win || !sub.IsValid()) {
        return;
    }
    for (int i = 0; i < len(win->blurSubs); i++) {
        if (win->blurSubs[i].id == sub.id) {
            VecRemoveAt(win->blurSubs, i);
            return;
        }
    }
}

// cx.focus_handle(). GPUI's slotmap hands out a refcounted key; a counter is
// enough here, since nothing is ever given back. Downwards from -1000: hashed
// element ids are positive and the window chrome is -1..-4, so a handle can
// never be mistaken for either.
static int gNextFocusHandle = -1000;

FocusHandle FocusHandleNew(App*) {
    FocusHandle h;
    h.id = gNextFocusHandle--;
    return h;
}
FocusHandle FocusHandleNew(Ctx* cx) {
    return FocusHandleNew(cx ? cx->app : nullptr);
}
bool FocusHandleIsFocused(const Window* win, FocusHandle h) {
    return win && h.IsValid() && win->focusId == h.id;
}
bool FocusHandleContains(const Window* win, FocusHandle outer,
                         FocusHandle inner) {
    return outer.IsValid() && inner.IsValid() &&
           WindowFocusContains(win, outer.id, inner.id);
}
bool FocusHandleContainsFocused(const Window* win, FocusHandle h) {
    return h.IsValid() && WindowFocusWithin(win, h.id);
}
void FocusHandleFocus(Window* win, FocusHandle h) {
    if (win && h.IsValid()) {
        WindowSetFocusId(win, h.id);
    }
}
FocusHandle WindowFocused(const Window* win) {
    FocusHandle h;
    h.id = win ? win->focusId : 0;
    return h;
}
bool FocusHandleRestore(Window* win, FocusHandle h) {
    return h.IsValid() && WindowRestoreFocus(win, h.id);
}
bool FocusHandleIsRendered(const Window* win, FocusHandle h) {
    return win && h.IsValid() && FocusIdCollected(win, h.id);
}

int WindowFocusedId(const Window* win) {
    return win ? win->focusId : 0;
}

// Rust asks the rendered frame's dispatch tree whether `outer`'s node is on
// `inner`'s path. That tree is gone here, but each focusable left a marker in
// the dispatch list whose span closes with its subtree, so an element of
// `inner` is below one of `outer` exactly when its marker falls inside that
// span. A handle several elements track is inside if any of them is.
bool WindowFocusContains(const Window* win, int outer, int inner) {
    if (!win || !outer || !inner) {
        return false;
    }
    if (outer == inner) {
        return true;
    }
    for (int i = 0; i < len(win->focusEls); i++) {
        const FocusRect& in = win->focusEls[i];
        if (in.id != inner) {
            continue;
        }
        // A trap container need not track a focusable of its own.
        if (in.trapId == outer) {
            return true;
        }
        for (int j = 0; j < len(win->focusEls); j++) {
            const FocusRect& out = win->focusEls[j];
            // A focus list written without its tree has no spans to test.
            if (out.id != outer || out.dispatchIx >= len(win->dispatch)) {
                continue;
            }
            int end = win->dispatch[out.dispatchIx].subtreeEnd;
            if (out.dispatchIx < in.dispatchIx && in.dispatchIx < end) {
                return true;
            }
        }
    }
    return false;
}

bool WindowFocusWithin(const Window* win, int id) {
    return win && WindowFocusContains(win, id, win->focusId);
}

bool WindowRestoreFocus(Window* win, int id) {
    if (!win || !id) {
        return false;
    }
    for (int i = 0; i < len(win->focusEls); i++) {
        if (win->focusEls[i].id == id) {
            WindowSetFocusId(win, id);
            return true;
        }
    }
    return false;
}

// The tab stop after (or before) `fromId`, the walk FocusNext takes, without
// moving the focus.
// TabStopMap: every element that tracks a handle is a node in paint order
// (sorted by tab index), and the walk starts at the node the handle last
// inserted -- `by_id` keeps the latest -- so a handle tracked by one element
// is one stop, as the input's state element is.
static bool FocusNextStop(const Window* win, int fromId, int trapId,
                          bool backward, int* out) {
    int n = len(win->focusEls);
    int cur = -1;
    for (int i = 0; i < n; i++) {
        if (win->focusEls[i].id == fromId) {
            cur = i;
        }
    }
    int step = backward ? -1 : 1;
    int i = cur < 0 && backward ? 0 : cur;
    for (int k = 0; k < n; k++) {
        i = (i + step + n) % n;
        if (!win->focusEls[i].tabStop) {
            // Focusable, but not somewhere Tab stops.
            continue;
        }
        if (trapId && win->focusEls[i].trapId != trapId) {
            continue;
        }
        if (!trapId && win->focusEls[i].trapId) {
            // stay out of traps unless already inside
            if (cur < 0 || win->focusEls[cur].trapId == 0) {
                continue;
            }
            if (win->focusEls[i].trapId != win->focusEls[cur].trapId) {
                continue;
            }
        }
        *out = win->focusEls[i].id;
        return true;
    }
    return false;
}

int FocusNext(Window* win, int trapId, bool backward) {
    if (len(win->focusEls) == 0) {
        return 0;
    }
    int next = 0;
    if (FocusNextStop(win, win->focusId, trapId, backward, &next)) {
        WindowSetFocusId(win, next);
    }
    return win->focusId;
}

int FocusNextFrom(const Window* win, int fromId, int trapId, bool backward) {
    int next = fromId;
    if (win) {
        FocusNextStop(win, fromId, trapId, backward, &next);
    }
    return next;
}
} // namespace gpui
