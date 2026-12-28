/* Ported from crates/ui/src/dock/tab_panel.rs.
 *
 * `split_placement_at` picks one of five zones from a position inside a tab
 * panel, and `DropPlaceholderBounds::for_placement` turns that answer into the
 * half of the panel a drop would take —
 * drop_placeholder_bounds_cover_each_target_placement is the Rust test for it.
 * The rest is what the tree does when a drop lands: a merge, a split, and the
 * pruning a group left empty triggers (remove_self_if_empty). */

#include "Test.h"

// What `window.subscribe(&area, ..)` is here: an entity the state's one event
// listener reports LayoutChanged to.
struct DockEventCounter {
    int layoutChanges = 0;

    static void OnEvent(DockEventCounter* self, Ctx*, const DockEvent* ev) {
        if (ev && ev->kind == DockEventKind::LayoutChanged) {
            self->layoutChanges++;
        }
    }
};

// tab_panel.rs / dock.rs: what `cx.subscribe(&area, .. DockToggleEvent)` is
// here. Two events is as many as one drag-close then drag-open produces.
struct DockToggleCounter {
    int count = 0;
    DockPlacement placement[2] = {};
    bool open[2] = {};

    static void OnToggle(DockToggleCounter* self, Ctx*,
                         const DockToggleEvent* ev) {
        if (!ev || self->count >= 2) {
            if (ev) {
                self->count++;
            }
            return;
        }
        self->placement[self->count] = ev->Placement();
        self->open[self->count] = ev->IsOpen();
        self->count++;
    }
};

static void TheFiveDropZones() {
    Bounds b = {0, 0, 200, 100};
    // Left of 35%, right of 65%, then the same two thresholds vertically —
    // the horizontal ones are asked first, as in Rust.
    utassert(DockDropAt(b, 10, 50) == DockDrop::Left);
    utassert(DockDropAt(b, 190, 50) == DockDrop::Right);
    utassert(DockDropAt(b, 100, 10) == DockDrop::Top);
    utassert(DockDropAt(b, 100, 90) == DockDrop::Bottom);
    utassert(DockDropAt(b, 100, 50) == DockDrop::Center);
    // A corner is an edge, and the horizontal answer wins it.
    utassert(DockDropAt(b, 10, 10) == DockDrop::Left);
    // The bounds are not assumed to start at the origin.
    Bounds off = {100, 200, 200, 100};
    utassert(DockDropAt(off, 110, 250) == DockDrop::Left);
    utassert(DockDropAt(off, 200, 250) == DockDrop::Center);
}

static void ThePlaceholderCoversEachZone() {
    Bounds b = {0, 0, 200, 100};
    Bounds left = DockDropPlaceholder(b, DockDrop::Left);
    utassert(left.x == 0 && left.y == 0 && left.w == 100 && left.h == 100);
    Bounds right = DockDropPlaceholder(b, DockDrop::Right);
    utassert(right.x == 100 && right.y == 0 && right.w == 100 &&
             right.h == 100);
    Bounds top = DockDropPlaceholder(b, DockDrop::Top);
    utassert(top.x == 0 && top.y == 0 && top.w == 200 && top.h == 50);
    Bounds bottom = DockDropPlaceholder(b, DockDrop::Bottom);
    utassert(bottom.x == 0 && bottom.y == 50 && bottom.w == 200 &&
             bottom.h == 50);
    // A merge covers the whole panel, which is what says "no split".
    Bounds centre = DockDropPlaceholder(b, DockDrop::Center);
    utassert(centre.x == 0 && centre.y == 0 && centre.w == 200 &&
             centre.h == 100);
}

// Two tab groups side by side in one split, with two panels in the first.
static void Seed(DockState* s, int* a, int* b) {
    for (int i = 0; i < 3; i++) {
        DockPanelDef def;
        def.title = StrL("panel");
        DockAddPanelDef(s, def);
    }
    *a = DockNewTabs(s);
    DockTabsAdd(s, *a, 0);
    DockTabsAdd(s, *a, 1);
    *b = DockNewTabs(s);
    DockTabsAdd(s, *b, 2);
    int split = DockNewSplit(s, Axis::Horizontal);
    DockSplitAdd(s, split, *a, 300);
    DockSplitAdd(s, split, *b, 300);
    s->center = split;
    s->nodes[*a].bounds = {0, 0, 300, 400};
    s->nodes[*b].bounds = {300, 0, 300, 400};
}

static void ADropInTheMiddleMerges() {
    DockState s;
    int a = 0, b = 0;
    Seed(&s, &a, &b);
    utassert(DockMovePanelTo(&s, 1, b, DockDrop::Center));
    utassert(len(s.nodes[a].panel) == 1);
    utassert(len(s.nodes[b].panel) == 2);
    // The panel that arrived is the one showing.
    utassert(s.nodes[b].activeIx == 1);
    utassert(DockNodeOfPanel(&s, 1) == b);
    // Moving a panel onto the group it is already in changes nothing.
    utassert(!DockMovePanelTo(&s, 1, b, DockDrop::Center));
}

static void ADropOnAnEdgeSplits() {
    DockState s;
    int a = 0, b = 0;
    Seed(&s, &a, &b);
    int split = s.center;
    utassert(DockMovePanelTo(&s, 0, b, DockDrop::Right));
    // The split already ran this way, so the panel joined it rather than
    // nesting a second split inside it.
    utassert(s.center == split);
    utassert(len(s.nodes[split].child) == 3);
    int fresh = s.nodes[split].child[2];
    utassert(len(s.nodes[fresh].panel) == 1 && s.nodes[fresh].panel[0] == 0);
    // The two share what the target had.
    utassert(s.nodes[split].size[1] == 150);
    utassert(s.nodes[split].size[2] == 150);

    // Across the axis it does nest: a vertical drop inside a horizontal split
    // puts a new split where the target was.
    DockState s2;
    Seed(&s2, &a, &b);
    utassert(DockMovePanelTo(&s2, 0, b, DockDrop::Bottom));
    int outer = s2.center;
    utassert(len(s2.nodes[outer].child) == 2);
    int nested = s2.nodes[outer].child[1];
    utassert(s2.nodes[nested].split);
    utassert(!AxisIsHorizontal(s2.nodes[nested].axis));
    // Bottom means after the target.
    utassert(s2.nodes[nested].child[0] == b);
    utassert(s2.nodes[s2.nodes[nested].child[1]].panel[0] == 0);
}

static void AnEmptyGroupLeavesTheSplit() {
    DockState s;
    int a = 0, b = 0;
    Seed(&s, &a, &b);
    int split = s.center;
    // Take both of the first group's panels away and the group goes with the
    // second one, then the split with one child left becomes that child.
    utassert(DockClosePanelAt(&s, a, 0));
    utassert(s.nodes[a].used);
    utassert(len(s.nodes[a].panel) == 1);
    utassert(DockClosePanelAt(&s, a, 0));
    utassert(!s.nodes[a].used);
    utassert(!s.nodes[split].used);
    utassert(s.center == b);
    utassert(s.nodes[b].parent == -1);
}

static void ARootGroupStays() {
    DockState s;
    DockPanelDef def;
    def.title = StrL("panel");
    DockAddPanelDef(&s, def);
    int node = DockNewTabs(&s);
    DockTabsAdd(&s, node, 0);
    s.left.node = node;
    // The Dock on a side keeps its empty tab group — Rust says so by making
    // that TabPanel `closable = false`.
    utassert(DockClosePanelAt(&s, node, 0));
    utassert(s.nodes[node].used);
    utassert(len(s.nodes[node].panel) == 0);
    utassert(s.left.node == node);
}

// insert_panel_at: a drop that landed on a tab takes that tab's place in the
// row, which is what reorders a group's own tabs.
static void ADropOnATabTakesItsPlace() {
    DockState s;
    int a = 0, b = 0;
    Seed(&s, &a, &b);
    // The second tab of A dropped on the first: it goes in front of it.
    utassert(DockMovePanelTo(&s, 1, a, DockDrop::Center, 0));
    utassert(len(s.nodes[a].panel) == 2);
    utassert(s.nodes[a].panel[0] == 1);
    utassert(s.nodes[a].panel[1] == 0);
    // insert_panel_at ends with set_active_ix: what was dropped is showing.
    utassert(s.nodes[a].activeIx == 0);

    // A panel from another group inserted at a place in this one.
    utassert(DockMovePanelTo(&s, 2, a, DockDrop::Center, 1));
    utassert(len(s.nodes[a].panel) == 3);
    utassert(s.nodes[a].panel[1] == 2);
    utassert(DockNodeOfPanel(&s, 2) == a);
    // Its old group emptied and left the split, so the split is gone with it.
    utassert(!s.nodes[b].used);
}

// The index is worked out before the panel is detached, which is Rust's
// order: a tab dragged rightwards inside its own row lands one place short of
// where it was let go.
static void AReorderCountsFromBeforeTheDetach() {
    DockState s;
    for (int i = 0; i < 4; i++) {
        DockPanelDef def;
        def.title = StrL("panel");
        DockAddPanelDef(&s, def);
    }
    int node = DockNewTabs(&s);
    for (int i = 0; i < 4; i++) {
        DockTabsAdd(&s, node, i);
    }
    s.center = node;
    // The first tab dropped on the third: 0 comes out, and 2 is where 3 was.
    utassert(DockMovePanelTo(&s, 0, node, DockDrop::Center, 2));
    utassert(s.nodes[node].panel[0] == 1);
    utassert(s.nodes[node].panel[1] == 2);
    utassert(s.nodes[node].panel[2] == 0);
    utassert(s.nodes[node].panel[3] == 3);
}

// The two same-group rules: a drop with no tab named is nothing, and a group
// of one dropped on its own edge is the layout it already has.
static void ADropOnItsOwnGroupNeedsATabOrAnEdge() {
    DockState s;
    int a = 0, b = 0;
    Seed(&s, &a, &b);
    utassert(!DockMovePanelTo(&s, 0, a, DockDrop::Center));
    // B holds one panel, so splitting it with itself is refused.
    utassert(!DockMovePanelTo(&s, 2, b, DockDrop::Right));
    // A holds two, so one of them can split it.
    utassert(DockMovePanelTo(&s, 1, a, DockDrop::Right));
    // The center is a split. Naming it as a tab target must not detach.
    utassert(!DockMovePanelTo(&s, 0, s.center, DockDrop::Center));
    utassert(DockNodeOfPanel(&s, 0) >= 0);
}

// Which Dock a node belongs to, which is what a click on a collapsed one has
// to know before it can open it again.
static void ANodeKnowsWhichDockItIsIn() {
    DockState s;
    int a = 0, b = 0;
    Seed(&s, &a, &b);
    int side = DockNewTabs(&s);
    s.bottom.node = side;
    utassert(DockPlacementOfNode(&s, a) == DockPlacement::Center);
    utassert(DockPlacementOfNode(&s, side) == DockPlacement::Bottom);
    // A group inside a split inside a Dock is still in that Dock.
    int inner = DockNewTabs(&s);
    int split = DockNewSplit(&s, Axis::Vertical);
    DockSplitAdd(&s, split, inner, 100);
    s.left.node = split;
    utassert(DockPlacementOfNode(&s, inner) == DockPlacement::Left);
}

// ScrollHandle::scroll_to_item: a tab off either end of the bar is brought
// just inside it, and one already inside asks for nothing.
static void ATabOffTheEndIsBroughtIntoView() {
    Bounds strip = {100, 0, 200, 30};
    // Already inside.
    utassertnear(DockTabScrollTo(40, strip, Bounds{120, 0, 60, 30}), 40.f);
    // Off the right edge by 50: the offset grows by exactly that.
    utassertnear(DockTabScrollTo(40, strip, Bounds{260, 0, 90, 30}), 90.f);
    // Off the left edge by 30: the offset shrinks by exactly that.
    utassertnear(DockTabScrollTo(40, strip, Bounds{70, 0, 60, 30}), 10.f);
    // Nothing measured yet is nothing to scroll to.
    utassertnear(DockTabScrollTo(40, strip, Bounds{}), 40.f);
    // A wide right-to-left tab is pinned on its right edge, not its left.
    Bounds wide = {37, 0, 497, 30};
    utassertnear(DockTabScrollToRtlStart(0, Bounds{0, 0, 300, 30}, wide),
                 234.f);
    utassertnear(DockTabScrollToRtlStart(40, Bounds{0, 0, 300, 30},
                                         Bounds{260, 0, 90, 30}),
                 90.f);
}

// TabReveal::offset_revealing. Five 60px tabs in a 100px strip: clicking the
// second leaves 32px of the third showing, and clicking the last lands on
// the end. A scroll that is not the one the reveal wrote cancels it.
static void AClickedTabRevealsItselfAndPartOfTheNext() {
    TabRevealBox view = {0, 100};
    TabRevealBox tabs[5];
    for (int i = 0; i < 5; i++) {
        tabs[i].left = (float)i * 60.f;
        tabs[i].right = tabs[i].left + 60.f;
    }
    const float maxOffset = 200.f;
    const float peek = 32.f;
    utassertnear(TabRevealOffset(0, maxOffset, view, tabs[1], true, tabs[0],
                                 true, tabs[2], peek),
                 -52.f);
    utassertnear(TabRevealOffset(-160.f, maxOffset, view, tabs[4], true,
                                 tabs[3], false, {}, peek),
                 -maxOffset);

    TabRevealRun run = {};
    run.active = true;
    run.to = -52.f;
    run.hasLast = true;
    run.last = -10.f;
    TabRevealPlan plan = TabRevealPlanFor(&run, -20.f);
    utassert(!plan.travel && !run.active);

    run.active = true;
    run.to = -52.f;
    run.hasLast = true;
    run.last = -10.f;
    plan = TabRevealPlanFor(&run, -10.f);
    utassert(plan.travel && !plan.seed && plan.target == -52.f);
    TabRevealCommit(&run, -52.f);
    utassert(!run.active);
}

// DockArea::dump and load: the tree written out and built back, with the
// panels matched by the name they were registered under.
static void ALayoutSurvivesDumpAndLoad() {
    Arena* arena = ArenaNew();
    DockState s;
    static const char* kNames[] = {"AlphaPanel", "BetaPanel", "GammaPanel"};
    for (int i = 0; i < 3; i++) {
        DockPanelDef def;
        def.name = Str(kNames[i]);
        def.title = Str(kNames[i]);
        DockAddPanelDef(&s, def);
    }
    int tabs = DockNewTabs(&s);
    DockTabsAdd(&s, tabs, 0);
    DockTabsAdd(&s, tabs, 1);
    s.nodes[tabs].activeIx = 1;
    int other = DockNewTabs(&s);
    DockTabsAdd(&s, other, 2);
    int split = DockNewSplit(&s, Axis::Vertical);
    DockSplitAdd(&s, split, tabs, 240);
    DockSplitAdd(&s, split, other, 160);
    s.center = split;
    int sideNode = DockNewTabs(&s);
    DockTabsAdd(&s, sideNode, 2);
    s.left.node = sideNode;
    s.left.size = 210;
    s.left.open = false;

    DockAreaState state;
    DockDump(&s, &state);
    // The tree is PanelStates: a split is a StackPanel, a group a TabPanel,
    // and a panel a leaf under its registered name.
    utassert(StrEqI(state.nodes[state.center].panelName, "StackPanel"));
    utassert(state.nodes[state.center].kind == PanelInfoKind::Stack);
    utassertnear(state.nodes[state.center].sizes[0], 240.f);
    utassert(!AxisIsHorizontal(state.nodes[state.center].axis));
    const PanelStateNode& first =
        state.nodes[state.nodes[state.center].children[0]];
    utassert(first.kind == PanelInfoKind::Tabs);
    utassert(first.activeIndex == 1);
    utassert(StrEqI(state.nodes[first.children[0]].panelName, "AlphaPanel"));
    utassert(state.left.present && !state.left.open);
    utassertnear(state.left.size, 210.f);

    // Loaded back into a dock that knows the same panels: the same tree.
    DockState back;
    for (int i = 0; i < 3; i++) {
        DockPanelDef def;
        def.name = Str(kNames[i]);
        def.title = Str(kNames[i]);
        DockAddPanelDef(&back, def);
    }
    utassert(DockLoad(&back, &state, arena));
    utassert(back.nodes[back.center].split);
    utassert(len(back.nodes[back.center].child) == 2);
    utassertnear(back.nodes[back.center].size[0], 240.f);
    int loadedTabs = back.nodes[back.center].child[0];
    utassert(len(back.nodes[loadedTabs].panel) == 2);
    utassert(back.nodes[loadedTabs].panel[0] == 0);
    utassert(back.nodes[loadedTabs].activeIx == 1);
    utassert(back.left.node >= 0 && !back.left.open);
    utassertnear(back.left.size, 210.f);
    // Nothing new was registered: every name was one it already had.
    utassert(len(back.panels) == 3);
    ArenaDelete(arena);
}

// PanelRegistry::build_panel answering with an InvalidPanel: the layout keeps
// its shape, and dumping it again writes the name it could not build.
static void APanelNothingAnswersToBecomesInvalid() {
    Arena* arena = ArenaNew();
    DockAreaState state;
    int tabs = state.NewNode(StrL("TabPanel"));
    state.nodes[tabs].kind = PanelInfoKind::Tabs;
    int known = state.NewNode(StrL("AlphaPanel"));
    int missing = state.NewNode(StrL("GitGraphPanel"));
    VecAppend(state.nodes[tabs].children, known);
    VecAppend(state.nodes[tabs].children, missing);
    state.nodes[tabs].activeIndex = 1;
    state.center = tabs;

    DockState s;
    DockPanelDef def;
    def.name = StrL("AlphaPanel");
    def.title = StrL("Alpha");
    DockAddPanelDef(&s, def);
    utassert(DockLoad(&s, &state, arena));
    // The missing one was registered on the spot, under the name asked for.
    utassert(len(s.panels) == 2);
    utassert(StrEqI(s.panels[1].name, "GitGraphPanel"));
    utassert(len(s.nodes[s.center].panel) == 2);
    utassert(s.nodes[s.center].activeIx == 1);

    // Written out again, the layout still names it — Rust's InvalidPanel
    // dumps the state it came from rather than losing the panel.
    DockAreaState again;
    DockDump(&s, &again);
    const PanelStateNode& group = again.nodes[again.center];
    utassert(StrEqI(again.nodes[group.children[1]].panelName, "GitGraphPanel"));
    ArenaDelete(arena);
}

