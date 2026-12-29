/* Ported from crates/base/src/tree.rs.
 *
 * The four action handlers there are a few lines each over the selection and
 * the selected entry's folder state. This is that table. */

#include "Test.h"

// The chord, resolved in the tree's context, read as what the tree does.
static TreeAction ForChord(const char* spec) {
    TreeInitKeys();
    KeyChord c = {};
    utassert(KeyChordParse(Str(spec), &c));
    uint32_t ctx = KeyContextOf(TreeContext());
    return TreeActionOf(KeymapMatch(c, &ctx, 1).action);
}

static void TheKeyTable() {
    utassert(ForChord("up") == TreeAction::SelectPrev);
    utassert(ForChord("down") == TreeAction::SelectNext);
    utassert(ForChord("left") == TreeAction::Collapse);
    utassert(ForChord("right") == TreeAction::Expand);
    utassert(ForChord("home") == TreeAction::SelectFirst);
    utassert(ForChord("end") == TreeAction::SelectLast);
    // Confirm has a handler in the tree (on_action_confirm, which toggles the
    // selected folder); enter is what carries it, as it does for the list.
    utassert(ForChord("enter") == TreeAction::Confirm);
    utassert(ForChord("space") == TreeAction::None);
}

static void TheSelectionWraps() {
    utassert(TreeSelectNext(0, 4) == 1);
    utassert(TreeSelectNext(3, 4) == 0);
    utassert(TreeSelectPrev(1, 4) == 0);
    utassert(TreeSelectPrev(0, 4) == 3);
}

static void TheFirstArrowKeySelectsFromTheMatchingEnd() {
    utassert(TreeSelectPrev(-1, 4) == 3);
    utassert(TreeSelectNext(-1, 4) == 0);

    App* app = TestAppNew();
    Ctx cx = {app};
    TreeState tree;
    TreeAddItem(&tree, StrL("a"), StrL("a"), -1);
    TreeAddItem(&tree, StrL("b"), StrL("b"), -1);
    TreeAddItem(&tree, StrL("c"), StrL("c"), -1);
    TreeRebuild(&tree);
    TreePerform(&tree, &cx, TreeAction::SelectNext);
    utassert(tree.selected == 0);
    TreePerform(&tree, &cx, TreeAction::SelectPrev);
    utassert(tree.selected == 2);
    tree.selected = -1;
    TreePerform(&tree, &cx, TreeAction::SelectPrev);
    utassert(tree.selected == 2);
    TreeSetItems(&tree, &cx, nullptr, 0);
    TreePerform(&tree, &cx, TreeAction::SelectNext);
    utassert(tree.selected == -1);
    TestAppFree(app);
}

static void AnEmptyTreeHasNothingToSelect() {
    utassert(TreeSelectPrev(-1, 0) == -1);
    utassert(TreeSelectNext(-1, 0) == -1);
    // One entry is its own neighbour in both directions.
    utassert(TreeSelectPrev(0, 1) == 0);
    utassert(TreeSelectNext(0, 1) == 0);
}

static void LeftAndRightEachActInOneDirectionOnly() {
    // Left closes what is open; it does not open what is closed.
    utassert(TreeCollapses(true, true));
    utassert(!TreeCollapses(true, false));
    // Right opens what is closed; it does not close what is open.
    utassert(TreeExpands(true, false));
    utassert(!TreeExpands(true, true));
    // Neither touches a leaf.
    utassert(!TreeCollapses(false, true));
    utassert(!TreeExpands(false, false));
}

// A root with two children, the second of which has one of its own.
static void Seed(TreeState* s) {
    int root = TreeAddItem(s, StrL("root"), StrL("root"), -1);
    TreeAddItem(s, StrL("a"), StrL("a"), root);
    int b = TreeAddItem(s, StrL("b"), StrL("b"), root);
    TreeAddItem(s, StrL("b1"), StrL("b1"), b);
    int other = TreeAddItem(s, StrL("other"), StrL("other"), -1);
    (void)other;
    TreeRebuild(s);
}

static void OnlyOpenFoldersPutTheirChildrenOnScreen() {
    TreeState s;
    Seed(&s);
    // Everything starts closed, so the two roots are the whole list.
    utassert(len(s.entries) == 2);
    utassert(TreeIndexOf(&s, StrL("root")) == 0);
    utassert(TreeIndexOf(&s, StrL("a")) == -1);
    // An item something else calls its parent is a folder; the rest are not.
    utassert(s.items[0].folder);
    utassert(!s.items[1].folder);
    utassert(s.items[3].depth == 2);

    bool expanded = false;
    utassert(TreeToggleExpandAt(&s, 0, &expanded));
    utassert(expanded);
    // The root's own children come in, but not the ones under the folder
    // that is still closed.
    utassert(len(s.entries) == 4);
    utassert(TreeIndexOf(&s, StrL("b")) == 2);
    utassert(TreeIndexOf(&s, StrL("b1")) == -1);
    utassert(TreeIndexOf(&s, StrL("other")) == 3);

    utassert(TreeToggleExpandAt(&s, 2, &expanded));
    utassert(expanded);
    utassert(len(s.entries) == 5);
    utassert(TreeIndexOf(&s, StrL("b1")) == 3);

    // Closing the root takes the whole subtree off screen at once.
    utassert(TreeToggleExpandAt(&s, 0, &expanded));
    utassert(!expanded);
    utassert(len(s.entries) == 2);
}

