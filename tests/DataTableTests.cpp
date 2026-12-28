/* Ported from crates/ui/src/table/state.rs.
 *
 * data_table.rs binds escape, the four arrows, home, end, pageup and pagedown
 * in the table's key context. Only the four arrows consult
 * loop_selection; the page moves and Home/End clamp, and Home and End are the
 * first and last column rather than the first and last row. perform_sort
 * cycles one column at a time and resets whichever one was sorted before. */

#include "Test.h"

// The chord, resolved in the table's context, read as what the table does.
static TableAction ForChord(const char* spec) {
    TableInitKeys();
    KeyChord c = {};
    utassert(KeyChordParse(Str(spec), &c));
    uint32_t ctx = KeyContextOf(TableContext());
    return TableActionOf(KeymapMatch(c, &ctx, 1).action);
}

static void TheKeyTable() {
    utassert(ForChord("up") == TableAction::SelectPrev);
    utassert(ForChord("down") == TableAction::SelectNext);
    utassert(ForChord("left") == TableAction::SelectPrevColumn);
    utassert(ForChord("right") == TableAction::SelectNextColumn);
    utassert(ForChord("tab") == TableAction::None);
    utassert(ForChord("shift-tab") == TableAction::None);
    utassert(ForChord("home") == TableAction::SelectFirst);
    utassert(ForChord("end") == TableAction::SelectLast);
    utassert(ForChord("pageup") == TableAction::SelectPageUp);
    utassert(ForChord("pagedown") == TableAction::SelectPageDown);
    utassert(ForChord("escape") == TableAction::Cancel);
    utassert(ForChord("space") == TableAction::None);
}

static void TheSortCycle() {
    utassert(TableNextSort(ColumnSort::Default) == ColumnSort::Descending);
    utassert(TableNextSort(ColumnSort::Descending) == ColumnSort::Ascending);
    utassert(TableNextSort(ColumnSort::Ascending) == ColumnSort::Default);
}

static void OnlyOneColumnCarriesTheSort() {
    TableState s;
    s.rowCount = 5;
    s.colCount = 3;
    utassert(TableSortOf(&s, 0) == ColumnSort::Default);

    s.sortCol = 1;
    s.sort = ColumnSort::Ascending;
    utassert(TableSortOf(&s, 1) == ColumnSort::Ascending);
    // Every other column reads as unsorted, which is what Rust's reset loop
    // leaves behind.
    utassert(TableSortOf(&s, 0) == ColumnSort::Default);
    utassert(TableSortOf(&s, 2) == ColumnSort::Default);
}

static void AColumnKeepsItsWidthOnceItHasOne() {
    TableState s;
    s.colCount = 3;
    // Until a drag has moved it, a column is as wide as the caller declared.
    utassert(TableColWidth(&s, 0, 120) == 120);
    TableSeedColWidth(&s, 0, 120);
    utassert(TableColWidth(&s, 0, 120) == 120);
    // Seeding again does not undo a width the table has since taken.
    s.colWidth[0] = 200;
    TableSeedColWidth(&s, 0, 120);
    utassert(TableColWidth(&s, 0, 120) == 200);
    // A column the table has never been asked about answers with what the
    // caller declared rather than growing the array to reach it.
    utassert(TableColWidth(&s, 40, 120) == 120);
    utassert(len(s.colWidth) == 1);
}

// column_resize_bounds_preserve_initial_widths (crates/component table)
static void ColumnResizeBoundsPreserveInitialWidths() {
    using component::Column;
    Column cols[6];
    cols[0] =
        Column::New(StrL("narrow"), StrL("Narrow")).MinWidth(80).Width(40);
    cols[1] = Column::New(StrL("wide"), StrL("Wide")).MaxWidth(120).Width(300);
    cols[2] = Column::New(StrL("tiny"), StrL("Tiny")).Width(10);
    cols[3] = Column::New(StrL("wide_default"), StrL("Wide Default"))
                  .Width(2000);
    cols[4] = Column::New(StrL("wide_explicit"), StrL("Wide Explicit"))
                  .MaxWidth(2400)
                  .Width(2000);
    cols[5] = Column::New(StrL("inverted"), StrL("Inverted"))
                  .MinWidth(200)
                  .MaxWidth(100);
    const float initial[] = {40, 300, 10, 2000, 2000, 100};
    for (int i = 0; i < 6; i++) {
        utassertnear(cols[i].width, initial[i]);
    }

    TableState s;
    s.colCount = 6;
    Ctx cx = {};
    for (int i = 0; i < 6; i++) {
        TableSeedColWidth(&s, i, cols[i].width);
        TableSetColConstraints(&s, i, cols[i].minWidth, cols[i].maxWidth);
        utassertnear(TableColWidth(&s, i, cols[i].width), initial[i]);
    }
    for (int i = 0; i < 6; i++) {
        TableResizeCol(&s, &cx, i, 10000);
    }
    const float wide[] = {1200, 120, 1200, 1200, 2400, 100};
    for (int i = 0; i < 6; i++) {
        utassertnear(s.colWidth[i], wide[i]);
    }
    for (int i = 0; i < 6; i++) {
        TableResizeCol(&s, &cx, i, -100);
    }
    const float narrow[] = {80, 20, 20, 20, 20, 100};
    for (int i = 0; i < 6; i++) {
        utassertnear(s.colWidth[i], narrow[i]);
    }
}

static void AResizeIsClamped() {
    TableState s;
    // Rust's defaults: 20px at the narrow end and no ceiling at all.
    utassert(TableClampColWidth(&s, 5) == 20);
    utassert(TableClampColWidth(&s, 4000) == 4000);
    s.colMaxWidth = 450;
    utassert(TableClampColWidth(&s, 4000) == 450);
    utassert(TableClampColWidth(&s, 100) == 100);
}

static void SourceColumnBuildersKeepEveryField() {
    component::Column col = component::Column::New(StrL("cpu"), StrL("CPU"))
                                .Ascending()
                                .TextCenter()
                                .Paddings(Edges::New(1, 2, 3, 4))
                                .Width(140)
                                .FixedLeft()
                                .Resizable(false)
                                .Movable(false)
                                .Selectable(false)
                                .MinWidth(150)
                                .MaxWidth(145);
    utassert(StrEqI(col.key, "cpu"));
    utassert(StrEqI(col.name, "CPU"));
    utassert(StrEqI(col.title, "CPU"));
    utassert(col.center && !col.right);
    utassert(col.hasSort && col.sortable);
    utassert(col.sort == ColumnSort::Ascending);
    utassert(col.hasPaddings);
    utassert(col.paddings.left == 1 && col.paddings.right == 2);
    utassert(col.paddings.top == 3 && col.paddings.bottom == 4);
    utassert(col.fixed && col.fixedSide == component::ColumnFixed::Left);
    component::Column pinned =
        component::Column::New(StrL("act"), StrL("Actions")).FixedRight();
    utassert(pinned.fixed && pinned.fixedSide == component::ColumnFixed::Right);
    utassert(!col.resizable && !col.movable && !col.selectable);
    utassert(col.minWidth == 150 && col.maxWidth == 145);
    // The two builders clamp immediately, in the order Rust applies them.
    utassert(col.width == 145);

    component::ColumnGroup group =
        component::ColumnGroup::New(StrL("Machine"), 3);
    utassert(StrEqI(group.label, "Machine") && group.span == 3);
}

static void EachColumnHasItsOwnResizeBounds() {
    TableState s;
    s.colCount = 2;
    TableSetColConstraints(&s, 0, 40, 80);
    TableSetColConstraints(&s, 1, 100, 200);
    utassert(TableClampColWidth(&s, 0, 10) == 40);
    utassert(TableClampColWidth(&s, 0, 500) == 80);
    utassert(TableClampColWidth(&s, 1, 10) == 100);
    utassert(TableClampColWidth(&s, 1, 500) == 200);
}

struct DelegateProbe {
    int headers = 0;
    int groupHeaders = 0;
    int heads = 0;
    int rows = 0;
    int cells = 0;
    int sorts = 0;
    int moves = 0;
    int loads = 0;
    ColumnSort lastSort = ColumnSort::Default;
};

static int DelegateColumns(Ctx*, void*) {
    return 2;
}
static int DelegateRows(Ctx*, void*) {
    return 3;
}
static component::TableColumn DelegateColumn(Ctx*, void*, int col) {
    return component::Column::New(col == 0 ? StrL("id") : StrL("name"),
                                  col == 0 ? StrL("ID") : StrL("Name"))
        .Width(col == 0 ? 60.f : 120.f)
        .MinWidth(col == 0 ? 40.f : 80.f)
        .MaxWidth(col == 0 ? 90.f : 180.f)
        .Ascending();
}
static void DelegateSort(Ctx*, void* data, int, ColumnSort sort) {
    DelegateProbe* p = (DelegateProbe*)data;
    p->sorts++;
    p->lastSort = sort;
}
static El* DelegateHeader(Ctx* cx, void* data) {
    ((DelegateProbe*)data)->headers++;
    return Div(cx->a);
}
static El* DelegateGroupTh(Ctx* cx, void* data, Str, int span, float width) {
    DelegateProbe* p = (DelegateProbe*)data;
    p->groupHeaders += span;
    return Div(cx->a)->W(width);
}
static El* DelegateTh(Ctx* cx, void* data, int) {
    ((DelegateProbe*)data)->heads++;
    return Div(cx->a);
}
static El* DelegateTr(Ctx* cx, void* data, int) {
    ((DelegateProbe*)data)->rows++;
    return Div(cx->a);
}
static El* DelegateTd(Ctx* cx, void* data, int, int) {
    ((DelegateProbe*)data)->cells++;
    return Div(cx->a);
}
static void DelegateGroups(Ctx*, void*, component::DataTable* table) {
    component::ColumnGroup* group = (component::ColumnGroup*)Alloc(
        table->a, sizeof(component::ColumnGroup));
    group[0] = component::ColumnGroup::New(StrL("All"), 2);
    table->GroupHeader(group, 1);
}
static void DelegateMove(Ctx*, void* data, int, int) {
    ((DelegateProbe*)data)->moves++;
}
static bool DelegateHasMore(Ctx*, void*) {
    return true;
}
static int DelegateThreshold(void*) {
    return 2;
}
static void DelegateLoad(Ctx*, void* data) {
    ((DelegateProbe*)data)->loads++;
}

static void TheSourceDelegateDrivesTheTable() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Entity<TableState> state = EntityNewState<TableState>(&app);
    Ctx cx = {&app, win, a, state.id};
    DelegateProbe probe;
    component::TableDelegate delegate = {};
    delegate.data = &probe;
    delegate.columnsCount = DelegateColumns;
    delegate.rowsCount = DelegateRows;
    delegate.column = DelegateColumn;
    delegate.performSort = DelegateSort;
    delegate.renderHeader = DelegateHeader;
    delegate.renderGroupTh = DelegateGroupTh;
    delegate.renderTh = DelegateTh;
    delegate.renderTr = DelegateTr;
    delegate.renderTd = DelegateTd;
    delegate.groupHeaders = DelegateGroups;
    delegate.moveColumn = DelegateMove;
    delegate.hasMore = DelegateHasMore;
    delegate.loadMoreThreshold = DelegateThreshold;
    delegate.loadMore = DelegateLoad;

    component::DataTable::New(&cx, StrL("delegate"), state)
        ->Delegate(delegate)
        ->BuildEl();
    TableState* s = state.Get(&app);
    utassert(s && s->colCount == 2 && s->rowCount == 3);
    utassert(s->hasMore && s->loadMoreThreshold == 2);
    utassert(s->sortCol == 0 && s->sort == ColumnSort::Ascending);
    utassert(s->colMinWidths[0] == 40 && s->colMaxWidths[1] == 180);
    utassert(probe.headers == 1 && probe.groupHeaders == 2);
    utassert(probe.heads == 2 && probe.rows == 3 && probe.cells == 6);
    utassert(probe.loads == 1);

    TablePerformSort(s, &cx, 0);
    utassert(probe.sorts == 1 && probe.lastSort == ColumnSort::Default);
    TableMoveColumnEvent(s, &cx, 0, 2);
    utassert(probe.moves == 1);

    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

// table/state.rs moving_a_column_rebuilds_the_group_header_layout.
static void MovingAColumnRebuildsTheGroupHeaderWidths() {
    App* app = TestAppNew();
    Arena* arena = ArenaNew();
    auto entity = EntityNewState<TableState>(app);
    Ctx cx = {app, nullptr, arena, entity.id};
    float widths[2] = {};
    component::TableDelegate delegate;
    delegate.data = widths;
    delegate.columnsCount = [](Ctx*, void*) { return 4; };
    delegate.rowsCount = [](Ctx*, void*) { return 1; };
    delegate.column = [](Ctx* cx, void*, int col) {
        Str name = StrDup(cx->a, fmt("Col %d", col));
        return component::Column::New(name, name).Width((float)(col + 1) * 100);
    };
    delegate.groupHeaders = [](Ctx*, void*, component::DataTable* table) {
        component::ColumnGroup groups[] = {
            component::ColumnGroup::New(StrL("First"), 2),
            component::ColumnGroup::New(StrL("Second"), 2),
        };
        table->GroupHeader(groups, 2);
    };
    delegate
        .renderGroupTh = [](Ctx* cx, void* data, Str label, int, float width) {
        ((float*)data)[StrEq(label, StrL("First")) ? 0 : 1] = width;
        return Div(cx->a);
    };
    auto build = [&]() {
        arena->Reset();
        component::DataTable::New(&cx, StrL("grouped-widths"), entity)
            ->Delegate(delegate)
            ->BuildEl();
    };
    build();
    utassertnear(widths[0], 300);
    utassertnear(widths[1], 700);
    TableState* table = entity.Get(app);
    // Rust moves to a destination index. This helper takes the insertion gap.
    utassert(TableMoveColumn(table, 0, 3));
    const float origins[] = {0, 200, 500, 600, 1000};
    for (int i = 0; i < dimofi(origins); i++) {
        utassertnear(TableColOrigin(table, i), origins[i]);
    }
    build();
    utassertnear(widths[0], 500);
    utassertnear(widths[1], 500);
    ArenaDelete(arena);
    TestAppFree(app);
}

// state.rs a_group_across_a_fixed_boundary_keeps_header_columns_aligned.
// Four 100px columns, the first pinned left, grouped 2+2. The group that
// crosses the pin is one 100px segment in each section, and the leaf heads
// stay on their column origins.
struct GroupedFixedTable {
    Entity<TableState> table;

    static int Columns(Ctx*, void*) { return 4; }
    static int Rows(Ctx*, void*) { return 1; }
    static component::Column Column(Ctx* cx, void*, int col) {
        Str name = StrDup(cx->a, fmt("Col %d", col));
        component::Column column = component::Column::New(name, name)
                                       .Width(100);
        return col == 0 ? column.FixedLeft() : column;
    }
    static void Groups(Ctx*, void*, component::DataTable* table) {
        component::ColumnGroup groups[] = {
            component::ColumnGroup::New(StrL("First"), 2),
            component::ColumnGroup::New(StrL("Second"), 2),
        };
        table->GroupHeader(groups, 2);
    }
    static El* Cell(Ctx* cx, void*, int, int) { return Div(cx->a); }

    static El* Render(GroupedFixedTable* self, Ctx* cx) {
        component::TableDelegate delegate;
        delegate.columnsCount = Columns;
        delegate.rowsCount = Rows;
        delegate.column = Column;
        delegate.groupHeaders = Groups;
        delegate.renderTd = Cell;
        return Div(cx->a)->W(400)->H(200)->Child(
            component::DataTable::New(cx, StrL("grouped-fixed"), self->table)
                ->Delegate(delegate)
                ->Bordered(false)
                ->IntoEl());
    }
};

static void GroupAcrossAFixedBoundaryKeepsHeaderColumnsAligned() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<GroupedFixedTable>(app);
    GroupedFixedTable* self = view.Get(app);
    self->table = EntityNewState<TableState>(app);
    Window* win = TestWindowOpen(app, view, 400, 200);
    TestDraw(win);
    TableState* table = self->table.Get(app);
    utassert(table && len(table->groupClipBounds) == 3 &&
             len(table->colBounds) >= 4);
    if (table && len(table->colBounds) >= 4 &&
        len(table->groupClipBounds) == 3) {
        for (int d = 0; d < 4; d++) {
            utassertnear(table->colBounds[d].x,
                         table->colBounds[0].x + TableColOrigin(table, d));
        }
        utassertnear(table->groupClipBounds[0].w, 100);
        utassertnear(table->groupClipBounds[1].w, 100);
        utassertnear(table->groupClipBounds[2].w, 200);
        utassertnear(table->groupClipBounds[0].x, table->colBounds[0].x);
        utassertnear(table->groupClipBounds[1].x, table->colBounds[1].x);
        utassertnear(table->groupClipBounds[2].x, table->colBounds[2].x);
        utassertnear(table->colBounds[0].w, 100);
    }
    TestAppFree(app);
}

// Four columns of a hundred, side by side.
static void SeedCols(TableState* s, Bounds* b, int n) {
    s->colCount = n;
    TableSeedColOrder(s, n);
    for (int i = 0; i < n; i++) {
        b[i] = {(float)i * 100.f, 0, 100, 30};
    }
}

static void TheGapIsAfterTheLastCentreLeftOfThePointer() {
    TableState s;
    Bounds b[4];
    SeedCols(&s, b, 4);
    // Dragging column 0: the pointer over the first half of column 1 is
    // still the gap it came from, so nothing moves.
    utassert(TableDragGapAt(b, 4, 120, 0) == -1);
    // Past the centre of column 1 it is the gap after it.
    utassert(TableDragGapAt(b, 4, 160, 0) == 2);
    utassert(TableDragGapAt(b, 4, 260, 0) == 3);
    utassert(TableDragGapAt(b, 4, 380, 0) == 4);
    // Dragging column 2 back to the front.
    utassert(TableDragGapAt(b, 4, 10, 2) == 0);
    utassert(TableDragGapAt(b, 4, 120, 2) == 1);
    // The two gaps either side of the dragged column are both a no-op.
    utassert(TableDragGapAt(b, 4, 210, 2) == -1);
    utassert(TableDragGapAt(b, 4, 260, 2) == -1);
}

// state.rs drag_gap_at after f1539a3b: a column is reordered only within its
// own region, so a drag across the fixed-columns boundary shows no gap and
// drops nowhere.
static void AHeadDragNeverCrossesTheFixedBoundary() {
    TableState s;
    Bounds b[4];
    SeedCols(&s, b, 4);
    // The first two columns are pinned; the boundary is column 1's right
    // edge, at 200.
    // A fixed column dragged into the scrollable region has no gap.
    utassert(TableDragGapAt(b, 4, 260, 0, 2) == -1);
    utassert(TableDragGapAt(b, 4, 380, 0, 2) == -1);
    // It still reorders within the fixed region.
    utassert(TableDragGapAt(b, 4, 160, 0, 2) == 2);
    utassert(TableDragGapAt(b, 4, 10, 1, 2) == 0);
    // A scrollable column dragged over the fixed region has no gap either,
    // even where the unpinned table would have found one.
    utassert(TableDragGapAt(b, 4, 10, 2, 2) == -1);
    utassert(TableDragGapAt(b, 4, 120, 3, 2) == -1);
    // And within the scrollable region the gaps are the scrollable ones: the
    // first of them is the boundary itself, never a slot among the pinned.
    utassert(TableDragGapAt(b, 4, 210, 3, 2) == 2);
    utassert(TableDragGapAt(b, 4, 380, 2, 2) == 4);
    // Without pinned columns nothing changes.
    utassert(TableDragGapAt(b, 4, 380, 0, 0) == 4);
}

// A right-fixed column stays in the trailing region. The pointer is in it
// at or past the first right-fixed column's left edge.
static void AHeadDragNeverCrossesTheRightFixedBoundary() {
    TableState s;
    Bounds b[6];
    SeedCols(&s, b, 6);
    // One left-fixed column and two right-fixed ones. The right region
    // starts at column 4, x = 400.
    utassert(TableDragGapAt(b, 6, 560, 0, 1, 2) == -1);
    utassert(TableDragGapAt(b, 6, 50, 4, 1, 2) == -1);
    utassert(TableDragGapAt(b, 6, 450, 1, 1, 2) == -1);
    utassert(TableDragGapAt(b, 6, 150, 4, 1, 2) == -1);
    // Within the right region the gap is one of those columns.
    utassert(TableDragGapAt(b, 6, 560, 4, 1, 2) == 6);
    utassert(TableDragGapAt(b, 6, 420, 5, 1, 2) == 4);
    // The scrollable region stops at the right-fixed columns: past the
    // centre of the last one that scrolls, the gap is the boundary itself.
    utassert(TableDragGapAt(b, 6, 350, 1, 1, 2) == 4);
    utassert(TableDragGapAt(b, 6, 200, 2, 1, 2) == -1);
}

static void AMovedColumnLandsInTheGap() {
    TableState s;
    Bounds b[4];
    SeedCols(&s, b, 4);
    // The first column into the gap after the second: everything before it
    // shifts down one.
    utassert(TableMoveColumn(&s, 0, 2));
    utassert(TableColAt(&s, 0) == 1);
    utassert(TableColAt(&s, 1) == 0);
    utassert(TableColAt(&s, 2) == 2);
    utassert(TableDisplayOfCol(&s, 0) == 1);

    // And back the other way: the last column to the front.
    utassert(TableMoveColumn(&s, 3, 0));
    utassert(TableColAt(&s, 0) == 3);
    utassert(TableColAt(&s, 1) == 1);
    utassert(TableColAt(&s, 2) == 0);
    utassert(TableColAt(&s, 3) == 2);

    // The gaps either side of a column leave it where it is.
    utassert(!TableMoveColumn(&s, 1, 1));
    utassert(!TableMoveColumn(&s, 1, 2));
    utassert(TableColAt(&s, 1) == 1);
}

static void LoadMoreAsksNearTheEnd() {
    TableState s;
    s.rowCount = 1000;
    utassert(!TableShouldLoadMore(&s, 995));
    s.hasMore = true;
    utassert(!TableShouldLoadMore(&s, 500));
    utassert(TableShouldLoadMore(&s, 980));
    s.loading = true;
    utassert(!TableShouldLoadMore(&s, 980));
}

// table/state.rs: table_cell_id_packs_row_and_col_without_collisions.
static void ACellIsOneNumber() {
    utassert(TableCellPack(0, 0) == 0);
    utassert(TableCellPack(3, 1) == ((uint64_t)3 << 32 | 1));
    utassert(TableCellPack(1, 2) != TableCellPack(2, 1));
    utassert(TableCellPack(0, 1) != TableCellPack(1, 0));
    utassert(TableCellPack(2, 0) != TableCellPack(2, 1));
    uint64_t maxCell = TableCellPack(UINT32_MAX, UINT32_MAX);
    utassert(maxCell == UINT64_MAX);
    Arena* a = ArenaNew();
    El* cell = Div(a)->PathClick(StrL("table-cell"), maxCell);
    utassert(cell->idHasNumber && cell->IdNumber() == UINT64_MAX);
    cell->Id(StrL("ordinary-name"));
    utassert(!cell->idHasNumber && StrEq(cell->id, StrL("ordinary-name")));
    ArenaDelete(a);

    // Listeners share the key and support the full signed index range on
    // wasm32 as well as native targets.
    constexpr int maxIndex = INT32_MAX;
    utassert(TableCellRow(TableCellPack(maxIndex, 5000)) == maxIndex);
    utassert(TableCellCol(TableCellPack(1000000, maxIndex)) == maxIndex);
}

// The two right-click marks are exclusive, and a selection made any other
// way clears both — state.rs emits RightClickedRow(None) beside SelectRow so
// a context menu hanging off the old row is told to go.
static void ARightClickMarksARowOrACellButNeverBoth() {
    TableState s;
    s.rowCount = 8;
    s.colCount = 3;
    s.rowSelectable = true;

    s.rightClickedRow = 4;
    s.rightClickedCellRow = -1;
    s.rightClickedCellCol = -1;
    utassert(s.rightClickedRow == 4);

    // A cell mark replaces the row one outright.
    s.rightClickedCellRow = 2;
    s.rightClickedCellCol = 1;
    s.rightClickedRow = -1;
    utassert(s.rightClickedRow == -1);
    utassert(s.rightClickedCellRow == 2 && s.rightClickedCellCol == 1);

    // And the row that a cell mark names is not the selected row: the two
    // live in different fields, so a table can paint both.
    utassert(s.selectedRow == -1);
}

