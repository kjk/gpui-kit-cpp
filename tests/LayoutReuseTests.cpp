/* The taffy tree carried across frames, and what reconciling it has to get
 * right.
 *
 * The tree is rebuilt as elements every frame and reconciled against the
 * nodes of the last one by position, so what a frame costs is only what
 * actually changed. What it must never cost is a frame laid out wrong: a
 * node that ends up detached is never laid out at all, and everything under
 * it writes back a zero rectangle — a page drawn as nothing, and left that
 * way until the next thing that happens to redraw. */

#include "Test.h"

using namespace gpui;

// A child whose *kind* changed cannot keep the node: the reconcile builds a
// new one and puts it where the old one sat. Taking the old one out first
// would shorten the parent's child list under the index the new one is about
// to be written at — and where that index was the last, the new subtree is
// never attached and never laid out.
static void AChildOfAnotherKindIsStillLaidOut() {
    TestSuite("layout reuse");
    LayoutCache* lc = LayoutCacheNew();
    Arena* a = ArenaNew();

    // A parent with one child, which is what makes the index the last one.
    El* first = Div(a)->FlexCol()->W(kFill)->H(kFill);
    first->Child(Div(a)->W(100)->H(20));
    LayoutEl(nullptr, first, 0, 0, 400, 300, 14, Rgba{}, lc);
    utassert(first->first->w == 100 && first->first->h == 20);

    // The same position, a different kind of element: an icon measures a
    // constant, so its size says whether it was laid out at all.
    a->Reset();
    El* second = Div(a)->FlexCol()->W(kFill)->H(kFill);
    second->Child(IconEl(a, IconName::Check, 16));
    LayoutEl(nullptr, second, 0, 0, 400, 300, 14, Rgba{}, lc);
    utassert(second->first->w == 16 && second->first->h == 16);

    // And back the other way, which is the same swap in reverse.
    a->Reset();
    El* third = Div(a)->FlexCol()->W(kFill)->H(kFill);
    third->Child(Div(a)->W(120)->H(24));
    LayoutEl(nullptr, third, 0, 0, 400, 300, 14, Rgba{}, lc);
    utassert(third->first->w == 120 && third->first->h == 24);

    ArenaDelete(a);
    LayoutCacheFree(lc);
}

// A whole subtree replaced at once — a page switch, which is where this was
// found. Every box in the new page has to have a size.
static void APageSwitchLaysOutEveryBox() {
    LayoutCache* lc = LayoutCacheNew();
    Arena* a = ArenaNew();

    El* page = Div(a)->FlexCol()->W(kFill)->H(kFill);
    page->Child(
        Div(a)->FlexCol()->W(kFill)->Child(IconEl(a, IconName::Check, 16)));
    LayoutEl(nullptr, page, 0, 0, 400, 300, 14, Rgba{}, lc);

    // The next frame's page is deeper and wider than the one before it: the
    // reconcile keeps the top of the tree and builds the rest.
    a->Reset();
    El* other = Div(a)->FlexCol()->W(kFill)->H(kFill);
    El* row = Div(a)->FlexRow()->W(kFill)->H(40);
    for (int i = 0; i < 4; i++) {
        row->Child(Div(a)->W(50)->H(20));
    }
    other->Child(row);
    other->Child(Div(a)->W(80)->H(30));
    LayoutEl(nullptr, other, 0, 0, 400, 300, 14, Rgba{}, lc);

    utassert(row->w == 400 && row->h == 40);
    int n = 0;
    for (El* c = row->first; c; c = c->next) {
        utassert(c->w == 50 && c->h == 20);
        utassert(c->x == 50.f * n);
        n++;
    }
    utassert(n == 4);
    utassert(other->first->next->w == 80 && other->first->next->h == 30);

    ArenaDelete(a);
    LayoutCacheFree(lc);
}

