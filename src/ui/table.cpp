#include "ui/table.h"
#include "base/layout_direction.h"
#include "base/list_settings.h"
#include "base/scroll_bounce.h"
#include "ui/i18n.h"
#include "ui/scroll.h"
#include "ui/skeleton.h"

namespace gpui {

namespace component {

TableColumn TableColumn::New(Str keyValue, Str nameValue) {
    TableColumn out;
    out.key = keyValue;
    out.name = nameValue;
    out.title = nameValue;
    return out;
}

TableColumn TableColumn::Sort(ColumnSort value) const {
    TableColumn out = *this;
    out.hasSort = true;
    out.sortable = true;
    out.sort = value;
    return out;
}

TableColumn TableColumn::Sortable() const {
    return Sort(ColumnSort::Default);
}

TableColumn TableColumn::Ascending() const {
    return Sort(ColumnSort::Ascending);
}

TableColumn TableColumn::Descending() const {
    return Sort(ColumnSort::Descending);
}

TableColumn TableColumn::TextCenter() const {
    TableColumn out = *this;
    out.center = true;
    out.right = false;
    return out;
}

TableColumn TableColumn::TextRight() const {
    TableColumn out = *this;
    out.right = true;
    out.center = false;
    return out;
}

TableColumn TableColumn::Paddings(Edges value) const {
    TableColumn out = *this;
    out.hasPaddings = true;
    out.paddings = value;
    return out;
}

TableColumn TableColumn::P0() const {
    return Paddings({});
}

TableColumn TableColumn::Width(float value) const {
    TableColumn out = *this;
    out.width = value;
    return out;
}

TableColumn TableColumn::Fixed(ColumnFixed value) const {
    TableColumn out = *this;
    out.fixed = true;
    out.fixedSide = value;
    return out;
}

TableColumn TableColumn::FixedLeft() const {
    return Fixed(ColumnFixed::Left);
}

TableColumn TableColumn::FixedRight() const {
    return Fixed(ColumnFixed::Right);
}

TableColumn TableColumn::Resizable(bool value) const {
    TableColumn out = *this;
    out.resizable = value;
    return out;
}

TableColumn TableColumn::Movable(bool value) const {
    TableColumn out = *this;
    out.movable = value;
    return out;
}

TableColumn TableColumn::Selectable(bool value) const {
    TableColumn out = *this;
    out.selectable = value;
    return out;
}

TableColumn TableColumn::MinWidth(float value) const {
    TableColumn out = *this;
    out.minWidth = value;
    if (out.width < value) {
        out.width = value;
    }
    return out;
}

TableColumn TableColumn::MaxWidth(float value) const {
    TableColumn out = *this;
    out.maxWidth = value;
    if (out.width > value) {
        out.width = value;
    }
    return out;
}

ColumnGroup ColumnGroup::New(Str value, size_t spanValue) {
    ColumnGroup out;
    out.label = value;
    out.span = spanValue > 0 ? (int)spanValue : 1;
    return out;
}

// ─── the simple table (crates/ui/src/table/table.rs) ──────────────────────

// MIN_CELL_WIDTH: a cell never narrows past this, whatever the row does.
static const float kMinCellWidth = 100.f;

static TableCellEl* NewCell(Ctx* cx, bool head) {
    Arena* a = cx->a;
    TableCellEl* c = ArenaNew<TableCellEl>(a);
    c->a = a;
    c->cx = cx;
    c->head = head;
    return c;
}

TableCellEl* TableHead::New(Ctx* cx) {
    return NewCell(cx, true);
}
TableCellEl* TableCell::New(Ctx* cx) {
    return NewCell(cx, false);
}

TableCellEl* TableCellEl::ColSpan(int n) {
    colSpan = n > 1 ? n : 1;
    return this;
}
TableCellEl* TableCellEl::TextCenter() {
    align = TableAlign::Center;
    return this;
}
TableCellEl* TableCellEl::TextRight() {
    align = TableAlign::Right;
    return this;
}
TableCellEl* TableCellEl::W(float v) {
    width = v;
    return this;
}
TableCellEl* TableCellEl::WithSize(UiSize s) {
    size = s;
    return this;
}
TableCellEl* TableCellEl::Child(El* e) {
    children.Append(a, e);
    return this;
}

El* TableCellEl::IntoEl() {
    Edges p = UiTableCellPadding(size);
    Str id = StrDup(a, fmt(head ? "head-%d" : "cell-%d", ix));
    El* e = head ? gpui::TableHead::New(cx, id, ix + 1)
                 : gpui::TableCell::New(cx, id, ix + 1);
    e->FlexRowDir(cx->app)->ItemsCenter();
    // `.when(self.style.size.width.is_none(), ..)`: a cell the caller sized
    // keeps that width and shrinks from it like any flex item; one that was
    // not sized starts from the whole row and shares it with its siblings,
    // a span counting for that many columns. A width in the refinement is
    // the caller's too.
    bool styledWidth = false;
    if (width == kAuto && refiner.IsSet()) {
        El* probe = Div(a);
        refiner.Apply(probe);
        styledWidth = probe->style.width != kAuto;
    }
    if (width != kAuto) {
        e->W(width);
    } else if (!styledWidth) {
        e->Shrink(1)->BasisFrac((float)colSpan);
    }
    e->MinW(kMinCellWidth * (float)colSpan);
    e->PadX(p.left)->PadY(p.top);
    if (align == TableAlign::Center) {
        e->JustifyCenter();
    } else if (align == TableAlign::Right) {
        e->JustifyFlexEnd();
    }
    refiner.Apply(e);
    for (El* c : children) {
        e->Child(c);
    }
    return e;
}

TableRow* TableRow::New(Ctx* cx) {
    Arena* a = cx->a;
    TableRow* r = ArenaNew<TableRow>(a);
    r->a = a;
    r->cx = cx;
    return r;
}
TableRow* TableRow::Id(Str name) {
    id = name;
    return this;
}
TableRow* TableRow::Bg(Background c) {
    bg = c;
    hasBg = true;
    return this;
}
TableRow* TableRow::Hover(const StateStyle& style) {
    if (!hoverStyle) hoverStyle = ArenaNew<StateStyle>(a);
    *hoverStyle = style;
    return this;
}
TableRow* TableRow::Child(TableCellEl* c) {
    cells.Append(a, c);
    return this;
}

El* TableRow::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    Str rowId = id.s ? id : ElementIdNamed(a, StrL("row"), (uint64_t)ix);
    El* row =
        gpui::TableRow::New(cx, rowId, ix + 1)->W(kFill)->FlexRowDir(cx->app);
    if (hasBg) {
        row->Bg(bg);
    }
    refiner.Apply(row);
    // `.when(self.ix > 0, |this| this.border_t_1())`: the rule goes between
    // the rows of a group, never above its first one — the header carries
    // its own rule underneath, and the footer one above.
    if (ix > 0) {
        row->BorderT(1, th.tableRowBorder);
    }
    if (hoverStyle) row->Hover(*hoverStyle);
    for (int i = 0; i < len(cells); i++) {
        cells[i]->ix = i;
        cells[i]->size = size;
        row->Child(cells[i]->IntoEl());
    }
    return row;
}

static TableGroup* NewGroup(Ctx* cx, TableGroupKind kind) {
    Arena* a = cx->a;
    TableGroup* g = ArenaNew<TableGroup>(a);
    g->a = a;
    g->cx = cx;
    g->kind = kind;
    return g;
}

TableGroup* TableHeader::New(Ctx* cx) {
    return NewGroup(cx, TableGroupKind::Header);
}
TableGroup* TableBody::New(Ctx* cx) {
    return NewGroup(cx, TableGroupKind::Body);
}
TableGroup* TableFooter::New(Ctx* cx) {
    return NewGroup(cx, TableGroupKind::Footer);
}

TableGroup* TableGroup::Child(TableRow* r) {
    rows.Append(a, r);
    return this;
}

El* TableGroup::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    El* g = nullptr;
    if (kind == TableGroupKind::Header) {
        g = gpui::TableHeader::New(
                cx, ElementIdNamed(a, StrL("table-header"), (uint64_t)ix))
                ->W(kFill)
                ->FlexCol()
                ->Bg(th.tokens.tableHead)
                ->Fg(th.tableHeadFg);
        refiner.Apply(g);
        g->BorderB(1, th.tableRowBorder);
    } else if (kind == TableGroupKind::Footer) {
        // A footer is a plain div in Rust, not one of the semantic parts.
        g = Div(a)
                ->Id(ElementIdNamed(a, StrL("table-footer"), (uint64_t)ix))
                ->W(kFill)
                ->FlexCol()
                ->Bg(th.tokens.tableFoot)
                ->Fg(th.tableFootFg)
                ->BorderT(1, th.tableRowBorder);
        refiner.Apply(g);
    } else {
        g = gpui::TableBody::New(
                cx, ElementIdNamed(a, StrL("table-body"), (uint64_t)ix))
                ->W(kFill)
                ->FlexCol();
        refiner.Apply(g);
    }
    for (int i = 0; i < len(rows); i++) {
        rows[i]->ix = i;
        rows[i]->size = size;
        g->Child(rows[i]->IntoEl());
    }
    return g;
}

TableCaption* TableCaption::New(Ctx* cx) {
    Arena* a = cx->a;
    TableCaption* c = ArenaNew<TableCaption>(a);
    c->a = a;
    c->cx = cx;
    return c;
}
TableCaption* TableCaption::Child(El* e) {
    children.Append(a, e);
    return this;
}

El* TableCaption::IntoEl() {
    Edges p = UiTableCellPadding(size);
    El* e = gpui::TableCaption::New(
                cx, ElementIdNamed(a, StrL("table-caption"), (uint64_t)ix))
                ->W(kFill)
                ->FlexRow()
                ->JustifyCenter()
                ->TextCenter()
                ->PadX(p.left)
                ->PadY(p.top)
                ->Font(14)
                ->Fg(ThemeNow(cx->app).mutedFg);
    refiner.Apply(e);
    for (El* c : children) {
        e->Child(c);
    }
    return e;
}

Table* Table::New(Ctx* cx, Str id) {
    Arena* a = cx->a;
    Table* t = ArenaNew<Table>(a);
    t->a = a;
    t->cx = cx;
    t->id = id;
    return t;
}
Table* Table::WithSize(UiSize s) {
    size = s;
    return this;
}
Table* Table::Bordered(bool v) {
    bordered = v;
    return this;
}
Table* Table::AccessibilityLabel(Str s) {
    accessibilityLabel = s;
    return this;
}
Table* Table::AccessibilityId(Str value) {
    accessibilityId = value;
    return this;
}
Table* Table::Child(TableGroup* g) {
    TablePart part;
    part.group = g;
    parts.Append(a, part);
    return this;
}
Table* Table::Child(TableCaption* c) {
    TablePart part;
    part.caption = c;
    parts.Append(a, part);
    return this;
}

El* Table::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    El* t = gpui::Table::New(cx, id, -1, -1, accessibilityLabel)
                ->AccessibilityId(accessibilityId)
                ->FlexCol()
                ->W(kFill)
                ->Font(14)
                ->ClipY()
                ->ClipX()
                ->Bg(th.tokens.tableBg);
    if (bordered) {
        t->Border(1, th.border)->Radius(th.radius);
    }
    // Every child in the order it was added, numbered by its place.
    for (int i = 0; i < len(parts); i++) {
        if (TableGroup* g = parts[i].group) {
            g->ix = i;
            g->size = size;
            t->Child(g->IntoEl());
        } else if (TableCaption* c = parts[i].caption) {
            c->ix = i;
            c->size = size;
            t->Child(c->IntoEl());
        }
    }
    return t;
}

