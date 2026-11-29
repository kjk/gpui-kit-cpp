#ifndef GPUI_UI_CHART_API_H_
#define GPUI_UI_CHART_API_H_

#include "base/plot.h"

namespace gpui {

// y_tick_format / value_tick_format: a caller tick label text for a value.
using ChartTickFormatFn = Str (*)(Arena* a, double value, void* user);

// Chart data model (crates/ui/src/chart).
// Chart data model (crates/ui/src/chart). gpui itself has no charts -- only
// canvas() -- so the series a chart is built from live beside the plot
// primitives this layer already owns.

// One more band or line over the same axes. Rust's AreaChart takes a `y`
// accessor per series — `.y(..).stroke(..).fill(..).name(..)`, as many times
// as there are series — and they share one domain and one grid. This is that
// list, past the first, which lives on the ChartSeries itself.
struct ChartSeriesExtra {
    const float* ys = nullptr;
    Rgba stroke = {};
    Rgba fillTop = {};
    Rgba fillBot = {};
    // The series' own name in the tooltip, the way `name(..)` sets it.
    Str name = {};
};


// chart/mod.rs TooltipContent's closures, which receive the datum `d`: an
// item of what the chart's Data(..) gave it, or without that the chart's own
// number for the point (a `const float*` into the first series). `row` is
// the tooltip row -- a series, in the order the chart added them, or open,
// high, low and close -- and `value` the number it reads. Text lives in `a`,
// the frame's scratch arena.
using ChartTooltipTitleFn = Str (*)(Arena* a, const void* d, void* user);
using ChartTooltipValueFn = Str (*)(Arena* a, const void* d, int row,
                                    double value, void* user);
using ChartTooltipValueColorFn = Rgba (*)(const void* d, int row, double value,
                                          void* user);
// tooltip_content: the tooltip box's content for datum `d`, drawn by the
// caller in place of the title and rows. It is built while the chart paints,
// in `cx`'s arena (the frame's), then laid out over the plot and painted
// after it, the way PlotElement prepaints Plot::tooltip's overlay.
using ChartTooltipContentFn = El* (*)(Ctx * cx, const void* d, void* user);

// chart/mod.rs TooltipContent: what a chart (LineChart, AreaChart, BarChart,
// CandlestickChart, RadarChart) writes in its hover tooltip, and what the
// charts' tooltip_title / tooltip_value / tooltip_value_color /
// tooltip_content builders set.
struct ChartTooltipContent {
    ChartTooltipTitleFn title = nullptr;
    void* titleUser = nullptr;
    ChartTooltipValueFn value = nullptr;
    void* valueUser = nullptr;
    ChartTooltipValueColorFn valueColor = nullptr;
    void* valueColorUser = nullptr;
    ChartTooltipContentFn content = nullptr;
    void* contentUser = nullptr;
    // The chart's `data`: `dataStride` bytes per item, one item per point.
    // Null when the chart was given its numbers alone.
    const void* data = nullptr;
    int dataStride = 0;

