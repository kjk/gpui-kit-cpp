#include "base/data_table.h"
#include "base/actions.h"
#include "base/auto_scroll.h"
#include "base/global_state.h"
#include "base/input_keys.h"
#include "base/text_selection.h"
#include "gpui/keymap.h"

namespace gpui {

const Str kTableResizeDrag = StrL("table-resize-col");
const Str kTableColDrag = StrL("table-move-col");

Str TableContext() {
    return StrL("DataTable");
}

void TableInitKeys() {
    static uint32_t bound = 0;
    if (bound == KeymapGeneration()) {
        return;
    }
    bound = KeymapGeneration();
    const char* ctx = "DataTable";
    KeyBinding bindings[] = {
        {"escape", action::Cancel(), ctx},
        {"up", action::SelectUp(), ctx},
        {"down", action::SelectDown(), ctx},
        {"left", action::SelectPrevColumn(), ctx},
        {"right", action::SelectNextColumn(), ctx},
        {"home", action::SelectFirst(), ctx},
        {"end", action::SelectLast(), ctx},
        {"pageup", action::SelectPageUp(), ctx},
        {"pagedown", action::SelectPageDown(), ctx},
        {"shift-up", action::ExtendSelectionUp(), ctx},
        {"shift-down", action::ExtendSelectionDown(), ctx},
        {"shift-left", action::ExtendSelectionLeft(), ctx},
        {"shift-right", action::ExtendSelectionRight(), ctx},
        {"shift-home", action::ExtendSelectionToFirst(), ctx},
        {"shift-end", action::ExtendSelectionToLast(), ctx},
        {"shift-pageup", action::ExtendSelectionPageUp(), ctx},
        {"shift-pagedown", action::ExtendSelectionPageDown(), ctx},
        {"secondary-a", input::SelectAll(), ctx},
        // Rust binds Copy on Root; this tree's Root does not, so the table
        // binds the chord that copies the selected cells.
        {"secondary-c", input::Copy(), ctx},
    };
    KeymapBind(bindings, (int)(sizeof(bindings) / sizeof(bindings[0])));
}

TableAction TableActionOf(uint32_t id) {
    if (id == action::SelectUp()) {
        return TableAction::SelectPrev;
    }
    if (id == action::SelectDown()) {
        return TableAction::SelectNext;
    }
    if (id == action::SelectPrevColumn()) {
        return TableAction::SelectPrevColumn;
    }
    if (id == action::SelectNextColumn()) {
        return TableAction::SelectNextColumn;
    }
    if (id == action::SelectFirst()) {
        return TableAction::SelectFirst;
    }
    if (id == action::SelectLast()) {
        return TableAction::SelectLast;
    }
    if (id == action::SelectPageUp()) {
        return TableAction::SelectPageUp;
    }
    if (id == action::SelectPageDown()) {
        return TableAction::SelectPageDown;
    }
    if (id == action::Cancel()) {
        return TableAction::Cancel;
    }
    if (id == action::ExtendSelectionUp()) {
        return TableAction::ExtendUp;
    }
    if (id == action::ExtendSelectionDown()) {
        return TableAction::ExtendDown;
    }
    if (id == action::ExtendSelectionLeft()) {
        return TableAction::ExtendLeft;
    }
    if (id == action::ExtendSelectionRight()) {
        return TableAction::ExtendRight;
    }
    if (id == action::ExtendSelectionToFirst()) {
        return TableAction::ExtendFirst;
    }
    if (id == action::ExtendSelectionToLast()) {
        return TableAction::ExtendLast;
    }
    if (id == action::ExtendSelectionPageUp()) {
        return TableAction::ExtendPageUp;
    }
    if (id == action::ExtendSelectionPageDown()) {
        return TableAction::ExtendPageDown;
    }
    if (id == input::SelectAll()) {
        return TableAction::SelectAll;
    }
    return TableAction::None;
}

ColumnSort TableNextSort(ColumnSort s) {
    switch (s) {
        case ColumnSort::Ascending:
            return ColumnSort::Default;
        case ColumnSort::Descending:
            return ColumnSort::Ascending;
        default:
            return ColumnSort::Descending;
    }
}

TableState* TableState::Multiple(bool enabled) {
    multiple = enabled;
    selection.Multiple(enabled);
    return this;
}

TableState* TableState::MultiSort(bool enabled) {
    if (multiSort != enabled) {
        multiSort = enabled;
        multiSortSeeded = false;
        StrVecFree(&sortableKeys);
        for (auto& entry : sortColumns) StrFree(entry.key);
        VecClear(sortColumns);
    }
    return this;
}

int TableSortPriority(const TableState* s, int col) {
    if (!s->multiSort || col < 0 || col >= len(s->sortableKeys) ||
        !s->sortableKeys[col].s) {
        return 0;
    }
    Str key = s->sortableKeys[col];
    for (int i = 0; i < len(s->sortColumns); i++) {
        if (StrEq(key, s->sortColumns[i].key)) return i + 1;
    }
    return 0;
}

ColumnSort TableSortOf(const TableState* s, int col) {
    if (s->multiSort) {
        int priority = TableSortPriority(s, col);
        return priority > 0 ? s->sortColumns[priority - 1].sort
                            : ColumnSort::Default;
    }
    return s->sortCol == col ? s->sort : ColumnSort::Default;
}

// cx.emit(TableEvent::..) — see the note on ListEmit.
static void TableEmit(TableState* s, Ctx* cx, TableEventKind kind, int row,
                      int col, ColumnSort sort) {
    TableEvent ev = {kind, row, col, sort};
    if (s->onEvent.IsValid()) {
        ListenerCall(cx->app, cx->win, s->onEvent, &ev);
    }
    EntityEmit(cx->app, cx->win, s->self, &ev);
}

void TableEnsureCols(TableState* s, int n) {
    while (len(s->colWidth) < n) {
        VecAppend(s->colWidth, 0.f);
        s->colOriginsDirty = true;
    }
    while (len(s->colMinWidths) < n) {
        VecAppend(s->colMinWidths, s->colMinWidth);
    }
    while (len(s->colMaxWidths) < n) {
        VecAppend(s->colMaxWidths, s->colMaxWidth);
    }
    while (len(s->colOrder) < n) {
        VecAppend(s->colOrder, len(s->colOrder));
    }
    while (len(s->colBounds) < n) {
        VecAppend(s->colBounds, Bounds{});
    }
    while (len(s->colFit) < n) {
        TableColEdge edge = {};
        edge.resizable = 1;
        VecAppend(s->colFit, edge);
    }
}

float TableColWidth(const TableState* s, int col, float declared) {
    if (col < 0 || col >= len(s->colWidth) || s->colWidth[col] <= 0) {
        return declared;
    }
    return s->colWidth[col];
}

void TableSeedColWidth(TableState* s, int col, float declared) {
    if (col < 0) {
        return;
    }
    TableEnsureCols(s, col + 1);
    if (s->colWidth[col] <= 0) {
        s->colWidth[col] = declared;
        s->colOriginsDirty = true;
    }
}

float TableClampColWidth(const TableState* s, float width) {
    if (width < s->colMinWidth) {
        width = s->colMinWidth;
    }
    if (s->colMaxWidth > 0 && width > s->colMaxWidth) {
        width = s->colMaxWidth;
    }
    return width;
}

float TableClampColWidth(const TableState* s, int col, float width) {
    float minWidth = s->colMinWidth;
    float maxWidth = s->colMaxWidth;
    if (col >= 0 && col < len(s->colMinWidths)) {
        minWidth = s->colMinWidths[col];
    }
    if (col >= 0 && col < len(s->colMaxWidths)) {
        maxWidth = s->colMaxWidths[col];
    }
    if (width < minWidth) {
        width = minWidth;
    }
    if (maxWidth > 0 && width > maxWidth) {
        width = maxWidth;
    }
    return width;
}

void TableSetColConstraints(TableState* s, int col, float minWidth,
                            float maxWidth) {
    if (!s || col < 0) {
        return;
    }
    TableEnsureCols(s, col + 1);
    s->colMinWidths[col] = minWidth;
    s->colMaxWidths[col] = maxWidth;
}

static bool TableColFills(const TableState* s, int col) {
    return col >= 0 && col < len(s->colFit) && s->colFit[col].fill != 0;
}

bool TableHasFillCols(const TableState* s) {
    if (!s) {
        return false;
    }
    for (int d = s->fixedCols; d < s->colCount - s->rightCols; d++) {
        if (TableColFills(s, TableColAt(s, d))) {
            return true;
        }
    }
    return false;
}

void TableApplyFillCols(TableState* s) {
    if (!s || s->bodyBounds.w <= 0 || !TableHasFillCols(s)) {
        return;
    }
    TableEnsureCols(s, s->colCount);
    int first = s->fixedCols;
    int end = s->colCount - s->rightCols;
    float remaining = s->bodyBounds.w;
    int open = 0;
    for (int d = first; d < end; d++) {
        int col = TableColAt(s, d);
        if (TableColFills(s, col)) {
            open++;
        } else {
            remaining -= s->colWidth[col];
        }
    }
    // A column whose minimum is more than an even share keeps its minimum,
    // which leaves less for the rest, so share again until every column left
    // takes the share. The width of a settled column is its minimum; every
    // other one is below it until the share is known.
    Vec<bool> settled;
    VecResize(settled, s->colCount);
    for (bool& done : settled) done = false;
    float share = 0;
    while (open > 0) {
        share = std::max(remaining, 0.f) / (float)open;
        int before = open;
        for (int d = first; d < end; d++) {
            int col = TableColAt(s, d);
            if (!TableColFills(s, col) || settled[col] ||
                s->colMinWidths[col] <= share) {
                continue;
            }
            settled[col] = true;
            remaining -= s->colMinWidths[col];
            open--;
        }
        if (open == before) {
            break;
        }
    }
    for (int d = first; d < end; d++) {
        int col = TableColAt(s, d);
        if (!TableColFills(s, col)) {
            continue;
        }
        float width = settled[col] ? s->colMinWidths[col] : share;
        if (fabsf(s->colWidth[col] - width) > 0.01f) {
            s->colWidth[col] = width;
            s->colOriginsDirty = true;
        }
    }
    VecReset(settled);
}

bool TableResizeCol(TableState* s, Ctx* cx, int col, float width) {
    if (!s->colResizable || col < 0 || col >= s->colCount) {
        return false;
    }
    TableEnsureCols(s, col + 1);
    width = TableClampColWidth(s, col, width);
    // A width chosen by hand stays until the next refresh.
    bool stoppedFilling = TableColFills(s, col);
    s->colFit[col].fill = 0;
    // Rust only lays the header out again and notifies when the clamp let
    // something through.
    bool changed = s->colWidth[col] != width;
    if (!changed && !stoppedFilling) {
        return false;
    }
    s->colWidth[col] = width;
    s->colOriginsDirty = true;
    TableApplyFillCols(s);
    Notify(cx);
    return changed;
}

void TableSetColEdge(TableState* s, int col, bool resizable, bool hasPaddings,
                     float padL, float padR) {
    if (!s || col < 0) {
        return;
    }
    TableEnsureCols(s, col + 1);
    TableColEdge& edge = s->colFit[col];
    edge.resizable = resizable ? 1 : 0;
    edge.hasPaddings = hasPaddings ? 1 : 0;
    edge.padL = padL;
    edge.padR = padR;
}

bool TableColWidthNow(const TableState* s, int col, float* out) {
    if (!s || !out || col < 0 || col >= s->colCount ||
        col >= len(s->colWidth)) {
        return false;
    }
    *out = s->colWidth[col];
    return true;
}

static bool TableColCanResize(const TableState* s, int col) {
    if (!s->colResizable || col < 0 || col >= s->colCount ||
        col >= len(s->colFit)) {
        return false;
    }
    return s->colFit[col].resizable != 0;
}

static float TableDeviceScale(const Ctx* cx) {
    if (cx && cx->win && cx->win->paint.dpi > 0) {
        return cx->win->paint.dpi / 96.f;
    }
    return 1.f;
}

// Round a length up to a whole device pixel, in device pixels.
static float TableDevicePixels(float length, float scale) {
    return ceilf(length * scale);
}

bool TableFitCol(TableState* s, Ctx* cx, int col) {
    if (!TableColCanResize(s, col) || !s->delegateFitColumn) {
        return false;
    }
    float content = 0;
    if (!s->delegateFitColumn(cx, s->delegateData, col, &content)) {
        return false;
    }
    float padL = s->cellPadding.left;
    float padR = s->cellPadding.right;
    if (col < len(s->colFit) && s->colFit[col].hasPaddings) {
        padL = s->colFit[col].padL;
        padR = s->colFit[col].padR;
    }
    // Layout rounds a width to the nearest device pixel, and text even a
    // fraction of a pixel wider than its cell is truncated, so round every
    // part up to a whole device pixel.
    float scale = TableDeviceScale(cx);
    float contentPx = TableDevicePixels(content, scale);
    // Dividing back can land one ulp below the content at a fractional
    // scale, and the text is cut for that ulp too.
    if (contentPx / scale < content) {
        contentPx += 1.f;
    }
    float widthPx = contentPx + TableDevicePixels(padL, scale) +
                    TableDevicePixels(padR, scale);
    if (TableResizeCol(s, cx, col, widthPx / scale)) {
        TableEvent ev = {TableEventKind::ColumnWidthsChanged,
                         -1,
                         -1,
                         ColumnSort::Default,
                         s->colWidth.els,
                         s->colCount};
        if (s->onEvent.IsValid()) {
            ListenerCall(cx->app, cx->win, s->onEvent, &ev);
        }
        EntityEmit(cx->app, cx->win, s->self, &ev);
    }
    return true;
}

void TablePerformSort(TableState* s, Ctx* cx, int col) {
    TablePerformSort(s, cx, col, false);
}

void TablePerformSort(TableState* s, Ctx* cx, int col, bool extend) {
    if (!s->sortable || col < 0 || col >= s->colCount) {
        return;
    }
    ColumnSort next = TableNextSort(TableSortOf(s, col));
    if (s->multiSort) {
        if (col >= len(s->sortableKeys) || !s->sortableKeys[col].s) return;
        int previous = extend ? TableSortPriority(s, col) - 1 : -1;
        if (!extend) {
            for (auto& entry : s->sortColumns) StrFree(entry.key);
            VecClear(s->sortColumns);
        }
        if (previous >= 0) {
            if (next == ColumnSort::Default) {
                StrFree(s->sortColumns[previous].key);
                VecRemoveAtN(s->sortColumns, previous, 1);
            } else {
                s->sortColumns[previous].sort = next;
            }
        } else if (next != ColumnSort::Default) {
            TableSortKey entry = {StrDup(s->sortableKeys[col]), next};
            if (!VecAppend(s->sortColumns, entry)) StrFree(entry.key);
        }
        if (s->delegateMultiSort) {
            s->delegateMultiSort(cx, s->delegateData, s->sortColumns.els,
                                 len(s->sortColumns));
        }
        Notify(cx);
        TableRowsChanged(s, cx);
        return;
    }
    // Sorting a column resets every other one, which is what Rust's loop over
    // the column groups does.
    s->sortCol = col;
    s->sort = next;
    if (s->delegateSort) {
        s->delegateSort(cx, s->delegateData, col, next);
    }
    Notify(cx);
    TableEmit(s, cx, TableEventKind::Sort, -1, col, next);
    TableRowsChanged(s, cx);
}

static int TableRowCountOf(void* data) {
    return ((TableState*)data)->rowCount;
}

static bool TableRowKeyOf(void* data, int row, SelectionKey* out) {
    TableState* s = (TableState*)data;
    if (!s->rowKey || !out) {
        return false;
    }
    return s->rowKey(s->rowKeyData, row, out);
}

static void TableForgetRowKey(TableState* s) {
    SelectionKeyFree(&s->selectedRowKey);
    s->selectedRowKey = {};
    s->hasSelectedRowKey = false;
}

// follow_selected_row_key. Silent on purpose: the user's selection did not
// change; a row that is gone stays hidden until its key returns.
static void TableFollowRowKey(TableState* s) {
    if (!s->hasSelectedRowKey || s->mode != TableSelectionMode::Row) {
        return;
    }
    auto at = [s](int row) {
        SelectionKey key;
        if (!TableRowKeyOf(s, row, &key)) {
            return false;
        }
        bool same = SelectionKeyEq(key, s->selectedRowKey);
        SelectionKeyFree(&key);
        return same;
    };
    if (s->selectedRow >= 0 && s->selectedRow < s->rowCount &&
        at(s->selectedRow)) {
        return;
    }
    s->selectedRow = -1;
    for (int row = 0; row < s->rowCount; row++) {
        if (at(row)) {
            s->selectedRow = row;
            break;
        }
    }
}

static SelectionRows TableRowsOf(const TableState* s) {
    SelectionRows rows;
    rows.count = TableRowCountOf;
    rows.data = const_cast<TableState*>(s);
    if (s->rowKey) {
        rows.key = TableRowKeyOf;
    }
    return rows;
}

static void TableNoteSelection(TableState* s, Ctx* cx, bool changed) {
    if (!changed || !cx || !s->onSelectionChange.IsValid()) {
        return;
    }
    ListenerCall(cx->app, cx->win, s->onSelectionChange, nullptr);
}

static bool TableRowsAreKeyed(const TableState* s) {
    if (!s->rowKey || s->rowCount <= 0) {
        return false;
    }
    SelectionKey key;
    bool has = s->rowKey(s->rowKeyData, 0, &key);
    if (has) {
        SelectionKeyFree(&key);
    }
    return has;
}

static bool TablePrepareSelection(TableState* s) {
    SelectionRows rows = TableRowsOf(s);
    bool changed = false;
    if (s->rowCount != s->selectionRowCount) {
        s->selectionRowCount = s->rowCount;
        changed = s->selection.InvalidateRows(s->rowCount) || changed;
    }
    if (s->rowCount > 0 && TableRowsAreKeyed(s) != s->selection.IsKeyed()) {
        changed = s->selection.SetKeyed(TableRowsAreKeyed(s), rows) || changed;
    }
    return changed;
}

static void TableSyncLead(TableState* s) {
    if (!s->multiple) {
        return;
    }
    s->selectedRow = s->selection.LeadRow(TableRowsOf(s));
}

enum class TableRowGesture : uint8_t {
    Only,
    Toggle,
    Extend,
    ExtendAdd
};

static bool TableApplyGesture(SelectionModel* model, const SelectionRows& rows,
                              int row, TableRowGesture gesture) {
    switch (gesture) {
        case TableRowGesture::Toggle:
            return model->Toggle(row, rows);
        case TableRowGesture::Extend:
            return model->ExtendTo(row, false, rows);
        case TableRowGesture::ExtendAdd:
            return model->ExtendTo(row, true, rows);
        default:
            return model->SelectOnly(row, rows);
    }
}

static void TableForgetCell(TableState* s) {
    s->selectedCellRow = -1;
    s->selectedCellCol = -1;
    s->cellAnchorRow = -1;
    s->cellAnchorCol = -1;
}

static void TableChangeRow(TableState* s, Ctx* cx, int row, bool reveal,
                           TableRowGesture gesture) {
    if (!s->rowSelectable || row < 0 || row >= s->rowCount) {
        return;
    }
    bool down = s->selectedRow < 0 || row > s->selectedRow;
    bool changed = TablePrepareSelection(s);
    changed = TableApplyGesture(&s->selection, TableRowsOf(s), row, gesture) ||
              changed;
    s->mode = TableSelectionMode::Row;
    s->selectedRow = row;
    TableForgetCell(s);
    s->rightClickedRow = -1;
    s->rightClickedCellRow = -1;
    s->rightClickedCellCol = -1;
    if (reveal) {
        TableScrollToRow(s, row,
                         down ? ScrollStrategy::Bottom : ScrollStrategy::Top);
    }
    Notify(cx);
    TableEmit(s, cx, TableEventKind::SelectRow, row, -1, ColumnSort::Default);
    TableEmit(s, cx, TableEventKind::RightClickedRow, -1, -1,
              ColumnSort::Default);
    TableNoteSelection(s, cx, changed);
}

// clear_rows: empties a multiple row selection. True when there was one.
static bool TableClearRows(TableState* s) {
    return s->multiple && s->selection.Clear(TableRowsOf(s));
}

// clear_multiple: tells listeners that a multiple selection is gone, as
// selecting a column does.
static void TableClearMultiple(TableState* s, Ctx* cx) {
    bool hadCells = s->multiple && TableSelectedCell(s, nullptr, nullptr);
    bool cleared = TableClearRows(s);
    TableNoteSelection(s, cx, cleared || hadCells);
}

// The cell opposite the selected one: the anchor, or the cell itself.
static bool TableCellAnchor(const TableState* s, int* row, int* col) {
    if (!TableSelectedCell(s, row, col)) {
        return false;
    }
    if (s->cellAnchorRow >= 0 && s->cellAnchorCol >= 0) {
        *row = s->cellAnchorRow;
        *col = s->cellAnchorCol;
    }
    return true;
}

// A column's place in the display order. One past the columns there are keeps
// its index, which is past the last place too.
static int TableCellPlace(const TableState* s, int col) {
    int display = TableDisplayOfCol(s, col);
    return display < 0 ? col : display;
}

// existing_row: the row a key selects when it moves on to `row`. The row it
// moves on from may be gone, which leaves `row` past the last row. False when
// the table has no rows.
static bool TableExistingRow(const TableState* s, int* row) {
    if (!s || !row || s->rowCount < 1) {
        return false;
    }
    if (*row > s->rowCount - 1) {
        *row = s->rowCount - 1;
    }
    return *row >= 0;
}

static void TableSelectRow(TableState* s, Ctx* cx, int row, bool reveal) {
    // A click or a key only reaches the rows the table has. A programmatic
    // setter keeps the index the caller gives.
    if (reveal && !TableExistingRow(s, &row)) {
        return;
    }
    if (s->multiple) {
        TableChangeRow(s, cx, row, reveal, TableRowGesture::Only);
        return;
    }
    if (!s->rowSelectable || row < 0 || row >= s->rowCount) {
        return;
    }
    s->mode = TableSelectionMode::Row;
    s->rightClickedRow = -1;
    s->rightClickedCellRow = -1;
    s->rightClickedCellCol = -1;
    s->selectedRow = row;
    TableForgetRowKey(s);
    s->hasSelectedRowKey = TableRowKeyOf(s, row, &s->selectedRowKey);
    TableForgetCell(s);
    if (reveal) {
        // Both of Rust's directional strategies reveal with minimal scrolling.
        TableScrollToRow(s, row, ScrollStrategy::Top);
    }
    Notify(cx);
    TableEmit(s, cx, TableEventKind::SelectRow, row, -1, ColumnSort::Default);
    // set_selected_row emits RightClickedRow(None) beside it: whatever was
    // right-clicked is no longer what the selection is about, so a context
    // menu hanging off it is told to go. The marks themselves were cleared
    // above, before the row moved.
    TableEmit(s, cx, TableEventKind::RightClickedRow, -1, -1,
              ColumnSort::Default);
}

static void TableSelectCol(TableState* s, Ctx* cx, int col, bool reveal) {
    if (!s->colSelectable || col < 0 || col >= s->colCount) {
        return;
    }
    TableClearMultiple(s, cx);
    s->mode = TableSelectionMode::Column;
    s->selectedCol = col;
    if (reveal) TableScrollToCol(s, col, ScrollStrategy::Top);
    Notify(cx);
    TableEmit(s, cx, TableEventKind::SelectCol, -1, col, ColumnSort::Default);
}

// change_cells: selects the cells between the anchor and the lead.
static void TableChangeCells(TableState* s, Ctx* cx, int anchorRow,
                             int anchorCol, int row, int col) {
    bool rowsCleared = TableClearRows(s);
    int leadRow = -1, leadCol = -1, oldRow = -1, oldCol = -1;
    bool same = TableSelectedCell(s, &leadRow, &leadCol) &&
                TableCellAnchor(s, &oldRow, &oldCol) && leadRow == row &&
                leadCol == col && oldRow == anchorRow && oldCol == anchorCol;
    s->mode = TableSelectionMode::Cell;
    s->selectedCellRow = row;
    s->selectedCellCol = col;
    s->cellAnchorRow = anchorRow;
    s->cellAnchorCol = anchorCol;
    // set_selected_cell drops the right-click outline. The row mark is a
    // different gesture and stays until its own clear.
    s->rightClickedCellRow = -1;
    s->rightClickedCellCol = -1;
    Notify(cx);
    TableEmit(s, cx, TableEventKind::SelectCell, row, col, ColumnSort::Default);
    TableNoteSelection(s, cx, rowsCleared || (s->multiple && !same));
}

static void TableRevealCell(TableState* s, int row, int col) {
    TableScrollToRow(s, row, ScrollStrategy::Center);
    TableScrollToCol(s, col, ScrollStrategy::Top);
}

// extend_cells: moves the lead of a range of cells, keeping its anchor.
void TableExtendCells(TableState* s, Ctx* cx, int row, int col) {
    int anchorRow = row;
    int anchorCol = col;
    TableCellAnchor(s, &anchorRow, &anchorCol);
    TableRevealCell(s, row, col);
    TableChangeCells(s, cx, anchorRow, anchorCol, row, col);
}

static void TableSelectCell(TableState* s, Ctx* cx, int row, int col,
                            bool reveal) {
    if (reveal && !TableExistingRow(s, &row)) {
        return;
    }
    if (!s->cellSelectable || row < 0 || row >= s->rowCount || col < 0 ||
        col >= s->colCount) {
        return;
    }
    if (reveal) {
        TableRevealCell(s, row, col);
    }
    TableChangeCells(s, cx, row, col, row, col);
}

void TableSetSelectedRow(TableState* s, Ctx* cx, int row) {
    TableSelectRow(s, cx, row, false);
}

void TableSetSelectedCol(TableState* s, Ctx* cx, int col) {
    TableSelectCol(s, cx, col, false);
}

void TableSetSelectedCell(TableState* s, Ctx* cx, int row, int col) {
    TableSelectCell(s, cx, row, col, false);
}

static bool TableColumnSelectable(const TableState* s, int col);

static bool TableCellNeedsQuote(Str cell) {
    if (len(cell) > 0 && cell.s[0] == '"') {
        return true;
    }
    for (int i = 0; i < len(cell); i++) {
        char c = cell.s[i];
        if (c == '\t' || c == '\n' || c == '\r') {
            return true;
        }
    }
    return false;
}

static void TableAppendCellText(StrBuilder* out, Str cell) {
    if (!TableCellNeedsQuote(cell)) {
        out->Append(cell);
        return;
    }
    out->AppendChar('"');
    for (int i = 0; i < len(cell); i++) {
        if (cell.s[i] == '"') {
            out->AppendChar('"');
        }
        out->AppendChar(cell.s[i]);
    }
    out->AppendChar('"');
}

bool TableSelectedCellsText(TableState* s, Ctx* cx, StrBuilder* out) {
    if (!s || !out) {
        return false;
    }
    int leadRow = -1, leadCol = -1, anchorRow = -1, anchorCol = -1;
    if (!TableSelectedCell(s, &leadRow, &leadCol) ||
        !TableCellAnchor(s, &anchorRow, &anchorCol)) {
        return false;
    }
    int rowStart = std::min(leadRow, anchorRow);
    int rowEnd = std::min(std::max(leadRow, anchorRow) + 1, s->rowCount);
    int colStart = std::min(leadCol, anchorCol);
    int colEnd = std::max(leadCol, anchorCol) + 1;
    if (rowStart >= rowEnd) {
        return false;
    }
    bool empty = true;
    bool firstRow = true;
    for (int row = rowStart; row < rowEnd; row++) {
        if (!firstRow) {
            out->AppendChar('\n');
        }
        firstRow = false;
        bool firstCol = true;
        for (int col = colStart; col < colEnd; col++) {
            if (!TableColumnSelectable(s, col)) {
                continue;
            }
            if (!firstCol) {
                out->AppendChar('\t');
            }
            firstCol = false;
            Str cell = {};
            if (s->cellText) {
                cell = s->cellText(cx, s->delegateData, row, col);
            }
            if (len(cell) > 0) {
                empty = false;
            }
            TableAppendCellText(out, cell);
        }
    }
    return !empty;
}

bool TableCopy(TableState* s, Ctx* cx) {
    // data_table.rs registers Copy only while `multiple` is on.
    if (!s || !cx || !cx->win || !s->multiple || !s->cellSelectable ||
        !FocusHandleIsFocused(cx->win, s->focus) ||
        TextSelection::HasSelection(cx->win, cx->app)) {
        return false;
    }
    StrBuilder text;
    if (!TableSelectedCellsText(s, cx, &text)) {
        return false;
    }
    Str copied = text.TakeStr();
    ClipboardSetText(cx->win, copied);
    StrFree(copied);
    return true;
}

int TableSelectedRow(const TableState* s) {
    if (!s || s->mode != TableSelectionMode::Row || s->selectedRow < 0) {
        return -1;
    }
    if (!s->multiple) {
        return s->selectedRow;
    }
    SelectionKey lead;
    if (!s->selection.Lead(&lead)) {
        return -1;
    }
    bool held = s->selection.Contains(lead);
    SelectionKeyFree(&lead);
    return held ? s->selectedRow : -1;
}

bool TableIsRowSelected(const TableState* s, int row) {
    if (!s || row < 0 || row >= s->rowCount) {
        return false;
    }
    if (!s->multiple) {
        return TableSelectedRow(s) == row;
    }
    return s->selection.IsRowSelected(row, TableRowsOf(s));
}

int TableSelectedRowCount(const TableState* s) {
    if (!s) {
        return 0;
    }
    if (!s->multiple) {
        return TableSelectedRow(s) >= 0 ? 1 : 0;
    }
    return s->selection.SelectedCount(TableRowsOf(s));
}

void TableSelectedRows(const TableState* s, Vec<int>* out) {
    if (!out) {
        return;
    }
    VecClear(*out);
    if (!s) {
        return;
    }
    if (!s->multiple) {
        int row = TableSelectedRow(s);
        if (row >= 0) {
            VecAppend(*out, row);
        }
        return;
    }
    s->selection.SelectedRows(TableRowsOf(s), out);
}

void TableSetSelectedRows(TableState* s, Ctx* cx, const int* rows, int n) {
    if (!s) {
        return;
    }
    if (!s->multiple) {
        int last = -1;
        for (int i = 0; i < n; i++) {
            if (rows && rows[i] >= 0 && rows[i] < s->rowCount) {
                last = rows[i];
            }
        }
        if (last < 0) {
            TableClearSelection(s, cx);
        } else {
            TableSetSelectedRow(s, cx, last);
        }
        return;
    }
    bool hadCells = TableSelectedCell(s, nullptr, nullptr);
    bool changed = TablePrepareSelection(s);
    changed =
        s->selection.SelectRows(rows, n, TableRowsOf(s)) || changed || hadCells;
    s->mode = TableSelectionMode::Row;
    TableSyncLead(s);
    Notify(cx);
    TableNoteSelection(s, cx, changed);
}

void TableClickRow(TableState* s, Ctx* cx, int row, bool secondary,
                   bool shift) {
    if (!s) {
        return;
    }
    if (!s->multiple) {
        Modifiers modifiers;
        modifiers.shift = shift;
        if (secondary) {
            modifiers.control = true;
            modifiers.platform = true;
        }
        if (TableSelectsRowOnClick(s, modifiers)) {
            TableSelectRow(s, cx, row, true);
        }
        return;
    }
    TableRowGesture gesture = TableRowGesture::Only;
    if (shift) {
        gesture =
            secondary ? TableRowGesture::ExtendAdd : TableRowGesture::Extend;
    } else if (secondary) {
        gesture = TableRowGesture::Toggle;
    }
    TableChangeRow(s, cx, row, true, gesture);
}

static bool TableColumnSelectable(const TableState* s, int col) {
    return col >= 0 && col < s->colCount &&
           (col >= len(s->colFit) || s->colFit[col].selectable);
}

// limit_cells: takes the rows and columns that are gone out of the range of
// cells, and clears it when none is left. The last column is one that can be
// selected. True when the range changed.
static bool TableLimitCells(TableState* s) {
    TableCellRange cells;
    if (!TableSelectedCells(s, &cells)) {
        return false;
    }
    if (cells.rowEnd <= s->rowCount && cells.colEnd <= s->colCount) {
        return false;
    }
    int lastPlace = cells.colEnd - 1;
    if (cells.colEnd > s->colCount) {
        lastPlace = s->colCount - 1;
        while (lastPlace >= cells.colStart &&
               !TableColumnSelectable(s, TableColAt(s, lastPlace))) {
            lastPlace--;
        }
    }
    if (cells.rowStart >= s->rowCount || lastPlace < cells.colStart) {
        TableForgetCell(s);
        return true;
    }
    int anchorRow = -1;
    int anchorCol = -1;
    TableCellAnchor(s, &anchorRow, &anchorCol);
    int lastCol = TableColAt(s, lastPlace);
    s->selectedCellRow = std::min(s->selectedCellRow, s->rowCount - 1);
    s->cellAnchorRow = std::min(anchorRow, s->rowCount - 1);
    if (TableCellPlace(s, s->selectedCellCol) > lastPlace) {
        s->selectedCellCol = lastCol;
    }
    s->cellAnchorCol =
        TableCellPlace(s, anchorCol) > lastPlace ? lastCol : anchorCol;
    return true;
}

void TableRowsChanged(TableState* s, Ctx* cx) {
    if (!s) {
        return;
    }
    if (!s->multiple) {
        TableFollowRowKey(s);
        return;
    }
    bool changed = TableLimitCells(s);
    changed = s->selection.InvalidateRows(s->rowCount) || changed;
    s->selectionRowCount = s->rowCount;
    if (s->mode == TableSelectionMode::Row) {
        s->selectedRow = s->selection.LeadRow(TableRowsOf(s));
    }
    TableNoteSelection(s, cx, changed);
}

int TableSelectedCol(const TableState* s) {
    return s->mode == TableSelectionMode::Column ? s->selectedCol : -1;
}

bool TableSelectedCell(const TableState* s, int* row, int* col) {
    if (s->mode != TableSelectionMode::Cell || s->selectedCellRow < 0 ||
        s->selectedCellCol < 0) {
        return false;
    }
    if (row) {
        *row = s->selectedCellRow;
    }
    if (col) {
        *col = s->selectedCellCol;
    }
    return true;
}

bool TableSelectedCells(const TableState* s, TableCellRange* out) {
    int row = -1, col = -1, anchorRow = -1, anchorCol = -1;
    if (!s || !out || !TableSelectedCell(s, &row, &col) ||
        !TableCellAnchor(s, &anchorRow, &anchorCol)) {
        return false;
    }
    col = TableCellPlace(s, col);
    anchorCol = TableCellPlace(s, anchorCol);
    out->rowStart = std::min(row, anchorRow);
    out->rowEnd = std::max(row, anchorRow) + 1;
    out->colStart = std::min(col, anchorCol);
    out->colEnd = std::max(col, anchorCol) + 1;
    return true;
}

bool TableIsCellSelected(const TableState* s, int row, int col) {
    int leadRow = -1;
    int leadCol = -1;
    if (!s || !TableSelectedCell(s, &leadRow, &leadCol)) {
        return false;
    }
    if (leadRow == row && leadCol == col) {
        return true;
    }
    TableCellRange cells;
    if (!TableColumnSelectable(s, col) || !TableSelectedCells(s, &cells)) {
        return false;
    }
    int place = TableCellPlace(s, col);
    return row >= cells.rowStart && row < cells.rowEnd &&
           place >= cells.colStart && place < cells.colEnd;
}

TableSelection TableSelectionOf(const TableState* s) {
    TableSelection out;
    int row = TableSelectedRow(s);
    int col = TableSelectedCol(s);
    if (row >= 0) {
        out.kind = TableSelectionKind::Row;
        out.row = row;
    } else if (col >= 0) {
        out.kind = TableSelectionKind::Column;
        out.col = col;
    } else if (TableSelectedCell(s, &row, &col)) {
        out.kind = TableSelectionKind::Cell;
        out.row = row;
        out.col = col;
    }
    return out;
}

void TableSetSelection(TableState* s, Ctx* cx, TableSelection selection) {
    switch (selection.kind) {
        case TableSelectionKind::None:
            TableClearSelection(s, cx);
            break;
        case TableSelectionKind::Row:
            TableSetSelectedRow(s, cx, selection.row);
            break;
        case TableSelectionKind::Column:
            TableSetSelectedCol(s, cx, selection.col);
            break;
        case TableSelectionKind::Cell:
            TableSetSelectedCell(s, cx, selection.row, selection.col);
            break;
    }
}

void SelectOnModifierClick(TableState* s, bool value) {
    if (s) {
        s->selectOnModifierClick = value;
    }
}

bool TableSelectsRowOnClick(const TableState* s, const Modifiers& modifiers) {
    if (!s) {
        return false;
    }
    return s->selectOnModifierClick ||
           !(modifiers.Secondary() || modifiers.shift);
}

bool TableEscalatesToRow(const TableState* s, int row, int col,
                         bool doubleClick, const Modifiers& modifiers) {
    int cellRow = -1;
    int cellCol = -1;
    int anchorRow = -1;
    int anchorCol = -1;
    // One cell of a range is first selected alone.
    bool reselect = TableSelectedCell(s, &cellRow, &cellCol) &&
                    cellRow == row && cellCol == col &&
                    TableCellAnchor(s, &anchorRow, &anchorCol) &&
                    anchorRow == row && anchorCol == col;
    return !s->rowHeader && s->rowSelectable && reselect && !doubleClick &&
           TableSelectsRowOnClick(s, modifiers);
}

void TableClearSelection(TableState* s, Ctx* cx) {
    if (s->multiple) {
        bool hadCells = TableSelectedCell(s, nullptr, nullptr);
        bool changed = TableClearRows(s) || hadCells;
        s->mode = TableSelectionMode::Row;
        s->selectedRow = -1;
        s->selectedCol = -1;
        TableForgetCell(s);
        Notify(cx);
        TableEmit(s, cx, TableEventKind::Cancel, -1, -1, ColumnSort::Default);
        TableNoteSelection(s, cx, changed);
        return;
    }
    s->mode = TableSelectionMode::None;
    s->selectedRow = -1;
    TableForgetRowKey(s);
    s->selectedCol = -1;
    TableForgetCell(s);
    Notify(cx);
    TableEmit(s, cx, TableEventKind::Cancel, -1, -1, ColumnSort::Default);
}

static bool TableHasSelection(const TableState* s) {
    if (TableSelectionOf(s).kind != TableSelectionKind::None) {
        return true;
    }
    return s->multiple && TableSelectedRowCount(s) > 0;
}

// The moves, each written the way its Rust handler is. Only up, down, left
// and right consult loop_selection; a page move and Home/End clamp.
static int RowPrev(const TableState* s) {
    int from = s->selectedRow < 0 ? 0 : s->selectedRow;
    if (from > 0) {
        return from - 1;
    }
    return s->loopSelection ? s->rowCount - 1 : 0;
}

static int RowNext(const TableState* s) {
    int last = s->rowCount - 1;
    if (s->selectedRow < 0) {
        return 0;
    }
    if (s->selectedRow < last) {
        return s->selectedRow + 1;
    }
    return s->loopSelection ? 0 : last;
}

static int SelectableColumnFrom(const TableState* s, int display, int step) {
    for (int d = display; d >= 0 && d < s->colCount; d += step) {
        int col = TableColAt(s, d);
        if (TableColumnSelectable(s, col)) return col;
    }
    return -1;
}

static int AdjacentSelectableColumn(const TableState* s, int current,
                                    int step) {
    if (current < 0 && step > 0) {
        return SelectableColumnFrom(s, 0, 1);
    }
    int from = current < 0 ? 0 : TableDisplayOfCol(s, current);
    int next = SelectableColumnFrom(s, from + step, step);
    if (next >= 0) return next;
    if (s->loopSelection) {
        return SelectableColumnFrom(s, step > 0 ? 0 : s->colCount - 1, step);
    }
    if (current < 0) return SelectableColumnFrom(s, 0, 1);
    return TableColumnSelectable(s, current) ? current : -1;
}

// The same pair over the row of a selected cell.
static int CellRowPrev(const TableState* s) {
    int row = s->selectedCellRow;
    if (row > 0) {
        return row - 1;
    }
    return s->loopSelection ? s->rowCount - 1 : row;
}

static int CellRowNext(const TableState* s) {
    int last = s->rowCount - 1;
    if (s->selectedCellRow < last) {
        return s->selectedCellRow + 1;
    }
    return s->loopSelection ? 0 : last;
}

static int TableExtendTarget(const TableState* s, int lead, TableAction act) {
    int last = s->rowCount - 1;
    lead = ClampI(lead, 0, last);
    switch (act) {
        case TableAction::ExtendUp:
            return lead > 0 ? lead - 1 : 0;
        case TableAction::ExtendDown:
            return lead < last ? lead + 1 : last;
        case TableAction::ExtendFirst:
            return 0;
        case TableAction::ExtendLast:
            return last;
        case TableAction::ExtendPageUp:
            return ClampI(lead - s->pageRows, 0, last);
        case TableAction::ExtendPageDown:
            return ClampI(lead + s->pageRows, 0, last);
        default:
            return lead;
    }
}

static bool TableExtends(TableAction act) {
    return act >= TableAction::ExtendUp && act <= TableAction::ExtendPageDown;
}

// The Shift keys and select-all while a cell of a multiple selection is
// selected. False leaves the action to the rows.
static bool TablePerformOnCells(TableState* s, Ctx* cx, TableAction act) {
    int row = -1;
    int col = -1;
    if (!s->multiple || (act != TableAction::SelectAll && !TableExtends(act)) ||
        !TableSelectedCell(s, &row, &col)) {
        return false;
    }
    if (s->rowCount < 1) {
        return true;
    }
    int first = SelectableColumnFrom(s, 0, 1);
    int last = SelectableColumnFrom(s, s->colCount - 1, -1);
    if (act == TableAction::SelectAll) {
        if (first >= 0) {
            TableChangeCells(s, cx, 0, first, s->rowCount - 1, last);
        }
        return true;
    }
    switch (act) {
        // The ends do not wrap around, as they do without Shift.
        case TableAction::ExtendLeft:
        case TableAction::ExtendRight: {
            int step = act == TableAction::ExtendLeft ? -1 : 1;
            int next =
                SelectableColumnFrom(s, TableDisplayOfCol(s, col) + step, step);
            if (next >= 0) {
                col = next;
            }
            break;
        }
        // As Home and End do, to the first or last column of the row.
        case TableAction::ExtendFirst:
        case TableAction::ExtendLast:
            col = act == TableAction::ExtendFirst ? first : last;
            if (col < 0) {
                return true;
            }
            break;
        default:
            row = TableExtendTarget(s, row, act);
            break;
    }
    TableExtendCells(s, cx, row, col);
    return true;
}

void TablePerform(TableState* s, Ctx* cx, TableAction act) {
    if (TablePerformOnCells(s, cx, act)) {
        return;
    }
    // Rows do not extend to the side.
    if (act == TableAction::ExtendLeft || act == TableAction::ExtendRight) {
        return;
    }
    if (act == TableAction::SelectAll) {
        if (!s->rowSelectable) {
            return;
        }
        bool changed = TablePrepareSelection(s);
        changed = s->selection.SelectAll(TableRowsOf(s)) || changed;
        s->mode = TableSelectionMode::Row;
        Notify(cx);
        TableNoteSelection(s, cx, changed);
        return;
    }
    if (act == TableAction::Cancel) {
        // action_cancel: Escape gives up the selection, and where there is
        // none Rust propagates it to whatever encloses the table.
        if (TableHasSelection(s)) {
            TableClearSelection(s, cx);
        }
        return;
    }
    if (s->rowCount < 1) {
        return;
    }
    bool cellMode = s->mode == TableSelectionMode::Cell;
    // Every cell-mode handler starts the same way: with no cell selected, the
    // first one is.
    bool noCell = cellMode && s->selectedCellRow < 0;
    if (noCell) {
        int col = act == TableAction::SelectLast
                      ? SelectableColumnFrom(s, s->colCount - 1, -1)
                      : SelectableColumnFrom(s, 0, 1);
        TableSelectCell(s, cx, 0, col, true);
        return;
    }
    int last = s->rowCount - 1;
    switch (act) {
        case TableAction::ExtendUp:
        case TableAction::ExtendDown:
        case TableAction::ExtendFirst:
        case TableAction::ExtendLast:
        case TableAction::ExtendPageUp:
        case TableAction::ExtendPageDown:
            if (!s->rowSelectable || s->mode != TableSelectionMode::Row) {
                break;
            }
            if (s->multiple) {
                TableSyncLead(s);
            }
            {
                int row = s->selectedRow < 0
                              ? 0
                              : TableExtendTarget(s, s->selectedRow, act);
                if (s->multiple) {
                    TableChangeRow(s, cx, row, true, TableRowGesture::Extend);
                } else {
                    TableSelectRow(s, cx, row, true);
                }
            }
            break;
        case TableAction::SelectPrev:
            if (s->multiple && !cellMode) {
                TableSyncLead(s);
            }
            if (cellMode) {
                TableSelectCell(s, cx, CellRowPrev(s), s->selectedCellCol,
                                true);
            } else {
                TableSelectRow(s, cx, RowPrev(s), true);
            }
            break;
        case TableAction::SelectNext:
            if (s->multiple && !cellMode) {
                TableSyncLead(s);
            }
            if (cellMode) {
                TableSelectCell(s, cx, CellRowNext(s), s->selectedCellCol,
                                true);
            } else {
                TableSelectRow(s, cx, RowNext(s), true);
            }
            break;
        case TableAction::SelectPrevColumn:
            if (cellMode) {
                TableSelectCell(
                    s, cx, s->selectedCellRow,
                    AdjacentSelectableColumn(s, s->selectedCellCol, -1), true);
            } else {
                TableSelectCol(s, cx,
                               AdjacentSelectableColumn(s, s->selectedCol, -1),
                               true);
            }
            break;
        case TableAction::SelectNextColumn:
            if (cellMode) {
                TableSelectCell(
                    s, cx, s->selectedCellRow,
                    AdjacentSelectableColumn(s, s->selectedCellCol, 1), true);
            } else {
                TableSelectCol(s, cx,
                               AdjacentSelectableColumn(s, s->selectedCol, 1),
                               true);
            }
            break;
        case TableAction::SelectFirst:
            // Cell mode stays on the current row. A selected row goes to the
            // first row, as in a list. Anything else is the first column.
            if (cellMode) {
                TableSelectCell(s, cx, s->selectedCellRow,
                                SelectableColumnFrom(s, 0, 1), true);
            } else if (s->mode == TableSelectionMode::Row && s->rowSelectable) {
                TableSelectRow(s, cx, 0, true);
            } else {
                TableSelectCol(s, cx, SelectableColumnFrom(s, 0, 1), true);
            }
            break;
        case TableAction::SelectLast:
            if (cellMode) {
                TableSelectCell(s, cx, s->selectedCellRow,
                                SelectableColumnFrom(s, s->colCount - 1, -1),
                                true);
            } else if (s->mode == TableSelectionMode::Row && s->rowSelectable) {
                TableSelectRow(s, cx, last, true);
            } else {
                TableSelectCol(
                    s, cx, SelectableColumnFrom(s, s->colCount - 1, -1), true);
            }
            break;
        case TableAction::SelectPageUp:
            if (cellMode) {
                int target = s->selectedCellRow - s->pageRows;
                if (target < 0) {
                    target = 0;
                }
                TableSelectCell(s, cx, target, s->selectedCellCol, true);
            } else {
                int cur = s->selectedRow < 0 ? 0 : s->selectedRow;
                int target = cur - s->pageRows;
                if (target < 0) {
                    target = 0;
                }
                TableSelectRow(s, cx, target, true);
            }
            break;
        case TableAction::SelectPageDown:
            if (cellMode) {
                TableSelectCell(
                    s, cx, ClampI(s->selectedCellRow + s->pageRows, 0, last),
                    s->selectedCellCol, true);
            } else {
                int cur = s->selectedRow < 0 ? 0 : s->selectedRow;
                TableSelectRow(s, cx, ClampI(cur + s->pageRows, 0, last), true);
            }
            break;
        default:
            break;
    }
}

// ─── dragging across cells ────────────────────────────────────────────────

// is_cell_drag_release: whether the click being handled is the end of a drag
// that selected cells.
static bool TableIsCellDragRelease(const TableState* s) {
    return s->cellDrag.active && s->cellDrag.hasMoved;
}

static void TableStopCellScroll(TableState* s, Ctx* cx) {
    s->cellDrag.scrollX = 0;
    s->cellDrag.scrollY = 0;
    if (s->cellDrag.timer) {
        WindowCancelTimer(cx->win, s->cellDrag.timer);
        s->cellDrag.timer = 0;
    }
}

static void TableEndCellDrag(TableState* s, Ctx* cx) {
    if (!s->cellDrag.active) {
        return;
    }
    TableStopCellScroll(s, cx);
    s->cellDrag = {};
    Notify(cx);
}

// is_drag_of_content: whether the press belongs to what is in the cell. An
// input takes the focus to select its text, and a draggable element is
// dragged itself.
static bool TableIsDragOfContent(const TableState* s, Ctx* cx) {
    return !FocusHandleIsFocused(cx->win, s->focus) || cx->win->activeDrag
                                                           .IsValid();
}

// drag_anchor: the cell that the drag selects from. False when the rows or
// columns that went away took it with them, or the selection was cleared: the
// drag selects nothing more then.
static bool TableDragAnchor(const TableState* s, int* row, int* col) {
    if (!s->cellDrag.active) {
        return false;
    }
    if (s->cellDrag.hasMoved) {
        // The table keeps the range within the rows and columns there are.
        return TableCellAnchor(s, row, col);
    }
    *row = s->cellDrag.anchorRow;
    *col = s->cellDrag.anchorCol;
    return *row < s->rowCount && TableColumnSelectable(s, *col);
}

// The scrollable rows on screen: the band under the head and the frozen rows.
static Bounds TableRowsViewport(const TableState* s) {
    float top =
        s->bodyBounds.y + s->headBandH + (float)s->FrozenRowCount() * s->rowH;
    float height = s->viewportH;
    // A table with no height of its own draws every row.
    if (height <= 0) {
        height = std::max(s->bodyBounds.Bottom() - top, 0.f);
    }
    return {s->bodyBounds.x, top, s->bodyBounds.w, height};
}

static float TableMaxScrollX(const TableState* s) {
    float start = TableColOrigin(s, s->fixedCols);
    float end = TableColOrigin(s, s->colCount - s->rightCols);
    return std::max(end - start + s->scrollTrailingWidth - s->bodyBounds.w,
                    0.f);
}

static float TableMaxScrollY(const TableState* s) {
    return s->viewportH > 0 ? std::max(s->contentH - s->viewportH, 0.f) : 0.f;
}

// cell_at: the cell that a drag from the anchor reaches with the pointer at
// `at`, the one there or the nearest one in view.
//
// Frozen rows and fixed columns are in reach once the cells next to them are
// scrolled all the way, so that a drag towards them scrolls first.
static bool TableCellAt(const TableState* s, Point at, int anchorRow,
                        int anchorCol, int* outRow, int* outCol) {
    if (s->rowCount <= 0 || s->colCount <= 0 || s->rowH <= 0) {
        return false;
    }
    auto rowAt = [s](float y) { return std::max((int)floorf(y / s->rowH), 0); };
    Bounds body = TableRowsViewport(s);
    int frozen = s->FrozenRowCount();
    float frozenTop = s->bodyBounds.y + s->headBandH;
    bool reachesFrozen = anchorRow < frozen || s->scrollY <= 0;
    int row = 0;
    if (frozen >= s->rowCount || (at.y < body.y && reachesFrozen)) {
        if (frozen <= 0) {
            return false;
        }
        row = std::min(rowAt(at.y - frozenTop), frozen - 1);
    } else {
        float y = std::max(std::min(at.y, body.Bottom() - 1), body.y);
        row =
            std::min(frozen + rowAt(y - body.y + s->scrollY), s->rowCount - 1);
    }

    int first = s->fixedCols;
    int end = s->colCount - s->rightCols;
    int anchorPlace = TableDisplayOfCol(s, anchorCol);
    const Bounds& view = s->bodyBounds;
    bool reachesLeft = anchorPlace < first || s->scrollX <= 0;
    bool reachesRight =
        anchorPlace >= end || s->scrollX + 0.5f >= TableMaxScrollX(s);
    // The columns there, and how far into them the pointer is.
    int from = first;
    int to = end;
    float x = 0;
    if (first > 0 && at.x < view.x && reachesLeft) {
        from = 0;
        to = first;
        x = at.x - (view.x - TableColOrigin(s, first));
    } else if (end < s->colCount && at.x >= view.Right() && reachesRight) {
        from = end;
        to = s->colCount;
        x = at.x - view.Right();
    } else {
        x = std::max(std::min(at.x, view.Right() - 1), view.x) - view.x +
            s->scrollX;
    }
    if (from >= to) {
        return false;
    }
    x += TableColOrigin(s, from);
    int place = from;
    while (place < to - 1 && TableColOrigin(s, place + 1) <= x) {
        place++;
    }
    int col = TableColAt(s, place);
    if (!TableColumnSelectable(s, col)) {
        // A column that opts out of selection leaves the range at the one
        // before it.
        int step = place < anchorPlace ? 1 : -1;
        col = SelectableColumnFrom(s, place + step, step);
        if (col < 0) {
            return false;
        }
    }
    *outRow = row;
    *outCol = col;
    return true;
}

// select_to_drag: selects the cells from the pressed one to the one at the
// pointer.
static void TableSelectToDrag(TableState* s, Ctx* cx) {
    int anchorRow = -1, anchorCol = -1, row = -1, col = -1;
    if (!TableDragAnchor(s, &anchorRow, &anchorCol) ||
        !TableCellAt(s, s->cellDrag.position, anchorRow, anchorCol, &row,
                     &col)) {
        return;
    }
    if (!s->cellDrag.hasMoved) {
        if (row == anchorRow && col == anchorCol) {
            return;
        }
        s->cellDrag.hasMoved = true;
        // Until here the drag may have selected text in the pressed cell.
        TextSelection::ClearForWindow(cx->win, cx->app);
    }
    int leadRow = -1, leadCol = -1, oldRow = -1, oldCol = -1;
    if (TableSelectedCell(s, &leadRow, &leadCol) &&
        TableCellAnchor(s, &oldRow, &oldCol) && leadRow == row &&
        leadCol == col && oldRow == anchorRow && oldCol == anchorCol) {
        return;
    }
    TableChangeCells(s, cx, anchorRow, anchorCol, row, col);
}

// scroll_with_drag: keeps scrolling while the pointer is at an edge of the
// scrollable cells or past it, faster the farther it is. At an edge, only once
// the drag has left the pressed row or column: along it, it stays where it is.
static void TableScrollWithDrag(TableState* s, Ctx* cx) {
    TableCellDrag& drag = s->cellDrag;
    drag.scrollX = 0;
    drag.scrollY = 0;
    int anchorRow = -1;
    int anchorCol = -1;
    if (TableDragAnchor(s, &anchorRow, &anchorCol)) {
        int leadRow = anchorRow;
        int leadCol = anchorCol;
        if (drag.hasMoved) {
            TableSelectedCell(s, &leadRow, &leadCol);
        }
        // AutoScroll measures along the y axis.
        auto delta = [](float at, float start, float end, bool hasLeft) {
            float out = 0;
            Bounds range = {0, start, 0, end - start};
            if (!AutoScrollComputeDelta(at, range, &out) ||
                (!hasLeft && at >= start && at <= end)) {
                return 0.f;
            }
            return out;
        };
        Point at = drag.position;
        const Bounds& cols = s->bodyBounds;
        Bounds rows = TableRowsViewport(s);
        int place = TableDisplayOfCol(s, anchorCol);
        // From a fixed cell, the other ones on its side are in reach as they
        // are.
        bool amongFixed =
            (at.x < cols.x && place < s->fixedCols) ||
            (at.x > cols.Right() && place >= s->colCount - s->rightCols);
        if (!amongFixed) {
            drag.scrollX =
                delta(at.x, cols.x, cols.Right(), anchorCol != leadCol);
        }
        if (!(at.y < rows.y && anchorRow < s->FrozenRowCount())) {
            drag.scrollY =
                delta(at.y, rows.y, rows.Bottom(), anchorRow != leadRow);
        }
    }
    if (drag.scrollX == 0 && drag.scrollY == 0) {
        TableStopCellScroll(s, cx);
    } else if (!drag.timer) {
        // The 16 ms task of Rust's AutoScroll.
        drag.timer = WindowSetInterval(
            cx->win, 16, ListenTo(s->self, &TableState::OnCellDragTick));
    }
}

// on_cell_drag_wheel: the wheel brings other cells to the pointer of a drag.
static void TableOnDragScrolled(TableState* s, Ctx* cx) {
    if (!s->cellDrag.active) {
        return;
    }
    if (TableIsDragOfContent(s, cx)) {
        TableEndCellDrag(s, cx);
    } else {
        TableSelectToDrag(s, cx);
    }
}

// scroll_drag: scrolls and selects the cells that come to the pointer.
void TableState::OnCellDragTick(TableState* self, Ctx* cx, const void*) {
    int row = -1;
    int col = -1;
    if (!TableDragAnchor(self, &row, &col)) {
        return;
    }
    float x = ClampF(self->scrollX + self->cellDrag.scrollX, 0,
                     TableMaxScrollX(self));
    float y = ClampF(self->scrollY + self->cellDrag.scrollY, 0,
                     TableMaxScrollY(self));
    if (x != self->scrollX || y != self->scrollY) {
        self->scrollX = x;
        self->scrollY = y;
        Notify(cx);
    }
    TableSelectToDrag(self, cx);
}

void TableState::OnCellDragMove(TableState* self, Ctx* cx,
                                const MouseMoveEvent* ev) {
    if (!self->cellDrag.active) {
        return;
    }
    if (!ev->Dragging() || ev->pressedButton != MouseButton::Left ||
        TableIsDragOfContent(self, cx)) {
        TableEndCellDrag(self, cx);
        return;
    }
    self->cellDrag.position = {ev->x, ev->y};
    TableSelectToDrag(self, cx);
    TableScrollWithDrag(self, cx);
}

void TableState::OnCellDragUp(TableState* self, Ctx* cx, const MouseUpEvent*) {
    if (!self->cellDrag.active) {
        return;
    }
    TableStopCellScroll(self, cx);
    // The click that the release may be still asks for the drag.
    WindowPost(cx->win, ListenTo(self->self, &TableState::OnCellDragEnd));
}

void TableState::OnCellDragEnd(TableState* self, Ctx* cx, const void*) {
    TableEndCellDrag(self, cx);
}

void TableState::OnRowClick(TableState* self, Ctx* cx, const ClickEvent* ev,
                            int64_t row) {
    // set_selected_row used to stop the event itself, so a cell's mouse-down
    // that selected its row kept the table from taking focus. The stop stays
    // on the two clicks that need it — the row, and the row header, which
    // shares this handler — so a header click still selects its row once.
    WindowStopPropagation(cx);
    // Cells selected within one row are a press and a release on the row.
    if (TableIsCellDragRelease(self)) {
        return;
    }
    Modifiers modifiers = ev ? ev->modifiers : Modifiers{};
    if (self->multiple) {
        TableClickRow(self, cx, (int)row, modifiers.Secondary(),
                      modifiers.shift);
    } else if (TableSelectsRowOnClick(self, modifiers)) {
        TableSelectRow(self, cx, (int)row, true);
    }
    if (ev->clickCount == 2) {
        TableEmit(self, cx, TableEventKind::DoubleClickedRow, (int)row, -1,
                  ColumnSort::Default);
    }
}

void TableState::OnCellClick(TableState* self, Ctx* cx, const ClickEvent* ev,
                             int64_t packed) {
    if (!self->cellSelectable) {
        return;
    }
    WindowStopPropagation(cx);
    if (TableIsCellDragRelease(self)) {
        return;
    }
    int row = TableCellRow(packed);
    int col = TableCellCol(packed);
    if (!TableColumnSelectable(self, col)) {
        return;
    }
    if (ev && ev->modifiers.shift && self->multiple &&
        TableSelectedCell(self, nullptr, nullptr)) {
        TableExtendCells(self, cx, row, col);
        return;
    }
    bool isDouble = ev->clickCount == 2;
    if (TableEscalatesToRow(self, row, col, isDouble,
                            ev ? ev->modifiers : Modifiers{})) {
        TableSelectRow(self, cx, row, true);
        return;
    }
    // A second click on the cell that is already selected: set_selected_cell
    // sees no change and says nothing, so the double click is emitted here
    // whether or not the selection moved.
    TableSelectCell(self, cx, row, col, true);
    if (isDouble) {
        TableEmit(self, cx, TableEventKind::DoubleClickedCell, row, col,
                  ColumnSort::Default);
    }
}

void TableState::OnRowMouseDown(TableState* self, Ctx* cx,
                                const MouseDownEvent* ev, int64_t row) {
    if (ev->button != MouseButton::Right) {
        return;
    }
    // on_row_right_click. The two right-click marks are exclusive, so this
    // clears the cell one.
    self->rightClickedRow = (int)row;
    self->rightClickedCellRow = -1;
    self->rightClickedCellCol = -1;
    TableEmit(self, cx, TableEventKind::RightClickedRow, (int)row, -1,
              ColumnSort::Default);
    Notify(cx);
}

void TableState::OnRightClickOutside(TableState* self, Ctx* cx,
                                     const MouseDownEvent*) {
    self->rightClickedRow = -1;
    self->rightClickedCellRow = -1;
    self->rightClickedCellCol = -1;
    TableEmit(self, cx, TableEventKind::RightClickedRow, -1, -1,
              ColumnSort::Default);
    Notify(cx);
}

void TableState::OnCellMouseDown(TableState* self, Ctx* cx,
                                 const MouseDownEvent* ev, int64_t packed) {
    if (!self->cellSelectable) {
        return;
    }
    if (ev->button == MouseButton::Left) {
        // Remember the press, for the case that the pointer drags on to
        // another cell. A press with Shift extends the range on release.
        int pressedRow = TableCellRow(packed);
        int pressedCol = TableCellCol(packed);
        if (!self->multiple || !TableColumnSelectable(self, pressedCol)) {
            return;
        }
        if (ev->modifiers.shift) {
            // The release extends the range of cells, so the press extends no
            // text.
            int anchorRow = -1;
            int anchorCol = -1;
            if (TableCellAnchor(self, &anchorRow, &anchorCol) &&
                (anchorRow != pressedRow || anchorCol != pressedCol)) {
                BaseSuppressTextSelection(cx->app);
            }
            return;
        }
        TableStopCellScroll(self, cx);
        self->cellDrag = {};
        self->cellDrag.active = true;
        self->cellDrag.anchorRow = pressedRow;
        self->cellDrag.anchorCol = pressedCol;
        self->cellDrag.position = {ev->x, ev->y};
        Notify(cx);
        return;
    }
    if (ev->button != MouseButton::Right) {
        return;
    }
    // on_cell_right_click stops the press here, so the row under the cell
    // does not also claim it.
    WindowStopPropagation(cx);
    int row = TableCellRow(packed);
    int col = TableCellCol(packed);
    self->rightClickedCellRow = row;
    self->rightClickedCellCol = col;
    self->rightClickedRow = -1;
    TableEmit(self, cx, TableEventKind::RightClickedCell, row, col,
              ColumnSort::Default);
    Notify(cx);
}

void TableState::OnHeadClick(TableState* self, Ctx* cx, const ClickEvent*,
                             int64_t col) {
    // on_col_head_click selects the column; the sort icon beside it is what
    // sorts, and it is its own hit box.
    TableSelectCol(self, cx, (int)col, true);
}

void TableState::OnSortClick(TableState* self, Ctx* cx, const ClickEvent* ev,
                             int64_t col) {
    TablePerformSort(self, cx, (int)col, ev && ev->modifiers.shift);
}

void TableState::OnSortKeyDown(TableState* self, Ctx* cx, const KeyEvent* ev,
                               int64_t col) {
    if (self->multiSort && ev->vk == KeyReturn && ev->shift && !ev->held) {
        TablePerformSort(self, cx, (int)col, true);
        const_cast<KeyEvent*>(ev)->propagate = false;
    }
}

void TableSeedColOrder(TableState* s, int colCount) {
    int n = colCount < 0 ? 0 : colCount;
    TableEnsureCols(s, n);
    if (s->colOrderSeeded && n == s->colCount) {
        return;
    }
    // The columns start in the order the caller declared them, and stay in
    // whatever order the drags leave them.
    for (int i = 0; i < n; i++) {
        s->colOrder[i] = i;
    }
    s->colOrderSeeded = true;
    s->colOriginsDirty = true;
}

int TableColAt(const TableState* s, int display) {
    if (display < 0 || display >= s->colCount || display >= len(s->colOrder)) {
        return display;
    }
    return s->colOrderSeeded ? s->colOrder[display] : display;
}

int TableDisplayOfCol(const TableState* s, int col) {
    for (int i = 0; i < s->colCount; i++) {
        if (TableColAt(s, i) == col) {
            return i;
        }
    }
    return -1;
}

bool TableMoveColumn(TableState* s, int from, int to) {
    TableEnsureCols(s, s->colCount);
    int n = s->colCount;
    if (from < 0 || from >= n || to < 0 || to > n) {
        return false;
    }
    // A column dropped into the gap either side of itself has not moved.
    if (to == from || to == from + 1) {
        return false;
    }
    TableSeedColOrder(s, s->colCount);
    int col = s->colOrder[from];
    for (int i = from; i < n - 1; i++) {
        s->colOrder[i] = s->colOrder[i + 1];
    }
    // The gap was worked out before the column came out, so a gap after it
    // has moved down one.
    int at = to > from ? to - 1 : to;
    for (int i = n - 1; i > at; i--) {
        s->colOrder[i] = s->colOrder[i - 1];
    }
    s->colOrder[at] = col;
    s->colOriginsDirty = true;
    return true;
}

// The columns between the left- and right-fixed ones, as display positions.
// Right-fixed columns are the trailing `rightCols`, and never more than what
// the left-fixed prefix leaves.
static void ScrollableSpan(const TableState* s, int* first, int* end) {
    int n = s->colCount;
    int left = s->fixedCols;
    if (left < 0) {
        left = 0;
    }
    if (left > n) {
        left = n;
    }
    int right = s->rightCols;
    if (right < 0) {
        right = 0;
    }
    if (right > n - left) {
        right = n - left;
    }
    *first = left;
    *end = n - right;
}

int TableDragGapAt(const Bounds* colBounds, int n, float x, int dragCol,
                   int fixedCount, int rightCount) {
    fixedCount = ClampI(fixedCount, 0, n);
    rightCount = ClampI(rightCount, 0, n - fixedCount);
    // A column can only be reordered within its own region: rendering pins
    // the leading and trailing columns by count, so a cross-region move
    // would change which columns are pinned without updating their `fixed`
    // flags. -1 left, 0 scrollable, 1 right.
    int dragSide = 0;
    if (dragCol < fixedCount) {
        dragSide = -1;
    } else if (rightCount > 0 && dragCol >= n - rightCount) {
        dragSide = 1;
    }
    int pointerSide = 0;
    if (fixedCount > 0 && x < colBounds[fixedCount - 1].Right()) {
        pointerSide = -1;
    } else if (rightCount > 0 && x >= colBounds[n - rightCount].x) {
        pointerSide = 1;
    }
    if (dragSide != pointerSide) {
        return -1;
    }
    // The candidates are the columns of that region alone. Columns scrolled
    // beneath a fixed region keep stale bounds, so a pointer over a fixed
    // region is resolved against those columns only.
    int first = fixedCount;
    int end = n - rightCount;
    if (pointerSide < 0) {
        first = 0;
        end = fixedCount;
    } else if (pointerSide > 0) {
        first = n - rightCount;
        end = n;
    }
    // The gap sits after the last column whose centre is left of `x`.
    int gap = first;
    for (int i = first; i < end; i++) {
        if (x < colBounds[i].x + colBounds[i].w * 0.5f) {
            break;
        }
        gap = i + 1;
    }
    if (gap == dragCol || gap == dragCol + 1) {
        return -1;
    }
    return gap;
}

// Both halves of update_visible_range_if_need. A one-item range is the
// virtual list measuring, and is skipped only when there is more than one
// item — a table of one row really is `0..1`. The end is clamped to the
// item count so stripe filler never shows up in it. A range wholly past
// the last item is stale and is left unwritten.
static bool VisibleSpanChanged(int* storedFirst, int* storedEnd, int first,
                               int end, int firstItem, int itemsEnd) {
    if (end < first) {
        end = first;
    }
    if ((end - first) <= 1 && itemsEnd - firstItem > 1) {
        return false;
    }
    end = ClampI(end, firstItem, itemsEnd);
    first = ClampI(first, firstItem, end);
    if (first == end && itemsEnd > firstItem) {
        return false;
    }
    if (*storedFirst == first && *storedEnd == end) {
        return false;
    }
    *storedFirst = first;
    *storedEnd = end;
    return true;
}

bool TableVisibleRowsChanged(TableState* s, int first, int end, int items) {
    return TableVisibleRowsChanged(s, first, end, 0, items);
}

bool TableVisibleRowsChanged(TableState* s, int first, int end, int firstItem,
                             int itemsEnd) {
    return VisibleSpanChanged(&s->visibleRange.rowFirst,
                              &s->visibleRange.rowEnd, first, end, firstItem,
                              itemsEnd);
}

bool TableVisibleColsChanged(TableState* s, int first, int end, int items) {
    return VisibleSpanChanged(&s->visibleRange.colFirst,
                              &s->visibleRange.colEnd, first, end, 0, items);
}

static void PrepareTableColOrigins(const TableState* s) {
    if (!s->colOriginsDirty && len(s->colOrigins) == s->colCount + 1) return;
    VecClear(s->colOrigins);
    VecReserve(s->colOrigins, s->colCount + 1);
    float x = 0;
    VecAppend(s->colOrigins, x);
    for (int d = 0; d < s->colCount; d++) {
        x += TableColWidth(s, TableColAt(s, d), 0);
        VecAppend(s->colOrigins, x);
    }
    s->colOriginsDirty = false;
}

float TableColOrigin(const TableState* s, int display) {
    PrepareTableColOrigins(s);
    return s->colOrigins[ClampI(display, 0, s->colCount)];
}

// First scrollable column ending strictly past the edge. The two edges use
// the same partition point as Rust's visible_scrollable_col_range.
static int FirstColEndingAfter(const float* origins, int first, int end,
                               float edge) {
    while (first < end) {
        int mid = first + (end - first) / 2;
        if (origins[mid + 1] <= edge) {
            first = mid + 1;
        } else {
            end = mid;
        }
    }
    return first;
}

void TableVisibleCols(const TableState* s, int* first, int* end,
                      float fallbackWidth) {
    int begin = 0, limit = 0;
    ScrollableSpan(s, &begin, &limit);
    float available = s->bodyBounds.w;
    // The first frame has no laid-out pane. The window width is enough to
    // paint the header without building every column.
    if (available <= 0) {
        available = fallbackWidth;
    }
    if (available <= 0 || begin == limit) {
        *first = *end = 0;
        return;
    }
    float left = TableColOrigin(s, begin) + s->scrollX;
    *first = FirstColEndingAfter(s->colOrigins.els, begin, limit, left) - begin;
    int past =
        FirstColEndingAfter(s->colOrigins.els, begin, limit, left + available);
    // Include the partly visible column and one trailing column of overdraw.
    *end = past + std::min(limit - past, 2) - begin;
}

// A gap this small is layout rounding, not a row.
static const float kFillGapEpsilon = 0.01f;

TableFill TableStripeFill(int itemCount, float itemHeight,
                          float viewportBottom) {
    float gap = viewportBottom - itemHeight * (float)itemCount;
    TableFill fill;
    // A NaN measurement is no gap either.
    if (itemCount <= 0 || !(itemHeight > 0) || !(gap > kFillGapEpsilon)) {
        return fill;
    }
    fill.rows = (int)ceilf(gap / itemHeight);
    fill.ruleUnderLast = true;
    return fill;
}

bool TableShouldLoadMore(const TableState* s, int visibleEnd) {
    if (!s->hasMore || s->loading) {
        return false;
    }
    return s->rowCount - visibleEnd <= s->loadMoreThreshold;
}

TableState* TableState::FrozenRows(int count) {
    frozenRows = std::max(count, 0);
    return this;
}

void TableState::SetFrozenRows(Ctx* cx, int count) {
    int requested = std::max(count, 0);
    if (frozenRows != requested) {
        FrozenRows(requested);
        Notify(cx);
    }
}

int TableState::FrozenRowCountFor(float bodyHeight) const {
    if (frozenRows <= 0 || rowCount <= 0 || bodyHeight <= 0 || rowH <= 0) {
        return 0;
    }
    float capacity = floorf(bodyHeight / rowH);
    // Keep room for a scrollable row when not all data rows fit.
    int available =
        capacity >= rowCount ? rowCount : std::max(0, (int)capacity - 1);
    return std::min(frozenRows, available);
}

int TableState::FrozenRowCount() const {
    return FrozenRowCountFor(frozenBodyHeight);
}

void TableScrollToRow(TableState* s, int row, ScrollStrategy strategy) {
    if (row < 0) return;
    if (s->frozenRows > 0 && s->frozenBodyHeight < 0) {
        s->pendingScrollRow = row;
        s->pendingRowScrollStrategy = strategy;
        return;
    }
    s->pendingScrollRow = -1;
    int frozen = s->FrozenRowCount();
    // The requested prefix can change in the same update as the reveal.
    float viewport = s->frozenBodyHeight >= 0
                         ? s->frozenBodyHeight - (float)frozen * s->rowH
                         : s->viewportH;
    if (viewport <= 0 || row < frozen) {
        return;
    }
    s->scrollY =
        VirtualListScrollToRow(s->rowCount - frozen, s->rowH, row - frozen,
                               s->scrollY, viewport, strategy);
}

void TableScrollToCol(TableState* s, int col, ScrollStrategy strategy) {
    if (col < 0) return;
    int d = TableDisplayOfCol(s, col);
    int first = 0, end = 0;
    ScrollableSpan(s, &first, &end);
    // Both fixed ranges are already visible. A new request to either also
    // supersedes any scroll waiting for the first layout.
    bool scrollable = d >= first && d < end;
    if (s->bodyBounds.w <= 0 && (s->colCount == 0 || scrollable)) {
        s->pendingScrollCol = col;
        s->pendingScrollStrategy = strategy;
        return;
    }
    s->pendingScrollCol = -1;
    if (!scrollable) return;
    float base = TableColOrigin(s, first);
    float left = TableColOrigin(s, d);
    float width = TableColOrigin(s, d + 1) - left;
    s->scrollX =
        VirtualListScrollTo(left - base, width, s->scrollX, s->bodyBounds.w,
                            TableColOrigin(s, end) - base, strategy);
}

void TableRefreshCols(TableState* s) {
    // A zero width is a column that has not been seeded, which is what makes
    // the next build take the caller's declaration again.
    for (int i = 0; i < len(s->colWidth); i++) {
        s->colWidth[i] = 0;
    }
    s->colOrderSeeded = false;
    s->colOriginsDirty = true;
    s->resizingCol = -1;
    s->draggingCol = -1;
    s->dropGap = -1;
}

void TableRefresh(TableState* s, Ctx* cx) {
    if (!s) {
        return;
    }
    TableRefreshCols(s);
    TableRowsChanged(s, cx);
    if (cx) {
        Notify(cx);
    }
}

void TableState::OnResizeDrag(TableState* self, Ctx* cx,
                              const DragMoveEvent* ev) {
    // `match e.drag(cx) { ResizeColumn(..) }`: a drag carrying anything else
    // is not this handler's.
    if (!base::StrEq(ev->drag.kind, kTableResizeDrag)) {
        return;
    }
    int col = ev->drag.ix;
    if (col < 0 || col >= self->colCount) {
        return;
    }
    // The double-click's second press also starts this drag. Leave the
    // fitted width where fit_col put it until a later single press.
    if (self->fittedCol == col) {
        return;
    }
    TableEnsureCols(self, col + 1);
    // The width at the press, plus how far the pointer has moved. The
    // painted left edge moves when the table scrolls as the columns narrow.
    if (!self->hasResizeOrigin || col >= len(self->colWidth)) {
        return;
    }
    self->resizingCol = col;
    TableResizeCol(self, cx, col,
                   self->resizeOriginW + (ev->event.x - self->resizeOriginX));
}

void TableState::OnResizeMouseDown(TableState* self, Ctx* cx,
                                   const MouseDownEvent* ev, int64_t col) {
    if (!ev || ev->button != MouseButton::Left) {
        return;
    }
    int ix = (int)col;
    if (ix >= 0 && ix < self->colCount) {
        TableEnsureCols(self, ix + 1);
        self->resizeOriginX = ev->x;
        self->resizeOriginW = ix < len(self->colWidth) ? self->colWidth[ix] : 0;
        self->hasResizeOrigin = true;
    }
    if (ev->clickCount == 1) {
        self->fittedCol = -1;
    } else if (ev->clickCount == 2 && TableFitCol(self, cx, ix)) {
        self->fittedCol = ix;
    }
}

void TableState::OnResizeEnd(TableState* self, Ctx* cx, const MouseUpEvent*) {
    self->hasResizeOrigin = false;
    if (self->resizingCol < 0) {
        return;
    }
    self->resizingCol = -1;
    TableEvent ev = {TableEventKind::ColumnWidthsChanged,
                     -1,
                     -1,
                     ColumnSort::Default,
                     self->colWidth.els,
                     self->colCount};
    if (self->onEvent.IsValid()) {
        ListenerCall(cx->app, cx->win, self->onEvent, &ev);
    }
    Notify(cx);
}

void TableMoveColumnEvent(TableState* s, Ctx* cx, int from, int to) {
    if (!TableMoveColumn(s, from, to)) {
        return;
    }
    TableEvent ev = {TableEventKind::MoveColumn, -1, from};
    ev.row = to;
    if (s->onEvent.IsValid()) {
        ListenerCall(cx->app, cx->win, s->onEvent, &ev);
    }
    if (s->delegateMoveColumn) {
        s->delegateMoveColumn(cx, s->delegateData, from, to);
    }
    Notify(cx);
}

void TableState::OnColDragMove(TableState* self, Ctx* cx,
                               const DragMoveEvent* ev) {
    if (!base::StrEq(ev->drag.kind, kTableColDrag) || !self->colMovable) {
        return;
    }
    TableEnsureCols(self, self->colCount);
    int n = self->colCount;
    int gap = TableDragGapAt(self->colBounds.els, n, ev->event.x, ev->drag.ix,
                             self->fixedCols, self->rightCols);
    if (self->draggingCol == ev->drag.ix && self->dropGap == gap) {
        return;
    }
    self->draggingCol = ev->drag.ix;
    self->dropGap = gap;
    Notify(cx);
}

void TableState::OnColDrop(TableState* self, Ctx* cx, const DropEvent* ev) {
    if (!base::StrEq(ev->drag.kind, kTableColDrag) || !self->colMovable) {
        return;
    }
    TableEnsureCols(self, self->colCount);
    int n = self->colCount;
    int gap = TableDragGapAt(self->colBounds.els, n, ev->x, ev->drag.ix,
                             self->fixedCols, self->rightCols);
    self->draggingCol = -1;
    self->dropGap = -1;
    if (gap >= 0) {
        TableMoveColumnEvent(self, cx, ev->drag.ix, gap);
    } else {
        Notify(cx);
    }
}

void TableState::OnColDragEnd(TableState* self, Ctx* cx, const MouseUpEvent*) {
    if (self->draggingCol < 0) {
        return;
    }
    self->draggingCol = -1;
    self->dropGap = -1;
    Notify(cx);
}

void TableState::OnBounceWheel(TableState* self, Ctx* cx,
                               const ScrollWheelEvent* ev) {
    if (!self || !ev) return;
    if (!self->overscroll) {
        self->overscroll = new ScrollOverscroll();
        self->overscroll->SetMotion(ScrollBounceMotion::Default());
    }
    Listener onScroll = {};
    if (self->self.IsValid()) {
        onScroll = ListenTo(self->self, &TableState::OnScroll);
    }
    ScrollBounceOwnedWheel(self->overscroll, &self->bounceLock,
                           PositiveScrollHandle(&self->bounce), self->bounceOn,
                           ev, cx, onScroll);
    TableOnDragScrolled(self, cx);
}

void TableState::OnScroll(TableState* self, Ctx* cx, const ScrollEvent* ev) {
    self->scrollY = ev->offsetY;
    TableOnDragScrolled(self, cx);
    Notify(cx);
}

void TableState::OnScrollXY(TableState* self, Ctx* cx, const ScrollEvent* ev) {
    self->scrollY = ev->offsetY;
    self->scrollX = ev->offsetX;
    TableOnDragScrolled(self, cx);
    Notify(cx);
}

void TableState::OnScrollX(TableState* self, Ctx* cx, const ScrollEvent* ev) {
    self->scrollX = ev->offsetX;
    TableOnDragScrolled(self, cx);
    Notify(cx);
}

void TableOnAction(TableState* self, Ctx* cx, const ActionEvent* ev) {
    if (!self) {
        return;
    }
    if (ev->action == input::Copy()) {
        if (!TableCopy(self, cx)) {
            const_cast<ActionEvent*>(ev)->propagate = true;
        }
        return;
    }
    TableAction act = TableActionOf(ev->action);
    bool cells = self->multiple && TableSelectedCell(self, nullptr, nullptr);
    bool toSide =
        act == TableAction::ExtendLeft || act == TableAction::ExtendRight;
    if (act == TableAction::None || (toSide && !cells) ||
        (act == TableAction::SelectAll && !self->rowSelectable && !cells)) {
        const_cast<ActionEvent*>(ev)->propagate = true;
        return;
    }
    TablePerform(self, cx, act);
}

void TableBindKeys(Ctx* cx, El* root, Entity<TableState> state) {
    if (!cx || !root || !state.IsValid()) {
        return;
    }
    TableInitKeys();
    Listener onAction = ListenTo(state, &TableOnAction);
    root->KeyContext(TableContext())
        ->OnAction(action::Cancel(), onAction)
        ->OnAction(action::SelectUp(), onAction)
        ->OnAction(action::SelectDown(), onAction)
        ->OnAction(action::SelectPrevColumn(), onAction)
        ->OnAction(action::SelectNextColumn(), onAction)
        ->OnAction(action::SelectFirst(), onAction)
        ->OnAction(action::SelectLast(), onAction)
        ->OnAction(action::SelectPageUp(), onAction)
        ->OnAction(action::SelectPageDown(), onAction)
        ->OnAction(action::ExtendSelectionUp(), onAction)
        ->OnAction(action::ExtendSelectionDown(), onAction)
        ->OnAction(action::ExtendSelectionLeft(), onAction)
        ->OnAction(action::ExtendSelectionRight(), onAction)
        ->OnAction(action::ExtendSelectionToFirst(), onAction)
        ->OnAction(action::ExtendSelectionToLast(), onAction)
        ->OnAction(action::ExtendSelectionPageUp(), onAction)
        ->OnAction(action::ExtendSelectionPageDown(), onAction)
        ->OnAction(input::SelectAll(), onAction)
        ->OnAction(input::Copy(), onAction);
}

} // namespace gpui
