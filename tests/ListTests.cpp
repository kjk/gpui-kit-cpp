/* Ported from crates/ui/src/list/list.rs and list/cache.rs.
 *
 * Rust binds up, down, enter, secondary-enter and escape in the "List" key
 * context and hangs an on_action off each; this walks a chord in through the
 * keymap and pins what the list makes of it. The moves themselves
 * are rows_cache.next / .prev, which wrap at both ends and start from the
 * first or the last row when nothing is selected. The row walk here is over a
 * flat count rather than an IndexPath through sections, so the section
 * headers a Rust cache steps over have nothing to step over here. */

#include "Test.h"

// The chord, resolved in the list's context, read as what the list does.
static ListKeyAction ForChord(const char* spec) {
    ListInitKeys();
    KeyChord c = {};
    utassert(KeyChordParse(Str(spec), &c));
    uint32_t ctx = KeyContextOf(ListContext());
    KeyMatch m = KeymapMatch(c, &ctx, 1);
    return ListActionOf(m.action, m.arg);
}

static void TheKeyTable() {
    utassert(ForChord("up").action == ListAction::SelectPrev);
    utassert(ForChord("down").action == ListAction::SelectNext);
    utassert(ForChord("pageup").action == ListAction::SelectPageUp);
    utassert(ForChord("pagedown").action == ListAction::SelectPageDown);
    utassert(ForChord("enter").action == ListAction::Confirm);
    utassert(ForChord("escape").action == ListAction::Cancel);
    utassert(ForChord("space").action == ListAction::None);
    utassert(ForChord("tab").action == ListAction::None);

    // `Confirm { secondary }` is bound twice: to enter and to
    // secondary-enter, and the two differ only in what the action carries.
    // The flag is the binding's `arg`, which the matcher hands back.
    utassert(!ForChord("enter").secondary);
    ListKeyAction sec = ForChord("secondary-enter");
    utassert(sec.action == ListAction::Confirm && sec.secondary);
    utassert(!ForChord("down").secondary);
}

static void NextAndPrevWrap() {
    ListState s;
    s.count = 3;

    // next(None) is the first row, prev(None) the last.
    utassert(ListNextIndex(&s) == 0);
    utassert(ListPrevIndex(&s) == 2);

    s.selected = 0;
    utassert(ListNextIndex(&s) == 1);
    utassert(ListPrevIndex(&s) == 2);

    s.selected = 2;
    utassert(ListNextIndex(&s) == 0);
    utassert(ListPrevIndex(&s) == 1);
}

static void AnEmptyListHasNowhereToGo() {
    ListState s;
    s.count = 0;
    utassert(ListNextIndex(&s) == -1);
    utassert(ListPrevIndex(&s) == -1);
}

// list/cache.rs: next_from_nothing_skips_empty_leading_sections.
static void NextFromNothingSkipsEmptyLeadingSections() {
    ListState state;
    const int emptyLeading[] = {0, 2, 1};
    ListSetSections(&state, emptyLeading, dimofi(emptyLeading), true, true);
    utassert(ListIndexPathOf(&state, ListNextIndex(&state)) == IndexPathNew(0)
                                                                   .Section(1));

    const int allPopulated[] = {2, 1};
    ListSetSections(&state, allPopulated, dimofi(allPopulated), true, true);
    utassert(ListIndexPathOf(&state, ListNextIndex(&state)) == IndexPathNew(0));
}

static void TheFlattenedRowsAreHeaderItemsFooter() {
    ListState s;
    const int counts[] = {2, 3};
    ListSetSections(&s, counts, 2, true, true);
    // Two sections of two and three items, each with a header and a footer.
    utassert(s.count == 5);
    utassert(ListRowCount(&s) == 9);

    ListRow r = ListRowAt(&s, 0);
    utassert(r.kind == ListRowKind::SectionHeader && r.section == 0);
    r = ListRowAt(&s, 1);
    utassert(r.kind == ListRowKind::Entry && r.section == 0 && r.row == 0 &&
             r.entry == 0);
    r = ListRowAt(&s, 3);
    utassert(r.kind == ListRowKind::SectionFooter && r.section == 0);
    r = ListRowAt(&s, 4);
    utassert(r.kind == ListRowKind::SectionHeader && r.section == 1);
    r = ListRowAt(&s, 5);
    // The second section's first item carries on the item numbering, which is
    // what the selection is kept as.
    utassert(r.kind == ListRowKind::Entry && r.section == 1 && r.row == 0 &&
             r.entry == 2);
    r = ListRowAt(&s, 8);
    utassert(r.kind == ListRowKind::SectionFooter && r.section == 1);

    // And back the other way.
    utassert(ListRowOfEntry(&s, 0) == 1);
    utassert(ListRowOfEntry(&s, 2) == 5);
    utassert(ListRowOfEntry(&s, 4) == 7);
    utassert(ListRowOfEntry(&s, 5) == -1);
}

static void AnEmptySectionTakesItsHeaderWithIt() {
    ListState s;
    const int counts[] = {2, 0, 1};
    ListSetSections(&s, counts, 3, true, true);
    // The middle section contributes nothing at all — not even its header and
    // footer, which is what Rust's cache skips.
    utassert(s.count == 3);
    utassert(ListRowCount(&s) == 4 + 3);
    ListRow r = ListRowAt(&s, 4);
    utassert(r.kind == ListRowKind::SectionHeader && r.section == 2);
    utassert(ListRowOfEntry(&s, 2) == 5);
}

static void AListWithNoSectionsIsOneSection() {
    ListState s;
    ListSetCount(&s, 4);
    utassert(s.count == 4);
    // No header, no footer: a row is an item and nothing else.
    utassert(ListRowCount(&s) == 4);
    ListRow r = ListRowAt(&s, 2);
    utassert(r.kind == ListRowKind::Entry && r.entry == 2);
    utassert(ListRowOfEntry(&s, 3) == 3);
    // A row past the end is not an item.
    utassert(ListRowAt(&s, 9).entry == -1);
}

static void LoadMoreAsksNearTheEnd() {
    ListState s;
    ListSetCount(&s, 100);
    s.loadMoreThreshold = 20;
    // Nothing to load: the delegate said there is no more.
    utassert(!ListShouldLoadMore(&s, 95));
    s.hasMore = true;
    utassert(!ListShouldLoadMore(&s, 40));
    utassert(ListShouldLoadMore(&s, 80));
    utassert(ListShouldLoadMore(&s, 100));
    // A list already loading does not ask twice.
    s.loading = true;
    utassert(!ListShouldLoadMore(&s, 100));
}

// RowsCache::prepare_if_needed: a size per flattened row, taken from the
// three that were measured. A header is not an item.s height and neither is
// a footer, which is why `v_virtual_list` takes a vector rather than one
// number.
static void EachRowKindKeepsItsOwnHeight() {
    ListState s;
    int counts[2] = {2, 1};
    ListSetSections(&s, counts, 2, true, true);
    // header, two items, footer, then header, one item, footer.
    utassert(ListRowCount(&s) == 7);
    ListPrepareRowHeights(&s, 36, 24, 20);
    const float* h = ListRowHeights(&s);
    utassert(h != nullptr);
    utassertnear(h[0], 24.f);
    utassertnear(h[1], 36.f);
    utassertnear(h[2], 36.f);
    utassertnear(h[3], 20.f);
    utassertnear(h[4], 24.f);
    utassertnear(h[5], 36.f);
    utassertnear(h[6], 20.f);
    // The whole list is what the virtual list scrolls against.
    utassertnear(VirtualListContentSize(h, 7),
                 24 + 36 + 36 + 20 + 24 + 36 + 20);
}

// need_update: the same sections measured the same way rebuild nothing, and a
// measure that moved rebuilds all of it.
static void TheHeightsAreRebuiltOnlyWhenSomethingMoved() {
    ListState s;
    ListSetCount(&s, 3);
    ListPrepareRowHeights(&s, 32, 0, 0);
    const float* first = ListRowHeights(&s);
    utassert(first != nullptr);
    utassertnear(first[0], 32.f);
    ListPrepareRowHeights(&s, 32, 0, 0);
    utassertnear(ListRowHeights(&s)[0], 32.f);
    // A row that measured taller takes every row with it.
    ListPrepareRowHeights(&s, 40, 0, 0);
    utassertnear(ListRowHeights(&s)[2], 40.f);
    utassertnear(s.rowH, 40.f);
}

// Before anything has been measured there are no per-row heights at all, and
// the list falls back to the one it starts at.
static void AListThatHasNotMeasuredHasNoHeights() {
    ListState s;
    ListSetCount(&s, 4);
    utassert(ListRowHeights(&s) == nullptr);
    utassertnear(s.rowH, 32.f);
}

struct ListDelegateSink {
    int searches = 0;
    Str query = {};
    int selections = 0;
    bool hasSelection = false;
    IndexPath selected = {};
    int rightClicks = 0;
    bool hasRightClick = false;
    int confirms = 0;
    bool secondary = false;
    int cancels = 0;
    int loads = 0;

    ~ListDelegateSink() { StrFree(query); }

    static El* Render(ListDelegateSink*, Ctx* cx) { return Div(cx->a); }
    static void OnSearch(ListDelegateSink* self, Ctx*,
                         const ListSearchRequest* ev) {
        self->searches++;
        StrFree(self->query);
        self->query = StrDup(ev->query);
    }
    static void OnSelection(ListDelegateSink* self, Ctx*,
                            const ListSelectionChange* ev) {
        self->selections++;
        self->hasSelection = ev->hasIndex;
        self->selected = ev->index;
    }
    static void OnRightClick(ListDelegateSink* self, Ctx*,
                             const ListSelectionChange* ev) {
        self->rightClicks++;
        self->hasRightClick = ev->hasIndex;
    }
    static void OnConfirm(ListDelegateSink* self, Ctx*,
                          const ListConfirmRequest* ev) {
        self->confirms++;
        self->secondary = ev->secondary;
    }
    static void OnCancel(ListDelegateSink* self, Ctx*, const void*) {
        self->cancels++;
    }
    static void OnLoadMore(ListDelegateSink* self, Ctx*, const void*) {
        self->loads++;
    }
};

