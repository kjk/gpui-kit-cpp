#include "base/dock.h"
#include "base/layout_direction.h"

#include "base/resizable.h"

#include <stdlib.h>

namespace gpui {

const Str kDockPanelDrag = StrL("dock-panel");
const Str kDockFloatDrag = StrL("dock-float");
const Str kDockResizeDrag = StrL("dock-resize");

static uint64_t gNextDockDragSession = 1;
static uint64_t gNextDockPanelId = 1;
static uint64_t gNextDockNodeId = 1;
static constexpr int kDockItemDragIndex = -1;

El* DockBindItemDrag(El* source, AnyDrag* item) {
    // Both Dock payload variants visit the same targets, so they share a
    // route. Panel drags use a nonnegative slot with the source DockState.
    return source->OnDrag(kDockPanelDrag, kDockItemDragIndex, item);
}

DockDrop DockDropAt(Bounds b, float x, float y) {
    if (x < b.x + b.w * 0.35f) {
        return DockDrop::Left;
    }
    if (x > b.x + b.w * 0.65f) {
        return DockDrop::Right;
    }
    if (y < b.y + b.h * 0.35f) {
        return DockDrop::Top;
    }
    if (y > b.y + b.h * 0.65f) {
        return DockDrop::Bottom;
    }
    return DockDrop::Center;
}

Bounds DockDropPlaceholder(Bounds b, DockDrop d) {
    float halfW = b.w * 0.5f;
    float halfH = b.h * 0.5f;
    switch (d) {
        case DockDrop::Left:
            return {b.x, b.y, halfW, b.h};
        case DockDrop::Right:
            return {b.x + halfW, b.y, halfW, b.h};
        case DockDrop::Top:
            return {b.x, b.y, b.w, halfH};
        case DockDrop::Bottom:
            return {b.x, b.y + halfH, b.w, halfH};
        default:
            return b;
    }
}

bool split_placement_at(Bounds bounds, Point position, Placement* out) {
    DockDrop drop = DockDropAt(bounds, position.x, position.y);
    Placement placement = Placement::Top;
    switch (drop) {
        case DockDrop::Left:
            placement = Placement::Left;
            break;
        case DockDrop::Right:
            placement = Placement::Right;
            break;
        case DockDrop::Top:
            placement = Placement::Top;
            break;
        case DockDrop::Bottom:
            placement = Placement::Bottom;
            break;
        case DockDrop::Center:
            return false;
    }
    if (out) {
        *out = placement;
    }
    return true;
}

DropPlaceholderBounds DropPlaceholderBounds::ForPlacement(
    Bounds bounds, const Placement* placement) {
    DockDrop drop = DockDrop::Center;
    if (placement) {
        switch (*placement) {
            case Placement::Left:
                drop = DockDrop::Left;
                break;
            case Placement::Right:
                drop = DockDrop::Right;
                break;
            case Placement::Top:
                drop = DockDrop::Top;
                break;
            case Placement::Bottom:
                drop = DockDrop::Bottom;
                break;
        }
    }
    Bounds absolute = DockDropPlaceholder(bounds, drop);
    DropPlaceholderBounds value;
    value.origin = {absolute.x - bounds.x, absolute.y - bounds.y};
    value.size = {absolute.w, absolute.h};
    return value;
}

DragPanel DragPanel::New(PanelId panel, NodeId source) {
    DragPanel drag;
    drag.panel = panel;
    drag.source = source;
    drag.dragSessionId = gNextDockDragSession++;
    // UI work happens on the foreground thread, so the monotonic counter does
    // not need atomics. Zero stays reserved for host-owned AnyDrag sessions.
    if (drag.dragSessionId == 0) {
        drag.dragSessionId = gNextDockDragSession++;
    }
    return drag;
}

DockSizing DockSizing::New(DockPlacement placement) {
    DockSizing sizing;
    sizing.placement = placement;
    return sizing;
}

DockSizing DockSizing::WithAreaBounds(Bounds value) const {
    DockSizing sizing = *this;
    sizing.area = value;
    return sizing;
}

DockSizing DockSizing::WithAreaWidth(float value) const {
    DockSizing sizing = *this;
    sizing.area.w = value;
    return sizing;
}

DockSizing DockSizing::WithAreaHeight(float value) const {
    DockSizing sizing = *this;
    sizing.area.h = value;
    return sizing;
}

DockSizing DockSizing::WithOppositeDockSize(float value) const {
    DockSizing sizing = *this;
    sizing.oppositeDockSize = value;
    return sizing;
}

DockSizing DockSizing::WithCenterMinSize(float w, float h) const {
    DockSizing sizing = *this;
    sizing.centerMinW = w < 0 ? 0 : w;
    sizing.centerMinH = h < 0 ? 0 : h;
    return sizing;
}

float DockSizing::SizeFromPointer(Point pointer) const {
    switch (placement) {
        case DockPlacement::Left:
            return pointer.x - area.x;
        case DockPlacement::Right:
            return area.x + area.w - pointer.x;
        case DockPlacement::Bottom:
            return area.y + area.h - pointer.y;
        case DockPlacement::Center:
            return 0;
    }
    return 0;
}

float DockSizing::Clamp(float value) const {
    // The opposite dock is not resized, and this dock keeps its own minimum,
    // so a center reserve that does not fit leaves the center whatever remains.
    float maxSize = value;
    switch (placement) {
        case DockPlacement::Left:
        case DockPlacement::Right:
            maxSize = std::max(kDockPanelMinSize,
                               area.w - centerMinW - oppositeDockSize);
            break;
        case DockPlacement::Bottom:
            maxSize = std::max(kDockPanelMinSize, area.h - centerMinH);
            break;
        case DockPlacement::Center:
            return value;
    }
    return std::min(std::max(value, kDockPanelMinSize), maxSize);
}

static void DockEmit(DockState* s, Ctx* cx, const DockEvent& ev = {}) {
    if (s->onEvent.IsValid()) {
        ListenerCall(cx->app, cx->win, s->onEvent, &ev);
    }
    Notify(cx);
}

void DockNotifyLayout(DockState* s, Ctx* cx) {
    if (cx) DockEmit(s, cx);
}

// report_user_toggle: emit only when the dock's open state moved. A refused
// toggle and a resize that leaves the dock open emit nothing.
static void DockReportUserToggle(DockState* s, Ctx* cx, DockPlacement p,
                                 bool wasOpen) {
    DockSide* side = DockSideOf(s, p);
    bool open = side && side->open;
    if (open == wasOpen || !s->onUserToggle.IsValid()) {
        return;
    }
    DockToggleEvent ev;
    ev.placement = p;
    ev.open = open;
    ListenerCall(cx->app, cx->win, s->onUserToggle, &ev);
}

int DockPanelByName(const DockState* s, Str name) {
    if (!name.s || len(name) <= 0) {
        return -1;
    }
    for (int i = 0; i < len(s->panels); i++) {
        if (base::StrEq(s->panels[i].name, name)) {
            return i;
        }
    }
    return -1;
}

int DockAddPanelDef(DockState* s, DockPanelDef def) {
    if (def.id.value == 0) {
        def.id = PanelId::FromU64(gNextDockPanelId++);
        if (def.id.value == 0) def.id = PanelId::FromU64(gNextDockPanelId++);
    }
    VecAppend(s->panels, def);
    return len(s->panels) - 1;
}

// A free slot, or a new one. The slot's own arrays are emptied rather than
// dropped: the pool owns them, and a node coming back into use starts with
// nothing in it.
static int DockNewNode(DockState* s) {
    NodeId id = NodeId::FromU64(gNextDockNodeId++);
    for (int i = 0; i < len(s->nodes); i++) {
        if (!s->nodes[i].used) {
            DockNode& n = s->nodes[i];
            VecClear(n.child);
            VecClear(n.size);
            VecClear(n.panel);
            n.split = false;
            n.axis = Axis::Horizontal;
            n.parent = -1;
            n.activeIx = 0;
            n.bounds = {};
            n.tabScrollX = 0;
            n.pendingScrollIx = -1;
            n.revealFrameAsked = false;
            n.tabReveal = {};
            n.tabStripBounds = {};
            n.activeTabBounds = {};
            n.activeTabBoundsIx = -1;
            n.id = id;
            n.used = true;
            return i;
        }
    }
    if (!VecAppend(s->nodes, DockNode{})) {
        return -1;
    }
    DockNode& added = s->nodes[len(s->nodes) - 1];
    added.id = id;
    added.used = true;
    return len(s->nodes) - 1;
}

int DockNewTabs(DockState* s) {
    return DockNewNode(s);
}

int DockNewSplit(DockState* s, Axis axis) {
    int ix = DockNewNode(s);
    if (ix >= 0) {
        s->nodes[ix].split = true;
        s->nodes[ix].axis = axis;
    }
    return ix;
}

void DockTabsAdd(DockState* s, int node, int panelIx) {
    if (node < 0 || node >= len(s->nodes) || panelIx < 0) {
        return;
    }
    DockNode& n = s->nodes[node];
    if (n.split) {
        return;
    }
    // A panel already in the dock is not added a second time.
    if (DockNodeOfPanel(s, panelIx) >= 0) {
        return;
    }
    VecAppend(n.panel, panelIx);
}

void DockTabsInsert(DockState* s, int node, int panelIx, int at,
                    bool activate) {
    if (node < 0 || node >= len(s->nodes) || panelIx < 0) {
        return;
    }
    DockNode& n = s->nodes[node];
    if (n.split) {
        return;
    }
    if (DockNodeOfPanel(s, panelIx) >= 0) {
        return;
    }
    if (at < 0 || at > len(n.panel)) {
        at = len(n.panel);
    }
    VecInsertAt(n.panel, at, panelIx);
    if (activate) {
        n.activeIx = at;
        n.pendingScrollIx = at;
        n.revealFrameAsked = false;
    } else {
        if (at <= n.activeIx && len(n.panel) > 1) {
            n.activeIx = std::min(n.activeIx + 1, len(n.panel) - 1);
        }
        if (n.pendingScrollIx >= 0) n.pendingScrollIx = n.activeIx;
    }
}

void DockSplitAdd(DockState* s, int node, int childNode, float size) {
    if (node < 0 || node >= len(s->nodes) || childNode < 0) {
        return;
    }
    DockNode& n = s->nodes[node];
    if (!n.split) {
        return;
    }
    VecAppend(n.size, size);
    VecAppend(n.child, childNode);
    s->nodes[childNode].parent = node;
}

DockSide* DockSideOf(DockState* s, DockPlacement p) {
    switch (p) {
        case DockPlacement::Left:
            return &s->left;
        case DockPlacement::Bottom:
            return &s->bottom;
        case DockPlacement::Right:
            return &s->right;
        default:
            return nullptr;
    }
}

int DockNodeOfPanel(const DockState* s, int panelIx) {
    for (int i = 0; i < len(s->nodes); i++) {
        const DockNode& n = s->nodes[i];
        if (!n.used || n.split) {
            continue;
        }
        for (int j = 0; j < len(n.panel); j++) {
            if (n.panel[j] == panelIx) {
                return i;
            }
        }
    }
    return -1;
}

// Whichever root points at this node — the centre item or one of the three
// Docks — takes the replacement instead.
static void DockReplaceRoot(DockState* s, int oldNode, int newNode) {
    if (s->center == oldNode) {
        s->center = newNode;
    }
    if (s->left.node == oldNode) {
        s->left.node = newNode;
    }
    if (s->bottom.node == oldNode) {
        s->bottom.node = newNode;
    }
    if (s->right.node == oldNode) {
        s->right.node = newNode;
    }
    for (DockFloat& floating : s->floats) {
        if (floating.used && floating.node == oldNode) {
            floating.node = newNode;
            floating.used = newNode >= 0;
        }
    }
}

// Put `newNode` where `oldNode` was, whether that is inside a split or at a
// root. The old node keeps what it holds; only its place changes.
static void DockReplace(DockState* s, int oldNode, int newNode) {
    int parent = s->nodes[oldNode].parent;
    s->nodes[newNode].parent = parent;
    if (parent < 0) {
        DockReplaceRoot(s, oldNode, newNode);
        return;
    }
    DockNode& p = s->nodes[parent];
    for (int i = 0; i < len(p.child); i++) {
        if (p.child[i] == oldNode) {
            p.child[i] = newNode;
            return;
        }
    }
}

static void DockRemoveNode(DockState* s, int node);

// remove_self_if_empty: a split down to one child is that child, and a tab
// group with nothing in it is gone. A root tab group stays — the Dock on a
// side always has one, which is why Rust makes its TabPanel `closable = false`.
static void DockPrune(DockState* s, int node) {
    if (node < 0 || !s->nodes[node].used) {
        return;
    }
    DockNode& n = s->nodes[node];
    if (n.split) {
        if (len(n.child) == 1 &&
            (n.parent >= 0 || DockFloatOfNode(s, node) < 0)) {
            int only = n.child[0];
            DockReplace(s, node, only);
            n.used = false;
            return;
        }
        if (len(n.child) == 0) {
            DockRemoveNode(s, node);
        }
        return;
    }
    if (len(n.panel) == 0 && (n.parent >= 0 || DockFloatOfNode(s, node) >= 0)) {
        DockRemoveNode(s, node);
    }
}

// Take a node out of the split it is in, and hand its size to a neighbour.
static void DockRemoveNode(DockState* s, int node) {
    int parent = s->nodes[node].parent;
    s->nodes[node].used = false;
    if (parent < 0) {
        DockReplaceRoot(s, node, -1);
        return;
    }
    DockNode& p = s->nodes[parent];
    int at = -1;
    for (int i = 0; i < len(p.child); i++) {
        if (p.child[i] == node) {
            at = i;
            break;
        }
    }
    if (at < 0) {
        return;
    }
    int give = at > 0 ? at - 1 : (len(p.child) > 1 ? at + 1 : -1);
    if (give >= 0) {
        p.size[give] += p.size[at];
    }
    for (int i = at; i < len(p.child) - 1; i++) {
        p.child[i] = p.child[i + 1];
        p.size[i] = p.size[i + 1];
    }
    p.child.len--;
    p.size.len--;
    DockPrune(s, parent);
}

static bool DockIsRootNode(const DockState* s, int node) {
    return s->center == node || s->left.node == node ||
           s->bottom.node == node || s->right.node == node ||
           (s->nodes[node].parent < 0 && DockFloatOfNode(s, node) >= 0);
}

// Rule 3's arithmetic: `distribute_slot`. The children moving up a level
// share the slot their split occupied, in the proportions they had; a slot
// with nothing to scale against passes the inner sizes through.
static void DockSpliceChild(DockState* s, int node, int at) {
    DockNode& n = s->nodes[node];
    int childNode = n.child[at];
    float slot = n.size[at];
    float total = 0;
    for (int j = 0; j < len(s->nodes[childNode].size); j++) {
        total += s->nodes[childNode].size[j];
    }
    Vec<int> child;
    Vec<float> size;
    for (int i = 0; i < len(n.child); i++) {
        if (i != at) {
            VecAppend(child, n.child[i]);
            VecAppend(size, n.size[i]);
            continue;
        }
        const DockNode& cn = s->nodes[childNode];
        for (int j = 0; j < len(cn.child); j++) {
            VecAppend(child, cn.child[j]);
            VecAppend(size,
                      total > 0 ? cn.size[j] * (slot / total) : cn.size[j]);
        }
    }
    for (int j = 0; j < len(s->nodes[childNode].child); j++) {
        s->nodes[s->nodes[childNode].child[j]].parent = node;
    }
    s->nodes[childNode] = DockNode{};
    n.child = child;
    n.size = size;
    VecReset(child);
    VecReset(size);
}

// One pass, answering whether it changed anything.
static bool DockNormalizePass(DockState* s) {
    bool changed = false;
    for (int i = 0; i < len(s->nodes); i++) {
        if (!s->nodes[i].used) {
            continue;
        }
        bool root = DockIsRootNode(s, i);
        if (!s->nodes[i].split) {
            DockNode& n = s->nodes[i];
            // Rule 4.
            int clamped = n.activeIx;
            if (len(n.panel) == 0 || clamped < 0) {
                clamped = 0;
            } else if (clamped >= len(n.panel)) {
                clamped = len(n.panel) - 1;
            }
            if (clamped != n.activeIx) {
                n.activeIx = clamped;
                changed = true;
            }
            // Rule 1.
            if (len(n.panel) == 0 && !root && n.parent >= 0) {
                DockRemoveNode(s, i);
                changed = true;
            }
            continue;
        }
        // Rule 1, for a split.
        if (len(s->nodes[i].child) == 0 && !root && s->nodes[i].parent >= 0) {
            DockRemoveNode(s, i);
            changed = true;
            continue;
        }
        // Rule 2. The child keeps its own slot in the parent, which is the
        // size the split it replaces was given.
        if (len(s->nodes[i].child) == 1 && !root) {
            int only = s->nodes[i].child[0];
            DockReplace(s, i, only);
            s->nodes[i] = DockNode{};
            changed = true;
            continue;
        }
        // Rule 3.
        for (int k = 0; k < len(s->nodes[i].child); k++) {
            int c = s->nodes[i].child[k];
            const DockNode& cn = s->nodes[c];
            if (!cn.split || cn.axis != s->nodes[i].axis ||
                len(cn.child) == 0) {
                continue;
            }
            DockSpliceChild(s, i, k);
            changed = true;
            break;
        }
    }
    return changed;
}

void DockNormalize(DockState* s) {
    if (!s) {
        return;
    }
    // MAX_NORMALIZE_PASSES. Every pass that changes anything takes a node or
    // a level of nesting out of the tree, so this is a ceiling against a rule
    // that one day fights another rather than a bound on any real layout.
    for (int pass = 0; pass < 64; pass++) {
        if (!DockNormalizePass(s)) {
            return;
        }
    }
}

void DockSetActive(DockState* s, Ctx* cx, int node, int ix) {
    if (node < 0 || node >= len(s->nodes)) {
        return;
    }
    DockNode& n = s->nodes[node];
    if (ix < 0 || ix >= len(n.panel)) {
        return;
    }
    if (n.activeIx == ix) {
        return;
    }
    int oldPanel =
        n.activeIx >= 0 && n.activeIx < len(n.panel) ? n.panel[n.activeIx] : -1;
    int newPanel = n.panel[ix];
    n.activeIx = ix;
    // pending_scroll_to_ix: the tab that was just made active is brought into
    // view on the next frame, where its box is known.
    n.pendingScrollIx = ix;
    n.revealFrameAsked = false;
    if (oldPanel >= 0 && oldPanel < len(s->panels) &&
        s->panels[oldPanel].setActive) {
        DockPanelDef& panel = s->panels[oldPanel];
        panel.setActive(cx, panel.data, false);
    }
    if (newPanel >= 0 && newPanel < len(s->panels) &&
        s->panels[newPanel].setActive) {
        DockPanelDef& panel = s->panels[newPanel];
        panel.setActive(cx, panel.data, true);
    }
    Notify(cx);
}

void DockSelectPanel(DockState* s, Ctx* cx, PanelId panel) {
    if (!s || panel.value == 0) {
        return;
    }
    int panelIx = -1;
    for (int i = 0; i < len(s->panels); i++) {
        if (s->panels[i].id == panel) {
            panelIx = i;
            break;
        }
    }
    if (panelIx < 0) {
        return;
    }
    int node = DockNodeOfPanel(s, panelIx);
    if (node < 0) {
        return;
    }
    const DockNode& tabs = s->nodes[node];
    for (int i = 0; i < len(tabs.panel); i++) {
        if (tabs.panel[i] == panelIx) {
            DockSetActive(s, cx, node, i);
            return;
        }
    }
}

// Take the panel out of its group without touching the tree; the callers
// decide what an empty group means.
static void DockDetach(DockState* s, int node, int ix) {
    DockNode& n = s->nodes[node];
    for (int i = ix; i < len(n.panel) - 1; i++) {
        n.panel[i] = n.panel[i + 1];
    }
    n.panel.len--;
    if (n.activeIx >= len(n.panel)) {
        n.activeIx = len(n.panel) > 0 ? len(n.panel) - 1 : 0;
    }
}

bool DockClosePanelAt(DockState* s, int node, int ix) {
    if (node < 0 || node >= len(s->nodes)) {
        return false;
    }
    DockNode& n = s->nodes[node];
    if (ix < 0 || ix >= len(n.panel)) {
        return false;
    }
    int panelIx = n.panel[ix];
    if (s->zoomPanel == panelIx) {
        s->zoomPanel = -1;
    }
    DockDetach(s, node, ix);
    DockPrune(s, node);
    return true;
}

static int DockRootOf(const DockState* s, int node) {
    int root = node;
    while (root >= 0 && root < len(s->nodes) && s->nodes[root].parent >= 0) {
        root = s->nodes[root].parent;
    }
    return root;
}

// A shut side dock keeps its tabs and shows no panel, which is TabPanel's
// collapsed bit. The center is never collapsed.
static bool DockGroupCollapsed(const DockState* s, int node) {
    int root = DockRootOf(s, node);
    if (root < 0) {
        return false;
    }
    if (s->left.node == root && !s->left.open) {
        return true;
    }
    if (s->right.node == root && !s->right.open) {
        return true;
    }
    if (s->bottom.node == root && !s->bottom.open) {
        return true;
    }
    return false;
}

static void DockCollectTabNodes(const DockState* s, int node, Vec<int>* out) {
    if (!out || node < 0 || node >= len(s->nodes) || !s->nodes[node].used) {
        return;
    }
    const DockNode& n = s->nodes[node];
    if (!n.split) {
        VecAppend(*out, node);
        return;
    }
    for (int i = 0; i < len(n.child); i++) {
        DockCollectTabNodes(s, n.child[i], out);
    }
}

// The panel a group would show, when that group may take the focus. A zoom
// hides every other group. A collapsed dock and a panel with no focus
// handle cannot.
static int DockFocusTargetInGroup(const DockState* s, int node) {
    if (node < 0 || node >= len(s->nodes) || !s->nodes[node].used ||
        s->nodes[node].split) {
        return -1;
    }
    if (s->zoomPanel >= 0 && DockNodeOfPanel(s, s->zoomPanel) != node) {
        return -1;
    }
    if (DockGroupCollapsed(s, node)) {
        return -1;
    }
    int active = DockActiveIx(s, node);
    if (active < 0) {
        return -1;
    }
    int panel = s->nodes[node].panel[active];
    if (panel < 0 || panel >= len(s->panels) ||
        !s->panels[panel].focus.IsValid()) {
        return -1;
    }
    return panel;
}

static int DockFocusTargetInNode(const DockState* s, int node) {
    if (node < 0 || node >= len(s->nodes) || !s->nodes[node].used) {
        return -1;
    }
    if (!s->nodes[node].split) {
        return DockFocusTargetInGroup(s, node);
    }
    for (int i = 0; i < len(s->nodes[node].child); i++) {
        int child = s->nodes[node].child[i];
        int found = DockFocusTargetInNode(s, child);
        if (found >= 0) {
            return found;
        }
    }
    return -1;
}

static int DockPlacementRoot(const DockState* s, DockPlacement p) {
    switch (p) {
        case DockPlacement::Left:
            return s->left.node;
        case DockPlacement::Right:
            return s->right.node;
        case DockPlacement::Bottom:
            return s->bottom.node;
        case DockPlacement::Center:
            return s->center;
    }
    return s->center;
}

// The focused handle, when it sits on a panel in this region's tab groups.
static FocusHandle DockFocusInPlacement(const DockState* s, Window* win,
                                        DockPlacement p) {
    FocusHandle none = {};
    if (!s || !win) {
        return none;
    }
    int root = DockPlacementRoot(s, p);
    if (root < 0) {
        return none;
    }
    Vec<int> nodes;
    DockCollectTabNodes(s, root, &nodes);
    bool inside = false;
    for (int i = 0; i < len(nodes) && !inside; i++) {
        const DockNode& n = s->nodes[nodes[i]];
        for (int j = 0; j < len(n.panel); j++) {
            int panel = n.panel[j];
            if (panel >= 0 && panel < len(s->panels) &&
                FocusHandleContainsFocused(win, s->panels[panel].focus)) {
                inside = true;
                break;
            }
        }
    }
    VecReset(nodes);
    return inside ? WindowFocused(win) : none;
}

static bool DockGroupContainsFocus(const DockState* s, Window* win, int node) {
    if (!s || !win || node < 0 || node >= len(s->nodes) ||
        s->nodes[node].split) {
        return false;
    }
    const DockNode& n = s->nodes[node];
    for (int i = 0; i < len(n.panel); i++) {
        int panel = n.panel[i];
        if (panel >= 0 && panel < len(s->panels) &&
            FocusHandleContainsFocused(win, s->panels[panel].focus)) {
            return true;
        }
    }
    return false;
}

// Focus anywhere in the area: a zoom hides every other group, and a keyboard
// that was on one of them has to follow. Focus outside the area stays put.
static bool DockAreaContainsFocus(const DockState* s, Window* win) {
    if (!s || !win) {
        return false;
    }
    for (int i = 0; i < len(s->nodes); i++) {
        if (!s->nodes[i].used || s->nodes[i].split) {
            continue;
        }
        if (DockGroupContainsFocus(s, win, i)) {
            return true;
        }
    }
    return false;
}

// Move the focus a region held before an edit to the next displayed panel:
// `candidates` first, then the center, then the other open docks. A callback
// that already moved or cleared it is left alone.
static void DockHandOffFocus(DockState* s, Ctx* cx, int skipRoot,
                             FocusHandle focused, const Vec<int>* candidates) {
    if (!s || !cx || !cx->win || !focused.IsValid() ||
        WindowFocused(cx->win) != focused) {
        return;
    }
    int next = -1;
    if (candidates) {
        for (int i = 0; i < len(*candidates) && next < 0; i++) {
            next = DockFocusTargetInGroup(s, (*candidates)[i]);
        }
    }
    int roots[] = {s->center, s->left.node, s->right.node, s->bottom.node};
    bool open[] = {true, s->left.open, s->right.open, s->bottom.open};
    for (int i = 0; i < 4 && next < 0; i++) {
        if (roots[i] < 0 || roots[i] == skipRoot || !open[i]) {
            continue;
        }
        next = DockFocusTargetInNode(s, roots[i]);
    }
    if (next >= 0) {
        FocusHandleFocus(cx->win, s->panels[next].focus);
    }
}

void DockSetCenterEmptiable(DockState* s, bool emptiable) {
    if (s) {
        s->centerEmptiable = emptiable;
    }
}

bool DockIsCenterEmptiable(const DockState* s) {
    return s && s->centerEmptiable;
}

void DockSetBottomDockSpansSides(DockState* s, Ctx* cx, bool spans) {
    if (!s || s->bottomDockSpansSides == spans) {
        return;
    }
    s->bottomDockSpansSides = spans;
    if (cx) {
        Notify(cx);
    }
}

bool DockBottomDockSpansSides(const DockState* s) {
    return s && s->bottomDockSpansSides;
}

bool DockNodeRemovable(const DockState* s, int node) {
    if (!s || node < 0 || node >= len(s->nodes) || !s->nodes[node].used) {
        return false;
    }
    // is_locked here is the area lock or the zoomed group, not a root with
    // no parent. A lone center can still close when it may be left empty.
    if (s->locked) {
        return false;
    }
    if (s->zoomPanel >= 0 && DockNodeOfPanel(s, s->zoomPanel) == node) {
        return false;
    }
    bool emptiable = s->centerEmptiable &&
                     DockPlacementOfNode(s, node) == DockPlacement::Center;
    return emptiable || !DockIsLastPanel(s, node);
}

void DockClosePanel(DockState* s, Ctx* cx, int node, int ix) {
    int panelIx = node >= 0 && node < len(s->nodes) && ix >= 0 &&
                          ix < len(s->nodes[node].panel)
                      ? s->nodes[node].panel[ix]
                      : -1;
    // close_panel: a group that cannot lose a panel, or a panel that is not
    // closable, stays. DockClosePanelAt is the unchecked tree edit.
    if (panelIx < 0 || !DockNodeRemovable(s, node) ||
        !s->panels[panelIx].closable) {
        return;
    }
    // The displayed tab, captured before detach clamps the index onto
    // whatever is left in the slot.
    bool wasActive = panelIx >= 0 && s->nodes[node].activeIx == ix;
    // Record the tab order before the close prunes an empty group. The
    // closed group comes first, then the groups after it, then the ones
    // before it from nearest to farthest.
    Vec<int> candidates;
    bool hadFocus = false;
    FocusHandle focused = {};
    int regionRoot = -1;
    if (panelIx >= 0 && cx && cx->win) {
        focused = WindowFocused(cx->win);
        hadFocus =
            FocusHandleContainsFocused(cx->win, s->panels[panelIx].focus);
        if (hadFocus) {
            regionRoot = DockRootOf(s, node);
            DockCollectTabNodes(s, regionRoot, &candidates);
            int at = -1;
            for (int i = 0; i < len(candidates); i++) {
                if (candidates[i] == node) {
                    at = i;
                    break;
                }
            }
            if (at > 0) {
                Vec<int> rotated;
                for (int i = at; i < len(candidates); i++) {
                    VecAppend(rotated, candidates[i]);
                }
                for (int i = at - 1; i >= 0; i--) {
                    VecAppend(rotated, candidates[i]);
                }
                VecReset(candidates);
                for (int i = 0; i < len(rotated); i++) {
                    VecAppend(candidates, rotated[i]);
                }
                VecReset(rotated);
            }
        }
    }
    if (DockClosePanelAt(s, node, ix)) {
        if (panelIx >= 0 && panelIx < len(s->panels) &&
            s->panels[panelIx].onRemoved) {
            DockPanelDef& panel = s->panels[panelIx];
            panel.onRemoved(cx, panel.data);
        }
        DockEmit(s, cx);
        // onRemoved may focus something else. The handoff is only the
        // fallback when that callback left the focus where it was.
        if (hadFocus) {
            DockHandOffFocus(s, cx, regionRoot, focused, &candidates);
        }
        // Closing the displayed tab leaves the next one in that slot. The
        // panel that left is not told it is hidden: onRemoved is that signal.
        if (wasActive && node >= 0 && node < len(s->nodes) &&
            s->nodes[node].used && !s->nodes[node].split) {
            const DockNode& n = s->nodes[node];
            if (n.activeIx >= 0 && n.activeIx < len(n.panel)) {
                int now = n.panel[n.activeIx];
                if (now >= 0 && now < len(s->panels) &&
                    s->panels[now].setActive) {
                    DockPanelDef& shown = s->panels[now];
                    shown.setActive(cx, shown.data, true);
                }
            }
        }
    }
    VecReset(candidates);
}

bool DockMovePanelTo(DockState* s, int panelIx, int to, DockDrop drop, int atIx,
                     bool activate) {
    if (s->locked || to < 0 || to >= len(s->nodes) || !s->nodes[to].used) {
        return false;
    }
    // A tab target has to be a tab group. Checked before the detach: a split
    // node cannot take the panel, and detaching first would strand it.
    if (drop == DockDrop::Center && s->nodes[to].split) {
        return false;
    }
    int from = DockNodeOfPanel(s, panelIx);
    if (from < 0) {
        return false;
    }
    // `is_same_tab && ix.is_none()`: a panel dropped back on its own group,
    // with no tab named to put it at, has nowhere to go. A tab named is a
    // reorder, which is a real move.
    if (from == to && drop == DockDrop::Center && atIx < 0) {
        return false;
    }
    // A group showing one panel dropped on its own edge would split with
    // itself. Hidden panels do not count: the split would show nothing new.
    if (from == to && drop != DockDrop::Center &&
        DockVisibleCount(s, from) <= 1) {
        return false;
    }
    int at = -1;
    for (int i = 0; i < len(s->nodes[from].panel); i++) {
        if (s->nodes[from].panel[i] == panelIx) {
            at = i;
            break;
        }
    }
    if (at < 0) {
        return false;
    }
    int sourceActive = s->nodes[from].activeIx;
    DockDetach(s, from, at);

    if (drop == DockDrop::Center) {
        if (!activate) {
            // Detaching before the active tab shifts its index. For a
            // reorder, allow insertion to repair the index before clamping.
            DockNode& source = s->nodes[from];
            int active = sourceActive - (at < sourceActive);
            source.activeIx =
                from == to
                    ? active
                    : std::min(active, std::max(len(source.panel) - 1, 0));
        }
        if (atIx >= 0 || !activate) {
            // Rust inserts at the index the drop named, worked out before the
            // panel was detached — so dragging a tab rightwards inside its own
            // group lands it one place short of where it was let go, and this
            // does the same.
            DockTabsInsert(s, to, panelIx, atIx, activate);
        } else {
            DockTabsAdd(s, to, panelIx);
            s->nodes[to].activeIx = len(s->nodes[to].panel) - 1;
        }
        DockPrune(s, from);
        return true;
    }

    int fresh = DockNewTabs(s);
    if (fresh < 0) {
        // Nowhere to put it: give it back rather than lose it.
        DockTabsAdd(s, from, panelIx);
        return false;
    }
    DockTabsAdd(s, fresh, panelIx);

    bool horizontal = drop == DockDrop::Left || drop == DockDrop::Right;
    bool before = drop == DockDrop::Left || drop == DockDrop::Top;
    Axis axis = horizontal ? Axis::Horizontal : Axis::Vertical;

    int parent = s->nodes[to].parent;
    if (parent >= 0 && s->nodes[parent].axis == axis && true) {
        // The split already runs this way, so the new group joins it beside
        // the target and the two share what the target had.
        DockNode& p = s->nodes[parent];
        int ix = 0;
        for (int i = 0; i < len(p.child); i++) {
            if (p.child[i] == to) {
                ix = i;
                break;
            }
        }
        int insert = before ? ix : ix + 1;
        float half = p.size[ix] * 0.5f;
        VecAppend(p.child, 0);
        VecAppend(p.size, 0);
        for (int i = len(p.child) - 1; i > insert; i--) {
            p.child[i] = p.child[i - 1];
            p.size[i] = p.size[i - 1];
        }
        p.child[insert] = fresh;
        p.size[insert] = half;
        p.size[before ? ix + 1 : ix] = half;

        s->nodes[fresh].parent = parent;
    } else {
        int split = DockNewSplit(s, axis);
        if (split < 0) {
            DockTabsAdd(s, from, panelIx);
            s->nodes[fresh].used = false;
            return false;
        }
        DockReplace(s, to, split);
        float whole =
            horizontal ? s->nodes[to].bounds.w : s->nodes[to].bounds.h;
        if (whole < kDockPanelMinSize * 2) {
            whole = kDockPanelMinSize * 2;
        }
        float half = whole * 0.5f;
        if (before) {
            DockSplitAdd(s, split, fresh, half);
            DockSplitAdd(s, split, to, half);
        } else {
            DockSplitAdd(s, split, to, half);
            DockSplitAdd(s, split, fresh, half);
        }
    }
    DockPrune(s, from);
    return true;
}

void DockMovePanel(DockState* s, Ctx* cx, int panelIx, int to, DockDrop drop,
                   int atIx, bool activate) {
    if (DockMovePanelTo(s, panelIx, to, drop, atIx, activate)) {
        int group = DockNodeOfPanel(s, panelIx);
        if (panelIx >= 0 && panelIx < len(s->panels) &&
            s->panels[panelIx].onAddedTo) {
            DockPanelDef& panel = s->panels[panelIx];
            panel.onAddedTo(cx, panel.data, group);
        }
        DockEmit(s, cx);
    }
}

float DockTabScrollTo(float scrollX, Bounds strip, Bounds tab) {
    if (strip.w <= 0 || tab.w <= 0) {
        return scrollX;
    }
    // The boxes are where they were painted, so what is asked for is the
    // change to the offset rather than the offset itself.
    if (tab.x < strip.x) {
        return scrollX - (strip.x - tab.x);
    }
    float tabRight = tab.x + tab.w;
    float stripRight = strip.x + strip.w;
    if (tabRight > stripRight) {
        return scrollX + (tabRight - stripRight);
    }
    return scrollX;
}

float DockTabScrollToRtlStart(float scrollX, Bounds strip, Bounds tab) {
    if (strip.w <= 0 || tab.w <= 0 || tab.w <= strip.w) {
        return DockTabScrollTo(scrollX, strip, tab);
    }
    // Pin the right edge, which is where a right-to-left tab starts.
    float next = scrollX + (tab.Right() - strip.Right());
    return next < 0 ? 0 : next;
}

TabRevealPlan TabRevealPlanFor(TabRevealRun* run, float current) {
    TabRevealPlan plan;
    if (!run || !run->active) {
        return plan;
    }
    // A wheel or trackpad scroll since the last frame hands the strip back.
    if (run->hasLast && run->last != current) {
        run->active = false;
        run->hasLast = false;
        return plan;
    }
    plan.travel = true;
    plan.seed = !run->hasLast;
    plan.target = run->to;
    return plan;
}

void TabRevealCommit(TabRevealRun* run, float sprung) {
    if (!run || !run->active) {
        return;
    }
    if (sprung == run->to) {
        run->active = false;
        run->hasLast = false;
        return;
    }
    run->hasLast = true;
    run->last = sprung;
}

static void RevealShowLeft(float* offset, float left, float viewLeft) {
    if (left < viewLeft - *offset) {
        *offset = viewLeft - left;
    }
}

static void RevealShowRight(float* offset, float right, float viewRight) {
    if (right > viewRight - *offset) {
        *offset = viewRight - right;
    }
}

float TabRevealOffset(float offset, float maxOffset, TabRevealBox viewport,
                      TabRevealBox tab, bool hasPrev, TabRevealBox prev,
                      bool hasNext, TabRevealBox next, float peek, bool rtl) {
    float wantLeft =
        hasPrev ? std::max(prev.right - peek, prev.left) : viewport.left;
    float wantRight = hasNext ? std::min(next.left + peek, next.right)
                              : viewport.right + maxOffset;
    float tabCenter = (tab.left + tab.right) * 0.5f;
    float viewCenter = (viewport.left + viewport.right) * 0.5f;
    // Whichever is applied last wins: the neighbour the click heads toward
    // over the one behind it, and the tab over both.
    if (tabCenter + offset > viewCenter) {
        RevealShowLeft(&offset, wantLeft, viewport.left);
        RevealShowRight(&offset, wantRight, viewport.right);
    } else {
        RevealShowRight(&offset, wantRight, viewport.right);
        RevealShowLeft(&offset, wantLeft, viewport.left);
    }
    // A wide tab shows its logical start edge if both edges cannot fit.
    if (rtl) {
        RevealShowLeft(&offset, tab.left, viewport.left);
        RevealShowRight(&offset, tab.right, viewport.right);
    } else {
        RevealShowRight(&offset, tab.right, viewport.right);
        RevealShowLeft(&offset, tab.left, viewport.left);
    }
    if (offset > 0) {
        offset = 0;
    }
    if (offset < -maxOffset) {
        offset = -maxOffset;
    }
    return offset;
}

float TabRevealStep(Ctx* cx, uint32_t key, TabRevealRun* run, float scrollX,
                    const Spring& spring) {
    if (!run) {
        return scrollX;
    }
    float current = -scrollX;
    TabRevealPlan plan = TabRevealPlanFor(run, current);
    if (!plan.travel) {
        return scrollX;
    }
    if (plan.seed) {
        // Start from where the strip is, not where a previous reveal ended.
        SpringSeed(cx, key, current);
    }
    float x = SpringValue(cx, key, plan.target, spring);
    TabRevealCommit(run, x);
    return -x;
}

static bool TabStripOverflows(float contentW, float stripW) {
    // Bounds are on device pixels in Rust; float noise is not overflow.
    return contentW - stripW > 0.01f;
}

bool TabOverflowMenu::Resolve(bool hasStrip, float contentW, float stripW,
                              bool rtl) {
    bool overflowing = hasStrip && TabStripOverflows(contentW, stripW);
    // Right to left the button sits at the start edge, so showing or hiding
    // it moves the strip's left edge. Keep the tabs where they were on
    // screen, as a left-to-right bar does without help.
    if (shown != overflowing) {
        oldWidth = rtl && stripW > 0 ? stripW : 0;
    }
    shown = overflowing;
    return overflowing;
}

float TabOverflowMenu::Shifted(float scrollX, float contentW, float stripW) {
    if (shift == 0) {
        return scrollX;
    }
    float maxScroll = std::max(contentW - stripW, 0.f);
    float x = std::min(std::max(scrollX + shift, 0.f), maxScroll);
    shift = 0;
    return x;
}

void TabOverflowMenu::Measured(Window* win, float contentW, float stripW) {
    if (oldWidth > 0) {
        // Rust stores a negative offset, so the sign is the other way round.
        shift = oldWidth - stripW;
        oldWidth = 0;
        WindowRequestAnimationFrame(win);
    } else if (stripW > 0 && TabStripOverflows(contentW, stripW) != shown) {
        WindowRequestAnimationFrame(win);
    }
}

DockTabGeom* DockTabGeomGet(DockState* s, int node) {
    if (!s || node < 0) {
        return nullptr;
    }
    while (len(s->tabGeom) <= node) {
        VecAppend(s->tabGeom, DockTabGeom{});
    }
    DockTabGeom* g = &s->tabGeom[node];
    if (!g->tabs) {
        g->tabs = (Bounds*)calloc((size_t)kDockTabSlots, sizeof(Bounds));
        g->cap = g->tabs ? kDockTabSlots : 0;
    }
    return g;
}

static TabRevealBox DockUnscrolled(Bounds screen, float scrollX) {
    TabRevealBox box;
    box.left = screen.x + scrollX;
    box.right = screen.x + screen.w + scrollX;
    return box;
}

bool DockArmTabReveal(DockState* s, Ctx* cx, int node, int panelIx) {
    if (!s || node < 0 || node >= len(s->nodes) || !s->nodes[node].used) {
        return false;
    }
    if (node >= len(s->tabGeom)) {
        return false;
    }
    DockTabGeom& g = s->tabGeom[node];
    if (!g.hasStrip || g.slots <= 0 || !g.tabs) {
        return false;
    }
    int slot = -1;
    int n = g.slots < g.cap ? g.slots : g.cap;
    for (int i = 0; i < n; i++) {
        if (g.panelOf[i] == panelIx) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        return false;
    }
    // Medium tab peek. The dock strip is a TabBar at its default size.
    const float peek = 32.f;
    float scrollX = g.scrollX;
    float maxScroll = g.contentW - g.strip.w;
    if (maxScroll < 0) {
        maxScroll = 0;
    }
    TabRevealBox view;
    view.left = g.strip.x;
    view.right = g.strip.x + g.strip.w;
    bool hasPrev = slot > 0;
    bool hasNext = slot + 1 < n;
    float to = TabRevealOffset(
        -scrollX, maxScroll, view, DockUnscrolled(g.tabs[slot], scrollX),
        hasPrev,
        hasPrev ? DockUnscrolled(g.tabs[slot - 1], scrollX) : TabRevealBox{},
        hasNext,
        hasNext ? DockUnscrolled(g.tabs[slot + 1], scrollX) : TabRevealBox{},
        peek);
    TabRevealRun& run = s->nodes[node].tabReveal;
    float current = -scrollX;
    if (!run.active && to == current) {
        return true;
    }
    if (run.active) {
        run.to = to;
    } else {
        run.active = true;
        run.to = to;
        run.hasLast = false;
    }
    Notify(cx);
    return true;
}

DockPlacement DockPlacementOfNode(const DockState* s, int node) {
    if (node < 0 || node >= len(s->nodes)) {
        return DockPlacement::Center;
    }
    // Up to the root of whichever tree it is in, and then which one that was.
    int root = node;
    for (int guard = 0; guard < len(s->nodes) + 1; guard++) {
        int parent = s->nodes[root].parent;
        if (parent < 0) {
            break;
        }
        root = parent;
    }
    if (root == s->left.node) {
        return DockPlacement::Left;
    }
    if (root == s->right.node) {
        return DockPlacement::Right;
    }
    if (root == s->bottom.node) {
        return DockPlacement::Bottom;
    }
    return DockPlacement::Center;
}

int DockVisibleCount(const DockState* s, int node) {
    if (node < 0 || node >= len(s->nodes) || !s->nodes[node].used) {
        return 0;
    }
    const DockNode& n = s->nodes[node];
    int count = 0;
    for (int i = 0; i < len(n.panel); i++) {
        if (s->panels[n.panel[i]].visible) {
            count++;
        }
    }
    return count;
}

bool DockNodeVisible(const DockState* s, int node) {
    if (node < 0 || node >= len(s->nodes) || !s->nodes[node].used) {
        return false;
    }
    const DockNode& n = s->nodes[node];
    if (!n.split) {
        return DockVisibleCount(s, node) > 0;
    }
    for (int i = 0; i < len(n.child); i++) {
        if (DockNodeVisible(s, n.child[i])) {
            return true;
        }
    }
    return false;
}

int DockActiveIx(const DockState* s, int node) {
    if (node < 0 || node >= len(s->nodes) || !s->nodes[node].used) {
        return -1;
    }
    const DockNode& n = s->nodes[node];
    if (n.activeIx >= 0 && n.activeIx < len(n.panel) &&
        s->panels[n.panel[n.activeIx]].visible) {
        return n.activeIx;
    }
    // `active_panel`: a hidden panel sitting at the active index is stood in
    // for by the first visible one rather than showing nothing.
    for (int i = 0; i < len(n.panel); i++) {
        if (s->panels[n.panel[i]].visible) {
            return i;
        }
    }
    return -1;
}

bool DockNodeLocked(const DockState* s, int node) {
    if (node < 0 || node >= len(s->nodes) || !s->nodes[node].used) {
        return true;
    }
    if (s->locked) {
        return true;
    }
    // `self.zoomed`: the group holding the zoomed panel is the whole area,
    // and nothing may be dragged out of it until it is zoomed back.
    if (s->zoomPanel >= 0 && DockNodeOfPanel(s, s->zoomPanel) == node) {
        return true;
    }
    // The dock-wide lock is the whole of it. A root group is not sealed
    // just because no split sits above it.
    return false;
}

bool DockIsLastPanel(const DockState* s, int node) {
    if (node < 0 || node >= len(s->nodes) || !s->nodes[node].used) {
        return true;
    }
    // StackPanel::is_last_panel, walked up: a split showing more than one
    // child means there is somewhere for this panel to go. A sibling that
    // draws nothing is not beside anything.
    for (int at = s->nodes[node].parent, guard = 0;
         at >= 0 && guard < len(s->nodes) + 1; at = s->nodes[at].parent) {
        guard++;
        int visible = 0;
        const DockNode& parent = s->nodes[at];
        for (int i = 0; i < len(parent.child); i++) {
            if (DockNodeVisible(s, parent.child[i])) {
                visible++;
            }
        }
        if (visible > 1) {
            return false;
        }
    }
    return DockVisibleCount(s, node) <= 1;
}

bool DockNodeDraggable(const DockState* s, int node) {
    return !DockNodeLocked(s, node) && !DockIsLastPanel(s, node);
}

bool DockNodeDroppable(const DockState* s, int node) {
    return !DockNodeLocked(s, node);
}

int DockGroupIndex(const DockState* s, NodeId id) {
    for (int i = 0; i < len(s->nodes); i++) {
        const DockNode& n = s->nodes[i];
        if (n.used && !n.split && n.id == id) return i;
    }
    return -1;
}

int DockLeftTopTabs(const DockState* s, int node) {
    if (node < 0 || node >= len(s->nodes) || !s->nodes[node].used) {
        return -1;
    }
    if (!s->nodes[node].split) {
        return node;
    }
    if (len(s->nodes[node].child) == 0) {
        return -1;
    }
    return DockLeftTopTabs(s, s->nodes[node].child[0]);
}

int DockRightTopTabs(const DockState* s, int node) {
    if (node < 0 || node >= len(s->nodes) || !s->nodes[node].used) {
        return -1;
    }
    const DockNode& n = s->nodes[node];
    if (!n.split) {
        return node;
    }
    if (len(n.child) == 0) {
        return -1;
    }
    // A split down the page keeps its first child — the top one — and a split
    // across the page its last, which is the right-most.
    int pick =
        AxisIsHorizontal(n.axis) ? n.child[len(n.child) - 1] : n.child[0];
    return DockRightTopTabs(s, pick);
}

void DockSetCollapsible(DockState* s, DockPlacement p, bool collapsible) {
    DockSide* side = DockSideOf(s, p);
    if (!side) {
        return;
    }
    side->collapsible = collapsible;
    // Dock::set_collapsible: a dock nobody can collapse is opened here and
    // now, or a dock shut before the flag was cleared could never be reached.
    if (!collapsible) {
        side->open = true;
    }
}

void DockToggleSide(DockState* s, Ctx* cx, DockPlacement p) {
    DockSide* side = DockSideOf(s, p);
    if (!side || !side->collapsible) {
        return;
    }
    side->SetLiveSize(-1);
    // A dock that closes takes its panel off screen. Read the focus first:
    // the layout listener may move it on purpose.
    bool closing = side->open;
    FocusHandle focused = {};
    if (closing && cx && cx->win) {
        focused = DockFocusInPlacement(s, cx->win, p);
    }
    side->open = !side->open;
    DockEmit(s, cx);
    if (closing) {
        DockHandOffFocus(s, cx, side->node, focused, nullptr);
    }
}

DockPlacement DockPhysicalPlacement(DockPlacement placement, const App* app) {
    if (LayoutIsRtl(app)) {
        if (placement == DockPlacement::Left) return DockPlacement::Right;
        if (placement == DockPlacement::Right) return DockPlacement::Left;
    }
    return placement;
}

void DockResizeSide(DockState* s, Ctx* cx, DockPlacement p, float x, float y) {
    DockSide* side = DockSideOf(s, p);
    if (!side) {
        return;
    }
    Bounds b = s->bounds;
    float leftSize =
        (p != DockPlacement::Left && s->left.node >= 0 && s->left.open)
            ? s->left.size
            : 0;
    float rightSize =
        (p != DockPlacement::Right && s->right.node >= 0 && s->right.open)
            ? s->right.size
            : 0;
    float opposite = p == DockPlacement::Left ? rightSize : leftSize;
    DockPlacement physical = DockPhysicalPlacement(p, cx ? cx->app : nullptr);
    DockSizing sizing = DockSizing::New(physical)
                            .WithAreaBounds(b)
                            .WithOppositeDockSize(opposite)
                            .WithCenterMinSize(s->centerMinW, s->centerMinH);
    // A collapsible bottom dock follows the pointer below the minimum down to
    // its closed strip. The drag reopens a closed dock once the pointer
    // passes that strip, and never closes one: DockEndSideResize decides
    // that on release, so a pointer wavering over the strip does not flip
    // the panels.
    float size =
        std::min(sizing.SizeFromPointer({x, y}), sizing.Clamp(3.402823e38f));
    if (p == DockPlacement::Bottom && side->collapsible &&
        size < kDockPanelMinSize) {
        if (size > s->closedBottomExtent) {
            side->open = true;
        }
        side->liveSize = std::max(size, s->closedBottomExtent);
    } else {
        side->open = true;
        side->liveSize = -1;
        side->SetSize(size);
    }
    Notify(cx);
}

void DockEndSideResize(DockState* s, Ctx* cx, DockPlacement p) {
    DockSide* side = DockSideOf(s, p);
    if (!side || side->liveSize < 0) {
        return;
    }
    float size = side->liveSize;
    side->liveSize = -1;
    // Nearer the closed strip it closes, nearer the minimum it opens at the
    // minimum.
    bool wasOpen = side->open;
    bool open = size >= (s->closedBottomExtent + kDockPanelMinSize) / 2.f;
    if (open) {
        side->SetSize(kDockPanelMinSize);
    }
    FocusHandle focused = {};
    if (wasOpen && !open && cx && cx->win) {
        focused = DockFocusInPlacement(s, cx->win, p);
    }
    side->open = open;
    Notify(cx);
    if (wasOpen && !open) {
        DockHandOffFocus(s, cx, side->node, focused, nullptr);
    }
}

void DockSetDockSize(DockState* s, Ctx* cx, DockPlacement p, float size) {
    DockSide* side = DockSideOf(s, p);
    if (!side || side->node < 0) {
        return;
    }
    float previous = side->GetSize();
    bool hadLiveSize = side->LiveSize() >= 0;
    side->SetLiveSize(-1);
    side->SetSize(size);
    if (side->GetSize() == previous && !hadLiveSize) {
        return;
    }
    DockEmit(s, cx);
}

void DockSetCenterMinSize(DockState* s, Ctx* cx, float w, float h) {
    if (!s) return;
    if (w < 0) w = 0;
    if (h < 0) h = 0;
    if (s->centerMinW == w && s->centerMinH == h) return;
    s->centerMinW = w;
    s->centerMinH = h;
    if (cx) Notify(cx);
}

void DockSetSplitSizes(DockState* s, Ctx* cx, int node, const float* sizes,
                       int count) {
    if (!s || !sizes || node < 0 || node >= len(s->nodes)) {
        return;
    }
    DockNode& n = s->nodes[node];
    if (!n.used || !n.split || count != len(n.child) || len(n.size) != count) {
        return;
    }
    bool same = true;
    for (int i = 0; i < count; i++) {
        same = same && n.size[i] == sizes[i];
    }
    if (same) {
        return;
    }
    for (int i = 0; i < count; i++) {
        n.size[i] = sizes[i];
    }
    DockEmit(s, cx);
}

void DockToggleZoom(DockState* s, Ctx* cx, int panelIx) {
    bool zoomed = s->zoomPanel == panelIx;
    if (!zoomed && (panelIx < 0 || panelIx >= len(s->panels) ||
                    !s->panels[panelIx].canZoom ||
                    s->panels[panelIx].zoomable == DockPanelControl::No)) {
        return;
    }
    s->zoomPanel = zoomed ? -1 : panelIx;
    if (panelIx >= 0 && panelIx < len(s->panels) &&
        s->panels[panelIx].setZoomed) {
        DockPanelDef& panel = s->panels[panelIx];
        panel.setZoomed(cx, panel.data, !zoomed);
    }
    // Everything else in the area stops being drawn, focus with it. Focus
    // that was never inside the area stays where it was, and so does focus
    // already in the group that zoomed.
    if (!zoomed && s->zoomPanel >= 0 && cx && cx->win) {
        int node = DockNodeOfPanel(s, panelIx);
        if (DockAreaContainsFocus(s, cx->win) &&
            !DockGroupContainsFocus(s, cx->win, node)) {
            int target = DockFocusTargetInGroup(s, node);
            if (target >= 0) {
                FocusHandleFocus(cx->win, s->panels[target].focus);
            }
        }
    }
    Notify(cx);
}

void DockRemoveSide(DockState* s, Ctx* cx, DockPlacement p) {
    DockSide* side = DockSideOf(s, p);
    if (!side || side->node < 0) {
        return;
    }
    FocusHandle focused = {};
    if (cx && cx->win) {
        focused = DockFocusInPlacement(s, cx->win, p);
    }
    int root = side->node;
    side->node = -1;
    side->open = true;
    DockEmit(s, cx);
    DockHandOffFocus(s, cx, root, focused, nullptr);
}

void DockState::OnTabClick(DockState* self, Ctx* cx, const ClickEvent* ev,
                           int64_t nodeAndIx) {
    int node = DockUnpackNode(nodeAndIx);
    int ix = DockUnpackIx(nodeAndIx);
    // on_aux_click: a middle click closes and does not select. The tab only
    // arms that click when it can close, and a shut dock is a way back in.
    if (ev && ev->button == MouseButton::Middle) {
        if (!DockGroupCollapsed(self, node) && DockNodeDraggable(self, node) &&
            node >= 0 && node < len(self->nodes)) {
            const DockNode& n = self->nodes[node];
            if (ix >= 0 && ix < len(n.panel) &&
                self->panels[n.panel[ix]].closable) {
                DockClosePanel(self, cx, node, ix);
            }
        }
        return;
    }
    DockSetActive(self, cx, node, ix);
    // The tab bar reveals a clicked tab itself, so the change must not snap
    // it into view. A selection that did not come from a click still snaps.
    if (DockArmTabReveal(self, cx, node, ix) && node >= 0 &&
        node < len(self->nodes)) {
        self->nodes[node].pendingScrollIx = -1;
    }
    // "Open dock if clicked on the collapsed bottom dock": its tab bar is all
    // that is left of it, so a click there is what opens it again. Rust only
    // does this for the bottom strip. A click here already opens whichever
    // side the tab belongs to, and that open is a user toggle too.
    DockPlacement p = DockPlacementOfNode(self, node);
    DockSide* side = DockSideOf(self, p);
    if (side && !side->open) {
        bool wasOpen = side->open;
        DockToggleSide(self, cx, p);
        DockReportUserToggle(self, cx, p, wasOpen);
    }
}

void DockState::OnCloseClick(DockState* self, Ctx* cx, const ClickEvent*,
                             int64_t nodeAndIx) {
    DockClosePanel(self, cx, DockUnpackNode(nodeAndIx),
                   DockUnpackIx(nodeAndIx));
}

void DockState::OnZoomClick(DockState* self, Ctx* cx, const ClickEvent*,
                            int64_t panelIx) {
    DockToggleZoom(self, cx, (int)panelIx);
}

void DockState::OnToggleSide(DockState* self, Ctx* cx, const ClickEvent*,
                             int64_t placement) {
    // The collapsed title row around the button opens the dock too. Stop
    // here so one click toggles once.
    WindowStopPropagation(cx);
    // toggle_dock_by_user: the collapse button, as opposed to DockToggleSide
    // called by code.
    DockPlacement p = (DockPlacement)placement;
    DockSide* side = DockSideOf(self, p);
    bool wasOpen = side && side->open;
    DockToggleSide(self, cx, p);
    DockReportUserToggle(self, cx, p, wasOpen);
}

void DockTrackDropZone(DockState* self, Ctx* cx, float x, float y,
                       int movingFloat) {
    if (!self || !cx) {
        return;
    }
    // The tab group under the pointer, and which of its five zones. Last
    // frame's boxes are what there is to ask; the ones Rust asks are just as
    // old.
    int found = -1;
    Point pointer = {x, y};
    int topFloat = DockFloatAt(self, x, y, movingFloat);
    for (int i = 0; i < len(self->nodes); i++) {
        const DockNode& n = self->nodes[i];
        if (!n.used || n.split) {
            continue;
        }
        int owner = DockFloatOfNode(self, i);
        if (owner == topFloat && n.bounds.Contains(pointer)) {
            // The title row and the empty strip have their own merge
            // highlight. Keep the split placeholder off those targets.
            if (!n.tabBarMergeBounds.Contains(pointer)) found = i;
            break;
        }
    }
    DockDrop at = DockDrop::Center;
    if (found >= 0) {
        at = DockDropAt(self->nodes[found].bounds, x, y);
    }
    if (self->dropNode == found && self->dropAt == at) {
        return;
    }
    // A drag arriving at a group brings the placeholder in from the dragged
    // tab's preview; moving between the zones of one carries on from where
    // the placeholder already is, which is what the transition does anyway.
    if (self->dropNode != found && found >= 0 && cx->win) {
        Point off = WindowDragOffset(cx);
        float w =
            self->previewSize.w > 0 ? self->previewSize.w : kDockDragPreviewW;
        float h =
            self->previewSize.h > 0 ? self->previewSize.h : kDockDragPreviewH;
        self->dropFrom = {cx->win->mouseX - off.x, cx->win->mouseY - off.y, w,
                          h};
        self->dropFromPending = true;
    }
    self->dropNode = found;
    self->dropAt = at;
    Notify(cx);
}

void DockState::OnTabDragMove(DockState* self, Ctx* cx,
                              const DragMoveEvent* ev) {
    if (!base::StrEq(ev->drag.kind, kDockPanelDrag) || self->locked) {
        return;
    }
    // A press that has moved is the only thing that can end as a float, and
    // the release is delivered twice when it lands off the tab — once to the
    // chain and once to the on_mouse_up_out walk. This is what OnTabDragEnd
    // reads to float once and not twice.
    self->tabDragActive =
        self->floatEnabled && ev->drag.ix >= 0 && ev->drag.data == self;
    DockTrackDropZone(self, cx, ev->event.x, ev->event.y);
}

// The drag has left its target, dropped or not. The placeholder's fly-in
// origin goes with it: left pending, the next drag's placeholder would spring
// in from where this one's tab was picked up.
static void DockDropEnd(DockState* self) {
    self->dropNode = -1;
    self->dropFromPending = false;
}

void DockState::OnTabDragEnd(DockState* self, Ctx* cx, const MouseUpEvent* ev) {
    if (!self) {
        return;
    }
    bool hadDrop = self->dropNode >= 0;
    DockDropEnd(self);
    if (self->tabDragActive) {
        self->tabDragActive = false;
        // Let go over nothing the dock owns: a workspace that floats panels
        // takes that as "put it out on its own", which is what dragging a tool
        // window off Visual Studio's edge does.
        if (!hadDrop && ev && !ev->canceled && cx && cx->win &&
            cx->win->pressedMoved) {
            DockFloatFromDragEnd(self, cx, ev->x, ev->y);
        }
    }
    if (hadDrop) {
        Notify(cx);
    }
}

// DockArea::move_panel's `self.panel(panel).is_none()`: a panel this area
// does not own -- dropped from a nested DockArea -- has no backing entity
// here, and moving by its index would move one of ours instead. A drag names
// the state it came from as its data.
static bool DockOwnsDrag(const DockState* self, const DragPayload& drag) {
    return base::StrEq(drag.kind, kDockPanelDrag) && drag.ix >= 0 &&
           drag.data == self;
}

static bool DockDropFloat(DockState* s, Ctx* cx, const DropEvent* ev, int node,
                          int at = -1) {
    if (!StrEq(ev->drag.kind, kDockFloatDrag)) return false;
    DockDropEnd(s);
    if (ev->drag.data == s && s->zoomPanel < 0) {
        DockUnfloatTo(s, cx, ev->drag.ix, node, at);
    }
    return true;
}

static bool DockEmitItemDrop(DockState* self, Ctx* cx, const DropEvent* ev,
                             int node, bool inBody = false) {
    const DragPayload& drag = ev->drag;
    if (!base::StrEq(drag.kind, kDockPanelDrag) ||
        drag.ix != kDockItemDragIndex) {
        return false;
    }
    if (!drag.data || !DockNodeDroppable(self, node)) return true;

    DockDropEnd(self);
    DockEvent event;
    event.kind = DockEventKind::DragDrop;
    event.item = *static_cast<const AnyDrag*>(drag.data);
    event.target.kind = DropTarget::Group;
    event.target.node = self->nodes[node].id;
    if (inBody) {
        event.target.hasPlacement =
            split_placement_at(ev->el, {ev->x, ev->y}, &event.target.placement);
    }
    DockEmit(self, cx, event);
    return true;
}

void DockState::OnDropPanel(DockState* self, Ctx* cx, const DropEvent* ev,
                            int64_t node) {
    if (DockEmitItemDrop(self, cx, ev, (int)node, true)) return;
    if (DockDropFloat(self, cx, ev, (int)node)) return;
    if (!DockOwnsDrag(self, ev->drag)) {
        return;
    }
    DockDrop at = DockDropAt(ev->el, ev->x, ev->y);
    DockDropEnd(self);
    DockMovePanel(self, cx, ev->drag.ix, (int)node, at);
}

void DockState::OnDropTab(DockState* self, Ctx* cx, const DropEvent* ev,
                          int64_t nodeAndIx) {
    if (DockEmitItemDrop(self, cx, ev, DockUnpackNode(nodeAndIx))) return;
    if (DockDropFloat(self, cx, ev, DockUnpackNode(nodeAndIx),
                      DockUnpackIx(nodeAndIx)))
        return;
    if (!DockOwnsDrag(self, ev->drag)) {
        return;
    }
    // `will_split_placement = None`: a drop on a tab is always a move into
    // that row, whatever zone of the body the pointer had been over.
    DockDropEnd(self);
    DockMovePanel(self, cx, ev->drag.ix, DockUnpackNode(nodeAndIx),
                  DockDrop::Center, DockUnpackIx(nodeAndIx));
}

void DockState::OnDropTitle(DockState* self, Ctx* cx, const DropEvent* ev,
                            int64_t node) {
    if (DockEmitItemDrop(self, cx, ev, (int)node)) return;
    if (DockDropFloat(self, cx, ev, (int)node)) return;
    if (!DockOwnsDrag(self, ev->drag)) {
        return;
    }
    DockDropEnd(self);
    DockMovePanel(self, cx, ev->drag.ix, (int)node, DockDrop::Center);
}

void DockState::OnDropTabBar(DockState* self, Ctx* cx, const DropEvent* ev,
                             int64_t node) {
    if (DockEmitItemDrop(self, cx, ev, (int)node)) return;
    if (DockDropFloat(self, cx, ev, (int)node)) return;
    if (!DockOwnsDrag(self, ev->drag)) {
        return;
    }
    DockDropEnd(self);
    int to = (int)node;
    // The empty space past the last tab. Rust names the last index when the
    // panel is already in this row — which is what moves a tab to the end —
    // and leaves it unnamed otherwise, so the panel is appended. Either way
    // the dropped panel becomes the active one.
    int at = -1;
    if (DockNodeOfPanel(self, ev->drag.ix) == to) {
        at = len(self->nodes[to].panel) - 1;
    }
    DockMovePanel(self, cx, ev->drag.ix, to, DockDrop::Center, at, true);
}

void DockState::OnMenuItem(DockState* self, Ctx* cx, const ClickEvent*,
                           int64_t item) {
    // The menu reports which of its rows was taken; which panel that is about
    // is the group whose menu was open when it did.
    int node = self->menuNode;
    if (node < 0 || node >= len(self->nodes) || !self->nodes[node].used) {
        return;
    }
    DockNode& n = self->nodes[node];
    if (len(n.panel) <= 0) {
        return;
    }
    // Row 0 is ToggleZoom; the separator is row 1, so anything past it is
    // ClosePanel on the active one.
    if (item == 0) {
        DockToggleZoom(self, cx, n.panel[n.activeIx]);
    } else {
        DockClosePanel(self, cx, node, n.activeIx);
    }
}

void DockState::OnTabBarScroll(DockState* self, Ctx* cx, const ScrollEvent* ev,
                               int64_t nodeArg) {
    int node = (int)nodeArg;
    if (node < 0 || node >= len(self->nodes) || !self->nodes[node].used) {
        return;
    }
    self->nodes[node].tabScrollX = ev->offsetX;
    Notify(cx);
}

void DockState::OnResizeDrag(DockState* self, Ctx* cx,
                             const DragMoveEvent* ev) {
    if (!base::StrEq(ev->drag.kind, kDockResizeDrag)) {
        return;
    }
    // The first move is the drag's start. Rust records open in the handle's
    // on_drag, before any size is applied.
    bool starting = !self->resizing;
    self->resizing = true;
    int node = DockUnpackNode(ev->drag.ix);
    // A node index past the end of the tree is one of the three Docks, which
    // resize against the whole area rather than against a split's children.
    if (node >= kDockSideBase) {
        DockPlacement p = (DockPlacement)(node - kDockSideBase);
        if (starting || self->resizingSide != p) {
            if (DockSide* side = DockSideOf(self, p)) {
                // Once per drag: the persisted size, before this move
                // writes a new one.
                if (!self->resizeStartNoted) {
                    self->resizeStartedOpen = side->open;
                    self->resizeStartSize = side->GetSize();
                    self->resizeStartNoted = true;
                }
                self->resizeTrackUser = true;
            }
        }
        self->resizingSide = p;
        if (DockSide* side = DockSideOf(self, p)) {
            side->SetResizing(true);
        }
        DockResizeSide(self, cx, p, ev->event.x, ev->event.y);
        return;
    }
    if (node < 0 || !self->nodes[node].used || !self->nodes[node].split) {
        return;
    }
    DockNode& n = self->nodes[node];
    int ix = DockUnpackIx(ev->drag.ix);
    bool horizontal = AxisIsHorizontal(n.axis);
    float container = horizontal ? n.bounds.w : n.bounds.h;
    int nchild = len(n.child);
    // A hidden slot keeps the size it will return to. The drag moves only
    // the panels that are on screen, the way layout_sizes() does.
    bool shown[64];
    bool anyHidden = false;
    if (nchild <= 64) {
        for (int i = 0; i < nchild; i++) {
            shown[i] = DockNodeVisible(self, n.child[i]);
            anyHidden = anyHidden || !shown[i];
        }
    }
    if (!anyHidden) {
        ResizableAdjustToContainer(n.size.els, nchild, container);
        float start = horizontal ? n.bounds.x : n.bounds.y;
        for (int i = 0; i < ix; i++) {
            start += n.size[i];
        }
        float want = (horizontal ? ev->event.x : ev->event.y) - start;
        ResizablePanelResize(n.size.els, nullptr, nullptr, nchild, ix, want);
    } else {
        float display[64];
        for (int i = 0; i < nchild; i++) {
            display[i] = n.size[i];
        }
        ResizableAdjustToContainer(display, nchild, container, nullptr, shown);
        float start = horizontal ? n.bounds.x : n.bounds.y;
        for (int i = 0; i < ix && i < nchild; i++) {
            if (shown[i]) {
                start += display[i];
            }
        }
        float want = (horizontal ? ev->event.x : ev->event.y) - start;
        ResizablePanelResize(display, nullptr, nullptr, nchild, ix, want,
                             nullptr, shown);
        for (int i = 0; i < nchild; i++) {
            if (shown[i]) {
                n.size[i] = display[i];
            }
        }
    }
    Notify(cx);
}

void DockState::OnResizeEnd(DockState* self, Ctx* cx, const MouseUpEvent*) {
    if (!self->resizing) {
        return;
    }
    self->resizing = false;
    // DockContext::end_resize: the skin's handle hands the release to base,
    // which here owns the drag itself. LayoutChanged is reported only when
    // the size or the open state moved. The toggle event follows only when
    // this drag opened or closed the dock.
    DockPlacement placement = self->resizingSide;
    bool wasOpen = self->resizeStartedOpen;
    float startSize = self->resizeStartSize;
    bool noted = self->resizeStartNoted;
    bool track = self->resizeTrackUser;
    self->resizeTrackUser = false;
    self->resizeStartNoted = false;
    if (placement != DockPlacement::Center) {
        DockEndSideResize(self, cx, placement);
    }
    self->left.SetResizing(false);
    self->right.SetResizing(false);
    self->bottom.SetResizing(false);
    self->resizingSide = DockPlacement::Center;
    bool changed = true;
    if (noted && placement != DockPlacement::Center) {
        DockSide* side = DockSideOf(self, placement);
        float endSize = side ? side->GetSize() : startSize;
        bool endOpen = side ? side->open : wasOpen;
        changed = endSize != startSize || endOpen != wasOpen;
    }
    if (changed) {
        DockEmit(self, cx);
    }
    if (track) {
        DockReportUserToggle(self, cx, placement, wasOpen);
    }
}

} // namespace gpui
