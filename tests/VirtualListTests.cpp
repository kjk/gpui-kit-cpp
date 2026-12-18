/* Ported from crates/base/src/virtual_list.rs.
 *
 * The visible range is what makes a virtual list virtual, and its edges are
 * the part worth pinning: the first item is the one whose end has passed the
 * top, and one spare is prepared past the bottom. A row that starts exactly
 * on that edge is the spare, not a crossing row that earns another. Offsets
 * here run positive-down, the way El::ScrollY takes them; Rust's run
 * negative because it offsets the content. */

#include "Test.h"

// Ten rows of fifty, in a viewport of two hundred.
static const float kRows[10] = {50, 50, 50, 50, 50, 50, 50, 50, 50, 50};

static void TheTopOfTheListStartsAtZero() {
    VirtualRange r = VirtualListVisibleRange(kRows, 10, 0, 200);
    utassert(r.first == 0);
    // Rows 0..3 fill the viewport exactly. The next row starts on the
    // edge, so it is the one overdraw row and nothing after it is built.
    utassert(r.end == 5);
}

static void ScrollingMovesBothEdges() {
    // Scrolled by two whole rows: rows 2..5 fill the viewport, and the row
    // that starts on the bottom edge is the one spare.
    VirtualRange r = VirtualListVisibleRange(kRows, 10, 100, 200);
    utassert(r.first == 2);
    utassert(r.end == 7);

    // Scrolled by half a row: the one straddling the top edge is still in,
    // and the one straddling the bottom brings a single spare with it.
    r = VirtualListVisibleRange(kRows, 10, 25, 200);
    utassert(r.first == 0);
    utassert(r.end == 6);
}

static void TheEndOfTheListStopsAtTheCount() {
    // Scrolled to the bottom: nothing crosses the bottom edge, so the rest of
    // the list is taken and the spare cannot run past it.
    VirtualRange r = VirtualListVisibleRange(kRows, 10, 300, 200);
    utassert(r.first == 6);
    utassert(r.end == 10);
}

static void AListShorterThanItsViewportIsAllVisible() {
    VirtualRange r = VirtualListVisibleRange(kRows, 3, 0, 500);
    utassert(r.first == 0);
    utassert(r.end == 3);
}

static void AnEmptyListHasNothingToBuild() {
    VirtualRange r = VirtualListVisibleRange(kRows, 0, 0, 200);
    utassert(r.first == 0);
    utassert(r.end == 0);
}

static void RetainedOriginsUseTheSameVisibleEdges() {
    const float sizes[] = {10, 30, 5, 50};
    const float origins[] = {0, 10, 40, 45};
    VirtualRange r =
        VirtualListVisibleRangeFromLayout(origins, sizes, 4, 12, 32);
    utassert(r.first == 1 && r.end == 4);

    r = VirtualListVisibleRangeFromLayout(origins, sizes, 4, 45, 5);
    utassert(r.first == 3 && r.end == 4);

    // A viewport past all content is empty at the end, rather than wrapping
    // around to the first item.
    r = VirtualListVisibleRangeFromLayout(origins, sizes, 4, 300, 60);
    utassert(r.first == 4 && r.end == 4);

    r = VirtualListVisibleRangeFromLayout(nullptr, nullptr, 0, 0, 60);
    utassert(r.first == 0 && r.end == 0);
}

static void AnAlignedViewportPreparesOneOverdrawRow() {
    float sizes[10];
    float origins[10];
    for (int i = 0; i < 10; i++) {
        sizes[i] = 20;
        origins[i] = 20.f * (float)i;
    }
    VirtualRange r = VirtualListVisibleRange(sizes, 10, 0, 60);
    utassert(r.first == 0 && r.end == 4);
    r = VirtualListVisibleRangeFromLayout(origins, sizes, 10, 0, 60);
    utassert(r.first == 0 && r.end == 4);
    r = VirtualListVisibleRows(10, 20, 0, 60);
    utassert(r.first == 0 && r.end == 4);
    r = VirtualListVisibleRange(sizes, 10, 50, 60);
    utassert(r.first == 2 && r.end == 7);
    r = VirtualListVisibleRangeFromLayout(origins, sizes, 10, 50, 60);
    utassert(r.first == 2 && r.end == 7);
}

static void RowsOfDifferentHeightsStillLineUp() {
    const float rows[5] = {10, 100, 30, 60, 20};
    utassertnear(VirtualListItemOrigin(rows, 5, 0), 0.f);
    utassertnear(VirtualListItemOrigin(rows, 5, 1), 10.f);
    utassertnear(VirtualListItemOrigin(rows, 5, 3), 140.f);
    utassertnear(VirtualListContentSize(rows, 5), 220.f);

    // Scrolled past the tall second row, the first visible is the third.
    VirtualRange r = VirtualListVisibleRange(rows, 5, 115, 50);
    utassert(r.first == 2);
    utassert(r.end == 5);
}