struct ListRenderProbe {
    int sectionsCalls = 0;
    int itemCountCalls = 0;
    int renderCalls = 0;
};

static int DelegateSections(Ctx*, void* data) {
    ((ListRenderProbe*)data)->sectionsCalls++;
    return 2;
}

static int DelegateItems(Ctx*, void* data, int section) {
    ((ListRenderProbe*)data)->itemCountCalls++;
    return section == 0 ? 2 : 1;
}

static component::ListItem* DelegateItem(Ctx* cx, void* data, int section,
                                         int row, int entry) {
    ListRenderProbe* probe = (ListRenderProbe*)data;
    probe->renderCalls++;
    utassert(entry == (section == 0 ? row : 2 + row));
    return component::ListItem::New(cx, Div(cx->a)->H(24));
}

// list.rs measurement_tests: a delegate whose section counts a test can
// change between frames, with a 36px first row and 48px rows after it, so the
// measured height says which row was measured.
struct MeasureProbe {
    int counts[2] = {0, 2};
};

static int MeasureSections(Ctx*, void*) {
    return 2;
}

static int MeasureItems(Ctx*, void* data, int section) {
    return ((MeasureProbe*)data)->counts[section];
}

static component::ListItem* MeasureItem(Ctx* cx, void* data, int section,
                                        int row, int) {
    MeasureProbe* probe = (MeasureProbe*)data;
    if (section < 0 || section > 1 || row >= probe->counts[section]) {
        return nullptr;
    }
    return component::ListItem::New(cx, Div(cx->a)->H(row == 0 ? 36.f : 48.f));
}

// measures_an_existing_row_when_the_requested_item_is_absent. The row
// measured is the configured one when it exists, else the first row of the
// first non-empty section, else nothing — and the configured index is left
// as the caller set it, so it is measured again once it exists.
static void MeasuresAnExistingRowWhenTheRequestedItemIsAbsent() {
    App app;
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* arena = ArenaNew();
    win->frameArena = arena;
    ThemeInstall(&app, ThemeMode::Light, ThemeLight());
    Entity<ListState> state = EntityNewState<ListState>(&app);
    Ctx cx = {&app, win, arena, {}};
    MeasureProbe probe;
    component::ListDelegate delegate;
    delegate.data = &probe;
    delegate.sectionsCount = &MeasureSections;
    delegate.itemsCount = &MeasureItems;
    delegate.renderItem = &MeasureItem;
    ListState* list = state.Get(&app);

    // Upstream sets the height on the ListItem itself; ours wraps the caller's
    // element in the item's padded row, so every measurement carries the
    // row's 4px above and below.
    const float kItemPad = 8;
    auto measure = [&]() {
        arena->Reset();
        component::List::New(&cx, StrL("measure-list"), state)
            ->WithDelegate(delegate)
            ->ScrollbarVisible(false)
            ->H(300)
            ->IntoEl();
        return list->rowH;
    };

    struct Case {
        IndexPath requested;
        float height;
    } cases[] = {
        {IndexPathNew(0), 36 + kItemPad},
        {IndexPathNew(1).Section(1), 48 + kItemPad},
        {IndexPathNew(99).Section(1), 36 + kItemPad},
        {IndexPathNew(0).Section(99), 36 + kItemPad},
    };
    for (const Case& c : cases) {
        ListSetItemToMeasureIndex(list, &cx, c.requested);
        utassertnear(measure(), c.height);
        utassert(list->itemToMeasure == c.requested);
    }

    // Filtering removes the requested row, then all rows, before restoring
    // it. With nothing to measure the height keeps what it had, and the list
    // has no rows to give it to.
    IndexPath requested = IndexPathNew(1).Section(1);
    ListSetItemToMeasureIndex(list, &cx, requested);
    struct Filtered {
        int counts[2];
        float height;
    } filtered[] = {
        {{0, 2}, 48 + kItemPad},
        {{0, 1}, 36 + kItemPad},
        {{0, 0}, 36 + kItemPad},
        {{0, 2}, 48 + kItemPad},
    };
    for (const Filtered& f : filtered) {
        probe.counts[0] = f.counts[0];
        probe.counts[1] = f.counts[1];
        utassertnear(measure(), f.height);
        if (f.counts[1] == 0) {
            utassert(list->count == 0 && ListRowCount(list) == 0);
        }
        utassert(list->itemToMeasure == requested);
    }

    WindowMotionFree(win);
    delete win;
    ArenaDelete(arena);
    EntityDropAll(&app);
}

struct ListSearchResultsView {
    Entity<ListState> list;
    InputState query;
    component::SearchableVec* source = nullptr;

    ~ListSearchResultsView() { delete source; }

    static void Search(ListSearchResultsView* self, Ctx*,
                       const ListSearchRequest* request) {
        self->source->PerformSearch(request->query);
    }

    static El* Render(ListSearchResultsView* self, Ctx* cx) {
        component::ListDelegate delegate;
        delegate.data = self->source;
        delegate.itemsCount = [](Ctx*, void* data, int section) {
            return ((component::SearchableVec*)data)->ItemsCount(section);
        };
        delegate.renderItem = [](Ctx* cx, void*, int, int, int) {
            return component::ListItem::New(cx, Div(cx->a)->H(24));
        };
        delegate.itemDisabled = [](void* data, IndexPath ix) {
            const component::SearchableListItem* item =
                ((component::SearchableVec*)data)->Item(ix);
            return item && item->disabled;
        };
        delegate.performSearch = Listen(cx, &Search);
        return component::List::New(cx, StrL("search-results"), self->list)
            ->WithDelegate(delegate)
            ->Searchable(&self->query, {})
            ->H(300)
            ->IntoEl();
    }
};

// list.rs a_search_selects_the_first_row_of_its_results.
static void ASearchSelectsTheFirstRowOfItsResults() {
    App* app = TestAppNew();
    auto entity = EntityNew<ListSearchResultsView>(app);
    auto* view = entity.Get(app);
    view->list = EntityNewState<ListState>(app);
    component::SearchableListItem items[] = {
        {StrL("Rust"), StrL("Rust")},
        {StrL("Go"), StrL("Go")},
        {StrL("Ruby"), StrL("Ruby")},
    };
    view->source = component::SearchableVec::New(items, 3);
    Window* win = TestWindowOpen(app, entity, 300, 300);
    Ctx cx = {app, win, win->frameArena, view->list.id};
    ListState* list = view->list.Get(app);
    utassert(ListRowCount(list) == 3);
    ListSetQuery(list, &cx, StrL("zzz"));
    utassert(!ListSelectedIndex(list, nullptr));
    TestDraw(win);
    utassert(ListRowCount(list) == 0);
    ListSetQuery(list, &cx, StrL("ru"));
    IndexPath selected;
    utassert(ListSelectedIndex(list, &selected) && selected == IndexPathNew(0));
    utassert(ListRowCount(list) == 2);
    TestAppFree(app);
}

// list.rs a_search_highlights_the_first_enabled_match.
static void ASearchHighlightsTheFirstEnabledMatch() {
    App* app = TestAppNew();
    auto entity = EntityNew<ListSearchResultsView>(app);
    auto* view = entity.Get(app);
    view->list = EntityNewState<ListState>(app);
    component::SearchableListItem items[] = {
        {StrL("Rust"), StrL("Rust")},
        {StrL("Go"), StrL("Go")},
        {StrL("Ruby"), StrL("Ruby")},
    };
    items[0].disabled = true;
    view->source = component::SearchableVec::New(items, 3);
    Window* win = TestWindowOpen(app, entity, 300, 300);
    Ctx cx = {app, win, win->frameArena, view->list.id};
    ListState* list = view->list.Get(app);
    ListSetQuery(list, &cx, StrL("ru"));
    TestDraw(win);
    utassert(ListRowCount(list) == 2);
    utassert(list->selected == 1);
    ListSetQuery(list, &cx, StrL("rust"));
    TestDraw(win);
    utassert(ListRowCount(list) == 1);
    utassert(list->selected == -1);
    TestAppFree(app);
}

// Shows the query of the last search that finished.
struct SlowSearchView {
    Entity<ListState> list;
    InputState query;
    Str pending = {};
    Str shown = {};
    int timer = 0;

    ~SlowSearchView() {
        StrFree(pending);
        StrFree(shown);
    }

    static void Finish(SlowSearchView* self, Ctx*, const TickEvent*) {
        self->timer = 0;
        StrFree(self->shown);
        self->shown = StrDup(self->pending);
    }

    static void Search(SlowSearchView* self, Ctx* cx,
                       const ListSearchRequest* request) {
        if (self->timer) WindowCancelTimer(cx->win, self->timer);
        StrFree(self->pending);
        self->pending = StrDup(request->query);
        self->timer = WindowSetTimeout(cx->win, 150, Listen(cx, &Finish));
    }

    static El* Render(SlowSearchView* self, Ctx* cx) {
        component::ListDelegate delegate;
        delegate.data = self;
        delegate.itemsCount = [](Ctx*, void*, int) { return 1; };
        delegate.renderItem = [](Ctx* cx, void*, int, int, int) {
            return component::ListItem::New(cx, Div(cx->a)->H(24));
        };
        delegate.performSearch = Listen(cx, &Search);
        return component::List::New(cx, StrL("slow-search"), self->list)
            ->WithDelegate(delegate)
            ->Searchable(&self->query, {})
            ->H(300)
            ->IntoEl();
    }
};