// Selecting another cell drops the right-click outline. A press outside the
// table does the same, for a cell and for a row.
static void ARightClickedCellClearsOnTheNextClick() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    TableState s;
    s.rowCount = 4;
    s.colCount = 3;
    s.cellSelectable = true;
    s.rightClickedCellRow = 1;
    s.rightClickedCellCol = 0;
    TableSetSelectedCell(&s, &cx, 2, 1);
    utassert(s.selectedCellRow == 2 && s.selectedCellCol == 1);
    utassert(s.rightClickedCellRow < 0 && s.rightClickedCellCol < 0);

    s.rightClickedCellRow = 1;
    s.rightClickedCellCol = 0;
    s.rightClickedRow = -1;
    MouseDownEvent down = {};
    TableState::OnRightClickOutside(&s, &cx, &down);
    utassert(s.rightClickedCellRow < 0 && s.rightClickedCellCol < 0);

    s.rightClickedRow = 3;
    TableState::OnRightClickOutside(&s, &cx, &down);
    utassert(s.rightClickedRow < 0);

    Entity<TableState> state = EntityNewState<TableState>(&app);
    TableState* live = state.Get(&app);
    live->rowCount = 3;
    live->colCount = 2;
    live->cellSelectable = true;
    live->rightClickedCellRow = 1;
    live->rightClickedCellCol = 0;
    const component::TableColumn cols[] = {{StrL("ID")}, {StrL("Name")}};
    El* marked = component::DataTable::New(&cx, StrL("marked"), state)
                     ->Columns(cols, 2)
                     ->Rows(3, nullptr, nullptr)
                     ->IntoEl();
    utassert(marked && marked->onMouseDownOut.IsValid());
    live->rightClickedCellRow = -1;
    live->rightClickedCellCol = -1;
    El* quiet = component::DataTable::New(&cx, StrL("quiet"), state)
                    ->Columns(cols, 2)
                    ->Rows(3, nullptr, nullptr)
                    ->IntoEl();
    utassert(quiet && !quiet->onMouseDownOut.IsValid());

    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

// update_visible_range_if_need: the delegate is told only when the range
// actually moved. A range of one is the measuring pass when more than one
// item exists, and is a real range when the table has a single item. The
// end never passes the item count, and a range wholly past it is stale.
static void TheDelegateHearsAboutTheRangeOnlyWhenItMoves() {
    TableState s;
    utassert(TableVisibleRowsChanged(&s, 0, 20, 40));
    // The same range again says nothing.
    utassert(!TableVisibleRowsChanged(&s, 0, 20, 40));
    utassert(TableVisibleRowsChanged(&s, 5, 25, 40));
    utassert(s.visibleRange.rowFirst == 5 && s.visibleRange.rowEnd == 25);
    // A range of one is the measuring pass, and does not even overwrite what
    // was last reported.
    utassert(!TableVisibleRowsChanged(&s, 0, 1, 40));
    utassert(!TableVisibleRowsChanged(&s, 0, 0, 40));
    utassert(s.visibleRange.rowFirst == 5 && s.visibleRange.rowEnd == 25);
    // Stripe filler and a stale window are clamped back to the rows.
    utassert(TableVisibleRowsChanged(&s, 0, 8, 3));
    utassert(s.visibleRange.rowFirst == 0 && s.visibleRange.rowEnd == 3);
    utassert(!TableVisibleRowsChanged(&s, 8, 12, 3));
    utassert(s.visibleRange.rowEnd == 3);
    // One row, and then none, are both real ranges.
    utassert(TableVisibleRowsChanged(&s, 0, 1, 1));
    utassert(s.visibleRange.rowFirst == 0 && s.visibleRange.rowEnd == 1);
    utassert(TableVisibleRowsChanged(&s, 0, 0, 0));
    utassert(s.visibleRange.rowFirst == 0 && s.visibleRange.rowEnd == 0);

    // The two axes are independent. One scrollable column is reported.
    utassert(TableVisibleColsChanged(&s, 2, 9, 12));
    utassert(!TableVisibleColsChanged(&s, 2, 9, 12));
    utassert(s.visibleRange.rowFirst == 0);
    utassert(s.visibleRange.colFirst == 2 && s.visibleRange.colEnd == 9);
    utassert(TableVisibleColsChanged(&s, 0, 1, 1));
    utassert(s.visibleRange.colFirst == 0 && s.visibleRange.colEnd == 1);
}

// Which columns overlap the scrolling pane. The pinned ones are never in it —
// they do not move under the offset, so the run is counted from the first one
// that does, and the range runs one past the edge the way virtual_list does.
static void TheVisibleColumnsAreTheOnesUnderTheOffset() {
    TableState s;
    s.colCount = 6;
    TableSeedColOrder(&s, 6);
    TableEnsureCols(&s, 6);
    for (int c = 0; c < 6; c++) {
        s.colWidth[c] = 100;
    }
    int first = -1, end = -1;

    // A pane that has not been laid out yet answers an empty range rather
    // than every column, which the range-of-one rule then swallows.
    TableVisibleCols(&s, &first, &end);
    utassert(first == 0 && end == 0);

    // Two and a half columns fit; the one after the edge is built too.
    s.bodyBounds.w = 250;
    TableVisibleCols(&s, &first, &end);
    utassert(first == 0 && end == 4);

    // Slid over by one and a half columns: the second is still half on
    // screen, so it is still the first one visible.
    s.scrollX = 150;
    TableVisibleCols(&s, &first, &end);
    utassert(first == 1 && end == 6);

    // Two pinned columns: the offset moves the rest, and the range counts
    // over those four rather than over all six.
    s.scrollX = 0;
    s.fixedCols = 2;
    TableVisibleCols(&s, &first, &end);
    utassert(first == 0 && end == 4);

    // A right-fixed column is left out of the run as well. Six columns,
    // one pinned to each side, leaves four that scroll.
    s.colCount = 6;
    s.fixedCols = 1;
    s.rightCols = 1;
    s.scrollX = 0;
    s.bodyBounds.w = 250;
    TableVisibleCols(&s, &first, &end);
    utassert(first == 0 && end == 4);
}

// table/state.rs:
// visible_scrollable_col_range_handles_empty_single_scrolled_and_zero_viewport.
static void VisibleScrollableColumnRangeEdges() {
    TableState s;
    int first = -1, end = -1;
    auto expect = [&](float offset, float viewport, int lo, int hi) {
        s.scrollX = offset;
        s.bodyBounds.w = viewport;
        TableVisibleCols(&s, &first, &end);
        utassert(first == lo && end == hi);
    };
    expect(0, 400, 0, 0);
    s.colCount = 1;
    TableSeedColWidth(&s, 0, 180);
    expect(0, 640, 0, 1);
    s.colCount = 2;
    s.fixedCols = 1;
    TableSeedColWidth(&s, 1, 180);
    expect(0, 460, 0, 1);

    TableRefreshCols(&s);
    s.colCount = 10;
    s.fixedCols = 0;
    for (int c = 0; c < s.colCount; c++) TableSeedColWidth(&s, c, 100);
    expect(0, 0, 0, 0);
    expect(0, -20, 0, 0);
    expect(0, 300, 0, 5);
    s.fixedCols = 1;
    s.rightCols = 1;
    expect(250, 300, 2, 7);
    expect(500, 300, 5, 8);
    expect(810, 300, 8, 8);
}

// scroll_to_col, which is what set_selected_col and set_selected_cell go
// through. The offset is over the columns that move, so a pinned one leaves
// it alone.
static void ScrollingToAColumnBringsItIn() {
    TableState s;
    s.colCount = 6;
    TableSeedColOrder(&s, 6);
    TableEnsureCols(&s, 6);
    for (int c = 0; c < 6; c++) {
        s.colWidth[c] = 100;
    }
    s.bodyBounds.w = 250;

    // A column already on screen does not move the offset.
    TableScrollToCol(&s, 1, ScrollStrategy::Top);
    utassert(s.scrollX == 0);
    // One off the right end comes in from that side: its far edge lands on
    // the viewport's, which is 500 - 250.
    TableScrollToCol(&s, 4, ScrollStrategy::Top);
    utassert(s.scrollX == 250);
    // And one off the left comes back in from that side.
    TableScrollToCol(&s, 0, ScrollStrategy::Top);
    utassert(s.scrollX == 0);

    // Left-fixed columns stay visible at every offset.
    s.fixedCols = 2;
    s.scrollX = 200;
    TableScrollToCol(&s, 0, ScrollStrategy::Top);
    utassert(s.scrollX == 200);
    // The last column, with two pinned: four move, so the content is 400
    // wide and the offset can reach 150.
    TableScrollToCol(&s, 5, ScrollStrategy::Top);
    utassert(s.scrollX == 150);

    // A pane that has not been laid out yet has nothing to scroll against.
    s.bodyBounds.w = 0;
    s.scrollX = 42;
    TableScrollToCol(&s, 5, ScrollStrategy::Top);
    utassert(s.pendingScrollCol == 5 && s.scrollX == 42);

    // Eight columns, one pinned to each side. The last is always in view,
    // so scrolling to it keeps the offset. The one before it is the last
    // that moves: six columns, 600 wide in a 250-wide pane, and the offset
    // reaches 350.
    s.colCount = 8;
    s.colOrderSeeded = false;
    TableSeedColOrder(&s, 8);
    TableEnsureCols(&s, 8);
    for (int c = 0; c < 8; c++) {
        s.colWidth[c] = 100;
    }
    s.fixedCols = 1;
    s.rightCols = 1;
    s.bodyBounds.w = 250;
    s.scrollX = 0;
    TableScrollToCol(&s, 7, ScrollStrategy::Top);
    utassert(s.scrollX == 0);
    TableScrollToCol(&s, 6, ScrollStrategy::Top);
    utassert(s.scrollX == 350);
    // The left-fixed column is just as visible as the right-fixed one.
    s.scrollX = 80;
    TableScrollToCol(&s, 0, ScrollStrategy::Top);
    utassert(s.scrollX == 80);
}

// refresh / prepare_col_groups: the table drops what it worked out for
// itself, so the caller's declarations are taken again.
static void ARefreshGivesTheColumnsBackToTheCaller() {
    TableState s;
    s.colCount = 4;
    TableSeedColOrder(&s, 4);
    for (int c = 0; c < 4; c++) {
        TableSeedColWidth(&s, c, 100);
    }
    s.colWidth[1] = 180;
    utassert(TableMoveColumn(&s, 0, 3));
    utassert(TableColAt(&s, 0) == 1);

    TableRefreshCols(&s);
    // The widths are unseeded, so the next build takes what is declared.
    TableSeedColWidth(&s, 1, 100);
    utassert(s.colWidth[1] == 100);
    // And the order is the caller's again.
    TableSeedColOrder(&s, 4);
    utassert(TableColAt(&s, 0) == 0);
    utassert(TableColAt(&s, 3) == 3);
}

// state.rs refresh_draws_the_table_again.
struct GrowingTable {
    Entity<TableState> table = {};
    int rows = 3;
    int drawnRows = 0;

    static El* Render(GrowingTable* self, Ctx* cx) {
        component::TableDelegate delegate = {};
        delegate.data = self;
        delegate.columnsCount = [](Ctx*, void*) { return 2; };
        delegate.rowsCount = [](Ctx*, void* data) {
            return ((GrowingTable*)data)->rows;
        };
        delegate.column = [](Ctx*, void*, int col) {
            return component::TableColumn::New(fmt("col-%d", col),
                                               StrL("Column"));
        };
        delegate.renderTd = [](Ctx* cx, void* data, int row, int) {
            auto* self = (GrowingTable*)data;
            if (row + 1 > self->drawnRows) {
                self->drawnRows = row + 1;
            }
            return Div(cx->a);
        };
        return Div(cx->a)->W(240)->H(400)->Child(
            component::DataTable::New(cx, StrL("growing"), self->table)
                ->Delegate(delegate)
                ->IntoEl());
    }
};

static void RefreshDrawsTheTableAgain() {
    App* app = TestAppNew();
    component::Init(app);
    Entity<GrowingTable> view = EntityNew<GrowingTable>(app);
    GrowingTable* self = view.Get(app);
    self->table = EntityNewState<TableState>(app);
    Window* win = TestWindowOpen(app, view, 240, 400, 1);
    TestRunUntilParked(app);
    utassert(self->drawnRows == 3);

    self->rows = 5;
    Ctx cx = {app, win, nullptr, self->table.id};
    TableRefresh(self->table.Get(app), &cx);
    TestRunUntilParked(app);
    utassert(self->drawnRows == 5);
    TestAppFree(app);
}

// state.rs keys_move_off_a_row_that_is_gone.
static void KeysMoveOffARowThatIsGone() {
    const TableAction keys[] = {
        TableAction::SelectPrev,       TableAction::SelectNext,
        TableAction::SelectPageUp,     TableAction::SelectPageDown,
        TableAction::SelectPrevColumn, TableAction::SelectNextColumn,
        TableAction::SelectFirst,      TableAction::SelectLast,
    };
    TableState s;
    s.colCount = 2;
    s.cellSelectable = true;
    s.loopSelection = false;
    // skip_drawing leaves the body without a height, so a page is one row.
    s.pageRows = 1;
    Ctx cx = {};

    for (TableAction key : keys) {
        s.rowCount = 10;
        TableSetSelectedCell(&s, &cx, 8, 1);
        s.rowCount = 3;
        TableRefresh(&s, &cx);
        TablePerform(&s, &cx, key);
        int row = -1;
        utassert(TableSelectedCell(&s, &row, nullptr));
        utassert(row == 2);
    }

    for (int i = 0; i < 4; i++) {
        s.rowCount = 10;
        TableSetSelectedRow(&s, &cx, 8);
        s.rowCount = 3;
        TableRefresh(&s, &cx);
        TablePerform(&s, &cx, keys[i]);
        utassert(TableSelectedRow(&s) == 2);
    }

    TableSetSelectedCell(&s, &cx, 1, 0);
    s.rowCount = 0;
    TableRefresh(&s, &cx);
    for (TableAction key : keys) {
        TablePerform(&s, &cx, key);
        int row = -1, col = -1;
        utassert(TableSelectedCell(&s, &row, &col));
        utassert(row == 1 && col == 0);
    }
}

// on_cell_click's opening rule. A table with a row header column has
// somewhere else to pick a row, so a second click on a selected cell is only
// ever a cell click; a table without one escalates instead.
static void ASecondClickOnACellTakesTheRowWhenThereIsNoRowHeader() {
    TableState s;
    s.rowCount = 8;
    s.colCount = 3;
    s.cellSelectable = true;
    s.rowSelectable = true;
    s.rowHeader = false;
    s.mode = TableSelectionMode::Cell;
    s.selectedCellRow = 3;
    s.selectedCellCol = 1;

    utassert(TableEscalatesToRow(&s, 3, 1, false));
    // A double click is the cell's, whatever else is true.
    utassert(!TableEscalatesToRow(&s, 3, 1, true));
    // Another cell is a plain selection.
    utassert(!TableEscalatesToRow(&s, 3, 2, false));
    utassert(!TableEscalatesToRow(&s, 4, 1, false));
    // With the header column there, nothing escalates.
    s.rowHeader = true;
    utassert(!TableEscalatesToRow(&s, 3, 1, false));
    // And a table whose rows cannot be selected has nowhere to escalate to.
    s.rowHeader = false;
    s.rowSelectable = false;
    utassert(!TableEscalatesToRow(&s, 3, 1, false));
    // Nor does one whose selection is a row already.
    s.rowSelectable = true;
    s.mode = TableSelectionMode::Row;
    utassert(!TableEscalatesToRow(&s, 3, 1, false));
}

namespace {
struct SelectionView {
    TableSelection selection;
    int row;
    int col;
    int cellRow;
    int cellCol;
};

SelectionView ViewOf(const TableState* s) {
    SelectionView v = {TableSelectionOf(s), TableSelectedRow(s),
                       TableSelectedCol(s), -1, -1};
    TableSelectedCell(s, &v.cellRow, &v.cellCol);
    return v;
}

TableSelection Sel(TableSelectionKind kind, int row, int col) {
    TableSelection out;
    out.kind = kind;
    out.row = row;
    out.col = col;
    return out;
}
// The four getters at once: selection(), selected_row(), selected_col()
// and selected_cell().
bool Is(const SelectionView& v, TableSelection selection, int row, int col,
        int cellRow, int cellCol) {
    return v.selection == selection && v.row == row && v.col == col &&
           v.cellRow == cellRow && v.cellCol == cellCol;
}
} // namespace

// table_selection_getters_follow_the_active_mode (crates/kit/tests)
static void TableSelectionGettersFollowTheActiveMode() {
    TableState s;
    s.rowCount = 20;
    s.colCount = 3;
    s.cellSelectable = true;
    Ctx cx = {};
    using K = TableSelectionKind;
    utassert(Is(ViewOf(&s), Sel(K::None, -1, -1), -1, -1, -1, -1));
    TableSetSelectedCell(&s, &cx, 5, 1);
    utassert(Is(ViewOf(&s), Sel(K::Cell, 5, 1), -1, -1, 5, 1));
    TableSetSelectedRow(&s, &cx, 3);
    utassert(Is(ViewOf(&s), Sel(K::Row, 3, -1), 3, -1, -1, -1));
    TableSetSelectedCell(&s, &cx, 4, 0);
    utassert(Is(ViewOf(&s), Sel(K::Cell, 4, 0), -1, -1, 4, 0));
    TableSetSelectedCol(&s, &cx, 1);
    utassert(Is(ViewOf(&s), Sel(K::Column, -1, 1), -1, 1, -1, -1));
    TableSetSelectedRow(&s, &cx, 2);
    utassert(Is(ViewOf(&s), Sel(K::Row, 2, -1), 2, -1, -1, -1));
    TableSetSelectedCol(&s, &cx, 0);
    utassert(Is(ViewOf(&s), Sel(K::Column, -1, 0), -1, 0, -1, -1));
    TableSetSelectedCell(&s, &cx, 1, 1);
    utassert(Is(ViewOf(&s), Sel(K::Cell, 1, 1), -1, -1, 1, 1));
    TableClearSelection(&s, &cx);
    utassert(Is(ViewOf(&s), Sel(K::None, -1, -1), -1, -1, -1, -1));

    // set_selection round-trips through selection().
    const TableSelection values[] = {
        Sel(K::Row, 7, -1),
        Sel(K::Column, -1, 1),
        Sel(K::Cell, 3, 0),
        Sel(K::None, -1, -1),
    };
    for (const TableSelection& value : values) {
        TableSetSelection(&s, &cx, value);
        utassert(TableSelectionOf(&s) == value);
    }
    utassert(Is(ViewOf(&s), Sel(K::None, -1, -1), -1, -1, -1, -1));
}

// table_retains_navigation_positions_when_selection_mode_changes
// table/state.rs:
// clicking_a_cell_in_a_non_selectable_column_keeps_the_selection.
static void ClickingACellInANonSelectableColumnKeepsTheSelection() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    auto entity = EntityNewState<TableState>(&app);
    Ctx cx = {&app, win, arena, entity.id};
    TableState* state = entity.Get(&app);
    state->cellSelectable = true;
    const component::TableColumn columns[] = {
        component::TableColumn::New(StrL("col-0"), StrL("Col 0")).Width(120),
        component::TableColumn::New(StrL("col-1"), StrL("Col 1"))
            .Width(120)
            .Selectable(false),
    };
    component::DataTable::New(&cx, StrL("table"), entity)
        ->Columns(columns, dimofi(columns))
        ->Rows(3, nullptr, [](Ctx* cx, void*, int, int) { return Div(cx->a); })
        ->IntoEl();
    ClickEvent click = {};
    click.clickCount = 1;
    TableState::OnCellClick(state, &cx, &click, TableCellPack(0, 1));
    utassert(TableSelectionOf(state).kind == TableSelectionKind::None);
    TableState::OnCellClick(state, &cx, &click, TableCellPack(0, 0));
    const TableSelection selected = {TableSelectionKind::Cell, 0, 0};
    utassert(TableSelectionOf(state) == selected);

    WindowKeyedFree(win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(arena);
    delete win;
}

// table/state.rs: keyboard_navigation_skips_non_selectable_columns.
static void KeyboardNavigationSkipsNonSelectableColumns() {
    TableState table;
    table.cellSelectable = true;
    table.loopSelection = true;
    table.rowCount = 2;
    table.colCount = 3;
    TableEnsureCols(&table, table.colCount);
    table.colFit[1].selectable = false;
    Ctx cx = {};
    TableSetSelectedCell(&table, &cx, 0, 0);
    struct Move {
        TableAction action;
        int col;
    };
    const Move moves[] = {
        {TableAction::SelectNextColumn, 2}, {TableAction::SelectNextColumn, 0},
        {TableAction::SelectPrevColumn, 2}, {TableAction::SelectPrevColumn, 0},
        {TableAction::SelectLast, 2},       {TableAction::SelectFirst, 0},
    };
    for (const Move& move : moves) {
        TablePerform(&table, &cx, move.action);
        const TableSelection expected = {TableSelectionKind::Cell, 0, move.col};
        utassert(TableSelectionOf(&table) == expected);
    }

    TableSetSelectedCol(&table, &cx, 0);
    TablePerform(&table, &cx, TableAction::SelectNextColumn);
    const TableSelection column = {TableSelectionKind::Column, -1, 2};
    utassert(TableSelectionOf(&table) == column);
}

static void TableRetainsNavigationPositionsWhenSelectionModeChanges() {
    TableState s;
    s.rowCount = 20;
    s.colCount = 3;
    Ctx cx = {};
    TableSetSelectedRow(&s, &cx, 5);
    TableSetSelectedCol(&s, &cx, 0);
    TablePerform(&s, &cx, TableAction::SelectNext);
    utassert(TableSelectedRow(&s) == 6);
    utassert(TableSelectedCol(&s) == -1);
    TablePerform(&s, &cx, TableAction::SelectNextColumn);
    utassert(TableSelectedCol(&s) == 1);
    utassert(TableSelectedRow(&s) == -1);
}

// table_home_and_end_select_the_first_and_last_row (crates/kit/tests)
static void TableHomeAndEndSelectTheFirstAndLastRow() {
    TableState s;
    s.rowCount = 200;
    s.colCount = 2;
    Ctx cx = {};
    // A click on row 1, then End and Home walk the rows.
    TableSetSelectedRow(&s, &cx, 1);
    TablePerform(&s, &cx, TableAction::SelectLast);
    utassert(TableSelectedRow(&s) == 199);
    TablePerform(&s, &cx, TableAction::SelectFirst);
    utassert(TableSelectedRow(&s) == 0);

    // A selected column still moves to the first or last column.
    TableSetSelectedCol(&s, &cx, 0);
    TablePerform(&s, &cx, TableAction::SelectLast);
    utassert(TableSelectedCol(&s) == 1);

    // Without selectable rows, Home and End move the column as before.
    TableState plain;
    plain.rowCount = 200;
    plain.colCount = 2;
    plain.rowSelectable = false;
    TablePerform(&plain, &cx, TableAction::SelectLast);
    utassert(TableSelectedCol(&plain) == 1);
    utassert(TableSelectedRow(&plain) == -1);
}

static void KeyboardLeavesRowsAloneWhenTheyAreNotSelectable() {
    TableState s;
    s.rowCount = 100;
    s.colCount = 3;
    s.pageRows = 12;
    s.rowSelectable = false;
    Ctx cx = {};
    const TableAction actions[] = {
        TableAction::SelectNext,     TableAction::SelectNext,
        TableAction::SelectPageDown, TableAction::SelectPrev,
        TableAction::SelectPageUp,
    };
    for (const TableAction action : actions) {
        TablePerform(&s, &cx, action);
        utassert(s.selectedRow == -1);
    }
}

static const component::TableColumn kDumpColumns[] = {
    {StrL("ID")},
    {StrL("Name")},
};

static Str DumpCellText(Ctx*, void*, int row, int col) {
    return Str(col == 0 ? (row == 0 ? "1" : (row == 1 ? "2" : "3"))
                        : (row == 0 ? "a" : (row == 1 ? "b" : "c")));
}

// dump_range: the rows inside the range, and the headers whatever it is.
static void ADumpRangeIsClampedToTheTable() {
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    Entity<TableState> state = {};
    component::DataTable* t = component::DataTable::New(&cx, StrL("t"), state)
                                  ->Columns(kDumpColumns, 2)
                                  ->Rows(3, nullptr, nullptr)
                                  ->CellText(DumpCellText);

    Vec<Str> heads;
    Vec<Str> cells;
    t->DumpRange(1, 3, &heads, &cells);
    utassert(len(heads) == 2);
    // Two rows of two.
    utassert(len(cells) == 4);
    utassert(cells[0].s[0] == '2' && cells[1].s[0] == 'b');
    utassert(cells[2].s[0] == '3' && cells[3].s[0] == 'c');

    // Past the end clamps rather than reading off it, so a caller can walk a
    // table in fixed steps without knowing where it ends.
    VecReset(heads);
    VecReset(cells);
    t->DumpRange(2, 99, &heads, &cells);
    utassert(len(cells) == 2);
    // A range the wrong way round, or past the end entirely, is no rows.
    VecReset(heads);
    VecReset(cells);
    t->DumpRange(3, 1, &heads, &cells);
    utassert(len(cells) == 0 && len(heads) == 2);

    // The whole table is what dump answers.
    VecReset(heads);
    VecReset(cells);
    t->Dump(&heads, &cells);
    utassert(len(cells) == 6);
    VecReset(heads);
    VecReset(cells);
    ArenaDelete(a);
}