static void UniformRowsAnswerTheSameRange() {
    // Ten rows of fifty in a viewport of two hundred, worked out by division
    // rather than by scanning: the same edges as the general scan.
    VirtualRange r = VirtualListVisibleRows(10, 50, 0, 200);
    utassert(r.first == 0 && r.end == 5);
    r = VirtualListVisibleRows(10, 50, 100, 200);
    utassert(r.first == 2 && r.end == 7);
    r = VirtualListVisibleRows(10, 50, 25, 200);
    utassert(r.first == 0 && r.end == 6);
    // Past the bottom the spare cannot run off the end.
    r = VirtualListVisibleRows(10, 50, 300, 200);
    utassert(r.first == 6 && r.end == 10);
    // A list shorter than its viewport is all of it, and an empty one is
    // nothing.
    r = VirtualListVisibleRows(3, 50, 0, 200);
    utassert(r.first == 0 && r.end == 3);
    r = VirtualListVisibleRows(0, 50, 0, 200);
    utassert(r.first == 0 && r.end == 0);
}

static void ScrollToStartPutsTheItemAtTheTop() {
    // Row 2 is on screen, which is enough for Top but not for Start.
    utassertnear(VirtualListScrollToRow(10, 50, 2, 0, 200, ScrollStrategy::Top),
                 0.f);
    utassertnear(
        VirtualListScrollToRow(10, 50, 2, 0, 200, ScrollStrategy::Start),
        100.f);
    utassertnear(
        VirtualListScrollToRow(10, 50, 1, 200, 200, ScrollStrategy::Start),
        50.f);
    // The list ends before row 9 can be at the top.
    utassertnear(
        VirtualListScrollToRow(10, 50, 9, 0, 200, ScrollStrategy::Start),
        300.f);
}

static void ScrollToItemMovesAsLittleAsItCan() {
    // Ten rows of fifty, a viewport of two hundred: rows 0..3 are on screen.
    // A row already in view does not move the list at all.
    utassertnear(VirtualListScrollToRow(10, 50, 2, 0, 200, ScrollStrategy::Top),
                 0.f);
    // One below the fold aligns with the bottom edge.
    utassertnear(VirtualListScrollToRow(10, 50, 5, 0, 200, ScrollStrategy::Top),
                 100.f);
    // One above it aligns with the top.
    utassertnear(
        VirtualListScrollToRow(10, 50, 1, 200, 200, ScrollStrategy::Bottom),
        50.f);
    // Center puts the row's middle on the viewport's middle...
    utassertnear(
        VirtualListScrollToRow(10, 50, 5, 0, 200, ScrollStrategy::Center),
        175.f);
    // ...but never past either end of the list.
    utassertnear(
        VirtualListScrollToRow(10, 50, 0, 100, 200, ScrollStrategy::Center),
        0.f);
    utassertnear(
        VirtualListScrollToRow(10, 50, 9, 0, 200, ScrollStrategy::Center),
        300.f);
    // A row that is not there leaves the offset where it was.
    utassertnear(
        VirtualListScrollToRow(10, 50, 20, 75, 200, ScrollStrategy::Top), 75.f);
}

// VirtualListScrollHandle: a request to scroll to an item waits on the handle
// until the list is laid out, which is the moment anything knows where the
// item is.
static void AScrollRequestWaitsForTheLayout() {
    VirtualListScrollHandle h;
    VirtualListScrollToItemDeferred(&h, 5, ScrollStrategy::Top);
    utassert(h.pending);
    // Nothing has moved yet: the handle does not know the sizes.
    utassertnear(h.offset, 0.f);

    utassert(VirtualListHandleLayout(&h, nullptr, 10, 50, 200));
    utassert(!h.pending);
    utassert(h.itemsCount == 10);
    utassertnear(h.viewport, 200.f);
    utassertnear(h.contentSize, 500.f);
    // Row 5 is below the view, so it comes to the bottom of it.
    utassertnear(h.offset, 100.f);

    // A layout with nothing pending leaves the offset alone.
    utassert(!VirtualListHandleLayout(&h, nullptr, 10, 50, 200));
    utassertnear(h.offset, 100.f);
}

// scroll_to_item_with_offset scrolls to the item that many past the one it
// names.
static void AnOffsetScrollsToALaterItem() {
    VirtualListScrollHandle h;
    VirtualListScrollToItemDeferredWithOffset(&h, 3, ScrollStrategy::Top, 2);
    VirtualListHandleLayout(&h, nullptr, 10, 50, 200);
    // Item 5, at the bottom of the view.
    utassertnear(h.offset, 100.f);
}

// scroll_to_bottom is the last item at the top of the view, which is as far
// as the list goes.
static void ScrollToBottomGoesAsFarAsThereIs() {
    VirtualListScrollHandle h;
    VirtualListHandleLayout(&h, nullptr, 10, 50, 200);
    VirtualListScrollToBottomDeferred(&h);
    VirtualListHandleLayout(&h, nullptr, 10, 50, 200);
    utassertnear(h.offset, 300.f);

    // An empty list has nowhere to go, and the request is still taken.
    VirtualListScrollHandle empty;
    VirtualListScrollToBottomDeferred(&empty);
    VirtualListHandleLayout(&empty, nullptr, 0, 50, 200);
    utassert(!empty.pending);
    utassertnear(empty.offset, 0.f);
}

