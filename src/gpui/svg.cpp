#include "gpui/svg.h"
#include "base/compression.h"
#include "gpui/asset_icons.h"
#include "gpui/assets.h"
#include "gpui/drawops.h"
#include "gpui/paint.h"

#include <math.h>

namespace gpui {

// Reading an `.svg` and drawing one are two different jobs now. This file does
// the first: a Lucide-style file - viewBox, path/rect/polyline/line/circle/
// polygon - becomes the byte stream `drawops.h` describes, and
// `ExecuteDrawOps` is what paints it. `assets/icons` never comes through here
// at runtime: `cmd/svg-to-bytecode.ts` ran this same conversion ahead of time
// and its output is `asset_icons.cpp`, so the two have to keep agreeing.

enum SvgCmd : uint8_t {
    kMove = 0,
    kLine = 1,
    kCubic = 2,
    kClose = 3
};

struct SvgOp {
    uint8_t cmd = kMove;
    float x = 0, y = 0;
    float x1 = 0, y1 = 0;
    float x2 = 0, y2 = 0;
};

// One drawn element of the file - a <path>, a <rect>, a <circle> - and the run
// of ops it contributed. A Lucide icon says nothing about colour and every
// shape takes the caller's; a picture with colours of its own names them per
// shape, which is what a two-tone logo is.
struct SvgShape {
    int start = 0;
    int count = 0;
    bool fillPath = true;
    bool strokePath = false;
    bool hasFill = false;
    Rgba fill = {};
    // A shape may name the colour it is drawn *with* as well as the one it is
    // filled with, and the two are not the same question.
    bool hasStroke = false;
    Rgba stroke = {};
    // fill-opacity and stroke-opacity, each with the opacity of the shape
    // and of the groups around it.
    float fillOpacity = 1, strokeOpacity = 1;
    bool strokeRound = true;
    // The width it is stroked with, its own or a group's; 0 when neither
    // named one and the root's is the width.
    float strokeW = 0;
    // A <text> or <tspan> run rather than a path. It contributes no ops, so
    // `count` is zero and this is everything it draws. The string is a slice
    // of the file, which outlives the one conversion this struct exists for.
    bool isText = false;
    Str text = {};
    float tx = 0, ty = 0;
    float fontSize = 0;
    float textLength = 0;
    uint32_t textFlags = 0;
};

// A gradient the file declared, as the one colour this reader keeps of it:
// its first stop. There is no gradient fill in `drawops.h` -- a shape is one
// colour -- and the first stop is the same reduction `try_parse_theme_color`
// makes of a `linear-gradient(..)` in a theme file. A GitHub Actions badge
// paints both of its plates this way and would otherwise have no colour at
// all.
struct SvgGradient {
    Str id = {};
    Rgba color = {};
    bool hasColor = false;
};

// The file, read but not yet encoded. It lives for the length of one
// conversion; the bytes it turns into are what is kept.
struct SvgIcon {
    float vbX = 0, vbY = 0, vbW = 24, vbH = 24;
    // SVG's default. Every Lucide icon says stroke-width="2" on its root;
    // a file that says nothing is drawn as a browser draws it.
    float strokeW = 1;
    // What the root said to do with the one path. SVG's own defaults, which
    // are what GPUI's renderer applies: fill black, stroke none. So an icon
    // that names neither -- github.svg is the one here -- is filled and not
    // stroked, a Lucide icon says fill="none" stroke="currentColor" and is
    // stroked and not filled, and a solid variant (star-fill) says
    // currentColor for both and is both.
    bool filled = true;
    bool stroked = false;
    // Whether the root's strokes have round ends and corners.
    bool strokeRound = false;
    // Whether a shape overrides the root's fill or stroke. Without one, the
    // whole file is one path in the caller's colour, as it always was.
    bool hasShapePaint = false;
    // Whether any shape is a run of text. A file with one is a picture rather
    // than an icon whatever else it says, since the single-path encoding has
    // nowhere to put a string.
    bool hasText = false;
    Vec<SvgOp> ops;
    Vec<SvgShape> shapes;
    Vec<SvgGradient> gradients;
};

static void AddOp(SvgIcon* ic, SvgOp op) {
    VecAppend(ic->ops, op);
}

static void AddMove(SvgIcon* ic, float x, float y) {
    SvgOp o;
    o.cmd = kMove;
    o.x = x;
    o.y = y;
    AddOp(ic, o);
}
static void AddLine(SvgIcon* ic, float x, float y) {
    SvgOp o;
    o.cmd = kLine;
    o.x = x;
    o.y = y;
    AddOp(ic, o);
}
static void AddCubic(SvgIcon* ic, float x1, float y1, float x2, float y2,
                     float x, float y);

// A quadratic from the pen (cx, cy) through control (x1, y1) to (x, y),
// elevated to the cubic with the same curve.
static void AddQuad(SvgIcon* ic, float cx, float cy, float x1, float y1,
                    float x, float y) {
    float c1x = cx + 2.f / 3.f * (x1 - cx);
    float c1y = cy + 2.f / 3.f * (y1 - cy);
    float c2x = x + 2.f / 3.f * (x1 - x);
    float c2y = y + 2.f / 3.f * (y1 - y);
    AddCubic(ic, c1x, c1y, c2x, c2y, x, y);
}

static void AddCubic(SvgIcon* ic, float x1, float y1, float x2, float y2,
                     float x, float y) {
    SvgOp o;
    o.cmd = kCubic;
    o.x1 = x1;
    o.y1 = y1;
    o.x2 = x2;
    o.y2 = y2;
    o.x = x;
    o.y = y;
    AddOp(ic, o);
}
static void AddClose(SvgIcon* ic) {
    SvgOp o;
    o.cmd = kClose;
    AddOp(ic, o);
}

// Four cubics, one per quadrant. AddRoundRect below cannot stand in for this:
// it takes one corner radius for both axes, so an <ellipse> drawn with it
// comes out a stadium. <circle> still goes through AddRoundRect, where it has
// always gone and where its bytes are what the compiled icon table holds.
static void AddEllipse(SvgIcon* ic, float cx, float cy, float rx, float ry) {
    if (rx <= 0 || ry <= 0) {
        return;
    }
    float kx = rx * 0.55228475f;
    float ky = ry * 0.55228475f;
    AddMove(ic, cx + rx, cy);
    AddCubic(ic, cx + rx, cy + ky, cx + kx, cy + ry, cx, cy + ry);
    AddCubic(ic, cx - kx, cy + ry, cx - rx, cy + ky, cx - rx, cy);
    AddCubic(ic, cx - rx, cy - ky, cx - kx, cy - ry, cx, cy - ry);
    AddCubic(ic, cx + kx, cy - ry, cx + rx, cy - ky, cx + rx, cy);
    AddClose(ic);
}

static void AddRoundRect(SvgIcon* ic, float x, float y, float w, float h,
                         float rx) {
    rx = ClampF(rx, 0, w * 0.5f);
    if (rx > h * 0.5f) {
        rx = h * 0.5f;
    }
    if (rx <= 0.01f) {
        AddMove(ic, x, y);
        AddLine(ic, x + w, y);
        AddLine(ic, x + w, y + h);
        AddLine(ic, x, y + h);
        AddClose(ic);
        return;
    }
    // Cubic kappa for quarter circle
    float k = rx * 0.55228475f;
    float x1 = x + rx, x2 = x + w - rx;
    float y1 = y + rx, y2 = y + h - rx;
    AddMove(ic, x1, y);
    AddLine(ic, x2, y);
    AddCubic(ic, x2 + k, y, x + w, y1 - k, x + w, y1);
    AddLine(ic, x + w, y2);
    AddCubic(ic, x + w, y2 + k, x2 + k, y + h, x2, y + h);
    AddLine(ic, x1, y + h);
    AddCubic(ic, x1 - k, y + h, x, y2 + k, x, y2);
    AddLine(ic, x, y1);
    AddCubic(ic, x, y1 - k, x1 - k, y, x1, y);
    AddClose(ic);
}

// ─── path d parser ────────────────────────────────────────────────────────

struct PathScan {
    const char* p;
    const char* end;
};

static void SkipWs(PathScan* s) {
    while (s->p < s->end && (*s->p == ' ' || *s->p == '\t' || *s->p == '\n' ||
                             *s->p == '\r' || *s->p == ',')) {
        s->p++;
    }
}

static bool ParseNum(PathScan* s, float* out) {
    SkipWs(s);
    if (s->p >= s->end) {
        return false;
    }
    char* endp = nullptr;
    float v = strtof(s->p, &endp);
    if (endp == s->p) {
        return false;
    }
    *out = v;
    s->p = endp;
    return true;
}

// An arc's large-arc and sweep flags are one character each, and SVG lets
// them run into what follows: "a2 2 0 0022 17" is the flags 0 and 0, then
// 22. Reading them as numbers would take "0022" whole.
static bool ParseFlag(PathScan* s, float* out) {
    SkipWs(s);
    if (s->p >= s->end || (*s->p != '0' && *s->p != '1')) {
        return false;
    }
    *out = *s->p == '1' ? 1.f : 0.f;
    s->p++;
    return true;
}

static float Angle(float ux, float uy, float vx, float vy) {
    float dot = ux * vx + uy * vy;
    float nu = sqrtf(ux * ux + uy * uy);
    float nv = sqrtf(vx * vx + vy * vy);
    float c = (nu > 0 && nv > 0) ? dot / (nu * nv) : 1;
    c = ClampF(c, -1, 1);
    float a = acosf(c);
    if (ux * vy - uy * vx < 0) {
        a = -a;
    }
    return a;
}

static void AddArc(SvgIcon* ic, float x1, float y1, float rx, float ry,
                   float phiDeg, bool large, bool sweep, float x2, float y2) {
    rx = fabsf(rx);
    ry = fabsf(ry);
    if (rx < 1e-6f || ry < 1e-6f) {
        AddLine(ic, x2, y2);
        return;
    }
    float phi = phiDeg * kPi / 180.f;
    float cosP = cosf(phi);
    float sinP = sinf(phi);
    float dx = (x1 - x2) * 0.5f;
    float dy = (y1 - y2) * 0.5f;
    float x1p = cosP * dx + sinP * dy;
    float y1p = -sinP * dx + cosP * dy;
    float rx2 = rx * rx, ry2 = ry * ry;
    float x1p2 = x1p * x1p, y1p2 = y1p * y1p;
    float lam = x1p2 / rx2 + y1p2 / ry2;
    if (lam > 1) {
        float sc = sqrtf(lam);
        rx *= sc;
        ry *= sc;
        rx2 = rx * rx;
        ry2 = ry * ry;
    }
    float num = rx2 * ry2 - rx2 * y1p2 - ry2 * x1p2;
    float den = rx2 * y1p2 + ry2 * x1p2;
    float csq = (den > 0) ? num / den : 0;
    if (csq < 0) {
        csq = 0;
    }
    float c = sqrtf(csq);
    if (large == sweep) {
        c = -c;
    }
    float cxp = c * rx * y1p / ry;
    float cyp = c * -ry * x1p / rx;
    float cx = cosP * cxp - sinP * cyp + (x1 + x2) * 0.5f;
    float cy = sinP * cxp + cosP * cyp + (y1 + y2) * 0.5f;
    float theta1 = Angle(1, 0, (x1p - cxp) / rx, (y1p - cyp) / ry);
    float dtheta = Angle((x1p - cxp) / rx, (y1p - cyp) / ry, (-x1p - cxp) / rx,
                         (-y1p - cyp) / ry);
    if (!sweep && dtheta > 0) {
        dtheta -= 2 * kPi;
    }
    if (sweep && dtheta < 0) {
        dtheta += 2 * kPi;
    }
    int segs = (int)ceilf(fabsf(dtheta) / (kPi * 0.5f + 1e-6f));
    segs = ClampI(segs, 1, 8);
    float dt = dtheta / (float)segs;
    for (int i = 0; i < segs; i++) {
        float t0 = theta1 + dt * (float)i;
        float t1 = t0 + dt;
        float e0x = rx * cosf(t0), e0y = ry * sinf(t0);
        float e1x = rx * cosf(t1), e1y = ry * sinf(t1);
        float q = tanf(dt * 0.5f);
        float alpha = sinf(dt) * (sqrtf(4 + 3 * q * q) - 1) / 3.f;
        float d0x = -rx * sinf(t0), d0y = ry * cosf(t0);
        float d1x = -rx * sinf(t1), d1y = ry * cosf(t1);
        float p0x = cx + cosP * e0x - sinP * e0y;
        float p0y = cy + sinP * e0x + cosP * e0y;
        (void)p0x;
        (void)p0y;
        float p1x = cx + cosP * e1x - sinP * e1y;
        float p1y = cy + sinP * e1x + cosP * e1y;
        float c1x =
            cx + cosP * (e0x + alpha * d0x) - sinP * (e0y + alpha * d0y);
        float c1y =
            cy + sinP * (e0x + alpha * d0x) + cosP * (e0y + alpha * d0y);
        float c2x =
            cx + cosP * (e1x - alpha * d1x) - sinP * (e1y - alpha * d1y);
        float c2y =
            cy + sinP * (e1x - alpha * d1x) + cosP * (e1y - alpha * d1y);
        AddCubic(ic, c1x, c1y, c2x, c2y, p1x, p1y);
    }
}

static void ParsePathD(SvgIcon* ic, Str d) {
    if (!d.s || len(d) <= 0) {
        return;
    }
    PathScan s{d.s, d.s + len(d)};
    char cmd = 0;
    float cx = 0, cy = 0, sx = 0, sy = 0;
    float pcx = 0, pcy = 0; // previous cubic control (for S)
    bool hasPrevC = false;
    // A curve segment ends at (x, y) with (px, py) as the control point the
    // next S or T reflects.
    auto endCurve = [&](float px, float py, float x, float y) {
        pcx = px;
        pcy = py;
        hasPrevC = true;
        cx = x;
        cy = y;
    };
    while (s.p < s.end) {
        SkipWs(&s);
        if (s.p >= s.end) {
            break;
        }
        char c = *s.p;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) {
            cmd = c;
            s.p++;
        } else if (!cmd) {
            s.p++;
            continue;
        }
        bool rel = cmd >= 'a';
        char op = rel ? (char)(cmd - 32) : cmd;
        if (op == 'Z') {
            AddClose(ic);
            cx = sx;
            cy = sy;
            hasPrevC = false;
            continue;
        }
        if (op == 'M') {
            float x, y;
            if (!ParseNum(&s, &x) || !ParseNum(&s, &y)) {
                break;
            }
            if (rel) {
                x += cx;
                y += cy;
            }
            AddMove(ic, x, y);
            cx = sx = x;
            cy = sy = y;
            hasPrevC = false;
            // extra pairs are implicit L/l
            cmd = rel ? 'l' : 'L';
            continue;
        }
        if (op == 'L') {
            float x, y;
            if (!ParseNum(&s, &x) || !ParseNum(&s, &y)) {
                break;
            }
            if (rel) {
                x += cx;
                y += cy;
            }
            AddLine(ic, x, y);
            cx = x;
            cy = y;
            hasPrevC = false;
            continue;
        }
        if (op == 'H') {
            float x;
            if (!ParseNum(&s, &x)) {
                break;
            }
            if (rel) {
                x += cx;
            }
            AddLine(ic, x, cy);
            cx = x;
            hasPrevC = false;
            continue;
        }
        if (op == 'V') {
            float y;
            if (!ParseNum(&s, &y)) {
                break;
            }
            if (rel) {
                y += cy;
            }
            AddLine(ic, cx, y);
            cy = y;
            hasPrevC = false;
            continue;
        }
        if (op == 'C') {
            float x1, y1, x2, y2, x, y;
            if (!ParseNum(&s, &x1) || !ParseNum(&s, &y1) ||
                !ParseNum(&s, &x2) || !ParseNum(&s, &y2) || !ParseNum(&s, &x) ||
                !ParseNum(&s, &y)) {
                break;
            }
            if (rel) {
                x1 += cx;
                y1 += cy;
                x2 += cx;
                y2 += cy;
                x += cx;
                y += cy;
            }
            AddCubic(ic, x1, y1, x2, y2, x, y);
            endCurve(x2, y2, x, y);
            continue;
        }
        if (op == 'S') {
            float x2, y2, x, y;
            if (!ParseNum(&s, &x2) || !ParseNum(&s, &y2) || !ParseNum(&s, &x) ||
                !ParseNum(&s, &y)) {
                break;
            }
            if (rel) {
                x2 += cx;
                y2 += cy;
                x += cx;
                y += cy;
            }
            float x1 = hasPrevC ? (2 * cx - pcx) : cx;
            float y1 = hasPrevC ? (2 * cy - pcy) : cy;
            AddCubic(ic, x1, y1, x2, y2, x, y);
            endCurve(x2, y2, x, y);
            continue;
        }
        if (op == 'Q') {
            float x1, y1, x, y;
            if (!ParseNum(&s, &x1) || !ParseNum(&s, &y1) || !ParseNum(&s, &x) ||
                !ParseNum(&s, &y)) {
                break;
            }
            if (rel) {
                x1 += cx;
                y1 += cy;
                x += cx;
                y += cy;
            }
            // elevate quad to cubic
            AddQuad(ic, cx, cy, x1, y1, x, y);
            endCurve(x1, y1, x, y);
            continue;
        }
        if (op == 'T') {
            float x, y;
            if (!ParseNum(&s, &x) || !ParseNum(&s, &y)) {
                break;
            }
            if (rel) {
                x += cx;
                y += cy;
            }
            float x1 = hasPrevC ? (2 * cx - pcx) : cx;
            float y1 = hasPrevC ? (2 * cy - pcy) : cy;
            AddQuad(ic, cx, cy, x1, y1, x, y);
            endCurve(x1, y1, x, y);
            continue;
        }
        if (op == 'A') {
            float rx, ry, rot, x, y;
            float fA, fS;
            if (!ParseNum(&s, &rx) || !ParseNum(&s, &ry) ||
                !ParseNum(&s, &rot) || !ParseFlag(&s, &fA) ||
                !ParseFlag(&s, &fS) || !ParseNum(&s, &x) || !ParseNum(&s, &y)) {
                break;
            }
            if (rel) {
                x += cx;
                y += cy;
            }
            AddArc(ic, cx, cy, rx, ry, rot, fA != 0, fS != 0, x, y);
            cx = x;
            cy = y;
            hasPrevC = false;
            continue;
        }
        // unknown command
        s.p++;
    }
}