static void ALockedDockMovesNothing() {
    DockState s;
    int a = 0, b = 0;
    Seed(&s, &a, &b);
    s.locked = true;
    utassert(!DockMovePanelTo(&s, 1, b, DockDrop::Center));
    utassert(len(s.nodes[a].panel) == 2);
}

// Panel::visible: a hidden panel has no tab, does not count towards the one
// panel a group may not be emptied past, and is not the active panel even
// when it sits at the active index.
static void AHiddenPanelIsNotThere() {
    DockState s;
    int a = 0, b = 0;
    Seed(&s, &a, &b);
    utassert(DockVisibleCount(&s, a) == 2);
    utassert(DockActiveIx(&s, a) == 0);
    s.panels[s.nodes[a].panel[0]].visible = false;
    utassert(DockVisibleCount(&s, a) == 1);
    // `active_panel`: the first visible one stands in for the hidden one.
    utassert(DockActiveIx(&s, a) == 1);
}

// TabPanel::is_locked / is_last_panel: the last visible panel of a dock is
// neither draggable nor closable. A lone group still takes a drop.
static void TheLastPanelStays() {
    DockState s;
    int a = 0, b = 0;
    Seed(&s, &a, &b);
    // Two panels in `a`, and a split above it holding two children.
    utassert(!DockIsLastPanel(&s, a));
    utassert(DockNodeDraggable(&s, a));
    // `b` holds one panel, but its split holds two children, so it is not
    // the last panel — Rust walks the parent chain before it counts.
    utassert(!DockIsLastPanel(&s, b));

    // A lone group with one panel is the last panel: it stays put, and
    // another panel may still be dropped onto it.
    DockState solo;
    DockPanelDef def;
    def.title = StrL("only");
    DockAddPanelDef(&solo, def);
    int only = DockNewTabs(&solo);
    DockTabsAdd(&solo, only, 0);
    solo.center = only;
    utassert(DockIsLastPanel(&solo, only));
    utassert(!DockNodeLocked(&solo, only));
    utassert(!DockNodeDraggable(&solo, only));
    utassert(DockNodeDroppable(&solo, only));
}

// A sibling group drawing nothing does not count as something beside this
// one: dragging the last visible panel away would leave an empty region.
static void AGroupBesideOnlyHiddenOnesKeepsItsLastPanel() {
    DockState s;
    DockPanelDef def;
    def.title = StrL("panel");
    int pa = DockAddPanelDef(&s, def);
    int pb = DockAddPanelDef(&s, def);
    int a = DockNewTabs(&s);
    DockTabsAdd(&s, a, pa);
    int b = DockNewTabs(&s);
    DockTabsAdd(&s, b, pb);
    int split = DockNewSplit(&s, Axis::Horizontal);
    DockSplitAdd(&s, split, a, 200);
    DockSplitAdd(&s, split, b, 200);
    s.center = split;
    s.panels[pb].visible = false;
    utassert(DockIsLastPanel(&s, a));
    utassert(!DockNodeDraggable(&s, a));
    s.panels[pb].visible = true;
    utassert(!DockIsLastPanel(&s, a));
    utassert(DockNodeDraggable(&s, a));
}

// Splitting the only visible panel out would leave the group holding
// nothing but hidden panels.
static void TheLastVisiblePanelCannotSplitOutBesideHiddenOnes() {
    DockState s;
    int a = 0, b = 0;
    Seed(&s, &a, &b);
    s.panels[1].visible = false;
    utassert(!DockMovePanelTo(&s, 0, a, DockDrop::Right));
    utassert(len(s.nodes[a].panel) == 2);
    s.panels[1].visible = true;
    utassert(DockMovePanelTo(&s, 0, a, DockDrop::Right));
}

// A drag while a slot is hidden records the size that slot returns to.
static void ADragWhileASlotIsHiddenKeepsItsSize() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    Entity<DockState> state = EntityNewState<DockState>(&app);
    DockState* s = state.Get(&cx);
    int panels[3];
    for (int i = 0; i < 3; i++) {
        DockPanelDef def;
        def.title = StrL("panel");
        panels[i] = DockAddPanelDef(s, def);
    }
    int groups[3];
    int split = DockNewSplit(s, Axis::Horizontal);
    for (int i = 0; i < 3; i++) {
        groups[i] = DockNewTabs(s);
        DockTabsAdd(s, groups[i], panels[i]);
        DockSplitAdd(s, split, groups[i], 200);
    }
    s->center = split;
    s->nodes[split].bounds = {0, 0, 600, 100};
    s->panels[panels[1]].visible = false;
    float hidden = s->nodes[split].size[1];

    DragMoveEvent move;
    move.drag.kind = kDockResizeDrag;
    move.drag.ix = (int)DockPack(split, 0);
    move.event.x = 100.f;
    move.event.y = 0.f;
    DockState::OnResizeDrag(s, &cx, &move);
    utassertnear(s->nodes[split].size[0], 100.f);
    utassertnear(s->nodes[split].size[1], hidden);
    utassert(s->nodes[split].size[2] > s->nodes[split].size[0]);

    ArenaDelete(arena);
    delete win;
    EntityDropAll(&app);
}

// The center may close its last panel once the area says it can be empty.
// That panel stays undraggable, and the empty root group remains.
static void AnEmptiableCenterClosesItsLastPanel() {
    DockState s;
    DockPanelDef def;
    def.title = StrL("only");
    DockAddPanelDef(&s, def);
    int only = DockNewTabs(&s);
    DockTabsAdd(&s, only, 0);
    s.center = only;
    TabGroupConstraints constraints = TabGroupConstraints::InSplit(true)
                                          .Emptiable(true);
    utassert(constraints.IsEmptiable());
    utassert(!TabGroupConstraints::InSplit(true).IsEmptiable());
    utassert(!DockIsCenterEmptiable(&s));
    utassert(!DockNodeRemovable(&s, only));
    DockClosePanel(&s, nullptr, only, 0);
    utassert(len(s.nodes[only].panel) == 1);

    DockSetCenterEmptiable(&s, true);
    utassert(DockIsCenterEmptiable(&s));
    utassert(DockNodeRemovable(&s, only));
    utassert(!DockNodeDraggable(&s, only));
    DockClosePanel(&s, nullptr, only, 0);
    utassert(len(s.nodes[only].panel) == 0);
    utassert(s.nodes[only].used && s.center == only);
}

// A side dock is never emptiable, even when the center is.
static void AnEmptiableCenterLeavesADockAlone() {
    DockState s;
    DockPanelDef def;
    def.title = StrL("panel");
    int centerPanel = DockAddPanelDef(&s, def);
    int sidePanel = DockAddPanelDef(&s, def);
    int center = DockNewTabs(&s);
    DockTabsAdd(&s, center, centerPanel);
    s.center = center;
    int side = DockNewTabs(&s);
    DockTabsAdd(&s, side, sidePanel);
    s.left.node = side;
    DockSetCenterEmptiable(&s, true);
    utassert(DockNodeRemovable(&s, center));
    utassert(!DockNodeRemovable(&s, side));
    DockClosePanel(&s, nullptr, side, 0);
    utassert(len(s.nodes[side].panel) == 1);
}

// Zoom, or turning the flag back off, keeps the last center panel.
static void ZoomOrSwitchingOffKeepsTheLastCenterPanel() {
    DockState s;
    DockPanelDef def;
    def.title = StrL("only");
    DockAddPanelDef(&s, def);
    int only = DockNewTabs(&s);
    DockTabsAdd(&s, only, 0);
    s.center = only;
    DockSetCenterEmptiable(&s, true);
    s.zoomPanel = 0;
    utassert(!DockNodeRemovable(&s, only));
    DockClosePanel(&s, nullptr, only, 0);
    utassert(len(s.nodes[only].panel) == 1);
    s.zoomPanel = -1;
    DockSetCenterEmptiable(&s, false);
    DockClosePanel(&s, nullptr, only, 0);
    utassert(len(s.nodes[only].panel) == 1);
}

// StackPanel::left_top_tab_panel / right_top_tab_panel: which group carries
// each dock toggle. The right one follows the split's axis — the last child
// across, the first one down.
static void TheTogglesPickTheirGroup() {
    DockState s;
    int a = 0, b = 0;
    Seed(&s, &a, &b);
    utassert(DockLeftTopTabs(&s, s.center) == a);
    utassert(DockRightTopTabs(&s, s.center) == b);
    // Down the page instead: the top child answers for both.
    s.nodes[s.center].axis = Axis::Vertical;
    utassert(DockLeftTopTabs(&s, s.center) == a);
    utassert(DockRightTopTabs(&s, s.center) == a);
}

// Dock::set_collapsible: a dock that may not be collapsed is opened by the
// same call, so one shut beforehand cannot be left unreachable.
static void ANonCollapsibleDockOpens() {
    DockState s;
    int a = 0, b = 0;
    Seed(&s, &a, &b);
    s.left.node = a;
    s.left.open = false;
    DockSetCollapsible(&s, DockPlacement::Left, false);
    utassert(s.left.open);
    utassert(!s.left.collapsible);
}

// normalize.rs. The shapes an edit never makes but a saved file may hold.
static void NormalizeCollapsesWhatAnEditNeverMakes() {
    DockState s;
    for (int i = 0; i < 3; i++) {
        DockPanelDef def;
        def.title = StrL("panel");
        DockAddPanelDef(&s, def);
    }
    int a = DockNewTabs(&s);
    DockTabsAdd(&s, a, 0);
    int b = DockNewTabs(&s);
    DockTabsAdd(&s, b, 1);
    int empty = DockNewTabs(&s);
    // An inner split along the same axis as the one holding it, a split with
    // one child, and a group with nothing in it.
    int inner = DockNewSplit(&s, Axis::Horizontal);
    DockSplitAdd(&s, inner, a, 100);
    DockSplitAdd(&s, inner, b, 300);
    int single = DockNewSplit(&s, Axis::Vertical);
    int c = DockNewTabs(&s);
    DockTabsAdd(&s, c, 2);
    DockSplitAdd(&s, single, c, 200);
    int root = DockNewSplit(&s, Axis::Horizontal);
    DockSplitAdd(&s, root, inner, 400);
    DockSplitAdd(&s, root, single, 200);
    DockSplitAdd(&s, root, empty, 100);
    s.center = root;

    DockNormalize(&s);

    // The same-axis split was spliced in, the single-child split is its
    // child, and the empty group is gone: three children, all tab groups.
    utassert(s.center == root);
    utassert(len(s.nodes[root].child) == 3);
    for (int i = 0; i < len(s.nodes[root].child); i++) {
        utassert(!s.nodes[s.nodes[root].child[i]].split);
        utassert(s.nodes[s.nodes[root].child[i]].parent == root);
    }
    utassert(!s.nodes[inner].used);
    utassert(!s.nodes[single].used);
    utassert(!s.nodes[empty].used);
    // distribute_slot: the two spliced children share the 400 the split they
    // were in had, in the proportions they had inside it.
    utassert(s.nodes[root].size[0] == 100.f);
    utassert(s.nodes[root].size[1] == 300.f);
    // And the single-child split's slot went to the child that replaced it —
    // plus the empty group's 100, since taking a node out of a split here
    // hands its space to a neighbour rather than shrinking the split, which
    // is what the edits have always done.
    utassert(s.nodes[root].size[2] == 300.f);

    // Idempotent: normalize(normalize(t)) == normalize(t).
    int before = len(s.nodes[root].child);
    float first = s.nodes[root].size[0];
    DockNormalize(&s);
    utassert(len(s.nodes[root].child) == before);
    utassert(s.nodes[root].size[0] == first);
}

static void NormalizeClampsTheActiveTab() {
    DockState s;
    DockPanelDef def;
    def.title = StrL("panel");
    DockAddPanelDef(&s, def);
    int tabs = DockNewTabs(&s);
    DockTabsAdd(&s, tabs, 0);
    s.center = tabs;
    // A saved active index past what the group holds.
    s.nodes[tabs].activeIx = 4;
    DockNormalize(&s);
    utassert(s.nodes[tabs].activeIx == 0);
}

static void NormalizeKeepsARoot() {
    DockState s;
    int root = DockNewSplit(&s, Axis::Horizontal);
    s.center = root;
    // An empty root split and an empty root group both stay: the centre item
    // and the three docks are always there, which is Rust's RootKind::Split.
    DockNormalize(&s);
    utassert(s.center == root && s.nodes[root].used);
    int tabs = DockNewTabs(&s);
    s.left.node = tabs;
    DockNormalize(&s);
    utassert(s.left.node == tabs && s.nodes[tabs].used);
}

// is_node_visible. A container whose panels are all hidden is not there —
// and neither is the slot it had.
static void AHiddenGroupIsNotASlot() {
    DockState s;
    for (int i = 0; i < 3; i++) {
        DockPanelDef def;
        def.title = StrL("panel");
        DockAddPanelDef(&s, def);
    }
    int a = DockNewTabs(&s);
    DockTabsAdd(&s, a, 0);
    int b = DockNewTabs(&s);
    DockTabsAdd(&s, b, 1);
    int c = DockNewTabs(&s);
    DockTabsAdd(&s, c, 2);
    int split = DockNewSplit(&s, Axis::Horizontal);
    DockSplitAdd(&s, split, a, 200);
    DockSplitAdd(&s, split, b, 200);
    DockSplitAdd(&s, split, c, 200);
    s.center = split;
    utassert(DockNodeVisible(&s, split));
    utassert(DockNodeVisible(&s, c));

    // The trailing group's only panel goes: the group has nothing to show,
    // and the split still has.
    s.panels[2].visible = false;
    utassert(!DockNodeVisible(&s, c));
    utassert(DockNodeVisible(&s, split));
    // A split of hidden children is hidden too, which is what keeps the slot
    // one level up from being held open by an empty one.
    s.panels[0].visible = false;
    s.panels[1].visible = false;
    utassert(!DockNodeVisible(&s, split));
}

struct DockPresentationProbe {
    int titles = 0;
};

static El* DockProbeTitle(Ctx* cx, void* data) {
    DockPresentationProbe* probe = (DockPresentationProbe*)data;
    probe->titles++;
    return Div(cx->a)->Id(StrL("probe-title"));
}

// panel.rs and tab_panel.rs: the concrete handle must preserve the complete
// presentation function table, and the themed renderer must honor both the
// custom title and the active panel's inner-padding policy.
static void TheUiPanelHandleCrossesTheBaseSeam() {
    App app;
    Arena* arena = ArenaNew();
    Ctx cx = {};
    cx.app = &app;
    cx.a = arena;

    Entity<DockState> state = EntityNewState<DockState>(&app);
    DockPresentationProbe probe;
    component::PanelView panel;
    panel.name = StrL("Probe");
    panel.title = StrL("fallback");
    panel.titleEl = DockProbeTitle;
    panel.data = &probe;
    panel.innerPadding = false;
    panel.titleBar = false;

    component::PanelHandle handle = component::panel_handle(panel);
    utassert(component::PanelHandle::Of(handle.Get()) == handle.Get());
    utassert(handle.Get()->titleEl == DockProbeTitle);
    utassert(!handle.Get()->innerPadding);
    utassert(!handle.Get()->titleBar);

    DockState* dock = state.Get(&app);
    DockAddPanelDef(dock, handle.IntoPanelView());
    int tabs = DockNewTabs(dock);
    DockTabsAdd(dock, tabs, 0);
    dock->center = tabs;

    component::DockSkin skin = component::DockSkin::New(state);
    DockTabGroup group;
    group.cx = &cx;
    group.state = state;
    group.node = tabs;
    const DockRenderer* renderer = skin.Renderer();
    utassert(renderer->tabBar(&cx, renderer->data, &group) == nullptr);

    DockPanelDef second;
    second.title = StrL("Second");
    DockAddPanelDef(dock, second);
    DockTabsAdd(dock, tabs, 1);
    utassert(renderer->tabBar(&cx, renderer->data, &group) != nullptr);
    utassert(probe.titles == 1);

    skin.SetPanelStyle(&app, nullptr, component::PanelStyle::TabBar);
    skin.SetToggleButtonVisible(&app, nullptr, false);
    utassert(skin.GetPanelStyle(&app) == component::PanelStyle::TabBar);
    utassert(!skin.IsToggleButtonVisible(&app));

    El* content = renderer->tabContentFrame(&cx, renderer->data, &group);
    utassert(content && content->style.pad.top == 0);
    El* preview = renderer->dragPreview(&cx, renderer->data, handle.Get());
    utassert(preview && preview->style.maxW == Rems(&cx, 16.f));
    utassert(probe.titles == 2);

    dock->panels[0].innerPadding = true;
    content = renderer->tabContentFrame(&cx, renderer->data, &group);
    utassert(content && content->style.pad.top == 8);

    ArenaDelete(arena);
    EntityDropAll(&app);
}

static PanelId PurePanel(uint64_t value) {
    return PanelId::FromU64(value);
}