// The clamp at the end of the layout: a list that shrank under a scrolled
// view comes back rather than showing nothing.
static void TheOffsetIsClampedToTheList() {
    VirtualListScrollHandle h;
    h.offset = 300;
    VirtualListHandleLayout(&h, nullptr, 10, 50, 200);
    utassertnear(h.offset, 300.f);
    // Four rows left, so 200px of content and nothing to scroll.
    VirtualListHandleLayout(&h, nullptr, 4, 50, 200);
    utassertnear(h.offset, 0.f);
}

// The handle answers the same range the list builds from.
static void TheHandleAnswersTheVisibleRange() {
    VirtualListScrollHandle h;
    VirtualListScrollToItemDeferred(&h, 5, ScrollStrategy::Top);
    VirtualListHandleLayout(&h, nullptr, 10, 50, 200);
    VirtualRange r = VirtualListHandleRange(&h, nullptr, 10, 50);
    VirtualRange want = VirtualListVisibleRows(10, 50, h.offset, 200);
    utassert(r.first == want.first && r.end == want.end);

    // And the same for a list whose rows are not all one height.
    const float sizes[] = {30, 40, 50, 60, 70};
    VirtualListScrollHandle var;
    VirtualListScrollToItemDeferred(&var, 4, ScrollStrategy::Top);
    VirtualListHandleLayout(&var, sizes, 5, 0, 100);
    utassertnear(var.contentSize, 250.f);
    utassertnear(var.offset, 150.f);
    r = VirtualListHandleRange(&var, sizes, 5, 0);
    want = VirtualListVisibleRange(sizes, 5, var.offset, 100);
    utassert(r.first == want.first && r.end == want.end);
}

// uniform_list.rs test_item_positions_far_down_long_list: 16 px into item
// 9_000_002 of a 24 px row, past the point where f32 steps by 16 px. The
// rows stay 24 px apart.
static void ItemPositionsFarDownALongList() {
    const float kRow = 24.f;
    const float kOffset = 216000064.f;
    const int kCount = 10000000;
    VirtualRange vis = VirtualListVisibleRows(kCount, kRow, kOffset, 200.f);
    utassert(vis.first == 9000002);
    utassert(vis.end > 9000010);
    for (int ix = 9000002; ix < 9000011; ix++) {
        float along = VirtualListUniformAlong(ix, kRow, kOffset);
        float expected = -16.f + 24.f * (float)(ix - 9000002);
        utassertnear(along, expected);
    }
}

static void ItemSizeLayoutCarriesOriginsGapsAndCrossSize() {
    const float sizes[] = {20, 30, 40};
    ItemSizeLayout vertical;
    ItemSizeLayoutBuild(&vertical, Axis::Vertical, sizes, 3, 0, 4, 80);
    utassert(len(vertical.sizes) == 3 && len(vertical.origins) == 3);
    utassertnear(vertical.sizes[0], 24.f);
    utassertnear(vertical.sizes[1], 34.f);
    utassertnear(vertical.sizes[2], 40.f);
    utassertnear(vertical.origins[0], 0.f);
    utassertnear(vertical.origins[1], 24.f);
    utassertnear(vertical.origins[2], 58.f);
    utassertnear(vertical.contentSize.w, 80.f);
    utassertnear(vertical.contentSize.h, 98.f);
    utassertnear(vertical.gap, 4.f);

    ItemSizeLayout horizontal;
    ItemSizeLayoutBuild(&horizontal, Axis::Horizontal, nullptr, 3, 20, 0, 10);
    utassertnear(horizontal.contentSize.w, 60.f);
    utassertnear(horizontal.contentSize.h, 10.f);
}

struct BuiltRows {
    int indices[32] = {};
    int count = 0;
};

static El* CaptureVirtualRow(void* user, Ctx* cx, int ix) {
    BuiltRows* rows = (BuiltRows*)user;
    if (rows->count < (int)(sizeof(rows->indices) / sizeof(rows->indices[0]))) {
        rows->indices[rows->count++] = ix;
    }
    return Div(cx->a)->W(20)->H(10);
}

struct VirtualListGeometryView {
    VirtualListScrollHandle scroll;
    BuiltRows rows;
    El* list = nullptr;
    int count = 20;
    float rowHeight = 20;
    float gap = 0;
    bool variable = false;

    static El* Render(VirtualListGeometryView* self, Ctx* cx) {
        self->rows.count = 0;
        VirtualListOpts opts;
        opts.count = self->count;
        opts.rowH = self->rowHeight;
        opts.gap = self->gap;
        opts.viewW = 120;
        opts.viewH = 100;
        opts.handle = &self->scroll;
        opts.row = &CaptureVirtualRow;
        opts.user = &self->rows;
        if (self->variable) {
            float* extents = (float*)Alloc(cx->a, sizeof(float) * self->count);
            for (int i = 0; i < self->count; i++) extents[i] = self->rowHeight;
            opts.sizes = extents;
        }
        self->list = v_virtual_list(cx, StrL("geometry"), opts);
        return self->list;
    }

