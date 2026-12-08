/* Ported from crates/kit/examples/data_table_workflows.rs::tests. */

#include "Test.h"

#define GPUI_DATA_TABLE_WORKFLOWS_TEST
#include "../examples/data_table_workflows.cpp"
#undef GPUI_DATA_TABLE_WORKFLOWS_TEST

static void GroupingUsesFilteredRowsAndEditsUseOrderIdentity() {
    Orders orders;
    uint64_t id = orders.records[4].id;
    const int west = (int)Warehouse::West;
    const VisibleRow group = {true, west};
    const VisibleRow order = {false, 4};
    orders.grouped = true;
    orders.RebuildRows(StrL("  ALDER "), StrL(" west "));
    utassert(len(orders.rows) >= 2 && orders.rows[0] == group);
    utassert(len(orders.rows) >= 2 && orders.rows[1] == order);
    utassert(!orders.SetQuantity(id, StrL("-2")));
    utassert(!orders.SetQuantity(id, StrL("4294967296")));
    utassert(orders.SetQuantity(id, StrL("42")));

    orders.collapsed[west] = true;
    orders.RebuildRows(StrL("alder"), StrL("west"));
    utassert(len(orders.rows) == 1 && orders.rows[0] == group);
    utassert(orders.records[4].quantity == 42);
    utassert(orders.records[0].quantity == 1);
}

static const AccessibilityNode* FindWorkflowNode(Window* win,
                                                 AccessibilityRole role,
                                                 Str name) {
    for (const AccessibilityNode& node : win->accessibility) {
        if (node.info.role == role && StrEq(node.info.PlatformName(), name)) {
            return &node;
        }
    }
    return nullptr;
}

static void KeyboardEditValidatesSavesCancelsAndRestoresTableFocus() {
    App* app = TestAppNew();
    component::Init(app);
    BindOrderTableKeys();
    auto view = OrderTable::New(app);
    auto* host = view.Get(app);
    auto* table = host->table.Get(app);
    Window* win = TestWindowOpen(app, view, 500, 520);
    Ctx cx = {app, win, win->frameArena, view.id};

    TableSetSelectedCell(table, &cx, 0, kQuantityColumn);
    FocusHandleFocus(win, table->focus);
    TestDraw(win);
    utassert(table->scrollX == 0);
    TestSimulateKeystrokes(win, "f2");
    TestDraw(win);
    utassert(table->scrollX > 0);
    utassert(host->editingOrder == host->orders.records[0].id);
    utassert(FocusHandleIsFocused(win, host->quantity.focus));
    Selection selected = host->quantity.selectedRange;
    utassert(selected.start == 0 && selected.end == 1);

    InputSetValue(&host->quantity, StrL("-2"));
    TestDraw(win);
    TestSimulateKeystrokes(win, "enter");
    utassert(StrEq(host->rejected, StrL("-2")));
    utassert(host->orders.records[0].quantity == 1);
    utassert(FocusHandleIsFocused(win, host->quantity.focus));
    const auto* invalid =
        FindWorkflowNode(win, AccessibilityRole::TextInput,
                         StrL("Quantity must be a nonnegative whole number"));
    utassert(invalid);

    InputSetValue(&host->quantity, StrL(""));
    TestSimulateKeystrokes(win, "enter");
    utassert(host->rejected.s && len(host->rejected) == 0);
    TestSimulateInput(win, StrL("42"));
    utassert(!host->rejected.s);
    TestSimulateKeystrokes(win, "enter");
    TestDraw(win);
    utassert(host->orders.records[0].quantity == 42);
    utassert(!host->editingOrder && !host->rejected.s);
    utassert(FocusHandleIsFocused(win, table->focus));

    TestSimulateKeystrokes(win, "f2");
    TestDraw(win);
    utassert(host->editingOrder == host->orders.records[0].id);
    InputSetValue(&host->quantity, StrL("99"));
    TestSimulateKeystrokes(win, "escape");
    TestDraw(win);
    utassert(host->orders.records[0].quantity == 42);
    utassert(!host->editingOrder && FocusHandleIsFocused(win, table->focus));

    // Double-click the quantity after it moves to the first display column.
    // The delegate and the event continue to use its logical column ID.
    utassert(TableMoveColumn(table, kQuantityColumn, 0));
    TableScrollToCol(table, kQuantityColumn, ScrollStrategy::Top);
    TestDraw(win);
    const auto* quantity =
        FindWorkflowNode(win, AccessibilityRole::GridCell, StrL("42"));
    utassert(quantity);
    if (quantity) {
        Point center = {quantity->bounds.CenterX(), quantity->bounds.CenterY()};
        TestSimulateMouseDown(win, center, MouseButton::Left, {}, 2);
        TestSimulateMouseUp(win, center, MouseButton::Left, {}, 2);
        TestDraw(win);
        int row = -1;
        int col = -1;
        utassert(TableSelectedCell(table, &row, &col) && row == 0 &&
                 col == kQuantityColumn);
        utassert(host->editingOrder == host->orders.records[0].id &&
                 FocusHandleIsFocused(win, host->quantity.focus));
        InputFocus(&host->customer, &cx);
        utassert(!host->editingOrder);
    }
    TestAppFree(app);
}

