#ifndef GPUI_UI_CHART_H_
#define GPUI_UI_CHART_H_
/* Themed charts — crates/ui/src/chart */

#include "ui/sizing.h"
#include "ui/sankey.h"
#include "base/plot.h"

namespace gpui {

namespace component {

namespace plot {
struct Tooltip;
}

// Which of crates/ui/src/chart's charts this series is. They share the axis,
// the grid and the labels; what differs is the shape drawn over them.
enum class ChartKind : uint8_t {
    Area,
    Line,
    Bar,
    Candlestick,
    Radar,
    Scatter
};

// plot::Curve. How a run of points is joined: the Catmull-Rom curve
// GPUI draws by default, straight segments, or a stair that steps after each
// point.
using ChartStroke = ::gpui::plot::Curve;

// BarAlignment: which edge of the plot a bar grows from. Bottom is the usual
// column; Left and Right lay the bands down the side and make it a row chart.
enum class BarAlign : uint8_t {
    Bottom,
    Top,
    Left,
    Right
};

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
    // BarChart series after the first: the fill, labels and gradient that
    // `fill`, `label` and `fill_gradient` set on that series. A null fill
    // array and a clear stroke mean the theme's series colour.
    const Rgba* barFills = nullptr;
    bool barLabels = false;
    const Rgba* barLabelColors = nullptr;
    // label(..): the text written for each bar, when the caller formatted
    // it. Null writes the value's own Display.
    const char* const* barLabelTexts = nullptr;
    bool barGradient = false;
    bool barGradientPerBar = false;
    bool barGradientDiagonal = false;
    Rgba barFillFrom = {};
    Rgba barFillTo = {};
    bool hasFill = false;
};

using ::gpui::plot::AxisLabelPlacement;

// y_tick_format / value_tick_format: a caller's tick label text for a value.
// The text lives in `a`, the frame's scratch arena.
using ChartTickFormatFn = Str (*)(Arena* a, double value, void* user);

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
// CandlestickChart, RadarChart, ScatterChart) writes in its hover tooltip, and
// what the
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

// `format!("{}", value)` for the chart's numbers: the fewest decimals that
// read back as the same number, never in exponent form. A chart's data is
// float, so that is f32's Display unless the caller gave the chart doubles
// (`f64`, its `exact` values), which read back as f64's. In `a`.
Str ChartFormatValue(Arena* a, double value, bool f64 = false);

struct ChartSeries;
// bar_chart.rs bar_color: the colour a bar chart's tooltip row shows for bar
// `index` — its own fill, a fill_gradient by its first stop, and the
// chart's default fill for a ramp across the plot, which has no one colour.
Rgba ChartBarTooltipColor(const ChartSeries& c, int index, int series = 0);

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
    // ScatterChart: the x of each datum. A point is drawn only when both
    // axes are finite and inside a pinned domain.
    const float* xs = nullptr;
    // ScatterChart::x_domain: the x axis is pinned to exactly
    // xDomainMin..xDomainMax rather than fitted from zero.
    bool pinnedXDomain = false;
    float xDomainMin = 0;
    float xDomainMax = 0;
    // ScatterChart::x_tick_format; null is ChartFormatTick.
    ChartTickFormatFn xTickFormat = nullptr;
    void* xTickFormatUser = nullptr;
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
    // BarChart::label: formatted text per bar of the first series. Null
    // writes the value's Display.
    const char* const* barLabelTexts = nullptr;
    // BarChart::stacked: several series share a band, one on the next,
    // instead of standing side by side.
    bool barStacked = false;
    // Whether the first series was given a fill of its own. Without one it
    // takes series_color(0), which is chart_2.
    bool barHasFill = false;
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

// The value domain a chart's y axis is scaled to: what the caller named, or
// the extent of the data with zero in it for a bar or a radar, and the
// exact extent of the complete quotes and price lines for a candle.
void ChartValueDomain(const ChartSeries& c, float* outMin, float* outMax);
// bar_chart.rs data_extent: the lowest and highest value a bar reaches,
// before the axis is widened to round ticks. A stack adds the values of a
// band on each side of zero; a group takes the furthest bar.
void ChartBarDataExtent(const ChartSeries& c, float* outMin, float* outMax);
// How many bar widths a band holds, gaps included. A stack is one.
float ChartBarBarsPerBand(const ChartSeries& c);
// Whether value labels stand past the ends of the bars. In a stack they
// sit inside them.
bool ChartBarHasOuterLabels(const ChartSeries& c);
// Whether a group has bars on both sides of zero.
bool ChartBarHasBarsOnBothSides(const ChartSeries& c);
// The room kept under vertical bars for their band labels.
float ChartBarLabelAxisGap(const ChartSeries& c);
// stack_label_fits: a label in a stack needs a gap at both ends along the
// value axis, and must be no wider than the bar across it.
bool ChartStackLabelFits(bool horizontal, float length, float thickness,
                         float textWidth);
// One bar as paint lays it out, in the chart's own pixels.
struct ChartBarFrame {
    int series = 0;
    float x = 0;
    float y = 0;
    float w = 0;
    float h = 0;
    float from = 0;
    float to = 0;
    float base = 0;
    float end = 0;
    float cross = 0;
    float width = 0;
    Corners radii = {};
};
// Lay out the bars of datum `index` the way paint does. `x,y,w,plotH` is
// the plot after the value-axis gutter; `rowBand` and `rowValue` are the
// horizontal gutters. Returns how many bars were written.
int ChartLayoutBars(const ChartSeries& c, int index, float x, float y, float w,
                    float plotH, float rowBand, float rowValue,
                    ChartBarFrame* out, int cap);
// chart/mod.rs series_color: chart_2, chart_4, chart_1, chart_5, chart_3.
Rgba ChartSeriesColor(const Theme& th, int ix);
// scatter_chart.rs: the x and y domains the scales use, pinned or fitted
// from zero to a round number.
void ChartScatterDomain(const ChartSeries& c, float* xLo, float* xHi,
                        float* yLo, float* yHi);
// Where series `series` of datum `index` lands in a plot `width` by
// `height` whose left edge is `plotLeft`. False when that point is not
// drawn.
bool ChartScatterPlace(const ChartSeries& c, int index, int series, float width,
                       float height, float plotLeft, float* x, float* y);
// The nearest drawn point within the hover halo, or false when none is.
bool ChartScatterHover(const ChartSeries& c, float cursorX, float cursorY,
                       float width, float height, float plotLeft, int* index,
                       float* x, float* y);
// candlestick_chart.rs PriceLine::segments: the next run of at least two
// finite prices from `*at` on, as its first and last index. Moves `*at` past
// it, and answers false when there is none.
bool ChartNextLineSegment(const float* values, int n, int* at, int* first,
                          int* last);
// radar_chart.rs scale: the radius scale's domain, ChartValueDomain with zero
// chained in so non-negative data starts at the centre.
void ChartRadarDomain(const ChartSeries& c, float* outMin, float* outMax);
// The fraction of the outer radius value `v` sits at on that domain,
// clamped to the rings.
float ChartRadarFraction(float lo, float hi, float v);

El* ChartEl(Arena* a, const float* ys, int n, Rgba stroke, Rgba fillTop,
            Rgba fillBot, int tickMargin);
// The series a chart element carries, and null for any other element.
ChartSeries* ChartOf(El* e);
const ChartSeries* ChartOf(const El* e);

// One row a series chart's tooltip shows: its swatch, its name and the
// number it reads, before TooltipContent writes the number out.
struct ChartTooltipSeriesRow {
    Rgba swatch = {};
    Str name = {};
    double value = 0;
    // `value` is the caller's double, so it reads in f64's Display.
    bool f64 = false;
    // The row the caller's closures are told, when a row left out before
    // this one makes it other than its place in the list.
    int row = -1;
};
// The rows a series chart's tooltip writes for datum `index`.
int ChartSeriesTooltipRows(const ChartSeries& c, int index,
                           ChartTooltipSeriesRow* rows, int cap);

// chart/mod.rs TooltipContent::apply: write `tooltip` for datum `d` — the
// chart's title, when it has one (`hasTitle`) or the caller gave one, and
// one row per series with the caller's value text and colour.
plot::Tooltip* ChartTooltipApply(const ChartTooltipContent& content,
                                 plot::Tooltip* tooltip, const void* d,
                                 Str title, bool hasTitle,
                                 const ChartTooltipSeriesRow* rows, int count);

// chart/mod.rs MAX_BAND_WIDTH: the widest a bar or candle is by default, in
// pixels, however few bands share the width. Base's ScaleBand no longer caps
// a band; the charts do.
const float kChartMaxBandWidth = 30;
// The size of the dot marking the hovered data point.
const float kChartHoverDotSize = 8;
// HOVER_HALO_SIZE: the ring behind the hovered dot at full focus; the hover
// grows it out of the dot as it fades in.
const float kChartHoverHaloSize = 20;

// chart/mod.rs caller_id: the ElementId a chart carries when the caller names
// none — the source location it was constructed at (Rust's
// ElementId::CodeLocation through #[track_caller]; here the call site's
// __builtin_FILE / __builtin_LINE), folded onto the id stack it was built
// under, which is what a GlobalElementId is. The hover state and the tooltip
// key on it, so a chart built at a site written out once is interactive
// without being handed an id; one site building several sibling charts has
// them share one, which is what Id is for.
uint32_t ChartCallerId(const Ctx* cx, const char* file, int line);

// chart/mod.rs ChartAppear: whether a chart's data draws in the first time it
// is painted, and the key that replays it. Rust also holds this frame's
// PlotAppear here; the charts here are painted by the runtime after they are
// built, so the paint samples it (plot::TrackAppear) and nothing holds it.
struct ChartAppear {
    bool enabled = true;
    uint64_t generation = 0;