DataTable* DataTable::New(Ctx* cx, Str id, Entity<TableState> state) {
    Arena* a = cx->a;
    DataTable* t = ArenaNew<DataTable>(a);
    t->a = a;
    t->cx = cx;
    t->id = id;
    t->state = state;
    return t;
}
DataTable* DataTable::Columns(const TableColumn* cols, int n) {
    // The caller's array is often on the frame that built the table, and
    // that frame is gone by the time a height change rebuilds the rows at
    // prepaint. The copy lives in the frame arena with the elements.
    if (!cols || n <= 0) {
        columns = nullptr;
        nColumns = 0;
        return this;
    }
    auto* copy = (TableColumn*)Alloc(a, n * (int)sizeof(TableColumn));
    for (int i = 0; i < n; i++) {
        copy[i] = cols[i];
    }
    columns = copy;
    nColumns = n;
    return this;
}
DataTable* DataTable::Delegate(const TableDelegate& value) {
    delegate = value;
    hasDelegate = true;
    data = value.data;
    contextMenu = value.contextMenu;
    lastEmptyCol = value.renderLastEmptyCol;
    visibleRowsChanged = value.visibleRowsChanged;
    visibleColsChanged = value.visibleColumnsChanged;
    cellText = value.cellText;
    cellLabel = value.cellLabel;
    rowLabel = value.rowLabel;
    return this;
}
DataTable* DataTable::Rows(int n, void* d,
                           El* (*fn)(Ctx* cx, void* data, int row, int col)) {
    nRows = n;
    data = d;
    cell = fn;
    return this;
}
DataTable* DataTable::Stripe(bool v) {
    stripe = v;
    return this;
}
DataTable* DataTable::Bordered(bool v) {
    bordered = v;
    return this;
}
DataTable* DataTable::FocusRing(bool v) {
    focusRingEnabled = v;
    return this;
}

DataTable* DataTable::AccessibilityLabel(Str s) {
    accessibilityLabel = s;
    return this;
}
DataTable* DataTable::AccessibilityId(Str value) {
    accessibilityId = value;
    return this;
}
DataTable* DataTable::FixedColsBorder(bool v) {
    fixedColsBorder = v;
    return this;
}
DataTable* DataTable::ScrollBounce(bool v) {
    scrollBounce = v ? 1 : 0;
    return this;
}
DataTable* DataTable::ScrollbarVisible(bool vertical, bool horizontal) {
    scrollbarV = vertical;
    scrollbarH = horizontal;
    return this;
}

DataTable* DataTable::ScrollbarMode(gpui::ScrollbarMode mode) {
    scrollbarMode = mode;
    hasScrollbarMode = true;
    return this;
}
DataTable* DataTable::WithSize(UiSize sz) {
    size = sz;
    rowHeight = UiTableRowHeight(sz);
    return this;
}
DataTable* DataTable::RowHeight(float px) {
    rowHeight = px;
    return this;
}
DataTable* DataTable::HeaderRowHeight(float px) {
    headerRowHeight = px;
    return this;
}
DataTable* DataTable::H(float px) {
    h = px;
    return this;
}
DataTable* DataTable::Empty(El* e) {
    empty = e;
    return this;
}
DataTable* DataTable::LastEmptyCol(El* (*fn)(Ctx*, void*)) {
    lastEmptyCol = fn;
    return this;
}
DataTable* DataTable::OnVisibleRows(void (*fn)(Ctx*, void*, int, int)) {
    visibleRowsChanged = fn;
    return this;
}
DataTable* DataTable::OnVisibleCols(void (*fn)(Ctx*, void*, int, int)) {
    visibleColsChanged = fn;
    return this;
}
DataTable* DataTable::CellText(Str (*fn)(Ctx*, void*, int, int)) {
    cellText = fn;
    return this;
}
DataTable* DataTable::CellLabel(Str (*fn)(Ctx*, void*, int, int)) {
    cellLabel = fn;
    return this;
}
DataTable* DataTable::RowLabel(Str (*fn)(Ctx*, void*, int)) {
    rowLabel = fn;
    return this;
}
DataTable* DataTable::FillColumn(bool (*fn)(Ctx*, void*, int)) {
    fillColumn = fn;
    return this;
}
DataTable* DataTable::FitColumn(bool (*fn)(Ctx*, void*, int, float*)) {
    fitColumn = fn;
    return this;
}

// row_label's default: the row's cell_label values, joined with ", ",
// skipping empty ones. None when nothing remains.
static Str JoinedCellLabels(Arena* a, Ctx* cx, void* data,
                            Str (*cellLabel)(Ctx*, void*, int, int), int row,
                            int nCols) {
    if (!a || !cellLabel || nCols <= 0) {
        return {};
    }
    StrBuilder built;
    bool any = false;
    for (int c = 0; c < nCols; c++) {
        Str text = cellLabel(cx, data, row, c);
        if (!text.s || len(text) == 0) {
            continue;
        }
        if (any) {
            built.Append(StrL(", "));
        }
        built.Append(text);
        any = true;
    }
    if (!any) {
        return {};
    }
    Str owned = built.TakeStr();
    Str copied = StrDup(a, owned);
    StrFree(owned);
    return copied;
}

static Str TableColumnLabel(const TableColumn& column) {
    return column.name.s ? column.name : column.title;
}

static TempStr SortByLabelTemp(Str column, int priority) {
    if (priority > 0) {
        TrArg args[] = {{"column", column}, {"priority", fmt("%d", priority)}};
        return TrFmtTemp("Table.SortPriority", args, dimofi(args));
    }
    TrArg args[] = {{"column", column}};
    return TrFmtTemp("Table.SortBy", args, dimofi(args));
}

static El* TableColumnPadding(El* element, const TableColumn& column) {
    if (!column.hasPaddings) {
        return element->PadX(8)->PadY(6);
    }
    return element->PadL(column.paddings.left)
        ->PadR(column.paddings.right)
        ->PadT(column.paddings.top)
        ->PadB(column.paddings.bottom);
}

void DataTable::Headers(Vec<Str>* heads) {
    if (!heads) {
        return;
    }
    for (int c = 0; c < nColumns; c++) {
        VecAppend(*heads, TableColumnLabel(columns[c]));
    }
}

void DataTable::DumpRange(int lo, int hi, Vec<Str>* heads, Vec<Str>* cells) {
    Headers(heads);
    if (!cells) {
        return;
    }
    lo = ClampI(lo, 0, nRows);
    if (hi > nRows) {
        hi = nRows;
    }
    if (hi < lo) {
        hi = lo;
    }
    for (int r = lo; r < hi; r++) {
        for (int c = 0; c < nColumns; c++) {
            VecAppend(*cells, cellText ? cellText(cx, data, r, c) : Str());
        }
    }
}

// The whole table at once, which is every row of it in memory. A big one is
// what DumpRange is for.
void DataTable::Dump(Vec<Str>* heads, Vec<Str>* cells) {
    DumpRange(0, nRows, heads, cells);
}
DataTable* DataTable::GroupHeader(const TableGroupCell* cells, int n) {
    // Same lifetime as Columns: prepaint rebuilds after the caller's stack
    // frame is gone, so the bands have to live in the frame arena.
    if (cells && n > 0) {
        auto* copy = (TableGroupCell*)Alloc(a, n * (int)sizeof(TableGroupCell));
        for (int i = 0; i < n; i++) {
            copy[i] = cells[i];
        }
        groupHeaders.Append(a, TableGroupHeader{copy, n});
    }
    return this;
}

// render_sort_icon: the current direction and, in multi-sort mode, its
// priority. Keep the existing chevrons for single-column controls.
static El* SortIcon(Ctx* cx, const Theme& th, ColumnSort sort, bool multiSort,
                    int priority) {
    Arena* a = cx->a;
    IconName name = IconName::ChevronsUpDown;
    bool on = true;
    switch (sort) {
        case ColumnSort::Ascending:
            name = multiSort ? IconName::SortAscending : IconName::ChevronUp;
            break;
        case ColumnSort::Descending:
            name = multiSort ? IconName::SortDescending : IconName::ChevronDown;
            break;
        default:
            on = false;
            break;
    }
    El* control = Div(a)->Pad(2)->Radius(th.radius * 0.5f);
    El* icon = IconEl(a, name, Rems(cx, 0.75f));
    if (multiSort) {
        control->Opacity(on ? 1.f : 0.5f)
            ->Hover(StateStyle().Bg(th.tokens.secondary).Opacity(1.f))
            ->Active(StateStyle().Bg(th.tokens.secondaryActive).Opacity(1.f));
        if (WindowLastInputWasKeyboard(cx->win)) {
            control->Focus(
                StateStyle().Bg(th.tokens.secondaryActive).Opacity(1.f));
        }
        icon->Fg(th.secondaryFg);
    } else {
        control->HoverBg(th.tokens.secondary);
        icon->Fg(on ? th.secondaryFg : RgbaOpacity(th.secondaryFg, 0.5f));
    }
    control->Child(icon);
    if (priority > 0) {
        control->FlexRow()
            ->ItemsCenter()
            ->Child(TextEl(a, StrDup(a, fmt("%d", priority)))
                        ->Font(Rems(cx, 0.75f))
                        ->LineHeight(1.f));
    }
    return control;
}

float DataTable::ColWidth(const TableState* s, int col) const {
    float declared = columns[col].width;
    return s ? TableColWidth(s, col, declared) : declared;
}

// resize_handle_band: the interactive band that drags the boundary on the
// right of column `col`, carrying no styling that places or paints it.
//
// Paint order decides which element is offered a drag first: later siblings
// win, and a header cell starts a column reorder. So a single band straddling
// the boundary would lose its outer half to the next column's cell. Each
// boundary is covered by two bands instead, one in the head on either side,
// each built after that head's own cell and so above everything it overlaps.
// `leading` marks the band that reaches back over the boundary from the next
// column's head, which the drag handler reads off the payload's data to know
// which of its edges is the boundary.
static El* ResizeHandleBand(Ctx* cx, Str id, int col, bool leading,
                            Entity<TableState> state) {
    Arena* a = cx->a;
    El* e = Div(a)
                ->PathClick(id, (uint64_t)col)
                ->FlexRow()
                ->Cursor(CursorKind::ColResize);
    // on_drag(ResizeColumn((entity_id, ix))): the press picks the column up,
    // and every move afterwards carries it back to the handler.
    e->OnDrag(kTableResizeDrag, col, leading ? (void*)e : nullptr);
    e->OnDragMove(ListenTo(state, &TableState::OnResizeDrag));
    // A double-click fits the column. The second press also starts the
    // drag above; fitted_col is what keeps that drag from undoing the fit.
    e->OnMouseDown(
        ListenTo(state, &TableState::OnResizeMouseDown, (int64_t)col));
    // on_mouse_up_out ends the drag. A release back over the band it started
    // on is not "out", so the handle listens for that one too — the handler
    // does nothing when no drag is going on.
    e->OnMouseUpOut(ListenTo(state, &TableState::OnResizeEnd));
    e->OnMouseUp(ListenTo(state, &TableState::OnResizeEnd));
    return e;
}