// list.rs going_back_to_the_previous_query_searches_it_again.
static void GoingBackToThePreviousQuerySearchesItAgain() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<SlowSearchView>(app);
    auto* view = entity.Get(app);
    view->list = EntityNewState<ListState>(app);
    Window* win = TestWindowOpen(app, entity, 300, 300);
    TestDraw(win);
    InputFocus(&view->query, app, win);
    TestSimulateInput(win, StrL("ru"));
    TestAdvanceClock(app, 1000);
    utassert(StrEq(view->shown, StrL("ru")));

    // Back to "ru" before the search for "rus" finishes.
    TestSimulateInput(win, StrL("s"));
    utassert(StrEq(view->pending, StrL("rus")));
    TestSimulateKeystrokes(win, "backspace");
    TestAdvanceClock(app, 1000);
    utassert(StrEq(view->shown, StrL("ru")));
    TestAppFree(app);
}

// list.rs measures_section_chrome_from_a_section_that_renders.
static void MeasuresSectionChromeFromASectionThatRenders() {
    App* app = TestAppNew();
    Arena* arena = ArenaNew();
    auto entity = EntityNewState<ListState>(app);
    Ctx cx = {app, nullptr, arena, {}};
    MeasureProbe probe;
    component::ListDelegate delegate;
    delegate.data = &probe;
    delegate.sectionsCount = &MeasureSections;
    delegate.itemsCount = &MeasureItems;
    delegate.renderItem = &MeasureItem;
    delegate.renderSectionHeader = [](Ctx* cx, void* data, int section) -> El* {
        return MeasureItems(cx, data, section) ? Div(cx->a)->H(24) : nullptr;
    };
    delegate.renderSectionFooter = [](Ctx* cx, void* data, int section) -> El* {
        return MeasureItems(cx, data, section) ? Div(cx->a)->H(16) : nullptr;
    };
    for (int section = 1; section >= 0; section--) {
        probe.counts[section] = 2;
        probe.counts[1 - section] = 0;
        arena->Reset();
        component::List::New(&cx, StrL("section-chrome"), entity)
            ->WithDelegate(delegate)
            ->ScrollbarVisible(false)
            ->H(300)
            ->IntoEl();
        ListState* list = entity.Get(app);
        const float* heights = ListRowHeights(list);
        utassert(ListRowCount(list) == 4);
        utassert(ListRowAt(list, 0).section == section);
        utassert(ListRowAt(list, 3).section == section);
        utassert(heights && TestNear(heights[0], 24));
        utassert(heights && TestNear(heights[3], 16));
    }
    ArenaDelete(arena);
    TestAppFree(app);
}

// A List with no height is `size_full()`, as Rust's is: it fills the box it
// is given, its rows take what the query row leaves, and what it works out
// before layout (scroll_to_item, load_more) is the viewport it was laid out
// at last frame — the box less the query row and the rows' padding. A fixed
// height is only the first frame's, and keeps the box to it.
static void AListWithoutAHeightFillsItsBox() {
    App app;
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* arena = ArenaNew();
    win->frameArena = arena;
    ThemeInstall(&app, ThemeMode::Light, ThemeLight());
    Entity<ListState> state = EntityNewState<ListState>(&app);
    Ctx cx = {&app, win, arena, {}};
    MeasureProbe probe;
    probe.counts[0] = 40;
    probe.counts[1] = 40;
    component::ListDelegate delegate;
    delegate.data = &probe;
    delegate.sectionsCount = &MeasureSections;
    delegate.itemsCount = &MeasureItems;
    delegate.renderItem = &MeasureItem;
    InputState query;
    ListState* list = state.Get(&app);

    Str name = StrL("fill");
    auto frame = [&](float fixed) {
        arena->Reset();
        component::List* l = component::List::New(&cx, name, state)
                                 ->WithDelegate(delegate)
                                 ->Searchable(&query, {})
                                 ->Padding(8);
        if (fixed > 0) {
            l->H(fixed);
        }
        El* root = l->IntoEl();
        El* col = Div(arena)->FlexCol()->W(300)->H(500)->Child(root);
        LayoutEl(&win->paint, col, 0, 0, 300, 500, 14, Rgba{});
        // The root's prepaint records the box it was laid out at.
        if (root->prePaint) {
            root->prePaint(&win->paint, root, root->customUser);
        }
        return root;
    };

    // The first frame builds with 320 and fills the 500 it was given; the
    // body under the 32px query row takes the rest, and prepaint takes the
    // viewport from that: 500 less the query row and the padding above and
    // below the rows.
    El* root = frame(0);
    utassertnear(list->viewportH, 500.f - 32.f - 16.f);
    utassertnear(root->h, 500.f);
    El* inner = root->first;
    El* body = inner && inner->first ? inner->first->next : nullptr;
    utassert(body && body->h > 467.f && body->h < 469.f);
    // The next one builds with it.
    frame(0);
    utassertnear(list->viewportH, 500.f - 32.f - 16.f);

    // Made flex_1 under a toolbar in a size_full page, as the story does, the
    // list takes what the toolbar and the gap leave and no more.
    {
        arena->Reset();
        El* page = Div(arena)->FlexCol()->Gap(16)->W(kFill)->H(kFill);
        page->Child(Div(arena)->W(kFill)->H(25));
        El* listRoot = component::List::New(&cx, name, state)
                           ->WithDelegate(delegate)
                           ->Searchable(&query, {})
                           ->Padding(8)
                           ->IntoEl()
                           ->Flex1()
                           ->W(kFill)
                           ->Border(1, Rgba8(0, 0, 0, 255));
        page->Child(listRoot);
        El* pane = Div(arena)->FlexCol()->SizeFull()->Pad(16)->Child(page);
        LayoutEl(&win->paint, pane, 0, 0, 300, 500, 14, Rgba{});
        utassertnear(page->h, 468.f);
        utassertnear(listRoot->h, 468.f - 25.f - 16.f);
    }

    // A fixed height is the box's, and what the first frame builds with.
    Entity<ListState> fixedState = EntityNewState<ListState>(&app);
    name = StrL("fixed");
    state = fixedState;
    list = state.Get(&app);
    root = frame(200);
    utassertnear(list->viewportH, 200.f);
    utassertnear(root->h, 32.f + 200.f + 16.f);
    frame(200);
    utassertnear(list->viewportH, 200.f);

    WindowMotionFree(win);
    delete win;
    ArenaDelete(arena);
    EntityDropAll(&app);
}

// list_state_has_list_role (#3182): the List role is on the focusable
// list-state element, not on the outer wrapper the caller styles, so the
// element focus lands on is the one that carries the role, once.
static void ListStateHasListRole() {
    App app;
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* arena = ArenaNew();
    win->frameArena = arena;
    ThemeInstall(&app, ThemeMode::Light, ThemeLight());
    Entity<ListState> state = EntityNewState<ListState>(&app);
    Ctx cx = {&app, win, arena, {}};
    MeasureProbe probe;
    probe.counts[0] = 2;
    probe.counts[1] = 0;
    component::ListDelegate delegate;
    delegate.data = &probe;
    delegate.sectionsCount = &MeasureSections;
    delegate.itemsCount = &MeasureItems;
    delegate.renderItem = &MeasureItem;
    El* root = component::List::New(&cx, StrL("list"), state)
                   ->WithDelegate(delegate)
                   ->H(300)
                   ->IntoEl();
    El* inner = root ? root->first : nullptr;
    utassert(root && root->accessibility.role != AccessibilityRole::List);
    utassert(inner && inner->accessibility.role == AccessibilityRole::List);
    utassert(inner && inner->style.focusId == state.Get(&app)->focus.id);

    WindowMotionFree(win);
    delete win;
    ArenaDelete(arena);
    EntityDropAll(&app);
}

struct NumberedList {
    Entity<ListState> state;
    MeasureProbe counts = {{2, 3}};

    static El* Render(NumberedList* self, Ctx* cx) {
        component::ListDelegate delegate;
        delegate.data = &self->counts;
        delegate.sectionsCount = &MeasureSections;
        delegate.itemsCount = &MeasureItems;
        delegate.renderItem = &MeasureItem;
        delegate.renderSectionHeader = [](Ctx* cx, void*, int) {
            return Div(cx->a)->H(16);
        };
        delegate.itemAccessibilityLabel = [](Ctx* cx, void*, IndexPath path) {
            return StrDup(cx->a, fmt("%d/%d", path.section, path.row));
        };
        return component::List::New(cx, StrL("list"), self->state)
            ->WithDelegate(delegate)
            ->H(300)
            ->IntoEl();
    }
};

// list/list.rs: list_rows_are_numbered_across_sections.
static void ListRowsAreNumberedAcrossSections() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<NumberedList>(app);
    entity.Get(app)->state = EntityNewState<ListState>(app);
    Window* win = TestWindowOpen(app, entity, 300, 300);
    const Str labels[] = {StrL("0/0"), StrL("0/1"), StrL("1/0"), StrL("1/1"),
                          StrL("1/2")};
    int rows = 0;
    for (const AccessibilityNode& node : win->accessibility) {
        if (node.info.role != AccessibilityRole::ListItem) continue;
        utassert(rows < dimofi(labels) && StrEq(node.info.label, labels[rows]));
        utassert(node.info.positionInSet == ++rows);
        utassert(node.info.sizeOfSet == dimofi(labels));
    }
    utassert(rows == dimofi(labels));
    TestAppFree(app);
}