    void SetEnabled(bool v) { enabled = v; }
    // set_key: Rust hashes any `impl Hash`; a string key hashes its bytes
    // (FNV-1a) and a number is its own generation.
    void SetKey(Str key);
    void SetKey(uint64_t key) { generation = key; }
    // The generation a chart hands Plot::appear_generation, or false when it
    // opted out, so no appear is tracked and no frames are asked for.
    bool Generation(uint64_t* out) const {
        if (enabled && out) {
            *out = generation;
        }
        return enabled;
    }
};

// What every chart builder carries and sets the same way: the frame arena
// and context it was built in, the tooltip's name, its ElementId and the
// hover and appear switches. `Self` is the chart, which each setter returns
// for the chain.
template <typename Self>
struct ChartBuilder {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Str tooltipName = {};
    Str accessibilityLabel = {};
    // The chart's ElementId, folded onto the id stack it was built under: its
    // construction site unless Id renamed it (chart/mod.rs caller_id).
    uint32_t id = 0;
    // interactive(..): the hitbox under the cursor and what it drives -- the
    // hover emphasis and the tooltip. On by default.
    bool interactive = true;
    // appear(..) / appear_key(..): whether the data draws in the first time
    // the chart is painted, and the key that replays it.
    ChartAppear appear = {};

    Self* This() { return static_cast<Self*>(this); }
    // name(..): what the tooltip calls the series.
    Self* Tooltip(Str name) {
        tooltipName = name;
        return This();
    }
    // Name this plot as an image in the accessibility tree. Decorative
    // plots can leave the label unset.
    Self* AccessibilityLabel(Str label) {
        accessibilityLabel = label;
        return This();
    }
    El* ApplyPlotAccessibility(El* element) const {
        if (accessibilityLabel.s) {
            element->Role(AccessibilityRole::Image)
                ->AriaLabel(accessibilityLabel);
        }
        return element;
    }
    // id(..): rename the chart's ElementId, replacing the construction site.
    // Needed where one site builds several of these as siblings, which would
    // otherwise share one hover state. Unique among those siblings.
    Self* Id(Str name) {
        id = IdFoldName(cx ? cx->path : 0, name);
        return This();
    }
    // interactive(false): stand the chart down. Without its hitbox it
    // neither answers the mouse nor takes the hover from an element drawn
    // over it -- a loading skeleton, an empty-state ring.
    Self* Interactive(bool v) {
        interactive = v;
        return This();
    }
    // appear(..): draw the data in the first time this chart is painted. On
    // by default; the theme sets how long it takes and reduced motion skips
    // it. Turn it off for a chart painted again and again as it scrolls in
    // and out of view, such as one in each row of a long list.
    Self* Appear(bool v) {
        appear.SetEnabled(v);
        return This();
    }
    // appear_key(..): draw the data in again whenever `key` changes, such as
    // the symbol or period a chart shows. Without one the data draws in
    // once, and later data paints in place.
    Self* AppearKey(Str key) {
        appear.SetKey(key);
        return This();
    }
    Self* AppearKey(uint64_t key) {
        appear.SetKey(key);
        return This();
    }
    // Plot::id: the id the chart keeps its state under, its appear and, when
    // interactive, its hover.
    uint32_t PlotId() const { return id; }
    // Plot::interactive: whether it tracks hover and shows its tooltip.
    bool PlotInteractive() const { return interactive; }
    // Plot::appear_generation: false when the chart opted out.
    bool AppearGeneration(uint64_t* out) const {
        return appear.Generation(out);
    }
};

// The charts whose tooltip has a title and rows: chart/mod.rs
// TooltipContent and the builder methods that fill it.
template <typename Self>
struct ChartTooltipBuilder : ChartBuilder<Self> {
    // chart/mod.rs TooltipContent: tooltip_title / tooltip_value /
    // tooltip_value_color.
    ChartTooltipContent tooltipContent = {};

