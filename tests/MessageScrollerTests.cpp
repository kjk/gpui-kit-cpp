/* Ported from the tests in crates/ui/src/message_scroller.rs:
 * test_message_scroller_state_builder and test_message_scroller_builder.
 *
 * Both are `#[gpui::test]` upstream only because a ListState needs an App to
 * live in. The state here is a plain entity payload, so these drive it
 * directly; `cx` is null, which the mutators take to mean "nothing to
 * notify". */

#include "Test.h"

using namespace gpui::component;

static void TheStateSplicesScrollsAndFollowsItsTail() {
    MessageScrollerState state;
    MessageScrollerState::Init(&state, 3);

    utassert(state.ItemCount() == 3);
    utassert(!state.IsScrolledUp());
    utassert(state.IsFollowingTail());

    utassert(!state.ScrollToItem(nullptr, 3));
    utassert(state.Append(nullptr, 2));
    utassert(state.ItemCount() == 5);
    utassert(state.Prepend(nullptr, 1));
    utassert(state.ItemCount() == 6);
    // 5..7 runs off the end of a six-row list.
    utassert(!state.Splice(nullptr, 5, 7, 0));
    utassert(state.RemeasureItems(nullptr, 0, 6));
    utassert(!state.RemeasureItems(nullptr, 6, 7));
    utassert(state.ScrollToItem(nullptr, 2));
    utassert(!state.IsScrolledUp());
    utassert(!state.IsFollowingTail());
    // scroll_to_item sets the row at once, before a layout moves the pixels.
    ListOffset jumped = state.LogicalScrollTop();
    utassert(jumped.itemIx == 2);
    utassertnear(jumped.offsetInItem, 0.f);
    state.ScrollToEnd(nullptr);
    utassert(state.IsFollowingTail());
    // Right after scroll_to_end the anchor is past the last row.
    ListOffset end = state.LogicalScrollTop();
    utassert(end.itemIx == state.ItemCount());
    utassertnear(end.offsetInItem, 0.f);
    state.Reset(nullptr, 2);
    utassert(state.ItemCount() == 2);
    utassert(state.IsFollowingTail());
}

// The heights the C++ state keeps in place of ListState's own measurement:
// a splice keeps the surviving rows, resets the new ones, and remeasures the
// row whose "last" status may have flipped.
static void ASpliceKeepsTheSurvivingRowHeights() {
    MessageScrollerState state;
    MessageScrollerState::Init(&state, 4);
    for (int i = 0; i < 4; i++) {
        state.heights[i] = 100.f + (float)i;
    }

    utassert(state.Prepend(nullptr, 2));
    utassert(state.ItemCount() == 6);
    utassertnear(state.heights[0], kMessageScrollerEstimatedRowHeight);
    utassertnear(state.heights[1], kMessageScrollerEstimatedRowHeight);
    // The old first row lost its list inset, so it is remeasured.
    utassertnear(state.heights[2], kMessageScrollerEstimatedRowHeight);
    utassertnear(state.heights[3], 101.f);
    utassertnear(state.heights[4], 102.f);
    // The last row is remeasured: it lost its inter-row padding.
    utassertnear(state.heights[5], kMessageScrollerEstimatedRowHeight);

    state.heights[5] = 200.f;
    utassert(state.RemeasureItems(nullptr, 2, 3));
    utassertnear(state.heights[2], kMessageScrollerEstimatedRowHeight);
    utassertnear(state.heights[3], 101.f);
    state.Remeasure(nullptr);
    for (int i = 0; i < state.ItemCount(); i++) {
        utassertnear(state.heights[i], kMessageScrollerEstimatedRowHeight);
    }

    // is_scrolled_up needs a viewport smaller than the content, a released
    // tail, and an offset short of the end.
    state.handle.viewport = 100;
    state.handle.contentSize = 400;
    state.followTail = false;
    state.handle.offset = 0;
    utassert(state.IsScrolledUp());
    state.handle.offset = 300;
    utassert(!state.IsScrolledUp());
    state.followTail = true;
    state.handle.offset = 0;
    utassert(!state.IsScrolledUp());
    state.followTail = false;
    state.handle.contentSize = 50;
    utassert(!state.IsScrolledUp());
}

