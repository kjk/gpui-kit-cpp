#include "ui/i18n.h"
#include "base/layout_direction.h"
#include "ui/list.h"
#include "base/list_settings.h"
#include "ui/input.h"
#include "ui/skeleton.h"

namespace gpui {

namespace component {

ListItem* ListItem::New(Ctx* cx, El* child) {
    Arena* a = cx->a;
    ListItem* it = ArenaNew<ListItem>(a);
    it->a = a;
    it->cx = cx;
    it->child = child;
    return it;
}
ListItem* ListItem::Selected(bool v) {
    selected = v;
    return this;
}
ListItem* ListItem::SecondarySelected(bool v) {
    secondarySelected = v;
    return this;
}
ListItem* ListItem::SelectedNeighbors(bool previous, bool next) {
    previousSelected = previous;
    nextSelected = next;
    return this;
}
ListItem* ListItem::Confirmed(bool v) {
    confirmed = v;
    return this;
}
ListItem* ListItem::CheckIcon(IconName icon) {
    checkIcon = icon;
    return this;
}
ListItem* ListItem::Disabled(bool v) {
    disabled = v;
    return this;
}
ListItem* ListItem::Style(const StateStyle& s) {
    style = s;
    return this;
}

ListItem* ListItem::AccessibilityLabel(Str label) {
    accessibilityLabel = label;
    return this;
}
ListItem* ListItem::AccessibilityId(Str value) {
    accessibilityId = value;
    return this;
}

El* ListItem::IntoEl(Str id, Listener onClick, Listener onMouseDown) {
    const Theme& th = ThemeNow(cx->app);
    El* row = Div(a)
                  ->Role(AccessibilityRole::ListItem)
                  ->AriaSelected(selected)
                  ->AriaDisabled(disabled)
                  ->FlexRowDir(cx->app)
                  ->W(kFill)
                  ->PadX(Rems(cx, 0.75f)) // px_3
                  ->PadY(Rems(cx, 0.25f)) // py_1
                  ->Gap(Rems(cx, 0.25f))  // gap_x_1
                  ->Font(16)              // text_base
                  ->Fg(disabled ? th.mutedFg : th.foreground)
                  ->ItemsCenter()
                  ->JustifyBetween()
                  ->Radius(th.radius);
    if (selected && (previousSelected || nextSelected)) {
        float r = th.radius;
        row->Corners(previousSelected ? 0.f : r, previousSelected ? 0.f : r,
                     nextSelected ? 0.f : r, nextSelected ? 0.f : r);
    }
    // list_item.rs registers `hover` for every selectable item and leaves
    // the style empty while the item is active (confirmed, selected or right
    // clicked): an active item takes no hover background.
    bool isActive = confirmed || selected || secondarySelected;
    if (!disabled && !isActive) {
        row->HoverBg(th.tokens.listHover);
    }
    // refine_style(&self.style), here rather than through `ElRefine`: a
    // refinement put on the element lands at layout time and would win over
    // the selection below it, where list_item.rs applies the caller's style
    // first and lets the selection refine it.
    if (style.set) {
        StyleApplyFields(&row->style, style.style, style.set);
    }
    if (accessibilityLabel.s) {
        row->AriaLabel(accessibilityLabel);
    }
    if (accessibilityId.s) {
        row->AccessibilityId(accessibilityId);
    }
    if (!disabled && selected) {
        // list_item.rs: the selection takes the active highlight when the
        // setting is on — the list.active tint — and plain `accent` when it
        // is off.
        ListActiveStyle st =
            ListActiveStyleOf(ListSettingsNow(cx->app), th.tokens.listActive,
                              th.listActiveBorder, th.tokens.accent, true);
        row->Bg(st.bg);
        // The active highlight is a faint tint and keeps the page
        // foreground. An accent fill pairs with accent_foreground.
        if (!ListSettingsNow(cx->app).activeHighlight) {
            row->Fg(th.accentFg);
        }
    }
    // `h_flex().w_full().justify_between().gap_x_1()`: the children take
    // the row, beside the check slot when the item has a check icon --
    // `div().w_5()`, holding the small muted mark once it is confirmed.
    El* content = Div(a)
                      ->FlexRowDir(cx->app)
                      ->W(kFill)
                      ->ItemsCenter()
                      ->JustifyBetween()
                      ->Gap(Rems(cx, 0.25f));
    El* children = Div(a)->W(kFill);
    if (child) {
        children->Child(child);
    }
    content->Child(children);
    if (checkIcon != IconName::None) {
        El* slot = Div(a)
                       ->FlexRowDir(cx->app)
                       ->W(Rems(cx, 1.25f))
                       ->ItemsCenter()
                       ->JustifyCenter()
                       ->Shrink0();
        if (confirmed) {
            slot->Child(IconEl(a, checkIcon, UiIconPx(cx, UiSize::Small))
                            ->Fg(th.mutedFg));
        }
        content->Child(slot);
    }
    row->Child(content);
    if (!disabled && secondarySelected) {
        // list_item.rs: a right-clicked item is outlined in `selection`, the
        // token Table uses for its right-clicked row, on top of whatever
        // background it has. The outline is an absolute child, so it repeats
        // the item's own radius.
        row->Child(ListActiveOverlay(a, th.selection, row->style.radius));
    }
    if (!disabled) {
        BindClick(row, id, onClick);
        if (onMouseDown.IsValid()) {
            row->OnMouseDown(onMouseDown);
        }
    }
    return row;
}

List* List::New(Ctx* cx, Str id, Entity<ListState> state) {
    Arena* a = cx->a;
    List* l = ArenaNew<List>(a);
    l->a = a;
    l->cx = cx;
    l->id = id;
    l->state = state;
    return l;
}
List* List::WithDelegate(const ListDelegate& value) {
    delegate = value;
    delegateSet = true;
    return this;
}
List* List::Sections(const int* counts, int n) {
    ListState* s = state.Get(cx);
    if (s) {
        ListSetSections(s, counts, n, delegate.renderSectionHeader != nullptr,
                        delegate.renderSectionFooter != nullptr);
    }
    return this;
}
List* List::Count(int n) {
    ListState* s = state.Get(cx);
    if (s) {
        ListSetCount(s, n);
    }
    return this;
}
List* List::Items(void* d, ListItem* (*fn)(Ctx*, void*, int, int, int)) {
    delegate.data = d;
    delegate.renderItem = fn;
    return this;
}
List* List::Headers(El* (*headerFn)(Ctx*, void*, int),
                    El* (*footerFn)(Ctx*, void*, int)) {
    delegate.renderSectionHeader = headerFn;
    delegate.renderSectionFooter = footerFn;
    // The flattening depends on whether there are headers and footers at all,
    // so a list that says so after its sections says it again.
    ListState* s = state.Get(cx);
    if (s) {
        s->sectionHeaders = delegate.renderSectionHeader != nullptr;
        s->sectionFooters = delegate.renderSectionFooter != nullptr;
    }
    return this;
}
ListItem* ListSeparatorItem(Ctx* cx, El* child) {
    return ListItem::New(cx, child)->Disabled(true);
}

List* List::Searchable(InputState* s, Listener onFocus) {
    search = s;
    onSearchFocus = onFocus;
    return this;
}

List* List::SearchPlaceholder(Str value) {
    searchPlaceholder = value;
    return this;
}

List* List::WithSize(UiSize value) {
    size = value;
    return this;
}

List* List::ScrollbarVisible(bool value) {
    scrollbarVisible = value;
    return this;
}

List* List::ScrollBounce(bool value) {
    scrollBounce = value ? 1 : 0;
    return this;
}

List* List::Padding(float value) {
    padding = value < 0 ? 0 : value;
    return this;
}

List* List::VariableItemHeight(bool value) {
    variableItemHeight = value;
    return this;
}

List* List::Loading(El* e) {
    loading = e;
    return this;
}

List* List::Initial(El* e) {
    initial = e;
    return this;
}
List* List::Empty(El* e) {
    empty = e;
    return this;
}
// The query row, in rems: the field with appearance(false), the Medium
// input's h_8, and its bottom border. And the rows a list that fills its box
// builds with before it has been laid out, the height a List had before it
// filled.
static const float kListSearchRowRems = 2;
static const float kListDefaultH = 320;

List* List::H(float px) {
    h = px;
    return this;
}

// list/loading.rs: three placeholder rows, each a wide bar over a narrower
// secondary one. Rust builds them out of ListItem so they carry a row's own
// padding; the shape is the same either way.
El* ListLoadingView(Ctx* cx, float h) {
    Arena* a = cx->a;
    // py_2p5 gap_3 around the rows; gap_1p5, h_5 w_48 and h_3 w_64 in them.
    El* body = Div(a)
                   ->FlexCol()
                   ->W(kFill)
                   ->PadY(Rems(cx, 0.625f))
                   ->Gap(Rems(cx, 0.75f));
    if (h > 0) {
        body->H(h);
    }
    for (int i = 0; i < 3; i++) {
        body->Child(Div(a)
                        ->FlexCol()
                        ->W(kFill)
                        // The disabled ListItem around it: px_3 py_1.
                        ->PadX(Rems(cx, 0.75f))
                        ->PadY(Rems(cx, 0.25f))
                        ->Gap(Rems(cx, 0.375f))
                        // max_w_full: the bars keep their own widths and a
                        // list narrower than they are clips them rather than
                        // letting them hang over its edge.
                        ->ItemsStart()
                        ->ClipX()
                        ->Child(Skeleton::New(cx)
                                    ->W(Rems(cx, 12.f))
                                    ->H(Rems(cx, 1.25f))
                                    ->IntoEl())
                        ->Child(Skeleton::New(cx)
                                    ->Secondary()
                                    ->W(Rems(cx, 16.f))
                                    ->H(Rems(cx, 0.75f))
                                    ->IntoEl()));
    }
    return body;
}

// render_empty: an Inbox icon in muted_foreground at 60%, centred in what the
// list would have filled.
// render_empty is `size_full()`: a fixed list's rows area, or what a list
// that fills its box leaves under the query row (`h` 0).
static El* DefaultEmpty(Ctx* cx, float h) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    El* box = Div(a)->FlexCol()->W(kFill);
    if (h > 0) {
        box->H(h);
    } else {
        box->Flex1()->MinH(0);
    }
    return box->ItemsCenter()
        ->JustifyCenter()
        ->Child(IconEl(a, IconName::Inbox, Rems(cx, 3.f)) // size_12
                    ->Fg(RgbaOpacity(th.mutedFg, 0.6f)));
}

// The list as its box is laid out: the viewport scroll_to_item measures
// against and load_more looks past, taken from the bounds layout gave it.
// The rows themselves are bound at prepaint by the VirtualList body.
static bool ListViewportAt(void* data, Ctx* cx, El*, float height) {
    auto* s = (ListState*)data;
    s->viewportH = height;
    int total = ListRowCount(s);
    const float* sizes = ListRowHeights(s);
    VirtualRange range =
        sizes ? VirtualListVisibleRange(sizes, total, s->scrollY, height)
              : VirtualListVisibleRows(total, s->rowH, s->scrollY, height);
    // The first item in view, which the next measure keeps in place when
    // the list scrolls up. The virtual list's row callback also runs while
    // a sample is measured, so the visible range is the one that counts.
    if (s->variableItemHeight) {
        s->hasFirstDrawnItem = false;
        for (int r = range.first; r < range.end; r++) {
            ListRow row = ListRowAt(s, r);
            if (row.kind == ListRowKind::Entry) {
                s->firstDrawnItem = row.Path();
                s->hasFirstDrawnItem = true;
                break;
            }
        }
    }
    if (!s->loading && s->count > 0 && ListShouldLoadMore(s, range.end) &&
        s->onLoadMore.IsValid()) {
        ListRequestLoadMore(s, cx);
    }
    return false;
}

void ListSyncDelegate(Ctx* cx, ListState* s, const ListDelegate& delegate,
                      bool delegateSet) {
    if (!s) return;
    s->itemKey = delegate.itemKey;
    s->itemKeyData = delegate.data;
    s->itemDisabled = delegate.itemDisabled;
    s->itemDisabledData = delegate.data;
    s->onPerformSearch = delegate.performSearch;
    s->onCancelSearch = delegate.cancelSearch;
    s->onSetSelectedIndex = delegate.setSelectedIndex;
    s->onSetRightClickedIndex = delegate.setRightClickedIndex;
    s->onConfirm = delegate.confirm;
    s->onCancel = delegate.cancel;
    s->countSource = {};
    if (delegateSet) {
        s->onLoadMore = delegate.loadMore;
        if (delegate.itemsCount) {
            auto* win = cx->win;
            uint64_t frame =
                win ? win->frameSeq + (win->inDrawFrame ? 1 : 0) : 0;
            s->countSource = {*cx, frame, delegate.data, delegate.sectionsCount,
                              delegate.itemsCount};
            s->countSource.Refresh(s);
            s->sectionHeaders = delegate.renderSectionHeader != nullptr;
            s->sectionFooters = delegate.renderSectionFooter != nullptr;
        }
        s->variableItemHeight = delegate.variableItemHeight
                                    ? delegate
                                          .variableItemHeight(cx, delegate.data)
                                    : false;
        s->loading =
            delegate.isLoading ? delegate.isLoading(cx, delegate.data) : false;
        s->hasMore =
            delegate.hasMore ? delegate.hasMore(cx, delegate.data) : false;
        s->loadMoreThreshold = delegate.loadMoreThreshold
                                   ? delegate.loadMoreThreshold(delegate.data)
                                   : 20;
        if (s->loadMoreThreshold < 0) {
            s->loadMoreThreshold = 0;
        }
    }
    if (s->highlightSearchResults) {
        s->highlightSearchResults = false;
        ListSetSelectedIndex(s, cx, ListFirstEnabled(s), false);
    }
}

float List::ContentHeight(float maxH) const {
    const ListState* s = state.Get(cx);
    if (!s || s->loading) return maxH;
    float height = (float)s->count * s->rowH;
    if (s->variableItemHeight && len(s->itemHeights) == s->count) {
        height = 0;
        for (int i = 0; i < s->count; i++) {
            height += s->itemHeights[i];
        }
    }
    if (s->sectionHeaders || s->sectionFooters) {
        for (int i = 0; i < len(s->sectionCounts); i++) {
            if (s->sectionCounts[i] > 0) {
                height += s->headerH + s->footerH;
            }
        }
    }
    return std::min(maxH, height + padding * 2);
}

struct ListMeasureUser {
    Ctx* cx = nullptr;
    ListState* s = nullptr;
    ListDelegate delegate = {};
    float width = 0;
};

static float MeasureVariableListItem(void* user, int entry) {
    auto* u = (ListMeasureUser*)user;
    if (!u || !u->s || !u->delegate.renderItem || entry < 0) {
        return 0;
    }
    IndexPath path = ListIndexPathOf(u->s, entry);
    ListItem* item = u->delegate.renderItem(u->cx, u->delegate.data,
                                            path.section, path.row, entry);
    if (!item) {
        return 0;
    }
    return MeasureElAtWidth(u->cx->win ? &u->cx->win->paint : nullptr,
                            item->IntoEl(StrL("list-measure"), {}, {}),
                            u->width)
        .h;
}

// The first item in view, from `first` on, and where it starts.
static void ListTopItem(const ListState* s, float headerH, float footerH,
                        float offset, int first, int* row, float* top) {
    int at = 0;
    float y = 0;
    int n = len(s->itemHeights);
    for (int section = 0; section < len(s->sectionCounts); section++) {
        int count = s->sectionCounts[section];
        if (count <= 0) {
            continue;
        }
        y += headerH;
        for (int i = 0; i < count; i++) {
            float h = at < n ? s->itemHeights[at] : s->rowH;
            if ((at >= first && y + h > offset) || at + 1 == n) {
                *row = at;
                *top = y;
                return;
            }
            y += h;
            at++;
        }
        y += footerH;
    }
    *row = at;
    *top = y;
}

static bool ListMeasureKeyMatches(const ListState* s, float width, float rem) {
    if (s->itemMeasureWidth != width || s->itemMeasureRem != rem) {
        return false;
    }
    if (len(s->itemMeasureSections) != len(s->sectionCounts)) {
        return false;
    }
    for (int i = 0; i < len(s->sectionCounts); i++) {
        if (s->itemMeasureSections[i] != s->sectionCounts[i]) {
            return false;
        }
    }
    return true;
}

static void ListRememberMeasureKey(ListState* s, float width, float rem) {
    s->itemMeasureWidth = width;
    s->itemMeasureRem = rem;
    VecClear(s->itemMeasureSections);
    for (int i = 0; i < len(s->sectionCounts); i++) {
        VecAppend(s->itemMeasureSections, s->sectionCounts[i]);
    }
}

// measure_item_heights: items near the view now, and the rest over the next
// frames. Those in view are measured again each time, because nothing tells
// the list when a delegate's items show something else.
static void ListMeasureVariableItemHeights(Ctx* cx, ListState* s,
                                           const ListDelegate& delegate,
                                           float headerH, float footerH,
                                           float viewH, float padding) {
    const int kItemsPerFrame = 24;
    WinSize winSize = cx->win ? WindowSize(cx->win) : WinSize{};
    float width = s->hasDrawnItemsSize ? s->drawnItemsW : winSize.dipW;
    float height = s->hasDrawnItemsSize ? s->drawnItemsH : winSize.dipH;
    if (width <= 0) {
        width = 1;
    }
    float rem = cx->win ? cx->win->remSize : 16;
    int items = s->count;
    bool keySame = ListMeasureKeyMatches(s, width, rem);
    bool fresh = false;
    if (!keySame) {
        if (len(s->itemHeights) > 0) {
            ListItemHeightsResize(s, items);
            ListItemHeightsInvalidate(s);
        } else {
            fresh = true;
            ListItemHeightsReset(s, items, 0);
        }
        ListRememberMeasureKey(s, width, rem);
    } else if (len(s->itemHeights) != items) {
        ListItemHeightsResize(s, items);
        ListItemHeightsInvalidate(s);
    }
    if (ListItemHeightsComplete(s) && items == 0) {
        return;
    }

    ListMeasureUser user;
    user.cx = cx;
    user.s = s;
    user.delegate = delegate;
    user.width = width;

    int target = -1;
    if (s->hasDeferredScroll) {
        target = s->deferredScrollEntry >= 0
                     ? s->deferredScrollEntry
                     : ListEntryOf(s, s->deferredScroll);
    }
    if (fresh) {
        // ItemHeights::new keeps the seed as the estimate and leaves every
        // item unmeasured, so the items around the view measure it again.
        int seed = target >= 0 ? target : 0;
        float estimate = items > 0 ? MeasureVariableListItem(&user, seed) : 0;
        ListItemHeightsReset(s, items, estimate);
    }

    Vec<float> before;
    VecAppendVec(before, s->itemHeights);
    int first = 0;
    if (s->hasFirstDrawnItem && s->scrollY > 0) {
        first = ListEntryOf(s, s->firstDrawnItem);
        if (first < 0) {
            first = 0;
        }
    }
    int anchor = 0;
    float anchorTop = 0;
    ListTopItem(s, headerH, footerH, s->scrollY, first, &anchor, &anchorTop);
    if (anchorTop - s->scrollY >= height) {
        ListTopItem(s, headerH, footerH, s->scrollY, 0, &anchor, &anchorTop);
    }
    float hidden = s->scrollY - anchorTop;
    if (hidden < 0) {
        hidden = 0;
    }
    if (anchor >= 0 && anchor < len(before) && hidden > before[anchor]) {
        hidden = before[anchor];
    }

    float extent = viewH > 0 ? viewH : height;
    int count = 0;
    if (target >= 0) {
        count = ListItemHeightsRemeasure(s, target, height, height,
                                         &MeasureVariableListItem, &user);
    } else {
        float top = anchorTop - s->scrollY;
        count = ListItemHeightsRemeasure(s, anchor, top + padding, height - top,
                                         &MeasureVariableListItem, &user);
    }
    if (target >= 0) {
        count += ListItemHeightsMeasureAround(s, target, extent,
                                              &MeasureVariableListItem, &user);
    } else {
        count += ListItemHeightsMeasureAround(s, anchor, extent + hidden,
                                              &MeasureVariableListItem, &user);
    }
    if (fresh) {
        count += ListItemHeightsMeasureAround(s, 0, extent,
                                              &MeasureVariableListItem, &user);
    }
    int remain = kItemsPerFrame - count;
    if (remain < 0) {
        remain = 0;
    }
    ListItemHeightsMeasureNext(s, remain, &MeasureVariableListItem, &user);

    if (!fresh && s->scrollY > 0 && anchorTop > 0) {
        float moved = 0;
        int n = anchor < len(s->itemHeights) ? anchor : len(s->itemHeights);
        for (int i = 0; i < n && i < len(before); i++) {
            moved += s->itemHeights[i] - before[i];
        }
        if (moved != 0) {
            s->scrollY += moved;
            if (s->scrollY < 0) {
                s->scrollY = 0;
            }
        }
    }
    VecReset(before);
    if (!ListItemHeightsComplete(s) && cx->win) {
        WindowRequestAnimationFrame(cx->win);
    }
}

struct ListDrawnSize {
    ListState* s = nullptr;
    float padding = 0;
};

static void ListRecordDrawnSize(PaintCtx* ctx, El* e, void* user) {
    auto* slot = (ListDrawnSize*)user;
    if (!slot || !slot->s || !e) {
        return;
    }
    float width = e->w - slot->padding * 2;
    // Rust records the list's bounds height, search row included.
    float height = e->h;
    if (width <= 0) {
        return;
    }
    if (!slot->s->hasDrawnItemsSize || slot->s->drawnItemsW != width ||
        slot->s->drawnItemsH != height) {
        slot->s->drawnItemsW = width;
        slot->s->drawnItemsH = height;
        slot->s->hasDrawnItemsSize = true;
        if (ctx && ctx->window) {
            WindowRequestAnimationFrame(ctx->window);
        }
    }
}

El* List::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    ListState* s = state.Get(cx);
    if (s) {
        s->self = state;
        s->queryInput = search;
        ListSyncDelegate(cx, s, delegate, delegateSet);
        if (!delegateSet) {
            s->variableItemHeight = variableItemHeight;
        }
    }