    // tooltip_title: the tooltip's title for the datum, instead of its
    // label.
    Self* TooltipTitle(ChartTooltipTitleFn fn, void* user = nullptr) {
        tooltipContent.title = fn;
        tooltipContent.titleUser = user;
        return this->This();
    }
    // tooltip_value: each row's value text; the raw number by default. `row`
    // is the tooltip row: the series' index in the order the chart added
    // them (always 0 for one series), or open, high, low and close.
    Self* TooltipValue(ChartTooltipValueFn fn, void* user = nullptr) {
        tooltipContent.value = fn;
        tooltipContent.valueUser = user;
        return this->This();
    }
    // tooltip_value_color: each row's value colour, such as green or red by
    // its sign; the tooltip's text colour by default.
    Self* TooltipValueColor(ChartTooltipValueColorFn fn, void* user = nullptr) {
        tooltipContent.valueColor = fn;
        tooltipContent.valueColorUser = user;
        return this->This();
    }
    // tooltip_content: draw the box's content for a datum yourself, in place
    // of the title and rows. The crosshair, the dots and where the box sits
    // stay the chart's.
    Self* TooltipContent(ChartTooltipContentFn fn, void* user = nullptr) {
        tooltipContent.content = fn;
        tooltipContent.contentUser = user;
        return this->This();
    }
    // data(..): the items the chart's points are, one per point, which the
    // tooltip closures above receive as their datum in place of the chart's
    // own number. Rust's charts hold `data` and map it; these hold the
    // numbers, and this is what Rust's closures would have read them from.
    Self* Data(const void* items, int stride) {
        tooltipContent.data = items;
        tooltipContent.dataStride = stride;
        return this->This();
    }
    template <typename T>
    Self* Data(const T* items) {
        return Data((const void*)items, (int)sizeof(T));
    }
};

// The charts laid out in bands or points along a labelled x axis.
template <typename Self>
struct ChartBandBuilder : ChartTooltipBuilder<Self> {
    const char* const* labels = nullptr;
    // tick_margin: 1, every point named, as Rust's charts default to.
    int tickMargin = 1;

    Self* Labels(const char* const* l) {
        labels = l;
        return this->This();
    }
    Self* TickMargin(int t) {
        tickMargin = t;
        return this->This();
    }
};

// The charts over one run of values (more series in AreaChart).
template <typename Self>
struct SeriesChartBuilder : ChartBandBuilder<Self> {
    const float* ys = nullptr;
    // The values as the caller gave them, when it gave doubles (the New
    // overload): what the chart writes out -- a tooltip's numbers, a bar's
    // label -- reads them, in f64's Display. Its geometry stays float.
    const double* exact = nullptr;
    int n = 0;
};

// A pie or donut: each slice is a value and a color, drawn clockwise from
// twelve o'clock (crates/ui/src/chart/pie_chart.rs).
struct PieSlice {
    float value = 0;
    Rgba color = {};
    // outer_radius_fn lets a slice pull in from the rim.
    float outerInset = 0;
    Str label = {};
    // tooltip_name / tooltip_value: the hover row's name and value for this
    // slice. Unset, the row takes the chart's name and `value (share%)`.
    Str tooltipName = {};
    Str tooltipValue = {};
};

// A pie label and the position it will paint at, relative to the center.
struct PieLabelLayout {
    float arcX = 0;
    float arcY = 0;
    float labelX = 0;
    float y = 0;
    Str text = {};
};

void PieSpreadLabels(ArenaVec<PieLabelLayout>& items, float top, float bottom);

struct PieChart : ChartBuilder<PieChart> {
    ArenaVec<PieSlice> slices;
    // 0 until OuterRadius is set: the ring is then 40% of the laid-out
    // height (resolve_outer_radius).
    float outerRadius = 0;
    // Pixels, or a fraction of the ring when innerRadiusIsRatio is set.
    // The last of InnerRadius and InnerRadiusRatio applies.
    float innerRadius = 0;
    bool innerRadiusIsRatio = false;
    float padAngle = 0;
    // label(): a name outside the ring, on a leader line from the slice's own
    // edge. Set on the chart rather than the slice because a slice with no
    // name is simply left unlabelled.
    bool hasLabels = false;
    // DEFAULT_LABEL_GAP: how far past the outer radius the names sit.
    float labelGap = 15;
    bool hasLabelColor = false;
    Rgba labelColor = {};