static void TheDelegateTableOwnsTheWholeContract() {
    component::ListDelegate defaults;
    utassert(defaults.sectionsCount == nullptr);
    utassert(defaults.itemsCount == nullptr);
    utassert(defaults.renderItem == nullptr);
    utassert(!defaults.performSearch.IsValid());
    utassert(!defaults.setSelectedIndex.IsValid());
    utassert(defaults.loadMoreThreshold == nullptr);

    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    win->frameArena = arena;
    ThemeInstall(&app, ThemeMode::Light, ThemeLight());
    Entity<ListState> state = EntityNewState<ListState>(&app);
    Entity<ListDelegateSink> sink = EntityNew<ListDelegateSink>(&app);
    Ctx cx = {&app, win, arena, sink.id};
    InputState query;
    ListRenderProbe probe;
    component::ListDelegate delegate;
    delegate.data = &probe;
    delegate.sectionsCount = &DelegateSections;
    delegate.itemsCount = &DelegateItems;
    delegate.renderItem = &DelegateItem;
    delegate.performSearch = ListenTo(sink, &ListDelegateSink::OnSearch);
    delegate.setSelectedIndex = ListenTo(sink, &ListDelegateSink::OnSelection);
    delegate
        .setRightClickedIndex = ListenTo(sink, &ListDelegateSink::OnRightClick);
    delegate.confirm = ListenTo(sink, &ListDelegateSink::OnConfirm);
    delegate.cancel = ListenTo(sink, &ListDelegateSink::OnCancel);
    delegate.loadMore = ListenTo(sink, &ListDelegateSink::OnLoadMore);

    El* root = component::List::New(&cx, StrL("delegate-list"), state)
                   ->WithDelegate(delegate)
                   ->Searchable(&query, {})
                   ->SearchPlaceholder(StrL("Find"))
                   ->ScrollbarVisible(false)
                   ->H(120)
                   ->IntoEl();
    win->paint.app = &app;
    win->paint.window = win;
    if (root) LayoutEl(&win->paint, root, 0, 0, 300, 120, 14, Rgba{});
    ListState* list = state.Get(&app);
    utassert(root && list);
    utassert(list->count == 3 && len(list->sectionCounts) == 2);
    utassert(list->sectionCounts[0] == 2 && list->sectionCounts[1] == 1);
    utassert(probe.sectionsCalls == 1 && probe.itemCountCalls == 2);
    // One representative item plus every visible item.
    utassert(probe.renderCalls >= 4);
    utassert(StrEqI(query.placeholder, "Find"));
    utassert(query.onChange.IsValid());
    utassert(list->loadMoreThreshold == 20);
    utassert(!list->loading && !list->hasMore);

    InputSetValue(&query, StrL("  alpha  "));
    InputEvent changed = {InputEventKind::Change};
    ListState::OnQueryInput(list, &cx, &changed);
    ListDelegateSink* got = sink.Get(&app);
    utassert(got->searches == 1 && StrEqI(got->query, "alpha"));
    utassert(list->selected == 0 && got->hasSelection);
    IndexPath first = {0, 0, 0};
    utassert(got->selected == first);
    // The Input Change subscription suppresses a duplicate trimmed query.
    InputSetValue(&query, StrL("alpha"));
    ListState::OnQueryInput(list, &cx, &changed);
    utassert(got->searches == 1);
    // set_query explicitly searches even when set_value would emit nothing.
    ListSetQuery(list, &cx, StrL("alpha"));
    utassert(got->searches == 2);

    int selections = got->selections;
    ListPerform(list, &cx, ListAction::SelectNext, false);
    utassert(list->selected == 1 && got->selections == selections + 1);
    selections = got->selections;
    ListPerform(list, &cx, ListAction::Confirm, true);
    utassert(got->selections == selections + 1);
    utassert(got->confirms == 1 && got->secondary);

    selections = got->selections;
    ListClickRow(list, &cx, 2, false);
    utassert(list->selected == 2 && got->selections == selections + 1);
    utassert(got->confirms == 2 && !got->secondary);
    utassert(got->rightClicks == 1 && !got->hasRightClick);
    ListRightClickRow(list, &cx, 1);
    utassert(got->rightClicks == 2 && got->hasRightClick);
    IndexPath right;
    utassert(ListRightClickedIndex(list, &right));
    IndexPath second = {0, 1, 0};
    utassert(right == second);
    MouseDownEvent outside = {};
    ListState::OnMouseDownOut(list, &cx, &outside);
    utassert(!ListRightClickedIndex(list, nullptr));
    utassert(got->rightClicks == 3 && !got->hasRightClick);

    list->selectable = false;
    ListRightClickRow(list, &cx, 1);
    utassert(!ListRightClickedIndex(list, nullptr));
    utassert(got->rightClicks == 3);
    list->selectable = true;

    ListPerform(list, &cx, ListAction::Cancel, false);
    utassert(got->cancels == 1 && list->selected == -1);
    utassert(!got->hasSelection);
    ListRequestLoadMore(list, &cx);
    utassert(got->loads == 1);

    WindowMotionFree(win);
    delete win;
    ArenaDelete(arena);
    EntityDropAll(&app);
}

// accent_fill_rows.rs list_item_accent_selection_uses_accent_foreground.
// The default active highlight keeps the page foreground. Turning it
// off fills the selected row with accent and paints accent_foreground.
// list/list_item.rs a_disabled_list_item_marks_its_node_disabled.
static void ListItemReportsDisabledAccessibilityState() {
    App app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, nullptr, a, {}};
    El* rows = Div(a);
    const bool disabledStates[] = {false, true};
    for (bool disabled : disabledStates) {
        rows->Child(component::ListItem::New(&cx, Div(a))
                        ->Disabled(disabled)
                        ->IntoEl(StrL("item"), {}, {}));
    }
    Vec<AccessibilityNode> nodes;
    AccessibilityCollect(rows, &nodes);
    utassert(len(nodes) == 2);
    if (len(nodes) == 2) {
        utassert(nodes[0].info.role == AccessibilityRole::ListItem);
        utassert(nodes[1].info.role == AccessibilityRole::ListItem);
        utassert(!nodes[0].info.disabled);
        utassert(nodes[1].info.disabled);
    }
    ArenaDelete(a);
    AppGlobalClear(&app);
}

static void ListItemAccentSelectionUsesAccentForeground() {
    App app;
    ThemeSet(&app, ThemeMode::Light);
    Rgba foreground = Rgb(0x0a, 0x0a, 0x0a);
    Rgba accentForeground = Rgb(0xff, 0xff, 0xff);
    ThemeUpdate(&app, [&](Theme* t) {
        t->foreground = foreground;
        t->accentFg = accentForeground;
        t->accent = Rgb(0x25, 0x63, 0xeb);
    });
    Arena* a = ArenaNew();
    Window* win = new Window();
    win->app = &app;
    Ctx cx = {&app, win, a, {}};

    El* tinted = component::ListItem::New(&cx, Div(a))
                     ->Selected(true)
                     ->IntoEl(StrL("row"), {}, {});
    utassert(tinted->style.hasColor && RgbaEq(tinted->style.color, foreground));

    ListSettings settings = ListSettingsNow(&app);
    settings.activeHighlight = false;
    ListSettingsSet(&app, settings);
    El* filled = component::ListItem::New(&cx, Div(a))
                     ->Selected(true)
                     ->IntoEl(StrL("row"), {}, {});
    utassert(filled->style.hasColor &&
             RgbaEq(filled->style.color, accentForeground));

    delete win;
    ArenaDelete(a);
    AppGlobalClear(&app);
}

// input/list_popup.rs. Drive the bound field and ordinary List delegate
// through the real window, including deferred typing and a delayed search.
struct InputListTestView {
    InputState input;
    Entity<ListState> list;
    Vec<Str> results;
    Bounds field = {};
    Str pending = {};
    int timer = 0;
    int searches = 0;
    int submits = 0;
    int accepts = 0;
    bool delayed = false;
    bool readonly = false;

    ~InputListTestView() { StrFree(pending); }

    static void InputEventReceived(InputListTestView* self, Ctx*,
                                   const InputEvent* ev) {
        if (ev->kind == InputEventKind::PressEnter) self->submits++;
    }

    static void Cancel(InputListTestView* self, Ctx* cx, const void*) {
        if (self->timer) WindowCancelTimer(cx->win, self->timer);
        self->timer = 0;
    }

    static void Apply(InputListTestView* self, Ctx* cx, const void*) {
        self->timer = 0;
        self->searches++;
        VecClear(self->results);
        const Str options[] = {
            StrL("cpu.load"),
            StrL("cpu.temperature"),
            StrL("memory.used"),
        };
        for (Str option : options) {
            if (!StrEq(option, self->pending) &&
                (!len(self->pending) || StrFind(option, self->pending) >= 0)) {
                VecAppend(self->results, option);
            }
        }
        Notify(cx);
    }

    static void Search(InputListTestView* self, Ctx* cx,
                       const ListSearchRequest* ev) {
        Cancel(self, cx, nullptr);
        StrFree(self->pending);
        self->pending = StrDup(ev->query);
        if (self->delayed) {
            self->timer = WindowSetTimeout(cx->win, 50, Listen(cx, &Apply));
        } else {
            Apply(self, cx, nullptr);
        }
    }

    static void Confirm(InputListTestView* self, Ctx* cx,
                        const ListConfirmRequest*) {
        ListState* s = self->list.Get(cx);
        if (!s || s->selected < 0 || s->selected >= len(self->results)) return;
        self->accepts++;
        InputReplaceAll(&self->input, cx, self->results[s->selected]);
    }