static void TheBuilderCarriesEveryOption() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.app = &app;
    cx.a = a;

    Entity<MessageScrollerState> state =
        EntityNewState<MessageScrollerState>(&app);
    MessageScrollerState::Init(state.Get(&app), 0);

    Style empty = {};
    MessageScroller* scroller =
        MessageScroller::New(&cx, StrL("message-scroller"), state, nullptr,
                             nullptr)
            ->Scrollbar(false)
            ->JumpButton(false)
            ->WithJumpButtonLabel(StrL("Latest"))
            ->WithContentStyle(empty, 0)
            ->WithListStyle(empty, 0)
            ->WithRowStyle(empty, 0)
            ->WithJumpButtonStyle(empty, 0)
            ->WithJumpButtonRenderer(nullptr)
            ->WithJumpButtonTransition(300)
            ->WithBottomFade(Rgb(255, 255, 255));

    utassert(!scroller->scrollbar);
    utassert(!scroller->jumpButton);
    utassert(base::StrEq(scroller->jumpButtonLabel, StrL("Latest")));
    utassertnear(scroller->jumpButtonTransitionMs, 300.f);
    utassert(scroller->hasBottomFade);
    utassert(RgbaEq(scroller->bottomFade, Rgb(255, 255, 255)));
    // The defaults the source starts from.
    MessageScroller* plain =
        MessageScroller::New(&cx, StrL("plain"), state, nullptr, nullptr);
    utassert(plain->scrollbar);
    utassert(plain->jumpButton);
    utassert(base::StrEq(plain->jumpButtonLabel, StrL("Jump to latest")));
    utassertnear(plain->jumpButtonTransitionMs,
                 kMessageScrollerJumpTransitionMs);
    utassert(!plain->hasBottomFade);

    AppGlobalClear(&app);
    ArenaDelete(a);
}

// GPUI's `list` fills whatever box it is given and virtualizes against its
// bounds at prepaint. A scroller with no height is `size_full()`, its
// viewport and list filling it; a fixed height is the box's, and the
// viewport and list still fill that.
static void AScrollerWithoutAHeightFillsItsBox() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.app = &app;
    cx.a = a;
    Entity<MessageScrollerState> state =
        EntityNewState<MessageScrollerState>(&app);
    MessageScrollerState::Init(state.Get(&app), 3);

    auto build = [&](float fixed) {
        MessageScroller* s =
            MessageScroller::New(&cx, StrL("fill"), state, nullptr, nullptr)
                ->JumpButton(false);
        utassertnear(s->h, 0.f);
        if (fixed > 0) {
            s->H(fixed);
        }
        El* root = s->IntoEl();
        El* col = Div(a)->FlexCol()->W(300)->H(500)->Child(root);
        LayoutEl(nullptr, col, 0, 0, 300, 500, 14, Rgba{});
        return root;
    };
    El* root = build(0);
    El* viewport = root->first;
    El* list = viewport ? viewport->first : nullptr;
    utassertnear(root->h, 500.f);
    utassert(viewport && list);
    utassertnear(viewport->h, 500.f);
    utassertnear(list->h, 500.f);

    root = build(240);
    viewport = root->first;
    list = viewport ? viewport->first : nullptr;
    utassertnear(root->h, 240.f);
    utassert(viewport && list);
    utassertnear(viewport->h, 240.f);
    utassertnear(list->h, 240.f);

    AppGlobalClear(&app);
    ArenaDelete(a);
}

// test_logical_scroll_top_reports_the_row_at_the_top. A 30-row scroller in a
// 400px box. Each row is 40px plus the 32px gap after every row but the last.
struct LogicalTopView {
    Entity<MessageScrollerState> state;
    float rowHeight = 40;
    Bounds lastRow;

    static El* Row(void* user, Ctx* cx, int index) {
        auto* self = (LogicalTopView*)user;
        El* row = Div(cx->a)->H(self->rowHeight);
        const auto* state = self->state.Get(cx->app);
        if (state && index + 1 == state->ItemCount()) {
            row->BoundsOut(&self->lastRow);
        }
        return row;
    }

