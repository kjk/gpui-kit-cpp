// The chart hover overlay a series chart paints over its plot: crosshair, a
// dot per series and the tooltip. This is themed component code -- it uses
// plot::Dot / plot::Tooltip and the theme tokens -- so it lives here and the
// runtime reaches it through gpui::SetChartHoverPaint(). Rust:
// crates/ui/src/chart, Plot::tooltip.

#include "gpui.h"
#include "ui/chart.h"
#include "ui/plot.h"

#include "base/motion.h"

#include <math.h>

namespace gpui {

namespace component {

namespace {

// chart/mod.rs point charts: line and area, whose x scale is the point range.
bool IsPointChart(ChartKind kind) {
    return kind == ChartKind::Line || kind == ChartKind::Area;
}

int ClampIndex(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

float Clamp01(float v) {
    return v < 0 ? 0 : (v > 1 ? 1 : v);
}

} // namespace

namespace {

// The ScaleBand a bar or candle chart lays its bands out on.
ScaleBand BandOf(const ChartSeries& c, int n, float w) {
    const float range[2] = {0.f, w};
    ScaleBand band = ScaleBand::New(n, range, 2)
                         .BandCount(c.bandCount)
                         .MaxBandWidth(c.maxBandWidth);
    band.paddingInner = c.bandPadding;
    band.paddingOuter = c.bandPaddingOuter;
    return band;
}

// DrawChart's Yat: the point value scale for a point chart, the value domain
// for bars and candles. Returns the offset inside the plot box.
float YOffset(const ChartSeries& c, float plotH, float v) {
    if (IsPointChart(c.kind)) {
        ScaleLinear scale = ChartPointValueScale(c, plotH);
        float at = 0;
        if (scale.Tick(v, &at)) {
            return at;
        }
        return 0;
    }
    float lo = 0;
    float hi = 0;
    ChartValueDomain(c, &lo, &hi);
    float t = hi > lo ? (v - lo) / (hi - lo) : 0.f;
    t = Clamp01(t);
    return 10.f + (1.f - t) * (plotH - 10.f);
}

// plot/tooltip.rs, as a series chart paints it over its plot: the title
// (semibold), then one row per series -- a swatch, the name in the muted
// colour, the value at the far end in the row's value colour -- in a popover
// box at the compact text size, at least 150 wide, padded 8. The rows and the
// title are TooltipContent::apply's: the caller's text where tooltip_title /
// tooltip_value / tooltip_value_color set it, the chart's own otherwise.
// The rows TooltipContent::apply writes for a series chart's point `index`:
// open, high, low and close for a candle, the bar for a bar chart, and one per
// series otherwise, in the order the chart added them.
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

} // namespace

void ChartHoverPaint(PaintCtx* ctx, El* e, const ChartHoverInput* in) {
    if (!in || !in->chart || !in->idCtx) {
        return;
    }
    const ChartSeries& c = *(const ChartSeries*)in->chart;
    const int n = in->n;
    const float x = in->x;
    const float y = in->y;
    const float w = in->w;
    const float plotH = in->plotH;

    auto Xat = [&](int i) -> float {
        if (n <= 1) {
            return x + in->pointRange1 * 0.5f;
        }
        return x + (in->pointRange1 * (float)i / (float)(n - 1));
    };
    auto Yat = [&](float v) -> float { return y + YOffset(c, plotH, v); };

    // No tooltip while the marks draw in: its dots would land on data not
    // painted yet.
    bool overPlot = !in->appearing && ctx->mouseX >= x &&
                    ctx->mouseX <= x + w && ctx->mouseY >= y &&
                    ctx->mouseY <= y + plotH;
    int index = 0;
    float lineX = ctx->mouseX;
    if (overPlot) {
        if (c.kind == ChartKind::Bar || c.kind == ChartKind::Candlestick) {
            ScaleBand band = BandOf(c, n, w);
            index = band.NearestIndex(ctx->mouseX - x);
            float bx = 0;
            if (index >= n) {
                // An empty band, laid out by band_count, has no datum and so
                // no tooltip.
                overPlot = false;
                index = 0;
            } else if (band.Tick(index, &bx)) {
                lineX = x + bx + band.BandWidth() * 0.5f;
            }
        } else {
            float step = in->pointRange1 / (float)(n - 1);
            float t = n > 1 && step > 0 ? (ctx->mouseX - x) / step : 0.f;
            index = (int)lroundf(t);
            index = ClampIndex(index, 0, n - 1);
            lineX = Xat(index);
        }
    }
    Point dotsBuf[5] = {};
    int nDots = 0;
    if (overPlot && in->ys) {
        dotsBuf[nDots++] = {lineX - x, Yat(in->ys[index]) - y};
        for (int k = 0; k < c.nMore && nDots < 5; k++) {
            if (c.more[k].ys) {
                dotsBuf[nDots++] = {lineX - x, Yat(c.more[k].ys[index]) - y};
            }
        }
    }
    plot::TooltipState live = {};
    const plot::TooltipState* livePtr = nullptr;
    Point cursor = {ctx->mouseX - x, ctx->mouseY - y};
    if (overPlot) {
        live =
            plot::TooltipState::New(index, {lineX - x, cursor.y}, dotsBuf, nDots);
        livePtr = &live;
    }
    plot::PlotHover hover = {};
    Point lingerCursor = cursor;
    bool show = overPlot;
    float focus = 1.f;
    Ctx& hoverCx = *in->idCtx;
    if (ctx->window && ctx->app) {
        show = plot::TrackHover(&hoverCx, livePtr, overPlot ? &cursor : nullptr,
                                &hover, &lingerCursor);
        if (show) {
            focus = hover.Progress();
            index = hover.State().index;
            index = ClampIndex(index, 0, n - 1);
            lineX = x + hover.State().crossLine.x;
            if (hover.State().dotCount > 0 && hover.State().dots) {
                lineX = x + hover.State().dots[0].x;
            }
        }
    }
    if (!(show && focus > 0.f && in->ys && index >= 0 && index < n)) {
        return;
    }

    const bool bandHover =
        c.kind == ChartKind::Bar || c.kind == ChartKind::Candlestick;
    const plot::TooltipState& held = hover.State();
    float targetX = lineX;
    if (held.dotCount > 0 && held.dots) {
        targetX = x + held.dots[0].x;
    }
    // The datum's dots, one per series in the order the hover state recorded
    // them, with the colour of the series each marks.
    Point dotAt[5] = {};
    Rgba dotInk[5] = {};
    int nDotAt = 0;
    dotInk[nDotAt] = c.stroke;
    dotAt[nDotAt++] = {targetX, Yat(in->ys[index])};
    for (int k = 0; k < c.nMore && nDotAt < 5; k++) {
        if (c.more[k].ys) {
            dotInk[nDotAt] = c.more[k].stroke;
            dotAt[nDotAt++] = {targetX, Yat(c.more[k].ys[index])};
        }
    }
    for (int k = 0; held.dots && k < held.dotCount && k < nDotAt; k++) {
        dotAt[k] = {x + held.dots[k].x, y + held.dots[k].y};
    }
    if (!(ctx->window && ctx->window->frameArena)) {
        return;
    }

    // Plot::tooltip: a plot::Tooltip with the crosshair -- a band the width of
    // the slot for a bar or a candle -- and a dot per series, laid out over the
    // plot and painted after it, as PlotElement does with the overlay
    // Plot::tooltip returns. Positions are the plot's.
    Ctx buildCx = hoverCx;
    buildCx.a = ctx->window->frameArena;
    plot::Tooltip* overlay = plot::Tooltip::New(&buildCx, lingerCursor, {w, plotH})
                                 ->Gap(8)
                                 ->Progress(focus);
    if (bandHover) {
        ScaleBand band = BandOf(c, n, w);
        float bandX = targetX - x;
        if (c.kind == ChartKind::Bar) {
            // bar_chart.rs: the band sits where PlotHover::glide has taken it,
            // which the tooltip must not glide again (`.glide(false)`).
            Spring policy =
                plot::PointerSpring(ctx->app).WithTravel(!hover.IsEntering());
            bandX = motion::spring(&hoverCx,
                                   motion::TransitionId(StrL("__plot-hover"),
                                                        StrL("band")),
                                   targetX, policy) -
                    x;
            overlay->Glide(false);
        }
        plot::CrossLine cross = plot::CrossLine::New({bandX, 0});
        cross.Span(0, plotH)->Band(band.BandWidth());
        overlay->Cross(cross);
    } else {
        // area_chart.rs / line_chart.rs: the crosshair confined to the plot,
        // and each series' dot with its halo.
        plot::CrossLine cross =
            plot::CrossLine::New({targetX - x, held.crossLine.y});
        cross.Height(plotH);
        overlay->Cross(cross);
        plot::Dot dots[5];
        for (int k = 0; k < nDotAt; k++) {
            dots[k] = plot::Dot::New({dotAt[k].x - x, dotAt[k].y - y});
            dots[k]
                .Size(kChartHoverDotSize)
                ->Halo(kChartHoverHaloSize)
                ->Stroke(in->background)
                ->Fill(dotInk[k]);
        }
        overlay->Dots(dots, nDotAt);
    }
    ChartTooltipSeriesRow rows[5] = {};
    int nRows = ChartSeriesTooltipRows(c, index, rows, 5);
    Str own = c.labels ? Str(c.labels[index])
                       : StrDup(buildCx.a, Str(fmt("%d", index)));
    ChartTooltipApply(c.tooltipContent, overlay,
                      c.tooltipContent.Datum(index, c.ys), own, true, rows,
                      nRows);
    plot::PlotOverlayAttach(ctx, e, {x, y, w, plotH}, overlay->IntoEl());
}

// Installed from component::Init: the runtime calls this for a chart under the
// pointer, and draws nothing when it is not installed (a primitives build).
void ChartHoverInit() {
    SetChartHoverPaint(&ChartHoverPaint);
}

} // namespace component

} // namespace gpui