    static El* Render(InputListTestView* self, Ctx* cx) {
        component::ListDelegate delegate = {};
        delegate.data = self;
        delegate.itemsCount = [](Ctx*, void* data, int) {
            return len(((InputListTestView*)data)->results);
        };
        delegate.renderItem = [](Ctx* cx, void* data, int, int row, int) {
            return component::ListItem::New(
                cx, TextEl(cx->a, ((InputListTestView*)data)->results[row]));
        };
        delegate.performSearch = Listen(cx, &Search);
        delegate.cancelSearch = Listen(cx, &Cancel);
        delegate.confirm = Listen(cx, &Confirm);
        self->input.onChange = Listen(cx, &InputEventReceived);
        return Div(cx->a)->FlexCol()->W(220)->Child(
            component::Input::New(cx, StrL("metric"), &self->input)
                ->Readonly(self->readonly)
                ->List(self->list, delegate)
                ->IntoEl()
                ->BoundsOut(&self->field));
    }
};

static void TheInputOffersAListAndStillAcceptsFreeText() {
    App* app = TestAppNew();
    component::Init(app);
    auto root = EntityNew<InputListTestView>(app);
    auto* self = root.Get(app);
    self->list = EntityNewState<ListState>(app);
    ListState* list = self->list.Get(app);
    Window* win = TestWindowOpen(app, root, 400, 320, 1);

    InputReplaceAll(&self->input, app, win, StrL("programmatic"));
    TestRunUntilParked(app);
    utassert(self->searches == 0);
    InputSetValue(&self->input, Str{});
    TestSimulateClick(win, {20, self->field.CenterY()});
    TestSimulateInput(win, StrL("cpu"));
    TestRunUntilParked(app);
    utassert(self->searches == 1 && list->count == 2 && list->selected == -1);
    TestSimulateKeystrokes(win, "down up enter");
    TestRunUntilParked(app);
    utassert(self->accepts == 0 && self->submits == 1);
    utassert(StrEq(InputValue(&self->input), StrL("cpu")));
    TestSimulateKeystrokes(win, "down");
    utassert(list->selected == 0);
    TestSimulateKeystrokes(win, "escape down enter");
    TestRunUntilParked(app);
    utassert(self->searches == 1 && self->accepts == 1);
    utassert(StrEq(InputValue(&self->input), StrL("cpu.load")));
    utassert(self->input.focused);
    InputPerform(&self->input, app, win, InputAction::Undo, false);
    utassert(StrEq(InputValue(&self->input), StrL("cpu")));
    TestRunUntilParked(app);

    TestAdvanceClock(app, 200);
    TestDraw(win);
    TestSimulateClick(win, {20, self->field.Bottom() + 18});
    TestRunUntilParked(app);
    utassert(self->accepts == 2 && self->input.focused);

    self->delayed = true;
    InputReplaceAll(&self->input, app, win, StrL("cpu"));
    TestRunUntilParked(app);
    InputReplaceAll(&self->input, app, win, StrL("memory"));
    TestRunUntilParked(app);
    int before = self->searches;
    TestSimulateKeystrokes(win, "enter");
    TestAdvanceClock(app, 100);
    utassert(self->searches == before + 1 && list->count == 1);
    utassert(self->submits == 2);
    TestSimulateClick(win, {380, 280});
    utassert(!self->input.focused);
    TestAppFree(app);
}

static int ComboBoxes(Window* win, bool* expanded) {
    int n = 0;
    for (const AccessibilityNode& node : win->accessibility) {
        if (node.info.role != AccessibilityRole::EditableComboBox) continue;
        n++;
        if (expanded) {
            *expanded = node.info.hasExpanded != 0 && node.info.expanded != 0;
        }
    }
    return n;
}

// list_popup.rs
// the_input_is_an_editable_combo_box_that_reports_the_open_popup.
static void TheInputIsAnEditableComboBoxThatReportsTheOpenPopup() {
    App* app = TestAppNew();
    component::Init(app);
    auto root = EntityNew<InputListTestView>(app);
    auto* self = root.Get(app);
    self->list = EntityNewState<ListState>(app);
    Window* win = TestWindowOpen(app, root, 400, 320, 1);
    bool expanded = true;
    utassert(ComboBoxes(win, &expanded) == 1);
    utassert(!expanded);
    TestSimulateClick(win, {20, self->field.CenterY()});
    TestSimulateInput(win, StrL("cpu"));
    TestRunUntilParked(app);
    TestDraw(win);
    utassert(ComboBoxes(win, &expanded) == 1);
    utassert(expanded);
    TestSimulateKeystrokes(win, "escape");
    TestRunUntilParked(app);
    TestDraw(win);
    utassert(ComboBoxes(win, &expanded) == 1);
    utassert(!expanded);
    TestAppFree(app);
}

