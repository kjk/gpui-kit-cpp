#include "ui/i18n.h"
#include "base/layout_direction.h"
#include "ui/setting.h"
#include "base/input_keys.h"
#include "base/scroll_bounce.h"
#include "ui/button.h"
#include "ui/checkbox.h"
#include "ui/empty.h"
#include "ui/input.h"
#include "ui/live_region.h"
#include "ui/menu.h"
#include "ui/resizable.h"
#include "ui/select.h"
#include "ui/sidebar.h"
#include "ui/switch.h"
#include "ui/styled.h"

#include <assert.h>
#include <math.h>

namespace gpui {

namespace component {

RenderOptions RenderOptions::New() {
    return {};
}

RenderOptions RenderOptions::WithPageIx(int value) const {
    RenderOptions out = *this;
    out.pageIx = value;
    return out;
}

RenderOptions RenderOptions::WithGroupIx(int value) const {
    RenderOptions out = *this;
    out.groupIx = value;
    return out;
}

RenderOptions RenderOptions::WithItemIx(int value) const {
    RenderOptions out = *this;
    out.itemIx = value;
    return out;
}

RenderOptions RenderOptions::WithSize(UiSize value) const {
    RenderOptions out = *this;
    out.size = value;
    return out;
}

RenderOptions RenderOptions::WithGroupVariant(GroupBoxVariant value) const {
    RenderOptions out = *this;
    out.groupVariant = value;
    return out;
}

RenderOptions RenderOptions::WithLayout(Axis value) const {
    RenderOptions out = *this;
    out.layout = value;
    return out;
}

RenderOptions RenderOptions::WithDisabled(bool value) const {
    RenderOptions out = *this;
    out.disabled = value;
    return out;
}

bool SettingItemMatches(const SettingItem* it, Str query) {
    // Spaces around the query are not part of what is searched for, as in the
    // list and command searches.
    query = StrTrim(query);
    if (len(query) <= 0) {
        return true;
    }
    // A custom element has no text to match, only its keywords.
    if (!it->isElement && (base::StrContainsI(it->title, query) ||
                           base::StrContainsI(it->description, query))) {
        return true;
    }
    for (int i = 0; i < len(it->keywords); i++) {
        if (base::StrContainsI(it->keywords[i], query)) {
            return true;
        }
    }
    return false;
}

bool SettingGroupMatches(const SettingGroup* g, Str query) {
    if (len(query) <= 0) {
        return true;
    }
    // A group is shown when anything in it is: Rust drops a group whose
    // filtered items came out empty.
    for (const SettingItem& it : g->items) {
        if (SettingItemMatches(&it, query)) {
            return true;
        }
    }
    return false;
}

bool SettingPageMatches(const SettingPage* p, Str query) {
    if (len(query) <= 0) {
        return true;
    }
    for (const SettingGroup& g : p->groups) {
        if (SettingGroupMatches(&g, query)) {
            return true;
        }
    }
    return false;
}

// Visible groups in each original page. Filtering never renumbers source data.
static int MatchingGroupCount(const SettingPage& p, Str query) {
    int n = 0;
    for (const SettingGroup& g : p.groups) {
        if (SettingGroupMatches(&g, query)) {
            n++;
        }
    }
    return n;
}

static bool PageHasMatchingGroup(const SettingPage& p, Str query) {
    return MatchingGroupCount(p, query) > 0;
}

SelectIndex SettingsResolveSelectedIndex(const ArenaVec<SettingPage>& pages,
                                         Str query, SelectIndex selected) {
    int pageIx = -1;
    if (selected.pageIx >= 0 && selected.pageIx < len(pages) &&
        PageHasMatchingGroup(pages[selected.pageIx], query)) {
        pageIx = selected.pageIx;
    } else {
        for (int i = 0; i < len(pages); i++) {
            if (PageHasMatchingGroup(pages[i], query)) {
                pageIx = i;
                break;
            }
        }
    }
    if (pageIx < 0) {
        // Keep the selection while there are no results so clearing the query
        // can restore it. The empty filter prevents rendering a stale page.
        return selected;
    }
    SelectIndex out;
    out.pageIx = pageIx;
    out.groupIx = -1;
    if (selected.groupIx >= 0 && pageIx == selected.pageIx) {
        const SettingPage& p = pages[pageIx];
        if (selected.groupIx < len(p.groups) &&
            SettingGroupMatches(&p.groups[selected.groupIx], query)) {
            out.groupIx = selected.groupIx;
        }
    }
    return out;
}

static bool SettingItemIsResettable(const SettingItem* it) {
    if (!it) {
        return false;
    }
    if (it->onReset.IsValid()) {
        return it->dirty;
    }
    if (!it->hasDefault) {
        return false;
    }
    if ((it->field == SettingFieldKind::Switch ||
         it->field == SettingFieldKind::Checkbox) &&
        it->boolValue) {
        return *it->boolValue != it->defBool;
    }
    return it->dirty;
}

bool SettingGroupIsResettable(const SettingGroup* g, Str query) {
    if (!g) {
        return false;
    }
    for (const SettingItem& it : g->items) {
        if (SettingItemMatches(&it, query) && SettingItemIsResettable(&it)) {
            return true;
        }
    }
    return false;
}

static void OnSettingsQueryChanged(SettingsState*, Ctx* cx,
                                   const InputEvent* ev) {
    if (ev->kind == InputEventKind::Change) {
        Notify(cx);
    }
}

static void BindSettingsQuery(SettingsState* settings,
                              Entity<SettingsState> state) {
    settings->self = state;
    settings->search.onChange = ListenTo(state, &OnSettingsQueryChanged);
}

Entity<SettingsState> SettingsState::New(App* app) {
    auto state = EntityNewState<SettingsState>(app);
    if (SettingsState* settings = state.Get(app)) {
        BindSettingsQuery(settings, state);
        settings->FocusHandleOf(app);
        InputSetPlaceholder(&settings->search,
                            Tr("Settings.search_placeholder"));
    }
    return state;
}

SelectIndex SettingsState::SelectedIndex() const {
    return {page, group};
}

void SettingsState::SetSelectedIndex(SelectIndex value, Ctx* cx) {
    page = value.pageIx;
    group = value.groupIx;
    deferredScrollGroup = value.groupIx;
    selectionInitialized = true;
    if (cx) NotifyEntity(cx->app, self.IsValid() ? self.id : cx->self, cx->win);
}

Str SettingsState::Query() const {
    return InputValue(&search);
}

void SettingsState::SetQuery(Str query, Ctx* cx) {
    InputSetValue(&search, query);
    // InputSetValue does not emit a Change event.
    if (cx) NotifyEntity(cx->app, self.IsValid() ? self.id : cx->self, cx->win);
}

SettingsState::~SettingsState() {
    VecReset(menuFocus);
    VecReset(fields);
    StrFree(reveal.requestedId);
    StrFree(reveal.pendingAnnouncement);
    StrFree(reveal.itemId);
    StrFree(reveal.announcement);
}

void SettingsState::RevealItem(Str id, Ctx* cx) {
    Str request = StrDup(id);
    StrFree(reveal.requestedId);
    reveal.requestedId = request;
    reveal.requestGeneration++;
    if (cx) NotifyEntity(cx->app, self.IsValid() ? self.id : cx->self, cx->win);
}

static const int kSettingsRevealHoldMs = 10000;

static void FinishSettingsReveal(SettingsState* self, Ctx* cx, const void*,
                                 int64_t generation) {
    auto& reveal = self->reveal;
    if (reveal.generation != generation || !reveal.fading) return;
    StrFree(reveal.itemId);
    StrFree(reveal.announcement);
    reveal.itemId = {};
    reveal.announcement = {};
    reveal.fading = false;
    Notify(cx);
}

static void FadeSettingsReveal(SettingsState* self, Ctx* cx) {
    auto& reveal = self->reveal;
    if (!reveal.itemId.s || reveal.fading) return;
    reveal.fading = true;
    int fadeMs = (int)ceilf(ThemeNow(cx->app).motion.durationSlowMs);
    if (fadeMs <= 0 ||
        !WindowSetTimeout(cx->win, fadeMs,
                          ListenTo(self->self, &FinishSettingsReveal,
                                   (int64_t)reveal.generation))) {
        FinishSettingsReveal(self, cx, nullptr, reveal.generation);
        return;
    }
    Notify(cx);
}

static void SettingsRevealHoldExpired(SettingsState* self, Ctx* cx, const void*,
                                      int64_t generation) {
    if (self->reveal.generation == generation) FadeSettingsReveal(self, cx);
}

static void SettingsRevealStartHold(SettingsState* self, Ctx* cx) {
    auto& reveal = self->reveal;
    if (!reveal.itemId.s || reveal.holdStarted || reveal.fading ||
        !WindowIsActive(cx)) {
        return;
    }
    reveal.holdStarted =
        WindowSetTimeout(cx->win, kSettingsRevealHoldMs,
                         ListenTo(self->self, &SettingsRevealHoldExpired,
                                  (int64_t)reveal.generation)) != 0;
}

static void SettingsRevealKey(SettingsState* self, Ctx* cx, const KeyEvent*) {
    FadeSettingsReveal(self, cx);
}

static void SettingsRevealPress(SettingsState* self, Ctx* cx,
                                const MouseDownEvent*) {
    FadeSettingsReveal(self, cx);
}

static void SettingsRevealWheel(SettingsState* self, Ctx* cx,
                                const ScrollWheelEvent*) {
    FadeSettingsReveal(self, cx);
}

static void SettingsDropReveal(SettingsState* self, Ctx*, const void*,
                               int64_t generation) {
    auto& reveal = self->reveal;
    if (reveal.requestGeneration != generation) return;
    StrFree(reveal.requestedId);
    StrFree(reveal.pendingAnnouncement);
    reveal.requestedId = {};
    reveal.pendingAnnouncement = {};
}

static void SettingsCommitReveal(SettingsState* self, Ctx* cx, const void*,
                                 int64_t generation) {
    auto& reveal = self->reveal;
    if (reveal.requestGeneration != generation || !reveal.requestedId.s) return;
    if (!StrEq(reveal.itemId, reveal.requestedId)) {
        reveal.tint = {};
        SampleMotionState(cx, &reveal.tint, 0.f, MotionNew(0));
    }
    StrFree(reveal.itemId);
    StrFree(reveal.announcement);
    reveal.itemId = reveal.requestedId;
    reveal.announcement = reveal.pendingAnnouncement;
    reveal.requestedId = {};
    reveal.pendingAnnouncement = {};
    reveal.generation++;
    reveal.holdStarted = false;
    reveal.fading = false;
    self->page = reveal.pendingSelection.pageIx;
    self->group = reveal.pendingSelection.groupIx;
    self->deferredScrollGroup = -1;
    if (reveal.pendingClearQuery) InputSetValue(&self->search, Str{});
    SettingsRevealStartHold(self, cx);
    Notify(cx);
}

FocusHandle SettingsState::FocusHandleOf(App* app) {
    if (!searchable && selectedMenu >= 0 && selectedMenu < len(menuFocus)) {
        FocusHandle menu = menuFocus[selectedMenu];
        if (menu.IsValid()) return menu;
    }
    if (!search.focus.IsValid()) search.focus = FocusHandleNew(app);
    return search.focus;
}

void SettingsState::OnPageClick(SettingsState* self, Ctx* cx, const ClickEvent*,
                                int64_t page) {
    self->SetSelectedIndex({(int)page, -1}, cx);
}

void SettingsState::OnGroupClick(SettingsState* self, Ctx* cx,
                                 const ClickEvent*, int64_t packed) {
    self->SetSelectedIndex({(int)(packed / 64), (int)(packed % 64)}, cx);
}

void SettingsState::OnPageScroll(SettingsState* self, Ctx* cx,
                                 const ScrollEvent* ev) {
    self->scrollY = ev->offsetY;
    Notify(cx);
}

// What the page's scroll hangs on at paint: its state, and the element the
// group being scrolled to starts with.
struct SettingsRevealTarget {
    int page = -1;
    int group = -1;
    int item = -1;
    uint32_t generation = 0;
};

static SettingsRevealTarget SettingsResolveReveal(Settings* settings,
                                                  SettingsState* state,
                                                  Str query) {
    SettingsRevealTarget target;
    if (!state || !state->reveal.requestedId.s || !settings->cx->win)
        return target;
    auto& reveal = state->reveal;
    target.generation = reveal.requestGeneration;
    const SettingItem* found = nullptr;
    for (int p = 0; p < len(settings->pages); p++) {
        const SettingPage& page = settings->pages[p];
        for (int g = 0; g < len(page.groups); g++) {
            const SettingGroup& group = page.groups[g];
            for (int i = 0; i < len(group.items); i++) {
                const SettingItem& item = group.items[i];
                if (!item.itemId.s || !StrEq(item.itemId, reveal.requestedId))
                    continue;
                assert(!found && "Duplicate Settings item ID");
                if (found) continue;
                target.page = p;
                target.group = g;
                target.item = i;
                found = &item;
                reveal.pendingSelection = {p, group.title.s ? g : -1};
                reveal.pendingClearQuery = !SettingItemMatches(&item, query);
                Str title = item.title.s    ? item.title
                            : group.title.s ? group.title
                                            : page.title;
                if (!StrEq(reveal.pendingAnnouncement, title)) {
                    StrFree(reveal.pendingAnnouncement);
                    reveal.pendingAnnouncement = StrDup(title);
                }
            }
        }
    }
    auto commit = found ? &SettingsCommitReveal : &SettingsDropReveal;
    WindowPost(settings->cx->win,
               ListenTo(settings->state, commit, (int64_t)target.generation));
    return target;
}

// One visible group row, in the order the page lays them out. `groupIx` is
// the source index; `titled` is a group the sidebar can mark.
struct SettingsGroupRow {
    int groupIx = 0;
    uint8_t titled = 0;
    El* row = nullptr;
};

struct SettingsPageScroll {
    Entity<SettingsState> state = {};
    El* target = nullptr;
    El* revealedItem = nullptr;
    El* revealedGroup = nullptr;
    uint32_t revealGeneration = 0;
    float revealInset = 0;
    // A user scroll since the previous render. The group's place is only
    // known once the page has been laid out, which is this paint.
    bool userScrolled = false;
    int selectedGroup = -1;
    int nGroups = 0;
    SettingsGroupRow* groups = nullptr;
};

// page.rs group_at_scroll_top: the titled group at or above the viewport.
// At the end of the page the last groups cannot reach the top, so a group
// selected below the top stays marked, and the last titled group is marked
// otherwise. -1 marks the page itself.
static int GroupAtScrollTop(const SettingsGroupRow* groups, int n,
                            int selectedGroup, int topItemIx, bool atEnd) {
    int selectedPos = -1;
    if (selectedGroup >= 0) {
        for (int i = 0; i < n; i++) {
            if (groups[i].groupIx == selectedGroup) {
                selectedPos = i;
                break;
            }
        }
    }
    if (atEnd && selectedPos >= 0 && selectedPos > topItemIx) {
        return selectedGroup;
    }
    if (n <= 0) {
        return -1;
    }
    int topPos = atEnd ? n - 1 : topItemIx;
    if (topPos < 0) {
        return -1;
    }
    if (topPos >= n) {
        topPos = n - 1;
    }
    for (int i = topPos; i >= 0; i--) {
        if (groups[i].titled) {
            return groups[i].groupIx;
        }
    }
    return -1;
}

// The visible group's place in content coordinates: the scroll offset that
// puts its top at the top of the page. The last one that has reached the
// viewport is ListOffset::item_ix.
static int TopGroupItem(El* e, const SettingsGroupRow* groups, int n) {
    float scroll = e->scrollY;
    int topIx = 0;
    for (int i = 0; i < n; i++) {
        El* row = groups[i].row;
        if (!row) {
            continue;
        }
        float top = row->y - (e->y - e->scrollY) - e->style.pad.top;
        if (top <= scroll + 0.5f) {
            topIx = i;
        }
    }
    return topIx;
}

static void NotifyResolvedSelection(SettingsState*, Ctx* cx, const void*) {
    Notify(cx);
}

static void RefreshSettingsPage(SettingsState*, Ctx* cx, const void*) {
    AppInvalidate(cx->win);
}

// ListState::scroll_to(ListOffset { item_ix, offset_in_item: 0 }): the group
// at the top of the page, clamped at the end. Scrolling by the group's own
// laid-out position rather than a measured list is what keeps a page that was
// just switched to from resolving to the top. A user scroll then marks the
// titled group at that top; the sidebar has already been built this frame.
static void SettingsPageScrollPaint(PaintCtx* ctx, El* e, void* user) {
    auto* m = (SettingsPageScroll*)user;
    SettingsState* st = m ? m->state.Get(ctx->app) : nullptr;
    if (!st) {
        return;
    }
    bool refresh = false;
    bool groupChanged = false;
    if (m->revealedItem && m->revealedGroup && st->reveal.requestedId.s &&
        m->revealGeneration == st->reveal.requestGeneration) {
        float origin = e->y - e->scrollY;
        float groupTop = m->revealedGroup->y - origin;
        float itemTop = m->revealedItem->y - origin;
        float most = std::max(e->contentH - e->h, 0.f);
        float offset = ClampF(groupTop, 0.f, most);
        // Keep the group's header visible when the revealed row fits with
        // it. Otherwise bring the row up to one rem below the viewport.
        if (itemTop < offset || itemTop + m->revealedItem->h > offset + e->h) {
            offset =
                ClampF(std::max(groupTop, itemTop - m->revealInset), 0.f, most);
        }
        st->scrollY = offset;
        // The reveal commit already schedules the frame with this offset.
    }
    if (st->pendingScrollGroup >= 0 && m->target) {
        float top = m->target->y - (e->y - e->scrollY) - e->style.pad.top;
        float most = e->contentH - e->h;
        most = most > 0 ? most : 0;
        st->scrollY = top < 0 ? 0 : (top > most ? most : top);
        st->pendingScrollGroup = -1;
        refresh = true;
    }
    if (m->userScrolled && m->nGroups > 0 && m->groups) {
        float most = e->contentH - e->h;
        most = most > 0 ? most : 0;
        bool atEnd = e->scrollY >= most - 0.5f;
        int topIx = TopGroupItem(e, m->groups, m->nGroups);
        int group = GroupAtScrollTop(m->groups, m->nGroups, m->selectedGroup,
                                     topIx, atEnd);
        if (group != st->group) {
            st->group = group;
            groupChanged = true;
        }
    }
    if (!refresh && !groupChanged) {
        return;
    }
    // The frame clears its invalidations after paint. Rebuild the page with
    // the new scroll position after it has finished.
    if (ctx->window && ctx->window->inDrawFrame) {
        auto callback =
            groupChanged ? &NotifyResolvedSelection : &RefreshSettingsPage;
        WindowPost(ctx->window, ListenTo(m->state, callback));
    } else if (groupChanged) {
        NotifyEntity(ctx->app, m->state.id, ctx->window);
    } else {
        AppInvalidate(ctx->window);
    }
}

// settings.rs STACKED_LAYOUT_MAX_WIDTH: a page panel this narrow or
// narrower lays every item out stacked.
static const float kStackedLayoutMaxWidth = 480;

// What the page panel's prepaint needs: the state the width is kept in, the
// layout this frame was built with, and what the page was built from.
struct SettingsContainerQuery {
    Entity<SettingsState> state = {};
    Axis layout = Axis::Horizontal;
    // Null when there is no page to build.
    Settings* settings = nullptr;
    Ctx cx = {};
    int selected = -1;
    Str query = {};
    int scrollGroup = -1;
    SettingsRevealTarget reveal;
    // The field bindings before the page's: a page built again binds its
    // fields again, at the same indices.
    int fieldsLen = 0;
    bool userScrolled = false;
};

static void SettingsBuildPage(Ctx* cx, Settings* s, El* pane, int selected,
                              Str query, Axis pageLayout, int scrollGroup,
                              bool userScrolled,
                              const SettingsRevealTarget& reveal);

// container_query's size, once layout has given the panel one. A width on
// the other side of the line from the layout this frame used builds the page
// again with the other layout, inside the panel it already has.
static void SettingsContainerPrePaint(PaintCtx* ctx, El* e, void* user) {
    auto* q = (SettingsContainerQuery*)user;
    SettingsState* st = q ? q->state.Get(ctx->app) : nullptr;
    if (!st) {
        return;
    }
    // Not inside a measure, which uses the scratch cache this lays out in.
    if (LayoutInScratchPass()) {
        return;
    }
    st->containerWidth = e->w;
    Axis want =
        e->w <= kStackedLayoutMaxWidth ? Axis::Vertical : Axis::Horizontal;
    if (want == q->layout) {
        return;
    }
    q->layout = want;
    if (!q->settings) {
        return;
    }
    if (len(st->fields) > q->fieldsLen) {
        VecRemoveAtN(st->fields, q->fieldsLen, len(st->fields) - q->fieldsLen);
    }
    e->first = nullptr;
    e->last = nullptr;
    Ctx cx = q->cx;
    SettingsBuildPage(&cx, q->settings, e, q->selected, q->query, want,
                      q->scrollGroup, q->userScrolled, q->reveal);
    IdsCollectChildren(e);
    LayoutEl(ctx, e, e->x, e->y, e->w, e->h, e->laidFont, e->style.color);
}

// The one selected index, or -1. A setting dropdown is single-select, which
// is what Rust's `SettingField<SharedString>::dropdown` is.
static int DropdownIndex(const SearchableListState* st) {
    return st && len(st->selected) > 0 ? st->selected[0] : -1;
}

static SettingBinding* FieldAt(SettingsState* self, int64_t ix) {
    if (!self || ix < 0 || ix >= len(self->fields)) {
        return nullptr;
    }
    return &self->fields[(int)ix];
}

void SettingsState::OnFieldClick(SettingsState* self, Ctx* cx,
                                 const ClickEvent*, int64_t ix) {
    SettingBinding* f = FieldAt(self, ix);
    if (!f) {
        return;
    }
    if (f->kind == SettingFieldKind::Switch ||
        f->kind == SettingFieldKind::Checkbox) {
        if (f->boolValue) {
            *f->boolValue = !*f->boolValue;
        }
    } else if (f->kind == SettingFieldKind::Dropdown) {
        SelectToggleOpen(f->list.Get(cx), cx);
    }
    Notify(cx);
}

void SettingsState::OnDropdownPick(SettingsState* self, Ctx* cx,
                                   const ClickEvent*, int64_t packed) {
    SettingBinding* f = FieldAt(self, packed / kDropdownOptionsMax);
    if (!f || f->kind != SettingFieldKind::Dropdown) {
        return;
    }
    if (SearchableListState* st = f->list.Get(cx)) {
        SearchableListSelectOnly(st, (int)(packed % kDropdownOptionsMax));
    }
    Notify(cx);
}

void SettingsState::OnFieldReset(SettingsState* self, Ctx* cx,
                                 const ClickEvent*, int64_t ix) {
    SettingBinding* f = FieldAt(self, ix);
    if (!f) {
        return;
    }
    switch (f->kind) {
        case SettingFieldKind::Switch:
        case SettingFieldKind::Checkbox:
            if (f->boolValue) {
                *f->boolValue = f->defBool;
            }
            break;
        case SettingFieldKind::Input:
        case SettingFieldKind::NumberInput:
            if (f->input) {
                InputSetValue(f->input, f->defStr);
            }
            break;
        case SettingFieldKind::Dropdown:
            if (SearchableListState* st = f->list.Get(cx)) {
                SearchableListSelectOnly(st, f->defIndex);
            }
            break;
        default:
            break;
    }
    Notify(cx);
}

// SettingItem::reset: the on_reset an Element field or item gave, or the
// typed field's default_value. A field with neither is left as it is.
static void ResetBinding(SettingsState* self, Ctx* cx, const ClickEvent* ev,
                         int64_t ix) {
    SettingBinding* f = FieldAt(self, ix);
    if (!f) {
        return;
    }
    if (f->onReset.IsValid()) {
        ListenerCall(cx->app, cx->win, f->onReset, ev);
        Notify(cx);
        return;
    }
    if (f->hasDefault) {
        SettingsState::OnFieldReset(self, cx, ev, ix);
    }
}

void SettingsState::OnResetPage(SettingsState* self, Ctx* cx,
                                const ClickEvent* ev, int64_t) {
    if (!self) {
        return;
    }
    for (int i = 0; i < len(self->fields); i++) {
        ResetBinding(self, cx, ev, (int64_t)i);
    }
}

void SettingsState::OnSearchFocus(SettingsState* self, Ctx* cx,
                                  const ClickEvent*) {
    self->search.focused = true;
    Notify(cx);
}

void SettingsState::OnSearchEscape(SettingsState* self, Ctx* cx,
                                   const ActionEvent* ev) {
    if (!self || !ev) {
        return;
    }
    // clean_on_escape would also consume Escape once the box is empty, so a
    // hosting dialog would never close. Android's back arrives as Escape and
    // must not edit the field.
    if (len(InputValue(&self->search)) == 0 || !PlatCleanOnEscape()) {
        const_cast<ActionEvent*>(ev)->propagate = true;
        return;
    }
    InputClean(&self->search, cx->app, cx->win);
}

SettingSection* SettingSection::New(Ctx* cx, Str heading) {
    auto* section = ArenaNew<SettingSection>(cx->a);
    section->a = cx->a;
    section->heading = heading;
    return section;
}

SettingSection* SettingSection::Page(const SettingPage& page) {
    return Pages(&page, 1);
}

SettingSection* SettingSection::Pages(const SettingPage* values, int count) {
    if (values) pages.AppendMany(a, values, count);
    return this;
}

Settings* Settings::New(Ctx* cx, Str id, Entity<SettingsState> state) {
    Arena* a = cx->a;
    Settings* s = ArenaNew<Settings>(a);
    s->a = a;
    s->cx = cx;
    s->id = id;
    s->state = state;
    return s;
}

Settings* Settings::State(Entity<SettingsState> value) {
    state = value;
    return this;
}

Settings* Settings::Section(Str heading) {
    int start = len(pages);
    openSection = sections.Append(a, {start, start, heading})
                      ? &sections[len(sections) - 1]
                      : nullptr;
    return this;
}

Settings* Settings::EndSection() {
    openSection = nullptr;
    return this;
}

Settings* Settings::Section(const SettingSection& section) {
    Section(section.heading);
    for (const SettingPage& page : section.pages) {
        if (!pages.Append(a, page)) break;
    }
    if (openSection) openSection->end = len(pages);
    return EndSection();
}

Settings* Settings::Page(Str title, IconName icon, Str description) {
    SettingPage pg;
    pg.title = title;
    pg.icon = icon;
    pg.description = description;
    pages.Append(a, pg);
    if (openSection) openSection->end = len(pages);
    return this;
}

Settings* Settings::Group(Str title, Str description) {
    if (len(pages) == 0) {
        Page(StrL("Settings"));
    }
    SettingPage& p = pages[len(pages) - 1];
    SettingGroup g;
    g.title = title;
    g.description = description;
    p.groups.Append(a, g);
    return this;
}

Settings* Settings::GroupVariant(GroupBoxVariant variant) {
    if (len(pages) == 0) {
        return this;
    }
    SettingPage& p = pages[len(pages) - 1];
    if (len(p.groups) > 0) {
        p.groups[len(p.groups) - 1].variant = variant;
        p.groups[len(p.groups) - 1].hasVariant = true;
    }
    return this;
}

Settings* Settings::GroupFooter(El* footer) {
    if (len(pages) == 0) {
        return this;
    }
    SettingPage& p = pages[len(pages) - 1];
    if (len(p.groups) > 0) {
        p.groups[len(p.groups) - 1].footer = footer;
    }
    return this;
}

static SettingItem* LastItem(Settings* s);

Settings* Settings::Item(Str title, Str description, El* control) {
    if (len(pages) == 0) {
        Group({});
    }
    SettingPage& p = pages[len(pages) - 1];
    if (len(p.groups) == 0) {
        Group({});
    }
    SettingGroup& g = p.groups[len(p.groups) - 1];
    SettingItem it;
    it.title = title;
    it.description = description;
    it.control = control;
    g.items.Append(a, it);
    return this;
}

Settings* Settings::ElementItem(El* content) {
    Item({}, {}, content);
    SettingItem* it = LastItem(this);
    if (it) {
        it->isElement = true;
    }
    return this;
}

Settings* Settings::DescriptionEl(El* e) {
    SettingItem* it = LastItem(this);
    if (it) {
        it->descriptionEl = e;
    }
    return this;
}

Settings* Settings::FieldElement(SettingFieldElement element) {
    SettingItem* it = LastItem(this);
    if (it) {
        it->field = SettingFieldType::Element;
        it->fieldElement = element;
        it->control = nullptr;
    }
    return this;
}

// The item last added, which is what every modifier below reads.
static SettingItem* LastItem(Settings* s) {
    if (len(s->pages) == 0) {
        return nullptr;
    }
    SettingPage& p = s->pages[len(s->pages) - 1];
    if (len(p.groups) == 0) {
        return nullptr;
    }
    SettingGroup& g = p.groups[len(p.groups) - 1];
    return len(g.items) > 0 ? &g.items[len(g.items) - 1] : nullptr;
}

Settings* Settings::ItemId(Str value) {
    if (SettingItem* item = LastItem(this)) item->itemId = value;
    return this;
}

Settings* Settings::Keywords(Str a1, Str a2, Str a3) {
    SettingItem* it = LastItem(this);
    if (it) {
        it->keywords.Truncate(0);
        if (a1.s) {
            it->keywords.Append(a, a1);
        }
        if (a2.s) {
            it->keywords.Append(a, a2);
        }
        if (a3.s) {
            it->keywords.Append(a, a3);
        }
    }
    return this;
}

Settings* Settings::Keyword(Str keyword) {
    SettingItem* it = LastItem(this);
    if (it && keyword.s) {
        it->keywords.Append(a, keyword);
    }
    return this;
}

Settings* Settings::Disabled(bool v) {
    SettingItem* it = LastItem(this);
    if (it) {
        it->disabled = v;
    }
    return this;
}

Settings* Settings::Resettable(bool dirty, Listener onReset) {
    SettingItem* it = LastItem(this);
    if (it) {
        it->dirty = dirty;
        it->onReset = onReset;
    }
    return this;
}

Settings* Settings::Layout(Axis axis) {
    SettingItem* it = LastItem(this);
    if (it) {
        it->layout = axis;
    }
    return this;
}

Settings* Settings::SwitchField(bool* value, bool defValue, bool hasDefault) {
    SettingItem* it = LastItem(this);
    if (it) {
        it->field = SettingFieldKind::Switch;
        it->boolValue = value;
        it->defBool = defValue;
        it->hasDefault = hasDefault;
    }
    return this;
}

Settings* Settings::CheckboxField(bool* value, bool defValue, bool hasDefault) {
    SwitchField(value, defValue, hasDefault);
    SettingItem* it = LastItem(this);
    if (it) {
        it->field = SettingFieldKind::Checkbox;
    }
    return this;
}

Settings* Settings::InputField(Str value, Str defValue) {
    SettingItem* it = LastItem(this);
    if (it) {
        it->field = SettingFieldKind::Input;
        it->value = value;
        it->defStr = defValue;
        it->hasDefault = defValue.s != nullptr;
    }
    return this;
}

Settings* Settings::NumberField(Str value, NumberFieldOptions opts,
                                Str defValue) {
    InputField(value, defValue);
    SettingItem* it = LastItem(this);
    if (it) {
        it->field = SettingFieldKind::NumberInput;
        it->num = opts;
    }
    return this;
}

Settings* Settings::DropdownField(Entity<SearchableListState> list,
                                  const SearchableItem* items, int nItems,
                                  int defIndex) {
    SettingItem* it = LastItem(this);
    if (it) {
        it->field = SettingFieldKind::Dropdown;
        it->list = list;
        it->items = items;
        it->nItems = nItems;
        it->defIndex = defIndex;
        it->hasDefault = defIndex >= 0;
    }
    return this;
}

Settings* Settings::PageResettable(bool v) {
    if (len(pages) > 0) {
        pages[len(pages) - 1].resettable = v;
    }
    return this;
}

Settings* Settings::PageDefaultOpen(bool v) {
    if (len(pages) > 0) {
        pages[len(pages) - 1].defaultOpen = v;
    }
    return this;
}

Settings* Settings::PageTitleSuffix(El* e) {
    if (len(pages) > 0) {
        pages[len(pages) - 1].titleSuffix = e;
    }
    return this;
}

Settings* Settings::FieldWidth(float v) {
    SettingItem* it = LastItem(this);
    if (it) {
        it->fieldW = v;
    }
    return this;
}

Settings* Settings::Searchable(bool v) {
    searchable = v;
    return this;
}

Settings* Settings::SidebarWidth(float v) {
    sidebarWidth = v;
    return this;
}

Settings* Settings::SidebarSizeRange(float minWidth, float maxWidth) {
    sidebarMinWidth = minWidth;
    sidebarMaxWidth = maxWidth;
    return this;
}

Settings* Settings::WithSize(UiSize value) {
    size = value;
    return this;
}

Settings* Settings::DefaultSelectedIndex(SelectIndex value) {
    defaultSelectedIndex = value;
    return this;
}

Settings* Settings::H(float v) {
    h = v;
    return this;
}
Settings* Settings::WithGroupVariant(GroupBoxVariant v) {
    groupVariant = v;
    return this;
}

Settings* Settings::Bordered(bool v) {
    groupVariant = v ? GroupBoxVariant::Outline : GroupBoxVariant::Normal;
    return this;
}

// The control a typed field renders as, and the two answers that come with
// it: whether the value has left its default, and the index the field's
// listeners bind. Rust's field renders itself out of the getter and the
// setter; here the getter is the pointer the caller handed over.
struct FieldEl {
    El* el = nullptr;
    bool dirty = false;
    bool resettable = false;
    Listener onReset = {};
};

// The Switch or Checkbox a boolean setting renders as. Neither has visible
// text of its own: the setting title is the name a screen reader announces.
template <typename B>
static El* SettingToggleEl(B* b, const SettingItem& it,
                           const RenderOptions& options, Listener click) {
    return b->AccessibilityLabel(it.title)
        ->Checked(it.boolValue && *it.boolValue)
        ->Disabled(options.disabled)
        ->OnClick(click)
        ->WithSize(options.size)
        ->IntoEl();
}

static FieldEl RenderField(Ctx* cx, Settings* s, const SettingItem& it, Str id,
                           bool pageResettable, const RenderOptions& options) {
    FieldEl out;
    SettingsState* st = s->state.Get(cx);
    if (it.field == SettingFieldKind::Element || !st) {
        out.el = it.fieldElement.IsValid()
                     ? it.fieldElement.Render(&options, cx)
                     : it.control;
        out.dirty = it.dirty;
        out.resettable = it.onReset.IsValid() && pageResettable;
        out.onReset = it.onReset;
        // An Element field resets only through its on_reset, which Reset
        // All finds by the binding like any other field's.
        if (st && it.onReset.IsValid()) {
            SettingBinding b;
            b.kind = SettingFieldKind::Element;
            b.onReset = it.onReset;
            VecAppend(st->fields, b);
        }
        return out;
    }

    // The binding the listeners find this field again by, appended in the
    // order the fields paint.
    // The row's own field, keyed where the row is. Nothing outside asks for
    // it, so nothing outside holds it.
    InputState* input = nullptr;
    if (it.field == SettingFieldKind::Input ||
        it.field == SettingFieldKind::NumberInput) {
        Entity<SettingFieldInput> fe = ElementStateEntity<SettingFieldInput>(
            cx, StrL("field"), StrL("gpui::SettingFieldInput"));
        if (SettingFieldInput* f = fe.Get(cx)) {
            if (!f->seeded) {
                f->seeded = true;
                if (it.value.s) {
                    InputSetValue(&f->input, it.value);
                }
            }
            input = &f->input;
        }
    }

    SettingBinding b;
    b.kind = it.field;
    b.boolValue = it.boolValue;
    b.defBool = it.defBool;
    b.input = input;
    b.defStr = it.defStr;
    b.num = it.num;
    b.list = it.list;
    b.defIndex = it.defIndex;
    b.hasDefault = it.hasDefault;
    // SettingField::on_reset wins over default_value, as reset_handler does.
    b.onReset = it.onReset;
    int64_t ix = (int64_t)len(st->fields);
    VecAppend(st->fields, b);

    Listener click = ListenTo(s->state, &SettingsState::OnFieldClick, ix);
    // layout(Axis): a field beside the text is w_32 (number.rs) or w_64
    // (string.rs); one under it fills.
    float w = it.fieldW > 0 ? it.fieldW
              : options.layout == Axis::Horizontal
                  ? Rems(cx, it.field == SettingFieldKind::Input ? 16.f : 8.f)
                  : kFill;
    switch (it.field) {
        case SettingFieldKind::Switch:
            out.el = SettingToggleEl(Switch::New(cx, id), it, options, click);
            out.dirty = it.boolValue && *it.boolValue != it.defBool;
            break;
        case SettingFieldKind::Checkbox:
            out.el = SettingToggleEl(Checkbox::New(cx, id), it, options, click);
            out.dirty = it.boolValue && *it.boolValue != it.defBool;
            break;
        case SettingFieldKind::Input:
            // The field shows the value, not the setting's title. The title
            // is the name a screen reader announces.
            out.el = Input::New(cx, id, input)
                         ->W(w)
                         ->AriaLabel(it.title)
                         ->Disabled(options.disabled)
                         ->WithSize(options.size)
                         ->IntoEl();
            out.dirty = input && !base::StrEq(InputValue(input), it.defStr);
            break;
        case SettingFieldKind::NumberInput:
            // The number engine owns stepping and range policy. In
            // particular, it keeps out-of-range intermediate text while the
            // user types and clamps only on blur.
            out.el = NumberInput::New(cx, id, input)
                         ->W(w)
                         ->AccessibilityLabel(it.title)
                         ->Disabled(options.disabled)
                         ->WithSize(options.size)
                         ->Step(it.num.step)
                         ->Min(it.num.min)
                         ->Max(it.num.max)
                         ->IntoEl();
            out.dirty = input && !base::StrEq(InputValue(input), it.defStr);
            break;
        case SettingFieldKind::Dropdown: {
            // fields/dropdown.rs: an outline Button with a caret, labelled
            // with the current option, full width when stacked, and a
            // dropdown menu anchored TopRight whose rows tick the current
            // option and choose one on click.
            int current = DropdownIndex(it.list.Get(cx));
            Str label = current >= 0 && current < it.nItems
                            ? it.items[current].title
                            : Str{};
            // The button shows only the selected option, so its name puts
            // the setting's title in front of that option.
            Str title = it.title.s ? it.title : StrL("");
            Str option = label.s ? label : StrL("");
            Str name = StrDup(cx->a, fmt("%s: %s", title, option));
            Button* btn = Button::New(cx, StrL("btn"))
                              ->Label(label)
                              ->AccessibilityLabel(name)
                              ->DropdownCaret(true)
                              ->Outline()
                              ->Disabled(options.disabled)
                              ->WithSize(options.size);
            El* trigger = btn->IntoEl();
            if (it.fieldW > 0) {
                trigger->W(it.fieldW);
            } else if (options.layout == Axis::Vertical) {
                trigger->W(kFill);
            }
            PopupMenu* menu = PopupMenu::New(cx, StrL("menu"));
            for (int k = 0; k < it.nItems; k++) {
                menu->MenuWithCheck(it.items[k].title, k == current)
                    ->OnClick(ListenTo(s->state, &SettingsState::OnDropdownPick,
                                       ix * kDropdownOptionsMax + k));
            }
            out.el = DropdownMenu::New(cx, StrL("dropdown"))
                         ->Trigger(trigger)
                         ->Menu(menu)
                         ->AnchorRight(true)
                         ->IntoEl();
            if (options.layout == Axis::Vertical) {
                out.el->W(kFill);
            }
            out.dirty = DropdownIndex(it.list.Get(cx)) != it.defIndex;
            break;
        }
        default:
            break;
    }
    // default_value: naming one is what puts the reset button behind the item.
    out.resettable = it.hasDefault && pageResettable;
    out.onReset = ListenTo(s->state, &SettingsState::OnFieldReset, ix);
    if (it.onReset.IsValid()) {
        // An explicit Resettable() still wins, the way Rust's reset_handler
        // overrides the typed default.
        out.resettable = pageResettable;
        out.dirty = it.dirty;
        out.onReset = it.onReset;
    }
    return out;
}

// One row: the title and description on the left, the field on the right —
// or under it, when the item asked for a vertical layout.
static El* RenderItem(Ctx* cx, Settings* s, const SettingItem& it, Str id,
                      int pageIx, int groupIx, int itemIx, Axis pageLayout,
                      bool pageResettable, bool* anyDirty) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    // The row is what names the item, so the control on it and the reset
    // button beside it are named by their place on the row rather than by the
    // item's id spelled into each.
    IdScope scope(cx, id);
    // item.rs: `div().w_full()` with `gap_3`, `justify_between().items_start()`
    // when it is horizontal — and no padding and no rule of its own. The
    // padding is the GroupBox's `p_4` and the space between two items is its
    // `gap_4`; the port gave every item a box of its own and drew a line
    // between them, which is a table where Rust has a stack.
    // A stacked page (the container query's Vertical) stacks every item;
    // otherwise the item's own layout stands.
    Axis layout = pageLayout == Axis::Vertical ? Axis::Vertical : it.layout;
    El* line = Div(a)->Id(id)->W(kFill)->Gap(Rems(cx, 0.75f));
    SettingsState* state = s->state.Get(cx);
    if (s->revealOpacity > 0 && state && it.itemId.s &&
        StrEq(state->reveal.itemId, it.itemId)) {
        // Half the gap between setting items, on each side of its content.
        float inset = -Rems(cx, 0.5f);
        line->Child(Div(a)
                        ->Absolute()
                        ->Left(inset)
                        ->Right(inset)
                        ->Top(inset)
                        ->Bottom(inset)
                        ->Radius(th.radius)
                        ->Bg(RgbaOpacity(th.selection, s->revealOpacity)));
    }
    RenderOptions options = RenderOptions::New()
                                .WithPageIx(pageIx)
                                .WithGroupIx(groupIx)
                                .WithItemIx(itemIx)
                                .WithSize(s->size)
                                .WithGroupVariant(s->groupVariant)
                                .WithLayout(layout)
                                .WithDisabled(it.disabled);
    // SettingItem::Element: `div().w_full()` around whatever the caller
    // rendered, which takes the row whole.
    if (it.isElement) {
        if (it.disabled) {
            line->Opacity(kDisabledOpacity);
        }
        FieldEl f =
            RenderField(cx, s, it, StrL("field"), pageResettable, options);
        if (f.dirty && f.resettable && f.onReset.IsValid()) {
            *anyDirty = true;
        }
        if (f.el) {
            line->Child(f.el);
        }
        return line;
    }
    if (layout == Axis::Horizontal) {
        line->FlexRowDir(cx->app)->ItemsCenter()->JustifyBetween();
    } else {
        line->FlexCol();
    }
    // The label column: flex_1().max_w_3_5() beside the field, w_full over
    // it; Label::new(title).text_sm(), and the description text_sm muted.
    El* text = Div(a)->FlexCol();
    if (layout == Axis::Horizontal) {
        text->Flex1()->MaxWFrac(0.6f);
    } else {
        text->W(kFill);
    }
    if (it.disabled) {
        text->Opacity(kDisabledOpacity);
    }
    text->Child(TextEl(a, it.title)->Font(14)->Fg(th.foreground)->Wrap());
    // `div().size_full().text_sm().text_color(muted_foreground)` around the
    // description, which may be an element (a markdown TextView).
    if (it.descriptionEl) {
        text->Child(Div(a)
                        ->W(kFill)
                        ->Font(14)
                        ->Fg(th.mutedFg)
                        ->Child(it.descriptionEl));
    } else if (it.description.s) {
        text->Child(
            TextEl(a, it.description)->Font(14)->Fg(th.mutedFg)->Wrap());
    }
    line->Child(text);
    // `div().id("field")`: a plain block, so a field stacked under its
    // label is as wide as the item. Rust puts no reset button beside a
    // changed field; the page header's Reset All is the only one.
    El* right = Div(a);
    // A field of the kit draws its own disabled look, which fading the row
    // would fade again. An element field cannot see the setting's state.
    if (it.disabled && it.field == SettingFieldKind::Element) {
        right->Opacity(kDisabledOpacity);
    }
    FieldEl f = RenderField(cx, s, it, StrL("field"), pageResettable, options);
    if (f.dirty && f.resettable && f.onReset.IsValid()) {
        *anyDirty = true;
    }
    if (f.el) {
        right->Child(f.el);
    }
    line->Child(right);
    return line;
}

// The selected page, built into `pane` with the layout the container query
// chose. Built again at prepaint, inside the same pane, when the width
// layout gave the panel puts it on the other side of the line.
static void SettingsBuildPage(Ctx* cx, Settings* s, El* pane, int selected,
                              Str query, Axis pageLayout, int scrollGroup,
                              bool userScrolled,
                              const SettingsRevealTarget& reveal) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    Entity<SettingsState> state = s->state;
    SettingsState* st = state.Get(cx);
    GroupBoxVariant groupVariant = s->groupVariant;
    const SettingPage& p = s->pages[selected];
    // The body first: whether the page offers Reset All is whether
    // anything on it came out dirty, which only the fields know.
    bool anyDirty = false;
    SettingsPageScroll* scroll = ArenaNew<SettingsPageScroll>(a);
    scroll->state = state;
    scroll->userScrolled = userScrolled;
    scroll->revealGeneration = reveal.generation;
    scroll->revealInset = Rems(cx, 1.f);
    scroll->selectedGroup = st ? st->group : -1;
    int nGroups = len(p.groups);
    if (nGroups > 0) {
        scroll->groups = (SettingsGroupRow*)Alloc(
            a, nGroups * (int)sizeof(SettingsGroupRow));
    }
    // `div().flex_1().w_full()` around the list. The page's px_4 lives on
    // each row, inside the clip, so a focus ring can pass the group's edge
    // without leaving the viewport.
    El* body =
        Div(a)
            ->Id(StrL("page-body"))
            ->FlexCol()
            ->W(kFill)
            ->Flex1()
            ->MinH(0)
            ->ClipY()
            ->ScrollY(st ? st->scrollY : 0)
            ->ScrollId((int)IdFoldName(cx->path, fmt("page-%d", selected)))
            ->OnScroll(ListenTo(state, &SettingsState::OnPageScroll));
    int g = -1;
    for (const SettingGroup& grp : p.groups) {
        g++;
        if (!SettingGroupMatches(&grp, query)) {
            continue;
        }
        // group.rs renders a GroupBox; `self.variant.unwrap_or(options.
        // group_variant())`: a group's own variant wins over the
        // settings-level one.
        GroupBoxVariant variant = grp.hasVariant ? grp.variant : groupVariant;
        bool padded = variant != GroupBoxVariant::Normal;
        // The GroupBox root: v_flex w_full, gap_3 around a padded surface
        // and gap_4 around a plain one; the page gives each group `py_4`
        // and the group's own style refines it last.
        El* box = Div(a)
                      ->FlexCol()
                      ->W(kFill)
                      ->Gap(Rems(cx, padded ? 0.75f : 1.f))
                      ->PadY(Rems(cx, 1.f));
        if (grp.title.s) {
            // The title slot: muted, line_height 1.25, holding
            // `v_flex().gap_1()` of the title and a text_sm description.
            El* title = Div(a)
                            ->FlexCol()
                            ->Gap(Rems(cx, 0.25f))
                            ->Fg(th.mutedFg)
                            ->LineHeight(1.25f);
            title->Child(TextEl(a, grp.title)->Wrap());
            if (grp.description.s) {
                title->Child(TextEl(a, grp.description)
                                 ->Font(14)
                                 ->Fg(th.mutedFg)
                                 ->Wrap());
            }
            box->Child(title);
        }
        // The surface: gap_4, rounded, p_4 and a border (Outline) or a
        // fill (Fill), in group_box_foreground.
        El* card = Div(a)
                       ->FlexCol()
                       ->W(kFill)
                       ->Gap(Rems(cx, 1.f))
                       ->Radius(th.radius)
                       ->Fg(th.groupBoxFg);
        if (variant == GroupBoxVariant::Outline) {
            card->Pad(Rems(cx, 1.f))->Border(1, th.border);
        } else if (variant == GroupBoxVariant::Fill) {
            card->Pad(Rems(cx, 1.f))->Bg(th.groupBox);
        }
        int itemIx = -1;
        for (const SettingItem& it : grp.items) {
            itemIx++;
            if (!SettingItemMatches(&it, query)) {
                continue;
            }
            Str key = it.itemId.s
                          ? StrDup(a, fmt("item:%s", it.itemId))
                          : StrDup(a, fmt("%d-%d-%d", selected, g, itemIx));
            El* item = RenderItem(cx, s, it, key, selected, g, itemIx,
                                  pageLayout, p.resettable, &anyDirty);
            if (selected == reveal.page && g == reveal.group &&
                itemIx == reveal.item) {
                scroll->revealedItem = item;
            }
            card->Child(item);
        }
        // The surface and the footer share a `v_flex().gap_2()`, so the
        // footer's 8 px is its own and not the root's gap.
        El* slot =
            Div(a)->FlexCol()->W(kFill)->Gap(Rems(cx, 0.5f))->Child(card);
        if (grp.footer) {
            slot->Child(Div(a)->Font(14)->Fg(th.mutedFg)->Child(grp.footer));
        }
        box->Child(slot);
        grp.refiner.Apply(box);
        // page.rs wraps the group in `div().w_full().px_4()` so the inset is
        // inside the list's clip instead of outside it.
        El* row = Div(a)->W(kFill)->PadX(Rems(cx, 1.f))->Child(box);
        if (g == scrollGroup) {
            scroll->target = row;
        }
        if (selected == reveal.page && g == reveal.group) {
            scroll->revealedGroup = row;
        }
        if (scroll->groups && scroll->nGroups < nGroups) {
            SettingsGroupRow* mark = &scroll->groups[scroll->nGroups];
            mark->groupIx = g;
            mark->titled = grp.title.s ? 1 : 0;
            mark->row = row;
            scroll->nGroups++;
        }
        body->Child(row);
    }