    bool Drew(int index) const {
        for (int i = 0; i < rows.count; i++) {
            if (rows.indices[i] == index) return true;
        }
        return false;
    }
};

static El* DrawnRow(El* list, const BuiltRows* rows, int index) {
    El* child = list ? list->first : nullptr;
    for (int i = 0; rows && i < rows->count && child; i++) {
        if (rows->indices[i] == index) return child;
        child = child->next;
    }
    return nullptr;
}

// Ten 10px rows with a 20px gap in a 100px viewport. Bottom and Center line
// the item up with the viewport, not the gap stored in its size.
static void ScrollToItemAlignsTheItemNotTheGapAfterIt() {
    App* app = TestAppNew();
    auto entity = EntityNew<VirtualListGeometryView>(app);
    auto* view = entity.Get(app);
    view->count = 10;
    view->rowHeight = 10;
    view->gap = 20;
    Window* win = TestWindowOpen(app, entity, 120, 100);

    VirtualListScrollToItemDeferred(&view->scroll, 5, ScrollStrategy::Bottom);
    TestDraw(win);
    utassertnear(view->scroll.offset, 60.f);
    El* item = DrawnRow(view->list, &view->rows, 5);
    utassert(item);
    if (item) utassertnear(item->y - view->list->y, 90.f);

    VirtualListScrollToItemDeferred(&view->scroll, 5, ScrollStrategy::Center);
    TestDraw(win);
    utassertnear(view->scroll.offset, 105.f);
    item = DrawnRow(view->list, &view->rows, 5);
    utassert(item);
    if (item) utassertnear(item->y - view->list->y + 5.f, 50.f);
    AppFree(app);
}

static void ScrollToBottomLandsOnTheLastItemDrawnNext() {
    App* app = TestAppNew();
    auto entity = EntityNew<VirtualListGeometryView>(app);
    auto* view = entity.Get(app);
    VirtualListScrollToBottomDeferred(&view->scroll);
    Window* win = TestWindowOpen(app, entity, 120, 100);
    utassert(view->Drew(19));
    utassertnear(view->scroll.offset, 300.f);

    view->count = 30;
    VirtualListScrollToBottomDeferred(&view->scroll);
    TestDraw(win);
    utassert(view->Drew(29));
    utassertnear(view->scroll.offset, 500.f);

    VirtualListScrollToBottomDeferred(&view->scroll);
    VirtualListScrollToItemDeferred(&view->scroll, 0, ScrollStrategy::Top);
    TestDraw(win);
    utassertnear(view->scroll.offset, 0.f);
    VirtualListScrollToItemDeferred(&view->scroll, 0, ScrollStrategy::Top);
    VirtualListScrollToBottomDeferred(&view->scroll);
    TestDraw(win);
    utassertnear(view->scroll.offset, 500.f);
    AppFree(app);
}

static void FractionalItemSizesAreSnappedToDevicePixels() {
    App* app = TestAppNew();
    auto entity = EntityNew<VirtualListGeometryView>(app);
    auto* view = entity.Get(app);
    view->count = 3;
    view->rowHeight = 10.3f;
    view->gap = .4f;
    Window* win = TestWindowOpen(app, entity, 120, 100, 2.f);
    const bool variants[] = {false, true};
    const float scales[] = {2.f, 1.5f};
    for (bool variable : variants) {
        view->variable = variable;
        for (float scale : scales) {
            win->paint.dpi = 96.f * scale;
            TestDraw(win);
            El* first = view->list->first;
            El* second = first ? first->next : nullptr;
            El* third = second ? second->next : nullptr;
            utassert(third);
            if (!third) continue;
            float stride = scale == 2 ? 11.f : 16.f / 1.5f;
            utassertnear(second->y - first->y, stride);
            utassertnear(third->y - second->y, stride);
            utassertnear(view->scroll.contentSize,
                         2 * stride + (scale == 2 ? 10.5f : 10.f));
        }
    }
    AppFree(app);
}

static void InvokePrePaint(El* e, App* app, Window* win) {
    if (!e || !e->prePaint) return;
    PaintCtx paint = {};
    paint.app = app;
    paint.window = win;
    e->prePaint(&paint, e, e->customUser);
}

