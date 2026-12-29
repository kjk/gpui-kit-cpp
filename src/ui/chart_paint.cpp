/* The series charts' element — crates/ui/src/chart

   AreaChart, LineChart, BarChart, CandlestickChart, RadarChart and
   ScatterChart build one element: a gpui canvas (CanvasEl) carrying a
   ChartSeries, which DrawChart paints — the axes, the grid, the marks and,
   for a chart that takes the pointer, the hover overlay. Rust's charts are
   Plot implementations that PlotElement paints over gpui's canvas; gpui
   itself has no chart. */

#include "ui/chart.h"
#include "ui/plot.h"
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
    // Bars always include zero, even when every sample is negative.
    bool seen = c.kind == ChartKind::Bar;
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
    if (c.kind == ChartKind::Bar) {
        NiceBarValueExtent(&lo, &hi, c.valueTickCount);
        *outMin = lo;
        *outMax = hi;
        return;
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
    ScaleBand band = ScaleBand::New(n, range, 2)
                         .BandCount(c.bandCount)
                         .MaxBandWidth(c.maxBandWidth);
    band.paddingInner = c.bandPadding;
    band.paddingOuter = c.bandPaddingOuter;
    return band;
}

// One bar: which edge it grows from, what it is filled with, and the value
// written at its growing end.
static void DrawBar(PaintCtx* ctx, const ChartSeries& c, int i, float bx,
                    float bw, float x, float y, float w, float plotH, float lo,
                    float hi, const RuntimeStyle& th, float appear,
                    float rowBand, float rowValue) {
    float t = hi > lo ? (c.ys[i] - lo) / (hi - lo) : 0.f;
    t = t < 0 ? 0 : (t > 1 ? 1 : t);
    // Where zero sits along the value axis. Bars grow from here rather than
    // from the geometric baseline, so a negative value extends to the
    // opposite side; with no negative data zero is the domain minimum and the
    // two are the same place.
    float zero = hi > lo ? (0.f - lo) / (hi - lo) : 0.f;
    zero = zero < 0 ? 0 : (zero > 1 ? 1 : zero);
    // Where the bar starts: zero, unless a stack put it on top of the series
    // below.
    float t0 = zero;
    if (c.bases) {
        t0 = hi > lo ? (c.bases[i] - lo) / (hi - lo) : 0.f;
        t0 = t0 < 0 ? 0 : (t0 > 1 ? 1 : t0);
    }
    bool horizontal =
        c.barAlign == BarAlign::Left || c.barAlign == BarAlign::Right;
    // Vertical bars keep a line of text (TEXT_HEIGHT) clear past the tallest
    // bar when they carry value labels, so the label above it stays inside
    // the chart.
    float farGap = c.barLabels ? 12.f : 10.f;
    // min_length: a bar shorter than that grows away from where it starts,
    // the way its value would. Measured along the value axis from the far
    // edge's side, where growing is always toward a larger fraction.
    float valueSpan = horizontal ? w - rowBand - rowValue : plotH - farGap;
    if (c.barMinLength > 0 && valueSpan > 0) {
        float base = c.bases ? c.bases[i] : 0.f;
        t = BarExtendToMinLength(t * valueSpan, t0 * valueSpan, c.ys[i] < base,
                                 BarAlign::Top, c.barMinLength) /
            valueSpan;
    }
    // Every bar grows out of the zero line together as the chart appears,
    // the way Chart.js draws bars in. A stacked segment's base rides the
    // same scale, so the stack grows as one.
    if (appear < 1.f) {
        t = zero + (t - zero) * appear;
        t0 = zero + (t0 - zero) * appear;
    }
    // A bar that runs the other way is drawn from the smaller end, so the two
    // swap rather than the length going negative.
    bool below = t < t0;
    if (below) {
        float swap = t;
        t = t0;
        t0 = swap;
    }
    // The band runs across the plot for a column chart and down it for a row
    // one, so the two sides of the box swap with the alignment.
    float rx = 0, ry = 0, rw = 0, rh = 0;
    if (horizontal) {
        float bandY = y + (bx - x) * (plotH / (w > 0 ? w : 1));
        float bandH = bw * (plotH / (w > 0 ? w : 1));
        // The value axis runs between the two gutters, from the side the
        // bars are anchored to.
        float ax = x + (c.barAlign == BarAlign::Left ? rowBand : rowValue);
        float aw = w - rowBand - rowValue;
        if (aw < 1) {
            aw = 1;
        }
        float len = aw * (t - t0);
        rx = c.barAlign == BarAlign::Left ? ax + aw * t0
                                          : ax + aw - aw * t0 - len;
        ry = bandY;
        rw = len;
        rh = bandH < 1 ? 1 : bandH;
    } else {
        float span = plotH - farGap;
        float len = span * (t - t0);
        rx = bx;
        rw = bw;
        rh = len;
        ry = c.barAlign == BarAlign::Top ? y + farGap + span * t0
                                         : y + plotH - span * t0 - len;
    }
    Rgba fill = c.barFills ? c.barFills[i] : c.stroke;
    if (c.barGradient) {
        // fill_gradient: across the chart's own range by default, so a tall
        // bar reaches further up the ramp than a short one; per-bar runs the
        // whole ramp inside every bar.
        Rgba from = c.barFillFrom;
        Rgba to = c.barFillTo;
        if (!c.barGradientPerBar && !c.barGradientDiagonal) {
            // The stop the bar actually reaches, as a mix of the two ends.
            Rgba hit = RgbaMix(from, to, t);
            to = hit;
        }
        // The ramp runs along the bar, which is top-to-bottom for a column
        // and left-to-right for a row.
        Path* box = PathNew(ctx, true);
        if (box) {
            PathMoveTo(box, rx, ry);
            PathLineTo(box, rx + rw, ry);
            PathLineTo(box, rx + rw, ry + rh);
            PathLineTo(box, rx, ry + rh);
            PathClose(box);
            if (c.barGradientDiagonal) {
                // Where the bar's two corners fall along the plot's
                // bottom-left to top-right diagonal, as a fraction of it.
                float pw = w > 1e-6f ? w : 1e-6f;
                float ph = plotH > 1e-6f ? plotH : 1e-6f;
                float denom = pw * pw + ph * ph;
                auto project = [&](float px, float py) {
                    return ((px - x) * pw + (ph - (py - y)) * ph) / denom;
                };
                // RgbaMix(a, b, t) is a*t + b*(1-t), so sampling a ramp that
                // runs `from` to `to` at p means mixing the far stop in at p.
                auto sample = [&](float pos) { return RgbaMix(to, from, pos); };
                PathFillGradient(ctx, box, rx, ry + rh, rx + rw, ry,
                                 sample(project(rx, ry + rh)),
                                 sample(project(rx + rw, ry)));
            } else if (horizontal) {
                PathFillGradient(ctx, box, rx, ry, rx + rw, ry,
                                 c.barAlign == BarAlign::Left ? from : to,
                                 c.barAlign == BarAlign::Left ? to : from);
            } else {
                PathFillGradientV(ctx, box, ry, ry + rh,
                                  c.barAlign == BarAlign::Top ? to : from,
                                  c.barAlign == BarAlign::Top ? from : to);
            }
            PathFree(box);
        }
    } else {
        FillRound(ctx, rx, ry, rw, rh, c.barRadius, fill);
    }
    if (!c.barLabels) {
        return;
    }
    // label(..): the value at the end the bar grew to, just inside it, in
    // the foreground unless label_color gave each bar its own. Its text is
    // the value's Display -- f64's for a caller's doubles.
    Str text = c.exact ? ChartFormatValue(GetTempArena(), c.exact[i], true)
                       : ChartFormatValue(GetTempArena(), c.ys[i]);
    Rgba ink = c.barLabelColors ? c.barLabelColors[i] : th.foreground;
    // A value label rides the end of its bar and fades in with it.
    ink = RgbaOpacity(ink, appear);
    // bar.rs label_origin: TEXT_GAP (2) past the value end, or TEXT_HEIGHT
    // (12) before it when the label goes above; centred on a vertical bar,
    // Left beside a left-anchored row and Right beside a right-anchored one.
    Size ls = MeasureText(ctx, text, 10, 0, false, 0, 0);
    float base = c.bases ? c.bases[i] : 0.f;
    bool flipped = c.ys[i] < base;
    if (horizontal) {
        float ty = ry + rh * 0.5f - 5.f;
        bool right = (c.barAlign == BarAlign::Left) != flipped;
        float tx = right ? rx + rw + 2.f : rx - 2.f - ls.w;
        DrawTextAt(ctx, text, tx, ty, ls.w, 12, 10, ink, false, false, -1.f, 0,
                   1.f);
    } else {
        bool past = (c.barAlign == BarAlign::Top) != flipped;
        float ty = past ? ry + rh + 2.f : ry - 12.f;
        DrawTextAt(ctx, text, rx + rw * 0.5f - ls.w * 0.5f, ty, ls.w, 12, 10,
                   ink, false, false, -1.f, 0, 1.f);
    }
}

