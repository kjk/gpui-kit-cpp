#include "gpui.h"

using namespace gpui;

namespace {

// crates/kit/examples/data_table_workflows.rs
enum class Warehouse : uint8_t {
    East,
    Central,
    West
};
const Str kWarehouses[] = {StrL("East"), StrL("Central"), StrL("West")};
constexpr int kQuantityColumn = 3;

struct Order {
    uint64_t id;
    Str customer;
    Warehouse warehouse;
    uint32_t quantity;
};

struct VisibleRow {
    bool group;
    int index;

    bool operator==(const VisibleRow&) const = default;
};

struct Orders {
    Vec<Order> records;
    Vec<VisibleRow> rows;
    bool grouped = false;
    bool collapsed[dimofi(kWarehouses)] = {};
    int groupCounts[dimofi(kWarehouses)] = {};

    Orders() {
        const Str customers[] = {StrL("Juniper"),  StrL("Spruce"),
                                 StrL("Hawthorn"), StrL("Cedar"),
                                 StrL("Alder"),    StrL("Willow")};
        for (int i = 0; i < 600; i++) {
            VecAppend(
                records,
                Order{1000u + (uint64_t)i, customers[i % dimofi(customers)],
                      (Warehouse)((i / dimofi(customers) + i / 2) %
                                  dimofi(kWarehouses)),
                      1u + (uint32_t)(i % 40)});
        }
        RebuildRows({}, {});
    }

    ~Orders() {
        VecReset(rows);
        VecReset(records);
    }

    void RebuildRows(Str customer, Str warehouse) {
        customer = StrTrim(customer);
        warehouse = StrTrim(warehouse);
        Arena* scratch = GetTempArena();
        ArenaVec<VisibleRow> groups[dimofi(kWarehouses)] = {};
        VecClear(rows);
        for (int i = 0; i < len(records); i++) {
            const Order& order = records[i];
            int group = (int)order.warehouse;
            if ((len(customer) && !StrContainsI(order.customer, customer)) ||
                (len(warehouse) &&
                 !StrContainsI(kWarehouses[group], warehouse))) {
                continue;
            }
            VisibleRow row = {false, i};
            if (grouped) {
                groups[group].Append(scratch, row);
            } else {
                VecAppend(rows, row);
            }
        }
        if (!grouped) {
            return;
        }
        for (int i = 0; i < dimofi(groups); i++) {
            const auto& group = groups[i];
            groupCounts[i] = len(group);
            if (!len(group)) {
                continue;
            }
            VecAppend(rows, (VisibleRow{true, i}));
            if (!collapsed[i]) {
                for (const VisibleRow& row : group) {
                    VecAppend(rows, row);
                }
            }
        }
    }

    const VisibleRow* Row(int index) const {
        return index >= 0 && index < len(rows) ? &rows[index] : nullptr;
    }

    int IndexOf(VisibleRow visible) const {
        for (int i = 0; i < len(rows); i++) {
            if (rows[i] == visible) {
                return i;
            }
        }
        return -1;
    }

    bool IsOrderVisible(uint64_t id) const {
        for (const VisibleRow& row : rows) {
            if (!row.group && records[row.index].id == id) {
                return true;
            }
        }
        return false;
    }

    bool SetQuantity(uint64_t id, Str text) {
        text = StrTrim(text);
        int start = len(text) && text.s[0] == '+' ? 1 : 0;
        if (start == len(text)) {
            return false;
        }
        uint64_t quantity = 0;
        for (int i = start; i < len(text); i++) {
            unsigned digit = (unsigned)(text.s[i] - '0');
            if (digit > 9) {
                return false;
            }
            quantity = quantity * 10 + digit;
            if (quantity > UINT32_MAX) {
                return false;
            }
        }
        for (Order& order : records) {
            if (order.id == id) {
                order.quantity = (uint32_t)quantity;
                return true;
            }
        }
        return false;
    }

