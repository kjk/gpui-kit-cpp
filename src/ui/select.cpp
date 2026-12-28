#include "ui/i18n.h"
#include "base/layout_direction.h"
#include "base/popup_menu.h"
#include "base/text_boundary.h"
#include "ui/select.h"
#include "ui/button.h"
#include "ui/styled.h"
#include <math.h>

namespace gpui {

namespace component {

Caret Caret::New(UiSize size) {
    Caret out;
    out.size = size;
    return out;
}

Caret Caret::TextColor(Rgba value) const {
    Caret out = *this;
    out.color = value;
    out.hasColor = true;
    return out;
}

float Caret::IconSize(const Ctx* cx) const {
    if (size == UiSize::XSmall || size == UiSize::Small) {
        return UiIconPx(cx, size);
    }
    return UiIconPx(cx, UiSize::Medium);
}

El* Caret::IntoEl(const Ctx* cx, Arena* a) const {
    El* out = IconEl(a, IconName::ChevronDown, IconSize(cx));
    if (hasColor) {
        out->Fg(color);
    }
    return out;
}

Entity<SearchableListState> SelectListEntity(Entity<SelectState> state) {
    Entity<SearchableListState> out;
    out.id = state.id;
    return out;
}

Entity<SelectState> SelectState::New(App* app) {
    Entity<SelectState> out = EntityNewState<SelectState>(app);
    SelectState* self = out.Get(app);
    if (self) {
        self->self = out;
        self->activeQuery = &self->queryInput;
        self->state.onChange = ListenTo(out, &SelectState::OnListChange);
        self->state.onClose = ListenTo(out, &SelectState::OnListClose);
    }
    return out;
}

void SelectState::Searchable(bool value) {
    searchable = value;
}

void SelectState::SetItems(const SearchableItem* items, int nItems) {
    // The highlighted row and the committed values follow item identity.
    // An index into the old list would name a different row after a
    // reorder, and a value the new list does not have is dropped.
    Str cursorValue = {};
    bool hadCursor = false;
    if (state.items && state.list.selected >= 0 &&
        state.list.selected < len(state.matches)) {
        int ix = state.matches[state.list.selected];
        if (ix >= 0 && ix < state.nItems) {
            cursorValue = state.items[ix].value;
            hadCursor = true;
        }
    }
    Vec<int> kept;
    if (state.items) {
        for (int i = 0; i < len(state.selected); i++) {
            int old = state.selected[i];
            if (old < 0 || old >= state.nItems) {
                continue;
            }
            Str value = state.items[old].value;
            for (int j = 0; j < nItems; j++) {
                if (items && base::StrEq(items[j].value, value)) {
                    VecAppend(kept, j);
                    break;
                }
            }
        }
    }
    int cursor = -1;
    if (hadCursor) {
        for (int j = 0; j < nItems; j++) {
            if (items && base::StrEq(items[j].value, cursorValue)) {
                cursor = j;
                break;
            }
        }
    }
    SearchableListSearch(&state, items, nItems, Str{});
    VecClear(state.selected);
    for (int i = 0; i < len(kept); i++) {
        VecAppend(state.selected, kept[i]);
    }
    state.list.selected = -1;
    for (int i = 0; i < len(state.matches); i++) {
        if (state.matches[i] == cursor) {
            state.list.selected = i;
            break;
        }
    }
    VecReset(kept);
}

void SelectState::SetSelectedIndex(const IndexPath* selected, Ctx* cx) {
    SetSelectedIndex(selected ? SearchableListFlatIndex(&state, *selected) : -1,
                     cx);
}

void SelectState::SetSelectedIndex(int flatIndex, Ctx* cx) {
    if (flatIndex < 0 || flatIndex >= state.nItems) {
        flatIndex = -1;
    }
    SearchableListSelectOnly(&state, flatIndex);
    state.list.selected = -1;
    for (int i = 0; i < len(state.matches); i++) {
        if (state.matches[i] == flatIndex) {
            state.list.selected = i;
            break;
        }
    }
    if (cx) {
        Notify(cx);
    }
}

void SelectState::SetSelectedValue(Str value, Ctx* cx) {
    // Rust clears the active search before asking the delegate for a value's
    // full-list position. The query text lives in InputState here, while the
    // state owns the same full match snapshot.
    if (activeQuery) {
        InputSetValue(activeQuery, Str{});
    }
    SearchableListSearch(&state, state.items, state.nItems, Str{});
    int found = -1;
    for (int i = 0; i < state.nItems; i++) {
        if (base::StrEq(state.items[i].value, value)) {
            found = i;
            break;
        }
    }
    SetSelectedIndex(found, cx);
}

bool SelectState::SelectedIndex(IndexPath* out) const {
    // list.selected_index: the highlighted row, not the committed value.
    // set_items can move one without the other.
    if (state.list.selected < 0 || state.list.selected >= len(state.matches)) {
        return false;
    }
    IndexPath path =
        SearchableListPath(&state, state.matches[state.list.selected]);
    if (path.row < 0) {
        return false;
    }
    if (out) {
        *out = path;
    }
    return true;
}

Str SelectState::SelectedValue() const {
    if (len(state.selected) <= 0 || !state.items) {
        return {};
    }
    int ix = state.selected[0];
    return ix >= 0 && ix < state.nItems ? state.items[ix].value : Str{};
}

void SelectState::Focus(Window* win) const {
    if (win && state.triggerFocus.IsValid()) {
        FocusHandleFocus(win, state.triggerFocus);
    }
}

void SelectState::SetOpen(bool open, Ctx* cx) {
    if (state.open == open) {
        return;
    }
    SelectToggleOpen(&state, cx);
}

void SelectState::ToggleMenu(Ctx* cx) {
    SelectToggleOpen(&state, cx);
}

void SelectState::ClearQueryAndRestore(Ctx* cx) {
    if (activeQuery && len(InputValue(activeQuery)) > 0) {
        InputSetValue(activeQuery, Str{});
    }
    SearchableListSearch(&state, state.items, state.nItems, Str{});
    state.list.selected = -1;
    if (len(state.selected) > 0) {
        int committed = state.selected[0];
        for (int i = 0; i < len(state.matches); i++) {
            if (state.matches[i] == committed) {
                state.list.selected = i;
                break;
            }
        }
    }
    if (cx) {
        Notify(cx);
    }
}

// Rust's set_open emits DismissEvent on an open-to-closed transition. Every
// close but a confirming row click goes through SelectToggleOpen, which calls
// this; the confirm path emits from OnListChange.
void SelectState::ClearTypedPrefix(Window* win) {
    if (typeSelectTimer && win) {
        WindowCancelTimer(win, typeSelectTimer);
    }
    typeSelectTimer = 0;
    typedPrefixLen = 0;
}

void SelectState::OnListClose(SelectState* self, Ctx* cx, const TickEvent*) {
    self->ClearTypedPrefix(cx->win);
    self->ClearQueryAndRestore(cx);
    DismissEvent dismiss;
    EntityEmit(cx->app, cx->win, self->self, &dismiss);
}

void SelectState::Clean(Ctx* cx) {
    SetSelectedIndex(-1, cx);
    SelectEvent ev;
    EntityEmit(cx->app, cx->win, self, &ev);
}

void SelectState::OnListChange(SelectState* self, Ctx* cx,
                               const ListEvent* event) {
    if (!self || !event || event->kind != ListEventKind::Confirm) {
        return;
    }
    SelectEvent ev;
    int ix = event->index;
    if (ix >= 0 && ix < self->state.nItems) {
        ev.hasValue = true;
        ev.index = SearchableListPath(&self->state, ix);
        ev.value = self->state.items[ix].value;
    }
    self->ClearTypedPrefix(cx->win);
    self->ClearQueryAndRestore(cx);
    self->Focus(cx->win);
    EntityEmit(cx->app, cx->win, self->self, &ev);
    // OnRowClick closes the list before it reports the confirm; when that
    // shut an open list, this pick dismissed it.
    if (self->state.closedByConfirm) {
        DismissEvent dismiss;
        EntityEmit(cx->app, cx->win, self->self, &dismiss);
    }
}

void SelectState::WatchBlur(Window* win) {
    state.WatchBlur(win, activeQuery, ListenTo(self, &SelectState::OnBlur));
}

// on_blur: focus that moves between the trigger, the list and its query
// stays inside the select; anywhere else closes the menu.
void SelectState::OnBlur(SelectState* self, Ctx* cx, const FocusHandle*) {
    if (self->state.HoldsFocus(cx->win, self->activeQuery)) {
        return;
    }
    self->ClearQueryAndRestore(cx);
    self->SetOpen(false, cx);
    Notify(cx);
}

void SelectState::OnMouseDownOut(SelectState* self, Ctx* cx,
                                 const MouseDownEvent*) {
    if (self && self->state.open) {
        self->SetOpen(false, cx);
        self->Focus(cx->win);
    }
}

// title.trim_start().to_lowercase().starts_with(prefix), with `prefix`
// lowercase already.
static bool TitleStartsWith(Str title, Str prefix) {
    int at = 0;
    while (at < len(title) && (title.s[at] == ' ' || title.s[at] == '\t')) {
        at++;
    }
    int p = 0;
    while (p < len(prefix)) {
        uint32_t want = 0;
        uint32_t have = 0;
        int wantN = Utf8At(prefix, p, &want);
        int haveN = at < len(title) ? Utf8At(title, at, &have) : 0;
        if (wantN <= 0 || haveN <= 0 || CharLowerSimple(have) != want) {
            return false;
        }
        p += wantN;
        at += haveN;
    }
    return true;
}

static bool PathBefore(IndexPath a, IndexPath b) {
    if (a.section != b.section) {
        return a.section < b.section;
    }
    return a.row < b.row;
}

void SelectState::OnTypeSelectTimeout(SelectState* self, Ctx*,
                                      const TickEvent*) {
    if (!self) {
        return;
    }
    self->typeSelectTimer = 0;
    self->typedPrefixLen = 0;
}

void SelectState::OnTypeSelect(SelectState* self, Ctx* cx, const KeyEvent* ev) {
    // Rust reads the character off the key down. Here it is an event of its
    // own, which a chord does not send.
    if (!self || !ev || !self->state.open || self->searchable) {
        return;
    }
    if (ev->ctrl || ev->alt || ev->platform || ev->function) {
        return;
    }
    if (ev->ch == 0) {
        return;
    }
    char raw[8];
    int rawN = Utf8Encode(raw, ev->ch);
    if (rawN <= 0) {
        return;
    }
    // Space chooses the highlighted option instead of joining the prefix.
    Str typed(raw, rawN);
    if (len(StrTrim(typed)) == 0 || ev->ch < 32 || ev->ch == 127) {
        return;
    }

    char buf[8];
    int n = Utf8Encode(buf, CharLowerSimple(ev->ch));
    if (n > 0 && self->typedPrefixLen + n <= (int)sizeof(self->typedPrefix)) {
        memcpy(self->typedPrefix + self->typedPrefixLen, buf, (size_t)n);
        self->typedPrefixLen += n;
    }
    if (self->typeSelectTimer) {
        WindowCancelTimer(cx->win, self->typeSelectTimer);
    }
    self->typeSelectTimer = WindowSetTimeout(
        cx->win, kTypeSelectTimeoutMs,
        ListenTo(self->self, &SelectState::OnTypeSelectTimeout));

    Str prefix(self->typedPrefix, self->typedPrefixLen);
    uint32_t first = 0;
    int firstN = Utf8At(prefix, 0, &first);
    bool repeatsOneLetter = firstN > 0;
    for (int at = firstN; repeatsOneLetter && at < len(prefix);) {
        uint32_t c = 0;
        int step = Utf8At(prefix, at, &c);
        repeatsOneLetter = step > 0 && c == first;
        at += step;
    }
    if (repeatsOneLetter) {
        prefix = Str(self->typedPrefix, firstN);
    }

    IndexPath highlighted = {};
    bool hasHighlight = self->SelectedIndex(&highlighted);
    int found = -1;
    int wrap = -1;
    for (int m = 0; m < len(self->state.matches); m++) {
        int ix = self->state.matches[m];
        if (!self->state.items || ix < 0 || ix >= self->state.nItems) {
            continue;
        }
        if (!SearchableListIsEnabled(&self->state, self->state.items,
                                     self->state.nItems, ix)) {
            continue;
        }
        if (!TitleStartsWith(self->state.items[ix].title, prefix)) {
            continue;
        }
        if (wrap < 0) {
            wrap = m;
        }
        IndexPath path = SearchableListPath(&self->state, ix);
        bool before = hasHighlight && PathBefore(path, highlighted);
        bool same = hasHighlight && path.EqRow(highlighted);
        if (!before && !(repeatsOneLetter && same) && found < 0) {
            found = m;
        }
    }
    if (found < 0) {
        found = wrap;
    }
    if (found < 0) {
        return;
    }
    self->state.list.selected = found;
    self->state.revealHighlight = true;
    const_cast<KeyEvent*>(ev)->propagate = false;
    Notify(cx);
}

Select* Select::New(Ctx* cx, Str id, Entity<SearchableListState> state) {
    Arena* a = cx->a;
    Select* s = ArenaNew<Select>(a);
    s->a = a;
    s->cx = cx;
    s->id = id;
    s->state = state;
    return s;
}

Select* Select::New(Ctx* cx, Str id, Entity<SelectState> state) {
    Select* out = Select::New(cx, id, SelectListEntity(state));
    out->selectState = state;
    SelectState* self = state.Get(cx);
    if (self) {
        self->self = state;
        self->state.onChange = ListenTo(state, &SelectState::OnListChange);
        self->state.onClose = ListenTo(state, &SelectState::OnListClose);
    }
    return out;
}
Select* Select::AccessibilityLabel(Str s) {
    accessibilityLabel = s;
    return this;
}
Select* Select::AccessibilityId(Str value) {
    accessibilityId = value;
    return this;
}
Select* Select::TitlePrefix(Str s) {
    titlePrefix = s;
    return this;
}
Select* Select::Empty(El* element) {
    emptyEl = element;
    return this;
}
Select* Select::Searchable(InputState* q, Listener onFocus) {
    query = q;
    onQueryFocus = onFocus;
    return this;
}
Select* Select::ScrollBounce(bool v) {
    scrollBounce = v ? 1 : 0;
    return this;
}
Select* Select::Multiple(bool v) {
    if (SearchableListState* s = state.Get(cx)) {
        SearchableListSetMultiple(s, v);
    }
    return this;
}
Select* Select::OnMouseDownOut(Listener fn) {
    onMouseDownOut = fn;
    return this;
}
Select* Select::TriggerBoundsOut(Bounds* bounds) {
    triggerBoundsOut = bounds;
    return this;
}
Select* Select::TriggerRefine(const Style& style, uint32_t fields) {
    triggerStyle = style;
    triggerStyleSet = fields;
    return this;
}
Select* Select::TriggerRefiner(ElRefiner value) {
    triggerRefiner = value;
    return this;
}

Str SelectTriggerTitle(const SearchableListState* s, Str placeholder,
                       Str titlePrefix, Arena* a) {
    Str none = placeholder.s ? placeholder : Tr("Select.placeholder");
    if (!s || len(s->selected) == 0 || !s->items) {
        return none;
    }
    if (len(s->selected) > 1) {
        // Rust shows the picked items as tags; the trigger says how many when
        // there is no room for that.
        return StrDup(a, fmt("%d selected", len(s->selected)));
    }
    int ix = s->selected[0];
    if (ix < 0 || ix >= s->nItems) {
        return none;
    }
    Str title =
        s->items[ix].display.s ? s->items[ix].display : s->items[ix].title;
    if (titlePrefix.s) {
        return StrDup(a, fmt("%s%s", titlePrefix, title));
    }
    return title;
}

void SelectToggleOpen(SearchableListState* s, Ctx* cx) {
    if (!s) {
        return;
    }
    s->open = !s->open;
    s->revealSelectedOnOpen = s->open;
    // The focus goes into the list that came up and comes back to the trigger
    // when it goes away — `content_focus_handle.focus(..)` on the way in and
    // `previous.focus(..)` on the way out, which is Rust's toggle. Focus that
    // has moved somewhere else on purpose is left alone.
    if (s->open) {
        s->previousFocus = WindowFocused(cx->win);
        // A searchable list focuses its query, which is the handle Rust's
        // ListState::focus_handle returns while the list is searchable.
        if (s->searchQuery) {
            InputFocus(s->searchQuery, cx->app, cx->win);
        } else {
            FocusHandleFocus(cx->win, s->contentFocus);
        }
    } else {
        if (s->previousFocus.IsValid() &&
            FocusHandleContainsFocused(cx->win, s->contentFocus)) {
            if (!FocusHandleRestore(cx->win, s->previousFocus)) {
                FocusHandleRestore(cx->win, s->triggerFocus);
            }
        }
        s->previousFocus = {};
        s->ResetMenuGeometry();
    }
    // Opening starts the keyboard on whatever is already picked, so the first
    // arrow steps from there rather than from the top.
    s->list.selected = -1;
    if (s->open && len(s->selected) > 0) {
        for (int m = 0; m < len(s->matches); m++) {
            if (s->matches[m] == s->selected[0]) {
                s->list.selected = m;
                break;
            }
        }
    }
    if (!s->open && s->onClose.IsValid()) {
        TickEvent ev = {};
        ListenerCall(cx->app, cx->win, s->onClose, &ev);
    }
    Notify(cx);
}

void SelectToggleOpen(SelectState* s, Ctx* cx) {
    if (s) {
        s->ToggleMenu(cx);
    }
}

void SelectState::OnToggle(SelectState* self, Ctx* cx, const ClickEvent*) {
    SelectToggleOpen(self, cx);
}

void SelectClear(SearchableListState* s, Ctx* cx) {
    if (!s) {
        return;
    }
    VecClear(s->selected);
    Notify(cx);
}

void SelectClear(SelectState* s, Ctx* cx) {
    if (s) {
        s->Clean(cx);
    }
}

El* Select::IntoEl() {
    // The whole control is the select's, so its name goes on the stack of ids
    // around what it builds — the open transition below, and the popover's
    // state under it.
    IdScope scope(cx, id);
    const Theme& th = ThemeNow(cx->app);
    SearchableListState* s = state.Get(cx);
    // select.rs toggles its own menu from the trigger; a caller that owns the
    // toggle (the story's one-open-at-a-time pages) still gives its own.
    if (!onToggle.IsValid() && selectState.IsValid()) {
        onToggle = ListenTo(selectState, &SelectState::OnToggle);
    }
    if (SelectState* owner = selectState.Get(cx)) {
        if (query) {
            owner->activeQuery = query;
            owner->searchable = true;
        } else if (owner->searchable) {
            query = &owner->queryInput;
            owner->activeQuery = query;
        }
        owner->icon = icon;
        owner->titlePrefix = titlePrefix;
        owner->focusRingEnabled = focusRing;
        owner->state.items = items;
        owner->state.nItems = nItems;
        owner->WatchBlur(cx->win);
    }
    if (s) {
        s->searchQuery = query;
    }
    // input_size / input_text_size, by size: the height is input_h's rems,
    // the padding pixels.
    float h = UiInputHeight(cx, UiSize::Medium), padX = 10, font = 14;
    if (size == UiSize::Large) {
        h = UiInputHeight(cx, UiSize::Large);
        padX = 12;
        font = 16;
    } else if (size == UiSize::Small) {
        h = UiInputHeight(cx, UiSize::Small);
        padX = 8;
    } else if (size == UiSize::XSmall) {
        h = UiInputHeight(cx, UiSize::XSmall);
        padX = 4;
        font = 12;
    }
    bool open = s && s->open && !disabled;
    bool hasValue = s && len(s->selected) > 0;
    Str title = SelectTriggerTitle(s, placeholder, titlePrefix, a);
    // The select's own name, so the parts inside it are scoped by it rather
    // than spelling it out. BindClick below names it again for the enabled
    // case; a disabled select is named all the same, since its children still
    // need something to fold against.
    El* box = Div(a)
                  ->Id(id)
                  ->FlexRowDir(cx->app)
                  ->W(width)
                  ->H(h)
                  ->PadX(padX)
                  ->Gap(Rems(cx, 0.25f))
                  ->ItemsCenter()
                  ->JustifyBetween();
    // The trigger's laid-out box, which the menu's Length::Auto width reads;
    // a caller that asked for it gets it in its own place.
    Bounds* triggerOut =
        triggerBoundsOut ? triggerBoundsOut : (s ? &s->triggerBounds : nullptr);
    if (triggerOut) {
        box->BoundsOut(triggerOut);
    }
    if (triggerStyleSet) {
        box->Refine(triggerStyle, triggerStyleSet);
    }
    if (appearance) {
        box->Radius(th.radius)
            ->Bg(th.inputBg)
            ->Border(1, open ? th.ring : th.inputBorder);
    }
    // select.rs: a disabled trigger is the whole control at half strength.
    if (disabled) {
        box->Opacity(kDisabledOpacity);
    }
    triggerRefiner.Apply(box);
    Rgba fg = th.foreground;
    if (this->trigger) {
        // render_trigger: the caller's element is the whole of the trigger's
        // content, caret included, so nothing else goes in beside it.
        box->Child(this->trigger->W(kFill)->MinW(0));
    } else {
        box->Child(
            TextEl(a, title)->Font(font)->Fg(hasValue ? fg : th.mutedFg));
        if (cleanable && hasValue) {
            // `SelectState::clean` calls cx.stop_propagation() first: the ×
            // sits inside the trigger, which is listening for the same click,
            // and a clear that also opened the list would be no clear at all.
            Button* clear = ClearButton(cx);
            if (disabled) {
                // The field already fades it.
                clear->Disabled(true);
            } else {
                clear->OnClick(onClear);
            }
            El* clearEl = clear->IntoEl()->StopClick();
            if (disabled) {
                clearEl->Fg(th.foreground);
            }
            box->Child(clearEl);
        } else if (icon != IconName::None) {
            // A custom icon replaces the caret, at xsmall.
            box->Child(IconEl(a, icon, UiIconPx(cx, UiSize::XSmall))
                           ->Fg(th.mutedFg));
        } else {
            box->Child(Caret::New(size).TextColor(th.mutedFg).IntoEl(cx, a));
        }
    }
    if (!disabled && !open) {
        BindClick(box, id, onToggle);
        box->FocusRing(focusRing);
    }
    // The two handles the toggle above moves focus between. Asked for once
    // and kept on the state, the way Rust's `focus_handle` and
    // `content_focus_handle` are, rather than derived from the element's name
    // each frame — which is what let the trigger's focus id and its *click*
    // id be the same number by accident.
    if (s) {
        if (!s->triggerFocus.IsValid()) {
            s->triggerFocus = FocusHandleNew(cx);
        }
        if (!s->contentFocus.IsValid()) {
            s->contentFocus = FocusHandleNew(cx);
        }
        if (!disabled) {
            box->TrackFocus(s->triggerFocus);
        }
    }

    // The trigger is laid out by the time a press opens the menu; before then
    // its own width stands in, when it has a definite one.
    float autoMenuW = triggerOut && triggerOut->w > 0 ? triggerOut->w
                      : width > 0                     ? width
                                                      : Rems(cx, 15.f);
    El* menu = nullptr;
    El* itemsPane = nullptr;
    if (open) {
        // The list is the whole dropdown: the query, the sections, the checks
        // and the empty state are all its own.
        SearchableList* list =
            SearchableList::New(cx, StrL("list"), state, query)->InSelect(true);
        static_cast<SearchableListContent&>(*list) = *this;
        // Length::Auto is the trigger's own laid-out width: the popover ring
        // is drawn outside the surface, so the surface no longer widens by 2
        // to cover a border of its own.
        list->W(menuWidth > 0 ? menuWidth : autoMenuW);
        // menu_max_h: rems(20.) unless the caller set one.
        float maxItemsHeight = menuMaxH > 0 ? menuMaxH : Rems(cx, 20.f);
        if (s && s->menuItemsMaxH >= 0)
            maxItemsHeight = fminf(maxItemsHeight, s->menuItemsMaxH);
        list->MaxH(maxItemsHeight);
        list->itemsPaneOut = &itemsPane;
        if (s) {
            list->revealSelected = s->revealSelectedOnOpen;
            s->revealSelectedOnOpen = false;
        }
        if (scrollBounce >= 0) list->ScrollBounce(scrollBounce == 1);
        if (emptyEl) {
            list->Empty(emptyEl);
        } else if (empty.s) {
            list->Empty(
                Div(a)->H(96)->W(kFill)->ItemsCenter()->JustifyCenter()->Child(
                    TextEl(a, empty)->Font(font)->Fg(th.mutedFg)));
        }
        // `popover_style` on the panel itself, and the shared open motion
        // over it: the dropdown fades up while sliding the last 8 px out of
        // the trigger's edge.
        menu = PopoverSurface(cx, list->IntoEl());
        menu = DropdownOpen(cx, menu, MotionName(cx, StrL("open")));
        // A search input takes the letters instead.
        if (selectState.IsValid() && !query) {
            menu->OnKeyDown(ListenTo(selectState, &SelectState::OnTypeSelect));
        }
        if (onMouseDownOut.IsValid()) {
            menu->OnMouseDownOut(onMouseDownOut);
        } else if (selectState.IsValid()) {
            menu->OnMouseDownOut(
                ListenTo(selectState, &SelectState::OnMouseDownOut));
        }
    } else if (s) {
        // A closed list still has to know its items and what the query left,
        // so the trigger can name the selection and the keys can move it.
        if (hasDelegate) {
            s->delegate = delegate;
            s->hasDelegate = true;
            // The open list flattens a delegate for itself. A closed one
            // still names the selection, so the same rows have to be here.
            VecClear(s->delegateItems);
            int sectionCount = delegate.SectionsCount(cx->app);
            for (int section = 0; section < sectionCount; section++) {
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
        }
        SearchableListSearch(s, items, nItems,
                             query ? InputValue(query) : Str{});
    }
    // accessibility_value: the committed selection with its prefix, or the
    // placeholder when nothing is selected — the same words the trigger
    // shows, and not the search query, so filtering the list leaves it be.
    Str accessibilityValue = SelectTriggerTitle(s, placeholder, titlePrefix, a);
    El* root = gpui::Select::New(cx, id, open, disabled, accessibilityLabel,
                                 onToggle, accessibilityValue)
                   ->AccessibilityId(accessibilityId)
                   ->W(width)
                   ->Child(box);
    // `("select-popup", cx.entity_id())`: the open list is deferred out of
    // the tree, so Rust qualifies its name with an identity rather than
    // leaning on the stack. The picker's id is what stands for the entity
    // here, so the spelled-out name is the faithful one.
    El* wrap = Popup::New(cx, StrDup(a, fmt("%s-popup", id)), root)
                   ->Content(SearchableListPlaceMenu(cx, menu, s, itemsPane))
                   ->IntoEl();
    // The five bindings, on the element that holds both the trigger and the
    // popup: the trigger is focusable and so is the query field inside the
    // list, and the context is above whichever of them has the focus.
    if (!disabled) {
        SelectBindKeys(cx, wrap, state);
    }
    return wrap;
}

} // namespace component
} // namespace gpui