    // Two elements, because Rust has two views. `List::render` is
    // `div().id("list").refine_style(&self.style).child(state)`, and the
    // state's own render is the `v_flex().id("list-state")` that declares the
    // key context, tracks the focus, carries the List role and holds the query
    // row and the rows. The outer one is what the caller styles: the p_8, the
    // border and the radius here are the story's.
    El* root = Div(a)->PathClick(id)->FlexCol()->W(kFill);
    // `v_flex().size_full().relative().overflow_hidden()`: no gap between the
    // query row and the rows under it — the row's own bottom border is what
    // separates them.
    El* inner = Div(a)->FlexCol()->W(kFill);
    root->Child(inner);
    // A list without a fixed height is `size_full()`, and its rows take
    // what the query row leaves.
    bool fill = h <= 0;
    if (fill) {
        // min_h_0 stands in for Rust's `overflow_hidden()` on the state's
        // v_flex, which is what lets a size_full list that a caller made
        // flex_1 shrink to what its siblings leave: a clipping box has no
        // content-based minimum. The rows clip in the body as it is.
        root->H(kFill)->MinH(0);
        inner->Flex1()->MinH(0);
    }
    // The viewport worked out before layout: what the list's box held last
    // frame less the query row and the rows' padding (UseLaidOutHeight), and
    // on the first frame the fixed height or 320. A box laid out at another
    // height corrects it at prepaint (ListViewportAt), and the rows are bound
    // there by the VirtualList body from the bounds it was given.
    float searchH = search ? Rems(cx, kListSearchRowRems) : 0;
    float first = h > 0 ? h : kListDefaultH;
    LaidOutHeight* laid = UseLaidOutHeight(cx, id, first);
    if (laid) {
        laid->contentBox = true;
        laid->inset = searchH + padding * 2;
    }
    float viewH = laid ? laid->built : first;
    if (s) {
        TrackLaidOutHeight(cx, root, laid, &ListViewportAt, s);
    } else {
        TrackLaidOutHeight(cx, root, laid);
    }
    if (search) {
        // list.rs: `div().px_2().border_b_1().child(Input::new(..)
        // .prefix(Icon::new(Search)).cleanable(true).p_0().appearance(false))`
        // — the magnifier is the field's own prefix, so the gap between it
        // and the text is the input's, not a row's.
        El* searchRow = Div(a)
                            ->FlexRow()
                            ->W(kFill)
                            ->H(searchH)
                            ->Shrink0()
                            ->ItemsCenter()
                            ->BorderB(1, th.border);
        // InputState::new(..).placeholder(t!("List.search_placeholder")),
        // which is "Search..." in the locale this tree ships. Rust sets it on
        // the state when the list makes it, so a caller that gave a field of
        // its own with a placeholder already on it keeps that one.
        InputSetPlaceholder(search, searchPlaceholder.s
                                        ? searchPlaceholder
                                        : Tr("List.search_placeholder"));
        search->onChange = ListenTo(state, &ListState::OnQueryInput);
        searchRow->Child(Div(a)->Flex1()->Child(
            Input::New(cx, StrL("search"), search)
                ->WithSize(size)
                ->Appearance(false)
                ->Cleanable(true)
                ->Prefix(IconEl(a, IconName::Search, 16)->Fg(th.mutedFg))
                ->OnFocus(onSearchFocus)
                ->IntoEl()
                // `.p_0()` on the Input.
                ->Pad(0)));
        inner->Child(searchRow);
    }
    if (!s) {
        return root;
    }
    // The height the list was laid out at, which is what scroll_to_item and
    // the visible range are worked out against.
    s->viewportH = viewH;

