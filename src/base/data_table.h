#ifndef GPUI_BASE_DATA_TABLE_H_
#define GPUI_BASE_DATA_TABLE_H_
/* Unstyled data table — crates/ui/src/table/state.rs + table/data_table.rs */

#include "gpui/gpui.h"
#include "base/scroll_bounce.h"
#include "base/selection.h"
#include "base/virtual_list.h"

namespace gpui {

// SelectionMode: what the last selection picked out.
enum class TableSelectionMode : uint8_t {
    None,
    Row,
    Column,
    Cell
};

// ColumnSort. A column with no sort of its own is Default, which is also the
// state the cycle passes back through.
enum class ColumnSort : uint8_t {
    Default,
    Ascending,
    Descending
};

// One delegate-owned ordering instruction. Keys are borrowed for the
// duration of the performMultiSort callback, highest priority first.
struct TableSortKey {
    Str key = {};
    ColumnSort sort = ColumnSort::Default;
};

// What a keystroke asks a table to do. data_table.rs binds escape, the four
// arrows, home, end, pageup and pagedown in the table's key context.
enum class TableAction : uint8_t {
    None,
    SelectPrev,
    SelectNext,
    SelectPrevColumn,
    SelectNextColumn,
    SelectFirst,
    SelectLast,
    SelectPageUp,
    SelectPageDown,
    Cancel,
    ExtendUp,
    ExtendDown,
    ExtendLeft,
    ExtendRight,
    ExtendFirst,
    ExtendLast,
    ExtendPageUp,
    ExtendPageDown,
    SelectAll
};

// data_table.rs::init leaves Tab and Shift+Tab to the window's focus order.
void TableInitKeys();
Str TableContext();
TableAction TableActionOf(uint32_t id);

// TableEvent, what the table tells whoever is listening.
enum class TableEventKind : uint8_t {
    SelectRow,
    SelectCol,
    SelectCell,
    DoubleClickedRow,
    DoubleClickedCell,
    // RightClickedRow(Option<usize>) / RightClickedCell(usize, usize): what a
    // context menu hangs off. The row one carries -1 for Rust's None, which
    // is what a keyboard selection sends to say the right-clicked row is no
    // longer the one under the pointer.
    RightClickedRow,
    RightClickedCell,
    Sort,
    ColumnWidthsChanged,
    // MoveColumn(from, to): a column head was dragged into another place.
    MoveColumn,
    Cancel
};

struct TableEvent {
    TableEventKind kind = TableEventKind::SelectRow;
    int row = -1;
    int col = -1;
    // What the column was sorted into, for a Sort.
    ColumnSort sort = ColumnSort::Default;
    // ColumnWidthsChanged(Vec<Pixels>): every column's width, once a drag
    // that changed one of them has ended, or a fit changed one. The array
    // is the table's own, so a listener reads it and does not keep it.
    const float* widths = nullptr;
    int nWidths = 0;
};

// The name a column-resize drag goes by, which is the `ResizeColumn` payload
// type in Rust.
extern const Str kTableResizeDrag;

// What a press on a column head picks up, which is the `DragColumn` payload
// in Rust.
extern const Str kTableColDrag;

// HANDLE_PADDING: grab room on each side of a resize handle's hairline, so
// the divider can be caught without pixel-hunting. Both halves of the band
// are this wide, so widening the grab area stays symmetric about the
// boundary. `resizable`'s handle pads a hairline the same way, and by the
// same amount.
const float kTableResizeHandlePadding = 4;

// TableVisibleRange: which rows and which columns the table last built, as
// two half-open ranges. Rust keeps the pair on the state and hands each half
// to the delegate when it moves.
struct TableVisibleRange {
    int rowFirst = 0;
    int rowEnd = 0;
    int colFirst = 0;
    int colEnd = 0;
};

// What fit_col reads off a column besides its width: whether the edge can
// move, and the padding added to the content width the delegate reports.
// Rust keeps both on the column group.
struct TableColEdge {
    uint8_t resizable = 1;
    uint8_t hasPaddings = 0;
    uint8_t selectable = 1;
    // Whether the column fills the width the other columns leave. Starts as
    // the delegate's fill_column, and ends when the column is resized.
    uint8_t fill = 0;
    float padL = 0;
    float padR = 0;
};

// CellDrag: a press on a cell, and the drag it becomes.
struct TableCellDrag {
    bool active = false;
    // The pressed cell, where the range starts.
    int anchorRow = -1;
    int anchorCol = -1;
    Point position = {};
    // Whether the pointer went to another cell. The release is then no click.
    bool hasMoved = false;
    // How far each tick of the timer scrolls, 0 for an axis that stands.
    float scrollX = 0;
    float scrollY = 0;
    int timer = 0;
};

// What a table is between frames: the selection, what is sorted by what, and
// the flags that say which of those a user is allowed to move. The rows and
// columns themselves stay with the delegate, which is the caller here.
struct TableState {
    int rowCount = 0;
    int colCount = 0;
    TableSelectionMode mode = TableSelectionMode::None;
    int selectedRow = -1;
    // The key of `selectedRow` in single selection, to find the row again
    // after the rows change. Owned while hasSelectedRowKey.
    SelectionKey selectedRowKey = {};
    bool hasSelectedRowKey = false;
    int selectedCol = -1;
    // The selected cell; with `multiple` the lead of the range.
    int selectedCellRow = -1;
    int selectedCellCol = -1;
    // The cell opposite the selected one in the range, where the range
    // started. -1 is the selected cell itself.
    int cellAnchorRow = -1;
    int cellAnchorCol = -1;
    // The press on a cell that selects a range when it is dragged.
    TableCellDrag cellDrag = {};
    // right_clicked_row: the row under a secondary press, cleared by the next
    // selection.
    int rightClickedRow = -1;
    // right_clicked_cell. The two are exclusive: the cell one clears the row
    // and the row one clears the cell. Selecting a cell clears the cell
    // mark, and a press outside the table clears whichever mark is set.
    int rightClickedCellRow = -1;
    int rightClickedCellCol = -1;
    // The row ShowContextMenu asked for, while its menu is open;
    // rightClickedRow would leave its highlight behind a keyboard menu.
    int rowMenuRow = -1;
    bool rowSelectable = true;
    bool colSelectable = true;
    // select_on_modifier_click: a row click with the secondary modifier or
    // Shift still selects the row. An app that keeps its own multi-row
    // selection turns this off so that click is left alone.
    bool selectOnModifierClick = true;
    // multiple: more than one selected row, and with cellSelectable a range of
    // cells. Columns stay single. While a cell is selected, Shift with a
    // click, the arrow, Home, End and Page keys selects cells, and so does
    // secondary-A. A drag selects the cells it covers.
    // Off does no selection-model work.
    bool multiple = false;
    bool cellSelectable = false;
    // row_header: whether the table has a column of its own for picking rows.
    // Without one, clicking an already-selected cell takes the whole row.
    // Only drawn where the table is cell-selectable; on by default, as Rust's
    // is.
    bool rowHeader = true;
    // loop_selection: whether the ends of the table wrap.
    bool loopSelection = false;
    bool sortable = true;
    // Which column carries the sort, and which way. Rust hangs the sort off
    // each column and resets the others; one pair says the same thing, since
    // only one column is ever sorted.
    int sortCol = -1;
    ColumnSort sort = ColumnSort::Default;
    // An enabled multi-sort can have no active keys. The current definitions
    // are indexed by logical column; active keys survive display reorders.
    bool multiSort = false;
    bool multiSortSeeded = false;
    Vec<Str> sortableKeys;
    Vec<TableSortKey> sortColumns;
    // Enables Shift+click and Shift+Enter to extend sort priority.
    TableState* MultiSort(bool enabled);
    TableState* Multiple(bool enabled);
    // How far PageUp and PageDown move.
    int pageRows = 10;
    // col_resizable: whether a column edge can be dragged at all. Whether a
    // particular one can is the column's own business, and shows up as the
    // table putting a handle on it or not — which is also how Rust's
    // render_resize_handle reads it.
    bool colResizable = true;
    // ColGroup::width, seeded from what the caller declared for a column and
    // the table's own from then on. A zero is a column that has not been
    // seeded yet.
    Vec<float> colWidth;
    // Prefix sums in display order, with an extra end boundary.
    mutable Vec<float> colOrigins;
    mutable bool colOriginsDirty = true;
    // Column::min_width / max_width, one pair per logical column. The scalar
    // pair remains the fallback for unseeded/base-only tables.
    Vec<float> colMinWidths;
    Vec<float> colMaxWidths;
    float colMinWidth = 20;
    float colMaxWidth = 0;
    // resizing_col: which edge is being dragged right now, and the flag that
    // decides whether a release has anything to report.
    int resizingCol = -1;
    // Where the press on a resize handle was, and the column's width then.
    // A drag adds the pointer's movement to that width, so a scroll that
    // moves the painted edge does not change the column.
    bool hasResizeOrigin = false;
    float resizeOriginX = 0;
    float resizeOriginW = 0;
    // fitted_col. A double-click that just fitted this column ignores
    // resize drags until the next single press, so the second press of
    // that click cannot pull the fitted edge back under the pointer.
    // -1 is none.
    int fittedCol = -1;
    // The padding fit_col adds when a column has none of its own. The
    // themed table writes the size's cell padding here as it builds.
    Edges cellPadding = Edges::New(8, 8, 4, 4);
    // Per-column resize flag, padding and selectability. Grown with the other
    // column arrays. A column that has not been written answers as not
    // resizable, which is what a missing col group does.
    Vec<TableColEdge> colFit;
    // col_groups, as the order the columns are shown in: `colOrder[i]` is the
    // caller's column at display position i. Rust reorders the col_groups
    // vector itself; the columns are the caller's array here, so the order is
    // the table's own list of indices into it.
    Vec<int> colOrder;
    bool colOrderSeeded = false;
    // col_movable, and the drag in flight: which column was picked up and
    // which gap it would drop into, or -1 for neither.
    bool colMovable = true;
    int draggingCol = -1;
    int dropGap = -1;
    // Where each head was last painted, which is what a drop position is
    // worked out against — Rust reads the same bounds off its col_groups.
    Vec<Bounds> colBounds;
    // One box per group-header segment. A group that crosses a pinned
    // column is clipped once in each section, in header-row order.
    Vec<Bounds> groupClipBounds;

