/* Floating panels — the fifth place a panel can be, which Rust's dock does not
 * have.
 *
 * crates/base/src/dock has four: the centre item and the three Docks around
 * it. A workspace shaped like Visual Studio's needs one more, because dragging
 * a tool window off its edge there does not dock it anywhere — it floats, and
 * you put it back by dragging it to an edge again. examples/vs is that
 * workspace, so the tree grows the one place Rust lacks rather than the
 * example growing a second dock beside it. `DockState::floatEnabled` is off by
 * default, so every ported page keeps the drag behaviour it had.
 *
 * A float owns a node of the same tree: a one-child split holding a tab group.
 * That is what makes its tabs behave like any other panel's — a group that is
 * a root is locked (TabPanel::is_locked), so the split is what gives the group
 * the parent it needs to be dragged, dropped on and split. Nothing here
 * duplicates the layout, the drop targets or the tab bar: a float is a box
 * over the area with a subtree of the existing tree inside it.
 *
 * Every mutation goes through the tree's own helpers — DockClosePanelAt to
 * detach a panel, DockMovePanelTo to put one back — so a float cannot leave
 * the tree in a shape the rest of the dock does not understand.
 */

#include "base/dock.h"

namespace gpui {

// The first tab group at or under `node`. A placement names a dock or the
// centre, and both are splits; what a panel is added to is the group inside.
int DockFirstTabs(DockState* s, int node) {
    if (!s || node < 0 || node >= len(s->nodes) || !s->nodes[node].used) {
        return -1;
    }
    DockNode& n = s->nodes[node];
    if (!n.split) {
        return node;
    }
    for (int i = 0; i < len(n.child); i++) {
        int found = DockFirstTabs(s, n.child[i]);
        if (found >= 0) {
            return found;
        }
    }
    return -1;
}

int DockFloatOfNode(const DockState* s, int node) {
    if (!s || node < 0) {
        return -1;
    }
    for (int i = 0; i < len(s->floats); i++) {
        if (!s->floats[i].used) {
            continue;
        }
        // The float's own node, or anything under it: a group inside a float
        // is the same float.
        for (int n = node; n >= 0 && n < len(s->nodes); n = s->nodes[n]
                                                                .parent) {
            if (s->floats[i].node == n) {
                return i;
            }
        }
    }
    return -1;
}

int DockFloatOfPanel(const DockState* s, int panelIx) {
    int node = DockNodeOfPanel(s, panelIx);
    return node < 0 ? -1 : DockFloatOfNode(s, node);
}

int DockFloatAt(const DockState* s, float x, float y, int ignored) {
    if (!s) {
        return -1;
    }
    // Last drawn wins, which is the last record: a float is drawn over the one
    // before it.
    Point local = {x - s->bounds.x, y - s->bounds.y};
    for (int i = len(s->floats) - 1; i >= 0; i--) {
        if (i != ignored && s->floats[i].used &&
            s->floats[i].bounds.Contains(local)) {
            return i;
        }
    }
    return -1;
}

// The box a float is allowed to occupy: clamped to the shortest side of what
// the area had when the float was placed, so a float can never be dragged out
// of reach.
void DockFloatPlace(DockState* s, int floatIx, Bounds box) {
    if (!s || floatIx < 0 || floatIx >= len(s->floats) ||
        !s->floats[floatIx].used) {
        return;
    }
    // The area's box is last frame's, which is what a drag has to work from
    // anyway; before the first frame there is none, so a float that arrives
    // then keeps whatever size it asked for.
    box.w = std::max(box.w, kDockFloatMinW);
    box.h = std::max(box.h, kDockFloatMinH);
    if (s->bounds.w > 0) {
        box.w = std::min(box.w, s->bounds.w);
        box.x = std::min(box.x, s->bounds.w - box.w);
    }
    if (s->bounds.h > 0) {
        box.h = std::min(box.h, s->bounds.h);
        box.y = std::min(box.y, s->bounds.h - box.h);
    }
    box.x = std::max(0.f, box.x);
    box.y = std::max(0.f, box.y);
    s->floats[floatIx].bounds = box;
}

void DockFloatPrune(DockState* s) {
    if (!s) {
        return;
    }
    for (int i = 0; i < len(s->floats); i++) {
        DockFloat& f = s->floats[i];
        if (!f.used) {
            continue;
        }
        // A group with nothing left in it, or a node the tree has already
        // pruned: either way there is nothing to float.
        int group = DockFirstTabs(s, f.node);
        if (group >= 0 && len(s->nodes[group].panel) > 0) {
            continue;
        }
        f.used = false;
        if (s->floatDrag == i) {
            s->floatDrag = -1;
        }
        if (s->floatResize == i) {
            s->floatResize = -1;
        }
    }
}

int DockFloatPanel(DockState* s, Ctx* cx, int panelIx, Bounds box) {
    if (!s || !s->floatEnabled || s->locked || panelIx < 0 ||
        panelIx >= len(s->panels)) {
        return -1;
    }
    int node = DockNodeOfPanel(s, panelIx);
    if (node < 0) {
        return -1;
    }
    // A panel already floating stays in the float it is in; asking again is
    // how a second tab of one floating group is floated, and VS puts it in the
    // same window rather than opening another.
    int existing = DockFloatOfNode(s, node);
    if (existing >= 0) {
        DockFloatPlace(s, existing, box);
        DockNotifyLayout(s, cx);
        return existing;
    }
    int at = -1;
    for (int i = 0; i < len(s->nodes[node].panel); i++) {
        if (s->nodes[node].panel[i] == panelIx) {
            at = i;
            break;
        }
    }
    if (at < 0) {
        return -1;
    }
    if (!VecReserve(s->floats, len(s->floats) + 1)) {
        return -1;
    }
    int tabs = DockNewTabs(s);
    int split = tabs >= 0 ? DockNewSplit(s, Axis::Vertical) : -1;
    if (split < 0 || !VecReserve(s->nodes[tabs].panel, 1) ||
        !VecReserve(s->nodes[split].child, 1) ||
        !VecReserve(s->nodes[split].size, 1) ||
        !DockClosePanelAt(s, node, at)) {
        if (tabs >= 0) s->nodes[tabs].used = false;
        if (split >= 0) s->nodes[split].used = false;
        return -1;
    }
    DockTabsAdd(s, tabs, panelIx);
    DockSplitAdd(s, split, tabs, 0);
    DockFloat f;
    f.used = true;
    f.node = split;
    f.bounds = box;
    VecAppend(s->floats, f);
    int ix = len(s->floats) - 1;
    DockFloatPlace(s, ix, box);
    DockNotifyLayout(s, cx);
    return ix;
}

static bool CollectFloatPanels(const DockState* s, int node, Vec<int>& panels) {
    const DockNode& n = s->nodes[node];
    if (!n.split) return VecAppendVec(panels, n.panel);
    for (int child : n.child) {
        if (!CollectFloatPanels(s, child, panels)) return false;
    }
    return true;
}

void DockUnfloatTo(DockState* s, Ctx* cx, int floatIx, int target, int atIx) {
    if (!s || s->locked || floatIx < 0 || floatIx >= len(s->floats) ||
        !s->floats[floatIx].used || target < 0 || target >= len(s->nodes) ||
        !s->nodes[target].used || s->nodes[target].split ||
        DockFloatOfNode(s, target) == floatIx) {
        return;
    }
    Vec<int> moving;
    if (!CollectFloatPanels(s, s->floats[floatIx].node, moving) ||
        !VecReserve(s->nodes[target].panel,
                    len(s->nodes[target].panel) + len(moving))) {
        return;
    }
    for (int panel : moving) {
        if (DockMovePanelTo(s, panel, target, DockDrop::Center, atIx) &&
            atIx >= 0) {
            atIx++;
        }
    }
    DockFloatPrune(s);
    DockNotifyLayout(s, cx);
}

void DockUnfloat(DockState* s, Ctx* cx, int floatIx, DockPlacement where) {
    if (!s || s->locked || floatIx < 0 || floatIx >= len(s->floats) ||
        !s->floats[floatIx].used) {
        return;
    }
    DockSide* side = DockSideOf(s, where);
    int& root = side ? side->node : s->center;
    int target = DockFirstTabs(s, root);
    if (target >= 0) {
        DockUnfloatTo(s, cx, floatIx, target);
        return;
    }
    root = s->floats[floatIx].node;
    s->floats[floatIx] = {};
    if (side) side->open = true;
    DockNotifyLayout(s, cx);
}

void DockFloatDragTo(DockState* s, Ctx* cx, int floatIx, float x, float y) {
    if (!s || floatIx < 0 || floatIx >= len(s->floats) ||
        !s->floats[floatIx].used) {
        return;
    }
    // The pointer is in window coordinates and a float's box is in the area's,
    // so the area's origin comes off here. The grab offset was measured
    // against the title's own bounds, which are window coordinates too.
    Bounds b = s->floats[floatIx].bounds;
    b.x = x - s->floatGrabX - s->bounds.x;
    b.y = y - s->floatGrabY - s->bounds.y;
    DockFloatPlace(s, floatIx, b);
    Notify(cx);
}

void DockFloatDragEnd(DockState* s, Ctx* cx, int floatIx) {
    if (!s || s->floatDrag != floatIx) {
        return;
    }
    s->floatDrag = -1;
    s->dropNode = -1;
    s->dropFromPending = false;
    DockFloatPrune(s);
    Bounds box = s->floats[floatIx].bounds;
    if (box.x != s->floatDragFrom.x || box.y != s->floatDragFrom.y) {
        DockNotifyLayout(s, cx);
    } else {
        Notify(cx);
    }
}

void DockFloatResizeTo(DockState* s, Ctx* cx, int floatIx, float x, float y) {
    if (!s || floatIx < 0 || floatIx >= len(s->floats) ||
        !s->floats[floatIx].used) {
        return;
    }
    // Measured from the box the press started on rather than accumulated, so
    // a drag that comes back to where it began leaves the float the size it
    // began at. Both the pointer and the press are window coordinates, so the
    // delta is the same number in either space.
    Bounds b = s->floatResizeFrom;
    b.w = s->floatResizeFrom.w + (x - s->floatResizeX);
    b.h = s->floatResizeFrom.h + (y - s->floatResizeY);
    DockFloatPlace(s, floatIx, b);
    Notify(cx);
}

void DockFloatResizeEnd(DockState* s, Ctx* cx, int floatIx) {
    if (!s || s->floatResize != floatIx) {
        return;
    }
    s->floatResize = -1;
    Bounds box = s->floats[floatIx].bounds;
    const Bounds& start = s->floatResizeFrom;
    if (box.x != start.x || box.y != start.y || box.w != start.w ||
        box.h != start.h) {
        DockNotifyLayout(s, cx);
    } else {
        Notify(cx);
    }
}

void DockFloatFromDragEnd(DockState* s, Ctx* cx, float x, float y) {
    if (!s || !s->floatEnabled || !cx) {
        return;
    }
    // Over a group? Then that group's own drop target has the panel, and
    // floating it here would take it away from the drop that is about to
    // happen.
    for (int i = 0; i < len(s->nodes); i++) {
        const DockNode& n = s->nodes[i];
        if (n.used && !n.split && n.bounds.Contains({x, y})) {
            return;
        }
    }
    const DragPayload* drag = WindowActiveDrag(cx);
    if (!drag || !base::StrEq(drag->kind, kDockPanelDrag) || drag->data != s) {
        return;
    }
    int panelIx = drag->ix;
    if (panelIx < 0 || panelIx >= len(s->panels)) {
        return;
    }
    Bounds box;
    box.w = kDockFloatW;
    box.h = kDockFloatH;
    // Under the pointer, a title bar's height down, the way the drag preview
    // was sitting there.
    box.x = x - s->bounds.x - box.w / 2;
    box.y = y - s->bounds.y - 14.f;
    DockFloatPanel(s, cx, panelIx, box);
}

// ─── the gestures ──────────────────────────────────────────────────────────
// A float's title bar and its corner. Each press records what the drag is
// measured against — where in the title it was grabbed, and the box the
// resize started from — because a move carries only the pointer.

void DockState::OnFloatTitleDown(DockState* self, Ctx* cx,
                                 const MouseDownEvent* ev, int64_t ix) {
    if (!self || !ev || ev->button != MouseButton::Left || ix < 0 ||
        ix >= len(self->floats) || !self->floats[(int)ix].used) {
        return;
    }
    self->floatDrag = (int)ix;
    Bounds start = self->floats[(int)ix].bounds;
    self->floatDragFrom = {start.x, start.y};
    self->floatGrabX = ev->x - ev->el.x;
    self->floatGrabY = ev->y - ev->el.y;
    (void)cx;
}

void DockState::OnFloatTitleDrag(DockState* self, Ctx* cx,
                                 const DragMoveEvent* ev, int64_t ix) {
    if (!self || !ev || self->floatDrag != (int)ix) {
        return;
    }
    DockFloatDragTo(self, cx, (int)ix, ev->event.x, ev->event.y);
    // The same move says where a drop would land, so a float dragged onto a
    // dock shows that dock's placeholder exactly as a tab does.
    DockTrackDropZone(self, cx, ev->event.x, ev->event.y, (int)ix);
}

void DockState::OnFloatTitleUp(DockState* self, Ctx* cx, const MouseUpEvent* ev,
                               int64_t ix) {
    (void)ev;
    if (self) {
        DockFloatDragEnd(self, cx, (int)ix);
    }
}

void DockState::OnFloatResizeDown(DockState* self, Ctx* cx,
                                  const MouseDownEvent* ev, int64_t ix) {
    if (!self || !ev || ev->button != MouseButton::Left || ix < 0 ||
        ix >= len(self->floats) || !self->floats[(int)ix].used) {
        return;
    }
    self->floatResize = (int)ix;
    self->floatResizeFrom = self->floats[(int)ix].bounds;
    self->floatResizeX = ev->x;
    self->floatResizeY = ev->y;
    (void)cx;
}

void DockState::OnFloatResizeDrag(DockState* self, Ctx* cx,
                                  const DragMoveEvent* ev, int64_t ix) {
    if (!self || !ev || self->floatResize != (int)ix) {
        return;
    }
    DockFloatResizeTo(self, cx, (int)ix, ev->event.x, ev->event.y);
}

void DockState::OnFloatResizeUp(DockState* self, Ctx* cx,
                                const MouseUpEvent* ev, int64_t ix) {
    (void)ev;
    if (self) {
        DockFloatResizeEnd(self, cx, (int)ix);
    }
}

void DockState::OnFloatDockClick(DockState* self, Ctx* cx, const ClickEvent* ev,
                                 int64_t ix) {
    (void)ev;
    if (self) {
        DockUnfloat(self, cx, (int)ix, DockPlacement::Center);
    }
}

} // namespace gpui
