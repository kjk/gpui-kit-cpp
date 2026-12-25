/* Ported from crates/base/src/positioner.rs, mod tests.
 *
 * Two groups, as upstream has them: the positioner's own cases, and the ones
 * that moved in from the tooltip module when its private placement logic was
 * merged into the shared one. */

#include "Test.h"

static const float kMargin = 4.f;
static const float kViewW = 500.f;
static const float kViewH = 400.f;

static Bounds Trigger(float x, float y, float w, float h) {
    Bounds r = {x, y, w, h};
    return r;
}

// Named apart from gpui::Side, the enum.
static Positioned AtSide(Bounds trigger, const Placement* placement,
                         PopupAlign align, float popupW, float popupH) {
    return PositionSide(trigger, {popupW, popupH}, {kViewW, kViewH}, kMargin,
                        placement, align, 0);
}

static void PrefersTheRequestedSideWhenItFits() {
    Placement top = Placement::Top;
    Positioned p =
        AtSide(Trigger(200, 200, 40, 20), &top, PopupAlign::Center, 80, 30);

    utassert(p.hasPlacement && p.placement == Placement::Top);
    utassertnear(p.bounds.Bottom(), 200.f);
}

// positioner.rs an_area_beyond_the_window_replaces_the_viewport.
static void AnAreaBeyondTheWindowReplacesTheViewport() {
    Bounds area = {-100, -50, 800, 650};
    auto below = [&](float width) {
        return PositionSideWithin({10, 380, 40, 20}, {width, 100}, area,
                                  EdgesAll(kMargin), Placement::Bottom,
                                  Align::End);
    };
    Positioned position = below(80);
    utassert(position.placement == Placement::Bottom);
    utassertnear(position.bounds.x, -30.f);
    utassertnear(position.bounds.y, 400.f);
    utassertnear(below(200).bounds.x, area.x + kMargin);
}

static void FlipsToTheOppositeSideWhenThePreferredSideDoesNotFit() {
    Placement top = Placement::Top;
    Positioned p =
        AtSide(Trigger(200, 10, 40, 20), &top, PopupAlign::Center, 80, 60);

    utassert(p.hasPlacement && p.placement == Placement::Bottom);
    utassertnear(p.bounds.y, 30.f);
}

static void ClampsIntoTheViewportWhileKeepingTheFlippedSide() {
    Placement bottom = Placement::Bottom;
    Positioned p =
        AtSide(Trigger(480, 200, 40, 20), &bottom, PopupAlign::Center, 120, 30);

    utassert(p.hasPlacement && p.placement == Placement::Bottom);
    utassertnear(p.bounds.Right(), kViewW - kMargin);
}

static void AlignmentSelectsTheLeadingCenterOrTrailingEdge() {
    Bounds trigger = Trigger(200, 200, 100, 20);
    Placement bottom = Placement::Bottom;

    Positioned start = AtSide(trigger, &bottom, PopupAlign::Start, 40, 30);
    Positioned center = AtSide(trigger, &bottom, PopupAlign::Center, 40, 30);
    Positioned end = AtSide(trigger, &bottom, PopupAlign::End, 40, 30);

    utassertnear(start.bounds.x, 200.f);
    utassertnear(center.bounds.x, 230.f);
    utassertnear(end.bounds.x, 260.f);
}

static void SideOffsetAddsAGapBetweenTriggerAndPopup() {
    Placement bottom = Placement::Bottom;
    Positioned p =
        PositionSide(Trigger(200, 200, 40, 20), {40, 30}, {kViewW, kViewH},
                     kMargin, &bottom, PopupAlign::Center, 8);

    utassertnear(p.bounds.y, 228.f);
}

static void CornerPositioningPlacesTheNamedCornerAndNeverReportsASide() {
    Positioned p = PositionCorner(Anchor::TopLeft, {100, 100}, {40, 30},
                                  {kViewW, kViewH}, kMargin);

    utassert(!p.hasPlacement);
    utassertnear(p.bounds.x, 100.f);
    utassertnear(p.bounds.y, 100.f);
}

static void CornerPositioningSupportsGpuisWholeAnchorVocabulary() {
    Positioned center = PositionCorner(Anchor::BottomCenter, {100, 100},
                                       {40, 30}, {kViewW, kViewH}, kMargin);
    utassertnear(center.bounds.x, 80.f);
    utassertnear(center.bounds.y, 70.f);

    Positioned side = PositionCorner(Anchor::RightCenter, {100, 100}, {40, 30},
                                     {kViewW, kViewH}, kMargin);
    utassertnear(side.bounds.x, 60.f);
    utassertnear(side.bounds.y, 85.f);
}