static void ALeafDoesNotToggle() {
    TreeState s;
    Seed(&s);
    TreeToggleExpandAt(&s, 0, nullptr);
    // Entry 1 is the leaf `a`.
    utassert(!TreeToggleExpandAt(&s, 1, nullptr));
    // And neither does a row that is not there.
    utassert(!TreeToggleExpandAt(&s, 99, nullptr));
    utassert(len(s.entries) == 4);
}

static void RevealOpensEveryFolderAboveIt() {
    TreeState s;
    Seed(&s);
    // `b1` is two folders deep and has no row at all to begin with.
    utassert(TreeIndexOf(&s, StrL("b1")) == -1);
    utassert(TreeRevealItem(&s, StrL("b1")) == 3);
    utassert(s.items[0].expanded);
    utassert(s.items[2].expanded);
    // An id the tree does not hold reveals nothing.
    utassert(TreeRevealItem(&s, StrL("nope")) == -1);
}

static void CollapsingPastTheSelectionPullsItBack() {
    TreeState s;
    Seed(&s);
    TreeRevealItem(&s, StrL("b1"));
    s.selected = 3;
    // The selected row is no longer an entry, so the selection clears
    // instead of landing on a different item.
    TreeToggleExpandAt(&s, 0, nullptr);
    utassert(len(s.entries) == 2);
    utassert(s.selected == -1);
}

// tree.rs revealing_an_item_keeps_the_selected_entry.
static void RevealingAnItemKeepsTheSelectedEntry() {
    TreeState s;
    int docs = TreeAddItem(&s, StrL("docs"), StrL("docs"), -1);
    int guide = TreeAddItem(&s, StrL("docs/guide"), StrL("guide"), docs);
    TreeAddItem(&s, StrL("docs/guide/a"), StrL("a"), guide);
    TreeAddItem(&s, StrL("src"), StrL("src"), -1);
    TreeRebuild(&s);
    s.selected = 1;
    utassert(StrEq(TreeEntryItem(&s, s.selected)->id, "src"));
    // Expanding the earlier root inserts entries before the selected one.
    TreeRevealItem(&s, StrL("docs/guide/a"));
    utassert(len(s.entries) == 4);
    utassert(s.selected >= 0);
    utassert(StrEq(TreeEntryItem(&s, s.selected)->id, "src"));
}

struct RevealDraws {
    int draws = 0;

    static El* Render(RevealDraws*, Ctx* cx) { return Div(cx->a); }

    static void OnNotify(RevealDraws* self, Ctx*, const EntityId*) {
        self->draws++;
    }
};

// tree.rs revealing_an_item_draws_the_tree_again.
static void RevealingAnItemDrawsTheTreeAgain() {
    App* app = TestAppNew();
    Entity<TreeState> state = EntityNewState<TreeState>(app);
    TreeState* s = state.Get(app);
    int docs = TreeAddItem(s, StrL("docs"), StrL("docs"), -1);
    TreeAddItem(s, StrL("docs/a"), StrL("a"), docs);
    TreeRebuild(s);

    Entity<RevealDraws> observer = EntityNew<RevealDraws>(app);
    ObserveTo(app, state, observer, &RevealDraws::OnNotify);

    Ctx cx = {app, nullptr, nullptr, state.id};
    for (int expected = 1; expected <= 2; expected++) {
        TreeRevealItem(s, &cx, StrL("docs/a"), ScrollStrategy::Top);
        utassert(observer.Get(app)->draws == expected);
    }
    TestAppFree(app);
}

static void EntriesExposeItemDepthAndInteractionState() {
    TreeState s;
    Seed(&s);
    TreeToggleExpandAt(&s, 0, nullptr);
    TreeEntry root = TreeEntryAt(&s, 0);
    TreeEntry child = TreeEntryAt(&s, 1);
    utassert(root.item && root.IsRoot() && root.IsFolder());
    utassert(root.IsExpanded() && !root.IsDisabled());
    utassert(child.item && child.depth == 1 && !child.IsRoot());
    utassert(!TreeEntryAt(&s, 99).item);

    TreeEntryState state = {true, false};
    utassert(state.IsSelected());
    utassert(!state.IsRightClicked());
}

static void ReplacingItemsResetsBothInteractionIndices() {
    TreeState s;
    Seed(&s);
    s.selected = 1;
    s.rightClicked = 0;
    TreeItem only;
    only.id = StrL("Cargo.toml");
    only.label = only.id;
    TreeSetItems(&s, nullptr, &only, 1);
    utassert(len(s.items) == 1 && len(s.entries) == 1);
    utassert(s.selected == -1 && s.rightClicked == -1);
    utassert(base::StrEq(TreeEntryAt(&s, 0).item->id, StrL("Cargo.toml")));
}

static void TheStateOwnsTheStringsItIsGiven() {
    // LoadDir used to StrDup into TreeAddItem, which stored the pointers
    // as handed in; nothing freed them. The state now copies, so a stack
    // buffer is enough and overwriting it must not change the row.
    TreeState s;
    TempStr id = StrDupTemp(StrL("root"));
    TempStr label = StrDupTemp(StrL("Root"));
    utassert(TreeAddItem(&s, id, label, -1) == 0);
    id.s[0] = 'X';
    label.s[0] = 'Y';
    utassert(base::StrEq(s.items[0].id, StrL("root")));
    utassert(base::StrEq(s.items[0].label, StrL("Root")));

    TreeItem only = {};
    only.id = StrL("Cargo.toml");
    only.label = only.id;
    TreeSetItems(&s, nullptr, &only, 1);
    utassert(len(s.items) == 1);
    utassert(base::StrEq(s.items[0].id, StrL("Cargo.toml")));
    utassert(base::StrEq(s.items[0].label, StrL("Cargo.toml")));
}

