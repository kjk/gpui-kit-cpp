#include "ui/i18n.h"
#include "ui/combobox.h"

namespace gpui {

namespace component {

static Str ItemValueAt(const SearchableListState& st, int ix) {
    if (!st.items || ix < 0 || ix >= st.nItems) {
        return {};
    }
    return st.items[ix].value;
}

// A selection is the values it names, in order. Two indexes of one value,
// or one index whose value a delegate replaced, are not the same pick.
static bool SameSelectionValues(const SearchableListState& st,
                                const Vec<int>& a, const Vec<int>& b) {
    if (len(a) != len(b)) {
        return false;
    }
    for (int i = 0; i < len(a); i++) {
        if (!base::StrEq(ItemValueAt(st, a[i]), ItemValueAt(st, b[i]))) {
            return false;
        }
    }
    return true;
}

static bool SelectionHasValue(const SearchableListState& st, Str value) {
    for (int i = 0; i < len(st.selected); i++) {
        if (base::StrEq(ItemValueAt(st, st.selected[i]), value)) {
            return true;
        }
    }
    return false;
}

int ComboboxTriggerContext::SelectionCount() const {
    return state ? len(state->selected) : 0;
}

int ComboboxTriggerContext::SelectionIndex(int at) const {
    return state && at >= 0 && at < len(state->selected) ? state->selected[at]
                                                         : -1;
}

const SearchableListItem* ComboboxTriggerContext::SelectionItem(int at) const {
    int ix = SelectionIndex(at);
    return state && state->items && ix >= 0 && ix < state->nItems
               ? &state->items[ix]
               : nullptr;
}

Str ComboboxTriggerContext::Placeholder() const {
    return hasPlaceholder ? placeholder : Str{};
}

Entity<SearchableListState> ComboboxListEntity(Entity<ComboboxState> state) {
    Entity<SearchableListState> out;
    out.id = state.id;
    return out;
}

Entity<ComboboxState> ComboboxState::New(App* app) {
    Entity<ComboboxState> out = EntityNewState<ComboboxState>(app);
    ComboboxState* self = out.Get(app);
    if (self) {
        self->self = out;
        self->state.onChange = ListenTo(out, &ComboboxState::OnListChange);
        self->state.onClose = ListenTo(out, &ComboboxState::OnListClose);
    }
    return out;
}

ComboboxState* ComboboxState::Multiple(bool value) {
    multiple = value;
    SearchableListSetMultiple(&state, value);
    return this;
}

ComboboxState* ComboboxState::Searchable(bool value) {
    searchable = value;
    return this;
}

ComboboxState::~ComboboxState() {
    for (int i = 0; i < len(itemValues); i++) {
        StrFree(itemValues[i]);
    }
    VecReset(itemValues);
    VecReset(selectionSnapshot);
}

void ComboboxState::SetItems(const SearchableListItem* items, int nItems) {
    // searchable_list replace_items: an index is a position in the old list,
    // not an identity. Follow the values, and drop one the new list lacks.
    // An unchanged list only rebinds the pointer, so a frame that builds the
    // same rows does not move the cursor.
    bool same = haveItemValues && nItems == len(itemValues);
    for (int i = 0; same && i < nItems; i++) {
        same = items && base::StrEq(items[i].value, itemValues[i]);
    }
    if (!same && haveItemValues) {
        Vec<int> kept;
        for (int i = 0; i < len(state.selected); i++) {
            int old = state.selected[i];
            if (old < 0 || old >= len(itemValues)) {
                continue;
            }
            for (int j = 0; j < nItems; j++) {
                if (items && base::StrEq(items[j].value, itemValues[old])) {
                    VecAppend(kept, j);
                    break;
                }
            }
        }
        int cursor = -1;
        if (state.list.selected >= 0 &&
            state.list.selected < len(state.matches)) {
            int ix = state.matches[state.list.selected];
            if (ix >= 0 && ix < len(itemValues)) {
                for (int j = 0; j < nItems; j++) {
                    if (items && base::StrEq(items[j].value, itemValues[ix])) {
                        cursor = j;
                        break;
                    }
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
        SyncSnapshot();
    } else {
        SearchableListSearch(&state, items, nItems, Str{});
    }
    for (int i = 0; i < len(itemValues); i++) {
        StrFree(itemValues[i]);
    }
    VecClear(itemValues);
    for (int i = 0; i < state.nItems; i++) {
        VecAppend(itemValues, StrDup(state.items[i].value));
    }
    haveItemValues = true;
}

void ComboboxState::SetDelegate(const SearchableListDelegate& value) {
    state.delegate = value;
    state.hasDelegate = true;
}

void ComboboxState::SelectedValues(Vec<Str>* out) const {
    state.SelectedValues(out);
}

Str ComboboxState::SelectedValue() const {
    if (!state.items || len(state.selected) == 0) {
        return {};
    }
    int ix = state.selected[0];
    return ix >= 0 && ix < state.nItems ? state.items[ix].value : Str{};
}

void ComboboxState::SyncSnapshot() {
    VecClear(selectionSnapshot);
    for (int i = 0; i < len(state.selected); i++) {
        VecAppend(selectionSnapshot, state.selected[i]);
    }
}

void ComboboxState::SetSelectedValues(const Str* values, int nValues, Ctx* cx) {
    InputSetValue(&queryInput, Str{});
    SearchableListSearch(&state, state.items, state.nItems, Str{});
    VecClear(state.selected);
    for (int v = 0; v < nValues; v++) {
        int found = -1;
        IndexPath path;
        if (state.hasDelegate && state.delegate.Position(values[v], &path)) {
            int row = 0;
            for (int i = 0; i < state.nItems; i++) {
                if (state.items[i].section != path.section) {
                    continue;
                }
                if (row++ == path.row) {
                    found = i;
                    break;
                }
            }
        } else {
            for (int i = 0; i < state.nItems; i++) {
                if (base::StrEq(state.items[i].value, values[v])) {
                    found = i;
                    break;
                }
            }
        }
        if (found < 0) {
            continue;
        }
        bool seen = false;
        for (int i = 0; i < len(state.selected); i++) {
            seen = seen || state.selected[i] == found;
        }
        if (!seen) {
            VecAppend(state.selected, found);
        }
    }
    SyncSnapshot();
    if (cx) {
        Notify(cx);
    }
}

void ComboboxState::SetSelectedIndices(const IndexPath* indices, int n,
                                       Ctx* cx) {
    state.SetSelectedIndices(indices, n);
    SyncSnapshot();
    if (cx) {
        Notify(cx);
    }
}

bool ComboboxState::AddSelectedIndex(IndexPath index, Ctx* cx) {
    bool added = state.AddSelectedIndex(index);
    if (added) {
        SyncSnapshot();
        if (cx) {
            Notify(cx);
        }
    }
    return added;
}

bool ComboboxState::RemoveSelectedIndex(IndexPath index, Ctx* cx) {
    bool removed = state.RemoveSelectedIndex(index);
    if (removed) {
        SyncSnapshot();
        if (cx) {
            Notify(cx);
        }
    }
    return removed;
}

void ComboboxState::Emit(Ctx* cx, ComboboxEventKind kind) {
    if (!cx || !cx->app) {
        return;
    }
    Vec<Str> values;
    SelectedValues(&values);
    ComboboxEvent event = {kind, values.els, len(values)};
    EntityEmit(cx->app, cx->win, self, &event);
    VecReset(values);
}

void ComboboxState::ClearSelection(Ctx* cx) {
    VecClear(state.selected);
    SyncSnapshot();
    Emit(cx, ComboboxEventKind::Change);
    if (cx) {
        Notify(cx);
    }
}

void ComboboxState::Focus(Window* win) const {
    if (win && state.triggerFocus.IsValid()) {
        FocusHandleFocus(win, state.triggerFocus);
    }
}

const FocusHandle* ComboboxState::FocusHandleNow() const {
    return state.open ? &state.contentFocus : &state.triggerFocus;
}

void ComboboxState::SetQuery(Str query, Ctx* cx) {
    InputSetValue(&queryInput, query);
    SearchableListSearch(&state, state.items, state.nItems, query);
    if (cx) {
        Notify(cx);
    }
}

void ComboboxState::SetOpen(bool open, Ctx* cx) {
    if (state.open == open) {
        if (!open && queryInput.focused && cx) {
            InputBlur(&queryInput, cx->app, cx->win);
        }
        return;
    }
    SelectToggleOpen(&state, cx);
    if (open && searchable && cx) {
        InputFocus(&queryInput, cx->app, cx->win);
    } else if (!open && queryInput.focused && cx) {
        InputBlur(&queryInput, cx->app, cx->win);
    }
}

void ComboboxState::OnListChange(ComboboxState* self, Ctx* cx,
                                 const ListEvent* event) {
    if (!self || !event || event->kind != ListEventKind::Confirm) {
        return;
    }
    // combobox.rs: changed is the values before on_will_change against the
    // values after it. Re-accepting the current value still closes.
    bool changed = !SameSelectionValues(self->state, self->selectionSnapshot,
                                        self->state.selected);
    bool picked =
        SelectionHasValue(self->state, ItemValueAt(self->state, event->index));
    bool shouldClose = !self->multiple && (changed || picked);
    self->SyncSnapshot();
    if (changed) {
        self->Emit(cx, ComboboxEventKind::Change);
    }
    if (shouldClose) {
        if (self->state.hasDelegate) {
            int flat = event->index;
            int section = flat >= 0 && flat < self->state.nItems
                              ? self->state.items[flat].section
                              : 0;
            int row = 0;
            for (int i = 0; i < flat; i++) {
                row += self->state.items[i].section == section ? 1 : 0;
            }
            self->state.delegate.OnConfirm(
                &self->state, IndexPathNew(row).Section(section), false);
        }
        self->Emit(cx, ComboboxEventKind::Confirm);
        self->SetOpen(false, cx);
        self->Focus(cx->win);
    } else if (!self->multiple && !self->state.open) {
        // SearchableList's standalone single-select path closes eagerly.
        // A veto leaves the values unchanged and the clicked value
        // unselected, so restore the open list. Re-accepting the current
        // value stays closed. The toggle is the one owner of the open
        // transition: it recaptures previousFocus (OnRowClick restored and
        // cleared it on the way out, so a bare `open = true` left the next
        // close with nothing to give the focus back to) and re-seeds the
        // keyboard row from the committed value.
        SelectToggleOpen(&self->state, cx);
    }
}

void ComboboxState::OnListClose(ComboboxState* self, Ctx* cx,
                                const TickEvent*) {
    self->Emit(cx, ComboboxEventKind::Confirm);
}

void ComboboxState::WatchBlur(Window* win) {
    state.WatchBlur(win, searchable ? &queryInput : nullptr,
                    ListenTo(self, &ComboboxState::OnBlur));
}

// on_blur: focus that moves between the trigger, the list and its query stays
// inside the combobox; anywhere else closes the popup, which confirms.
void ComboboxState::OnBlur(ComboboxState* self, Ctx* cx, const FocusHandle*) {
    if (self->state.HoldsFocus(cx->win, &self->queryInput)) {
        return;
    }
    self->SetOpen(false, cx);
    Notify(cx);
}

void ComboboxState::OnToggle(ComboboxState* self, Ctx* cx, const ClickEvent*) {
    if (!self) {
        return;
    }
    bool wasOpen = self->state.open;
    self->SetOpen(!wasOpen, cx);
    if (wasOpen) {
        self->Focus(cx->win);
    }
}

void ComboboxState::OnClear(ComboboxState* self, Ctx* cx, const ClickEvent*) {
    if (self) {
        self->ClearSelection(cx);
    }
}

void ComboboxState::OnMouseDownOut(ComboboxState* self, Ctx* cx,
                                   const MouseDownEvent* event) {
    if (!self || !self->state.open ||
        (event && self->bounds.Contains({event->x, event->y}))) {
        return;
    }
    self->SetOpen(false, cx);
    self->Focus(cx->win);
}

Combobox* Combobox::New(Ctx* cx, Str id, Entity<SearchableListState> state,
                        InputState* query) {
    Arena* a = cx->a;
    Combobox* c = ArenaNew<Combobox>(a);
    c->a = a;
    c->cx = cx;
    c->id = id;
    c->state = state;
    c->query = query;
    return c;
}
Combobox* Combobox::New(Ctx* cx, Str id, Entity<ComboboxState> state) {
    ComboboxState* owner = state.Get(cx);
    Combobox* out = Combobox::New(cx, id, ComboboxListEntity(state), nullptr);
    out->comboboxState = state;
    if (owner) {
        owner->self = state;
        owner->searchable = true;
        owner->state.onChange = ListenTo(state, &ComboboxState::OnListChange);
    }
    return out;
}
Combobox* Combobox::SearchPlaceholder(Str s) {
    searchPlaceholder = s;
    return this;
}
Combobox* Combobox::Multiple(bool v) {
    if (ComboboxState* owner = comboboxState.Get(cx)) {
        owner->Multiple(v);
        return this;
    }
    if (SearchableListState* s = state.Get(cx)) {
        SearchableListSetMultiple(s, v);
    }
    return this;
}
Combobox* Combobox::OnQueryFocus(Listener fn) {
    onQueryFocus = fn;
    return this;
}
Combobox* Combobox::RenderTrigger(
    void* value, El* (*fn)(Ctx* cx, void* data,
                           const ComboboxTriggerContext* triggerContext)) {
    triggerData = value;
    renderTrigger = fn;
    return this;
}
Combobox* Combobox::RenderFooter(void* value, El* (*fn)(Ctx* cx, void* data)) {
    footerData = value;
    renderFooter = fn;
    return this;
}
Combobox* Combobox::RenderEmpty(void* value, El* (*fn)(Ctx* cx, void* data)) {
    emptyData = value;
    renderEmpty = fn;
    return this;
}
Combobox* Combobox::Refine(const Style& value, uint32_t fields) {
    style = value;
    styleSet = fields;
    return this;
}
Combobox* Combobox::Refiner(ElRefiner value) {
    refiner = value;
    return this;
}
Combobox* Combobox::MaxSelected(int n) {
    if (SearchableListState* s = state.Get(cx)) {
        s->maxSelected = n;
    }
    return this;
}

El* Combobox::IntoEl() {
    // A ComboBox is a Select that is always searchable, so it is one: the
    // trigger, the list and the popup are all the Select's, and the query
    // field is what tells them apart.
    // t!("ComboBox.search_placeholder") where the caller named none, which
    // is where Rust's own default comes from too.
    ComboboxState* owner = comboboxState.Get(cx);
    if (owner) {
        query = owner->searchable ? &owner->queryInput : nullptr;
    }
    if (query) {
        InputSetPlaceholder(query, searchPlaceholder.s
                                       ? searchPlaceholder
                                       : Tr("ComboBox.search_placeholder"));
    }
    if (owner) {
        owner->SetItems(items, nItems);
        owner->Multiple(owner->multiple);
        owner->triggerIcon = icon;
        owner->checkIcon = checkIcon;
        owner->focusRingEnabled = focusRing;
        owner->state.suppressDelegateConfirm = true;
        owner->WatchBlur(cx->win);
        if (hasDelegate) {
            owner->SetDelegate(delegate);
        }
        if (renderTrigger) {
            ComboboxTriggerContext triggerContext = {
                &owner->state,     placeholder, placeholder.s != nullptr,
                owner->state.open, disabled,    size};
            trigger = renderTrigger(cx, triggerData, &triggerContext);
        }
        if (renderFooter) {
            footer = renderFooter(cx, footerData);
        }
    }
    Listener toggle = onToggle;
    Listener clear = onClear;
    if (owner) {
        if (!toggle.IsValid()) {
            toggle = ListenTo(comboboxState, &ComboboxState::OnToggle);
        }
        if (!clear.IsValid()) {
            clear = ListenTo(comboboxState, &ComboboxState::OnClear);
        }
    }
    Select* sel = Select::New(cx, id, state);
    static_cast<SelectFields&>(*sel) = *this;
    if (!empty.s) {
        sel->empty = Tr("ComboBox.empty");
    }
    sel->onToggle = toggle;
    sel->onClear = clear;
    if (styleSet) {
        sel->TriggerRefine(style, styleSet);
    }
    sel->TriggerRefiner(refiner);
    if (renderEmpty) {
        sel->Empty(renderEmpty(cx, emptyData));
    }
    if (owner) {
        sel->OnMouseDownOut(
               ListenTo(comboboxState, &ComboboxState::OnMouseDownOut))
            ->TriggerBoundsOut(&owner->bounds);
    }
    return sel->IntoEl();
}

} // namespace component
} // namespace gpui
