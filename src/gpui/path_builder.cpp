/* crates/gpui's path builder: the shape a canvas paints.

   A `Path` here is built into the paint context that will record it, so a
   builder cannot hold one: it records the segments and `PathBuilderBuild`
   turns them into a backend path at paint time. The segments live in the
   builder's arena, which is what lets a view build a path once and paint it
   every frame. */

#include "gpui/gpui.h"
#include "gpui/paint.h"

namespace gpui {

// The path builder data is named at namespace scope, not in an anonymous
// namespace: a public class with a member of an internal-linkage type is
// -Wsubobject-linkage, which this tree builds with -Werror.

enum PathSegOp : uint8_t {
    PathSegMove = 0,
    PathSegLine = 1,
    PathSegCubic = 2,
    // A circular arc: centre, radius, start and end angle, direction.
    PathSegArc = 3,
    PathSegClose = 4,
};

struct PathSeg {
    uint8_t op = 0;
    // Move/Line: the point. Cubic: the two controls and the point. Arc: the
    // centre (x, y), the radius, the two angles, and clockwise in `flags`.
    float p[6] = {};
    uint8_t flags = 0;
};

// The builder itself: an arena-owned segment list, which grows by copying into
// a larger block the arena keeps.
struct PathBuilderData {
    Arena* a = nullptr;
    PathSeg* segs = nullptr;
    int count = 0;
    int cap = 0;
    bool stroke = false;
    // Upstream fills with even-odd unless told otherwise.
    bool evenOdd = true;
    // A point that is not finite poisons the whole path: upstream build()
    // answers Err and the caller paints nothing.
    bool nonFinite = false;
    float width = 1;
    float dashOn = 0;
    float dashOff = 0;
    // An arbitrary dash pattern, walked along the flattened outline.
    const float* dashes = nullptr;
    int dashCount = 0;
    StrokeStyle strokeStyle = {};
    Point current = {};
};

// The public type is opaque; the data is the struct above.
struct PathBuilder {
    PathBuilderData* data = nullptr;
};

static PathBuilderData* Data(PathBuilder* b) { return b ? b->data : nullptr; }

// No <cmath> isfinite here: the port treats a value as finite when it equals
// itself, which is false for NaN and true for the infinities.
static bool FinitePt(float x, float y) {
    return x - x == 0.f && y - y == 0.f;
}

static bool Reserve(PathBuilderData* d, int extra) {
    if (d->count + extra <= d->cap) {
        return true;
    }
    int cap = d->cap > 0 ? d->cap : 16;
    while (cap < d->count + extra) {
        cap *= 2;
    }
    PathSeg* segs = (PathSeg*)Alloc(d->a, cap * (int)sizeof(PathSeg));
    if (!segs) {
        return false;
    }
    if (d->segs && d->count > 0) {
        memcpy(segs, d->segs, (size_t)d->count * sizeof(PathSeg));
    }
    d->segs = segs;
    d->cap = cap;
    return true;
}

static PathSeg* Push(PathBuilderData* d, uint8_t op) {
    if (!d || !Reserve(d, 1)) {
        return nullptr;
    }
    PathSeg* s = &d->segs[d->count++];
    *s = PathSeg{};
    s->op = op;
    return s;
}

PathBuilder* PathBuilderNew(Arena* a) {
    if (!a) {
        return nullptr;
    }
    PathBuilderData* d = (PathBuilderData*)Alloc(a, (int)sizeof(PathBuilderData));
    if (!d) {
        return nullptr;
    }
    *d = PathBuilderData{};
    d->a = a;
    PathBuilder* b = (PathBuilder*)Alloc(a, (int)sizeof(PathBuilder));
    if (!b) {
        return nullptr;
    }
    b->data = d;
    return b;
}

PathBuilder* PathBuilderNewStroke(Arena* a, float width) {
    PathBuilder* b = PathBuilderNew(a);
    if (b) {
        b->data->stroke = true;
        b->data->width = width > 0 ? width : 1;
    }
    return b;
}

PathBuilder* PathBuilderMoveTo(PathBuilder* b, Point p) {
    PathBuilderData* d = Data(b);
    if (d && !FinitePt(p.x, p.y)) {
        d->nonFinite = true;
    }
    PathSeg* s = Push(d, PathSegMove);
    if (!s) {
        return b;
    }
    s->p[0] = p.x;
    s->p[1] = p.y;
    d->current = p;
    return b;
}

PathBuilder* PathBuilderLineTo(PathBuilder* b, Point p) {
    PathBuilderData* d = Data(b);
    if (d && !FinitePt(p.x, p.y)) {
        d->nonFinite = true;
    }
    PathSeg* s = Push(d, PathSegLine);
    if (!s) {
        return b;
    }
    s->p[0] = p.x;
    s->p[1] = p.y;
    d->current = p;
    return b;
}

PathBuilder* PathBuilderCurveTo(PathBuilder* b, Point c1, Point c2, Point p) {
    PathBuilderData* d = Data(b);
    if (d && !FinitePt(c1.x, c1.y)) {
        d->nonFinite = true;
    }
    if (d && !FinitePt(c2.x, c2.y)) {
        d->nonFinite = true;
    }
    if (d && !FinitePt(p.x, p.y)) {
        d->nonFinite = true;
    }
    PathSeg* s = Push(d, PathSegCubic);
    if (!s) {
        return b;
    }
    s->p[0] = c1.x;
    s->p[1] = c1.y;
    s->p[2] = c2.x;
    s->p[3] = c2.y;
    s->p[4] = p.x;
    s->p[5] = p.y;
    d->current = p;
    return b;
}

static void PushArc(PathBuilderData* d, Point centre, float radius, float a0,
                    float a1, bool clockwise) {
    PathSeg* s = Push(d, PathSegArc);
    if (!s) {
        return;
    }
    s->p[0] = centre.x;
    s->p[1] = centre.y;
    s->p[2] = radius;
    s->p[3] = a0;
    s->p[4] = a1;
    s->flags = clockwise ? 1 : 0;
}

// SVG's elliptical arc, from the current point to `to`. The circle case is
// exact (the port's arcs are circular); unequal radii take cubic
// approximations, at most a quarter turn each.
PathBuilder* PathBuilderArcTo(PathBuilder* b, Point radii, float rotation,
                              bool largeArc, bool sweep, Point to) {
    PathBuilderData* d = Data(b);
    if (!d) {
        return b;
    }
    Point from = d->current;
    float rx = radii.x < 0 ? -radii.x : radii.x;
    float ry = radii.y < 0 ? -radii.y : radii.y;
    if (rx <= 0 || ry <= 0) {
        return PathBuilderLineTo(b, to);
    }
    // Endpoint to centre parameterization (SVG 1.1, F.6.5), with the x-axis
    // rotation folded in as a transform of the endpoints.
    float cosPhi = cosf(rotation);
    float sinPhi = sinf(rotation);
    float dx2 = (from.x - to.x) * 0.5f;
    float dy2 = (from.y - to.y) * 0.5f;
    float x1p = cosPhi * dx2 + sinPhi * dy2;
    float y1p = -sinPhi * dx2 + cosPhi * dy2;
    float lambda = (x1p * x1p) / (rx * rx) + (y1p * y1p) / (ry * ry);
    if (lambda > 1.f) {
        float scale = sqrtf(lambda);
        rx *= scale;
        ry *= scale;
    }
    float rx2 = rx * rx;
    float ry2 = ry * ry;
    float num = rx2 * ry2 - rx2 * y1p * y1p - ry2 * x1p * x1p;
    float den = rx2 * y1p * y1p + ry2 * x1p * x1p;
    float coef = den > 0 ? sqrtf(num > 0 ? num / den : 0.f) : 0.f;
    if (largeArc == sweep) {
        coef = -coef;
    }
    float cxp = coef * (rx * y1p / ry);
    float cyp = coef * (-(ry * x1p / rx));
    float cx = cosPhi * cxp - sinPhi * cyp + (from.x + to.x) * 0.5f;
    float cy = sinPhi * cxp + cosPhi * cyp + (from.y + to.y) * 0.5f;
    float ux = (x1p - cxp) / rx;
    float uy = (y1p - cyp) / ry;
    float vx = (-x1p - cxp) / rx;
    float vy = (-y1p - cyp) / ry;
    float a0 = atan2f(uy, ux);
    float a1 = atan2f(vy, vx);
    float delta = a1 - a0;
    // Sweep picks the direction; the angle is the unsigned extent.
    while (delta < 0) {
        delta += 6.2831853f;
    }
    if (!sweep) {
        delta -= 6.2831853f;
    }
    if (rx == ry && rotation == 0) {
        PushArc(d, Point{cx, cy}, rx, a0, a0 + delta, sweep);
        d->current = to;
        return b;
    }
    // Elliptical: sample the arc into cubics, a quarter turn at most each.
    int steps = (int)ceilf((delta < 0 ? -delta : delta) / 1.5707963f);
    if (steps < 1) {
        steps = 1;
    }
    float step = delta / (float)steps;
    for (int i = 0; i < steps; i++) {
        float t0 = a0 + step * (float)i;
        float t1 = t0 + step;
        // Control points of a circular arc of the same sweep, then mapped
        // through the ellipse: the standard kappa approximation.
        float k = 4.f / 3.f * tanf((t1 - t0) * 0.25f);
        float cos0 = cosf(t0), sin0 = sinf(t0);
        float cos1 = cosf(t1), sin1 = sinf(t1);
        Point p0 = {cx + rx * cos0 * cosPhi - ry * sin0 * sinPhi,
                    cy + rx * cos0 * sinPhi + ry * sin0 * cosPhi};
        Point p1 = {cx + rx * cos1 * cosPhi - ry * sin1 * sinPhi,
                    cy + rx * cos1 * sinPhi + ry * sin1 * cosPhi};
        Point c1 = {p0.x - k * rx * sin0 * cosPhi - k * ry * cos0 * sinPhi,
                    p0.y - k * rx * sin0 * sinPhi + k * ry * cos0 * cosPhi};
        Point c2 = {p1.x + k * rx * sin1 * cosPhi + k * ry * cos1 * sinPhi,
                    p1.y + k * rx * sin1 * sinPhi - k * ry * cos1 * cosPhi};
        PathBuilderCurveTo(b, c1, c2, i + 1 == steps ? to : p1);
    }
    d->current = to;
    return b;
}

PathBuilder* PathBuilderAddPolygon(PathBuilder* b, const Point* points, int n,
                                   bool closed) {
    if (!b || !points || n <= 0) {
        return b;
    }
    PathBuilderMoveTo(b, points[0]);
    for (int i = 1; i < n; i++) {
        PathBuilderLineTo(b, points[i]);
    }
    if (closed) {
        PathBuilderClose(b);
    }
    return b;
}

PathBuilder* PathBuilderClose(PathBuilder* b) {
    Push(Data(b), PathSegClose);
    return b;
}

PathBuilder* PathBuilderQuadTo(PathBuilder* b, Point control, Point to) {
    PathBuilderData* d = Data(b);
    if (!d) {
        return b;
    }
    // The cubic that is the same curve: the controls sit two thirds of the
    // way from each end toward the quadratic control.
    Point from = d->current;
    Point c1 = {from.x + 2.f / 3.f * (control.x - from.x),
                from.y + 2.f / 3.f * (control.y - from.y)};
    Point c2 = {to.x + 2.f / 3.f * (control.x - to.x),
                to.y + 2.f / 3.f * (control.y - to.y)};
    return PathBuilderCurveTo(b, c1, c2, to);
}

PathBuilder* PathBuilderFillRule(PathBuilder* b, bool evenOdd) {
    PathBuilderData* d = Data(b);
    if (d) {
        d->evenOdd = evenOdd;
    }
    return b;
}

PathBuilder* PathBuilderDash(PathBuilder* b, float on, float off) {
    PathBuilderData* d = Data(b);
    if (d) {
        d->dashOn = on > 0 ? on : 0;
        d->dashOff = off > 0 ? off : 0;
        d->dashes = nullptr;
        d->dashCount = 0;
    }
    return b;
}

PathBuilder* PathBuilderDashArray(PathBuilder* b, const float* dashes, int n) {
    PathBuilderData* d = Data(b);
    if (d && dashes && n > 0) {
        d->dashes = dashes;
        d->dashCount = n;
        d->dashOn = 1;
        d->dashOff = 0;
    }
    return b;
}

PathBuilder* PathBuilderStrokeStyle(PathBuilder* b, LineCap cap,
                                    LineJoin join, float miterLimit) {
    PathBuilderData* d = Data(b);
    if (d) {
        d->strokeStyle.cap = cap;
        d->strokeStyle.join = join;
        d->strokeStyle.miterLimit = miterLimit;
    }
    return b;
}

PathBuilder* PathBuilderTranslate(PathBuilder* b, Point d) {
    PathBuilderData* data = Data(b);
    if (!data) {
        return b;
    }
    for (int i = 0; i < data->count; i++) {
        PathSeg& s = data->segs[i];
        switch (s.op) {
            case PathSegMove:
            case PathSegLine:
                s.p[0] += d.x;
                s.p[1] += d.y;
                break;
            case PathSegCubic:
                s.p[0] += d.x;
                s.p[1] += d.y;
                s.p[2] += d.x;
                s.p[3] += d.y;
                s.p[4] += d.x;
                s.p[5] += d.y;
                break;
            case PathSegArc:
                s.p[0] += d.x;
                s.p[1] += d.y;
                break;
            default:
                break;
        }
    }
    data->current.x += d.x;
    data->current.y += d.y;
    return b;
}

PathBuilder* PathBuilderScale(PathBuilder* b, float factor) {
    PathBuilderData* data = Data(b);
    if (!data) {
        return b;
    }
    for (int i = 0; i < data->count; i++) {
        PathSeg& s = data->segs[i];
        if (s.op == PathSegArc) {
            // An arc stores its centre, radius and two angles; only the centre
            // and the radius are lengths. Scaling all six would square the
            // radius and turn the angles into lengths of their own.
            s.p[0] *= factor;
            s.p[1] *= factor;
            s.p[2] *= factor;
            continue;
        }
        for (int k = 0; k < 6; k++) {
            s.p[k] *= factor;
        }
    }
    data->current.x *= factor;
    data->current.y *= factor;
    return b;
}

PathBuilder* PathBuilderRotate(PathBuilder* b, float degrees) {
    PathBuilderData* data = Data(b);
    if (!data) {
        return b;
    }
    // Screen space is y-down, so a clockwise turn of `degrees` is the usual
    // rotation matrix with its signs swapped: (x, y) -> (x cos - y sin, ...)
    // would be counter-clockwise here.
    float rad = degrees * 3.1415927f / 180.f;
    float cs = cosf(rad);
    float sn = sinf(rad);
    auto turn = [&](float* x, float* y) {
        float nx = *x * cs - *y * sn;
        float ny = *x * sn + *y * cs;
        *x = nx;
        *y = ny;
    };
    for (int i = 0; i < data->count; i++) {
        PathSeg& s = data->segs[i];
        if (s.op == PathSegArc) {
            turn(&s.p[0], &s.p[1]);
            s.p[3] += rad;
            s.p[4] += rad;
            continue;
        }
        int points = s.op == PathSegCubic ? 3 : 1;
        for (int k = 0; k < points; k++) {
            turn(&s.p[k * 2], &s.p[k * 2 + 1]);
        }
    }
    turn(&data->current.x, &data->current.y);
    return b;
}
int PathBuilderSegments(const PathBuilder* b) {
    return b && b->data ? b->data->count : 0;
}

Bounds PathBuilderBounds(const PathBuilder* b) {
    Bounds out = {};
    if (!b || !b->data || b->data->count == 0) {
        return out;
    }
    float minX = 1e30f, minY = 1e30f, maxX = -1e30f, maxY = -1e30f;
    auto take = [&](float x, float y) {
        if (x < minX) minX = x;
        if (y < minY) minY = y;
        if (x > maxX) maxX = x;
        if (y > maxY) maxY = y;
    };
    // An arc's extent is its centre plus the radius; a tighter bound would
    // look at which quadrants it crosses, and a caller only needs a box to
    // paint a gradient across.
    for (int i = 0; i < b->data->count; i++) {
        const PathSeg& s = b->data->segs[i];
        switch (s.op) {
            case PathSegMove:
            case PathSegLine:
                take(s.p[0], s.p[1]);
                break;
            case PathSegCubic:
                take(s.p[0], s.p[1]);
                take(s.p[2], s.p[3]);
                take(s.p[4], s.p[5]);
                break;
            case PathSegArc:
                take(s.p[0] - s.p[2], s.p[1] - s.p[2]);
                take(s.p[0] + s.p[2], s.p[1] + s.p[2]);
                break;
            default:
                break;
        }
    }
    out.x = minX;
    out.y = minY;
    out.w = maxX - minX;
    out.h = maxY - minY;
    return out;
}

Path* PathBuilderBuild(PaintCtx* ctx, const PathBuilder* b) {
    if (!ctx || !b || !b->data || b->data->count == 0 || b->data->nonFinite) {
        return nullptr;
    }
    // Winding is the opposite of even-odd: PathNew's flag picks nonzero.
    Path* p = PathNew(ctx, !b->data->evenOdd);
    if (!p) {
        return nullptr;
    }
    for (int i = 0; i < b->data->count; i++) {
        const PathSeg& s = b->data->segs[i];
        switch (s.op) {
            case PathSegMove:
                PathMoveTo(p, s.p[0], s.p[1]);
                break;
            case PathSegLine:
                PathLineTo(p, s.p[0], s.p[1]);
                break;
            case PathSegCubic:
                PathCubicTo(p, s.p[0], s.p[1], s.p[2], s.p[3], s.p[4], s.p[5]);
                break;
            case PathSegArc:
                PathArcTo(p, s.p[0], s.p[1], s.p[2], s.p[3], s.p[4],
                          (s.flags & 1) != 0);
                break;
            case PathSegClose:
                PathClose(p);
                break;
            default:
                break;
        }
    }
    return p;
}

void PathBuilderPaint(PaintCtx* ctx, const PathBuilder* b, Background bg) {
    if (!ctx || !b || !b->data) {
        return;
    }
    if (b->data->stroke && b->data->dashOn > 0 && !BackgroundIsSolid(bg)) {
        // A dashed gradient stroke is not a thing the backends draw; the
        // colour is the only form the dash toggle uses.
        return;
    }
    if (b->data->stroke && b->data->dashOn > 0) {
        // A dash pattern is lengths along the outline, so every segment is
        // flattened first and then walked as a polyline: a curve or an arc
        // takes its share of the pattern instead of being dropped, and a
        // closed path dashes its closing side too.
        // The pattern: an explicit array when there is one, else the two
        // numbers PathBuilderDash takes. An odd length repeats, as SVG says,
        // and the walk carries across segments so a curve's dashes are one
        // continuous pattern rather than one per sampled line.
        float pair[2] = {b->data->dashOn, b->data->dashOff};
        const float* pat = b->data->dashes ? b->data->dashes : pair;
        int patN = b->data->dashes ? b->data->dashCount : 2;
        int pi = 0;
        float remain = pat[0] > 0 ? pat[0] : 0.001f;
        bool on = true;
        const float w = b->data->width;
        Point prev = {};
        Point start = {};
        bool subpath = false;
        auto line = [&](Point to) {
            if (!subpath) {
                prev = to;
                subpath = true;
                return;
            }
            float dx = to.x - prev.x;
            float dy = to.y - prev.y;
            float len = sqrtf(dx * dx + dy * dy);
            float t0 = 0;
            while (len > 0 && t0 < len) {
                float step = remain < (len - t0) ? remain : (len - t0);
                float t1 = t0 + step;
                if (on && step > 0) {
                    CanvasLine(ctx, prev.x + dx * (t0 / len),
                               prev.y + dy * (t0 / len),
                               prev.x + dx * (t1 / len),
                               prev.y + dy * (t1 / len), w, bg.color, nullptr);
                }
                t0 = t1;
                remain -= step;
                if (remain <= 0.0001f) {
                    pi = (pi + 1) % patN;
                    remain = pat[pi] > 0 ? pat[pi] : 0.001f;
                    on = !on;
                }
            }
            prev = to;
        };

        for (int i = 0; i < b->data->count; i++) {
            const PathSeg& s = b->data->segs[i];
            switch (s.op) {
                case PathSegMove:
                    prev = Point{s.p[0], s.p[1]};
                    start = prev;
                    subpath = true;
                    break;
                case PathSegLine:
                    line(Point{s.p[0], s.p[1]});
                    break;
                case PathSegCubic:
                    // The cubic's own control points, sampled densely enough
                    // that the dashes follow the curve rather than its chord.
                    for (int k = 1; k <= 16; k++) {
                        float t = (float)k / 16.f;
                        float u = 1.f - t;
                        Point from = prev;
                        float x = u * u * u * from.x +
                                  3.f * u * u * t * s.p[0] +
                                  3.f * u * t * t * s.p[2] + t * t * t * s.p[4];
                        float y = u * u * u * from.y +
                                  3.f * u * u * t * s.p[1] +
                                  3.f * u * t * t * s.p[3] + t * t * t * s.p[5];
                        line(Point{x, y});
                    }
                    break;
                case PathSegArc: {
                    float cx = s.p[0], cy = s.p[1], r = s.p[2];
                    float a0 = s.p[3], a1 = s.p[4];
                    bool cw = (s.flags & 1) != 0;
                    float sweep = a1 - a0;
                    int steps = (int)(fabsf(sweep) / 0.19635f) + 1;  // ~11 deg
                    for (int k = 1; k <= steps; k++) {
                        float a = a0 + sweep * ((float)k / (float)steps);
                        line(Point{cx + r * cosf(a), cy + r * sinf(a)});
                    }
                    (void)cw;
                    break;
                }
                case PathSegClose:
                    if (subpath) {
                        line(start);
                        prev = start;
                    }
                    break;
                default:
                    break;
            }
        }
        return;
    }
    Path* p = PathBuilderBuild(ctx, b);
    if (!p) {
        return;
    }
    bool gradient = !BackgroundIsSolid(bg);
    if (gradient) {
        // The axis comes from the background's angle over the path's own
        // bounds, as a fill's does over its box, and the two stops become the
        // sub-line between their percentages: with two stops, a `from` at 0.7
        // starts the colour there instead of at 0.
        Bounds box = PathBuilderBounds(b);
        Point g0 = {}, g1 = {};
        BackgroundLine(bg, box, &g0, &g1);
        float dx = g1.x - g0.x;
        float dy = g1.y - g0.y;
        Point a = {g0.x + dx * bg.from.percentage,
                   g0.y + dy * bg.from.percentage};
        Point c = {g0.x + dx * bg.to.percentage,
                   g0.y + dy * bg.to.percentage};
        if (b->data->stroke) {
            PathStrokeGradientStyled(ctx, p, b->data->width, a.x, a.y, c.x,
                                     c.y, bg.from.color, bg.to.color,
                                     b->data->strokeStyle, 0, 0);
        } else {
            PathFillGradient(ctx, p, a.x, a.y, c.x, c.y, bg.from.color,
                             bg.to.color, 0, 0);
        }
    } else if (b->data->stroke) {
        PathStrokeStyled(ctx, p, b->data->width, bg.color,
                         b->data->strokeStyle, 0, 0);
    } else {
        PathFill(ctx, p, bg.color);
    }
    PathFree(p);
}

}  // namespace gpui