    // page.rs: the header is `v_flex().p_4().gap_3().border_b_1()`, and
    // the title sits in an `h_flex().gap_1()` with whatever `title_suffix`
    // the caller gave beside it.
    El* head = Div(a)
                   ->FlexCol()
                   ->W(kFill)
                   ->Pad(Rems(cx, 1.f))
                   ->Gap(Rems(cx, 0.75f))
                   ->BorderB(1, th.border);
    El* titleRow =
        Div(a)->FlexRowDir(cx->app)->W(kFill)->ItemsCenter()->JustifyBetween();
    El* titleCell =
        Div(a)->FlexRowDir(cx->app)->ItemsCenter()->Gap(Rems(cx, 0.25f));
    // page.rs puts the title in the header with no styling of its own,
    // so it is the page's own text and not a heading.
    titleCell->Child(TextEl(a, p.title)->Fg(th.foreground));
    if (p.titleSuffix) {
        titleCell->Child(p.titleSuffix);
    } else if (p.titleSuffixFn) {
        if (El* suffix = p.titleSuffixFn(p.titleSuffixUser, cx))
            titleCell->Child(suffix);
    }
    titleRow->Child(titleCell);
    // reset_all: the page's own button, there once anything on it has
    // left its default.
    if (anyDirty) {
        titleRow->Child(
            Button::New(cx, StrL("reset-all"))
                ->Icon(IconName::Undo2)
                ->Tooltip(Tr("Settings.Reset All"))
                ->Ghost()
                ->WithSize(UiSize::Small)
                ->OnClick(ListenTo(state, &SettingsState::OnResetPage, 0))
                ->IntoEl());
    }
    head->Child(titleRow);
    if (p.description.s) {
        head->Child(TextEl(a, p.description)->Font(14)->Fg(th.mutedFg)->Wrap());
    }
    // A request whose group did not build a row this frame (filtered out by
    // the query, or an index from another page) is dropped rather than left
    // for a later frame's row to answer.
    if (st) {
        st->pendingScrollGroup = scroll->target ? scrollGroup : -1;
    }
    body->customPaint = &SettingsPageScrollPaint;
    body->customUser = scroll;
    Entity<ScrollBounceMetrics> met =
        ScrollBounceMetricsEntity(cx, StrL("settings-page-bounce"), true);
    ScrollBounceMetrics* m = met.Get(cx);
    if (m) {
        m->offset = st ? st->scrollY : 0;
        body = ScrollBounce::New(cx, StrL("settings-page-bounce"),
                                 PositiveScrollHandle(&m->slot), body)
                   ->Measure(&m->slot)
                   ->OnScroll(ListenTo(state, &SettingsState::OnPageScroll))
                   ->IntoEl();
        // The page body was the flex child. The bounce takes that place
        // and the body fills it, so the groups still scroll inside.
        body->FlexCol()->W(kFill)->Flex1()->MinH(0);
    }
    pane->Child(head);
    pane->Child(body);
}