static void SelectingHiddenItemExpandsItsAncestors() {
    TreeState s;
    Seed(&s);
    utassert(TreeIndexOf(&s, StrL("b1")) == -1);
    TreeSetSelectedItem(&s, nullptr, StrL("b1"));
    utassert(s.selected == 3);
    utassert(base::StrEq(TreeEntryItem(&s, s.selected)->id, StrL("b1")));
    utassert(s.items[0].expanded && s.items[2].expanded);
    TreeSetSelectedItem(&s, nullptr, {});
    utassert(s.selected == -1);
}

// revealing_item_under_later_root_keeps_other_subtrees (#3265): revealing an
// item under the second root opens only its ancestors, and the first root's
// open subtree keeps its rows and its own closed folder.
static void RevealingUnderALaterRootKeepsOtherSubtrees() {
    TreeState s;
    int docs = TreeAddItem(&s, StrL("docs"), StrL("docs"), -1);
    int guide = TreeAddItem(&s, StrL("docs/guide"), StrL("guide"), docs);
    TreeAddItem(&s, StrL("docs/guide/a"), StrL("a"), guide);
    int src = TreeAddItem(&s, StrL("src"), StrL("src"), -1);
    int ui = TreeAddItem(&s, StrL("src/ui"), StrL("ui"), src);
    TreeAddItem(&s, StrL("src/ui/tree.rs"), StrL("tree.rs"), ui);
    s.items[docs].expanded = true;
    TreeRebuild(&s);
    utassert(len(s.entries) == 3);

    utassert(TreeRevealItem(&s, StrL("src/ui/tree.rs")) == 4);
    const char* ids[] = {"docs", "docs/guide", "src", "src/ui",
                         "src/ui/tree.rs"};
    const int depths[] = {0, 1, 0, 1, 2};
    utassert(len(s.entries) == 5);
    for (int i = 0; i < 5 && i < len(s.entries); i++) {
        TreeEntry e = TreeEntryAt(&s, i);
        utassert(e.item && StrEq(e.item->id, Str(ids[i])));
        utassert(e.depth == depths[i]);
    }
    utassert(TreeEntryAt(&s, 0).IsFolder());
    utassert(!s.items[guide].expanded);

    utassert(TreeToggleExpandAt(&s, 1, nullptr));
    utassert(TreeIndexOf(&s, StrL("docs/guide/a")) == 2);
}

static El* PlainTreeRow(void*, Ctx* cx, int, const TreeEntry&, TreeEntryState) {
    return Div(cx->a)->W(kFill)->H(24);
}

// uniform_list virtualizes at prepaint from the bounds layout gave it. The
// tree builds its rows before layout with the height its box had last frame
// -- 320 for a tree with no height before it has been laid out -- and a box
// that comes out another height binds its rows again at prepaint, so even
// the first frame's rows are the ones the box less its padding shows.
static void ATreeWithoutAHeightFillsItsBox() {
    App app;
    Window win;
    win.app = &app;
    Arena* a = ArenaNew();
    Ctx cx{&app, &win, a, {}};
    Entity<TreeState> state = EntityNewState<TreeState>(&app);
    TreeState* s = state.Get(&app);
    for (int i = 0; i < 100; i++) {
        char id[16];
        snprintf(id, sizeof(id), "n%d", i);
        TreeAddItem(s, Str(id), Str(id), -1);
    }
    TreeRebuild(s);

    PaintCtx paint = {};
    auto frame = [&](Str name, float fixed) {
        a->Reset();
        El* box = TreeList::New(&cx, name, state, fixed, &PlainTreeRow, nullptr)
                      ->Pad(4);
        El* col = Div(a)->FlexCol()->W(200)->H(400)->Child(box);
        LayoutEl(nullptr, col, 0, 0, 200, 400, 14, Rgba{});
        if (box->prePaint) {
            box->prePaint(&paint, box, box->customUser);
        }
        return box;
    };

    El* box = frame(StrL("fill"), 0);
    utassertnear(s->viewportH, 400.f - 8.f);
    utassertnear(box->h, 400.f);
    frame(StrL("fill"), 0);
    utassertnear(s->viewportH, 400.f - 8.f);

    box = frame(StrL("fixed"), 200);
    utassertnear(s->viewportH, 200.f - 8.f);
    utassertnear(box->h, 200.f);
    frame(StrL("fixed"), 200);
    utassertnear(s->viewportH, 200.f - 8.f);

    // Without a window there is no last frame to read: the tree builds with
    // the number it has.
    Ctx bare{&app, nullptr, a, {}};
    a->Reset();
    TreeList::New(&bare, StrL("bare"), state, 0, &PlainTreeRow, nullptr);
    utassertnear(s->viewportH, 320.f);

    ArenaDelete(a);
    EntityDropAll(&app);
}

// tree.rs headless row interaction tests. The row is the click target; its
// content can be dragged.
struct TreeClickView {
    Entity<TreeState> state;
    bool draggable = false;
    El* box = nullptr;

    static El* Row(void* user, Ctx* cx, int, const TreeEntry&, TreeEntryState) {
        TreeClickView* self = (TreeClickView*)user;
        El* row = Div(cx->a)->W(kFill)->H(34);
        if (self && self->draggable) {
            row->OnDrag(StrL("tree-entry"));
        }
        return row;
    }