static void CornerPositioningClampsButDoesNotFlip() {
    Positioned p = PositionCorner(Anchor::TopLeft, {480, 390}, {40, 30},
                                  {kViewW, kViewH}, kMargin);

    utassert(!p.hasPlacement);
    utassertnear(p.bounds.Right(), kViewW - kMargin);
    utassertnear(p.bounds.Bottom(), kViewH - kMargin);
}

static El* LayoutPositioner(Positioner* positioner, Arena* a, PaintCtx* paint,
                            float viewW = kViewW, float viewH = kViewH) {
    El* placed = positioner->IntoEl();
    El* root = Div(a)->W(viewW)->H(viewH)->Child(placed);
    paint->viewW = viewW;
    paint->viewH = viewH;
    LayoutEl(paint, root, 0, 0, viewW, viewH, 14, Rgba{});
    return placed;
}

static void ABoundaryKeepsThePopupInsideIt() {
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    PaintCtx paint = {};
    Bounds boundary = Trigger(100, 0, 300, 400);
    El* windowOnly =
        LayoutPositioner(Positioner::Corner(&cx, Anchor::TopRight, {250, 100})
                             ->Child(Div(a)->W(200)->H(30)),
                         a, &paint);
    utassertnear(windowOnly->Bounds().x, 50.f);

    El* bounded =
        LayoutPositioner(Positioner::Corner(&cx, Anchor::TopRight, {250, 100})
                             ->Boundary(boundary)
                             ->Child(Div(a)->W(200)->H(30)),
                         a, &paint);
    utassertnear(bounded->Bounds().x, 100.f);

    ResolvedPosition resolved = {};
    LayoutPositioner(Positioner::Side(&cx, Trigger(360, 200, 30, 20))
                         ->Placement(Placement::Right)
                         ->Boundary(boundary)
                         ->OnPosition(
                             [](void* user, ResolvedPosition position) {
                                 *(ResolvedPosition*)user = position;
                             },
                             &resolved)
                         ->Child(Div(a)->W(80)->H(30)),
                     a, &paint);
    utassert(resolved.hasPlacement && resolved.placement == Placement::Left);
    utassert(resolved.bounds.Right() <= 400.f);
    ArenaDelete(a);
}

static void ABoundaryPastTheWindowEdgeKeepsTheWindowMargin() {
    Bounds boundary = Trigger(-50, -50, 600, 500);
    Edges margin = EdgesAll(kMargin);
    utassert(PositionerBoundaryMargin(margin, boundary, {kViewW, kViewH}) ==
             margin);
}

static void PublicPositionerMeasuresAndPlacesItsChildGroup() {
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    PaintCtx paint = {};

    El* placed =
        LayoutPositioner(Positioner::Side(&cx, Trigger(200, 200, 40, 20))
                             ->Placement(Placement::Bottom)
                             ->Align(Align::Start)
                             ->Offset(8)
                             ->Margin(kMargin)
                             ->Child(Div(a)->W(40)->H(30)),
                         a, &paint);
    utassertnear(placed->x, 200.f);
    utassertnear(placed->y, 228.f);
    utassertnear(placed->w, 40.f);
    utassertnear(placed->h, 30.f);

    ArenaDelete(a);
}

static void PublicPositionerFlipsAllFourSidesAfterMeasurement() {
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    PaintCtx paint = {};

    El* vertical =
        LayoutPositioner(Positioner::Side(&cx, Trigger(200, 10, 40, 20))
                             ->Placement(Placement::Top)
                             ->Child(Div(a)->W(80)->H(60)),
                         a, &paint);
    utassertnear(vertical->y, 30.f);

    El* horizontal =
        LayoutPositioner(Positioner::Side(&cx, Trigger(260, 60, 32, 32))
                             ->Placement(Placement::Right)
                             ->Align(Align::Center)
                             ->Child(Div(a)->W(240)->H(30)),
                         a, &paint, 300, 200);
    utassertnear(horizontal->x, 20.f);
    utassertnear(horizontal->y, 61.f);

    ArenaDelete(a);
}

static void PublicCornerPositionerUsesTheMeasuredGroupCorner() {
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    PaintCtx paint = {};

    El* placed = LayoutPositioner(
        Positioner::Corner(&cx, Anchor::BottomRight, {100, 100})
            ->Margin(kMargin)
            ->Child(Div(a)->W(40)->H(30)),
        a, &paint);
    utassertnear(placed->x, 60.f);
    utassertnear(placed->y, 70.f);

    ArenaDelete(a);
}