static void HorizontalConstructorUsesXAxisEndToEnd() {
    App app;
    Window* win = new Window();
    Arena* arena = ArenaNew();
    win->app = &app;
    Ctx cx = {&app, win, arena, {}};
    VirtualListScrollHandle handle;
    VirtualListScrollToItemDeferred(&handle, 12, ScrollStrategy::Top);
    BuiltRows rows;
    VirtualListOpts opts;
    opts.count = 20;
    opts.rowH = 20;
    opts.viewW = 60;
    opts.viewH = 10;
    opts.scrollY = 7;
    opts.handle = &handle;
    opts.row = &CaptureVirtualRow;
    opts.user = &rows;
    El* root = h_virtual_list(&cx, StrL("horizontal"), opts);
    utassert(handle.axis == Axis::Horizontal);
    utassertnear(handle.offset, 200.f);
    utassertnear(root->scrollX, 200.f);
    utassertnear(root->scrollY, 7.f);
    root->x = 0;
    root->y = 0;
    root->w = 60;
    root->h = 10;
    InvokePrePaint(root, &app, win);
    bool containsTarget = false;
    for (int i = 0; i < rows.count; i++) {
        containsTarget = containsTarget || rows.indices[i] == 12;
    }
    utassert(containsTarget);

    rows.count = 0;
    opts.count = 0;
    v_virtual_list(&cx, StrL("empty"), opts);
    utassert(rows.count == 0);
    delete win;
    ArenaDelete(arena);
}

static void PrePaintUsesTheLaidOutBoxNotViewH() {
    App app;
    Window* win = new Window();
    Arena* arena = ArenaNew();
    win->app = &app;
    Ctx cx = {&app, win, arena, {}};
    BuiltRows rows;
    VirtualListOpts opts;
    opts.count = 100;
    opts.rowH = 10;
    opts.viewH = 1000;
    opts.row = &CaptureVirtualRow;
    opts.user = &rows;
    El* root = v_virtual_list(&cx, StrL("first-frame"), opts);
    root->x = 0;
    root->y = 0;
    root->w = 40;
    root->h = 30;
    InvokePrePaint(root, &app, win);
    // 30px of 10px rows plus the spare GPUI adds past the fold: not 1000px.
    utassert(rows.count >= 3 && rows.count <= 8);
    utassertnear(root->contentH, 1000.f);
    delete win;
    ArenaDelete(arena);
}

static El* MeasuredVirtualRow(void*, Ctx* cx, int ix) {
    return Div(cx->a)->W(kFill)->H(ix == 1 ? 40.f : 20.f);
}

static void VisibleRowsUseTheirRenderedHeights() {
    App app;
    Window* win = new Window();
    Arena* arena = ArenaNew();
    win->app = &app;
    Ctx cx = {&app, win, arena, {}};
    float sizes[] = {64, 64, 64};
    uint8_t dirty[] = {1, 1, 1};
    VirtualListScrollHandle handle;
    handle.itemsCount = 3;
    VirtualListScrollToBottomDeferred(&handle);
    VirtualListOpts opts;
    opts.count = 3;
    opts.sizes = sizes;
    opts.needsMeasure = dirty;
    opts.handle = &handle;
    opts.row = &MeasuredVirtualRow;
    opts.overdraw = 400;
    El* root = v_virtual_list(&cx, StrL("measured"), opts);
    root->w = 100;
    root->h = 50;
    InvokePrePaint(root, &app, win);
    utassertnear(sizes[0], 20.f);
    utassertnear(sizes[1], 40.f);
    utassertnear(sizes[2], 20.f);
    utassert(dirty[0] == 0 && dirty[1] == 0 && dirty[2] == 0);
    utassertnear(handle.contentSize, 80.f);
    utassertnear(handle.offset, 30.f);
    delete win;
    ArenaDelete(arena);
}

struct MeasureAllRows {
    float tailHeight = 50;
    int tailBuilds = 0;

    static El* Row(void* user, Ctx* cx, int ix) {
        auto* rows = (MeasureAllRows*)user;
        if (ix == 8) return nullptr;
        if (ix == 9) rows->tailBuilds++;
        return Div(cx->a)->W(kFill)->H(ix == 9 ? rows->tailHeight : 50);
    }
};

// gpui-pre elements/list.rs test_measure_all_after_width_change.
static void MeasureAllRefreshesTheOffscreenRowsOnWidthChange() {
    App app;
    Window* win = new Window();
    Arena* arena = ArenaNew();
    win->app = &app;
    Ctx cx = {&app, win, arena, {}};
    float sizes[10] = {};
    uint8_t dirty[10] = {};
    float width = -1.f;
    MeasureAllRows rows;
    VirtualListScrollHandle handle;
    VirtualListOpts opts;
    opts.count = dimofi(sizes);
    opts.sizes = sizes;
    opts.needsMeasure = dirty;
    opts.measureAllWidth = &width;
    opts.handle = &handle;
    opts.row = &MeasureAllRows::Row;
    opts.user = &rows;
    El* root = v_virtual_list(&cx, StrL("measure-all"), opts);
    root->w = 100;
    root->h = 200;
    InvokePrePaint(root, &app, win);
    utassertnear(width, 100.f);
    utassertnear(root->contentH, 450.f);
    utassert(rows.tailBuilds == 1 && sizes[8] == 0 && dirty[8] == 0);

    InvokePrePaint(root, &app, win);
    utassert(rows.tailBuilds == 1);

    root->w = 200;
    rows.tailHeight = 90;
    InvokePrePaint(root, &app, win);
    utassertnear(width, 200.f);
    utassertnear(root->contentH, 490.f);
    utassert(rows.tailBuilds == 2 && sizes[9] == 90 && dirty[9] == 0);
    delete win;
    ArenaDelete(arena);
}