    static PieChart* New(Ctx* cx, const char* file = __builtin_FILE(),
                         int line = __builtin_LINE());
    PieChart* Slice(float value, Rgba color, float outerInset = 0);
    PieChart* Label(Str text);
    PieChart* OuterRadius(float r);
    PieChart* InnerRadius(float r);
    // A fraction of the ring's outer radius, from 0 (a pie) to 1. NaN is
    // no hole. Replaces InnerRadius; the last call applies.
    PieChart* InnerRadiusRatio(float ratio);
    PieChart* PadAngle(float radians);
    PieChart* LabelGap(float gap);
    PieChart* LabelColor(Rgba c);
    // tooltip_name(..): the slice just added names itself in the hover row,
    // without `Label` drawing leader lines around the ring.
    PieChart* TooltipName(Str name);
    // tooltip_value(..): the row's value text for the slice just added —
    // for a value that is already a ratio, or one drawn from an adjusted
    // number that should not be reported as the datum.
    PieChart* TooltipValue(Str value);
    // The outer radius the ring is laid out with: the set one, or 40% of
    // `height`.
    float ResolveOuterRadius(float height) const;
    // The hole in a ring of radius `ring`: the pixel radius, or that
    // fraction of `ring`. A per-slice inner radius is not on this chart.
    float ResolveInnerRadius(float ring) const;
    // The sum of the values that have a slice: a value that is not finite, or
    // not above zero, has none.
    float Total() const;
    // Each slice's angles, from 0 at twelve o'clock, clockwise. A value
    // without a slice is left out and the others keep their indices.
    void Arcs(ArenaVec<::gpui::plot::ArcData>* out) const;
    El* IntoEl();
};

// chart/mod.rs PointAxes: the grid, value-axis labels and reference lines
// LineChart, AreaChart and CandlestickChart draw, which those builders
// forward to. ChartSeries carries them to the paint.
struct PointAxes : ChartAxisOptions {
    ArenaVec<double> referenceLines;

    void ApplyTo(Arena* a, ChartSeries* chart) const;
};

// AreaChart and LineChart: a run of points with a stroke style, a y domain,
// x axis and grid switches, and the PointAxes both forward to.
template <typename Self>
struct PointChartBuilder : SeriesChartBuilder<Self> {
    Rgba stroke = {};
    ChartStroke strokeStyle = ChartStroke::Natural;
    bool hasYDomain = false;
    float yDomainMin = 0;
    float yDomainMax = 0;
    int pointCount = 0;
    PointAxes axes;
    // x_axis(..) / grid(..): both on by default.
    bool xAxis = true;
    bool grid = true;

    // StrokeStyle: Natural is the default Catmull-Rom curve.
    Self* Natural() {
        strokeStyle = ChartStroke::Natural;
        return this->This();
    }
    Self* Linear() {
        strokeStyle = ChartStroke::Linear;
        return this->This();
    }
    Self* StepAfter() {
        strokeStyle = ChartStroke::StepAfter;
        return this->This();
    }
    // x_axis(false): no x axis line or labels, and no room kept for them.
    Self* XAxis(bool v) {
        xAxis = v;
        return this->This();
    }
    // grid(false): no grid lines.
    Self* Grid(bool v) {
        grid = v;
        return this->This();
    }
    // y_domain(min, max): pin the y axis to min..max instead of fitting every
    // series from zero, where zero is not a meaningful baseline (a price line).
    // The range keeps the 10 DIPs above max the default leaves, and the series
    // are clipped to the plot, so a value outside the range stops at its
    // edge. Nothing is drawn when min equals max.
    Self* YDomain(float min, float max) {
        hasYDomain = true;
        yDomainMin = min;
        yDomainMax = max;
        return this->This();
    }
    // point_count(count): lay the x axis out for `count` evenly spaced
    // points instead of the data's own length. The data takes the leading
    // points in order and the rest stay empty, as an intraday chart does
    // before the close. A count below the data's length has no effect.
    Self* PointCount(int count) {
        pointCount = count;
        return this->This();
    }
    // y_axis: show the y axis's tick labels, one at each of the y ticks.
    // Default false.
    Self* YAxis(bool v = true) {
        axes.yAxis = v;
        return this->This();
    }
    // y_axis_label_placement: in a gutter left of the plot (Outside, the
    // default), or inside it beside their grid lines.
    Self* YAxisLabelPlacement(AxisLabelPlacement placement) {
        axes.axisLabelPlacement = placement;
        return this->This();
    }
    // y_tick_count: how many ticks the y axis carries, evenly spaced from the
    // baseline to the top edge with both ends included. They place the
    // horizontal grid lines and the labels, each reading the value the scale
    // puts at its height. At least 2; default 5.
    Self* YTickCount(int count) {
        axes.yTickCount = count > 2 ? count : 2;
        return this->This();
    }
    // y_tick_format: the text of each y-axis tick label from its value.
    Self* YTickFormat(ChartTickFormatFn format, void* user = nullptr) {
        axes.tickFormat = format;
        axes.tickFormatUser = user;
        return this->This();
    }
    // x_tick_count: label `count` of the x values, spread evenly from the
    // first to the last, instead of every TickMargin-th. With PointCount they
    // spread over every point the axis is laid out for, so they keep their
    // places as the data grows.
    Self* XTickCount(int count) {
        axes.xTickCount = count < 0 ? 0 : count;
        return this->This();
    }
    // grid_columns: divide the plot into `count` columns with vertical grid
    // lines, the first on its left edge. Default 0.
    Self* GridColumns(int count) {
        axes.gridColumns = count < 0 ? 0 : count;
        return this->This();
    }
    // grid_dashed: default true.
    Self* GridDashed(bool dashed) {
        axes.gridDashed = dashed;
        return this->This();
    }
    // reference_line: a dashed line across the plot at `value`, such as a
    // previous close. Call again for more; one outside the y axis is not
    // drawn.
    Self* ReferenceLine(double value) {
        axes.referenceLines.Append(this->a, value);
        return this->This();
    }
    // y_padding: the space kept clear above the highest value and below the
    // lowest. Default 10 above, none below.
    Self* YPadding(float top, float bottom) {
        axes.yPaddingTop = top;
        axes.yPaddingBottom = bottom;
        return this->This();
    }
};

struct AreaChart : PointChartBuilder<AreaChart> {
    // A stacked chart draws its second series over the first one's grid.
    bool overlay = false;
    Rgba fill = {};
    // The bottom stop, when the caller gave the two-stop gradient Rust builds
    // with linear_gradient(0., ..). Alpha 0 means "fade `fill` out".
    Rgba fillBottom = {};
    // The series after the first, in the order `Y()` named them.
    ArenaVec<ChartSeriesExtra> more;