    Str Text(Ctx* cx, int row, int col) const {
        const VisibleRow* visible = Row(row);
        if (!visible) {
            return {};
        }
        int i = visible->index;
        if (visible->group) {
            return col == 0 ? StrDup(cx->a, fmt("%s (%d)", kWarehouses[i],
                                                groupCounts[i]))
                            : Str{};
        }
        const Order& order = records[i];
        switch (col) {
            case 0:
                return StrDup(cx->a, fmt("%llu", (unsigned long long)order.id));
            case 1:
                return order.customer;
            case 2:
                return kWarehouses[(int)order.warehouse];
            case kQuantityColumn:
                return StrDup(cx->a, fmt("%u", order.quantity));
            default:
                return {};
        }
    }
};

uint32_t EditQuantity() {
    return ActionOf(StrL("OrderTable.EditQuantity"));
}

uint32_t CancelQuantityEdit() {
    return ActionOf(StrL("OrderTable.CancelQuantityEdit"));
}

void BindOrderTableKeys() {
    const KeyBinding bindings[] = {
        {"f2", EditQuantity(), "OrderTable > DataTable"},
        {"escape", CancelQuantityEdit(), "OrderQuantityEditor > Input"},
    };
    KeymapBind(bindings, dimofi(bindings));
}

struct OrderTable {
    Orders orders;
    InputState customer;
    InputState warehouse;
    // The view retains one editor. It can safely receive a blur while an
    // Enter or Escape handler closes the cell that rendered it.
    InputState quantity;
    uint64_t editingOrder = 0;
    Str rejected = {};
    Entity<TableState> table;

    ~OrderTable() { StrFree(rejected); }

    static Entity<OrderTable> New(App* app) {
        auto view = EntityNew<OrderTable>(app);
        OrderTable* self = view.Get(app);
        self->table = EntityNewState<TableState>(app);
        self->table.Get(app)->cellSelectable = true;
        InputSetPlaceholder(&self->customer, StrL("Filter customer"));
        InputSetPlaceholder(&self->warehouse, StrL("Filter warehouse"));
        self->customer.onChange = ListenTo(view, &OnFilterEvent);
        self->warehouse.onChange = ListenTo(view, &OnFilterEvent);
        self->quantity.onChange = ListenTo(view, &OnQuantityEvent);
        SubscribeTo(app, self->table, view, &OnTableEvent);
        return view;
    }

    void ClearRejection() {
        StrFree(rejected);
        rejected = {};
    }

    void UpdateRows(Ctx* cx) {
        TableState* state = table.Get(cx);
        TableSelection selection = TableSelectionOf(state);
        const VisibleRow* oldRow = orders.Row(selection.row);
        bool hasSelected =
            oldRow && (selection.kind == TableSelectionKind::Row ||
                       selection.kind == TableSelectionKind::Cell);
        VisibleRow selected = hasSelected ? *oldRow : VisibleRow{};

        orders.RebuildRows(InputValue(&customer), InputValue(&warehouse));
        state->rowCount = len(orders.rows);
        if (editingOrder && !orders.IsOrderVisible(editingOrder)) {
            editingOrder = 0;
            ClearRejection();
            if (quantity.focused) {
                InputBlur(&quantity, cx);
            }
        }

        if (hasSelected) {
            int row = orders.IndexOf(selected);
            if (row < 0) {
                TableClearSelection(state, cx);
            } else if (row != selection.row) {
                selection.row = row;
                TableSetSelection(state, cx, selection);
            }
        }
        Notify(cx);
    }

    void BeginEdit(Ctx* cx, int row, int col) {
        const VisibleRow* visible = orders.Row(row);
        if (col != kQuantityColumn || !visible || visible->group) {
            return;
        }
        const Order& order = orders.records[visible->index];
        if (editingOrder == order.id) {
            return;
        }

        editingOrder = order.id;
        ClearRejection();
        InputSetValue(&quantity, fmt("%u", order.quantity));
        TableState* state = table.Get(cx);
        if (row < state->visibleRange.rowFirst || row >= state->visibleRange
                                                             .rowEnd) {
            TableScrollToRow(state, row, ScrollStrategy::Top);
        }
        TableScrollToCol(state, col, ScrollStrategy::Top);
        InputFocus(&quantity, cx);
        InputSelectAll(&quantity, cx);
        Notify(cx);
    }

    void EndEdit(Ctx* cx) {
        editingOrder = 0;
        ClearRejection();
        FocusHandleFocus(cx->win, table.Get(cx)->focus);
        Notify(cx);
    }

    static void OnFilterEvent(OrderTable* self, Ctx* cx, const InputEvent* ev) {
        if (ev->kind == InputEventKind::Change) {
            self->UpdateRows(cx);
        }
    }

    static void OnClearFilter(OrderTable* self, Ctx* cx, const ClickEvent*,
                              int64_t warehouseFilter) {
        InputState* filter =
            warehouseFilter ? &self->warehouse : &self->customer;
        InputSetValue(filter, StrL(""));
        InputFocus(filter, cx);
        self->UpdateRows(cx);
    }