static El* FindWorkflowRow(El* root, Str name, uint32_t numericId = 0) {
    if (StrEq(root->id, name) &&
        (!numericId || (root->idHasNumber && root->IdNumber() == numericId))) {
        return root;
    }
    for (El* child = root->first; child; child = child->next) {
        if (El* row = FindWorkflowRow(child, name, numericId)) {
            return row;
        }
    }
    return nullptr;
}

static void ProjectedRowsKeepDelegateIdentityAndFallback() {
    App app;
    auto view = OrderTable::New(&app);
    auto* host = view.Get(&app);
    auto* window = new Window();
    window->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, window, arena, view.id};
    window->frameArena = arena;

    El* original = OrderTable::Render(host, &cx);
    IdsCollect(original);
    El* row4 = FindWorkflowRow(original, StrL("order"), 1004);
    utassert(row4 && row4->clickId);
    uint32_t path = row4 ? row4->pathId : 0;
    TableSetSelectedCell(host->table.Get(&app), &cx, 4, kQuantityColumn);
    host->orders.grouped = true;
    InputSetValue(&host->customer, StrL("alder"));
    InputSetValue(&host->warehouse, StrL("west"));
    host->UpdateRows(&cx);
    El* newTree = OrderTable::Render(host, &cx);
    IdsCollect(newTree);
    El* sameOrder = FindWorkflowRow(newTree, StrL("order"), 1004);
    utassert(path && sameOrder && path == sameOrder->pathId);
    int row = -1;
    int col = -1;
    utassert(TableSelectedCell(host->table.Get(&app), &row, &col) && row == 1 &&
             col == kQuantityColumn);

    // In row-selectable mode an unlabelled delegate row still gets a
    // display-index path, while a named row keeps its own listener identity.
    auto plain = EntityNewState<TableState>(&app);
    component::TableDelegate delegate = {};
    delegate.rowsCount = [](Ctx*, void*) { return 2; };
    delegate.columnsCount = [](Ctx*, void*) { return 1; };
    delegate.column = [](Ctx*, void*, int) {
        return component::Column::New(StrL("order"), StrL("Order"));
    };
    delegate.renderTr = [](Ctx* context, void*, int ix) {
        El* el = Div(context->a);
        return ix == 1 ? el->Id(StrL("delegate-row")) : el;
    };
    El* defaults = component::DataTable::New(&cx, StrL("defaults"), plain)
                       ->Delegate(delegate)
                       ->IntoEl();
    IdsCollect(defaults);
    El* unnamed =
        FindWorkflowRow(defaults, ElementIdNamed(arena, StrL("row"), 0));
    El* named = FindWorkflowRow(defaults, StrL("delegate-row"));
    utassert(unnamed && unnamed->clickId && unnamed->listener.IsValid() &&
             unnamed->listener.arg == 0);
    utassert(named && named->clickId && named->listener.IsValid() &&
             named->listener.arg == 1);

    delete window;
    ArenaDelete(arena);
    EntityDropAll(&app);
}

void TestDataTableWorkflows() {
    TestSuite("data_table_workflows");
    GroupingUsesFilteredRowsAndEditsUseOrderIdentity();
    KeyboardEditValidatesSavesCancelsAndRestoresTableFocus();
    ProjectedRowsKeepDelegateIdentityAndFallback();
}