// settings.rs render_no_results: the content area when the filter matches
// nothing. The debug id is what the search test looks up.
static El* SettingsNoResults(Ctx* cx) {
    Arena* a = cx->a;
    return Div(a)
        ->Id(StrL("settings-no-results"))
        ->SizeFull()
        ->Child(
            Empty::New(cx)
                ->Header(
                    EmptyHeader::New(cx)
                        ->Media(EmptyMedia::New(cx)
                                    ->WithVariant(EmptyMediaVariant::Icon)
                                    ->Child(IconEl(a, IconName::Search)))
                        ->Title(EmptyTitle::New(cx)->Child(
                            TextEl(a, Tr("Settings.no_results"))))
                        ->Description(EmptyDescription::New(cx)->Child(
                            TextEl(a, Tr("Settings.no_results_description")))))
                ->IntoEl());
}

ArenaVec<SettingsSidebarPage> Settings::SidebarPages(Str query) const {
    ArenaVec<SettingsSidebarPage> visible;
    auto section = sections.begin();
    auto end = sections.end();
    int sectionIx = 0;
    int pageIx = 0;
    for (const SettingPage& page : pages) {
        while (section != end && section->end <= pageIx) {
            ++section;
            ++sectionIx;
        }
        int groups = MatchingGroupCount(page, query);
        if (groups > 0) {
            int heading =
                section != end && section->start <= pageIx ? sectionIx : -1;
            visible.Append(a, {pageIx, heading, groups});
        }
        ++pageIx;
    }
    return visible;
}