    // The datum the closures receive for point `index`: the item of `data`,
    // or `own`, the chart's number for it.
    const void* Datum(int index, const float* own) const;
    // title_text: the caller's title for datum `d`, or `fallback`, the
    // chart's own, which a chart may not have (`hasFallback` false). False
    // when there is none.
    bool TitleText(Arena* a, const void* d, Str fallback, bool hasFallback,
                   Str* out) const;
    // value_text: the caller's text for row `row`, or the raw number.
    Str ValueText(Arena* a, const void* d, int row, double value,
                  bool f64 = false) const;
    // The caller's colour for row `row`'s value; false for the tooltip's
    // text colour.
    bool ValueColor(const void* d, int row, double value, Rgba* out) const;
};


// `index` — its own fill, a fill_gradient by its first stop, and the

// The value-axis options a chart's paint reads: what the point charts'
// PointAxes builds and BarChart's value-axis setters fill.
struct ChartAxisOptions {
    // y_axis: tick labels at each of the yTickCount y ticks.
    bool yAxis = false;
    // y_axis_label_placement / value_axis_label_placement.
    AxisLabelPlacement axisLabelPlacement = AxisLabelPlacement::Outside;
    // y_tick_count: the y ticks, both ends included, which place the
    // horizontal grid lines and the labels. At least 2.
    int yTickCount = 5;
    // y_tick_format / value_tick_format; null is whole numbers bare and the
    // rest to one decimal.
    ChartTickFormatFn tickFormat = nullptr;
    void* tickFormatUser = nullptr;
    // x_tick_count / band_tick_count: label that many items spread from the
    // first to the last instead of every tickMargin-th. -1 is None.
    int xTickCount = -1;
    // grid_columns: vertical grid lines, the first on the left edge.
    int gridColumns = 0;
    // grid_dashed.
    bool gridDashed = true;
    // y_padding: the space kept above the highest value and below the
    // lowest.
    float yPaddingTop = 10;
    float yPaddingBottom = 0;
};


struct ChartSeries : ChartAxisOptions {
    ChartKind kind = ChartKind::Area;
    const float* ys = nullptr;
    // The first series as the caller gave it, when it gave doubles: what the
    // chart writes out reads these, in f64's Display. Null for float data.
    const double* exact = nullptr;
    int n = 0;
    // The series after the first. They share `n`, the domain and the axes.
    const ChartSeriesExtra* more = nullptr;
    int nMore = 0;
    int tickMargin = 15;
    // The x-axis labels, one per point; without them the index is drawn.
    const char* const* labels = nullptr;
    // A second series drawn over the first, as a stacked area chart does.
    bool overlay = false;
    Rgba stroke = {};
    Rgba fillTop = {};
    Rgba fillBot = {};
    // The value domain the y axis is scaled to. Both zero takes it from the
    // data, which is what a ScaleLinear over the data's own extent does; the
    // system monitor's charts say 0..100 instead.
    float domainMin = 0;
    float domainMax = 0;
    // AreaChart / LineChart::y_domain: the y axis is pinned to exactly
    // domainMin..domainMax rather than fitted from zero, and the series are
    // clipped to the plot so a value outside it stops at its edge.
    bool pinnedDomain = false;
    // AreaChart / LineChart::point_count: the x axis is laid out for this
    // many points and the data fills the leading ones. 0 is the data's own
    // length; a count below it has no effect.
    int pointCount = 0;
    // reference_line: dashed lines across the plot at these values.
    const double* referenceLines = nullptr;
    int nReferenceLines = 0;
    // BarChart::band_count: the band axis laid out for this many bands, the
    // data on the leading ones. 0 is the data's own length.
    int bandCount = 0;
    // Candlestick: the other three values per point, and the two colors a
    // candle takes depending on which way it closed.
    const float* opens = nullptr;
    const float* highs = nullptr;
    const float* lows = nullptr;
    Rgba up = {};
    Rgba down = {};
    // Bar: ScaleBand's inner and outer padding, and how round the top of a
    // bar is.
    float bandPadding = 0.2f;
    float bandPaddingOuter = 0.1f;
    // max_band_width: the widest a bar or candle is, however few bands share
    // the width (chart/mod.rs MAX_BAND_WIDTH, 30 by default).
    float maxBandWidth = 30.f;
    float barRadius = 4;
    BarAlign barAlign = BarAlign::Bottom;
    // Stack: where each bar starts, so a series drawn over another one sits
    // on top of it rather than in front of it. Null starts every bar at zero.
    const float* bases = nullptr;
    // BarChart::label: the value written at the bar's growing end.
    bool barLabels = false;
    // BarChart::label_color: one colour per bar's label; foreground when
    // null. The array is the caller's and has to outlive the frame.
    const Rgba* barLabelColors = nullptr;
    // BarChart::min_length: every bar at least this many DIPs long, grown
    // away from the zero line the way its value would.
    float barMinLength = 0;
    // BarChart::value_axis: tick labels down the value axis, which reserve
    // kValueAxisGap along the band axis for themselves.
    bool valueAxis = false;
    // BarChart::value_tick_count: how many ticks the value axis carries,
    // both ends included (so one more than its intervals), which drives the
    // grid spacing and the labels alike. A count, unlike tickMargin, which is
    // a stride over the band categories. At least 2.
    int valueTickCount = 5;
    // BarChart::fill(|d, ..|): a colour per bar rather than one for the lot.
    const Rgba* barFills = nullptr;
    // BarChart::fill_gradient: the two stops a bar is filled between. Run
    // across the chart's own range by default, or down each bar on its own
    // when barGradientPerBar is set.
    bool barGradient = false;
    bool barGradientPerBar = false;
    // fill(|_, bar, chart, _|): one ramp across the whole plot, on its
    // bottom-left to top-right diagonal, with every bar filled by the slice
    // of it that falls under its own footprint. The stops then differ from
    // bar to bar, which the other two modes' single pair cannot express.
    bool barGradientDiagonal = false;
    Rgba barFillFrom = {};
    Rgba barFillTo = {};
    // StrokeStyle and LineChart::dot, both of which the area chart shares.
    ChartStroke strokeStyle = ChartStroke::Natural;
    bool dot = false;
    // CandlestickChart::body_width_ratio: how much of a band the body takes.
    float bodyWidthRatio = 0.8f;
    // RadarChart::outer_radius / grid_levels, and its own dot flag.
    float radarRadius = 0;
    int gridLevels = 4;
    // grid(false): no grid lines (a radar's rings and spokes). On by default.
    bool grid = true;
    // x_axis(false) / BarChart::label_axis(false): no axis along the band or
    // x axis — its line and its labels — and no AXIS_GAP kept for them.
    bool xAxis = true;
    // Plot::id returning Some: the chart takes the pointer, and shows a
    // crosshair and a tooltip for whatever it is over. Every themed chart
    // sets it; a hand-built ChartEl is a plot with no id and stays still.
    bool tooltip = false;
    // That id, folded onto the id stack (component::ChartCallerId): what the
    // hover state, its springs and the appear key on.
    uint32_t id = 0;
    // Plot::appear_generation: whether the data draws in the first time the
    // chart is painted (plot::TrackAppear under `id`), and the generation
    // that replays it. A hand-built ChartEl does not appear.
    bool appear = false;
    uint64_t appearGeneration = 0;
    // The name the tooltip's row goes by.
    Str name = {};
    // tooltip_title / tooltip_value / tooltip_value_color.
    ChartTooltipContent tooltipContent = {};
};



// `format!("{}", value)` for the chart's numbers: the fewest decimals that
// read back as the same number, never in exponent form. A chart's data is
// float, so that is f32's Display unless the caller gave the chart doubles
// (`f64`, its `exact` values), which read back as f64's. In `a`.
Str ChartFormatValue(Arena* a, double value, bool f64 = false);

struct ChartSeries;
// bar_chart.rs bar_color: the colour a bar chart's tooltip row shows for bar
// chart's default fill for a ramp across the plot, which has no one colour.
Rgba ChartBarTooltipColor(const ChartSeries& c, int index);

// The scale math the painter and the hover overlay share.
void ChartValueDomain(const ChartSeries& c, float* outMin, float* outMax);
void ChartRadarDomain(const ChartSeries& c, float* outMin, float* outMax);
float ChartRadarFraction(float lo, float hi, float v);
Rgba ChartBarTooltipColor(const ChartSeries& c, int index);

namespace plot {


// Chart math helpers shared with the runtime (was ui/plot.h).

// chart/mod.rs point_range: the x range a point scale spreads `dataLen`
// points over, when the axis is laid out for `pointCount` of them across
// `width` from `start`. The data takes the leading points, so each keeps its
// place as the data grows.
void ChartPointRange(float start, float width, int dataLen, int pointCount,
                     float out[2]);

// chart/mod.rs ValueExtent: the value range a y scale spans and the pixel
// range it maps onto, in double so a tick label can read the value at any
// height of the plot.
struct ChartValueExtent {
    double lo = 0;
    double hi = 0;
    float bottom = 0;
    float top = 0;