static void ParsePolyline(SvgIcon* ic, Str pts, bool close) {
    PathScan s{pts.s, pts.s + len(pts)};
    bool first = true;
    float x, y;
    while (ParseNum(&s, &x) && ParseNum(&s, &y)) {
        if (first) {
            AddMove(ic, x, y);
            first = false;
        } else {
            AddLine(ic, x, y);
        }
    }
    if (close && !first) {
        AddClose(ic);
    }
}

// ─── tiny SVG tag scanner ─────────────────────────────────────────────────

static bool IsIdentChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '-' || c == '_';
}

// `name="value"` inside one tag's text. Matched only on a name boundary, so
// "fill" does not match "fill-rule". The temporary copy has no fixed bound: a
// window-chrome icon traced by a design tool can have a `d` attribute longer
// than two thousand characters.
static TempStr GetAttrTemp(Str tag, const char* name) {
    int nlen = (int)strlen(name);
    const char* p = tag.s;
    const char* end = tag.s + len(tag);
    while (p + nlen + 2 < end) {
        bool bound = (p == tag.s) || !IsIdentChar(p[-1]);
        if (bound && base::StrStartsWithI(Str(p, (int)(end - p)), name) &&
            p[nlen] == '=') {
            p += nlen + 1;
            char q = 0;
            if (*p == '"' || *p == '\'') {
                q = *p++;
            }
            const char* vs = p;
            while (p < end && *p != q && *p != '>') {
                p++;
            }
            return StrDupTemp(Str(vs, (int)(p - vs)));
        }
        p++;
    }
    return {};
}

