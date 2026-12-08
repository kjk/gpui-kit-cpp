/* The layout algorithms — everything under taffy/src/compute.
 *
 * Rust's compute functions take `&mut impl LayoutPartialTree`; here they take
 * a `TaffyTree*`, since there is one tree type (see taffy_tree.h).
 *
 * `compute_cached_layout` takes a closure in Rust and has exactly one caller.
 * That caller is `TaffyTree::ComputeChildLayout`, and the cache check lives
 * inline there rather than in a function taking a callback.
 */

#ifndef GPUI_TAFFY_COMPUTE_H_
#define GPUI_TAFFY_COMPUTE_H_

#include "taffy/taffy_math.h"
#include "taffy/taffy_tree.h"

namespace taffy {

// ─── entry points ────────────────────────────────────────────────────────

// Lay out the root node of a tree, whatever its layout mode. Called once to
// begin a layout run.
void ComputeRootLayout(TaffyTree* tree, NodeId root, SizeAvail availableSpace);

// Mark a node and everything under it as hidden: zero size, at the origin.
LayoutOutput ComputeHiddenLayout(TaffyTree* tree, NodeId node);

// Round a tree of float-valued layouts onto the pixel grid. Reads
// `unroundedLayout` and writes `finalLayout`, so rounding never compounds.
void RoundLayout(TaffyTree* tree, NodeId node);

// Lay out the candidates in `output` for which `node` is the containing
// block. PerformLayout only, and only when the positioning area is set.
// Called inside the cache-miss path so a hit already carries the remainder.
void ComputeOofLayout(TaffyTree* tree, NodeId node, LayoutOutput* output);

// One out-of-flow box, already stored on the node. `surfaced` is translated
// into the box's border box. `overflowContribution` is that box's scrollable
// overflow in the positioning area.
struct OofBoxLayout {
    Layout layout;
    OofCandidates surfaced;
    RectF overflowContribution = RectF::Zero();
};

// Size and position one out-of-flow box. `resolveGridArea` looks up
// `gridOwner`'s track snapshot; the root passes false because it is not a grid
// item of itself. `containerOverflow` is the containing block's overflow
// style: a scroll container may align a box into its scrollable overflow.
// The root's own out-of-flow pass passes Visible, because the initial
// containing block is not a scroll container. `cacheHit`, when set, records
// whether the final layout pass was cached.
OofBoxLayout LayoutOofBox(TaffyTree* tree, const OofCandidate& candidate,
                          SizeF areaSize, PointF areaOffset,
                          Direction direction, bool resolveGridArea,
                          NodeId gridOwner, PointOverflow containerOverflow,
                          ScrollOrigin reversed, bool* cacheHit);

// Lays out `candidates`, appending claimed nodes to `hoisted` and the rest
// to `unclaimed`. `overflowOut` is the scrollable overflow of the claimed
// boxes, in physical coordinates relative to the positioning area's top left.
void PerformOofLayout(TaffyTree* tree, NodeId nodeId, OofCandidates candidates,
                      SizeF areaSize, PointF areaOffset, Direction direction,
                      ContainingBlockClaims claims,
                      PointOverflow containerOverflow, ScrollOrigin reversed,
                      Vec<NodeId>* hoisted, OofCandidates* unclaimed,
                      RectF* overflowOut);

// Static-position alignment for one axis. Exported for the unit tests.
float ResolveStaticOffsetAxis(AxisStaticPosition position, float size,
                              float marginStart, float marginEnd);

// The grid area of `child` inside `grid`, or false when `grid` has no
// track snapshot. `paddingBox` is the inset-resolution area (border box
// minus borders and scrollbar gutters).
bool GridOofArea(TaffyTree* tree, NodeId grid, NodeId child, RectF paddingBox,
                 RectF* out);

// Measures a leaf's intrinsic size. Rust passes a closure; the void* is what
// it would have captured.
using LeafMeasureFn = SizeF (*)(SizeFOpt knownDimensions,
                                SizeAvail availableSpace, void* ctx);

// Apply padding, border and aspect-ratio to a childless node, then defer to
// `measure` for its size. This is the text and image node path.
LayoutOutput ComputeLeafLayout(const LayoutInput& inputs, const Style& style,
                               CalcResolver calc, LeafMeasureFn measure,
                               void* measureCtx);

LayoutOutput ComputeFlexboxLayout(TaffyTree* tree, NodeId node,
                                  const LayoutInput& inputs);

LayoutOutput ComputeGridLayout(TaffyTree* tree, NodeId node,
                               const LayoutInput& inputs);

LayoutOutput ComputeBlockLayout(TaffyTree* tree, NodeId node,
                                const LayoutInput& inputs,
                                BlockContext* blockCtx);

// ─── the styled-size chain every algorithm opens with ───────────────────
//
// Each of taffy's compute functions (leaf, block, flexbox, grid, absolute)
// resolves a node's size styles the same way, spelled out each time in the
// Rust; here the steps are named once.

// `box_sizing_adjustment`: content-box styles the content box, so every
// styled size grows by the padding and border; border-box adds nothing.
inline SizeF BoxSizingAdjustment(BoxSizing boxSizing, SizeF paddingBorderSize) {
    return boxSizing == BoxSizing::ContentBox ? paddingBorderSize
                                              : SizeF::Zero();
}

// `size.maybe_resolve(context, calc).maybe_apply_aspect_ratio(aspect_ratio)
// .maybe_add(box_sizing_adjustment)`: one styled size (size, min-size or
// max-size) as the border-box size it asks for.
inline SizeFOpt ResolveStyledSize(const SizeDim& size, SizeFOpt context,
                                  CalcResolver calc, Optf aspectRatio,
                                  SizeF boxSizingAdjustment) {
    return MaybeAdd(
        MaybeApplyAspectRatio(size.MaybeResolve(context, calc), aspectRatio),
        boxSizingAdjustment);
}

// If both min and max are set in an axis and max <= min, that determines
// the size in that axis.
inline SizeFOpt MinMaxDefiniteSize(SizeFOpt minSize, SizeFOpt maxSize) {
    SizeFOpt out = SizeFOptNone();
    if (IsSome(minSize.w) && IsSome(maxSize.w) && maxSize.w <= minSize.w) {
        out.w = minSize.w;
    }
    if (IsSome(minSize.h) && IsSome(maxSize.h) && maxSize.h <= minSize.h) {
        out.h = minSize.h;
    }
    return out;
}

// A container's own size styles, resolved the way the block, flexbox and grid
// algorithms (and the root of compute_root_layout) each open: the box-sizing
// adjustment, min-size and max-size, the styled size (only under
// SizingMode::InherentSize, otherwise None) and that size clamped between
// them, and the size min and max alone decide. `paddingBorderSize` is the
// caller's own sum of padding and border, so each keeps the Rust's order of
// addition.
struct NodeStyledSizes {
    SizeFOpt size;
    SizeFOpt minSize;
    SizeFOpt maxSize;
    SizeFOpt clampedSize;
    SizeFOpt minMaxDefiniteSize;
};

inline NodeStyledSizes ResolveNodeStyledSizes(const Style& style,
                                              SizeFOpt parentSize,
                                              CalcResolver calc,
                                              SizeF paddingBorderSize,
                                              bool inherentSize) {
    Optf aspectRatio = style.aspectRatio;
    SizeF boxSizingAdjustment =
        BoxSizingAdjustment(style.boxSizing, paddingBorderSize);
    NodeStyledSizes out;
    out.minSize = ResolveStyledSize(style.minSize, parentSize, calc,
                                    aspectRatio, boxSizingAdjustment);
    out.maxSize = ResolveStyledSize(style.maxSize, parentSize, calc,
                                    aspectRatio, boxSizingAdjustment);
    out.size = SizeFOptNone();
    if (inherentSize) {
        out.size = ResolveStyledSize(style.size, parentSize, calc, aspectRatio,
                                     boxSizingAdjustment);
    }
    out.clampedSize = MaybeClamp(out.size, out.minSize, out.maxSize);
    out.minMaxDefiniteSize = MinMaxDefiniteSize(out.minSize, out.maxSize);
    return out;
}

// The early return a container takes when only its size was asked for and
// its styles already fix it: both axes known, or the width when only the
// width was asked for. True, with `*out` set, when it applies.
inline bool ComputeSizeFromStyles(const LayoutInput& inputs,
                                  SizeFOpt styledKnownDimensions,
                                  LayoutOutput* out) {
    if (inputs.runMode != RunMode::ComputeSize) {
        return false;
    }
    if (BothAxisDefined(styledKnownDimensions)) {
        *out = LayoutOutput::FromOuterSize(
            {styledKnownDimensions.w, styledKnownDimensions.h});
        return true;
    }
    if (inputs.axis == RequestedAxis::Horizontal &&
        IsSome(styledKnownDimensions.w)) {
        *out = LayoutOutput::FromOuterSize({styledKnownDimensions.w, 0.0f});
        return true;
    }
    return false;
}

// How far `position: relative` shifts a box, from its resolved insets: left
// wins over right (right over left in RTL), top over bottom, and a missing
// pair does not move it.
inline PointF RelativePositionOffset(RectFOpt inset, Direction direction) {
    Optf negRight = inset.right;
    if (IsSome(negRight)) {
        negRight = -negRight;
    }
    Optf negBottom = inset.bottom;
    if (IsSome(negBottom)) {
        negBottom = -negBottom;
    }
    Optf dx =
        IsRtl(direction) ? Or(negRight, inset.left) : Or(inset.left, negRight);
    return {UnwrapOr(dx, 0.0f), UnwrapOr(Or(inset.top, negBottom), 0.0f)};
}

// ─── shared CSS alignment — taffy/src/compute/common/alignment.rs ────────

// A scrolling child's first baseline is taken at the initial scroll offset
// and clamped to its border box. A scroll box with no baseline uses its bottom.
inline Optf ChildFirstBaseline(Optf firstBaseline, float height,
                               Overflow overflowY) {
    if (IsScrollContainer(overflowY)) {
        return Some(
            F32Max(0.0f, F32Min(UnwrapOr(firstBaseline, height), height)));
    }
    return firstBaseline;
}

// The `safe`/`unsafe` overflow-position fallback for a self-level alignment
// value (align-self / justify-self, and absolutely positioned items). A
// `safe` alignment whose subject overflows falls back to Start.
inline AlignItemsKeyword ResolveSelfAlignmentSafety(AlignItems alignment,
                                                    bool overflows) {
    if (alignment.safety == AlignmentSafety::Safe && overflows) {
        return AlignItemsKeyword::Start;
    }
    return alignment.keyword;
}

// The spec-defined fallbacks for an AlignContent value, returning the bare
// keyword the alignment math should use. Follows
// https://www.w3.org/TR/css-align-3/ plus the resolution of
// https://github.com/w3c/csswg-drafts/issues/10154.
AlignContentKeyword ApplyAlignmentFallback(float freeSpace, int numItems,
                                           AlignContent alignmentMode);

// Used for both align-content and justify-content, in both flexbox and grid.
// CSS Grid does not apply gaps as part of alignment, so grid passes gap = 0.
float ComputeAlignmentOffset(float freeSpace, int numItems, float gap,
                             AlignContentKeyword alignmentMode,
                             bool layoutIsFlexReversed, bool isFirst);

// ─── grid test seams ─────────────────────────────────────────────────────
//
// The CSS Grid internals are private to compute_grid.cpp, but taffy's own unit
// tests reach into three of them. AGENTS.md says to add the seam rather than
// the harness, so these four calls exist for tests/TaffyTests.cpp and have no
// other caller.

// `compute_explicit_grid_size_in_axis`. `maxRepetitions` picks between the
// two `AutoRepeatStrategy` values.
void GridExplicitSizeForTest(const Style& style, Optf autoFitContainerSize,
                             bool maxRepetitions, AbsoluteAxis axis,
                             CalcResolver calc, uint16_t* outAutoRepetitions,
                             uint16_t* outTrackCount);

// `child_min_line_max_line_span`, in OriginZero coordinates.
void GridChildMinMaxSpanForTest(LinePlacement line, uint16_t explicitTrackCount,
                                int16_t* outMinLine, int16_t* outMaxLine,
                                uint16_t* outSpan);

// `compute_grid_size_estimate`. Each of the three out arrays takes the
// negative-implicit, explicit and positive-implicit counts.
void GridSizeEstimateForTest(uint16_t explicitColCount,
                             uint16_t explicitRowCount,
                             const LinePlacement* columns,
                             const LinePlacement* rows, int n,
                             uint16_t* outColCounts, uint16_t* outRowCounts);

// One initialised track, as `initialize_grid_tracks` produced it: whether it
// is a gutter, and its two sizing functions.
struct GridTrackForTest {
    bool isGutter = false;
    bool isCollapsed = false;
    CompactLength min;
    CompactLength max;
};

// `initialize_grid_tracks`. Returns how many tracks it produced, writing up to
// `cap` of them.
int GridInitTracksForTest(const Style& style, AbsoluteAxis axis,
                          uint16_t negativeImplicit, uint16_t explicitCount,
                          uint16_t positiveImplicit, GridTrackForTest* out,
                          int cap);

// Where the placement algorithm put one item, in OriginZero coordinates.
struct GridPlacementForTest {
    int16_t columnStart = 0;
    int16_t columnEnd = 0;
    int16_t rowStart = 0;
    int16_t rowEnd = 0;
};

// `place_grid_items` over `parent`'s children. Returns how many items were
// placed; `outColCounts` and `outRowCounts` take three entries each.
int GridPlaceForTest(TaffyTree* tree, NodeId parent, uint16_t explicitColCount,
                     uint16_t explicitRowCount, GridAutoFlow flow,
                     GridPlacementForTest* out, int cap, uint16_t* outColCounts,
                     uint16_t* outRowCounts);

// ─── scrollable overflow — taffy/src/compute/common/scrollable_overflow.rs

struct ScrollableOverflowContainer {
    bool isScrollContainer = false;
    SizeF size;
    ScrollOrigin reversed;
    RectF padding;
};

// Positions are physical and relative to the parent's client area. Add the
// child's border before propagating its own client-area overflow.
RectF ComputeScrollableOverflowContribution(
    PointF location, SizeF size, RectF scrollableOverflowRect, RectF border,
    PointOverflow overflow, Contain contain,
    const ScrollableOverflowContainer& container, RectF margin = {});

ScrollableOverflow FinalizeScrollableOverflow(RectF rect, SizeF size,
                                              ScrollOrigin reversed,
                                              bool isScrollContainer);
ScrollableOverflow FinalizeInFlowScrollableOverflow(
    RectF rect, const ScrollableOverflowContainer& container,
    Direction direction);

} // namespace taffy

#include "taffy/flex_balance.h"

#endif // GPUI_TAFFY_COMPUTE_H_