// layout::{node,tree,builder,edit,normalize}: the renderer-independent tree
// keeps identity through edits and returns in canonical shape every time.
static void ThePurePaneTreeMatchesTheSourceAlgebra() {
    PaneTree tree(RootKind::Split);
    NodeId root = tree.Root()->Id();
    PanelId one = PurePanel(1);
    PanelId two = PurePanel(2);
    NodeId tabs = tree.AddTabs(root, &one, 1);
    tree.Normalize();
    utassert(tree.FindNode(tabs) != nullptr);
    utassert(tree.FindPanelNode(one, nullptr));
    utassert(tree.IsNormalized());

    float requested = 240;
    EditResult split = tree.Split(tabs, two, Placement::Right, &requested);
    utassert(split.Changed());
    utassert(tree.FindNode(tabs) != nullptr);
    PaneRef top = tree.Root()->Kind();
    utassert(top.kind == PaneKind::Split);
    utassert(top.children && len(top.children) == 2);
    utassert(top.sizeKnown && (*top.sizeKnown)[1]);
    utassertnear((*top.sizes)[1], 240);

    NodeId other;
    utassert(tree.FindPanelNode(two, &other));
    utassert(tree.MovePanel(one, InsertTarget::Tabs(other)).Changed());
    utassert(tree.FindNode(tabs) == nullptr);
    utassert(tree.ContainsPanel(one) && tree.ContainsPanel(two));
    utassert(tree.IsNormalized());

    // A background insertion before the active tab keeps that displayed
    // panel displayed by advancing its index.
    PanelId three = PurePanel(3);
    utassert(tree.InsertPanel(three, InsertTarget::Tabs(other, 0, false))
                 .Changed());
    const PaneNode* group = tree.FindNode(other);
    utassert(group && group->activeIx == 2);
    utassert(group->panels[group->activeIx] == one);
    utassert(!tree.SetActive(other, -1).Changed());
    utassert(group->activeIx == 2);

    // A stale or wrong-kind target is a no-op.
    utassert(!tree.SetSizes(other, &requested, nullptr, 1).Changed());

    // A panel the tree already holds is not inserted again.
    utassert(!tree.InsertPanel(one, InsertTarget::Tabs(other)).Changed());
    Vec<PanelId> held;
    tree.Panels(&held);
    int copies = 0;
    for (int i = 0; i < len(held); i++) {
        copies += held[i] == one;
    }
    utassert(copies == 1);
    VecReset(held);

    // A tab target that names a split leaves the panel where it was.
    utassert(!tree.MovePanel(one, InsertTarget::Tabs(tree.Root()->Id()))
                  .Changed());
    utassert(tree.ContainsPanel(one));
    utassert(tree.IsNormalized());

    PaneTree twice(RootKind::Split);
    PanelId again = PurePanel(9);
    twice.AddTabs(twice.Root()->Id(), &again, 1);
    twice.AddTabs(twice.Root()->Id(), &again, 1);
    utassert(!twice.IsNormalized());
}

// A size named for the new slot is taken from the sized neighbour.
static void ANamedSplitSizeComesOutOfTheNeighbour() {
    PaneTree tree(RootKind::Split);
    PanelId one = PurePanel(1);
    NodeId tabs = tree.AddTabs(tree.Root()->Id(), &one, 1);
    float size = 600;
    uint8_t known = 1;
    utassert(tree.SetSizes(tree.Root()->Id(), &size, &known, 1).Changed());
    float requested = 240;
    utassert(tree.Split(tabs, PurePanel(2), Placement::Right, &requested)
                 .Changed());
    PaneRef top = tree.Root()->Kind();
    utassert(top.sizes && top.sizeKnown && len(*top.sizes) == 2);
    utassert((*top.sizeKnown)[0] && (*top.sizeKnown)[1]);
    utassertnear((*top.sizes)[0], 360);
    utassertnear((*top.sizes)[1], 240);
}

// The neighbour keeps the panel minimum when the named size would take more.
static void ANamedSplitSizeLeavesTheNeighbourItsMinimum() {
    PaneTree tree(RootKind::Split);
    PanelId one = PurePanel(1);
    NodeId tabs = tree.AddTabs(tree.Root()->Id(), &one, 1);
    float size = 300;
    uint8_t known = 1;
    utassert(tree.SetSizes(tree.Root()->Id(), &size, &known, 1).Changed());
    float requested = 240;
    utassert(tree.Split(tabs, PurePanel(2), Placement::Right, &requested)
                 .Changed());
    PaneRef top = tree.Root()->Kind();
    utassert(top.sizes && top.sizeKnown && len(*top.sizes) == 2);
    utassertnear((*top.sizes)[0], kDockPanelMinSize);
    utassertnear((*top.sizes)[1], 240);
}

static void PurePaneTreeNormalizesSizes() {
    PaneTree tree(RootKind::Split);
    NodeId root = tree.Root()->Id();
    float outer = 400;
    NodeId inner = tree.AddSplit(root, Axis::Horizontal, &outer);
    float first = 100;
    float second = 300;
    PanelId one = PurePanel(11);
    PanelId two = PurePanel(12);
    tree.AddTabs(inner, &one, 1, &first);
    tree.AddTabs(inner, &two, 1, &second);
    tree.Normalize();
    utassert(tree.FindNode(inner) == nullptr);
    utassert(tree.Root()->children.len == 2);
    utassertnear(tree.Root()->sizes[0], 100);
    utassertnear(tree.Root()->sizes[1], 300);

    // Across the parent axis the target is wrapped, and keeps its id.
    NodeId oneNode;
    utassert(tree.FindPanelNode(one, &oneNode));
    PanelId three = PurePanel(13);
    utassert(tree.Split(oneNode, three, Placement::Bottom).Changed());
    utassert(tree.FindNode(oneNode) != nullptr);
    utassert(tree.IsNormalized());
}

static void DockLayoutDescribesWithoutBuildingUi() {
    float slot = 300;
    DockLayout* layout =
        DockLayout::HSplit()
            ->Child(DockLayout::Tabs()->Panel(PurePanel(21)), &slot)
            ->Child(DockLayout::Tabs()
                        ->Panel(PurePanel(22))
                        ->Panel(PurePanel(23))
                        ->ActiveIndex(1));
    PaneTree* tree = PaneTree::FromLayout(layout, RootKind::Split);
    utassert(tree && tree->Root()->paneKind == PaneKind::Split);
    utassert(tree->Root()->children.len == 2);
    utassert(tree->Root()->sizeKnown[0]);
    utassertnear(tree->Root()->sizes[0], 300);
    utassert(tree->Root()->children[1]->activeIx == 1);
    Vec<PanelId> panels;
    tree->Panels(&panels);
    utassert(len(panels) == 3);
    VecReset(panels);
    delete tree;
    delete layout;

    // A panel named twice is kept once, and the active index follows the
    // first copy so the described panel stays displayed.
    PanelId alpha = PurePanel(31);
    PanelId beta = PurePanel(32);
    DockLayout* repeated = DockLayout::HSplit()
                               ->Child(DockLayout::Tabs()
                                           ->Panel(alpha)
                                           ->Panel(alpha)
                                           ->Panel(beta)
                                           ->ActiveIndex(2))
                               ->Child(DockLayout::Tabs()->Panel(alpha));
    tree = PaneTree::FromLayout(repeated, RootKind::Split);
    tree->Panels(&panels);
    utassert(len(panels) == 2);
    NodeId betaNode;
    utassert(tree->FindPanelNode(beta, &betaNode));
    utassert(tree->FindNode(betaNode)->activeIx == 1);
    VecReset(panels);
    delete tree;
    delete repeated;
}

static DockPanelDef BuildRegisteredPanel(const PanelBuildContext* context,
                                         Window*, App*, void* data) {
    int* calls = (int*)data;
    (*calls)++;
    DockPanelDef panel;
    panel.title = StrL("restored");
    if (context && context->state) {
        panel.name = context->state->panelName;
    }
    return panel;
}

static void ThePanelRegistryRebuildsPersistedPanels() {
    App app;
    int calls = 0;
    register_panel(&app, StrL("Probe"), BuildRegisteredPanel, &calls);
    Arena* arena = ArenaNew();
    DockAreaState saved;
    int tabs = saved.NewNode(StrL("TabPanel"));
    saved.nodes[tabs].kind = PanelInfoKind::Tabs;
    int leaf = saved.NewNode(StrL("Probe"));
    saved.nodes[leaf].kind = PanelInfoKind::Panel;
    VecAppend(saved.nodes[tabs].children, leaf);
    saved.center = tabs;

    Entity<DockState> state = EntityNewState<DockState>(&app);
    utassert(DockLoad(state.Get(&app), &saved, arena, nullptr, &app, nullptr,
                      state));
    utassert(calls == 1);
    utassert(state.Get(&app)->panels.len == 1);
    utassert(StrEqI(state.Get(&app)->panels[0].title, "restored"));

    EntityDropAll(&app);
    ArenaDelete(arena);
}

static void SourceDockGeometryFacadesAreExact() {
    DockSizing left = DockSizing::New(DockPlacement::Left)
                          .WithAreaWidth(1000)
                          .WithOppositeDockSize(300);
    utassertnear(left.Clamp(900), 600);
    DockSizing bottom = DockSizing::New(DockPlacement::Bottom)
                            .WithAreaBounds({0, 0, 800, 600});
    utassertnear(bottom.SizeFromPointer({400, 400}), 200);
    // A larger center reserve caps a side dock on width and the bottom dock
    // on height. A dock still keeps its own minimum when the area is tighter
    // than that reserve.
    DockSizing reserved = DockSizing::New(DockPlacement::Left)
                              .WithAreaWidth(1000)
                              .WithOppositeDockSize(150)
                              .WithCenterMinSize(400, 250);
    utassertnear(reserved.Clamp(800), 450);
    DockSizing reservedBottom = DockSizing::New(DockPlacement::Bottom)
                                    .WithAreaHeight(600)
                                    .WithCenterMinSize(400, 250);
    utassertnear(reservedBottom.Clamp(500), 350);
    DockSizing tight = DockSizing::New(DockPlacement::Right)
                           .WithAreaWidth(300)
                           .WithCenterMinSize(400, 250);
    utassertnear(tight.Clamp(250), kDockPanelMinSize);
    DockSizing floored = DockSizing::New(DockPlacement::Left)
                             .WithCenterMinSize(-20, -10);
    utassert(floored.centerMinW == 0 && floored.centerMinH == 0);

    Placement placement = Placement::Top;
    utassert(split_placement_at({0, 0, 200, 100}, {10, 50}, &placement));
    utassert(placement == Placement::Left);
    utassert(!split_placement_at({0, 0, 200, 100}, {100, 50}, &placement));
    DropPlaceholderBounds half =
        DropPlaceholderBounds::ForPlacement({120, 80, 400, 300}, &placement);
    // `placement` remains Left after the center query above.
    utassertnear(half.origin.x, 0);
    utassertnear(half.size.w, 200);
    DragPanel drag = DragPanel::New(PurePanel(1), NodeId::FromU64(7));
    utassert(drag.dragSessionId != 0);
}

static El* FindNamedDk(El* root, const char* name) {
    if (!root) {
        return nullptr;
    }
    if (root->id.s && base::StrEqI(root->id, name)) {
        return root;
    }
    for (El* c = root->first; c; c = c->next) {
        if (El* hit = FindNamedDk(c, name)) {
            return hit;
        }
    }
    return nullptr;
}

// Every part of an area is named among the area's own parts -- a handle is
// `split-{node}-{ix}` and not the area's name spelled out again -- so two
// areas on one page need the area's name over them to stay apart. That is
// what stopped the dock moving onto the fold for as long as the handle read
// its own number back out of the window while the frame was being built.
static void TwoAreasHaveTwoSplitHandles() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {};
    cx.app = &app;
    cx.win = win;
    cx.a = arena;

    Entity<DockState> one = EntityNewState<DockState>(&app);
    Entity<DockState> two = EntityNewState<DockState>(&app);
    int a = 0, b = 0;
    Seed(one.Get(&cx), &a, &b);
    Seed(two.Get(&cx), &a, &b);

    El* page = Div(arena);
    El* left = DockArea::New(&cx, StrL("left"), one, nullptr);
    El* right = DockArea::New(&cx, StrL("right"), two, nullptr);
    page->Child(left)->Child(right);
    IdsCollect(page);

    // The scope is off the stack again once an area is built.
    utassert(cx.path == 0);

    // Seed builds the split as node 2, over the two tab groups.
    const char* name = "split-2-0";
    El* hL = FindNamedDk(left, name);
    El* hR = FindNamedDk(right, name);
    utassert(hL && hR);
    if (hL && hR) {
        utassert(hL->clickId != 0 && hR->clickId != 0);
        utassert(hL->clickId != hR->clickId);
    }
    // A handle knows whether it is the one being dragged from its own
    // element state, which is keyed the way `with_element_state` is -- so
    // the same handle in two areas is two states, and neither is the area's.
    Entity<SharedHandleState> hsL, hsR;
    {
        IdScope area(&cx, StrL("left"));
        hsL = ResizeHandleStateFor(&cx, Str(name));
    }
    {
        IdScope area(&cx, StrL("right"));
        hsR = ResizeHandleStateFor(&cx, Str(name));
    }
    utassert(hsL.id != hsR.id);
    utassert(hsL.Get(&cx) && !ResizeHandleStateIsActive(hsL.Get(&cx)->Get()));

    WindowKeyedFree(win);
    ArenaDelete(arena);
    delete win;
    EntityDropAll(&app);
}

// a_dock_is_its_own_width_under_a_renderer_that_draws_no_chrome.
//
// A dock's box is base's, not its renderer's. The extent used to live in the
// themed skin's `dock` hook, so it was reachable only through that one
// renderer, and a null hook hands the content straight back. A dock that
// never states its extent is not a column beside the centre: it takes
// whatever the row gives it and the panes inside shrink to their content.
// Nothing failed, and nothing said why.
static void ADockIsItsOwnWidthUnderARendererThatDrawsNoChrome() {
    App app;
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};

    Entity<DockState> state = EntityNewState<DockState>(&app);
    DockState* s = state.Get(&cx);
    int a = 0, b = 0;
    Seed(s, &a, &b);
    // The right dock holds its own group, at a width of its own.
    int dockNode = DockNewTabs(s);
    DockTabsAdd(s, dockNode, 0);
    s->right.node = dockNode;
    s->right.open = true;
    s->right.SetSize(200);

    // The bare renderer: every hook null, which is the position every
    // renderer that is not the themed skin starts from.
    El* area = DockArea::New(&cx, StrL("area"), state, nullptr);
    const RuntimeStyle& th = RuntimeStyleNow(&app);
    LayoutEl(&win->paint, area, 0, 0, 800, 600, th.fontSize, th.foreground);

    // The right dock has to be its own width, not the area's, and the centre
    // has to be what the docks leave.
    utassertnear(s->right.GetSize(), 200.f);
    El* dock = area->first;
    utassert(dock != nullptr);
    // The area is a row: centre first, then the right dock beside it.
    El* right = area->first;
    while (right && right->next) {
        right = right->next;
    }
    utassert(right != nullptr);
    utassertnear(right->w, 200.f);
    utassertnear(right->h, 600.f);
    utassertnear(area->first->w, 600.f);
    // A group has to fill its slot, or its panel gets no height.
    utassertnear(area->first->h, 600.f);

    WindowKeyedFree(win);
    ArenaDelete(arena);
    delete win;
    EntityDropAll(&app);
}

// dock_size_change_emits_one_layout_event: only an effective size change is
// persisted, so setting a dock to the width it already has neither redraws
// nor announces.
static El* FindDockBoundsElement(El* el, Bounds* bounds) {
    if (el->boundsOut == bounds) return el;
    for (El* child = el->first; child; child = child->next) {
        if (El* found = FindDockBoundsElement(child, bounds)) return found;
    }
    return nullptr;
}

static void RestoredSplitSharesSurviveResizeAndTabChanges() {
    App app;
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    Entity<DockState> state = EntityNewState<DockState>(&app);
    DockState* s = state.Get(&cx);
    int a = 0, b = 0;
    Seed(s, &a, &b);
    s->nodes[s->center].size[0] = 300;
    s->nodes[s->center].size[1] = 100;
    const RuntimeStyle& th = RuntimeStyleNow(&app);
    for (int frame = 0; frame < 4; frame++) {
        s->nodes[a].activeIx = frame % 2;
        float width = frame < 2 ? 800.f : 1200.f;
        El* area = DockArea::New(&cx, StrL("shares"), state, nullptr);
        LayoutEl(&win->paint, area, 0, 0, width, 600, th.fontSize,
                 th.foreground);
        float left = FindDockBoundsElement(area, &s->nodes[a].bounds)->w;
        float right = FindDockBoundsElement(area, &s->nodes[b].bounds)->w;
        utassert(left > 0 && right > 0);
        utassertnear(left / (left + right), .75f);
        utassertnear(s->nodes[s->center].size[0], 300);
    }
    // An unresolved slot takes the leftover without scaling its sibling.
    s->nodes[s->center].size[0] = 0;
    s->nodes[s->center].size[1] = 200;
    for (int frame = 0; frame < 2; frame++) {
        s->nodes[a].activeIx = frame;
        El* area = DockArea::New(&cx, StrL("shares"), state, nullptr);
        LayoutEl(&win->paint, area, 0, 0, 800, 600, th.fontSize, th.foreground);
        utassertnear(FindDockBoundsElement(area, &s->nodes[b].bounds)->w, 200);
    }
    WindowKeyedFree(win);
    ArenaDelete(arena);
    delete win;
    EntityDropAll(&app);
}

static void HiddenDockSplitSavesTheSizesItWillReturnTo() {
    App app;
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    Entity<DockState> source = EntityNewState<DockState>(&app);
    DockState* s = source.Get(&cx);
    int a = 0, b = 0;
    Seed(s, &a, &b);
    s->panels[0].name = StrL("Alpha");
    s->panels[1].name = StrL("Beta");
    s->panels[2].name = StrL("Gamma");
    DockNode& split = s->nodes[s->center];
    split.axis = Axis::Vertical;
    split.size[0] = split.size[1] = 405;
    s->panels[s->nodes[b].panel[0]].visible = false;
    const RuntimeStyle& theme = RuntimeStyleNow(&app);
    El* area = DockArea::New(&cx, StrL("hidden-split"), source, nullptr);
    LayoutEl(&win->paint, area, 0, 0, 300, 810, theme.fontSize,
             theme.foreground);
    utassertnear(FindDockBoundsElement(area, &s->nodes[a].bounds)->h, 810.f);
    utassert(!FindDockBoundsElement(area, &s->nodes[b].bounds));

    DockAreaState saved;
    DockDump(s, &saved);
    StrBuilder json;
    DockAreaStateWrite(&saved, &json);
    Str text = json.TakeStr();
    DockAreaState parsed;
    utassert(DockAreaStateParse(arena, text, &parsed));
    StrFree(text);
    const Vec<float>& sizes = parsed.nodes[parsed.center].sizes;
    utassert(len(sizes) == 2);
    utassertnear(sizes[0], 405.f);
    utassertnear(sizes[1], 405.f);

    Entity<DockState> target = EntityNewState<DockState>(&app);
    DockState* back = target.Get(&cx);
    for (const DockPanelDef& panel : s->panels) DockAddPanelDef(back, panel);
    utassert(DockLoad(back, &parsed, arena));
    int first = back->nodes[back->center].child[0];
    int second = back->nodes[back->center].child[1];
    utassert(!DockNodeVisible(back, second));
    back->panels[back->nodes[second].panel[0]].visible = true;
    area = DockArea::New(&cx, StrL("loaded-split"), target, nullptr);
    LayoutEl(&win->paint, area, 0, 0, 300, 810, theme.fontSize,
             theme.foreground);
    // The base dock's handle takes its own space between the two panels.
    float paneHeight = (810.f - kDockHandleW) * 0.5f;
    utassertnear(FindDockBoundsElement(area, &back->nodes[first].bounds)->h,
                 paneHeight);
    utassertnear(FindDockBoundsElement(area, &back->nodes[second].bounds)->h,
                 paneHeight);
    WindowKeyedFree(win);
    ArenaDelete(arena);
    delete win;
    EntityDropAll(&app);
}

