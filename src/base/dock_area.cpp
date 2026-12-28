/* DockArea, as an element — crates/base/src/dock/dock_area.rs + tab_group.rs

   The tree, the three Docks around the centre, the splits and their handles,
   each group's body, the drop placeholder and the dragged tab's preview.
   Every pixel comes back through the DockRenderer the caller handed in: base
   draws nothing at all, which is what lets `component::DockArea` and the base
   showcase's page be two skins over one behavior. */

#include "base/dock.h"

#include "base/layout_direction.h"
#include "base/motion.h"
#include "base/resizable.h"

namespace gpui {

namespace {

// A name among the area's own parts. The area is what carries the caller's
// id, so a tab is `tab-{node}-{ix}` inside it rather than spelling the area
// out again -- which is `("tab", ix)` under the panel's own id in Rust.
Str DockElId(Ctx* cx, const char* what, int a1, int a2) {
    return StrDup(cx->a, fmt("%s-%d-%d", Str(what), a1, a2));
}

// Every bound element names itself the same way, and the id it is found by
// is that name folded with the area's.
void BindId(El* e, Str id, bool focus = false) {
    if (focus) {
        e->PathId(id);
    } else {
        e->PathClick(id);
    }
}

DockState* GroupState(const DockTabGroup* g) {
    if (!g || !g->cx || g->node < 0) {
        return nullptr;
    }
    DockState* s = g->state.Get(g->cx);
    if (!s || g->node >= len(s->nodes) || !s->nodes[g->node].used) {
        return nullptr;
    }
    return s;
}

} // namespace

// ---------------------------------------------------------------------------
// What the skin may ask

int DockGroupCount(const DockTabGroup* g) {
    DockState* s = GroupState(g);
    return s ? len(s->nodes[g->node].panel) : 0;
}

const DockPanelDef* DockGroupPanel(const DockTabGroup* g, int ix) {
    DockState* s = GroupState(g);
    if (!s) {
        return nullptr;
    }
    DockNode& n = s->nodes[g->node];
    if (ix < 0 || ix >= len(n.panel)) {
        return nullptr;
    }
    return &s->panels[n.panel[ix]];
}

int DockGroupActiveIx(const DockTabGroup* g) {
    DockState* s = GroupState(g);
    return s ? DockActiveIx(s, g->node) : -1;
}

DockPlacement DockGroupPlacement(const DockTabGroup* g) {
    DockState* s = GroupState(g);
    return s ? DockPlacementOfNode(s, g->node) : DockPlacement::Center;
}

// render_dock_toggle_button. Rust keeps the three answers on the DockArea and
// refreshes them as the tree changes (`update_toggle_button_tab_panels`); the
// tree is walked here instead, since a frame is where the question comes up
// and the walk is a few nodes deep.
bool DockGroupHasToggle(const DockTabGroup* g, DockPlacement p) {
    DockState* s = GroupState(g);
    if (!s || !s->toggleButtonVisible || s->zoomPanel >= 0) {
        return false;
    }
    DockSide* side = DockSideOf(s, p);
    if (!side || side->node < 0 || !side->collapsible) {
        return false;
    }
    if (p == DockPlacement::Bottom) {
        // The bottom toggle lives on the bottom Dock's own first group, which
        // is what makes a collapsed bottom dock's strip usable.
        return g->node == DockLeftTopTabs(s, s->bottom.node);
    }
    if (p == DockPlacement::Right) {
        return g->node == DockRightTopTabs(s, s->center);
    }
    return g->node == DockLeftTopTabs(s, s->center);
}

// ---------------------------------------------------------------------------
// What the skin hands back

struct DockTabBoxRec {
    Bounds* a = nullptr;
    Bounds* b = nullptr;
};

static void RecordDockTabBox(PaintCtx*, El* e, void* user) {
    DockTabBoxRec* rec = (DockTabBoxRec*)user;
    if (!rec) {
        return;
    }
    if (rec->a) {
        *rec->a = e->Bounds();
    }
    if (rec->b) {
        *rec->b = e->Bounds();
    }
}

struct DockStripRec {
    DockState* state = nullptr;
    Window* win = nullptr;
    int node = -1;
};

static void RecordDockStrip(PaintCtx*, El* e, void* user) {
    DockStripRec* rec = (DockStripRec*)user;
    if (!rec || !rec->state || rec->node < 0 ||
        rec->node >= len(rec->state->tabGeom)) {
        return;
    }
    DockTabGeom& geom = rec->state->tabGeom[rec->node];
    geom.strip = e->Bounds();
    geom.contentW = e->contentW;
    geom.scrollX = e->scrollX;
    geom.hasStrip = e->w > 0;
    if (rec->win) {
        geom.menu.Measured(rec->win, geom.contentW, geom.strip.w);
    }
}

El* DockBindTab(const DockTabGroup* g, int ix, El* tab) {
    DockState* s = GroupState(g);
    if (!s || !tab) {
        return tab;
    }
    Ctx* cx = g->cx;
    DockNode& n = s->nodes[g->node];
    if (ix < 0 || ix >= len(n.panel)) {
        return tab;
    }
    int panelIx = n.panel[ix];
    BindId(tab, DockElId(cx, "tab", g->node, ix), true);
    tab->OnClick(
        ListenTo(g->state, &DockState::OnTabClick, DockPack(g->node, ix)));
    // A middle click closes a closable tab the way the X does, and it does
    // not also select. A shut dock and a panel that cannot close ignore it.
    // Right click stays a context gesture, not a close.
    if (!g->collapsed && DockGroupIsPanelClosable(g, ix)) {
        tab->AuxiliaryClick(false);
    }
    // `when(!droppable, ..)`, where that local is `self.collapsed`: a shut
    // dock's tabs neither pick up nor take a drag, they only click to open it
    // again.
    if (!g->collapsed) {
        // on_drag(DragPanel::new(..)): the tab is what a press picks up, and
        // the moves that follow say where it would land.
        if (DockNodeDraggable(s, g->node)) {
            // The owning state rides along as the payload's data, so a
            // nested DockArea's drop targets can tell a panel of theirs from
            // one of another area's (DockOwnsDrag).
            tab->OnDrag(kDockPanelDrag, panelIx, s);
            tab->OnDragMove(ListenTo(g->state, &DockState::OnTabDragMove));
            tab->OnMouseUpOut(ListenTo(g->state, &DockState::OnTabDragEnd));
            tab->OnMouseUp(ListenTo(g->state, &DockState::OnTabDragEnd));
        }
        // Every tab is a drop target of its own: a panel let go over one
        // takes that place in the row, which is what makes a tab reorder.
        if (DockNodeDroppable(s, g->node)) {
            tab->OnDrop(kDockPanelDrag,
                        ListenTo(g->state, &DockState::OnDropTab,
                                 DockPack(g->node, ix)),
                        kDockFloatDrag);
        }
    }
    // The click reveal wants every visible tab's box, in the order the strip
    // lays them out. The strip bind starts the list; each tab appends. The
    // active tab also keeps the box the snap reads, and one element has one
    // BoundsOut, so a paint hook writes both.
    Bounds* revealBox = nullptr;
    if (DockTabGeom* geom = DockTabGeomGet(s, g->node)) {
        double now = cx->win ? cx->win->frameNow : 0;
        if (geom->pass != now) {
            geom->pass = now;
            geom->slots = 0;
        }
        if (geom->tabs && geom->slots < geom->cap &&
            geom->slots < kDockTabSlots) {
            int slot = geom->slots++;
            geom->panelOf[slot] = ix;
            revealBox = &geom->tabs[slot];
        }
    }
    Bounds* activeBox = nullptr;
    // The collapsed strip still needs the selected tab's actual bounds for
    // programmatic reveal, regardless of its visual selection and drag state.
    if (ix == DockActiveIx(s, g->node)) {
        n.activeTabBoundsIx = ix;
        activeBox = &n.activeTabBounds;
    }
    if (revealBox && activeBox) {
        DockTabBoxRec* rec = ArenaNew<DockTabBoxRec>(cx->a);
        rec->a = revealBox;
        rec->b = activeBox;
        tab->customPaint = &RecordDockTabBox;
        tab->customUser = rec;
    } else if (revealBox) {
        tab->BoundsOut(revealBox);
    } else if (activeBox) {
        tab->BoundsOut(activeBox);
    }
    return tab;
}

static void RecordDockBarDropBounds(PaintCtx* paint, El* el, void* dst) {
    Bounds bounds = el->Bounds();
    *(Bounds*)dst =
        paint->hasHitMask ? BoundsIntersect(bounds, paint->hitMask) : bounds;
}

El* DockBindTabRest(const DockTabGroup* g, El* rest) {
    DockState* s = GroupState(g);
    if (!s || !rest || g->collapsed || !DockNodeDroppable(s, g->node)) {
        return rest;
    }
    BindId(rest, DockElId(g->cx, "tabrest", g->node, 0));
    rest->customPaint = &RecordDockBarDropBounds;
    rest->customUser = &s->nodes[g->node].tabBarMergeBounds;
    rest->OnDrop(kDockPanelDrag,
                 ListenTo(g->state, &DockState::OnDropTabBar, (int64_t)g->node),
                 kDockFloatDrag);
    return rest;
}

bool DockGroupTabsOverflow(const DockTabGroup* g) {
    DockState* s = GroupState(g);
    DockTabGeom* geom = s ? DockTabGeomGet(s, g->node) : nullptr;
    if (!geom) {
        return false;
    }
    DockNode& n = s->nodes[g->node];
    n.tabScrollX = geom->menu
                       .Shifted(n.tabScrollX, geom->contentW, geom->strip.w);
    return geom->menu.Resolve(geom->hasStrip, geom->contentW, geom->strip.w,
                              LayoutIsRtl(g->cx->app));
}

El* DockBindTabStrip(const DockTabGroup* g, El* strip) {
    DockState* s = GroupState(g);
    if (!s || !strip) {
        return strip;
    }
    DockNode& n = s->nodes[g->node];
    // A clicked tab is still travelling. theme spring_move: response 280,
    // damping 0.85, epsilon 0.1, the same policy the tab indicator uses.
    if (n.tabReveal.active) {
        Spring spring = Spring::New(280.f).WithDamping(0.85f).WithEpsilon(0.1f);
        n.tabScrollX = TabRevealStep(
            g->cx, MotionId(DockElId(g->cx, "tab-reveal", g->node, 0)),
            &n.tabReveal, n.tabScrollX, spring);
    }
    // The tabs bound after this append into a fresh list. Advance above
    // still sees the boxes the previous frame recorded.
    if (DockTabGeom* geom = DockTabGeomGet(s, g->node)) {
        geom->slots = 0;
        geom->pass = g->cx->win ? g->cx->win->frameNow : 0;
        DockStripRec* rec = ArenaNew<DockStripRec>(g->cx->a);
        rec->state = s;
        rec->win = g->cx->win;
        rec->node = g->node;
        strip->customPaint = &RecordDockStrip;
        strip->customUser = rec;
    }
    // The tab just made active is brought into view from where last frame put
    // it, which is scroll_to_item. A click clears this and reveals instead.
    if (n.pendingScrollIx >= 0) {
        // A wide right-to-left tab needs the strip's bounds, which do not
        // exist until it has been laid out. Wait for that frame instead of
        // pinning the tab's left edge, which is its end.
        bool measured = n.activeTabBoundsIx == n.pendingScrollIx &&
                        n.tabStripBounds.w > 0 && n.activeTabBounds.w > 0;
        if (measured) {
            float painted = ScrollPainted(
                g->cx->win ? &g->cx->win->paint : nullptr, n.tabScrollX);
            if (LayoutIsRtl(g->cx->app) && n.activeTabBounds
                                                   .w > n.tabStripBounds.w) {
                float next = DockTabScrollToRtlStart(painted, n.tabStripBounds,
                                                     n.activeTabBounds);
                if (DockTabGeom* geom = DockTabGeomGet(s, g->node)) {
                    float maxOff = geom->contentW - n.tabStripBounds.w;
                    if (maxOff > 0 && next > maxOff) next = maxOff;
                }
                n.tabScrollX = next;
            } else {
                float next = DockTabScrollTo(painted, n.tabStripBounds,
                                             n.activeTabBounds);
                if (next != painted) n.tabScrollX = next;
            }
            n.pendingScrollIx = -1;
            n.revealFrameAsked = false;
        } else if (!n.revealFrameAsked ||
                   n.activeTabBoundsIx != n.pendingScrollIx) {
            n.revealFrameAsked = n.tabStripBounds.w <= 0;
            WindowRequestAnimationFrame(g->cx->win);
        }
    }
    strip->Id(DockElId(g->cx, "tabscroll", g->node, 0))
        ->ScrollX(n.tabScrollX)
        ->ScrollFromPath()
        ->OnScroll(
            ListenTo(g->state, &DockState::OnTabBarScroll, (int64_t)g->node))
        ->BoundsOut(&n.tabStripBounds);
    return strip;
}

bool DockGroupDroppable(const DockTabGroup* g) {
    DockState* st = GroupState(g);
    return st && !g->collapsed && DockNodeDroppable(st, g->node);
}

El* DockBindTitleDrag(const DockTabGroup* g, int ix, El* e) {
    DockState* s = GroupState(g);
    // A collapsed strip has no content, so its title starts no drag.
    if (!s || !e || g->collapsed || !DockNodeDraggable(s, g->node)) {
        return e;
    }
    DockNode& n = s->nodes[g->node];
    if (ix < 0 || ix >= len(n.panel)) {
        return e;
    }
    e->Id(DockElId(g->cx, "title", g->node, ix))
        ->OnDrag(kDockPanelDrag, n.panel[ix], s)
        ->OnDragMove(ListenTo(g->state, &DockState::OnTabDragMove))
        ->OnMouseUpOut(ListenTo(g->state, &DockState::OnTabDragEnd))
        ->OnMouseUp(ListenTo(g->state, &DockState::OnTabDragEnd));
    return e;
}

El* DockBindTitleDrop(const DockTabGroup* g, El* row) {
    DockState* s = GroupState(g);
    if (!s || !row) {
        return row;
    }
    Str id = DockElId(g->cx, "tab-title", g->node, 0);
    row->Id(id);
    if (DockGroupDroppable(g)) {
        BindId(row, id);
        row->customPaint = &RecordDockBarDropBounds;
        row->customUser = &s->nodes[g->node].tabBarMergeBounds;
        row->OnDrop(kDockPanelDrag,
                    ListenTo(g->state, &DockState::OnDropTitle, g->node),
                    kDockFloatDrag);
    }
    return row;
}

El* DockBindToggle(const DockTabGroup* g, DockPlacement p, El* e) {
    if (!e) {
        return e;
    }
    BindId(e, DockElId(g->cx, "toggle", g->node, (int)p), true);
    e->OnClick(ListenTo(g->state, &DockState::OnToggleSide, (int64_t)p));
    // tab_panel.rs marks every tool on the bar `.tab_stop(false)`: the panel
    // is what Tab moves between, not the buttons hung off its edge.
    e->TabStop(false);
    return e;
}

El* DockBindZoom(const DockTabGroup* g, int panelIx, El* e) {
    if (!e) {
        return e;
    }
    BindId(e, DockElId(g->cx, "zoom", g->node, panelIx), true);
    e->OnClick(ListenTo(g->state, &DockState::OnZoomClick, (int64_t)panelIx));
    e->TabStop(false);
    return e;
}

El* DockBindClose(const DockTabGroup* g, int ix, El* e) {
    if (!e) {
        return e;
    }
    BindId(e, DockElId(g->cx, "close", g->node, ix), true);
    e->OnClick(
        ListenTo(g->state, &DockState::OnCloseClick, DockPack(g->node, ix)));
    // The X sits inside the tab, which is listening for the same click now
    // that a click bubbles: closing a panel must not also select it first.
    e->TabStop(false)->StopClick();
    return e;
}

bool DockGroupIsPanelClosable(const DockTabGroup* g, int ix) {
    DockState* s = GroupState(g);
    if (!s || !DockNodeRemovable(s, g->node)) {
        return false;
    }
    const DockNode& n = s->nodes[g->node];
    return ix >= 0 && ix < len(n.panel) && s->panels[n.panel[ix]].closable;
}

ResizeHandle* DockBindResizeHandle(const DockCtx* d, ResizeHandle* h) {
    if (!d || !h) {
        return h;
    }
    return h
        ->OnDrag(kDockResizeDrag,
                 (int)DockPack(kDockSideBase + (int)d->placement, 0),
                 ListenTo(d->state, &DockState::OnResizeDrag))
        ->OnRelease(ListenTo(d->state, &DockState::OnResizeEnd));
}

El* DockBindResizeStrip(const DockCtx* d, El* e) {
    if (!e) {
        return e;
    }
    BindId(e, DockElId(d->cx, "dockresize", (int)d->placement, 0));
    e->Cursor(d->placement == DockPlacement::Bottom ? CursorKind::RowResize
                                                    : CursorKind::ColResize);
    e->OnDrag(kDockResizeDrag,
              (int)DockPack(kDockSideBase + (int)d->placement, 0));
    e->OnDragMove(ListenTo(d->state, &DockState::OnResizeDrag));
    e->OnMouseUpOut(ListenTo(d->state, &DockState::OnResizeEnd));
    e->OnMouseUp(ListenTo(d->state, &DockState::OnResizeEnd));
    return e;
}

void DockGroupOpenMenu(const DockTabGroup* g, bool open) {
    DockState* s = GroupState(g);
    if (!s) {
        return;
    }
    if (open) {
        s->menuNode = g->node;
    } else if (s->menuNode == g->node) {
        // The menu closed: a node slot freed and reused by another group
        // would otherwise answer a stale row for the wrong panel. Only the
        // group that owns the mark clears it, so a closed menu elsewhere
        // does not take an open one's.
        s->menuNode = -1;
    }
}

// ---------------------------------------------------------------------------
// Floating panels

// A float's title strip: the box it is picked up and moved by. It is also a
// panel drag source, so the drop targets a tab answers to answer to this too —
// releasing the title over a dock puts the whole float back there.
El* DockBindFloatTitle(const DockFloatCtx* f, El* e) {
    if (!f || !e) {
        return e;
    }
    DockState* s = f->state.Get(f->cx);
    if (!s || s->locked || f->ix < 0 || f->ix >= len(s->floats)) {
        return e;
    }
    BindId(e, DockElId(f->cx, "floattitle", f->ix, 0), true);
    e->Cursor(CursorKind::OpenHand);
    e->OnMouseDown(
        ListenTo(f->state, &DockState::OnFloatTitleDown, (int64_t)f->ix));
    e->OnDragMove(
        ListenTo(f->state, &DockState::OnFloatTitleDrag, (int64_t)f->ix));
    e->OnMouseUp(
        ListenTo(f->state, &DockState::OnFloatTitleUp, (int64_t)f->ix));
    e->OnMouseUpOut(
        ListenTo(f->state, &DockState::OnFloatTitleUp, (int64_t)f->ix));
    e->OnDrag(kDockFloatDrag, f->ix, s);
    return e;
}

// The corner a float is resized by. Its own drag kind, so resizing never
// looks like moving the window to the rest of the dock.
El* DockBindFloatResize(const DockFloatCtx* f, El* e) {
    if (!f || !e) {
        return e;
    }
    BindId(e, DockElId(f->cx, "floatresize", f->ix, 0), true);
    e->Cursor(CursorKind::ResizeUpLeftDownRight);
    e->OnMouseDown(
        ListenTo(f->state, &DockState::OnFloatResizeDown, (int64_t)f->ix));
    e->OnDragMove(
        ListenTo(f->state, &DockState::OnFloatResizeDrag, (int64_t)f->ix));
    e->OnMouseUp(
        ListenTo(f->state, &DockState::OnFloatResizeUp, (int64_t)f->ix));
    e->OnMouseUpOut(
        ListenTo(f->state, &DockState::OnFloatResizeUp, (int64_t)f->ix));
    return e;
}

// The float's own "dock it back" button, for a pointer that would rather click
// than drag.
El* DockBindFloatDock(const DockFloatCtx* f, El* e) {
    if (!f || !e) {
        return e;
    }
    BindId(e, DockElId(f->cx, "floatdock", f->ix, 0), true);
    e->TabStop(false)->StopClick();
    e->OnClick(
        ListenTo(f->state, &DockState::OnFloatDockClick, (int64_t)f->ix));
    return e;
}

// ---------------------------------------------------------------------------
// The area

namespace {

struct AreaCtx {
    Ctx* cx = nullptr;
    Str id = {};
    Entity<DockState> state = {};
    DockState* s = nullptr;
    const DockRenderer* r = nullptr;
};

El* RenderNode(const AreaCtx& ac, int node);

// resize_handle: the grab between two panels of a split. Base sizes it, gives
// it a cursor and drags it; `render_split_handle` is the paint inside.
El* SplitHandle(const AreaCtx& ac, int node, int ix, Axis axis) {
    Ctx* cx = ac.cx;
    Arena* a = cx->a;
    bool horizontal = AxisIsHorizontal(axis);
    El* e = Div(a)->FlexRow()->ItemsCenter()->JustifyCenter()->Shrink0();
    if (horizontal) {
        e->W(kDockHandleW)->H(kFill)->Cursor(CursorKind::ColResize);
    } else {
        e->H(kDockHandleW)->W(kFill)->Cursor(CursorKind::RowResize);
    }
    Str hid = DockElId(cx, "split", node, ix);
    BindId(e, hid);
    // `.group("handle")`: what the line inside asks about is the pointer
    // being in the grab area around it, not the line being the hovered
    // element -- the two differ by the four DIPs of padding either side.
    e->Group();
    // Whether this is the handle being dragged is the handle's own state,
    // kept where Rust keeps it. The group's resize listener goes through it,
    // since the port's element carries one listener per event.
    Entity<SharedHandleState> hs = ResizeHandleStateFor(cx, hid);
    SharedHandleState* hst = hs.Get(cx);
    if (hst) {
        hst->nextUp = ListenTo(ac.state, &DockState::OnResizeEnd);
        hst->nextDrag = ListenTo(ac.state, &DockState::OnResizeDrag);
    }
    e->OnDrag(kDockResizeDrag, (int)DockPack(node, ix));
    ResizeHandleBindState(e, hs);
    DockHandleCtx h;
    h.axis = axis;
    h.state = hst ? hst->Get() : ResizeHandleState::Idle;
    h.active = ResizeHandleStateIsActive(h.state);
    h.dock = ac.state;
    if (ac.r->splitHandle) {
        // The renderer's transitions are keyed under the handle's own name.
        IdScope handleScope(cx, hid);
        if (El* paint = ac.r->splitHandle(cx, ac.r->data, &h)) {
            e->Child(paint);
        }
    }
    return e;
}

// TabPanel::render. The bar the skin draws, the active panel under it, and,
// while a tab is being dragged over this group, the half of the box the drop
// would take.
El* RenderTabs(const AreaCtx& ac, int node) {
    Ctx* cx = ac.cx;
    Arena* a = cx->a;
    DockState* s = ac.s;
    DockNode& n = s->nodes[node];

    // TabPanel::collapsed: a Dock that is shut keeps its tab bar and nothing
    // else. Clicking a tab in it is what opens the Dock again.
    DockSide* side = DockSideOf(s, DockPlacementOfNode(s, node));
    DockTabGroup g;
    g.cx = cx;
    g.state = ac.state;
    g.id = ac.id;
    g.node = node;
    g.collapsed = side && !side->open;

    El* box =
        ac.r->tabGroupFrame ? ac.r->tabGroupFrame(cx, ac.r->data, &g) : nullptr;
    if (!box) {
        box = Div(a);
    }
    // Structure, applied around whatever the renderer returns.
    //
    // A column, and not a `div`: gpui's default display is Block, and in
    // block layout a child's `flex_grow` is ignored -- the content region
    // below the tab bar resolves to zero height, because its only descendant
    // is the panel view, positioned absolutely and contributing no content
    // height. So a renderer that returned a plain frame got a group that
    // drew its tabs and nothing else, at whatever width its tabs happened to
    // be.
    box->FlexCol()->SizeFull()->ClipX()->ClipY();
    // The group is its own drop target, and its box is what decides which of
    // the five zones a drop landed in — so the box has to be reported back.
    box->BoundsOut(&n.bounds);
    box->OnDrop(kDockPanelDrag,
                ListenTo(ac.state, &DockState::OnDropPanel, (int64_t)node),
                kDockFloatDrag);

    n.tabBarMergeBounds = {};
    if (ac.r->tabBar) {
        if (El* bar = ac.r->tabBar(cx, ac.r->data, &g)) {
            box->Child(bar->Shrink0());
        }
    }

    if (!g.collapsed) {
        El* body = ac.r->tabContentFrame
                       ? ac.r->tabContentFrame(cx, ac.r->data, &g)
                       : nullptr;
        if (!body) {
            body = Div(a);
        }
        // The region below the tab bar takes the rest of the group -- except
        // in a collapsed one, which is a strip of tabs with no content and
        // claims no space at all, which is why it is not built here.
        //
        // `min_h(0)`: a flex item's `min-height` is `auto`, so a column that
        // grows to fill the group is still floored by the height its content
        // wants. A panel holding a virtualized list measured itself against
        // every row rather than the region it was given: the clip was right,
        // so it looked correct, and the list built rows nobody could see.
        // Flooring it at zero lets the region win.
        body->FlexCol()->Flex1()->W(kFill)->MinH(0)->ClipX()->ClipY();
        int activeIx = DockActiveIx(s, node);
        if (activeIx >= 0) {
            const DockPanelDef& def = s->panels[n.panel[activeIx]];
            if (def.render) {
                El* view = def.render(cx, def.data);
                // The shell's own root already tracks the same handle. A
                // panel that only stored it on the def still has to, or
                // closing it cannot tell that it held the focus.
                if (view && def.focus.IsValid() &&
                    view->style.focusId != def.focus.id) {
                    view->TrackFocus(def.focus);
                }
                body->Child(view);
            }
        } else if (ac.r->emptyGroup) {
            // render_empty: a group with nothing to show is the one place a
            // skin can say so — "drop a panel here" — and base draws nothing
            // of its own for it.
            if (El* empty = ac.r->emptyGroup(cx, ac.r->data, &g)) {
                body->Child(empty);
            }
        }
        box->Child(body);
    }

    // The drop placeholder, sprung. `sync_drop_placeholder` keeps a from, a
    // to and an epoch and restarts a run whenever the zone changes; the four
    // numbers are springs here, and a pointer crossing from one half of a
    // group to the other retargets them faster than they arrive — which is
    // what a spring is for. PLACEHOLDER_SPRING: a 200 ms response, and half a
    // pixel is arrived. The one thing they cannot work out for themselves is
    // where the *first* one starts, so a drag reaching a group seeds them
    // with the dragged tab's preview and the placeholder flies in from under
    // the pointer.
    if (s->dropNode == node && ac.r->dropIndicator) {
        Bounds ph = DockDropPlaceholder(n.bounds, s->dropAt);
        // spring_move with a coarser tolerance, which is what tab_panel.rs
        // spells `cx.theme().motion_tokens().spring_move.with_epsilon(0.5)`.
        // The numbers are written out rather than read from the styled theme:
        // the drop indicator lives in the Base dock area here, and reading a
        // crates/ui token from crates/base would invert the layering.
        Spring spring = SpringNew(280.f).WithDamping(0.85f).WithEpsilon(0.5f);
        uint32_t kx = MotionId(ac.id, StrL("drop-x"));
        uint32_t ky = MotionId(ac.id, StrL("drop-y"));
        uint32_t kw = MotionId(ac.id, StrL("drop-w"));
        uint32_t kh = MotionId(ac.id, StrL("drop-h"));
        if (s->dropFromPending) {
            s->dropFromPending = false;
            SpringSeed(cx, kx, s->dropFrom.x);
            SpringSeed(cx, ky, s->dropFrom.y);
            SpringSeed(cx, kw, s->dropFrom.w);
            SpringSeed(cx, kh, s->dropFrom.h);
        }
        Bounds to;
        to.x = SpringValue(cx, kx, ph.x, spring) - n.bounds.x;
        to.y = SpringValue(cx, ky, ph.y, spring) - n.bounds.y;
        to.w = SpringValue(cx, kw, ph.w, spring);
        to.h = SpringValue(cx, kh, ph.h, spring);
        if (El* mark = ac.r->dropIndicator(cx, ac.r->data, to)) {
            box->Child(
                mark->Absolute()->Left(to.x)->Top(to.y)->W(to.w)->H(to.h));
        }
    }
    return box;
}

// StackPanel: the children along the axis, each at the size the last drag
// left it, with a handle between every pair.
El* RenderSplit(const AreaCtx& ac, int node) {
    Ctx* cx = ac.cx;
    Arena* a = cx->a;
    DockState* s = ac.s;
    DockNode& n = s->nodes[node];
    bool horizontal = AxisIsHorizontal(n.axis);
    El* box = ac.r->splitFrame ? ac.r->splitFrame(cx, ac.r->data, node, n.axis)
                               : nullptr;
    if (!box) {
        box = Div(a);
    }
    // A split frame with no size collapses: base puts it between a
    // `resizable_panel` and the resizable group, and between `center_frame`
    // and the centre's root split, and neither parent sizes it. `size_full`
    // and `flex_1` are belt and braces -- either alone passes every case
    // upstream could construct, so this does not depend on which one wins in
    // a given parent.
    box->SizeFull()->Flex1()->MinH(0)->ClipX()->ClipY();
    if (horizontal) {
        box->FlexRow();
    } else {
        box->FlexCol();
    }
    box->BoundsOut(&n.bounds);
    // A child with nothing to show takes no slot, and the slot that takes
    // what is left has to be one that is drawn: a hidden slot grows nothing,
    // so leaving the growth on the last child would end the split short of
    // its box and show a band of the frame under the last visible panel.
    int grows = -1;
    bool allSized = true;
    float totalSize = 0;
    for (int i = 0; i < len(n.child); i++) {
        if (DockNodeVisible(s, n.child[i])) {
            grows = i;
            allSized = allSized && n.size[i] > 0;
            totalSize += n.size[i];
        }
    }
    for (int i = 0; i < len(n.child); i++) {
        if (!DockNodeVisible(s, n.child[i])) {
            continue;
        }
        El* wrap = Div(a)->FlexCol()->MinW(0)->MinH(0);
        // dock_area.rs::scale_sizes_to: persisted pixels represent shares.
        // Flex expresses those shares against this frame's actual container,
        // including the first frame after restoring into a different window.
        // This live tree owns sizes directly, so unrelated tab changes never
        // re-adopt them from a second cache. Unconstrained slots take only
        // the leftover; their sized siblings must not be proportionally scaled.
        bool flexible = allSized && totalSize > 0;
        if (flexible || n.size[i] <= 0) {
            wrap->Flex1();
            if (flexible) wrap->Grow(n.size[i]);
            if (horizontal) {
                wrap->H(kFill);
            } else {
                wrap->W(kFill);
            }
        } else if (horizontal) {
            wrap->W(n.size[i])->H(kFill);
        } else {
            wrap->H(n.size[i])->W(kFill);
        }
        wrap->Child(RenderNode(ac, n.child[i]));
        box->Child(wrap);
        // A handle sits between two drawn slots, and there is one only while
        // something is still to come.
        if (i != grows) {
            box->Child(SplitHandle(ac, node, i, n.axis));
        }
    }
    return box;
}

El* RenderNode(const AreaCtx& ac, int node) {
    DockState* s = ac.s;
    if (node < 0 || node >= len(s->nodes) || !s->nodes[node].used) {
        return Div(ac.cx->a)->SizeFull();
    }
    if (s->nodes[node].split) {
        return RenderSplit(ac, node);
    }
    return RenderTabs(ac, node);
}

static void DragPreviewRecordSize(PaintCtx*, El* e, void* user) {
    DockState* s = (DockState*)user;
    if (s && e) {
        s->previewSize = {e->w, e->h};
    }
}

// TabPanel::render_drag_panel: what follows the pointer while a tab is being
// dragged. Rust hands GPUI a view to render as the drag's own; here the skin
// draws it and base puts it over everything, at the point the press was
// inside the tab so the label sits where it was picked up from.
El* RenderDragPreview(const AreaCtx& ac) {
    Ctx* cx = ac.cx;
    const DragPayload* drag = WindowActiveDrag(cx);
    if (!drag || !base::StrEq(drag->kind, kDockPanelDrag) ||
        drag->data != ac.s || !ac.r->dragPreview) {
        return nullptr;
    }
    int panelIx = drag->ix;
    if (panelIx < 0 || panelIx >= len(ac.s->panels)) {
        return nullptr;
    }
    El* preview = ac.r->dragPreview(cx, ac.r->data, &ac.s->panels[panelIx]);
    if (!preview) {
        return nullptr;
    }
    // Measured around the preview, as Rust's on_prepaint does, so the drop
    // placeholder starts from the size the preview is drawn at.
    preview->prePaint = DragPreviewRecordSize;
    preview->customUser = ac.s;
    Point off = WindowDragOffset(cx);
    return preview->Fixed()
        ->Left(cx->win->mouseX - off.x)
        ->Top(cx->win->mouseY - off.y)
        ->Deferred();
}

// One floated panel: the chrome the skin draws, the group it holds inside it,
// and the box base puts the whole thing in. A float is a child of the area's
// frame, positioned absolutely in the area's own coordinates, the same space
// its record is kept in.
void RenderFloats(const AreaCtx& ac, El* box) {
    Ctx* cx = ac.cx;
    DockState* s = ac.s;
    // A float whose group lost its last panel is gone, wherever the panel went
    // — closing it, docking it, or a drop that moved it. Asking here means
    // every path that can empty a float is covered by the one place that draws
    // them.
    DockFloatPrune(s);
    for (int i = 0; i < len(s->floats); i++) {
        const DockFloat& f = s->floats[i];
        if (!f.used) {
            continue;
        }
        int group = DockFirstTabs(s, f.node);
        if (group < 0 || len(s->nodes[group].panel) <= 0) {
            continue;
        }
        DockFloatCtx fc;
        fc.cx = cx;
        fc.state = ac.state;
        fc.id = ac.id;
        fc.ix = i;
        fc.bounds = f.bounds;
        fc.dragging = s->floatDrag == i;
        fc.resizing = s->floatResize == i;
        El* content = RenderNode(ac, f.node);
        El* frame = ac.r->floatFrame
                        ? ac.r->floatFrame(cx, ac.r->data, &fc, content)
                        : nullptr;
        if (!frame) {
            frame = content;
        }
        box->Child(frame->Absolute()
                       ->Left(f.bounds.x)
                       ->Top(f.bounds.y)
                       ->W(f.bounds.w)
                       ->H(f.bounds.h)
                       ->Deferred());
    }
}

// One Dock: its box, and the skin's chrome inside it. Null when there is no
// dock on that side at all, which is Rust's `None`.
El* RenderDock(const AreaCtx& ac, DockPlacement p, const DockSide& side) {
    if (side.node < 0) {
        return nullptr;
    }
    Ctx* cx = ac.cx;
    DockCtx d;
    d.cx = cx;
    d.state = ac.state;
    d.id = ac.id;
    d.placement = p;
    d.size = side.liveSize >= 0 ? side.liveSize : side.size;
    d.open = side.open;
    d.collapsible = side.collapsible;

    float size = d.size;
    if (p == DockPlacement::Bottom || !d.open) {
        float extent = p == DockPlacement::Bottom ? kClosedBottomStrip : 0;
        if (ac.r->closedDockExtent) {
            extent = ac.r->closedDockExtent(ac.r->data, &d);
            extent = extent > 0 ? extent : 0;
        }
        if (p == DockPlacement::Bottom) {
            ac.s->closedBottomExtent = extent;
        }
        if (!d.open) {
            size = extent;
        }
    }
    if (size <= 0 && side.liveSize < 0) {
        return Div(cx->a);
    }

    // At zero extent the live resize keeps its chrome mounted so the same
    // gesture can move away from the edge and still receive its release.
    El* content = size <= 0 ? Div(cx->a) : RenderNode(ac, side.node);
    // The box is applied here rather than left to the renderer, and that is
    // the whole point of it being here. A dock's extent along its own axis
    // is not presentation -- it is what makes the dock a column beside the
    // centre instead of a block in the flow below it -- and a renderer that
    // did not know to state it produced a dock with no width, every pane
    // inside it shrunk to its content. `render_dock` on the renderer is a
    // chrome hook, so a renderer that draws nothing at all still gets a dock
    // that is the right shape.
    El* chrome = ac.r->dock ? ac.r->dock(cx, ac.r->data, &d, content) : content;
    if (!chrome) {
        chrome = content;
    }
    return DockFrame(cx, &d, size)->Child(chrome);
}

} // namespace

El* DockFrame(Ctx* cx, const DockCtx* dock, float size) {
    El* frame = Div(cx->a)->FlexNone()->ClipX()->ClipY();
    switch (dock ? dock->placement : DockPlacement::Center) {
        case DockPlacement::Left:
        case DockPlacement::Right:
            frame->FlexRow()->H(kFill)->W(size);
            break;
        case DockPlacement::Bottom:
            frame->FlexCol()->W(kFill)->H(size);
            break;
        case DockPlacement::Center:
            // Base never builds a dock for the centre.
            frame->FlexCol();
            break;
    }
    return frame;
}

El* DockArea::New(Ctx* cx, Str id, Entity<DockState> state,
                  const DockRenderer* r) {
    Arena* a = cx->a;
    // The area's name, on the stack and on the tree, while everything under
    // it is built: a tab, a handle and a group's menu are all named among the
    // area's parts, and two areas on one page are still two areas.
    IdScope scope(cx, id);
    static const DockRenderer kBare;
    AreaCtx ac;
    ac.cx = cx;
    ac.id = id;
    ac.state = state;
    ac.s = state.Get(cx);
    ac.r = r ? r : &kBare;
    if (!ac.s) {
        return Div(a)->SizeFull();
    }
    DockState* s = ac.s;

    El* box = ac.r->frame ? ac.r->frame(cx, ac.r->data) : nullptr;
    if (!box) {
        box = Div(a);
    }
    // Structure, applied after the hook and not inside it. By default a dock
    // area lays its left dock, centre and right dock out in a row, and the
    // bottom dock shares the centre column. A frame that is not one stacks
    // them down the window instead, which is what every renderer that is not
    // the themed skin used to get, because the row lived in the skin's frame
    // and a bare hook is a bare `Div`. When the bottom dock spans the sides
    // the frame is a column: that row, then the bottom dock at full width.
    box->Id(id)->SizeFull()->ClipX()->ClipY();
    if (s->bottomDockSpansSides) {
        box->FlexCol();
    } else {
        box->FlexRowDir(cx->app);
    }
    box->BoundsOut(&s->bounds);

    // ToggleZoom: one panel over the whole area, and nothing else rendered.
    if (s->zoomPanel >= 0) {
        int node = DockNodeOfPanel(s, s->zoomPanel);
        if (node >= 0) {
            box->Child(RenderTabs(ac, node));
            return box;
        }
        s->zoomPanel = -1;
    }

    El* left = RenderDock(ac, DockPlacement::Left, s->left);
    El* right = RenderDock(ac, DockPlacement::Right, s->right);
    El* bottom = RenderDock(ac, DockPlacement::Bottom, s->bottom);
    El* center =
        ac.r->centerFrame ? ac.r->centerFrame(cx, ac.r->data) : nullptr;
    if (!center) {
        center = Div(a);
    }
    // The centre is whatever the side docks leave. Without the column and
    // the grow it shrinks to its content. The bottom dock stacks in this
    // column unless it spans the side docks, in which case the row above
    // holds only the left dock, the centre and the right dock.
    center->FlexCol()->Flex1()->ClipX()->ClipY();
    center->Child(RenderNode(ac, s->center));
    if (s->bottomDockSpansSides) {
        El* row = Div(a)
                      ->FlexRowDir(cx->app)
                      ->Flex1()
                      ->MinH(0)
                      ->W(kFill)
                      ->ClipX()
                      ->ClipY();
        if (left) {
            row->Child(left);
        }
        row->Child(center);
        if (right) {
            row->Child(right);
        }
        box->Child(row);
        if (bottom) {
            box->Child(bottom);
        }
    } else {
        center->H(kFill);
        if (bottom) {
            center->Child(bottom);
        }
        if (left) {
            box->Child(left);
        }
        box->Child(center);
        if (right) {
            box->Child(right);
        }
    }
    // Floated panels go over the docks, and under the dragged tab's preview:
    // a float is part of the area, and a drag in flight is over everything.
    RenderFloats(ac, box);
    // The dragged tab's preview goes over everything, which is what a
    // deferred child is for.
    if (El* preview = RenderDragPreview(ac)) {
        box->Child(preview);
    }
    return box;
}

} // namespace gpui