static bool ListEntriesAre(const ListState* s, const int* expect, int n) {
    Vec<int> got;
    ListSelectedEntries(s, &got);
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

struct ListConfirmNote {
    int confirms = 0;
    static void OnEvent(ListConfirmNote* self, Ctx*, const ListEvent* ev) {
        if (ev && ev->kind == ListEventKind::Confirm) {
            self->confirms++;
        }
    }
};

// list.rs home_and_end_select_the_first_and_last_enabled_items. Home and End
// go to the first and last items that can be selected, across sections, as in
// a list box.
static void HomeAndEndSelectTheFirstAndLastEnabledItems() {
    App* app = TestAppNew();
    auto held = EntityNewState<ListState>(app);
    ListState* s = held.Get(app);
    // Entries 0 and 1 are in the first section, 2 to 4 in the last.
    const int counts[] = {2, 0, 3};
    ListSetSections(s, counts, 3, false, false);
    s->itemDisabled = [](void*, IndexPath ix) {
        return (ix.section == 0 && ix.row == 0) ||
               (ix.section == 2 && ix.row == 2);
    };
    Ctx cx = {app};
    ListPerform(s, &cx, ForChord("end").action, false);
    utassert(ListIndexPathOf(s, s->selected) == IndexPathNew(1).Section(2));
    ListPerform(s, &cx, ForChord("home").action, false);
    utassert(ListIndexPathOf(s, s->selected) == IndexPathNew(1).Section(0));
    ListPerform(s, &cx, ForChord("down").action, false);
    ListPerform(s, &cx, ForChord("end").action, false);
    utassert(ListIndexPathOf(s, s->selected) == IndexPathNew(1).Section(2));
    s->itemDisabled = [](void*, IndexPath) { return true; };
    s->selected = -1;
    ListPerform(s, &cx, ListAction::SelectFirst, false);
    utassert(s->selected == -1);
    TestAppFree(app);
}

static bool ListIdDisabled(void* data, IndexPath ix) {
    const int* ids = (const int*)data;
    int id = ix.row + (ix.section == 0 ? 1 : 3);
    for (int i = 0; ids[i]; i++) {
        if (ids[i] == id) {
            return true;
        }
    }
    return false;
}

// list.rs page_keys_select_an_enabled_item_a_page_away.
static void PageKeysSelectAnEnabledItemAPageAway() {
    App* app = TestAppNew();
    auto held = EntityNewState<ListState>(app);
    ListState* s = held.Get(app);
    const int counts[] = {2, 0, 78};
    ListSetSections(s, counts, 3, false, false);
    int disabled[] = {1,  18, 80, 35, 36, 37, 38, 39, 40, 41, 42,
                      43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 0};
    s->itemDisabled = &ListIdDisabled;
    s->itemDisabledData = disabled;
    s->rowH = 24;
    s->viewportH = 400;
    ListPrepareRowHeights(s, 24, 0, 0);
    Ctx cx = {app};
    const int down[] = {2, 17, 33, 34, 53, 69, 79, 79};
    for (int id : down) {
        ListPerform(s, &cx, ForChord("pagedown").action, false);
        utassert(s->selected + 1 == id);
    }
    const int up[] = {63, 53, 34, 19, 3, 2, 2};
    for (int id : up) {
        ListPerform(s, &cx, ForChord("pageup").action, false);
        utassert(s->selected + 1 == id);
    }
    TestAppFree(app);
}

// list.rs a_page_key_selects_only_one_item.
static void APageKeySelectsOnlyOneItem() {
    App* app = TestAppNew();
    auto held = EntityNewState<ListState>(app);
    ListState* s = held.Get(app);
    ListSetCount(s, 40);
    ListSetMultiple(s, true);
    s->rowH = 24;
    s->viewportH = 400;
    ListPrepareRowHeights(s, 24, 0, 0);
    Ctx cx = {app};
    ListClickRow(s, &cx, 1, false);
    ListClickRow(s, &cx, 3, true);
    ListPerform(s, &cx, ListAction::SelectPageDown, false);
    const int only[] = {19};
    utassert(ListEntriesAre(s, only, 1));
    TestAppFree(app);
}

static void MultipleListSelectsOnClickAndConfirmsOnDoubleClick() {
    App* app = TestAppNew();
    auto note = EntityNewState<ListConfirmNote>(app);
    auto held = EntityNewState<ListState>(app);
    ListState* s = held.Get(app);
    ListSetCount(s, 6);
    ListSetMultiple(s, true);
    s->onEvent = ListenTo(note, &ListConfirmNote::OnEvent);
    Ctx cx = {app};
    ListClickRow(s, &cx, 1, false);
    const int one[] = {1};
    utassert(ListEntriesAre(s, one, 1));
    utassert(note.Get(app)->confirms == 0);
    ListClickRow(s, &cx, 3, true);
    const int two[] = {1, 3};
    utassert(ListEntriesAre(s, two, 2));
    ListClickRow(s, &cx, 5, false, true);
    const int range[] = {3, 4, 5};
    utassert(ListEntriesAre(s, range, 3));
    ListPerform(s, &cx, ListAction::SelectAll, false);
    Vec<int> all;
    ListSelectedEntries(s, &all);
    utassert(len(all) == 6);
    ListClickRow(s, &cx, 2, false, false, 2);
    const int only[] = {2};
    utassert(ListEntriesAre(s, only, 1));
    utassert(note.Get(app)->confirms == 1);
    TestAppFree(app);
}

// list.rs variable_item_height_tests.
struct VariableRows {
    static const int kMaxSections = 4;
    static const int kMaxRows = 300;
    float heights[kMaxSections][kMaxRows] = {};
    int counts[kMaxSections] = {};
    int sections = 0;
    bool variable = false;
    bool wraps = false;
    int rendered = 0;
    float top[kMaxSections][kMaxRows] = {};
    float bottom[kMaxSections][kMaxRows] = {};
    bool drawn[kMaxSections][kMaxRows] = {};

    void ClearDrawn() {
        for (int s = 0; s < kMaxSections; s++) {
            for (int r = 0; r < kMaxRows; r++) {
                drawn[s][r] = false;
            }
        }
    }
};

struct VariableDraw {
    VariableRows* rows = nullptr;
    int section = 0;
    int row = 0;
};

static void RecordVariableItem(PaintCtx*, El* e, void* user) {
    auto* draw = (VariableDraw*)user;
    // Measuring an item lays it out on its own, which is not a draw.
    if (!draw || !draw->rows || !e || LayoutInScratchPass()) {
        return;
    }
    draw->rows->top[draw->section][draw->row] = e->y;
    draw->rows->bottom[draw->section][draw->row] = e->y + e->h;
    draw->rows->drawn[draw->section][draw->row] = true;
}

static int VariableSections(Ctx*, void* data) {
    return ((VariableRows*)data)->sections;
}

static int VariableItems(Ctx*, void* data, int section) {
    auto* rows = (VariableRows*)data;
    if (section < 0 || section >= rows->sections) {
        return 0;
    }
    return rows->counts[section];
}

static bool VariableHeightOn(Ctx*, void* data) {
    return ((VariableRows*)data)->variable;
}

static component::ListItem* VariableItem(Ctx* cx, void* data, int section,
                                         int row, int) {
    auto* rows = (VariableRows*)data;
    rows->rendered++;
    float height = rows->heights[section][row];
    El* body = Div(cx->a);
    if (rows->wraps) {
        body->Flex()->FlexWrap()->W(kFill);
        for (int i = 0; i < 6; i++) {
            body->Child(Div(cx->a)->W(100)->H(height));
        }
    } else {
        body->H(height);
    }
    VariableDraw* draw = ArenaNew<VariableDraw>(cx->a);
    draw->rows = rows;
    draw->section = section;
    draw->row = row;
    body->prePaint = &RecordVariableItem;
    body->customUser = draw;
    StateStyle style;
    style.Pad(0, 0);
    return component::ListItem::New(cx, body)->Style(style);
}

static El* VariableHeader(Ctx* cx, void*, int) {
    return Div(cx->a)->H(24);
}

static El* VariableFooter(Ctx* cx, void*, int) {
    return Div(cx->a)->H(16);
}

struct VariableHarness {
    Entity<ListState> list = {};
    VariableRows* rows = nullptr;
    float width = 400;
    float height = 600;
    float paddingY = 0;

    static El* Render(VariableHarness* self, Ctx* cx) {
        component::ListDelegate delegate;
        delegate.data = self->rows;
        delegate.sectionsCount = &VariableSections;
        delegate.itemsCount = &VariableItems;
        delegate.renderItem = &VariableItem;
        delegate.renderSectionHeader = &VariableHeader;
        delegate.renderSectionFooter = &VariableFooter;
        delegate.variableItemHeight = &VariableHeightOn;
        return Div(cx->a)
            ->W(self->width)
            ->H(self->height)
            ->Child(component::List::New(cx, StrL("variable-list"), self->list)
                        ->WithDelegate(delegate)
                        ->Padding(self->paddingY > 0 ? self->paddingY : 10)
                        ->IntoEl());
    }
};

static void MixedHeights(VariableRows* rows, int count) {
    rows->sections = 1;
    rows->counts[0] = count;
    for (int i = 0; i < count; i++) {
        rows->heights[0][i] = 20.f * (float)(i % 3 + 1);
    }
}

static void SettleVariable(Window* win, int frames) {
    for (int i = 0; i < frames; i++) {
        TestSimulateNextFrame(win);
        TestDraw(win);
    }
}

static void NotifyHarness(App* app, Window* win, EntityId id) {
    Ctx cx = {app, win, win->frameArena, id};
    Notify(&cx);
    TestFlushEffects(app);
}

static bool VariableStacked(VariableRows* rows) {
    float prevBottom = -1;
    bool any = false;
    for (int s = 0; s < rows->sections; s++) {
        for (int r = 0; r < rows->counts[s]; r++) {
            if (!rows->drawn[s][r]) {
                continue;
            }
            if (any && rows->top[s][r] + 1 < prevBottom) {
                return false;
            }
            if (any && rows->top[s][r] - prevBottom > 1 &&
                rows->top[s][r] - prevBottom < 40) {
                // A header or footer may sit between sections.
            }
            prevBottom = rows->bottom[s][r];
            any = true;
        }
    }
    return any;
}

static void EachItemTakesItsOwnHeightAcrossSections() {
    App* app = TestAppNew();
    component::Init(app);
    VariableRows rows;
    rows.variable = true;
    rows.sections = 3;
    rows.counts[0] = 3;
    rows.counts[1] = 0;
    rows.counts[2] = 2;
    rows.heights[0][0] = 36;
    rows.heights[0][1] = 80;
    rows.heights[0][2] = 48;
    rows.heights[2][0] = 120;
    rows.heights[2][1] = 36;
    auto view = EntityNew<VariableHarness>(app);
    auto* self = view.Get(app);
    self->list = EntityNewState<ListState>(app);
    self->rows = &rows;
    self->height = 600;
    Window* win = TestWindowOpen(app, view, 400, 600, 1);
    SettleVariable(win, 2);
    utassert(rows.drawn[0][0] && rows.drawn[0][1] && rows.drawn[0][2]);
    utassert(rows.drawn[2][0] && rows.drawn[2][1]);
    utassert(rows.bottom[0][0] - rows.top[0][0] == 36);
    utassert(rows.bottom[0][1] - rows.top[0][1] == 80);
    utassert(rows.bottom[0][2] - rows.top[0][2] == 48);
    utassert(rows.bottom[2][0] - rows.top[2][0] == 120);
    utassert(rows.bottom[2][1] - rows.top[2][1] == 36);
    utassert(rows.top[0][1] - rows.bottom[0][0] < 1);
    utassert(rows.top[0][2] - rows.bottom[0][1] < 1);
    TestAppFree(app);
}

// list.rs page_keys_move_by_the_items_that_fit.
static void PageKeysMoveByTheItemsThatFit() {
    App* app = TestAppNew();
    component::Init(app);
    VariableRows rows;
    rows.variable = true;
    rows.sections = 3;
    rows.counts[0] = 9;
    rows.counts[1] = 0;
    rows.counts[2] = 9;
    for (int s = 0; s < 3; s++) {
        for (int i = 0; i < rows.counts[s]; i++) {
            rows.heights[s][i] = 20.f * (float)(i % 3 + 1);
        }
    }
    auto view = EntityNew<VariableHarness>(app);
    auto* self = view.Get(app);
    self->list = EntityNewState<ListState>(app);
    self->rows = &rows;
    self->height = 220;
    self->paddingY = 10;
    Window* win = TestWindowOpen(app, view, 400, 220, 1);
    SettleVariable(win, 2);
    ListState* list = self->list.Get(app);
    TestFocus(win, list->focus);
    const int downSection[] = {0, 0, 0, 2, 2, 2, 2};
    const int downRow[] = {0, 4, 8, 3, 7, 8, 8};
    for (int i = 0; i < 7; i++) {
        TestSimulateKeystrokes(win, "pagedown");
        IndexPath ix = ListIndexPathOf(list, list->selected);
        utassert(ix.section == downSection[i] && ix.row == downRow[i]);
    }
    const int upSection[] = {2, 2, 0, 0, 0, 0};
    const int upRow[] = {3, 0, 6, 2, 0, 0};
    for (int i = 0; i < 6; i++) {
        TestSimulateKeystrokes(win, "pageup");
        IndexPath ix = ListIndexPathOf(list, list->selected);
        utassert(ix.section == upSection[i] && ix.row == upRow[i]);
    }
    TestAppFree(app);
}

struct PageSearchHarness {
    Entity<ListState> list = {};
    InputState query;

    static El* Render(PageSearchHarness* self, Ctx* cx) {
        component::ListDelegate delegate;
        delegate.itemsCount = [](Ctx*, void*, int) { return 40; };
        delegate.renderItem = [](Ctx* cx, void*, int, int, int) {
            // SelectDelegate::render_item: ListItem::new(..).h(px(24.)).
            StateStyle style;
            style.Pad(0, 0);
            return component::ListItem::New(cx, Div(cx->a)->H(24))
                ->Style(style);
        };
        return Div(cx->a)->W(300)->H(400)->Child(
            component::List::New(cx, StrL("page-search"), self->list)
                ->WithDelegate(delegate)
                ->Searchable(&self->query, {})
                ->IntoEl());
    }
};

// list.rs page_keys_work_from_the_search_box.
static void PageKeysWorkFromTheSearchBox() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<PageSearchHarness>(app);
    auto* self = view.Get(app);
    self->list = EntityNewState<ListState>(app);
    Window* win = TestWindowOpen(app, view, 300, 400, 1);
    TestDraw(win);
    TestFocus(win, self->query.focus);
    TestSimulateKeystrokes(win, "home down pagedown");
    ListState* list = self->list.Get(app);
    utassert(list->selected == 15);
    TestSimulateKeystrokes(win, "pageup");
    utassert(list->selected == 0);
    TestAppFree(app);
}