// positioner.rs: corner_position_can_be_updated_without_rebuilding_the_
// positioner. A side-positioned popup ignores it.
static void CornerPositionCanBeUpdatedWithoutRebuildingThePositioner() {
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    Positioner* corner = Positioner::Corner(&cx, Anchor::TopLeft, {10, 20})
                             ->Position({30, 40});
    utassertnear(corner->point.x, 30.f);
    utassertnear(corner->point.y, 40.f);
    Positioner* side = Positioner::Side(&cx, Bounds{0, 0, 10, 10})
                           ->Position({30, 40});
    utassertnear(side->point.x, 0.f);
    ArenaDelete(a);
}

static void PublicPositionerChildrenHaveNoPortOnlyCapacity() {
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    PaintCtx paint = {};
    Positioner* positioner = Positioner::Corner(&cx, Anchor::TopLeft, {20, 20});
    for (int i = 0; i < 80; i++) {
        positioner->Child(Div(a)->W(1)->H(2));
    }
    El* placed = LayoutPositioner(positioner, a, &paint);
    utassertnear(placed->x, 20.f);
    utassertnear(placed->y, 20.f);
    utassertnear(placed->w, 80.f);
    utassertnear(placed->h, 2.f);

    PositionerState state = {};
    int stateSize = (int)sizeof(state);
    utassert(stateSize > 0);
    ArenaDelete(a);
}

static void FrameInsetsApplyTheClientInsetOnlyOnUntiledEdges() {
    float inset = 20.f;
    Tiling none = {};
    utassert(PositionerFrameInsets(false, none, inset) == Edges{});

    Tiling all = {true, true, true, true};
    utassert(PositionerFrameInsets(true, all, inset) == Edges{});

    Tiling leftBottom = {};
    leftBottom.left = true;
    leftBottom.bottom = true;
    Edges got = PositionerFrameInsets(true, leftBottom, inset);
    utassertnear(got.top, inset);
    utassertnear(got.right, inset);
    utassertnear(got.bottom, 0.f);
    utassertnear(got.left, 0.f);
}

static void ClampingKeepsOnlyTheMarginOnATiledEdge() {
    Size popup = {120, 30};
    Point at = {kViewW - 10.f, 100};
    Edges margin = EdgesAll(kMargin);
    Positioned tiled =
        PositionCorner(Anchor::TopRight, at, popup, {kViewW, kViewH}, margin);
    utassertnear(tiled.bounds.Right(), kViewW - 10.f);

    Edges untiled =
        Edges::New(kMargin + 20, kMargin + 20, kMargin + 20, kMargin + 20);
    Positioned inseted =
        PositionCorner(Anchor::TopRight, at, popup, {kViewW, kViewH}, untiled);
    utassertnear(inseted.bounds.Right(), kViewW - kMargin - 20.f);
}

static void PublicPositionerAddsTheWindowClientInsetToItsMargin() {
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    PaintCtx paint = {};
    paint.clientInset = 20;

    El* placed =
        LayoutPositioner(Positioner::Corner(&cx, Anchor::TopLeft, {0, 0})
                             ->Margin(kMargin)
                             ->Child(Div(a)->W(40)->H(30)),
                         a, &paint);
    utassertnear(placed->x, 24.f);
    utassertnear(placed->y, 24.f);
    ArenaDelete(a);
}

// ─── migrated from the tooltip module ─────────────────────────────────────
//
// These passed unchanged across that move, which is what proves the merge
// preserved tooltip placement behavior — and here, that our tooltip did not
// change meaning when it moved onto the shared positioner.

static const float kWindowMargin = 4.f;

static Positioned TooltipPlacement(Bounds trigger, float popupW, float popupH,
                                   float viewW, float viewH, float margin,
                                   const Placement* placement) {
    return PositionSide(trigger, {popupW, popupH}, {viewW, viewH}, margin,
                        placement, PopupAlign::Center, 0);
}

static void PrefersAboveWhenSpaceAllows() {
    Bounds trigger = Trigger(100, 80, 80, 24);
    Positioned p =
        TooltipPlacement(trigger, 120, 30, 300, 200, kWindowMargin, nullptr);

    utassert(p.placement == Placement::Top);
    utassertnear(p.bounds.x, 80.f);
    utassertnear(p.bounds.y, 50.f);
}

static void FlipsAndClampsOnEachAxis() {
    Positioned top = TooltipPlacement(Trigger(24, 4, 120, 32), 240, 32, 520,
                                      260, kWindowMargin, nullptr);
    utassert(top.placement == Placement::Bottom);

    Placement right = Placement::Right;
    Positioned toLeft = TooltipPlacement(Trigger(260, 60, 32, 32), 120, 30, 300,
                                         200, kWindowMargin, &right);
    utassert(toLeft.placement == Placement::Left);

    Positioned leftEdge = TooltipPlacement(Trigger(4, 80, 24, 24), 120, 30, 300,
                                           200, kWindowMargin, nullptr);
    utassertnear(leftEdge.bounds.x, kWindowMargin);
}