    static void OnGrouped(OrderTable* self, Ctx* cx, const ClickEvent*,
                          int64_t grouped) {
        self->orders.grouped = grouped != 0;
        self->UpdateRows(cx);
    }

    static void OnToggleWarehouse(OrderTable* self, Ctx* cx, const ClickEvent*,
                                  int64_t group) {
        WindowStopPropagation(cx);
        self->orders.collapsed[group] = !self->orders.collapsed[group];
        self->UpdateRows(cx);
    }

    static void OnQuantityEvent(OrderTable* self, Ctx* cx,
                                const InputEvent* ev) {
        if (!self->editingOrder) {
            return;
        }
        switch (ev->kind) {
            case InputEventKind::PressEnter: {
                Str value = InputValue(&self->quantity);
                if (self->orders.SetQuantity(self->editingOrder, value)) {
                    self->EndEdit(cx);
                } else {
                    self->ClearRejection();
                    self->rejected = StrDup(value.s ? value : StrL(""));
                    Notify(cx);
                }
                break;
            }
            case InputEventKind::Blur:
                self->editingOrder = 0;
                self->ClearRejection();
                Notify(cx);
                break;
            case InputEventKind::Change:
                if (self->rejected.s &&
                    !StrEq(self->rejected, InputValue(&self->quantity))) {
                    self->ClearRejection();
                    Notify(cx);
                }
                break;
            case InputEventKind::Focus:
                break;
        }
    }

    static void OnTableEvent(OrderTable* self, Ctx* cx, const TableEvent* ev) {
        if (ev->kind == TableEventKind::DoubleClickedCell) {
            self->BeginEdit(cx, ev->row, ev->col);
        }
    }

    static void OnEditAction(OrderTable* self, Ctx* cx, const ActionEvent*) {
        int row = -1;
        int col = -1;
        if (TableSelectedCell(self->table.Get(cx), &row, &col)) {
            self->BeginEdit(cx, row, col);
        }
    }

    static void OnCancelAction(OrderTable* self, Ctx* cx, const ActionEvent*) {
        self->EndEdit(cx);
    }

    static component::Column Column(Ctx*, void*, int col) {
        switch (col) {
            case 0:
                return component::Column::New(StrL("order"), StrL("Order"))
                    .Width(180);
            case 1:
                return component::Column::New(StrL("customer"),
                                              StrL("Customer"))
                    .Width(180);
            case 2:
                return component::Column::New(StrL("warehouse"),
                                              StrL("Warehouse"))
                    .Width(155);
            default:
                return component::Column::New(StrL("quantity"),
                                              StrL("Quantity"))
                    .Width(112)
                    .TextRight();
        }
    }

    static El* Row(Ctx* cx, void* data, int row) {
        const auto& orders = static_cast<OrderTable*>(data)->orders;
        const VisibleRow* visible = orders.Row(row);
        El* el = Div(cx->a);
        if (!visible) {
            return el->PathClick(StrL("filler"), (uint64_t)row);
        }
        if (visible->group) {
            return el->PathClick(StrL("warehouse"), (uint64_t)visible->index);
        }
        return el->PathClick(StrL("order"), orders.records[visible->index].id);
    }

    static El* Cell(Ctx* cx, void* data, int row, int col) {
        auto* self = static_cast<OrderTable*>(data);
        const VisibleRow* visible = self->orders.Row(row);
        if (!visible) {
            return Div(cx->a);
        }
        int i = visible->index;
        if (visible->group && col == 0) {
            bool collapsed = self->orders.collapsed[i];
            Str name = kWarehouses[i];
            int count = self->orders.groupCounts[i];
            Str label = StrDup(cx->a, fmt("%s %s (%d)",
                                          collapsed ? StrL("\xE2\x96\xB8")
                                                    : StrL("\xE2\x96\xBE"),
                                          name, count));
            Str access =
                StrDup(cx->a, fmt("%s %s, %d orders",
                                  collapsed ? StrL("Expand") : StrL("Collapse"),
                                  name, count));
            return component::Button::New(
                       cx, ElementIdNamed(cx->a, StrL("toggle-warehouse"),
                                          (uint64_t)i))
                ->Ghost()
                ->WithSize(UiSize::XSmall)
                ->Label(label)
                ->AccessibilityLabel(access)
                ->OnClick(Listen(cx, &OnToggleWarehouse, i))
                ->IntoEl();
        }
        if (!visible->group && col == kQuantityColumn &&
            self->editingOrder == self->orders.records[i].id) {
            Str label =
                self->rejected.s
                    ? StrL("Quantity must be a nonnegative whole number")
                    : StrL("Quantity");
            El* field =
                component::Input::New(cx, StrL("quantity"), &self->quantity)
                    ->WithSize(UiSize::XSmall)
                    ->AriaLabel(label)
                    ->FocusRing(false)
                    ->IntoEl()
                    ->Border(0, {});
            El* editor = Div(cx->a)
                             ->Id(StrL("quantity-editor"))
                             ->KeyContext(StrL("OrderQuantityEditor"))
                             ->OnAction(CancelQuantityEdit(),
                                        Listen(cx, &OnCancelAction))
                             ->W(kFill)
                             ->Child(field);
            if (self->rejected.s) {
                editor->Border(1, ThemeNow(cx->app).danger);
            }
            return editor;
        }
        Str text = self->orders.Text(cx, row, col);
        return text.s ? TextEl(cx->a, text) : Div(cx->a);
    }