    static El* Render(TreeClickView* self, Ctx* cx) {
        self->box = TreeList::New(cx, StrL("tree"), self->state, 200,
                                  &TreeClickView::Row, self);
        return self->box;
    }
};

static Point TreeRowCenter(TreeClickView* view) {
    El* rows = view && view->box ? view->box->first : nullptr;
    El* row = rows ? rows->first : nullptr;
    utassert(row != nullptr);
    if (row && row->h < 1.f && row->first) {
        row = row->first;
    }
    if (!row) {
        return {};
    }
    Bounds b = row->Bounds();
    return {b.x + b.w / 2.f, b.y + b.h / 2.f};
}

static TreeClickView* OpenClickTree(App* app, bool draggable, bool disabled,
                                    Window** winOut) {
    Entity<TreeState> state = EntityNewState<TreeState>(app);
    TreeState* s = state.Get(app);
    int root = TreeAddItem(s, StrL("src"), StrL("src"), -1);
    TreeAddItem(s, StrL("src/lib.rs"), StrL("lib.rs"), root);
    if (disabled) {
        s->items[root].disabled = true;
    }
    TreeRebuild(s);
    Entity<TreeClickView> view = EntityNew<TreeClickView>(app);
    TreeClickView* live = view.Get(app);
    live->state = state;
    live->draggable = draggable;
    *winOut = TestWindowOpen(app, view, 320, 240);
    TestDraw(*winOut);
    return live;
}

static void TheFocusHandleTellsWhetherTheTreeHasFocus() {
    App* app = TestAppNew();
    Window* win = nullptr;
    TreeClickView* view = OpenClickTree(app, false, false, &win);
    TreeState* s = view->state.Get(app);
    FocusHandle focus = s->FocusHandleOf(app);
    utassert(focus.IsValid() && !FocusHandleIsFocused(win, focus));

    TestSimulateClick(win, TreeRowCenter(view));
    utassert(FocusHandleIsFocused(win, focus));
    TestSimulateKeystrokes(win, "down");
    utassert(s->selected == 1);
    TestAppFree(app);
}

static void EntriesSelectAndToggleOnClickNotMouseDown() {
    App* app = TestAppNew();
    Window* win = nullptr;
    TreeClickView* view = OpenClickTree(app, false, false, &win);
    TreeState* s = view->state.Get(app);
    Point entry = TreeRowCenter(view);

    TestSimulateMouseDown(win, entry, MouseButton::Left);
    utassert(s->selected < 0);
    utassert(len(s->entries) == 1);

    TestSimulateMouseUp(win, {10.f, 500.f}, MouseButton::Left);
    utassert(s->selected < 0);

    entry = TreeRowCenter(view);
    TestSimulateClick(win, entry);
    utassert(s->selected == 0);
    utassert(len(s->entries) == 2);
    TestAppFree(app);
}

static void DraggingAnEntryDoesNotSelectOrToggleIt() {
    App* app = TestAppNew();
    Window* win = nullptr;
    TreeClickView* view = OpenClickTree(app, true, false, &win);
    TreeState* s = view->state.Get(app);
    Point entry = TreeRowCenter(view);

    TestSimulateMouseDown(win, entry, MouseButton::Left);
    TestSimulateMouseMove(win, {entry.x + 8.f, entry.y}, true,
                          MouseButton::Left);
    TestDraw(win);
    TestSimulateMouseUp(win, entry, MouseButton::Left);
    utassert(s->selected < 0);
    utassert(len(s->entries) == 1);
    TestAppFree(app);
}

static void RightClickNeitherSelectsNorToggles() {
    App* app = TestAppNew();
    Window* win = nullptr;
    TreeClickView* view = OpenClickTree(app, false, false, &win);
    TreeState* s = view->state.Get(app);
    Point entry = TreeRowCenter(view);

    TestSimulateMouseDown(win, entry, MouseButton::Right);
    TestSimulateMouseUp(win, entry, MouseButton::Right);
    utassert(s->rightClicked == 0);
    utassert(s->selected < 0);
    utassert(len(s->entries) == 1);
    TestAppFree(app);
}

// tree.rs clicking_an_entry_clears_the_right_clicked_highlight.
static void ClickingAnEntryClearsTheRightClickedHighlight() {
    App* app = TestAppNew();
    Entity<TreeState> state = EntityNewState<TreeState>(app);
    TreeState* s = state.Get(app);
    TreeAddItem(s, StrL("src"), StrL("src"), -1);
    TreeAddItem(s, StrL("readme"), StrL("readme"), -1);
    TreeRebuild(s);
    Entity<TreeClickView> view = EntityNew<TreeClickView>(app);
    TreeClickView* live = view.Get(app);
    live->state = state;
    Window* win = TestWindowOpen(app, view, 320, 240);
    TestDraw(win);

    Point folder = TreeRowCenter(live);
    TestSimulateMouseDown(win, folder, MouseButton::Right);
    utassert(s->rightClicked == 0);

    El* rows = live->box ? live->box->first : nullptr;
    El* leafRow = rows && rows->first ? rows->first->next : nullptr;
    utassert(leafRow != nullptr);
    if (leafRow && leafRow->h < 1.f && leafRow->first) {
        leafRow = leafRow->first;
    }
    Bounds leaf = leafRow ? leafRow->Bounds() : Bounds{};
    TestSimulateClick(win, {leaf.x + leaf.w / 2.f, leaf.y + leaf.h / 2.f});
    utassert(s->selected == 1);
    utassert(s->rightClicked == -1);
    TestAppFree(app);
}

