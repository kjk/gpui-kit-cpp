#include "ui/searchable_list.h"
#include "base/scroll_bounce.h"
#include "base/actions.h"
#include "base/focus_trap.h"
#include "base/list.h"
#include "base/select.h"
#include "base/virtual_list.h"
#include "ui/select.h"
#include "ui/input.h"
#include "ui/label.h"
#include "ui/popover.h"
#include "ui/styled.h"

namespace gpui {

namespace component {

SearchableListDelegate SearchableListDelegate::Items(
    const SearchableListItem* values, int count) {
    SearchableListDelegate out;
    out.items = values;
    out.nItems = count;
    return out;
}

SearchableListDelegate SearchableListDelegate::Groups(
    SearchableGroup* const* values, int count) {
    SearchableListDelegate out;
    out.groups = values;
    out.nGroups = count;
    return out;
}

int SearchableListDelegate::SectionsCount(const App* app) const {
    if (sectionsCount) {
        return sectionsCount(user, app);
    }
    return groups ? nGroups : 1;
}

Str SearchableListDelegate::SectionTitle(int section) const {
    if (sectionTitle) {
        return sectionTitle(user, section);
    }
    return groups && section >= 0 && section < nGroups && groups[section]
               ? groups[section]->title
               : Str{};
}

int SearchableListDelegate::ItemsCount(int section) const {
    if (itemsCount) {
        return itemsCount(user, section);
    }
    if (!groups) {
        return section == 0 ? nItems : 0;
    }
    return section >= 0 && section < nGroups && groups[section]
               ? len(groups[section]->items)
               : 0;
}

const SearchableListItem* SearchableListDelegate::Item(IndexPath path) const {
    if (item) {
        return item(user, path);
    }
    if (!groups) {
        return path.section == 0 && path.row >= 0 && path.row < nItems
                   ? &items[path.row]
                   : nullptr;
    }
    if (path.section < 0 || path.section >= nGroups || !groups[path.section]) {
        return nullptr;
    }
    const SearchableGroup* group = groups[path.section];
    return path.row >= 0 && path.row < len(group->items)
               ? &group->items[path.row]
               : nullptr;
}

bool SearchableListDelegate::Position(Str value, IndexPath* out) const {
    if (position) {
        return position(user, value, out);
    }
    for (int section = 0; section < SectionsCount(); section++) {
        for (int row = 0; row < ItemsCount(section); row++) {
            const SearchableListItem* foundItem =
                Item(IndexPathNew(row).Section(section));
            if (foundItem && base::StrEq(foundItem->value, value)) {
                if (out) {
                    *out = IndexPathNew(row).Section(section);
                }
                return true;
            }
        }
    }
    return false;
}

bool SearchableListDelegate::Matches(const SearchableListItem* value,
                                     Str query) const {
    return matches ? matches(user, value, query)
                   : SearchableItemMatches(value, query);
}

El* SearchableListDelegate::RenderItem(Ctx* cx, IndexPath path,
                                       const SearchableListItem* value,
                                       bool checked) const {
    return renderItem ? renderItem(user, cx, path, value, checked) : nullptr;
}

El* SearchableListDelegate::RenderSectionHeader(Ctx* cx, int section) const {
    return renderSectionHeader ? renderSectionHeader(user, cx, section)
                               : nullptr;
}

bool SearchableListDelegate::IsItemEnabled(IndexPath path,
                                           const SearchableListItem* value,
                                           const App* app) const {
    return isItemEnabled ? isItemEnabled(user, path, value, app)
                         : value && !value->disabled && !value->pinned;
}

bool SearchableListDelegate::IsItemChecked(IndexPath path,
                                           const SearchableListItem* value,
                                           const SearchableListState* state,
                                           const App* app) const {
    if (isItemChecked) {
        return isItemChecked(user, path, value, state, app);
    }
    return value && state &&
           SearchableListIsChecked(state, state->items, state->nItems,
                                   SearchableListFlatIndex(state, path));
}

void SearchableListDelegate::OnWillChange(SearchableListState* state,
                                          const SearchableListChange* changes,
                                          int n) const {
    if (onWillChange) {
        onWillChange(user, state, changes, n);
        return;
    }
    SearchableListApply(state, state->items, state->nItems, changes, n);
}

void SearchableListDelegate::OnConfirm(const SearchableListState* state,
                                       IndexPath path, bool secondary) const {
    if (onConfirm) {
        onConfirm(user, state, path, secondary);
    }
}

SearchableGroup* SearchableGroup::New(Str value) {
    SearchableGroup* out = new SearchableGroup();
    out->title = value;
    return out;
}

SearchableGroup* SearchableGroup::Item(const SearchableListItem& value) {
    VecAppend(items, value);
    return this;
}

SearchableGroup* SearchableGroup::Items(const SearchableListItem* values,
                                        int count) {
    for (int i = 0; i < count; i++) {
        VecAppend(items, values[i]);
    }
    return this;
}

bool SearchableGroup::MatchedRows(Str query, Vec<int>* rows) const {
    int before = len(*rows);
    for (int i = 0; i < len(items); i++) {
        if (SearchableItemMatches(&items[i], query)) {
            VecAppend(*rows, i);
        }
    }
    if (len(*rows) != before) return true;
    if (!LabelQueryMatches(title, query)) return false;
    // An empty section is skipped, so a title-only match shows every row.
    for (int i = 0; i < len(items); i++) {
        VecAppend(*rows, i);
    }
    return true;
}

bool SearchableGroup::Matches(Str query) const {
    if (LabelQueryMatches(title, query)) {
        return true;
    }
    for (int i = 0; i < len(items); i++) {
        if (SearchableItemMatches(&items[i], query)) {
            return true;
        }
    }
    return false;
}

SearchableVec* SearchableVec::New(const SearchableListItem* values, int count) {
    SearchableVec* out = new SearchableVec();
    for (int i = 0; i < count; i++) {
        VecAppend(out->items, values[i]);
        VecAppend(out->matched, i);
    }
    return out;
}

SearchableVec* SearchableVec::Push(const SearchableListItem& value) {
    VecAppend(matched, len(items));
    VecAppend(items, value);
    return this;
}

void SearchableVec::PerformSearch(Str query) {
    VecClear(matched);
    for (int i = 0; i < len(items); i++) {
        if (SearchableItemMatches(&items[i], query)) {
            VecAppend(matched, i);
        }
    }
}

int SearchableVec::ItemsCount(int section) const {
    return section == 0 ? len(matched) : 0;
}

const SearchableListItem* SearchableVec::Item(IndexPath path) const {
    if (path.section != 0 || path.row < 0 || path.row >= len(matched)) {
        return nullptr;
    }
    int ix = matched[path.row];
    return ix >= 0 && ix < len(items) ? &items[ix] : nullptr;
}

bool SearchableVec::Position(Str value, IndexPath* out) const {
    for (int i = 0; i < len(matched); i++) {
        const SearchableListItem* item = Item(IndexPathNew(i));
        if (item && base::StrEq(item->value, value)) {
            if (out) {
                *out = IndexPathNew(i);
            }
            return true;
        }
    }
    return false;
}

SearchableGroupVec* SearchableGroupVec::New(SearchableGroup* const* values,
                                            int count) {
    SearchableGroupVec* out = new SearchableGroupVec();
    for (int i = 0; i < count; i++) {
        VecAppend(out->groups, values[i]);
        SearchableGroupMatch all;
        all.ix = i;
        VecAppend(out->matched, all);
    }
    return out;
}

SearchableGroupVec::~SearchableGroupVec() {
    for (int i = 0; i < len(groups); i++) {
        delete groups[i];
    }
    VecReset(groups);
    VecReset(matched);
    VecReset(rows);
}

void SearchableGroupVec::PerformSearch(Str query) {
    VecClear(matched);
    VecClear(rows);
    for (int i = 0; i < len(groups); i++) {
        if (!groups[i]) {
            continue;
        }
        int start = len(rows);
        if (!groups[i]->MatchedRows(query, &rows)) {
            rows.len = start;
            continue;
        }
        SearchableGroupMatch m;
        m.ix = i;
        m.rowsStart = start;
        m.rowsLen = len(rows) - start;
        VecAppend(matched, m);
    }
}

int SearchableGroupVec::SectionsCount() const {
    return len(matched);
}

// matched_item: the section's entry and the group it points at.
static const SearchableGroup* MatchedGroup(const SearchableGroupVec* v,
                                           int section,
                                           const SearchableGroupMatch** m) {
    if (section < 0 || section >= len(v->matched)) {
        return nullptr;
    }
    *m = &v->matched[section];
    int ix = (*m)->ix;
    return ix >= 0 && ix < len(v->groups) ? v->groups[ix] : nullptr;
}

Str SearchableGroupVec::SectionTitle(int section) const {
    const SearchableGroupMatch* m = nullptr;
    const SearchableGroup* g = MatchedGroup(this, section, &m);
    return g ? g->title : Str{};
}

int SearchableGroupVec::ItemsCount(int section) const {
    const SearchableGroupMatch* m = nullptr;
    const SearchableGroup* g = MatchedGroup(this, section, &m);
    if (!g) {
        return 0;
    }
    return m->rowsStart < 0 ? len(g->items) : m->rowsLen;
}

const SearchableListItem* SearchableGroupVec::Item(IndexPath path) const {
    const SearchableGroupMatch* m = nullptr;
    const SearchableGroup* g = MatchedGroup(this, path.section, &m);
    if (!g || path.row < 0) {
        return nullptr;
    }
    int row = path.row;
    if (m->rowsStart >= 0) {
        if (row >= m->rowsLen) {
            return nullptr;
        }
        row = rows[m->rowsStart + row];
    }
    return row < len(g->items) ? &g->items[row] : nullptr;
}

bool SearchableGroupVec::Position(Str value, IndexPath* out) const {
    for (int s = 0; s < len(matched); s++) {
        int n = ItemsCount(s);
        for (int r = 0; r < n; r++) {
            const SearchableListItem* item = Item(IndexPathNew(r).Section(s));
            if (item && base::StrEq(item->value, value)) {
                if (out) {
                    *out = IndexPathNew(r).Section(s);
                }
                return true;
            }
        }
    }
    return false;
}

SearchableListItemElement* SearchableListItemElement::New(Ctx* cx,
                                                          size_t index) {
    SearchableListItemElement* out = ArenaNew<SearchableListItemElement>(cx->a);
    out->cx = cx;
    out->index = index;
    return out;
}

SearchableListItemElement* SearchableListItemElement::Checked(bool value) {
    checked = value;
    return this;
}

SearchableListItemElement* SearchableListItemElement::CheckIcon(
    IconName value) {
    checkIcon = value;
    return this;
}

SearchableListItemElement* SearchableListItemElement::Disabled(bool value) {
    disabled = value;
    return this;
}

SearchableListItemElement* SearchableListItemElement::Selected(bool value) {
    selected = value;
    return this;
}

bool SearchableListItemElement::IsSelected() const {
    return selected;
}

SearchableListItemElement* SearchableListItemElement::WithSize(UiSize value) {
    size = value;
    return this;
}

SearchableListItemElement* SearchableListItemElement::Child(El* child) {
    if (child) {
        children.Append(cx->a, child);
    }
    return this;
}

SearchableListItemElement* SearchableListItemElement::Refine(const Style& value,
                                                             uint32_t fields) {
    style = value;
    styleSet = fields;
    return this;
}

El* SearchableListItemElement::IntoEl() {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    El* row =
        Div(a)
            ->PathId(StrDup(a, fmt("searchable-list-item-%d", (int)index)))
            ->Role(AccessibilityRole::ListBoxOption)
            ->AriaDisabled(disabled)
            ->FlexRow()
            ->Gap(Rems(cx, 0.25f))
            ->PadY(Rems(cx, 0.25f))
            ->PadX(Rems(cx, 0.5f))
            ->Radius(ConcentricRadius(th.radius, kDropdownListPadding))
            ->Fg(disabled ? th.mutedFg : th.foreground)
            ->ItemsCenter()
            ->JustifyBetween();
    UiListSize(cx, row, size);
    // refine_style lands before the fill, so the accent colors win.
    if (styleSet) {
        row->Refine(style, styleSet);
    }
    if (!disabled && !selected) {
        row->HoverBg(BackgroundOpacity(th.tokens.accent, 0.7f))
            ->HoverFg(th.accentFg);
    }
    if (selected) {
        row->Bg(th.tokens.accent)->Fg(th.accentFg);
    }
    // A disabled row dims after the fill, so a selected disabled row keeps
    // the accent background and takes muted_foreground.
    if (disabled) {
        row->Fg(th.mutedFg);
    }
    // The label side takes what the check leaves and clips past it, so a
    // long option truncates instead of pushing the check out of the row.
    El* left =
        Div(a)->FlexRow()->Flex1()->MinW(0)->ClipX()->Gap(4)->ItemsCenter();
    for (int i = 0; i < len(children); i++) {
        left->Child(children[i]);
    }
    El* inner = SpreadRow(cx)->Child(left);
    // The check inherits the row's text color, so it stays legible on the
    // accent fill and dims with a disabled label.
    El* check = IconEl(a, checkIcon, UiIconPx(cx, UiSize::XSmall))->Shrink0();
    if (!checked) {
        check->Opacity(0);
    }
    inner->Child(check);
    row->Child(inner);
    return row;
}

int SearchableListFlatIndex(const SearchableListState* s, IndexPath path) {
    if (!s || !s->items || path.section < 0 || path.row < 0) {
        return -1;
    }
    int row = 0;
    for (int i = 0; i < s->nItems; i++) {
        if (s->items[i].section != path.section) {
            continue;
        }
        if (row == path.row) {
            return i;
        }
        row++;
    }
    return -1;
}

void SearchableListSetMultiple(SearchableListState* s, bool multiple) {
    s->mode = multiple ? SearchableListMode::Multi : SearchableListMode::Single;
    s->closeOnSelect = !multiple;
}

IndexPath SearchableListPath(const SearchableListState* s, int flat) {
    if (!s || !s->items || flat < 0 || flat >= s->nItems) {
        return IndexPathNew(-1);
    }
    int section = s->items[flat].section;
    int row = 0;
    for (int i = 0; i < flat; i++) {
        if (s->items[i].section == section) {
            row++;
        }
    }
    return IndexPathNew(row).Section(section);
}

void SearchableListState::SelectedValues(Vec<Str>* out) const {
    if (!out) {
        return;
    }
    VecClear(*out);
    for (int i = 0; i < len(selected); i++) {
        int ix = selected[i];
        if (items && ix >= 0 && ix < nItems) {
            VecAppend(*out, items[ix].value);
        }
    }
}

static int SelectionIndexOfValue(const SearchableListState* s,
                                 const SearchableItem* items, int nItems,
                                 Str value);

static bool SearchableListAddValue(SearchableListState* s, int flat) {
    if (flat < 0) {
        return false;
    }
    Str value = s->items[flat].value;
    if (SelectionIndexOfValue(s, s->items, s->nItems, value) >= 0) {
        return false;
    }
    VecAppend(s->selected, flat);
    return true;
}

bool SearchableListState::AddSelectedIndex(IndexPath index) {
    int row = 0;
    for (int i = 0; i < len(matches); i++) {
        int flat = matches[i];
        if (items[flat].section == index.section && row++ == index.row) {
            return SearchableListAddValue(this, flat);
        }
    }
    return false;
}

bool SearchableListState::RemoveSelectedIndex(IndexPath index) {
    int flat = SearchableListFlatIndex(this, index);
    for (int i = 0; i < len(selected); i++) {
        if (selected[i] != flat) {
            continue;
        }
        for (int j = i; j < len(selected) - 1; j++) {
            selected[j] = selected[j + 1];
        }
        selected.len--;
        return true;
    }
    return false;
}

void SearchableListState::SetSelectedIndices(const IndexPath* indices, int n) {
    VecClear(selected);
    for (int i = 0; i < n; i++) {
        SearchableListAddValue(this, SearchableListFlatIndex(this, indices[i]));
    }
}

bool SearchableItemMatches(const SearchableItem* it, Str query) {
    if (len(query) <= 0) {
        return true;
    }
    return LabelQueryMatches(it->title, query);
}

// adapter.rs is_item_disabled. Mirrors the row's own disabled state, so the
// arrow keys pass over a disabled option. The embedded list holds one section
// of the matched rows, whatever groups they come from.
static bool SearchableListRowDisabled(void* data, IndexPath ix) {
    auto* s = (SearchableListState*)data;
    return ix.row >= 0 && ix.row < len(s->matches) &&
           !SearchableListIsEnabled(s, s->items, s->nItems, s->matches[ix.row]);
}

void SearchableListSearch(SearchableListState* s, const SearchableItem* items,
                          int nItems, Str query) {
    query = StrTrim(query);
    // The list keeps what it was given, so a click later on knows what it is
    // changing.
    s->items = items;
    s->nItems = nItems;
    VecClear(s->matches);
    for (int i = 0; i < nItems; i++) {
        if (s->hasDelegate ? s->delegate.Matches(&items[i], query)
                           : SearchableItemMatches(&items[i], query)) {
            VecAppend(s->matches, i);
        }
    }
    ListSetCount(&s->list, len(s->matches));
    s->list.itemDisabled = &SearchableListRowDisabled;
    s->list.itemDisabledData = s;
    // A changed query highlights the first enabled match, so Enter confirms
    // it. The same query leaves the highlight where the arrows put it.
    if (!StrEq(s->lastQuery, query)) {
        StrFree(s->lastQuery);
        s->lastQuery = StrDup(query);
        if (len(query) > 0) {
            s->list.selected = -1;
            for (int m = 0; m < len(s->matches); m++) {
                if (SearchableListIsEnabled(s, s->items, s->nItems,
                                            s->matches[m])) {
                    s->list.selected = m;
                    break;
                }
            }
        }
    }
}

void SearchableListSelectOnly(SearchableListState* s, int index) {
    if (!s) {
        return;
    }
    VecClear(s->selected);
    if (index >= 0) {
        VecAppend(s->selected, index);
    }
}

static int SelectionIndexOfValue(const SearchableListState* s,
                                 const SearchableItem* items, int nItems,
                                 Str value) {
    for (int i = 0; i < len(s->selected); i++) {
        int ix = s->selected[i];
        if (ix >= 0 && ix < nItems && base::StrEq(items[ix].value, value)) {
            return i;
        }
    }
    return -1;
}

bool SearchableListIsChecked(const SearchableListState* s,
                             const SearchableItem* items, int nItems,
                             int index) {
    if (index < 0 || index >= nItems) {
        return false;
    }
    if (items[index].pinned) {
        return true;
    }
    if (s->hasDelegate && s->delegate.isItemChecked) {
        return s->delegate.IsItemChecked(SearchableListPath(s, index),
                                         &items[index], s, nullptr);
    }
    return SelectionIndexOfValue(s, items, nItems, items[index].value) >= 0;
}

bool SearchableListIsEnabled(const SearchableListState* s,
                             const SearchableItem* items, int nItems,
                             int index) {
    if (index < 0 || index >= nItems) {
        return false;
    }
    if (s->hasDelegate && s->delegate.isItemEnabled &&
        !s->delegate.IsItemEnabled(SearchableListPath(s, index), &items[index],
                                   nullptr)) {
        return false;
    }
    if (items[index].disabled || items[index].pinned) {
        return false;
    }
    if (s->maxSelected > 0 && len(s->selected) >= s->maxSelected) {
        return SelectionIndexOfValue(s, items, nItems, items[index].value) >= 0;
    }
    return true;
}

void SearchableListChangesFor(const SearchableListState* s,
                              const SearchableItem* items, int nItems,
                              int index, Vec<SearchableListChange>* out) {
    VecClear(*out);
    if (s->mode == SearchableListMode::Single) {
        // The single-select strategy: everything that was selected comes out,
        // and the one that was clicked goes in.
        for (int i = 0; i < len(s->selected); i++) {
            VecAppend(*out,
                      {SearchableListChangeKind::Deselect, s->selected[i]});
        }
        VecAppend(*out, {SearchableListChangeKind::Select, index});
        return;
    }
    // Multi toggles the row that was clicked and leaves the rest alone. What
    // it is toggling is the item's value, which is what the check beside it
    // goes by.
    bool selected = SearchableListIsChecked(s, items, nItems, index);
    VecAppend(*out, {selected ? SearchableListChangeKind::Deselect
                              : SearchableListChangeKind::Select,
                     index});
}

static void SelectionRemoveAt(SearchableListState* s, int at) {
    for (int i = at; i < len(s->selected) - 1; i++) {
        s->selected[i] = s->selected[i + 1];
    }
    s->selected.len--;
}

void SearchableListApply(SearchableListState* s, const SearchableItem* items,
                         int nItems, const SearchableListChange* changes,
                         int n) {
    for (int c = 0; c < n; c++) {
        const SearchableListChange& ch = changes[c];
        if (ch.index < 0 || ch.index >= nItems) {
            continue;
        }
        Str value = items[ch.index].value;
        int at = SelectionIndexOfValue(s, items, nItems, value);
        if (ch.kind == SearchableListChangeKind::Select) {
            // on_will_change: a Select that would take the selection past its
            // limit is dropped, rather than pushing something else out.
            if (s->maxSelected > 0 && len(s->selected) >= s->maxSelected) {
                continue;
            }
            // A value already in the selection is not added twice.
            if (at < 0) {
                VecAppend(s->selected, ch.index);
            }
            continue;
        }
        if (at >= 0) {
            SelectionRemoveAt(s, at);
            continue;
        }
        // Nothing carried that value, so the index itself is what goes.
        for (int i = 0; i < len(s->selected); i++) {
            if (s->selected[i] == ch.index) {
                SelectionRemoveAt(s, i);
                break;
            }
        }
    }
}

bool SearchableListClick(SearchableListState* s, int index) {
    Vec<SearchableListChange> changes;
    SearchableListChangesFor(s, s->items, s->nItems, index, &changes);
    if (s->hasDelegate) {
        s->delegate.OnWillChange(s, changes.els, len(changes));
    } else {
        SearchableListApply(s, s->items, s->nItems, changes.els, len(changes));
    }
    VecReset(changes);
    return s->mode == SearchableListMode::Single && s->closeOnSelect;
}

void SearchableListState::OnRowClick(SearchableListState* self, Ctx* cx,
                                     const ClickEvent*, int64_t match) {
    int m = (int)match;
    if (m < 0 || m >= len(self->matches)) {
        return;
    }
    int index = self->matches[m];
    // adapter.rs confirm: a missing or disabled row is not a choice. The
    // menu stays open, the highlight stays where it was and the shared
    // callback does not run.
    if (!SearchableListIsEnabled(self, self->items, self->nItems, index)) {
        return;
    }
    self->list.selected = m;
    // The changes the mode came to are applied here, since the list is what
    // holds both the selection and the items. What the caller hears is what
    // was picked, once it has been.
    bool wasOpen = self->open;
    if (SearchableListClick(self, index)) {
        self->closedByConfirm = wasOpen;
        self->open = false;
        self->ResetMenuGeometry();
        if (self->previousFocus.IsValid() &&
            FocusHandleContainsFocused(cx->win, self->contentFocus)) {
            if (!FocusHandleRestore(cx->win, self->previousFocus)) {
                FocusHandleRestore(cx->win, self->triggerFocus);
            }
        }
        self->previousFocus = {};
    }
    ListEvent ev = {ListEventKind::Confirm, index, false};
    if (self->onChange.IsValid()) {
        ListenerCall(cx->app, cx->win, self->onChange, &ev);
    }
    self->closedByConfirm = false;
    if (self->hasDelegate && !self->suppressDelegateConfirm) {
        self->delegate.OnConfirm(self, SearchableListPath(self, index), false);
    }
    Notify(cx);
}

void SearchableListState::WatchBlur(Window* win, InputState* query,
                                    Listener onBlur) {
    if (!win || !win->app) {
        return;
    }
    // The handles are asked for here as well as in the render, since the
    // listeners are keyed by them.
    if (!triggerFocus.IsValid()) {
        triggerFocus = FocusHandleNew(win->app);
    }
    if (!contentFocus.IsValid()) {
        contentFocus = FocusHandleNew(win->app);
    }
    if (blurWin != win) {
        blurWin = win;
        blurQueryFocus = 0;
        WindowOnBlur(win, contentFocus, onBlur);
        WindowOnBlur(win, triggerFocus, onBlur);
    }
    // The query field's handle is the input's own, made when it is first
    // focused, and a caller can hand the list a different field.
    if (query) {
        if (!query->focus.IsValid()) {
            query->focus = FocusHandleNew(win->app);
        }
        if (query->focus.id != blurQueryFocus) {
            blurQueryFocus = query->focus.id;
            WindowOnBlur(win, query->focus, onBlur);
        }
    }
}

bool SearchableListState::HoldsFocus(Window* win,
                                     const InputState* query) const {
    return FocusHandleIsFocused(win, contentFocus) ||
           (query && FocusHandleIsFocused(win, query->focus)) ||
           FocusHandleIsFocused(win, triggerFocus);
}

El* SearchableListPlaceMenu(Ctx* cx, El* menu, SearchableListState* state,
                            El* items) {
    if (!state) return DropdownPlaceContent(menu);
    return DropdownPlaceList(cx, menu, items, &state->menuPlacement,
                             &state->menuItemsMaxH, &state->heldItemsHeight);
}

SearchableList* SearchableList::New(Ctx* cx, Str id,
                                    Entity<SearchableListState> st,
                                    InputState* query) {
    Arena* a = cx->a;
    SearchableList* s = ArenaNew<SearchableList>(a);
    s->a = a;
    s->cx = cx;
    s->id = id;
    s->state = st;
    s->query = query;
    return s;
}
SearchableList* SearchableList::OnQueryFocus(Listener fn) {
    onQueryFocus = fn;
    return this;
}
SearchableList* SearchableList::Empty(El* e) {
    empty = e;
    return this;
}
SearchableList* SearchableList::W(float v) {
    w = v;
    return this;
}
SearchableList* SearchableList::MaxH(float v) {
    maxH = v;
    return this;
}
SearchableList* SearchableList::InSelect(bool v) {
    inSelect = v;
    return this;
}
SearchableList* SearchableList::ScrollBounce(bool v) {
    scrollBounce = v ? 1 : 0;
    return this;
}

struct SearchableListPane {
    SearchableListState* state;
    ScrollBounceMetrics* scroll;
    El* reveal;