// The first element under `root` whose name is `name`, wherever it is.
static El* FindNamed(El* root, const char* name) {
    if (!root) {
        return nullptr;
    }
    if (root->id.s && base::StrEqI(root->id, name)) {
        return root;
    }
    for (El* c = root->first; c; c = c->next) {
        if (El* hit = FindNamed(c, name)) {
            return hit;
        }
    }
    return nullptr;
}

static El* FindNumbered(El* root, Str name, uint64_t number) {
    if (!root) return nullptr;
    if (root->idHasNumber && root->IdNumber() == number &&
        StrEq(root->id, name)) {
        return root;
    }
    for (El* c = root->first; c; c = c->next) {
        if (El* hit = FindNumbered(c, name, number)) return hit;
    }
    return nullptr;
}

static El* FindTableCell(El* root, int row, int col) {
    return FindNumbered(root, StrL("table-cell"), TableCellPack(row, col));
}

// state.rs names a row `("table-row", ix)` and a head `("col-header", ix)` —
// a name that only has to be unique among siblings, because GPUI scopes it by
// the stack of ids above it. The port spelled the caller's id into every one
// of them instead: `format!("{id}-row-{r}")`. Now that the fold does that
// work, the name is local and two tables on one page are still two tables.
static void TwoTablesOnOnePageAreTwoTables() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.app = &app;
    cx.win = win;
    cx.a = a;

    Entity<TableState> state = EntityNewState<TableState>(&app);
    El* page = Div(a);
    El* left = Div(a)->Id(StrL("left"));
    El* right = Div(a)->Id(StrL("right"));
    left->Child(component::DataTable::New(&cx, StrL("t"), state)
                    ->Columns(kDumpColumns, 2)
                    ->Rows(3, nullptr, nullptr)
                    ->CellText(DumpCellText)
                    ->IntoEl());
    right->Child(component::DataTable::New(&cx, StrL("t"), state)
                     ->Columns(kDumpColumns, 2)
                     ->Rows(3, nullptr, nullptr)
                     ->CellText(DumpCellText)
                     ->IntoEl());
    page->Child(left)->Child(right);
    IdsCollect(page);

    El* rowL = FindNamed(left, "row-0");
    El* rowR = FindNamed(right, "row-0");
    utassert(rowL && rowR);
    // Both are hit targets, and they are not the same one.
    utassert(rowL->clickId != 0 && rowR->clickId != 0);
    utassert(rowL->clickId != rowR->clickId);

    // The same holds a level down, where the head cell and the box inside it
    // used to be handed the one name twice over.
    El* thL = FindNamed(left, "th-0");
    El* headL = FindNamed(left, "col-header-0");
    utassert(thL && headL);
    utassert(thL->clickId != 0 && headL->clickId != 0);
    utassert(thL->clickId != headL->clickId);
    utassert(FindNamed(right, "th-0")->clickId != thL->clickId);

    // The root is a hit target and the rows are not focusable — `div().id()`
    // on both upstream, with `track_focus` only on the root. That pair is what
    // lets a press on a row reach the table: the press walks the chain of
    // boxes containing it, steps over the row because the row wants no focus,
    // and lands on the table, whose key context is what makes the arrows and
    // Escape mean anything. With the row focusable and the root not even on
    // the chain, the press focused nothing and the table's keys were dead.
    El* root = left->first;
    utassert(root && root->clickId != 0);
    utassert(root->style.focusId == state.Get(&app)->focus.id);
    utassert(root->style.focusId != 0 && root->style.focusOnPress);
    utassert(rowL->style.focusId == 0);
    utassert(thL->style.focusId == 0 && headL->style.focusId == 0);
    // Every part is `div().id()` upstream, so a cell is a hit target too —
    // which it can only afford to be because a click bubbles out of the rect
    // it landed on to the row that is listening for it.
    El* cell = FindTableCell(left, 0, 0);
    El* sameCell = FindTableCell(right, 0, 0);
    El* nextCol = FindTableCell(left, 0, 1);
    El* nextRow = FindTableCell(left, 1, 0);
    utassert(cell && cell->clickId != 0 && cell->style.focusId == 0);
    utassert(cell && sameCell && cell->clickId != sameCell->clickId);
    utassert(cell && nextCol && cell->clickId != nextCol->clickId);
    utassert(nextRow && nextCol && nextRow->clickId != nextCol->clickId);

    El* handleL = FindNumbered(left, StrL("resizable-handle"), 0);
    El* handleR = FindNumbered(right, StrL("resizable-handle"), 0);
    utassert(handleL && handleR && handleL->clickId != handleR->clickId);

    utassert(TableMoveColumn(state.Get(&app), 0, 2));
    El* reordered = Div(a)
                        ->Id(StrL("left"))
                        ->Child(component::DataTable::New(&cx, StrL("t"), state)
                                    ->Columns(kDumpColumns, 2)
                                    ->Rows(3, nullptr, nullptr)
                                    ->CellText(DumpCellText)
                                    ->IntoEl());
    IdsCollect(reordered);
    El* movedCell = FindTableCell(reordered, 0, 0);
    El* movedHandle = FindNumbered(reordered, StrL("resizable-handle"), 0);
    utassert(cell && movedCell && cell->clickId == movedCell->clickId);
    utassert(handleL && movedHandle &&
             handleL->clickId == movedHandle->clickId);

    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

struct ShortStripedTable {
    Entity<TableState> table;
    int renders = 0;

    static El* Render(ShortStripedTable* self, Ctx* cx) {
        self->renders++;
        if (!self->table.IsValid()) {
            self->table = EntityNewState<TableState>(cx->app);
        }
        return component::DataTable::New(cx, StrL("short-striped"), self->table)
            ->Columns(kDumpColumns, 2)
            ->Rows(3, nullptr, nullptr)
            ->CellText(DumpCellText)
            ->Stripe(true)
            ->H(360)
            ->IntoEl();
    }
};

// table/state.rs striped_table_with_few_rows_lets_a_cached_view_be_reused.
static void ShortStripedTableSettlesWithFillerRows() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<ShortStripedTable>(app);
    Window* win = TestWindowOpen(app, view, 300, 400, 1);
    auto* self = view.Get(app);
    TestRunUntilParked(app);
    int renders = self->renders;
    utassert(renders > 0 && win->invalidations == 0);
    const TableState* table = self->table.Get(app);
    utassert(table && table->contentH < table->viewportH);
    utassert(table && table->visibleRange.rowEnd == 3 && table->scrollY == 0.f);
    TestRunUntilParked(app);
    utassert(self->renders == renders);
    TestAppFree(app);
}

static void ExpectFill(int items, float itemH, float bottom, int rows,
                       bool rule) {
    TableFill fill = TableStripeFill(items, itemH, bottom);
    utassert(fill.rows == rows && fill.ruleUnderLast == rule);
}

// table/stripe_fill.rs tests.
static void AStripeFillReachesTheBottomOfTheViewport() {
    // a_short_list_is_filled_down_to_the_viewport_with_a_last_clipped_row:
    // 3 rows of 24 end at 72; a 300 viewport leaves 228, which is 9.5 rows.
    ExpectFill(3, 24, 300, 10, true);
    // a_list_that_fits_exactly_has_no_fill_and_no_extra_rule
    ExpectFill(10, 24, 240, 0, false);
    // a_gap_of_one_pixel_is_a_row_and_a_rule
    ExpectFill(10, 24, 241, 1, true);
    // more_rows_than_fit_have_no_fill_even_when_scrolled. Scrolled to the
    // end the viewport's bottom is the end of the rows.
    ExpectFill(100, 24, 300, 0, false);
    ExpectFill(100, 24, 100.f * 24.f, 0, false);
    ExpectFill(100, 24, 1500, 0, false);
    // rounding_noise_is_not_a_row
    ExpectFill(10, 24, 240.004f, 0, false);
    ExpectFill(10, 24, 239.996f, 0, false);
    // nothing_degenerate_draws_anything
    float nan = nanf("");
    ExpectFill(0, 24, 300, 0, false);
    ExpectFill(3, 0, 300, 0, false);
    ExpectFill(3, -24, 300, 0, false);
    ExpectFill(3, nan, 300, 0, false);
    ExpectFill(3, 24, nan, 0, false);
}

static int gStripeTrMaxRow = -1;
static int gStripeLastEmptyCols = 0;

static El* StripeRenderTr(Ctx* cx, void*, int row) {
    gStripeTrMaxRow = std::max(gStripeTrMaxRow, row);
    return Div(cx->a);
}

static El* StripeLastEmptyCol(Ctx* cx, void*) {
    gStripeLastEmptyCols++;
    return Div(cx->a);
}

static int TwoRowsCount(Ctx*, void*) {
    return 2;
}

static component::TableColumn StripeColumn(Ctx*, void*, int col) {
    return kDumpColumns[col];
}

static void AStripedTableFillsTheBodyBelowItsRows() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.app = &app;
    cx.win = win;
    cx.a = a;
    const Theme& th = ThemeNow(&app);
    Entity<TableState> state = EntityNewState<TableState>(&app);
    component::TableDelegate delegate = {};
    delegate.columnsCount = &TwoRowsCount;
    delegate.rowsCount = &TwoRowsCount;
    delegate.column = &StripeColumn;
    delegate.cellText = &DumpCellText;
    delegate.renderTr = &StripeRenderTr;
    delegate.renderLastEmptyCol = &StripeLastEmptyCol;
    auto build = [&](bool stripe, float h) {
        return component::DataTable::New(&cx, StrL("t"), state)
            ->Delegate(delegate)
            ->RowHeight(20)
            ->H(h)
            ->Stripe(stripe)
            ->IntoEl();
    };
    // Two rows of 20 in a body of 110 leave three and a half more, striped
    // by their own index: row 3 is an odd one. The last is cut off.
    El* striped = build(true, 110);
    utassert(FindNamed(striped, "table-filler-2") &&
             FindNamed(striped, "table-filler-5"));
    utassert(!FindNamed(striped, "table-filler-6"));
    utassert(RgbaEq(FindNamed(striped, "table-filler-3")->style.bg.color,
                    th.tokens.tableEven.color));
    utassert(!FindNamed(striped, "table-filler-2")->style.hasBg);
    utassertnear(FindNamed(striped, "table-filler-4")->style.height, 20.f);
    utassertnear(FindNamed(striped, "table-filler-5")->style.height, 10.f);
    // The fill is no row of the table: the delegate is not asked for it, and
    // the header is the only other place with a last empty column.
    utassert(!FindNamed(striped, "row-2"));
    utassert(gStripeTrMaxRow == 1);
    int perBuild = gStripeLastEmptyCols;
    // Without stripes the space stays empty, as upstream.
    El* plain = build(false, 110);
    utassert(FindNamed(plain, "row-1") && !FindNamed(plain, "table-filler-2"));
    utassert(gStripeLastEmptyCols == 2 * perBuild);

    // Growing the table fills the new height in the same frame.
    El* grown = build(true, 210);
    utassert(FindNamed(grown, "table-filler-10") &&
             !FindNamed(grown, "table-filler-11"));

    // the_stripes_below_the_rows_count_the_frozen_rows: with one row above
    // the list, the first filler is still table row 2.
    state.Get(&app)->FrozenRows(1);
    // Layout measures this; there is none here.
    state.Get(&app)->frozenBodyHeight = 210;
    El* frozen = build(true, 210);
    utassert(!FindNamed(frozen, "table-filler-1")->style.hasBg);
    utassert(RgbaEq(FindNamed(frozen, "table-filler-2")->style.bg.color,
                    th.tokens.tableEven.color));

    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

// GPUI's table is `size_full()` and its uniform_list virtualizes from the
// bounds layout gave it. Without a height the table fills its box and builds
// the rows its body was laid out to show last frame: the box less its border
// and the head row. One with fewer rows than that is as tall as its rows
// (ListSizingBehavior::Auto). A fixed height is the body's and the first
// frame's.
static void ATableWithoutAHeightFillsItsBox() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Entity<TableState> state = EntityNewState<TableState>(&app);
    Ctx cx = {&app, win, a, state.id};
    PaintCtx paint = {};

    auto frame = [&](Str name, int rows, float fixed) {
        a->Reset();
        component::DataTable* t = component::DataTable::New(&cx, name, state)
                                      ->Columns(kDumpColumns, 2)
                                      ->Rows(rows, nullptr, nullptr);
        if (fixed > 0) {
            t->H(fixed);
        }
        El* box = t->IntoEl();
        El* col = Div(a)->FlexCol()->W(400)->H(500)->Child(box);
        LayoutEl(nullptr, col, 0, 0, 400, 500, 14, Rgba{});
        if (box->prePaint) {
            box->prePaint(&paint, box, box->customUser);
        }
        return box;
    };
    // The body: the scrolling pane's last child.
    auto bodyOf = [](El* box) {
        El* main = box ? box->first : nullptr;
        El* pane = main ? main->last : nullptr;
        return pane ? pane->last : nullptr;
    };

    // A window that has not been sized has no height to start from, so the
    // first frame builds every row; the next builds what the body can show.
    El* box = frame(StrL("fill"), 1000, 0);
    TableState* s = state.Get(&app);
    utassertnear(box->h, 500.f);
    frame(StrL("fill"), 1000, 0);
    utassertnear(s->viewportH, 500.f - 2.f - 32.f);
    El* body = bodyOf(frame(StrL("fill"), 1000, 0));
    utassert(body && body->h > 465.f && body->h < 467.f);

    // Three rows are as tall as three rows in the same box.
    frame(StrL("short"), 3, 0);
    body = bodyOf(frame(StrL("short"), 3, 0));
    utassertnear(s->viewportH, 466.f);
    utassert(body && body->h > 95.f && body->h < 97.f);

    // A fixed body keeps the box to it.
    box = frame(StrL("fixed"), 1000, 200);
    utassertnear(s->viewportH, 200.f);
    utassertnear(box->h, 32.f + 200.f + 2.f);
    frame(StrL("fixed"), 1000, 200);
    utassertnear(s->viewportH, 200.f);

    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

struct HeaderBackgroundTable {
    Entity<TableState> table;
    bool bordered = true;

    static int Columns(Ctx*, void*) { return 3; }
    static int Rows(Ctx*, void*) { return 1; }

    static component::TableColumn Column(Ctx* cx, void*, int col) {
        auto column =
            component::TableColumn::New(StrDup(cx->a, fmt("column-%d", col)),
                                        StrDup(cx->a, fmt("Column %d", col)))
                .Width(110)
                .Sortable();
        return col == 0 ? column.FixedLeft() : column;
    }

    static bool HeaderBackground(Ctx*, void*, int col, Background* out) {
        if (col == 0) {
            *out = Background(Rgba8(0x22, 0x44, 0x66, 0xff));
            return true;
        }
        if (col == 1) {
            *out = Background(Rgba8(0x66, 0x33, 0x22, 0xff));
            return true;
        }
        return false;
    }

    static El* Cell(Ctx* cx, void*, int, int) { return Div(cx->a); }

    static El* Render(HeaderBackgroundTable* self, Ctx* cx) {
        component::TableDelegate delegate;
        delegate.columnsCount = Columns;
        delegate.rowsCount = Rows;
        delegate.column = Column;
        delegate.thBg = HeaderBackground;
        delegate.renderTd = Cell;
        return Div(cx->a)->W(380)->H(140)->Child(
            component::DataTable::New(cx, StrL("headers"), self->table)
                ->Delegate(delegate)
                ->Bordered(self->bordered)
                ->IntoEl());
    }
};

struct HeaderFillCapture {
    Rgba color;
    Bounds bounds;
    int count = 0;

    static void Visit(HeaderFillCapture* self,
                      const scene::PaintedShape& shape) {
        if (RgbaEq(self->color, shape.color)) {
            self->bounds = shape.bounds;
            self->count++;
        }
    }
};

// table/state.rs th_bg_paints_the_full_header_cell. The scene uses DIPs, so
// compare its fill directly with the full header bounds saved by the table.
static void ThBgPaintsTheFullHeaderCell() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<HeaderBackgroundTable>(app);
    auto* self = view.Get(app);
    self->table = EntityNewState<TableState>(app);
    auto* table = self->table.Get(app);
    Window* win = TestWindowOpen(app, view, 380, 140, 1);

    auto expectFills = [&] {
        scene::FrameBegin(&win->paint);
        TestDraw(win);
        scene::FrameEnd(&win->paint, nullptr);
        for (int col = 0; col < 2; col++) {
            Background bg;
            utassert(HeaderBackgroundTable::HeaderBackground(nullptr, nullptr,
                                                             col, &bg));
            HeaderFillCapture fill = {bg.color, {}};
            scene::VisitPaintedShapes(
                &win->paint, MkFunc1(&HeaderFillCapture::Visit, &fill));
            utassert(fill.count == 1);
            Bounds bounds = table->colBounds[TableDisplayOfCol(table, col)];
            utassertnear(bounds.w, 110.f);
            utassert(bounds.h > 0);
            utassertnear(fill.bounds.x, bounds.x);
            utassertnear(fill.bounds.y, bounds.y);
            utassertnear(fill.bounds.w, bounds.w);
            utassertnear(fill.bounds.h, bounds.h);
        }
    };
    expectFills();
    utassert(TableMoveColumn(table, 1, 3));
    utassert(TableDisplayOfCol(table, 1) == 2);
    expectFills();
    // Rust's GPUI Fast fixture reads the unrounded header. The C++ scene
    // visitor can also verify the bordered case exercised above.
    self->bordered = false;
    expectFills();
    TestAppFree(app);
}

struct MultiSortTableView {
    Entity<TableState> table;
    El* root = nullptr;
    Str keys[3] = {StrL("region"), StrL("price"), StrL("name")};
    TableSortKey order[3];
    int count = 0;
    int sorts = 0;
    bool initialSorts = false;

    ~MultiSortTableView() {
        for (auto& entry : order) StrFree(entry.key);
    }

    static int Columns(Ctx*, void*) { return 3; }
    static int Rows(Ctx*, void*) { return 1; }

    static component::TableColumn Column(Ctx* cx, void* data, int col) {
        auto* self = (MultiSortTableView*)data;
        Str key = self->keys[col];
        auto column = component::TableColumn::New(StrDup(cx->a, key), key)
                          .Width(115)
                          .Sortable();
        if (self->initialSorts && col == 0) return column.Ascending();
        if (self->initialSorts && col == 2) return column.Descending();
        return column;
    }

    static void Sort(Ctx*, void* data, const TableSortKey* columns, int count) {
        auto* self = (MultiSortTableView*)data;
        self->sorts++;
        self->count = count;
        for (auto& entry : self->order) {
            StrFree(entry.key);
            entry = {};
        }
        for (int i = 0; i < std::min(count, 3); i++) {
            self->order[i] = {StrDup(columns[i].key), columns[i].sort};
        }
    }

    static El* Cell(Ctx* cx, void*, int, int) { return Div(cx->a); }

    static El* Render(MultiSortTableView* self, Ctx* cx) {
        component::TableDelegate delegate;
        delegate.data = self;
        delegate.columnsCount = Columns;
        delegate.rowsCount = Rows;
        delegate.column = Column;
        delegate.performMultiSort = Sort;
        delegate.renderTd = Cell;
        self->root = Div(cx->a)->W(380)->H(180)->Child(
            component::DataTable::New(cx, StrL("sort-order"), self->table)
                ->Delegate(delegate)
                ->IntoEl());
        return self->root;
    }
};

// table/state.rs shift_sort_keeps_priority_after_columns_move.
static void ShiftSortKeepsPriorityAfterColumnsMove() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<MultiSortTableView>(app);
    auto* self = view.Get(app);
    self->table = EntityNewState<TableState>(app);
    auto* table = self->table.Get(app)->MultiSort(true);
    Window* win = TestWindowOpen(app, view, 380, 180, 1);

    auto button = [&](int col) {
        return FindNamed(self->root, fmt("icon-sort-%d", col).s);
    };
    auto clickSort = [&](int col, Modifiers modifiers) {
        El* icon = button(col);
        utassert(icon && icon->w > 0 && icon->h > 0);
        if (icon) {
            Bounds bounds = icon->Bounds();
            TestSimulateClick(win, {bounds.CenterX(), bounds.CenterY()},
                              modifiers);
        }
    };
    auto expect = [&](int index, Str key, ColumnSort sort) {
        utassert(index < self->count && StrEq(self->order[index].key, key));
        utassert(index < self->count && self->order[index].sort == sort);
    };

    Modifiers shift;
    shift.shift = true;
    clickSort(0, {});
    clickSort(1, shift);
    utassert(self->count == 2);
    expect(0, StrL("region"), ColumnSort::Descending);
    expect(1, StrL("price"), ColumnSort::Descending);
    El* price = button(1);
    utassert(price && price->first != price->last &&
             StrEq(price->last->text, StrL("2")));
    utassert(price && StrEq(price->accessibility.label,
                            StrL("Sort by price, priority 2")));

    // C++ keeps a display permutation over the delegate's logical columns.
    // The price control moves to the first display slot but retains its ID.
    utassert(TableMoveColumn(table, 1, 0));
    utassert(TableColAt(table, 0) == 1);
    TestDraw(win);
    clickSort(1, shift);
    utassert(self->count == 2);
    expect(0, StrL("region"), ColumnSort::Descending);
    expect(1, StrL("price"), ColumnSort::Ascending);
    price = button(1);
    utassert(price && win->focusId == price->style.focusId);

    TestSimulateKeystrokes(win, "shift-enter");
    utassert(self->count == 1);
    expect(0, StrL("region"), ColumnSort::Descending);
    clickSort(2, {});
    utassert(self->count == 1);
    expect(0, StrL("name"), ColumnSort::Descending);
    TestSimulateKeystrokes(win, "enter");
    WindowKeyUp(win, KeyReturn, false, false, false, false, false);
    TestRunUntilParked(app);
    expect(0, StrL("name"), ColumnSort::Ascending);
    clickSort(2, {});
    utassert(self->sorts == 7 && self->count == 0);
    TestAppFree(app);
}

static void MultiSortSeedsAndReconcilesColumnKeys() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<MultiSortTableView>(app);
    auto* self = view.Get(app);
    self->initialSorts = true;
    self->table = EntityNewState<TableState>(app);
    auto* table = self->table.Get(app)->MultiSort(true);
    Window* win = TestWindowOpen(app, view, 380, 180, 1);
    utassert(TableSortPriority(table, 0) == 1);
    utassert(TableSortOf(table, 0) == ColumnSort::Ascending);
    utassert(TableSortPriority(table, 2) == 2);
    utassert(TableSortOf(table, 2) == ColumnSort::Descending);

    self->keys[1] = self->keys[2];
    self->keys[2] = StrL("location");
    TableRefreshCols(table);
    TestDraw(win);
    utassert(TableSortPriority(table, 1) == 2);
    utassert(TableSortOf(table, 1) == ColumnSort::Descending);
    utassert(TableSortPriority(table, 2) == 0);

    self->keys[0] = StrL("country");
    TestDraw(win);
    utassert(TableSortPriority(table, 0) == 0);
    utassert(TableSortPriority(table, 1) == 1);
    utassert(self->sorts == 0);
    TestAppFree(app);
}

// collections.rs table_sort_icon_is_a_labelled_button_that_cycles_the_sort.
struct SortableRecords {
    Entity<TableState> table;
    int nsorts = 0;
    int sortCols[4] = {};
    ColumnSort sorts[4] = {};

    static int Columns(Ctx*, void*) { return 2; }
    static int Rows(Ctx*, void*) { return 3; }
    static component::TableColumn Column(Ctx*, void*, int ix) {
        component::TableColumn column =
            component::TableColumn::New(
                ix == 0 ? StrL("column-0") : StrL("column-1"),
                ix == 0 ? StrL("Name") : StrL("Status"))
                .Width(180);
        return ix == 0 ? column.Sortable() : column;
    }
    static void PerformSort(Ctx*, void* data, int col, ColumnSort sort) {
        SortableRecords* self = (SortableRecords*)data;
        if (self->nsorts < 4) {
            self->sortCols[self->nsorts] = col;
            self->sorts[self->nsorts] = sort;
            self->nsorts++;
        }
    }
    static El* Cell(Ctx* cx, void*, int, int) { return Div(cx->a); }
    static El* Render(SortableRecords* self, Ctx* cx) {
        component::TableDelegate delegate = {};
        delegate.data = self;
        delegate.columnsCount = Columns;
        delegate.rowsCount = Rows;
        delegate.column = Column;
        delegate.performSort = PerformSort;
        delegate.renderTd = Cell;
        return component::DataTable::New(cx, StrL("t"), self->table)
            ->Delegate(delegate)
            ->IntoEl();
    }
};

