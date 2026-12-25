/* The inspector's style editor — crates/ui/src/inspector.rs.

   Rust round-trips a whole `StyleRefinement` through serde and parses an
   edited one back, showing the error when it does not parse. There is no
   reflection table here, so the JSON is the subset `StyleField` names; these
   are the three things that has to get right — what comes out reads back in,
   an edit names only what it changed, and a bad value is an error rather than
   a value silently dropped. */

#include "Test.h"

using namespace gpui::component;

static void WhatComesOutReadsBackIn() {
    Arena* a = ArenaNew();
    Style s;
    s.hasBg = true;
    s.bg = Rgba{0x17, 0x17, 0x17, 255};
    s.hasColor = true;
    s.color = Rgba{0xfa, 0xfa, 0xfa, 0x80};
    s.borderColor = Rgba{0x26, 0x26, 0x26, 255};
    s.pad = Edges::New(10, 12, 4, 6); // left, right, top, bottom
    s.gapX = 8;
    s.gapY = 8;
    s.radius = 6;
    s.border = 1;
    s.fontSize = 14;
    s.opacity = 0.5f;
    s.width = 220;

    Str json = StyleToJson(a, s);
    Style back;
    uint32_t fields = 0;
    Str err = {};
    utassert(StyleFromJson(a, json, &back, &fields, &err));
    utassert(err.s == nullptr);
    // Every field that was written comes back, and says it was named.
    utassert(fields & StyleFieldBg);
    utassert(fields & StyleFieldColor);
    utassert(fields & StyleFieldWidth);
    utassert(back.bg.color.r == 0x17 && back.bg.color.g == 0x17 &&
             back.bg.color.b == 0x17);
    utassert(back.color.a == 0x80);
    utassert(back.borderColor.b == 0x26);
    utassertnear(back.pad.left, 10.f);
    utassertnear(back.pad.right, 12.f);
    utassertnear(back.gapX, 8.f);
    utassertnear(back.radius, 6.f);
    utassertnear(back.border, 1.f);
    utassertnear(back.fontSize, 14.f);
    utassertnear(back.opacity, 0.5f);
    utassertnear(back.width, 220.f);
    // An unset height is written as nothing at all rather than as a number
    // that would pin the box.
    utassert(!(fields & StyleFieldHeight));
    ArenaDelete(a);
}

static void AnEditNamesOnlyWhatItChanged() {
    Arena* a = ArenaNew();
    Style s;
    s.gapX = 99;
    s.gapY = 99;
    uint32_t fields = 0;
    Str err = {};
    utassert(StyleFromJson(a, StrL("{ \"gap\": 4 }"), &s, &fields, &err));
    utassert(fields == StyleFieldGap);
    utassertnear(s.gapX, 4.f);
    utassertnear(s.gapY, 4.f);
    // The three-digit form, and the four edges as one number.
    Style t;
    utassert(StyleFromJson(a,
                           StrL("{ \"background\": \"#f00\", \"padding\": 5 }"),
                           &t, &fields, &err));
    utassert(fields == (StyleFieldBg | StyleFieldPad));
    utassert(t.bg.color.r == 255 && t.bg.color.g == 0 && t.bg.color.b == 0);
    utassertnear(t.pad.top, 5.f);
    utassertnear(t.pad.left, 5.f);
    ArenaDelete(a);
}

static void ABadValueIsAnError() {
    Arena* a = ArenaNew();
    Style s;
    uint32_t fields = 0;
    Str err = {};
    utassert(!StyleFromJson(a, StrL("not json"), &s, &fields, &err));
    utassert(err.s != nullptr);
    StrFree(err);

    utassert(
        !StyleFromJson(a, StrL("{ \"gap\": \"wide\" }"), &s, &fields, &err));
    utassert(err.s != nullptr);
    StrFree(err);

    utassert(!StyleFromJson(a, StrL("{ \"background\": \"blue\" }"), &s,
                            &fields, &err));
    utassert(err.s != nullptr);
    StrFree(err);
    ArenaDelete(a);
}