static void LogicalOffsetIgnoresUnmeasuredItems() {
    const float sizes[] = {20, 30, 0, 40};
    utassertnear(VirtualListPixelFromLogical(sizes, 4, 2, 0), 50.f);
    int item = -1;
    float into = -1;
    VirtualListLogicalFromPixel(sizes, 4, 0, 45, &item, &into);
    utassert(item == 1);
    utassertnear(into, 25.f);
    VirtualListLogicalFromPixel(sizes, 4, 0, 50, &item, &into);
    utassert(item == 2);
    utassertnear(into, 0.f);
}

// v_virtual_list is `size_full()` and binds its rows at prepaint from the
// bounds layout gave it, so the themed list fills its box unless the caller
// fixes a viewport height.
static void TheThemedListFillsItsBox() {
    App app = {};
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.app = &app;
    cx.a = a;
    El* fill = component::VirtualList::New(&cx, 100)->RowH(20)->IntoEl();
    El* col = Div(a)->FlexCol()->W(200)->H(300)->Child(fill);
    LayoutEl(nullptr, col, 0, 0, 200, 300, 14, Rgba{});
    utassertnear(fill->h, 300.f);

    El* fixed =
        component::VirtualList::New(&cx, 100)->RowH(20)->ViewH(120)->IntoEl();
    col = Div(a)->FlexCol()->W(200)->H(300)->Child(fixed);
    LayoutEl(nullptr, col, 0, 0, 200, 300, 14, Rgba{});
    utassertnear(fixed->h, 120.f);
    ArenaDelete(a);
}

static El* InferItem(void*, Ctx* cx, int) {
    return Div(cx->a)->W(30)->H(10);
}

// a_horizontal_list_infers_its_height_from_its_items. Infer reads the height
// constraint. A 120px-wide horizontal list of 10px items must not come out
// 120px tall.
static void AHorizontalListInfersItsHeightFromItsItems() {
    App app = {};
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.app = &app;
    cx.a = a;
    float sizes[] = {30, 30, 30};
    VirtualListOpts opts;
    opts.count = 3;
    opts.sizes = sizes;
    opts.row = &InferItem;
    opts.sizingBehavior = ListSizingBehavior::Infer;
    opts.viewW = 120;
    opts.viewH = kAuto;
    El* list = h_virtual_list(&cx, StrL("virtual-list-infer"), opts)
                   ->FlexNone();
    El* col = Div(a)->FlexCol()->ItemsStart()->W(120)->Child(list);
    LayoutEl(nullptr, col, 0, 0, 120, 400, 14, Rgba{});
    // The list is as tall as its items. Reading the width constraint would
    // make this 120 tall and fill the column.
    utassertnear(list->y, 0.f);
    utassertnear(list->w, 120.f);
    utassertnear(list->h, 10.f);
    ArenaDelete(a);
}

// virtual_list.rs PageHarness: a virtual list partway down a scrolling
// page, or filling the page's viewport with more content below.
struct VirtualListWheelPage {
    VirtualListScrollHandle list;
    ScrollBounceMetrics page;
    Axis axis = Axis::Vertical;
    bool ownBounce = false;
    bool stretch = false;
    bool fillsPage = false;
    bool pageOwnsWheel = true;
    int listScrolls = 0;
    int bounceScrolls = 0;

    static El* Row(void*, Ctx* cx, int ix) {
        El* row = Div(cx->a)->W(20)->H(20);
        if (ix == 0) row->Click(HashClickId(StrL("wheel-list-row")));
        return row;
    }

    static void OnListScroll(VirtualListWheelPage* self, Ctx* cx,
                             const ScrollEvent* ev) {
        self->list.offset =
            self->axis == Axis::Horizontal ? ev->offsetX : ev->offsetY;
        self->listScrolls++;
        Notify(cx);
    }

    static void OnBounceScroll(VirtualListWheelPage* self, Ctx* cx,
                               const ScrollEvent* ev) {
        self->bounceScrolls++;
        OnListScroll(self, cx, ev);
    }

    static void OnPageScroll(VirtualListWheelPage* self, Ctx* cx,
                             const ScrollEvent* ev) {
        ScrollBounceMetrics::OnScroll(&self->page, cx, ev);
    }

