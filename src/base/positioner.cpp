#include "base/positioner.h"
#include "base/layout_direction.h"

namespace gpui {

ResolvedPosition PositionSide(Bounds trigger, Size popup, Size view,
                              float margin, const Placement* preferred,
                              Align align, float offset) {
    AnchoredPosition resolved = AnchoredSideResolve(
        trigger, popup, view, margin, preferred ? (int)*preferred : -1,
        (int)align, offset);
    ResolvedPosition out = {};
    out.bounds = resolved.bounds;
    out.placement = (Placement)resolved.placement;
    out.hasPlacement = true;
    return out;
}

ResolvedPosition PositionSideWithin(Bounds trigger, Size popup, Bounds area,
                                    Edges margin, Placement preferred,
                                    Align align) {
    margin.left += area.x;
    margin.top += area.y;
    AnchoredPosition resolved =
        AnchoredSideResolve(trigger, popup, {area.Right(), area.Bottom()},
                            margin, (int)preferred, (int)align, 0);
    return {resolved.bounds, (Placement)resolved.placement, true};
}

Bounds PositionerOutset(Bounds bounds, Edges outsets) {
    return {bounds.x - outsets.left, bounds.y - outsets.top,
            bounds.w + outsets.HorizontalAxisSum(),
            bounds.h + outsets.VerticalAxisSum()};
}

void PositionerAttachSide(El* element, Placement placement, Edges outsets,
                          float margin) {
    if (!element->lifecycle) {
        element->lifecycle = ArenaNew<ElLifecycle>(element->arena);
    }
    auto* attachment = ArenaNew<AnchoredSideAttachment>(element->arena);
    *attachment = {outsets, margin, (int8_t)placement};
    element->lifecycle->anchorAttachment = attachment;
    element->Absolute();
}

ResolvedPosition PositionCorner(Anchor anchor, Point at, Size popup, Size view,
                                float margin) {
    return PositionCorner(anchor, at, popup, view, EdgesAll(margin));
}

ResolvedPosition PositionCorner(Anchor anchor, Point at, Size popup, Size view,
                                Edges margin) {
    AnchoredPosition resolved =
        AnchoredCornerResolve(anchor, at, popup, view, margin);
    ResolvedPosition out = {};
    out.bounds = resolved.bounds;
    out.hasPlacement = false;
    return out;
}

Edges PositionerFrameInsets(bool clientDecorated, Tiling tiling,
                            float clientInset) {
    if (!clientDecorated) {
        return {};
    }
    return Edges::New(
        tiling.left ? 0.f : clientInset, tiling.right ? 0.f : clientInset,
        tiling.top ? 0.f : clientInset, tiling.bottom ? 0.f : clientInset);
}

Edges PositionerBoundaryMargin(Edges margin, Bounds boundary, Size viewport) {
    return Edges::New(fmaxf(margin.left, boundary.x),
                      fmaxf(margin.right, viewport.w - boundary.Right()),
                      fmaxf(margin.top, boundary.y),
                      fmaxf(margin.bottom, viewport.h - boundary.Bottom()));
}

void PositionerSetBoundary(El* element, Bounds boundary) {
    if (!element->lifecycle) {
        element->lifecycle = ArenaNew<ElLifecycle>(element->arena);
    }
    element->lifecycle->anchorBoundary = ArenaNew<Bounds>(element->arena);
    *element->lifecycle->anchorBoundary = boundary;
}

Positioner* Positioner::Side(Ctx* cx, Bounds trigger) {
    Positioner* p = ArenaNew<Positioner>(cx->a);
    p->a = cx->a;
    p->strategy = Strategy::Side;
    p->trigger = trigger;
    p->rtl = LayoutIsRtl(cx->app);
    return p;
}

Positioner* Positioner::Corner(Ctx* cx, Anchor anchor, Point point) {
    Positioner* p = ArenaNew<Positioner>(cx->a);
    p->a = cx->a;
    p->strategy = Strategy::Corner;
    p->anchor = anchor;
    p->point = point;
    return p;
}

Positioner* Positioner::Position(Point value) {
    if (strategy == Strategy::Corner) {
        point = value;
    }
    return this;
}

Positioner* Positioner::Placement(gpui::Placement value) {
    if (strategy == Strategy::Side) {
        placement = value;
        hasPlacement = true;
    }
    return this;
}

Positioner* Positioner::Align(gpui::Align value) {
    if (strategy == Strategy::Side) {
        align = value;
    }
    return this;
}

Positioner* Positioner::Offset(float value) {
    if (strategy == Strategy::Side) {
        offset = value;
    }
    return this;
}

Positioner* Positioner::Occlude() {
    occlude = true;
    return this;
}

Positioner* Positioner::Margin(float value) {
    margin = value;
    return this;
}

Positioner* Positioner::Boundary(Bounds value) {
    boundary = value;
    hasBoundary = true;
    return this;
}

Positioner* Positioner::OnPosition(PositionerOnPositionFn fn, void* user) {
    onPosition = fn;
    onPositionUser = user;
    return this;
}

struct PositionerPositionHook {
    AnchoredPlacedHook placed;
    PositionerOnPositionFn fn = nullptr;
    void* user = nullptr;
};

// Positioner::prepaint calls on_position with what `resolve` returned, ahead
// of the children; the anchored pass is where that happens here.
static void PositionerPlaced(void* user, AnchoredPosition placed, Bounds) {
    PositionerPositionHook* hook = (PositionerPositionHook*)user;
    ResolvedPosition position = {};
    position.bounds = placed.bounds;
    position.hasPlacement = placed.placement >= 0;
    if (position.hasPlacement) {
        position.placement = (gpui::Placement)placed.placement;
    }
    hook->fn(hook->user, position);
}

Positioner* Positioner::Child(El* child) {
    if (child) {
        children.Append(a, child);
    }
    return this;
}

El* Positioner::IntoEl() {
    El* group = Div(a)->Flex()->Absolute();
    if (occlude) {
        // `insert_hitbox(bounds, HitboxBehavior::BlockMouse)`, ahead of the
        // children so it blocks what is behind the popup without blocking
        // the popup's own content. A box that stops the press records a hit
        // rect of its own here, and its children record theirs after it, so
        // the hit test finds the content first and the surface next — and
        // the panel under the surface not at all.
        group->StopMouseDown();
    }
    for (El* child : children) {
        group->Child(child);
    }
    Style& s = group->style;
    s.explicitPositioner = true;
    s.positionerCorner = strategy == Strategy::Corner;
    s.positionerTrigger = trigger;
    s.positionerPoint = point;
    s.positionerPlacement = hasPlacement ? (int8_t)placement : (int8_t)-1;
    // A side flip preserves the axis. Only top/bottom alignment is
    // horizontal, while the requested side stays physical.
    gpui::Align actualAlign = align;
    if (rtl && (!hasPlacement || placement == gpui::Placement::Top ||
                placement == gpui::Placement::Bottom)) {
        if (align == gpui::Align::Start) actualAlign = gpui::Align::End;
        if (align == gpui::Align::End) actualAlign = gpui::Align::Start;
    }
    s.positionerAlign = (uint8_t)actualAlign;
    s.anchor = anchor;
    s.anchorGap = offset;
    s.anchorMargin = margin > 0 ? margin : 0;
    if (hasBoundary) PositionerSetBoundary(group, boundary);
    if (onPosition) {
        PositionerPositionHook* hook = ArenaNew<PositionerPositionHook>(a);
        hook->fn = onPosition;
        hook->user = onPositionUser;
        hook->placed.fn = &PositionerPlaced;
        hook->placed.user = hook;
        group->onPlaced = &hook->placed;
    }
    return group;
}

} // namespace gpui