    if (s->loading) {
        El* loadingView = delegate.renderLoading
                              ? delegate.renderLoading(cx, delegate.data)
                              : loading;
        inner->Child(loadingView ? loadingView
                                 : ListLoadingView(cx, fill ? 0 : viewH));
        return root;
    }
    // render_initial: what the list shows before anything has been searched
    // for. Rust asks for it only while the query field is empty, which is the
    // one place it could be reached from.
    if (search && len(search->text) == 0) {
        El* initialView = delegate.renderInitial
                              ? delegate.renderInitial(cx, delegate.data)
                              : initial;
        if (initialView) {
            inner->Child(initialView);
            return root;
        }
    }
    if (s->count == 0) {
        El* emptyView = delegate.renderEmpty
                            ? delegate.renderEmpty(cx, delegate.data)
                            : empty;
        inner
            ->Child(emptyView ? emptyView : DefaultEmpty(cx, fill ? 0 : viewH));
        return root;
    }

    // prepare_items_if_needed: the item that stands for the rest, and a
    // section header and footer, each laid out on its own to see what it
    // wants to be. Rust measures at MinContent on both axes and so does
    // `MeasureEl`; the pass runs on the frame arena and the elements are
    // thrown away, since what is wanted is the number.
    //
    // A row that measures nothing keeps whatever the state had — a delegate
    // that answers null for the row it was asked to measure should not
    // collapse the list to zero-height rows.
    float itemH = s->rowH;
    // The row measured is chosen in this order: the configured index if both
    // its section and row exist; otherwise the first row in the first
    // non-empty section, which is what the flattened entry 0 is; and with
    // every section empty no item is measured at all. The fallback is only
    // for this measurement — `itemToMeasure` is the caller's setting and
    // stays put, so once the configured row exists again it is measured.
    int measureEntry = ListEntryOf(s, s->itemToMeasure);
    if (measureEntry < 0 && s->count > 0) {
        measureEntry = 0;
    }
    ListRow measured = measureEntry >= 0
                           ? ListRowAt(s, ListRowOfEntry(s, measureEntry))
                           : ListRow{};
    bool variable = s->variableItemHeight;
    if (!variable && delegate.renderItem && measureEntry >= 0) {
        ListItem* probe = delegate.renderItem(
            cx, delegate.data, measured.section, measured.row, measured.entry);
        if (probe) {
            float got = MeasureEl(cx->win ? &cx->win->paint : nullptr,
                                  probe->IntoEl(StrL("list-measure"), {}, {}))
                            .h;
            if (got > 0) {
                itemH = got;
            }
        }
    }
    // Measure chrome in the sample row's section, which renders even when
    // leading sections are empty.
    int measureSection = measureEntry >= 0 ? measured.section : 0;
    float headerH = s->sectionHeaders ? s->headerH : 0;
    if (s->sectionHeaders && delegate.renderSectionHeader) {
        float got = MeasureEl(cx->win ? &cx->win->paint : nullptr,
                              delegate.renderSectionHeader(cx, delegate.data,
                                                           measureSection))
                        .h;
        if (got > 0) {
            headerH = got;
        }
    }
    float footerH = s->sectionFooters ? s->footerH : 0;
    if (s->sectionFooters && delegate.renderSectionFooter) {
        float got = MeasureEl(cx->win ? &cx->win->paint : nullptr,
                              delegate.renderSectionFooter(cx, delegate.data,
                                                           measureSection))
                        .h;
        if (got > 0) {
            footerH = got;
        }
    }
    if (variable) {
        ListMeasureVariableItemHeights(cx, s, delegate, headerH, footerH, viewH,
                                       padding);
        if (len(s->itemHeights) > 0) {
            itemH = s->itemHeights[0];
        }
        ListPrepareVariableRowHeights(s, s->itemHeights.els,
                                      len(s->itemHeights), headerH, footerH);
    } else {
        ListPrepareRowHeights(s, itemH, headerH, footerH);
    }
    // Scroll to the item asked for, and again once the list was drawn when
    // the items were not measured at its width yet.
    if (s->hasDeferredScroll) {
        int entry = s->deferredScrollEntry >= 0
                        ? s->deferredScrollEntry
                        : ListEntryOf(s, s->deferredScroll);
        ScrollStrategy strategy = s->deferredScrollStrategy;
        if (s->hasDrawnItemsSize || !variable) {
            s->hasDeferredScroll = false;
            s->deferredScrollEntry = -1;
        }
        if (entry >= 0) {
            ListApplyScrollToItem(s, entry, strategy);
        }
    }

