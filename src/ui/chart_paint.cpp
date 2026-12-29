/* The series charts' element — crates/ui/src/chart

   AreaChart, LineChart, BarChart, CandlestickChart, RadarChart and
   ScatterChart build one element: a gpui canvas (CanvasEl) carrying a
   ChartSeries, which DrawChart paints — the axes, the grid, the marks and,
   for a chart that takes the pointer, the hover overlay. Rust's charts are
   Plot implementations that PlotElement paints over gpui's canvas; gpui
   itself has no chart. */

#include "ui/chart.h"
#include "ui/plot.h"
#include "ui/badge.h"
#include "ui/theme.h"
#include "base/motion.h"
#include "gpui/paint.h"

#include <math.h>

namespace gpui {

namespace component {

// bar_chart.rs nice_extent: keep the tick count and widen the data range
// until it fits an even, rounded step.
static void NiceBarValueExtent(float* low, float* high, int tickCount) {
    float span = *high - *low;
    float steps = (float)(tickCount > 2 ? tickCount - 1 : 1);
    // Every value is the same (zero, since the extent always holds zero), so
    // there is no span to scale: give each tick a step of one instead of an
    // empty domain that places no bar at all.
    if (span == 0 && isfinite(*low)) {
        *high = *low + steps;
        return;
    }
    if (!(span > 0) || !isfinite(span)) return;
    float power = powf(10.f, floorf(log10f(span / steps)));
    if (!(power > 0)) return;
    for (float factor : {1.f, 2.f, 2.5f, 5.f, 10.f}) {
        float step = factor * power;
        float lo = floorf(*low / step) * step;
        float hi = ceilf(*high / step) * step;
        float used = (hi - lo) / step;
        if (used <= steps + 1e-3f) {
            float spare = (steps - roundf(used)) * step;
            if (lo < 0 && hi <= 0) {
                lo -= spare;
            } else {
                hi += spare;
            }
            *low = lo;
            *high = hi;
            return;
        }
    }
}

// candlestick_chart.rs has_quote: whether every price of candle `i` is a
// number.
static bool ChartHasQuote(const ChartSeries& c, int i) {
    const float* prices[4] = {c.ys, c.opens, c.highs, c.lows};
    for (const float* price : prices) {
        if (price && !isfinite(price[i])) {
            return false;
        }
    }
    return true;
}

bool ChartNextLineSegment(const float* values, int n, int* at, int* first,
                          int* last) {
    int i = *at;
    while (values && i < n) {
        if (!isfinite(values[i])) {
            i++;
            continue;
        }
        int start = i;
        while (i < n && isfinite(values[i])) {
            i++;
        }
        if (i - start > 1) {
            *at = i;
            *first = start;
            *last = i - 1;
            return true;
        }
    }
    *at = n;
    return false;
}

// The value domain a chart's y axis is scaled to: what the caller named, or
// the extent of the data — which is what a ScaleLinear over it comes to.
void ChartValueDomain(const ChartSeries& c, float* outMin, float* outMax) {
    if (c.pinnedDomain && c.kind == ChartKind::Candlestick) {
        float lo = c.domainMin;
        float hi = c.domainMax;
        if (lo > hi) {
            float swap = lo;
            lo = hi;
            hi = swap;
        }
        *outMin = lo;
        *outMax = hi;
        return;
    }
    if (c.domainMin != 0 || c.domainMax != 0) {
        *outMin = c.domainMin;
        *outMax = c.domainMax;
        return;
    }
    float lo = 0;
    float hi = 0;
    if (c.kind == ChartKind::Bar) {
        ChartBarDataExtent(c, &lo, &hi);
        NiceBarValueExtent(&lo, &hi, c.valueTickCount);
        *outMin = lo;
        *outMax = hi;
        return;
    }
    // Bars always include zero, even when every sample is negative.
    bool seen = false;
    for (int i = 0; i < c.n; i++) {
        // quote_bounds: a quote is checked as a whole before it extends the
        // domain. The lines over it have prices of their own.
        bool quoted = c.kind != ChartKind::Candlestick || ChartHasQuote(c, i);
        const float* series[4] = {c.ys, c.opens, c.highs, c.lows};
        for (int k = quoted ? 0 : 4; k < 4 + c.nMore; k++) {
            const float* ys = k < 4 ? series[k] : c.more[k - 4].ys;
            if (!ys) {
                continue;
            }
            float v = ys[i];
            if (!isfinite(v)) {
                continue;
            }
            if (!seen || v < lo) {
                lo = v;
            }
            if (!seen || v > hi) {
                hi = v;
            }
            seen = true;
        }
    }
    if (!seen || hi <= lo) {
        *outMin = 0;
        *outMax = hi > 0 ? hi : 1;
        return;
    }
    // A candle keeps the exact extent of its quotes and price lines.
    // A line and an area take ChartPointValueScale instead.
    if (c.kind == ChartKind::Candlestick) {
        *outMin = lo;
        *outMax = hi;
        return;
    }
    *outMin = lo > 0 ? 0 : lo;
    *outMax = hi;
}

void ChartRadarDomain(const ChartSeries& c, float* outMin, float* outMax) {
    float lo = 0;
    float hi = 0;
    ChartValueDomain(c, &lo, &hi);
    // "The domain includes zero so non-negative data starts at the center"
    // — radar_chart.rs chains a zero into the scale's domain, so the
    // smallest value is a short spoke rather than a point on the hub.
    *outMin = lo > 0 ? 0 : lo;
    *outMax = hi < 0 ? 0 : hi;
}

float ChartRadarFraction(float lo, float hi, float v) {
    float t = hi > lo ? (v - lo) / (hi - lo) : 0.f;
    return t < 0 ? 0 : (t > 1 ? 1 : t);
}

// StrokeStyle, as the run of segments after the opening move_to. Natural is
// the Catmull-Rom the plot draws by default, turned into the cubic Beziers a
// path can carry; StepAfter holds each value until the next point's x, and
// leaves off the last riser the way Rust's windows(2) loop does.
// The finite samples, in order. A NaN or an infinity has no position, so it
// is left out and the line continues through the samples that do.
template <typename FX, typename FY>
static void ChartRun(Path* p, const ChartSeries& c, FX Xat, FY Yat,
                     const float* ys, int n) {
    int* ix = (int*)Alloc(GetTempArena(), n * (int)sizeof(int));
    int m = 0;
    for (int i = 0; i < n; i++) {
        if (isfinite(ys[i])) {
            ix[m++] = i;
        }
    }
    if (m < 2) {
        return;
    }
    if (c.strokeStyle == ChartStroke::Linear) {
        for (int i = 1; i < m; i++) {
            PathLineTo(p, Xat(ix[i]), Yat(ys[ix[i]]));
        }
        return;
    }
    if (c.strokeStyle == ChartStroke::StepAfter) {
        for (int i = 0; i + 1 < m; i++) {
            PathLineTo(p, Xat(ix[i + 1]), Yat(ys[ix[i]]));
            if (i < m - 2) {
                PathLineTo(p, Xat(ix[i + 1]), Yat(ys[ix[i + 1]]));
            }
        }
        return;
    }
    for (int i = 0; i + 1 < m; i++) {
        int i0 = i == 0 ? 0 : i - 1;
        int i3 = i + 2 < m ? i + 2 : m - 1;
        float x0 = Xat(ix[i0]), y0 = Yat(ys[ix[i0]]);
        float x1 = Xat(ix[i]), y1 = Yat(ys[ix[i]]);
        float x2 = Xat(ix[i + 1]), y2 = Yat(ys[ix[i + 1]]);
        float x3 = Xat(ix[i3]), y3 = Yat(ys[ix[i3]]);
        PathCubicTo(p, x1 + (x2 - x0) / 6.f, y1 + (y2 - y0) / 6.f,
                    x2 - (x3 - x1) / 6.f, y2 - (y3 - y1) / 6.f, x2, y2);
    }
}

// ScaleBand: every one of n points takes a band of the width w, with the
// padding between them coming off each one. A bar or candle chart lays its
// marks, its tooltip and its labels out on it.
static ScaleBand ChartBandScale(const ChartSeries& c, int n, float w) {
    const float range[2] = {0.f, w};
    float cap = c.maxBandWidth;
    if (c.kind == ChartKind::Bar) {
        // max_band_width limits each bar, so a group may be wider than one.
        cap *= ChartBarBarsPerBand(c);
    }
    ScaleBand band =
        ScaleBand::New(n, range, 2).BandCount(c.bandCount).MaxBandWidth(cap);
    band.paddingInner = c.bandPadding;
    band.paddingOuter = c.bandPaddingOuter;
    return band;
}

static const float kBarGroupGap = 0.1f;
static const float kBarTextGap = 2.f;
static const float kBarTextHeight = 12.f;
static const float kBarAxisGap = 18.f;

static int ChartBarSeriesCount(const ChartSeries& c) {
    return 1 + (c.nMore > 0 ? c.nMore : 0);
}

static const float* ChartBarSeriesYs(const ChartSeries& c, int series) {
    if (series <= 0) {
        return c.ys;
    }
    return series - 1 < c.nMore ? c.more[series - 1].ys : nullptr;
}

static bool ChartBarSeriesHasLabels(const ChartSeries& c, int series) {
    if (series <= 0) {
        return c.barLabels;
    }
    return series - 1 < c.nMore && c.more[series - 1].barLabels;
}

static Rgba ChartBarSeriesFill(const ChartSeries& c, int series, int index) {
    if (series <= 0) {
        if (c.barGradient) {
            return c.barGradientDiagonal ? c.stroke : c.barFillFrom;
        }
        return c.barFills ? c.barFills[index] : c.stroke;
    }
    if (series - 1 >= c.nMore) {
        return c.stroke;
    }
    const ChartSeriesExtra& extra = c.more[series - 1];
    if (extra.barGradient) {
        return extra.barGradientDiagonal ? extra.stroke : extra.barFillFrom;
    }
    if (extra.barFills) {
        return extra.barFills[index];
    }
    return extra.stroke;
}

void ChartBarDataExtent(const ChartSeries& c, float* outMin, float* outMax) {
    float lo = 0;
    float hi = 0;
    int seriesN = ChartBarSeriesCount(c);
    for (int i = 0; i < c.n; i++) {
        float below = 0;
        float above = 0;
        for (int s = 0; s < seriesN; s++) {
            const float* ys = ChartBarSeriesYs(c, s);
            if (!ys || !isfinite(ys[i])) {
                continue;
            }
            float v = ys[i];
            float valueBelow = v < 0 ? v : 0;
            float valueAbove = v > 0 ? v : 0;
            if (c.barStacked) {
                below += valueBelow;
                above += valueAbove;
            } else {
                if (valueBelow < below) {
                    below = valueBelow;
                }
                if (valueAbove > above) {
                    above = valueAbove;
                }
            }
        }
        if (below < lo) {
            lo = below;
        }
        if (above > hi) {
            hi = above;
        }
    }
    if (outMin) {
        *outMin = lo;
    }
    if (outMax) {
        *outMax = hi;
    }
}

float ChartBarBarsPerBand(const ChartSeries& c) {
    if (c.barStacked) {
        return 1.f;
    }
    int n = ChartBarSeriesCount(c);
    int gaps = n - 1;
    return (float)n + (float)gaps * kBarGroupGap;
}

bool ChartBarHasOuterLabels(const ChartSeries& c) {
    if (c.barStacked) {
        return false;
    }
    int seriesN = ChartBarSeriesCount(c);
    for (int s = 0; s < seriesN; s++) {
        if (ChartBarSeriesHasLabels(c, s)) {
            return true;
        }
    }
    return false;
}

bool ChartBarHasBarsOnBothSides(const ChartSeries& c) {
    if (ChartBarSeriesCount(c) == 1) {
        return false;
    }
    float lo = 0;
    float hi = 0;
    ChartBarDataExtent(c, &lo, &hi);
    return lo < 0 && hi > 0;
}

float ChartBarLabelAxisGap(const ChartSeries& c) {
    if (!c.xAxis) {
        return 0;
    }
    if (ChartBarHasBarsOnBothSides(c) && ChartBarHasOuterLabels(c)) {
        return kBarAxisGap + kBarTextHeight;
    }
    return kBarAxisGap;
}

bool ChartStackLabelFits(bool horizontal, float length, float thickness,
                         float textWidth) {
    float along = horizontal ? textWidth : 10.f;
    float across = horizontal ? 10.f : textWidth;
    return along + kBarTextGap * 2.f <= length && across <= thickness;
}

static float ChartBarValueT(float value, float lo, float hi) {
    float t = hi > lo ? (value - lo) / (hi - lo) : 0.f;
    return t < 0 ? 0 : (t > 1 ? 1 : t);
}

static void ChartBarFrameFromEnds(const ChartSeries& c, ChartBarFrame* bar,
                                  float x, float y, float w, float plotH,
                                  float rowBand, float rowValue, float farGap) {
    bool horizontal =
        c.barAlign == BarAlign::Left || c.barAlign == BarAlign::Right;
    float lo = bar->base < bar->end ? bar->base : bar->end;
    float len = fabsf(bar->end - bar->base);
    if (horizontal) {
        float scale = plotH / (w > 0 ? w : 1);
        bar->x = lo;
        bar->w = len;
        bar->y = y + (bar->cross - x) * scale;
        bar->h = bar->width * scale;
        if (bar->h < 1) {
            bar->h = 1;
        }
    } else {
        bar->x = bar->cross;
        bar->w = bar->width;
        bar->y = lo;
        bar->h = len;
    }
    (void)rowBand;
    (void)rowValue;
    (void)farGap;
}

static float ChartBarPixel(const ChartSeries& c, float value, float lo,
                           float hi, float x, float y, float w, float plotH,
                           float rowBand, float rowValue, float farGap) {
    float t = ChartBarValueT(value, lo, hi);
    bool horizontal =
        c.barAlign == BarAlign::Left || c.barAlign == BarAlign::Right;
    if (horizontal) {
        float ax = x + (c.barAlign == BarAlign::Left ? rowBand : rowValue);
        float aw = w - rowBand - rowValue;
        if (aw < 1) {
            aw = 1;
        }
        return c.barAlign == BarAlign::Left ? ax + aw * t : ax + aw - aw * t;
    }
    float span = plotH - farGap;
    return c.barAlign == BarAlign::Top ? y + farGap + span * t
                                       : y + plotH - span * t;
}

int ChartLayoutBars(const ChartSeries& c, int index, float x, float y, float w,
                    float plotH, float rowBand, float rowValue,
                    ChartBarFrame* out, int cap) {
    if (!out || cap <= 0 || index < 0 || index >= c.n || !c.ys) {
        return 0;
    }
    float lo = 0;
    float hi = 0;
    ChartValueDomain(c, &lo, &hi);
    float farGap = ChartBarHasOuterLabels(c) ? kBarTextHeight : 10.f;
    ScaleBand band = ChartBandScale(c, c.n, w);
    float bandTick = 0;
    if (!band.Tick(index, &bandTick)) {
        return 0;
    }
    float bandWidth = band.BandWidth();
    float barsPer = ChartBarBarsPerBand(c);
    float barWidth = barsPer > 0 ? bandWidth / barsPer : bandWidth;
    float zero = 0;
    int seriesN = ChartBarSeriesCount(c);
    bool lone = seriesN == 1;
    float above = 0;
    float below = 0;
    int n = 0;
    for (int s = 0; s < seriesN && n < cap; s++) {
        const float* ys = ChartBarSeriesYs(c, s);
        if (!ys) {
            continue;
        }
        float value = ys[index];
        if (!isfinite(value)) {
            if (!lone) {
                continue;
            }
            value = 0;
        }
        float from = 0;
        float to = value;
        if (c.barStacked) {
            float* total = value < 0 ? &below : &above;
            from = *total;
            *total = from + value;
            to = *total;
        } else if (s == 0 && c.bases) {
            from = c.bases[index];
            to = value;
        }
        float basePx = ChartBarPixel(c, from, lo, hi, x, y, w, plotH, rowBand,
                                     rowValue, farGap);
        float endPx = ChartBarPixel(c, to, lo, hi, x, y, w, plotH, rowBand,
                                    rowValue, farGap);
        if (!c.barStacked && c.barMinLength > 0) {
            float zeroPx = ChartBarPixel(c, zero, lo, hi, x, y, w, plotH,
                                         rowBand, rowValue, farGap);
            endPx = BarExtendToMinLength(endPx, zeroPx, to < from, c.barAlign,
                                         c.barMinLength);
        }
        float cross = x + bandTick;
        if (!c.barStacked) {
            cross += (float)s * barWidth * (1.f + kBarGroupGap);
        }
        ChartBarFrame bar = {};
        bar.series = s;
        bar.from = from;
        bar.to = to;
        bar.base = basePx;
        bar.end = endPx;
        bar.cross = cross;
        bar.width = barWidth;
        bar.radii = {c.barRadius, c.barRadius, c.barRadius, c.barRadius};
        ChartBarFrameFromEnds(c, &bar, x, y, w, plotH, rowBand, rowValue,
                              farGap);
        out[n++] = bar;
    }
    if (c.barStacked && n > 0) {
        float stackLo = out[0].base < out[0].end ? out[0].base : out[0].end;
        float stackHi = out[0].base > out[0].end ? out[0].base : out[0].end;
        for (int i = 1; i < n; i++) {
            float a = out[i].base < out[i].end ? out[i].base : out[i].end;
            float b = out[i].base > out[i].end ? out[i].base : out[i].end;
            if (a < stackLo) {
                stackLo = a;
            }
            if (b > stackHi) {
                stackHi = b;
            }
        }
        bool horizontal =
            c.barAlign == BarAlign::Left || c.barAlign == BarAlign::Right;
        for (int i = 0; i < n; i++) {
            float a = out[i].base < out[i].end ? out[i].base : out[i].end;
            float b = out[i].base > out[i].end ? out[i].base : out[i].end;
            if (a > stackLo) {
                if (horizontal) {
                    out[i].radii.tl = 0;
                    out[i].radii.bl = 0;
                } else {
                    out[i].radii.tl = 0;
                    out[i].radii.tr = 0;
                }
            }
            if (b < stackHi) {
                if (horizontal) {
                    out[i].radii.tr = 0;
                    out[i].radii.br = 0;
                } else {
                    out[i].radii.bl = 0;
                    out[i].radii.br = 0;
                }
            }
        }
    }
    return n;
}

static void FillBarCorners(PaintCtx* ctx, const ChartBarFrame& bar, Rgba fill) {
    if (bar.w <= 0 || bar.h <= 0) {
        return;
    }
    if (bar.radii.IsUniform()) {
        FillRound(ctx, bar.x, bar.y, bar.w, bar.h, bar.radii.tl, fill);
        return;
    }
    Path* p = PathNew(ctx, true);
    if (!p) {
        return;
    }
    float tl = ClampRadius(bar.radii.tl, bar.w, bar.h);
    float tr = ClampRadius(bar.radii.tr, bar.w, bar.h);
    float br = ClampRadius(bar.radii.br, bar.w, bar.h);
    float bl = ClampRadius(bar.radii.bl, bar.w, bar.h);
    PathMoveTo(p, bar.x + tl, bar.y);
    PathLineTo(p, bar.x + bar.w - tr, bar.y);
    if (tr > 0) {
        PathArcTo(p, bar.x + bar.w - tr, bar.y + tr, tr, -1.5707963f, 0, true);
    }
    PathLineTo(p, bar.x + bar.w, bar.y + bar.h - br);
    if (br > 0) {
        PathArcTo(p, bar.x + bar.w - br, bar.y + bar.h - br, br, 0, 1.5707963f,
                  true);
    }
    PathLineTo(p, bar.x + bl, bar.y + bar.h);
    if (bl > 0) {
        PathArcTo(p, bar.x + bl, bar.y + bar.h - bl, bl, 1.5707963f, 3.1415926f,
                  true);
    }
    PathLineTo(p, bar.x, bar.y + tl);
    if (tl > 0) {
        PathArcTo(p, bar.x + tl, bar.y + tl, tl, 3.1415926f, 4.7123889f, true);
    }
    PathClose(p);
    PathFill(ctx, p, fill);
    PathFree(p);
}

static void DrawBarFrame(PaintCtx* ctx, const ChartSeries& c, int index,
                         ChartBarFrame bar, float x, float y, float w,
                         float plotH, float lo, float hi, float appear,
                         float rowBand, float rowValue) {
    // Appear grows every end out of the zero line together.
    if (appear < 1.f) {
        float farGap = ChartBarHasOuterLabels(c) ? kBarTextHeight : 10.f;
        float zeroPx = ChartBarPixel(c, 0, lo, hi, x, y, w, plotH, rowBand,
                                     rowValue, farGap);
        bar.base = zeroPx + (bar.base - zeroPx) * appear;
        bar.end = zeroPx + (bar.end - zeroPx) * appear;
        ChartBarFrameFromEnds(c, &bar, x, y, w, plotH, rowBand, rowValue,
                              farGap);
    }
    bool horizontal =
        c.barAlign == BarAlign::Left || c.barAlign == BarAlign::Right;
    float t = ChartBarValueT(bar.to, lo, hi);
    Rgba fill = ChartBarSeriesFill(c, bar.series, index);
    bool gradient =
        bar.series <= 0 ? c.barGradient : c.more[bar.series - 1].barGradient;
    if (gradient) {
        Rgba from = bar.series <= 0 ? c.barFillFrom
                                    : c.more[bar.series - 1].barFillFrom;
        Rgba to =
            bar.series <= 0 ? c.barFillTo : c.more[bar.series - 1].barFillTo;
        bool perBar = bar.series <= 0
                          ? c.barGradientPerBar
                          : c.more[bar.series - 1].barGradientPerBar;
        bool diagonal = bar.series <= 0
                            ? c.barGradientDiagonal
                            : c.more[bar.series - 1].barGradientDiagonal;
        if (!perBar && !diagonal) {
            to = RgbaMix(from, to, t);
        }
        Path* box = PathNew(ctx, true);
        if (box) {
            PathMoveTo(box, bar.x, bar.y);
            PathLineTo(box, bar.x + bar.w, bar.y);
            PathLineTo(box, bar.x + bar.w, bar.y + bar.h);
            PathLineTo(box, bar.x, bar.y + bar.h);
            PathClose(box);
            if (diagonal) {
                float pw = w > 1e-6f ? w : 1e-6f;
                float ph = plotH > 1e-6f ? plotH : 1e-6f;
                float denom = pw * pw + ph * ph;
                auto project = [&](float px, float py) {
                    return ((px - x) * pw + (ph - (py - y)) * ph) / denom;
                };
                auto sample = [&](float pos) { return RgbaMix(to, from, pos); };
                PathFillGradient(ctx, box, bar.x, bar.y + bar.h, bar.x + bar.w,
                                 bar.y, sample(project(bar.x, bar.y + bar.h)),
                                 sample(project(bar.x + bar.w, bar.y)));
            } else if (horizontal) {
                PathFillGradient(ctx, box, bar.x, bar.y, bar.x + bar.w, bar.y,
                                 c.barAlign == BarAlign::Left ? from : to,
                                 c.barAlign == BarAlign::Left ? to : from);
            } else {
                PathFillGradientV(ctx, box, bar.y, bar.y + bar.h,
                                  c.barAlign == BarAlign::Top ? to : from,
                                  c.barAlign == BarAlign::Top ? from : to);
            }
            PathFree(box);
        }
    } else {
        FillBarCorners(ctx, bar, fill);
    }
}

static Str ChartBarLabelText(const ChartSeries& c, int series, int index) {
    const char* const* texts =
        series <= 0 ? c.barLabelTexts
                    : (series - 1 < c.nMore ? c.more[series - 1].barLabelTexts
                                            : nullptr);
    if (texts && texts[index]) {
        return Str(texts[index]);
    }
    const float* ys = ChartBarSeriesYs(c, series);
    if (series <= 0 && c.exact) {
        return ChartFormatValue(GetTempArena(), c.exact[index], true);
    }
    float value = ys ? ys[index] : 0;
    if (!isfinite(value)) {
        value = 0;
    }
    return ChartFormatValue(GetTempArena(), value);
}

static void DrawBarLabel(PaintCtx* ctx, const ChartSeries& c, int index,
                         const ChartBarFrame& bar, const RuntimeStyle& th,
                         float appear, float plotX, float plotY, float plotW,
                         float plotH) {
    if (!ChartBarSeriesHasLabels(c, bar.series)) {
        return;
    }
    Str text = ChartBarLabelText(c, bar.series, index);
    const Rgba* colors =
        bar.series <= 0
            ? c.barLabelColors
            : (bar.series - 1 < c.nMore ? c.more[bar.series - 1].barLabelColors
                                        : nullptr);
    Size ls = MeasureText(ctx, text, 10, 0, false, 0, 0);
    bool horizontal =
        c.barAlign == BarAlign::Left || c.barAlign == BarAlign::Right;
    if (c.barStacked) {
        if (!ChartStackLabelFits(horizontal, horizontal ? bar.w : bar.h,
                                 horizontal ? bar.h : bar.w, ls.w)) {
            return;
        }
        Rgba fill = ChartBarSeriesFill(c, bar.series, index);
        Rgba ink = colors ? colors[index]
                          : ReadableColorOn(
                                RgbaBlend(ThemeNow(ctx->app).background, fill));
        ink = RgbaOpacity(ink, appear);
        DrawTextAt(ctx, text, bar.x + bar.w * 0.5f - ls.w * 0.5f,
                   bar.y + bar.h * 0.5f - 5.f, ls.w, 12, 10, ink, false, false,
                   -1.f, 0, 1.f);
        return;
    }
    Rgba ink = colors ? colors[index] : th.foreground;
    ink = RgbaOpacity(ink, appear);
    bool flipped = bar.to < bar.from;
    if (horizontal) {
        float ty = bar.y + bar.h * 0.5f - 5.f;
        bool right = (c.barAlign == BarAlign::Left) != flipped;
        float tx =
            right ? bar.x + bar.w + kBarTextGap : bar.x - kBarTextGap - ls.w;
        DrawTextAt(ctx, text, tx, ty, ls.w, 12, 10, ink, false, false, -1.f, 0,
                   1.f);
    } else {
        bool past = (c.barAlign == BarAlign::Top) != flipped;
        float ty = past ? bar.y + bar.h + kBarTextGap : bar.y - kBarTextHeight;
        DrawTextAt(ctx, text, bar.x + bar.w * 0.5f - ls.w * 0.5f, ty, ls.w, 12,
                   10, ink, false, false, -1.f, 0, 1.f);
    }
    (void)plotX;
    (void)plotY;
    (void)plotW;
    (void)plotH;
}

static void DrawBars(PaintCtx* ctx, const ChartSeries& c, float x, float y,
                     float w, float plotH, float lo, float hi,
                     const RuntimeStyle& th, float appear, float rowBand,
                     float rowValue) {
    ChartBarFrame bars[16];
    for (int i = 0; i < c.n; i++) {
        int n =
            ChartLayoutBars(c, i, x, y, w, plotH, rowBand, rowValue, bars, 16);
        for (int k = 0; k < n; k++) {
            DrawBarFrame(ctx, c, i, bars[k], x, y, w, plotH, lo, hi, appear,
                         rowBand, rowValue);
        }
    }
    for (int i = 0; i < c.n; i++) {
        int n =
            ChartLayoutBars(c, i, x, y, w, plotH, rowBand, rowValue, bars, 16);
        for (int k = 0; k < n; k++) {
            ChartBarFrame bar = bars[k];
            if (appear < 1.f) {
                float farGap =
                    ChartBarHasOuterLabels(c) ? kBarTextHeight : 10.f;
                float zeroPx = ChartBarPixel(c, 0, lo, hi, x, y, w, plotH,
                                             rowBand, rowValue, farGap);
                bar.base = zeroPx + (bar.base - zeroPx) * appear;
                bar.end = zeroPx + (bar.end - zeroPx) * appear;
                ChartBarFrameFromEnds(c, &bar, x, y, w, plotH, rowBand,
                                      rowValue, farGap);
            }
            DrawBarLabel(ctx, c, i, bar, th, appear, x, y, w, plotH);
        }
    }
}

// plot/tooltip.rs, as a series chart paints it over its plot: the title
// (semibold), then one row per series — a swatch, the name in the muted
// colour, the value at the far end in the row's value colour — in a
// popover box at the compact text size, at least 150 wide, padded 8. The
// rows and the title are TooltipContent::apply's: the caller's text where
// tooltip_title / tooltip_value / tooltip_value_color set it, the chart's
// own otherwise.
Rgba ChartBarTooltipColor(const ChartSeries& c, int index, int series) {
    return ChartBarSeriesFill(c, series, index);
}

// The rows TooltipContent::apply writes for a series chart's point `index`:
// open, high, low and close for a candle, the bar for a bar chart, and one
// per series otherwise, in the order the chart added them.
int ChartSeriesTooltipRows(const ChartSeries& c, int index,
                           ChartTooltipSeriesRow* rows, int cap) {
    int nRows = 0;
    auto addRow = [&](Rgba swatch, Str name, double value) {
        if (nRows < cap) {
            rows[nRows++] = {swatch, name, value};
        }
    };
    // The first series' row, from the caller's doubles when it gave some.
    auto exactFirst = [&]() {
        if (c.exact && nRows > 0) {
            rows[0].value = c.exact[index];
            rows[0].f64 = true;
        }
    };
    if (c.kind == ChartKind::Candlestick) {
        double open = c.opens ? c.opens[index] : c.ys[index];
        double close = c.ys[index];
        Rgba color = close > open ? c.up : c.down;
        addRow(color, Tr("Chart.open"), open);
        addRow(color, Tr("Chart.high"), c.highs ? c.highs[index] : close);
        addRow(color, Tr("Chart.low"), c.lows ? c.lows[index] : close);
        addRow(color, Tr("Chart.close"), close);
        // A line without a price here has no row, and the next one keeps its
        // index.
        for (int k = 0; k < c.nMore; k++) {
            const ChartSeriesExtra& line = c.more[k];
            if (line.ys && isfinite(line.ys[index])) {
                addRow(line.stroke, line.name, line.ys[index]);
                rows[nRows - 1].row = 4 + k;
            }
        }
    } else if (c.kind == ChartKind::Bar) {
        int seriesN = ChartBarSeriesCount(c);
        bool lone = seriesN == 1;
        for (int s = 0; s < seriesN; s++) {
            const float* ys = ChartBarSeriesYs(c, s);
            if (!ys) {
                continue;
            }
            float value = ys[index];
            if (!isfinite(value)) {
                if (!lone) {
                    continue;
                }
                value = 0;
            }
            Str name = s <= 0 ? c.name : c.more[s - 1].name;
            addRow(ChartBarTooltipColor(c, index, s), name, value);
            if (s == 0) {
                exactFirst();
            } else {
                rows[nRows - 1].row = s;
            }
        }
    } else if (c.kind == ChartKind::Line) {
        // One row per line that has a finite position at this datum. A
        // missing value, or one that overflows a pinned axis, is left out
        // and the next line keeps its series index.
        ScaleLinear y = ChartPointValueScale(c, 50.f);
        auto shown = [&](float value) {
            if (!isfinite(value)) {
                return false;
            }
            float at = 0;
            return y.Tick(value, &at) && isfinite(at);
        };
        if (c.ys && shown(c.ys[index])) {
            addRow(c.stroke, c.name, c.ys[index]);
            exactFirst();
            rows[nRows - 1].row = 0;
        }
        for (int k = 0; k < c.nMore; k++) {
            if (c.more[k].ys && shown(c.more[k].ys[index])) {
                addRow(c.more[k].stroke, c.more[k].name, c.more[k].ys[index]);
                rows[nRows - 1].row = k + 1;
            }
        }
    } else {
        addRow(c.stroke, c.name, c.ys[index]);
        exactFirst();
        for (int k = 0; k < c.nMore; k++) {
            if (c.more[k].ys) {
                addRow(c.more[k].stroke, c.more[k].name, c.more[k].ys[index]);
            }
        }
    }
    return nRows;
}

// scatter_chart.rs drawn_value: finite, and inside a pinned domain.
static bool ScatterDrawnValue(float value, bool pinned, float lo, float hi) {
    if (!isfinite(value)) {
        return false;
    }
    return !pinned || (value >= lo && value <= hi);
}

static const float* ScatterSeriesY(const ChartSeries& c, int series) {
    return series <= 0
               ? c.ys
               : (series - 1 < c.nMore ? c.more[series - 1].ys : nullptr);
}

static Rgba ScatterSeriesFill(const ChartSeries& c, int series) {
    return series <= 0
               ? c.stroke
               : (series - 1 < c.nMore ? c.more[series - 1].stroke : c.stroke);
}

static Str ScatterSeriesName(const ChartSeries& c, int series) {
    return series <= 0
               ? c.name
               : (series - 1 < c.nMore ? c.more[series - 1].name : Str{});
}

// A point is drawn only when both of its axes have a place.
static bool ScatterPointDrawn(const ChartSeries& c, int index, int series,
                              float* x, float* y) {
    const float* ys = ScatterSeriesY(c, series);
    if (!c.xs || !ys || index < 0 || index >= c.n) {
        return false;
    }
    float xv = c.xs[index];
    float yv = ys[index];
    if (!ScatterDrawnValue(xv, c.pinnedXDomain, c.xDomainMin, c.xDomainMax) ||
        !ScatterDrawnValue(yv, c.pinnedDomain, c.domainMin, c.domainMax)) {
        return false;
    }
    if (x) {
        *x = xv;
    }
    if (y) {
        *y = yv;
    }
    return true;
}

void ChartScatterDomain(const ChartSeries& c, float* xLo, float* xHi,
                        float* yLo, float* yHi) {
    float x0 = 0;
    float x1 = 0;
    float y0 = 0;
    float y1 = 0;
    bool seen = false;
    int seriesN = 1 + c.nMore;
    for (int i = 0; i < c.n; i++) {
        for (int s = 0; s < seriesN; s++) {
            float xv = 0;
            float yv = 0;
            if (!ScatterPointDrawn(c, i, s, &xv, &yv)) {
                continue;
            }
            if (!seen || xv < x0) {
                x0 = xv;
            }
            if (!seen || xv > x1) {
                x1 = xv;
            }
            if (!seen || yv < y0) {
                y0 = yv;
            }
            if (!seen || yv > y1) {
                y1 = yv;
            }
            seen = true;
        }
    }
    if (c.pinnedXDomain) {
        x0 = c.xDomainMin;
        x1 = c.xDomainMax;
    } else {
        if (x0 > 0) {
            x0 = 0;
        }
        if (x1 < 0) {
            x1 = 0;
        }
        NiceBarValueExtent(&x0, &x1, 5);
    }
    if (c.pinnedDomain) {
        y0 = c.domainMin;
        y1 = c.domainMax;
    } else {
        if (y0 > 0) {
            y0 = 0;
        }
        if (y1 < 0) {
            y1 = 0;
        }
        NiceBarValueExtent(&y0, &y1, 5);
    }
    if (xLo) {
        *xLo = x0;
    }
    if (xHi) {
        *xHi = x1;
    }
    if (yLo) {
        *yLo = y0;
    }
    if (yHi) {
        *yHi = y1;
    }
}

static bool ScatterScales(const ChartSeries& c, float width, float height,
                          float plotLeft, ScaleLinear* xScale,
                          ScaleLinear* yScale, ChartValueExtent* xExtent,
                          ChartValueExtent* yExtent) {
    float xLo = 0;
    float xHi = 0;
    float yLo = 0;
    float yHi = 0;
    ChartScatterDomain(c, &xLo, &xHi, &yLo, &yHi);
    const float xDomain[2] = {xLo, xHi};
    const float yDomain[2] = {yLo, yHi};
    const float xRange[2] = {plotLeft, plotLeft + width};
    const float yRange[2] = {height, 0};
    if (xScale) {
        *xScale = ScaleLinear::New(xDomain, 2, xRange, 2);
    }
    if (yScale) {
        *yScale = ScaleLinear::New(yDomain, 2, yRange, 2);
    }
    if (xExtent) {
        xExtent->lo = xLo;
        xExtent->hi = xHi;
        xExtent->bottom = xRange[0];
        xExtent->top = xRange[1];
    }
    if (yExtent) {
        yExtent->lo = yLo;
        yExtent->hi = yHi;
        yExtent->bottom = yRange[0];
        yExtent->top = yRange[1];
    }
    float probe = 0;
    return xScale ? xScale->Tick(xLo, &probe) : xHi != xLo;
}

bool ChartScatterPlace(const ChartSeries& c, int index, int series, float width,
                       float height, float plotLeft, float* x, float* y) {
    float xv = 0;
    float yv = 0;
    if (!ScatterPointDrawn(c, index, series, &xv, &yv)) {
        return false;
    }
    ScaleLinear xScale = {};
    ScaleLinear yScale = {};
    if (!ScatterScales(c, width, height, plotLeft, &xScale, &yScale, nullptr,
                       nullptr)) {
        return false;
    }
    float px = 0;
    float py = 0;
    if (!xScale.Tick(xv, &px) || !yScale.Tick(yv, &py)) {
        return false;
    }
    if (x) {
        *x = px;
    }
    if (y) {
        *y = py;
    }
    return true;
}

bool ChartScatterHover(const ChartSeries& c, float cursorX, float cursorY,
                       float width, float height, float plotLeft, int* index,
                       float* x, float* y) {
    float reach = kChartHoverHaloSize / 2.f;
    int found = -1;
    float foundX = 0;
    float foundY = 0;
    int seriesN = 1 + c.nMore;
    for (int i = 0; i < c.n; i++) {
        for (int s = 0; s < seriesN; s++) {
            float px = 0;
            float py = 0;
            if (!ChartScatterPlace(c, i, s, width, height, plotLeft, &px,
                                   &py)) {
                continue;
            }
            float dx = px - cursorX;
            float dy = py - cursorY;
            float distance = sqrtf(dx * dx + dy * dy);
            if (distance <= reach) {
                reach = distance;
                found = i;
                foundX = px;
                foundY = py;
            }
        }
    }
    if (found < 0) {
        return false;
    }
    if (index) {
        *index = found;
    }
    if (x) {
        *x = foundX;
    }
    if (y) {
        *y = foundY;
    }
    return true;
}

static Str ScatterTickText(Arena* a, const ChartSeries& c, double value,
                           bool xAxis) {
    if (xAxis && c.xTickFormat) {
        return c.xTickFormat(a, value, c.xTickFormatUser);
    }
    if (!xAxis && c.tickFormat) {
        return c.tickFormat(a, value, c.tickFormatUser);
    }
    return ChartFormatTick(a, value);
}

static void DrawScatterChart(PaintCtx* ctx, El* e, const ChartSeries& c) {
    const RuntimeStyle& th = RuntimeStyleNow(ctx->app);
    float x = e->x;
    float y = e->y;
    float w = e->w;
    float h = e->h;
    const float axisGap = 18.f;
    float plotH = h - axisGap;
    if (plotH < 8 || w < 8) {
        return;
    }
    Arena* scratch = GetTempArena();
    Ctx idCx = {};
    idCx.app = ctx->app;
    idCx.win = ctx->window;
    idCx.path = c.id;
    plot::PlotAppear appear = plot::PlotAppear::Complete();
    if (c.appear && ctx->window && ctx->app) {
        appear = plot::TrackAppear(&idCx, c.appearGeneration);
    }
    float appearProgress = appear.Progress();

    float boxX = x;
    ChartValueExtent yExtent = {};
    ChartValueExtent xExtent = {};
    float yTicks[8];
    int nYTicks = ChartTickPositions(5, plotH, yTicks, 8);
    Str yLabels[8];
    bool yLabelsOn = c.yAxis;
    float yLo = 0;
    float yHi = 0;
    ChartScatterDomain(c, nullptr, nullptr, &yLo, &yHi);
    yExtent.lo = yLo;
    yExtent.hi = yHi;
    yExtent.bottom = plotH;
    yExtent.top = 0;
    for (int i = 0; yLabelsOn && i < nYTicks; i++) {
        yLabels[i] =
            ScatterTickText(scratch, c, yExtent.ValueAt(yTicks[i]), false);
    }
    float yLabelGap = 0;
    if (yLabelsOn) {
        yLabelGap = kChartValueAxisGap;
        for (int i = 0; i < nYTicks; i++) {
            float lw = MeasureText(ctx, yLabels[i], 10, 0, false, 0, 0).w + 4.f;
            if (lw > yLabelGap) {
                yLabelGap = lw;
            }
        }
        x += yLabelGap;
        w -= yLabelGap;
        if (w < 8) {
            return;
        }
    }

    ScaleLinear xScale = {};
    ScaleLinear yScale = {};
    if (!ScatterScales(c, w, plotH, 0, &xScale, &yScale, &xExtent, &yExtent)) {
        // A pinned axis with no extent still draws the axes, and no point.
    }

    const float kGridDash[2] = {4.f, 2.f};
    const float* gridDash = c.gridDashed ? kGridDash : nullptr;
    if (c.grid && w > 0 && plotH > 0) {
        for (int i = 0; i + 1 < nYTicks; i++) {
            float gy = y + yTicks[i];
            CanvasLine(ctx, x, gy, x + w, gy, 1.f, th.chartGrid, gridDash);
        }
        for (int i = 0; i < c.gridColumns; i++) {
            float gx = x + w * (float)i / (float)c.gridColumns;
            CanvasLine(ctx, gx, y, gx, y + plotH, 1.f, th.chartGrid, gridDash);
        }
    }
    CanvasLine(ctx, x, y + plotH, x + w, y + plotH, 1.f, th.border);

    float dotSize = kChartHoverDotSize * appearProgress;
    int seriesN = 1 + c.nMore;
    if (dotSize > 0) {
        for (int i = 0; i < c.n; i++) {
            for (int s = 0; s < seriesN; s++) {
                float px = 0;
                float py = 0;
                if (!ChartScatterPlace(c, i, s, w, plotH, 0, &px, &py)) {
                    continue;
                }
                CanvasFillRound(ctx, x + px - dotSize * 0.5f,
                                y + py - dotSize * 0.5f, dotSize, dotSize,
                                dotSize * 0.5f, ScatterSeriesFill(c, s));
            }
        }
    }

    for (int i = 0; yLabelsOn && i < nYTicks; i++) {
        Str label = yLabels[i];
        float tw = MeasureText(ctx, label, 10, 0, false, 0, 0).w;
        float tick = yTicks[i];
        float most = plotH - 10.f > 0 ? plotH - 10.f : 0.f;
        float top = tick - 5.f;
        top = top < 0 ? 0 : (top > most ? most : top);
        DrawTextAt(ctx, label, boxX + yLabelGap - 4.f - tw, y + top, tw, 12, 10,
                   th.mutedForeground, false);
    }

    for (int i = 0; i < 5; i++) {
        float tick = w * (float)i / 4.f;
        double value = xExtent.ValueAt(tick);
        Str label = ScatterTickText(scratch, c, value, true);
        Size ls = MeasureText(ctx, label, 10, 0, false, 0, 0);
        float lx = i == 0 ? x + tick
                          : (i == 4 ? x + tick - ls.w : x + tick - ls.w * 0.5f);
        DrawTextAt(ctx, label, lx, y + plotH + 1, ls.w, 16, 10,
                   th.mutedForeground, false, false, -1.f, 0, 1.f);
    }

    if (!c.tooltip) {
        return;
    }
    bool overPlot = !appear.IsAppearing() && ctx->mouseX >= x &&
                    ctx->mouseX <= x + w && ctx->mouseY >= y &&
                    ctx->mouseY <= y + plotH;
    int index = 0;
    float hitX = 0;
    float hitY = 0;
    if (overPlot) {
        overPlot = ChartScatterHover(c, ctx->mouseX - x, ctx->mouseY - y, w,
                                     plotH, 0, &index, &hitX, &hitY);
    }
    Point dotsBuf[8] = {};
    int nDots = 0;
    if (overPlot) {
        for (int s = 0; s < seriesN && nDots < 8; s++) {
            float px = 0;
            float py = 0;
            if (ChartScatterPlace(c, index, s, w, plotH, 0, &px, &py)) {
                dotsBuf[nDots++] = {px, py};
            }
        }
    }
    plot::TooltipState live = {};
    const plot::TooltipState* livePtr = nullptr;
    Point cursor = {ctx->mouseX - x, ctx->mouseY - y};
    if (overPlot) {
        live = plot::TooltipState::New(index, {hitX, hitY}, dotsBuf, nDots);
        livePtr = &live;
    }
    plot::PlotHover hover = {};
    Point lingerCursor = cursor;
    bool show = overPlot;
    float focus = 1.f;
    if (ctx->window && ctx->app) {
        show = plot::TrackHover(&idCx, livePtr, overPlot ? &cursor : nullptr,
                                &hover, &lingerCursor);
        if (show) {
            focus = hover.Progress();
            index = hover.State().index;
        }
    }
    if (show && focus > 0.f && index >= 0 && index < c.n && ctx->window &&
        ctx->window->frameArena) {
        const plot::TooltipState& held = hover.State();
        Ctx buildCx = idCx;
        buildCx.a = ctx->window->frameArena;
        plot::Tooltip* overlay =
            plot::Tooltip::New(&buildCx, lingerCursor, {w, plotH})
                ->Gap(8)
                ->Progress(focus);
        float crossX = held.crossLine.x;
        float crossY = held.crossLine.y;
        plot::CrossLine cross = plot::CrossLine::New({crossX, crossY});
        cross.Both();
        cross.Height(plotH);
        cross.HSpan(0, w);
        overlay->Cross(cross);
        plot::Dot dots[8];
        int nDot = 0;
        for (int s = 0; s < seriesN && nDot < 8; s++) {
            float px = 0;
            float py = 0;
            if (!ChartScatterPlace(c, index, s, w, plotH, 0, &px, &py)) {
                continue;
            }
            if (held.dots && nDot < held.dotCount) {
                px = held.dots[nDot].x;
                py = held.dots[nDot].y;
            }
            dots[nDot] = plot::Dot::New({px, py});
            dots[nDot]
                .Size(kChartHoverDotSize + 2.f)
                ->Halo(kChartHoverHaloSize)
                ->Stroke(th.background)
                ->Fill(ScatterSeriesFill(c, s));
            nDot++;
        }
        overlay->Dots(dots, nDot);
        ChartTooltipSeriesRow rows[8] = {};
        int nRows = 0;
        float titleX = 0;
        for (int s = 0; s < seriesN && nRows < 8; s++) {
            float xv = 0;
            float yv = 0;
            if (!ScatterPointDrawn(c, index, s, &xv, &yv)) {
                continue;
            }
            titleX = xv;
            rows[nRows] = {ScatterSeriesFill(c, s), ScatterSeriesName(c, s),
                           yv};
            rows[nRows].row = s;
            nRows++;
        }
        Str own = ChartFormatValue(buildCx.a, titleX);
        ChartTooltipApply(c.tooltipContent, overlay,
                          c.tooltipContent.Datum(index, c.ys), own, true, rows,
                          nRows);
        plot::PlotOverlayAttach(ctx, e, {x, y, w, plotH}, overlay->IntoEl());
    }
}

static void DrawChart(PaintCtx* ctx, El* e, void* data) {
    const RuntimeStyle& th = RuntimeStyleNow(ctx->app);
    float x = e->x;
    float y = e->y;
    float w = e->w;
    float h = e->h;
    const ChartSeries* chart = (const ChartSeries*)data;
    if (!chart) {
        return;
    }
    const ChartSeries& c = *chart;
    if (c.kind == ChartKind::Scatter) {
        DrawScatterChart(ctx, e, c);
        return;
    }
    // AXIS_GAP, kept under the plot only while the x (band) axis is drawn.
    const float axisGap = c.kind == ChartKind::Bar ? ChartBarLabelAxisGap(c)
                                                   : (c.xAxis ? 18.f : 0.f);
    float plotH = h - axisGap;
    if (plotH < 8 || w < 8) {
        return;
    }
    Arena* scratch = GetTempArena();
    // The chart's id on the stack, so its appear and hover state are its own.
    Ctx idCx = {};
    idCx.app = ctx->app;
    idCx.win = ctx->window;
    idCx.path = c.id;
    // PlotElement: the appear is sampled before hover and paint, for a plot
    // with an appear generation; the axes and grid are whole from the first
    // frame and only the data draws in.
    plot::PlotAppear appear = plot::PlotAppear::Complete();
    if (c.appear && ctx->window && ctx->app) {
        appear = plot::TrackAppear(&idCx, c.appearGeneration);
    }
    float appearProgress = appear.Progress();
    // reveal_mask: while a chart that draws in from the left appears, its
    // series paint under a clip covering everything left of `progress` of
    // the way across the plot, which starts `left` into the chart's box. It
    // bleeds by half a hover dot, so a dot on the first point shows whole as
    // soon as the reveal passes it, and there is no clip once the appear is
    // done.
    float revealBleed = kChartHoverDotSize / 2.f;
    auto pushReveal = [&](float left) {
        if (appearProgress >= 1.f) {
            return false;
        }
        float start = e->x + left - revealBleed;
        float end = start + (e->x + e->w + revealBleed - start) *
                                (appearProgress > 0.f ? appearProgress : 0.f);
        CanvasPushClip(ctx, e->x - revealBleed, e->y - revealBleed,
                       end - (e->x - revealBleed), e->h + revealBleed * 2.f);
        return true;
    };
    // The box before any value-axis gutter comes off it: the labels drawn
    // outside the plot go in the part of it the plot gives up.
    float boxX = x;
    bool pointChart = c.kind == ChartKind::Area || c.kind == ChartKind::Line;
    bool candleChart = c.kind == ChartKind::Candlestick;
    // A pinned candle domain with no extent draws nothing: the x scale is
    // not laid out, so the axis, the grid and the candles stay away.
    ChartValueExtent candleExtent = {};
    ScaleLinear candleY = {};
    bool candleExtentOk = false;
    if (candleChart) {
        candleY = ChartCandlestickValueScale(c, plotH, &candleExtent);
        float probe = 0;
        candleExtentOk = candleY.Tick(0.f, &probe);
        if (c.pinnedDomain && !candleExtentOk) {
            return;
        }
    }
    // value_axis_gap: the gutter value-axis labels drawn outside the plot
    // need — the widest label and the gap before the plot, and never less
    // than VALUE_AXIS_GAP. Rust measures it in prepaint so hit-testing and
    // paint share it; both happen here, so it is measured here.
    auto measuredGap = [&](const Str* labels, int count) {
        float gap = kChartValueAxisGap;
        for (int i = 0; i < count; i++) {
            float lw = MeasureText(ctx, labels[i], 10, 0, false, 0, 0).w + 4.f;
            gap = lw > gap ? lw : gap;
        }
        return gap;
    };
    // PointAxes: the y ticks, and the extent their labels and the reference
    // lines read values off.
    ChartValueExtent pointExtent = {};
    if (pointChart) {
        ChartPointValueScale(c, plotH, &pointExtent);
    }
    const ChartValueExtent& labelExtent =
        candleChart ? candleExtent : pointExtent;
    float yTicks[64];
    int nYTicks = ChartTickPositions(c.yTickCount, plotH, yTicks, 64);
    Str yLabels[64];
    bool yLabelsOn = (pointChart || (candleChart && candleExtentOk)) && c.yAxis;
    for (int i = 0; yLabelsOn && i < nYTicks; i++) {
        yLabels[i] = ChartTickLabel(scratch, c, labelExtent.ValueAt(yTicks[i]));
    }
    // plot_left: a point chart's or a candle chart's plot starts past the
    // gutter its y labels take outside it.
    float yLabelGap = 0;
    if (yLabelsOn && c.axisLabelPlacement == AxisLabelPlacement::Outside) {
        yLabelGap = measuredGap(yLabels, nYTicks);
        x += yLabelGap;
        w -= yLabelGap;
        // plot_bounds: a container narrower than the gutter keeps a plot of
        // no width, so the grid does not run into the labels.
        if (w < 0) {
            w = 0;
        }
        if (w < 8) {
            return;
        }
    }
    bool valueAxis = c.kind == ChartKind::Bar && c.valueAxis;
    bool valueAxisSide = valueAxis && c.barAlign != BarAlign::Left &&
                         c.barAlign != BarAlign::Right;
    Str valueLabels[64];
    int nValueLabels = 0;
    if (valueAxis) {
        nValueLabels = ChartBarValueTickLabels(scratch, c, valueLabels, 64);
    }
    float valueGap = 0;
    if (valueAxisSide) {
        valueGap =
            ChartBarValueAxisGap(c, measuredGap(valueLabels, nValueLabels));
        x += valueGap;
        w -= valueGap;
        if (w < 8) {
            return;
        }
    }
    bool valueLabelsInside =
        valueAxis && c.axisLabelPlacement == AxisLabelPlacement::Inside;
    // A row chart's value axis runs across. Tick labels are centred on the
    // ticks, so the scale keeps half the widest label clear of each edge.
    bool barRow = c.kind == ChartKind::Bar && (c.barAlign == BarAlign::Left ||
                                               c.barAlign == BarAlign::Right);
    float valueLabelHalf = 0;
    if (barRow && valueAxis) {
        for (int i = 0; i < nValueLabels; i++) {
            float tw = MeasureText(ctx, valueLabels[i], 10, 0, false, 0, 0).w;
            float half = tw * 0.5f;
            if (half > valueLabelHalf) {
                valueLabelHalf = half;
            }
        }
    }
    float rowBand = 0;
    float rowValue = 0;
    float bandMeasured = 0;
    float valueMeasured = 0;
    if (barRow) {
        // measure_horizontal_gaps: the band names, and the value labels that
        // stand past a bar. A negative bar puts its label on the band side.
        if (c.xAxis && c.labels) {
            for (int i = 0; i < c.n; i++) {
                float tw =
                    MeasureText(ctx, Str(c.labels[i]), 10, 0, false, 0, 0).w;
                if (tw > bandMeasured) {
                    bandMeasured = tw;
                }
            }
            bandMeasured += kBarTextGap * 2.f;
        }
        float labelW = 0;
        if (ChartBarHasOuterLabels(c)) {
            for (int s = 0; s < ChartBarSeriesCount(c); s++) {
                if (!ChartBarSeriesHasLabels(c, s)) {
                    continue;
                }
                for (int i = 0; i < c.n; i++) {
                    Str text = ChartBarLabelText(c, s, i);
                    float tw = MeasureText(ctx, text, 10, 0, false, 0, 0).w;
                    if (tw > labelW) {
                        labelW = tw;
                    }
                }
            }
            valueMeasured = labelW + kBarTextGap * 2.f;
            float extentLo = 0;
            float extentHi = 0;
            ChartBarDataExtent(c, &extentLo, &extentHi);
            if (extentLo < 0) {
                bandMeasured += labelW + kBarTextGap;
            }
        } else {
            valueMeasured = kBarTextGap * 4.f;
        }
    }
    ChartBarRowValueGaps(valueLabelHalf, &rowBand, &rowValue, bandMeasured,
                         valueMeasured);
    int n = c.n;
    const float* ys = c.ys;

    // A radar has no axis along the bottom: its grid is the rings the values
    // are plotted on.
    if (c.kind == ChartKind::Radar) {
        if (!ys || n < 3) {
            return;
        }
        float lo = 0;
        float hi = 0;
        ChartRadarDomain(c, &lo, &hi);
        float cx = x + w * 0.5f;
        float cy = y + h * 0.5f;
        // resolve_outer_radius: two fifths of the box's height, and the
        // caller's own radius where it gave one.
        float radius = h * 0.4f;
        if (c.radarRadius > 0) {
            radius = c.radarRadius;
        }
        if (radius < 8) {
            return;
        }
        int levels = c.gridLevels > 0 ? c.gridLevels : 4;
        // Axis i points this way: the first straight up, the rest clockwise
        // round the circle at equal angles.
        auto axisAngle = [n](int i) {
            return -1.5707963f + 6.2831853f * (float)i / (float)n;
        };
        // Where series vs puts its vertex on axis i, drawn in from the
        // centre by the appear progress.
        auto seriesPoint = [&](const float* vs, int i) {
            float t = ChartRadarFraction(lo, hi, vs[i]) * appearProgress;
            float a = axisAngle(i);
            return Point{cx + radius * t * cosf(a), cy + radius * t * sinf(a)};
        };
        // The rings, and a spoke out to every axis. A chart overlaid on
        // another one draws on the rings the first one put down.
        for (int ring = 1; ring <= (c.overlay || !c.grid ? 0 : levels);
             ring++) {
            float rr = radius * (float)ring / (float)levels;
            Path* p = PathNew(ctx, false);
            if (!p) {
                break;
            }
            for (int i = 0; i <= n; i++) {
                float a = axisAngle(i % n);
                float px = cx + rr * cosf(a);
                float py = cy + rr * sinf(a);
                if (i == 0) {
                    PathMoveTo(p, px, py);
                } else {
                    PathLineTo(p, px, py);
                }
            }
            PathStroke(ctx, p, 1.f, th.chartGrid);
            PathFree(p);
        }
        for (int i = 0; i < (c.overlay || !c.grid ? 0 : n); i++) {
            float a = axisAngle(i);
            CanvasLine(ctx, cx, cy, cx + radius * cosf(a),
                       cy + radius * sinf(a), 1.f, th.chartGrid);
        }
        // Every series as one closed shape, in the order they were added:
        // fill, then a 2px stroke, then (dot()) an 8px mark in the stroke's
        // colour on every vertex. They grow out of the center as the chart
        // appears.
        for (int k = 0; k <= c.nMore; k++) {
            const float* vs = k == 0 ? ys : c.more[k - 1].ys;
            if (!vs) {
                continue;
            }
            Rgba stroke = k == 0 ? c.stroke : c.more[k - 1].stroke;
            Rgba fill = k == 0 ? c.fillTop : c.more[k - 1].fillTop;
            Path* shape = PathNew(ctx, true);
            if (shape) {
                // A NaN or infinite value has no place on the chart: its
                // point is left out.
                bool started = false;
                for (int i = 0; i < n; i++) {
                    if (!isfinite(vs[i])) {
                        continue;
                    }
                    Point pt = seriesPoint(vs, i);
                    if (!started) {
                        started = true;
                        PathMoveTo(shape, pt.x, pt.y);
                    } else {
                        PathLineTo(shape, pt.x, pt.y);
                    }
                }
                if (started) {
                    PathClose(shape);
                    PathFill(ctx, shape, fill);
                    PathStroke(ctx, shape, 2.f, stroke);
                }
                PathFree(shape);
            }
            if (c.dot) {
                const float kDot = 8.f;
                for (int i = 0; i < n; i++) {
                    if (!isfinite(vs[i])) {
                        continue;
                    }
                    Point pt = seriesPoint(vs, i);
                    FillRound(ctx, pt.x - kDot * 0.5f, pt.y - kDot * 0.5f, kDot,
                              kDot, kDot * 0.5f, stroke);
                }
            }
        }
        if (c.labels && !c.overlay) {
            // label_anchor: the label ring is DEFAULT_LABEL_GAP past the
            // outer one, and a label takes its alignment from the side it is
            // on — left of the anchor going left, right of it going right,
            // and centred at twelve and six o'clock.
            const float kLabelGap = 10.f;
            for (int i = 0; i < n; i++) {
                float a = axisAngle(i);
                float dx = cosf(a);
                float px = cx + (radius + kLabelGap) * dx;
                float py = cy + (radius + kLabelGap) * sinf(a);
                Str label = Str(c.labels[i]);
                float tw = MeasureText(ctx, label, 10, 0).w;
                float tx = px;
                if (dx < -1e-3f) {
                    tx = px - tw;
                } else if (dx <= 1e-3f) {
                    tx = px - tw * 0.5f;
                }
                DrawTextAt(ctx, label, tx, py - 5.f, tw, 14, 10,
                           th.mutedForeground, false);
            }
        }
        // The hover is the themed RadarChart's, painted over its labels
        // (component::RadarChart); a hand-built radar stays still.
        return;
    }

    // The value-axis labels a bar chart draws, at the fractions of the plot
    // its ticks sit at. Inside the plot they go on after the bars, so no bar
    // covers them. A row chart's ticks are already plot-local x.
    const float kGridDash[2] = {4.f, 2.f};
    const float* gridDash = c.gridDashed ? kGridDash : nullptr;
    int intervals = (c.valueTickCount > 2 ? c.valueTickCount : 2) - 1;
    // bar_chart.rs value_tick_positions(far, baseline, ..): the ticks of a
    // bottom-anchored column chart run from the far gap its bars keep clear
    // (TEXT_HEIGHT with value labels, 10 without) down to the baseline, the
    // same scale the bars grow along.
    float barFar =
        c.kind == ChartKind::Bar && !barRow && c.barAlign == BarAlign::Bottom
            ? (ChartBarHasOuterLabels(c) ? 12.f : 10.f)
            : 0.f;
    auto valueTickY = [&](float f) { return barFar + (plotH - barFar) * f; };
    auto drawValueLabels = [&]() {
        float fractions[64];
        int ticks = barRow ? ChartBarRowValueTicks(
                                 c.barAlign, w, valueLabelHalf, intervals + 1,
                                 fractions, 64, bandMeasured, valueMeasured)
                           : ChartValueTickPositions(0.f, 1.f, intervals + 1,
                                                     fractions, 64);
        for (int i = 0; i < ticks && i < nValueLabels; i++) {
            float f = fractions[i];
            Str label = valueLabels[i];
            float tw = MeasureText(ctx, label, 10, 0, false, 0, 0).w;
            if (valueLabelsInside) {
                if (barRow) {
                    // Along the bottom edge, centred on its line.
                    DrawTextAt(ctx, label, x + f - tw * 0.5f, y + h - 12.f, tw,
                               12, 10, th.mutedForeground, false);
                } else {
                    // Above its line, but for the topmost, which would leave
                    // the plot.
                    float tick = valueTickY(f);
                    float top = tick < 12.f ? tick + 2.f : tick - 12.f;
                    DrawTextAt(ctx, label, x + 2.f, y + top, tw, 12, 10,
                               th.mutedForeground, false);
                }
            } else if (valueAxisSide) {
                float ty = y + valueTickY(f) - 6.f;
                DrawTextAt(ctx, label, x - 4.f - tw, ty, tw, 12, 10,
                           th.mutedForeground, false);
            } else {
                // A row chart's value axis runs along the bottom, so its
                // labels go under the plot rather than beside it. `f` is
                // already the tick's x for a row chart.
                float tx = x + (barRow ? f : w * f) - tw * 0.5f;
                DrawTextAt(ctx, label, tx, y + plotH + 2.f, tw, 12, 10,
                           th.mutedForeground, false);
            }
        }
    };

    // An overlay series draws over the grid and axis the first one drew.
    // grid(false) leaves the grid lines out and x_axis(false) the axis line.
    if (!c.overlay) {
        if (c.grid && barRow) {
            // Every value tick but the baseline, which is the last position.
            float gridTicks[64];
            int nGrid = ChartBarRowValueTicks(c.barAlign, w, valueLabelHalf,
                                              intervals + 1, gridTicks, 64,
                                              bandMeasured, valueMeasured);
            for (int i = 0; i + 1 < nGrid; i++) {
                float gx = x + gridTicks[i];
                CanvasLine(ctx, gx, y, gx, y + plotH, 1.f, th.chartGrid,
                           gridDash);
            }
        } else if (c.grid && (pointChart || candleChart) && w > 0 &&
                   plotH > 0) {
            // PointAxes::paint_grid: a line at every y tick but the
            // baseline, which the x axis draws, and grid_columns evenly
            // spaced vertical lines from the left edge.
            for (int i = 0; i + 1 < nYTicks; i++) {
                float gy = y + yTicks[i];
                CanvasLine(ctx, x, gy, x + w, gy, 1.f, th.chartGrid, gridDash);
            }
            for (int i = 0; i < c.gridColumns; i++) {
                float gx = x + w * (float)i / (float)c.gridColumns;
                CanvasLine(ctx, gx, y, gx, y + plotH, 1.f, th.chartGrid,
                           gridDash);
            }
        } else if (c.grid) {
            // Evenly over the whole range, which is what the value-axis labels
            // are placed on as well; the baseline gets the solid axis line.
            for (int i = 0; i < intervals; i++) {
                float gy = y + valueTickY((float)i / (float)intervals);
                CanvasLine(ctx, x, gy, x + w, gy, 1.f, th.chartGrid, gridDash);
            }
        }
        if (c.xAxis && !barRow) {
            CanvasLine(ctx, x, y + plotH, x + w, y + plotH, 1.f, th.border);
        }
        if (valueAxis && !valueLabelsInside) {
            drawValueLabels();
        }
    }

    if (!ys || n <= 0) {
        return;
    }
    float lo = 0;
    float hi = 0;
    ChartValueDomain(c, &lo, &hi);

    // A line and an area are point charts: the x axis is laid out for
    // point_count points with the data on the leading ones, and the y axis is
    // point_value_scale — from zero, or pinned by y_domain.
    int pointCount = ChartAxisPointCount(c.pointCount, n);
    float pointRange[2] = {0.f, w};
    ChartPointRange(0.f, w, n, pointCount, pointRange);
    ScaleLinear pointY = ChartPointValueScale(c, plotH);
    // A pinned domain with no extent draws nothing, as Rust's scale answers
    // None for every value.
    float probe = 0;
    if (pointChart && !pointY.Tick(0.f, &probe)) {
        return;
    }
    // Positions follow the sample index. Duplicate labels stay separate,
    // and the labels themselves are read only when they are drawn.
    auto Xat = [&](int i) -> float {
        if (n <= 1) {
            return x + pointRange[1] * 0.5f;
        }
        return x + (pointRange[1] * (float)i / (float)(n - 1));
    };
    auto Yat = [&](float v) -> float {
        if (pointChart) {
            float at = 0;
            pointY.Tick(v, &at);
            return y + at;
        }
        if (candleChart) {
            float at = 0;
            candleY.Tick(v, &at);
            return y + at;
        }
        float t = hi > lo ? (v - lo) / (hi - lo) : 0.f;
        t = ClampF(t, 0, 1);
        return y + 10.f + (1.f - t) * (plotH - 10.f);
    };

    // Marks, hover and labels share the band scale for this draw's plot
    // width. C++ computes positions by index, so the scale is a stack value.
    bool bandChart =
        c.kind == ChartKind::Bar || c.kind == ChartKind::Candlestick;
    ScaleBand band;
    float bandWidth = 0.f;
    if (bandChart) {
        band = ChartBandScale(c, n, w);
        bandWidth = band.BandWidth();
        float bw = bandWidth;
        if (bw < 1) {
            bw = 1;
        }
        // candlestick_chart.rs paints one layer under its reveal mask. This
        // canvas already has one stacking context for the whole loop. Wick
        // and body quads enter it in order without a draw-order lookup.
        // A pinned y domain clips candles and price lines to the plot, so a
        // value outside the range stops at its edge.
        bool clipCandles = candleChart && c.pinnedDomain;
        if (clipCandles) {
            CanvasPushClip(ctx, x, y, w, plotH);
        }
        bool revealCandles =
            candleChart && candleExtentOk && pushReveal(x - e->x);
        if (c.kind == ChartKind::Bar) {
            DrawBars(ctx, c, x, y, w, plotH, lo, hi, th, appearProgress,
                     rowBand, rowValue);
        }
        for (int i = 0; c.kind != ChartKind::Bar && i < n; i++) {
            if (candleChart && !candleExtentOk) {
                break;
            }
            float bx = 0;
            if (!band.Tick(i, &bx)) {
                continue;
            }
            bx += x;
            // A candle: the wick from low to high, and the body between open
            // and close, colored by which way it closed. One without all of
            // its prices is left out.
            if (!ChartHasQuote(c, i)) {
                continue;
            }
            float open = c.opens ? c.opens[i] : ys[i];
            float close = ys[i];
            float high = c.highs ? c.highs[i] : (open > close ? open : close);
            float low = c.lows ? c.lows[i] : (open < close ? open : close);
            Rgba color = close >= open ? c.up : c.down;
            float mid = bx + bw * 0.5f;
            // The wick is a 1px quad, not a stroke: the same pixels with
            // nothing to tessellate (candlestick_chart.rs, #3262).
            float wickTop = Yat(high) < Yat(low) ? Yat(high) : Yat(low);
            float wickBot = Yat(high) < Yat(low) ? Yat(low) : Yat(high);
            CanvasFillRect(ctx, mid - 0.5f, wickTop, 1.f, wickBot - wickTop,
                           color);
            float top = Yat(open > close ? open : close);
            float bot = Yat(open > close ? close : open);
            float bh = bot - top;
            if (bh < 1) {
                bh = 1;
            }
            // body_width_ratio: the body is that much of the band, centred
            // on the wick.
            float ratio = c.bodyWidthRatio > 0 ? c.bodyWidthRatio : 0.8f;
            float bodyW = bw * ratio;
            if (bodyW < 1) {
                bodyW = 1;
            }
            FillRound(ctx, mid - bodyW * 0.5f, top, bodyW, bh, 1.f, color);
        }
        // The price lines, over the candles and through their centers.
        for (int k = 0; candleChart && candleExtentOk && k < c.nMore; k++) {
            const float* vs = c.more[k].ys;
            int at = 0;
            int first = 0;
            int last = 0;
            while (ChartNextLineSegment(vs, n, &at, &first, &last)) {
                Path* line = PathNew(ctx, false);
                if (!line) {
                    break;
                }
                for (int i = first; i <= last; i++) {
                    float bx = 0;
                    band.Tick(i, &bx);
                    float px = x + bx + bw * 0.5f;
                    if (i == first) {
                        PathMoveTo(line, px, Yat(vs[i]));
                    } else {
                        PathLineTo(line, px, Yat(vs[i]));
                    }
                }
                PathStroke(ctx, line, 2.f, c.more[k].stroke);
                PathFree(line);
            }
        }
        if (revealCandles) {
            CanvasPopClip(ctx);
        }
        if (clipCandles) {
            CanvasPopClip(ctx);
        }
        // PointAxes::paint_y_labels: a label at every y tick, reading the
        // value the scale puts there.
        for (int i = 0; candleChart && yLabelsOn && i < nYTicks; i++) {
            Str label = yLabels[i];
            float tw = MeasureText(ctx, label, 10, 0, false, 0, 0).w;
            float tick = yTicks[i];
            if (c.axisLabelPlacement == AxisLabelPlacement::Inside) {
                float top = tick < 12.f ? tick + 2.f : tick - 12.f;
                DrawTextAt(ctx, label, x + 2.f, y + top, tw, 12, 10,
                           th.mutedForeground, false);
            } else {
                float most = plotH - 10.f > 0 ? plotH - 10.f : 0.f;
                float top = tick - 5.f;
                top = top < 0 ? 0 : (top > most ? most : top);
                DrawTextAt(ctx, label, boxX + yLabelGap - 4.f - tw, y + top, tw,
                           12, 10, th.mutedForeground, false);
            }
        }
    } else {
        // Area and line are the same run of points; only the area fills what
        // is under it. Every series is that run again over the same axes, in
        // the order the caller named them, so a later one draws over an
        // earlier one the way Rust's do.
        auto Band = [&](const float* vs, Rgba stroke, Rgba fillTop,
                        Rgba fillBot) {
            if (!vs) {
                return;
            }
            int first = -1;
            int last = -1;
            for (int i = 0; i < n; i++) {
                if (!isfinite(vs[i])) {
                    continue;
                }
                if (first < 0) {
                    first = i;
                }
                last = i;
            }
            if (first < 0) {
                return;
            }
            if (c.kind == ChartKind::Area) {
                Path* area = PathNew(ctx, true);
                if (area) {
                    PathMoveTo(area, Xat(first), y + plotH);
                    PathLineTo(area, Xat(first), Yat(vs[first]));
                    ChartRun(area, c, Xat, Yat, vs, n);
                    PathLineTo(area, Xat(last), y + plotH);
                    PathClose(area);
                    PathFillGradientV(ctx, area, y, y + plotH, fillTop,
                                      fillBot);
                    PathFree(area);
                }
            }
            if (n == 1) {
                CanvasLine(ctx, x, Yat(vs[first]), x + w, Yat(vs[first]), 2.f,
                           stroke);
            } else {
                Path* line = PathNew(ctx, false);
                if (line) {
                    PathMoveTo(line, Xat(first), Yat(vs[first]));
                    ChartRun(line, c, Xat, Yat, vs, n);
                    PathStroke(ctx, line, 2.f, stroke);
                    PathFree(line);
                }
            }
            // dot(): a filled mark on every finite point.
            if (c.dot) {
                for (int i = 0; i < n; i++) {
                    if (!isfinite(vs[i])) {
                        continue;
                    }
                    FillRound(ctx, Xat(i) - 3.f, Yat(vs[i]) - 3.f, 6.f, 6.f,
                              3.f, stroke);
                }
            }
        };
        // pinned_plot_mask: once the y axis is pinned, a value outside the
        // domain stops at the plot area instead of running over the x-axis
        // labels. It bleeds by half a hover dot, keeping strokes and dots on
        // the plot's edges whole.
        if (c.pinnedDomain) {
            float bleed = kChartHoverDotSize / 2.f;
            CanvasPushClip(ctx, x - bleed, y - bleed, w + bleed * 2.f,
                           plotH + bleed * 2.f);
        }
        // The series draw in from the left under a mask, so their shapes
        // stay the same on every frame of the appear.
        bool revealed = pushReveal(x - e->x);
        Band(ys, c.stroke, c.fillTop, c.fillBot);
        for (int k = 0; k < c.nMore; k++) {
            const ChartSeriesExtra& more = c.more[k];
            Band(more.ys, more.stroke, more.fillTop, more.fillBot);
        }
        if (revealed) {
            CanvasPopClip(ctx);
        }
        if (c.pinnedDomain) {
            CanvasPopClip(ctx);
        }
        if (!c.overlay) {
            // PointAxes::paint_reference_lines: dashed and darker than the
            // grid, so one reads apart from a dashed grid line.
            for (int i = 0; i < c.nReferenceLines; i++) {
                float ry = 0;
                if (!pointExtent.PositionOf(c.referenceLines[i], &ry) ||
                    ry < 0.f || ry > plotH) {
                    continue;
                }
                CanvasLine(ctx, x, y + ry, x + w, y + ry, 1.f,
                           th.mutedForeground, kGridDash);
            }
            // PointAxes::paint_y_labels: a label at every y tick, reading
            // the value the scale puts there.
            for (int i = 0; yLabelsOn && i < nYTicks; i++) {
                Str label = yLabels[i];
                float tw = MeasureText(ctx, label, 10, 0, false, 0, 0).w;
                float tick = yTicks[i];
                if (c.axisLabelPlacement == AxisLabelPlacement::Inside) {
                    // Beside its grid line, above it but for the top one,
                    // which would leave the plot.
                    float top = tick < 12.f ? tick + 2.f : tick - 12.f;
                    DrawTextAt(ctx, label, x + 2.f, y + top, tw, 12, 10,
                               th.mutedForeground, false);
                } else {
                    float most = plotH - 10.f > 0 ? plotH - 10.f : 0.f;
                    float top = tick - 5.f;
                    top = top < 0 ? 0 : (top > most ? most : top);
                    DrawTextAt(ctx, label, boxX + yLabelGap - 4.f - tw, y + top,
                               tw, 12, 10, th.mutedForeground, false);
                }
            }
        }
    }
    if (valueAxis && valueLabelsInside && !c.overlay) {
        drawValueLabels();
    }

    // The crosshair and the tooltip: a chart that asked for them shows what
    // the pointer is over. PlotHover lingers after the cursor leaves so the
    // overlay can fade out over the last datum.
    if (c.tooltip) {
        // No tooltip while the marks draw in: its dots would land on data
        // not painted yet.
        bool overPlot = !appear.IsAppearing() && ctx->mouseX >= x &&
                        ctx->mouseX <= x + w && ctx->mouseY >= y &&
                        ctx->mouseY <= y + plotH;
        int index = 0;
        float lineX = ctx->mouseX;
        if (overPlot) {
            if (bandChart) {
                index = band.NearestIndex(ctx->mouseX - x);
                float bx = 0;
                if (index >= n) {
                    // An empty band, laid out by band_count, has no datum
                    // and so no tooltip.
                    overPlot = false;
                    index = 0;
                } else if (band.Tick(index, &bx)) {
                    lineX = x + bx + bandWidth * 0.5f;
                }
            } else {
                float step = pointRange[1] / (float)(n - 1);
                float t = n > 1 && step > 0 ? (ctx->mouseX - x) / step : 0.f;
                index = (int)lroundf(t);
                index = ClampI(index, 0, n - 1);
                lineX = Xat(index);
            }
        }
        // A NaN or an infinity under the pointer has no position, so it
        // grows no tooltip. An area keeps the tooltip, without a dot for the
        // series that has no position.
        bool hasDot = ys && isfinite(ys[index]);
        if (overPlot && candleChart &&
            (!candleExtentOk || !ChartHasQuote(c, index))) {
            overPlot = false;
        }
        if (c.kind == ChartKind::Bar) {
            // A lone series keeps a datum with no finite value, drawn at
            // zero. A band whose series are all missing has no default
            // tooltip, but custom content can still say so.
            int seriesN = ChartBarSeriesCount(c);
            bool any = false;
            for (int s = 0; s < seriesN; s++) {
                const float* vs = ChartBarSeriesYs(c, s);
                if (vs && isfinite(vs[index])) {
                    any = true;
                }
            }
            if (overPlot && !any && seriesN > 1 && !c.tooltipContent.content) {
                overPlot = false;
            }
            hasDot = any || seriesN == 1;
        } else if (c.kind == ChartKind::Line) {
            // Each line with a finite position at the hovered x gets a dot.
            // A line with none is left out, and the tooltip stays if any
            // line remains.
            bool any = false;
            if (ys && isfinite(ys[index]) && isfinite(Yat(ys[index]))) {
                any = true;
            }
            for (int k = 0; k < c.nMore; k++) {
                if (c.more[k].ys && isfinite(c.more[k].ys[index]) &&
                    isfinite(Yat(c.more[k].ys[index]))) {
                    any = true;
                }
            }
            if (overPlot && !any) {
                overPlot = false;
            }
            hasDot = any;
        } else if (overPlot && ys && !hasDot && c.kind != ChartKind::Area) {
            overPlot = false;
        }
        Point dotsBuf[5] = {};
        int nDots = 0;
        if (overPlot && ys) {
            if (c.kind == ChartKind::Line) {
                if (isfinite(ys[index]) && isfinite(Yat(ys[index]))) {
                    dotsBuf[nDots++] = {lineX - x, Yat(ys[index]) - y};
                }
                for (int k = 0; k < c.nMore && nDots < 5; k++) {
                    if (c.more[k].ys && isfinite(c.more[k].ys[index]) &&
                        isfinite(Yat(c.more[k].ys[index]))) {
                        dotsBuf[nDots++] = {lineX - x,
                                            Yat(c.more[k].ys[index]) - y};
                    }
                }
            } else {
                if (hasDot) {
                    dotsBuf[nDots++] = {lineX - x, Yat(ys[index]) - y};
                }
                for (int k = 0; k < c.nMore && nDots < 5; k++) {
                    if (c.more[k].ys && isfinite(c.more[k].ys[index])) {
                        dotsBuf[nDots++] = {lineX - x,
                                            Yat(c.more[k].ys[index]) - y};
                    }
                }
            }
        }
        plot::TooltipState live = {};
        const plot::TooltipState* livePtr = nullptr;
        Point cursor = {ctx->mouseX - x, ctx->mouseY - y};
        if (overPlot) {
            live = plot::TooltipState::New(index, {lineX - x, cursor.y},
                                           dotsBuf, nDots);
            livePtr = &live;
        }
        plot::PlotHover hover = {};
        Point lingerCursor = cursor;
        bool show = overPlot;
        float focus = 1.f;
        Ctx& hoverCx = idCx;
        if (ctx->window && ctx->app) {
            show = plot::TrackHover(&hoverCx, livePtr,
                                    overPlot ? &cursor : nullptr, &hover,
                                    &lingerCursor);
            if (show) {
                focus = hover.Progress();
                index = hover.State().index;
                index = ClampI(index, 0, n - 1);
                lineX = x + hover.State().crossLine.x;
                if (hover.State().dotCount > 0 && hover.State().dots) {
                    lineX = x + hover.State().dots[0].x;
                }
            }
        }
        if (show && focus > 0.f && ys && index >= 0 && index < n) {
            const plot::TooltipState& held = hover.State();
            float targetX = lineX;
            if (held.dotCount > 0 && held.dots) {
                targetX = x + held.dots[0].x;
            }
            // The datum's dots, one per series in the order the hover state
            // recorded them, with the colour of the series each marks.
            Point dotAt[5] = {};
            Rgba dotInk[5] = {};
            int nDotAt = 0;
            if (c.kind != ChartKind::Line ||
                (isfinite(ys[index]) && isfinite(Yat(ys[index])))) {
                dotInk[nDotAt] = c.stroke;
                dotAt[nDotAt++] = {targetX, Yat(ys[index])};
            }
            for (int k = 0; k < c.nMore && nDotAt < 5; k++) {
                if (!c.more[k].ys) {
                    continue;
                }
                if (c.kind == ChartKind::Line &&
                    (!isfinite(c.more[k].ys[index]) ||
                     !isfinite(Yat(c.more[k].ys[index])))) {
                    continue;
                }
                dotInk[nDotAt] = c.more[k].stroke;
                dotAt[nDotAt++] = {targetX, Yat(c.more[k].ys[index])};
            }
            if (nDotAt > held.dotCount) {
                nDotAt = held.dotCount;
            }
            for (int k = 0; held.dots && k < held.dotCount && k < nDotAt; k++) {
                dotAt[k] = {x + held.dots[k].x, y + held.dots[k].y};
            }
            if (ctx->window && ctx->window->frameArena) {
                // Plot::tooltip: a plot::Tooltip with the crosshair -- a
                // band the width of the slot for a bar or a candle -- and a
                // dot per series, built here, laid out over the plot and
                // painted after it, as PlotElement does with the overlay
                // Plot::tooltip returns. Positions are the plot's.
                Ctx buildCx = hoverCx;
                buildCx.a = ctx->window->frameArena;
                plot::Tooltip* overlay =
                    plot::Tooltip::New(&buildCx, lingerCursor, {w, plotH})
                        ->Gap(8)
                        ->Progress(focus);
                if (bandChart) {
                    float bandX = targetX - x;
                    if (c.kind == ChartKind::Bar) {
                        // bar_chart.rs: the band sits where PlotHover::glide
                        // has taken it, which the tooltip must not glide
                        // again (`.glide(false)`).
                        Spring policy = plot::PointerSpring(ctx->app)
                                            .WithTravel(!hover.IsEntering());
                        bandX = motion::spring(
                                    &hoverCx,
                                    motion::TransitionId(StrL("__plot-hover"),
                                                         StrL("band")),
                                    targetX, policy) -
                                x;
                        overlay->Glide(false);
                    }
                    plot::CrossLine cross = plot::CrossLine::New({bandX, 0});
                    cross.Span(0, plotH)->Band(bandWidth);
                    overlay->Cross(cross);
                } else {
                    // area_chart.rs / line_chart.rs: the crosshair confined
                    // to the plot, and each series' dot with its halo.
                    plot::CrossLine cross =
                        plot::CrossLine::New({targetX - x, held.crossLine.y});
                    cross.Height(plotH);
                    overlay->Cross(cross);
                    plot::Dot dots[5];
                    for (int k = 0; k < nDotAt; k++) {
                        dots[k] =
                            plot::Dot::New({dotAt[k].x - x, dotAt[k].y - y});
                        dots[k]
                            .Size(kChartHoverDotSize)
                            ->Halo(kChartHoverHaloSize)
                            ->Stroke(th.background)
                            ->Fill(dotInk[k]);
                    }
                    overlay->Dots(dots, nDotAt);
                }
                // Open, high, low and close, or the first series, and one per
                // further series.
                int cap = 4 + c.nMore;
                auto* rows = (ChartTooltipSeriesRow*)Alloc(
                    scratch, (int)sizeof(ChartTooltipSeriesRow) * cap);
                for (int k = 0; k < cap; k++) {
                    rows[k] = {};
                }
                int nRows = ChartSeriesTooltipRows(c, index, rows, cap);
                if (c.kind == ChartKind::Bar && nRows == 0 &&
                    !c.tooltipContent.content) {
                    // No finite series, and no content of the caller's.
                } else {
                    Str own = c.labels
                                  ? Str(c.labels[index])
                                  : StrDup(buildCx.a, Str(fmt("%d", index)));
                    ChartTooltipApply(c.tooltipContent, overlay,
                                      c.tooltipContent.Datum(index, c.ys), own,
                                      true, rows, nRows);
                    plot::PlotOverlayAttach(ctx, e, {x, y, w, plotH},
                                            overlay->IntoEl());
                }
            }
        }
    }

    // x labels every tickMargin
    int step = c.tickMargin;
    if (step < 1) {
        step = 15;
    }
    if (c.overlay || !c.xAxis) {
        return;
    }
    // labeled_items: x_tick_count (band_tick_count) of the items, spread
    // from the first slot to the last — over every point or band the axis is
    // laid out for — or else the point whose one-based index divides by the
    // margin, so a margin of eight names the eighth point and not the first.
    // The name is centred on its tick, except at the two ends, where it is
    // pulled inside the plot rather than hung over the edge.
    int slots = pointChart                 ? pointCount
                : c.kind == ChartKind::Bar ? (c.bandCount > n ? c.bandCount : n)
                                           : n;
    bool* labeled = (bool*)Alloc(scratch, slots > 0 ? slots : 1);
    ChartLabeledItems(slots,
                      c.kind == ChartKind::Candlestick ? -1 : c.xTickCount,
                      step, labeled);
    for (int i = 0; i < n; i++) {
        if (!labeled[i]) {
            continue;
        }
        float lx = Xat(i) - 16;
        // Under the axis line in a line box the height of the text, as
        // PlotLabel paints it; placed to land where axis.rs x_texts puts the
        // glyphs, which GPUI centres in that box rather than hanging them.
        float ly = y + plotH + 1;
        float lw = 60;
        bool centered = false;
        if (bandChart) {
            // A band's name sits under the band, not under a point — or in
            // the gutter beside it, when the bands run down the side.
            float bx = 0;
            if (band.Tick(i, &bx)) {
                if (barRow) {
                    lw = rowBand - 6.f;
                    lx = c.barAlign == BarAlign::Left ? x
                                                      : x + w - rowBand + 6.f;
                    ly = y +
                         (bx + bandWidth * 0.5f) * (plotH / (w > 0 ? w : 1)) -
                         5.f;
                    // A left-anchored row's names end right up against the
                    // bars, so they are centred in the gutter rather than
                    // starting at its left edge.
                    centered = c.barAlign == BarAlign::Left;
                } else if (c.kind == ChartKind::Bar) {
                    // A bar grows away from zero, so its name goes on the
                    // side the bar leaves empty. Bars on both sides of zero
                    // leave no side free, and every name lines up at the
                    // low end of the axis.
                    Str name = c.labels ? Str(c.labels[i]) : Str(fmt("%ds", i));
                    lw = MeasureText(ctx, name, 10, 0, false, 0, 0).w;
                    lx = x + bx + bandWidth * 0.5f - lw * 0.5f;
                    float value = 0;
                    int seriesN = ChartBarSeriesCount(c);
                    for (int s = 0; s < seriesN; s++) {
                        const float* vs = ChartBarSeriesYs(c, s);
                        if (vs && isfinite(vs[i]) &&
                            fabsf(vs[i]) >= fabsf(value)) {
                            value = vs[i];
                        }
                    }
                    float domainLo = 0;
                    float domainHi = 0;
                    ChartValueDomain(c, &domainLo, &domainHi);
                    float zeroPx = ChartBarPixel(
                        c, 0, domainLo, domainHi, x, y, w, plotH, rowBand,
                        rowValue,
                        ChartBarHasOuterLabels(c) ? kBarTextHeight : 10.f);
                    bool both = ChartBarHasBarsOnBothSides(c);
                    float axisY = both ? (c.barAlign == BarAlign::Bottom
                                              ? y + h - kBarAxisGap
                                              : y + kBarAxisGap)
                                       : zeroPx;
                    bool below =
                        both ? c.barAlign == BarAlign::Bottom
                             : ((value < 0) == (c.barAlign == BarAlign::Top));
                    ly = below ? axisY + kBarTextGap
                               : axisY - kBarTextGap - 10.f;
                } else {
                    // TextAlign::Center on the band's middle.
                    Str name = c.labels ? Str(c.labels[i]) : Str(fmt("%ds", i));
                    lw = MeasureText(ctx, name, 10, 0, false, 0, 0).w;
                    lx = x + bx + bandWidth * 0.5f - lw * 0.5f;
                }
            }
        }
        Str label = c.labels ? Str(c.labels[i]) : Str(fmt("%ds", i));
        if (!centered && !bandChart) {
            // TextAlign::Left at the first point, Right at the last, Center
            // in between — measured, so the box the name is put in is the
            // width the name actually takes.
            Size ls = MeasureText(ctx, label, 10, 0, false, 0, 0);
            float tick = Xat(i);
            plot::PlotTextAlign align = ChartPointLabelAlign(i, pointCount);
            lx = align == plot::PlotTextAlign::Left    ? tick
                 : align == plot::PlotTextAlign::Right ? tick - ls.w
                                                       : tick - ls.w * 0.5f;
            lw = ls.w;
        }
        DrawTextAt(ctx, label, lx, ly, lw, 16, 10, th.mutedForeground, centered,
                   false, -1.f, 0, 1.f);
    }
}

El* ChartEl(Arena* a, const float* ys, int n, Rgba stroke, Rgba fillTop,
            Rgba fillBot, int tickMargin) {
    ChartSeries* chart = ArenaNew<ChartSeries>(a);
    El* e = CanvasEl(a, &DrawChart, chart);
    chart->ys = ys;
    chart->n = n;
    chart->stroke = stroke;
    chart->fillTop = fillTop;
    chart->fillBot = fillBot;
    chart->tickMargin = tickMargin > 0 ? tickMargin : 15;
    e->style.flexGrow = 1;
    e->style.height = kFill;
    e->style.minH = 80;
    return e;
}

ChartSeries* ChartOf(El* e) {
    return (ChartSeries*)CanvasData(e, &DrawChart);
}
const ChartSeries* ChartOf(const El* e) {
    return (const ChartSeries*)CanvasData(e, &DrawChart);
}

} // namespace component

} // namespace gpui