    static El* Render(LogicalTopView* self, Ctx* cx) {
        return Div(cx->a)->W(400)->H(400)->Child(
            MessageScroller::New(cx, StrL("messages"), self->state, &Row, self)
                ->Scrollbar(false)
                ->JumpButton(false)
                ->IntoEl());
    }
};

static void TheLogicalScrollTopReportsTheRowAtTheTop() {
    App* app = TestAppNew();
    component::Init(app);
    Entity<LogicalTopView> view = EntityNew<LogicalTopView>(app);
    LogicalTopView* self = view.Get(app);
    self->state = EntityNewState<MessageScrollerState>(app);
    MessageScrollerState::Init(self->state.Get(app), 30);
    Window* win = TestWindowOpen(app, view, 400, 400, 1);
    TestDraw(win);

    MessageScrollerState* st = self->state.Get(app);
    // Following the tail, layout settles on the row the tail starts on.
    ListOffset tail = st->LogicalScrollTop();
    utassert(tail.itemIx > 0 && tail.itemIx < 30);

    utassert(st->ScrollToItem(nullptr, 10));
    TestDraw(win);
    utassert(st->LogicalScrollTop().itemIx == 10);

    // A wheel scroll by one row: its 40px and the 32px gap after it.
    TestSimulateScrollWheel(win, Point{200, 200}, Point{0, -72});
    ListOffset after = st->LogicalScrollTop();
    utassert(after.itemIx == 11);
    utassertnear(after.offsetInItem, 0.f);

    TestAppFree(app);
}

// message_scroller.rs a_bottom_aligned_short_transcript_ends_at_the_bottom.
static void ABottomAlignedShortTranscriptEndsAtTheBottom() {
    App* app = TestAppNew();
    component::Init(app);
    auto transcriptEnd = [app](int rows, ListAlignment alignment) {
        auto view = EntityNew<LogicalTopView>(app);
        auto* self = view.Get(app);
        self->state = EntityNewState<MessageScrollerState>(app);
        auto* state = self->state.Get(app);
        MessageScrollerState::Init(state, rows);
        state->WithAlignment(alignment);
        Window* win = TestWindowOpen(app, view, 400, 400, 1);
        // Keep earlier bounds if an unchanged row reuses its paint.
        TestDraw(win);
        utassertnear(self->lastRow.h, 40.f);
        return self->lastRow.Bottom();
    };
    float longEnd = transcriptEnd(30, ListAlignment::Top);
    utassertnear(transcriptEnd(30, ListAlignment::Bottom), longEnd);
    utassertnear(transcriptEnd(2, ListAlignment::Bottom), longEnd);
    utassert(transcriptEnd(2, ListAlignment::Top) < longEnd - 200);
    TestAppFree(app);
}

// message_scroller.rs a_bottom_aligned_list_reports_its_end_as_the_row_count.
static void ABottomAlignedListReportsItsEndAsTheRowCount() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<LogicalTopView>(app);
    auto* self = view.Get(app);
    self->state = EntityNewState<MessageScrollerState>(app);
    auto* state = self->state.Get(app);
    MessageScrollerState::Init(state, 30);
    state->WithUniformItemHeight(72)->WithAlignment(ListAlignment::Bottom);
    utassertnear(state->heights[0], 72.f);
    Window* win = TestWindowOpen(app, view, 400, 400, 1);
    TestDraw(win);

    ListOffset end = state->LogicalScrollTop();
    utassert(end.itemIx == 30);
    utassertnear(end.offsetInItem, 0.f);
    utassert(state->IsFollowingTail());
    utassert(!state->IsScrolledUp());
    utassert(!state->ScrollToOffset(nullptr, end));
    utassert(state->IsFollowingTail());

    // A real wheel event moves away from the tail by a 40px row and 32px gap.
    TestSimulateScrollWheel(win, Point{200, 200}, Point{0, 72});
    utassert(state->LogicalScrollTop().itemIx < 30);
    utassert(state->IsScrolledUp());
    TestSimulateScrollWheel(win, Point{200, 200}, Point{0, -10000});
    TestDraw(win);
    utassert(state->LogicalScrollTop().itemIx == 30);
    utassert(state->IsFollowingTail());

    state->Reset(nullptr, 2);
    utassertnear(state->heights[0], 72.f);
    TestDraw(win);
    utassert(state->LogicalScrollTop().itemIx == 2);
    utassertnear(self->lastRow.Bottom(), 392.f);
    utassertnear(state->handle.offset, 0.f);
    TestAppFree(app);
}