    static El* Render(VirtualListWheelPage* self, Ctx* cx) {
        VirtualListOpts opts;
        opts.count = 40;
        opts.rowH = 20;
        opts.viewW = self->fillsPage ? 200.f : 100.f;
        opts.viewH = self->fillsPage ? 300.f : 100.f;
        opts.layoutAxis = self->axis;
        opts.handle = &self->list;
        opts.scrollId = HashClickId(StrL("page-list"));
        opts.onScroll = Listen(cx, &OnListScroll);
        opts.row = &Row;
        El* list = VirtualList::New(cx, StrL("page-list"), opts);
        if (self->ownBounce) {
            list = ScrollBounce::New(cx, StrL("list-bounce"),
                                     VirtualListScrollbar(&self->list), list)
                       ->Enabled(self->stretch)
                       ->OnScroll(Listen(cx, &OnBounceScroll))
                       ->IntoEl();
        }
        El* page = Div(cx->a)
                       ->W(200)
                       ->H(300)
                       ->FlexCol()
                       ->ScrollY(self->page.offset)
                       ->ScrollId(HashClickId(StrL("page-viewport")))
                       ->OnScroll(Listen(cx, &OnPageScroll));
        if (!self->fillsPage) page->Child(Div(cx->a)->H(100)->Shrink0());
        page->Child(list->Shrink0())->Child(Div(cx->a)->H(600)->Shrink0());
        self->page.slot = {&self->page.offset, &self->page.viewport,
                           &self->page.content, true};
        return ScrollBounce::New(cx, StrL("page-bounce"),
                                 PositiveScrollHandle(&self->page.slot), page)
            ->OnScroll(Listen(cx, &OnPageScroll))
            ->Measure(&self->page.slot)
            ->Enabled(self->stretch)
            ->ScrollWheel(self->pageOwnsWheel)
            ->IntoEl();
    }
};

static const VirtualListWheelPage* WheelOverVirtualList(
    App* app, Axis axis, bool ownBounce, bool fillsPage, Point delta,
    bool pageOwnsWheel = true) {
    auto view = EntityNew<VirtualListWheelPage>(app);
    auto* self = view.Get(app);
    self->axis = axis;
    self->ownBounce = ownBounce;
    self->stretch = ownBounce;
    self->fillsPage = fillsPage;
    self->pageOwnsWheel = pageOwnsWheel;
    Window* win = TestWindowOpen(app, view, 400, 400, 1);
    TestSimulateScrollWheel(win, Point{50, 150}, delta);
    TestDraw(win);
    return self;
}

static void TheWheelAtTheListEndScrollsThePage() {
    App* app = TestAppNew();
    auto entity = EntityNew<VirtualListWheelPage>(app);
    auto* view = entity.Get(app);
    Window* win = TestWindowOpen(app, entity, 400, 400, 1);
    float end = view->list.contentSize - view->list.viewport;
    view->list.offset = end;
    TestDraw(win);
    PlatformInput lines =
        InputScrollWheel(50, 150, 0, -48, false, {}, TouchPhase::Moved);
    WindowDispatchInput(win, &lines);
    TestDraw(win);
    utassertnear(view->list.offset, end);
    utassertnear(view->page.offset, 48.f);
    TestAppFree(app);
}

static void ATrackpadPastABouncingListEdgeStillMovesSomething() {
    App* app = TestAppNew();
    auto entity = EntityNew<VirtualListWheelPage>(app);
    auto* view = entity.Get(app);
    view->ownBounce = true;
    view->stretch = true;
    Window* win = TestWindowOpen(app, entity, 400, 400, 1);
    auto firstRowY = [win]() {
        for (const HitRect& hit : win->paint.hits) {
            if (hit.id == HashClickId(StrL("wheel-list-row"))) {
                return hit.bounds.y;
            }
        }
        return -1.f;
    };
    float before = firstRowY();
    PlatformInput start =
        InputScrollWheel(50, 150, 0, 30, true, {}, TouchPhase::Started);
    WindowDispatchInput(win, &start);
    TestSimulateScrollWheel(win, {50, 150}, {0, 30});
    TestDraw(win);
    utassertnear(view->list.offset, 0.f);
    utassertnear(view->page.offset, 0.f);
    utassert(view->bounceScrolls == 0);
    utassert(before >= 0);
    utassert(firstRowY() > before);
    TestAppFree(app);
}

// The five upstream wheel ownership cases, with positive-down offsets.
// Also cover the list and both bounces sharing the exact same viewport.
static void VirtualListWheelOwnership() {
    App* app = TestAppNew();
    const auto* list =
        WheelOverVirtualList(app, Axis::Vertical, false, false, {0, -48.f});
    utassertnear(list->list.offset, 48.f);
    utassertnear(list->page.offset, 0.f);

    const auto* edge =
        WheelOverVirtualList(app, Axis::Vertical, false, false, {0, 48.f});
    utassertnear(edge->list.offset, 0.f);
    utassertnear(edge->page.offset, 0.f);

    const auto* bounced =
        WheelOverVirtualList(app, Axis::Vertical, true, false, {0, -48.f});
    utassertnear(bounced->list.offset, 48.f);
    utassertnear(bounced->page.offset, 0.f);
    utassert(bounced->listScrolls == 1 && bounced->bounceScrolls == 1);

    const auto* across =
        WheelOverVirtualList(app, Axis::Horizontal, false, false, {0, -48.f});
    utassertnear(across->list.offset, 0.f);
    utassertnear(across->page.offset, 48.f);
    // The same wheel gesture reaches a page that scrolls without a bounce.
    const auto* direct = WheelOverVirtualList(app, Axis::Horizontal, false,
                                              false, {0, -48.f}, false);
    utassertnear(direct->list.offset, 0.f);
    utassertnear(direct->page.offset, 48.f);

    const auto* fills =
        WheelOverVirtualList(app, Axis::Vertical, false, true, {0, -48.f});
    utassertnear(fills->list.offset, 48.f);
    utassertnear(fills->page.offset, 0.f);

    const auto* fillsBounced =
        WheelOverVirtualList(app, Axis::Vertical, true, true, {0, -48.f});
    utassertnear(fillsBounced->list.offset, 48.f);
    utassertnear(fillsBounced->page.offset, 0.f);
    utassert(fillsBounced->listScrolls == 1 && fillsBounced
                                                       ->bounceScrolls == 1);

    TestAppFree(app);
}