// dock_area.rs: set_split_sizes_restores_a_share_and_reports_it. Sizes of
// [100, 300] on a 50/50 split land as a 25% share and emit exactly one
// LayoutChanged; a mismatched length leaves the split and the count alone.
static void SetSplitSizesRestoresAShareAndReportsIt() {
    App app;
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    Entity<DockState> state = EntityNewState<DockState>(&app);
    DockState* s = state.Get(&cx);
    int a = 0, b = 0;
    Seed(s, &a, &b);
    Entity<DockEventCounter> counter = EntityNewState<DockEventCounter>(&app);
    s->onEvent = ListenTo(counter, &DockEventCounter::OnEvent);
    const RuntimeStyle& th = RuntimeStyleNow(&app);

    const float sizes[] = {100, 300};
    DockSetSplitSizes(s, &cx, s->center, sizes, 2);
    utassert(counter.Get(&app)->layoutChanges == 1);
    El* area = DockArea::New(&cx, StrL("sizes"), state, nullptr);
    LayoutEl(&win->paint, area, 0, 0, 600, 400, th.fontSize, th.foreground);
    float left = FindDockBoundsElement(area, &s->nodes[a].bounds)->w;
    float right = FindDockBoundsElement(area, &s->nodes[b].bounds)->w;
    utassert(left > 0 && right > 0);
    utassert(fabsf(left / (left + right) - .25f) < .01f);

    const float one[] = {10};
    DockSetSplitSizes(s, &cx, s->center, one, 1);
    utassert(counter.Get(&app)->layoutChanges == 1);
    utassertnear(s->nodes[s->center].size[0], 100);
    utassertnear(s->nodes[s->center].size[1], 300);

    WindowKeyedFree(win);
    ArenaDelete(arena);
    delete win;
    EntityDropAll(&app);
}

// tab_panel.rs the_collapse_button_reports_the_toggle.
static void TheCollapseButtonReportsTheToggle() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    Entity<DockState> state = EntityNewState<DockState>(&app);
    DockState* s = state.Get(&cx);
    int a = 0, b = 0;
    Seed(s, &a, &b);
    int dockNode = DockNewTabs(s);
    DockTabsAdd(s, dockNode, 0);
    s->left.node = dockNode;
    s->left.SetSize(200);

    Entity<DockToggleCounter> counter = EntityNewState<DockToggleCounter>(&app);
    s->onUserToggle = ListenTo(counter, &DockToggleCounter::OnToggle);

    DockState::OnToggleSide(s, &cx, nullptr, (int64_t)DockPlacement::Left);
    utassert(!s->left.IsOpen());
    DockToggleCounter* got = counter.Get(&app);
    utassert(got->count == 1);
    utassert(got->placement[0] == DockPlacement::Left && !got->open[0]);

    DockToggleSide(s, &cx, DockPlacement::Left);
    utassert(s->left.IsOpen());
    utassert(counter.Get(&app)->count == 1);

    WindowKeyedFree(win);
    ArenaDelete(arena);
    delete win;
    EntityDropAll(&app);
}

// tab_panel.rs opening_the_bottom_strip_reports_the_toggle.
static void OpeningTheBottomStripReportsTheToggle() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    Entity<DockState> state = EntityNewState<DockState>(&app);
    DockState* s = state.Get(&cx);
    int a = 0, b = 0;
    Seed(s, &a, &b);
    int dockNode = DockNewTabs(s);
    DockTabsAdd(s, dockNode, 0);
    DockTabsAdd(s, dockNode, 1);
    s->bottom.node = dockNode;
    s->bottom.SetOpen(false);

    Entity<DockToggleCounter> counter = EntityNewState<DockToggleCounter>(&app);
    s->onUserToggle = ListenTo(counter, &DockToggleCounter::OnToggle);

    DockState::OnTabClick(s, &cx, nullptr, DockPack(dockNode, 0));
    utassert(s->bottom.IsOpen());
    DockToggleCounter* got = counter.Get(&app);
    utassert(got->count == 1);
    utassert(got->placement[0] == DockPlacement::Bottom && got->open[0]);

    WindowKeyedFree(win);
    ArenaDelete(arena);
    delete win;
    EntityDropAll(&app);
}

// tab_panel.rs a_refused_toggle_is_not_reported.
static void ARefusedToggleIsNotReported() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    Entity<DockState> state = EntityNewState<DockState>(&app);
    DockState* s = state.Get(&cx);
    int a = 0, b = 0;
    Seed(s, &a, &b);
    int dockNode = DockNewTabs(s);
    DockTabsAdd(s, dockNode, 0);
    s->left.node = dockNode;
    DockSetCollapsible(s, DockPlacement::Left, false);

    Entity<DockToggleCounter> counter = EntityNewState<DockToggleCounter>(&app);
    s->onUserToggle = ListenTo(counter, &DockToggleCounter::OnToggle);

    DockState::OnToggleSide(s, &cx, nullptr, (int64_t)DockPlacement::Left);
    utassert(s->left.IsOpen());
    utassert(counter.Get(&app)->count == 0);

    WindowKeyedFree(win);
    ArenaDelete(arena);
    delete win;
    EntityDropAll(&app);
}

// dock.rs dragging_the_bottom_dock_closed_and_open_reports_each_toggle.
static void DraggingTheBottomDockClosedAndOpenReportsEachToggle() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    Entity<DockState> state = EntityNewState<DockState>(&app);
    DockState* s = state.Get(&cx);
    int a = 0, b = 0;
    Seed(s, &a, &b);
    int dockNode = DockNewTabs(s);
    DockTabsAdd(s, dockNode, 0);
    s->bottom.node = dockNode;
    s->bottom.SetSize(200);
    s->bounds = {0, 0, 800, 600};

    Entity<DockToggleCounter> counter = EntityNewState<DockToggleCounter>(&app);
    s->onUserToggle = ListenTo(counter, &DockToggleCounter::OnToggle);

    auto drag = [&](const float* ys, int n) {
        for (int i = 0; i < n; i++) {
            DragMoveEvent move;
            move.drag.kind = kDockResizeDrag;
            move.drag.ix =
                (int)DockPack(kDockSideBase + (int)DockPlacement::Bottom, 0);
            move.event.x = 400.f;
            move.event.y = ys[i];
            DockState::OnResizeDrag(s, &cx, &move);
        }
        DockState::OnResizeEnd(s, &cx, nullptr);
    };

    const float plain[] = {400.5f, 380.f, 350.f};
    drag(plain, 3);
    utassert(counter.Get(&app)->count == 0);
    utassert(s->bottom.IsOpen());

    const float shut[] = {350.5f, 356.f, 580.f, 540.f};
    drag(shut, 4);
    const float reopen[] = {571.5f, 565.f, 520.f};
    drag(reopen, 3);
    DockToggleCounter* got = counter.Get(&app);
    utassert(got->count == 2);
    utassert(got->placement[0] == DockPlacement::Bottom && !got->open[0]);
    utassert(got->placement[1] == DockPlacement::Bottom && got->open[1]);

    WindowKeyedFree(win);
    ArenaDelete(arena);
    delete win;
    EntityDropAll(&app);
}

static void ADockSizeChangeEmitsOneLayoutEvent() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};

    Entity<DockState> state = EntityNewState<DockState>(&app);
    DockState* s = state.Get(&cx);
    int a = 0, b = 0;
    Seed(s, &a, &b);
    int dockNode = DockNewTabs(s);
    DockTabsAdd(s, dockNode, 0);
    s->left.node = dockNode;
    s->left.SetSize(200);

    Entity<DockEventCounter> counter = EntityNewState<DockEventCounter>(&app);
    s->onEvent = ListenTo(counter, &DockEventCounter::OnEvent);

    DockSetDockSize(s, &cx, DockPlacement::Left, 320);
    DockSetDockSize(s, &cx, DockPlacement::Left, 320);
    utassertnear(s->left.GetSize(), 320.f);
    utassert(counter.Get(&app)->layoutChanges == 1);

    // A size the Dock clamps back to where it already was is not a change
    // either: the minimum is what it lands on both times.
    DockSetDockSize(s, &cx, DockPlacement::Left, 1);
    utassertnear(s->left.GetSize(), kDockPanelMinSize);
    utassert(counter.Get(&app)->layoutChanges == 2);
    DockSetDockSize(s, &cx, DockPlacement::Left, 2);
    utassert(counter.Get(&app)->layoutChanges == 2);

    WindowKeyedFree(win);
    ArenaDelete(arena);
    delete win;
    EntityDropAll(&app);
}

// dock.rs a_dock_resize_reports_a_layout_change_only_when_it_changes_one.
static void ADockResizeReportsALayoutChangeOnlyWhenItChangesOne() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    Entity<DockState> state = EntityNewState<DockState>(&app);
    DockState* s = state.Get(&cx);
    int a = 0, b = 0;
    Seed(s, &a, &b);
    int dockNode = DockNewTabs(s);
    DockTabsAdd(s, dockNode, 0);
    s->left.node = dockNode;
    s->left.SetSize(200);
    s->bounds = {0, 0, 800, 600};
    Entity<DockEventCounter> counter = EntityNewState<DockEventCounter>(&app);
    s->onEvent = ListenTo(counter, &DockEventCounter::OnEvent);

    auto drag = [&](const float* xs, int n) {
        for (int i = 0; i < n; i++) {
            DragMoveEvent move;
            move.drag.kind = kDockResizeDrag;
            move.drag.ix =
                (int)DockPack(kDockSideBase + (int)DockPlacement::Left, 0);
            move.event.x = xs[i];
            move.event.y = 300.f;
            DockState::OnResizeDrag(s, &cx, &move);
        }
        DockState::OnResizeEnd(s, &cx, nullptr);
    };
    const float back[] = {240.f, 200.f};
    drag(back, 2);
    utassert(counter.Get(&app)->layoutChanges == 0);
    utassertnear(s->left.GetSize(), 200.f);
    const float onward[] = {240.f};
    drag(onward, 1);
    utassert(counter.Get(&app)->layoutChanges == 1);
    utassertnear(s->left.GetSize(), 240.f);

    WindowKeyedFree(win);
    ArenaDelete(arena);
    delete win;
    EntityDropAll(&app);
}

// dock.rs:
// dragging_the_bottom_handle_below_the_minimum_snaps_to_the_nearer_end. Rust
// drives the skin's handle with simulated mouse events; the drag is base's
// here, so this walks the same pointer positions through it.
static void DraggingTheBottomHandleBelowTheMinimumSnapsToTheNearerEnd() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    Entity<DockState> state = EntityNewState<DockState>(&app);
    DockState* s = state.Get(&cx);
    int a = 0, b = 0;
    Seed(s, &a, &b);
    int dockNode = DockNewTabs(s);
    DockTabsAdd(s, dockNode, 0);
    s->bottom.node = dockNode;
    s->bottom.SetSize(200);
    s->bounds = {0, 0, 800, 600};

    auto drag = [&](const float* ys, int n) {
        s->resizing = true;
        s->resizingSide = DockPlacement::Bottom;
        for (int i = 0; i < n; i++) {
            DockResizeSide(s, &cx, DockPlacement::Bottom, 400.f, ys[i]);
        }
        DockState::OnResizeEnd(s, &cx, nullptr);
    };

    // From the 200px dock's handle, through the closed strip and back,
    // released 60px tall: nearer the strip than the minimum, so it closes.
    const float shut[] = {406.f, 580.f, 540.f};
    s->resizing = true;
    s->resizingSide = DockPlacement::Bottom;
    DockResizeSide(s, &cx, DockPlacement::Bottom, 400.f, 406.f);
    utassert(s->bottom.IsOpen() && s->bottom.LiveSize() < 0);
    DockResizeSide(s, &cx, DockPlacement::Bottom, 400.f, 580.f);
    // Below the strip it is still open, drawn at the strip. Release is
    // what closes it.
    utassert(s->bottom.IsOpen());
    utassertnear(s->bottom.LiveSize(), kClosedBottomStrip);
    drag(shut, 3);
    utassert(!s->bottom.IsOpen() && s->bottom.LiveSize() < 0);

    // From the closed strip's handle, released 80px tall: nearer the
    // minimum, so it opens at the minimum.
    const float open[] = {565.f, 520.f};
    drag(open, 2);
    utassert(s->bottom.IsOpen());
    utassertnear(s->bottom.GetSize(), kDockPanelMinSize);
    utassert(s->bottom.LiveSize() < 0);

    WindowKeyedFree(win);
    ArenaDelete(arena);
    delete win;
    EntityDropAll(&app);
}

struct CollapsedDockView {
    Entity<DockState> state;

    static El* Render(CollapsedDockView* self, Ctx* cx) {
        return component::DockArea::New(cx, StrL("area"), self->state)
            ->IntoEl();
    }
};

// crates/component/src/dock/tab_panel.rs:
// selecting_a_tab_reveals_it_in_a_right_to_left_strip.
static void SelectingATabRevealsItInARightToLeftStrip(bool collapsed) {
    App* app = TestAppNew();
    component::Init(app);
    LayoutDirectionSetGlobal(app, LayoutDirection::Rtl);
    auto entity = EntityNew<CollapsedDockView>(app);
    auto state = EntityNewState<DockState>(app);
    entity.Get(app)->state = state;
    DockState* dock = state.Get(app);
    int group = DockNewTabs(dock);
    dock->center = group;
    for (int i = 0; i < 8; i++) {
        DockPanelDef panel;
        panel.title = StrL("A document tab");
        DockTabsAdd(dock, group, DockAddPanelDef(dock, panel));
    }
    if (collapsed) {
        dock->center = DockNewTabs(dock);
        DockPanelDef panel;
        panel.title = StrL("Center");
        DockTabsAdd(dock, dock->center, DockAddPanelDef(dock, panel));
        dock->bottom.node = group;
        dock->bottom.open = false;
    }
    // Begin with another selection so revealing the first tab must scroll.
    dock->nodes[group].activeIx = 1;
    Window* win = TestWindowOpen(app, entity, 300, 300);
    Ctx cx = {app, win, win->frameArena, state.id};
    auto select = [&](int index) {
        DockSelectPanel(dock, &cx, dock->panels[index].id);
        TestDraw(win);
        TestDraw(win);
        const DockNode& tabs = dock->nodes[group];
        utassert(tabs.activeIx == index && tabs.activeTabBoundsIx == index);
        utassert(tabs.tabStripBounds.w > 0 && tabs.activeTabBounds.w > 0);
        utassert(tabs.activeTabBounds.x >= tabs.tabStripBounds.x);
        utassert(tabs.activeTabBounds.Right() <= tabs.tabStripBounds.Right());
    };
    select(0);
    utassert(dock->nodes[group].tabScrollX > 0);
    select(7);
    if (collapsed) utassert(!dock->bottom.IsOpen());
    TestAppFree(app);
}

static El* FindDockEl(El* e, const char* id) {
    if (!e) return nullptr;
    if (e->id.s && base::StrEq(e->id, Str(id))) return e;
    for (El* c = e->first; c; c = c->next) {
        if (El* hit = FindDockEl(c, id)) return hit;
    }
    return nullptr;
}

static El* FindLastDockEl(El* e, const char* id) {
    El* hit = nullptr;
    if (!e) return nullptr;
    if (e->id.s && base::StrEq(e->id, Str(id))) hit = e;
    for (El* c = e->first; c; c = c->next) {
        if (El* later = FindLastDockEl(c, id)) hit = later;
    }
    return hit;
}

// TabBar::menu_when_overflowing in the dock: the menu button is there only
// while the group's tabs do not fit, and its rows select the panel.
static void TheTabMenuButtonShowsWhenDockTabsOverflow() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<CollapsedDockView>(app);
    auto state = EntityNewState<DockState>(app);
    entity.Get(app)->state = state;
    DockState* dock = state.Get(app);
    int group = DockNewTabs(dock);
    dock->center = group;
    for (int i = 0; i < 8; i++) {
        DockPanelDef panel;
        panel.title = StrL("A document tab");
        DockTabsAdd(dock, group, DockAddPanelDef(dock, panel));
    }
    dock->nodes[group].activeIx = 5;
    Window* win = TestWindowOpen(app, entity, 2000, 300);
    auto button = [&]() {
        for (int i = 0; i < 3; i++) TestDraw(win);
        El* root = EntityRender(app, win, win->frameArena, win->root);
        const RuntimeStyle& th = RuntimeStyleNow(app);
        LayoutEl(&win->paint, root, 0, 0, win->paint.viewW, win->paint.viewH,
                 th.fontSize, th.foreground);
        return FindDockEl(root, "tab-bar-menu");
    };
    utassert(!button());
    TestSimulateResize(win, 300, 300);
    El* btn = button();
    utassert(btn);
    if (btn) {
        TestSimulateClick(win, {btn->x + btn->w / 2, btn->y + btn->h / 2});
        // The menu opens on the checked row, the active tab's.
        TestSimulateKeystrokes(win, "home");
        TestDispatchAction(win, action::Confirm());
    }
    utassert(dock->nodes[group].activeIx == 0);
    TestAppFree(app);
}