// message_scroller.rs test_scroll_to_offset_restores_a_saved_position.
static void ScrollToOffsetRestoresASavedPosition() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<LogicalTopView>(app);
    auto* self = view.Get(app);
    self->state = EntityNewState<MessageScrollerState>(app);
    self->rowHeight = 120;
    MessageScrollerState* state = self->state.Get(app);
    MessageScrollerState::Init(state, 30);
    Window* win = TestWindowOpen(app, view, 400, 400, 1);
    TestDraw(win);
    utassert(!state->ScrollToOffset(nullptr, {30, 0}));
    utassert(state->IsFollowingTail());
    const float savedPositions[] = {17.f, 100.f};
    for (float into : savedPositions) {
        state->Reset(nullptr, 30);
        utassert(state->ScrollToOffset(nullptr, {10, into}));
        utassert(!state->IsFollowingTail());
        ListOffset before = state->LogicalScrollTop();
        utassert(before.itemIx == 10);
        utassertnear(before.offsetInItem, into);
        TestDraw(win);
        ListOffset restored = state->LogicalScrollTop();
        utassert(restored.itemIx == 10);
        utassertnear(restored.offsetInItem, into);
    }
    state->Reset(nullptr, 30);
    utassert(state->ScrollToOffset(nullptr, {10, 17}));
    utassert(state->Prepend(nullptr, 2));
    utassert(state->LogicalScrollTop().itemIx == 12);
    TestDraw(win);
    utassert(state->LogicalScrollTop().itemIx == 12);
    utassertnear(state->LogicalScrollTop().offsetInItem, 17.f);
    TestAppFree(app);
}

// the_scrollbar_drag_range_reaches_the_end_of_the_content. The thumb's
// range is the list's scroll extent. An extent that stops short of the
// padded end leaves the reader above the last row.
struct ScrollEndView {
    Entity<MessageScrollerState> state;

    static El* Row(void*, Ctx* cx, int) { return Div(cx->a)->H(40); }

    static El* Render(ScrollEndView* self, Ctx* cx) {
        return Div(cx->a)->W(400)->H(400)->Child(
            MessageScroller::New(cx, StrL("messages"), self->state, &Row,
                                 nullptr)
                ->Scrollbar(false)
                ->JumpButton(false)
                ->IntoEl());
    }
};

// message_scroller.rs a_uniform_item_height_sizes_rows_not_yet_rendered.
static void AUniformItemHeightSizesRowsNotYetRendered() {
    constexpr int kRows = 1000;
    constexpr float kRowHeight = 72;
    // The last row is the 40px child plus the list's 8px bottom inset.
    constexpr float kMeasuredLastHeight = 48;
    App* app = TestAppNew();
    component::Init(app);
    auto layout = [app](bool useHint) {
        auto view = EntityNew<ScrollEndView>(app);
        auto state = EntityNewState<MessageScrollerState>(app);
        view.Get(app)->state = state;
        auto* scroller = state.Get(app);
        MessageScrollerState::Init(scroller, kRows);
        if (useHint) {
            scroller->WithUniformItemHeight(kRowHeight);
        }
        Window* win = TestWindowOpen(app, view, 400, 400, 1);
        for (int i = 0; i < 2; i++) {
            TestRunUntilParked(app);
            TestDraw(win);
        }
        return scroller;
    };
    auto maxOffset = [](MessageScrollerState* state) {
        ScrollbarHandle scrollbar = VirtualListScrollbar(&state->handle);
        return scrollbar.ContentSize().h - scrollbar.ViewportBounds().h;
    };

    auto* hinted = layout(true);
    auto* plain = layout(false);
    float hintedOffset = maxOffset(hinted);
    utassert(hintedOffset > kRowHeight * (kRows - 20));
    utassert(maxOffset(plain) < hintedOffset);
    utassertnear(hinted->heights[0], kRowHeight);
    utassertnear(hinted->heights[kRows - 1], kMeasuredLastHeight);

    // Applying a hint to an existing C++ state preserves its measured rows.
    plain->WithUniformItemHeight(kRowHeight);
    utassertnear(plain->heights[0], kRowHeight);
    utassertnear(plain->heights[kRows - 1], kMeasuredLastHeight);

    hinted->Reset(nullptr, kRows);
    utassert(maxOffset(hinted) > kRowHeight * (kRows - 20));
    utassertnear(hinted->heights[kRows - 1], kRowHeight);
    utassert(hinted->IsFollowingTail());
    TestAppFree(app);
}

