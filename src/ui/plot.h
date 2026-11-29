#ifndef GPUI_UI_PLOT_H_
#define GPUI_UI_PLOT_H_
/* Plotting for the charts — crates/ui/src/plot

   The unstyled primitives — scales, shapes, axes, grids, labels and hover
   tracking — live in Base (base/plot.h) and are re-exported here, as Rust's
   `pub use gpui_base::plot::*` does. This module adds the styled tooltip
   overlay (plot/tooltip.rs) and the chart helpers the runtime's chart
   renderer shares. */

#include "ui/chart.h"
#include "base/plot.h"
#include "ui/chart_api.h"

namespace gpui {

struct Path;

namespace component {

// The primitives moved to Base (crates/base/src/plot); Rust's component
// plot module re-exports them with `pub use gpui_base::plot::*`. The chart
// façade here names the scales and caches from `component`, as it did
// before the move.
using ::gpui::plot::kPlotAxisGap;
using ::gpui::plot::kPlotTextGap;
using ::gpui::plot::kPlotTextHeight;
using ::gpui::plot::kPlotTextSize;
using ::gpui::plot::PathCache;
using ::gpui::plot::PathCaches;
using ::gpui::plot::ScaleBand;
using ::gpui::plot::ScaleLinear;
using ::gpui::plot::ScaleOrdinal;
using ::gpui::plot::ScalePoint;
using ::gpui::plot::ShapeKey;

// Where a plot's tooltip box goes: it hugs the cursor and flips toward the
// centre past the halfway line, so it never runs off the near edge. Rust
// writes it as four `left/right/top/bottom` branches; the answer here is the
// box's own origin inside the plot.
//
// `gap` is the distance the box keeps from the cursor.
Point PlotTooltipPlace(Point cursor, Size within, Size box, float gap);

// The styled half of crates/ui/src/plot: the tooltip overlay. Its nested
// namespace keeps plot::Tooltip clear of crates/ui/src/tooltip.rs, and
// re-exports everything Base's plot module has.
namespace plot {

using namespace ::gpui::plot;

enum class CrossLineAxis : uint8_t {
    Vertical,
    Horizontal,
    Both
};

struct CrossLine {
    Point point = {};
    float verticalStart = 0;
    bool hasVerticalLength = false;
    float verticalLength = 0;
    float horizontalStart = 0;
    bool hasHorizontalLength = false;
    float horizontalLength = 0;
    float thickness = 1;
    bool dashed = true;
    CrossLineAxis direction = CrossLineAxis::Vertical;

    static CrossLine New(Point point);
    CrossLine* Band(float value);
    CrossLine* Horizontal();
    CrossLine* Both();
    CrossLine* Height(float value);
    CrossLine* Width(float value);
    CrossLine* Span(float start, float length);
    CrossLine* HSpan(float start, float length);
    bool ShowVertical() const;
    bool ShowHorizontal() const;
    El* IntoEl(Ctx* cx) const;
};

struct Dot {
    Point point = {};
    float size = 6;
    Rgba stroke = RgbaTransparent();
    Rgba fill = RgbaTransparent();
    // Diameter of the translucent ring behind the dot; 0 draws no ring.
    float halo = 0;