// A parent that only *loses* a child changes in no other way, so nothing
// restyles it and nothing remeasures it. Taking a child out does not dirty a
// node in taffy — Rust's `remove` does not either, because Rust's callers
// reach for `set_children`, which does — so the reconcile has to say so
// itself, or the parent keeps the height it had when the child was there.
static void AParentThatLostAChildShrinks() {
    LayoutCache* lc = LayoutCacheNew();
    Arena* a = ArenaNew();

    // Inside a root, because a root is stretched to the space it was given
    // and would say nothing about its own content.
    El* root = Div(a)->FlexCol()->W(kFill)->H(kFill);
    El* column = Div(a)->FlexCol()->W(200);
    for (int i = 0; i < 3; i++) {
        column->Child(Div(a)->W(kFill)->H(20));
    }
    root->Child(column);
    LayoutEl(nullptr, root, 0, 0, 400, 300, 14, Rgba{}, lc);
    utassert(column->h == 60);

    a->Reset();
    El* root2 = Div(a)->FlexCol()->W(kFill)->H(kFill);
    El* shorter = Div(a)->FlexCol()->W(200);
    for (int i = 0; i < 2; i++) {
        shorter->Child(Div(a)->W(kFill)->H(20));
    }
    root2->Child(shorter);
    LayoutEl(nullptr, root2, 0, 0, 400, 300, 14, Rgba{}, lc);
    utassert(shorter->h == 40);
    utassert(LayoutCacheNodeCount(lc) < 10);

    ArenaDelete(a);
    LayoutCacheFree(lc);
}

// A virtualized column: a spacer, a window of rows, a spacer. Scrolling
// slides the window. The taffy tree must not grow — that was the editor's
// scroll leak, InsertNode allocating a NodeData for every newly visible row
// and never recycling the one that scrolled off.
//
// Rows are nested the way the editor's line-number band is (gutter + pane +
// text), so a spacer becoming a row is a whole subtree, not a leaf. That is
// the InsertNode stack scrolling still produced: LayoutSync AddChild of a
// band, then LayoutBuild of its children.
static El* SlidingRow(Arena* a) {
    El* band = Div(a)->FlexRow()->W(kFill)->H(20);
    band->Child(Div(a)->W(40)->Child(TextEl(a, StrL("1"))));
    band->Child(Div(a)->Flex1()->Child(TextEl(a, StrL("row"))));
    return band;
}

static El* SlidingList(Arena* a, int first, int visible, int total) {
    El* col = Div(a)->FlexCol()->W(kFill);
    if (first > 0) {
        col->Child(Div(a)->W(kFill)->H((float)first * 20));
    }
    for (int i = 0; i < visible; i++) {
        col->Child(SlidingRow(a));
    }
    int end = first + visible;
    if (end < total) {
        col->Child(Div(a)->W(kFill)->H((float)(total - end) * 20));
    }
    return Div(a)->FlexCol()->W(kFill)->H(kFill)->Child(col);
}

static void ASlidingWindowDoesNotGrowTheTaffyTree() {
    LayoutCache* lc = LayoutCacheNew();
    Arena* a = ArenaNew();
    const int kVisible = 10;
    const int kTotal = 80;
    int live = 0;
    int peakSlots = 0;
    for (int first = 0; first < 40; first++) {
        a->Reset();
        El* root = SlidingList(a, first, kVisible, kTotal);
        LayoutEl(nullptr, root, 0, 0, 400, 300, 14, Rgba{}, lc);
        int now = LayoutCacheNodeCount(lc);
        int slots = LayoutCacheSlotCount(lc);
        if (slots > peakSlots) {
            peakSlots = slots;
        }
        if (first == 1) {
            // first=0 has no top spacer; first>=1 does, and the bottom
            // spacer is there until the window hits the end.
            live = now;
        }
        if (first > 1) {
            utassert(now == live);
        }
    }
    utassert(live > 0);
    utassert(peakSlots > 0);

    // Back to the top: the spacer at index 0 becomes a row, and the last
    // row becomes a spacer. Building that row before dropping the last
    // one is what InsertNode'd a NodeData on every scroll-up — live count
    // stayed flat (the extras were freed at the end of the pass) while
    // the slot array kept growing.
    for (int first = 39; first >= 0; first--) {
        a->Reset();
        El* root = SlidingList(a, first, kVisible, kTotal);
        LayoutEl(nullptr, root, 0, 0, 400, 300, 14, Rgba{}, lc);
        if (first > 0) {
            utassert(LayoutCacheNodeCount(lc) == live);
        }
        utassert(LayoutCacheSlotCount(lc) <= peakSlots);
    }

    // Down again: the free list must absorb the same swap.
    for (int first = 0; first < 40; first++) {
        a->Reset();
        El* root = SlidingList(a, first, kVisible, kTotal);
        LayoutEl(nullptr, root, 0, 0, 400, 300, 14, Rgba{}, lc);
        if (first > 0) {
            utassert(LayoutCacheNodeCount(lc) == live);
        }
        utassert(LayoutCacheSlotCount(lc) <= peakSlots);
    }

    ArenaDelete(a);
    LayoutCacheFree(lc);
}