// render_resize_handle: the half of column `col`'s resize handle that lies
// inside column `col`, along with the hairline that marks the boundary. It
// is HANDLE_PADDING wide, like the half on the far side, so the grab area is
// symmetric about the boundary. The negative margin keeps the band's net
// contribution to the header row zero, and `justify_end` pins the hairline
// to the column edge.
static El* ResizeHandle(Ctx* cx, int col, Entity<TableState> state) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    TableState* s = state.Get(cx);
    bool on = s && s->resizingCol == col;
    // Nothing sets a height: a flex row stretches its children, so the handle
    // and the line down it are as tall as the head, which is what h_full says
    // in Rust.
    El* e = ResizeHandleBand(cx, StrL("resizable-handle"), col, false, state)
                ->W(kTableResizeHandlePadding)
                ->MarginL(-kTableResizeHandlePadding)
                ->JustifyEnd()
                ->ItemsCenter();
    // group_hover: the line under the pointer, or under a drag, is the darker
    // of the two borders, and runs the full height while it is.
    e->Child(Div(a)->W(1)->H(kFill)->Bg(on ? th.border : th.tableRowBorder));
    e->HoverBg(th.border);
    return e;
}

// render_leading_resize_handle: the other half of that band, for the
// boundary on the *left* of the head it sits in — the one owned by the
// column before it. It is positioned absolutely so that reaching back over
// the boundary costs the header row no width, and it is built after this
// column's own cell so that it, and not a column reorder, receives the drag.
static El* LeadingResizeHandle(Ctx* cx, int prevCol, Entity<TableState> state) {
    return ResizeHandleBand(cx, StrL("resizable-handle-leading"), prevCol, true,
                            state)
        ->Absolute()
        ->Top(0)
        ->Left(0)
        ->H(kFill)
        ->W(kTableResizeHandlePadding);
}

// render_fixed_cols_border. The hairline on the inner edge of the columns
// pinned to one side: the right edge of the left-fixed columns, the left
// edge of the right-fixed ones. `height` 0 stretches it to its parent, which
// is one header row or one body row. A positive height is the whole header
// block: the fixed pane also holds the scrolling body, so the line has to
// stop where the head does.
static El* RenderFixedColsBorder(Ctx* cx, float height, bool onRight) {
    El* e = Div(cx->a)->Absolute()->Top(0)->W(0)->Shrink0();
    if (onRight) {
        e->Left(0)->BorderL(1, ThemeNow(cx->app).border);
    } else {
        e->Right(0)->BorderR(1, ThemeNow(cx->app).border);
    }
    if (height > 0) {
        e->H(height);
    } else {
        e->Bottom(0);
    }
    return e;
}

// scrollable_cols: left-fixed columns are a prefix and right-fixed columns a
// suffix, each the count of columns that asked for that side. A column that
// is not pinned to either side scrolls. col_fixed releases both sides.
static void FixedSideCounts(const DataTable* t, const TableState* s, int* left,
                            int* right) {
    *left = 0;
    *right = 0;
    if (!s || !s->colFixed || !t) {
        return;
    }
    int nLeft = 0;
    int nRight = 0;
    for (int d = 0; d < t->nColumns; d++) {
        const TableColumn& col = t->columns[TableColAt(s, d)];
        if (!col.fixed) {
            continue;
        }
        if (col.fixedSide == ColumnFixed::Right) {
            nRight++;
        } else {
            nLeft++;
        }
    }
    int total = t->nColumns;
    if (nLeft > total) {
        nLeft = total;
    }
    if (nRight > total - nLeft) {
        nRight = total - nLeft;
    }
    *left = nLeft;
    *right = nRight;
}

// One band of an upper head row. The width is the sum of the columns under
// it, so it follows them when one is dragged wider.
static El* GroupBand(Ctx* cx, Str label, float w, bool last) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    El* e = Div(a)->FlexRow()->W(w)->Shrink0()->JustifyCenter()->ItemsCenter();
    if (!last) {
        e->BorderR(1, th.border);
    }
    if (label.s) {
        e->Child(
            TextEl(a, label)->Font(16)->Fg(th.foreground)->LineHeight(1.f));
    }
    return e;
}

DataTable* DataTable::ContextMenu(PopupMenu* (*fn)(Ctx*, void*, int,
                                                   PopupMenu*)) {
    contextMenu = fn;
    return this;
}

// table/loading.rs. The loading view is a table rather than a stack of bars:
// a head row on the head colour and four rows under it, each holding three
// skeletons on the left and one on the right, at half the row height. That
// shape is the point — it stands where the real table will, so the layout
// does not jump when the rows arrive.
static El* LoadingRow(Ctx* cx, UiSize size, bool header) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    Edges pad = UiTableCellPadding(size);
    float rowH = UiTableRowHeight(size);
    float barH = rowH * 0.5f;
    auto bar = [&](float w) {
        Skeleton* sk = Skeleton::New(cx)->W(w)->H(barH);
        if (header) {
            sk->Secondary();
        }
        return sk->IntoEl();
    };
    El* row = Div(a)
                  ->FlexRow()
                  ->W(kFill)
                  ->Gap(Rems(cx, 0.75f))
                  ->H(rowH)
                  ->ClipX()
                  ->PadT(pad.top)
                  ->PadB(pad.bottom)
                  ->PadL(pad.left)
                  ->PadR(pad.right)
                  ->ItemsCenter()
                  ->JustifyBetween();
    if (header) {
        row->Bg(th.tokens.tableHead);
    } else {
        row->BorderT(1, th.tableRowBorder);
    }
    // w_24 / w_48 / w_16, which is what makes the three read as a name, a
    // description and a number rather than three of the same thing.
    row->Child(Div(a)
                   ->FlexRow()
                   ->Gap(Rems(cx, 0.75f))
                   ->Flex1()
                   ->ItemsCenter()
                   ->Child(bar(Rems(cx, 6)))
                   ->Child(bar(Rems(cx, 12)))
                   ->Child(bar(Rems(cx, 4))));
    row->Child(bar(Rems(cx, 6)));
    return row;
}

static El* LoadingView(Ctx* cx, UiSize size) {
    El* v = Div(cx->a)->FlexCol()->W(kFill);
    v->Child(LoadingRow(cx, size, true));
    for (int i = 0; i < 4; i++) {
        v->Child(LoadingRow(cx, size, false));
    }
    return v;
}

// render_last_empty_col: h_flex().w_3().h_full().flex_shrink_0(), which is
// the blank past the last column. It sits on the scrolling side only — the
// pinned pane ends where its columns do.
static El* LastEmptyColEl(Ctx* cx, El* (*fn)(Ctx*, void*), void* data) {
    if (fn) {
        El* e = fn(cx, data);
        if (e) {
            return e;
        }
    }
    return Div(cx->a)->FlexRow()->W(Rems(cx, 0.75f))->Shrink0();
}

// `.context_menu(..)` on the inner table: the menu is built from the row the
// last secondary press marked, and the wrapper is what catches the press —
// so it has to be there before there is a row, which is why the menu is
// built empty when nothing is marked. A menu with no items renders nothing,
// which is the trait default answering the menu back untouched.
struct TableContextMenu {
    Entity<TableState> table;
    EntityId owner;
    PopupMenu* (*build)(Ctx*, void*, int, PopupMenu*);
    void* data;
    const DataTable* view;
    const El* box;
    Entity<ContextMenuState> trigger;
};

// How far in from the body's start edge the row menu of ShowContextMenu
// opens.
static const float kRowMenuInset = 32;

// The keyboard's request is for the menu being built now, and wins over an
// older right click.
static int TableMenuRow(const TableState* s) {
    return s->rowMenuRow >= 0 ? s->rowMenuRow : s->rightClickedRow;
}

static bool TableContextMenuHasItems(Ctx* cx, void* data,
                                     Entity<PopupMenuState> state) {
    auto* context = (TableContextMenu*)data;
    TableState* table = context->table.Get(cx);
    if (!table) return false;
    int row = TableMenuRow(table);
    if (row < 0) {
        if (table->rightClickedCellRow < 0) {
            TableState::OnRightClickOutside(table, cx, nullptr);
        }
        return false;
    }
    // The row's bubble handler just recorded the new row. Evaluate its
    // builder before the outer trigger receives this same right click.
    Ctx buildCx = *cx;
    buildCx.self = context->owner;
    auto* menu = PopupMenu::New(&buildCx, StrL("ctx-menu"), state);
    menu = context->build(&buildCx, context->data, row, menu);
    return menu && len(menu->items) > 0;
}

// reveal_row: the window position of the row near the body's start edge,
// after scrolling it into view at once. A deferred scroll lands a frame too
// late to place the menu. False before the body is laid out.
static bool TableRevealRow(const DataTable* view, const El* box, TableState* s,
                           Ctx* cx, int row, Point* at) {
    Bounds bounds = box->Bounds();
    float border = view->bordered ? 1.f : 0.f;
    float headerH =
        view->headerRowHeight > 0 ? view->headerRowHeight : view->rowHeight;
    int frozen = s->FrozenRowCount();
    float top = bounds.y + border +
                (float)(len(view->groupHeaders) + 1) * headerH +
                (float)frozen * s->rowH;
    float height = s->viewportH;
    if (height <= 0 || bounds.w <= 0) {
        return false;
    }
    float center = 0;
    if (row >= frozen) {
        float rowTop = (float)(row - frozen) * s->rowH;
        float rowBottom = rowTop + s->rowH;
        float y = s->scrollY;
        if (rowTop < y) {
            y = rowTop;
        } else if (rowBottom > y + height) {
            y = rowBottom - height;
        }
        y = ClampF(y, 0, std::max(s->contentH - height, 0.f));
        s->scrollY = y;
        s->pendingScrollRow = -1;
        center = top - y + rowTop + s->rowH / 2;
    } else {
        // A frozen row stays where it is, above the list.
        center = top - (float)(frozen - row) * s->rowH + s->rowH / 2;
    }
    float inset = std::min(kRowMenuInset, bounds.w / 2);
    *at = {LayoutIsRtl(cx->app) ? bounds.Right() - border - inset
                                : bounds.x + border + inset,
           center};
    return true;
}

// action_show_context_menu: opens the selected row's menu at that row,
// scrolling it into view. Without a selected row the action propagates.
static void TableShowContextMenu(TableState* s, Ctx* cx, const ActionEvent* ev,
                                 int64_t frame) {
    const auto* context =
        reinterpret_cast<const TableContextMenu*>((intptr_t)frame);
    int row = TableSelectedRow(s);
    Point at;
    if (row >= 0 && row < s->rowCount &&
        TableRevealRow(context->view, context->box, s, cx, row, &at)) {
        s->rowMenuRow = row;
        if (ContextMenuOpenAtPosition(cx, context->trigger, at)) {
            Notify(cx);
            return;
        }
    }
    s->rowMenuRow = -1;
    const_cast<ActionEvent*>(ev)->propagate = true;
}

static void TableCaptureContextPress(TableState* state, Ctx*,
                                     const MouseDownEvent* ev) {
    if (ev->button == MouseButton::Right) {
        state->rightClickedRow = -1;
        state->rightClickedCellRow = -1;
        state->rightClickedCellCol = -1;
        state->rowMenuRow = -1;
    }
}