    // Freeze up to this many leading rows below the header.
    int frozenRows = 0;
    float frozenBodyHeight = -1;
    int pendingScrollRow = -1;
    ScrollStrategy pendingRowScrollStrategy = ScrollStrategy::Top;
    TableState* FrozenRows(int count);
    void SetFrozenRows(Ctx* cx, int count);
    int FrozenRowCount() const;
    int FrozenRowCountFor(float bodyHeight) const;

    // The rows have one height. The vertical offset and viewport are
    // relative to the scrollable band, after the leading frozen rows.
    float rowH = 32;
    float scrollY = 0;
    float viewportH = 0;
    // The scrollable rows' extent. The headers and frozen rows stay outside
    // the bounce stretch.
    float contentH = 0;
    // The builder's override, resolved each frame. Off still claims the wheel.
    bool bounceOn = false;
    PositiveScroll bounce = {};
    ScrollOverscroll* overscroll = nullptr;
    OngoingScroll bounceLock = {};
    // How far the un-fixed columns are slid to the left, and the width they
    // were last laid out in. A table wide enough to need it scrolls sideways
    // under a head that goes with it.
    float scrollX = 0;
    float viewportW = 0;
    // How many columns are pinned to each side right now, which the themed
    // table works out from the columns and writes here as it builds. They
    // have to be on the state because a scroll is a click, and a click has
    // no columns to count. Left-fixed columns are the leading ones and
    // right-fixed columns the trailing ones; what scrolls is everything
    // between them. Rust's scrollable_cols().
    int fixedCols = 0;
    int rightCols = 0;
    // col_fixed: whether the columns that asked to be pinned actually are.
    // Rust keeps the flag on the state rather than the column so one toggle
    // releases all of them at once.
    bool colFixed = true;
    // The laid-out scrolling viewport, shared by the header and body.
    Bounds bodyBounds = {};
    // header_band_height: the head and the group rows over it. The rows start
    // that far down in bodyBounds.
    float headBandH = 0;
    float scrollTrailingWidth = 0;
    int pendingScrollCol = -1;
    ScrollStrategy pendingScrollStrategy = ScrollStrategy::Top;
    // visible_range: what was last built, and what the delegate was last
    // told about.
    TableVisibleRange visibleRange = {};
    // delegate.loading() / has_more() / load_more_threshold().
    bool loading = false;
    bool hasMore = false;
    int loadMoreThreshold = 20;
    Listener onEvent = {};
    // SelectionChange, only when `multiple` is on and the model reports a
    // change. TableEvent stays as it is.
    Listener onSelectionChange = {};
    SelectionModel selection;
    int selectionRowCount = -1;
    // TableDelegate::row_key. Null identifies a row by its index. A single
    // selection reads the key of its row once, when it selects it, and scans
    // the rows for that key after TableRowsChanged.
    bool (*rowKey)(void* data, int row, SelectionKey* out) = nullptr;
    void* rowKeyData = nullptr;
    // cx.emit needs to know who is emitting, and Rust's Context<Self> does.
    // The element stamps this as it builds, so a state can send an event to
    // its subscribers without the caller carrying its handle around.
    Entity<TableState> self = {};
    // The table's own focus handle — `self.state.focus_handle(cx)`, which
    // data_table.rs tracks on the element that declares the key context. Asked
    // for once and kept, because the state is what outlives the frame the
    // element is built in; the port derived it from the caller's id instead.
    FocusHandle focus = {};