static void ASecondIdenticalFrameMakesNoNodes() {
    LayoutCache* lc = LayoutCacheNew();
    Arena* a = ArenaNew();
    El* first = Div(a)->FlexCol()->W(kFill)->H(kFill);
    first->Child(Div(a)->W(100)->H(20)->Child(TextEl(a, StrL("a"))));
    first->Child(Div(a)->W(100)->H(20)->Child(TextEl(a, StrL("b"))));
    LayoutEl(nullptr, first, 0, 0, 400, 300, 14, Rgba{}, lc);
    int live = LayoutCacheNodeCount(lc);
    utassert(LayoutCacheLastStats(lc).made > 0);

    a->Reset();
    El* second = Div(a)->FlexCol()->W(kFill)->H(kFill);
    second->Child(Div(a)->W(100)->H(20)->Child(TextEl(a, StrL("a"))));
    second->Child(Div(a)->W(100)->H(20)->Child(TextEl(a, StrL("b"))));
    LayoutEl(nullptr, second, 0, 0, 400, 300, 14, Rgba{}, lc);
    utassert(LayoutCacheNodeCount(lc) == live);
    utassert(LayoutCacheLastStats(lc).made == 0);

    ArenaDelete(a);
    LayoutCacheFree(lc);
}

// gpui/src/window.rs invalidates the retained layout when the scale changes.
static void AScaleChangeRebuildsTheRetainedLayout() {
    LayoutCache* lc = LayoutCacheNew();
    Arena* a = ArenaNew();
    PaintCtx ctx;
    const float dpis[] = {96.0f, 96.0f, 144.0f, 144.0f, 96.0f};
    const int made[] = {2, 0, 2, 0, 2};
    for (int i = 0; i < dimofi(dpis); i++) {
        a->Reset();
        ctx.dpi = dpis[i];
        TextMeasBeginFrame(&ctx);
        El* root = Div(a)->FlexCol()->Child(Div(a)->W(80)->H(20));
        LayoutEl(&ctx, root, 0, 0, 400, 300, 14, Rgba{}, lc);
        utassert(LayoutCacheLastStats(lc).made == made[i]);
        utassertnear(root->first->w, 80.0f);
        utassertnear(root->first->h, 20.0f);
    }
    TextMeasClear(&ctx);
    ArenaDelete(a);
    LayoutCacheFree(lc);
}

static void AFixedOverlayIsReusedNotRebuilt() {
    LayoutCache* lc = LayoutCacheNew();
    Arena* a = ArenaNew();
    int live = 0;
    for (int f = 0; f < 12; f++) {
        a->Reset();
        El* root = Div(a)->FlexCol()->W(kFill)->H(kFill);
        root->Child(Div(a)->W(kFill)->H(20)->Child(TextEl(a, StrL("row"))));
        root->Child(Div(a)->Fixed()->Left(0)->Top(0)->W(40)->H(20)->Child(
            TextEl(a, StrL("tip"))));
        LayoutEl(nullptr, root, 0, 0, 400, 300, 14, Rgba{}, lc);
        if (f == 1) {
            live = LayoutCacheNodeCount(lc);
        }
        if (f > 1) {
            utassert(LayoutCacheLastStats(lc).made == 0);
            utassert(LayoutCacheNodeCount(lc) == live);
        }
    }
    utassert(live > 0);

    ArenaDelete(a);
    LayoutCacheFree(lc);
}