// scroll_bounce.rs wheel_lifecycle, list and wrapped-list participants.
static void VirtualListGestureBoundaries() {
    bool reduced = MotionReduced();
    MotionSetReduced(false);
    for (bool wrapped : {false, true}) {
        for (TouchPhase terminal : {TouchPhase::Ended, TouchPhase::Cancelled}) {
            App* app = TestAppNew();
            auto entity = EntityNew<VirtualListWheelPage>(app);
            auto* view = entity.Get(app);
            view->ownBounce = wrapped;
            view->stretch = true;
            Window* win = TestWindowOpen(app, entity, 400, 400, 1);
            auto firstRowY = [win]() {
                for (const HitRect& hit : win->paint.hits) {
                    if (hit.id == HashClickId(StrL("wheel-list-row"))) {
                        return hit.bounds.y;
                    }
                }
                return -1.f;
            };
            float origin = firstRowY();
            utassert(origin >= 0);
            auto packet = [win](float dy, TouchPhase phase) {
                PlatformInput input =
                    InputScrollWheel(50, 150, 0, dy, true, {}, phase);
                WindowDispatchInput(win, &input);
            };
            packet(0, TouchPhase::Started);
            packet(30, TouchPhase::Moved);
            TestDraw(win);
            utassertnear(view->page.offset, 0);
            utassertnear(view->list.offset, 0);
            utassert(firstRowY() > origin);
            packet(0, terminal);
            for (int i = 0; i < 120; i++) {
                TestAdvanceClock(app, 16);
                TestDraw(win);
            }
            utassertnear(firstRowY(), origin);
            utassertnear(view->page.offset, 0);
            utassertnear(view->list.offset, 0);
            if (wrapped) {
                packet(-20, TouchPhase::Started);
                packet(-30, terminal);
                TestDraw(win);
                utassertnear(view->list.offset, 50);
                utassertnear(view->page.offset, 0);
                utassert(view->listScrolls == 2 && view->bounceScrolls == 2);
            }
            TestAppFree(app);
        }
    }
    MotionSetReduced(reduced);
}

void TestVirtualList() {
    TestSuite("virtual_list");
    AHorizontalListInfersItsHeightFromItsItems();
    TheThemedListFillsItsBox();
    TheTopOfTheListStartsAtZero();
    AnAlignedViewportPreparesOneOverdrawRow();
    ScrollingMovesBothEdges();
    TheEndOfTheListStopsAtTheCount();
    AListShorterThanItsViewportIsAllVisible();
    AnEmptyListHasNothingToBuild();
    RetainedOriginsUseTheSameVisibleEdges();
    RowsOfDifferentHeightsStillLineUp();
    UniformRowsAnswerTheSameRange();
    ScrollToItemMovesAsLittleAsItCan();
    ScrollToStartPutsTheItemAtTheTop();

    TestSuite("virtual_list/handle");
    AScrollRequestWaitsForTheLayout();
    AnOffsetScrollsToALaterItem();
    ScrollToBottomGoesAsFarAsThereIs();
    ScrollToItemAlignsTheItemNotTheGapAfterIt();
    ScrollToBottomLandsOnTheLastItemDrawnNext();
    FractionalItemSizesAreSnappedToDevicePixels();
    TheOffsetIsClampedToTheList();
    TheHandleAnswersTheVisibleRange();
    ItemPositionsFarDownALongList();
    ItemSizeLayoutCarriesOriginsGapsAndCrossSize();
    HorizontalConstructorUsesXAxisEndToEnd();
    PrePaintUsesTheLaidOutBoxNotViewH();
    VisibleRowsUseTheirRenderedHeights();
    MeasureAllRefreshesTheOffscreenRowsOnWidthChange();
    LogicalOffsetIgnoresUnmeasuredItems();

    TestSuite("virtual_list/wheel");
    VirtualListWheelOwnership();
    TheWheelAtTheListEndScrollsThePage();
    ATrackpadPastABouncingListEdgeStillMovesSomething();
    VirtualListGestureBoundaries();
}