static constexpr float kHintedMessageRowHeight = 72.f;

static MessageScrollerState* OpenHintedMessageScroller(
    App* app, Window** win, int rows = 100,
    ListAlignment alignment = ListAlignment::Top,
    float hint = kHintedMessageRowHeight) {
    component::Init(app);
    auto view = EntityNew<LogicalTopView>(app);
    auto* self = view.Get(app);
    self->state = EntityNewState<MessageScrollerState>(app);
    auto* state = self->state.Get(app);
    MessageScrollerState::Init(state, rows);
    state->WithUniformItemHeight(hint)->WithAlignment(alignment);
    *win = TestWindowOpen(app, view, 400, 400, 1);
    TestRunUntilParked(app);
    TestDraw(*win);
    return state;
}

// message_scroller.rs rows_put_in_take_the_uniform_item_height.
static void RowsPutInTakeTheUniformItemHeight() {
    App* app = TestAppNew();
    Window* win = nullptr;
    auto* state = OpenHintedMessageScroller(app, &win);
    constexpr int kAdded = 500;
    auto maxOffset = [&] {
        ScrollbarHandle scrollbar = VirtualListScrollbar(&state->handle);
        return scrollbar.ContentSize().h - scrollbar.ViewportBounds().h;
    };
    float before = maxOffset();
    auto expectGrowth = [&] {
        TestDraw(win);
        float after = maxOffset();
        utassert(after - before > kHintedMessageRowHeight * (kAdded - 20));
        before = after;
    };

    utassert(state->Prepend(nullptr, kAdded));
    utassertnear(state->heights[0], kHintedMessageRowHeight);
    expectGrowth();
    utassertnear(state->handle.offset, maxOffset());

    utassert(state->ScrollToItem(nullptr, 0));
    TestDraw(win);
    before = maxOffset();
    utassert(state->Append(nullptr, kAdded));
    expectGrowth();

    // Grow a splice below the view, next to rows that have no measurement.
    utassert(state->Splice(nullptr, 50, 52, kAdded + 2));
    utassertnear(state->heights[50], kHintedMessageRowHeight);
    expectGrowth();

    state->ScrollToEnd(nullptr);
    TestDraw(win);
    before = maxOffset();
    utassert(state->Append(nullptr, kAdded));
    expectGrowth();
    utassertnear(state->handle.offset, maxOffset());
    TestAppFree(app);
}

// message_scroller.rs
// a_splice_in_place_or_at_the_followed_tail_hands_over_no_hint.
static void ASpliceInPlaceOrAtTheFollowedTailHandsOverNoHint() {
    App* app = TestAppNew();
    Window* win = nullptr;
    auto* state = OpenHintedMessageScroller(app, &win);
    auto replaceLast = [&](int measured) {
        utassert(!state->needsMeasure[measured]);
        int n = state->ItemCount();
        utassert(state->Splice(nullptr, n - 1, n, 1));
        utassert(!state->needsMeasure[measured]);
        utassertnear(state->heights[n - 1], kMessageScrollerEstimatedRowHeight);
    };
    auto appendOne = [&] {
        int n = state->ItemCount();
        utassert(state->Append(nullptr, 1));
        utassertnear(state->heights[n], kMessageScrollerEstimatedRowHeight);
    };

    replaceLast(state->ItemCount() - 5);
    TestDraw(win);
    appendOne();
    appendOne();
    TestDraw(win);

    utassert(state->ScrollToItem(nullptr, 10));
    TestDraw(win);
    replaceLast(11);
    utassert(state->Splice(nullptr, 13, 14, 2));
    utassertnear(state->heights[13], kMessageScrollerEstimatedRowHeight);
    utassertnear(state->heights[14], kMessageScrollerEstimatedRowHeight);
    utassert(!state->needsMeasure[11]);
    TestDraw(win);

    state->ScrollToEnd(nullptr);
    appendOne();
    TestAppFree(app);
}