static El* WrapContextMenu(const DataTable* view, El* box) {
    Ctx* cx = view->cx;
    Str id = view->id;
    Entity<TableState> table = view->state;
    auto* build = view->contextMenu;
    void* data = view->data;
    Arena* a = cx->a;
    // Everything the wrapper builds is the table's, so the table's name goes
    // on the stack of ids around it and the menu's state is named by its
    // place inside. The wrapper element itself keeps the qualified name, and
    // that is what Rust does too: `ContextMenuExt::context_menu` builds its
    // id as `format!("context-menu-{:?}", id)` off the element it wraps,
    // because the wrapper sits *above* that element and has nothing named
    // over it to fold under.
    IdScope scope(cx, id);
    PopupMenu* menu = PopupMenu::New(cx, StrL("ctx-menu"));
    TableState* s = table.Get(cx);
    const PopupMenuState* menuState = menu->state.Get(cx);
    bool open = menuState && menuState->open;
    if (s && !open) {
        s->rowMenuRow = -1;
    }
    if (s && open && TableMenuRow(s) >= 0) {
        menu = build(cx, data, TableMenuRow(s), menu);
    }
    if (!menu) {
        return box;
    }
    box->OnMouseDown(ListenTo(table, &TableCaptureContextPress),
                     DispatchPhase::Capture);
    El* wrap = Div(a)->FlexCol()->W(kFill)->Child(box);
    auto* trigger = ContextMenu::New(cx, StrDup(a, fmt("%s-ctx", id)))
                        ->Child(wrap)
                        ->Menu(menu);
    // Focus is on the table, which answers for its selected row.
    trigger->keyboard = false;
    auto* context = ArenaNew<TableContextMenu>(
        a, TableContextMenu{table, cx->self, build, data, view, box,
                            trigger->state});
    if (auto* state = trigger->state.Get(cx)) {
        state->canOpen = &TableContextMenuHasItems;
        state->openData = context;
    }
    box->OnAction(menu::ShowContextMenu(),
                  ListenTo(table, &TableShowContextMenu, (intptr_t)context));
    return trigger->IntoEl();
}

// The row and column windows are built from the last layout. When a pane
// changes size, rebuild in the bounds this frame just laid out, like the
// table's uniform list and table-head prepaint upstream.
struct DataTableViewport {
    Ctx cx;
    DataTable* table = nullptr;
    LaidOutHeight* height = nullptr;
    El* scrollPane = nullptr;
    El* trailingHead = nullptr;
    float builtWidth = 0;
    float builtOffset = 0;
    int firstCol = 0;
    int endCol = 0;
    int scrollCols = 0;
    int frozenRows = 0;
    bool hasBody = false;
};

static void ClampTableHorizontalScroll(TableState* s) {
    if (!s || s->bodyBounds.w <= 0) return;
    float start = TableColOrigin(s, s->fixedCols);
    float end = TableColOrigin(s, s->colCount - s->rightCols);
    float extent = end - start + s->scrollTrailingWidth;
    s->scrollX = ClampF(s->scrollX, 0, std::max(extent - s->bodyBounds.w, 0.f));
}

static void DataTablePrepaint(PaintCtx* paint, El* box, void* user) {
    if (LayoutInScratchPass()) return;
    auto* layout = (DataTableViewport*)user;
    DataTable* table = layout->table;
    Ctx* cx = &layout->cx;
    TableState* s = table->state.Get(cx);
    bool columnsChanged = false;
    if (s && layout->scrollPane) {
        s->bodyBounds = layout->scrollPane->Bounds();
        s->scrollTrailingWidth = layout->trailingHead->w;
        if (s->pendingScrollCol >= 0 && s->bodyBounds.w > 0) {
            TableScrollToCol(s, s->pendingScrollCol, s->pendingScrollStrategy);
        }
        ClampTableHorizontalScroll(s);
        columnsChanged = s->bodyBounds.w != layout->builtWidth ||
                         s->scrollX != layout->builtOffset;
    }
    float border = std::max(box->style.border, box->style.borderT) +
                   std::max(box->style.border, box->style.borderB);
    float boxH = box->h - box->style.pad.top - box->style.pad.bottom - border;
    bool rowsChanged = LaidOutHeightObserve(layout->height, boxH);
    if (s) {
        s->frozenBodyHeight = layout->height->measured;
        rowsChanged = rowsChanged ||
                      s->FrozenRowCount() != layout->frozenRows ||
                      (s->pendingScrollRow >= 0 && boxH > 0);
    }
    if (rowsChanged || columnsChanged) {
        // The extra layout happens now, so a later viewport change can ask
        // for its own rebuild without the one-frame observer's chase limit.
        layout->height->chase = 0;
        table->cx = cx;
        El* fresh = table->BuildEl();
        box->first = fresh->first;
        box->last = fresh->last;
        box->customUser = fresh->customUser;
        IdsCollectChildren(box);
        LayoutEl(paint, box, box->x, box->y, box->w, box->h, box->laidFont,
                 box->style.color);
        layout = (DataTableViewport*)box->customUser;
    }
    // Report the range from the final viewport once. Measurement does not
    // publish a range, and a rebuild's scratch layout leaves it to this pass.
    if (s && layout && layout->hasBody &&
        TableVisibleColsChanged(s, layout->firstCol, layout->endCol,
                                layout->scrollCols) &&
        table->visibleColsChanged) {
        table->visibleColsChanged(cx, table->data, s->visibleRange.colFirst,
                                  s->visibleRange.colEnd);
    }
}

El* DataTable::IntoEl() {
    El* box = BuildEl();
    if (!contextMenu) {
        return box;
    }
    return WrapContextMenu(this, box);
}

// render_row_header_cell: `w_3`, a rule down its right edge and the head's
// own surface. On a body row it takes a click and selects that row, which is
// the whole reason it is there; the one in the head does nothing.
static El* RowHeaderCell(Ctx* cx, Entity<TableState> state, int row,
                         bool head) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    El* e = Div(a)
                ->W(Rems(cx, 0.75f))
                ->H(kFill)
                ->Shrink0()
                ->BorderR(1, th.tableRowBorder)
                ->Bg(th.tokens.tableHead);
    TableState* s = state.Get(cx);
    if (head || !s || !s->rowSelectable) {
        return e;
    }
    // selected_row() is None outside row mode, so a selected cell or column
    // never highlights its row.
    if (TableIsRowSelected(s, row)) {
        e->Bg(th.tokens.tableActive);
    }
    BindPathClick(e, ElementIdNamed(a, StrL("row-header"), (uint64_t)row),
                  ListenTo(state, &TableState::OnRowClick, (int64_t)row));
    return e;
}

// Column definitions can be frame-local. Retain the sortable keys used by
// event dispatch, and reconcile active keys when the definitions change.
static void TableSyncMultiSort(TableState* s, const TableColumn* columns) {
    if (!s->multiSort) return;
    int count = s->colCount;
    int previous = len(s->sortableKeys);
    for (int c = count; c < previous; c++) StrFree(s->sortableKeys[c]);
    if (previous != count && !VecResize(s->sortableKeys, count)) return;

    bool changed = previous != count;
    for (int c = 0; c < count; c++) {
        const auto& column = columns[c];
        Str key;
        if (column.sortable) key = column.key.s ? column.key : StrL("");
        Str& stored = s->sortableKeys[c];
        if ((key.s != nullptr) == (stored.s != nullptr) && StrEq(key, stored)) {
            continue;
        }
        StrFree(stored);
        stored = key.s ? StrDup(key) : Str{};
        changed = true;
    }

    if (!s->multiSortSeeded) {
        s->multiSortSeeded = true;
        for (int d = 0; d < count; d++) {
            int c = TableColAt(s, d);
            Str key = s->sortableKeys[c];
            if (key.s && columns[c].hasSort &&
                columns[c].sort != ColumnSort::Default) {
                TableSortKey entry = {StrDup(key), columns[c].sort};
                if (!VecAppend(s->sortColumns, entry)) StrFree(entry.key);
            }
        }
    } else if (changed) {
        for (int i = len(s->sortColumns) - 1; i >= 0; i--) {
            Str key = s->sortColumns[i].key;
            bool retained = false;
            for (const Str& candidate : s->sortableKeys) {
                if (candidate.s && StrEq(key, candidate)) {
                    retained = true;
                    break;
                }
            }
            if (!retained) {
                StrFree(key);
                VecRemoveAtN(s->sortColumns, i, 1);
            }
        }
    }
}

// render_cell_selection: the fill over a selected cell, with a border around
// the lead and along the edges of the range. `display` is the column's place.
static El* CellSelectionEl(Ctx* cx, const TableState* s, int row, int col,
                           int display) {
    const Theme& th = ThemeNow(cx->app);
    int leadRow = -1;
    int leadCol = -1;
    bool lead = TableSelectedCell(s, &leadRow, &leadCol) && leadRow == row &&
                leadCol == col;
    TableCellRange cells;
    TableSelectedCells(s, &cells);
    El* fill = Div(cx->a)->Absolute()->Inset0()->Bg(th.tokens.tableActive);
    if (lead) {
        return fill->Border(1, th.tableActiveBorder);
    }
    if (row == cells.rowStart) {
        fill->BorderT(1, th.tableActiveBorder);
    }
    if (row + 1 == cells.rowEnd) {
        fill->BorderB(1, th.tableActiveBorder);
    }
    if (display == cells.colStart) {
        fill->BorderL(1, th.tableActiveBorder);
    }
    if (display + 1 == cells.colEnd) {
        fill->BorderR(1, th.tableActiveBorder);
    }
    return fill;
}