static El* DockLaidOut(App* app, Window* win) {
    for (int i = 0; i < 3; i++) TestDraw(win);
    El* root = EntityRender(app, win, win->frameArena, win->root);
    const RuntimeStyle& th = RuntimeStyleNow(app);
    LayoutEl(&win->paint, root, 0, 0, win->paint.viewW, win->paint.viewH,
             th.fontSize, th.foreground);
    return root;
}

static El* OverflowTitleEl(Ctx* cx, void*) {
    return Div(cx->a)
        ->Id(StrL("title-element"))
        ->Child(TextEl(cx->a, StrL("A title")));
}

// tab_panel.rs: the_overflow_menu_shows_the_tab_titles.
static void TheOverflowMenuShowsTheTabTitles() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<CollapsedDockView>(app);
    auto state = EntityNewState<DockState>(app);
    entity.Get(app)->state = state;
    DockState* dock = state.Get(app);
    int group = DockNewTabs(dock);
    dock->center = group;
    DockPanelDef named;
    named.tabName = StrL("A tab name");
    named.title = StrL("A tab name");
    DockTabsAdd(dock, group, DockAddPanelDef(dock, named));
    for (int i = 0; i < 5; i++) {
        DockPanelDef titled;
        titled.titleEl = OverflowTitleEl;
        titled.name = StrL("TitledProbe");
        DockTabsAdd(dock, group, DockAddPanelDef(dock, titled));
    }
    Window* win = TestWindowOpen(app, entity, 240, 400);
    El* root = DockLaidOut(app, win);
    El* button = FindDockEl(root, "tab-bar-menu");
    utassert(button);
    if (button) {
        TestSimulateClick(
            win, {button->x + button->w / 2, button->y + button->h / 2});
        TestDraw(win);
        const AccessibilityNode* row = nullptr;
        for (const AccessibilityNode& node : win->accessibility) {
            if (node.info.role == AccessibilityRole::MenuItem &&
                StrEq(node.info.label, StrL("A tab name"))) {
                row = &node;
                break;
            }
        }
        utassert(row);
        root = DockLaidOut(app, win);
        El* title = FindLastDockEl(root, "title-element");
        button = FindDockEl(root, "tab-bar-menu");
        utassert(title && button && title->y > button->y + button->h);
    }
    TestAppFree(app);
}

static float DockPreviewWidth(Str title) {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<CollapsedDockView>(app);
    auto state = EntityNewState<DockState>(app);
    entity.Get(app)->state = state;
    DockState* dock = state.Get(app);
    int group = DockNewTabs(dock);
    dock->center = group;
    DockPanelDef wide;
    wide.title = title;
    DockTabsAdd(dock, group, DockAddPanelDef(dock, wide));
    DockPanelDef other;
    other.title = StrL("Other");
    DockTabsAdd(dock, group, DockAddPanelDef(dock, other));
    Window* win = TestWindowOpen(app, entity, 1200, 600);
    TestRunUntilParked(app);
    TestDraw(win);
    Point from = {20, 15};
    Point to = {200, 200};
    TestSimulateMouseDown(win, from);
    TestSimulateMouseMove(win, to, true);
    TestDraw(win);
    El* root = DockLaidOut(app, win);
    El* preview = FindDockEl(root, "dock-drag-preview");
    float w = preview ? preview->w : 0;
    TestSimulateMouseUp(win, from);
    TestAppFree(app);
    return w;
}

// tab_panel.rs: the_drag_preview_fits_its_title.
static void TheDragPreviewFitsItsTitle() {
    float shortW = DockPreviewWidth(StrL("Todo"));
    float longW = DockPreviewWidth(StrL("Quarterly budget overview"));
    float endlessW = DockPreviewWidth(
        StrL("A title that is far longer than any drag preview should ever be "
             "allowed to grow"));
    utassert(shortW > 0 && shortW < longW);
    utassert(longW < endlessW);
    utassertnear(endlessW, 256.f);
}

struct DragPreviewHost {
    DockPanelDef panel;
    Size drawn = {};

    static void Record(PaintCtx*, El* e, void* user) {
        DragPreviewHost* self = (DragPreviewHost*)user;
        if (self && e) {
            self->drawn = {e->w, e->h};
        }
    }

    static El* Render(DragPreviewHost* self, Ctx* cx) {
        El* preview = component::DragPanelPreview::New(cx, &self->panel)
                          ->IntoEl();
        preview->prePaint = Record;
        preview->customUser = self;
        return Div(cx->a)->FlexRow()->ItemsStart()->Child(preview);
    }
};

// tab_panel.rs: the_drag_preview_reports_its_drawn_size.
static void TheDragPreviewReportsItsDrawnSize() {
    App* app = TestAppNew();
    component::Init(app);
    auto host = EntityNew<DragPreviewHost>(app);
    host.Get(app)->panel.title = StrL("Quarterly budget overview");
    Window* win = TestWindowOpen(app, host, 1200, 600);
    TestDraw(win);
    El* root = EntityRender(app, win, win->frameArena, win->root);
    const RuntimeStyle& th = RuntimeStyleNow(app);
    LayoutEl(&win->paint, root, 0, 0, win->paint.viewW, win->paint.viewH,
             th.fontSize, th.foreground);
    El* preview = FindDockEl(root, "dock-drag-preview");
    utassert(preview);
    if (preview) {
        utassertnear(host.Get(app)->drawn.w, preview->w);
        utassertnear(host.Get(app)->drawn.h, preview->h);
    }
    TestAppFree(app);
}

// tab_panel.rs:
// selecting_a_wide_tab_in_a_right_to_left_strip_shows_its_start_edge.
static void SelectingAWideTabInARightToLeftStripShowsItsStartEdge() {
    App* app = TestAppNew();
    component::Init(app);
    LayoutDirectionSetGlobal(app, LayoutDirection::Rtl);
    auto entity = EntityNew<CollapsedDockView>(app);
    auto state = EntityNewState<DockState>(app);
    entity.Get(app)->state = state;
    DockState* dock = state.Get(app);
    int group = DockNewTabs(dock);
    dock->center = group;
    DockPanelDef panel;
    panel.title = StrL("Short");
    DockTabsAdd(dock, group, DockAddPanelDef(dock, panel));
    panel.title =
        StrL("A dock tab title that is much wider than the whole strip");
    int wide = DockAddPanelDef(dock, panel);
    DockTabsAdd(dock, group, wide);
    Window* win = TestWindowOpen(app, entity, 300, 300);
    TestDraw(win);
    Ctx cx = {app, win, win->frameArena, state.id};
    DockSelectPanel(dock, &cx, dock->panels[wide].id);
    TestRunUntilParked(app);
    TestDraw(win);
    TestDraw(win);
    const DockNode& tabs = dock->nodes[group];
    // The start edge of a right-to-left tab is its right edge, and that is
    // the strip's right edge once the reveal has placed it.
    utassert(tabs.activeTabBounds.w > tabs.tabStripBounds.w);
    // Bounds are on device pixels in Rust, which is what it compares.
    utassertnear(SnapToDevice(tabs.activeTabBounds.Right(), 1),
                 SnapToDevice(tabs.tabStripBounds.Right(), 1));
    TestAppFree(app);
}

// tab_panel.rs:
// a_wide_active_tab_is_revealed_from_its_start_edge_on_the_first_layout.
static void AWideActiveTabIsRevealedFromItsStartEdgeOnTheFirstLayout() {
    App* app = TestAppNew();
    component::Init(app);
    LayoutDirectionSetGlobal(app, LayoutDirection::Rtl);
    auto entity = EntityNew<CollapsedDockView>(app);
    auto state = EntityNewState<DockState>(app);
    entity.Get(app)->state = state;
    DockState* dock = state.Get(app);
    int group = DockNewTabs(dock);
    dock->center = group;
    DockPanelDef panel;
    panel.title = StrL("Short");
    DockTabsAdd(dock, group, DockAddPanelDef(dock, panel));
    panel.title =
        StrL("A dock tab title that is much wider than the whole strip");
    DockTabsAdd(dock, group, DockAddPanelDef(dock, panel));
    dock->nodes[group].activeIx = 1;
    dock->nodes[group].pendingScrollIx = 1;
    Window* win = TestWindowOpen(app, entity, 300, 300);
    TestDraw(win);
    TestDraw(win);
    const DockNode& tabs = dock->nodes[group];
    utassert(tabs.activeTabBounds.w > tabs.tabStripBounds.w);
    // Bounds are on device pixels in Rust, which is what it compares.
    utassertnear(SnapToDevice(tabs.activeTabBounds.Right(), 1),
                 SnapToDevice(tabs.tabStripBounds.Right(), 1));
    TestAppFree(app);
}

// crates/component/src/dock/tab_panel.rs:
// a_tab_dropped_on_a_one_panel_title_row_joins_that_group.
static void ATabDroppedOnAOnePanelTitleRowJoinsThatGroup() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<CollapsedDockView>(app);
    auto state = EntityNewState<DockState>(app);
    view.Get(app)->state = state;
    DockState* dock = state.Get(app);
    DockPanelDef panel;
    panel.title = StrL("Left");
    int left = DockAddPanelDef(dock, panel);
    panel.title = StrL("Right");
    int right = DockAddPanelDef(dock, panel);
    int leftGroup = DockNewTabs(dock);
    int rightGroup = DockNewTabs(dock);
    DockTabsAdd(dock, leftGroup, left);
    DockTabsAdd(dock, rightGroup, right);
    dock->center = DockNewSplit(dock, Axis::Horizontal);
    DockSplitAdd(dock, dock->center, leftGroup, 400);
    DockSplitAdd(dock, dock->center, rightGroup, 400);

    Window* win = TestWindowOpen(app, view, 800, 600, 1);
    TestRunUntilParked(app);
    TestDraw(win);
    utassert(DockNodeOfPanel(dock, left) != DockNodeOfPanel(dock, right));

    Point from = {40, 15};
    Point to = {460, 15};
    const HitRect* row = HitTestDrop(&win->paint, to.x, to.y, kDockPanelDrag);
    utassert(row && row->id != 0);
    int titleId = row->id;
    utassertnear(row->bounds.y, 0.f);
    utassertnear(row->bounds.h, 30.f);
    utassert(DockDropAt(dock->nodes[rightGroup].bounds, to.x, to.y) !=
             DockDrop::Center);

    TestSimulateMouseDown(win, from);
    TestSimulateMouseMove(win, {60, 15}, true);
    TestSimulateMouseMove(win, to, true);
    utassert(win->dragOverId == titleId);
    utassert(dock->dropNode == -1);
    TestSimulateMouseUp(win, to);
    TestRunUntilParked(app);

    utassert(DockNodeOfPanel(dock, left) == rightGroup);
    utassert(DockNodeOfPanel(dock, right) == rightGroup);
    const DockNode& merged = dock->nodes[rightGroup];
    utassert(len(merged.panel) == 2 && merged.panel[0] == right &&
             merged.panel[1] == left && merged.activeIx == 1);
    TestAppFree(app);
}

struct HostDockDragView {
    Entity<DockState> dock;
    int payload = 7;
    AnyDrag item;
    DockEvent lastDrop;
    int drops = 0;
    int layoutChanges = 0;

    static El* Render(HostDockDragView* self, Ctx* cx) {
        El* area = component::DockArea::New(cx, StrL("area"), self->dock)
                       ->IntoEl();
        El* source = Div(cx->a)->Absolute()->Left(20)->Top(100)->W(100)->H(60);
        DockBindItemDrag(source->PathClick(StrL("item")), &self->item);
        return Div(cx->a)->SizeFull()->Child(area)->Child(source);
    }

    static void OnDockEvent(HostDockDragView* self, Ctx*, const DockEvent* ev) {
        if (ev->kind == DockEventKind::DragDrop) {
            self->drops++;
            self->lastDrop = *ev;
        } else {
            self->layoutChanges++;
        }
    }
};

// The same title target accepts TabGroupContext::drop_item with no split.
static void HostDragReportsTheTitleGroup() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<HostDockDragView>(app);
    HostDockDragView* view = entity.Get(app);
    view->item = {&view->payload, 59};
    view->dock = EntityNewState<DockState>(app);
    DockState* dock = view->dock.Get(app);
    dock->onEvent = ListenTo(entity, &HostDockDragView::OnDockEvent);
    DockPanelDef panel;
    panel.title = StrL("Left");
    int left = DockAddPanelDef(dock, panel);
    panel.title = StrL("Right");
    int right = DockAddPanelDef(dock, panel);
    int leftGroup = DockNewTabs(dock);
    int rightGroup = DockNewTabs(dock);
    DockTabsAdd(dock, leftGroup, left);
    DockTabsAdd(dock, rightGroup, right);
    dock->center = DockNewSplit(dock, Axis::Horizontal);
    DockSplitAdd(dock, dock->center, leftGroup, 400);
    DockSplitAdd(dock, dock->center, rightGroup, 400);

    Window* win = TestWindowOpen(app, entity, 800, 600, 1);
    TestDraw(win);
    Point to = {460, 15};
    const HitRect* row = HitTestDrop(&win->paint, to.x, to.y, kDockPanelDrag);
    utassert(row && row->id != 0);
    int titleId = row->id;
    TestSimulateMouseDown(win, {40, 120});
    TestSimulateMouseMove(win, {65, 120}, true);
    TestSimulateMouseMove(win, to, true);
    utassert(win->dragOverId == titleId);
    TestSimulateMouseUp(win, to);
    TestRunUntilParked(app);

    utassert(view->drops == 1 && view->layoutChanges == 0);
    utassert(view->lastDrop.item.value == &view->payload);
    utassert(view->lastDrop.item.type == 59);
    const DropTargetValue& target = view->lastDrop.target;
    utassert(target.kind == DropTarget::Group);
    utassert(DockGroupIndex(dock, target.node) == rightGroup);
    utassert(!target.hasPlacement);
    utassert(DockNodeOfPanel(dock, left) == leftGroup);
    utassert(DockNodeOfPanel(dock, right) == rightGroup);
    TestAppFree(app);
}

// crates/component/src/dock/tab_panel.rs:
// a_tab_dropped_on_the_empty_part_of_a_tab_strip_joins_that_group.
static void ATabDroppedOnTheEmptyPartOfATabStripJoinsThatGroup() {
    for (bool rtl : {false, true}) {
        App* app = TestAppNew();
        component::Init(app);
        if (rtl) LayoutDirectionSetGlobal(app, LayoutDirection::Rtl);
        auto view = EntityNew<CollapsedDockView>(app);
        auto state = EntityNewState<DockState>(app);
        view.Get(app)->state = state;
        DockState* dock = state.Get(app);
        int left = 0, right = 0;
        Seed(dock, &left, &right);

        FocusHandle focus = FocusHandleNew(app);
        dock->panels[1].focus = focus;
        dock->panels[1]
            .render = [](Ctx* cx, void*) { return Div(cx->a)->SizeFull(); };
        dock->nodes[left].activeIx = 1;
        if (rtl) {
            // The reversed tabs still overflow in the positive scroll
            // direction. The empty space enters and leaves the same clip.
            Str longTab =
                StrL("A long tab title that keeps the Dock strip scrollable");
            dock->panels[0].title = longTab;
            dock->panels[1].title = longTab;
        }

        Window* win = TestWindowOpen(app, view, 800, 600, 1);
        TestRunUntilParked(app);
        TestDraw(win);
        FocusHandleFocus(win, focus);
        utassert(DockNodeOfPanel(dock, 0) != DockNodeOfPanel(dock, 2));
        Bounds strip = dock->tabGeom[left].strip;
        Point from = {440, 15};
        Point to = {300, 15};
        if (rtl) {
            utassert(dock->tabGeom[left].contentW > strip.w);
            from.x = dock->nodes[right].bounds.CenterX();
            to.x = strip.x + 20;
        }
        const HitRect* rest =
            HitTestDrop(&win->paint, to.x, to.y, kDockPanelDrag);
        utassert(rest && rest->id != 0);
        int restId = rest->id;
        utassertnear(rest->bounds.y, strip.y);
        utassertnear(rest->bounds.h, strip.h);
        if (rtl) {
            TestSimulateScrollWheel(win, to, {-10000, 0});
            TestDraw(win);
            utassert(dock->tabGeom[left].scrollX > 0);
            utassert(dock->nodes[left].tabBarMergeBounds.w == 0.f);
            const HitRect* overTab =
                HitTestDrop(&win->paint, to.x, to.y, kDockPanelDrag);
            utassert(overTab && overTab->id != restId);
            TestSimulateScrollWheel(win, to, {10000, 0});
            TestDraw(win);
            utassertnear(dock->tabGeom[left].scrollX, 0.f);
        }

        if (!rtl) {
            // Reorder while the group is still in the split. Dropping the
            // last panel from the neighbor will turn it into the root group.
            Bounds firstTab = dock->tabGeom[left].tabs[0];
            Point first = {firstTab.CenterX(), firstTab.CenterY()};
            TestSimulateMouseDown(win, first);
            TestSimulateMouseMove(win, to, true);
            utassert(win->dragOverId == restId && dock->dropNode == -1);
            TestSimulateMouseUp(win, to);
            TestRunUntilParked(app);
            const DockNode& reordered = dock->nodes[left];
            utassert(reordered.panel[1] == 0 &&
                     reordered.panel[reordered.activeIx] == 0);
            FocusHandleFocus(win, focus);
        }

        TestSimulateMouseDown(win, from);
        TestSimulateMouseMove(win, {from.x - 20, from.y}, true);
        TestSimulateMouseMove(win, to, true);
        utassert(win->dragOverId == restId);
        TestSimulateMouseUp(win, to);
        TestRunUntilParked(app);

        utassert(DockNodeOfPanel(dock, 2) == left);
        const DockNode& merged = dock->nodes[left];
        utassert(len(merged.panel) == 3 && merged.panel[2] == 2);
        utassert(merged.panel[merged.activeIx] == 2);

        TestAppFree(app);
    }
}