static void AKindChangeRecyclesBeforeBuilding() {
    LayoutCache* lc = LayoutCacheNew();
    Arena* a = ArenaNew();
    int peak = 0;
    for (int f = 0; f < 24; f++) {
        a->Reset();
        El* root = Div(a)->FlexCol()->W(kFill)->H(kFill);
        El* col = Div(a)->FlexCol()->W(kFill);
        for (int i = 0; i < 8; i++) {
            if ((f + i) % 2 == 0) {
                col->Child(TextEl(a, StrL("x")));
            } else {
                col->Child(Div(a)
                               ->W(kFill)
                               ->H(16)
                               ->Child(TextEl(a, StrL("a")))
                               ->Child(TextEl(a, StrL("b"))));
            }
        }
        root->Child(col);
        LayoutEl(nullptr, root, 0, 0, 400, 300, 14, Rgba{}, lc);
        int n = LayoutCacheNodeCount(lc);
        if (n > peak) {
            peak = n;
        }
    }
    // 8 nested rows (3 nodes each) plus wrappers, not 8 × 24 frames.
    utassert(peak < 50);

    ArenaDelete(a);
    LayoutCacheFree(lc);
}

// __layout_reuse=off is the rust-shaped path: rebuild the taffy tree every
// frame. An identical second tree then still makes nodes.
static void ReuseOffRebuildsEveryFrame() {
    LayoutReuseTakeArg(StrL("__layout_reuse=off"));
    utassert(!LayoutReuseOn());

    LayoutCache* lc = LayoutCacheNew();
    Arena* a = ArenaNew();
    El* first = Div(a)->FlexCol()->W(kFill)->H(kFill);
    first->Child(Div(a)->W(100)->H(20)->Child(TextEl(a, StrL("a"))));
    LayoutEl(nullptr, first, 0, 0, 400, 300, 14, Rgba{}, lc);
    utassert(LayoutCacheLastStats(lc).made > 0);
    utassert(LayoutCacheLastStats(lc).allocs > 0);
    int slots = LayoutCacheSlotCount(lc);

    a->Reset();
    El* second = Div(a)->FlexCol()->W(kFill)->H(kFill);
    second->Child(Div(a)->W(100)->H(20)->Child(TextEl(a, StrL("a"))));
    LayoutEl(nullptr, second, 0, 0, 400, 300, 14, Rgba{}, lc);
    utassert(LayoutCacheLastStats(lc).made > 0);
    utassert(LayoutCacheLastStats(lc).allocs == 0);
    utassert(LayoutCacheSlotCount(lc) == slots);

    ArenaDelete(a);
    LayoutCacheFree(lc);
    LayoutReuseTakeArg(StrL("__layout_reuse=on"));
    utassert(LayoutReuseOn());
}

// What a virtual list does at prepaint: lay out a row of its own, from inside
// the write-back of the frame.
static void LayOutARowAtPrepaint(PaintCtx* ctx, El*, void* user) {
    Arena* a = (Arena*)user;
    El* row = Div(a)->W(100)->H(20)->Child(TextEl(a, StrL("row")));
    LayoutEl(ctx, row, 0, 0, 100, 20, 14, Rgba{}, nullptr);
}

// A layout nested in the write-back starts the fixed elements over; the
// frame's own fixed overlay — a dialog over a page with a list in it — still
// has to get its box.
static void AFixedOverlayOutlivesANestedLayout() {
    LayoutCache* lc = LayoutCacheNew();
    Arena* a = ArenaNew();
    El* root = Div(a)->FlexCol()->W(kFill)->H(kFill);
    El* list = Div(a)->W(kFill)->H(40);
    list->prePaint = &LayOutARowAtPrepaint;
    list->customUser = a;
    root->Child(list);
    El* overlay = Div(a)->Fixed()->Left(10)->Top(10)->W(40)->H(20);
    root->Child(overlay);
    LayoutEl(nullptr, root, 0, 0, 400, 300, 14, Rgba{}, lc);
    utassert(overlay->w == 40 && overlay->h == 20);
    utassert(overlay->x == 10 && overlay->y == 10);

    ArenaDelete(a);
    LayoutCacheFree(lc);
}

// gpui-fast's retained layout: a measured leaf whose content moved is asked
// again the questions taffy asked it since it was last dirtied, and stays
// clean when every answer is the same — a price ticking in a table cell does
// not lay the table out again. Whatever it answers, the boxes around it must
// come out where a full layout would put them.
struct TickerView {
    Str price = StrL("1.25");
    Bounds priceBox = {};
    Bounds markerBox = {};
    static El* Render(TickerView* self, Ctx* cx) {
        // Monospace, so a price of the same length is the same width in any
        // face on any platform.
        return Div(cx->a)
            ->FlexRow()
            ->ItemsStart()
            ->Pad(10)
            ->Child(
                TextEl(cx->a, self->price)->Mono()->BoundsOut(&self->priceBox))
            ->Child(Div(cx->a)->W(10)->H(10)->BoundsOut(&self->markerBox));
    }
};