    ~TableState() {
        StrVecFree(&sortableKeys);
        for (auto& entry : sortColumns) StrFree(entry.key);
        VecReset(sortColumns);
        VecReset(colWidth);
        VecReset(colOrigins);
        VecReset(colMinWidths);
        VecReset(colMaxWidths);
        VecReset(colOrder);
        VecReset(colBounds);
        VecReset(groupClipBounds);
        VecReset(colFit);
        SelectionKeyFree(&selectedRowKey);
        delete overscroll;
    }
    Listener onLoadMore = {};
    // UI TableDelegate hooks stored in base-shaped signatures so retained
    // interaction state can call them after the frame builder is gone.
    void* delegateData = nullptr;
    // cell_text: the text a copy and an export read. Null answers nothing.
    Str (*cellText)(Ctx* cx, void* data, int row, int col) = nullptr;
    void (*delegateSort)(Ctx* cx, void* data, int col,
                         ColumnSort sort) = nullptr;
    void (*delegateMultiSort)(Ctx* cx, void* data, const TableSortKey* columns,
                              int count) = nullptr;
    void (*delegateMoveColumn)(Ctx* cx, void* data, int from, int to) = nullptr;
    void (*delegateLoadMore)(Ctx* cx, void* data) = nullptr;
    // TableDelegate::fit_column. Null is the trait's default, which
    // leaves the column alone. Writes the content width and returns
    // true when the column should fit.
    bool (*delegateFitColumn)(Ctx* cx, void* data, int col,
                              float* width) = nullptr;