// The override table: keyed by click id, patching only what was named, and
// dropped by Reset.
static void AnOverridePatchesOnlyWhatItNamed() {
    Arena* a = ArenaNew();
    El* e = Div(a)->Gap(2)->Radius(3);
    e->clickId = 41;
    Style patch;
    patch.gapX = 10;
    patch.gapY = 10;
    StyleOverrideSet(41, StyleFieldGap, patch);

    StyleOverrideApply(e);
    utassertnear(e->style.gapX, 10.f);
    // What the JSON did not name is still the element's own.
    utassertnear(e->style.radius, 3.f);

    // Another element's id is not this one's.
    El* other = Div(a)->Gap(2);
    other->clickId = 42;
    StyleOverrideApply(other);
    utassertnear(other->style.gapX, 2.f);

    StyleOverrideClear(41);
    El* again = Div(a)->Gap(2);
    again->clickId = 41;
    StyleOverrideApply(again);
    utassertnear(again->style.gapX, 2.f);
    StyleOverrideClearAll();
    ArenaDelete(a);
}

static void DivInspectorOwnsUpdateEditAndReset() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    win->frameArena = arena;
    Entity<DivInspector> entity = EntityNewState<DivInspector>(&app);
    Ctx cx = {&app, win, arena, entity.id};
    DivInspector* inspector = entity.Get(&app);

    InspectorPick pick;
    pick.id = 77;
    pick.style.gapX = 2;
    pick.style.gapY = 2;
    pick.style.radius = 3;
    inspector->UpdateInspectedElement(pick, &cx);
    utassert(inspector->inspectorId == 77);
    utassert(inspector->jsonInput.kind == InputKind::Textarea);
    utassert(
        base::StrEq(InputValue(&inspector->jsonInput), inspector->applied));
    utassert(len(InputValue(&inspector->jsonInput)) > 0);

    utassert(inspector->EditJson(StrL("{ \"gap\": 9 }"), &cx));
    utassert(inspector->error.s == nullptr);
    El* edited = Div(arena)->Gap(2)->Radius(3);
    edited->clickId = 77;
    StyleOverrideApply(edited);
    utassertnear(edited->style.gapX, 9.f);
    // The JSON named no radius, so the element keeps its own.
    utassertnear(edited->style.radius, 3.f);

    utassert(!inspector->EditJson(StrL("{ \"gap\": \"wide\" }"), &cx));
    utassert(inspector->error.s != nullptr);
    inspector->Reset(&cx);
    utassert(inspector->error.s == nullptr);
    utassert(
        base::StrEq(InputValue(&inspector->jsonInput), inspector->applied));
    El* reset = Div(arena)->Gap(2);
    reset->clickId = 77;
    StyleOverrideApply(reset);
    utassertnear(reset->style.gapX, 2.f);

    // A new inspected identity reloads its independent initial style.
    pick.id = 78;
    pick.style.gapX = 5;
    pick.style.gapY = 5;
    inspector->UpdateInspectedElement(pick, &cx);
    utassert(inspector->inspectorId == 78);
    utassertnear(inspector->initialStyle.gapX, 5.f);
    ClickEvent focus = {};
    DivInspector::OnFocus(inspector, &cx, &focus);
    utassert(inspector->jsonInput.focused);

    StyleOverrideClearAll();
    delete win;
    ArenaDelete(arena);
    EntityDropAll(&app);
}

// inspector.rs accessibility_matches_the_picked_path_and_tracks_focus.
static void AccessibilityMatchesThePickedPathAndTracksFocus() {
    struct Controls {
        FocusHandle focus = {};

        static El* Render(Controls* self, Ctx* cx) {
            Arena* a = cx->a;
            // Same leaf ID, but only the first control has a role. The
            // backgrounds are what lets the picker see a plain box.
            El* row = Div(a)->FlexRow();
            for (int ix = 0; ix < 2; ix++) {
                El* save =
                    Div(a)->Id(StrL("save"))->W(80)->H(80)->Bg(Rgb(1, 1, 1));
                if (ix == 0) {
                    save->Role(AccessibilityRole::Button)
                        ->AriaLabel(StrL("Save"))
                        ->TrackFocus(self->focus)
                        ->TabStop(true)
                        ->Child(Div(a)->W(20)->H(20)->Bg(Rgb(2, 2, 2)));
                }
                row->Child(
                    Div(a)->Id(ElementIdInteger(a, (uint64_t)ix))->Child(save));
            }
            return row;
        }
    };
    App* app = TestAppNew();
    component::Init(app);
    Entity<Controls> entity = EntityNew<Controls>(app);
    entity.Get(app)->focus = FocusHandleNew(app);
    Window* win = TestWindowOpen(app, entity, 1000, 300);
    WindowToggleInspector(win);
    auto pick = [&](float x, float y) {
        WindowInspectorPick(win, true);
        TestSimulateMouseDown(win, {x, y});
        TestSimulateMouseUp(win, {x, y});
        utassert(win->inspector.hasPick && !win->inspector.picking);
    };
    Arena* a = ArenaNew();
    InspectorAccessibilityNode node;
    auto read = [&]() {
        AccessibilitySnapshot snapshot =
            AccessibilitySnapshot::Read(a, win->accessibility, win->focusId,
                                        win->inspector.pick.accessibilityPath);
        const InspectorAccessibilityNode* picked = snapshot.PickedNode();
        node = picked ? *picked : InspectorAccessibilityNode{};
        return picked != nullptr;
    };
    pick(40, 40);
    utassert(read());
    utassert(node.role == AccessibilityRole::Button);
    utassert(StrEq(node.label, StrL("Save")));
    utassert(node.focusable && !node.focused);
    TestFocus(win, entity.Get(app)->focus);
    utassert(read() && node.focused);

    // The anonymous child must not borrow its parent's node.
    pick(10, 10);
    utassertnear(win->inspector.pick.bounds.w, 20.f);
    utassert(!read());

    pick(120, 40);
    utassertnear(win->inspector.pick.bounds.x, 80.f);
    utassert(!read());
    ArenaDelete(a);
    TestAppFree(app);
}