static void OneItemIsMeasuredByDefault() {
    App* app = TestAppNew();
    component::Init(app);
    VariableRows rows;
    MixedHeights(&rows, 500);
    rows.variable = false;
    auto view = EntityNew<VariableHarness>(app);
    auto* self = view.Get(app);
    self->list = EntityNewState<ListState>(app);
    self->rows = &rows;
    TestWindowOpen(app, view, 300, 300, 1);
    utassert(rows.rendered >= 1);
    ListState* list = self->list.Get(app);
    Vec<float> heights;
    ListItemHeightsForTest(list, &heights);
    utassert(len(heights) == 500);
    for (int i = 1; i < len(heights); i++) {
        utassert(heights[i] == heights[0]);
    }
    VecReset(heights);
    TestAppFree(app);
}

static void TheFirstFrameHasTheHeightOfEachItem() {
    App* app = TestAppNew();
    component::Init(app);
    VariableRows rows;
    rows.variable = true;
    rows.sections = 1;
    rows.counts[0] = 5;
    float hs[] = {30, 90, 30, 90, 30};
    for (int i = 0; i < 5; i++) {
        rows.heights[0][i] = hs[i];
    }
    auto view = EntityNew<VariableHarness>(app);
    auto* self = view.Get(app);
    self->list = EntityNewState<ListState>(app);
    self->rows = &rows;
    self->height = 400;
    TestWindowOpen(app, view, 300, 400, 1);
    int n = 0;
    for (int i = 0; i < 5; i++) {
        if (rows.drawn[0][i]) {
            n++;
            utassert(rows.bottom[0][i] - rows.top[0][i] == hs[i]);
        }
    }
    utassert(n == 5);
    utassert(VariableStacked(&rows));
    TestAppFree(app);
}

static void ItemsWrapAtTheWidthOfTheList() {
    App* app = TestAppNew();
    component::Init(app);
    VariableRows rows;
    rows.variable = true;
    rows.wraps = true;
    rows.sections = 1;
    rows.counts[0] = 4;
    for (int i = 0; i < 4; i++) {
        rows.heights[0][i] = 20;
    }
    auto view = EntityNew<VariableHarness>(app);
    auto* self = view.Get(app);
    self->list = EntityNewState<ListState>(app);
    self->rows = &rows;
    self->height = 400;
    Window* win = TestWindowOpen(app, view, 400, 400, 1);
    struct Case {
        float width;
        float height;
    } cases[] = {{320, 40}, {310, 60}, {210, 120}, {400, 40}};
    for (const Case& test : cases) {
        self->width = test.width;
        NotifyHarness(app, win, view.id);
        SettleVariable(win, 2);
        ListState* list = self->list.Get(app);
        Vec<float> heights;
        ListItemHeightsForTest(list, &heights);
        utassert(len(heights) == 4);
        for (int i = 0; i < 4; i++) {
            utassert(heights[i] == test.height);
        }
        VecReset(heights);
    }
    TestAppFree(app);
}

static void ScrollingAndTheKeyboardFindItemsOfAnyHeight() {
    App* app = TestAppNew();
    component::Init(app);
    VariableRows rows;
    MixedHeights(&rows, 300);
    rows.variable = true;
    auto view = EntityNew<VariableHarness>(app);
    auto* self = view.Get(app);
    self->list = EntityNewState<ListState>(app);
    self->rows = &rows;
    self->height = 200;
    Window* win = TestWindowOpen(app, view, 400, 200, 1);
    SettleVariable(win, 16);
    ListState* list = self->list.Get(app);
    Vec<float> heights;
    ListItemHeightsForTest(list, &heights);
    utassert(len(heights) == 300);
    for (int i = 0; i < 300; i++) {
        utassert(heights[i] == 20.f * (float)(i % 3 + 1));
    }
    VecReset(heights);

    int targets[] = {1, 150, 299, 40};
    for (int t = 0; t < 4; t++) {
        rows.rendered = 0;
        rows.ClearDrawn();
        Ctx cx = {app, win, win->frameArena, self->list.id};
        ListScrollToItem(list, targets[t], ScrollStrategy::Top);
        NotifyHarness(app, win, view.id);
        TestDraw(win);
        utassert(rows.drawn[0][targets[t]]);
        utassert(rows.top[0][targets[t]] >= -1);
        utassert(rows.bottom[0][targets[t]] <= 201);
        utassert(VariableStacked(&rows));
        utassert(rows.rendered < 60);
    }

    rows.ClearDrawn();
    Ctx cx = {app, win, win->frameArena, self->list.id};
    ListPerform(list, &cx, ListAction::SelectLast, false);
    TestDraw(win);
    utassert(rows.drawn[0][299]);
    utassert(rows.top[0][299] >= -1);
    utassert(rows.bottom[0][299] <= 201);
    for (int row = 298; row >= 285; row--) {
        rows.ClearDrawn();
        cx.a = win->frameArena;
        ListPerform(list, &cx, ListAction::SelectPrev, false);
        TestDraw(win);
        utassert(rows.drawn[0][row]);
        utassert(rows.top[0][row] >= -1);
        utassert(rows.bottom[0][row] <= 201);
        utassert(VariableStacked(&rows));
    }
    TestAppFree(app);
}

static void AListOpensScrolledToAnItem() {
    App* app = TestAppNew();
    component::Init(app);
    VariableRows rows;
    MixedHeights(&rows, 300);
    rows.variable = true;
    rows.wraps = true;
    auto view = EntityNew<VariableHarness>(app);
    auto* self = view.Get(app);
    self->list = EntityNewState<ListState>(app);
    self->rows = &rows;
    self->height = 200;
    ListState* list = self->list.Get(app);
    ListScrollToItem(list, 200, ScrollStrategy::Top);
    Window* win = TestWindowOpen(app, view, 400, 200, 1);
    for (int i = 0; i < 16; i++) {
        rows.ClearDrawn();
        SettleVariable(win, 1);
        utassert(rows.drawn[0][200]);
        utassert(rows.top[0][200] >= -1);
        utassert(rows.bottom[0][200] <= 201);
        utassert(VariableStacked(&rows));
    }
    TestAppFree(app);
}

static void AnItemThatChangesIsMeasuredWhenDrawn() {
    App* app = TestAppNew();
    component::Init(app);
    VariableRows rows;
    rows.variable = true;
    rows.sections = 1;
    rows.counts[0] = 100;
    for (int i = 0; i < 100; i++) {
        rows.heights[0][i] = 40;
    }
    auto view = EntityNew<VariableHarness>(app);
    auto* self = view.Get(app);
    self->list = EntityNewState<ListState>(app);
    self->rows = &rows;
    self->height = 200;
    Window* win = TestWindowOpen(app, view, 400, 200, 1);
    SettleVariable(win, 8);

    rows.heights[0][1] = 90;
    rows.heights[0][70] = 90;
    rows.ClearDrawn();
    NotifyHarness(app, win, view.id);
    TestDraw(win);
    utassert(rows.drawn[0][1]);
    utassert(rows.bottom[0][1] - rows.top[0][1] == 90);
    utassert(rows.top[0][1] >= -1);
    utassert(rows.bottom[0][1] <= 201);

    rows.ClearDrawn();
    ListState* list = self->list.Get(app);
    ListScrollToItem(list, 70, ScrollStrategy::Top);
    TestDraw(win);
    utassert(rows.drawn[0][70]);
    utassert(rows.bottom[0][70] - rows.top[0][70] == 90);
    utassert(rows.top[0][70] >= -1);
    utassert(rows.bottom[0][70] <= 201);
    TestAppFree(app);
}

static void OpenScrolledVariable(App* app, VariableRows* rows,
                                 Entity<VariableHarness>* viewOut,
                                 Window** winOut) {
    component::Init(app);
    rows->variable = true;
    MixedHeights(rows, 300);
    auto view = EntityNew<VariableHarness>(app);
    auto* self = view.Get(app);
    self->list = EntityNewState<ListState>(app);
    self->rows = rows;
    self->height = 400;
    ListState* list = self->list.Get(app);
    ListScrollToItem(list, 150, ScrollStrategy::Top);
    Window* win = TestWindowOpen(app, view, 400, 400, 1);
    SettleVariable(win, 16);
    *viewOut = view;
    *winOut = win;
}

static void SetListScrollY(ListState* list, float y) {
    if (y < 0) {
        y = 0;
    }
    list->scrollY = y;
}

static bool VariableScrollsUpTo(VariableRows* rows, ListState* list,
                                Window* win, int row) {
    rows->ClearDrawn();
    TestDraw(win);
    float prevTop[300];
    bool prevDrawn[300];
    for (int i = 0; i < 300; i++) {
        prevDrawn[i] = rows->drawn[0][i];
        prevTop[i] = rows->top[0][i];
    }
    for (int frame = 0; frame < 200; frame++) {
        SetListScrollY(list, list->scrollY - 17);
        rows->ClearDrawn();
        TestDraw(win);
        if (!VariableStacked(rows)) {
            return false;
        }
        bool found = false;
        float moved = 0;
        for (int i = 0; i < 300; i++) {
            if (rows->drawn[0][i] && prevDrawn[i]) {
                moved = rows->top[0][i] - prevTop[i];
                found = true;
                break;
            }
        }
        if (!found) {
            return false;
        }
        if (moved - 17 >= 1 || 17 - moved >= 1) {
            return false;
        }
        for (int i = 0; i < 300; i++) {
            prevDrawn[i] = rows->drawn[0][i];
            prevTop[i] = rows->top[0][i];
        }
    }
    int first = -1;
    for (int i = 0; i < 300; i++) {
        if (rows->drawn[0][i]) {
            first = i;
            break;
        }
    }
    return first >= 0 && first < row;
}