    static void OnRowClick(TableState* self, Ctx* cx, const ClickEvent* ev,
                           int64_t row);
    // A click on one cell, when the table is cell-selectable: `packed` is the
    // row and the column together, the way every listener that carries two
    // numbers does here. A second click on the same cell is
    // `DoubleClickedCell`, which `state.rs` emits beside the row's.
    static void OnCellClick(TableState* self, Ctx* cx, const ClickEvent* ev,
                            int64_t packed);
    static void OnRowMouseDown(TableState* self, Ctx* cx,
                               const MouseDownEvent* ev, int64_t row);
    // on_cell_right_click, when the table is cell-selectable. It stops the
    // press, so the row under it does not also mark itself.
    static void OnCellMouseDown(TableState* self, Ctx* cx,
                                const MouseDownEvent* ev, int64_t packed);
    // Follow a drag that selects cells, also outside the table.
    static void OnCellDragMove(TableState* self, Ctx* cx,
                               const MouseMoveEvent* ev);
    static void OnCellDragUp(TableState* self, Ctx* cx, const MouseUpEvent* ev);
    static void OnCellDragEnd(TableState* self, Ctx* cx, const void*);
    static void OnCellDragTick(TableState* self, Ctx* cx, const void*);
    // on_mouse_down_out while a row or a cell is right-clicked: the same
    // clear as on_row_right_click(None).
    static void OnRightClickOutside(TableState* self, Ctx* cx,
                                    const MouseDownEvent* ev);
    static void OnHeadClick(TableState* self, Ctx* cx, const ClickEvent* ev,
                            int64_t col);
    static void OnSortClick(TableState* self, Ctx* cx, const ClickEvent* ev,
                            int64_t col);
    static void OnSortKeyDown(TableState* self, Ctx* cx, const KeyEvent* ev,
                              int64_t col);
    // Which column the drag moves is the payload's, the way Rust reads it out
    // of the ResizeColumn it matched on.
    static void OnResizeDrag(TableState* self, Ctx* cx,
                             const DragMoveEvent* ev);
    static void OnResizeMouseDown(TableState* self, Ctx* cx,
                                  const MouseDownEvent* ev, int64_t col);
    static void OnResizeEnd(TableState* self, Ctx* cx, const MouseUpEvent* ev);
    static void OnColDragMove(TableState* self, Ctx* cx,
                              const DragMoveEvent* ev);
    static void OnColDrop(TableState* self, Ctx* cx, const DropEvent* ev);
    static void OnColDragEnd(TableState* self, Ctx* cx, const MouseUpEvent* ev);
    static void OnScroll(TableState* self, Ctx* cx, const ScrollEvent* ev);
    static void OnBounceWheel(TableState* self, Ctx* cx,
                              const ScrollWheelEvent* ev);
    // The scrolling pane moves both ways; the pinned one only moves down, so
    // it keeps the plain handler and never writes the sideways offset back.
    static void OnScrollXY(TableState* self, Ctx* cx, const ScrollEvent* ev);
    static void OnScrollX(TableState* self, Ctx* cx, const ScrollEvent* ev);
};

// The order the columns are shown in. `TableColAt(s, i)` is the caller's
// column at display position i, which is what every render and every hit test
// goes through.
void TableSeedColOrder(TableState* s, int colCount);
int TableColAt(const TableState* s, int display);
// Where the caller's column `col` is being shown, or -1.
int TableDisplayOfCol(const TableState* s, int col);
// move_column: take the column at `from` out and put it back at `to`, where
// `to` is a display position. Answers false when there was nothing to move.
bool TableMoveColumn(TableState* s, int from, int to);
void TableMoveColumnEvent(TableState* s, Ctx* cx, int from, int to);
// drag_gap_at: the gap a head dropped at `x` would go into — the one after
// the last column whose centre is left of `x` — or -1 when dropping there
// would put the column back where it already is. A column can only be
// reordered within its own region: rendering pins the leading `fixedCount`
// columns and the trailing `rightCount` columns, so a cross-region move
// would change which columns are pinned without updating their `fixed`
// flags. The pointer is in the left region when it is left of the last
// left-fixed column's right edge, and in the right region when it is at or
// past the first right-fixed column's left edge.
int TableDragGapAt(const Bounds* colBounds, int n, float x, int dragCol,
                   int fixedCount = 0, int rightCount = 0);
// The three per-column arrays grown to hold `n` columns. Rust's col_groups is
// one Vec of structs; these are three, since a column's width, its place in
// the order and where its head was painted are written at different moments.
void TableEnsureCols(TableState* s, int n);

// table_cell_id: the logical row and column each occupy 32 bits. Table
// indices are int, so a valid pair fits both a named element ID and the
// int64_t argument carried by a cell's listeners on every target.
inline uint64_t TableCellPack(uint32_t row, uint32_t col) {
    return ((uint64_t)row << 32) | col;
}
inline int TableCellRow(uint64_t packed) {
    return (int)(packed >> 32);
}
inline int TableCellCol(uint64_t packed) {
    return (int)(uint32_t)packed;
}
// update_visible_range_if_need, one axis at a time: the range is written
// down and true comes back when it moved, which is when the delegate wants
// telling. A range of one is skipped when there is more than one item —
// the virtual list measures with a single item. The end never passes
// `items`. An empty range while items remain is stale and is not written.
// `0..0` with no items is a real report.
bool TableVisibleRowsChanged(TableState* s, int first, int end, int items);
bool TableVisibleRowsChanged(TableState* s, int first, int end, int firstItem,
                             int itemsEnd);
bool TableVisibleColsChanged(TableState* s, int first, int end, int items);
// The column window shared by every body row, relative to the scrolling pane.
// The end includes one trailing column of overdraw when available. Before the
// table has a width, `fallbackWidth` (the window) bounds the range; zero
// builds nothing.
void TableVisibleCols(const TableState* s, int* first, int* end,
                      float fallbackWidth = 0);
// Display-order origin of a column or the end of the last column.
float TableColOrigin(const TableState* s, int display);

// stripe_fill.rs Fill: what fills the body below a striped table's last row.
struct TableFill {
    // Filler rows after the last row; the last of them may be cut off by the
    // viewport.
    int rows = 0;
    // The rows end above the viewport's bottom, so the last row needs a rule
    // under it.
    bool ruleUnderLast = false;
};

// stripe_fill.rs fill: the fill below `itemCount` rows when the viewport's
// bottom is `viewportBottom` under the first row's top.
TableFill TableStripeFill(int itemCount, float itemHeight,
                          float viewportBottom);

// load_more_if_need: the last row built is within the threshold of the end,
// and the delegate says there is more.
bool TableShouldLoadMore(const TableState* s, int visibleEnd);
// scroll_to_row, against the height the body was last laid out at.
void TableScrollToRow(TableState* s, int row, ScrollStrategy strategy);
// scroll_to_col, against the width the scrolling pane was last laid out at.
// The column is the caller's. A right-fixed column is always in view, so
// asking for one leaves the offset alone. What moves otherwise is its place
// in the display order less the left-pinned ones — Rust's
// `col_ix.saturating_sub(scrollable_cols.start)`.
void TableScrollToCol(TableState* s, int col, ScrollStrategy strategy);

// TableState::refresh, which is `prepare_col_groups`: the widths and the
// order the table has of its own are dropped, so the caller's declarations
// are taken again on the next build. Rust rebuilds `col_groups` from the
// delegate, which loses a dragged width and a moved column the same way.
//
// `refresh_header_layout` has no counterpart. Rust caches the header cells
// and that call is what invalidates the cache; here the group bands are
// summed from the current widths in the current order every time the table
// is built, so there is nothing to invalidate.
void TableRefreshCols(TableState* s);
// TableState::refresh: drop the column groups, follow the rows that remain,
// and notify so the table draws again.
void TableRefresh(TableState* s, Ctx* cx);

// The width a column is being drawn at, which is the caller's until the table
// has one of its own.
float TableColWidth(const TableState* s, int col, float declared);

// The width a column keeps, seeded once from what the caller declared.
void TableSeedColWidth(TableState* s, int col, float declared);

// size.max(min_width).min(max_width): how far a drag on a column edge is
// allowed to get. An inverted range resolves to the maximum, which is what
// max-then-min does, and it does not panic.
float TableClampColWidth(const TableState* s, float width);
float TableClampColWidth(const TableState* s, int col, float width);
void TableSetColConstraints(TableState* s, int col, float minWidth,
                            float maxWidth);

// Whether any scrollable column fills the width the others leave. Fixed
// columns keep their own width.
bool TableHasFillCols(const TableState* s);
// Divide the width the other scrollable columns leave among the fill columns,
// each no narrower than its minimum. Uses the width the columns were last laid
// out in, and does nothing before the first layout.
void TableApplyFillCols(TableState* s);

// resize_cols: the column takes the new width, clamped, and the table is only
// notified if that changed anything. True when the width changed. A width
// chosen by hand stays, so a fill column stops filling until the next refresh.
bool TableResizeCol(TableState* s, Ctx* cx, int col, float width);

// TableState::col_width. False past the last column.
bool TableColWidthNow(const TableState* s, int col, float* out);

// TableState::fit_col. True when the delegate gave a width for a column
// that can be resized. The width is that content plus the cell padding,
// rounded up to device pixels and clamped to the column's min and max.
// ColumnWidthsChanged is emitted only when the width changed.
bool TableFitCol(TableState* s, Ctx* cx, int col);

// The per-column edge fit_col and the resize handle agree on.
void TableSetColEdge(TableState* s, int col, bool resizable, bool hasPaddings,
                     float padL, float padR);

// perform_sort's cycle: Default becomes Descending, Descending becomes
// Ascending, and Ascending goes back to Default.
ColumnSort TableNextSort(ColumnSort s);

// The sort a column is showing, given which column carries it.
ColumnSort TableSortOf(const TableState* s, int col);

// The multi-sort priority of the column, starting at 1, or zero when absent.
int TableSortPriority(const TableState* s, int col);
void TablePerformSort(TableState* s, Ctx* cx, int col);
void TablePerformSort(TableState* s, Ctx* cx, int col, bool extend);

// TableSelection: the current selection as one value, mirroring the
// SelectRow / SelectCol / SelectCell events. `row` and `col` are what the
// kind carries and -1 where it carries none.
enum class TableSelectionKind : uint8_t {
    None,
    Row,
    Column,
    Cell
};

struct TableSelection {
    TableSelectionKind kind = TableSelectionKind::None;
    int row = -1;
    int col = -1;
};

inline bool operator==(const TableSelection& a, const TableSelection& b) {
    return a.kind == b.kind && a.row == b.row && a.col == b.col;
}
inline bool operator!=(const TableSelection& a, const TableSelection& b) {
    return !(a == b);
}

// selection(): match on it instead of combining the three getters below.
TableSelection TableSelectionOf(const TableState* s);
// set_selection: forwards to the matching setter or TableClearSelection.
// Call TableScrollToRow or TableScrollToCol to reveal programmatic selections.
void TableSetSelection(TableState* s, Ctx* cx, TableSelection selection);
// selected_row / selected_col / selected_cell: each answers only when its own
// kind of thing is selected — a selected cell is not a selected row. The
// cached positions behind them stay for keyboard navigation across modes.
// -1 / false is None.
int TableSelectedRow(const TableState* s);
bool TableIsRowSelected(const TableState* s, int row);
int TableSelectedRowCount(const TableState* s);
void TableSelectedRows(const TableState* s, Vec<int>* out);
void TableSetSelectedRows(TableState* s, Ctx* cx, const int* rows, int n);
// A click on a row. With `multiple` off this is select-on-click; with it on,
// secondary toggles and shift extends.
void TableClickRow(TableState* s, Ctx* cx, int row, bool secondary, bool shift);
// The rows were sorted, filtered, added or removed. With row keys the
// selection follows its rows; a selected row that is gone comes back with its
// key, and a single selection does so without an event.
void TableRowsChanged(TableState* s, Ctx* cx);
int TableSelectedCol(const TableState* s);
bool TableSelectedCell(const TableState* s, int* row, int* col);

// selected_cells: the rows and the columns of the selected cells, ends
// exclusive. False when no cell is selected.
//
// With `multiple`, Shift selects every cell between the one last selected
// without it and TableSelectedCell, and a drag every cell from the pressed
// one. Otherwise this is one cell. A column in
// between that is not selectable is part of the range, though its cells are
// not selected.
//
// The columns are display positions: TableColAt names the caller's column at
// one. In Rust the two are the same, since the delegate reorders its columns.
//
// The range stays in its place when the rows are sorted. With `multiple`,
// the rows and columns that are gone are taken out of it on the next build.
struct TableCellRange {
    int rowStart = 0;
    int rowEnd = 0;
    int colStart = 0;
    int colEnd = 0;
};
bool TableSelectedCells(const TableState* s, TableCellRange* out);
// Whether the cell of the caller's row and column is selected.
bool TableIsCellSelected(const TableState* s, int row, int col);

void TableSetSelectedRow(TableState* s, Ctx* cx, int row);
void TableSetSelectedCol(TableState* s, Ctx* cx, int col);
void TableSetSelectedCell(TableState* s, Ctx* cx, int row, int col);
// extend_cells: moves the lead of a range of cells, keeping its anchor.
void TableExtendCells(TableState* s, Ctx* cx, int row, int col);
// selected_cells_text: the selected cells as a spreadsheet exchanges them.
// False when every cell is empty or none is selected.
bool TableSelectedCellsText(TableState* s, Ctx* cx, StrBuilder* out);
// action_copy. False leaves Copy to whatever encloses the table.
bool TableCopy(TableState* s, Ctx* cx);
void TableClearSelection(TableState* s, Ctx* cx);
// select_on_modifier_click. The default keeps today's click. False leaves
// the selected row alone when the secondary modifier or Shift is held.
void SelectOnModifierClick(TableState* s, bool value);
// A click selects its row unless that opt-out is set and the click is modified.
bool TableSelectsRowOnClick(const TableState* s, const Modifiers& modifiers);
// The escalation `on_cell_click` opens with: with no row header column there
// is nothing else to pick a whole row with, so a single click on the cell
// that is already selected takes the row instead. A double click is passed
// through to DoubleClickedCell and never escalates. A modified click does
// not escalate when select_on_modifier_click is off.
bool TableEscalatesToRow(const TableState* s, int row, int col,
                         bool doubleClick, const Modifiers& modifiers = {});

// The action, applied.
void TablePerform(TableState* s, Ctx* cx, TableAction act);

void TableOnAction(TableState* self, Ctx* cx, const ActionEvent* ev);
void TableBindKeys(Ctx* cx, El* root, Entity<TableState> state);

template <>
struct EventEmitter<TableState, TableEvent> {};

} // namespace gpui
#endif // GPUI_BASE_DATA_TABLE_H_