El* DataTable::BuildEl() {
    const Theme& th = ThemeNow(cx->app);
    if (hasDelegate) {
        data = delegate.data;
        nColumns = delegate.columnsCount ? delegate.columnsCount(cx, data) : 0;
        nRows = delegate.rowsCount ? delegate.rowsCount(cx, data) : 0;
        if (nColumns > 0) {
            TableColumn* generated =
                (TableColumn*)Alloc(a, nColumns * (int)sizeof(TableColumn));
            for (int c = 0; c < nColumns; c++) {
                generated[c] = delegate.column ? delegate.column(cx, data, c)
                                               : TableColumn{};
            }
            columns = generated;
        } else {
            columns = nullptr;
        }
        cell = delegate.renderTd;
        contextMenu = delegate.contextMenu;
        lastEmptyCol = delegate.renderLastEmptyCol;
        fillColumn = delegate.fillColumn;
        visibleRowsChanged = delegate.visibleRowsChanged;
        visibleColsChanged = delegate.visibleColumnsChanged;
        cellText = delegate.cellText;
        cellLabel = delegate.cellLabel;
        rowLabel = delegate.rowLabel;
        if (delegate.groupHeaders) {
            delegate.groupHeaders(cx, data, this);
        }
    }
    TableState* s = state.Get(cx);
    if (s) {
        s->self = state;
        // state.rs reads focus_handle while painting the selected row and
        // cell. Create it before those rows, not after the body is built.
        if (!s->focus.IsValid()) {
            s->focus = FocusHandleNew(cx);
        }
        // The counts are the caller's every frame, which is what keeps the
        // keys inside the rows and columns there actually are.
        int previousRows = s->rowCount;
        int previousColumns = s->colCount;
        s->rowCount = nRows;
        s->colCount = nColumns;
        if (hasDelegate) {
            s->rowKey = delegate.rowKey;
            s->rowKeyData = data;
        }
        if (previousRows != nRows || previousColumns != nColumns) {
            TableRowsChanged(s, cx);
        }
        s->rowH = rowHeight;
        s->cellPadding = UiTableCellPadding(size);
        if (hasDelegate) {
            s->delegateData = data;
            s->cellText = delegate.cellText;
            s->delegateSort = delegate.performSort;
            s->delegateMultiSort = delegate.performMultiSort;
            s->delegateMoveColumn = delegate.moveColumn;
            s->delegateLoadMore = delegate.loadMore;
            s->delegateFitColumn = delegate.fitColumn;
            s->loading = delegate.loading && delegate.loading(cx, data);
            s->hasMore = delegate.hasMore && delegate.hasMore(cx, data);
            s->loadMoreThreshold = delegate.loadMoreThreshold
                                       ? delegate.loadMoreThreshold(data)
                                       : 20;
        } else {
            s->delegateData = data;
            s->cellText = cellText;
            s->delegateSort = nullptr;
            s->delegateMultiSort = nullptr;
            s->delegateMoveColumn = nullptr;
            s->delegateLoadMore = nullptr;
            s->delegateFitColumn = fitColumn;
        }
        TableSeedColOrder(s, nColumns);
        TableSyncMultiSort(s, columns);
        TableEnsureCols(s, nColumns);
        for (int c = 0; c < nColumns; c++) {
            // A column the table has no width for yet is being prepared, the
            // first time or after a refresh.
            if (s->colWidth[c] <= 0) {
                s->colFit[c].fill = fillColumn && fillColumn(cx, data, c);
            }
            TableSeedColWidth(s, c, columns[c].width);
            TableSetColConstraints(s, c, columns[c].minWidth,
                                   columns[c].maxWidth);
            TableSetColEdge(s, c, columns[c].resizable, columns[c].hasPaddings,
                            columns[c].paddings.left,
                            columns[c].paddings.right);
            s->colFit[c].selectable = columns[c].selectable;
            if (s->sortCol < 0 && columns[c].hasSort &&
                columns[c].sort != ColumnSort::Default) {
                s->sortCol = c;
                s->sort = columns[c].sort;
            }
        }
    }
    int nFixed = 0;
    int nRight = 0;
    FixedSideCounts(this, s, &nFixed, &nRight);
    if (s) {
        // scrollable_cols, written down so a scroll between frames can read
        // it — the columns are the caller's and a click has none.
        s->fixedCols = nFixed;
        s->rightCols = nRight;
        // The width is the last layout's. One laid out at another width builds
        // the table again at prepaint, so the columns follow in that frame.
        TableApplyFillCols(s);
    }
    bool hasFillCols = TableHasFillCols(s);
    bool virtualCols = s && cx->win && cx->win->root.IsValid();
    if (virtualCols) ClampTableHorizontalScroll(s);
    float scrollX = s ? s->scrollX : 0;

    // The element that holds keyboard focus is the table's accessibility
    // node. A grid when a row or a cell can be selected, a table otherwise.
    // The counts cover every row, not just the rendered ones, plus the header.
    bool grid = !s || s->rowSelectable || s->cellSelectable;
    El* box =
        Div(a)
            ->PathClick(id)
            ->Role(grid ? AccessibilityRole::Grid : AccessibilityRole::Table)
            ->AriaRowCount(nRows + 1)
            ->AriaColumnCount(nColumns)
            ->FlexCol()
            ->W(kFill);
    box->accessibility.zeroBasedGridIndices = true;
    if (len(accessibilityLabel) > 0) {
        box->AriaLabel(accessibilityLabel);
    }
    box->AccessibilityId(accessibilityId);
    if (bordered) {
        box->Radius(th.radius)->Border(1, th.border);
    }
    // The body's height. GPUI's table is `size_full()` and its uniform_list
    // virtualizes at prepaint from the bounds layout gave it; the rows here
    // are built before layout, so the body is what the table's box held last
    // frame less its border and the head rows (UseLaidOutHeight), and a box
    // laid out at another height builds the table again at prepaint
    // (DataTableAt). A fixed
    // height is the first frame's and keeps the box to it; without one the
    // box fills, and the first frame builds a window's worth of rows — or,
    // with no window to ask, every row.
    bool fill = h <= 0;
    if (fill) {
        box->H(kFill);
    }
    // header_row_height, or the body row height when it is unset. The band
    // is that height times every header row, and an empty layout still
    // reserves the leaf row (header_layout.len().max(1)).
    float headerH = headerRowHeight > 0 ? headerRowHeight : rowHeight;
    float headsH = (float)(len(groupHeaders) + 1) * headerH;
    if (s) s->headBandH = headsH;
    float first = h > 0 ? h : (cx->win ? WindowSize(cx->win).dipH : 0.f);
    LaidOutHeight* laid = UseLaidOutHeight(cx, id, first);
    if (laid) {
        laid->contentBox = true;
        laid->inset = headsH;
    }
    float viewH = laid ? laid->built : first;
    if (s && laid && laid->measured >= 0) {
        s->frozenBodyHeight = laid->measured;
    }
    int frozen = s ? s->FrozenRowCount() : 0;
    float frozenH = (float)frozen * rowHeight;
    float scrollViewH = std::max(viewH - frozenH, 0.f);
    int scrollableRows = nRows - frozen;
    DataTableViewport* layout = nullptr;
    if (laid) {
        layout = ArenaNew<DataTableViewport>(a);
        layout->cx = *cx;
        layout->table = this;
        layout->height = laid;
        layout->frozenRows = frozen;
        box->prePaint = &DataTablePrepaint;
        box->customUser = layout;
    }

    // render_loading stands in for the whole table, head and all — its first
    // row is the fake head, which is why that row is painted the head colour.
    // Rust puts it beside `inner_table` and builds only one of the two.
    if (s && s->loading) {
        El* loading = hasDelegate && delegate.renderLoading
                          ? delegate.renderLoading(cx, data, size)
                          : nullptr;
        box->Child(loading ? loading : LoadingView(cx, size));
        return box;
    }
    // A right-clicked row or cell draws an outline until the next press
    // outside the table. The listener is absent when nothing is marked, so
    // an ordinary table does not take those presses.
    if (s && (s->rightClickedRow >= 0 || s->rightClickedCellRow >= 0)) {
        box->OnMouseDownOut(ListenTo(state, &TableState::OnRightClickOutside));
    }

    // A drag that selects cells is followed outside the table too.
    if (s && s->multiple && s->cellSelectable) {
        if (!box->lifecycle) box->lifecycle = ArenaNew<ElLifecycle>(a);
        box->lifecycle
            ->observeMouseMove = ListenTo(state, &TableState::OnCellDragMove);
        box->lifecycle
            ->observeMouseUp = ListenTo(state, &TableState::OnCellDragUp);
    }

    // The table is three panes side by side: the left-pinned columns, the
    // ones that move both ways under a head that goes with them, and the
    // right-pinned columns. Rust gets the same split out of one element tree
    // by giving each fixed side an offset of its own; three panes are the
    // shape that falls out of a tree with no such offset in it.
    El* main =
        Div(a)->Id(StrL("table-inner"))->FlexRow()->W(kFill)->ItemsStart();
    El* fixedPane = Div(a)->FlexCol()->Shrink0();
    El* scrollPane = Div(a)->FlexCol()->Flex1()->ClipX();
    El* rightPane = Div(a)->FlexCol()->Shrink0();
    // render_row_header_cell: the narrow strip down the left a cell-selecting
    // table picks whole rows with. It never scrolls sideways, so it belongs
    // to the fixed pane — which is then there whether or not any column is.
    bool rowHeaderOn = s && s->cellSelectable && s->rowHeader;
    float headRadius = bordered ? std::max(0.f, th.radius - 1.f) : 0.f;
    bool fixedLeft = nFixed > 0 || rowHeaderOn;
    if (nFixed > 0 || rowHeaderOn) {
        main->Child(fixedPane);
    }
    main->Child(scrollPane);
    if (nRight > 0) {
        main->Child(rightPane);
    }
    if (s) scrollPane->BoundsOut(&s->bodyBounds);
    if (virtualCols && layout) {
        layout->scrollPane = scrollPane;
        layout->builtWidth = s->bodyBounds.w;
        layout->builtOffset = s->scrollX;
    }
    box->Child(main);

    // A sideways-slid band that is not itself a scroll target: the wheel
    // dispatcher only offers the event to a box with a handler, so a head
    // with an offset and no handler simply follows the body.
    auto follow = [&](El* e) {
        e->ScrollX(scrollX);
        e->noScrollbar = true;
        return e;
    };

    if (s) {
        VecClear(s->groupClipBounds);
        int slots = 0;
        for (int g = 0; g < len(groupHeaders); g++) {
            slots += groupHeaders[g].n * 3;
        }
        if (slots > 0) {
            VecReserve(s->groupClipBounds, slots);
        }
    }
    for (int g = 0; g < len(groupHeaders); g++) {
        // Every head row is header_row_height — state.rs renders the group
        // bands and the leaf heads through the same height, which is what
        // makes the head block a whole number of those rows.
        El* gf =
            Div(a)->FlexRow()->Shrink0()->H(headerH)->BorderB(1, th.border);
        // The band fills the pane's width; it must not be a flex item along
        // the pane's own axis, which is down. A basis of zero there would
        // leave the band out of the pane's intrinsic height and the body
        // would give that height back by shrinking.
        El* gsWrap = follow(
            Div(a)->FlexRow()->W(kFill)->H(headerH)->BorderB(1, th.border));
        El* gs = Div(a)->FlexRow()->Shrink0();
        gsWrap->Child(gs);
        El* gr =
            Div(a)->FlexRow()->Shrink0()->H(headerH)->BorderB(1, th.border);
        gf->Bg(th.tokens.tableHead);
        gsWrap->Bg(th.tokens.tableHead);
        gr->Bg(th.tokens.tableHead);
        if (g == 0 && headRadius > 0) {
            gf->Corners(headRadius, 0, 0, 0);
            gsWrap->Corners(fixedLeft ? 0 : headRadius,
                            nRight > 0 ? 0 : headRadius, 0, 0);
            gr->Corners(0, headRadius, 0, 0);
        }
        int col = 0;
        const TableGroupCell* cells = groupHeaders[g].cells;
        // state.rs render_group_row. Each header section lays out only its
        // own columns, so a group that crosses a pinned boundary is one
        // clipped segment per section. The cell keeps the full group width
        // and is shifted by the part that lies before the section.
        auto colsWidth = [&](int from, int to) {
            float sum = 0;
            if (from < 0) {
                from = 0;
            }
            if (to > nColumns) {
                to = nColumns;
            }
            for (int d = from; d < to; d++) {
                sum += ColWidth(s, TableColAt(s, d));
            }
            return sum;
        };
        auto place = [&](El* parent, int groupStart, int groupEnd, int secStart,
                         int secEnd, Str label, int span, bool lastInRow) {
            int start = groupStart > secStart ? groupStart : secStart;
            int end = groupEnd < secEnd ? groupEnd : secEnd;
            if (!parent || start >= end) {
                return;
            }
            float width = colsWidth(start, end);
            float before = colsWidth(groupStart, start);
            float full = colsWidth(groupStart, groupEnd);
            bool atEnd = end == groupEnd;
            El* th = hasDelegate && delegate.renderGroupTh
                         ? delegate.renderGroupTh(cx, data, label, span, full)
                         : nullptr;
            if (!th) {
                th = GroupBand(cx, label, full, !atEnd || lastInRow);
            } else {
                th->W(full)->H(kFill)->Shrink0();
            }
            El* shifted =
                Div(a)->MarginL(-before)->H(kFill)->Shrink0()->Child(th);
            El* clip =
                Div(a)->W(width)->H(kFill)->Shrink0()->ClipX()->ClipY()->Child(
                    shifted);
            if (s && VecAppend(s->groupClipBounds, Bounds{})) {
                clip->BoundsOut(
                    &s->groupClipBounds[len(s->groupClipBounds) - 1]);
            }
            parent->Child(clip);
        };
        for (int i = 0; i < groupHeaders[g].n; i++) {
            int span = cells[i].span;
            if (span < 1) {
                span = 1;
            }
            int groupEnd = col + span;
            if (groupEnd > nColumns) {
                groupEnd = nColumns;
            }
            bool last = i == groupHeaders[g].n - 1;
            int scrollEnd = nColumns - nRight;
            if (nFixed > 0) {
                place(gf, col, groupEnd, 0, nFixed, cells[i].label, span, last);
            }
            place(gs, col, groupEnd, nFixed, scrollEnd, cells[i].label, span,
                  last);
            if (nRight > 0) {
                place(gr, col, groupEnd, scrollEnd, nColumns, cells[i].label,
                      span, last);
            }
            col = groupEnd;
        }
        fixedPane->Child(gf);
        scrollPane->Child(gsWrap);
        if (nRight > 0) {
            rightPane->Child(gr);
        }
    }

    Listener headClick = ListenTo(state, &TableState::OnHeadClick, 0);
    Listener sortClick = ListenTo(state, &TableState::OnSortClick, 0);
    // render_table_head: the head row is on table_head, in
    // table_head_foreground, pinned pane and scrolling pane alike.
    // The pinned columns live in their own panes, so each side is another
    // header row at the same index. state.rs keeps one row for all three.
    auto pinnedHead = [&](Str id) {
        return gpui::TableHeader::New(cx, id)
            ->Role(AccessibilityRole::Row)
            ->AriaRowIndex(0)
            ->FlexRow()
            ->Shrink0()
            ->H(headerH)
            ->Bg(th.tokens.tableHead)
            ->Fg(th.tableHeadFg)
            ->BorderB(1, th.border);
    };
    El* headFixed = pinnedHead(StrL("head-fixed"));
    El* headRight = pinnedHead(StrL("head-right"));
    El* headWrap = follow(Div(a)
                              ->FlexRow()
                              ->W(kFill)
                              ->H(headerH)
                              ->Bg(th.tokens.tableHead)
                              ->Fg(th.tableHeadFg)
                              ->BorderB(1, th.border));
    if (len(groupHeaders) == 0 && headRadius > 0) {
        headFixed->Corners(headRadius, 0, 0, 0);
        headRight->Corners(0, headRadius, 0, 0);
        headWrap->Corners(fixedLeft ? 0 : headRadius,
                          nRight > 0 ? 0 : headRadius, 0, 0);
    }
    El* headScroll = hasDelegate && delegate.renderHeader
                         ? delegate.renderHeader(cx, data)
                         : nullptr;
    if (!headScroll) {
        headScroll = gpui::TableHeader::New(cx, StrL("head"));
    }
    headScroll->PathClick(StrL("head"))
        ->Role(AccessibilityRole::Row)
        ->AriaRowIndex(0)
        ->FlexRow()
        ->Shrink0();
    headWrap->Child(headScroll);
    // Every column's slot in one go: `BoundsOut` keeps a pointer into the
    // array, so it must not grow again while the heads are being built.
    if (s) {
        TableEnsureCols(s, nColumns);
    }
    int scrollEnd = nColumns - nRight;
    int nScroll = scrollEnd - nFixed;
    int firstCol = 0;
    int endCol = nScroll;
    float leadingWidth = 0;
    float trailingWidth = 0;
    // The header and the body share one column window. Before the pane has
    // a width, the window's width keeps the first frame from building every
    // header cell.
    if (virtualCols) {
        TableVisibleCols(s, &firstCol, &endCol, WindowSize(cx->win).dipW);
        leadingWidth =
            TableColOrigin(s, nFixed + firstCol) - TableColOrigin(s, nFixed);
        trailingWidth =
            TableColOrigin(s, scrollEnd) - TableColOrigin(s, nFixed + endCol);
        if (layout) {
            layout->firstCol = firstCol;
            layout->endCol = endCol;
            layout->scrollCols = nScroll;
            layout->hasBody = true;
        }
    }
    if (rowHeaderOn) {
        El* rowHead = RowHeaderCell(cx, state, 0, true);
        if (len(groupHeaders) == 0 && headRadius > 0) {
            rowHead->Corners(headRadius, 0, 0, 0);
        }
        headFixed->Child(rowHead);
    }
    bool placedLeading = false;
    for (int d = 0; d < nColumns; d++) {
        bool scrolling = d >= nFixed && d < scrollEnd;
        int scrollIx = d - nFixed;
        if (scrolling && (scrollIx < firstCol || scrollIx >= endCol)) {
            continue;
        }
        // The columns are drawn in the order the table keeps, which is what a
        // head drag rewrites.
        int c = s ? TableColAt(s, d) : d;
        const TableColumn& col = columns[c];
        Str colLabel = TableColumnLabel(col);
        // state.rs numbers columns from 0. The unstyled TableHead takes a
        // one-based index; this table does not use that helper's count.
        El* th_ = gpui::TableHead::New(cx, StrDup(a, fmt("th-%d", c)), c)
                      ->AriaLabel(colLabel)
                      ->FlexRow()
                      ->Shrink0()
                      ->W(ColWidth(s, c));
        // The header cell is render_cell: text alignment is inherited by the
        // name. A sortable column keeps its icon at the end of the row.
        if (col.center) {
            th_->TextCenter();
        } else if (col.right) {
            th_->TextEnd(cx->app);
        } else if (LayoutIsRtl(cx->app)) {
            th_->TextStart(cx->app);
        }
        if (s) {
            // The box a drop position is worked out against, which Rust reads
            // off its col_groups.
            th_->BoundsOut(&s->colBounds[d]);
        }
        // No rule between two heads of its own: render_th draws none, and the
        // hairline a resizable column shows is its resize handle's.
        // The gap the dragged head would drop into, drawn down the edge it
        // would land on.
        if (s && s->dropGap == d) {
            th_->BorderL(2, th.primary);
        } else if (s && s->dropGap == d + 1 && d == nColumns - 1) {
            th_->BorderR(2, th.primary);
        }
        if (s && TableSelectedCol(s) == c) {
            th_->Bg(th.tokens.accent);
        }
        Background headerBackground;
        if (hasDelegate && delegate.thBg &&
            delegate.thBg(cx, data, c, &headerBackground)) {
            th_->Bg(headerBackground);
        }
        // render_th: the head is the content and the resize handle beside it,
        // and only the content carries the padding — the handle has to reach
        // the column's edge.
        El* content =
            Div(a)->FlexRow()->Flex1()->ItemsCenter()->JustifyBetween();
        TableColumnPadding(content, col);
        // An explicitly sized header can be shorter than a body row.
        if (headerRowHeight > 0 && !col.hasPaddings) {
            content->PadY(0);
        }
        // render_cell's text alignment. It is inherited, so the header name
        // lines up with the column. A head that lays itself out, such as a
        // flex row, still aligns that layout itself. The sort icon stays the
        // other end of this row.
        if (col.center) {
            content->TextCenter();
        } else if (col.right) {
            content->TextEnd(cx->app);
        } else if (LayoutIsRtl(cx->app)) {
            content->TextStart(cx->app);
        }
        El* customHead = hasDelegate && delegate.renderTh
                             ? delegate.renderTh(cx, data, c)
                             : nullptr;
        El* label = customHead ? customHead
                               : TextEl(a, colLabel)
                                     ->Font(UiTableCellFontPx(size) > 0
                                                ? UiTableCellFontPx(size)
                                                : 14.f)
                                     ->LineHeight(1.f);
        // The default name fills the available width at its natural height.
        content->Child(label->Flex1());
        if (col.selectable) {
            BindPathClick(content,
                          ElementIdNamed(a, StrL("col-header"), (uint64_t)c),
                          ListenerArg(headClick, c));
        }
        // on_drag(DragColumn(..)): a press on the head picks the column up,
        // and the whole head is the drop target for another one.
        if (s && s->colMovable && col.movable) {
            content->OnDrag(kTableColDrag, d);
            content->OnDragMove(ListenTo(state, &TableState::OnColDragMove));
            content->OnMouseUpOut(ListenTo(state, &TableState::OnColDragEnd));
            content->OnMouseUp(ListenTo(state, &TableState::OnColDragEnd));
            th_->OnDrop(kTableColDrag, ListenTo(state, &TableState::OnColDrop));
        }
        if (col.sortable && s && s->sortable) {
            // The sort icon is its own hit box. The click still bubbles to
            // the head, so it sorts and selects the column. Role and label
            // are what a screen reader and a UI test use to find it.
            int priority = TableSortPriority(s, c);
            El* icon =
                SortIcon(cx, th, TableSortOf(s, c), s->multiSort, priority);
            icon->Role(AccessibilityRole::Button)
                ->AriaLabel(SortByLabelTemp(colLabel, priority));
            Str sortId = ElementIdNamed(a, StrL("icon-sort"), (uint64_t)c);
            BindPathClick(icon, sortId, ListenerArg(sortClick, c));
            if (s->multiSort) {
                icon->PathId(sortId)
                    ->FocusOnPress()
                    ->OnKeyDown(ListenTo(state, &TableState::OnSortKeyDown, c));
            }
            content->Child(icon);
        }
        th_->Child(content);
        // resize handle cell right side
        if (s && s->colResizable && col.resizable) {
            th_->Child(ResizeHandle(cx, c, state));
        }
        // resize handle cell left side: is_col_resizable(ix - 1), the column
        // shown before this one. The first right-fixed column stays put while
        // the column before it resizes, so that edge would not follow the
        // pointer; that column's own handle remains.
        if (s && s->colResizable && d > 0) {
            int prev = TableColAt(s, d - 1);
            bool fixedRight = s->colFixed && columns[c].fixed &&
                              columns[c].fixedSide == ColumnFixed::Right;
            bool prevFixedRight = s->colFixed && columns[prev].fixed &&
                                  columns[prev].fixedSide == ColumnFixed::Right;
            if (columns[prev].resizable && !(fixedRight && !prevFixedRight)) {
                th_->Child(LeadingResizeHandle(cx, prev, state));
            }
        }
        El* headDest = headScroll;
        if (d < nFixed) {
            headDest = headFixed;
        } else if (nRight > 0 && d >= nColumns - nRight) {
            headDest = headRight;
        }
        if (scrolling && !placedLeading) {
            placedLeading = true;
            if (leadingWidth > 0) {
                headScroll
                    ->Child(Div(a)->Shrink0()->W(leadingWidth)->H(headerH));
            }
        }
        headDest->Child(th_);
    }
    if (trailingWidth > 0) {
        headScroll->Child(Div(a)->Shrink0()->W(trailingWidth)->H(headerH));
    }
    // The last column ends at the table's edge while a column fills.
    El* trailingHead = hasFillCols ? Div(a)->Shrink0()
                                   : LastEmptyColEl(cx, lastEmptyCol, data);
    headScroll->Child(trailingHead);
    if (layout) layout->trailingHead = trailingHead;
    fixedPane->Child(headFixed);
    scrollPane->Child(headWrap);
    if (nRight > 0) {
        rightPane->Child(headRight);
    }
    // The header's copy of render_fixed_cols_border. Rust hangs it on the
    // fixed-column head, which is only the head; here that head shares a
    // pane with the body, so the line is as tall as the head block.
    bool drawFixedBorder = nFixed > 0 && fixedColsBorder;
    bool drawRightBorder = nRight > 0 && fixedColsBorder;
    if (drawFixedBorder) {
        fixedPane->Child(RenderFixedColsBorder(cx, headsH, false));
    }
    if (drawRightBorder) {
        rightPane->Child(RenderFixedColsBorder(cx, headsH, true));
    }

    // render_empty: a table with no rows shows this instead of a body.
    // The rows list is not rendered, so the empty range is reported here.
    if (nRows == 0) {
        if (s && s->frozenBodyHeight >= 0) s->pendingScrollRow = -1;
        if (s && TableVisibleRowsChanged(s, 0, 0, 0) && visibleRowsChanged) {
            visibleRowsChanged(cx, data, 0, 0);
        }
        El* delegateEmpty = hasDelegate && delegate.renderEmpty
                                ? delegate.renderEmpty(cx, data)
                                : nullptr;
        scrollPane->Child(
            delegateEmpty ? delegateEmpty
            : empty       ? empty
                    : Div(a)
                          ->FlexCol()
                          ->W(kFill)
                          ->H(viewH > 0 ? viewH : 160)
                          ->ItemsCenter()
                          ->JustifyCenter()
                          ->Child(IconEl(a, IconName::Inbox, Rems(cx, 3))
                                      ->Fg(RgbaOpacity(th.mutedFg, 0.6f))));
        return box;
    }

    Listener rowClick = ListenTo(state, &TableState::OnRowClick, 0);
    Listener rowDown = ListenTo(state, &TableState::OnRowMouseDown, 0);
    Listener cellClick = ListenTo(state, &TableState::OnCellClick, 0);
    Listener cellDown = ListenTo(state, &TableState::OnCellMouseDown, 0);
    El* bodyFixed =
        gpui::TableBody::New(cx, StrL("body-fixed"))->FlexCol()->Shrink0();
    El* bodyScroll =
        gpui::TableBody::New(cx, StrL("body"))->FlexCol()->W(kFill);
    El* bodyRight =
        gpui::TableBody::New(cx, StrL("body-right"))->FlexCol()->Shrink0();
    // The rows are virtualized when the caller gave the body a height: only
    // the ones it can show are built, with a spacer at each end standing in
    // for the rest. Without one every row is built, which is what a short
    // table wants.
    El* frozenFixed = nullptr;
    El* frozenScroll = nullptr;
    El* frozenRight = nullptr;
    if (frozen > 0) {
        auto frozenBand = [&](Str id) {
            return gpui::TableBody::New(cx, id)
                ->FlexCol()
                ->H(frozenH)
                ->Shrink0();
        };
        frozenFixed = frozenBand(StrL("frozen-fixed"));
        frozenRight = frozenBand(StrL("frozen-right"));
        frozenScroll = frozenBand(StrL("table-frozen-rows"))
                           ->W(kFill)
                           ->ClipX()
                           ->ScrollX(scrollX)
                           ->ScrollFromPath()
                           ->OnScroll(ListenTo(state, &TableState::OnScrollX));
        ScrollableMask::Apply(frozenScroll, Axis::Horizontal);
        frozenScroll->noScrollbarY = true;
        frozenScroll->noScrollbarX = scrollableRows > 0 || !scrollbarH;
        if (hasScrollbarMode) frozenScroll->ScrollMode(scrollbarMode);
    }

    VirtualRange range = {frozen, nRows};
    if (s && (viewH > 0 || s->frozenRows > 0)) {
        s->viewportH = scrollViewH;
        // page_item_count: how many body rows fit under the header band.
        // viewH is that body once a frame has been laid out. Before then it
        // is the whole window, so the band comes off here.
        float bodyForPage = viewH;
        if ((!laid || laid->measured < 0) && headsH > 0 &&
            bodyForPage > headsH) {
            bodyForPage -= headsH;
        }
        bodyForPage = std::max(bodyForPage - frozenH, 0.f);
        int page = rowHeight > 0 ? (int)floorf(bodyForPage / rowHeight) : 1;
        s->pageRows = page < 1 ? 1 : page;
        s->contentH = (float)scrollableRows * s->rowH;
        if (s->pendingScrollRow >= 0 && s->frozenBodyHeight >= 0) {
            TableScrollToRow(s, s->pendingScrollRow,
                             s->pendingRowScrollStrategy);
        }
        if (s->frozenRows > 0) {
            s->scrollY =
                ClampF(s->scrollY, 0, std::max(s->contentH - scrollViewH, 0.f));
        }
        range = VirtualListVisibleRows(scrollableRows, s->rowH, s->scrollY,
                                       scrollViewH);
        range.first += frozen;
        range.end += frozen;
        // ListSizingBehavior::Auto: a table that fills its box and has fewer
        // rows than it can show is as tall as its rows, unless stripes run
        // on under them.
        float bodyH = scrollViewH;
        float rowsH = s->contentH;
        if (fill && !stripe && rowsH < bodyH) {
            bodyH = rowsH;
        }
        // The three panes move down together off the one offset; only the
        // wide one takes the sideways wheel back.
        bodyFixed->H(bodyH)->ClipY()->ScrollY(s->scrollY)->ScrollFromPath();
        bodyFixed->OnScroll(ListenTo(state, &TableState::OnScroll));
        bodyFixed->noScrollbar = true;
        bodyRight->H(bodyH)->ClipY()->ScrollY(s->scrollY)->ScrollFromPath();
        bodyRight->OnScroll(ListenTo(state, &TableState::OnScroll));
        bodyRight->noScrollbar = true;
        bodyScroll->H(bodyH)
            ->ClipY()
            ->ScrollY(s->scrollY)
            ->ScrollX(s->scrollX)
            ->ScrollFromPath()
            ->OnScroll(ListenTo(state, &TableState::OnScrollXY));
        // Horizontal gestures stay with the table even at its edge. Vertical
        // ones belong to the bounce, including at the ends, so the rows do
        // not chain into an ancestor.
        ScrollableMask::Apply(bodyScroll, Axis::Horizontal);
        s->bounce.offset = &s->scrollY;
        s->bounce.viewport = &s->viewportH;
        s->bounce.content = &s->contentH;
        s->bounceOn = scrollBounce < 0 ? gpui::ScrollBounce::EnabledByDefault()
                                       : scrollBounce == 1;
        Listener bounceWheel = ListenTo(state, &TableState::OnBounceWheel);
        if (scrollableRows > 0) {
            bodyFixed->OnScrollWheel(bounceWheel);
            bodyRight->OnScrollWheel(bounceWheel);
            bodyScroll->OnScrollWheel(bounceWheel);
            if (frozen > 0) {
                frozenFixed->OnScrollWheel(bounceWheel);
                frozenRight->OnScrollWheel(bounceWheel);
                frozenScroll->OnScrollWheel(bounceWheel);
            }
        }
        bodyScroll->noScrollbarY = scrollableRows == 0 || !scrollbarV;
        bodyScroll->noScrollbarX = scrollableRows == 0 || !scrollbarH;
        if (hasScrollbarMode) bodyScroll->ScrollMode(scrollbarMode);
        if (range.first > frozen) {
            float pad = (float)(range.first - frozen) * s->rowH;
            bodyFixed->Child(Div(a)->H(pad));
            bodyRight->Child(Div(a)->H(pad));
            bodyScroll->Child(Div(a)->W(kFill)->H(pad));
        }
    }
    if (s &&
        TableVisibleRowsChanged(s, range.first, range.end, frozen, nRows) &&
        visibleRowsChanged) {
        visibleRowsChanged(cx, data, s->visibleRange.rowFirst,
                           s->visibleRange.rowEnd);
    }
    const VirtualRange columnRuns[] = {{0, nFixed},
                                       {nFixed + firstCol, nFixed + endCol},
                                       {scrollEnd, nColumns}};
    const float skippedWidths[] = {0, leadingWidth, trailingWidth};
    bool a11yActive = WindowAccessibilityActive(cx->win);
    TableFill stripeFill;
    if (stripe && s && scrollViewH > 0) {
        stripeFill = TableStripeFill(scrollableRows, s->rowH, scrollViewH);
    }
    bool isFilled =
        scrollViewH > 0 && scrollViewH <= (float)scrollableRows * rowHeight;
    // Both bands use the same column window, row geometry, and data indices.
    int rowsToBuild = frozen + (range.end - range.first);
    for (int i = 0; i < rowsToBuild; i++) {
        bool pinned = i < frozen;
        int r = pinned ? i : range.first + (i - frozen);
        bool rowSelected = s && TableIsRowSelected(s, r);
        // A striped table's fill draws the rule under an unfilled last row.
        bool rowBorder =
            rowSelected || r + 1 < nRows ||
            (stripe ? stripeFill.ruleUnderLast || scrollViewH <= 0 : !isFilled);
        float rule = rowBorder ? 1.f : 0.f;
        El* rowFixed =
            gpui::TableRow::New(cx, StrDup(a, fmt("row-fixed-%d", r)), r + 1)
                ->FlexRow()
                ->Shrink0()
                ->BorderB(rule, th.tableRowBorder);
        El* rowRight = nullptr;
        if (nRight > 0) {
            rowRight = gpui::TableRow::New(
                           cx, StrDup(a, fmt("row-right-%d", r)), r + 1)
                           ->FlexRow()
                           ->Shrink0()
                           ->BorderB(rule, th.tableRowBorder);
        }
        El* rowScroll = hasDelegate && delegate.renderTr
                            ? delegate.renderTr(cx, data, r)
                            : nullptr;
        if (!rowScroll) {
            rowScroll = gpui::TableRow::New(
                cx, ElementIdNamed(a, StrL("row"), (uint64_t)r), r + 1);
        } else if (!rowScroll->id.s) {
            rowScroll->Id(ElementIdNamed(a, StrL("row"), (uint64_t)r));
        }
        // A delegate can give the row an identity that survives filtering
        // and grouping. Its click listener still uses the current row index.
        rowScroll->clickFromPath = true;
        rowScroll->Role(AccessibilityRole::Row)
            ->AriaRowIndex(r + 1)
            ->AriaSelected(rowSelected)
            ->FlexRow()
            ->Shrink0()
            ->BorderB(rule, th.tableRowBorder);
        // A name from row_label replaces an aria label set in render_tr.
        // The default joins cell_label in column order, not visual order.
        if (a11yActive) {
            Str rowName = rowLabel ? rowLabel(cx, data, r)
                                   : JoinedCellLabels(a, cx, data, cellLabel, r,
                                                      nColumns);
            if (rowName.s && len(rowName) > 0) {
                rowScroll->AriaLabel(rowName);
                rowFixed->AriaLabel(rowName);
                if (rowRight) {
                    rowRight->AriaLabel(rowName);
                }
            }
        }
        El* rows[3] = {rowFixed, rowScroll, rowRight};
        for (El* row : rows) {
            if (!row) {
                continue;
            }
            if (s && viewH > 0) {
                // uniform_list: every row the same height, which is what lets
                // the two spacers stand in for the ones that were not built.
                row->H(s->rowH);
            }
            if (stripe && (r % 2) == 1) {
                row->Bg(th.tokens.tableEven);
            }
            if (rowSelected) {
                // state.rs paints the selected row the same way a list item
                // does, off the table's own pair of colors.
                ListActiveStyle sel = ListActiveStyleOf(
                    ListSettingsNow(cx->app), th.tokens.tableActive,
                    th.tableActiveBorder, th.tokens.accent, true);
                row->Bg(sel.bg);
            } else if (s && s->rightClickedRow == r) {
                row->Bg(BackgroundOpacity(th.tokens.accent, 0.5f));
            }
        }
        // While the table has focus, the selected row is the focused node
        // for assistive technology. The pinned pane is not its own row.
        if (rowSelected && FocusHandleIsFocused(cx->win, s->focus)) {
            rowScroll->AriaActiveDescendant();
        }
        if (rowHeaderOn) {
            rowFixed->Child(RowHeaderCell(cx, state, r, false));
        }
        for (int run = 0; run < dimofi(columnRuns); run++) {
            // Preserve the full scroll extent and trailing clearance.
            if (skippedWidths[run] > 0) {
                rowScroll->Child(Div(a)->W(skippedWidths[run])->Shrink0());
            }
            for (int d = columnRuns[run].first; d < columnRuns[run].end; d++) {
                int c = s ? TableColAt(s, d) : d;
                El* cellEl = cell ? cell(cx, data, r, c) : nullptr;
                uint64_t cellId = TableCellPack(r, c);
                El* td = gpui::TableCell::New(cx, {}, c)
                             ->PathClick(StrL("table-cell"), cellId)
                             ->FlexRow()
                             ->Shrink0()
                             ->W(ColWidth(s, c))
                             ->ItemsCenter();
                TableColumnPadding(td, columns[c]);
                // render_cell's table_cell_size: the text half of it, the Input
                // ladder. The padding stays the table's own, above.
                if (float font = UiTableCellFontPx(size)) {
                    td->Font(font);
                }
                // render_cell applies the column's text alignment. Inherited,
                // so a delegate that returns plain text lines up, and a cell
                // that lays itself out (a flex row) still aligns that layout
                // itself.
                if (columns[c].center) {
                    td->TextCenter();
                } else if (columns[c].right) {
                    td->TextEnd(cx->app);
                } else if (LayoutIsRtl(cx->app)) {
                    td->TextStart(cx->app);
                }
                if (s && TableSelectedCol(s) == c) {
                    td->Bg(BackgroundOpacity(th.tokens.accent, 0.5f));
                }
                bool cellSelected = s && TableIsCellSelected(s, r, c);
                if (cellSelected) {
                    // The border overlays the cell and leaves its content box
                    // the same size when selection moves.
                    td->Child(CellSelectionEl(cx, s, r, c, d));
                } else if (s && s->rightClickedCellRow == r &&
                           s->rightClickedCellCol == c) {
                    td->Bg(BackgroundOpacity(th.tokens.accent, 0.5f));
                }
                // a11y_cell: a selectable cell is a grid cell that reports its
                // selection. Otherwise it is a plain cell.
                if (s && s->cellSelectable) {
                    int leadRow = -1;
                    int leadCol = -1;
                    bool lead = TableSelectedCell(s, &leadRow, &leadCol) &&
                                leadRow == r && leadCol == c;
                    td->Role(AccessibilityRole::GridCell)
                        ->AriaSelected(cellSelected);
                    // While the table has focus, the selected cell (the lead
                    // of a range) is the focused node for assistive
                    // technology.
                    if (lead && FocusHandleIsFocused(cx->win, s->focus)) {
                        td->AriaActiveDescendant();
                    }
                }
                if (a11yActive && cellLabel) {
                    Str label = cellLabel(cx, data, r, c);
                    if (label.s && len(label) > 0) {
                        td->AriaLabel(label);
                    }
                }
                // A cell takes the click when the table is cell-selectable,
                // which is what `SelectCell` and `DoubleClickedCell` come from.
                if (s && s->cellSelectable) {
                    td->OnClick(ListenerArg(cellClick, (int64_t)cellId));
                    td->OnMouseDown(ListenerArg(cellDown, (int64_t)cellId));
                }
                if (cellEl) {
                    // render_td clips what it holds to the column. Dragging an
                    // edge in makes a column narrower than its text, and
                    // without this the text would spill over the next column.
                    float padding = columns[c].hasPaddings
                                        ? columns[c].paddings.left +
                                              columns[c].paddings.right
                                        : 16.f;
                    float inner = ColWidth(s, c) - padding;
                    // The cell is a flex row so its content stays vertically
                    // centered. The delegate's element fills that row, which is
                    // the width a block cell would have given it, and the text
                    // alignment above then sits inside that box.
                    cellEl->Flex1()->MaxW(inner > 1 ? inner : 1)->Truncate();
                    td->Child(cellEl);
                }
                El* rowDest = rowScroll;
                if (d < nFixed) {
                    rowDest = rowFixed;
                } else if (rowRight && d >= nColumns - nRight) {
                    rowDest = rowRight;
                }
                rowDest->Child(td);
            }
        }
        if (!hasFillCols) {
            rowScroll->Child(LastEmptyColEl(cx, lastEmptyCol, data));
        }
        // The body's copy: one line per row, on the inner edge of each fixed
        // side, so it scrolls with the row and stops at the last one.
        if (drawFixedBorder) {
            rowFixed->Child(RenderFixedColsBorder(cx, 0, false));
        }
        if (drawRightBorder && rowRight) {
            rowRight->Child(RenderFixedColsBorder(cx, 0, true));
        }
        if (s && s->rowSelectable && !s->cellSelectable) {
            rowScroll->OnClick(ListenerArg(rowClick, r));
            rowScroll->OnMouseDown(ListenerArg(rowDown, r));
            BindPathClick(rowFixed, StrDup(a, fmt("row-fixed-%d", r)),
                          ListenerArg(rowClick, r));
            rowFixed->OnMouseDown(ListenerArg(rowDown, r));
            if (rowRight) {
                BindPathClick(rowRight, StrDup(a, fmt("row-right-%d", r)),
                              ListenerArg(rowClick, r));
                rowRight->OnMouseDown(ListenerArg(rowDown, r));
            }
        }
        (pinned ? frozenFixed : bodyFixed)->Child(rowFixed);
        (pinned ? frozenScroll : bodyScroll)->Child(rowScroll);
        if (rowRight) {
            (pinned ? frozenRight : bodyRight)->Child(rowRight);
        }
    }
    if (s && viewH > 0 && range.end < nRows) {
        float pad = (float)(nRows - range.end) * s->rowH;
        bodyFixed->Child(Div(a)->H(pad));
        bodyRight->Child(Div(a)->H(pad));
        bodyScroll->Child(Div(a)->W(kFill)->H(pad));
    }
    // stripe_fill.rs: the stripes and rules below a striped table's last row,
    // down to the bottom of the body with a last one that is cut off there.
    // They only exist when every data row fits, so the range above is all of
    // them and nothing is virtualized away. Rust paints them as a decoration
    // over the whole list; each pane here draws its own part. They take no
    // mouse input and never ask the delegate for a row.
    for (int i = 0; i < stripeFill.rows; i++) {
        int r = nRows + i;
        float top = (float)(scrollableRows + i) * s->rowH;
        // A cut-off row ends with the body, so it adds nothing to scroll to.
        float rowH = std::min(s->rowH, scrollViewH - top);
        auto filler = [&](Str name, float minW) {
            El* row =
                Div(a)
                    ->Id(StrDup(a, fmt("%s-%d", name, scrollableRows + i)))
                    ->W(kFill)
                    ->MinW(minW)
                    ->Shrink0()
                    ->H(rowH);
            if (rowH >= s->rowH) {
                row->BorderB(1, th.tableRowBorder);
            }
            if (r % 2 == 1) {
                row->Bg(th.tokens.tableEven);
            }
            return row;
        };
        // Past the columns the scrolling pane goes on to the end of its
        // sideways extent.
        float colsW = TableColOrigin(s, scrollEnd) - TableColOrigin(s, nFixed) +
                      s->scrollTrailingWidth;
        bodyFixed->Child(filler(StrL("table-filler-fixed"), 0));
        bodyScroll->Child(filler(StrL("table-filler"), colsW));
        if (nRight > 0) {
            bodyRight->Child(filler(StrL("table-filler-right"), 0));
        }
    }
    // The scroll boxes stay put, so their scrollbars do too. The rows move.
    if (s && viewH > 0) {
        El* fixedRows = Div(a)->FlexCol()->W(kFill);
        El* rightRows = Div(a)->FlexCol()->W(kFill);
        El* scrollRows = Div(a)->FlexCol()->W(kFill);
        fixedRows->first = bodyFixed->first;
        fixedRows->last = bodyFixed->last;
        bodyFixed->first = nullptr;
        bodyFixed->last = nullptr;
        bodyFixed->Child(fixedRows);
        rightRows->first = bodyRight->first;
        rightRows->last = bodyRight->last;
        bodyRight->first = nullptr;
        bodyRight->last = nullptr;
        bodyRight->Child(rightRows);
        scrollRows->first = bodyScroll->first;
        scrollRows->last = bodyScroll->last;
        bodyScroll->first = nullptr;
        bodyScroll->last = nullptr;
        bodyScroll->Child(scrollRows);
        float maxExtent = s->contentH - s->viewportH;
        if (maxExtent < 0) maxExtent = 0;
        float stretch = ScrollBounceOwnedOffset(s->overscroll, cx->win,
                                                s->bounceOn, maxExtent);
        if (stretch != 0) {
            fixedRows->PaintOffset(0, stretch);
            rightRows->PaintOffset(0, stretch);
            scrollRows->PaintOffset(0, stretch);
        }
    }
    if (frozen > 0) {
        fixedPane->Child(frozenFixed);
        scrollPane->Child(frozenScroll);
        if (nRight > 0) rightPane->Child(frozenRight);
    }
    fixedPane->Child(bodyFixed);
    scrollPane->Child(bodyScroll);
    if (nRight > 0) {
        rightPane->Child(bodyRight);
    }
    // load_more_if_need: the last row built is near the end, and the delegate
    // says there is more to come.
    if (s && TableShouldLoadMore(s, range.end)) {
        if (s->delegateLoadMore) {
            s->delegateLoadMore(cx, s->delegateData);
        }
        if (s->onLoadMore.IsValid()) {
            TableEvent ev = {TableEventKind::SelectRow, s->rowCount, -1};
            ListenerCall(cx->app, cx->win, s->onLoadMore, &ev);
        }
    }
    // data_table.rs tracks focus on the same element that takes table actions.
    if (s) {
        if (!s->focus.IsValid()) {
            s->focus = FocusHandleNew(cx);
        }
        box->TrackFocus(s->focus);
    }
    // data_table.rs: `.when(focus_ring_enabled && focus_handle.is_focused &&
    // window.last_input_was_keyboard(), focus_ring_style)`. Clicking a row
    // focuses the table too, so only keyboard focus shows it, as CSS
    // `:focus-visible` does; the runtime paints it only while focused.
    box->FocusRing(focusRingEnabled && WindowLastInputWasKeyboard(cx->win))
        ->FocusOnPress();
    TableBindKeys(cx, box, state);
    return box;
}

} // namespace component
} // namespace gpui