    static void PrePaint(PaintCtx* ctx, El* body, void* data) {
        auto* self = (SearchableListPane*)data;
        auto* list = self->state;
        if (list->open && list->menuItemsMaxH < 0 &&
            list->heldItemsHeight <= 0 && body->h > 0) {
            list->heldItemsHeight = body->h;
        }
        if (self->reveal && self->scroll && body->h > 0) {
            // Header and custom row heights are known after layout.
            float origin =
                self->reveal->y - body->y + body->PhysicalScrollY(ctx);
            float offset = VirtualListScrollTo(
                origin, self->reveal->h, body->scrollY, body->h, body->contentH,
                ScrollStrategy::Top);
            self->scroll->offset = offset;
            LayoutSetScrollY(ctx, body, offset);
        }
    }
};

El* SearchableList::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    SearchableListState* s = state.Get(cx);
    El* box = Div(a)
                  ->Id(id)
                  ->Role(AccessibilityRole::ListBox)
                  ->FlexCol()
                  ->W(w)
                  // DROPDOWN_LIST_PADDING, which the rows' list_px pads
                  // against so their text lines up with the trigger's.
                  ->Pad(kDropdownListPadding)
                  ->Gap(2)
                  ->Radius(th.radius)
                  ->Border(1, th.border)
                  ->Bg(th.tokens.background);
    if (!s) {
        return box;
    }
    if (hasDelegate) {
        int sectionCount = delegate.SectionsCount(cx->app);
        // On the state, not the frame arena: SearchableListSearch keeps a
        // pointer to these in s->items, and the next frame reads it (the
        // trigger's title) after the frame arena has been reset.
        VecClear(s->delegateItems);
        Str* titles = sectionCount > 0
                          ? (Str*)Alloc(a, sectionCount * (int)sizeof(*titles))
                          : nullptr;
        for (int section = 0; section < sectionCount; section++) {
            titles[section] = delegate.SectionTitle(section);
            int count = delegate.ItemsCount(section);
            for (int row = 0; row < count; row++) {
                const SearchableListItem* source =
                    delegate.Item(IndexPathNew(row).Section(section));
                if (!source) {
                    continue;
                }
                SearchableListItem copy = *source;
                copy.section = section;
                VecAppend(s->delegateItems, copy);
            }
        }
        items = len(s->delegateItems) > 0 ? s->delegateItems.els : nullptr;
        nItems = len(s->delegateItems);
        sections = titles;
        nSections = sectionCount;
        s->delegate = delegate;
        s->hasDelegate = true;
    } else {
        s->hasDelegate = false;
    }
    // perform_search: the query decides which items there are to show at all.
    Str filter = query ? StrTrim(InputValue(query)) : Str{};
    SearchableListSearch(s, items, nItems, filter);