static void PlacesTooltipToTheRight() {
    Bounds trigger = Trigger(20, 60, 32, 32);
    Placement right = Placement::Right;
    Positioned p =
        TooltipPlacement(trigger, 120, 30, 300, 200, kWindowMargin, &right);

    utassert(p.placement == Placement::Right);
    utassertnear(p.bounds.x, trigger.Right());
    utassertnear(p.bounds.CenterY(), trigger.CenterY());
}

static void RightPlacementClampsVerticalEdges() {
    Bounds trigger = Trigger(20, 2, 32, 20);
    Placement right = Placement::Right;
    Positioned p =
        TooltipPlacement(trigger, 120, 40, 300, 200, kWindowMargin, &right);

    utassert(p.placement == Placement::Right);
    utassertnear(p.bounds.y, kWindowMargin);
    utassertnear(p.bounds.x, trigger.Right());
}

static void UsesLargerSideWhenNeitherVerticalSideFits() {
    Positioned p = TooltipPlacement(Trigger(120, 20, 40, 20), 160, 120, 300,
                                    100, kWindowMargin, nullptr);

    utassert(p.placement == Placement::Bottom);
    utassertnear(p.bounds.y, kWindowMargin);
    utassertnear(p.bounds.x, 60.f);
}

// positioner.rs side_flips_when_the_offset_leaves_no_room. Below the trigger
// is 76px, exactly the popup's height, so the 8px gap does not fit there;
// above there is plenty of room.
static void SideFlipsWhenTheOffsetLeavesNoRoom() {
    Placement bottom = Placement::Bottom;
    Positioned p =
        PositionSide(Trigger(200, 300, 40, 20), {40, 76}, {kViewW, kViewH},
                     kMargin, &bottom, PopupAlign::Center, 8);
    utassert(p.hasPlacement && p.placement == Placement::Top);
    utassertnear(p.bounds.Bottom(), 292.f);
}

// tooltip.rs `tooltip_priority_exceeds_popup_layer`: a tip floats above the
// dialog and popup layers. Rust sorts deferred elements by priority; the
// layers here are painted in order, so what has to hold is the same relation.
static void ATooltipPaintsAboveThePopupLayer() {
    // Read through a variable: the compiler can see the answer to a compare
    // between two constants, and /W4 says so.
    int tree = kPaintLayerTree;
    int popup = kPaintLayerPopup;
    int tooltip = kPaintLayerTooltip;
    int inspector = kPaintLayerInspector;
    utassert(tooltip > popup);
    utassert(popup > tree);
    utassert(inspector > tooltip);
}

void TestPositioner() {
    TestSuite("positioner");
    PrefersTheRequestedSideWhenItFits();
    AnAreaBeyondTheWindowReplacesTheViewport();
    FlipsToTheOppositeSideWhenThePreferredSideDoesNotFit();
    ClampsIntoTheViewportWhileKeepingTheFlippedSide();
    AlignmentSelectsTheLeadingCenterOrTrailingEdge();
    CornerPositionCanBeUpdatedWithoutRebuildingThePositioner();
    SideOffsetAddsAGapBetweenTriggerAndPopup();
    SideFlipsWhenTheOffsetLeavesNoRoom();
    CornerPositioningPlacesTheNamedCornerAndNeverReportsASide();
    CornerPositioningSupportsGpuisWholeAnchorVocabulary();
    CornerPositioningClampsButDoesNotFlip();
    ABoundaryKeepsThePopupInsideIt();
    ABoundaryPastTheWindowEdgeKeepsTheWindowMargin();
    PublicPositionerMeasuresAndPlacesItsChildGroup();
    PublicPositionerFlipsAllFourSidesAfterMeasurement();
    PublicCornerPositionerUsesTheMeasuredGroupCorner();
    PublicPositionerChildrenHaveNoPortOnlyCapacity();
    PublicPositionerAddsTheWindowClientInsetToItsMargin();
    FrameInsetsApplyTheClientInsetOnlyOnUntiledEdges();
    ClampingKeepsOnlyTheMarginOnATiledEdge();

    TestSuite("positioner/tooltip");
    PrefersAboveWhenSpaceAllows();
    FlipsAndClampsOnEachAxis();
    PlacesTooltipToTheRight();
    RightPlacementClampsVerticalEdges();
    UsesLargerSideWhenNeitherVerticalSideFits();
    ATooltipPaintsAboveThePopupLayer();
}