static void ScrollingUpIsEvenAfterAllItemsChange() {
    App* app = TestAppNew();
    VariableRows rows;
    Entity<VariableHarness> view = {};
    Window* win = nullptr;
    OpenScrolledVariable(app, &rows, &view, &win);
    for (int i = 0; i < 150; i++) {
        float tmp = rows.heights[0][i];
        rows.heights[0][i] = rows.heights[0][299 - i];
        rows.heights[0][299 - i] = tmp;
    }
    rows.ClearDrawn();
    NotifyHarness(app, win, view.id);
    TestDraw(win);
    utassert(VariableStacked(&rows));
    auto* self = view.Get(app);
    ListState* list = self->list.Get(app);
    utassert(VariableScrollsUpTo(&rows, list, win, 100));
    TestAppFree(app);
}

static void ScrollingUpIsEvenAfterAnItemOutOfViewChanges() {
    App* app = TestAppNew();
    VariableRows rows;
    Entity<VariableHarness> view = {};
    Window* win = nullptr;
    OpenScrolledVariable(app, &rows, &view, &win);
    auto* self = view.Get(app);
    ListState* list = self->list.Get(app);
    struct Case {
        float heights[3];
        int n;
        float paddingY;
    } cases[] = {
        {{97, 0, 0}, 1, 0},  {{5, 0, 0}, 1, 0},  {{5, 97, 5}, 3, 0},
        {{97, 0, 0}, 1, 30}, {{5, 0, 0}, 1, 30},
    };
    for (const Case& test : cases) {
        self->paddingY = test.paddingY;
        NotifyHarness(app, win, view.id);
        ListScrollToItem(list, 200, ScrollStrategy::Top);
        TestDraw(win);
        ListScrollToItem(list, 150, ScrollStrategy::Top);
        TestDraw(win);
        for (int i = 0; i < test.n; i++) {
            rows.heights[0][120 + i] = test.heights[i];
        }
        rows.ClearDrawn();
        NotifyHarness(app, win, view.id);
        TestDraw(win);
        utassert(VariableScrollsUpTo(&rows, list, win, 120));
        SettleVariable(win, 16);
        for (int i = 0; i < 300; i++) {
            rows.heights[0][i] = 20.f * (float)(i % 3 + 1);
        }
    }
    TestAppFree(app);
}

static void ItemsOutOfViewAreMeasuredAgainAfterAChange() {
    App* app = TestAppNew();
    VariableRows rows;
    Entity<VariableHarness> view = {};
    Window* win = nullptr;
    OpenScrolledVariable(app, &rows, &view, &win);
    for (int i = 0; i < 300; i++) {
        rows.heights[0][i] += 30;
    }
    NotifyHarness(app, win, view.id);
    TestDraw(win);
    SettleVariable(win, 16);
    auto* self = view.Get(app);
    ListState* list = self->list.Get(app);
    Vec<float> heights;
    ListItemHeightsForTest(list, &heights);
    utassert(len(heights) == 300);
    for (int i = 0; i < 300; i++) {
        utassert(heights[i] == rows.heights[0][i]);
    }
    VecReset(heights);
    TestAppFree(app);
}

static void AnItemInViewGrowsDownwards() {
    App* app = TestAppNew();
    VariableRows rows;
    Entity<VariableHarness> view = {};
    Window* win = nullptr;
    OpenScrolledVariable(app, &rows, &view, &win);
    auto* self = view.Get(app);
    ListState* list = self->list.Get(app);
    SetListScrollY(list, list->scrollY - 17);
    rows.ClearDrawn();
    TestDraw(win);
    int seen[8];
    float tops[8];
    float bottoms[8];
    int n = 0;
    for (int i = 0; i < 300 && n < 8; i++) {
        // Overdraw paints a row above the view; the test is about items in
        // view, whose top stays when they grow.
        if (rows.drawn[0][i] && rows.top[0][i] >= -1) {
            seen[n] = i;
            tops[n] = rows.top[0][i];
            bottoms[n] = rows.bottom[0][i];
            n++;
        }
    }
    utassert(n >= 3);
    int picks[] = {0, 2};
    for (int p = 0; p < 2; p++) {
        int nth = picks[p];
        int row = seen[nth];
        rows.heights[0][row] += 50;
        rows.ClearDrawn();
        NotifyHarness(app, win, view.id);
        TestDraw(win);
        utassert(rows.drawn[0][row]);
        utassert(rows.top[0][row] == tops[nth]);
        utassert(rows.bottom[0][row] == bottoms[nth] + 50);
        utassert(VariableStacked(&rows));
        rows.heights[0][row] -= 50;
        rows.ClearDrawn();
        NotifyHarness(app, win, view.id);
        TestDraw(win);
        utassert(rows.drawn[0][row]);
        utassert(rows.top[0][row] == tops[nth]);
        utassert(rows.bottom[0][row] == bottoms[nth]);
    }
    TestAppFree(app);
}

static void AWheelScrollRevealsTheScrollbar();

void TestList() {
    TheInputOffersAListAndStillAcceptsFreeText();
    TheInputIsAnEditableComboBoxThatReportsTheOpenPopup();
    TheKeyTable();
    HomeAndEndSelectTheFirstAndLastEnabledItems();
    PageKeysSelectAnEnabledItemAPageAway();
    APageKeySelectsOnlyOneItem();
    NextAndPrevWrap();
    AnEmptyListHasNowhereToGo();
    NextFromNothingSkipsEmptyLeadingSections();
    TheFlattenedRowsAreHeaderItemsFooter();
    AnEmptySectionTakesItsHeaderWithIt();
    AListWithNoSectionsIsOneSection();
    LoadMoreAsksNearTheEnd();
    EachRowKindKeepsItsOwnHeight();
    TheHeightsAreRebuiltOnlyWhenSomethingMoved();
    AListThatHasNotMeasuredHasNoHeights();
    TheDelegateTableOwnsTheWholeContract();
    MeasuresAnExistingRowWhenTheRequestedItemIsAbsent();
    ASearchSelectsTheFirstRowOfItsResults();
    ASearchHighlightsTheFirstEnabledMatch();
    GoingBackToThePreviousQuerySearchesItAgain();
    MeasuresSectionChromeFromASectionThatRenders();
    ListStateHasListRole();
    ListRowsAreNumberedAcrossSections();
    AListWithoutAHeightFillsItsBox();
    ListItemReportsDisabledAccessibilityState();
    ListItemAccentSelectionUsesAccentForeground();
    MultipleListSelectsOnClickAndConfirmsOnDoubleClick();
    EachItemTakesItsOwnHeightAcrossSections();
    PageKeysMoveByTheItemsThatFit();
    PageKeysWorkFromTheSearchBox();
    OneItemIsMeasuredByDefault();
    TheFirstFrameHasTheHeightOfEachItem();
    ItemsWrapAtTheWidthOfTheList();
    ScrollingAndTheKeyboardFindItemsOfAnyHeight();
    AListOpensScrolledToAnItem();
    AnItemThatChangesIsMeasuredWhenDrawn();
    ScrollingUpIsEvenAfterAllItemsChange();
    ScrollingUpIsEvenAfterAnItemOutOfViewChanges();
    ItemsOutOfViewAreMeasuredAgainAfterAChange();
    AnItemInViewGrowsDownwards();
    AWheelScrollRevealsTheScrollbar();
}

struct WheelRevealDelegate {
    static int Sections(Ctx*, void*) { return 1; }
    static int Items(Ctx*, void*, int) { return 40; }
    static component::ListItem* Item(Ctx* cx, void*, int, int row, int) {
        return component::ListItem::New(cx, Div(cx->a)
                                                ->H(row == 0 ? 36.f : 48.f));
    }
};

struct BounceList {
    Entity<ListState> list = {};

    static El* Render(BounceList* self, Ctx* cx) {
        component::ListDelegate delegate;
        delegate.sectionsCount = &WheelRevealDelegate::Sections;
        delegate.itemsCount = &WheelRevealDelegate::Items;
        delegate.renderItem = &WheelRevealDelegate::Item;
        return Div(cx->a)->W(240)->H(200)->Child(
            component::List::New(cx, StrL("wheel-list"), self->list)
                ->WithDelegate(delegate)
                ->ScrollBounce(true)
                ->IntoEl());
    }
};

static float ListScrollY(App* app, Entity<BounceList> view) {
    ListState* list = view.Get(app)->list.Get(app);
    return list ? list->scrollY : 0;
}

static bool ListTrackTakesAPress(App* app, Window* win,
                                 Entity<BounceList> view) {
    float before = ListScrollY(app, view);
    TestSimulateClick(win, Point{235, 190});
    return ListScrollY(app, view) != before;
}

// list.rs a_wheel_scroll_reveals_the_scrollbar.
static void AWheelScrollRevealsTheScrollbar() {
    App* app = TestAppNew();
    component::Init(app);
    ScrollbarModeSet(app, ScrollbarMode::Scrolling);
    auto view = EntityNew<BounceList>(app);
    view.Get(app)->list = EntityNewState<ListState>(app);
    Window* win = TestWindowOpen(app, view, 240, 200, 1);
    TestDraw(win);
    utassert(!ListTrackTakesAPress(app, win, view));

    PlatformInput wheel =
        InputScrollWheel(100, 100, 0, -40, true, {}, TouchPhase::Moved);
    WindowDispatchInput(win, &wheel);
    TestFlushEffects(app);
    TestRunUntilParked(app);
    utassert(ListScrollY(app, view) > 0);
    TestAdvanceClock(app, 500);
    TestDraw(win);
    utassert(ListTrackTakesAPress(app, win, view));
    TestAppFree(app);
}