    static AreaChart* New(Ctx* cx, const float* ys, int n,
                          const char* file = __builtin_FILE(),
                          int line = __builtin_LINE());
    // The same over doubles, which the chart keeps for the numbers it
    // writes out (`exact`); it draws them as floats.
    static AreaChart* New(Ctx* cx, const double* ys, int n,
                          const char* file = __builtin_FILE(),
                          int line = __builtin_LINE());
    // `.y(..)`: another series over the same axes. The `Stroke`, `Fill` and
    // `Tooltip` after it belong to that series, the way Rust's chain does.
    AreaChart* Y(const float* ys);
    // name(..): what the tooltip calls the series.
    AreaChart* Tooltip(Str name);
    AreaChart* Stroke(Rgba c);
    AreaChart* Fill(Rgba c);
    // fill(linear_gradient(0., stop(bottom, 0.), stop(top, 1.))).
    AreaChart* Fill(Rgba top, Rgba bottom);
    AreaChart* Overlay(bool v = true);
    El* IntoEl();
};

// LineChart: the same run of points as an area chart, with nothing filled
// under it. Each Y adds a line on the same axes; Stroke and Name after it
// belong to that line.
struct LineChart : PointChartBuilder<LineChart> {
    bool dot = false;
    // The lines after the first, in the order Y() named them.
    ArenaVec<ChartSeriesExtra> more;

    static LineChart* New(Ctx* cx, const float* ys, int n,
                          const char* file = __builtin_FILE(),
                          int line = __builtin_LINE());
    // The same over doubles, which the chart keeps for the numbers it
    // writes out (`exact`); it draws them as floats.
    static LineChart* New(Ctx* cx, const double* ys, int n,
                          const char* file = __builtin_FILE(),
                          int line = __builtin_LINE());
    // y(..): another line over the same axes. The Stroke and Name after it
    // belong to that line.
    LineChart* Y(const float* ys);
    LineChart* Stroke(Rgba c);
    // name(..): the tooltip name of the line added last.
    LineChart* Name(Str name);
    LineChart* Tooltip(Str name);
    LineChart* Dot(bool v = true);
    El* IntoEl();
};

// BarChart: a band per value, the bars rounded at the top.
struct BarChart : SeriesChartBuilder<BarChart> {
    Rgba fill = {};
    // padding_inner / padding_outer: ScaleBand's gaps — between neighbouring
    // bars as a share of a band, and before the first and after the last.
    float paddingInner = 0.4f;
    float paddingOuter = 0.2f;
    // max_band_width: the widest a bar is, however few bands share the
    // width; chart/mod.rs MAX_BAND_WIDTH (30) by default.
    float maxBandWidth = kChartMaxBandWidth;
    float minLength = 0;
    const Rgba* labelColors = nullptr;
    // corner_radii: square unless asked, Corners::all(px(0.)).
    float radius = 0;
    float domainMin = 0;
    float domainMax = 0;
    BarAlign align = BarAlign::Bottom;
    // Stack: the value each bar starts at, one per band.
    const float* bases = nullptr;
    // A series drawn over the grid another one already put down.
    bool overlay = false;
    bool labelValues = false;
    const char* const* labelTexts = nullptr;
    // The series after the first. `value` adds one; fill, label and name
    // after it belong to that series.
    ArenaVec<ChartSeriesExtra> more;
    bool stacked = false;
    bool hasFill = false;
    // value_axis / value_tick_count: the labels down the value axis, and how
    // many ticks they are placed on.
    bool valueAxis = false;
    int valueTickCount = 5;
    AxisLabelPlacement valueAxisLabelPlacement = AxisLabelPlacement::Outside;
    ChartTickFormatFn valueTickFormat = nullptr;
    void* valueTickFormatUser = nullptr;
    int bandCount = 0;
    int bandTickCount = -1;
    bool gridDashed = true;
    // fill(|d, ..|): one colour per bar. The array is the caller's and has to
    // outlive the frame.
    const Rgba* fills = nullptr;
    bool gradient = false;
    bool gradientPerBar = false;
    bool gradientDiagonal = false;
    Rgba gradientFrom = {};
    Rgba gradientTo = {};
    // label_axis(..) / grid(..): both on by default.
    bool labelAxis = true;
    bool grid = true;