// message_scroller.rs
// a_splice_at_the_end_of_a_bottom_aligned_list_hints_only_rows_above_the_view.
static void ASpliceAtTheEndOfABottomAlignedListHintsOnlyRowsAboveTheView() {
    constexpr float kHint = 40.f;
    constexpr int kAdded = 500;
    App* app = TestAppNew();
    for (int rows : {100, 2}) {
        Window* win = nullptr;
        auto* state = OpenHintedMessageScroller(app, &win, rows,
                                                ListAlignment::Bottom, kHint);
        utassert(state->LogicalScrollTop().itemIx == rows);
        utassert(state->IsFollowingTail());

        int inView = std::max(rows - 3, 0);
        utassert(state->Splice(nullptr, inView, inView, 1));
        // A visible row gets the default provisional size until measured.
        utassert(state->needsMeasure[inView]);
        utassertnear(state->heights[inView],
                     kMessageScrollerEstimatedRowHeight);
        TestDraw(win);
        utassert(!state->needsMeasure[inView]);

        if (rows > 10) {
            // The replacement and surviving suffix take 440px at the hint,
            // even though counting only the net new row would give 360px.
            int above = state->ItemCount() - 10;
            utassert(state->Splice(nullptr, above, above + 2, 3));
            utassertnear(state->heights[above], kHint);
            TestDraw(win);
            // An insertion with nine trailing rows fits exactly at the hint.
            inView = state->ItemCount() - 9;
            utassert(state->Splice(nullptr, inView, inView, 1));
            utassertnear(state->heights[inView],
                         kMessageScrollerEstimatedRowHeight);
            TestDraw(win);
            above = rows - 50;
            utassert(state->Splice(nullptr, above, above, 1));
            utassertnear(state->heights[above], kHint);
            TestDraw(win);
        }

        ScrollbarHandle scrollbar = VirtualListScrollbar(&state->handle);
        auto maxOffset = [&] {
            return std::max(
                0.f, scrollbar.ContentSize().h - scrollbar.ViewportBounds().h);
        };
        float before = maxOffset();
        utassert(state->Prepend(nullptr, kAdded));
        utassertnear(state->heights[0], kHint);
        TestDraw(win);
        utassert(maxOffset() - before > kHint * (kAdded - 20));
        utassertnear(state->handle.offset, maxOffset());
        utassert(state->LogicalScrollTop().itemIx == state->ItemCount());
    }
    TestAppFree(app);
}

// message_scroller.rs a_hinted_splice_keeps_the_reader_in_place.
static void AHintedSpliceKeepsTheReaderInPlace() {
    App* app = TestAppNew();
    Window* win = nullptr;
    auto* state = OpenHintedMessageScroller(app, &win);
    auto expectTop = [&](int row) {
        ListOffset top = state->LogicalScrollTop();
        utassert(top.itemIx == row);
        utassertnear(top.offsetInItem, 17.f);
    };
    utassert(state->ScrollToOffset(nullptr, {50, 17.f}));
    TestDraw(win);
    expectTop(50);
    utassert(state->Prepend(nullptr, 200));
    TestDraw(win);
    expectTop(250);

    utassert(state->Splice(nullptr, 45, 50, 25));
    TestDraw(win);
    expectTop(270);

    utassert(state->ScrollToOffset(nullptr, {80, 17.f}));
    utassert(state->Prepend(nullptr, 200));
    expectTop(280);
    TestDraw(win);
    expectTop(280);

    state->ScrollToEnd(nullptr);
    TestDraw(win);
    utassert(state->Append(nullptr, 1));
    TestDraw(win);
    utassert(state->IsFollowingTail());
    utassert(!state->IsScrolledUp());
    TestAppFree(app);
}