struct CompactTree {
    Entity<TreeState> state;
    static El* Row(void*, Ctx* cx, int, const TreeEntry&, TreeEntryState) {
        return Div(cx->a)->W(kFill)->H(20);
    }
    static El* Render(CompactTree* self, Ctx* cx) {
        return Div(cx->a)
            ->SizeFull()
            ->Child(TreeList::New(cx, StrL("tree"), self->state, 100,
                                  &CompactTree::Row, nullptr)
                        ->W(200));
    }
};

// tree.rs clicking_outside_the_tree_clears_the_right_clicked_highlight.
static void ClickingOutsideTheTreeClearsTheRightClickedHighlight() {
    App* app = TestAppNew();
    Entity<TreeState> state = EntityNewState<TreeState>(app);
    TreeState* s = state.Get(app);
    TreeAddItem(s, StrL("src"), StrL("src"), -1);
    TreeRebuild(s);
    Entity<CompactTree> compact = EntityNew<CompactTree>(app);
    compact.Get(app)->state = state;
    // 200x100 tree in a larger frame, so (400, 300) is outside it.
    Window* win = TestWindowOpen(app, compact, 800, 600);
    TestDraw(win);

    TestSimulateMouseDown(win, {100.f, 10.f}, MouseButton::Right);
    utassert(s->rightClicked == 0);
    TestDraw(win);
    TestSimulateMouseDown(win, {400.f, 300.f}, MouseButton::Left);
    utassert(s->rightClicked == -1);
    TestAppFree(app);
}

static bool TreeEntryVisible(const TreeState* s, int ix) {
    VirtualRange range = VirtualListVisibleRows(len(s->entries), s->rowH,
                                                s->scrollY, s->viewportH);
    return ix >= range.first && ix < range.end;
}

static bool TreeOnlySelected(const TreeState* s, int ix) {
    Vec<int> got;
    TreeSelectedIndices(s, &got);
    return len(got) == 1 && got[0] == ix;
}

// tree.rs home_and_end_select_the_first_and_last_enabled_entry.
static void HomeAndEndSelectTheFirstAndLastEnabledEntry() {
    for (int multiple = 0; multiple < 2; multiple++) {
        App* app = TestAppNew();
        Entity<TreeState> state = EntityNewState<TreeState>(app);
        TreeState* s = state.Get(app);
        s->rowH = 20;
        TreeSetMultiple(s, multiple != 0);
        for (int i = 0; i < 10; i++) {
            TempStr id = fmt("leaf-%d", i);
            TempStr label = fmt("leaf %d", i);
            TreeAddItem(s, id, label, -1);
        }
        s->items[0].disabled = true;
        s->items[8].declaredFolder = true;
        TreeAddItem(s, StrL("src/lib.rs"), StrL("lib.rs"), 8);
        s->items[9].disabled = true;
        TreeRebuild(s);
        Entity<CompactTree> compact = EntityNew<CompactTree>(app);
        compact.Get(app)->state = state;
        Window* win = TestWindowOpen(app, compact, 800, 600);
        Ctx cx = {app, win, win->frameArena, state.id};
        const int both[] = {2, 3};
        TreeSetSelectedIndices(s, &cx, both, 2);
        FocusHandle focus = s->FocusHandleOf(app);
        WindowSetFocusId(win, focus.id);
        TestDraw(win);
        utassert(!TreeEntryVisible(s, 8));

        TestSimulateKeystrokes(win, "end");
        TestDraw(win);
        utassert(TreeOnlySelected(s, 8));
        utassert(TreeEntryVisible(s, 8));

        TestSimulateKeystrokes(win, "home");
        TestDraw(win);
        utassert(TreeOnlySelected(s, 1));
        utassert(TreeEntryVisible(s, 1));
        TestAppFree(app);
    }
}

static void ClickingADisabledEntryDoesNothing() {
    App* app = TestAppNew();
    Window* win = nullptr;
    TreeClickView* view = OpenClickTree(app, false, true, &win);
    TreeState* s = view->state.Get(app);
    Point entry = TreeRowCenter(view);

    TestSimulateClick(win, entry);
    utassert(s->selected < 0);
    utassert(len(s->entries) == 1);
    TestAppFree(app);
}

struct TreeKeyboardMenuRoot {
    Entity<TreeState> tree = {};
    Entity<PopupMenuState> submenu[2] = {};
    int menuRuns = 0;
    char openedId = '\0';

    static void CopyName(TreeKeyboardMenuRoot* self, Ctx*, const ClickEvent*,
                         int64_t id) {
        self->menuRuns++;
        self->openedId = (char)id;
    }

    static component::PopupMenu* BuildMenu(void* user, Ctx* cx, int row,
                                           const TreeEntry& entry,
                                           component::PopupMenu* menu) {
        auto* self = (TreeKeyboardMenuRoot*)user;
        auto* copy = component::PopupMenu::New(menu->cx, StrL("copy"))
                         ->Menu(StrL("Name"))
                         ->OnClick(Listen(cx, &TreeKeyboardMenuRoot::CopyName,
                                          entry.item->id.s[0]));
        self->submenu[row] = copy->state;
        return menu->Submenu(StrL("Copy"), copy);
    }

    static El* Render(TreeKeyboardMenuRoot* self, Ctx* cx) {
        return Div(cx->a)
            ->SizeFull()
            ->Child(component::Tree::New(cx, StrL("tree"), self->tree)
                        ->ContextMenu(&TreeKeyboardMenuRoot::BuildMenu, self)
                        ->IntoEl());
    }
};

