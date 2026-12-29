#include "base/list.h"
#include <algorithm>
#include "base/actions.h"
#include "base/input_keys.h"
#include "gpui/keymap.h"

namespace gpui {

Str ListContext() {
    return StrL("List");
}

void ListInitKeys() {
    static uint32_t bound = 0;
    if (bound == KeymapGeneration()) {
        return;
    }
    bound = KeymapGeneration();
    const char* ctx = "List";
    KeyBinding bindings[] = {
        {"escape", action::Cancel(), ctx},
        {"enter", action::Confirm(), ctx},
        // Rust binds the same action twice, the second carrying
        // `secondary: true`; the payload is the binding's here.
        {"secondary-enter", action::Confirm(), ctx, action::kConfirmSecondary},
        {"up", action::SelectUp(), ctx},
        {"down", action::SelectDown(), ctx},
        {"home", action::SelectFirst(), ctx},
        {"end", action::SelectLast(), ctx},
        {"pageup", action::SelectPageUp(), ctx},
        {"pagedown", action::SelectPageDown(), ctx},
        {"shift-up", action::ExtendSelectionUp(), ctx},
        {"shift-down", action::ExtendSelectionDown(), ctx},
        {"secondary-a", input::SelectAll(), ctx},
    };
    KeymapBind(bindings, (int)(sizeof(bindings) / sizeof(bindings[0])));
}

ListKeyAction ListActionOf(uint32_t id, int64_t arg) {
    ListKeyAction out;
    if (id == action::SelectUp()) {
        out.action = ListAction::SelectPrev;
    } else if (id == action::SelectDown()) {
        out.action = ListAction::SelectNext;
    } else if (id == action::SelectFirst()) {
        out.action = ListAction::SelectFirst;
    } else if (id == action::SelectLast()) {
        out.action = ListAction::SelectLast;
    } else if (id == action::SelectPageUp()) {
        out.action = ListAction::SelectPageUp;
    } else if (id == action::SelectPageDown()) {
        out.action = ListAction::SelectPageDown;
    } else if (id == action::Confirm()) {
        out.action = ListAction::Confirm;
        out.secondary = arg == action::kConfirmSecondary;
    } else if (id == action::Cancel()) {
        out.action = ListAction::Cancel;
    } else if (id == action::ExtendSelectionUp()) {
        out.action = ListAction::ExtendUp;
    } else if (id == action::ExtendSelectionDown()) {
        out.action = ListAction::ExtendDown;
    } else if (id == input::SelectAll()) {
        out.action = ListAction::SelectAll;
    }
    return out;
}

static int ListEntryCount(void* data) {
    return ((ListState*)data)->count;
}

static bool ListEntryKey(void* data, int entry, SelectionKey* out) {
    ListState* s = (ListState*)data;
    if (!s->itemKey || !out) {
        return false;
    }
    return s->itemKey(s->itemKeyData, ListIndexPathOf(s, entry), out);
}

static SelectionRows ListRowsOf(const ListState* s) {
    SelectionRows rows;
    rows.count = ListEntryCount;
    rows.data = const_cast<ListState*>(s);
    if (s->itemKey) {
        rows.key = ListEntryKey;
    }
    return rows;
}

static bool ListEntryDisabled(const ListState* s, int entry) {
    return s->itemDisabled &&
           s->itemDisabled(s->itemDisabledData, ListIndexPathOf(s, entry));
}

static void ListNoteSelection(ListState* s, Ctx* cx, bool changed) {
    if (!changed || !cx || !s->onSelectionChange.IsValid()) {
        return;
    }
    ListenerCall(cx->app, cx->win, s->onSelectionChange, nullptr);
}

static bool ListEntriesAreKeyed(const ListState* s) {
    if (!s->itemKey || s->count <= 0) {
        return false;
    }
    SelectionKey key;
    bool has = s->itemKey(s->itemKeyData, ListIndexPathOf(s, 0), &key);
    if (has) {
        SelectionKeyFree(&key);
    }
    return has;
}

static bool ListPrepareSelection(ListState* s) {
    bool changed = false;
    if (s->count != s->selectionRowCount) {
        s->selectionRowCount = s->count;
        changed = s->selection.InvalidateRows(s->count) || changed;
    }
    if (s->count > 0 && ListEntriesAreKeyed(s) != s->selection.IsKeyed()) {
        changed = s->selection
                      .SetKeyed(ListEntriesAreKeyed(s), ListRowsOf(s)) ||
                  changed;
    }
    return changed;
}

static void ListSyncLead(ListState* s) {
    if (!s->multiple) {
        return;
    }
    s->selected = s->selection.LeadRow(ListRowsOf(s));
}

static void CallSelection(ListState* s, Ctx* cx, Listener listener, int entry);

static int ListLeadIfSelected(const ListState* s) {
    if (!s || s->selected < 0 || s->selected >= s->count) {
        return -1;
    }
    if (!s->multiple) {
        return s->selected;
    }
    SelectionKey lead;
    if (!s->selection.Lead(&lead)) {
        return -1;
    }
    bool held = s->selection.Contains(lead);
    SelectionKeyFree(&lead);
    return held ? s->selected : -1;
}

void ListSetMultiple(ListState* s, bool multiple) {
    if (!s) {
        return;
    }
    s->multiple = multiple;
    s->selection.Multiple(multiple);
}

bool ListIsEntrySelected(const ListState* s, int entry) {
    if (!s || entry < 0 || entry >= s->count || ListEntryDisabled(s, entry)) {
        return false;
    }
    if (!s->multiple) {
        return s->selectable && s->selected == entry;
    }
    return s->selection.IsRowSelected(entry, ListRowsOf(s));
}

void ListSelectedEntries(const ListState* s, Vec<int>* out) {
    if (!out) {
        return;
    }
    VecClear(*out);
    if (!s) {
        return;
    }
    if (!s->multiple) {
        if (ListIsEntrySelected(s, s->selected)) {
            VecAppend(*out, s->selected);
        }
        return;
    }
    Vec<int> rows;
    s->selection.SelectedRows(ListRowsOf(s), &rows);
    for (int i = 0; i < len(rows); i++) {
        if (!ListEntryDisabled(s, rows[i])) {
            VecAppend(*out, rows[i]);
        }
    }
}

static bool ListSelectOnlyEntry(ListState* s, Ctx* cx, int entry) {
    if (entry >= 0 && ListEntryDisabled(s, entry)) {
        return false;
    }
    bool changed = false;
    if (entry < 0) {
        changed = s->selection.Clear(ListRowsOf(s));
        s->selected = -1;
    } else {
        changed = ListPrepareSelection(s);
        changed = s->selection.SelectOnly(entry, ListRowsOf(s)) || changed;
        s->selected = entry;
    }
    CallSelection(s, cx, s->onSetSelectedIndex, s->selected);
    ListNoteSelection(s, cx, changed);
    Notify(cx);
    return changed;
}

int ListNextIndex(const ListState* s) {
    if (s->count <= 0) {
        return -1;
    }
    if (s->selected < 0) {
        return 0;
    }
    int next = s->selected + 1;
    return next < s->count ? next : 0;
}

int ListPrevIndex(const ListState* s) {
    if (s->count <= 0) {
        return -1;
    }
    if (s->selected < 0) {
        return s->count - 1;
    }
    int prev = s->selected - 1;
    return prev >= 0 ? prev : s->count - 1;
}

void ListSetSections(ListState* s, const int* counts, int n, bool headers,
                     bool footers) {
    VecClear(s->sectionCounts);
    s->count = 0;
    for (int i = 0; i < n; i++) {
        int c = counts[i] < 0 ? 0 : counts[i];
        VecAppend(s->sectionCounts, c);
        s->count += c;
    }
    s->sectionHeaders = headers;
    s->sectionFooters = footers;
    if (s->multiple && s->count != s->selectionRowCount) {
        s->selectionRowCount = s->count;
        s->selection.InvalidateRows(s->count);
        s->selected = s->selection.LeadRow(ListRowsOf(s));
    }
}

void ListSetCount(ListState* s, int count) {
    int one = count < 0 ? 0 : count;
    ListSetSections(s, &one, 1, false, false);
}

// How many flattened rows a section contributes. An empty one contributes
// nothing — Rust skips its header and footer with it.
static int SectionRows(const ListState* s, int section) {
    int items = s->sectionCounts[section];
    if (items <= 0) {
        return 0;
    }
    return items + (s->sectionHeaders ? 1 : 0) + (s->sectionFooters ? 1 : 0);
}

int ListRowCount(const ListState* s) {
    int total = 0;
    for (int i = 0; i < len(s->sectionCounts); i++) {
        total += SectionRows(s, i);
    }
    return total;
}

ListRow ListRowAt(const ListState* s, int rowIx) {
    ListRow r;
    if (rowIx < 0) {
        return r;
    }
    int at = 0;
    int entry = 0;
    for (int i = 0; i < len(s->sectionCounts); i++) {
        int rows = SectionRows(s, i);
        if (rowIx >= at + rows) {
            at += rows;
            entry += s->sectionCounts[i];
            continue;
        }
        int within = rowIx - at;
        r.section = i;
        if (s->sectionHeaders) {
            if (within == 0) {
                r.kind = ListRowKind::SectionHeader;
                return r;
            }
            within--;
        }
        if (within < s->sectionCounts[i]) {
            r.kind = ListRowKind::Entry;
            r.row = within;
            r.entry = entry + within;
            return r;
        }
        r.kind = ListRowKind::SectionFooter;
        return r;
    }
    return r;
}

void ListPrepareRowHeights(ListState* s, float itemH, float headerH,
                           float footerH) {
    if (!s) {
        return;
    }
    int total = ListRowCount(s);
    // need_update: the sections have not moved and nothing measured
    // differently, so the vector already standing is the answer.
    bool same = len(s->rowHeights) == total && s->rowH == itemH &&
                s->headerH == headerH && s->footerH == footerH;
    s->rowH = itemH;
    s->headerH = headerH;
    s->footerH = footerH;
    if (same) {
        return;
    }
    s->rowHeights.len = 0;
    for (int r = 0; r < total; r++) {
        ListRow row = ListRowAt(s, r);
        float h = row.kind == ListRowKind::SectionHeader   ? headerH
                  : row.kind == ListRowKind::SectionFooter ? footerH
                                                           : itemH;
        VecAppend(s->rowHeights, h);
    }
}

void ListPrepareVariableRowHeights(ListState* s, const float* itemH, int n,
                                   float headerH, float footerH) {
    if (!s) {
        return;
    }
    int total = ListRowCount(s);
    s->headerH = headerH;
    s->footerH = footerH;
    if (n > 0 && itemH) {
        s->rowH = itemH[0];
    }
    s->rowHeights.len = 0;
    for (int r = 0; r < total; r++) {
        ListRow row = ListRowAt(s, r);
        float h = headerH;
        if (row.kind == ListRowKind::SectionFooter) {
            h = footerH;
        } else if (row.kind == ListRowKind::Entry) {
            h = (itemH && row.entry >= 0 && row.entry < n) ? itemH[row.entry]
                                                           : s->rowH;
        }
        VecAppend(s->rowHeights, h);
    }
}

void ListItemHeightsReset(ListState* s, int count, float estimate) {
    if (!s) {
        return;
    }
    if (count < 0) {
        count = 0;
    }
    VecClear(s->itemHeights);
    VecClear(s->itemMeasured);
    for (int i = 0; i < count; i++) {
        VecAppend(s->itemHeights, estimate);
        VecAppend(s->itemMeasured, (uint8_t)0);
    }
    s->itemMeasureNext = 0;
}

void ListItemHeightsResize(ListState* s, int count) {
    if (!s || count == len(s->itemHeights)) {
        return;
    }
    if (count < 0) {
        count = 0;
    }
    float estimate =
        len(s->itemHeights) > 0 ? s->itemHeights[len(s->itemHeights) - 1] : 0;
    if (count < len(s->itemHeights)) {
        s->itemHeights.len = count;
        s->itemMeasured.len = count;
        if (s->itemMeasureNext > count) {
            s->itemMeasureNext = count;
        }
        return;
    }
    while (len(s->itemHeights) < count) {
        VecAppend(s->itemHeights, estimate);
        VecAppend(s->itemMeasured, (uint8_t)0);
    }
}

void ListItemHeightsInvalidate(ListState* s) {
    if (!s) {
        return;
    }
    for (int i = 0; i < len(s->itemMeasured); i++) {
        s->itemMeasured[i] = 0;
    }
    s->itemMeasureNext = 0;
}

bool ListItemHeightsComplete(const ListState* s) {
    return s && s->itemMeasureNext == len(s->itemHeights);
}

bool ListItemHeightsMeasure(ListState* s, int row, float height) {
    if (!s || row < 0 || row >= len(s->itemHeights) || s->itemMeasured[row]) {
        return false;
    }
    s->itemMeasured[row] = 1;
    s->itemHeights[row] = height;
    return true;
}

int ListItemHeightsMeasureAround(ListState* s, int row, float extent,
                                 float (*measure)(void* user, int row),
                                 void* user) {
    if (!s || !measure) {
        return 0;
    }
    int count = 0;
    int n = len(s->itemHeights);
    float covered = 0;
    for (int at = row; at < n; at++) {
        if (ListItemHeightsMeasure(s, at, measure(user, at))) {
            count++;
        }
        covered += s->itemHeights[at];
        // The list prepares one row past the view.
        if (covered - s->itemHeights[at] > extent) {
            break;
        }
    }
    covered = 0;
    int start = row < n ? row : n;
    for (int at = start - 1; at >= 0; at--) {
        if (covered > extent) {
            break;
        }
        if (ListItemHeightsMeasure(s, at, measure(user, at))) {
            count++;
        }
        covered += s->itemHeights[at];
    }
    return count;
}

int ListItemHeightsRemeasure(ListState* s, int row, float before, float after,
                             float (*measure)(void* user, int row),
                             void* user) {
    if (!s || !measure) {
        return 0;
    }
    int n = len(s->itemHeights);
    int count = 0;
    bool changed = false;
    auto measureAgain = [&](int ix) -> float {
        float height = s->itemHeights[ix];
        bool measured = s->itemMeasured[ix] != 0;
        s->itemMeasured[ix] = 0;
        ListItemHeightsMeasure(s, ix, measure(user, ix));
        if (!measured) {
            count++;
        }
        changed = changed || (measured && s->itemHeights[ix] != height);
        return s->itemHeights[ix];
    };

    int start = row;
    float covered = 0;
    while (start > 0 && covered < before) {
        start--;
        covered += measureAgain(start);
    }
    int end = row;
    covered = 0;
    while (end < n && covered <= after) {
        covered += measureAgain(end);
        end++;
    }
    if (changed) {
        ListItemHeightsInvalidate(s);
        for (int i = start; i < end && i < n; i++) {
            if (i >= 0) {
                s->itemMeasured[i] = 1;
            }
        }
    }
    return count;
}

void ListItemHeightsMeasureNext(ListState* s, int count,
                                float (*measure)(void* user, int row),
                                void* user) {
    if (!s || !measure) {
        return;
    }
    int n = len(s->itemHeights);
    while (s->itemMeasureNext < n) {
        if (!s->itemMeasured[s->itemMeasureNext]) {
            if (count == 0) {
                return;
            }
            count--;
            ListItemHeightsMeasure(s, s->itemMeasureNext,
                                   measure(user, s->itemMeasureNext));
        }
        s->itemMeasureNext++;
    }
}

void ListItemHeightsForTest(const ListState* s, Vec<float>* out) {
    if (!out) {
        return;
    }
    VecClear(*out);
    if (!s) {
        return;
    }
    if (s->variableItemHeight && len(s->itemHeights) > 0) {
        VecAppendVec(*out, s->itemHeights);
        return;
    }
    for (int i = 0; i < s->count; i++) {
        VecAppend(*out, s->rowH);
    }
}

const float* ListRowHeights(const ListState* s) {
    if (!s || len(s->rowHeights) == 0) {
        return nullptr;
    }
    return s->rowHeights.els;
}

IndexPath ListIndexPathOf(const ListState* s, int entry) {
    IndexPath p;
    p.row = -1;
    if (!s || entry < 0) {
        return p;
    }
    int seen = 0;
    for (int i = 0; i < len(s->sectionCounts); i++) {
        int n = s->sectionCounts[i];
        if (entry < seen + n) {
            p.section = i;
            p.row = entry - seen;
            return p;
        }
        seen += n;
    }
    return p;
}

int ListEntryOf(const ListState* s, IndexPath path) {
    if (!s || path.section < 0 || path.row < 0 ||
        path.section >= len(s->sectionCounts) ||
        path.row >= s->sectionCounts[path.section]) {
        return -1;
    }
    int seen = 0;
    for (int i = 0; i < path.section; i++) {
        seen += s->sectionCounts[i];
    }
    return seen + path.row;
}

int ListRowOfEntry(const ListState* s, int entry) {
    if (entry < 0) {
        return -1;
    }
    int at = 0;
    int seen = 0;
    for (int i = 0; i < len(s->sectionCounts); i++) {
        int items = s->sectionCounts[i];
        if (items <= 0) {
            continue;
        }
        if (entry < seen + items) {
            return at + (s->sectionHeaders ? 1 : 0) + (entry - seen);
        }
        at += SectionRows(s, i);
        seen += items;
    }
    return -1;
}

void ListApplyScrollToItem(ListState* s, int entry, ScrollStrategy strategy) {
    if (!s) {
        return;
    }
    int row = ListRowOfEntry(s, entry);
    if (row < 0) {
        return;
    }
    // A list whose header and footer are not an item's height scrolls against
    // the per-row sizes, the way `v_virtual_list` places them. Before the
    // first measure there are none, and every row is `rowH`.
    const float* sizes = ListRowHeights(s);
    int total = ListRowCount(s);
    s->scrollY = sizes ? VirtualListScrollToItem(sizes, total, row, s->scrollY,
                                                 s->viewportH, strategy)
                       : VirtualListScrollToRow(total, s->rowH, row, s->scrollY,
                                                s->viewportH, strategy);
}

void ListScrollToItem(ListState* s, int entry, ScrollStrategy strategy) {
    if (!s) {
        return;
    }
    IndexPath path = ListIndexPathOf(s, entry);
    if (entry == 0 || (path.section == 0 && path.row == 0)) {
        // The first item is the top. An earlier deferred target must not
        // scroll away from it on the next frame.
        s->hasDeferredScroll = false;
        s->deferredScrollEntry = -1;
        s->scrollY = 0;
        return;
    }
    if (path.row < 0 && entry >= 0) {
        // Sections are filled on the first render, so a scroll requested
        // before that keeps the entry and resolves it then.
        s->deferredScroll = {};
        s->deferredScrollEntry = entry;
        s->deferredScrollStrategy = strategy;
        s->hasDeferredScroll = true;
        return;
    }
    if (s->viewportH <= 0 || s->variableItemHeight) {
        s->deferredScroll = path;
        s->deferredScrollEntry = entry;
        s->deferredScrollStrategy = strategy;
        s->hasDeferredScroll = entry >= 0;
        return;
    }
    s->hasDeferredScroll = false;
    s->deferredScrollEntry = -1;
    ListApplyScrollToItem(s, entry, strategy);
}

bool ListShouldLoadMore(const ListState* s, int lastVisibleRow) {
    if (!s->hasMore || s->loading) {
        return false;
    }
    return ListRowCount(s) - lastVisibleRow <= s->loadMoreThreshold;
}

static void CallSelection(ListState* s, Ctx* cx, Listener listener, int entry) {
    if (!listener.IsValid()) {
        return;
    }
    ListSelectionChange ev;
    ev.hasIndex = entry >= 0;
    ev.index = ListIndexPathOf(s, entry);
    ListenerCall(cx->app, cx->win, listener, &ev);
}

void ListSetSelectedEntries(ListState* s, Ctx* cx, const int* entries, int n) {
    if (!s || !cx) {
        return;
    }
    if (!s->multiple) {
        int last = -1;
        for (int i = 0; i < n; i++) {
            if (entries && entries[i] >= 0 && entries[i] < s->count &&
                !ListEntryDisabled(s, entries[i])) {
                last = entries[i];
            }
        }
        ListSetSelectedIndex(s, cx, last, false);
        return;
    }
    bool changed = ListPrepareSelection(s);
    changed = s->selection.SelectRows(entries, n, ListRowsOf(s)) || changed;
    ListSyncLead(s);
    CallSelection(s, cx, s->onSetSelectedIndex, ListLeadIfSelected(s));
    ListNoteSelection(s, cx, changed);
    Notify(cx);
}

void ListSetSelectedIndex(ListState* s, Ctx* cx, int entry, bool scroll,
                          ScrollStrategy strategy) {
    if (!s || !cx) {
        return;
    }
    if (entry < 0 || entry >= s->count) {
        entry = -1;
    }
    if (s->multiple) {
        ListSelectOnlyEntry(s, cx, entry);
        if (scroll && s->selected >= 0) {
            ListScrollToItem(s, s->selected, strategy);
        }
        return;
    }
    s->selected = entry;
    CallSelection(s, cx, s->onSetSelectedIndex, entry);
    if (scroll && entry >= 0) {
        ListScrollToItem(s, entry, strategy);
    }
    Notify(cx);
}

void ListSetRightClickedIndex(ListState* s, Ctx* cx, int entry) {
    if (!s || !cx) {
        return;
    }
    if (entry < 0 || entry >= s->count) {
        entry = -1;
    }
    s->rightClicked = entry;
    CallSelection(s, cx, s->onSetRightClickedIndex, entry);
    Notify(cx);
}

bool ListSelectedIndex(const ListState* s, IndexPath* out) {
    int entry = ListLeadIfSelected(s);
    if (entry < 0) {
        return false;
    }
    if (out) {
        *out = ListIndexPathOf(s, entry);
    }
    return true;
}

bool ListRightClickedIndex(const ListState* s, IndexPath* out) {
    if (!s || s->rightClicked < 0 || s->rightClicked >= s->count) {
        return false;
    }
    if (out) {
        *out = ListIndexPathOf(s, s->rightClicked);
    }
    return true;
}

void ListSetItemToMeasureIndex(ListState* s, Ctx* cx, IndexPath path) {
    if (!s) {
        return;
    }
    s->itemToMeasure = path;
    if (cx) {
        Notify(cx);
    }
}

static bool ListSpace(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static Str TrimQuery(Str query) {
    while (len(query) > 0 && ListSpace(query.s[0])) {
        query.s++;
        query.len--;
    }
    while (len(query) > 0 && ListSpace(query.s[len(query) - 1])) {
        query.len--;
    }
    return query;
}

void ListCountSource::Refresh(ListState* list) const {
    Ctx cx = context;
    int count = sections ? sections(&cx, data) : 1;
    count = std::max(count, 1);
    VecClear(list->sectionCounts);
    list->count = 0;
    for (int section = 0; section < count; section++) {
        int rows = std::max(items(&cx, data, section), 0);
        VecAppend(list->sectionCounts, rows);
        list->count += rows;
    }
}

bool ListCountSource::IsCurrent(Ctx* cx) const {
    if (!items || context.win != cx->win || !cx->win) return false;
    auto* win = cx->win;
    uint64_t current = win->frameSeq + (win->inDrawFrame ? 1 : 0);
    return frame == current && context.a == win->frameArena &&
           (!context.self.IsValid() || EntityGet(cx->app, context.self));
}

// end_enabled_item: the first item that is not disabled, or the last one when
// `last`, or -1 when every item is disabled.
static int ListEndEnabled(const ListState* s, bool last) {
    for (int n = 0; n < s->count; n++) {
        int ix = last ? s->count - 1 - n : n;
        if (!ListEntryDisabled(s, ix)) {
            return ix;
        }
    }
    return -1;
}

int ListFirstEnabled(const ListState* s) {
    return s ? ListEndEnabled(s, false) : -1;
}

static float ListPageRowHeight(const ListState* s, int row) {
    if (row >= 0 && row < len(s->rowHeights)) {
        return s->rowHeights[row];
    }
    ListRow at = ListRowAt(s, row);
    if (at.kind == ListRowKind::SectionHeader) {
        return s->headerH > 0 ? s->headerH : s->rowH;
    }
    if (at.kind == ListRowKind::SectionFooter) {
        return s->footerH > 0 ? s->footerH : s->rowH;
    }
    if (s->variableItemHeight && at.entry >= 0 &&
        at.entry < len(s->itemHeights)) {
        return s->itemHeights[at.entry];
    }
    return s->rowH;
}

// page_enabled_item: the enabled item a page away. A page is the rows that
// fit in the viewport, headers and footers included. It stops at the ends
// instead of wrapping, and a disabled landing takes the nearest enabled item
// before it, going past only when there is none.
static int ListPageEnabled(const ListState* s, bool forward) {
    if (!s || s->count <= 0) {
        return -1;
    }
    if (s->selected < 0) {
        return ListEndEnabled(s, false);
    }
    int selected = ListRowOfEntry(s, s->selected);
    if (selected < 0) {
        return ListEndEnabled(s, false);
    }
    int total = ListRowCount(s);
    float pageH = s->viewportH;
    int rows = forward ? total - selected - 1 : selected;
    float height = 0;
    int item = -1;
    for (int distance = 1; distance <= rows; distance++) {
        int row = forward ? selected + distance : selected - distance;
        height += ListPageRowHeight(s, row);
        if (pageH > 0 && height > pageH && item >= 0) {
            break;
        }
        ListRow at = ListRowAt(s, row);
        if (at.kind == ListRowKind::Entry && !ListEntryDisabled(s, at.entry)) {
            item = at.entry;
        }
    }
    return item;
}

static void StartSearch(ListState* s, Ctx* cx, Str query, bool dedupe,
                        bool highlightFirst = true) {
    query = TrimQuery(query);
    if (dedupe && base::StrEq(query, s->lastQuery)) {
        return;
    }
    if (s->onPerformSearch.IsValid()) {
        ListSearchRequest ev = {query};
        ListenerCall(cx->app, cx->win, s->onPerformSearch, &ev);
    }
    s->highlightSearchResults = false;
    if (highlightFirst && s->countSource.items) {
        if (s->countSource.IsCurrent(cx)) {
            s->countSource.Refresh(s);
        } else {
            // The next render can read new counts when no live delegate
            // frame is available during the search.
            s->highlightSearchResults = true;
        }
    }
    if (s->highlightSearchResults) {
        s->selected = -1;
    } else {
        ListSetSelectedIndex(s, cx, highlightFirst ? ListFirstEnabled(s) : -1,
                             false);
    }
    s->scrollY = 0;
    StrFree(s->lastQuery);
    s->lastQuery = len(query) > 0 ? StrDup(query) : Str{};
    Notify(cx);
}

void ListSetQuery(ListState* s, Ctx* cx, Str query) {
    if (!s || !cx) {
        return;
    }
    if (s->queryInput) {
        InputSetValue(s->queryInput, query);
    }
    StartSearch(s, cx, query, false);
}

void ListSearchFromInput(ListState* s, Ctx* cx, Str query) {
    StartSearch(s, cx, query, false, false);
}

void ListCancelSearch(ListState* s, Ctx* cx) {
    if (s->onCancelSearch.IsValid()) {
        ListenerCall(cx->app, cx->win, s->onCancelSearch, nullptr);
    }
}

void ListState::OnQueryInput(ListState* self, Ctx* cx, const InputEvent* ev) {
    if (!self || !self->queryInput || !ev ||
        ev->kind != InputEventKind::Change) {
        return;
    }
    StartSearch(self, cx, InputValue(self->queryInput), true);
}

void ListRequestLoadMore(ListState* s, Ctx* cx) {
    if (!s || !cx || !s->onLoadMore.IsValid()) {
        return;
    }
    ListenerCall(cx->app, cx->win, s->onLoadMore, nullptr);
}

// cx.emit(ListEvent::..). Rust has only the subscriber list; the state's own
// onEvent is the shorthand this port already had for the single-subscriber
// case, so an event goes to it and to everything that has subscribed.
static void ListEmit(ListState* s, Ctx* cx, ListEventKind kind, int index,
                     bool secondary) {
    ListEvent ev = {kind, index, secondary};
    if (s->onEvent.IsValid()) {
        ListenerCall(cx->app, cx->win, s->onEvent, &ev);
    }
    EntityEmit(cx->app, cx->win, s->self, &ev);
}

// select_item: a list that is not selectable moves nothing.
static int ListAdjacentEnabled(const ListState* s, bool forward) {
    if (s->count <= 0) {
        return -1;
    }
    int ix = s->selected;
    for (int n = 0; n < s->count; n++) {
        int next = forward ? (ix < 0 ? 0 : (ix + 1 < s->count ? ix + 1 : 0))
                           : (ix < 0 ? s->count - 1
                                     : (ix > 0 ? ix - 1 : s->count - 1));
        if (!ListEntryDisabled(s, next)) {
            return next;
        }
        ix = next;
    }
    return -1;
}

static int ListExtendEnabled(const ListState* s, bool forward) {
    int start = s->selected;
    if (start < 0 || start >= s->count) {
        return ListAdjacentEnabled(s, forward);
    }
    if (forward) {
        for (int ix = start + 1; ix < s->count; ix++) {
            if (!ListEntryDisabled(s, ix)) {
                return ix;
            }
        }
    } else {
        for (int ix = start - 1; ix >= 0; ix--) {
            if (!ListEntryDisabled(s, ix)) {
                return ix;
            }
        }
    }
    return -1;
}

static void ListChangeEntry(ListState* s, Ctx* cx, int ix, bool extend,
                            bool additive, bool only) {
    if (!s->selectable || ListEntryDisabled(s, ix)) {
        return;
    }
    bool changed = ListPrepareSelection(s);
    SelectionRows rows = ListRowsOf(s);
    if (only) {
        changed = s->selection.SelectOnly(ix, rows) || changed;
    } else if (extend) {
        changed = s->selection.ExtendTo(ix, additive, rows) || changed;
    } else {
        changed = s->selection.Toggle(ix, rows) || changed;
    }
    s->selected = ix;
    CallSelection(s, cx, s->onSetSelectedIndex, ix);
    Notify(cx);
    ListEmit(s, cx, ListEventKind::Select, ix, false);
    ListNoteSelection(s, cx, changed);
}

static void ListSelect(ListState* s, Ctx* cx, int ix) {
    if (!s->selectable || ListEntryDisabled(s, ix)) {
        return;
    }
    if (s->multiple) {
        ListChangeEntry(s, cx, ix, false, false, true);
        return;
    }
    ListSetSelectedIndex(s, cx, ix, false);
    ListEmit(s, cx, ListEventKind::Select, ix, false);
}

void ListPerform(ListState* s, Ctx* cx, ListAction act, bool secondary) {
    switch (act) {
        case ListAction::SelectPrev:
        case ListAction::SelectNext:
            if (s->count > 0) {
                bool forward = act == ListAction::SelectNext;
                int ix = s->itemDisabled
                             ? ListAdjacentEnabled(s, forward)
                             : (forward ? ListNextIndex(s) : ListPrevIndex(s));
                if (ix >= 0) {
                    ListSelect(s, cx, ix);
                    // scroll_to_selected_item: a selection that moved off the
                    // bottom of the viewport brings the viewport with it.
                    ListScrollToItem(s, s->selected, ScrollStrategy::Top);
                }
            }
            break;
        case ListAction::SelectFirst:
        case ListAction::SelectLast: {
            int ix = ListEndEnabled(s, act == ListAction::SelectLast);
            if (ix >= 0) {
                ListSelect(s, cx, ix);
                ListScrollToItem(s, s->selected, ScrollStrategy::Top);
            }
            break;
        }
        case ListAction::SelectPageUp:
        case ListAction::SelectPageDown: {
            int ix = ListPageEnabled(s, act == ListAction::SelectPageDown);
            if (ix >= 0) {
                ListSelect(s, cx, ix);
                ListScrollToItem(s, s->selected, ScrollStrategy::Top);
            }
            break;
        }
        case ListAction::ExtendUp:
        case ListAction::ExtendDown:
            if (s->multiple && s->count > 0) {
                ListSyncLead(s);
                int ix = ListExtendEnabled(s, act == ListAction::ExtendDown);
                if (ix >= 0) {
                    ListChangeEntry(s, cx, ix, true, false, false);
                    ListScrollToItem(s, s->selected, ScrollStrategy::Top);
                }
            } else if (s->count > 0) {
                int ix = ListExtendEnabled(s, act == ListAction::ExtendDown);
                if (ix >= 0) {
                    ListSelect(s, cx, ix);
                    ListScrollToItem(s, s->selected, ScrollStrategy::Top);
                }
            }
            break;
        case ListAction::SelectAll: {
            if (!s->selectable) {
                break;
            }
            bool adds = false;
            SelectionRows rows = ListRowsOf(s);
            for (int i = 0; i < s->count; i++) {
                if (!ListEntryDisabled(s, i) && !s->selection
                                                     .IsRowSelected(i, rows)) {
                    adds = true;
                    break;
                }
            }
            bool changed = ListPrepareSelection(s);
            changed = (s->selection.SelectAll(rows) && adds) || changed;
            // Prepare can change keyed storage before SelectAll. Re-read adds
            // against the model that SelectAll saw: `adds` was computed first.
            ListNoteSelection(s, cx, s->selection.IsMultiple() && changed);
            if (changed) {
                Notify(cx);
            }
            break;
        }
        case ListAction::Confirm:
            // on_action_confirm: nothing to confirm with no rows and no
            // selection. A multiple list confirms the lead only while it is
            // selected.
            if (s->count > 0 && ListLeadIfSelected(s) >= 0) {
                CallSelection(s, cx, s->onSetSelectedIndex, s->selected);
                if (s->onConfirm.IsValid()) {
                    ListConfirmRequest ev = {secondary};
                    ListenerCall(cx->app, cx->win, s->onConfirm, &ev);
                }
                Notify(cx);
                ListEmit(s, cx, ListEventKind::Confirm, s->selected, secondary);
            }
            break;
        case ListAction::Cancel:
            if (s->resetOnCancel) {
                if (s->multiple) {
                    ListSelectOnlyEntry(s, cx, -1);
                } else {
                    ListSetSelectedIndex(s, cx, -1, false);
                }
            }
            if (s->onCancel.IsValid()) {
                ListenerCall(cx->app, cx->win, s->onCancel, nullptr);
            }
            Notify(cx);
            ListEmit(s, cx, ListEventKind::Cancel, s->selected, false);
            break;
        default:
            break;
    }
}

void ListClickRow(ListState* s, Ctx* cx, int ix, bool secondary, bool shift,
                  int clickCount) {
    if (!s->selectable || ListEntryDisabled(s, ix)) {
        return;
    }
    ListSetRightClickedIndex(s, cx, -1);
    if (s->multiple) {
        bool doubleClick = clickCount >= 2;
        if (doubleClick) {
            ListChangeEntry(s, cx, ix, false, false, true);
            ListPerform(s, cx, ListAction::Confirm, false);
        } else if (shift) {
            ListChangeEntry(s, cx, ix, true, secondary, false);
        } else if (secondary) {
            ListChangeEntry(s, cx, ix, false, false, false);
        } else {
            ListChangeEntry(s, cx, ix, false, false, true);
        }
        return;
    }
    s->selected = ix;
    // on_action_confirm deliberately synchronizes selected_index once more
    // before confirm, which is part of ListDelegate's contract.
    CallSelection(s, cx, s->onSetSelectedIndex, s->selected);
    if (s->onConfirm.IsValid()) {
        ListConfirmRequest confirm = {secondary};
        ListenerCall(cx->app, cx->win, s->onConfirm, &confirm);
    }
    Notify(cx);
    ListEmit(s, cx, ListEventKind::Confirm, ix, secondary);
}

void ListRightClickRow(ListState* s, Ctx* cx, int ix) {
    if (!s->selectable) {
        return;
    }
    ListSetRightClickedIndex(s, cx, ix);
}

void ListState::OnMouseDownOut(ListState* self, Ctx* cx,
                               const MouseDownEvent*) {
    if (self && self->rightClicked >= 0) {
        ListSetRightClickedIndex(self, cx, -1);
    }
}

void ListState::OnRowClick(ListState* self, Ctx* cx, const ClickEvent* ev,
                           int64_t ix) {
    ListClickRow(self, cx, (int)ix, ev->modifiers.Secondary(),
                 ev->modifiers.shift, ev ? ev->clickCount : 1);
}

void ListState::OnScroll(ListState* self, Ctx* cx, const ScrollEvent* ev) {
    self->scrollY = ev->offsetY;
    Notify(cx);
}

void ListState::OnRowMouseDown(ListState* self, Ctx* cx,
                               const MouseDownEvent* ev, int64_t ix) {
    // on_mouse_down(MouseButton::Right): the row under a secondary press is
    // marked, and the left button is left to the click path above.
    if (ev->button == MouseButton::Right) {
        ListRightClickRow(self, cx, (int)ix);
    }
}

void ListOnAction(ListState* self, Ctx* cx, const ActionEvent* ev) {
    if (!self) {
        return;
    }
    ListKeyAction act = ListActionOf(ev->action, ev->arg);
    if (act.action == ListAction::None ||
        (act.action == ListAction::SelectAll && !self->selectable)) {
        const_cast<ActionEvent*>(ev)->propagate = true;
        return;
    }
    ListPerform(self, cx, act.action, act.secondary);
}

void ListBindKeys(Ctx* cx, El* root, Entity<ListState> state) {
    if (!cx || !root || !state.IsValid()) {
        return;
    }
    ListInitKeys();
    Listener onAction = ListenTo(state, &ListOnAction);
    root->KeyContext(ListContext())
        ->OnAction(action::Cancel(), onAction)
        ->OnAction(action::Confirm(), onAction)
        ->OnAction(action::SelectUp(), onAction)
        ->OnAction(action::SelectDown(), onAction)
        ->OnAction(action::SelectFirst(), onAction)
        ->OnAction(action::SelectLast(), onAction)
        ->OnAction(action::SelectPageUp(), onAction)
        ->OnAction(action::SelectPageDown(), onAction)
        ->OnAction(action::ExtendSelectionUp(), onAction)
        ->OnAction(action::ExtendSelectionDown(), onAction)
        ->OnAction(input::SelectAll(), onAction);
}

} // namespace gpui