    int total = ListRowCount(s);
    const float* sizes = ListRowHeights(s);
    VirtualRange range =
        sizes ? VirtualListVisibleRange(sizes, total, s->scrollY, viewH)
              : VirtualListVisibleRows(total, s->rowH, s->scrollY, viewH);
    struct ListVirtualUser {
        ListState* s = nullptr;
        ListDelegate delegate = {};
        Listener click = {};
        Listener down = {};
    };
    ListVirtualUser* rows = ArenaNew<ListVirtualUser>(a);
    rows->s = s;
    rows->delegate = delegate;
    rows->click = ListenTo(state, &ListState::OnRowClick, 0);
    rows->down = ListenTo(state, &ListState::OnRowMouseDown, 0);
    VirtualListOpts opts;
    opts.count = total;
    opts.rowH = s->rowH;
    // A list that fills its box lets its body fill what is left of it; the
    // rows are bound at prepaint from the body's bounds either way.
    opts.viewH = fill ? 0 : viewH;
    opts.sizes = sizes;
    opts.scrollY = s->scrollY;
    opts.pad = padding;
    opts.axis = ScrollAxis::Vertical;
    opts.row = [](void* user, Ctx* cx, int r) -> El* {
        auto* u = (ListVirtualUser*)user;
        ListState* s = u->s;
        ListRow row = ListRowAt(s, r);
        El* el = nullptr;
        if (row.kind == ListRowKind::SectionHeader) {
            el = u->delegate.renderSectionHeader
                     ? u->delegate.renderSectionHeader(cx, u->delegate.data,
                                                       row.section)
                     : nullptr;
        } else if (row.kind == ListRowKind::SectionFooter) {
            el = u->delegate.renderSectionFooter
                     ? u->delegate.renderSectionFooter(cx, u->delegate.data,
                                                       row.section)
                     : nullptr;
        } else if (u->delegate.renderItem) {
            ListItem* it = u->delegate.renderItem(
                cx, u->delegate.data, row.section, row.row, row.entry);
            if (it) {
                it->selected = ListIsEntrySelected(s, row.entry);
                it->previousSelected = false;
                it->nextSelected = false;
                if (it->selected && s->multiple &&
                    row.section < len(s->sectionCounts)) {
                    int inSection = s->sectionCounts[row.section];
                    it->previousSelected =
                        row.row > 0 && ListIsEntrySelected(s, row.entry - 1);
                    it->nextSelected = row.row + 1 < inSection &&
                                       ListIsEntrySelected(s, row.entry + 1);
                }
                it->secondarySelected = s->rightClicked == row.entry;
                IndexPath path = row.Path();
                el = it->IntoEl(StrDup(cx->a, IndexPathIdStr(cx->a, path)),
                                ListenerArg(u->click, row.entry),
                                ListenerArg(u->down, row.entry));
                if (u->delegate.itemAccessibilityLabel) {
                    Str label = u->delegate.itemAccessibilityLabel(
                        cx, u->delegate.data, path);
                    if (label.s) el->AriaLabel(label);
                }
                el->AriaPositionInSet(row.entry + 1)->AriaSizeOfSet(s->count);
            }
        }
        return el;
    };
    opts.user = rows;
    opts.onScroll = ListenTo(state, &ListState::OnScroll);
    s->contentH =
        sizes ? VirtualListContentSize(sizes, total) : (float)total * s->rowH;
    s->bounce.offset = &s->scrollY;
    s->bounce.viewport = &s->viewportH;
    s->bounce.content = &s->contentH;
    // The wheel reaches a scroll box only through a handler of its own:
    // VirtualList::New attaches `onScroll` only beside a numeric scroll id,
    // and this body takes its id from its path. The bounce owns the vertical
    // wheel; a scrollbar drag still reports through OnScroll.
    El* rowList = gpui::VirtualList::New(cx, StrL("body"), opts)
                      ->ScrollFromPath()
                      ->OnScroll(opts.onScroll);
    if (!scrollbarVisible) {
        rowList->HideScrollbar();
    }
    // The class method hides gpui::ScrollBounce, so the type is qualified.
    gpui::ScrollBounce* bounce =
        gpui::ScrollBounce::New(cx, StrL("list-scroll-bounce"),
                                PositiveScrollHandle(&s->bounce), rowList);
    if (scrollBounce >= 0) bounce->Enabled(scrollBounce == 1);
    bounce->OnScroll(opts.onScroll);
    El* body = bounce->IntoEl();
    if (fill) {
        body->Flex1()->MinH(0);
    }
    inner->Child(body);