static TreeKeyboardMenuRoot* OpenTreeWithSubmenus(App* app, Window** win) {
    component::Init(app);
    auto tree = EntityNewState<TreeState>(app);
    TreeState* state = tree.Get(app);
    TreeAddItem(state, StrL("a"), StrL("a"), -1);
    TreeAddItem(state, StrL("b"), StrL("b"), -1);
    TreeRebuild(state);
    state->rowH = 24.f;
    auto entity = EntityNew<TreeKeyboardMenuRoot>(app);
    auto* self = entity.Get(app);
    self->tree = tree;
    *win = TestWindowOpen(app, entity, 320, 240);
    TestDraw(*win);
    return self;
}

static void ChooseCopyName(App* app, Window* win) {
    TestSimulateKeystrokes(win, "down right");
    TestRunUntilParked(app);
    TestDraw(win);
    TestSimulateKeystrokes(win, "enter");
    TestRunUntilParked(app);
}

// crates/component/src/tree.rs a_rows_menu_holds_a_submenu.
static void ARowsMenuHoldsASubmenu() {
    App* app = TestAppNew();
    Window* win = nullptr;
    auto* self = OpenTreeWithSubmenus(app, &win);
    utassert(self->submenu[0].IsValid() && self->submenu[1].IsValid() &&
             self->submenu[0].id != self->submenu[1].id);
    Point press = {10, 36};
    TestSimulateMouseDown(win, press, MouseButton::Right);
    TestSimulateMouseUp(win, press, MouseButton::Right);
    TestRunUntilParked(app);
    TestDraw(win);
    ChooseCopyName(app, win);
    utassert(self->menuRuns == 1 && self->openedId == 'b');
    TestAppFree(app);
}

// crates/component/src/tree.rs shift_f10_opens_the_selected_rows_menu.
static void ShiftF10OpensTheSelectedRowsMenu() {
    App* app = TestAppNew();
    Window* win = nullptr;
    auto* self = OpenTreeWithSubmenus(app, &win);
    TreeState* state = self->tree.Get(app);
    TreeSetSelected(state, nullptr, 1);
    FocusHandle focus = state->FocusHandleOf(app);
    TestFocus(win, focus);
    TestDraw(win);

    TestSimulateKeystrokes(win, "shift-f10");
    TestRunUntilParked(app);
    TestDraw(win);
    ChooseCopyName(app, win);
    utassert(self->menuRuns == 1 && self->openedId == 'b');
    utassert(state->selected == 1 && state->rightClicked == -1);
    utassert(FocusHandleIsFocused(win, focus));
    TestAppFree(app);
}

struct TreeExpansionEvents {
    int calls = 0;

    static void Event(TreeExpansionEvents* self, Ctx*, const TreeEvent*) {
        self->calls++;
    }
};

// tree.rs a_disabled_entry_ignores_keyboard_expansion.
static void ADisabledEntryIgnoresKeyboardExpansion() {
    App* app = TestAppNew();
    auto entity = EntityNewState<TreeExpansionEvents>(app);
    Ctx cx = {app, nullptr, nullptr, entity.id};
    TreeState tree;
    int folder = TreeAddItem(&tree, StrL("src"), StrL("src"), -1);
    tree.items[folder].disabled = true;
    TreeAddItem(&tree, StrL("src/lib.rs"), StrL("lib.rs"), folder);
    TreeRebuild(&tree);
    tree.selected = 0;
    tree.onEvent = ListenTo(entity, &TreeExpansionEvents::Event);
    TreePerform(&tree, &cx, TreeAction::Expand);
    TreePerform(&tree, &cx, TreeAction::Collapse);
    TreePerform(&tree, &cx, TreeAction::Confirm);
    utassert(len(tree.entries) == 1 && !tree.items[folder].expanded);
    utassert(entity.Get(app)->calls == 0);
    TestAppFree(app);
}

// tree.rs arrow_keys_skip_disabled_entries.
static void ArrowKeysSkipDisabledEntries() {
    App* app = TestAppNew();
    Ctx cx = {app};
    TreeState tree;
    TreeAddItem(&tree, StrL("a"), StrL("a"), -1);
    int middle = TreeAddItem(&tree, StrL("b"), StrL("b"), -1);
    tree.items[middle].disabled = true;
    TreeAddItem(&tree, StrL("c"), StrL("c"), -1);
    TreeRebuild(&tree);
    TreePerform(&tree, &cx, TreeAction::SelectNext);
    utassert(tree.selected == 0);
    TreePerform(&tree, &cx, TreeAction::SelectNext);
    utassert(tree.selected == 2);
    TreePerform(&tree, &cx, TreeAction::SelectNext);
    utassert(tree.selected == 0);
    TreePerform(&tree, &cx, TreeAction::SelectPrev);
    utassert(tree.selected == 2);
    TreePerform(&tree, &cx, TreeAction::SelectPrev);
    utassert(tree.selected == 0);
    tree.items[0].disabled = true;
    tree.items[2].disabled = true;
    TreePerform(&tree, &cx, TreeAction::SelectNext);
    utassert(tree.selected == 0);
    TestAppFree(app);
}

// tree.rs the_collapse_arrow_moves_to_the_parent, through the keymap so RTL
// mirrors the keys.
struct CollapseArrowView {
    Entity<TreeState> tree = {};

    static El* Render(CollapseArrowView* self, Ctx* cx) {
        return component::Tree::New(cx, StrL("tree"), self->tree)
            ->IntoEl()
            ->H(200);
    }
};