// plot/tooltip.rs, as a series chart paints it over its plot: the title
// (semibold), then one row per series — a swatch, the name in the muted
// colour, the value at the far end in the row's value colour — in a
// popover box at the compact text size, at least 150 wide, padded 8. The
// rows and the title are TooltipContent::apply's: the caller's text where
// tooltip_title / tooltip_value / tooltip_value_color set it, the chart's
// own otherwise.
Rgba ChartBarTooltipColor(const ChartSeries& c, int index) {
    if (c.barGradient) {
        return c.barGradientDiagonal ? c.stroke : c.barFillFrom;
    }
    return c.barFills ? c.barFills[index] : c.stroke;
}

// The rows TooltipContent::apply writes for a series chart's point `index`:
// open, high, low and close for a candle, the bar for a bar chart, and one
// per series otherwise, in the order the chart added them.
static int ChartSeriesTooltipRows(const ChartSeries& c, int index,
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
        addRow(ChartBarTooltipColor(c, index), c.name, c.ys[index]);
        exactFirst();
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
    const float axisGap = c.xAxis ? 18.f : 0.f;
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
    ChartBarRowValueGaps(valueLabelHalf, &rowBand, &rowValue);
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
            ? (c.barLabels ? 12.f : 10.f)
            : 0.f;
    auto valueTickY = [&](float f) { return barFar + (plotH - barFar) * f; };
    auto drawValueLabels = [&]() {
        float fractions[64];
        int ticks = barRow
                        ? ChartBarRowValueTicks(c.barAlign, w, valueLabelHalf,
                                                intervals + 1, fractions, 64)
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
                                              intervals + 1, gridTicks, 64);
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
        for (int i = 0; i < n; i++) {
            if (candleChart && !candleExtentOk) {
                break;
            }
            float bx = 0;
            if (!band.Tick(i, &bx)) {
                continue;
            }
            bx += x;
            if (c.kind == ChartKind::Bar) {
                DrawBar(ctx, c, i, bx, bw, x, y, w, plotH, lo, hi, th,
                        appearProgress, rowBand, rowValue);
                continue;
            }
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
        if (overPlot && ys && !hasDot && c.kind != ChartKind::Area) {
            overPlot = false;
        }
        Point dotsBuf[5] = {};
        int nDots = 0;
        if (overPlot && ys) {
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
            dotInk[nDotAt] = c.stroke;
            dotAt[nDotAt++] = {targetX, Yat(ys[index])};
            for (int k = 0; k < c.nMore && nDotAt < 5; k++) {
                if (c.more[k].ys) {
                    dotInk[nDotAt] = c.more[k].stroke;
                    dotAt[nDotAt++] = {targetX, Yat(c.more[k].ys[index])};
                }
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
                Str own = c.labels ? Str(c.labels[index])
                                   : StrDup(buildCx.a, Str(fmt("%d", index)));
                ChartTooltipApply(c.tooltipContent, overlay,
                                  c.tooltipContent.Datum(index, c.ys), own,
                                  true, rows, nRows);
                plot::PlotOverlayAttach(ctx, e, {x, y, w, plotH},
                                        overlay->IntoEl());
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