// dock.rs: a_closed_bottom_dock_takes_no_space_without_its_tab_bar.
static void AClosedBottomDockTakesNoSpaceWithoutItsTabBar() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<CollapsedDockView>(app);
    auto state = EntityNewState<DockState>(app);
    view.Get(app)->state = state;
    DockState* dock = state.Get(app);
    int a = 0, b = 0;
    Seed(dock, &a, &b);
    dock->bottom.node = DockNewTabs(dock);
    DockTabsAdd(dock, dock->bottom.node, 0);
    dock->bottom.open = false;
    Window* win = TestWindowOpen(app, view, 800, 600, 1);
    float withStrip = dock->nodes[a].bounds.h;
    component::DockSkin skin = component::DockSkin::New(state);
    utassert(skin.IsCollapsedTabBarVisible(app));
    skin.SetCollapsedTabBarVisible(app, win, false);
    utassert(!skin.IsCollapsedTabBarVisible(app));
    TestDraw(win);
    utassertnear(dock->nodes[a].bounds.h - withStrip, kClosedBottomStrip);

    // A release at 60px now snaps open instead of closed.
    Arena* arena = ArenaNew();
    Ctx cx = {app, win, arena, {}};
    DockResizeSide(dock, &cx, DockPlacement::Bottom, 400, 540);
    DockEndSideResize(dock, &cx, DockPlacement::Bottom);
    utassert(dock->bottom.IsOpen());
    utassertnear(dock->bottom.GetSize(), kDockPanelMinSize);
    ArenaDelete(arena);
    TestAppFree(app);
}

// dock.rs: dragging_a_zero_strip_bottom_dock_to_the_bottom_recovers.
static void DraggingAZeroStripBottomDockToTheBottomRecovers() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<CollapsedDockView>(app);
    auto state = EntityNewState<DockState>(app);
    entity.Get(app)->state = state;
    DockState* dock = state.Get(app);
    int a = 0, b = 0;
    Seed(dock, &a, &b);
    DockPanelDef panel;
    panel.title = StrL("Bottom");
    dock->bottom.node = DockNewTabs(dock);
    DockTabsAdd(dock, dock->bottom.node, DockAddPanelDef(dock, panel));
    dock->bottom.SetSize(200);
    Window* win = TestWindowOpen(app, entity, 800, 600);
    component::DockSkin::New(state).SetCollapsedTabBarVisible(app, win, false);
    TestDraw(win);
    float openCenterHeight = dock->nodes[a].bounds.h;

    auto move = [&](float y) {
        TestSimulateMouseMove(win, {400, y}, true);
        TestDraw(win);
    };
    TestSimulateMouseDown(win, {400, 400.5f});
    move(406);
    move(600);
    utassert(dock->bottom.IsOpen());
    utassert(dock->bottom.LiveSize() == 0.f);
    move(450);
    TestSimulateMouseUp(win, {400, 450});
    TestDraw(win);
    utassert(dock->bottom.IsOpen());
    utassertnear(dock->bottom.GetSize(), 150.f);

    TestSimulateMouseDown(win, {400, 450.5f});
    move(456);
    // The local drag dispatcher can apply the threshold-crossing move.
    float savedHeight = dock->bottom.GetSize();
    move(600);
    TestSimulateMouseUp(win, {400, 600});
    TestDraw(win);
    utassert(!dock->bottom.IsOpen());
    utassert(dock->bottom.LiveSize() < 0.f);
    utassert(dock->nodes[a].bounds.h > openCenterHeight);

    Ctx cx = {app, win, win->frameArena, state.id};
    DockToggleSide(dock, &cx, DockPlacement::Bottom);
    TestDraw(win);
    utassert(dock->bottom.IsOpen());
    utassertnear(dock->bottom.GetSize(), savedHeight);
    utassert(dock->nodes[a].bounds.h < 600.f);
    TestAppFree(app);
}

// dock.rs dragging_the_left_handle_resizes_only_the_left_dock, and the edge
// every dock resizes from: resize_handle(..).inside(edge) with the
// indicator appearance. Every dock's handle once shared one element id, so
// a press on the left handle let the right one claim the drag; one id per
// placement keeps their states and their payloads apart. The handle hugs
// the dock's inner edge, its hairline the dock's outermost pixel, and a
// shut bottom dock keeps its handle on top of the strip it shrank to.
static void DraggingTheLeftHandleResizesOnlyTheLeftDock() {
    App app;
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    Entity<DockState> state = EntityNewState<DockState>(&app);
    DockState* s = state.Get(&cx);
    int a = 0, b = 0;
    Seed(s, &a, &b);
    DockSide* sides[3] = {&s->left, &s->right, &s->bottom};
    for (DockSide* side : sides) {
        int node = DockNewTabs(s);
        DockTabsAdd(s, node, 0);
        side->node = node;
        side->open = true;
        side->SetSize(200);
    }
    s->bottom.open = false;
    s->bounds = {0, 0, 800, 600};

    component::DockSkin skin = component::DockSkin::New(state);
    El* area = DockArea::New(&cx, StrL("area"), state, skin.Renderer());
    IdsCollect(area);
    const RuntimeStyle& th = RuntimeStyleNow(&app);
    LayoutEl(&win->paint, area, 0, 0, 800, 600, th.fontSize, th.foreground);

    El* left = FindNamedDk(area, "resize-handle-left");
    El* right = FindNamedDk(area, "resize-handle-right");
    El* bottom = FindNamedDk(area, "resize-handle-bottom");
    utassert(left && right && bottom);
    if (!left || !right || !bottom) {
        return;
    }
    utassert(left->clickId != right->clickId);
    utassert(left->drag.ix != right->drag.ix);
    utassert(base::StrEq(left->drag.kind, kDockResizeDrag));
    utassert(left->style.absolute);
    utassert(left->cursor == CursorKind::ColResize);
    utassert(bottom->cursor == CursorKind::RowResize);
    // The left dock spans [0, 200): its hairline is x in [199, 200). The
    // right one spans [600, 800) and hugs its leading edge.
    utassert(left->first && right->first && bottom->first);
    utassertnear(left->first->x, 199.f);
    utassertnear(left->first->w, 1.f);
    utassertnear(left->x + left->w, 200.f);
    utassertnear(right->first->x, 600.f);
    utassertnear(right->x, 600.f);
    // The shut bottom dock is its 29px strip, and its handle is on top of it.
    utassertnear(bottom->first->y, 600.f - kClosedBottomStrip);
    utassertnear(bottom->first->h, 1.f);

    // Past the drag threshold, then the move the claimed dock resizes to,
    // then the release.
    const float xs[2] = {204.f, 240.f};
    for (float x : xs) {
        DragMoveEvent move;
        move.drag = left->drag;
        move.event.x = x;
        move.event.y = 300.f;
        ListenerCall(&app, win, left->onDragMove, &move);
    }
    MouseUpEvent up;
    up.x = 240.f;
    up.y = 300.f;
    ListenerCall(&app, win, left->onMouseUpOut, &up);
    utassert(!s->resizing);
    utassertnear(s->right.GetSize(), 200.f);
    utassertnear(s->left.GetSize(), 240.f);

    WindowKeyedFree(win);
    ArenaDelete(arena);
    delete win;
    EntityDropAll(&app);
}

static void SelectingAPanelByIdentityDoesNotMoveIt() {
    App app;
    Window win;
    win.app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, &win, arena, {}};
    DockState s;
    int a = 0, b = 0;
    Seed(&s, &a, &b);
    PanelId second = s.panels[1].id;
    PanelId unknown = PanelId::FromU64(0xffff);

    utassert(s.nodes[a].activeIx == 0);
    DockSelectPanel(&s, &cx, second);
    utassert(s.nodes[a].activeIx == 1);
    utassert(len(s.nodes[a].panel) == 2);
    utassert(s.nodes[a].panel[0] == 0 && s.nodes[a].panel[1] == 1);
    DockSelectPanel(&s, &cx, unknown);
    utassert(s.nodes[a].activeIx == 1);

    ArenaDelete(arena);
}

// dock_area.rs a_move_of_an_unowned_panel_is_ignored: a panel this area does
// not own is not moved. Rust names it by a PanelId from nowhere; here a panel
// index out of range is the same question, and a drop whose drag came from
// another area -- the nested-dock case the check is for -- is the one that
// used to move one of this area's panels by that area's index.
static void AMoveOfAnUnownedPanelIsIgnored() {
    App app;
    Window win;
    win.app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, &win, arena, {}};
    DockState s;
    DockState other;
    int a = 0, b = 0;
    Seed(&s, &a, &b);
    Seed(&other, &a, &b);

    utassert(!DockMovePanelTo(&s, 9999999, a, DockDrop::Center));
    utassert(len(s.nodes[a].panel) == 2 && len(s.nodes[b].panel) == 1);

    DropEvent drop;
    drop.drag.kind = kDockPanelDrag;
    drop.drag.ix = 1;
    drop.drag.data = &other;
    drop.el = s.nodes[b].bounds;
    drop.x = 450;
    drop.y = 200;
    DockState::OnDropPanel(&s, &cx, &drop, b);
    DockState::OnDropTab(&s, &cx, &drop, DockPack(b, 0));
    DockState::OnDropTabBar(&s, &cx, &drop, b);
    utassert(len(s.nodes[a].panel) == 2 && len(s.nodes[b].panel) == 1);

    // The same drop from this area's own tab moves it.
    drop.drag.data = &s;
    DockState::OnDropPanel(&s, &cx, &drop, b);
    utassert(len(s.nodes[a].panel) == 1 && len(s.nodes[b].panel) == 2);
    ArenaDelete(arena);
}

// tab_panel.rs close-button tests, through the themed skin's tab bar:
// a_closable_panel_gets_a_close_button,
// a_non_closable_panel_gets_no_close_button, close_buttons_are_off_by_default,
// close_button_visibility_updates_after_the_skin_setting_changes,
// clicking_a_close_button_removes_only_that_tab and
// a_collapsed_group_draws_no_close_button.
static El* DockCloseButton(Ctx* cx, const DockRenderer* r,
                           const DockTabGroup* g, int ix) {
    El* bar = r->tabBar(cx, r->data, g);
    IdsCollect(bar);
    char name[32];
    snprintf(name, sizeof(name), "close-%d-%d", g->node, ix);
    return FindNamedDk(bar, name);
}

static void TabCloseButtonsFollowTheSkinAndThePanel() {
    App app;
    Window win;
    win.app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, &win, arena, {}};
    Entity<DockState> state = EntityNewState<DockState>(&app);
    DockState* s = state.Get(&app);
    int a = 0, b = 0;
    Seed(s, &a, &b);
    // Panel 1, in group a at tab 1, is the one under test; panel 0 at tab 0
    // is a non-closable filler that never draws one.
    s->panels[0].closable = false;

    component::DockSkin skin = component::DockSkin::New(state);
    const DockRenderer* r = skin.Renderer();
    DockTabGroup g;
    g.cx = &cx;
    g.state = state;
    g.node = a;

    // Off by default.
    utassert(!skin.IsCloseButtonVisible(&app));
    utassert(DockCloseButton(&cx, r, &g, 1) == nullptr);
    utassert(DockGroupIsPanelClosable(&g, 1));
    utassert(!DockGroupIsPanelClosable(&g, 0));

    // Visibility follows the skin setting both ways.
    bool expected[3] = {true, false, true};
    for (bool visible : expected) {
        skin.SetCloseButtonVisible(&app, nullptr, visible);
        utassert(skin.IsCloseButtonVisible(&app) == visible);
        utassert((DockCloseButton(&cx, r, &g, 1) != nullptr) == visible);
        // A non-closable panel's tab never draws one.
        utassert(DockCloseButton(&cx, r, &g, 0) == nullptr);
    }

    // A collapsed group offers none.
    g.collapsed = true;
    utassert(DockCloseButton(&cx, r, &g, 1) == nullptr);
    g.collapsed = false;

    // The click closes exactly that tab and does not select it: the button
    // stops the click the tab also listens for.
    El* close = DockCloseButton(&cx, r, &g, 1);
    utassert(close && close->stopClick && close->listener.IsValid());
    // The X is icon-only, so the name is what assistive technology announces.
    utassert(StrEq(close->accessibility.label, StrL("Close")));
    utassert(s->nodes[a].activeIx == 0);
    PanelId filler = s->panels[0].id;
    ClickEvent click;
    ListenerCall(&app, &win, close->listener, &click);
    utassert(len(s->nodes[a].panel) == 1 && s->nodes[a].panel[0] == 0);
    utassert(s->panels[s->nodes[a].panel[0]].id.value == filler.value);
    utassert(s->nodes[a].activeIx == 0);

    WindowKeyedFree(&win);
    ArenaDelete(arena);
    EntityDropAll(&app);
}

static FocusHandle FocusOf(int id) {
    FocusHandle handle;
    handle.id = id;
    return handle;
}

// dock_area.rs: closing the focused tab moves focus to the panel the group
// shows in its place. Closing one that never had it leaves focus alone.
static void ClosingTheFocusedTabHandsFocusToItsReplacement() {
    DockState s;
    int a = 0, b = 0;
    Seed(&s, &a, &b);
    s.panels[0].focus = FocusOf(10);
    s.panels[1].focus = FocusOf(11);
    s.panels[2].focus = FocusOf(12);
    Window win;
    win.focusId = 10;
    Ctx cx = {nullptr, &win, nullptr, {}};

    DockClosePanel(&s, &cx, a, 0);
    utassert(len(s.nodes[a].panel) == 1 && s.nodes[a].panel[0] == 1);
    utassert(win.focusId == 11);

    win.focusId = 12;
    DockClosePanel(&s, &cx, a, 0);
    utassert(win.focusId == 12);
}

static int gDockFocusStolen = 0;

static void StealDockFocus(Ctx* cx, void*) {
    gDockFocusStolen++;
    if (cx && cx->win) {
        cx->win->focusId = 99;
    }
}

static void ARemovalThatMovesFocusIsLeftAlone() {
    DockState s;
    int a = 0, b = 0;
    Seed(&s, &a, &b);
    s.panels[0].focus = FocusOf(10);
    s.panels[0].onRemoved = &StealDockFocus;
    s.panels[1].focus = FocusOf(11);
    Window win;
    win.focusId = 10;
    Ctx cx = {nullptr, &win, nullptr, {}};
    gDockFocusStolen = 0;
    DockClosePanel(&s, &cx, a, 0);
    utassert(gDockFocusStolen == 1);
    utassert(win.focusId == 99);
}

static int AddFocusedPanel(DockState* s, int focusId) {
    DockPanelDef def;
    def.focus = FocusOf(focusId);
    return DockAddPanelDef(s, def);
}

// A center panel and one panel in `placement`, with the dock panel focused.
static void FocusInDock(DockState* s, DockPlacement placement, int* centerOut,
                        int* dockedOut) {
    int center = AddFocusedPanel(s, 10);
    s->center = DockNewTabs(s);
    DockTabsAdd(s, s->center, center);
    int docked = AddFocusedPanel(s, 12);
    int node = DockNewTabs(s);
    DockTabsAdd(s, node, docked);
    DockSide* side = DockSideOf(s, placement);
    side->node = node;
    side->open = true;
    if (centerOut) *centerOut = center;
    if (dockedOut) *dockedOut = docked;
}

// closing_a_dock_hands_its_focus_to_the_center
static void ClosingADockHandsItsFocusToTheCenter() {
    DockState s;
    FocusInDock(&s, DockPlacement::Left, nullptr, nullptr);
    Window win;
    win.focusId = 12;
    Ctx cx = {nullptr, &win, nullptr, {}};
    DockToggleSide(&s, &cx, DockPlacement::Left);
    utassert(!s.left.open);
    utassert(win.focusId == 10);
    // Opening it again does not pull the keyboard back into the dock.
    DockToggleSide(&s, &cx, DockPlacement::Left);
    utassert(s.left.open && win.focusId == 10);
    // Focus that was never in the dock stays where it was.
    win.focusId = 10;
    DockToggleSide(&s, &cx, DockPlacement::Left);
    utassert(!s.left.open && win.focusId == 10);
}

// removing_a_dock_hands_its_focus_to_the_center
static void RemovingADockHandsItsFocusToTheCenter() {
    DockState s;
    FocusInDock(&s, DockPlacement::Right, nullptr, nullptr);
    Window win;
    win.focusId = 12;
    Ctx cx = {nullptr, &win, nullptr, {}};
    DockRemoveSide(&s, &cx, DockPlacement::Right);
    utassert(s.right.node < 0);
    utassert(win.focusId == 10);
}

// dragging_a_dock_shut_hands_its_focus_to_the_center
static void DraggingADockShutHandsItsFocusToTheCenter() {
    DockState s;
    FocusInDock(&s, DockPlacement::Bottom, nullptr, nullptr);
    s.bounds = {0, 0, 800, 600};
    Window win;
    win.focusId = 12;
    Ctx cx = {nullptr, &win, nullptr, {}};
    // The bottom edge is a size of 0. The dock stays open through the
    // drag and closes, handing focus on, when the drag ends.
    DockResizeSide(&s, &cx, DockPlacement::Bottom, 0, 600);
    utassert(s.bottom.open);
    utassert(win.focusId == 12);
    DockEndSideResize(&s, &cx, DockPlacement::Bottom);
    utassert(!s.bottom.open && win.focusId == 10);

    // A size just above the closed strip stays open until release, and the
    // release nearer the strip is what closes it.
    DockState settle;
    FocusInDock(&settle, DockPlacement::Bottom, nullptr, nullptr);
    settle.bounds = {0, 0, 800, 600};
    win.focusId = 12;
    DockResizeSide(&settle, &cx, DockPlacement::Bottom, 400, 560);
    utassert(settle.bottom.open && win.focusId == 12);
    DockEndSideResize(&settle, &cx, DockPlacement::Bottom);
    utassert(!settle.bottom.open);
    utassert(win.focusId == 10);
}

// zooming_a_group_pulls_focus_out_of_the_groups_it_hides
static void ZoomingAGroupPullsFocusOutOfTheGroupsItHides() {
    DockState s;
    int left = AddFocusedPanel(&s, 10);
    int right = AddFocusedPanel(&s, 11);
    int a = DockNewTabs(&s);
    int b = DockNewTabs(&s);
    DockTabsAdd(&s, a, left);
    DockTabsAdd(&s, b, right);
    s.center = DockNewSplit(&s, Axis::Horizontal);
    DockSplitAdd(&s, s.center, a, 400);
    DockSplitAdd(&s, s.center, b, 400);
    Window win;
    win.focusId = 10;
    Ctx cx = {nullptr, &win, nullptr, {}};
    DockToggleZoom(&s, &cx, right);
    utassert(s.zoomPanel == right);
    utassert(win.focusId == 11);
    DockToggleZoom(&s, &cx, right);
    utassert(s.zoomPanel < 0 && win.focusId == 11);

    win.focusId = 77;
    DockToggleZoom(&s, &cx, left);
    utassert(s.zoomPanel == left);
    utassert(win.focusId == 77);
}