// A presentation attribute, which `style="name: value"` overrides.
static TempStr GetPropTemp(Str tag, const char* name) {
    TempStr style = GetAttrTemp(tag, "style");
    const char* p = style.s;
    const char* end = p ? p + len(style) : p;
    Str found;
    while (p < end) {
        const char* start = p;
        while (p < end && *p != ';') {
            p++;
        }
        const char* colon = start;
        while (colon < p && *colon != ':') {
            colon++;
        }
        if (colon < p &&
            StrEqI(StrTrim(Str(start, (int)(colon - start))), name)) {
            const char* v = colon + 1;
            const char* ve = v;
            while (ve < p && *ve != '!') {
                ve++; // "!important"
            }
            found = StrTrim(Str(v, (int)(ve - v)));
        }
        p++;
    }
    if (len(found) > 0) {
        return StrDupTemp(found);
    }
    return GetAttrTemp(tag, name);
}

static float AttrF(Str tag, const char* name, float def) {
    TempStr value = GetAttrTemp(tag, name);
    if (!value) {
        return def;
    }
    return StrToFloatUnchecked(value);
}

// The CSS colour names, and their values in the same order.
static const char kSvgColorNames[] =
    "aliceblue\0"
    "antiquewhite\0"
    "aqua\0"
    "aquamarine\0"
    "azure\0"
    "beige\0"
    "bisque\0"
    "black\0"
    "blanchedalmond\0"
    "blue\0"
    "blueviolet\0"
    "brown\0"
    "burlywood\0"
    "cadetblue\0"
    "chartreuse\0"
    "chocolate\0"
    "coral\0"
    "cornflowerblue\0"
    "cornsilk\0"
    "crimson\0"
    "cyan\0"
    "darkblue\0"
    "darkcyan\0"
    "darkgoldenrod\0"
    "darkgray\0"
    "darkgreen\0"
    "darkgrey\0"
    "darkkhaki\0"
    "darkmagenta\0"
    "darkolivegreen\0"
    "darkorange\0"
    "darkorchid\0"
    "darkred\0"
    "darksalmon\0"
    "darkseagreen\0"
    "darkslateblue\0"
    "darkslategray\0"
    "darkslategrey\0"
    "darkturquoise\0"
    "darkviolet\0"
    "deeppink\0"
    "deepskyblue\0"
    "dimgray\0"
    "dimgrey\0"
    "dodgerblue\0"
    "firebrick\0"
    "floralwhite\0"
    "forestgreen\0"
    "fuchsia\0"
    "gainsboro\0"
    "ghostwhite\0"
    "gold\0"
    "goldenrod\0"
    "gray\0"
    "green\0"
    "greenyellow\0"
    "grey\0"
    "honeydew\0"
    "hotpink\0"
    "indianred\0"
    "indigo\0"
    "ivory\0"
    "khaki\0"
    "lavender\0"
    "lavenderblush\0"
    "lawngreen\0"
    "lemonchiffon\0"
    "lightblue\0"
    "lightcoral\0"
    "lightcyan\0"
    "lightgoldenrodyellow\0"
    "lightgray\0"
    "lightgreen\0"
    "lightgrey\0"
    "lightpink\0"
    "lightsalmon\0"
    "lightseagreen\0"
    "lightskyblue\0"
    "lightslategray\0"
    "lightslategrey\0"
    "lightsteelblue\0"
    "lightyellow\0"
    "lime\0"
    "limegreen\0"
    "linen\0"
    "magenta\0"
    "maroon\0"
    "mediumaquamarine\0"
    "mediumblue\0"
    "mediumorchid\0"
    "mediumpurple\0"
    "mediumseagreen\0"
    "mediumslateblue\0"
    "mediumspringgreen\0"
    "mediumturquoise\0"
    "mediumvioletred\0"
    "midnightblue\0"
    "mintcream\0"
    "mistyrose\0"
    "moccasin\0"
    "navajowhite\0"
    "navy\0"
    "oldlace\0"
    "olive\0"
    "olivedrab\0"
    "orange\0"
    "orangered\0"
    "orchid\0"
    "palegoldenrod\0"
    "palegreen\0"
    "paleturquoise\0"
    "palevioletred\0"
    "papayawhip\0"
    "peachpuff\0"
    "peru\0"
    "pink\0"
    "plum\0"
    "powderblue\0"
    "purple\0"
    "rebeccapurple\0"
    "red\0"
    "rosybrown\0"
    "royalblue\0"
    "saddlebrown\0"
    "salmon\0"
    "sandybrown\0"
    "seagreen\0"
    "seashell\0"
    "sienna\0"
    "silver\0"
    "skyblue\0"
    "slateblue\0"
    "slategray\0"
    "slategrey\0"
    "snow\0"
    "springgreen\0"
    "steelblue\0"
    "tan\0"
    "teal\0"
    "thistle\0"
    "tomato\0"
    "turquoise\0"
    "violet\0"
    "wheat\0"
    "white\0"
    "whitesmoke\0"
    "yellow\0"
    "yellowgreen\0";
static const uint32_t kSvgColors[] = {
    0xf0f8ff, 0xfaebd7, 0x00ffff, 0x7fffd4, 0xf0ffff, 0xf5f5dc, 0xffe4c4,
    0x000000, 0xffebcd, 0x0000ff, 0x8a2be2, 0xa52a2a, 0xdeb887, 0x5f9ea0,
    0x7fff00, 0xd2691e, 0xff7f50, 0x6495ed, 0xfff8dc, 0xdc143c, 0x00ffff,
    0x00008b, 0x008b8b, 0xb8860b, 0xa9a9a9, 0x006400, 0xa9a9a9, 0xbdb76b,
    0x8b008b, 0x556b2f, 0xff8c00, 0x9932cc, 0x8b0000, 0xe9967a, 0x8fbc8f,
    0x483d8b, 0x2f4f4f, 0x2f4f4f, 0x00ced1, 0x9400d3, 0xff1493, 0x00bfff,
    0x696969, 0x696969, 0x1e90ff, 0xb22222, 0xfffaf0, 0x228b22, 0xff00ff,
    0xdcdcdc, 0xf8f8ff, 0xffd700, 0xdaa520, 0x808080, 0x008000, 0xadff2f,
    0x808080, 0xf0fff0, 0xff69b4, 0xcd5c5c, 0x4b0082, 0xfffff0, 0xf0e68c,
    0xe6e6fa, 0xfff0f5, 0x7cfc00, 0xfffacd, 0xadd8e6, 0xf08080, 0xe0ffff,
    0xfafad2, 0xd3d3d3, 0x90ee90, 0xd3d3d3, 0xffb6c1, 0xffa07a, 0x20b2aa,
    0x87cefa, 0x778899, 0x778899, 0xb0c4de, 0xffffe0, 0x00ff00, 0x32cd32,
    0xfaf0e6, 0xff00ff, 0x800000, 0x66cdaa, 0x0000cd, 0xba55d3, 0x9370db,
    0x3cb371, 0x7b68ee, 0x00fa9a, 0x48d1cc, 0xc71585, 0x191970, 0xf5fffa,
    0xffe4e1, 0xffe4b5, 0xffdead, 0x000080, 0xfdf5e6, 0x808000, 0x6b8e23,
    0xffa500, 0xff4500, 0xda70d6, 0xeee8aa, 0x98fb98, 0xafeeee, 0xdb7093,
    0xffefd5, 0xffdab9, 0xcd853f, 0xffc0cb, 0xdda0dd, 0xb0e0e6, 0x800080,
    0x663399, 0xff0000, 0xbc8f8f, 0x4169e1, 0x8b4513, 0xfa8072, 0xf4a460,
    0x2e8b57, 0xfff5ee, 0xa0522d, 0xc0c0c0, 0x87ceeb, 0x6a5acd, 0x708090,
    0x708090, 0xfffafa, 0x00ff7f, 0x4682b4, 0xd2b48c, 0x008080, 0xd8bfd8,
    0xff6347, 0x40e0d0, 0xee82ee, 0xf5deb3, 0xffffff, 0xf5f5f5, 0xffff00,
    0x9acd32};

// "rgb(255, 0, 0)", "rgb(100% 0 0 / 50%)", "rgba(255, 0, 0, .5)".
static bool ParseSvgRgbFunc(Str s, Rgba* out) {
    const char* p = s.s;
    const char* end = s.s + len(s);
    while (p < end && *p != '(') {
        p++;
    }
    float v[4] = {0, 0, 0, 1};
    int n = 0;
    while (p < end && n < 4) {
        p++; // past ( or a separator
        while (p < end && (*p == ' ' || *p == ',' || *p == '/')) {
            p++;
        }
        PathScan sc{p, end};
        if (!ParseNum(&sc, &v[n])) {
            break;
        }
        p = sc.p;
        if (p < end && *p == '%') {
            v[n] *= n < 3 ? 2.55f : 0.01f;
            p++;
        }
        n++;
        if (p < end && *p == ')') {
            break;
        }
        p--; // the loop steps over one character
    }
    if (n < 3) {
        return false;
    }
    v[3] *= 255;
    uint8_t c[4];
    for (int i = 0; i < 4; i++) {
        c[i] = (uint8_t)lroundf(ClampF(v[i], 0, 255));
    }
    *out = Rgba{c[0], c[1], c[2], c[3]};
    return true;
}