static const AccessibilityNode* SortButton(const Window* win) {
    for (int i = 0; i < len(win->accessibility); i++) {
        const AccessibilityNode& node = win->accessibility[i];
        if (node.info.role == AccessibilityRole::Button &&
            base::StrEq(node.info.label, StrL("Sort by Name"))) {
            return &node;
        }
    }
    return nullptr;
}

static void SortIconIsALabelledButtonThatCyclesTheSort() {
    App* app = TestAppNew();
    component::Init(app);
    Entity<SortableRecords> view = EntityNew<SortableRecords>(app);
    SortableRecords* self = view.Get(app);
    self->table = EntityNewState<TableState>(app);
    Window* win = TestWindowOpen(app, view, 640, 320, 1);
    const AccessibilityNode* icon = SortButton(win);
    utassert(icon && icon->bounds.w > 0 && icon->bounds.h > 0);
    int labelled = 0;
    for (int i = 0; i < len(win->accessibility); i++) {
        const AccessibilityNode& node = win->accessibility[i];
        if (node.info.role != AccessibilityRole::Button) {
            continue;
        }
        labelled++;
        utassert(!base::StrEq(node.info.label, StrL("Sort by Status")));
    }
    utassert(labelled == 1);
    TableState* table = self->table.Get(app);
    utassert(table && TableSelectedCol(table) < 0);

    for (int i = 0; i < 3; i++) {
        icon = SortButton(win);
        utassert(icon != nullptr);
        if (!icon) {
            break;
        }
        TestSimulateClick(win, Point{icon->bounds.x + icon->bounds.w / 2.f,
                                     icon->bounds.y + icon->bounds.h / 2.f});
    }
    utassert(self->nsorts == 3);
    utassert(self->sortCols[0] == 0 &&
             self->sorts[0] == ColumnSort::Descending);
    utassert(self->sortCols[1] == 0 && self->sorts[1] == ColumnSort::Ascending);
    utassert(self->sortCols[2] == 0 && self->sorts[2] == ColumnSort::Default);
    utassert(TableSelectedCol(table) == 0);
    TestAppFree(app);
}

// collections.rs: a cell's mouse-down selects its row without swallowing
// the press, so the table still takes focus. The row header's click stops,
// and that click selects its row once.
struct PressRecords {
    Entity<TableState> table;
    bool watched = false;
    int nselected = 0;
    int selected[4] = {};
    bool pressed = false;

    static int Columns(Ctx*, void*) { return 2; }
    static int Rows(Ctx*, void*) { return 3; }
    static component::TableColumn Column(Ctx*, void*, int ix) {
        return ix == 0 ? component::TableColumn::New(StrL("column-0"),
                                                     StrL("Column 0"))
                             .Width(180)
                       : component::TableColumn::New(StrL("column-1"),
                                                     StrL("Column 1"))
                             .Width(180);
    }
    static void OnCellPress(PressRecords* self, Ctx* cx, const MouseDownEvent*,
                            int64_t row) {
        self->pressed = true;
        TableSetSelectedRow(self->table.Get(cx), cx, (int)row);
    }
    static void OnTable(PressRecords* self, Ctx*, const TableEvent* ev) {
        if (ev->kind == TableEventKind::SelectRow && self->nselected < 4) {
            self->selected[self->nselected++] = ev->row;
        }
    }
    static El* Cell(Ctx* cx, void*, int row, int col) {
        El* box = Div(cx->a)->W(180)->H(32);
        if (col == 1) {
            box->OnMouseDown(
                Listen(cx, &PressRecords::OnCellPress, (int64_t)row));
        }
        return box;
    }
    static El* Render(PressRecords* self, Ctx* cx) {
        if (!self->watched) {
            self->watched = true;
            Subscribe(cx, self->table, &PressRecords::OnTable);
        }
        component::TableDelegate delegate = {};
        delegate.data = self;
        delegate.columnsCount = Columns;
        delegate.rowsCount = Rows;
        delegate.column = Column;
        delegate.renderTd = Cell;
        return component::DataTable::New(cx, StrL("t"), self->table)
            ->Delegate(delegate)
            ->IntoEl();
    }
};

// table/state.rs: page_navigation_keeps_an_empty_table_unselected.
static void PageNavigationKeepsAnEmptyTableUnselected() {
    App app;
    auto entity = EntityNewState<TableState>(&app);
    auto records = EntityNewState<PressRecords>(&app);
    SubscribeTo(&app, entity, records, &PressRecords::OnTable);
    Ctx cx = {&app, nullptr, nullptr, entity.id};
    TableState* table = entity.Get(&app);
    table->colCount = 1;
    const TableSelectionMode modes[] = {TableSelectionMode::Row,
                                        TableSelectionMode::Cell};
    for (TableSelectionMode mode : modes) {
        table->mode = mode;
        TablePerform(table, &cx, TableAction::SelectPageUp);
        utassert(TableSelectionOf(table).kind == TableSelectionKind::None);
        TablePerform(table, &cx, TableAction::SelectPageDown);
        utassert(TableSelectionOf(table).kind == TableSelectionKind::None);
    }
    utassert(records.Get(&app)->nselected == 0);
    EntityDropAll(&app);
}

struct TableBetweenButtons {
    Entity<TableState> table;
    FocusHandle before;
    FocusHandle after;

    static El* Render(TableBetweenButtons* self, Ctx* cx) {
        component::TableDelegate delegate = {};
        delegate.columnsCount = PressRecords::Columns;
        delegate.rowsCount = PressRecords::Rows;
        delegate.column = PressRecords::Column;
        return Div(cx->a)
            ->W(kFill)
            ->H(kFill)
            ->FlexCol()
            ->Child(component::Button::New(cx, StrL("before"))
                        ->Label(StrL("Before"))
                        ->TrackFocus(self->before)
                        ->IntoEl())
            ->Child(component::DataTable::New(cx, StrL("table"), self->table)
                        ->Delegate(delegate)
                        ->H(200)
                        ->IntoEl())
            ->Child(component::Button::New(cx, StrL("after"))
                        ->Label(StrL("After"))
                        ->TrackFocus(self->after)
                        ->IntoEl());
    }
};

// crates/kit/tests/integration/collections.rs
static void TabMovesFocusThroughATableAsOneStop() {
    for (bool cellSelectable : {false, true}) {
        App* app = TestAppNew();
        component::Init(app);
        auto view = EntityNew<TableBetweenButtons>(app);
        auto* self = view.Get(app);
        self->table = EntityNewState<TableState>(app);
        TableState* table = self->table.Get(app);
        table->cellSelectable = cellSelectable;
        Ctx cx = {app, nullptr, nullptr, self->table.id};
        self->before = FocusHandleNew(app);
        self->after = FocusHandleNew(app);
        Window* win = TestWindowOpen(app, view, 640, 320, 1);
        cx.win = win;
        if (cellSelectable) {
            TableSetSelectedCell(table, &cx, 0, 0);
        } else {
            TableSetSelectedCol(table, &cx, 0);
        }
        FocusHandleFocus(win, table->focus);
        TestDraw(win);

        auto press = [&](const char* key, FocusHandle expected) {
            TestSimulateKeystrokes(win, key);
            utassert(FocusHandleIsFocused(win, expected));
        };
        press("shift-tab", self->before);
        press("tab", table->focus);
        press("right", table->focus);
        if (cellSelectable) {
            utassert(table->selectedCellRow == 0 &&
                     table->selectedCellCol == 1);
        } else {
            utassert(TableSelectedCol(table) == 1);
        }
        press("tab", self->after);
        press("shift-tab", table->focus);
        TestAppFree(app);
    }
}

static const Bounds* ClickBounds(const Window* win, uintptr_t fn, int64_t arg,
                                 float maxW) {
    const Bounds* found = nullptr;
    for (int i = 0; i < len(win->paint.hits); i++) {
        const HitRect& hr = win->paint.hits[i];
        if (hr.listener.Fn() != fn || hr.listener.arg != arg) {
            continue;
        }
        if (hr.bounds.w <= 0 || hr.bounds.h <= 0 || hr.bounds.w > maxW) {
            continue;
        }
        found = &hr.bounds;
    }
    return found;
}

static const Bounds* PressBounds(const Window* win, int64_t row) {
    const Bounds* found = nullptr;
    for (int i = 0; i < len(win->paint.hits); i++) {
        const HitRect& hr = win->paint.hits[i];
        if (hr.onMouseDown.Fn() != (uintptr_t)&PressRecords::OnCellPress ||
            hr.onMouseDown.arg != row || hr.bounds.w <= 1 || hr.bounds.h <= 1) {
            continue;
        }
        found = &hr.bounds;
    }
    return found;
}

static Window* OpenPressRecords(App* app, Entity<PressRecords> view,
                                bool cellSelectable) {
    PressRecords* self = view.Get(app);
    self->table = EntityNewState<TableState>(app);
    self->table.Get(app)->cellSelectable = cellSelectable;
    return TestWindowOpen(app, view, 640, 320, 1);
}

static void TableKeepsFocusWhenACellSelectsItsRowOnMouseDown() {
    App* app = TestAppNew();
    component::Init(app);
    Entity<PressRecords> view = EntityNew<PressRecords>(app);
    Window* win = OpenPressRecords(app, view, false);
    PressRecords* self = view.Get(app);
    const Bounds* cell = PressBounds(win, 1);
    utassert(cell != nullptr);
    if (cell) {
        TestSimulateClick(
            win, Point{cell->x + cell->w / 2.f, cell->y + cell->h / 2.f});
    }
    TableState* table = self->table.Get(app);
    utassert(self->pressed);
    utassert(table && TableSelectedRow(table) == 1);
    utassert(table && FocusHandleIsFocused(win, table->focus));
    TestAppFree(app);
}

struct CopyRecords {
    Entity<TableState> table;

    static int Cols(Ctx*, void*) { return 2; }
    static int Rows(Ctx*, void*) { return 200; }
    static component::TableColumn Column(Ctx* cx, void*, int col) {
        Str key = StrDup(cx->a, fmt("column-%d", col));
        return component::TableColumn::New(
                   key, col == 0 ? StrL("Name") : StrL("Status"))
            .Width(180);
    }
    static El* Cell(Ctx* cx, void*, int row, int col) {
        return TextEl(cx->a, fmt("%d:%d", row, col));
    }
    static Str CellText(Ctx* cx, void*, int row, int col) {
        return StrDup(cx->a, fmt("%d:%d", row, col));
    }

    static El* Render(CopyRecords* self, Ctx* cx) {
        component::TableDelegate delegate = {};
        delegate.data = self;
        delegate.columnsCount = &Cols;
        delegate.rowsCount = &Rows;
        delegate.column = &Column;
        delegate.renderTd = &Cell;
        delegate.cellText = &CellText;
        return Div(cx->a)
            ->SizeFull()
            ->Child(component::DataTable::New(cx, StrL("records"), self->table)
                        ->Delegate(delegate)
                        ->IntoEl());
    }
};

// collections.rs table_copies_the_selected_cells.
static void TableCopiesTheSelectedCells() {
    App* app = TestAppNew();
    component::Init(app);
    Entity<CopyRecords> view = EntityNew<CopyRecords>(app);
    CopyRecords* self = view.Get(app);
    self->table = EntityNewState<TableState>(app);
    TableState* table = self->table.Get(app);
    table->Multiple(true);
    table->cellSelectable = true;
    Window* win = TestWindowOpen(app, view, 640, 320, 1);
    TestDraw(win);
    table = self->table.Get(app);
    float x = table->bodyBounds.x + TableColOrigin(table, 0) +
              table->colWidth[0] * 0.5f;
    float y = table->bodyBounds.y + table->headBandH + 1.5f * table->rowH;
    TestSimulateClick(win, Point{x, y});
    TestDraw(win);
    TestSimulateKeystrokes(win, "shift-right");
    TestSimulateKeystrokes(win, "shift-down");
    TestSimulateKeystrokes(win, "secondary-c");
    Arena* a = ArenaNew();
    utassert(StrEq(TestReadFromClipboard(a), "1:0\t1:1\n2:0\t2:1"));
    ArenaDelete(a);
    TestAppFree(app);
}

// collections.rs table_modifier_clicks_select_rows_unless_turned_off.
// A modified click is the secondary modifier or Shift. The default still
// selects; turned off, the row that was selected stays selected. A plain
// click selects either way. Without a row header, a modified re-click of
// the selected cell does not take the row.
static ClickEvent ModifiedClick(bool secondary, bool shift) {
    ClickEvent ev = {};
    if (secondary) {
        if (PlatSecondaryIsCommand()) {
            ev.modifiers.platform = true;
        } else {
            ev.modifiers.control = true;
        }
    }
    ev.modifiers.shift = shift;
    return ev;
}

static void TableModifierClicksSelectRowsUnlessTurnedOff() {
    App* app = TestAppNew();
    Entity<TableState> state = EntityNewState<TableState>(app);
    TableState* s = state.Get(app);
    s->self = state;
    s->rowCount = 5;
    s->colCount = 2;
    Ctx cx = {};
    cx.app = app;
    cx.self = state.id;

    auto row = [&](int ix, bool secondary, bool shift) {
        ClickEvent ev = ModifiedClick(secondary, shift);
        TableState::OnRowClick(s, &cx, &ev, ix);
    };
    row(1, false, false);
    utassert(TableSelectedRow(s) == 1);
    row(3, true, false);
    utassert(TableSelectedRow(s) == 3);
    row(1, false, false);
    row(3, false, true);
    utassert(TableSelectedRow(s) == 3);

    SelectOnModifierClick(s, false);
    row(1, false, false);
    utassert(TableSelectedRow(s) == 1);
    row(3, true, false);
    utassert(TableSelectedRow(s) == 1);
    row(3, false, true);
    utassert(TableSelectedRow(s) == 1);
    row(3, false, false);
    utassert(TableSelectedRow(s) == 3);

    s->cellSelectable = true;
    s->rowHeader = false;
    TableSetSelectedCell(s, &cx, 1, 0);
    ClickEvent modified = ModifiedClick(true, false);
    utassert(!TableEscalatesToRow(s, 1, 0, false, modified.modifiers));
    TableState::OnCellClick(s, &cx, &modified, TableCellPack(1, 0));
    utassert(TableSelectedRow(s) < 0);
    int cellRow = -1;
    int cellCol = -1;
    utassert(TableSelectedCell(s, &cellRow, &cellCol) && cellRow == 1 &&
             cellCol == 0);
    ClickEvent plain = ModifiedClick(false, false);
    utassert(TableEscalatesToRow(s, 1, 0, false, plain.modifiers));
    TableState::OnCellClick(s, &cx, &plain, TableCellPack(1, 0));
    utassert(TableSelectedRow(s) == 1);
    TestAppFree(app);
}

static void TableRowHeaderClickSelectsItsRowOnce() {
    App* app = TestAppNew();
    component::Init(app);
    Entity<PressRecords> view = EntityNew<PressRecords>(app);
    Window* win = OpenPressRecords(app, view, true);
    PressRecords* self = view.Get(app);
    const Bounds* header =
        ClickBounds(win, (uintptr_t)&TableState::OnRowClick, 2, 40);
    utassert(header != nullptr);
    if (header) {
        TestSimulateClick(win, Point{header->x + header->w / 2.f,
                                     header->y + header->h / 2.f});
    }
    TableState* table = self->table.Get(app);
    utassert(table && TableSelectedRow(table) == 2);
    utassert(self->nselected == 1 && self->selected[0] == 2);
    TestAppFree(app);
}

// True when `head` and the header's fixed-column line are siblings, and
// the line is exactly as tall as that head.
static bool FixedBorderBeside(El* node, El* head) {
    if (!node || !head) {
        return false;
    }
    bool sawHead = false;
    bool sawLine = false;
    for (El* c = node->first; c; c = c->next) {
        if (c == head) {
            sawHead = true;
        }
        if (c->style.absolute && c->style.borderR == 1 && c->style.width == 0 &&
            c->style.height == head->style.height && c->style.absRight == 0 &&
            c->style.absTop == 0 && c->style.absBottom == kAuto) {
            sawLine = true;
        }
    }
    if (sawHead && sawLine) {
        return true;
    }
    for (El* c = node->first; c; c = c->next) {
        if (FixedBorderBeside(c, head)) {
            return true;
        }
    }
    return false;
}

static int CountFixedColBorders(El* root) {
    if (!root) {
        return 0;
    }
    int n = 0;
    if (root->style.absolute && root->style.width == 0 &&
        root->style.borderR == 1) {
        n++;
    }
    for (El* c = root->first; c; c = c->next) {
        n += CountFixedColBorders(c);
    }
    return n;
}

// fixed_cols_border: the hairline on the right of the fixed columns, once
// for the head and once per body row. Off leaves the edge to the cells.
// A table with no fixed column draws none either way.
static void FixedColsBorderFollowsTheFixedColumns() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.app = &app;
    cx.win = win;
    cx.a = a;
    Entity<TableState> state = EntityNewState<TableState>(&app);
    component::TableColumn cols[2] = {
        component::TableColumn::New(StrL("id"), StrL("ID")).Fixed(),
        component::TableColumn::New(StrL("name"), StrL("Name")),
    };
    auto build = [&](bool border, bool fixed) {
        if (!fixed) {
            cols[0].fixed = false;
        } else {
            cols[0].fixed = true;
        }
        return component::DataTable::New(&cx, StrL("t"), state)
            ->Columns(cols, 2)
            ->Rows(2, nullptr, nullptr)
            ->FixedColsBorder(border)
            ->IntoEl();
    };
    // Head plus two rows.
    utassert(CountFixedColBorders(build(true, true)) == 3);
    utassert(CountFixedColBorders(build(false, true)) == 0);
    utassert(CountFixedColBorders(build(true, false)) == 0);
    El* on = build(true, true);
    El* head = FindNamed(on, "head-fixed");
    utassert(head && head->style.height > 0);
    // The head line hangs on the pane beside the leaf head, as tall as the
    // head block. The pane also holds the body, so the line is not a child
    // of the leaf head and does not run the body's height.
    utassert(FixedBorderBeside(on, head));
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

// table_fit_column.rs. Three columns: a free one, one capped at 120, and
// one that cannot be resized. Every column pads 8.3 on each side.
static const int kFitFree = 0;
static const int kFitCapped = 1;
static const int kFitFixed = 2;
static const float kFitPad = 8.3f;
static const float kFitCap = 120.f;

struct FitHost {
    bool hasContent = false;
    float content = 0;
    int events = 0;
    float last[3] = {};
    // EntityNew requires a render. The fit tests never draw this view.
    static El* Render(FitHost*, Ctx* cx) { return Div(cx->a); }
    static bool Answer(Ctx*, void* data, int, float* out) {
        FitHost* self = (FitHost*)data;
        if (!self->hasContent) {
            return false;
        }
        *out = self->content;
        return true;
    }
    static void OnWidths(FitHost* self, Ctx*, const TableEvent* ev) {
        if (!ev || ev->kind != TableEventKind::ColumnWidthsChanged) {
            return;
        }
        self->events++;
        int n = ev->nWidths < 3 ? ev->nWidths : 3;
        for (int i = 0; i < n; i++) {
            self->last[i] = ev->widths[i];
        }
    }
};

static void PrepareFit(TableState* s, FitHost* host, Ctx* cx) {
    s->colCount = 3;
    s->colResizable = true;
    s->delegateData = host;
    s->delegateFitColumn = &FitHost::Answer;
    s->onEvent = Listen(cx, &FitHost::OnWidths);
    for (int c = 0; c < 3; c++) {
        TableSeedColWidth(s, c, 80);
        TableSetColConstraints(s, c, 20, c == kFitCapped ? kFitCap : 1200);
        TableSetColEdge(s, c, c != kFitFixed, true, kFitPad, kFitPad);
    }
}

static float FitWidth(TableState* s, Ctx* cx, FitHost* host, int col, bool has,
                      float content) {
    host->hasContent = has;
    host->content = content;
    TableFitCol(s, cx, col);
    float w = 0;
    TableColWidthNow(s, col, &w);
    return w;
}

static bool WholeDevicePixels(float width, float scale) {
    float device = width * scale;
    float d = device - roundf(device);
    if (d < 0) {
        d = -d;
    }
    return d < 1e-3f;
}

static void AFittedColumnHoldsItsContentOnWholeDevicePixels() {
    App* app = TestAppNew();
    Window* win = WindowAlloc(app, WinOpts{});
    Entity<FitHost> host = EntityNew<FitHost>(app);
    Ctx cx = {};
    cx.app = app;
    cx.win = win;
    cx.self = host.id;
    TableState table;
    PrepareFit(&table, host.Get(&cx), &cx);
    const float scales[] = {1.f, 1.25f, 1.5f, 2.f, 3.f};
    for (float scale : scales) {
        win->paint.dpi = 96.f * scale;
        for (int tenth = 0; tenth < 10; tenth++) {
            float content = 100.f + (float)tenth / 10.f;
            float width =
                FitWidth(&table, &cx, host.Get(&cx), kFitFree, true, content);
            utassert(width >= content + 2.f * kFitPad);
            utassert(WholeDevicePixels(width, scale));
            float device = width * scale;
            utassert(device < (content + 2.f * kFitPad) * scale + 4.f);
        }
    }
    FitHost* h = host.Get(&cx);
    utassert(h->events > 0);
    float held = 0;
    utassert(TableColWidthNow(&table, kFitFree, &held));
    utassertnear(h->last[kFitFree], held);
    TestAppFree(app);
}

static void AFitStaysWithinTheColumnAndEmitsOnlyOnAChange() {
    App* app = TestAppNew();
    Window* win = WindowAlloc(app, WinOpts{});
    Entity<FitHost> host = EntityNew<FitHost>(app);
    Ctx cx = {};
    cx.app = app;
    cx.win = win;
    cx.self = host.id;
    TableState table;
    PrepareFit(&table, host.Get(&cx), &cx);
    FitHost* h = host.Get(&cx);
    float free = 0;
    float fixed = 0;
    utassert(TableColWidthNow(&table, kFitFree, &free));
    utassert(TableColWidthNow(&table, kFitFixed, &fixed));

    utassertnear(FitWidth(&table, &cx, h, kFitFree, false, 0), free);
    utassertnear(FitWidth(&table, &cx, h, kFitFixed, true, 300), fixed);
    utassert(h->events == 0);

    utassertnear(FitWidth(&table, &cx, h, kFitCapped, true, 500), kFitCap);
    utassert(h->events == 1);

    h->events = 0;
    float first = FitWidth(&table, &cx, h, kFitFree, true, 100.45f);
    h->events = 0;
    float second = FitWidth(&table, &cx, h, kFitFree, true, 100.45f);
    utassertnear(first, second);
    utassert(h->events == 0);
    TestAppFree(app);
}

static void AResizeDragAfterAFitWaitsForTheNextPress() {
    App* app = TestAppNew();
    Window* win = WindowAlloc(app, WinOpts{});
    Entity<FitHost> host = EntityNew<FitHost>(app);
    Ctx cx = {};
    cx.app = app;
    cx.win = win;
    cx.self = host.id;
    TableState table;
    PrepareFit(&table, host.Get(&cx), &cx);
    FitHost* h = host.Get(&cx);
    MouseDownEvent down = {};
    down.button = MouseButton::Left;
    down.clickCount = 2;
    h->hasContent = true;
    h->content = 40;
    TableState::OnResizeMouseDown(&table, &cx, &down, kFitFree);
    utassert(table.fittedCol == kFitFree);
    float fitted = 0;
    utassert(TableColWidthNow(&table, kFitFree, &fitted));
    utassert(fitted != 80.f);

    DragMoveEvent drag = {};
    drag.drag.kind = kTableResizeDrag;
    drag.drag.ix = kFitFree;
    drag.el = Bounds{0, 0, fitted, 20};
    drag.event.x = 400;
    TableState::OnResizeDrag(&table, &cx, &drag);
    float held = 0;
    utassert(TableColWidthNow(&table, kFitFree, &held));
    utassertnear(held, fitted);
    utassert(table.resizingCol < 0);

    down.clickCount = 1;
    TableState::OnResizeMouseDown(&table, &cx, &down, kFitFree);
    utassert(table.fittedCol < 0);
    TableState::OnResizeDrag(&table, &cx, &drag);
    utassert(TableColWidthNow(&table, kFitFree, &held));
    utassert(held != fitted);
    utassert(table.resizingCol == kFitFree);
    TestAppFree(app);
}