    static El* Empty(Ctx* cx, void*) {
        return Div(cx->a)->FlexRow()->SizeFull()->JustifyCenter()->Child(
            TextEl(
                cx->a,
                StrL(
                    "No matching orders. Clear the filters to see all orders."))
                ->Fg(ThemeNow(cx->app).mutedFg));
    }

    static El* Render(OrderTable* self, Ctx* cx) {
        Arena* a = cx->a;
        const Theme& theme = ThemeNow(cx->app);
        Str customerLabel = StrL("Filter customer");
        Str warehouseLabel = StrL("Filter warehouse");
        Listener clear = Listen(cx, &OnClearFilter, 0);
        El* toolbar =
            Div(a)
                ->FlexRow()
                ->Gap(Rems(cx, 0.5f))
                ->Child(
                    component::Input::New(cx, StrL("customer"), &self->customer)
                        ->W(175)
                        ->WithSize(UiSize::Small)
                        ->Cleanable()
                        ->AriaLabel(customerLabel)
                        ->OnClear(clear)
                        ->IntoEl())
                ->Child(component::Input::New(cx, StrL("warehouse"),
                                              &self->warehouse)
                            ->W(175)
                            ->WithSize(UiSize::Small)
                            ->Cleanable()
                            ->AriaLabel(warehouseLabel)
                            ->OnClear(ListenerArg(clear, 1))
                            ->IntoEl())
                ->Child(component::Checkbox::New(cx, StrL("group-orders"))
                            ->Label(StrL("Group by warehouse"))
                            ->Checked(self->orders.grouped)
                            ->OnChange(Listen(cx, &OnGrouped, 0))
                            ->IntoEl());

        component::TableDelegate delegate = {};
        delegate.data = self;
        delegate.columnsCount = [](Ctx*, void*) { return 4; };
        delegate.rowsCount = [](Ctx*, void* data) {
            return len(static_cast<OrderTable*>(data)->orders.rows);
        };
        delegate.column = &Column;
        delegate.renderTr = &Row;
        delegate.renderTd = &Cell;
        delegate.cellLabel = [](Ctx* cx, void* data, int row, int col) {
            return static_cast<OrderTable*>(data)->orders.Text(cx, row, col);
        };
        delegate.renderEmpty = &Empty;
        El* table = component::DataTable::New(cx, StrL("orders"), self->table)
                        ->Delegate(delegate)
                        ->Stripe(true)
                        ->IntoEl();
        Str hint = self->rejected.s
                       ? StrL("Enter a nonnegative whole number for Quantity.")
                       : StrL(
                             "Edit Quantity with F2 or double-click. Enter "
                             "saves. Esc cancels.");
        return Div(a)
            ->Id(StrL("order-table"))
            ->KeyContext(StrL("OrderTable"))
            ->OnAction(EditQuantity(), Listen(cx, &OnEditAction))
            ->FlexCol()
            ->SizeFull()
            ->Pad(Rems(cx, 1))
            ->Gap(Rems(cx, 0.75f))
            ->Bg(theme.tokens.background)
            ->Child(toolbar)
            ->Child(Div(a)->Flex1()->MinH(0)->Child(table))
            ->Child(TextEl(a, hint)->Font(14)->Fg(
                self->rejected.s ? theme.danger : theme.mutedFg));
    }
};

} // namespace

#ifndef GPUI_DATA_TABLE_WORKFLOWS_TEST
int GpuiMain(int, char**) {
    App* app = AppNew();
    component::Init(app);
    BindOrderTableKeys();
    auto view = OrderTable::New(app);
    return KitRunView(StrL("DataTable workflows"), 800, 520, view.id, app, {});
}
#endif