static AccessibilityNode* AddNode(Vec<AccessibilityNode>& nodes, uint32_t id,
                                  int parent, AccessibilityRole role,
                                  const char* label = nullptr) {
    AccessibilityNode node;
    node.id = id;
    node.parent = parent;
    node.info.role = role;
    if (label) node.info.label = Str(label);
    VecAppend(nodes, node);
    return &nodes[len(nodes) - 1];
}

static bool HasDetail(const InspectorAccessibilityNode* node,
                      AccessibilityDetailKind kind, const char* text) {
    for (const AccessibilityDetail& detail : node->details) {
        if (detail.kind == kind && StrEq(detail.text, Str(text))) return true;
    }
    return false;
}

static bool HasDetail(const InspectorAccessibilityNode* node,
                      AccessibilityDetailKind kind, bool on) {
    for (const AccessibilityDetail& detail : node->details) {
        if (detail.kind == kind && detail.on == on) return true;
    }
    return false;
}

// inspector.rs
// accessibility_snapshot_parses_tree_focus_order_unlabeled_and_details, over
// the window's nodes rather than their JSON. They have no keyboard shortcut.
static void AccessibilitySnapshotReadsTreeFocusOrderUnlabeledAndDetails() {
    using Role = AccessibilityRole;
    using Kind = AccessibilityDetailKind;
    const int kFocus = 40;
    Vec<AccessibilityNode> nodes;
    AddNode(nodes, 1, -1, Role::Window, "Demo");
    AddNode(nodes, 2, 0, Role::Toolbar);
    AccessibilityNode* node = AddNode(nodes, 3, 1, Role::Button, "Save");
    node->elementName = StrL("save-btn");
    node->info.description = StrL("Save document");
    node->actions = AccessibilityActionDefault | AccessibilityActionFocus;
    node = AddNode(nodes, 4, 1, Role::Button);
    node->actions = AccessibilityActionDefault | AccessibilityActionFocus;
    node = AddNode(nodes, 5, 0, Role::ListBox, "Results");
    node->info.hasExpanded = node->info.expanded = true;
    node->actions = AccessibilityActionFocus;
    node->focusId = kFocus;
    node = AddNode(nodes, 6, 4, Role::ListBoxOption, "First item");
    node->info.hasSelected = node->info.selected = true;
    node->info.activeDescendant = true;
    node = AddNode(nodes, 7, 0, Role::Slider, "Volume");
    node->info.hasNumericValue = true;
    node->info.hasMinNumericValue = node->info.hasMaxNumericValue = true;
    node->info.numericValue = 50;
    node->info.maxNumericValue = 100;
    // Not under the focused node, so its claim to be active does not count.
    node->info.activeDescendant = true;
    node = AddNode(nodes, 9, 0, Role::Button);
    node->actions = AccessibilityActionFocus;
    node->inspectorChrome = true;
    AddNode(nodes, 10, 7, Role::Label, "Inspector")->inspectorChrome = true;

    Arena* a = ArenaNew();
    AccessibilitySnapshot snapshot =
        AccessibilitySnapshot::Read(a, nodes, kFocus, 0);
    const struct {
        Role role;
        int depth;
    } expected[] = {{Role::Window, 0},  {Role::Toolbar, 1},
                    {Role::Button, 2},  {Role::Button, 2},
                    {Role::ListBox, 1}, {Role::ListBoxOption, 2},
                    {Role::Slider, 1}};
    utassert(len(snapshot.nodes) == 7);
    for (int i = 0; i < 7 && i < len(snapshot.nodes); i++) {
        utassert(snapshot.nodes[i].role == expected[i].role);
        utassert(snapshot.nodes[i].depth == expected[i].depth);
    }
    utassert(snapshot.focusableCount == 3);
    utassert(snapshot.unlabeledCount == 1);

    const InspectorAccessibilityNode* save = snapshot.NodeByAccesskitId(3);
    utassert(save && save->focusOrder == 1 && !save->IsUnlabeledControl());
    utassert(StrEq(save->elementId, StrL("save-btn")));
    utassert(HasDetail(save, Kind::Description, "Save document"));
    utassert(HasDetail(save, Kind::Actions, "Click, Focus"));

    const InspectorAccessibilityNode* unlabeled = snapshot.NodeByAccesskitId(4);
    utassert(unlabeled && unlabeled->focusOrder == 2);
    utassert(unlabeled->IsUnlabeledControl());
    utassert(!snapshot.NodeByAccesskitId(2)->IsUnlabeledControl());

    const InspectorAccessibilityNode* list = snapshot.NodeByAccesskitId(5);
    utassert(list && list->focused && !list->activeDescendant);
    utassert(list->focusOrder == 3 && HasDetail(list, Kind::Expanded, true));

    const InspectorAccessibilityNode* option = snapshot.NodeByAccesskitId(6);
    utassert(option && !option->focused && option->activeDescendant);
    utassert(HasDetail(option, Kind::Selected, true));
    utassert(snapshot.FocusedNode() == option);

    const InspectorAccessibilityNode* slider = snapshot.NodeByAccesskitId(7);
    utassert(slider && !slider->activeDescendant);
    utassert(HasDetail(slider, Kind::Value, "50 (0–100)"));

    // What decides whether the panel draws again.
    utassert(snapshot.Equals(AccessibilitySnapshot::Read(a, nodes, kFocus, 0)));
    utassert(!snapshot.Equals(AccessibilitySnapshot::Read(a, nodes, 0, 0)));
    ArenaDelete(a);
}