// data_table.rs test_data_table_builder. The focus ring is on until a
// builder turns it off, and turning it back on composes with the other
// options.
static void TestDataTableBuilder() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    Entity<TableState> state = EntityNewState<TableState>(&app);
    component::DataTable* plain =
        component::DataTable::New(&cx, StrL("builder"), state);
    utassert(plain->focusRingEnabled);
    utassert(!plain->hasScrollbarMode);

    component::DataTable* table =
        component::DataTable::New(&cx, StrL("builder"), state)
            ->Stripe(true)
            ->Bordered(false)
            ->ScrollBounce(false)
            ->HeaderRowHeight(32)
            ->FixedColsBorder(false)
            ->ScrollbarVisible(false, true)
            ->ScrollbarMode(ScrollbarMode::Always)
            ->WithSize(UiSize::Small)
            ->FocusRing(false);
    utassert(table->stripe);
    utassert(!table->bordered);
    utassert(table->scrollBounce == 0);
    utassert(table->headerRowHeight == 32.f);
    utassert(!table->fixedColsBorder);
    utassert(!table->scrollbarV);
    utassert(table->scrollbarH);
    utassert(table->hasScrollbarMode);
    utassert(table->scrollbarMode == ScrollbarMode::Always);
    utassert(table->size == UiSize::Small);
    utassert(!table->focusRingEnabled);
    utassert(table->FocusRing(true)->focusRingEnabled);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

// data_table.rs data_table_draws_the_focus_ring_by_default and
// data_table_focus_ring_can_be_turned_off. Keyboard focus asks for the
// ring unless focus_ring(false) turned it off.
static void DataTableFocusRingFollowsTheBuilder() {
    App app;
    Window* win = new Window();
    win->app = &app;
    win->lastInputKeyboard = true;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    Entity<TableState> state = EntityNewState<TableState>(&app);
    TableState* live = state.Get(&app);
    live->rowCount = 3;
    live->colCount = 1;
    const component::TableColumn cols[] = {{StrL("Name")}};
    El* on = component::DataTable::New(&cx, StrL("on"), state)
                 ->Columns(cols, 1)
                 ->Rows(3, nullptr, nullptr)
                 ->IntoEl();
    El* off = component::DataTable::New(&cx, StrL("off"), state)
                  ->Columns(cols, 1)
                  ->Rows(3, nullptr, nullptr)
                  ->FocusRing(false)
                  ->IntoEl();
    utassert(on && on->style.focusRing);
    utassert(off && !off->style.focusRing);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

static int AlignColumns(Ctx*, void*) {
    return 3;
}
static int AlignRows(Ctx*, void*) {
    return 1;
}
static component::TableColumn AlignColumn(Ctx*, void*, int col) {
    component::TableColumn out = component::Column::New(StrL("n"), StrL("N"))
                                     .Width(80);
    if (col == 1) {
        return out.TextCenter();
    }
    if (col == 2) {
        // Sortable used to keep the header on the left so the icon could
        // sit at the end. The alignment still applies.
        return out.TextRight().Sortable();
    }
    return out;
}
static El* AlignTd(Ctx* cx, void*, int, int) {
    return Div(cx->a)->Child(TextEl(cx->a, StrL("1")));
}

static void CollectAlign(El* e, AccessibilityRole role, uint8_t* out, int* n) {
    if (!e || *n >= 3) {
        return;
    }
    if (e->accessibility.role == role) {
        out[(*n)++] = e->style.textAlign;
    }
    for (El* c = e->first; c; c = c->next) {
        CollectAlign(c, role, out, n);
    }
}

// state.rs render_cell: Column::text_center and text_right are the cell's
// text alignment, header and body. There is no upstream test.
static void ColumnTextAlignmentReachesTheHeaderAndTheCells() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Entity<TableState> state = EntityNewState<TableState>(&app);
    Ctx cx = {&app, win, a, state.id};
    component::TableDelegate delegate = {};
    delegate.columnsCount = AlignColumns;
    delegate.rowsCount = AlignRows;
    delegate.column = AlignColumn;
    delegate.renderTd = AlignTd;
    El* root = component::DataTable::New(&cx, StrL("align"), state)
                   ->Delegate(delegate)
                   ->BuildEl();
    uint8_t heads[3] = {};
    uint8_t cells[3] = {};
    int nHeads = 0;
    int nCells = 0;
    CollectAlign(root, AccessibilityRole::ColumnHeader, heads, &nHeads);
    CollectAlign(root, AccessibilityRole::Cell, cells, &nCells);
    utassert(nHeads == 3 && nCells == 3);
    uint8_t center = (uint8_t)TextAlign::Center + 1;
    uint8_t right = (uint8_t)TextAlign::Right + 1;
    utassert(heads[0] == 0 && heads[1] == center && heads[2] == right);
    utassert(cells[0] == 0 && cells[1] == center && cells[2] == right);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

static const component::TableColumn kA11yColumns[] = {
    {StrL("Name")},
    {StrL("Status")},
};

static Str A11yCellLabel(Ctx*, void*, int row, int col) {
    return fmt("%d:%d", row, col);
}

static void FindDataRows(El* e, El** selected, El** neighbor) {
    if (!e) {
        return;
    }
    if (e->accessibility.role == AccessibilityRole::Row && e->accessibility
                                                               .hasRowIndex) {
        if (e->accessibility.rowIndex == 2) {
            *selected = e;
        } else if (e->accessibility.rowIndex == 1) {
            *neighbor = e;
        }
    }
    for (El* c = e->first; c; c = c->next) {
        FindDataRows(c, selected, neighbor);
    }
}

static El* FindA11y(El* e, AccessibilityRole role, const char* label) {
    if (!e) {
        return nullptr;
    }
    if (e->accessibility.role == role &&
        (!label || base::StrEq(e->accessibility.label, Str(label)))) {
        return e;
    }
    for (El* c = e->first; c; c = c->next) {
        if (El* hit = FindA11y(c, role, label)) {
            return hit;
        }
    }
    return nullptr;
}

static void ShortHeadersRemoveOnlyDefaultVerticalPadding() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Entity<TableState> state = EntityNewState<TableState>(&app);
    Ctx cx = {&app, win, a, state.id};
    component::TableColumn columns[] = {
        component::TableColumn::New(StrL("name"), StrL("Name")).Width(100),
        component::TableColumn::New(StrL("status"), StrL("Status"))
            .Width(100)
            .Paddings(Edges::New(2, 3, 2, 3)),
    };
    El* table = component::DataTable::New(&cx, StrL("short-header"), state)
                    ->Columns(columns, 2)
                    ->Rows(2, nullptr, nullptr)
                    ->HeaderRowHeight(18)
                    ->H(100)
                    ->BuildEl();
    LayoutEl(nullptr, table, 0, 0, 220, 100, 14, Rgba{});
    El* name = FindA11y(table, AccessibilityRole::ColumnHeader, "Name");
    El* status = FindA11y(table, AccessibilityRole::ColumnHeader, "Status");
    utassert(name && name->first && name->first->first);
    utassert(status && status->first);
    if (name && name->first && name->first->first) {
        const El* label = name->first->first;
        utassert(name->first->style.pad.top == 0);
        utassert(name->first->style.pad.bottom == 0);
        utassert(name->first->style.pad.left == 8);
        utassertnear(label->Bounds().CenterY(), name->Bounds().CenterY());
    }
    if (status && status->first) {
        utassert(status->first->style.pad.top == columns[1].paddings.top);
        utassert(status->first->style.pad.bottom == columns[1].paddings.bottom);
    }
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

// collections.rs table_exposes_its_header_and_cells_to_assistive_technology,
// a_focused_table_is_its_named_grid and
// selectable_cells_report_their_selection. The focused-element check is the
// role on the same box that TrackFocus binds; this fixture does not move window
// focus.
static void TableExposesItsHeaderAndCellsToAssistiveTechnology() {
    App app;
    Window* win = new Window();
    win->app = &app;
    win->paint.headless = true;
    Arena* a = ArenaNew();
    Entity<TableState> state = EntityNewState<TableState>(&app);
    Ctx cx = {&app, win, a, state.id};
    TableState* st = state.Get(&app);
    st->rowSelectable = false;
    st->cellSelectable = false;
    El* plain = component::DataTable::New(&cx, StrL("plain"), state)
                    ->Columns(kA11yColumns, 2)
                    ->Rows(4, nullptr, nullptr)
                    ->BuildEl();
    El* inner = FindNamed(plain, "table-inner");
    utassert(plain->accessibility.role == AccessibilityRole::Table);
    utassert(plain->accessibility.hasRowCount && plain->accessibility
                                                         .rowCount == 5);
    utassert(plain->accessibility.hasColumnCount && plain->accessibility
                                                            .columnCount == 2);
    utassert(inner && inner->accessibility.role == AccessibilityRole::None);

    st->rowSelectable = true;
    El* grid = component::DataTable::New(&cx, StrL("grid"), state)
                   ->Columns(kA11yColumns, 2)
                   ->Rows(4, nullptr, nullptr)
                   ->CellLabel(A11yCellLabel)
                   ->AccessibilityLabel(StrL("Records"))
                   ->BuildEl();
    inner = FindNamed(grid, "table-inner");
    utassert(grid->accessibility.role == AccessibilityRole::Grid);
    utassert(base::StrEq(grid->accessibility.label, StrL("Records")));
    utassert(inner && inner->accessibility.role == AccessibilityRole::None);
    El* head = FindA11y(grid, AccessibilityRole::Row, nullptr);
    utassert(head && head->accessibility.hasRowIndex &&
             head->accessibility.rowIndex == 0);
    El* name = FindA11y(grid, AccessibilityRole::ColumnHeader, "Name");
    El* status = FindA11y(grid, AccessibilityRole::ColumnHeader, "Status");
    utassert(name && name->accessibility.hasColumnIndex &&
             name->accessibility.columnIndex == 0);
    utassert(status && status->accessibility.columnIndex == 1);
    El* cell = FindTableCell(grid, 3, 1);
    utassert(cell && cell->accessibility.role == AccessibilityRole::Cell);
    utassert(cell && base::StrEq(cell->accessibility.label, StrL("3:1")));

    st->cellSelectable = true;
    st->mode = TableSelectionMode::Cell;
    st->selectedCellRow = 2;
    st->selectedCellCol = 1;
    El* cells = component::DataTable::New(&cx, StrL("cells"), state)
                    ->Columns(kA11yColumns, 2)
                    ->Rows(4, nullptr, nullptr)
                    ->CellLabel(A11yCellLabel)
                    ->BuildEl();
    El* selected = FindTableCell(cells, 2, 1);
    El* other = FindTableCell(cells, 2, 0);
    utassert(selected && selected->accessibility
                                 .role == AccessibilityRole::GridCell);
    utassert(selected && selected->accessibility.hasSelected &&
             selected->accessibility.selected);
    const El* selection = selected ? selected->first : nullptr;
    const Theme& theme = ThemeNow(&app);
    utassert(selection && selection->style.absolute &&
             selection->style.border == 1 &&
             RgbaEq(selection->style.borderColor, theme.tableActiveBorder));
    utassert(other && other->accessibility.hasSelected &&
             !other->accessibility.selected);
    // Unfocused: the selection is reported, and it is not the active
    // descendant. state.rs adds that only while focus_handle is focused.
    utassert(selected && !selected->accessibility.activeDescendant);

    FocusHandleFocus(win, st->focus);
    El* focusedCells =
        component::DataTable::New(&cx, StrL("cells-focus"), state)
            ->Columns(kA11yColumns, 2)
            ->Rows(4, nullptr, nullptr)
            ->CellLabel(A11yCellLabel)
            ->BuildEl();
    El* focusedSelected = FindTableCell(focusedCells, 2, 1);
    El* focusedOther = FindTableCell(focusedCells, 2, 0);
    utassert(focusedSelected && focusedSelected->accessibility
                                    .activeDescendant);
    utassert(focusedOther && !focusedOther->accessibility.activeDescendant);

    st->cellSelectable = false;
    st->mode = TableSelectionMode::Row;
    st->selectedRow = 1;
    win->focusId = 0;
    El* idleRows = component::DataTable::New(&cx, StrL("rows-idle"), state)
                       ->Columns(kA11yColumns, 2)
                       ->Rows(4, nullptr, nullptr)
                       ->BuildEl();
    // Header is row index 0. Selected data row 1 is index 2; row 0 is 1.
    El* idleSelected = nullptr;
    El* idleNeighbor = nullptr;
    FindDataRows(idleRows, &idleSelected, &idleNeighbor);
    utassert(idleSelected && !idleSelected->accessibility.activeDescendant);
    utassert(idleNeighbor && !idleNeighbor->accessibility.activeDescendant);
    utassert(idleSelected && idleSelected->accessibility.hasSelected &&
             idleSelected->accessibility.selected);
    utassert(idleNeighbor && idleNeighbor->accessibility.hasSelected &&
             !idleNeighbor->accessibility.selected);
    FocusHandleFocus(win, st->focus);
    El* liveRows = component::DataTable::New(&cx, StrL("rows-focus"), state)
                       ->Columns(kA11yColumns, 2)
                       ->Rows(4, nullptr, nullptr)
                       ->BuildEl();
    El* liveSelected = nullptr;
    El* liveNeighbor = nullptr;
    FindDataRows(liveRows, &liveSelected, &liveNeighbor);
    utassert(liveSelected && liveSelected->accessibility.activeDescendant);
    utassert(liveNeighbor && !liveNeighbor->accessibility.activeDescendant);

    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

static El* FindRowIndex(El* e, int index) {
    if (!e) {
        return nullptr;
    }
    if (e->accessibility.role == AccessibilityRole::Row &&
        e->accessibility.hasRowIndex && e->accessibility.rowIndex == index) {
        return e;
    }
    for (El* c = e->first; c; c = c->next) {
        if (El* hit = FindRowIndex(c, index)) {
            return hit;
        }
    }
    return nullptr;
}

// collections.rs table_rows_are_named_after_their_cells. Row 3 is named
// from its cells, "3:0, 3:1". A table with no cell labels leaves the row
// unnamed. The index on the element is one past the data row.
static void TableRowsAreNamedAfterTheirCells() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Entity<TableState> state = EntityNewState<TableState>(&app);
    Ctx cx = {&app, win, a, state.id};
    int calls = 0;
    auto cellLabel = [](Ctx* cx, void* data, int row, int col) -> Str {
        ++*static_cast<int*>(data);
        return A11yCellLabel(cx, data, row, col);
    };
    El* inactive = component::DataTable::New(&cx, StrL("inactive"), state)
                       ->Columns(kA11yColumns, 2)
                       ->Rows(4, &calls, nullptr)
                       ->CellLabel(cellLabel)
                       ->BuildEl();
    El* inactiveRow = FindRowIndex(inactive, 4);
    utassert(inactiveRow && len(inactiveRow->accessibility.label) == 0);
    utassert(calls == 0);
    win->paint.headless = true;
    El* labelled = component::DataTable::New(&cx, StrL("labelled"), state)
                       ->Columns(kA11yColumns, 2)
                       ->Rows(4, nullptr, nullptr)
                       ->CellLabel(A11yCellLabel)
                       ->BuildEl();
    El* named = FindRowIndex(labelled, 4);
    utassert(named && named->accessibility.role == AccessibilityRole::Row);
    utassert(named &&
             base::StrEq(named->accessibility.label, StrL("3:0, 3:1")));

    Entity<TableState> plainState = EntityNewState<TableState>(&app);
    cx.self = plainState.id;
    El* plain = component::DataTable::New(&cx, StrL("plain"), plainState)
                    ->Columns(kA11yColumns, 2)
                    ->Rows(4, nullptr, nullptr)
                    ->BuildEl();
    El* unnamed = FindRowIndex(plain, 4);
    utassert(unnamed && unnamed->accessibility.role == AccessibilityRole::Row);
    utassert(unnamed && len(unnamed->accessibility.label) == 0);

    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

// collections.rs resizing_a_column_in_a_scrolled_table_follows_the_pointer.
// The painted edge in the drag is not where the press started. The width
// is the width then plus how far the pointer has moved.
static void ResizingAColumnFollowsThePointer() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Entity<TableState> state = EntityNewState<TableState>(&app);
    Ctx cx = {&app, win, a, state.id};
    TableState* s = state.Get(&app);
    s->colCount = 4;
    TableEnsureCols(s, 4);
    for (int i = 0; i < 4; i++) {
        s->colWidth[i] = 300;
    }
    MouseDownEvent down = {};
    down.button = MouseButton::Left;
    down.x = 1000;
    down.clickCount = 1;
    TableState::OnResizeMouseDown(s, &cx, &down, 2);
    DragMoveEvent drag = {};
    drag.drag.kind = kTableResizeDrag;
    drag.drag.ix = 2;
    drag.event.x = 900;
    drag.el = {0, 0, 40, 10};
    TableState::OnResizeDrag(s, &cx, &drag);
    utassert(s->colWidth[2] == 200.f);
    MouseUpEvent up = {};
    TableState::OnResizeEnd(s, &cx, &up);
    drag.event.x = 800;
    TableState::OnResizeDrag(s, &cx, &drag);
    utassert(s->colWidth[2] == 200.f);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

// The first right-fixed column has no leading resize handle: it would
// resize the previous column while the fixed edge stays put. The previous
// column's own handle remains. A column that is itself right-fixed still
// carries the handle of the right-fixed column before it.
static void TheFirstRightFixedColumnHasNoLeadingHandle() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.app = &app;
    cx.win = win;
    cx.a = a;
    Entity<TableState> state = EntityNewState<TableState>(&app);
    component::TableColumn cols[3] = {
        component::TableColumn::New(StrL("a"), StrL("A")).Width(100),
        component::TableColumn::New(StrL("b"), StrL("B")).Width(100),
        component::TableColumn::New(StrL("c"), StrL("C"))
            .Width(100)
            .FixedRight(),
    };
    El* root = component::DataTable::New(&cx, StrL("t"), state)
                   ->Columns(cols, 3)
                   ->Rows(1, nullptr, nullptr)
                   ->IntoEl();
    utassert(FindNumbered(root, StrL("resizable-handle"), 1));
    utassert(!FindNumbered(root, StrL("resizable-handle-leading"), 1));
    utassert(FindNumbered(root, StrL("resizable-handle"), 2));

    cols[1] = cols[1].FixedRight();
    El* both = component::DataTable::New(&cx, StrL("both"), state)
                   ->Columns(cols, 3)
                   ->Rows(1, nullptr, nullptr)
                   ->IntoEl();
    utassert(FindNumbered(both, StrL("resizable-handle-leading"), 1));

    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

// collections.rs table_pins_right_fixed_columns_while_scrolling. Eight
// columns of 180 in a 640-wide window, one pinned to each side. The right
// cell stays at the right edge, lines up with its header, and does not move
// when the columns between the pins scroll. Reported ranges count only
// those six.
struct RightPinView {
    Entity<TableState> table = {};
    int columns = 8;
    float colWidth = 180;
    bool pins = true;
    int leftPins = 1;
    bool rightPin = true;
    int ends[8] = {};
    int nends = 0;

    static void OnCols(Ctx*, void* data, int, int end) {
        RightPinView* self = (RightPinView*)data;
        if (self->nends < 8) {
            self->ends[self->nends++] = end;
        }
    }
    static El* Cell(Ctx* cx, void*, int, int) { return Div(cx->a); }
    static El* Render(RightPinView* self, Ctx* cx) {
        component::TableColumn cols[10];
        for (int i = 0; i < self->columns; i++) {
            Str name = StrDup(cx->a, fmt("Column %d", i));
            cols[i] = component::TableColumn::New(name, name)
                          .Width(self->colWidth);
        }
        if (self->pins) {
            for (int i = 0; i < self->leftPins; i++) {
                cols[i] = cols[i].FixedLeft();
            }
            if (self->rightPin) {
                int last = self->columns - 1;
                cols[last] = cols[last].FixedRight();
            }
        }
        return component::DataTable::New(cx, StrL("t"), self->table)
            ->Columns(cols, self->columns)
            ->Rows(3, self, Cell)
            ->OnVisibleCols(OnCols)
            ->IntoEl();
    }
};

static bool FindCol(const Window* win, AccessibilityRole role, int col,
                    Bounds* out, uint32_t* path = nullptr) {
    for (int i = 0; i < len(win->accessibility); i++) {
        const AccessibilityNode& node = win->accessibility[i];
        if (node.info.role == role && node.info.hasColumnIndex &&
            node.info.columnIndex == col && node.bounds.w > 0) {
            *out = node.bounds;
            if (path) *path = node.elementPath;
            return true;
        }
    }
    return false;
}

static bool SameBounds(Bounds a, Bounds b) {
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

// table/state.rs scroll_to_a_left_fixed_column_keeps_the_horizontal_offset.
static void ScrollingToALeftFixedColumnKeepsTheHorizontalOffset() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<RightPinView>(app);
    auto* view = entity.Get(app);
    view->table = EntityNewState<TableState>(app);
    view->columns = 10;
    view->colWidth = 100;
    view->leftPins = 2;
    view->rightPin = false;
    Window* win = TestWindowOpen(app, entity, 320, 200);
    TestDraw(win);
    TableState* table = view->table.Get(app);
    TableScrollToCol(table, 8, ScrollStrategy::Top);
    TestDraw(win);
    float offset = table->scrollX;
    utassert(offset > 0);
    TableScrollToCol(table, 0, ScrollStrategy::Top);
    TestDraw(win);
    utassertnear(table->scrollX, offset);
    TestAppFree(app);
}

static void RightFixedColumnsStayPutWhileScrolling() {
    App* app = TestAppNew();
    component::Init(app);
    Entity<RightPinView> view = EntityNew<RightPinView>(app);
    RightPinView* self = view.Get(app);
    self->table = EntityNewState<TableState>(app);
    Window* win = TestWindowOpen(app, view, 640, 320, 1);
    Bounds left = {};
    Bounds right = {};
    Bounds head = {};
    uint32_t leftPath = 0;
    uint32_t rightPath = 0;
    uint32_t scrollPath = 0;
    Bounds scroll = {};
    utassert(FindCol(win, AccessibilityRole::Cell, 0, &left, &leftPath));
    utassert(FindCol(win, AccessibilityRole::Cell, 7, &right, &rightPath));
    utassert(FindCol(win, AccessibilityRole::Cell, 1, &scroll, &scrollPath));
    utassert(leftPath && rightPath && scrollPath && leftPath != rightPath &&
             leftPath != scrollPath && rightPath != scrollPath);
    utassert(FindCol(win, AccessibilityRole::ColumnHeader, 7, &head));
    utassert(head.x == right.x);
    utassert(right.Right() > 600.f && right.Right() <= 640.f);

    TableState* table = self->table.Get(app);
    TableScrollToCol(table, 7, ScrollStrategy::Top);
    TestDraw(win);
    utassert(table->scrollX == 0);
    Bounds leftNow = {};
    Bounds rightNow = {};
    Bounds headNow = {};
    utassert(FindCol(win, AccessibilityRole::Cell, 0, &leftNow));
    utassert(FindCol(win, AccessibilityRole::Cell, 7, &rightNow));
    utassert(FindCol(win, AccessibilityRole::ColumnHeader, 7, &headNow));
    utassert(SameBounds(leftNow, left));
    utassert(SameBounds(rightNow, right));
    utassert(headNow.x == right.x);

    TableScrollToCol(table, 6, ScrollStrategy::Top);
    TestDraw(win);
    utassert(table->scrollX > 0);
    uint32_t leftPathNow = 0;
    uint32_t rightPathNow = 0;
    Bounds scrollNow = {};
    utassert(FindCol(win, AccessibilityRole::Cell, 0, &leftNow, &leftPathNow));
    utassert(
        FindCol(win, AccessibilityRole::Cell, 7, &rightNow, &rightPathNow));
    utassert(!FindCol(win, AccessibilityRole::Cell, 1, &scrollNow));
    utassert(FindCol(win, AccessibilityRole::Cell, 6, &scrollNow));
    utassert(leftPathNow == leftPath && rightPathNow == rightPath);
    utassert(FindCol(win, AccessibilityRole::ColumnHeader, 7, &headNow));
    utassert(SameBounds(leftNow, left));
    utassert(SameBounds(rightNow, right));
    utassert(headNow.x == right.x);
    utassert(self->nends > 0);
    for (int i = 0; i < self->nends; i++) {
        utassert(self->ends[i] <= 6);
    }
    utassert(self->ends[self->nends - 1] == 6);
    TableScrollToCol(table, 1, ScrollStrategy::Top);
    TestDraw(win);
    uint32_t scrollPathNow = 0;
    utassert(
        FindCol(win, AccessibilityRole::Cell, 1, &scrollNow, &scrollPathNow));
    utassert(scrollPathNow == scrollPath);
    TestAppFree(app);
}

static void AssertTableCellsAligned(Window* win, const int* cols, int count) {
    for (int i = 0; i < count; i++) {
        Bounds head = {};
        Bounds cell = {};
        utassert(FindCol(win, AccessibilityRole::ColumnHeader, cols[i], &head));
        utassert(FindCol(win, AccessibilityRole::Cell, cols[i], &cell));
        utassertnear(cell.x, head.x);
        utassertnear(cell.w, head.w);
    }
}

// table/state.rs: deferred_scroll_to_col_applies_on_first_layout.
static void DeferredColumnScrollAppliesOnFirstLayout() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<RightPinView>(app);
    RightPinView* self = view.Get(app);
    self->columns = 10;
    self->colWidth = 100;
    self->pins = false;
    self->table = EntityNewState<TableState>(app);
    TableState* s = self->table.Get(app);
    TableScrollToCol(s, 8, ScrollStrategy::Top);
    utassert(s->pendingScrollCol == 8 && s->scrollX == 0);
    Window* win = TestWindowOpen(app, view, 320, 200, 1);
    utassert(s->pendingScrollCol == -1 && s->scrollX > 0);
    utassert(s->visibleRange.colFirst <= 8 && s->visibleRange.colEnd > 8);
    Bounds cell = {};
    utassert(!FindCol(win, AccessibilityRole::Cell, 0, &cell));
    const int cols[] = {7, 8};
    AssertTableCellsAligned(win, cols, dimofi(cols));
    TestAppFree(app);
}

struct FrozenRowsTableView {
    Entity<TableState> table;
    El* root = nullptr;
    int rows = 40;
    int columns = 1;

    static El* Cell(Ctx* cx, void*, int, int) { return Div(cx->a); }

    static El* Render(FrozenRowsTableView* self, Ctx* cx) {
        auto* columns = (component::TableColumn*)Alloc(
            cx->a, self->columns * (int)sizeof(component::TableColumn));
        for (int c = 0; c < self->columns; c++) {
            Str label = StrDup(cx->a, fmt("Col %d", c));
            columns[c] = component::TableColumn::New(label, label).Width(100);
        }
        self->root = component::DataTable::New(cx, StrL("frozen"), self->table)
                         ->Columns(columns, self->columns)
                         ->Rows(self->rows, nullptr, Cell)
                         ->ScrollBounce(true)
                         ->IntoEl();
        return self->root;
    }
};

// table/state.rs
// frozen_rows_stay_visible_and_scroll_to_row_takes_table_indices.
static void FrozenRowsStayVisibleAndScrollToRowTakesTableIndices() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<FrozenRowsTableView>(app);
    auto* self = view.Get(app);
    self->table = EntityNewState<TableState>(app);
    auto* table = self->table.Get(app)->FrozenRows(2);
    utassert(table->FrozenRowCount() == 0);
    TableScrollToRow(table, 2, ScrollStrategy::Start);
    utassert(table->pendingScrollRow == 2);
    Window* win = TestWindowOpen(app, view, 240, 200, 1);
    TestDraw(win);
    utassert(table->FrozenRowCount() == 2);
    utassert(table->pendingScrollRow < 0);
    utassert(table->visibleRange.rowFirst == 2);

    auto rowBounds = [&](int row) {
        const El* element = FindNamed(self->root, fmt("row-%d", row).s);
        utassert(element && element->w > 0 && element->h > 0);
        return element ? element->Bounds() : Bounds{};
    };
    Bounds pinned = rowBounds(1);
    Point at = {pinned.CenterX(), pinned.CenterY()};
    TestSimulateScrollWheel(win, at, {0, -3 * table->rowH});
    TestDraw(win);
    utassert(SameBounds(rowBounds(1), pinned));
    utassert(table->visibleRange.rowFirst > 2);

    TableScrollToRow(table, 12, ScrollStrategy::Start);
    TestDraw(win);
    utassert(table->visibleRange.rowFirst == 12);
    Bounds visible = rowBounds(12);
    utassert(visible.y >= pinned.Bottom() && visible.y < 200);
    utassert(SameBounds(rowBounds(1), pinned));
    TableScrollToRow(table, 1, ScrollStrategy::Start);
    TestDraw(win);
    utassert(table->visibleRange.rowFirst == 12);
    TestSimulateClick(win, at);
    utassert(TableSelectedRow(table) == 1);

    table->SetFrozenRows(nullptr, 100);
    TableScrollToRow(table, 39, ScrollStrategy::Start);
    TestDraw(win);
    int frozen = table->FrozenRowCount();
    utassert(frozen >= 2 && frozen < 40);
    utassert(table->pageRows == 1);
    utassert(table->visibleRange.rowFirst <= 39 && table->visibleRange
                                                           .rowEnd == 40);
    utassert(rowBounds(39).y < 200);
    TestAppFree(app);
}