El* Settings::IntoEl() {
    bool ownsState = !state.IsValid();
    if (ownsState) {
        state = ElementStateEntity<SettingsState>(cx, id,
                                                  StrL("gpui::SettingsState"));
    }
    SettingsState* st = state.Get(cx);
    if (st) {
        if (!st->self.IsValid()) {
            BindSettingsQuery(st, state);
        }
        // The placeholder is localized when the state is created. Rebuilding
        // the state would lose the selected page, so follow a locale change
        // here. Write only when it changed: set_placeholder notifies.
        Str placeholder = Tr("Settings.search_placeholder");
        if (!StrEq(st->search.placeholder, placeholder)) {
            InputSetPlaceholder(&st->search, placeholder);
        }
    }
    Str query = st ? st->Query() : Str{};
    SettingsRevealTarget reveal = SettingsResolveReveal(this, st, query);
    bool revealing = reveal.page >= 0;
    if (revealing && st->reveal.pendingClearQuery) query = {};
    SelectIndex shown = revealing ? st->reveal.pendingSelection : SelectIndex{};
    // The bindings are this frame's, in the order the fields paint. The
    // listeners hung off the last frame's are still resolving against it
    // until this one has painted, which is the same table with the same
    // contents unless the tree itself changed.
    if (st) {
        if (!st->selectionInitialized) {
            st->selectionInitialized = true;
            if (ownsState) {
                st->page = defaultSelectedIndex.pageIx;
                st->group = defaultSelectedIndex.groupIx;
            }
        }
        SelectIndex previous = st->SelectedIndex();
        SelectIndex selected =
            SettingsResolveSelectedIndex(pages, query, previous);
        if (!revealing && selected != previous) {
            st->page = selected.pageIx;
            st->group = selected.groupIx;
            st->deferredScrollGroup = -1;
            // A host may have read the preceding selection earlier in this
            // frame. Notify it after drawing so it can render the new page.
            if (cx->win && cx->win->inDrawFrame) {
                WindowPost(cx->win, ListenTo(state, &NotifyResolvedSelection));
            }
        }
        if (!revealing) shown = selected;
        VecClear(st->fields);
        if (!revealing) SettingsRevealStartHold(st, cx);
        if (st->reveal.itemId.s &&
            (!revealing || StrEq(st->reveal.itemId, st->reveal.requestedId))) {
            const auto& timing = ThemeNow(cx->app).motion;
            bool fading = revealing || st->reveal.fading;
            Motion policy =
                MotionNew(fading ? timing.durationSlowMs
                                 : timing.durationNormalMs)
                    .Ease(fading ? timing.easingExit : timing.easingEnter)
                    .WithReducedMotion(ReducedMotion::Continue);
            revealOpacity = SampleMotionState(cx, &st->reveal.tint,
                                              fading ? 0.f : 1.f, policy)
                                .value;
        }
    }

    // The whole settings pane is one widget, so its name is what scopes the
    // search field, the page rows, the group rows and every item under them —
    // and the states the fields keep, which is what the id stack is for.
    IdScope scope(cx, id);
    // Rust's sidebar panel starts at sidebar_width, but the page panel beside
    // it is size_full with no size of its own: from the second frame both
    // shrink to fit, the sidebar's new width is fed back as its flex_basis,
    // and it settles at the bottom of its size range. The panel opens at that
    // width here, which is what gpui-kit shows; a drag still resizes it.
    float sideWidth = sidebarMinWidth;

    // render_sidebar: a Sidebar the width of its panel, borderless and not
    // collapsible, with the search field as its header and a SidebarMenu
    // for each run of matching pages under the same heading.
    Sidebar* sidebar = Sidebar::New(cx, StrL("settings-sidebar"))
                           ->Collapsible(false)
                           ->Collapsed(false);
    if (st && searchable) {
        El* search =
            Input::New(cx, StrL("search"), &st->search)
                ->Prefix(IconEl(a, IconName::Search))
                ->Cleanable(true)
                ->OnFocus(ListenTo(state, &SettingsState::OnSearchFocus))
                ->IntoEl();
        // The input passes on an Escape it has no use for. Clear a non-empty
        // query with it; otherwise let it reach an enclosing dialog.
        sidebar->Header(
            Div(a)
                ->W(kFill)
                ->OnAction(input::Escape(),
                           ListenTo(state, &SettingsState::OnSearchEscape))
                ->Child(search));
        if (st->search.focused) {
            cx->win->input = &st->search;
        }
    }
    // One menu per run of pages. The state keeps those handles so it can
    // focus the menu that holds the page on display when there is no search
    // field. The handles stay when the search field is shown; focus still
    // goes to the field.
    ArenaVec<SettingsSidebarPage> sidebarPages = SidebarPages(query);
    if (st) {
        st->searchable = searchable;
        int menus = 0;
        int last = -2;
        int menuOfPage = 0;
        bool foundPage = false;
        for (SettingsSidebarPage entry : sidebarPages) {
            if (entry.sectionIx != last) {
                last = entry.sectionIx;
                menus++;
            }
            if (!foundPage && entry.pageIx == shown.pageIx) {
                menuOfPage = menus - 1;
                foundPage = true;
            }
        }
        st->selectedMenu = menuOfPage;
        while (len(st->menuFocus) < menus) {
            VecAppend(st->menuFocus, FocusHandleNew(cx->app));
        }
    }
    SidebarMenu* menu = nullptr;
    int lastSection = -2;
    int menuIx = -1;
    int selected = shown.pageIx;
    int selectedGroup = shown.groupIx;
    bool unfold = false;
    if (st) {
        unfold = st->sidebarPage < 0 ? selectedGroup >= 0
                                     : st->sidebarPage != selected;
        st->sidebarPage = selected;
    }
    for (SettingsSidebarPage entry : sidebarPages) {
        if (entry.sectionIx != lastSection) {
            lastSection = entry.sectionIx;
            menuIx++;
            menu = SidebarMenu::New(cx);
            if (st && menuIx >= 0 && menuIx < len(st->menuFocus)) {
                menu->TrackFocus(st->menuFocus[menuIx]);
            }
            if (lastSection < 0) {
                sidebar->Child(menu);
            } else {
                sidebar
                    ->Child(SidebarGroup::New(cx, sections[lastSection].heading)
                                ->Child(menu));
            }
        }
        int i = entry.pageIx;
        int visibleGroups = entry.visibleGroups;
        const SettingPage& p = pages[i];
        // The page row is active when no group is selected, or when the page
        // has only one visible group — the group cannot be a separate row.
        bool pageShown = i == selected;
        bool pageActive = pageShown && (st == nullptr || selectedGroup < 0 ||
                                        visibleGroups == 1);
        SidebarMenuItem* item =
            SidebarMenuItem::New(cx, p.title)
                ->ClickToOpen(!pageShown)
                ->ClickToToggle(pageShown)
                ->DefaultOpen(p.defaultOpen)
                ->Active(pageActive)
                ->OnClick(
                    ListenTo(state, &SettingsState::OnPageClick, (int64_t)i));
        item->openRequest = unfold && pageShown;
        if (p.icon != IconName::None) {
            item->Icon(p.icon);
        }
        // Each titled group is a row under its page, and jumps to that part
        // of it. Clicks bind the original group index, not the visible
        // position.
        if (visibleGroups > 1) {
            int g = -1;
            for (const SettingGroup& group : p.groups) {
                g++;
                if (!SettingGroupMatches(&group, query) || !group.title.s) {
                    continue;
                }
                item->Child(
                    SidebarMenuItem::New(cx, group.title)
                        ->Active(i == selected && selectedGroup == g)
                        ->OnClick(ListenTo(state, &SettingsState::OnGroupClick,
                                           (int64_t)i * 64 + (int64_t)g)));
            }
        }
        menu->Child(item);
    }
    // `.w(relative(1.)).border_0()`: the panel is what sizes it.
    El* side = sidebar->IntoEl()->W(kFill);
    side->style.border = 0;
    side->style.borderT = side->style.borderR = 0;
    side->style.borderB = side->style.borderL = 0;

    // The page: its header, then each group as a GroupBox. An empty filter
    // keeps the selection but does not render a stale page.
    El* pane = Div(a)->FlexCol()->SizeFull()->ClipY();
    // container_query: the page is laid out stacked when the panel it is in
    // is at most STACKED_LAYOUT_MAX_WIDTH wide. GPUI builds the page after
    // the panel has its size. This builds it with the width the panel had
    // last frame, and the panel's prepaint builds it again, in the same
    // frame, when layout put the width on the other side of the line.
    Axis pageLayout = Axis::Horizontal;
    if (st && st->containerWidth >= 0 &&
        st->containerWidth <= kStackedLayoutMaxWidth) {
        pageLayout = Axis::Vertical;
    }
    SettingsContainerQuery* query_ = ArenaNew<SettingsContainerQuery>(a);
    query_->state = state;
    query_->layout = pageLayout;
    pane->prePaint = &SettingsContainerPrePaint;
    pane->customUser = query_;
    if (selected >= 0 && selected < len(pages) &&
        PageHasMatchingGroup(pages[selected], query)) {
        // The page's list state is its own and starts over whenever the page
        // or the groups the query leaves on it change; the group to scroll
        // to is the one a click deferred, or on such a change the selected
        // one. The first frame only adopts the state: Rust's keyed PageState
        // is created already holding this query and these groups, so that
        // frame is not a programmatic scroll.
        int scrollGroup = -1;
        bool userScrolled = false;
        if (st) {
            uint32_t queryKey = IdFoldName(0, query);
            bool hadList = st->listPage >= 0;
            bool changed = hadList && (st->listPage != selected ||
                                       st->listQuery != queryKey);
            if (!hadList || changed) {
                st->listPage = selected;
                st->listQuery = queryKey;
                if (changed) {
                    st->scrollY = 0;
                }
            }
            // Adopting the list still scrolls to a selected group, which is
            // the first frame this tree has a place to jump to. That jump
            // is programmatic; an untitled selection jumps nowhere.
            if (!revealing) {
                scrollGroup = st->deferredScrollGroup >= 0
                                  ? st->deferredScrollGroup
                                  : ((changed || !hadList) ? st->group : -1);
                st->deferredScrollGroup = -1;
            }
            // changed, or a scroll-to-group: the page moved itself. The
            // offset recorded below is the one before that scroll's paint
            // clamps it; scrolledProgrammatically keeps the next frame from
            // reading the clamp as the user.
            bool programmatic = changed || scrollGroup >= 0 || revealing;
            userScrolled = !programmatic && !st->scrolledProgrammatically &&
                           st->scrollFollowValid &&
                           st->scrollFollowY != st->scrollY;
            st->scrolledProgrammatically = programmatic;
            st->scrollFollowY = st->scrollY;
            st->scrollFollowValid = true;
        }
        query_->settings = this;
        query_->cx = *cx;
        query_->selected = selected;
        query_->query = query;
        query_->scrollGroup = scrollGroup;
        query_->reveal = reveal;
        query_->fieldsLen = st ? len(st->fields) : 0;
        query_->userScrolled = userScrolled;
        SettingsBuildPage(cx, this, pane, selected, query, pageLayout,
                          scrollGroup, userScrolled, reveal);
    } else {
        // No visible page: an empty state, not a blank pane. Clearing the
        // query renders the page the selection still names. A selected page
        // that still has a match never takes this branch.
        bool anyMatch = false;
        for (const SettingPage& p : pages) {
            if (PageHasMatchingGroup(p, query)) {
                anyMatch = true;
                break;
            }
        }
        if (!anyMatch) {
            pane->Child(SettingsNoResults(cx));
        }
    }

    // h_resizable(id): the sidebar's panel at its width, kept inside its
    // range, and the page's panel taking the rest.
    El* root = component::Resizable::New(cx, id)
                   ->W(kFill)
                   ->H(h)
                   ->Panel(side, sideWidth, sidebarMinWidth, sidebarMaxWidth)
                   ->Grow(pane)
                   ->IntoEl();
    if (st && st->reveal.itemId.s) {
        if (!revealing && !st->reveal.fading) {
            root->CaptureKeyDown(ListenTo(state, &SettingsRevealKey))
                ->OnMouseDown(ListenTo(state, &SettingsRevealPress),
                              DispatchPhase::Capture)
                ->CaptureScrollWheel(ListenTo(state, &SettingsRevealWheel));
        }
        Str announcementId =
            StrDup(a, fmt("settings-reveal-%u", st->reveal.generation));
        root->Child(LiveRegion::New(cx, announcementId, st->reveal.announcement)
                        ->IntoEl()
                        ->Absolute()
                        ->W(0)
                        ->H(0)
                        ->ClipY()
                        ->ClipX());
    }
    return root;
}

} // namespace component
} // namespace gpui