static void AnUnchangedAnswerKeepsTheNodeClean() {
    App* app = TestAppNew();
    Entity<TickerView> view = EntityNew<TickerView>(app);
    Window* win = TestWindowOpen(app, view, 400, 200);
    TickerView* v = view.Get(app);
    TestDraw(win);
    TestDraw(win);
    LayoutCacheStats s = LayoutCacheLastStats(win->layout);
    utassert(s.remeasured == 0 && s.remeasureHeld == 0);
    float markerX = v->markerBox.x;
    utassert(markerX > v->priceBox.x);

    // A tick: new digits, the same answers, so the node stays clean and
    // everything after it stays where it was.
    v->price = StrL("1.26");
    TestDraw(win);
    s = LayoutCacheLastStats(win->layout);
    utassert(s.remeasured == 0 && s.remeasureHeld == 1);
    utassert(v->markerBox.x == markerX);
    utassert(v->markerBox.x == v->priceBox.x + v->priceBox.w);

    // A longer price is a different answer: dirtied, and the box after it
    // moves to the new edge.
    v->price = StrL("10.26");
    TestDraw(win);
    s = LayoutCacheLastStats(win->layout);
    utassert(s.remeasured == 1 && s.remeasureHeld == 0);
    utassert(v->markerBox.x > markerX);
    utassert(v->markerBox.x == v->priceBox.x + v->priceBox.w);
    TestAppFree(app);
}

// A virtual list's rows keep their layout caches by index (LayoutRowCache).
// Scrolled frame by frame while its cells tick — some ticks the same width,
// some not, a wrapped cell among them — every row must come out where laying
// it out from nothing puts it.
static const int kRowCacheRows = 300;

struct RowCacheView {
    VirtualListScrollHandle handle;
    int tick = 0;
    Bounds boxes[kRowCacheRows] = {};
    static El* Row(void* user, Ctx* cx, int ix) {
        auto* self = (RowCacheView*)user;
        int t = self->tick;
        // A same-width tick on even frames, a wider or narrower one on odd.
        TempStr price = (t & 1) ? fmt("%d.%d", ix, (t * 7 + ix) % 1000)
                                : fmt("%d.%d", ix, (t * 7 + ix) % 10);
        TempStr note =
            fmt("note %d grows %s", ix,
                (t + ix) % 3 == 0 ? StrL("a little longer than before")
                                  : StrL("short"));
        return Div(cx->a)
            ->FlexRow()
            ->ItemsStart()
            ->Gap(4)
            ->Child(TextEl(cx->a, StrDup(cx->a, price)))
            ->Child(Div(cx->a)->W(90)->Child(TextEl(cx->a, StrDup(cx->a, note))
                                                 ->Wrap()))
            ->Child(Div(cx->a)->W(6)->H(6)->BoundsOut(&self->boxes[ix]));
    }
    static El* Render(RowCacheView* self, Ctx* cx) {
        VirtualListOpts o;
        o.count = kRowCacheRows;
        o.rowH = 40;
        o.viewW = 300;
        o.viewH = 200;
        o.handle = &self->handle;
        o.row = &RowCacheView::Row;
        o.user = self;
        return Div(cx->a)->Child(VirtualList::New(cx, StrL("rows"), o));
    }
};

// Each frame's visible rows' boxes, in order, for the whole history.
static void RowCacheHistory(Vec<Bounds>& out, int* maxCaches) {
    App* app = TestAppNew();
    Entity<RowCacheView> view = EntityNew<RowCacheView>(app);
    Window* win = TestWindowOpen(app, view, 400, 300);
    RowCacheView* v = view.Get(app);
    *maxCaches = 0;
    for (int f = 0; f < 90; f++) {
        v->tick = f;
        // Forward, back over rows it showed, and a jump past them.
        float offset = f < 40 ? f * 23.f : f < 60 ? (80 - f) * 23.f : 4000.f;
        v->handle.offset = offset;
        for (int i = 0; i < kRowCacheRows; i++) {
            v->boxes[i] = Bounds{-1, -1, -1, -1};
        }
        TestDraw(win);
        for (int i = 0; i < kRowCacheRows; i++) {
            if (v->boxes[i].w >= 0) {
                VecAppend(out, v->boxes[i]);
            }
        }
        if (len(win->rowLayouts) > *maxCaches) {
            *maxCaches = len(win->rowLayouts);
        }
    }
    TestAppFree(app);
}