    static BarChart* New(Ctx* cx, const float* ys, int n,
                         const char* file = __builtin_FILE(),
                         int line = __builtin_LINE());
    // The same over doubles, which the chart keeps for the numbers it
    // writes out (`exact`); it draws them as floats.
    static BarChart* New(Ctx* cx, const double* ys, int n,
                         const char* file = __builtin_FILE(),
                         int line = __builtin_LINE());
    // value(..): another series. Fill, LabelValues, LabelColors, Name and
    // the gradients after it belong to that series.
    BarChart* Value(const float* ys);
    BarChart* Stacked(bool v = true);
    // name(..): what the tooltip calls the series added last.
    BarChart* Name(Str name);
    BarChart* Tooltip(Str name);
    BarChart* Fill(Rgba c);
    // Show or hide the value-axis tick labels. Enabling this reserves 32 DIPs
    // along the band axis (left of vertical bars, below horizontal ones) for
    // them. Default false.
    BarChart* ValueAxis(bool on = true);
    // How many ticks the value axis carries, evenly spaced from the baseline
    // to the far edge with both ends included, which drives both the grid
    // lines and the value-axis tick labels. Unlike TickMargin, a stride over
    // the band categories, this counts the ticks themselves. Values below 2
    // are raised to 2. Default 5.
    BarChart* ValueTickCount(int count);
    // value_axis_label_placement: in a gutter beside the bars (Outside, the
    // default), or inside the plot beside their grid lines, which keeps the
    // bars' room.
    BarChart* ValueAxisLabelPlacement(AxisLabelPlacement placement);
    // value_tick_format: the text of each value-axis tick label from its
    // value. Default is whole numbers bare and the rest to one decimal.
    BarChart* ValueTickFormat(ChartTickFormatFn format, void* user = nullptr);
    // band_count: lay the band axis out for `count` bands instead of the
    // data's own length; the data takes the leading ones, so each bar keeps
    // its width and place as the data grows.
    BarChart* BandCount(int count);
    // band_tick_count: label `count` of the bands, spread evenly from the
    // first to the last, instead of every TickMargin-th.
    BarChart* BandTickCount(int count);
    // grid_dashed: default true.
    BarChart* GridDashed(bool dashed);
    // label_axis(false): no band axis line or band labels, and no room kept
    // for them under the bars.
    BarChart* LabelAxis(bool v);
    // grid(false): no grid lines.
    BarChart* Grid(bool v);
    // Set the gap between neighbouring bars, as a share of each band.
    // Default 0.4.
    BarChart* PaddingInner(float v);
    // Set the gap before the first bar and after the last, as a share of a
    // band. Default 0.2.
    BarChart* PaddingOuter(float v);
    // Keep every bar at most `width` wide, so a few bars across a wide chart
    // stay narrow instead of filling their bands. Default 30.
    BarChart* MaxBandWidth(float width);
    // Draw every bar at least `length` DIPs long, so a zero or tiny value
    // still shows a stub instead of disappearing into the baseline. The stub
    // grows away from the zero line: to the negative side for a negative
    // value, to the positive side for zero. Default 0.
    BarChart* MinLength(float length);
    BarChart* Radius(float v);
    BarChart* Domain(float lo, float hi);
    BarChart* Alignment(BarAlign v);
    BarChart* Base(const float* y0);
    BarChart* Overlay(bool v = true);
    // BarChart::label(|d| d.desktop.to_string()).
    BarChart* LabelValues(bool v = true);
    // The text of each bar's label, already formatted. Implies LabelValues.
    BarChart* LabelTexts(const char* const* texts);
    // label_color(|d| ..): one colour per bar's label, instead of the
    // theme's foreground for all of them. The array is the caller's and has
    // to outlive the frame.
    BarChart* LabelColors(const Rgba* colors);
    BarChart* Fills(const Rgba* colors);
    // fill_gradient: `perBar` runs the whole ramp inside every bar rather
    // than across the chart's range.
    BarChart* FillGradient(Rgba from, Rgba to, bool perBar = false);
    // fill(|_, bar, chart, _|): one ramp across the whole plot's diagonal,
    // each bar showing the slice of it under its own footprint.
    BarChart* FillGradientDiagonal(Rgba from, Rgba to);
    El* IntoEl();
};

// ScatterChart: each datum is a point placed by an x and a y. A further
// series is another y over the same x; a NaN leaves that series without a
// point for the datum.
struct ScatterChart : ChartTooltipBuilder<ScatterChart> {
    const float* xs = nullptr;
    const float* ys = nullptr;
    int n = 0;
    Rgba fill = {};
    bool hasFill = false;
    ArenaVec<ChartSeriesExtra> more;
    bool yAxis = false;
    bool hasXDomain = false;
    bool hasYDomain = false;
    float xDomainMin = 0;
    float xDomainMax = 0;
    float yDomainMin = 0;
    float yDomainMax = 0;
    ChartTickFormatFn xTickFormat = nullptr;
    void* xTickFormatUser = nullptr;
    ChartTickFormatFn yTickFormat = nullptr;
    void* yTickFormatUser = nullptr;

    static ScatterChart* New(Ctx* cx, const float* xs, const float* ys, int n,
                             const char* file = __builtin_FILE(),
                             int line = __builtin_LINE());
    // `.y(..)`: another series over the same x. Fill and Name after it
    // belong to that series.
    ScatterChart* Y(const float* v);
    ScatterChart* Fill(Rgba c);
    ScatterChart* Name(Str name);
    ScatterChart* YAxis(bool on = true);
    ScatterChart* XDomain(float min, float max);
    ScatterChart* YDomain(float min, float max);
    ScatterChart* XTickFormat(ChartTickFormatFn format, void* user = nullptr);
    ScatterChart* YTickFormat(ChartTickFormatFn format, void* user = nullptr);
    El* IntoEl();
};

// CandlestickChart: open, high, low and close per band, the body colored by
// which way it closed.
struct CandlestickChart : ChartBandBuilder<CandlestickChart> {
    const float* opens = nullptr;
    const float* highs = nullptr;
    const float* lows = nullptr;
    const float* closes = nullptr;
    int n = 0;
    Rgba up = {};
    Rgba down = {};
    float padding = 0.3f;
    float bodyWidthRatio = 0.8f;
    // max_band_width: 30 by default, as for BarChart.
    float maxBandWidth = kChartMaxBandWidth;
    // The price lines, in the order they were added.
    ArenaVec<ChartSeriesExtra> lines;
    bool xAxis = true;
    bool grid = true;
    bool hasYDomain = false;
    float yDomainMin = 0;
    float yDomainMax = 0;
    PointAxes axes;

    static CandlestickChart* New(Ctx* cx, const float* opens,
                                 const float* highs, const float* lows,
                                 const float* closes, int n,
                                 const char* file = __builtin_FILE(),
                                 int line = __builtin_LINE());
    CandlestickChart* Colors(Rgba up, Rgba down);
    CandlestickChart* Padding(float v);
    CandlestickChart* BodyWidthRatio(float v);
    // Keep every candle's band at most `width` wide. Default 30.
    CandlestickChart* MaxBandWidth(float width);
    // Draw a line through the candle centers using prices supplied by the
    // app: `values` holds one per candle and outlives the frame.
    //
    // Call once per line. Each finite price extends the shared scale as
    // needed and appears under `name` in the tooltip. A NaN, Rust's None,
    // stands for no price before a series starts or leaves a gap, and an
    // infinite value leaves one too. An isolated price still affects the
    // scale and tooltip, but has no adjacent price to draw a segment to.
    //
    // In TooltipValue and TooltipValueColor open, high, low and close are
    // rows 0 to 3 and lines start at 4 in the order added. A missing line has
    // no row and leaves later indices unchanged.
    CandlestickChart* Line(Str name, Rgba color, const float* values);
    // x_axis(false): no x axis line or labels, and no room kept for them.
    CandlestickChart* XAxis(bool v);
    // grid(false): no grid lines.
    CandlestickChart* Grid(bool v);
    // y_domain(min, max): pin the y axis to min..max instead of fitting the
    // quotes and price lines. The range keeps the 10 DIPs above max, and
    // candles and price lines are clipped to the plot, so a value outside
    // the range stops at its edge. Nothing is drawn when min equals max.
    CandlestickChart* YDomain(float min, float max);
    // y_axis: show the y axis's tick labels, one at each of the y ticks.
    // Default false.
    CandlestickChart* YAxis(bool v = true);
    // y_axis_label_placement: in a gutter left of the plot (Outside, the
    // default), or inside it beside their grid lines.
    CandlestickChart* YAxisLabelPlacement(AxisLabelPlacement placement);
    // y_tick_count: how many ticks the y axis carries, evenly spaced from the
    // baseline to the top edge with both ends included. At least 2; default 5.
    CandlestickChart* YTickCount(int count);
    // y_tick_format: the text of each y-axis tick label from its value.
    CandlestickChart* YTickFormat(ChartTickFormatFn format,
                                  void* user = nullptr);
    El* IntoEl();
};

// The label of one radar dimension. Text is painted by the plot and inherits
// LabelColor; an element is measured at its natural size and styles itself.
// This is RadarLabel in radar_chart.rs, represented as a POD tag because a
// frame element cannot be retained behind a variant or trait object here.
struct RadarLabel {
    enum class Kind : uint8_t {
        Text,
        Element
    };