// table/state.rs frozen_rows_follow_horizontal_scroll.
static void FrozenRowsFollowHorizontalScroll() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<FrozenRowsTableView>(app);
    auto* self = view.Get(app);
    self->rows = 3;
    self->columns = 10;
    self->table = EntityNewState<TableState>(app);
    auto* table = self->table.Get(app)->FrozenRows(1);
    Window* win = TestWindowOpen(app, view, 320, 200, 1);
    TestDraw(win);
    utassert(table->FrozenRowCount() == 1);
    TableScrollToCol(table, 8, ScrollStrategy::Top);
    TestDraw(win);
    utassert(table->scrollX > 0);

    auto expectAligned = [&](int col) {
        Bounds header = {};
        utassert(FindCol(win, AccessibilityRole::ColumnHeader, col, &header));
        for (int row = 0; row <= 1; row++) {
            const El* cell = FindTableCell(self->root, row, col);
            utassert(cell && cell->w > 0);
            utassert(cell && TestNear(cell->Bounds().x, header.x));
        }
    };
    expectAligned(8);

    // Every row can freeze in a short transcript. The scrollable range
    // becomes empty, while the horizontal viewport still follows the header.
    table->SetFrozenRows(nullptr, 100);
    TestDraw(win);
    utassert(table->FrozenRowCount() == 3);
    utassert(table->visibleRange.rowFirst == 3 && table->visibleRange
                                                          .rowEnd == 3);
    TableScrollToCol(table, 4, ScrollStrategy::Top);
    TestDraw(win);
    expectAligned(4);
    TestAppFree(app);
}

static void DragTableHeader(Window* win, Point from, float toX, int steps) {
    TestSimulateMouseMove(win, from);
    TestSimulateMouseDown(win, from);
    for (int i = 1; i <= steps; i++) {
        float x = from.x + (toX - from.x) * (float)i / (float)steps;
        TestSimulateMouseMove(win, {x, from.y}, true);
    }
    TestSimulateMouseUp(win, {toX, from.y});
}

// collections.rs: resizing_a_column_in_a_scrolled_table_follows_the_pointer.
static void ShrinkingTheScrolledTableClampsBothPanes() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<RightPinView>(app);
    RightPinView* self = view.Get(app);
    self->columns = 4;
    self->colWidth = 300;
    self->pins = false;
    self->table = EntityNewState<TableState>(app);
    TableState* s = self->table.Get(app);
    Window* win = TestWindowOpen(app, view, 640, 320, 1);
    s->scrollX =
        TableColOrigin(s, 4) + s->scrollTrailingWidth - s->bodyBounds.w;
    TestDraw(win);
    Bounds head = {};
    utassert(FindCol(win, AccessibilityRole::ColumnHeader, 2, &head));
    float x = head.Right() - 1;
    DragTableHeader(win, {x, head.y + head.h * 0.5f}, x - 100, 10);
    utassertnear(TableColWidth(s, 2, 0), 200);
    float maxScroll =
        TableColOrigin(s, 4) + s->scrollTrailingWidth - s->bodyBounds.w;
    utassertnear(s->scrollX, maxScroll);
    const int cols[] = {2, 3};
    AssertTableCellsAligned(win, cols, dimofi(cols));
    TestAppFree(app);
}

// collections.rs: table_aligns_body_cells_with_headers_after_reorder_and_rtl.
static void ReorderAndRtlKeepTableCellsAligned() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<RightPinView>(app);
    RightPinView* self = view.Get(app);
    self->table = EntityNewState<TableState>(app);
    TableState* s = self->table.Get(app);
    Window* win = TestWindowOpen(app, view, 640, 320, 1);
    Bounds head = {};
    utassert(FindCol(win, AccessibilityRole::ColumnHeader, 1, &head));
    float x = head.Right() - 1;
    DragTableHeader(win, {x, head.y + head.h * 0.5f}, x - 60, 6);
    utassertnear(TableColWidth(s, 1, 0), 120);
    Bounds next = {};
    utassert(FindCol(win, AccessibilityRole::ColumnHeader, 1, &head));
    utassert(FindCol(win, AccessibilityRole::ColumnHeader, 2, &next));
    DragTableHeader(win, {head.x + head.w * 0.5f, head.y + head.h * 0.5f},
                    next.x + next.w * 0.5f + 20, 6);
    utassert(TableColAt(s, 2) == 1);
    utassertnear(TableColWidth(s, TableColAt(s, 2), 0), 120);
    const int leading[] = {0, 1, 2, 7};
    const int trailing[] = {0, 5, 6, 7};
    AssertTableCellsAligned(win, leading, dimofi(leading));
    TableScrollToCol(s, 6, ScrollStrategy::Top);
    TestDraw(win);
    AssertTableCellsAligned(win, trailing, dimofi(trailing));
    LayoutDirectionSetGlobal(app, LayoutDirection::Rtl);
    TestDraw(win);
    AssertTableCellsAligned(win, trailing, dimofi(trailing));
    // Rust addresses the reordered slot. C++ scroll_to_col takes a logical
    // column, which is also the key retained by its cells after reordering.
    TableScrollToCol(s, TableColAt(s, 1), ScrollStrategy::Top);
    TestDraw(win);
    AssertTableCellsAligned(win, leading, dimofi(leading));
    TestAppFree(app);
}

static void AThemedTableRowKeepsItsOptionalHoverStyle() {
    TestSuite("table rows");
    App app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, nullptr, a};
    auto* row = component::TableRow::New(&cx);
    utassert(row->hoverStyle == nullptr);
    El* styled = row->Hover(StateStyle{}.Opacity(0.5f))->IntoEl();
    const ElStyleStates* states = styled->StyleStates();
    utassert(states && (states->hoverSet & StyleFieldOpacity));
    utassert(states && TestNear(states->hover.opacity, 0.5f));
    ArenaDelete(a);
    AppGlobalClear(&app);
}

// component/table/table.rs stores_an_explicit_row_id.
static void AThemedTableRowKeepsItsIdentityWhenRowsMove() {
    App app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, nullptr, a};
    auto build = [&](bool reversed, bool named) {
        auto* alice = component::TableRow::New(&cx)->Child(
            component::TableCell::New(&cx)->Child(Div(a)->Id(StrL("child"))));
        auto* bob = component::TableRow::New(&cx)->Child(
            component::TableCell::New(&cx)->Child(Div(a)->Id(StrL("child"))));
        utassert(!alice->id.s);
        if (named) {
            alice->Id(StrL("alice"));
            bob->Id(StrL("bob"));
        }
        El* group = component::TableBody::New(&cx)
                        ->Child(reversed ? bob : alice)
                        ->Child(reversed ? alice : bob)
                        ->IntoEl();
        IdsCollect(group);
        El* renderedAlice = reversed ? group->last : group->first;
        utassert(renderedAlice->accessibility.rowIndex == (reversed ? 2 : 1));
        return renderedAlice;
    };
    El* named = build(false, true);
    El* moved = build(true, true);
    utassert(StrEq(named->id, StrL("alice")));
    utassert(named->pathId == moved->pathId);
    utassert(named->first->first->pathId == moved->first->first->pathId);
    utassert(build(false, false)->pathId != build(true, false)->pathId);
    ArenaDelete(a);
    AppGlobalClear(&app);
}

struct SiblingThemedTables {
    static El* Render(SiblingThemedTables*, Ctx* cx) {
        auto table = [&](Str id, Str name) {
            return component::Table::New(cx, id)
                ->Child(component::TableHeader::New(cx)
                            ->Child(component::TableRow::New(cx)->Child(
                                component::TableHead::New(cx)
                                    ->Child(TextEl(cx->a, StrL("Name"))))))
                ->Child(component::TableBody::New(cx)
                            ->Child(component::TableRow::New(cx)->Child(
                                component::TableCell::New(cx)
                                    ->Child(TextEl(cx->a, name)))))
                ->IntoEl();
        };
        return Div(cx->a)
            ->FlexCol()
            ->Child(table(StrL("first"), StrL("Alice")))
            ->Child(table(StrL("second"), StrL("Bob")));
    }
};

// component/table/table.rs sibling_tables_keep_their_part_ids.
static void SiblingTablesKeepTheirPartIds() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<SiblingThemedTables>(app);
    Window* win = TestWindowOpen(app, entity, 400, 200);
    TestDraw(win);

    const AccessibilityNode* parts[2][3] = {};
    int table = -1;
    for (const AccessibilityNode& node : win->accessibility) {
        if (node.info.role == AccessibilityRole::Table) {
            table++;
        } else if (table >= 0 && table < 2) {
            if (node.info.role == AccessibilityRole::RowGroup) {
                int group = parts[table][0] ? 1 : 0;
                utassert(!parts[table][group]);
                parts[table][group] = &node;
            } else if (node.info.role == AccessibilityRole::Cell) {
                utassert(!parts[table][2]);
                parts[table][2] = &node;
            }
        }
    }

    utassert(table == 1);
    for (int part = 0; part < 3; part++) {
        const auto* first = parts[0][part];
        const auto* second = parts[1][part];
        utassert(first && second);
        if (first && second) {
            utassert(first->elementPath != second->elementPath);
            utassert(first->id != second->id);
            utassert(WindowAccessibilityNode(win, first->id) == first);
            utassert(WindowAccessibilityNode(win, second->id) == second);
        }
    }
    TestAppFree(app);
}

// table/state.rs
// programmatic_selection_keeps_the_viewport_but_keyboard_reveals.
static void ProgrammaticSelectionKeepsTheViewportButKeyboardReveals() {
    TableState s;
    s.rowCount = 100;
    s.colCount = 10;
    s.cellSelectable = true;
    s.viewportH = 80;
    s.bodyBounds.w = 160;
    TableEnsureCols(&s, s.colCount);
    for (int c = 0; c < s.colCount; c++) s.colWidth[c] = 100;
    s.scrollY = 128;
    s.scrollX = 100;
    Ctx cx = {};

    TableSetSelectedRow(&s, &cx, 60);
    utassert(s.scrollY == 128 && TableSelectedRow(&s) == 60);
    TableSetSelectedCol(&s, &cx, 8);
    utassert(s.scrollX == 100 && TableSelectedCol(&s) == 8);
    TableSetSelectedCell(&s, &cx, 40, 6);
    utassert(s.scrollY == 128 && s.scrollX == 100);
    TableSetSelection(&s, &cx, {TableSelectionKind::Row, 50, -1});
    utassert(s.scrollY == 128 && s.scrollX == 100);
    TablePerform(&s, &cx, TableAction::SelectNext);
    utassert(s.scrollY > 128 && TableSelectedRow(&s) == 51);
}

struct RecordsInContextMenu {
    Entity<TableState> table;
    Entity<PopupMenuState> outer;
    bool rowMenu = false;
    int invokedRow = -1;

    static El* Cell(Ctx* cx, void*, int row, int col) {
        return TextEl(cx->a, fmt("%d:%d", row, col));
    }

    static component::PopupMenu* RowMenu(Ctx*, void* data, int row,
                                         component::PopupMenu* menu) {
        auto* self = (RecordsInContextMenu*)data;
        self->invokedRow = row;
        return self->rowMenu ? menu->Menu(fmt("Open row %d", row)) : menu;
    }

    static El* Render(RecordsInContextMenu* self, Ctx* cx) {
        component::TableColumn columns[] = {
            component::TableColumn::New(StrL("a"), StrL("Column 0")).Width(180),
            component::TableColumn::New(StrL("b"), StrL("Column 1")).Width(180),
        };
        auto* enclosing = component::PopupMenu::New(cx, StrL("enclosing"));
        enclosing->Menu(StrL("Refresh"));
        self->outer = enclosing->state;
        El* table = component::DataTable::New(cx, StrL("records"), self->table)
                        ->Columns(columns, 2)
                        ->Rows(3, self, &Cell)
                        ->ContextMenu(&RowMenu)
                        ->RowHeight(32)
                        ->HeaderRowHeight(32)
                        ->H(260)
                        ->IntoEl();
        return component::ContextMenu::New(cx, StrL("list"))
            ->Child(Div(cx->a)->SizeFull()->Child(table))
            ->Menu(enclosing)
            ->IntoEl();
    }
};

// kit/tests/integration/collections.rs: an enclosing menu handles a header,
// blank space, and a row whose own builder supplies nothing.
static void TableContextMenuLetsTheEnclosingMenuHandleEmptySpace() {
    for (bool rowMenu : {false, true}) {
        for (Point point : {Point{100, 69}, Point{100, 22}, Point{100, 189}}) {
            App* app = TestAppNew();
            component::Init(app);
            auto entity = EntityNew<RecordsInContextMenu>(app);
            auto* view = entity.Get(app);
            view->table = EntityNewState<TableState>(app);
            view->rowMenu = rowMenu;
            Window* win = TestWindowOpen(app, entity, 640, 320);
            TestDraw(win);
            TestSimulateMouseDown(win, point, MouseButton::Right);
            TestSimulateMouseUp(win, point, MouseButton::Right);
            TestRunUntilParked(app);
            bool onRow = point.y == 69;
            utassert(view->outer.Get(app)->open == !(rowMenu && onRow));
            utassert(view->invokedRow == (onRow ? 1 : -1));
            TestAppFree(app);
        }
    }
}

struct RowMenuTable {
    Entity<TableState> table;
    int lastRow = -1;

    static El* Cell(Ctx* cx, void*, int, int) { return Div(cx->a); }

    static component::PopupMenu* RowMenu(Ctx*, void* data, int row,
                                         component::PopupMenu* menu) {
        ((RowMenuTable*)data)->lastRow = row;
        return menu->Menu(StrL("Open"));
    }

    static El* Render(RowMenuTable* self, Ctx* cx) {
        component::TableColumn columns[] = {
            component::TableColumn::New(StrL("c0"), StrL("Column 0")),
            component::TableColumn::New(StrL("c1"), StrL("Column 1")),
        };
        return Div(cx->a)->W(300)->H(200)->Child(
            component::DataTable::New(cx, StrL("row-menu"), self->table)
                ->Columns(columns, 2)
                ->Rows(40, self, &Cell)
                ->ContextMenu(&RowMenu)
                ->IntoEl());
    }
};

// Selects `selected`, with `frozen` leading rows frozen, and presses
// Shift+F10 in the table.
static int KeyboardMenuRow(int selected, int frozen) {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<RowMenuTable>(app);
    auto* self = view.Get(app);
    self->table = EntityNewState<TableState>(app);
    auto* table = self->table.Get(app)->FrozenRows(frozen);
    Window* win = TestWindowOpen(app, view, 400, 400);
    TestDraw(win);
    if (selected >= 0) {
        Ctx cx = {app, win, win->frameArena, self->table.id};
        TableSetSelectedRow(table, &cx, selected);
    }
    TestFocus(win, table->focus);
    TestDraw(win);
    TestSimulateKeystrokes(win, "shift-f10");
    TestDraw(win);
    if (selected >= 0) {
        // The keyboard leaves no right-click outline, and the row is in view.
        utassert(table->rightClickedRow == -1 && table->rowMenuRow == selected);
        utassert(selected < frozen ||
                 (table->visibleRange.rowFirst <= selected &&
                  selected < table->visibleRange.rowEnd));
        TestSimulateKeystrokes(win, "escape");
        TestDraw(win);
        utassert(table->rowMenuRow == -1);
    }
    int row = self->lastRow;
    TestAppFree(app);
    return row;
}

// table/state.rs shift_f10_opens_the_menu_of_the_selected_row.
static void ShiftF10OpensTheMenuOfTheSelectedRow() {
    utassert(KeyboardMenuRow(1, 0) == 1);
    // A row out of view scrolls in first.
    utassert(KeyboardMenuRow(30, 0) == 30);
    // A frozen row sits above the list, and the rows below it keep their
    // table index.
    utassert(KeyboardMenuRow(0, 1) == 0);
    utassert(KeyboardMenuRow(2, 1) == 2);
    // No selected row, no menu.
    utassert(KeyboardMenuRow(-1, 0) == -1);
}

struct WideHeaderView {
    Entity<TableState> table;
    int heads = 0;

    static int Columns(Ctx*, void* data) {
        // A frame may build the table twice. The count is the one that paints.
        ((WideHeaderView*)data)->heads = 0;
        return 500;
    }
    static int Rows(Ctx*, void*) { return 10; }
    static component::TableColumn Column(Ctx* cx, void*, int col) {
        Str name = StrDup(cx->a, fmt("c%d", col));
        return component::TableColumn::New(name, name).Width(120);
    }
    static El* Th(Ctx* cx, void* data, int) {
        ((WideHeaderView*)data)->heads++;
        return Div(cx->a);
    }
    static El* Td(Ctx* cx, void*, int, int) { return Div(cx->a); }

    static El* Render(WideHeaderView* self, Ctx* cx) {
        component::TableDelegate delegate = {};
        delegate.data = self;
        delegate.columnsCount = Columns;
        delegate.rowsCount = Rows;
        delegate.column = Column;
        delegate.renderTh = Th;
        delegate.renderTd = Td;
        return component::DataTable::New(cx, StrL("wide"), self->table)
            ->Delegate(delegate)
            ->H(200)
            ->IntoEl();
    }
};

static void FirstFrameBuildsOnlyVisibleHeaderColumns() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<WideHeaderView>(app);
    WideHeaderView* self = view.Get(app);
    self->table = EntityNewState<TableState>(app);
    TestWindowOpen(app, view, 800, 400);
    int first = self->heads;
    int fit = (int)((800.f + 200.f + 119.f) / 120.f) + 2;
    utassert(first > 0 && first <= fit);
    TestAppFree(app);
}

static bool TableRowsAre(const TableState* s, const int* expect, int n);

// state.rs mod cell_ranges. Six rows and five columns, of which the second
// does not take part in selection. The cell at row 2, column 2 is selected.
struct CellsView {
    Entity<TableState> table;
    int rows = 6;
    int cols = 5;
    int changes = 0;
    int passedOn = 0;
    // Whether the first and the last column are fixed.
    bool fixedCols = false;
    bool draggable = false;
    bool text = false;
    Entity<InputState> input = {};

    static void OnChange(CellsView* self, Ctx*, const void*) {
        self->changes++;
    }
    static void OnPassedOn(CellsView* self, Ctx*, const ActionEvent*) {
        self->passedOn++;
    }

    static El* Render(CellsView* self, Ctx* cx) {
        component::TableDelegate delegate = {};
        delegate.data = self;
        delegate.columnsCount = [](Ctx*, void* data) {
            return ((CellsView*)data)->cols;
        };
        delegate.rowsCount = [](Ctx*, void* data) {
            return ((CellsView*)data)->rows;
        };
        delegate.column = [](Ctx* cx, void* data, int col) {
            auto* self = (CellsView*)data;
            Str key = StrDup(cx->a, fmt("col-%d", col));
            component::TableColumn column = component::TableColumn::New(key, {})
                                                .Width(60)
                                                .Selectable(col != 1);
            if (self->fixedCols && col == 0) column = column.FixedLeft();
            if (self->fixedCols && col + 1 == self->cols) {
                column = column.FixedRight();
            }
            return column;
        };
        delegate.renderTd = [](Ctx* cx, void* data, int row, int col) {
            auto* self = (CellsView*)data;
            El* content = Div(cx->a)->H(20);
            if (self->draggable) {
                content->Id(StrL("content"))->OnDrag(StrL("dragged"), 0);
            }
            if (self->text) {
                Str id = StrDup(cx->a, fmt("text-%d-%d", row, col));
                content->Child(SelectableText::New(cx, id, StrL("cell"))
                                   ->IntoEl());
            }
            if (self->input.IsValid() && row == 1 && col == 2) {
                content->Child(component::Input::New(cx, StrL("cell-input"),
                                                     self->input.Get(cx))
                                   ->IntoEl());
            }
            return content;
        };
        delegate.cellText = [](Ctx* cx, void*, int row, int col) {
            if (row == 0 && col == 3) {
                return Str{};
            }
            if (row == 4 && col == 2) {
                return StrL("say \"hi\"");
            }
            if (row == 4 && col == 3) {
                return StrL("\"a\"\tb\nc");
            }
            return StrDup(cx->a, fmt("%d.%d", row, col));
        };
        if (TableState* table = self->table.Get(cx)) {
            table->onSelectionChange = Listen(cx, &CellsView::OnChange);
        }
        El* box = Div(cx->a)
                      ->OnAction(action::ExtendSelectionRight(),
                                 Listen(cx, &CellsView::OnPassedOn))
                      ->W(400)
                      ->H(300)
                      ->Child(component::DataTable::New(cx, StrL("cells"),
                                                        self->table)
                                  ->Delegate(delegate)
                                  ->IntoEl());
        return Div(cx->a)
            ->FlexCol()
            ->Child(TextSelectionLayer::New(cx))
            ->Child(box)
            ->Child(SelectableText::New(cx, StrL("paragraph"),
                                        StrL("next to the table"))
                        ->IntoEl());
    }
};