static void TheScrollbarDragRangeReachesTheEndOfTheContent() {
    App* app = TestAppNew();
    component::Init(app);
    Entity<ScrollEndView> view = EntityNew<ScrollEndView>(app);
    ScrollEndView* self = view.Get(app);
    self->state = EntityNewState<MessageScrollerState>(app);
    MessageScrollerState::Init(self->state.Get(app), 10);
    Window* win = TestWindowOpen(app, view, 400, 400, 1);
    TestDraw(win);

    MessageScrollerState* st = self->state.Get(app);
    float max = st->handle.contentSize - st->handle.viewport;
    if (max < 0) {
        max = 0;
    }
    Ctx cx = {app, win, nullptr, view.id};
    ScrollEvent ev = {};
    ev.offsetY = max;
    MessageScrollerState::OnScroll(st, &cx, &ev);
    TestDraw(win);

    st = self->state.Get(app);
    float end = st->handle.contentSize - st->handle.viewport;
    utassert(end <= 0 || st->handle.offset >= end - 0.5f);
    utassert(st->IsFollowingTail());
    utassert(!st->IsScrolledUp());
    TestAppFree(app);
}

// a_custom_list_padding_rides_on_the_first_and_the_last_row. The list's
// vertical padding is measured with the first and last rows. Row padding
// is a different box, so it does not replace the list inset.
struct PaddedScrollerView {
    Entity<MessageScrollerState> state;
    float listTop = 0;
    float listBottom = 0;

    static El* Row(void*, Ctx* cx, int) { return Div(cx->a)->H(40); }

    static El* Render(PaddedScrollerView* self, Ctx* cx) {
        Style list = {};
        list.pad.top = self->listTop;
        list.pad.bottom = self->listBottom;
        Style row = {};
        row.pad.top = 6;
        row.pad.bottom = 6;
        return Div(cx->a)->W(400)->H(400)->Child(
            MessageScroller::New(cx, StrL("messages"), self->state, &Row,
                                 nullptr)
                ->Scrollbar(false)
                ->JumpButton(false)
                ->WithListStyle(list, StyleFieldPad)
                ->WithRowStyle(row, StyleFieldPad)
                ->IntoEl());
    }
};

static float PaddedExtent(App* app, float listTop, float listBottom) {
    Entity<PaddedScrollerView> view = EntityNew<PaddedScrollerView>(app);
    PaddedScrollerView* self = view.Get(app);
    self->state = EntityNewState<MessageScrollerState>(app);
    MessageScrollerState::Init(self->state.Get(app), 10);
    self->listTop = listTop;
    self->listBottom = listBottom;
    Window* win = TestWindowOpen(app, view, 400, 400, 1);
    TestDraw(win);
    return self->state.Get(app)->handle.contentSize;
}

static void ACustomListPaddingRidesOnTheFirstAndTheLastRow() {
    App* app = TestAppNew();
    component::Init(app);
    float first = PaddedExtent(app, 20, 40);
    float second = PaddedExtent(app, 20, 20);
    float third = PaddedExtent(app, 40, 20);
    utassertnear(first - second, 20.f);
    utassertnear(third - second, 20.f);
    TestAppFree(app);
}

struct ScrollNotes {
    int seen = 0;
    static void On(ScrollNotes* self, Ctx*, const EntityId*) { self->seen++; }
};

// scrolling_notifies_observers_only_when_the_scrolled_state_changes.
static void ScrollingNotifiesOnlyWhenTheScrolledStateChanges() {
    App* app = TestAppNew();
    Entity<MessageScrollerState> state =
        EntityNewState<MessageScrollerState>(app);
    MessageScrollerState* st = state.Get(app);
    MessageScrollerState::Init(st, 40);
    st->handle.contentSize = 2000;
    st->handle.viewport = 300;
    st->handle.offset = 1700;
    st->followTail = true;
    Entity<ScrollNotes> notes = EntityNewState<ScrollNotes>(app);
    ObserveTo(app, state, notes, &ScrollNotes::On);
    Ctx cx = {app, nullptr, nullptr, state.id};
    ScrollEvent ev = {};
    ev.offsetY = 100;
    MessageScrollerState::OnScroll(st, &cx, &ev);
    utassert(notes.Get(app)->seen == 1);
    utassert(st->IsScrolledUp());
    utassert(!st->IsFollowingTail());
    for (int i = 0; i < 20; i++) {
        ev.offsetY = 100.f + (float)i;
        MessageScrollerState::OnScroll(st, &cx, &ev);
    }
    utassert(notes.Get(app)->seen == 1);
    ev.offsetY = 1700;
    MessageScrollerState::OnScroll(st, &cx, &ev);
    utassert(notes.Get(app)->seen == 2);
    utassert(st->IsFollowingTail());
    TestAppFree(app);
}