enum class DockMenuEntries {
    Nothing,
    Enabled,
    Inert
};

struct DockMenuView {
    Entity<DockState> state;
    El* root = nullptr;
    DockMenuEntries entries = DockMenuEntries::Nothing;
    int activations = 0;

    static El* Render(DockMenuView* self, Ctx* cx) {
        self->root = component::DockArea::New(cx, StrL("dock"), self->state)
                         ->IntoEl();
        return self->root;
    }
    static El* RenderPanel(Ctx* cx, void*) { return Div(cx->a)->SizeFull(); }

    static void Activate(DockMenuView* self, Ctx*, const ClickEvent*) {
        self->activations++;
    }
    static void BuildMenu(Ctx* cx, void* data, void* builder) {
        auto* self = (DockMenuView*)data;
        auto* menu = (component::PopupMenu*)builder;
        if (self->entries == DockMenuEntries::Enabled) {
            menu->Menu(StrL("Info"))
                ->OnClick(Listen(cx, &DockMenuView::Activate));
        } else if (self->entries == DockMenuEntries::Inert) {
            menu->Label(StrL("Info"))->Menu(StrL("Later"))->Disabled(true);
        }
    }

    El* MenuButton(int node) const {
        El* menu = FindNamedDk(root, fmt("menu-%d", node).s);
        return menu ? menu->first : nullptr;
    }
};

struct DockMenuTest {
    App* app = TestAppNew();
    DockMenuView* view = nullptr;
    DockState* state = nullptr;
    Window* win = nullptr;
    int node = -1;
    int panel = -1;

    DockMenuTest(DockPanelControl zoom, DockMenuEntries entries, bool split,
                 bool twoTabs = false) {
        component::Init(app);
        auto entity = EntityNew<DockMenuView>(app);
        view = entity.Get(app);
        view->state = EntityNewState<DockState>(app);
        view->entries = entries;
        state = view->state.Get(app);
        DockPanelDef def;
        def.title = StrL("Probe");
        def.focus = FocusHandleNew(app);
        def.render = &DockMenuView::RenderPanel;
        def.dropdownMenu = &DockMenuView::BuildMenu;
        def.zoomable = zoom;
        def.data = view;
        panel = DockAddPanelDef(state, def);
        node = DockNewTabs(state);
        DockTabsAdd(state, node, panel);
        if (twoTabs) {
            def.title = StrL("Second probe");
            def.focus = FocusHandleNew(app);
            DockTabsAdd(state, node, DockAddPanelDef(state, def));
        }
        if (split) {
            DockPanelDef other;
            other.title = StrL("Other");
            other.zoomable = DockPanelControl::No;
            int otherPanel = DockAddPanelDef(state, other);
            int next = DockNewTabs(state);
            DockTabsAdd(state, next, otherPanel);
            state->center = DockNewSplit(state, Axis::Horizontal);
            DockSplitAdd(state, state->center, node, 400);
            DockSplitAdd(state, state->center, next, 400);
        } else {
            state->center = node;
        }
        win = TestWindowOpen(app, entity, 800, 600, 1);
    }

    ~DockMenuTest() { TestAppFree(app); }

    void OpenMenu() {
        El* button = view->MenuButton(node);
        utassert(button && button->w > 0 && button->h > 0);
        if (button) {
            Bounds bounds = button->Bounds();
            TestSimulateClick(win, {bounds.CenterX(), bounds.CenterY()});
        }
    }

    void ExpectLabels(const Str* labels, int count) const {
        int i = 0;
        for (const AccessibilityNode& item : win->accessibility) {
            if (item.info.role != AccessibilityRole::MenuItem) continue;
            utassert(i < count && StrEq(item.info.label, labels[i]));
            utassert(!item.info.disabled);
            i++;
        }
        utassert(i == count);
    }
};

static float TabBarSuffixWidth(bool locked) {
    DockMenuTest test(DockPanelControl::No, DockMenuEntries::Nothing, true,
                      true);
    test.state->locked = locked;
    TestDraw(test.win);
    El* suffix = FindNamedDk(test.view->root, "dock-tab-bar-suffix");
    utassert(suffix);
    return suffix ? suffix->w : -1;
}

// tab_panel.rs: a_tab_bar_without_controls_draws_no_divider.
static void ATabBarWithoutControlsDrawsNoDivider() {
    utassert(TabBarSuffixWidth(true) == 0);
}

// tab_panel.rs: a_tab_bar_with_controls_keeps_its_divider.
static void ATabBarWithControlsKeepsItsDivider() {
    utassert(TabBarSuffixWidth(false) > 0);
}

// tab_panel.rs: the five drawn visibility cases, plus Zoom dispatch from
// the panel's own focus even when the only route is the toolbar.
static void DockMenuVisibilityFollowsTheAvailableChoices() {
    struct Choice {
        DockPanelControl zoom;
        DockMenuEntries entries;
        bool split;
        bool draws;
    };
    const Choice cases[] = {
        {DockPanelControl::Toolbar, DockMenuEntries::Nothing, false, false},
        {DockPanelControl::No, DockMenuEntries::Inert, false, false},
        {DockPanelControl::Toolbar, DockMenuEntries::Enabled, false, true},
        {DockPanelControl::Menu, DockMenuEntries::Nothing, false, true},
        {DockPanelControl::No, DockMenuEntries::Nothing, true, true},
    };
    for (const Choice& choice : cases) {
        DockMenuTest test(choice.zoom, choice.entries, choice.split);
        utassert((test.view->MenuButton(test.node) != nullptr) == choice.draws);
    }

    DockMenuTest test(DockPanelControl::Toolbar, DockMenuEntries::Nothing,
                      false);
    TestFocus(test.win, test.state->panels[test.panel].focus);
    uint32_t zoom = ActionOf(StrL("dock::ToggleZoom"));
    utassert(TestDispatchAction(test.win, zoom));
    utassert(test.state->zoomPanel == test.panel);
    utassert(!test.view->MenuButton(test.node));
    utassert(TestDispatchAction(test.win, zoom));
    utassert(test.state->zoomPanel == -1);
}

// tab_panel.rs the_menu_lists_zoom_only_when_the_panel_puts_it_there.
// Open the real popup so its labels, action routing and dismissal are tested.
static void TheDockMenuListsZoomOnlyWhenThePanelPutsItThere() {
    {
        DockMenuTest test(DockPanelControl::Toolbar, DockMenuEntries::Enabled,
                          false);
        TestFocus(test.win, test.state->panels[test.panel].focus);
        test.OpenMenu();
        Str own[] = {StrL("Info")};
        test.ExpectLabels(own, 1);
        test.view->entries = DockMenuEntries::Inert;
        TestDraw(test.win);
        utassert(!test.view->MenuButton(test.node));
        test.ExpectLabels(nullptr, 0);
        utassert(FocusHandleIsFocused(test.win, test.state->panels[test.panel]
                                                    .focus));
        test.view->entries = DockMenuEntries::Enabled;
        TestDraw(test.win);
        test.ExpectLabels(nullptr, 0);
        test.OpenMenu();
        test.ExpectLabels(own, 1);
    }
    Str close[] = {component::Tr("Dock.Close")};
    {
        DockMenuTest test(DockPanelControl::Toolbar, DockMenuEntries::Nothing,
                          true);
        test.OpenMenu();
        test.ExpectLabels(close, 1);
        TestSimulateKeystrokes(test.win, "down enter");
        utassert(DockNodeOfPanel(test.state, test.panel) < 0);
    }
    {
        DockMenuTest test(DockPanelControl::Menu, DockMenuEntries::Enabled,
                          true);
        Str zoomIn[] = {StrL("Info"), component::Tr("Dock.Zoom In"), close[0]};
        test.OpenMenu();
        test.ExpectLabels(zoomIn, 3);
        TestSimulateKeystrokes(test.win, "down enter");
        utassert(test.view->activations == 1);
        utassert(test.state->zoomPanel == -1);
        utassert(DockNodeOfPanel(test.state, test.panel) >= 0);
        test.OpenMenu();
        TestSimulateKeystrokes(test.win, "down down enter");
        utassert(test.state->zoomPanel == test.panel);
        test.OpenMenu();
        Str zoomOut[] = {StrL("Info"), component::Tr("Dock.Zoom Out")};
        test.ExpectLabels(zoomOut, 2);
    }
}

static void FloatingSplitSurvivesLayoutRoundTripAndDocksAllItsPanels() {
    DockState dock;
    dock.floatEnabled = true;
    dock.center = DockNewTabs(&dock);
    const char* names[] = {"first", "second", "third"};
    for (const char* name : names) {
        DockPanelDef panel;
        panel.name = Str(name);
        DockTabsAdd(&dock, dock.center, DockAddPanelDef(&dock, panel));
    }
    dock.bounds = {100, 50, 900, 600};
    int floating = DockFloatPanel(&dock, nullptr, 0, {30, 20, 360, 240});
    utassert(floating >= 0);
    if (floating < 0) return;
    int group = DockNodeOfPanel(&dock, 0);
    utassert(DockMovePanelTo(&dock, 1, group, DockDrop::Bottom));
    utassert(DockFloatOfPanel(&dock, 1) == floating);
    utassert(DockFloatAt(&dock, 135, 75) == floating);

    // Load into the same state to catch float roots left pointing into a
    // node pool that the load has replaced.
    DockAreaState saved;
    DockDump(&dock, &saved);
    StrBuilder json;
    DockAreaStateWrite(&saved, &json);
    Arena* arena = ArenaNew();
    DockAreaState parsed;
    utassert(DockAreaStateParse(arena, Str(json.els, len(json)), &parsed));
    utassert(DockLoad(&dock, &parsed, arena));
    int restored = DockFloatOfPanel(&dock, 0);
    utassert(restored >= 0 && restored == DockFloatOfPanel(&dock, 1));
    utassert(DockNodeOfPanel(&dock, 0) != DockNodeOfPanel(&dock, 1));
    utassert(DockFloatAt(&dock, 135, 75) == restored);

    DockUnfloat(&dock, nullptr, restored, DockPlacement::Center);
    utassert(DockNodeOfPanel(&dock, 0) == dock.center);
    utassert(DockNodeOfPanel(&dock, 1) == dock.center);
    utassert(DockFloatOfPanel(&dock, 0) == -1);
    DockDump(&dock, &saved);
    utassert(len(saved.floats) == 0);
    ArenaDelete(arena);
}

struct DockActiveProbe {
    int calls = 0;
    bool last = false;

    static void OnSet(Ctx*, void* data, bool active) {
        auto* probe = (DockActiveProbe*)data;
        probe->calls++;
        probe->last = active;
    }
};

// tab_panel.rs: middle click closes a closable tab without selecting it,
// including when the close button is hidden. The active tab's replacement
// becomes the one shown. A non-closable tab, a right click and a collapsed
// group do not close.
static void MiddleClickClosesAClosableTab() {
    App app;
    Window win;
    win.app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, &win, arena, {}};
    Entity<DockState> state = EntityNewState<DockState>(&app);
    DockState* s = state.Get(&app);
    int a = 0, b = 0;
    Seed(s, &a, &b);
    s->panels[0].closable = false;
    DockActiveProbe inactive;
    s->panels[1].setActive = &DockActiveProbe::OnSet;
    s->panels[1].data = &inactive;

    component::DockSkin skin = component::DockSkin::New(state);
    const DockRenderer* r = skin.Renderer();
    DockTabGroup g;
    g.cx = &cx;
    g.state = state;
    g.node = a;
    El* bar = r->tabBar(&cx, r->data, &g);
    El* locked = FindNamedDk(bar, fmt("tab-%d-0", a).s);
    El* closable = FindNamedDk(bar, fmt("tab-%d-1", a).s);
    utassert(locked &&
             (!locked->lifecycle || !locked->lifecycle->auxiliaryClick));
    utassert(closable && closable->lifecycle &&
             closable->lifecycle->auxiliaryClick &&
             !closable->lifecycle->auxiliaryRightClick);
    utassert(DockCloseButton(&cx, r, &g, 1) == nullptr);

    ClickEvent click;
    click.button = MouseButton::Middle;
    DockState::OnTabClick(s, &cx, &click, DockPack(a, 0));
    utassert(len(s->nodes[a].panel) == 2 && s->nodes[a].activeIx == 0);

    click.button = MouseButton::Middle;
    DockState::OnTabClick(s, &cx, &click, DockPack(a, 1));
    utassert(len(s->nodes[a].panel) == 1 && s->nodes[a].panel[0] == 0);
    utassert(s->nodes[a].activeIx == 0 && inactive.calls == 0);

    WindowKeyedFree(&win);
    EntityDropAll(&app);

    state = EntityNewState<DockState>(&app);
    s = state.Get(&app);
    Seed(s, &a, &b);
    DockActiveProbe closed;
    DockActiveProbe remaining;
    s->panels[0].setActive = &DockActiveProbe::OnSet;
    s->panels[0].data = &closed;
    s->panels[1].setActive = &DockActiveProbe::OnSet;
    s->panels[1].data = &remaining;
    g.cx = &cx;
    g.state = state;
    g.node = a;
    g.collapsed = true;
    skin = component::DockSkin::New(state);
    r = skin.Renderer();
    bar = r->tabBar(&cx, r->data, &g);
    El* shut = FindNamedDk(bar, fmt("tab-%d-0", a).s);
    utassert(shut && (!shut->lifecycle || !shut->lifecycle->auxiliaryClick));
    utassert(DockCloseButton(&cx, r, &g, 0) == nullptr);

    // A shut dock keeps its tabs and ignores the middle button.
    click.button = MouseButton::Middle;
    s->bottom.node = s->center;
    s->bottom.open = false;
    DockState::OnTabClick(s, &cx, &click, DockPack(a, 0));
    utassert(len(s->nodes[a].panel) == 2 && !s->bottom.open);
    s->bottom.node = -1;
    s->bottom.open = true;

    DockState::OnTabClick(s, &cx, &click, DockPack(a, 0));
    utassert(len(s->nodes[a].panel) == 1 && s->nodes[a].panel[0] == 1);
    utassert(closed.calls == 0);
    utassert(remaining.calls == 1 && remaining.last);

    WindowKeyedFree(&win);
    ArenaDelete(arena);
    EntityDropAll(&app);
}

// tab_panel.rs: a collapsed bottom title row opens the dock, its toggle
// toggles once, and the row neither drags nor accepts a drop.
static void ACollapsedTitleRowOpensTheDockAndDoesNotDrag() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    Entity<DockState> state = EntityNewState<DockState>(&app);
    DockState* s = state.Get(&app);
    int center = 0, other = 0;
    Seed(s, &center, &other);

    DockPanelDef def;
    def.title = StrL("Left");
    int leftPanel = DockAddPanelDef(s, def);
    def.title = StrL("Right");
    int rightPanel = DockAddPanelDef(s, def);
    int left = DockNewTabs(s);
    int right = DockNewTabs(s);
    DockTabsAdd(s, left, leftPanel);
    DockTabsAdd(s, right, rightPanel);
    int split = DockNewSplit(s, Axis::Horizontal);
    DockSplitAdd(s, split, left, 400);
    DockSplitAdd(s, split, right, 400);
    s->bottom.node = split;
    s->bottom.SetOpen(false);

    component::DockSkin skin = component::DockSkin::New(state);
    const DockRenderer* r = skin.Renderer();
    DockTabGroup g;
    g.cx = &cx;
    g.state = state;
    g.node = right;
    g.collapsed = true;

    El* row = r->tabBar(&cx, r->data, &g);
    char titleId[32];
    snprintf(titleId, sizeof(titleId), "tab-title-%d-0", right);
    El* title = FindNamedDk(row, titleId);
    utassert(title && title->listener.IsValid());
    utassert(!title->onDrop.IsValid());
    char dragId[32];
    snprintf(dragId, sizeof(dragId), "title-%d-0", right);
    El* drag = FindNamedDk(row, dragId);
    utassert(!drag);

    ClickEvent click;
    ListenerCall(&app, win, title->listener, &click);
    utassert(s->bottom.IsOpen());

    s->bottom.SetOpen(false);
    row = r->tabBar(&cx, r->data, &g);
    // BindId replaces the button's own id with the dock path id.
    char toggleId[32];
    snprintf(toggleId, sizeof(toggleId), "toggle-%d-%d", right,
             (int)DockPlacement::Bottom);
    utassert(!FindNamedDk(row, toggleId));
    g.node = left;
    row = r->tabBar(&cx, r->data, &g);
    snprintf(titleId, sizeof(titleId), "tab-title-%d-0", left);
    title = FindNamedDk(row, titleId);
    snprintf(toggleId, sizeof(toggleId), "toggle-%d-%d", left,
             (int)DockPlacement::Bottom);
    El* button = FindNamedDk(row, toggleId);
    utassert(title && title->listener.IsValid());
    utassert(button && button->listener.IsValid());
    // The button is inside the row. It stops the click, so the row does not
    // toggle the dock a second time.
    win->stopPropagation = false;
    ListenerCall(&app, win, button->listener, &click);
    utassert(win->stopPropagation);
    utassert(s->bottom.IsOpen());

    g.collapsed = false;
    s->bottom.SetOpen(true);
    row = r->tabBar(&cx, r->data, &g);
    snprintf(dragId, sizeof(dragId), "title-%d-0", left);
    drag = FindNamedDk(row, dragId);
    utassert(drag && drag->drag.kind.s);
    snprintf(titleId, sizeof(titleId), "tab-title-%d-0", left);
    title = FindNamedDk(row, titleId);
    utassert(title && title->onDrop.IsValid());
    utassert(!title->listener.IsValid());

    WindowKeyedFree(win);
    delete win;
    ArenaDelete(arena);
    EntityDropAll(&app);
}

static float ActivePanelPadTop(El* root) {
    El* panel = FindNamedDk(root, "active-panel");
    return panel ? panel->style.pad.top : -1.f;
}