// inspector.rs
// accessibility_inspector_selection_tracks_clicked_and_focused_nodes.
static void AccessibilityInspectorSelectionTracksClickedAndFocusedNodes() {
    Vec<AccessibilityNode> nodes;
    AddNode(nodes, 1, -1, AccessibilityRole::Window);
    AddNode(nodes, 2, 0, AccessibilityRole::Button, "First")->focusId = 7;
    AddNode(nodes, 3, 0, AccessibilityRole::Button, "Second")->focusId = 8;
    Arena* a = ArenaNew();
    AccessibilitySnapshot snapshot =
        AccessibilitySnapshot::Read(a, nodes, 7, 0);
    AccessibilityInspector inspector;
    // The focused node when nothing is picked or selected.
    const InspectorAccessibilityNode* node = inspector.InspectedNode(snapshot);
    utassert(node && node->accesskitId == 2);
    // Selecting a row in the tree inspects that row.
    inspector.selectedAccesskitId = 3;
    node = inspector.InspectedNode(snapshot);
    utassert(node && node->accesskitId == 3);
    // A picked element without a node leaves nothing to show.
    inspector.selectedAccesskitId = 0;
    inspector.hasPick = true;
    utassert(!inspector.InspectedNode(snapshot));
    ArenaDelete(a);
}