struct CellsFixture {
    App* app = nullptr;
    Entity<CellsView> view = {};
    Window* win = nullptr;
    Ctx cx = {};

    explicit CellsFixture(bool multiple, int rows = 6) {
        app = TestAppNew();
        component::Init(app);
        view = EntityNew<CellsView>(app);
        View()->rows = rows;
        View()->table = EntityNewState<TableState>(app);
        Table()->Multiple(multiple);
        Table()->cellSelectable = true;
        win = TestWindowOpen(app, view, 500, 400, 1);
        cx = {app, win, nullptr, View()->table.id};
        TableSetSelectedCell(Table(), &cx, 2, 2);
        TestFocus(win, Table()->focus);
        TestDraw(win);
        View()->changes = 0;
    }
    ~CellsFixture() { TestAppFree(app); }
    CellsView* View() { return view.Get(app); }
    TableState* Table() { return View()->table.Get(app); }
    void Keys(const char* keys) {
        TestSimulateKeystrokes(win, keys);
        TestDraw(win);
    }
    bool None() {
        TableCellRange cells;
        return !TableSelectedCells(Table(), &cells);
    }
    // The range, and its lead.
    bool Is(int rowStart, int rowEnd, int colStart, int colEnd, int row,
            int col) {
        TableCellRange cells;
        TableSelection lead = TableSelectionOf(Table());
        return TableSelectedCells(Table(), &cells) &&
               cells.rowStart == rowStart && cells.rowEnd == rowEnd &&
               cells.colStart == colStart && cells.colEnd == colEnd &&
               lead.kind == TableSelectionKind::Cell && lead.row == row &&
               lead.col == col;
    }
    // The middle of a cell in view.
    Point Center(int row, int col) {
        TableState* s = Table();
        float x = TableColOrigin(s, col) + s->colWidth[col] * 0.5f;
        if (col < s->fixedCols) {
            x += s->bodyBounds.x - TableColOrigin(s, s->fixedCols);
        } else if (col >= s->colCount - s->rightCols) {
            x += s->bodyBounds.Right() -
                 TableColOrigin(s, s->colCount - s->rightCols);
        } else {
            x += s->bodyBounds.x - TableColOrigin(s, s->fixedCols) - s->scrollX;
        }
        float y =
            s->bodyBounds.y + s->headBandH + ((float)row + 0.5f) * s->rowH;
        if (row >= s->FrozenRowCount()) y -= s->scrollY;
        return {x, y};
    }
    void MoveTo(Point at) { TestSimulateMouseMove(win, at, true); }
    // Presses in the first of the cells and drags to the others, without a
    // release.
    void Drag(std::initializer_list<TableSelection> cells) {
        bool first = true;
        for (const TableSelection& cell : cells) {
            Point at = Center(cell.row, cell.col);
            if (first) {
                TestSimulateMouseDown(win, at);
            } else {
                MoveTo(at);
            }
            first = false;
        }
    }
    void ReleaseAt(Point at) {
        TestSimulateMouseUp(win, at);
        TestDraw(win);
        utassert(!Table()->cellDrag.active);
    }
    void Release(int row, int col) { ReleaseAt(Center(row, col)); }
    void Wait(int frames) {
        for (int i = 0; i < frames; i++) TestAdvanceClock(app, 16);
        TestDraw(win);
    }
    bool TextIs(const char* want) {
        char text[64] = {};
        int n = TextSelection::SelectedText(win, app, text, sizeof(text));
        return StrEq(Str(text, n), Str(want));
    }
    bool HasText() { return !TextIs(""); }
    void Click(int row, int col, Modifiers modifiers = {}) {
        TestSimulateClick(win, Center(row, col), modifiers);
        TestDraw(win);
    }
    void Select(int row, int col) {
        TableSetSelectedCell(Table(), &cx, row, col);
    }
    // Selects from one cell to another, as Shift does.
    void SelectTo(int fromRow, int fromCol, int row, int col) {
        Select(fromRow, fromCol);
        TestDraw(win);
        Modifiers shift;
        shift.shift = true;
        Click(row, col, shift);
    }
    int Resize(int rows, int cols) {
        View()->changes = 0;
        View()->rows = rows;
        View()->cols = cols;
        TableRefreshCols(Table());
        TestDraw(win);
        return View()->changes;
    }
    Str Copy() {
        TestWriteToClipboard(StrL("before"));
        TestDispatchAction(win, input::Copy());
        Arena* a = ArenaNew();
        Str text = StrDup(TestReadFromClipboard(a));
        ArenaDelete(a);
        return text;
    }
};

static bool ClipboardIs(Str got, const char* want) {
    bool same = StrEq(got, want);
    StrFree(got);
    return same;
}

// state.rs copies_the_range_as_tab_separated_text.
static void CopiesTheRangeAsTabSeparatedText() {
    CellsFixture f(true);
    utassert(ClipboardIs(f.Copy(), "2.2"));
    // The column that opts out is not in the text either.
    f.Keys("shift-down shift-left");
    utassert(ClipboardIs(f.Copy(), "2.0\t2.2\n3.0\t3.2"));
    TableSetSelectedCell(f.Table(), &f.cx, 4, 2);
    TableExtendCells(f.Table(), &f.cx, 4, 3);
    utassert(ClipboardIs(f.Copy(), "say \"hi\"\t\"\"\"a\"\"\tb\nc\""));

    // An empty cell in the range keeps its place, and alone it is not copied.
    TableSetSelectedCell(f.Table(), &f.cx, 0, 2);
    TableExtendCells(f.Table(), &f.cx, 0, 4);
    utassert(ClipboardIs(f.Copy(), "0.2\t\t0.4"));
    TableSetSelectedCell(f.Table(), &f.cx, 0, 3);
    utassert(ClipboardIs(f.Copy(), "before"));

    // Rows are left to the application.
    TableSetSelectedRow(f.Table(), &f.cx, 1);
    utassert(ClipboardIs(f.Copy(), "before"));
}

// state.rs copies_only_the_rows_that_are_left.
static void CopiesOnlyTheRowsThatAreLeft() {
    CellsFixture f(true);
    TableExtendCells(f.Table(), &f.cx, 5, 2);
    f.Table()->rowCount = 4;
    Ctx cx = f.cx;
    cx.a = f.win->frameArena;
    StrBuilder text;
    utassert(TableSelectedCellsText(f.Table(), &cx, &text));
    Str copied = text.TakeStr();
    utassert(StrEq(copied, "2.2\n3.2"));
    StrFree(copied);
    f.Table()->rowCount = 1;
    StrBuilder none;
    utassert(!TableSelectedCellsText(f.Table(), &cx, &none));
}

// state.rs disabling_cell_selection_leaves_copy_to_the_application.
static void DisablingCellSelectionLeavesCopyToTheApplication() {
    CellsFixture f(true);
    f.Table()->cellSelectable = false;
    TableSetSelectedCell(f.Table(), &f.cx, 2, 2);
    utassert(ClipboardIs(f.Copy(), "before"));
}

// state.rs copy_in_a_cell_input_leaves_the_table_selection_alone.
static void CopyInACellInputLeavesTheTableSelectionAlone() {
    CellsFixture f(true);
    f.View()->input = EntityNewState<InputState>(f.app);
    TestDraw(f.win);
    InputFocus(f.View()->input.Get(f.app), f.app, f.win);
    TestSimulateInput(f.win, StrL("abc"));
    utassert(StrEq(InputValue(f.View()->input.Get(f.app)), "abc"));
    utassert(ClipboardIs(f.Copy(), "before"));
}

// state.rs a_single_selection_leaves_copying_to_the_application.
static void ASingleSelectionLeavesCopyingToTheApplication() {
    CellsFixture f(false);
    utassert(ClipboardIs(f.Copy(), "before"));
}

static void ShiftKeysSelectFromTheAnchor() {
    CellsFixture f(true);
    f.Keys("shift-right shift-down");
    utassert(f.Is(2, 4, 2, 4, 3, 3));
    utassert(f.View()->changes == 2);
    // The lead turns over the anchor, past the column that is not
    // selectable.
    f.Keys("shift-up shift-up shift-left shift-left");
    utassert(f.Is(1, 3, 0, 3, 1, 0));
    utassert(TableIsCellSelected(f.Table(), 2, 2));
    utassert(!TableIsCellSelected(f.Table(), 2, 1));
    utassert(!TableIsCellSelected(f.Table(), 3, 2));
    // Unlike without Shift, the ends do not wrap around.
    int before = f.View()->changes;
    f.Keys("shift-left");
    utassert(f.Is(1, 3, 0, 3, 1, 0));
    utassert(f.View()->changes == before);

    f.Keys("shift-end shift-pagedown");
    utassert(f.Is(2, 6, 2, 5, 5, 4));
    f.Keys("shift-home shift-pageup");
    utassert(f.Is(0, 3, 0, 3, 0, 0));

    // Without Shift the next cell is selected alone, from the lead.
    f.Keys("down");
    utassert(f.Is(1, 2, 0, 1, 1, 0));
    f.Keys("shift-down escape");
    utassert(f.None());
}

static void SelectAllSelectsEveryCellWhileOneIsSelected() {
    CellsFixture f(true);
    f.Keys("secondary-a");
    utassert(f.Is(0, 6, 0, 5, 5, 4));
    // Selecting rows drops the cells, and tells listeners once.
    f.View()->changes = 0;
    TableSetSelectedRow(f.Table(), &f.cx, 1);
    utassert(f.View()->changes == 1);
    utassert(f.None());
    const int row[] = {1};
    utassert(TableRowsAre(f.Table(), row, 1));
    f.Keys("secondary-a");
    utassert(TableSelectedRowCount(f.Table()) == 6);
}

static void OneCellAtATimeWithoutMultiple() {
    CellsFixture f(false);
    f.Keys("shift-down shift-right");
    utassert(f.Is(2, 3, 2, 3, 2, 2));
    utassert(f.View()->changes == 0);
}

static void ShiftToTheSideGoesOnWhileNoCellIsSelected() {
    CellsFixture f(true);
    TableSetSelectedRow(f.Table(), &f.cx, 1);
    f.Keys("shift-right");
    utassert(f.View()->passedOn == 1);
    const int row[] = {1};
    utassert(TableRowsAre(f.Table(), row, 1));
    f.Select(2, 2);
    f.Keys("shift-right");
    utassert(f.Is(2, 3, 2, 4, 2, 3));
    utassert(f.View()->passedOn == 1);
}

static void ARangeLosesTheRowsAndColumnsThatAreGone() {
    CellsFixture f(true);
    f.Select(0, 0);
    f.Keys("secondary-a");
    utassert(f.Resize(4, 5) == 1);
    utassert(f.Is(0, 4, 0, 5, 3, 4));
    utassert(f.Resize(4, 3) == 1);
    utassert(f.Is(0, 4, 0, 3, 3, 2));
    // The corner does not go to a column that is not selectable.
    f.Select(0, 0);
    f.Keys("secondary-a");
    utassert(f.Resize(4, 2) == 1);
    utassert(f.Is(0, 4, 0, 1, 3, 0));
    f.Resize(4, 3);
    f.Select(0, 0);
    f.Keys("secondary-a");
    // More rows and columns, and the same ones again, change nothing.
    utassert(f.Resize(6, 5) == 0);
    utassert(f.Is(0, 4, 0, 3, 3, 2));

    // Either corner can be the one that is gone.
    f.SelectTo(5, 4, 1, 2);
    utassert(f.Is(1, 6, 2, 5, 1, 2));
    utassert(f.Resize(3, 4) == 1);
    utassert(f.Is(1, 3, 2, 4, 1, 2));

    const int sizes[][2] = {{1, 5}, {6, 2}, {0, 5}, {6, 0}};
    for (const auto& size : sizes) {
        f.Resize(6, 5);
        f.SelectTo(1, 2, 3, 3);
        utassert(f.Is(1, 4, 2, 4, 3, 3));
        utassert(f.Resize(size[0], size[1]) == 1);
        utassert(f.None());
        utassert(TableSelectionOf(f.Table()).kind == TableSelectionKind::None);
    }
}

static void SelectingNoRowsDropsTheCells() {
    CellsFixture f(true);
    TableSetSelectedRows(f.Table(), &f.cx, nullptr, 0);
    utassert(f.None());
    utassert(f.View()->changes == 1);
    TableSetSelectedRows(f.Table(), &f.cx, nullptr, 0);
    utassert(f.View()->changes == 1);
}

static void ShiftClickSelectsARange() {
    CellsFixture f(true);
    Modifiers shift;
    shift.shift = true;
    f.Click(4, 3, shift);
    utassert(f.Is(2, 5, 2, 4, 4, 3));
    f.Click(1, 0, shift);
    utassert(f.Is(1, 3, 0, 3, 1, 0));
    f.Click(3, 1, shift);
    utassert(f.Is(1, 3, 0, 3, 1, 0));
    // A click on the lead selects it alone before it can select its row.
    f.Table()->rowHeader = false;
    TestDraw(f.win);
    f.Click(1, 0);
    utassert(f.Is(1, 2, 0, 1, 1, 0));
}

static TableSelection Cell(int row, int col) {
    return {TableSelectionKind::Cell, row, col};
}

static void ADragSelectsFromThePressedCell() {
    CellsFixture f(true);
    f.Drag({Cell(1, 2), Cell(2, 3), Cell(3, 4)});
    utassert(f.Is(1, 4, 2, 5, 3, 4));
    utassert(f.View()->changes == 2);
    f.Release(3, 4);
    utassert(f.Is(1, 4, 2, 5, 3, 4));
    // Over the anchor, to a column that is not selectable.
    f.Drag({Cell(3, 3), Cell(1, 1)});
    utassert(f.Is(1, 4, 2, 4, 1, 2));
    f.Release(1, 1);
    utassert(f.Is(1, 4, 2, 4, 1, 2));
    // The pointer is free again.
    TestSimulateMouseMove(f.win, f.Center(5, 4));
    utassert(f.Is(1, 4, 2, 4, 1, 2));
    f.Keys("shift-down");
    utassert(f.Is(2, 4, 2, 4, 2, 2));
    // The release in the pressed row does not select the row.
    f.Drag({Cell(5, 4), Cell(5, 2)});
    f.Release(5, 2);
    utassert(f.Is(5, 6, 2, 5, 5, 2));
}

static void ADragInsideOneCellIsAClick() {
    CellsFixture f(true);
    Point start = f.Center(4, 3);
    TestSimulateMouseDown(f.win, start);
    f.MoveTo({start.x + 3, start.y + 3});
    utassert(f.Is(2, 3, 2, 3, 2, 2));
    f.Release(4, 3);
    utassert(f.Is(4, 5, 3, 4, 4, 3));
}

static void ADragBackToThePressedCellSelectsItAlone() {
    // Without a row header, a click on the selected cell selects its row.
    CellsFixture f(true);
    f.Table()->rowHeader = false;
    TestDraw(f.win);
    f.Drag({Cell(2, 2), Cell(3, 3), Cell(2, 2)});
    f.Release(2, 2);
    utassert(f.Is(2, 3, 2, 3, 2, 2));
}

static void ADragPastTheEdgeScrolls() {
    CellsFixture f(true, 200);
    f.Drag({Cell(1, 2), Cell(3, 3)});
    const Bounds& body = f.Table()->bodyBounds;
    Point below = {body.Right() + 50, body.Bottom() + 50};
    f.MoveTo(below);
    f.Wait(20);
    TableCellRange cells;
    utassert(TableSelectedCells(f.Table(), &cells));
    utassert(cells.rowStart == 1 && cells.colStart == 2 && cells.colEnd == 5);
    utassert(cells.rowEnd > 15);
    // The release stops it.
    f.ReleaseAt(below);
    f.Wait(5);
    TableCellRange after;
    utassert(TableSelectedCells(f.Table(), &after));
    utassert(after.rowStart == 1 && after.rowEnd == cells.rowEnd);
}

static void ADragReachesFrozenRowsOnceTheOthersAreAtTheTop() {
    CellsFixture f(true, 200);
    f.Table()->FrozenRows(2);
    TestDraw(f.win);
    f.Drag({Cell(4, 2), Cell(1, 3)});
    utassert(f.Is(1, 5, 2, 4, 1, 3));
    f.Release(1, 3);

    f.Table()->scrollY = f.Table()->rowH * 50;
    TestDraw(f.win);
    f.Drag({Cell(54, 2), Cell(1, 3)});
    utassert(f.Is(52, 55, 2, 4, 52, 3));
    f.Release(1, 3);
    // From a frozen row, the others are the ones that wait.
    f.Drag({Cell(0, 2), Cell(1, 3)});
    utassert(f.Is(0, 2, 2, 4, 1, 3));
    f.Release(1, 3);
}

// A table whose first and last column are fixed, with more columns between
// them than fit.
static void OpenFixedCells(CellsFixture* f) {
    f->Table()->FrozenRows(2);
    f->View()->cols = 12;
    f->View()->fixedCols = true;
    TableRefreshCols(f->Table());
    TestDraw(f->win);
    TestDraw(f->win);
}

static void ADragReachesTheFixedColumnsOfTheOtherSide() {
    CellsFixture f(true, 200);
    OpenFixedCells(&f);
    // The columns between them scroll by first.
    f.Drag({Cell(0, 0), Cell(1, 11)});
    TableCellRange cells;
    utassert(TableSelectedCells(f.Table(), &cells));
    utassert(cells.colStart == 0 && cells.colEnd < 11);
    f.Wait(40);
    utassert(f.Is(0, 2, 0, 12, 1, 11));
    f.Release(1, 11);
    f.Drag({Cell(0, 11), Cell(1, 0)});
    f.Wait(40);
    utassert(f.Is(0, 2, 0, 12, 1, 0));
    f.Release(1, 0);
}

static void ADragWithinFixedCellsDoesNotScroll() {
    CellsFixture f(true, 200);
    OpenFixedCells(&f);
    TableState* s = f.Table();
    s->scrollX = 150;
    s->scrollY = 1000;
    TestDraw(f.win);
    utassertnear(s->scrollX, 150);
    const int cells[][4] = {{0, 0, 1, 0}, {1, 11, 0, 11}};
    for (const auto& c : cells) {
        f.Drag({Cell(c[0], c[1]), Cell(c[2], c[3])});
        f.Wait(5);
        utassert(s->scrollX == 150 && s->scrollY == 1000);
        f.Release(c[2], c[3]);
    }
    // A click that shakes is no drag, wherever it is.
    Point start = f.Center(0, 0);
    TestSimulateMouseDown(f.win, start);
    f.MoveTo({start.x + 3, start.y + 3});
    f.Wait(5);
    utassert(s->scrollX == 150 && s->scrollY == 1000);
    f.ReleaseAt(start);
}

// Drags from `start` along the edge there, then `inwards` and past the edge.
static void CheckDragAlongEdge(CellsFixture* f, Point start, Point along,
                               Point inwards) {
    TableState* s = f->Table();
    Point before = {s->scrollX, s->scrollY};
    auto dragTo = [&](float x, float y) {
        f->MoveTo({x, y});
        f->Wait(3);
        return Point{s->scrollX, s->scrollY};
    };
    auto same = [](Point a, Point b) { return a.x == b.x && a.y == b.y; };
    TestSimulateMouseDown(f->win, start);
    utassert(same(dragTo(start.x + along.x, start.y + along.y), before));
    TableCellRange cells;
    utassert(TableSelectedCells(s, &cells));
    utassert(
        (cells.rowEnd - cells.rowStart) * (cells.colEnd - cells.colStart) == 2);
    utassert(same(dragTo(start.x + inwards.x, start.y + inwards.y), before));
    Point past = dragTo(start.x - inwards.x * 0.5f, start.y - inwards.y * 0.5f);
    utassert(!same(past, before));
    // The pressed row or column is elsewhere now, and the edge scrolls.
    utassert(!same(dragTo(start.x, start.y), past));
    f->ReleaseAt(start);
}

static void ADragAlongTheFirstOrLastRowDoesNotScroll() {
    CellsFixture f(true, 200);
    TableState* s = f.Table();
    for (bool atEnd : {false, true}) {
        float top = s->bodyBounds.y + s->headBandH;
        // A whole row is at the edge.
        s->scrollY = s->rowH * 50 - (atEnd ? s->viewportH : 0);
        TestDraw(f.win);
        float edge = atEnd ? top + s->viewportH - 6 : top + 6;
        CheckDragAlongEdge(&f, {f.Center(0, 2).x, edge}, {60, 0},
                           {0, atEnd ? -s->rowH : s->rowH});
    }
}

static void ADragAlongTheFirstOrLastColumnDoesNotScroll() {
    CellsFixture f(true, 200);
    OpenFixedCells(&f);
    TableState* s = f.Table();
    for (bool atEnd : {false, true}) {
        const Bounds& cols = s->bodyBounds;
        s->scrollX = 300 - (atEnd ? cols.w : 0);
        s->scrollY = 1000;
        TestDraw(f.win);
        float edge = atEnd ? cols.Right() - 14 : cols.x + 6;
        CheckDragAlongEdge(&f, {edge, cols.y + cols.h * 0.5f}, {0, s->rowH},
                           {atEnd ? -60.f : 60.f, 0});
    }
}

static void TheWheelMovesADragOn() {
    CellsFixture f(true, 200);
    float rowH = f.Table()->rowH;
    auto wheel = [&](float rows, int row, int col) {
        TestSimulateScrollWheel(f.win, f.Center(row, col), {0, rowH * -rows});
        TestDraw(f.win);
    };
    f.Drag({Cell(1, 2), Cell(3, 3)});
    wheel(4, 3, 3);
    utassert(f.Is(1, 8, 2, 4, 7, 3));
    wheel(-2, 7, 3);
    utassert(f.Is(1, 6, 2, 4, 5, 3));
    f.Release(5, 3);
    // Not after the release.
    wheel(2, 5, 3);
    utassert(f.Is(1, 6, 2, 4, 5, 3));
    // Nor when the press belongs to the content.
    f.Drag({Cell(6, 2)});
    TestFocus(f.win, FocusHandleNew(f.app));
    wheel(2, 6, 2);
    utassert(f.Is(1, 6, 2, 4, 5, 3));
}

static void ADragSelectsEitherCellsOrText() {
    CellsFixture f(true, 200);
    f.View()->text = true;
    TestDraw(f.win);
    auto press = [&](int row, int col) {
        // From the start of the text to its end.
        Point start = f.Center(row, col);
        start.x -= 20;
        TestSimulateMouseDown(f.win, start);
        f.MoveTo({start.x + 40, start.y});
    };
    // Within one cell it is the text.
    press(1, 2);
    utassert(f.HasText());
    utassert(f.Is(2, 3, 2, 3, 2, 2));
    // From the next one on it is the cells, also back and past the table.
    f.MoveTo(f.Center(3, 3));
    utassert(!f.HasText());
    utassert(f.Is(1, 4, 2, 4, 3, 3));
    f.MoveTo(f.Center(1, 2));
    utassert(!f.HasText());
    utassert(f.Is(1, 2, 2, 3, 1, 2));
    f.MoveTo(f.Center(2, 3));
    utassert(!f.HasText());
    utassert(f.Is(1, 3, 2, 4, 2, 3));
    Point paragraph = {60, 312};
    f.MoveTo(paragraph);
    utassert(!f.HasText());
    f.ReleaseAt(paragraph);
    utassert(!f.HasText());

    // The next cell can also come to the pointer.
    TableClearSelection(f.Table(), &f.cx);
    f.Table()->scrollY = 0;
    TestDraw(f.win);
    press(1, 2);
    utassert(f.HasText());
    TestSimulateScrollWheel(f.win, f.Center(1, 2), {0, -60});
    utassert(!f.HasText());
    TableCellRange cells;
    utassert(TableSelectedCells(f.Table(), &cells));
    utassert(cells.rowStart == 1 && cells.rowEnd > 2);
}