// A colour as SVG writes one: "#rgb", "#rrggbb", a name, rgb() or rgba().
static bool ParseSvgColor(Str s, Rgba* out) {
    s = StrTrim(s);
    if (len(s) > 0 && s.s[0] == '#') {
        return (len(s) == 4 || len(s) == 7) && RgbaParseHex(s, out);
    }
    if (base::StrStartsWithI(s, "rgb")) {
        return ParseSvgRgbFunc(s, out);
    }
    int i = SeqStrIndexIS(kSvgColorNames, s);
    if (i < 0) {
        return false;
    }
    uint32_t c = kSvgColors[i];
    *out = Rgba{(uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c, 255};
    return true;
}

// `fill` / `stroke` / `stop-color`, which may be a colour or a reference to
// something the file declared. Only a gradient is followed, and only as far
// as its first stop; url() to anything else -- a pattern, a filter output --
// is no colour, and the shape falls back to the caller's the way a shape that
// named nothing does.
static bool ParseSvgPaint(const SvgIcon* ic, Str v, Rgba* out) {
    if (ParseSvgColor(v, out)) {
        return true;
    }
    if (!ic || len(v) < 6 || !base::StrStartsWithI(v, "url(")) {
        return false;
    }
    const char* p = v.s + 4;
    const char* end = v.s + len(v);
    if (p < end && *p == '#') {
        p++;
    }
    const char* idStart = p;
    while (p < end && *p != ')') {
        p++;
    }
    Str id(idStart, (int)(p - idStart));
    for (int i = 0; i < len(ic->gradients); i++) {
        const SvgGradient& g = ic->gradients[i];
        if (g.hasColor && len(id) > 0 && StrEq(g.id, id)) {
            *out = g.color;
            return true;
        }
    }
    return false;
}

// ─── transform= ───────────────────────────────────────────────────────────
//
// The 2x3 affine SVG writes as `matrix(a b c d e f)`: x' = a*x + c*y + e and
// y' = b*x + d*y + f. Everything else — translate, scale, rotate — is one of
// these, and a list of them is their product, left to right.
//
// A shape's points are transformed as the shape is finished rather than as
// the backend draws it, so the byte stream stays a flat list of coordinates
// and `ExecuteDrawOps` never has to know a matrix exists.

struct SvgMatrix {
    float a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;

    bool IsIdentity() const {
        return a == 1 && b == 0 && c == 0 && d == 1 && e == 0 && f == 0;
    }
};

// `m` applied after `n` — the order a nested <g> composes in, the outer one
// last.
static SvgMatrix MatMul(const SvgMatrix& m, const SvgMatrix& n) {
    SvgMatrix r;
    r.a = m.a * n.a + m.c * n.b;
    r.b = m.b * n.a + m.d * n.b;
    r.c = m.a * n.c + m.c * n.d;
    r.d = m.b * n.c + m.d * n.d;
    r.e = m.a * n.e + m.c * n.f + m.e;
    r.f = m.b * n.e + m.d * n.f + m.f;
    return r;
}

static void MatApply(const SvgMatrix& m, float* x, float* y) {
    float px = *x;
    float py = *y;
    *x = m.a * px + m.c * py + m.e;
    *y = m.b * px + m.d * py + m.f;
}

// "translate(120 0) scale(.1)" and the rest of the list, in order. A function
// this does not know is skipped rather than guessed at — skewX and skewY are
// the two it does not know.
static SvgMatrix ParseTransform(Str s) {
    SvgMatrix out;
    if (!s.s || len(s) <= 0) {
        return out;
    }
    const char* p = s.s;
    const char* end = s.s + len(s);
    while (p < end) {
        while (p < end && (*p == ' ' || *p == ',' || *p == '\t' || *p == '\n' ||
                           *p == '\r')) {
            p++;
        }
        const char* name = p;
        while (p < end && *p != '(') {
            p++;
        }
        if (p >= end) {
            break;
        }
        int nameLen = (int)(p - name);
        p++; // past (
        const char* argStart = p;
        while (p < end && *p != ')') {
            p++;
        }
        PathScan sc{argStart, p};
        if (p < end) {
            p++; // past )
        }
        float v[6] = {};
        int n = 0;
        while (n < 6 && ParseNum(&sc, &v[n])) {
            n++;
        }
        SvgMatrix m;
        Str fn(name, nameLen);
        if (StrEqI(fn, "translate") && n >= 1) {
            m.e = v[0];
            m.f = n >= 2 ? v[1] : 0;
        } else if (StrEqI(fn, "scale") && n >= 1) {
            m.a = v[0];
            m.d = n >= 2 ? v[1] : v[0];
        } else if (StrEqI(fn, "rotate") && n >= 1) {
            float rad = v[0] * 3.14159265358979f / 180.f;
            float cs = cosf(rad);
            float sn = sinf(rad);
            m.a = cs;
            m.b = sn;
            m.c = -sn;
            m.d = cs;
            if (n >= 3) {
                // About a point rather than the origin: move it there, turn,
                // move it back.
                SvgMatrix to;
                to.e = v[1];
                to.f = v[2];
                SvgMatrix back;
                back.e = -v[1];
                back.f = -v[2];
                m = MatMul(to, MatMul(m, back));
            }
        } else if (StrEqI(fn, "matrix") && n >= 6) {
            m.a = v[0];
            m.b = v[1];
            m.c = v[2];
            m.d = v[3];
            m.e = v[4];
            m.f = v[5];
        }
        out = MatMul(out, m);
    }
    return out;
}

// What a shape is filled or stroked with: nothing, a colour it or a container
// named, or the caller's (`has` is false).
struct SvgPaint {
    bool on = false;
    bool has = false;
    Rgba color = {};
};

// `fill` or `stroke` of one tag, over what `paint` inherited. Black on a
// container is read as the caller's colour: it is what drawing programs write
// when nobody chose one -- every window-chrome icon under assets/icons wraps
// its path in <g fill="#000000"> -- and honouring it would pin the title bar's
// buttons black instead of letting the theme colour them.
static void RefinePaint(const SvgIcon* ic, Str tag, const char* name,
                        bool container, SvgPaint* paint) {
    TempStr v = GetPropTemp(tag, name);
    if (!v || StrEqI(v, "inherit")) {
        return;
    }
    *paint = {};
    if (StrEqI(v, "none") || StrEqI(v, "transparent")) {
        return;
    }
    paint->on = true;
    paint->has = ParseSvgPaint(ic, v, &paint->color);
    const Rgba& c = paint->color;
    if (container && paint->has && !c.r && !c.g && !c.b && c.a == 255) {
        paint->has = false;
    }
}

static float RefineOpacity(Str tag, const char* name, float def) {
    TempStr v = GetPropTemp(tag, name);
    if (!v) {
        return def;
    }
    float o = StrToFloatUnchecked(v);
    if (v.s[len(v) - 1] == '%') {
        o *= 0.01f;
    }
    return ClampF(o, 0, 1);
}

// What a container hands down to what is inside it: the transform, and the
// presentation a shape or a <text> inherits. `hasFill` / `fill` are the
// text's, `fillPaint` / `strokePaint` the shapes'.
struct SvgCtx {
    SvgMatrix m;
    SvgPaint fillPaint = {true, false, {}};
    SvgPaint strokePaint;
    float fillOpacity = 1, strokeOpacity = 1;
    // Not inherited in SVG, where the group fades as one picture. Multiplied
    // into what is inside, which differs only where shapes overlap.
    float opacity = 1;
    bool roundCap = false, roundJoin = false;
    float fontSize = 0; // 0: nothing named one, so nothing is drawn
    float x = 0, y = 0;
    float textLength = 0;
    // stroke-width, which shapes inherit; 0 when no container named one
    float strokeW = 0;
    uint32_t anchor = kTextAnchorStart;
    bool bold = false;
    bool hasFill = false;
    Rgba fill = {};
    // filter="url(#blur)": a shields.io badge draws its label three times,
    // twice as a blurred drop shadow underneath. There is no blur here, so
    // the shadows would come out as two hard copies of the word offset by a
    // pixel. The filtered ones are dropped and the plain one is the label.
    bool filtered = false;
};

// The paint of one tag, a container's or a shape's, over what it inherited.
static void RefineCtxPaint(const SvgIcon* ic, Str tag, bool container,
                           SvgCtx* cur) {
    RefinePaint(ic, tag, "fill", container, &cur->fillPaint);
    RefinePaint(ic, tag, "stroke", container, &cur->strokePaint);
    cur->fillOpacity = RefineOpacity(tag, "fill-opacity", cur->fillOpacity);
    cur->strokeOpacity =
        RefineOpacity(tag, "stroke-opacity", cur->strokeOpacity);
    cur->opacity *= RefineOpacity(tag, "opacity", 1);
    TempStr v = GetPropTemp(tag, "stroke-linecap");
    if (v) {
        // There is no square cap here; it ends where a round one does.
        cur->roundCap = StrEqI(v, "round") || StrEqI(v, "square");
    }
    v = GetPropTemp(tag, "stroke-linejoin");
    if (v) {
        cur->roundJoin = StrEqI(v, "round");
    }
    v = GetPropTemp(tag, "stroke-width");
    if (v) {
        float w = StrToFloatUnchecked(v);
        if (w > 0) {
            cur->strokeW = w;
        }
    }
}

// One drawn element is done: where it landed, what it added, and the colours
// it named. Every element gets one, `<line>` and `<polyline>` included — a
// shape that is not on the list is a shape the per-colour encoding would drop.
static void EndShape(SvgIcon* ic, int start, Str tag, const SvgCtx& outer) {
    if (len(ic->ops) <= start) {
        return;
    }
    // The groups this shape sits in, and its own transform after them.
    TempStr own = GetAttrTemp(tag, "transform");
    SvgMatrix full = outer.m;
    if (own) {
        full = MatMul(full, ParseTransform(own));
    }
    if (!full.IsIdentity()) {
        for (int i = start; i < len(ic->ops); i++) {
            SvgOp& o = ic->ops[i];
            if (o.cmd == kClose) {
                continue; // carries no point
            }
            MatApply(full, &o.x, &o.y);
            if (o.cmd == kCubic) {
                MatApply(full, &o.x1, &o.y1);
                MatApply(full, &o.x2, &o.y2);
            }
        }
    }
    SvgShape sh;
    sh.start = start;
    sh.count = len(ic->ops) - start;
    SvgCtx cur = outer;
    RefineCtxPaint(ic, tag, false, &cur);
    sh.fillOpacity = cur.fillOpacity * cur.opacity;
    sh.strokeOpacity = cur.strokeOpacity * cur.opacity;
    sh.fillPath = cur.fillPaint.on && sh.fillOpacity > 0;
    sh.hasFill = cur.fillPaint.has;
    sh.fill = cur.fillPaint.color;
    sh.strokePath = cur.strokePaint.on && sh.strokeOpacity > 0;
    sh.hasStroke = cur.strokePaint.has;
    sh.stroke = cur.strokePaint.color;
    sh.strokeW = cur.strokeW;
    sh.strokeRound = cur.roundCap || cur.roundJoin;
    // The single-path encoding paints the whole file as the root says. A
    // shape that says otherwise, or names a paint at all, is drawn on its own.
    bool fades = (sh.fillPath && sh.fillOpacity < 1) ||
                 (sh.strokePath && sh.strokeOpacity < 1);
    bool strokeDiffers =
        sh.strokePath && (sh.strokeRound != ic->strokeRound ||
                          (sh.strokeW > 0 && sh.strokeW != ic->strokeW));
    if (GetPropTemp(tag, "fill") || GetPropTemp(tag, "stroke") ||
        sh.fillPath != ic->filled || sh.strokePath != ic->stroked ||
        sh.hasFill || sh.hasStroke || fades || strokeDiffers) {
        ic->hasShapePaint = true;
    }
    VecAppend(ic->shapes, sh);
}

// Shapes inside one of these are a definition, not a drawing: a clip path, a
// gradient stop, a filter's input, the contents of <defs>. A file that names
// one and never uses it — a shields.io badge names two — would otherwise
// paint it, which is how a 20-pixel badge grew a stripe down the page.
// A <g> and not a <glyph>: the name has to end where the tag's whitespace or
// its close begins, the same rule IsHiddenContainer applies.
static bool IsGroupTag(const char* name, const char* end) {
    if (end <= name || (name[0] != 'g' && name[0] != 'G')) {
        return false;
    }
    char after = name + 1 < end ? name[1] : ' ';
    return after == ' ' || after == '>' || after == '/' || after == '\t' ||
           after == '\n' || after == '\r';
}

static bool IsHiddenContainer(const char* name, const char* end) {
    static const char* kNames[] = {
        "defs",   "clipPath", "mask",           "filter",        "pattern",
        "symbol", "marker",   "linearGradient", "radialGradient"};
    for (const char* n : kNames) {
        int len = (int)strlen(n);
        if (!base::StrStartsWithI(Str(name, (int)(end - name)), n)) {
            continue;
        }
        // "clipPath" must not match "clipPathUnits": the name ends where
        // the tag's whitespace or its close begins.
        char after = name + len < end ? name[len] : ' ';
        if (after == ' ' || after == '>' || after == '/' || after == '\t' ||
            after == '\n' || after == '\r') {
            return true;
        }
    }
    return false;
}

// The name of a tag, matched whole: "text" must not also match "textPath".
static bool IsTagNamed(const char* name, const char* end, const char* lit) {
    int len = (int)strlen(lit);
    if (!base::StrStartsWithI(Str(name, (int)(end - name)), lit)) {
        return false;
    }
    char after = name + len < end ? name[len] : ' ';
    return after == ' ' || after == '>' || after == '/' || after == '\t' ||
           after == '\n' || after == '\r';
}

// The tag's own attributes over what the container around it said. Every one
// of them inherits in SVG, so an absent attribute leaves the outer value in
// place.
static SvgCtx RefineCtx(const SvgIcon* ic, const SvgCtx& outer, Str tag) {
    SvgCtx cur = outer;
    TempStr tr = GetAttrTemp(tag, "transform");
    if (tr) {
        cur.m = MatMul(cur.m, ParseTransform(tr));
    }
    TempStr value = GetPropTemp(tag, "font-size");
    if (value) {
        float v = StrToFloatUnchecked(value);
        if (v > 0) {
            cur.fontSize = v;
        }
    }
    RefineCtxPaint(ic, tag, true, &cur);
    value = GetPropTemp(tag, "font-weight");
    if (value) {
        cur.bold = StrEqI(value, "bold") || StrToIntUnchecked(value) >= 600;
    }
    value = GetPropTemp(tag, "text-anchor");
    if (value) {
        cur.anchor = StrEqI(value, "middle") ? kTextAnchorMiddle
                     : StrEqI(value, "end")  ? kTextAnchorEnd
                                             : kTextAnchorStart;
    }
    value = GetPropTemp(tag, "fill");
    if (value) {
        Rgba c;
        if (ParseSvgPaint(ic, value, &c)) {
            cur.hasFill = true;
            cur.fill = c;
        }
    }
    value = GetPropTemp(tag, "fill-opacity");
    if (value) {
        float o = StrToFloatUnchecked(value);
        o = ClampF(o, 0, 1);
        cur.fill.a = (uint8_t)lroundf(o * 255.f);
        cur.hasFill = cur.hasFill || o < 1.f;
    }
    tr = GetAttrTemp(tag, "filter");
    if (tr) {
        cur.filtered = true;
    }
    // x/y do not inherit the way the rest do -- a tspan without them
    // continues where the last run left off -- but every file this reads
    // names both on whichever element carries the words.
    value = GetAttrTemp(tag, "x");
    if (value) {
        cur.x = StrToFloatUnchecked(value);
    }
    value = GetAttrTemp(tag, "y");
    if (value) {
        cur.y = StrToFloatUnchecked(value);
    }
    value = GetAttrTemp(tag, "textLength");
    if (value) {
        cur.textLength = StrToFloatUnchecked(value);
    }
    return cur;
}

// The characters between this tag and the next one, as one run. Whitespace
// either side is dropped, so a <text> that only wraps a <tspan> adds nothing.
static void AddTextRun(SvgIcon* ic, const SvgCtx& cur, const char* p,
                       const char* end) {
    const char* q = p;
    while (q < end && *q != '<') {
        q++;
    }
    const char* a = p;
    const char* b = q;
    while (a < b && (*a == ' ' || *a == '\t' || *a == '\n' || *a == '\r')) {
        a++;
    }
    while (b > a &&
           (b[-1] == ' ' || b[-1] == '\t' || b[-1] == '\n' || b[-1] == '\r')) {
        b--;
    }
    if (b <= a || cur.fontSize <= 0 || cur.filtered) {
        return;
    }
    // The transform the containers add up to, applied to the anchor point and
    // to the size: `scale(.1)` on a shields.io badge is what turns font-size
    // 110 into eleven pixels.
    SvgShape sh;
    sh.isText = true;
    sh.text = Str(a, (int)(b - a));
    sh.tx = cur.x;
    sh.ty = cur.y;
    MatApply(cur.m, &sh.tx, &sh.ty);
    float det = cur.m.a * cur.m.d - cur.m.b * cur.m.c;
    float scale = sqrtf(det < 0 ? -det : det);
    if (scale <= 0) {
        scale = 1;
    }
    sh.fontSize = cur.fontSize * scale;
    sh.textLength = cur.textLength * scale;
    sh.textFlags = cur.anchor | (cur.bold ? (uint32_t)kTextBold : 0u);
    sh.hasFill = cur.hasFill;
    sh.fill = cur.fill;
    VecAppend(ic->shapes, sh);
    ic->hasText = true;
    // A string cannot be drawn by the single-path encoding, so the file goes
    // down the per-shape route whether or not anything named a colour.
    ic->hasShapePaint = true;
}

static void ParseSvg(Str xml, SvgIcon* ic) {
    VecReset(ic->ops);
    VecReset(ic->shapes);
    // Nine Lucide icons in ten come out under 32 ops and 16 shapes
    // (`bun cmd/vec-log.ts tests`), so both lists are one allocation.
    VecReserve(ic->ops, 32);
    VecReserve(ic->shapes, 16);
    ic->vbX = 0;
    ic->vbY = 0;
    ic->vbW = 24;
    ic->vbH = 24;
    ic->strokeW = 1;
    // The same defaults the struct declares -- SVG's own: fill black, stroke
    // none. ParseSvg is reached with an icon that has been used before, so
    // every field it reads has to be put back here as well as declared there.
    ic->filled = true;
    ic->stroked = false;
    ic->strokeRound = false;
    ic->hasShapePaint = false;
    ic->hasText = false;
    VecReset(ic->gradients);
    if (!xml.s || len(xml) <= 0) {
        return;
    }
    const char* p = xml.s;
    const char* end = xml.s + len(xml);
    // How deep inside a <defs> / <clipPath> / <mask> / ... we are. Nothing is
    // drawn while this is above zero.
    int hidden = 0;
    // What the containers in force say, innermost last. Deeper than this and
    // the file is doing something no picture does, so the extra groups draw
    // untransformed rather than not at all.
    constexpr int kMaxGroupDepth = 16;
    SvgCtx gstack[kMaxGroupDepth];
    int gdepth = 0;
    // What the <svg> tag itself says.
    SvgCtx rootCtx;
    // The gradient being read, while inside one. Its <stop> children are the
    // only thing a hidden container contributes to the drawing.
    int gradIx = -1;
    while (p < end) {
        if (*p != '<') {
            p++;
            continue;
        }
        p++;
        if (p < end && *p == '/') {
            const char* name = p + 1;
            while (p < end && *p != '>') {
                p++;
            }
            if (hidden > 0 && IsHiddenContainer(name, p)) {
                hidden--;
                if (IsTagNamed(name, p, "linearGradient") ||
                    IsTagNamed(name, p, "radialGradient")) {
                    gradIx = -1;
                }
            } else if (hidden == 0 && gdepth > 0 &&
                       (IsGroupTag(name, p) || IsTagNamed(name, p, "text") ||
                        IsTagNamed(name, p, "tspan"))) {
                gdepth--;
            }
            if (p < end) {
                p++;
            }
            continue;
        }
        if (p < end && *p == '!') {
            // comment / doctype
            while (p + 2 < end &&
                   !(p[0] == '-' && p[1] == '-' && p[2] == '>')) {
                p++;
            }
            p += 3;
            continue;
        }
        const char* tagStart = p;
        while (p < end && *p != '>') {
            p++;
        }
        if (p >= end) {
            break;
        }
        Str tag(tagStart, (int)(p - tagStart));
        bool selfClosing = len(tag) > 0 && tag.s[len(tag) - 1] == '/';
        p++; // skip >

        if (IsHiddenContainer(tagStart, tagStart + len(tag))) {
            if (!selfClosing) {
                // Wherever it is declared, including inside the <defs> that
                // is the usual place for it.
                if (IsTagNamed(tagStart, tagStart + len(tag),
                               "linearGradient") ||
                    IsTagNamed(tagStart, tagStart + len(tag),
                               "radialGradient")) {
                    SvgGradient g;
                    g.id = GetAttrTemp(tag, "id");
                    if (g.id) {
                        VecAppend(ic->gradients, g);
                        gradIx = len(ic->gradients) - 1;
                    }
                }
                hidden++;
            }
            continue;
        }
        if (hidden > 0) {
            // <stop stop-color=..>: the first one is the colour the gradient
            // reduces to, and the rest of what is in here still draws nothing.
            if (gradIx >= 0 && gradIx < len(ic->gradients) &&
                !ic->gradients[gradIx].hasColor &&
                IsTagNamed(tagStart, tagStart + len(tag), "stop")) {
                TempStr stop = GetPropTemp(tag, "stop-color");
                Rgba c;
                if (stop && ParseSvgColor(stop, &c)) {
                    // stop-opacity is what makes a shields.io badge's sheen a
                    // sheen: the gradient laid over the whole plate is #bbb at
                    // a tenth, and reading the colour without the opacity
                    // washes the plate out to grey.
                    stop = GetPropTemp(tag, "stop-opacity");
                    if (stop) {
                        float o = StrToFloatUnchecked(stop);
                        o = ClampF(o, 0, 1);
                        c.a = (uint8_t)lroundf(o * 255.f);
                    }
                    ic->gradients[gradIx].color = c;
                    ic->gradients[gradIx].hasColor = true;
                }
            }
            continue;
        }

        // <g transform=".." fill=".."> hands what it says to what is inside.
        const SvgCtx& outer = gdepth > 0 && gdepth <= kMaxGroupDepth
                                  ? gstack[gdepth - 1]
                                  : rootCtx;
        if (IsGroupTag(tagStart, tagStart + len(tag))) {
            if (!selfClosing) {
                SvgCtx cur = RefineCtx(ic, outer, tag);
                if (gdepth < kMaxGroupDepth) {
                    gstack[gdepth] = cur;
                }
                gdepth++;
            }
            continue;
        }
        // <text> and <tspan> are containers as well: the presentation the
        // outer one names is what the inner one draws with, which is how a
        // GitHub badge writes `<text fill=..><tspan x=.. y=..>CI</tspan>`.
        // The characters that follow the tag, up to the next one, are the run
        // -- an element that holds only another element contributes nothing
        // itself, and the tspan inside it does the drawing.
        bool isText = IsTagNamed(tagStart, tagStart + len(tag), "text");
        bool isTspan = IsTagNamed(tagStart, tagStart + len(tag), "tspan");
        if (isText || isTspan) {
            SvgCtx cur = RefineCtx(ic, outer, tag);
            AddTextRun(ic, cur, p, end);
            if (!selfClosing) {
                if (gdepth < kMaxGroupDepth) {
                    gstack[gdepth] = cur;
                }
                gdepth++;
            }
            continue;
        }
        if (base::StrStartsWithI(tag, "svg")) {
            TempStr viewBox = GetAttrTemp(tag, "viewBox");
            if (viewBox) {
                PathScan s{viewBox.s, viewBox.s + len(viewBox)};
                float a = 0, b = 0, c = 24, d = 24;
                ParseNum(&s, &a);
                ParseNum(&s, &b);
                ParseNum(&s, &c);
                ParseNum(&s, &d);
                ic->vbX = a;
                ic->vbY = b;
                ic->vbW = c > 0 ? c : 24;
                ic->vbH = d > 0 ? d : 24;
            } else {
                // No viewBox: the coordinates are the viewport's, which
                // width and height give. Every lucide icon has one and never
                // reaches this; a badge has neither and drew at 24x24, which
                // scaled an 86-wide file by three and a half.
                float w = AttrF(tag, "width", 0);
                float h = AttrF(tag, "height", 0);
                if (w > 0 && h > 0) {
                    ic->vbW = w;
                    ic->vbH = h;
                }
            }
            SvgCtx cur = RefineCtx(ic, SvgCtx(), tag);
            // Where the picture goes, not where its text does.
            cur.x = cur.y = cur.textLength = 0;
            cur.hasFill = cur.hasFill && cur.fillPaint.has;
            rootCtx = cur;
            if (cur.strokeW > 0) {
                ic->strokeW = cur.strokeW;
            }
            ic->filled = cur.fillPaint.on;
            ic->stroked = cur.strokePaint.on;
            ic->strokeRound = cur.roundCap || cur.roundJoin;
            continue;
        }
        if (base::StrStartsWithI(tag, "path")) {
            TempStr d = GetAttrTemp(tag, "d");
            int start = len(ic->ops);
            if (d) {
                ParsePathD(ic, d);
            }
            EndShape(ic, start, tag, outer);
            continue;
        }
        if (base::StrStartsWithI(tag, "rect")) {
            int start = len(ic->ops);
            float x = AttrF(tag, "x", 0);
            float y = AttrF(tag, "y", 0);
            float w = AttrF(tag, "width", 0);
            float h = AttrF(tag, "height", 0);
            float rx = AttrF(tag, "rx", 0);
            AddRoundRect(ic, x, y, w, h, rx);
            EndShape(ic, start, tag, outer);
            continue;
        }
        if (base::StrStartsWithI(tag, "polyline")) {
            TempStr pts = GetAttrTemp(tag, "points");
            int start = len(ic->ops);
            if (pts) {
                ParsePolyline(ic, pts, false);
            }
            EndShape(ic, start, tag, outer);
            continue;
        }
        if (base::StrStartsWithI(tag, "polygon")) {
            TempStr pts = GetAttrTemp(tag, "points");
            int start = len(ic->ops);
            if (pts) {
                ParsePolyline(ic, pts, true);
            }
            EndShape(ic, start, tag, outer);
            continue;
        }
        if (base::StrStartsWithI(tag, "line")) {
            int start = len(ic->ops);
            float x1 = AttrF(tag, "x1", 0);
            float y1 = AttrF(tag, "y1", 0);
            float x2 = AttrF(tag, "x2", 0);
            float y2 = AttrF(tag, "y2", 0);
            AddMove(ic, x1, y1);
            AddLine(ic, x2, y2);
            EndShape(ic, start, tag, outer);
            continue;
        }
        if (base::StrStartsWithI(tag, "circle")) {
            int start = len(ic->ops);
            float cx = AttrF(tag, "cx", 0);
            float cy = AttrF(tag, "cy", 0);
            float r = AttrF(tag, "r", 0);
            AddRoundRect(ic, cx - r, cy - r, r * 2, r * 2, r);
            EndShape(ic, start, tag, outer);
            continue;
        }
        // No icon under assets/icons has one; a picture from anywhere else
        // may, and it used to be dropped without a word.
        if (base::StrStartsWithI(tag, "ellipse")) {
            int start = len(ic->ops);
            AddEllipse(ic, AttrF(tag, "cx", 0), AttrF(tag, "cy", 0),
                       AttrF(tag, "rx", 0), AttrF(tag, "ry", 0));
            EndShape(ic, start, tag, outer);
            continue;
        }
    }
}

// ─── the file, as bytecode ────────────────────────────────

static void EmitOps(DrawOpsBuilder* b, const SvgIcon* ic, int from, int to) {
    for (int i = from; i < to; i++) {
        const SvgOp& o = ic->ops[i];
        if (o.cmd == kMove) {
            b->MoveTo(o.x, o.y);
        } else if (o.cmd == kLine) {
            b->LineTo(o.x, o.y);
        } else if (o.cmd == kCubic) {
            b->CubicTo(o.x1, o.y1, o.x2, o.y2, o.x, o.y);
        } else if (o.cmd == kClose) {
            b->ClosePath();
        }
    }
}

// The rule `cmd/svg-to-bytecode.ts` implements too. A plain Lucide icon is one
// path in the caller's colour - filled first if the root said
// fill="currentColor", then stroked. A file whose shapes name their own
// colours is a picture, not an icon: each shape is painted on its own, so it
// keeps the colour it asked for and the ones that named none still take the
// caller's.
// Which of the three path ops says "fill this", "stroke this", or both. A
// path that is neither filled nor stroked would draw nothing, and an icon
// that says so is a mistake rather than an instruction, so it is stroked.
static DrawOp PathOp(bool filled, bool stroked) {
    if (filled && stroked) {
        return kOpFillStrokePath;
    }
    return filled ? kOpFillPath : kOpStrokePath;
}

static void EncodeIcon(const SvgIcon* ic, DrawOpsBuilder* b) {
    b->ViewBox(ic->vbX, ic->vbY, ic->vbW, ic->vbH);
    float rootW = ic->strokeW > 0 ? ic->strokeW : 1.f;
    b->StrokeWidth(rootW);
    float curW = rootW;
    if (!ic->hasShapePaint) {
        if (ic->stroked && !ic->strokeRound) {
            b->StrokeRound(false);
        }
        EmitOps(b, ic, 0, len(ic->ops));
        if (ic->filled || ic->stroked) {
            b->Op(PathOp(ic->filled, ic->stroked));
        }
        b->End();
        return;
    }
    bool curRound = true;
    for (int i = 0; i < len(ic->shapes); i++) {
        const SvgShape& sh = ic->shapes[i];
        if (sh.isText) {
            if (sh.hasFill) {
                b->Color(sh.fill);
            }
            b->Text(sh.tx, sh.ty, sh.fontSize, sh.textLength, sh.textFlags,
                    sh.text);
            if (sh.hasFill) {
                b->ColorReset();
            }
            continue;
        }
        if (sh.fillPath) {
            if (sh.hasFill) {
                b->Color(sh.fill);
            }
            if (sh.fillOpacity < 1) {
                b->Opacity(sh.fillOpacity);
            }
            EmitOps(b, ic, sh.start, sh.start + sh.count);
            b->Op(kOpFillPath);
            if (sh.hasFill || sh.fillOpacity < 1) {
                b->ColorReset();
            }
        }
        // A shape may be filled in one colour and drawn in another, and one
        // op carries one colour, so that is two passes over the same points.
        // kOpFillStrokePath is the single-colour case and cannot say this.
        if (sh.strokePath) {
            float w = sh.strokeW > 0 ? sh.strokeW : rootW;
            if (w != curW) {
                b->StrokeWidth(w);
                curW = w;
            }
            if (sh.strokeRound != curRound) {
                b->StrokeRound(sh.strokeRound);
                curRound = sh.strokeRound;
            }
            if (sh.hasStroke) {
                b->Color(sh.stroke);
            }
            if (sh.strokeOpacity < 1) {
                b->Opacity(sh.strokeOpacity);
            }
            EmitOps(b, ic, sh.start, sh.start + sh.count);
            b->Op(kOpStrokePath);
            if (sh.hasStroke || sh.strokeOpacity < 1) {
                b->ColorReset();
            }
        }
    }
    b->End();
}

bool SvgToDrawOps(Str xml, DrawOpsBuilder* out) {
    if (!out) {
        return false;
    }
    Str decoded;
    if (IsGzipEncoded(xml)) {
        if (!ZlibInflate(xml, true, &decoded)) {
            return false;
        }
        xml = decoded;
    }
    SvgIcon ic;
    ParseSvg(xml, &ic);
    bool hasDrawing = len(ic.ops) > 0 || ic.hasText;
    if (hasDrawing) {
        EncodeIcon(&ic, out);
    }
    StrFree(decoded);
    return hasDrawing;
}

// ─── what an asset path draws ──────────────────────────────

// The generated table, looked up. The names are a SeqStrings run rather than
// a pointer per icon, so this is a scan of about nine hundred bytes instead
// of a binary search — which costs nothing that matters, because a path is
// looked up once and `SvgDrawOpsFor` remembers the answer.
const uint8_t* AssetIconFind(Str name, int* lenOut) {
    *lenOut = 0;
    int ix = SeqStrIndex(kAssetIconNames, name);
    if (ix < 0 || ix >= kAssetIconsCount) {
        return nullptr;
    }
    const AssetIcon& e = kAssetIcons[ix];
    *lenOut = e.len;
    return kAssetIconsData + e.offset;
}

const uint8_t* AssetIconForPath(Str assetPath, int* lenOut) {
    *lenOut = 0;
    const char* kDir = "icons/";
    const int kDirLen = 6;
    const int kExtLen = 4; // ".svg"
    if (len(assetPath) <= kDirLen + kExtLen) {
        return nullptr;
    }
    if (!base::StrStartsWithI(assetPath, kDir)) {
        return nullptr;
    }
    Str base(assetPath.s + kDirLen, len(assetPath) - kDirLen - kExtLen);
    if (!base::StrEqI(Str(base.s + len(base), kExtLen), ".svg")) {
        return nullptr;
    }
    return AssetIconFind(base, lenOut);
}

// What an asset path resolved to, looked up once and then remembered. An
// application's own `.svg` is read and converted here; a path that no root
// supplies falls through to the compiled table, and that answer is cached
// too — otherwise every icon would stat the filesystem once a frame.
//
// Big enough to hold the whole icon set and then some. It wraps rather than
// grows, and a wrap frees whatever the slot was holding.
static const int kMaxCache = 128;

struct OpsCache {
    char path[128] = {};
    const uint8_t* data = nullptr;
    int len = 0;
    // False when `data` points into kAssetIconsData, which is not ours to
    // free.
    bool owned = false;
};

static OpsCache gCache[kMaxCache];
static int gCacheN = 0;

struct XmlOpsCache;
static void XmlCacheClear();

void SvgCacheClear() {
    for (int i = 0; i < kMaxCache; i++) {
        if (gCache[i].owned) {
            Free(nullptr, (void*)gCache[i].data);
        }
        gCache[i] = {};
    }
    gCacheN = 0;
    XmlCacheClear();
}

// The slot `assetPath` will live in, emptied and named. The caller has
// already bounded the path, so this always has one to give.
static OpsCache* CacheSlotFor(Str assetPath) {
    if (gCacheN >= kMaxCache) {
        gCacheN = 0; // simple wrap
    }
    OpsCache* e = &gCache[gCacheN++];
    if (e->owned) {
        Free(nullptr, (void*)e->data);
    }
    e->data = nullptr;
    e->len = 0;
    e->owned = false;
    memcpy(e->path, assetPath.s, (size_t)len(assetPath));
    e->path[len(assetPath)] = 0;
    return e;
}

const uint8_t* SvgDrawOpsFor(Str assetPath, int* lenOut) {
    *lenOut = 0;
    if (!assetPath.s || len(assetPath) <= 0 || len(assetPath) > 127) {
        return nullptr;
    }
    for (int i = 0; i < gCacheN; i++) {
        if (gCache[i].data && base::StrEqI(assetPath, gCache[i].path)) {
            *lenOut = gCache[i].len;
            return gCache[i].data;
        }
    }
    // The asset roots first: an application that ships "icons/inbox.svg" of
    // its own means that one, the way Rust's AssetSource does. Only when no
    // root has the file does the compiled-in table answer — which is every
    // lucide icon in a binary shipped without its assets folder beside it.
    Vec<uint8_t> bytes;
    if (AssetsLoadImage(assetPath, &bytes) && len(bytes) > 0) {
        DrawOpsBuilder b;
        if (SvgToDrawOps(Str((const char*)bytes.els, len(bytes)), &b)) {
            uint8_t* buf = AllocArray<uint8_t>(len(b.data));
            if (!buf) {
                return nullptr;
            }
            memcpy(buf, b.data.els, (size_t)len(b.data));
            OpsCache* e = CacheSlotFor(assetPath);
            e->data = buf;
            e->len = len(b.data);
            e->owned = true;
            *lenOut = e->len;
            return e->data;
        }
    }
    int len = 0;
    const uint8_t* built = AssetIconForPath(assetPath, &len);
    if (!built) {
        return nullptr;
    }
    // Remembered as well, so a name the table answers is not a directory
    // walk every time it is drawn.
    OpsCache* e = CacheSlotFor(assetPath);
    e->data = built;
    e->len = len;
    *lenOut = len;
    return built;
}

static bool gSnapStrokes = false;

void SvgSetSnapStrokes(bool on) {
    gSnapStrokes = on;
}

static bool DrawIconOps(PaintCtx* ctx, const uint8_t* ops, int len, float x,
                        float y, float size, Rgba color, float turns) {
    if (!ctx || !ctx->rt || size <= 0 || !ops || len <= 0) {
        return false;
    }
    DrawOpsTarget t;
    t.x = x;
    t.y = y;
    t.w = size;
    t.h = size;
    t.color = color;
    t.turns = turns;
    t.snapStrokes = gSnapStrokes;
    return ExecuteDrawOps(ctx, ops, len, t);
}

bool SvgDrawOps(PaintCtx* ctx, const uint8_t* ops, int len, float x, float y,
                float w, float h, Rgba color, float turns, bool grayscale) {
    if (!ctx || !ctx->rt || w <= 0 || h <= 0 || !ops || len <= 0) {
        return false;
    }
    DrawOpsTarget t;
    t.x = x;
    t.y = y;
    t.w = w;
    t.h = h;
    t.color = color;
    t.turns = turns;
    t.grayscale = grayscale;
    return ExecuteDrawOps(ctx, ops, len, t);
}

bool SvgDraw(PaintCtx* ctx, Str assetPath, float x, float y, float size,
             Rgba color, float turns) {
    int len = 0;
    const uint8_t* ops = SvgDrawOpsFor(assetPath, &len);
    return DrawIconOps(ctx, ops, len, x, y, size, color, turns);
}

// The source-backed half of the cache: `Icon::data` icons, kept by a hash of
// their bytes rather than by name. Smaller than the path cache — an
// application embeds a handful of icons, not a set — and it wraps the same
// way. A hash and the length together stand for the bytes; two different
// icons colliding on both is not a case worth the copy that ruling it out
// would take.
static const int kMaxXmlCache = 32;

struct XmlOpsCache {
    uint64_t hash = 0;
    int xmlLen = 0;
    uint8_t* data = nullptr;
    int len = 0;
};

static XmlOpsCache gXmlCache[kMaxXmlCache];
static int gXmlCacheN = 0;

static uint64_t XmlHash(Str xml) {
    // FNV-1a over the source.
    return Fnv1a64(kFnv1aBasis64, xml.s, (size_t)len(xml));
}

const uint8_t* SvgDrawOpsForXml(Str xml, int* lenOut) {
    *lenOut = 0;
    if (!xml.s || len(xml) <= 0) {
        return nullptr;
    }
    uint64_t hash = XmlHash(xml);
    for (int i = 0; i < kMaxXmlCache; i++) {
        if (gXmlCache[i].data && gXmlCache[i].hash == hash &&
            gXmlCache[i].xmlLen == len(xml)) {
            *lenOut = gXmlCache[i].len;
            return gXmlCache[i].data;
        }
    }
    DrawOpsBuilder b;
    if (!SvgToDrawOps(xml, &b)) {
        return nullptr;
    }
    uint8_t* buf = AllocArray<uint8_t>(len(b.data));
    if (!buf) {
        return nullptr;
    }
    memcpy(buf, b.data.els, (size_t)len(b.data));
    if (gXmlCacheN >= kMaxXmlCache) {
        gXmlCacheN = 0; // simple wrap
    }
    XmlOpsCache* e = &gXmlCache[gXmlCacheN++];
    if (e->data) {
        Free(nullptr, e->data);
    }
    e->hash = hash;
    e->xmlLen = len(xml);
    e->data = buf;
    e->len = len(b.data);
    *lenOut = e->len;
    return e->data;
}

bool SvgDrawXml(PaintCtx* ctx, Str xml, float x, float y, float size,
                Rgba color, float turns) {
    int len = 0;
    const uint8_t* ops = SvgDrawOpsForXml(xml, &len);
    return DrawIconOps(ctx, ops, len, x, y, size, color, turns);
}

static void XmlCacheClear() {
    for (int i = 0; i < kMaxXmlCache; i++) {
        if (gXmlCache[i].data) {
            Free(nullptr, gXmlCache[i].data);
        }
        gXmlCache[i] = {};
    }
    gXmlCacheN = 0;
}

Str IconNamePath(IconName name) {
    switch (name) {
        case IconName::ALargeSmall:
            return StrL("icons/a-large-small.svg");
        case IconName::ArrowLeft:
            return StrL("icons/arrow-left.svg");
        case IconName::ArrowRight:
            return StrL("icons/arrow-right.svg");
        case IconName::ArrowUp:
            return StrL("icons/arrow-up.svg");
        case IconName::ArrowDown:
            return StrL("icons/arrow-down.svg");
        case IconName::Ban:
            return StrL("icons/ban.svg");
        case IconName::CircleAlert:
            return StrL("icons/circle-alert.svg");
        case IconName::RefreshCw:
            return StrL("icons/refresh-cw.svg");
        case IconName::Asterisk:
            return StrL("icons/asterisk.svg");
        case IconName::AtSign:
            return StrL("icons/at-sign.svg");
        case IconName::Bell:
            return StrL("icons/bell.svg");
        case IconName::Building2:
            return StrL("icons/building-2.svg");
        case IconName::Eye:
            return StrL("icons/eye.svg");
        case IconName::EyeOff:
            return StrL("icons/eye-off.svg");
        case IconName::Heart:
            return StrL("icons/heart.svg");
        case IconName::HeartOff:
            return StrL("icons/heart-off.svg");
        case IconName::Maximize:
            return StrL("icons/maximize.svg");
        case IconName::Minimize:
            return StrL("icons/minimize.svg");
        case IconName::Star:
            return StrL("icons/star.svg");
        case IconName::StarFill:
            return StrL("icons/star-fill.svg");
        case IconName::Sun:
            return StrL("icons/sun.svg");
        case IconName::Moon:
            return StrL("icons/moon.svg");
        case IconName::Play:
            return StrL("icons/play.svg");
        case IconName::Map:
            return StrL("icons/map.svg");
        case IconName::Globe:
            return StrL("icons/globe.svg");
        case IconName::Github:
            return StrL("icons/github.svg");
        case IconName::ExternalLink:
            return StrL("icons/external-link.svg");
        case IconName::Inbox:
            return StrL("icons/inbox.svg");
        case IconName::Image:
            return StrL("icons/image.svg");
        case IconName::Bot:
            return StrL("icons/bot.svg");
        case IconName::Cpu:
            return StrL("icons/cpu.svg");
        case IconName::MemoryStick:
            return StrL("icons/memory-stick.svg");
        case IconName::HardDrive:
            return StrL("icons/hard-drive.svg");
        case IconName::Battery:
            return StrL("icons/battery.svg");
        case IconName::BatteryCharging:
            return StrL("icons/battery-charging.svg");
        case IconName::BatteryMedium:
            return StrL("icons/battery-medium.svg");
        case IconName::BatteryFull:
            return StrL("icons/battery-full.svg");
        case IconName::BatteryLow:
            return StrL("icons/battery-low.svg");
        case IconName::BatteryWarning:
            return StrL("icons/battery-warning.svg");
        case IconName::WindowMinimize:
            return StrL("icons/window-minimize.svg");
        case IconName::WindowMaximize:
            return StrL("icons/window-maximize.svg");
        case IconName::WindowRestore:
            return StrL("icons/window-restore.svg");
        case IconName::WindowClose:
            return StrL("icons/window-close.svg");
        case IconName::LayoutDashboard:
            return StrL("icons/layout-dashboard.svg");
        case IconName::Calendar:
            return StrL("icons/calendar.svg");
        case IconName::Folder:
            return StrL("icons/folder.svg");
        case IconName::FolderClosed:
            return StrL("icons/folder-closed.svg");
        case IconName::Settings:
            return StrL("icons/settings.svg");
        case IconName::GalleryVerticalEnd:
            return StrL("icons/gallery-vertical-end.svg");
        case IconName::CircleUser:
            return StrL("icons/circle-user.svg");
        case IconName::User:
            return StrL("icons/user.svg");
        case IconName::PanelLeft:
            return StrL("icons/panel-left.svg");
        case IconName::PanelLeftOpen:
            return StrL("icons/panel-left-open.svg");
        case IconName::PanelLeftClose:
            return StrL("icons/panel-left-close.svg");
        case IconName::PanelRight:
            return StrL("icons/panel-right.svg");
        case IconName::PanelRightOpen:
            return StrL("icons/panel-right-open.svg");
        case IconName::PanelBottom:
            return StrL("icons/panel-bottom.svg");
        case IconName::PanelBottomOpen:
            return StrL("icons/panel-bottom-open.svg");
        case IconName::PanelRightClose:
            return StrL("icons/panel-right-close.svg");
        case IconName::Info:
            return StrL("icons/info.svg");
        case IconName::Inspector:
            return StrL("icons/inspector.svg");
        case IconName::Close:
            return StrL("icons/close.svg");
        case IconName::X:
            return StrL("icons/x.svg");
        case IconName::CircleCheck:
            return StrL("icons/circle-check.svg");
        case IconName::TriangleAlert:
            return StrL("icons/triangle-alert.svg");
        case IconName::CircleX:
            return StrL("icons/circle-x.svg");
        case IconName::Loader:
            return StrL("icons/loader.svg");
        case IconName::LoaderCircle:
            return StrL("icons/loader-circle.svg");
        case IconName::Ellipsis:
            return StrL("icons/ellipsis.svg");
        case IconName::EllipsisVertical:
            return StrL("icons/ellipsis-vertical.svg");
        case IconName::ChevronsUpDown:
            return StrL("icons/chevrons-up-down.svg");
        case IconName::SquareTerminal:
            return StrL("icons/square-terminal.svg");
        case IconName::Mic:
            return StrL("icons/mic.svg");
        case IconName::Square:
            return StrL("icons/square.svg");
        case IconName::Sparkles:
            return StrL("icons/sparkles.svg");
        case IconName::BookOpen:
            return StrL("icons/book-open.svg");
        case IconName::Settings2:
            return StrL("icons/settings-2.svg");
        case IconName::Frame:
            return StrL("icons/frame.svg");
        case IconName::ChartPie:
            return StrL("icons/chart-pie.svg");
        case IconName::Palette:
            return StrL("icons/palette.svg");
        case IconName::File:
            return StrL("icons/file.svg");
        case IconName::FileText:
            return StrL("icons/file-text.svg");
        case IconName::RotateCw:
            return StrL("icons/rotate-cw.svg");
        case IconName::FolderOpen:
            return StrL("icons/folder-open.svg");
        case IconName::ChevronDown:
            return StrL("icons/chevron-down.svg");
        case IconName::ChevronLeft:
            return StrL("icons/chevron-left.svg");
        case IconName::ChevronRight:
            return StrL("icons/chevron-right.svg");
        case IconName::CaseSensitive:
            return StrL("icons/case-sensitive.svg");
        case IconName::WholeWord:
            return StrL("icons/whole-word.svg");
        case IconName::Regex:
            return StrL("icons/regex.svg");
        case IconName::Replace:
            return StrL("icons/replace.svg");
        case IconName::ChevronUp:
            return StrL("icons/chevron-up.svg");
        case IconName::Check:
            return StrL("icons/check.svg");
        case IconName::Search:
            return StrL("icons/search.svg");
        case IconName::Minus:
            return StrL("icons/minus.svg");
        case IconName::Plus:
            return StrL("icons/plus.svg");
        case IconName::Copy:
            return StrL("icons/copy.svg");
        case IconName::Dash:
            return StrL("icons/dash.svg");
        case IconName::Delete:
            return StrL("icons/delete.svg");
        case IconName::Menu:
            return StrL("icons/menu.svg");
        case IconName::Network:
            return StrL("icons/network.svg");
        case IconName::Pause:
            return StrL("icons/pause.svg");
        case IconName::Redo:
            return StrL("icons/redo.svg");
        case IconName::Redo2:
            return StrL("icons/redo-2.svg");
        case IconName::ResizeCorner:
            return StrL("icons/resize-corner.svg");
        case IconName::SortAscending:
            return StrL("icons/sort-ascending.svg");
        case IconName::SortDescending:
            return StrL("icons/sort-descending.svg");
        case IconName::StarOff:
            return StrL("icons/star-off.svg");
        case IconName::ThumbsDown:
            return StrL("icons/thumbs-down.svg");
        case IconName::ThumbsUp:
            return StrL("icons/thumbs-up.svg");
        case IconName::Undo:
            return StrL("icons/undo.svg");
        case IconName::Undo2:
            return StrL("icons/undo-2.svg");
        default:
            return {};
    }
}

// Draws one icon, by asset path or from its markup, into a px-square
// offscreen target and reads it back as BGRA.
static bool SvgRasterizeWith(PaintApp* pa, Str source, bool isXml, int px,
                             Rgba color, uint8_t* outBgra) {
    if (!pa || px <= 0 || !outBgra) {
        return false;
    }
    PaintCtx ctx = {};
    ctx.pa = pa;
    ctx.dpi = 96;
    ctx.viewW = (float)px;
    ctx.viewH = (float)px;
    if (!PaintTargetBeginOffscreen(&ctx, px, px)) {
        return false;
    }
    bool drew = isXml ? SvgDrawXml(&ctx, source, 0, 0, (float)px, color)
                      : SvgDraw(&ctx, source, 0, 0, (float)px, color);
    bool ok = PaintTargetEndOffscreen(&ctx, outBgra);
    return drew && ok;
}

bool SvgRasterize(PaintApp* pa, Str assetPath, int px, Rgba color,
                  uint8_t* outBgra) {
    return SvgRasterizeWith(pa, assetPath, false, px, color, outBgra);
}

bool SvgRasterizeXml(PaintApp* pa, Str xml, int px, Rgba color,
                     uint8_t* outBgra) {
    return SvgRasterizeWith(pa, xml, true, px, color, outBgra);
}

} // namespace gpui