    Kind kind = Kind::Text;
    Str text = {};
    El* element = nullptr;

    static RadarLabel Text(Str text);
    static RadarLabel Element(El* element);
};

// radar_chart.rs DEFAULT_LABEL_GAP: the extra gap between the outer ring and
// the labels.
const float kRadarDefaultLabelGap = 10;

// radar_chart.rs hovered_index: the spoke nearest the cursor at `position`
// (relative to the chart's box of `size`), or -1 when the cursor is past the
// labels' ring (`outerRadius` + `labelGap` from the centre) or there are no
// spokes. Spoke 0 points at twelve o'clock and they run clockwise.
int RadarHoveredIndex(int n, float outerRadius, float labelGap, Point position,
                      Size size);

// RadarChart: one value per axis, plotted on rings around a centre. Each
// series is a closed polygon over every spoke; `New` takes the first, and
// each `Value` adds one more, with the `Stroke`, `Fill` and `Tooltip` after
// it belonging to that series, the way Rust's
// `.value(..).stroke(..).fill(..).name(..)` chain does.
struct RadarChart : ChartTooltipBuilder<RadarChart> {
    const float* values = nullptr;
    // The values as the caller gave them, when it gave doubles (the New
    // overload): what the chart writes out -- a tooltip's numbers, a bar's
    // label -- reads them, in f64's Display. Its geometry stays float.
    const double* exact = nullptr;
    int n = 0;
    const RadarLabel* labels = nullptr;
    // The first series' colours; the stroke defaults to chart_1 and the fill
    // to the stroke at 0.3, as series_stroke does.
    Rgba stroke = {};
    Rgba fill = {};
    // The series after the first, in the order `Value` added them. Each one's
    // stroke defaults to the next theme chart colour, cycled.
    ArenaVec<ChartSeriesExtra> more;
    // Whether the last series' fill was set, so a later Stroke leaves it.
    bool lastFillSet = false;
    float domainMin = 0;
    float domainMax = 0;
    bool dot = false;
    float outerRadius = 0;
    int gridLevels = 4;
    // grid(..): the rings and spokes, on by default.
    bool grid = true;
    float labelGap = kRadarDefaultLabelGap;
    Rgba labelColor = {};
    bool hasLabelColor = false;
    // The element IntoEl made, which the hover paints over.
    El* el = nullptr;

    static RadarChart* New(Ctx* cx, const float* values, int n,
                           const char* file = __builtin_FILE(),
                           int line = __builtin_LINE());
    // The same over doubles, which the chart keeps for the numbers it
    // writes out (`exact`); it draws them as floats.
    static RadarChart* New(Ctx* cx, const double* values, int n,
                           const char* file = __builtin_FILE(),
                           int line = __builtin_LINE());
    // value(..): another series over the same spokes.
    RadarChart* Value(const float* ys);
    // name(..): what the tooltip calls the series added last.
    RadarChart* Tooltip(Str name);
    // stroke(..) / fill(..) of the series added last.
    RadarChart* Stroke(Rgba c);
    RadarChart* Fill(Rgba c);
    RadarChart* Labels(const char* const* l);
    RadarChart* Labels(const RadarLabel* l);
    RadarChart* LabelColor(Rgba c);
    RadarChart* LabelGap(float v);
    // max_value(..): the value at the outer ring, which is 0..v.
    RadarChart* MaxValue(float v);
    RadarChart* Domain(float lo, float hi);
    RadarChart* Dot(bool v = true);
    RadarChart* OuterRadius(float v);
    RadarChart* GridLevels(int v);
    // grid(false): no rings or spokes.
    RadarChart* Grid(bool v);
    // resolve_outer_radius: the caller's radius, or two fifths of `height`.
    float ResolveOuterRadius(float height) const;
    El* IntoEl();
};

// One radial bar: its value, and the colour and tooltip text the story sets
// on the datum. An unset colour takes the chart's, then chart_2.
struct RadialBar {
    float value = 0;
    Rgba color = {};
    bool hasColor = false;
    Str tooltipName = {};
    Str tooltipValue = {};
};

// radial_bar_chart.rs: one bar per datum, bent around a shared centre. The
// first datum is the innermost ring, and a bar's length is its value's share
// of MaxValue.
struct RadialBarChart : ChartBuilder<RadialBarChart> {
    ArenaVec<RadialBar> bars;
    // value(..): false until a bar is added, so a chart with no values paints
    // nothing, as Rust's paint returns when the accessor is unset.
    bool valued = false;
    bool hasMaxValue = false;
    float maxValue = 0;
    bool hasColor = false;
    Rgba color = {};
    bool hasInnerRadius = false;
    float innerRadius = 0;
    bool hasOuterRadius = false;
    float outerRadius = 0;
    float startAngle = 0;
    float endAngle = 2.f * 3.14159265358979f;
    bool track = true;
    // The hover this frame paints, set while the chart is drawn. Tests set
    // it to read Emphasis without a window.
    bool hasHover = false;
    float hoverIndex = 0;
    float hoverFocus = 0;