struct FadeTranscript {
    Entity<MessageScrollerState> state;

    static El* Row(void*, Ctx* cx, int) { return Div(cx->a)->H(40)->W(kFill); }

    static El* Render(FadeTranscript* self, Ctx* cx) {
        return Div(cx->a)
            ->SizeFull()
            ->Child(MessageScroller::New(cx, StrL("messages"), self->state,
                                         &Row, nullptr)
                        ->Scrollbar(false)
                        ->JumpButton(false)
                        ->WithBottomFade(Rgb(255, 255, 255))
                        ->IntoEl());
    }
};

static Entity<MessageScrollerState> OpenedAt(App* app, int at) {
    Entity<MessageScrollerState> state =
        EntityNewState<MessageScrollerState>(app);
    MessageScrollerState* st = state.Get(app);
    MessageScrollerState::Init(st, 300);
    if (at >= 0) {
        st->ScrollToItem(nullptr, at);
    }
    return state;
}

// message_scroller.rs
// a_new_transcript_shows_its_bottom_fade_from_the_first_frame and
// the_bottom_fade_goes_at_the_end.
static void ANewTranscriptShowsItsBottomFadeFromTheFirstFrame() {
    App* app = TestAppNew();
    component::Init(app);
    Entity<FadeTranscript> view = EntityNew<FadeTranscript>(app);
    FadeTranscript* self = view.Get(app);
    self->state = OpenedAt(app, 100);
    Window* win = TestWindowOpen(app, view, 400, 400);
    MessageScrollerState* st = self->state.Get(app);
    utassert(st && !st->unsettled);
    utassertnear(st->bottomFadeOpacity, 1.f);
    TestDraw(win);
    utassertnear(st->bottomFadeOpacity, 1.f);

    self->state = OpenedAt(app, -1);
    NotifyEntity(app, view.id, win);
    TestDraw(win);
    st = self->state.Get(app);
    utassert(st && !st->unsettled);
    utassertnear(st->bottomFadeOpacity, 0.f);

    self->state = OpenedAt(app, 100);
    NotifyEntity(app, view.id, win);
    TestDraw(win);
    st = self->state.Get(app);
    utassertnear(st->bottomFadeOpacity, 1.f);

    st->ScrollToEnd(nullptr);
    for (int i = 0; i < 30; i++) {
        TestRunUntilParked(app);
        TestDraw(win);
        TestAdvanceClock(app, 20);
    }
    utassertnear(st->bottomFadeOpacity, 0.f);
    TestAppFree(app);
}

void TestMessageScroller() {
    TestSuite("message_scroller");
    TheStateSplicesScrollsAndFollowsItsTail();
    ASpliceKeepsTheSurvivingRowHeights();
    TheBuilderCarriesEveryOption();
    AScrollerWithoutAHeightFillsItsBox();
    TheLogicalScrollTopReportsTheRowAtTheTop();
    ABottomAlignedShortTranscriptEndsAtTheBottom();
    ABottomAlignedListReportsItsEndAsTheRowCount();
    ScrollToOffsetRestoresASavedPosition();
    AUniformItemHeightSizesRowsNotYetRendered();
    RowsPutInTakeTheUniformItemHeight();
    ASpliceInPlaceOrAtTheFollowedTailHandsOverNoHint();
    ASpliceAtTheEndOfABottomAlignedListHintsOnlyRowsAboveTheView();
    AHintedSpliceKeepsTheReaderInPlace();
    TheScrollbarDragRangeReachesTheEndOfTheContent();
    ACustomListPaddingRidesOnTheFirstAndTheLastRow();
    ScrollingNotifiesOnlyWhenTheScrolledStateChanges();
    ANewTranscriptShowsItsBottomFadeFromTheFirstFrame();
}