// tab_panel.rs: the dock's tab bars start on Tab, a later choice redraws an
// open bar, and select and close work for every variant.
static float VariantBarHeight(component::DockSkin skin, Ctx* cx, int node) {
    DockTabGroup g;
    g.cx = cx;
    g.state = skin.state;
    g.node = node;
    const DockRenderer* r = skin.Renderer();
    El* bar = r->tabBar(cx, r->data, &g);
    return bar ? bar->style.height : -1.f;
}

static void TabBarsUseTheTabVariantByDefault() {
    App app;
    Window win;
    win.app = &app;
    component::Init(&app);
    Arena* arena = ArenaNew();
    Ctx cx = {&app, &win, arena, {}};
    Entity<DockState> state = EntityNewState<DockState>(&app);
    DockState* s = state.Get(&app);
    int a = 0, b = 0;
    Seed(s, &a, &b);
    component::DockSkin skin = component::DockSkin::New(state);
    utassert(skin.GetTabVariant(&app) == component::TabVariant::Tab);
    float def = VariantBarHeight(skin, &cx, a);
    utassertnear(def, component::kDockTabBarH);
    skin.SetTabVariant(&app, nullptr, component::TabVariant::Tab);
    utassertnear(VariantBarHeight(skin, &cx, a), def);
    WindowKeyedFree(&win);
    ArenaDelete(arena);
    EntityDropAll(&app);
}

static void TheTabVariantUpdatesAnOpenDock() {
    App app;
    Window win;
    win.app = &app;
    component::Init(&app);
    Arena* arena = ArenaNew();
    Ctx cx = {&app, &win, arena, {}};
    Entity<DockState> state = EntityNewState<DockState>(&app);
    DockState* s = state.Get(&app);
    int a = 0, b = 0;
    Seed(s, &a, &b);
    component::DockSkin skin = component::DockSkin::New(state);
    float tab = VariantBarHeight(skin, &cx, a);
    skin.SetTabVariant(&app, nullptr, component::TabVariant::Underline);
    utassert(skin.GetTabVariant(&app) == component::TabVariant::Underline);
    utassert(VariantBarHeight(skin, &cx, a) > tab);
    skin.SetTabVariant(&app, nullptr, component::TabVariant::Tab);
    utassertnear(VariantBarHeight(skin, &cx, a), tab);
    WindowKeyedFree(&win);
    ArenaDelete(arena);
    EntityDropAll(&app);
}

static void TabsSelectAndCloseUnderEveryVariant() {
    component::TabVariant variants[] = {
        component::TabVariant::Tab,       component::TabVariant::Outline,
        component::TabVariant::Pill,      component::TabVariant::Segmented,
        component::TabVariant::Underline, component::TabVariant::Folder,
    };
    for (component::TabVariant variant : variants) {
        App app;
        Window win;
        win.app = &app;
        component::Init(&app);
        Arena* arena = ArenaNew();
        Ctx cx = {&app, &win, arena, {}};
        Entity<DockState> state = EntityNewState<DockState>(&app);
        DockState* s = state.Get(&app);
        int a = 0, b = 0;
        Seed(s, &a, &b);
        s->panels[0].closable = false;
        s->closeButtonVisible = true;
        component::DockSkin skin = component::DockSkin::New(state);
        skin.SetTabVariant(&app, nullptr, variant);
        const DockRenderer* r = skin.Renderer();
        DockTabGroup g;
        g.cx = &cx;
        g.state = state;
        g.node = a;
        El* bar = r->tabBar(&cx, r->data, &g);
        IdsCollect(bar);
        char tabName[32];
        char closeName[32];
        snprintf(tabName, sizeof(tabName), "tab-%d-1", a);
        snprintf(closeName, sizeof(closeName), "close-%d-1", a);
        El* tab = FindNamedDk(bar, tabName);
        El* close = FindNamedDk(bar, closeName);
        utassert(tab && tab->listener.IsValid());
        utassert(close && close->listener.IsValid());
        const Theme& th = ThemeNow(&app);
        Rgba expect = variant == component::TabVariant::Tab
                          ? th.secondaryFg
                          : component::TabForeground(variant, false, th);
        utassert(close->style.hasColor && RgbaEq(close->style.color, expect));
        if (variant == component::TabVariant::Tab) {
            utassertnear(close->style.margin.left, -8.f);
        } else if (variant == component::TabVariant::Underline) {
            utassertnear(close->style.margin.left, 4.f);
        }
        ClickEvent click;
        ListenerCall(&app, &win, tab->listener, &click);
        utassert(s->nodes[a].activeIx == 1);
        ListenerCall(&app, &win, close->listener, &click);
        utassert(len(s->nodes[a].panel) == 1 && s->nodes[a].panel[0] == 0);
        WindowKeyedFree(&win);
        ArenaDelete(arena);
        EntityDropAll(&app);
    }
}

// content_padding_follows_the_tab_strip: the content is padded under a tab
// strip, including a single panel forced into a tab bar, and not under the
// title row a hidden sibling leaves behind.
static void ContentPaddingFollowsTheTabStrip() {
    auto pad = [](int count, bool tabBar, bool hideRest) {
        App* app = TestAppNew();
        component::Init(app);
        auto view = EntityNew<CollapsedDockView>(app);
        auto state = EntityNewState<DockState>(app);
        view.Get(app)->state = state;
        DockState* dock = state.Get(app);
        int group = DockNewTabs(dock);
        dock->center = group;
        if (tabBar) dock->panelStyle = DockPanelStyle::TabBar;
        for (int i = 0; i < count; i++) {
            DockPanelDef panel;
            panel.title = StrL("Panel");
            panel.visible = !(hideRest && i > 0);
            DockTabsAdd(dock, group, DockAddPanelDef(dock, panel));
        }
        Window* win = TestWindowOpen(app, view, 800, 600);
        TestDraw(win);
        float top =
            ActivePanelPadTop(EntityRender(app, win, win->frameArena, view.id));
        TestAppFree(app);
        return top;
    };
    float title = pad(1, false, false);
    float strip = pad(2, false, false);
    utassert(title == 0.f && strip > 0.f);
    utassertnear(pad(1, true, false), strip);
    utassert(pad(2, false, true) == 0.f);
}

static int SideTabs(DockState* s, DockSide* side, float size) {
    DockPanelDef panel;
    panel.title = StrL("Panel");
    int node = DockNewTabs(s);
    DockTabsAdd(s, node, DockAddPanelDef(s, panel));
    side->node = node;
    side->open = true;
    side->collapsible = true;
    side->SetSize(size);
    return node;
}

static void LayArea(Window* win, Ctx* cx, Entity<DockState> state) {
    El* area = DockArea::New(cx, StrL("area"), state, nullptr);
    const RuntimeStyle& th = RuntimeStyleNow(cx->app);
    LayoutEl(&win->paint, area, 0, 0, 800, 600, th.fontSize, th.foreground);
}

static bool DockDumpsMatch(const DockAreaState* a, const DockAreaState* b) {
    if (a->hasVersion != b->hasVersion || a->version != b->version ||
        a->center != b->center || len(a->nodes) != len(b->nodes) ||
        len(a->floats) != len(b->floats)) {
        return false;
    }
    auto side = [](const DockSideState& x, const DockSideState& y) {
        return x.present == y.present && x.node == y.node &&
               x.placement == y.placement && x.size == y.size &&
               x.open == y.open;
    };
    if (!side(a->left, b->left) || !side(a->right, b->right) ||
        !side(a->bottom, b->bottom)) {
        return false;
    }
    for (int i = 0; i < len(a->nodes); i++) {
        const PanelStateNode& x = a->nodes[i];
        const PanelStateNode& y = b->nodes[i];
        if (x.kind != y.kind || x.activeIndex != y.activeIndex ||
            x.axis != y.axis || !StrEq(x.panelName, y.panelName) ||
            len(x.children) != len(y.children) ||
            len(x.sizes) != len(y.sizes)) {
            return false;
        }
        for (int c = 0; c < len(x.children); c++) {
            if (x.children[c] != y.children[c]) {
                return false;
            }
        }
        for (int c = 0; c < len(x.sizes); c++) {
            if (x.sizes[c] != y.sizes[c]) {
                return false;
            }
        }
    }
    return true;
}

// dock_area.rs: a_bottom_dock_can_span_beneath_the_side_docks.
static void ABottomDockCanSpanBeneathTheSideDocks() {
    App app;
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* arena = ArenaNew();
    Entity<DockState> state = EntityNewState<DockState>(&app);
    Ctx cx = {&app, win, arena, state.id};
    DockState* s = state.Get(&cx);
    DockPanelDef centerPanel;
    centerPanel.title = StrL("Center");
    int center = DockNewTabs(s);
    DockTabsAdd(s, center, DockAddPanelDef(s, centerPanel));
    s->center = center;
    int left = SideTabs(s, &s->left, 160);
    int right = SideTabs(s, &s->right, 120);
    int bottom = SideTabs(s, &s->bottom, 140);
    LayArea(win, &cx, state);

    const DockNode& leftNode = s->nodes[left];
    const DockNode& rightNode = s->nodes[right];
    const DockNode& bottomNode = s->nodes[bottom];
    utassert(!DockBottomDockSpansSides(s));
    utassert(bottomNode.bounds
                 .x >= leftNode.bounds.x + leftNode.bounds.w - 1.f);
    utassert(bottomNode.bounds.x + bottomNode.bounds.w <=
             rightNode.bounds.x + 1.f);
    Bounds defaultBottom = bottomNode.bounds;
    DockAreaState before;
    DockDump(s, &before);

    DockSetBottomDockSpansSides(s, &cx, true);
    DockSetBottomDockSpansSides(s, &cx, true);
    LayArea(win, &cx, state);
    utassert(DockBottomDockSpansSides(s));
    utassertnear(s->nodes[bottom].bounds.x, s->nodes[left].bounds.x);
    utassertnear(s->nodes[bottom].bounds.x + s->nodes[bottom].bounds.w,
                 s->nodes[right].bounds.x + s->nodes[right].bounds.w);
    utassertnear(s->nodes[left].bounds.y + s->nodes[left].bounds.h,
                 s->nodes[bottom].bounds.y);
    utassertnear(s->nodes[center].bounds.y + s->nodes[center].bounds.h,
                 s->nodes[bottom].bounds.y);
    utassertnear(s->nodes[right].bounds.y + s->nodes[right].bounds.h,
                 s->nodes[bottom].bounds.y);
    DockAreaState after;
    DockDump(s, &after);
    utassert(DockDumpsMatch(&before, &after));

    DockSetBottomDockSpansSides(s, &cx, false);
    LayArea(win, &cx, state);
    utassertnear(s->nodes[bottom].bounds.x, defaultBottom.x);
    utassertnear(s->nodes[bottom].bounds.y, defaultBottom.y);
    utassertnear(s->nodes[bottom].bounds.w, defaultBottom.w);
    utassertnear(s->nodes[bottom].bounds.h, defaultBottom.h);

    WindowKeyedFree(win);
    ArenaDelete(arena);
    delete win;
    EntityDropAll(&app);
}

// dock_area.rs: a_spanning_bottom_dock_still_resizes_closes_and_reopens.
static void ASpanningBottomDockStillResizesClosesAndReopens() {
    App app;
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* arena = ArenaNew();
    Entity<DockState> state = EntityNewState<DockState>(&app);
    Ctx cx = {&app, win, arena, state.id};
    DockState* s = state.Get(&cx);
    DockSetBottomDockSpansSides(s, &cx, true);
    DockPanelDef centerPanel;
    centerPanel.title = StrL("Center");
    int center = DockNewTabs(s);
    DockTabsAdd(s, center, DockAddPanelDef(s, centerPanel));
    s->center = center;
    SideTabs(s, &s->left, 160);
    int right = SideTabs(s, &s->right, 120);
    int bottom = SideTabs(s, &s->bottom, 140);
    LayArea(win, &cx, state);

    DockResizeSide(s, &cx, DockPlacement::Bottom, 400, 400);
    DockEndSideResize(s, &cx, DockPlacement::Bottom);
    LayArea(win, &cx, state);
    utassertnear(s->bottom.GetSize(), 200.f);
    utassertnear(s->nodes[bottom].bounds.h, 200.f);
    utassert(s->nodes[bottom]
                 .bounds.x <= s->nodes[s->left.node].bounds.x + 1.f);
    utassert(s->nodes[bottom].bounds.x + s->nodes[bottom].bounds.w >=
             s->nodes[right].bounds.x + s->nodes[right].bounds.w - 1.f);
    Bounds openBounds = s->nodes[bottom].bounds;

    DockToggleSide(s, &cx, DockPlacement::Bottom);
    LayArea(win, &cx, state);
    utassert(!s->bottom.IsOpen());

    DockToggleSide(s, &cx, DockPlacement::Bottom);
    LayArea(win, &cx, state);
    utassert(s->bottom.IsOpen());
    utassertnear(s->nodes[bottom].bounds.w, openBounds.w);
    utassertnear(s->nodes[bottom].bounds.h, openBounds.h);

    WindowKeyedFree(win);
    ArenaDelete(arena);
    delete win;
    EntityDropAll(&app);
}

void TestDock() {
    TabBarsUseTheTabVariantByDefault();
    TheTabVariantUpdatesAnOpenDock();
    TabsSelectAndCloseUnderEveryVariant();
    ContentPaddingFollowsTheTabStrip();
    FloatingSplitSurvivesLayoutRoundTripAndDocksAllItsPanels();
    SelectingATabRevealsItInARightToLeftStrip(false);
    SelectingATabRevealsItInARightToLeftStrip(true);
    TheTabMenuButtonShowsWhenDockTabsOverflow();
    TheOverflowMenuShowsTheTabTitles();
    TheDragPreviewFitsItsTitle();
    TheDragPreviewReportsItsDrawnSize();
    SelectingAWideTabInARightToLeftStripShowsItsStartEdge();
    AWideActiveTabIsRevealedFromItsStartEdgeOnTheFirstLayout();
    AMoveOfAnUnownedPanelIsIgnored();
    TabCloseButtonsFollowTheSkinAndThePanel();
    MiddleClickClosesAClosableTab();
    ACollapsedTitleRowOpensTheDockAndDoesNotDrag();
    DockMenuVisibilityFollowsTheAvailableChoices();
    TheDockMenuListsZoomOnlyWhenThePanelPutsItThere();
    ATabBarWithoutControlsDrawsNoDivider();
    ATabBarWithControlsKeepsItsDivider();
    ADockIsItsOwnWidthUnderARendererThatDrawsNoChrome();
    RestoredSplitSharesSurviveResizeAndTabChanges();
    HiddenDockSplitSavesTheSizesItWillReturnTo();
    ADockSizeChangeEmitsOneLayoutEvent();
    ADockResizeReportsALayoutChangeOnlyWhenItChangesOne();
    TheCollapseButtonReportsTheToggle();
    OpeningTheBottomStripReportsTheToggle();
    ARefusedToggleIsNotReported();
    DraggingTheBottomDockClosedAndOpenReportsEachToggle();
    SetSplitSizesRestoresAShareAndReportsIt();
    DraggingTheBottomHandleBelowTheMinimumSnapsToTheNearerEnd();
    AClosedBottomDockTakesNoSpaceWithoutItsTabBar();
    DraggingAZeroStripBottomDockToTheBottomRecovers();
    ATabDroppedOnAOnePanelTitleRowJoinsThatGroup();
    HostDragReportsTheTitleGroup();
    ATabDroppedOnTheEmptyPartOfATabStripJoinsThatGroup();
    DraggingTheLeftHandleResizesOnlyTheLeftDock();
    ABottomDockCanSpanBeneathTheSideDocks();
    ASpanningBottomDockStillResizesClosesAndReopens();
    SelectingAPanelByIdentityDoesNotMoveIt();
    TheFiveDropZones();
    ThePlaceholderCoversEachZone();
    ADropInTheMiddleMerges();
    ADropOnAnEdgeSplits();
    AnEmptyGroupLeavesTheSplit();
    ARootGroupStays();
    ADropOnATabTakesItsPlace();
    AReorderCountsFromBeforeTheDetach();
    ADropOnItsOwnGroupNeedsATabOrAnEdge();
    ANodeKnowsWhichDockItIsIn();
    ATabOffTheEndIsBroughtIntoView();
    AClickedTabRevealsItselfAndPartOfTheNext();
    ALayoutSurvivesDumpAndLoad();
    APanelNothingAnswersToBecomesInvalid();
    ALockedDockMovesNothing();
    ClosingTheFocusedTabHandsFocusToItsReplacement();
    ARemovalThatMovesFocusIsLeftAlone();
    ClosingADockHandsItsFocusToTheCenter();
    RemovingADockHandsItsFocusToTheCenter();
    DraggingADockShutHandsItsFocusToTheCenter();
    ZoomingAGroupPullsFocusOutOfTheGroupsItHides();
    AHiddenPanelIsNotThere();
    TheLastPanelStays();
    AGroupBesideOnlyHiddenOnesKeepsItsLastPanel();
    TheLastVisiblePanelCannotSplitOutBesideHiddenOnes();
    ADragWhileASlotIsHiddenKeepsItsSize();
    AnEmptiableCenterClosesItsLastPanel();
    AnEmptiableCenterLeavesADockAlone();
    ZoomOrSwitchingOffKeepsTheLastCenterPanel();
    TheTogglesPickTheirGroup();
    ANonCollapsibleDockOpens();
    NormalizeCollapsesWhatAnEditNeverMakes();
    NormalizeClampsTheActiveTab();
    NormalizeKeepsARoot();
    AHiddenGroupIsNotASlot();
    TheUiPanelHandleCrossesTheBaseSeam();
    ThePurePaneTreeMatchesTheSourceAlgebra();
    ANamedSplitSizeComesOutOfTheNeighbour();
    ANamedSplitSizeLeavesTheNeighbourItsMinimum();
    PurePaneTreeNormalizesSizes();
    DockLayoutDescribesWithoutBuildingUi();
    ThePanelRegistryRebuildsPersistedPanels();
    SourceDockGeometryFacadesAreExact();
    TwoAreasHaveTwoSplitHandles();
}