    static RadialBarChart* New(Ctx* cx, const char* file = __builtin_FILE(),
                               int line = __builtin_LINE());
    static RadialBarChart* New(Ctx* cx, const float* values, int n,
                               const char* file = __builtin_FILE(),
                               int line = __builtin_LINE());
    // One more bar. The colour, when given, is that bar's own.
    RadialBarChart* Bar(float value);
    RadialBarChart* Bar(float value, Rgba color);
    // color(..): every bar that was not given its own colour.
    RadialBarChart* Color(Rgba c);
    // max_value(..): the value a full bar stands for. Unset, the largest
    // finite value in the data.
    RadialBarChart* MaxValue(float v);
    RadialBarChart* InnerRadius(float r);
    RadialBarChart* OuterRadius(float r);
    RadialBarChart* StartAngle(float radians);
    RadialBarChart* EndAngle(float radians);
    // track(false): no faint ring behind each bar.
    RadialBarChart* Track(bool v);
    // tooltip_name / tooltip_value for the bar just added.
    RadialBarChart* TooltipName(Str name);
    RadialBarChart* TooltipValue(Str value);
    // radii: the inner and outer radius the bars are laid out between, for a
    // chart `height` tall. A radius that is not above zero, NaN included,
    // becomes zero, and the inner one never passes the outer.
    void Radii(float height, float* inner, float* outer) const;
    // band_scale: the band each bar takes between those radii.
    ::gpui::plot::ScaleBand BandScale(float inner, float outer) const;
    // sweep: the angle a full bar spans, at most one turn, and none when the
    // angles run backwards or are not numbers.
    float Sweep() const;
    // The value of bar `ix`, or false when it has no finite one.
    bool FiniteValue(int ix, float* out) const;
    // The value a full bar stands for.
    float ResolveMaxValue() const;
    // share: the fraction of the sweep bar `ix` fills, 0..1.
    float Share(int ix, float maxValue) const;
    // hovered_index: the bar under `position`, relative to a chart of `size`,
    // or -1 when the cursor is off the bars or on one without a finite value.
    int HoveredIndex(Point position, Size size) const;
    // emphasis: bar `ix`'s opacity this frame. The hovered bar keeps its
    // colour and the others fade by their distance from the glided index.
    float Emphasis(int ix) const;
    El* IntoEl();
};

// SankeyChart: nodes in columns with ribbons between them, each as thick as
// the flow it carries (crates/ui/src/chart/sankey_chart.rs). The layout is
// `Sankey` in base; what is here is the paint and the labels.
// DEFAULT_NODE_WIDTH, DEFAULT_NODE_PADDING and the rest of the chart's own
// defaults, which are not the layout generator's.
const float kSankeyChartNodeWidth = 10;
const float kSankeyChartNodePadding = 16;
const float kSankeyChartLinkOpacity = 0.3f;
const float kSankeyChartMinLinkWidth = 1;
const float kSankeyChartLabelGap = 6;
// MAX_LABEL_WIDTH_RATIO and MAX_LABEL_MARGIN_RATIO: a long label is truncated
// to a modest column beside the flow rather than taking the chart over.
const float kSankeyMaxLabelWidthRatio = 0.2f;
const float kSankeyMaxLabelMarginRatio = 0.6f;

// A styled line of a Sankey node label. An unset colour uses foreground and
// an unset font size uses the plot's 10-DIP text size.
struct SankeyLabel {
    Str text = {};
    Rgba color = {};
    float fontSize = 0;
    bool hasColor = false;

    static SankeyLabel New(Str text);
    SankeyLabel Color(Rgba color) const;
    SankeyLabel FontSize(float fontSize) const;
    float LineHeight() const;
};

struct SankeyChartNode {
    Str label = {};
    // The value shown above the name, when the caller asked for one.
    Str value = {};
    // labels(): a line between the value and the name, in its own colour —
    // the year-over-year change the TSLA statement carries.
    Str note = {};
    Rgba noteColor = {};
    Rgba color = {};
    bool hasColor = false;
    // labels(..) wins over value_label/node_label in Rust. Once CustomLabel
    // is called this arbitrary line list likewise replaces the convenience
    // value/note/name triple above.
    ArenaVec<SankeyLabel> labels;
    bool hasCustomLabels = false;
    // tooltip_name / tooltip_value: the hover row's name (none when unset)
    // and value (the drawn value label, else the raw throughput).
    Str tooltipName = {};
    Str tooltipValue = {};
};

struct SankeyChart : ChartBuilder<SankeyChart> {
    // As many nodes and links as the caller adds; both grow into the frame
    // arena the builder is on.
    ArenaVec<SankeyChartNode> nodes;
    ArenaVec<SankeyLink> links;
    float nodeWidth = kSankeyChartNodeWidth;
    float nodePadding = kSankeyChartNodePadding;
    SankeyAlign align = SankeyAlign::Justify;
    int iterations = 6;
    SankeyValueScale valueScale = SankeyValueScale::Linear;
    float nodeRadius = 0;
    float linkOpacity = kSankeyChartLinkOpacity;
    float minLinkWidth = kSankeyChartMinLinkWidth;
    float labelGap = kSankeyChartLabelGap;
    // Whether the node's throughput is written above its name, which is
    // Rust's value_label.
    bool showValues = false;

    static SankeyChart* New(Ctx* cx, const char* file = __builtin_FILE(),
                            int line = __builtin_LINE());
    // tooltip_name(..) / tooltip_value(..) for the node just added: what
    // the hover row says, for a chart drawing its text through CustomLabel,
    // which never reaches the tooltip.
    SankeyChart* TooltipName(Str name);
    SankeyChart* TooltipValue(Str value);
    // A node, by the order they are added — a link names them by index.
    SankeyChart* Node(Str label);
    SankeyChart* NodeColored(Str label, Rgba color);
    // The value and the note of the node just added.
    SankeyChart* NodeValue(Str text);
    SankeyChart* NodeNote(Str text, Rgba color);
    SankeyChart* CustomLabel(SankeyLabel label);
    SankeyChart* CustomLabels(const SankeyLabel* labels, int n);
    SankeyChart* Link(int source, int target, double value);
    SankeyChart* NodeWidth(float v);
    SankeyChart* NodePadding(float v);
    SankeyChart* NodeAlign(SankeyAlign v);
    SankeyChart* Iterations(int v);
    SankeyChart* ValueScale(SankeyValueScale v);
    SankeyChart* NodeCornerRadius(float v);
    SankeyChart* LinkOpacity(float v);
    SankeyChart* MinLinkWidth(float v);
    SankeyChart* LabelGap(float v);
    SankeyChart* ShowValues(bool v = true);
    El* IntoEl();
};

// raw_throughput: what a node carries in the values the caller gave, which is
// what a label reads — the layout's own value is in scaled units under a
// non-linear scale. Writes one per node.
void SankeyChartThroughput(const SankeyLink* links, int nLinks, double* out,
                           int n);

} // namespace component
} // namespace gpui
#endif // GPUI_UI_CHART_H_