    // load_more: coming within the threshold of the end asks the caller for
    // more rows. Rust runs it as a background task; here it is a listener the
    // caller answers on the next frame.
    if (ListShouldLoadMore(s, range.end) && s->onLoadMore.IsValid()) {
        ListRequestLoadMore(s, cx);
    }
    // list.rs declares the "List" context on the element it tracks focus on
    // — `list-state`, not `list` — and both are hit targets, which is what
    // puts them on the chain a press walks, so a press on a row is a press on
    // the list and the list is what takes the focus.
    // list.rs `self.focus_handle(cx).focus(window, cx)` on a row press.
    if (!s->focus.IsValid()) {
        s->focus = FocusHandleNew(cx);
    }
    // Role::List goes on the element that takes the focus: a focused node
    // without a role is not painted into the accessibility tree, so focus
    // would vanish from assistive technology.
    if (s->variableItemHeight) {
        ListDrawnSize* drawn = ArenaNew<ListDrawnSize>(a);
        drawn->s = s;
        drawn->padding = padding;
        inner->prePaint = &ListRecordDrawnSize;
        inner->customUser = drawn;
    }
    inner->PathClick(StrL("list-state"))->Role(AccessibilityRole::List);
    if (!keepInputFocus) {
        inner->TrackFocus(s->focus)->FocusRing(false)->FocusOnPress();
        ListBindKeys(cx, inner, state);
    }
    if (s->rightClicked >= 0) {
        inner->OnMouseDownOut(ListenTo(state, &ListState::OnMouseDownOut));
    }
    return root;
}

} // namespace component
} // namespace gpui