static void TheCollapseArrowMovesToTheParent() {
    for (bool rtl : {false, true}) {
        App* app = TestAppNew();
        component::Init(app);
        if (rtl) LayoutDirectionSetGlobal(app, LayoutDirection::Rtl);
        const char* collapse = rtl ? "right" : "left";
        const char* expand = rtl ? "left" : "right";
        auto entity = EntityNew<CollapseArrowView>(app);
        entity.Get(app)->tree = EntityNewState<TreeState>(app);
        TreeState* tree = entity.Get(app)->tree.Get(app);
        int a = TreeAddItem(tree, StrL("a"), StrL("a"), -1);
        int b = TreeAddItem(tree, StrL("a/b"), StrL("b"), a);
        TreeAddItem(tree, StrL("a/b/c"), StrL("c"), b);
        int d = TreeAddItem(tree, StrL("d"), StrL("d"), -1);
        TreeAddItem(tree, StrL("d/e"), StrL("e"), d);
        tree->items[a].expanded = true;
        tree->items[b].expanded = true;
        tree->items[d].expanded = true;
        tree->items[d].disabled = true;
        TreeRebuild(tree);
        tree->selected = 2;
        Window* win = TestWindowOpen(app, entity, 300, 300, 1);
        TestFocus(win, tree->FocusHandleOf(app));

        auto press = [&](const char* key, const char* want) {
            TestSimulateKeystrokes(win, key);
            const TreeItem* item = TreeEntryItem(tree, tree->selected);
            utassert(item && StrEq(item->id, want));
        };
        // A leaf goes up.
        press(collapse, "a/b");
        // An open folder closes.
        utassert(tree->items[b].expanded);
        press(collapse, "a/b");
        utassert(!tree->items[b].expanded);
        // A closed folder goes up.
        press(collapse, "a");
        utassert(tree->items[a].expanded);
        // The expand arrow still only expands.
        press(expand, "a");
        press(collapse, "a");
        utassert(!tree->items[a].expanded);
        // A root stays.
        press(collapse, "a");

        // A disabled parent is passed over: with no enabled ancestor the
        // selection stays.
        tree->selected = 2;
        press(collapse, "d/e");
        TestAppFree(app);
    }
}

struct DeclaredFolderEvents {
    int n = 0;
    TreeEventKind kind[8] = {};

    static void Event(DeclaredFolderEvents* self, Ctx*, const TreeEvent* ev) {
        if (!self || !ev || self->n >= 8) return;
        if (!base::StrEq(ev->id, StrL("lazy"))) return;
        self->kind[self->n++] = ev->kind;
    }
};

// tree.rs empty_declared_folder_expands_and_emits_events.
static void AnEmptyDeclaredFolderExpandsAndEmitsEvents() {
    App* app = TestAppNew();
    auto log = EntityNewState<DeclaredFolderEvents>(app);
    Ctx cx = {app, nullptr, nullptr, log.id};
    TreeState tree;
    int parent = TreeAddItem(&tree, StrL("dir"), StrL("dir"), -1);
    TreeAddItem(&tree, StrL("child"), StrL("child"), parent);
    tree.items[parent].declaredFolder = false;
    utassert(TreeItemIsFolder(&tree.items[parent]));
    int leaf = TreeAddItem(&tree, StrL("leaf"), StrL("Leaf"), -1);
    utassert(!TreeItemIsFolder(&tree.items[leaf]));

    TreeSetItems(&tree, &cx, nullptr, 0);
    int lazy = TreeAddItem(&tree, StrL("lazy"), StrL("Lazy"), -1);
    tree.items[lazy].declaredFolder = false;
    utassert(!TreeItemIsFolder(&tree.items[lazy]));
    tree.items[lazy].declaredFolder = true;
    utassert(TreeItemIsFolder(&tree.items[lazy]));
    TreeAddItem(&tree, StrL("leaf"), StrL("Leaf"), -1);
    TreeRebuild(&tree);
    tree.selected = 0;
    tree.onEvent = ListenTo(log, &DeclaredFolderEvents::Event);

    TreeClickEntry(&tree, &cx, 0);
    utassert(tree.items[lazy].expanded);
    TreeClickEntry(&tree, &cx, 0);
    utassert(!tree.items[lazy].expanded);
    TreePerform(&tree, &cx, TreeAction::Expand);
    TreePerform(&tree, &cx, TreeAction::Expand);
    utassert(tree.selected == 0 && tree.items[lazy].expanded);
    TreePerform(&tree, &cx, TreeAction::Collapse);
    utassert(!tree.items[lazy].expanded);
    TreePerform(&tree, &cx, TreeAction::Confirm);
    utassert(tree.items[lazy].expanded);

    TreeClickEntry(&tree, &cx, 1);
    utassert(tree.selected == 1 && !tree.items[1].expanded);

    DeclaredFolderEvents* events = log.Get(app);
    utassert(events && events->n == 5);
    if (events && events->n == 5) {
        utassert(events->kind[0] == TreeEventKind::Expanded);
        utassert(events->kind[1] == TreeEventKind::Collapsed);
        utassert(events->kind[2] == TreeEventKind::Expanded);
        utassert(events->kind[3] == TreeEventKind::Collapsed);
        utassert(events->kind[4] == TreeEventKind::Expanded);
    }
    TestAppFree(app);
}

static bool TreeIndicesAre(const TreeState* s, const int* expect, int n) {
    Vec<int> got;
    TreeSelectedIndices(s, &got);
    if (len(got) != n) {
        return false;
    }
    for (int i = 0; i < n; i++) {
        if (got[i] != expect[i]) {
            return false;
        }
    }
    return true;
}