    // The value the scale puts at pixel `y`.
    double ValueAt(float y) const;
    // The pixel the scale puts `value` at; false for a scale with no extent.
    bool PositionOf(double value, float* out) const;
};

// chart/mod.rs point_value_scale: the y scale of a point chart, from
// `height` less the bottom y_padding up to the top one. A pinned domain
// (y_domain) maps its ends onto that range; otherwise the scale fits every
// series from zero. Rust takes the values as an iterator; here they are the
// ChartSeries the chart built. The extent is written when asked for.
ScaleLinear ChartPointValueScale(const ChartSeries& chart, float height,
                                 ChartValueExtent* extent = nullptr);

// VALUE_AXIS_GAP: the least space kept beside the plot for value-axis tick
// labels drawn outside it; wider labels widen it (value_axis_gap).
const float kChartValueAxisGap = 32;

// format_tick: whole numbers bare, the rest to one decimal. In `a`.
Str ChartFormatTick(Arena* a, double value);
// The chart's own format for a tick value: its tick format, or format_tick.
Str ChartTickLabel(Arena* a, const ChartSeries& chart, double value);

// labeled_items: which of `len` items carry a category label —`labelCount`
// of them spread evenly from the first to the last, or every `tickMargin`-th
// when it is -1 (None). Writes `len` flags.
void ChartLabeledItems(int len, int labelCount, int tickMargin, bool* out);

// PointAxes::tick_positions: `count` (at least 2) y ticks evenly spaced in
// pixels from the top edge (0) to the baseline (`height`), both included.
// Writes at most `cap`; returns how many there are.
int ChartTickPositions(int count, float height, float* out, int cap);

// BarChart::value_tick_labels: the value-axis tick label text, from the
// domain maximum at the far end down to the minimum at the baseline.
int ChartBarValueTickLabels(Arena* a, const ChartSeries& chart, Str* out,
                            int cap);

// BarChart::value_axis_gap: the gutter the value-axis labels take along the
// band axis —none unless they are shown outside the plot, a line of text
// below horizontal bars, and `measured` (value_axis_gap) beside vertical ones.
float ChartBarValueAxisGap(const ChartSeries& chart, float measured);

// build_point_x_labels' alignment: a label on the first point is
// left-aligned, one on the axis's last point right-aligned, and the rest —// including the last datum of data laid out for more points —centered.
plot::PlotTextAlign ChartPointLabelAlign(int index, int pointCount);

// bar_chart.rs extend_to_min_length: push a bar's value end (`tick`, in
// pixels) away from `zero` until the bar is `min` long, in the direction its
// value grows for `alignment` —toward the origin for Bottom and Right.
float BarExtendToMinLength(float tick, float zero, bool negative,
                           BarAlign alignment, float min);

// bar_chart.rs value_tick_positions: `count` (at least 2) evenly spaced tick
// positions from `far` through `baseline`, both included. Writes at most
// `cap` and returns how many there are.
int ChartValueTickPositions(float farEdge, float baseline, int count,
                            float* out, int cap);


// The size of the dot marking the hovered data point and the ring behind it
// at full focus (was ui/chart.h; the runtime paints the dot, the themed hover
// overlay draws the ring).
const float kChartHoverDotSize = 8;
const float kChartHoverHaloSize = 20;


} // namespace plot

} // namespace gpui

#endif // GPUI_UI_CHART_API_H_