    static Dot New(Point point);
    Dot* Size(float value);
    Dot* Stroke(Rgba value);
    Dot* Fill(Rgba value);
    Dot* Halo(float value);
    El* IntoEl(Ctx* cx) const;
};

// A single labelled row in a Tooltip: an optional coloured swatch, a muted
// label, and a value, which reads in `valueColor` when it has one.
struct TooltipRow {
    Rgba color = {};
    Str label = {};
    Str value = {};
    Rgba valueColor = {};
    bool hasColor = false;
    bool hasValueColor = false;
};

// tooltip.rs has_swatches: whether the rows keep a swatch slot — when any
// has a swatch, so a plain row's label lines up with the series labels, and
// not when every row is plain.
bool TooltipHasSwatches(const ArenaVec<TooltipRow>& rows);

struct Tooltip {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    float gap = 0;
    bool hasCrossLine = false;
    CrossLine crossLine = {};
    ArenaVec<Dot> dots;
    bool appearance = true;
    bool hasTitle = false;
    Str title = {};
    ArenaVec<TooltipRow> rows;
    ArenaVec<El*> children;
    Point cursor = {};
    Size within = {};
    // Opacity of the whole overlay when set; see Progress. Negative means
    // follow the plot's tracked hover fade.
    float progress = -1.f;
    // Tooltip::glide: whether the crosshair and dots glide between data.
    bool glide = true;

    static Tooltip* New(Ctx* cx, Point cursor, Size within);
    Tooltip* Title(Str value);
    Tooltip* Row(Rgba color, Str label, Str value);
    // plain_row: a row without a swatch, for a figure no series on the plot
    // draws, such as a total or a ratio. Among series rows its label lines
    // up with theirs; without any, the labels sit at the start.
    Tooltip* PlainRow(Str label, Str value);
    // value_color: colour the value of the row added last — by Row or
    // PlainRow — such as green or red by its sign. Before any row it does
    // nothing.
    Tooltip* ValueColor(Rgba color);
    Tooltip* Gap(float value);
    Tooltip* Cross(const CrossLine& value);
    Tooltip* Dots(const Dot* values, int count);
    Tooltip* Appearance(bool value);
    Tooltip* Child(El* value);
    // Fade the whole overlay — crosshair, dots and box — to `value` (0..1).
    // A tooltip rendered by a chart already follows the plot's hover, easing
    // in when the cursor lands on a datum and out after it leaves
    // (PlotHover::Progress); set this to override that, or to fade a tooltip
    // rendered outside a plot.
    Tooltip* Progress(float value);
    // Deprecated upstream for progress().
    Tooltip* Focus(float value);
    // Glide the crosshair and dots between data on the pointer spring, or
    // snap them to each datum. A crosshair glides along the axis it marks
    // only. Turn this off for positions the plot springs itself
    // (PlotHover::Glide). Default true.
    Tooltip* Glide(bool value);
    El* IntoEl();
};

// PlotElement's `overlay.prepaint_as_root(bounds.origin, bounds.size)` for a
// plot the runtime paints (a chart's customPaint, or DrawChart): lay
// `overlay` — what Plot::tooltip returned, Tooltip::IntoEl — out over
// `bounds` and hand it to `plot` as its last child, so the paint walk
// draws it after the plot's marks and the children it already has (a radar's
// element labels). Its box is deferred and paints above sibling content.
//
// `bounds` is the plot's box in window coordinates (Plot::tooltip's
// `bounds`): the overlay's cursor and `within` are relative to it.
void PlotOverlayAttach(PaintCtx* ctx, El* plot, Bounds bounds, El* overlay);

} // namespace plot

// Moved to base/plot.h (gpui::plot); re-exported for component callers.
using ::gpui::plot::ChartAxisPointCount;
using ::gpui::plot::ChartPointRange;
using ::gpui::plot::ChartValueExtent;
using ::gpui::plot::ChartPointValueScale;
using ::gpui::plot::ChartFormatTick;
using ::gpui::plot::ChartTickLabel;
using ::gpui::plot::ChartLabeledItems;
using ::gpui::plot::ChartTickPositions;
using ::gpui::plot::ChartBarValueTickLabels;
using ::gpui::plot::ChartBarValueAxisGap;
using ::gpui::plot::ChartPointLabelAlign;
using ::gpui::plot::BarExtendToMinLength;
using ::gpui::plot::ChartValueTickPositions;
using ::gpui::plot::kChartValueAxisGap;

} // namespace component
} // namespace gpui
#endif // GPUI_UI_PLOT_H_