static void MultipleTreeKeepsSelectionAcrossExpand() {
    App* app = TestAppNew();
    Ctx cx = {app};
    TreeState tree;
    TreeSetMultiple(&tree, true);
    int parent = TreeAddItem(&tree, StrL("dir"), StrL("dir"), -1);
    tree.items[parent].declaredFolder = true;
    TreeAddItem(&tree, StrL("child"), StrL("child"), parent);
    TreeAddItem(&tree, StrL("leaf"), StrL("leaf"), -1);
    TreeRebuild(&tree);
    // A modified click selects without opening the folder.
    TreeClick(&tree, &cx, 0, false, true);
    TreeClick(&tree, &cx, 1, true, false);
    const int both[] = {0, 1};
    utassert(TreeIndicesAre(&tree, both, 2));
    utassert(!tree.items[parent].expanded);
    tree.selected = 0;
    TreePerform(&tree, &cx, TreeAction::Expand);
    utassert(tree.items[parent].expanded);
    utassert(TreeIsEntrySelected(&tree, 0));
    utassert(TreeIsEntrySelected(&tree, 2));
    utassert(!TreeIsEntrySelected(&tree, 1));
    TreePerform(&tree, &cx, TreeAction::SelectAll);
    Vec<int> all;
    TreeSelectedIndices(&tree, &all);
    utassert(len(all) == 3);
    TestAppFree(app);
}

// tree.rs a_closed_window_releases_the_tree. Rust keeps the row closure on
// the state, and that closure can hold the view; closing the window then
// left both alive. Here the row callback is a frame argument, and entities
// are generational handles the app owns, so the window can close without a
// cycle. The handles stay until the app drops them.
struct RowsUseView {
    Entity<TreeState> state = {};
    Entity<RowsUseView> self = {};

    static El* Row(void* user, Ctx* cx, int, const TreeEntry& entry,
                   TreeEntryState) {
        RowsUseView* view = (RowsUseView*)user;
        utassert(view && view->self.Get(cx) == view);
        return Div(cx->a)
            ->Child(TextEl(cx->a, entry.item ? entry.item->label : Str{}));
    }

    static El* Render(RowsUseView* self, Ctx* cx) {
        return TreeList::New(cx, StrL("tree"), self->state, 100,
                             &RowsUseView::Row, self);
    }
};

static void AClosedWindowReleasesTheTree() {
    App* app = TestAppNew();
    Entity<TreeState> tree = EntityNewState<TreeState>(app);
    TreeState* s = tree.Get(app);
    TreeAddItem(s, StrL("a"), StrL("a"), -1);
    TreeRebuild(s);
    Entity<RowsUseView> view = EntityNew<RowsUseView>(app);
    view.Get(app)->state = tree;
    view.Get(app)->self = view;
    Window* win = TestWindowOpen(app, view, 320, 240);
    TestDraw(win);
    utassert(view.Get(app) != nullptr);
    utassert(tree.Get(app) != nullptr);

    WindowClosed(win);
    TestRunUntilParked(app);
    utassert(win->frameArena == nullptr);
    // The app still owns the handles; dropping them is what releases them.
    utassert(view.Get(app) != nullptr);
    utassert(tree.Get(app) != nullptr);
    EntityDrop(app, view.id);
    EntityDrop(app, tree.id);
    utassert(view.Get(app) == nullptr);
    utassert(tree.Get(app) == nullptr);
    TestAppFree(app);
}

void TestTree() {
    AnEmptyDeclaredFolderExpandsAndEmitsEvents();
    ADisabledEntryIgnoresKeyboardExpansion();
    ArrowKeysSkipDisabledEntries();
    TheCollapseArrowMovesToTheParent();
    TestSuite("tree");
    TheKeyTable();
    TheSelectionWraps();
    TheFirstArrowKeySelectsFromTheMatchingEnd();
    AnEmptyTreeHasNothingToSelect();
    LeftAndRightEachActInOneDirectionOnly();
    OnlyOpenFoldersPutTheirChildrenOnScreen();
    ALeafDoesNotToggle();
    RevealOpensEveryFolderAboveIt();
    RevealingUnderALaterRootKeepsOtherSubtrees();
    CollapsingPastTheSelectionPullsItBack();
    RevealingAnItemKeepsTheSelectedEntry();
    RevealingAnItemDrawsTheTreeAgain();
    EntriesExposeItemDepthAndInteractionState();
    ReplacingItemsResetsBothInteractionIndices();
    TheStateOwnsTheStringsItIsGiven();
    SelectingHiddenItemExpandsItsAncestors();
    ATreeWithoutAHeightFillsItsBox();
    TheFocusHandleTellsWhetherTheTreeHasFocus();
    ARowsMenuHoldsASubmenu();
    ShiftF10OpensTheSelectedRowsMenu();
    EntriesSelectAndToggleOnClickNotMouseDown();
    MultipleTreeKeepsSelectionAcrossExpand();
    AClosedWindowReleasesTheTree();
    DraggingAnEntryDoesNotSelectOrToggleIt();
    RightClickNeitherSelectsNorToggles();
    ClickingAnEntryClearsTheRightClickedHighlight();
    ClickingOutsideTheTreeClearsTheRightClickedHighlight();
    ClickingADisabledEntryDoesNothing();
    HomeAndEndSelectTheFirstAndLastEnabledEntry();
}