    if (query) {
        El* row = Div(a)
                      ->FlexRow()
                      ->W(kFill)
                      ->H(Rems(cx, 2))
                      ->PadX(4)
                      ->Gap(8)
                      ->ItemsCenter();
        row->Child(IconEl(a, IconName::Search, 16)->Fg(th.mutedFg));
        row->Child(Div(a)->Flex1()->Child(Input::New(cx, StrL("query"), query)
                                              ->Appearance(false)
                                              ->OnFocus(onQueryFocus)
                                              ->IntoEl()));
        row->BorderB(1, th.border);
        box->Child(row);
    }

    El* rows = Div(a)->FlexCol()->W(kFill)->Shrink0();
    if (!len(s->matches)) {
        rows->Child(empty
                        ? empty
                        : Div(a)
                              ->FlexCol()
                              ->W(kFill)
                              ->PadY(24)
                              ->ItemsCenter()
                              ->JustifyCenter()
                              ->Child(IconEl(a, IconName::Inbox, 32)
                                          ->Fg(RgbaOpacity(th.mutedFg, 0.6f))));
    }
    Listener click = ListenTo(state, &SearchableListState::OnRowClick, 0);
    El* reveal = nullptr;
    int lastSection = -1;
    for (int m = 0; m < len(s->matches); m++) {
        int ix = s->matches[m];
        const SearchableItem& it = items[ix];
        // render_section_header: a heading whenever the section changes, and
        // only for the sections the query left something in.
        if (sections && it.section != lastSection && it.section < nSections) {
            // render_section_header: py_0p5, px_2, text_sm and muted. The
            // list scrolls rather than squeezing, so neither a heading nor a
            // row is a flex item that can give height back.
            El* custom = hasDelegate
                             ? delegate.RenderSectionHeader(cx, it.section)
                             : nullptr;
            if (custom) {
                rows->Child(custom);
            } else if (sections[it.section].s) {
                rows->Child(Div(a)
                                ->W(kFill)
                                ->Shrink0()
                                ->PadX(Rems(cx, 0.5f))
                                ->PadY(Rems(cx, 0.125f))
                                ->Child(TextEl(a, sections[it.section])
                                            ->Font(14)
                                            ->Fg(th.mutedFg)));
            }
            lastSection = it.section;
        }
        bool checked = SearchableListIsChecked(s, items, nItems, ix);
        bool enabled = SearchableListIsEnabled(s, items, nItems, ix);
        IndexPath path = SearchableListPath(s, ix);
        if (hasDelegate && delegate.isItemChecked) {
            checked = delegate.IsItemChecked(path, &it, s, cx->app);
        }
        if (hasDelegate && delegate.isItemEnabled) {
            enabled = enabled && delegate.IsItemEnabled(path, &it, cx->app);
        }
        // SearchableListItem::render: an icon before the label when the item
        // gave one.
        El* label = Div(a)->FlexRow()->Gap(8)->ItemsCenter()->MinW(0);
        if (it.icon != IconName::None) {
            label->Child(IconEl(a, it.icon, UiIconPx(cx, UiSize::Small))
                             ->Fg(th.mutedFg));
        }
        // adapter.rs `div().min_w_0().truncate()` around the item: an
        // overflowing title ends in an ellipsis rather than overrunning.
        El* title = highlightMatches ? HighlightedLabel(cx, it.title, filter)
                                     : TextEl(a, it.title);
        title->MinW(0)->Fg(enabled || checked ? th.foreground : th.mutedFg);
        // whitespace_normal: a row as tall as its content wraps its text.
        if (variableItemHeight) {
            title->Wrap();
        } else {
            title->Truncate();
        }
        label->Child(title);
        El* content = Div(a)
                          ->FlexRow()
                          ->W(kFill)
                          ->MinW(0)
                          ->Gap(4)
                          ->ItemsCenter()
                          ->JustifyBetween();
        content->Child(label);
        // render_item's badge, as the story's delegate puts its "Featured"
        // pill beside the custom row content.
        if (it.badge.s) {
            content->Child(Div(a)
                               ->PadX(4)
                               ->Radius(th.radius * 0.5f)
                               ->Bg(th.tokens.primary)
                               ->Child(TextEl(a, it.badge)
                                           ->Font(12)
                                           ->Fg(th.primaryFg)
                                           ->LineHeight(1.4f)));
        }
        if (hasDelegate) {
            El* custom = nullptr;
            if (highlightMatches && delegate.renderHighlightedItem) {
                custom = delegate.renderHighlightedItem(delegate.user, cx, path,
                                                        &it, filter);
            } else if (delegate.renderItemContent) {
                custom = delegate
                             .renderItemContent(delegate.user, cx, path, &it);
            }
            if (custom) content = custom;
        }
        El* row =
            hasDelegate ? delegate.RenderItem(cx, path, &it, checked) : nullptr;
        if (!row) {
            row = SearchableListItemElement::New(cx, (size_t)m)
                      ->Checked(checked)
                      ->CheckIcon(checkIcon)
                      ->Disabled(!enabled)
                      ->Selected(m == s->list.selected)
                      ->WithSize(size)
                      ->Child(content)
                      ->IntoEl();
        }
        row->Role(AccessibilityRole::ListBoxOption)
            ->AriaLabel(it.title)
            ->AriaSelected(checked)
            ->AriaPositionInSet(m + 1)
            ->AriaSizeOfSet(len(s->matches))
            ->AriaDisabled(!enabled)
            ->Shrink0();
        if (enabled) {
            BindPathClick(row, StrDup(a, fmt("row-%d", ix)),
                          ListenerArg(click, m));
        }
        rows->Child(row);
        if (s->revealHighlight && m == s->list.selected) {
            reveal = row;
        } else if (revealSelected && len(s->selected) > 0 &&
                   ix == s->selected[0]) {
            reveal = row;
        }
    }
    Entity<ScrollBounceMetrics> met =
        ScrollBounceMetricsEntity(cx, StrL("searchable-list-bounce"), true);
    ScrollBounceMetrics* m = met.Get(cx);
    El* pane = Div(a)
                   ->FlexCol()
                   ->W(kFill)
                   ->MaxH(maxH)
                   ->ClipY()
                   ->ScrollY(m ? m->offset : 0)
                   ->ScrollFromPath()
                   ->OnScroll(ListenTo(met, &ScrollBounceMetrics::OnScroll))
                   ->Child(rows);
    if (itemsPaneOut) *itemsPaneOut = pane;
    if (inSelect && s->open) {
        if (s->menuPlacement == (int8_t)Placement::Top &&
            s->heldItemsHeight > 0) {
            pane->MinH(std::min(maxH, s->heldItemsHeight));
        }
        auto* probe = ArenaNew<SearchableListPane>(a);
        *probe = {s, m, reveal};
        pane->customUser = probe;
        pane->prePaint = &SearchableListPane::PrePaint;
        s->revealHighlight = false;
    }
    if (m) {
        gpui::ScrollBounce* bounce =
            gpui::ScrollBounce::New(cx, StrL("searchable-list-bounce"),
                                    PositiveScrollHandle(&m->slot), pane)
                ->Measure(&m->slot)
                ->OnScroll(ListenTo(met, &ScrollBounceMetrics::OnScroll));
        if (scrollBounce >= 0) bounce->Enabled(scrollBounce == 1);
        pane = bounce->IntoEl();
    }
    box->Child(pane);
    if (footer) {
        // Combobox::footer: an action under the list, ruled off from it.
        box->Child(Div(a)
                       ->W(kFill)
                       ->BorderT(1, th.border)
                       ->Pad(Rems(cx, 0.25f))
                       ->Child(footer));
    }
    // The list's own key context, for one that is not inside a select. The
    // rows are focusable, and so is the box, so a chord finds it whether a
    // row was clicked or the list was tabbed to.
    ListInitKeys();
    Listener onAction = ListenTo(state, &SearchableListState::OnListAction);
    if (!inSelect) {
        box->FocusId(HashClickId(id))
            ->FocusRing(false)
            ->FocusOnPress()
            ->KeyContext(ListContext())
            ->OnAction(action::Cancel(), onAction)
            ->OnAction(action::Confirm(), onAction)
            ->OnAction(action::SelectUp(), onAction)
            ->OnAction(action::SelectDown(), onAction)
            ->OnAction(action::SelectFirst(), onAction)
            ->OnAction(action::SelectLast(), onAction)
            ->OnAction(action::SelectPageUp(), onAction)
            ->OnAction(action::SelectPageDown(), onAction);
    } else if (s && s->contentFocus.IsValid()) {
        // `content_focus_handle` is the *list's* handle upstream —
        // `state.list.focus_handle(cx)` — tracked on the list's own element,
        // so the focus a select moves into its dropdown lands on something
        // the frame can name. It named nothing here: the select set
        // `win->focusId` to a handle no element carried, and only the id
        // comparison in WindowFocusWithin made closing look like it worked.
        // With the handle on the box, focus that has gone on into the query
        // field is still the list's, so closing puts it back where it was
        // rather than leaving it on an input that has gone.
        //
        // Not a tab stop: `track_focus` alone only makes an element
        // focusable, and upstream asks for `.tab_stop(true)` on the trigger
        // and nowhere else — so Tab still walks past an open dropdown rather
        // than into it.
        box->TrackFocus(s->contentFocus)->TabStop(false)->FocusRing(false);
        // Rust's list declares its context here too. The select binds the
        // other keys itself, so only the two it has no action for are taken.
        box->KeyContext(ListContext())
            ->OnAction(action::SelectFirst(), onAction)
            ->OnAction(action::SelectLast(), onAction)
            ->OnAction(action::SelectPageUp(), onAction)
            ->OnAction(action::SelectPageDown(), onAction);
    }
    return box;
}

// searchable_list/keyboard.rs.

static uint32_t LeaveMenuAction() {
    static uint32_t id = ActionOf(StrL("searchable_list::LeaveMenu"));
    return id;
}
static uint32_t LeaveMenuPrevAction() {
    static uint32_t id = ActionOf(StrL("searchable_list::LeaveMenuPrev"));
    return id;
}

// Bind Tab and Shift-Tab in the pickers that open a searchable list.
//
// An open list holds the focus, but it is drawn over the window and so comes
// last in the tab order: moving on from it would wrap around the window. The
// picker closes the list and focuses its trigger, then propagates the action,
// so whatever else is bound to the key moves the focus on from the trigger.
// A combobox is a Select here, so the one context covers both.
static void LeaveMenuInitKeys() {
    static uint32_t bound = 0;
    if (bound == KeymapGeneration()) {
        return;
    }
    bound = KeymapGeneration();
    KeyBinding bindings[] = {
        {"tab", LeaveMenuAction(), "Select"},
        {"shift-tab", LeaveMenuPrevAction(), "Select"},
    };
    KeymapBind(bindings, dimofi(bindings));
}

// Nothing has to move the focus on: an application may bind the key itself.
// Then the focus is still on the stop it was to leave from, or nowhere when a
// frame without the popup came before this.
static void ReturnFocusToTrigger(SearchableListState* self, Ctx* cx,
                                 const ClickEvent*, int64_t leaveFrom) {
    int focused = WindowFocusedId(cx->win);
    if (!self->open && (focused == (int)leaveFrom || !focused)) {
        FocusHandleFocus(cx->win, self->triggerFocus);
    }
}

// Focus the trigger of a picker that Tab or Shift-Tab closes, or the last tab
// stop of its popup when the way on from the trigger leads through the popup.
//
// The tab order is that of the last frame, which still has the popup's tab
// stops, such as a search input or a button in a footer. Whatever moves the
// focus on for the key then takes one step, which has to end outside of them.
// The walk asks for the stops without focusing them, so no other control
// hears about it. The list's own handle holds the query and the footer, so it
// stands for Rust's popup_focus_handle.
static void FocusToLeave(SearchableListState* self, Ctx* cx, bool backward) {
    Window* win = cx->win;
    FocusHandleFocus(win, self->triggerFocus);
    int trap = FocusTrapActive(win);
    int at = self->triggerFocus.id;
    int leaveFrom = 0;
    for (int i = 0; i < len(win->focusEls); i++) {
        at = FocusNextFrom(win, at, trap, backward);
        if (!WindowFocusContains(win, self->contentFocus.id, at)) {
            break;
        }
        leaveFrom = at;
    }
    if (!leaveFrom) {
        return;
    }
    WindowSetFocusId(win, leaveFrom);
    WindowPost(win, Listen(cx, &ReturnFocusToTrigger, leaveFrom));
}

void SearchableListState::LeaveMenu(Ctx* cx, bool backward) {
    if (open) {
        SelectToggleOpen(this, cx);
        FocusToLeave(this, cx, backward);
    }
}

void SearchableListState::OnAction(SearchableListState* self, Ctx* cx,
                                   const ActionEvent* ev) {
    if (!self) {
        return;
    }
    if (ev->action == LeaveMenuAction() ||
        ev->action == LeaveMenuPrevAction()) {
        self->LeaveMenu(cx, ev->action == LeaveMenuPrevAction());
        const_cast<ActionEvent*>(ev)->propagate = true;
        return;
    }
    // Once it is open the root has nothing left to do with an arrow, so the
    // list takes it — which is what Rust's content focus handle is for.
    if (self->open && (ev->action == action::SelectUp() ||
                       ev->action == action::SelectDown())) {
        ListPerform(&self->list, cx,
                    ev->action == action::SelectDown() ? ListAction::SelectNext
                                                       : ListAction::SelectPrev,
                    false);
        return;
    }
    switch (SelectActionOf(ev->action, self->open, false)) {
        case SelectAction::Open:
        case SelectAction::Dismiss:
            SelectToggleOpen(self, cx);
            return;
        case SelectAction::Confirm:
            if (self->list.selected >= 0 && self->list.selected < self->matches
                                                                      .len) {
                // The same thing a click on the highlighted row does, down to
                // what the caller hears and whether the list closes behind
                // it — which is close_on_select's to decide, not the key's.
                OnRowClick(self, cx, nullptr, self->list.selected);
                // cx.stop_propagation(): the Enter was the select's, so it
                // must not also reach the focused trigger and reopen what it
                // just closed.
                if (cx->win) {
                    cx->win->eatReturn = true;
                }
            }
            return;
        case SelectAction::None:
            break;
    }
    // Not the select's — a closed one and escape, which is Rust propagating
    // so whatever encloses it can use the key.
    const_cast<ActionEvent*>(ev)->propagate = true;
}

// `.key_context(CONTEXT)` and the handlers under it. A disabled select never
// declares it, which is Rust's every-handler-propagates-when-disabled.
void SelectBindKeys(Ctx* cx, El* root, Entity<SearchableListState> state) {
    if (!cx || !root || !state.IsValid()) {
        return;
    }
    SelectInitKeys();
    LeaveMenuInitKeys();
    Listener onAction = ListenTo(state, &SearchableListState::OnAction);
    root->KeyContext(SelectContext())
        ->OnAction(LeaveMenuAction(), onAction)
        ->OnAction(LeaveMenuPrevAction(), onAction)
        ->OnAction(action::SelectUp(), onAction)
        ->OnAction(action::SelectDown(), onAction)
        ->OnAction(action::Confirm(), onAction)
        ->OnAction(action::Cancel(), onAction);
}

void SearchableListState::OnListAction(SearchableListState* self, Ctx* cx,
                                       const ActionEvent* ev) {
    if (!self) {
        return;
    }
    ListKeyAction act = ListActionOf(ev->action, ev->arg);
    if (act.action == ListAction::None) {
        const_cast<ActionEvent*>(ev)->propagate = true;
        return;
    }
    if (act.action == ListAction::Confirm) {
        if (self->list.selected >= 0 && self->list.selected < self->matches
                                                                  .len) {
            OnRowClick(self, cx, nullptr, self->list.selected);
        }
        return;
    }
    ListPerform(&self->list, cx, act.action, act.secondary);
    Notify(cx);
}

} // namespace component
} // namespace gpui