static void ListRowsKeptByIndexLayOutAsFromNothing() {
    Vec<Bounds> kept;
    Vec<Bounds> fresh;
    int keptCaches = 0;
    int freshCaches = 0;
    RowCacheHistory(kept, &keptCaches);
    LayoutReuseTakeArg(StrL("__layout_reuse=off"));
    RowCacheHistory(fresh, &freshCaches);
    LayoutReuseTakeArg(StrL("__layout_reuse=on"));
    utassert(len(kept) > 90 * 4);
    utassert(len(kept) == len(fresh));
    int differ = 0;
    for (int i = 0; i < len(kept) && i < len(fresh); i++) {
        Bounds a = kept[i];
        Bounds b = fresh[i];
        if (fabsf(a.x - b.x) > 0.01f || fabsf(a.y - b.y) > 0.01f ||
            fabsf(a.w - b.w) > 0.01f || fabsf(a.h - b.h) > 0.01f) {
            differ++;
        }
    }
    utassert(differ == 0);
    // A cache per row on screen and the ones scrolled past, not per row.
    utassert(keptCaches > 0 && keptCaches < kRowCacheRows);
    VecReset(kept);
    VecReset(fresh);
}

// Window::layout_bounds adds the element offset rounded to a device pixel, so
// a scrolled box's content moves by whole ones while the offset stays exact.
static void ScrolledContentIsPlacedOnDevicePixels() {
    struct Case {
        float dpi, scroll, painted;
    };
    const Case cases[] = {{96, 77.7f, 78},     {96, 10.4f, 10},
                          {96, 10.5f, 10},     {192, 77.7f, 77.5f},
                          {120, 77.7f, 77.6f}, {96, 0, 0}};
    for (const Case& c : cases) {
        LayoutCache* lc = LayoutCacheNew();
        Arena* a = ArenaNew();
        PaintCtx paint = {};
        paint.dpi = c.dpi;
        El* box = Div(a)->FlexCol()->W(100)->H(100)->ClipY()->ScrollY(c.scroll);
        El* child = Div(a)->W(100)->H(1000)->Shrink0();
        El* pinned = Div(a)->Absolute()->Left(0)->Top(5)->W(10)->H(10);
        box->Child(child)->Child(pinned);
        LayoutEl(&paint, box, 0, 20, 100, 100, 14, Rgba{}, lc);
        utassert(box->scrollY == c.scroll);
        utassertnear(child->y, 20 - c.painted);
        utassertnear(box->PhysicalScrollY(&paint), c.painted);
        utassert(pinned->y == 25);
        LayoutSetScrollY(&paint, box, 33.3f);
        utassert(box->scrollY == 33.3f);
        utassertnear(child->y, 20 - SnapToDevice(33.3f, c.dpi / 96.f));
        ArenaDelete(a);
        LayoutCacheFree(lc);
    }
    // A Retina window counts in points and has two pixels to one.
    PaintCtx retina = {};
    retina.dpi = 96;
    retina.deviceScale = 2;
    utassertnear(ScrollPainted(&retina, 10.4f), 10.5f);
    // Past 2^23 every float is whole, and rounding must not move it.
    utassert(SnapToDevice(8388609.f, 1) == 8388609.f);
}

void TestLayoutReuse() {
    AFixedOverlayOutlivesANestedLayout();
    AChildOfAnotherKindIsStillLaidOut();
    APageSwitchLaysOutEveryBox();
    AParentThatLostAChildShrinks();
    ASlidingWindowDoesNotGrowTheTaffyTree();
    ASecondIdenticalFrameMakesNoNodes();
    AScaleChangeRebuildsTheRetainedLayout();
    AFixedOverlayIsReusedNotRebuilt();
    AKindChangeRecyclesBeforeBuilding();
    ReuseOffRebuildsEveryFrame();
    AnUnchangedAnswerKeepsTheNodeClean();
    ListRowsKeptByIndexLayOutAsFromNothing();
    ScrolledContentIsPlacedOnDevicePixels();
}