// inspector.rs
// accessibility_snapshot_tracks_window_tree_focus_and_excludes_inspector_chrome.
static void AccessibilitySnapshotTracksWindowFocusAndExcludesInspector() {
    struct Screen {
        FocusHandle first = {};
        FocusHandle second = {};

        static El* Render(Screen* self, Ctx* cx) {
            Arena* a = cx->a;
            El* toolbar = Div(a)
                              ->Id(StrL("toolbar"))
                              ->Role(AccessibilityRole::Toolbar)
                              ->FlexRow();
            toolbar->Child(Div(a)
                               ->Id(StrL("save"))
                               ->Role(AccessibilityRole::Button)
                               ->AriaLabel(StrL("Save"))
                               ->TrackFocus(self->first)
                               ->TabStop(true)
                               ->W(80)
                               ->H(80));
            toolbar->Child(Div(a)
                               ->Id(StrL("icon-only"))
                               ->Role(AccessibilityRole::Button)
                               ->TrackFocus(self->second)
                               ->TabStop(true)
                               ->W(40)
                               ->H(40));
            return Div(a)->FlexRow()->H(900)->Child(toolbar)->Child(
                Inspector::New(cx)->IntoEl());
        }
    };
    Str language = LocaleNow();
    App* app = TestAppNew();
    component::Init(app);
    LocaleSet(StrL("en"));
    Entity<Screen> entity = EntityNew<Screen>(app);
    entity.Get(app)->first = FocusHandleNew(app);
    entity.Get(app)->second = FocusHandleNew(app);
    Window* win = TestWindowOpen(app, entity, 1000, 900);
    WindowToggleInspector(win);
    TestDraw(win);

    Arena* a = ArenaNew();
    auto read = [&]() {
        return AccessibilitySnapshot::Read(a, win->accessibility, win->focusId,
                                           0);
    };
    AccessibilitySnapshot snapshot = read();
    utassert(len(win->accessibility) > len(snapshot.nodes));
    utassert(len(snapshot.nodes) == 3);
    utassert(snapshot.nodes[0].role == AccessibilityRole::Toolbar);
    utassert(StrEq(snapshot.nodes[1].label, StrL("Save")));
    utassert(StrEq(snapshot.nodes[1].elementId, StrL("save")));
    utassert(snapshot.nodes[1].focusOrder == 1);
    utassert(!snapshot.nodes[2].label.s && snapshot.nodes[2].focusOrder == 2);
    utassert(snapshot.focusableCount == 2 && snapshot.unlabeledCount == 1);
    utassert(!snapshot.FocusedNode());

    TestFocus(win, entity.Get(app)->first);
    snapshot = read();
    const InspectorAccessibilityNode* focused = snapshot.FocusedNode();
    utassert(focused && focused->focusOrder == 1);
    TestFocus(win, entity.Get(app)->second);
    snapshot = read();
    focused = snapshot.FocusedNode();
    utassert(focused && focused->IsUnlabeledControl());
    utassert(focused && focused->focusOrder == 2);

    // The tab itself: a row per node, which a click selects, and the focus
    // order without the toolbar.
    WindowInspectorPick(win, false);
    TestDraw(win);
    auto clickNode = [&](AccessibilityRole role, const char* label) {
        for (const AccessibilityNode& node : win->accessibility) {
            if (node.inspectorChrome && node.info.role == role &&
                StrEq(node.info.label, Str(label))) {
                TestSimulateClick(win, {node.bounds.x + node.bounds.w / 2,
                                        node.bounds.y + node.bounds.h / 2});
                TestRunUntilParked(app);
                // One frame to publish the tree and one to list it.
                TestDraw(win);
                TestAdvanceClock(app, 20);
                TestDraw(win);
                return true;
            }
        }
        return false;
    };
    utassert(clickNode(AccessibilityRole::Tab, "Accessibility"));
    auto drawn = [&](const InspectorAccessibilityNode& node) {
        for (const HitRect& hit : win->paint.hits) {
            // A row spans the panel, unlike a tab with the same argument.
            if (hit.bounds.w > 200 && hit.listener.arg == (int64_t)node
                                                              .accesskitId) {
                return true;
            }
        }
        return false;
    };
    utassert(drawn(snapshot.nodes[0]) && drawn(snapshot.nodes[1]));
    utassert(clickNode(AccessibilityRole::Tab, "Focus order"));
    utassert(!drawn(snapshot.nodes[0]) && drawn(snapshot.nodes[1]));
    ArenaDelete(a);
    TestAppFree(app);
    LocaleSet(language);
}

void TestInspector() {
    TestSuite("inspector");
    WhatComesOutReadsBackIn();
    AnEditNamesOnlyWhatItChanged();
    ABadValueIsAnError();
    AnOverridePatchesOnlyWhatItNamed();
    DivInspectorOwnsUpdateEditAndReset();
    AccessibilityMatchesThePickedPathAndTracksFocus();
    AccessibilitySnapshotReadsTreeFocusOrderUnlabeledAndDetails();
    AccessibilityInspectorSelectionTracksClickedAndFocusedNodes();
    AccessibilitySnapshotTracksWindowFocusAndExcludesInspector();
}