static void AShiftClickSelectsEitherCellsOrText() {
    CellsFixture f(true, 200);
    f.View()->text = true;
    TestDraw(f.win);
    Modifiers shift;
    shift.shift = true;
    Point start = f.Center(1, 2);
    start.x -= 20;
    TestSimulateClick(f.win, start);
    // In the selected cell it extends the text, in another one the range.
    TestSimulateClick(f.win, {start.x + 40, start.y}, shift);
    utassert(f.HasText());
    utassert(f.Is(1, 2, 2, 3, 1, 2));
    Point at = f.Center(3, 3);
    TestSimulateMouseDown(f.win, at, MouseButton::Left, shift);
    utassert(!f.HasText());
    TestSimulateMouseUp(f.win, at, MouseButton::Left, shift);
    utassert(f.Is(1, 4, 2, 4, 3, 3));
    utassert(!f.HasText());
}

static void ADragGoesOnWithTheRowsThatAreLeft() {
    CellsFixture f(true);
    // The pressed cell goes away, but not the whole range.
    f.Drag({Cell(5, 4), Cell(1, 2)});
    f.Resize(3, 5);
    utassert(f.Is(1, 3, 2, 5, 1, 2));
    f.MoveTo(f.Center(0, 3));
    utassert(f.Is(0, 3, 3, 5, 0, 3));
    f.Release(0, 3);

    // Nothing of the range is left, or of the cell before the first move.
    for (bool moved : {true, false}) {
        f.Resize(6, 5);
        TableClearSelection(f.Table(), &f.cx);
        f.Drag({Cell(4, 2)});
        if (moved) f.MoveTo(f.Center(5, 3));
        f.Resize(3, 5);
        f.MoveTo(f.Center(1, 3));
        utassert(f.None());
        f.ReleaseAt({0, 0});
    }
}

static void EscapeEndsADrag() {
    CellsFixture f(true);
    f.Drag({Cell(5, 4), Cell(5, 2)});
    f.Keys("escape");
    f.MoveTo(f.Center(5, 3));
    utassert(f.None());
    // The release in the pressed row is still no click.
    f.Release(5, 3);
    utassert(TableSelectionOf(f.Table()).kind == TableSelectionKind::None);
}

static void ADragOfTheContentSelectsNothing() {
    CellsFixture f(true);
    f.View()->draggable = true;
    TestDraw(f.win);
    f.Drag({Cell(1, 2), Cell(3, 3), Cell(4, 4)});
    utassert(f.win->activeDrag.IsValid());
    utassert(f.Is(2, 3, 2, 3, 2, 2));
    utassert(f.View()->changes == 0);
}

static void APressThatBelongsToTheContentSelectsNothing() {
    CellsFixture f(true);
    f.Drag({Cell(1, 2)});
    // As an input in the cell does.
    TestFocus(f.win, FocusHandleNew(f.app));
    f.MoveTo(f.Center(3, 3));
    utassert(f.Is(2, 3, 2, 3, 2, 2));
}

static void ASingleSelectionHasNoDrag() {
    CellsFixture f(false);
    f.Drag({Cell(1, 2), Cell(3, 3)});
    utassert(f.Is(2, 3, 2, 3, 2, 2));
    f.Release(3, 3);
    utassert(f.Is(2, 3, 2, 3, 2, 2));
}

// state.rs mod fill_column. The table is as wide as the view says, with no
// border.
struct FillColumnView {
    Entity<TableState> table;
    component::TableColumn columns[10] = {};
    int count = 0;
    bool fill[10] = {};
    int leftGroup = 0;
    float groupWidths[2] = {};
    int lastEmpty = 0;
    float width = 0;
    bool refreshOnRender = false;

    void Add(const char* key, float w, bool fills = false, float minW = 20) {
        columns[count] = component::TableColumn::New(Str(key), Str(key))
                             .Width(w)
                             .MinWidth(minW);
        fill[count++] = fills;
    }

    static El* Render(FillColumnView* self, Ctx* cx) {
        if (self->refreshOnRender) {
            TableRefreshCols(self->table.Get(cx));
        }
        component::TableDelegate delegate = {};
        delegate.data = self;
        delegate.columnsCount = [](Ctx*, void* data) {
            auto* self = (FillColumnView*)data;
            // A frame may build the table twice. Keep the one that paints.
            self->lastEmpty = 0;
            return self->count;
        };
        delegate.rowsCount = [](Ctx*, void*) { return 4; };
        delegate.column = [](Ctx*, void* data, int col) {
            return ((FillColumnView*)data)->columns[col];
        };
        delegate.fillColumn = [](Ctx*, void* data, int col) {
            return ((FillColumnView*)data)->fill[col];
        };
        if (self->leftGroup > 0) {
            delegate.groupHeaders = [](Ctx*, void* data,
                                       component::DataTable* table) {
                auto* self = (FillColumnView*)data;
                component::ColumnGroup groups[] = {
                    component::ColumnGroup::New(StrL("Left"), (size_t)self
                                                                  ->leftGroup),
                    component::ColumnGroup::New(
                        StrL("Right"), (size_t)(self->count - self->leftGroup)),
                };
                table->GroupHeader(groups, 2);
            };
            delegate.renderGroupTh = [](Ctx* cx, void* data, Str label, int,
                                        float width) {
                auto* self = (FillColumnView*)data;
                self->groupWidths[StrEq(label, "Left") ? 0 : 1] = width;
                return Div(cx->a);
            };
        }
        delegate.renderTd = [](Ctx* cx, void*, int, int) { return Div(cx->a); };
        delegate.renderLastEmptyCol = [](Ctx* cx, void* data) {
            ((FillColumnView*)data)->lastEmpty++;
            return Div(cx->a)->W(12)->Shrink0();
        };
        return Div(cx->a)
            ->W(self->width)
            ->H(200)
            ->Child(component::DataTable::New(cx, StrL("fill"), self->table)
                        ->Delegate(delegate)
                        ->Bordered(false)
                        ->IntoEl());
    }
};

struct FillFixture {
    App* app = nullptr;
    Entity<FillColumnView> view = {};
    Window* win = nullptr;

    FillFixture() {
        app = TestAppNew();
        component::Init(app);
        view = EntityNew<FillColumnView>(app);
        view.Get(app)->table = EntityNewState<TableState>(app);
    }
    ~FillFixture() { TestAppFree(app); }
    FillColumnView* View() { return view.Get(app); }
    TableState* Table() { return View()->table.Get(app); }
    void Open(float width) {
        View()->width = width;
        win = TestWindowOpen(app, view, 1600, 400, 1);
    }
    void SetWidth(float width) {
        View()->width = width;
        TestDraw(win);
    }
    void Resize(int col, float width) {
        Ctx cx = {app, win, nullptr, View()->table.id};
        TableResizeCol(Table(), &cx, col, width);
    }
    void Widths(std::initializer_list<float> want) {
        int i = 0;
        for (float w : want) {
            utassertnear(TableColWidth(Table(), i, -1), w);
            i++;
        }
        utassert(i == Table()->colCount);
    }
};

static void AFillColumnTakesTheWidthTheOthersLeave() {
    FillFixture f;
    f.View()->Add("name", 140);
    f.View()->Add("size", 80);
    f.View()->Add("the path of the file in its project", 100, true, 60);
    f.Open(600);
    // The header and the body agree in the first frame, and the last column
    // ends at the table's edge.
    f.Widths({140, 80, 380});
    utassert(f.win->frameSeq == 1);
    const Bounds& head = f.Table()->colBounds[2];
    utassertnear(head.x, 220);
    utassertnear(head.Right(), 600);
    utassert(f.View()->lastEmpty == 0);
    utassertnear(f.Table()->scrollTrailingWidth, 0);

    // Another column's resize is taken up at once.
    f.Resize(0, 200);
    f.Widths({200, 80, 320});
    f.SetWidth(500);
    f.Widths({200, 80, 220});
    utassertnear(f.Table()->colBounds[2].Right(), 500);
    // The minimum holds, also when the title is wider.
    f.SetWidth(300);
    f.Widths({200, 80, 60});
}

static void AResizedFillColumnKeepsItsWidthUntilRefresh() {
    FillFixture f;
    f.View()->Add("name", 100);
    f.View()->Add("path", 100, true);
    f.Open(600);
    f.Widths({100, 500});
    // Also when it is given the width it already has.
    f.Resize(1, 500);
    f.SetWidth(700);
    f.Widths({100, 500});
    utassert(f.View()->lastEmpty > 0);
    TableRefreshCols(f.Table());
    TestDraw(f.win);
    f.Widths({100, 600});
    utassert(f.View()->lastEmpty == 0);
}

static void FillColumnsShareTheWidthAndKeepTheirMinWidth() {
    FillFixture f;
    f.View()->Add("pinned", 100, true);
    f.View()->columns[0] = f.View()->columns[0].FixedLeft();
    f.View()->Add("name", 100);
    f.View()->Add("a", 100, true, 200);
    f.View()->Add("b", 100, true, 50);
    // Fixed columns keep their own width.
    f.View()->Add("pinned-right", 100, true);
    f.View()->columns[4] = f.View()->columns[4].FixedRight();
    f.Open(800);
    f.Widths({100, 100, 250, 250, 100});
    // An even share of 300 is below the first column's minimum.
    f.SetWidth(600);
    f.Widths({100, 100, 200, 100, 100});
    f.Resize(1, 120);
    f.Widths({100, 120, 200, 80, 100});
}

static void AMovedFillColumnStillFills() {
    FillFixture f;
    f.View()->Add("path", 100, true);
    f.View()->Add("name", 100);
    f.Open(600);
    utassert(TableMoveColumn(f.Table(), 0, 2));
    f.SetWidth(700);
    f.Widths({600, 100});
    utassertnear(f.Table()->colBounds[1].Right(), 700);
}

static void GroupHeadersFollowAFillColumn() {
    FillFixture f;
    f.View()->Add("a", 100);
    f.View()->Add("b", 100);
    f.View()->Add("c", 100, true, 60);
    f.View()->leftGroup = 1;
    f.Open(500);
    for (float width : {800.f, 500.f}) {
        f.SetWidth(width);
        f.Widths({100, 100, width - 200});
        utassertnear(f.View()->groupWidths[1], width - 100);
    }
}

static void ColumnsUncoveredByANarrowerFillColumnGetTheirHeaders() {
    // The first build has room for the wide column only.
    FillFixture f;
    f.View()->Add("path", 2400, true);
    f.View()->Add("a", 100);
    f.View()->Add("b", 100);
    f.View()->Add("c", 100);
    f.Open(600);
    f.Widths({300, 100, 100, 100});
    const float rights[] = {300, 400, 500, 600};
    for (int i = 0; i < 4; i++) {
        utassertnear(f.Table()->colBounds[i].Right(), rights[i]);
    }
}

static void ATableRefreshedOnEveryRenderStopsAskingForFrames() {
    FillFixture f;
    f.View()->Add("a", 100, true);
    f.View()->Add("b", 100, true);
    f.View()->Add("c", 100, true);
    f.View()->leftGroup = 1;
    f.Open(800);
    f.View()->refreshOnRender = true;
    f.SetWidth(500);
    uint64_t before = f.win->frameSeq;
    TestAdvanceClock(f.app, 200);
    utassert(f.win->frameSeq <= before + 1);
}

static void FillColumnsScrolledOutOfTheHeaderShareTheWidth() {
    FillFixture f;
    for (int i = 0; i < 10; i++) {
        f.View()->Add("C", 100, i == 0 || i == 9, 100);
    }
    f.Open(500);
    f.Widths({100, 100, 100, 100, 100, 100, 100, 100, 100, 100});
    f.SetWidth(1400);
    utassertnear(TableColWidth(f.Table(), 0, -1), 300);
    utassertnear(TableColWidth(f.Table(), 9, -1), 300);
}

static bool TableRowsAre(const TableState* s, const int* expect, int n) {
    Vec<int> got;
    TableSelectedRows(s, &got);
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

// state.rs modifier clicks, shift keys, select-all and escape.
static void MultipleSelectionFollowsDesktopGestures() {
    TableState s;
    s.rowCount = 20;
    s.colCount = 2;
    s.Multiple(true);
    Ctx cx = {};
    TableClickRow(&s, &cx, 1, false, false);
    const int one[] = {1};
    utassert(TableRowsAre(&s, one, 1));
    TableClickRow(&s, &cx, 3, true, false);
    const int two[] = {1, 3};
    utassert(TableRowsAre(&s, two, 2));
    TableClickRow(&s, &cx, 5, false, true);
    const int range[] = {3, 4, 5};
    utassert(TableRowsAre(&s, range, 3));
    TableClickRow(&s, &cx, 0, true, false);
    TableClickRow(&s, &cx, 1, true, true);
    const int added[] = {0, 1, 3, 4, 5};
    utassert(TableRowsAre(&s, added, 5));
    TableClickRow(&s, &cx, 0, true, false);
    utassert(TableSelectedRow(&s) < 0);
    utassert(TableIsRowSelected(&s, 4));
    utassert(TableSelectedRowCount(&s) == 4);
    TableClickRow(&s, &cx, 6, false, false);
    const int only[] = {6};
    utassert(TableRowsAre(&s, only, 1));
    utassert(TableSelectedRow(&s) == 6);

    TableSetSelectedRow(&s, &cx, 5);
    TablePerform(&s, &cx, TableAction::ExtendDown);
    TablePerform(&s, &cx, TableAction::ExtendDown);
    const int down[] = {5, 6, 7};
    utassert(TableRowsAre(&s, down, 3));
    TablePerform(&s, &cx, TableAction::ExtendUp);
    TablePerform(&s, &cx, TableAction::ExtendUp);
    TablePerform(&s, &cx, TableAction::ExtendUp);
    const int back[] = {4, 5};
    utassert(TableRowsAre(&s, back, 2));
    TablePerform(&s, &cx, TableAction::SelectPrev);
    const int plain[] = {3};
    utassert(TableRowsAre(&s, plain, 1));
    TablePerform(&s, &cx, TableAction::SelectAll);
    utassert(TableSelectedRowCount(&s) == 20);
    TablePerform(&s, &cx, TableAction::Cancel);
    utassert(TableSelectedRowCount(&s) == 0);
    TablePerform(&s, &cx, TableAction::SelectAll);
    TablePerform(&s, &cx, TableAction::SelectAll);
    utassert(TableSelectedRowCount(&s) == 20);
}

struct KeyedRows {
    uint64_t id[4];
    static bool Key(void* data, int row, SelectionKey* out) {
        *out = SelectionKey::Id(((KeyedRows*)data)->id[row]);
        return true;
    }
};

static void KeyedRowsKeepTheirSelectionThroughAReorder() {
    KeyedRows keys = {{10, 20, 30, 40}};
    TableState s;
    s.rowCount = 4;
    s.colCount = 1;
    s.Multiple(true);
    s.rowKey = KeyedRows::Key;
    s.rowKeyData = &keys;
    Ctx cx = {};
    TableClickRow(&s, &cx, 0, false, false);
    TableClickRow(&s, &cx, 2, true, false);
    keys.id[0] = 30;
    keys.id[1] = 40;
    keys.id[2] = 10;
    keys.id[3] = 20;
    TableRowsChanged(&s, &cx);
    utassert(TableIsRowSelected(&s, 0));
    utassert(TableIsRowSelected(&s, 2));
    utassert(!TableIsRowSelected(&s, 1));
    utassert(TableSelectedRowCount(&s) == 2);
}

struct CountedKeys {
    uint64_t id[10];
    int calls = 0;
    static bool Key(void* data, int row, SelectionKey* out) {
        CountedKeys* keys = (CountedKeys*)data;
        keys->calls++;
        *out = SelectionKey::Id(keys->id[row]);
        return true;
    }
};

struct TableEventCount {
    int events = 0;
    static void On(TableEventCount* self, Ctx*, const TableEvent*) {
        self->events++;
    }
};

// state.rs single_selection_follows_its_row_by_key_without_events and
// single_selection_reads_a_key_only_when_selecting_and_emits_no_selection_events.
static void SingleSelectionFollowsItsRowByKeyWithoutEvents() {
    App app;
    Window win;
    CountedKeys keys = {};
    TableState s;
    Entity<TableEventCount> count = EntityNewState<TableEventCount>(&app);
    s.onEvent = ListenTo(count, &TableEventCount::On);
    s.rowCount = 10;
    s.colCount = 1;
    s.rowKey = CountedKeys::Key;
    s.rowKeyData = &keys;
    for (int i = 0; i < 10; i++) {
        keys.id[i] = (uint64_t)i;
    }
    Ctx cx = {&app, &win, nullptr, count.id};
    TableSetSelectedRow(&s, &cx, 3);
    utassert(keys.calls == 1);
    int events = count.Get(&app)->events;
    utassert(events > 0);

    for (int i = 0; i < 10; i++) {
        keys.id[i] = (uint64_t)(9 - i);
    }
    TableRowsChanged(&s, &cx);
    utassert(TableSelectedRow(&s) == 6);

    // The row is gone, and comes back with its key.
    const uint64_t without[] = {0, 1, 2, 4};
    memcpy(keys.id, without, sizeof(without));
    s.rowCount = 4;
    TableRowsChanged(&s, &cx);
    utassert(TableSelectedRow(&s) == -1);
    const uint64_t with[] = {4, 3, 2};
    memcpy(keys.id, with, sizeof(with));
    s.rowCount = 3;
    TableRowsChanged(&s, &cx);
    utassert(TableSelectedRow(&s) == 1);
    utassert(count.Get(&app)->events == events);

    // Clearing the selection forgets the key.
    TableClearSelection(&s, &cx);
    TableRowsChanged(&s, &cx);
    utassert(TableSelectedRow(&s) == -1);
    EntityDropAll(&app);
}

void TestDataTable() {
    FirstFrameBuildsOnlyVisibleHeaderColumns();
    CopiesTheRangeAsTabSeparatedText();
    CopiesOnlyTheRowsThatAreLeft();
    DisablingCellSelectionLeavesCopyToTheApplication();
    CopyInACellInputLeavesTheTableSelectionAlone();
    ASingleSelectionLeavesCopyingToTheApplication();
    ShiftKeysSelectFromTheAnchor();
    SelectAllSelectsEveryCellWhileOneIsSelected();
    OneCellAtATimeWithoutMultiple();
    ShiftToTheSideGoesOnWhileNoCellIsSelected();
    ARangeLosesTheRowsAndColumnsThatAreGone();
    SelectingNoRowsDropsTheCells();
    ShiftClickSelectsARange();
    ADragSelectsFromThePressedCell();
    ADragInsideOneCellIsAClick();
    ADragBackToThePressedCellSelectsItAlone();
    ADragPastTheEdgeScrolls();
    ADragReachesFrozenRowsOnceTheOthersAreAtTheTop();
    ADragReachesTheFixedColumnsOfTheOtherSide();
    ADragWithinFixedCellsDoesNotScroll();
    ADragAlongTheFirstOrLastRowDoesNotScroll();
    ADragAlongTheFirstOrLastColumnDoesNotScroll();
    TheWheelMovesADragOn();
    ADragSelectsEitherCellsOrText();
    AShiftClickSelectsEitherCellsOrText();
    ADragGoesOnWithTheRowsThatAreLeft();
    EscapeEndsADrag();
    ADragOfTheContentSelectsNothing();
    APressThatBelongsToTheContentSelectsNothing();
    ASingleSelectionHasNoDrag();
    AFillColumnTakesTheWidthTheOthersLeave();
    AResizedFillColumnKeepsItsWidthUntilRefresh();
    FillColumnsShareTheWidthAndKeepTheirMinWidth();
    AMovedFillColumnStillFills();
    GroupHeadersFollowAFillColumn();
    ColumnsUncoveredByANarrowerFillColumnGetTheirHeaders();
    ATableRefreshedOnEveryRenderStopsAskingForFrames();
    FillColumnsScrolledOutOfTheHeaderShareTheWidth();
    PageNavigationKeepsAnEmptyTableUnselected();
    ClickingACellInANonSelectableColumnKeepsTheSelection();
    KeyboardNavigationSkipsNonSelectableColumns();
    TableContextMenuLetsTheEnclosingMenuHandleEmptySpace();
    ShiftF10OpensTheMenuOfTheSelectedRow();
    ProgrammaticSelectionKeepsTheViewportButKeyboardReveals();
    AThemedTableRowKeepsItsOptionalHoverStyle();
    AThemedTableRowKeepsItsIdentityWhenRowsMove();
    SiblingTablesKeepTheirPartIds();
    ResizingAColumnFollowsThePointer();
    AFittedColumnHoldsItsContentOnWholeDevicePixels();
    AFitStaysWithinTheColumnAndEmitsOnlyOnAChange();
    AResizeDragAfterAFitWaitsForTheNextPress();
    AStripeFillReachesTheBottomOfTheViewport();
    AStripedTableFillsTheBodyBelowItsRows();
    ShortStripedTableSettlesWithFillerRows();
    FixedColsBorderFollowsTheFixedColumns();
    SortIconIsALabelledButtonThatCyclesTheSort();
    ShiftSortKeepsPriorityAfterColumnsMove();
    MultiSortSeedsAndReconcilesColumnKeys();
    SourceColumnBuildersKeepEveryField();
    EachColumnHasItsOwnResizeBounds();
    TheSourceDelegateDrivesTheTable();
    ThBgPaintsTheFullHeaderCell();
    ColumnTextAlignmentReachesTheHeaderAndTheCells();
    TableExposesItsHeaderAndCellsToAssistiveTechnology();
    TableRowsAreNamedAfterTheirCells();
    ADumpRangeIsClampedToTheTable();
    TwoTablesOnOnePageAreTwoTables();
    TheDelegateHearsAboutTheRangeOnlyWhenItMoves();
    TheVisibleColumnsAreTheOnesUnderTheOffset();
    ScrollingToAColumnBringsItIn();
    VisibleScrollableColumnRangeEdges();
    DeferredColumnScrollAppliesOnFirstLayout();
    FrozenRowsStayVisibleAndScrollToRowTakesTableIndices();
    FrozenRowsFollowHorizontalScroll();
    ShrinkingTheScrolledTableClampsBothPanes();
    ReorderAndRtlKeepTableCellsAligned();
    ARefreshGivesTheColumnsBackToTheCaller();
    RefreshDrawsTheTableAgain();
    KeysMoveOffARowThatIsGone();
    ASecondClickOnACellTakesTheRowWhenThereIsNoRowHeader();
    MultipleSelectionFollowsDesktopGestures();
    KeyedRowsKeepTheirSelectionThroughAReorder();
    SingleSelectionFollowsItsRowByKeyWithoutEvents();
    KeyboardLeavesRowsAloneWhenTheyAreNotSelectable();
    TableCopiesTheSelectedCells();
    TableSelectionGettersFollowTheActiveMode();
    TableRetainsNavigationPositionsWhenSelectionModeChanges();
    TableHomeAndEndSelectTheFirstAndLastRow();
    ARightClickMarksARowOrACellButNeverBoth();
    ARightClickedCellClearsOnTheNextClick();
    TestDataTableBuilder();
    ShortHeadersRemoveOnlyDefaultVerticalPadding();
    DataTableFocusRingFollowsTheBuilder();
    ACellIsOneNumber();
    AColumnKeepsItsWidthOnceItHasOne();
    ColumnResizeBoundsPreserveInitialWidths();
    AResizeIsClamped();
    TheGapIsAfterTheLastCentreLeftOfThePointer();
    AHeadDragNeverCrossesTheFixedBoundary();
    AHeadDragNeverCrossesTheRightFixedBoundary();
    TheFirstRightFixedColumnHasNoLeadingHandle();
    RightFixedColumnsStayPutWhileScrolling();
    ScrollingToALeftFixedColumnKeepsTheHorizontalOffset();
    AMovedColumnLandsInTheGap();
    MovingAColumnRebuildsTheGroupHeaderWidths();
    GroupAcrossAFixedBoundaryKeepsHeaderColumnsAligned();
    LoadMoreAsksNearTheEnd();
    TheKeyTable();
    TableKeepsFocusWhenACellSelectsItsRowOnMouseDown();
    TabMovesFocusThroughATableAsOneStop();
    TableModifierClicksSelectRowsUnlessTurnedOff();
    TableRowHeaderClickSelectsItsRowOnce();
    TheSortCycle();
    OnlyOneColumnCarriesTheSort();
    ATableWithoutAHeightFillsItsBox();
}
