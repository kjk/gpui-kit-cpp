/* Ported from crates/base/src/select.rs.
 *
 * Rust binds space, up, down, enter, secondary-enter and escape in the
 * select's key. Space is "Select && !Input", so a search field keeps the
 * character. The context hangs an on_action off each. Every one of those
 * handlers is a
 * few lines of rules over `open` and `disabled`; this walks the chord in
 * through the keymap and pins what comes out. The focus transfer each handler
 * also does is the pair of handles the state keeps — the trigger's and the
 * list's — and the last case here pins that the second of them names a real
 * element, since a handle that names nothing restores focus by coincidence
 * rather than by containment. */

#include "Test.h"

// The chord, resolved in the select's context, read as what the select does.
static SelectAction ForChord(const char* spec, bool open, bool disabled) {
    SelectInitKeys();
    KeyChord c = {};
    utassert(KeyChordParse(Str(spec), &c));
    uint32_t ctx = KeyContextOf(SelectContext());
    return SelectActionOf(KeymapMatch(c, &ctx, 1).action, open, disabled);
}

static void ArrowsOpenAClosedSelect() {
    utassert(ForChord("down", false, false) == SelectAction::Open);
    utassert(ForChord("up", false, false) == SelectAction::Open);
    // Once open the root is done with them: Rust has focused the content by
    // then, so the list takes the arrow.
    utassert(ForChord("down", true, false) == SelectAction::None);
    utassert(ForChord("up", true, false) == SelectAction::None);
}

static void EnterOpensThenConfirms() {
    // secondary-enter is Confirm { secondary: true } in Rust, which has no
    // payload to carry here — it is its own name and the same answer.
    utassert(ForChord("secondary-enter", true, false) == SelectAction::Confirm);
    utassert(ForChord("enter", false, false) == SelectAction::Open);
    utassert(ForChord("enter", true, false) == SelectAction::Confirm);
}

static void EscapeOnlyCountsWhileOpen() {
    utassert(ForChord("escape", true, false) == SelectAction::Dismiss);
    // Closed, Rust propagates it so whatever encloses the select can use it.
    utassert(ForChord("escape", false, false) == SelectAction::None);
}

static void ADisabledSelectAnswersToNothing() {
    utassert(ForChord("down", false, true) == SelectAction::None);
    utassert(ForChord("up", true, true) == SelectAction::None);
    utassert(ForChord("enter", true, true) == SelectAction::None);
    utassert(ForChord("space", false, true) == SelectAction::None);
    utassert(ForChord("escape", true, true) == SelectAction::None);
}

static void OtherKeysAreNotTheSelects() {
    utassert(ForChord("tab", true, false) == SelectAction::None);
    utassert(ForChord("backspace", false, false) == SelectAction::None);
}

// `content_focus_handle` is `state.list.focus_handle(cx)` upstream, tracked
// on the list's own element. Ours is on the shared state, and the list inside
// a select tracks it: the focus a select moves into its dropdown has to land
// on something the frame can name, or a query field taking focus inside the
// list stops reading as the list's and closing leaves focus on an input that
// has gone. Not a tab stop — upstream asks for `.tab_stop(true)` on the
// trigger and nowhere else, so Tab walks past an open dropdown.
static void TheListInsideASelectIsTheContentHandle() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.app = &app;
    cx.win = win;
    cx.a = a;

    using namespace gpui::component;
    Entity<SearchableListState> state =
        EntityNewState<SearchableListState>(&app);
    SearchableListState* s = state.Get(&app);
    s->contentFocus = FocusHandleNew(&cx);

    SearchableItem items[2] = {};
    items[0].title = StrL("Rust");
    items[0].value = StrL("rust");
    items[1].title = StrL("Go");
    items[1].value = StrL("go");
    SearchableListSearch(s, items, 2, Str{});

    El* box = SearchableList::New(&cx, StrL("list"), state, nullptr)
                  ->InSelect(true)
                  ->Items(items, 2)
                  ->IntoEl();
    utassert(box->style.focusId == s->contentFocus.id);
    utassert(!box->style.tabStop);

    // A list that is not inside a select is its own thing: it keeps the focus
    // id off its name and stays in the tab order, since it is what the reader
    // tabs to.
    El* alone = SearchableList::New(&cx, StrL("list"), state, nullptr)
                    ->Items(items, 2)
                    ->IntoEl();
    utassert(alone->style.focusId == HashClickId(StrL("list")));
    utassert(alone->style.tabStop);

    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

static void CaretKeepsTheSourceSizeScale() {
    using namespace gpui::component;
    utassertnear(Caret::New(UiSize::XSmall).IconSize(nullptr), 12.f);
    utassertnear(Caret::New(UiSize::Small).IconSize(nullptr), 14.f);
    utassertnear(Caret::New(UiSize::Medium).IconSize(nullptr), 16.f);
    utassertnear(Caret::New(UiSize::Large).IconSize(nullptr), 16.f);

    Arena* a = ArenaNew();
    Rgba color = Rgba{10, 20, 30, 255};
    El* icon = Caret::New(UiSize::Small).TextColor(color).IntoEl(nullptr, a);
    utassert(base::StrEq(icon->iconPath, StrL("icons/chevron-down.svg")));
    utassertnear(icon->style.width, 14.f);
    utassert(icon->style.hasColor);
    utassert(icon->style.color.g == 20);
    ArenaDelete(a);
}

struct SelectEventSink {
    int count = 0;
    component::SelectEvent last = {};

    static void OnConfirm(SelectEventSink* self, Ctx*,
                          const component::SelectEvent* event) {
        self->count++;
        self->last = *event;
    }
};

static void SelectStateOwnsCommittedSelectionAndEvents() {
    using namespace gpui::component;
    App app;
    Window* win = new Window();
    win->app = &app;
    Ctx cx = {};
    cx.app = &app;
    cx.win = win;

    Entity<SelectState> state = SelectState::New(&app);
    SelectState* s = state.Get(&app);
    utassert(s != nullptr);
    Entity<SearchableListState> list = SelectListEntity(state);
    utassert(list.Get(&app) == s->List());

    SearchableItem items[] = {
        {StrL("Rust"), StrL("rust"), 0},
        {StrL("C++"), StrL("cpp"), 0},
        {StrL("Swift"), StrL("swift"), 2},
    };
    s->SetItems(items, 3);
    IndexPath swift = IndexPathNew(0).Section(2);
    s->SetSelectedIndex(&swift, &cx);
    IndexPath selected;
    utassert(s->SelectedIndex(&selected));
    utassert(selected == swift);
    utassert(base::StrEq(s->SelectedValue(), StrL("swift")));

    s->SetSelectedValue(StrL("cpp"), &cx);
    utassert(s->SelectedIndex(&selected));
    utassert(selected == IndexPathNew(1));

    s->Searchable(true);
    InputSetValue(&s->queryInput, StrL("Swift"));
    SearchableListSearch(s->List(), items, 3, InputValue(&s->queryInput));
    utassert(len(s->state.matches) == 1);
    s->SetSelectedValue(StrL("rust"), &cx);
    utassert(len(InputValue(&s->queryInput)) == 0);
    utassert(len(s->state.matches) == 3);

    Entity<SelectEventSink> sink = EntityNewState<SelectEventSink>(&app);
    SubscribeTo(&app, state, sink, &SelectEventSink::OnConfirm);
    ListEvent confirm = {ListEventKind::Confirm, 1, false};
    SelectState::OnListChange(s, &cx, &confirm);
    SelectEventSink* heard = sink.Get(&app);
    utassert(heard->count == 1);
    utassert(heard->last.hasValue);
    utassert(base::StrEq(heard->last.value, StrL("cpp")));

    s->Clean(&cx);
    utassert(!s->SelectedIndex(nullptr));
    utassert(heard->count == 2);
    utassert(!heard->last.hasValue);

    delete win;
    EntityDropAll(&app);
}

static void ClosingASearchableSelectClearsItsQueryAndRestoresItsCursor() {
    using namespace gpui::component;
    App app;
    Window* win = new Window();
    win->app = &app;
    Ctx cx = {&app, win, nullptr, {}};
    Entity<SelectState> state = SelectState::New(&app);
    SelectState* s = state.Get(&app);
    SearchableItem items[] = {
        {StrL("Dutch"), StrL("nl")},
        {StrL("English"), StrL("en")},
        {StrL("French"), StrL("fr")},
        {StrL("Hungarian"), StrL("hu")},
    };
    s->Searchable(true);
    s->SetItems(items, 4);
    s->SetSelectedValue(StrL("fr"), &cx);
    s->SetOpen(true, &cx);

    InputSetValue(&s->queryInput, StrL("hun"));
    SearchableListSearch(s->List(), items, 4, InputValue(&s->queryInput));
    s->state.list.selected = 0;
    utassert(len(s->state.matches) == 1 && s->state.matches[0] == 3);
    s->SetOpen(false, &cx);
    utassert(len(InputValue(&s->queryInput)) == 0);
    utassert(len(s->state.matches) == 4);
    utassert(s->state.list.selected == 2);

    // Confirming a filtered row commits the source item, then resolves its
    // cursor again after restoring the full list.
    s->SetOpen(true, &cx);
    InputSetValue(&s->queryInput, StrL("hun"));
    SearchableListSearch(s->List(), items, 4, InputValue(&s->queryInput));
    SearchableListState::OnRowClick(s->List(), &cx, nullptr, 0);
    utassert(base::StrEq(s->SelectedValue(), StrL("hu")));
    utassert(len(InputValue(&s->queryInput)) == 0);
    utassert(len(s->state.matches) == 4);
    utassert(s->state.list.selected == 3);

    delete win;
    EntityDropAll(&app);
}

// crates/kit/tests/controls.rs:
// select_emits_one_dismiss_event_for_each_open_to_closed_transition. Opening
// emits nothing, each way of closing an open menu emits one DismissEvent
// (after the SelectEvent when a row is confirmed), and an Escape or a close
// on an already-closed menu adds none. The blur leg is window.blur(): focus
// goes nowhere, and the list's on_blur closes the menu.
struct DismissEventSink {
    char log[16] = {};
    int n = 0;

    static void OnConfirm(DismissEventSink* self, Ctx*,
                          const component::SelectEvent*) {
        if (self->n < 15) {
            self->log[self->n++] = 'c';
        }
    }
    static void OnDismiss(DismissEventSink* self, Ctx*, const DismissEvent*) {
        if (self->n < 15) {
            self->log[self->n++] = 'd';
        }
    }
};

static void SelectEmitsOneDismissEventForEachOpenToClosedTransition() {
    using namespace gpui::component;
    for (bool searchable : {false, true}) {
        App app;
        Window* win = new Window();
        win->app = &app;
        Ctx cx = {&app, win, nullptr, {}};
        Entity<SelectState> state = SelectState::New(&app);
        SelectState* s = state.Get(&app);
        SearchableItem items[] = {
            {StrL("Rust"), StrL("rust")},
            {StrL("Go"), StrL("go")},
        };
        s->Searchable(searchable);
        s->SetItems(items, 2);
        s->SetSelectedValue(StrL("rust"), &cx);
        // The on_blur subscriptions Rust makes with the state; the first
        // render makes them here.
        s->WatchBlur(win);
        Entity<DismissEventSink> sink = EntityNewState<DismissEventSink>(&app);
        SubscribeTo(&app, state, sink, &DismissEventSink::OnConfirm);
        SubscribeTo(&app, state, sink, &DismissEventSink::OnDismiss);
        DismissEventSink* heard = sink.Get(&app);

        ActionEvent escape = {};
        escape.action = action::Cancel();
        ActionEvent enter = {};
        enter.action = action::Confirm();
        const char* closes[] = {"escape", "outside", "blur", "confirm"};
        for (const char* close : closes) {
            heard->n = 0;
            heard->log[0] = 0;
            s->ToggleMenu(&cx);
            utassert(s->state.open);
            utassert(heard->n == 0); // opening must not dismiss

            if (base::StrEq(Str(close), StrL("escape"))) {
                SearchableListState::OnAction(s->List(), &cx, &escape);
            } else if (base::StrEq(Str(close), StrL("outside"))) {
                SelectState::OnMouseDownOut(s, &cx, nullptr);
            } else if (base::StrEq(Str(close), StrL("blur"))) {
                utassert(FocusHandleIsFocused(win, s->List()->contentFocus));
                WindowSetFocusId(win, 0);
            } else {
                SearchableListState::OnAction(s->List(), &cx, &enter);
            }
            utassert(!s->state.open);
            // Follow-up Escape and close notifications must not dismiss twice.
            SearchableListState::OnAction(s->List(), &cx, &escape);
            s->SetOpen(false, &cx);
            SelectState::OnMouseDownOut(s, &cx, nullptr);
            heard->log[heard->n] = 0;
            const char* expected =
                base::StrEq(Str(close), StrL("confirm")) ? "cd" : "d";
            utassert(base::StrEq(Str(heard->log), Str(expected)));
        }
        delete win;
        EntityDropAll(&app);
    }
}

static void SourceSelectBuilderWritesItsOwnState() {
    using namespace gpui::component;
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.app = &app;
    cx.win = win;
    cx.a = a;

    Entity<SelectState> state = SelectState::New(&app);
    SearchableItem items[] = {{StrL("One"), StrL("one")}};
    component::Select::New(&cx, StrL("source-select"), state)
        ->Items(items, 1)
        ->Icon(IconName::Search)
        ->TitlePrefix(StrL("Value: "))
        ->FocusRing(false)
        ->IntoEl();
    SelectState* s = state.Get(&app);
    utassert(s->state.items == items);
    utassert(s->state.nItems == 1);
    utassert(s->icon == IconName::Search);
    utassert(base::StrEq(s->titlePrefix, StrL("Value: ")));
    utassert(!s->focusRingEnabled);

    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

struct ComboboxEventSink {
    int changes = 0;
    int confirms = 0;
    int lastCount = 0;
    Str first = {};

    static void OnEvent(ComboboxEventSink* self, Ctx*,
                        const component::ComboboxEvent* event) {
        if (event->kind == component::ComboboxEventKind::Change) {
            self->changes++;
        } else {
            self->confirms++;
        }
        self->lastCount = event->nValues;
        self->first = event->nValues > 0 ? event->values[0] : Str{};
    }
};

struct ComboboxRenderProbe {
    int triggers = 0;
    int footers = 0;
    int selected = 0;
    bool open = false;
    bool disabled = false;
    UiSize size = UiSize::Medium;
};

static El* RenderComboboxTrigger(
    Ctx* cx, void* data, const component::ComboboxTriggerContext* trigger) {
    ComboboxRenderProbe* probe = (ComboboxRenderProbe*)data;
    probe->triggers++;
    probe->selected = trigger->SelectionCount();
    probe->open = trigger->IsOpen();
    probe->disabled = trigger->IsDisabled();
    probe->size = trigger->Size();
    const component::SearchableListItem* item = trigger->SelectionItem(0);
    utassert(item && base::StrEq(item->value, StrL("vue")));
    utassert(base::StrEq(trigger->Placeholder(), StrL("Choose")));
    return Div(cx->a);
}

static El* RenderComboboxFooter(Ctx* cx, void* data) {
    ((ComboboxRenderProbe*)data)->footers++;
    return Div(cx->a);
}

struct RedirectUser {
    int confirmations = 0;
};

static void RedirectWillChange(void*, component::SearchableListState* state,
                               const component::SearchableListChange*, int) {
    VecClear(state->selected);
    VecAppend(state->selected, 2);
}

static void RedirectConfirm(void* user,
                            const component::SearchableListState* state,
                            IndexPath, bool) {
    RedirectUser* redirect = (RedirectUser*)user;
    redirect->confirmations++;
    utassert(state && len(state->selected) == 1 && state->selected[0] == 2);
}

// combobox.rs single_select_confirms_delegate_replacement. on_will_change
// replaces the pick with "C++"; that is one Change and one Confirm, and
// the menu closes.
static void SingleSelectConfirmsDelegateReplacement() {
    using namespace gpui::component;
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Entity<ComboboxState> state = ComboboxState::New(&app);
    Ctx cx = {&app, win, a, state.id};
    ComboboxState* s = state.Get(&app);
    SearchableListItem items[] = {
        {StrL("Rust"), StrL("Rust")},
        {StrL("Go"), StrL("Go")},
        {StrL("C++"), StrL("C++")},
    };
    s->SetItems(items, 3);
    IndexPath rust = IndexPathNew(0);
    s->SetSelectedIndices(&rust, 1, &cx);
    RedirectUser redirect;
    SearchableListDelegate delegate = {};
    delegate.user = &redirect;
    delegate.onWillChange = RedirectWillChange;
    delegate.onConfirm = RedirectConfirm;
    s->SetDelegate(delegate);
    // IntoEl sets this so the list does not confirm a second time. The
    // combobox confirm is the one the test counts.
    s->state.suppressDelegateConfirm = true;

    Entity<ComboboxEventSink> sink = EntityNewState<ComboboxEventSink>(&app);
    SubscribeTo(&app, state, sink, &ComboboxEventSink::OnEvent);
    s->SetOpen(true, &cx);
    SearchableListState::OnRowClick(s->List(), &cx, nullptr, 1);
    ComboboxEventSink* heard = sink.Get(&app);
    utassert(base::StrEq(s->SelectedValue(), StrL("C++")));
    utassert(!s->state.open);
    utassert(redirect.confirmations == 1);
    utassert(heard && heard->changes == 1 && heard->confirms == 1);

    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

// combobox.rs test_filtered_row_replacement_list_confirm. The visible row
// is Vue while the committed value is still React; confirming that row
// selects Vue and closes.
static void FilteredRowReplacementSelectsTheVisibleValue() {
    using namespace gpui::component;
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Entity<ComboboxState> state = ComboboxState::New(&app);
    Ctx cx = {&app, win, a, state.id};
    ComboboxState* s = state.Get(&app);
    SearchableListItem items[] = {
        {StrL("React"), StrL("React")},
        {StrL("Vue"), StrL("Vue")},
    };
    s->Searchable(true);
    s->SetItems(items, 2);
    IndexPath react = IndexPathNew(0);
    s->SetSelectedIndices(&react, 1, &cx);
    Entity<ComboboxEventSink> sink = EntityNewState<ComboboxEventSink>(&app);
    SubscribeTo(&app, state, sink, &ComboboxEventSink::OnEvent);
    s->SetOpen(true, &cx);
    s->SetQuery(StrL("Vue"), &cx);
    utassert(base::StrEq(s->SelectedValue(), StrL("React")));
    utassert(len(s->state.matches) == 1 && s->state.matches[0] == 1);
    SearchableListState::OnRowClick(s->List(), &cx, nullptr, 0);
    ComboboxEventSink* heard = sink.Get(&app);
    utassert(base::StrEq(s->SelectedValue(), StrL("Vue")));
    utassert(!s->state.open);
    utassert(heard && heard->changes == 1 && heard->confirms == 1);

    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

// combobox.rs test_add_selected_index_uses_value_identity_after_filtering.
static void ComboboxAddsTheValueAtTheFilteredRow() {
    using namespace gpui::component;
    App* app = TestAppNew();
    auto entity = ComboboxState::New(app);
    auto* state = entity.Get(app)->Multiple(true);
    SearchableListItem items[] = {
        {StrL("React"), StrL("React")},
        {StrL("Vue"), StrL("Vue")},
        {StrL("Vue alias"), StrL("Vue")},
    };
    state->SetItems(items, dimofi(items));
    IndexPath first = IndexPathNew(0);
    Vec<Str> values;
    utassert(state->AddSelectedIndex(first, nullptr));
    state->SelectedValues(&values);
    utassert(len(values) == 1 && StrEq(values[0], StrL("React")));

    state->SetQuery(StrL("Vue"), nullptr);
    utassert(state->AddSelectedIndex(first, nullptr));
    utassert(!state->AddSelectedIndex(first, nullptr));
    utassert(!state->AddSelectedIndex(IndexPathNew(1), nullptr));
    state->SelectedValues(&values);
    utassert(len(values) == 2 && StrEq(values[0], StrL("React")) &&
             StrEq(values[1], StrL("Vue")));
    TestAppFree(app);
}

static void ComboboxOwnsStateEventsAndTriggerContext() {
    using namespace gpui::component;
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Entity<ComboboxState> state = ComboboxState::New(&app);
    Ctx cx = {&app, win, a, state.id};
    ComboboxState* s = state.Get(&app);
    utassert(s && ComboboxListEntity(state).Get(&app) == s->List());

    SearchableListItem items[] = {
        {StrL("React"), StrL("react")},
        {StrL("Vue"), StrL("vue")},
        {StrL("Angular"), StrL("angular")},
    };
    s->SetItems(items, 3);
    s->Searchable(true)->Multiple(true);
    s->SetQuery(StrL("React"), &cx);
    Str selected[] = {StrL("vue"), StrL("missing")};
    s->SetSelectedValues(selected, 2, &cx);
    utassert(s->Query().len == 0);
    utassert(len(s->state.matches) == 3);
    utassert(s->Selection().len == 1 && s->Selection()[0] == 1);
    utassert(base::StrEq(s->SelectedValue(), StrL("vue")));

    Entity<ComboboxEventSink> sink = EntityNewState<ComboboxEventSink>(&app);
    SubscribeTo(&app, state, sink, &ComboboxEventSink::OnEvent);
    s->SetOpen(true, &cx);
    utassert(s->queryInput.focused && win->input == &s->queryInput);
    SearchableListState::OnRowClick(s->List(), &cx, nullptr, 0);
    ComboboxEventSink* heard = sink.Get(&app);
    utassert(heard->changes == 1 && heard->confirms == 0);
    utassert(heard->lastCount == 2);
    utassert(base::StrEq(heard->first, StrL("vue")));
    utassert(s->state.open);

    MouseDownEvent outside = {};
    outside.x = 400;
    outside.y = 400;
    ComboboxState::OnMouseDownOut(s, &cx, &outside);
    utassert(heard->confirms == 1 && !s->state.open);
    utassert(!s->queryInput.focused);

    // Programmatic replacement updates the committed snapshot without
    // emitting. Re-accepting the current value emits Confirm only and
    // stays closed (current_item_acceptance_closes_without_change).
    IndexPath vue = IndexPathNew(1);
    s->Multiple(false);
    s->SetSelectedIndices(&vue, 1, &cx);
    s->SetOpen(true, &cx);
    int changesBefore = heard->changes;
    int confirmsBefore = heard->confirms;
    SearchableListState::OnRowClick(s->List(), &cx, nullptr, 1);
    utassert(heard->changes == changesBefore);
    utassert(heard->confirms == confirmsBefore + 1);
    utassert(!s->state.open);
    s->SetOpen(true, &cx);

    ComboboxRenderProbe probe;
    component::Combobox::New(&cx, StrL("source-combobox"), state)
        ->Items(items, 3)
        ->Placeholder(StrL("Choose"))
        ->WithSize(UiSize::Large)
        ->Icon(IconName::Search)
        ->CheckIcon(IconName::CircleCheck)
        ->Appearance(false)
        ->FocusRing(false)
        ->RenderTrigger(&probe, RenderComboboxTrigger)
        ->RenderFooter(&probe, RenderComboboxFooter)
        ->IntoEl();
    utassert(probe.triggers == 1 && probe.footers == 1);
    utassert(probe.selected == 1 && probe.open);
    utassert(!probe.disabled && probe.size == UiSize::Large);
    utassert(s->triggerIcon == IconName::Search);
    utassert(s->checkIcon == IconName::CircleCheck);
    utassert(!s->focusRingEnabled);

    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

static El* FindRole(El* e, AccessibilityRole role) {
    if (!e) return nullptr;
    if (e->accessibility.role == role) return e;
    for (El* child = e->first; child; child = child->next) {
        if (El* found = FindRole(child, role)) return found;
    }
    return nullptr;
}

// select.rs: projects_application_owned_accessible_state. The controlled
// root carries the application's label and committed value, says whether it
// is expanded, and exposes activation itself — platform adapters may flatten
// the trigger child — unless it is disabled.
static void TheRootProjectsApplicationOwnedAccessibleState() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    // The open-state handler the default action binds to; any live listener
    // will do for the projection.
    Entity<component::SelectState> owner = component::SelectState::New(&app);
    Listener live = ListenTo(owner, &component::SelectState::OnMouseDownOut);
    El* enabled =
        gpui::Select::New(&cx, StrL("enabled"), true, false,
                          StrL("Programming language"), live, StrL("Rust"));
    // Open, so the expanded assertion below says something about `disabled`
    // rather than about the default open state: a disabled control still
    // reports the state it is in.
    El* disabled = gpui::Select::New(&cx, StrL("disabled"), true, true, Str{},
                                     live, Str{});
    utassert(StrEq(enabled->accessibility.label, StrL("Programming language")));
    utassert(StrEq(enabled->accessibility.value, StrL("Rust")));
    utassert(enabled->accessibility.hasExpanded && enabled->accessibility
                                                       .expanded);
    utassert(disabled->accessibility.hasExpanded && disabled->accessibility
                                                        .expanded);
    utassert(enabled->accessibilityDefault.IsValid());
    utassert(!disabled->accessibilityDefault.IsValid());
    utassert(enabled->accessibility.expandCollapse);
    utassert(!disabled->accessibility.expandCollapse);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

// select.rs: Expand and Collapse are offered with Click. Only the action
// that changes the current state runs, and a duplicate waits for the next
// frame. Click still runs every time.
struct ExpandCount {
    int n = 0;
    static void OnOpen(ExpandCount* self, Ctx*, const ClickEvent*) {
        self->n++;
    }
};

static const AccessibilityNode* ComboBoxNode(const Window* win) {
    for (const AccessibilityNode& node : win->accessibility) {
        if (node.info.role == AccessibilityRole::ComboBox) return &node;
    }
    return nullptr;
}

static void ExpandAndCollapseChangeTheStateOnce() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    auto count = EntityNewState<ExpandCount>(&app);
    Listener live = ListenTo(count, &ExpandCount::OnOpen);
    El* closed =
        gpui::Select::New(&cx, StrL("closed"), false, false, {}, live, {});
    AccessibilityCollect(closed, &win->accessibility);
    const AccessibilityNode* node = ComboBoxNode(win);
    utassert(node);
    if (node) {
        utassert(node->actions & AccessibilityActionDefault);
        utassert(node->actions & AccessibilityActionExpand);
        utassert(node->actions & AccessibilityActionCollapse);
        uint32_t id = node->id;
        utassert(
            WindowAccessibilityPerform(win, id, AccessibilityAction::Expand));
        utassert(
            WindowAccessibilityPerform(win, id, AccessibilityAction::Expand));
        utassert(
            WindowAccessibilityPerform(win, id, AccessibilityAction::Collapse));
        utassert(count.Get(&app)->n == 1);
        utassert(
            WindowAccessibilityPerform(win, id, AccessibilityAction::Default));
        utassert(
            WindowAccessibilityPerform(win, id, AccessibilityAction::Default));
        utassert(count.Get(&app)->n == 3);
    }
    El* open = gpui::Select::New(&cx, StrL("open"), true, false, {}, live, {});
    AccessibilityCollect(open, &win->accessibility);
    node = ComboBoxNode(win);
    utassert(node);
    if (node) {
        int before = count.Get(&app)->n;
        uint32_t id = node->id;
        utassert(
            WindowAccessibilityPerform(win, id, AccessibilityAction::Collapse));
        utassert(
            WindowAccessibilityPerform(win, id, AccessibilityAction::Collapse));
        utassert(
            WindowAccessibilityPerform(win, id, AccessibilityAction::Expand));
        utassert(count.Get(&app)->n == before + 1);
    }
    El* disabled =
        gpui::Select::New(&cx, StrL("disabled"), false, true, {}, live, {});
    AccessibilityCollect(disabled, &win->accessibility);
    node = ComboBoxNode(win);
    utassert(node);
    if (node) {
        utassert(!(node->actions & AccessibilityActionDefault));
        utassert(!(node->actions & AccessibilityActionExpand));
        utassert(!(node->actions & AccessibilityActionCollapse));
        utassert(!WindowAccessibilityPerform(win, node->id,
                                             AccessibilityAction::Expand));
    }
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

// combobox.rs names_the_root_and_reports_its_value. The name and the
// committed value are the ones the combobox was given, on the combo-box root.
static void ComboboxNamesTheRootAndReportsItsValue() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    El* box = gpui::Combobox::New(&cx, StrL("combobox"), false, false,
                                  StrL("Fruit"), {}, StrL("Apple"));
    utassert(box->accessibility.role == AccessibilityRole::ComboBox);
    utassert(StrEq(box->accessibility.label, StrL("Fruit")));
    utassert(StrEq(box->accessibility.value, StrL("Apple")));
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

// component select.rs:
// test_select_accessibility_value_tracks_placeholder_and_selection. The value
// is the committed selection with its prefix, or the placeholder; filtering
// the list does not move it.
static void SelectAccessibilityValueTracksPlaceholderAndSelection() {
    using namespace gpui::component;
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};

    Entity<SelectState> state = SelectState::New(&app);
    SelectState* s = state.Get(&app);
    s->Searchable(true);
    SearchableItem items[] = {{StrL("Rust"), StrL("rust")},
                              {StrL("Go"), StrL("go")}};
    auto render = [&](Str prefix, bool placeholder) {
        component::Select* select =
            component::Select::New(&cx, StrL("language"), state)
                ->Items(items, 2)
                ->AccessibilityLabel(StrL("Programming language"));
        if (placeholder) select->Placeholder(StrL("Choose a language"));
        if (prefix.s) select->TitlePrefix(prefix);
        El* root = FindRole(select->IntoEl(), AccessibilityRole::ComboBox);
        utassert(root != nullptr);
        return root ? root->accessibility.value : Str{};
    };
    utassert(StrEq(render(Str{}, true), StrL("Choose a language")));

    s->SetSelectedValue(StrL("rust"), &cx);
    utassert(StrEq(render(Str{}, true), StrL("Rust")));

    // Filtering changes the available rows, not the committed value.
    SearchableListSearch(&s->state, items, 2, StrL("Go"));
    utassert(len(s->state.matches) == 1);
    utassert(StrEq(render(Str{}, true), StrL("Rust")));

    utassert(StrEq(render(StrL("Language: "), true), StrL("Language: Rust")));

    s->SetSelectedIndex(nullptr, &cx);
    utassert(StrEq(render(Str{}, true), StrL("Choose a language")));
    utassert(StrEq(render(Str{}, false), Tr("Select.placeholder")));

    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

static bool SelectTreeHas(El* e, Str text, Str label) {
    if (!e) return false;
    if ((text.s && StrEq(e->text, text)) ||
        (label.s && StrEq(e->accessibility.label, label))) {
        return true;
    }
    for (El* child = e->first; child; child = child->next) {
        if (SelectTreeHas(child, text, label)) return true;
    }
    return false;
}

// select.rs the_trigger_stays_on_the_committed_value_while_searching.
// The popup can highlight another row, but the trigger and its clear
// button stay on the committed value.
static void TheTriggerStaysOnTheCommittedValueWhileSearching() {
    using namespace gpui::component;
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    Entity<SelectState> state = SelectState::New(&app);
    SelectState* s = state.Get(&app);
    s->Searchable(true);
    SearchableItem items[] = {
        {StrL("A"), StrL("a")},
        {StrL("B"), StrL("b")},
        {StrL("C"), StrL("c")},
    };
    s->SetItems(items, 3);
    s->SetSelectedValue(StrL("b"), &cx);
    s->SetOpen(true, &cx);

    auto draw = [&]() {
        return component::Select::New(&cx, StrL("choice"), state)
            ->Items(items, 3)
            ->Cleanable(true)
            ->IntoEl();
    };
    El* open = draw();
    utassert(SelectTreeHas(open, StrL("B"), {}));
    utassert(SelectTreeHas(open, {}, Tr("Input.Clear")));

    SearchableListSearch(&s->state, items, 3, StrL("A"));
    s->state.list.selected = len(s->state.matches) > 0 ? 0 : -1;
    El* filtered = draw();
    utassert(SelectTreeHas(filtered, StrL("B"), {}));
    utassert(SelectTreeHas(filtered, {}, Tr("Input.Clear")));

    SearchableListSearch(&s->state, items, 3, StrL("zzz"));
    s->state.list.selected = -1;
    El* none = draw();
    utassert(SelectTreeHas(none, StrL("B"), {}));
    utassert(SelectTreeHas(none, {}, Tr("Input.Clear")));

    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

struct ComboboxNotifyProbe {
    int calls = 0;

    static void OnNotify(ComboboxNotifyProbe* self, Ctx*, const EntityId*) {
        self->calls++;
    }
};

// select.rs test_select_clearing_the_selection_notifies. The trigger shows the
// selection, so clearing it from code repaints the select.
static void ClearingTheSelectionNotifiesTheSelect() {
    using namespace gpui::component;
    App app;
    auto state = SelectState::New(&app);
    Ctx cx = {&app, nullptr, nullptr, state.id};
    SelectState* s = state.Get(&app);
    const SearchableItem items[] = {{StrL("Rust"), StrL("Rust")},
                                    {StrL("Go"), StrL("Go")}};
    s->SetItems(items, dimofi(items));
    IndexPath go = IndexPathNew(1);
    s->SetSelectedIndex(&go, &cx);
    auto probe = EntityNewState<ComboboxNotifyProbe>(&app);
    ObserveTo(&app, state, probe, &ComboboxNotifyProbe::OnNotify);
    int* calls = &probe.Get(&app)->calls;
    s->SetSelectedIndex(nullptr, &cx);
    utassert(*calls == 1 && len(s->SelectedValue()) == 0);
    s->SetSelectedIndex(&go, &cx);
    s->SetSelectedValue(StrL("Zig"), &cx);
    utassert(*calls == 3 && len(s->SelectedValue()) == 0);
    EntityDropAll(&app);
}

// combobox.rs: test_remove_selected_index_notifies.
static void RemovingASelectedIndexNotifiesTheCombobox() {
    using namespace gpui::component;
    App app;
    auto state = ComboboxState::New(&app);
    Ctx cx = {&app, nullptr, nullptr, state.id};
    ComboboxState* combo = state.Get(&app);
    const SearchableListItem items[] = {
        {StrL("React"), StrL("react")},
        {StrL("Vue"), StrL("vue")},
        {StrL("Angular"), StrL("angular")},
    };
    combo->SetItems(items, dimofi(items));
    combo->Multiple(true);
    const IndexPath initial[] = {IndexPathNew(0), IndexPathNew(1)};
    combo->SetSelectedIndices(initial, dimofi(initial), &cx);
    auto probe = EntityNewState<ComboboxNotifyProbe>(&app);
    ObserveTo(&app, state, probe, &ComboboxNotifyProbe::OnNotify);
    utassert(combo->RemoveSelectedIndex(IndexPathNew(0), &cx));
    utassert(probe.Get(&app)->calls == 1);
    utassert(!combo->RemoveSelectedIndex(IndexPathNew(0), &cx));
    utassert(probe.Get(&app)->calls == 1);
    EntityDropAll(&app);
}

// combobox.rs test_combo_box_confirms_when_it_closes_on_blur. Moving the
// focus away closes the popup, and closing confirms. So does Escape.
static void AComboboxConfirmsWhenItClosesOnBlur() {
    using namespace gpui::component;
    for (bool searchable : {false, true}) {
        App app;
        Window* win = new Window();
        win->app = &app;
        auto state = ComboboxState::New(&app);
        Ctx cx = {&app, win, nullptr, state.id};
        ComboboxState* s = state.Get(&app);
        const SearchableListItem items[] = {
            {StrL("React"), StrL("React")},
            {StrL("Vue"), StrL("Vue")},
            {StrL("Angular"), StrL("Angular")},
        };
        s->SetItems(items, dimofi(items));
        s->Multiple(true)->Searchable(searchable);
        IndexPath vue = IndexPathNew(1);
        s->SetSelectedIndices(&vue, 1, &cx);
        s->WatchBlur(win);
        auto sink = EntityNewState<ComboboxEventSink>(&app);
        SubscribeTo(&app, state, sink, &ComboboxEventSink::OnEvent);
        ComboboxEventSink* heard = sink.Get(&app);

        FocusHandle elsewhere = FocusHandleNew(&app);
        s->SetOpen(true, &cx);
        utassert(s->state.open && heard->confirms == 0);
        FocusHandleFocus(win, elsewhere);
        utassert(!s->state.open);
        utassert(heard->confirms == 1 && heard->lastCount == 1);
        utassert(StrEq(heard->first, StrL("Vue")));
        utassert(FocusHandleIsFocused(win, elsewhere));

        // Leaving a closed combobox closes nothing.
        s->Focus(win);
        FocusHandleFocus(win, elsewhere);
        utassert(heard->confirms == 1);

        s->SetOpen(true, &cx);
        ActionEvent escape = {};
        escape.action = action::Cancel();
        SearchableListState::OnAction(s->List(), &cx, &escape);
        utassert(!s->state.open && heard->confirms == 2);
        delete win;
        EntityDropAll(&app);
    }
}

// combobox.rs replacing_items_reconciles_the_selection_and_snapshot.
static void ReplacingItemsReconcilesTheSelectionAndSnapshot() {
    using namespace gpui::component;
    App app;
    Window* win = new Window();
    win->app = &app;
    Ctx cx = {&app, win, nullptr, {}};
    auto state = ComboboxState::New(&app);
    ComboboxState* s = state.Get(&app);
    s->Multiple(true);
    SearchableListItem first[] = {
        {StrL("main"), StrL("main")},
        {StrL("topic"), StrL("topic")},
        {StrL("release"), StrL("release")},
    };
    s->SetItems(first, 3);
    IndexPath topic = IndexPathNew(1);
    s->SetSelectedIndices(&topic, 1, &cx);
    s->state.list.selected = 1;

    SearchableListItem second[] = {
        {StrL("release"), StrL("release")},
        {StrL("main"), StrL("main")},
        {StrL("topic"), StrL("topic")},
    };
    s->SetItems(second, 3);
    utassert(base::StrEq(s->SelectedValue(), StrL("topic")));
    utassert(len(s->state.selected) == 1 && s->state.selected[0] == 2);
    utassert(s->state.list.selected == 2);
    utassert(len(s->selectionSnapshot) == 1 && s->selectionSnapshot[0] == 2);

    SearchableListItem third[] = {{StrL("other"), StrL("other")}};
    s->SetItems(third, 1);
    utassert(!s->SelectedValue().s);
    utassert(len(s->state.selected) == 0);
    utassert(len(s->selectionSnapshot) == 0);

    delete win;
    EntityDropAll(&app);
}

// select.rs space_opens_and_confirms_a_non_searchable_select.
static void SpaceOpensAndConfirmsANonSearchableSelect() {
    utassert(ForChord("space", false, false) == SelectAction::Open);
    utassert(ForChord("space", true, false) == SelectAction::Confirm);
}

// select.rs space_in_a_select_search_input_remains_text. The binding's
// context is Select && !Input, so a focused search field does not take it.
static void SpaceInASelectSearchInputRemainsText() {
    SelectInitKeys();
    KeyChord chord = {};
    utassert(KeyChordParse(Str("space"), &chord));
    uint32_t input = KeyContextOf(StrL("Input"));
    uint32_t select = KeyContextOf(SelectContext());
    uint32_t stack[] = {input, select};
    utassert(KeymapMatch(chord, stack, 2).action == 0);
}

// select.rs confirm_is_consumed_when_opening_and_accepting. A handled
// confirm does not propagate to a parent. A disabled select still does,
// because it never claims the key.
static void ConfirmIsConsumedWhenOpeningAndAccepting() {
    using namespace gpui::component;
    App app;
    Window* win = new Window();
    win->app = &app;
    Ctx cx = {&app, win, nullptr, {}};
    Entity<SelectState> state = SelectState::New(&app);
    SelectState* s = state.Get(&app);
    SearchableItem items[] = {{StrL("Main"), StrL("main")}};
    s->SetItems(items, 1);

    ActionEvent ev = {};
    ev.action = action::Confirm();
    SearchableListState::OnAction(&s->state, &cx, &ev);
    utassert(!ev.propagate);
    utassert(s->state.open);

    ev.propagate = false;
    s->state.list.selected = 0;
    SearchableListState::OnAction(&s->state, &cx, &ev);
    utassert(!ev.propagate);
    utassert(!s->state.open);

    delete win;
    EntityDropAll(&app);
}

// select.rs replacing_items_reconciles_the_cursor_and_selection.
static void ReplacingItemsReconcilesTheCursorAndSelection() {
    using namespace gpui::component;
    App app;
    Window* win = new Window();
    win->app = &app;
    Ctx cx = {&app, win, nullptr, {}};
    Entity<SelectState> state = SelectState::New(&app);
    SelectState* s = state.Get(&app);
    SearchableItem first[] = {
        {StrL("main"), StrL("main")},
        {StrL("topic"), StrL("topic")},
        {StrL("release"), StrL("release")},
    };
    s->SetItems(first, 3);
    IndexPath zero = IndexPathNew(0);
    s->SetSelectedIndex(&zero, &cx);
    // The list cursor moves on its own. The committed value stays main.
    s->state.list.selected = 1;

    SearchableItem second[] = {
        {StrL("release"), StrL("release")},
        {StrL("main"), StrL("main")},
        {StrL("topic"), StrL("topic")},
    };
    s->SetItems(second, 3);
    IndexPath cursor;
    utassert(s->SelectedIndex(&cursor));
    utassert(cursor == IndexPathNew(2));
    utassert(base::StrEq(s->SelectedValue(), StrL("main")));
    utassert(len(s->state.selected) == 1 && s->state.selected[0] == 1);

    SearchableItem third[] = {
        {StrL("main"), StrL("main")},
        {StrL("replacement"), StrL("replacement")},
    };
    s->SetItems(third, 2);
    utassert(!s->SelectedIndex(nullptr));
    utassert(base::StrEq(s->SelectedValue(), StrL("main")));

    SearchableItem fourth[] = {
        {StrL("replacement"), StrL("replacement")},
        {StrL("other"), StrL("other")},
    };
    s->SetItems(fourth, 2);
    utassert(!s->SelectedValue().s);
    utassert(len(s->state.selected) == 0);

    delete win;
    EntityDropAll(&app);
}

// select.rs disabled_items_cannot_be_confirmed. A disabled row does not
// close the menu; an enabled one does.
static void DisabledItemsCannotBeConfirmed() {
    using namespace gpui::component;
    App app;
    Window* win = new Window();
    win->app = &app;
    Ctx cx = {&app, win, nullptr, {}};
    Entity<SelectState> state = SelectState::New(&app);
    SelectState* s = state.Get(&app);
    SearchableItem items[] = {{StrL("Main"), StrL("main")}};
    items[0].disabled = true;
    s->SetItems(items, 1);
    s->SetOpen(true, &cx);
    s->state.list.selected = 0;
    ActionEvent ev = {};
    ev.action = action::Confirm();
    SearchableListState::OnAction(&s->state, &cx, &ev);
    utassert(s->state.open);

    items[0].disabled = false;
    ev.propagate = false;
    SearchableListState::OnAction(&s->state, &cx, &ev);
    utassert(!s->state.open);

    delete win;
    EntityDropAll(&app);
}

// select.rs the_list_passes_over_a_disabled_option. A click on it is ignored
// and the arrow keys pass over it, so the highlight never lands on an option
// that cannot be chosen.
static void TheListPassesOverADisabledOption() {
    using namespace gpui::component;
    App app;
    Window* win = new Window();
    win->app = &app;
    Ctx cx = {&app, win, nullptr, {}};
    Entity<SelectState> state = SelectState::New(&app);
    SelectState* s = state.Get(&app);
    SearchableItem items[] = {
        {StrL("a"), StrL("a")}, {StrL("b"), StrL("b")}, {StrL("c"), StrL("c")}};
    items[1].disabled = true;
    s->SetItems(items, 3);
    s->SetSelectedIndex(0, &cx);
    s->SetOpen(true, &cx);
    ListState& list = s->state.list;
    for (int row = 0; row < 3; row++) {
        utassert(list.itemDisabled(list.itemDisabledData, IndexPathNew(row)) ==
                 (row == 1));
    }

    ActionEvent ev = {};
    ev.action = action::SelectDown();
    SearchableListState::OnAction(&s->state, &cx, &ev);
    utassert(list.selected == 2);
    SearchableListState::OnRowClick(&s->state, &cx, nullptr, 1);
    utassert(list.selected == 2 && s->state.open);
    ev.action = action::SelectUp();
    SearchableListState::OnAction(&s->state, &cx, &ev);
    utassert(list.selected == 0);

    delete win;
    EntityDropAll(&app);
}

struct SelectMenuSideView {
    Entity<component::SelectState> select;
    InputState query;
    component::SearchableItem items[40];
    bool bottom = false;

    static El* Render(SelectMenuSideView* self, Ctx* cx) {
        return Div(cx->a)
            ->SizeFull()
            ->PadT(self->bottom ? 330.f : 8.f)
            ->Child(component::Select::New(cx, StrL("picker"), self->select)
                        ->Items(self->items, dimof(self->items))
                        ->Searchable(&self->query, {})
                        ->W(200)
                        ->IntoEl());
    }
};

// select.rs opening_the_menu_reveals_the_selected_item.
static void OpeningTheMenuRevealsTheSelectedItem() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<SelectMenuSideView>(app);
    auto* view = entity.Get(app);
    view->select = component::SelectState::New(app);
    for (int i = 0; i < dimofi(view->items); i++) {
        Str name = i == 30 ? StrL("Item 30") : StrL("Other");
        view->items[i].title = name;
        view->items[i].value = name;
    }
    Window* win = TestWindowOpen(app, entity, 400, 420);
    auto* state = view->select.Get(app);
    Ctx cx = {app, win, win->frameArena, view->select.id};
    state->SetSelectedIndex(30, &cx);
    state->Focus(win);
    TestDraw(win);
    TestSimulateKeystrokes(win, "down");
    for (int i = 0; i < 3; i++) TestDraw(win);
    utassert(state->state.open);
    bool visible = false;
    for (const auto& node : win->accessibility) {
        if (node.info.role == AccessibilityRole::ListBoxOption &&
            StrEq(node.info.label, StrL("Item 30")) && node.bounds.h > 0) {
            visible = true;
            break;
        }
    }
    utassert(visible);
    TestAppFree(app);
}

// select.rs the_menu_side_is_recorded_on_open_and_reset_on_close and
// list/list.rs hold_items_height_keeps_the_list_height_when_items_shrink.
static void SelectMenuKeepsItsOpeningSideAndHoldsHeightAbove() {
    for (bool bottom : {false, true}) {
        App* app = TestAppNew();
        component::Init(app);
        auto host = EntityNew<SelectMenuSideView>(app);
        auto* view = host.Get(app);
        view->select = component::SelectState::New(app);
        view->bottom = bottom;
        for (int i = 0; i < dimofi(view->items); i++) {
            view->items[i].title = i == 0 ? StrL("Unique") : StrL("Option");
        }
        Window* win = TestWindowOpen(app, host, 400, 420, 1);
        auto* state = view->select.Get(app);
        Ctx cx = {app, win, win->frameArena, view->select.id};
        auto listHeight = [&] {
            for (const auto& node : win->accessibility) {
                if (node.info.role == AccessibilityRole::ListBox)
                    return node.bounds.h;
            }
            return 0.f;
        };
        state->SetOpen(true, &cx);
        TestDraw(win);
        // Measure the settled menu after its first fit beside the trigger.
        TestDraw(win);
        int8_t side = (int8_t)(bottom ? Placement::Top : Placement::Bottom);
        utassert(state->state.menuPlacement == side);
        float height = listHeight();
        utassert(height > 100);
        InputSetValue(&view->query, StrL("Unique"));
        TestDraw(win);
        utassert(state->state.menuPlacement == side);
        if (bottom) {
            utassertnear(listHeight(), height);
        } else {
            utassert(listHeight() > 0 && listHeight() < height);
        }
        state->SetOpen(false, &cx);
        utassert(state->state.menuPlacement == -1);
        utassertnear(state->state.heldItemsHeight, 0.f);
        TestAppFree(app);
    }
}

struct ShortDropdownView {
    Entity<component::SelectState> select;
    Entity<component::ComboboxState> combobox;
    component::SearchableItem items[40];
    char titles[40][16];

    static El* Render(ShortDropdownView* self, Ctx* cx) {
        El* picker;
        if (self->combobox.IsValid()) {
            picker =
                component::Combobox::New(cx, StrL("short-menu"), self->combobox)
                    ->Items(self->items, dimof(self->items))
                    ->W(240)
                    ->IntoEl();
        } else {
            picker =
                component::Select::New(cx, StrL("short-menu"), self->select)
                    ->Items(self->items, dimof(self->items))
                    ->W(240)
                    ->IntoEl();
        }
        return Div(cx->a)->PadT(130)->W(240)->Child(picker);
    }
};

static void ShortDropdownFitsBesideItsTrigger(bool combobox,
                                              bool beyondWindow = true) {
    App* app = TestAppNew();
    SetPopupsBeyondWindow(beyondWindow, app);
    component::Init(app);
    auto view = EntityNew<ShortDropdownView>(app);
    auto* host = view.Get(app);
    for (int i = 0; i < dimofi(host->items); i++) {
        snprintf(host->titles[i], sizeof(host->titles[i]), "Item %d", i);
        host->items[i].title = host->items[i].value = Str(host->titles[i]);
    }
    if (combobox) {
        host->combobox = component::ComboboxState::New(app);
        host->combobox.Get(app)->Searchable(true);
    } else {
        host->select = component::SelectState::New(app);
        host->select.Get(app)->Searchable(true);
    }
    Window* win = TestWindowOpen(app, view, 600, 300, 1);
    Ctx cx = {app, win};
    component::SearchableListState* list;
    Bounds trigger;
    if (combobox) {
        auto* state = host->combobox.Get(app);
        cx.self = host->combobox.id;
        state->SetOpen(true, &cx);
        trigger = state->bounds;
        list = state->List();
    } else {
        auto* state = host->select.Get(app);
        cx.self = host->select.id;
        state->SetOpen(true, &cx);
        trigger = state->state.triggerBounds;
        list = state->List();
    }
    TestDraw(win);
    TestAdvanceClock(app, 151);
    TestDraw(win);
    utassert(list->menuPlacement == (int8_t)Placement::Bottom);
    utassert(list->menuItemsMaxH > 0);
    Bounds placed = {};
    for (const auto& node : win->accessibility) {
        if (node.info.role == AccessibilityRole::ListBox) {
            placed = node.bounds;
            break;
        }
    }
    utassert(placed.h > 0);
    utassert(placed.y >= trigger.Bottom() + 5.f);
    utassert(placed.Bottom() >= 291.f && placed.Bottom() <= 293.f);
    TestAppFree(app);
}

// select.rs a_list_without_room_on_either_side_is_shortened_beside_its_trigger.
static void AListWithoutRoomOnEitherSideIsShortenedBesideItsTrigger() {
    ShortDropdownFitsBesideItsTrigger(false);
}

// combobox.rs a_list_without_room_on_either_side_is_shortened_beside_the_field.
static void AListWithoutRoomOnEitherSideIsShortenedBesideTheField() {
    ShortDropdownFitsBesideItsTrigger(true);
}

// select.rs a_list_kept_in_its_window_is_shortened_to_the_window.
static void AListKeptInItsWindowIsShortenedToTheWindow() {
    ShortDropdownFitsBesideItsTrigger(false, false);
}

// A delegate's items are flattened for the open list. SearchableListSearch
// keeps a pointer to them that the next frame reads (the trigger's title),
// so they must not live on the frame arena that frame starts by resetting.
struct DelegateSelectView {
    Entity<component::SelectState> select;
    component::SearchableItem items[3];
    bool starred = false;

    static El* StarredItem(void*, Ctx* cx, IndexPath,
                           const component::SearchableItem* item) {
        return Div(cx->a)
            ->FlexRow()
            ->Child(TextEl(cx->a, StrL("\u2605")))
            ->Child(TextEl(cx->a, item->title));
    }

    static El* Render(DelegateSelectView* self, Ctx* cx) {
        auto delegate = component::SearchableListDelegate::Items(
            self->items, dimof(self->items));
        auto* select =
            component::Select::New(cx, StrL("delegate-picker"), self->select)
                ->W(200);
        if (self->starred) {
            delegate.renderItemContent = &StarredItem;
            select->Items(self->items, dimof(self->items));
        }
        return Div(cx->a)->SizeFull()->Child(select->Delegate(delegate)
                                                 ->IntoEl());
    }
};

static void ADelegateSelectKeepsItsItemsAcrossFrames() {
    App* app = TestAppNew();
    component::Init(app);
    auto host = EntityNew<DelegateSelectView>(app);
    auto* view = host.Get(app);
    view->select = component::SelectState::New(app);
    view->items[0].title = StrL("Alpha");
    view->items[1].title = StrL("Beta");
    view->items[2].title = StrL("Gamma");
    Window* win = TestWindowOpen(app, host, 400, 300, 1);
    auto* state = view->select.Get(app);
    Ctx cx = {app, win, win->frameArena, view->select.id};
    state->SetOpen(true, &cx);
    TestDraw(win);
    const component::SearchableListState& list = state->state;
    utassert(list.nItems == 3);
    utassert(list.items == list.delegateItems.els);
    TestDraw(win);
    utassert(list.items && base::StrEq(list.items[1].title, StrL("Beta")));
    TestAppFree(app);
}

// Options as tall as their lines, or titles that wrap.
struct TallSelectView {
    Entity<component::SelectState> select;
    InputState query;
    component::SearchableItem items[4];
    int lines[4] = {};
    int n = 0;
    float width = 200;
    bool variable = true;
    bool custom = true;

    static El* Content(void* user, Ctx* cx, IndexPath,
                       const component::SearchableListItem* item) {
        auto* self = (TallSelectView*)user;
        int ix = 0;
        while (ix < self->n &&
               !base::StrEq(self->items[ix].title, item->title)) {
            ix++;
        }
        El* col = Div(cx->a)->FlexCol();
        for (int i = 0; ix < self->n && i < self->lines[ix]; i++) {
            col->Child(Div(cx->a)->H(20)->Child(TextEl(cx->a, item->title)));
        }
        return col;
    }

    static El* Render(TallSelectView* self, Ctx* cx) {
        auto* select =
            component::Select::New(cx, StrL("tall-picker"), self->select)
                ->Items(self->items, self->n)
                ->Searchable(&self->query, {})
                ->VariableItemHeight(self->variable)
                ->W(self->width);
        if (self->custom) {
            auto delegate =
                component::SearchableListDelegate::Items(self->items, self->n);
            delegate.user = self;
            delegate.renderItemContent = &Content;
            select->Delegate(delegate);
        }
        return Div(cx->a)->SizeFull()->Child(select->IntoEl());
    }
};

static int OptionHeights(Window* win, float* out, int cap) {
    int n = 0;
    for (const AccessibilityNode& node : win->accessibility) {
        if (node.info.role == AccessibilityRole::ListBoxOption && n < cap) {
            out[n++] = node.bounds.h;
        }
    }
    return n;
}

// select.rs variable_item_height_sizes_each_item_to_its_content.
static void VariableItemHeightSizesEachItemToItsContent() {
    App* app = TestAppNew();
    component::Init(app);
    auto host = EntityNew<TallSelectView>(app);
    auto* view = host.Get(app);
    view->select = component::SelectState::New(app);
    const Str titles[] = {StrL("Item 0"), StrL("Item 1"), StrL("Item 2"),
                          StrL("Item 3")};
    const int lines[] = {2, 3, 1, 3};
    view->n = 4;
    for (int i = 0; i < 4; i++) {
        view->items[i].title = view->items[i].value = titles[i];
        view->lines[i] = lines[i];
    }
    Window* win = TestWindowOpen(app, host, 400, 600, 1);
    float heights[8] = {};
    TestDraw(win);
    utassert(OptionHeights(win, heights, 8) == 0);
    auto* state = view->select.Get(app);
    Ctx cx = {app, win, win->frameArena, view->select.id};
    state->SetOpen(true, &cx);
    TestAdvanceClock(app, 200);
    TestDraw(win);
    // Medium rows pad 4px above and below their content.
    utassert(OptionHeights(win, heights, 8) == 4);
    for (int i = 0; i < 4; i++) {
        utassertnear(heights[i], 8.f + 20.f * (float)lines[i]);
    }

    InputSetValue(&view->query, StrL("Item 2"));
    TestDraw(win);
    utassert(OptionHeights(win, heights, 8) == 1);
    utassertnear(heights[0], 28.f);

    // New items of the same count have their own heights.
    InputSetValue(&view->query, Str());
    const int next[] = {1, 1, 3, 2};
    for (int i = 0; i < 4; i++) view->lines[i] = next[i];
    TestDraw(win);
    utassert(OptionHeights(win, heights, 8) == 4);
    for (int i = 0; i < 4; i++) {
        utassertnear(heights[i], 8.f + 20.f * (float)next[i]);
    }
    TestAppFree(app);
}

// select.rs variable_item_height_wraps_text_at_the_menu_width.
static void VariableItemHeightWrapsTextAtTheMenuWidth() {
    App* app = TestAppNew();
    component::Init(app);
    auto host = EntityNew<TallSelectView>(app);
    auto* view = host.Get(app);
    view->select = component::SelectState::New(app);
    view->custom = false;
    view->n = 2;
    view->items[0].title = view->items[0].value = StrL("short");
    view->items[1].title = view->items[1].value =
        StrL("a long description of this option that needs several lines");
    Window* win = TestWindowOpen(app, host, 600, 400, 1);
    TestDraw(win);
    auto* state = view->select.Get(app);
    Ctx cx = {app, win, win->frameArena, view->select.id};
    state->SetOpen(true, &cx);
    TestAdvanceClock(app, 200);
    TestDraw(win);
    float narrow[2] = {}, wide[2] = {}, cut[2] = {};
    utassert(OptionHeights(win, narrow, 2) == 2);
    utassert(narrow[1] > narrow[0] * 1.5f);

    view->width = 400;
    // The menu takes the width the trigger was last laid out at.
    TestDraw(win);
    TestDraw(win);
    utassert(OptionHeights(win, wide, 2) == 2);
    utassert(wide[1] < narrow[1]);

    // Without it the text is truncated to one line.
    view->width = 200;
    view->variable = false;
    TestDraw(win);
    TestDraw(win);
    utassert(OptionHeights(win, cut, 2) == 2);
    utassertnear(cut[1], cut[0]);
    TestAppFree(app);
}

// The list an open select shows takes Home and End, as Rust's own ListState
// does under the select's key context.
static void HomeAndEndMoveTheHighlightOfAnOpenSelect() {
    App* app = TestAppNew();
    component::Init(app);
    auto host = EntityNew<DelegateSelectView>(app);
    auto* view = host.Get(app);
    view->select = component::SelectState::New(app);
    view->starred = true;
    const Str titles[] = {StrL("Alpha"), StrL("Beta"), StrL("Gamma")};
    for (int i = 0; i < dimofi(titles); i++) {
        view->items[i].title = titles[i];
        view->items[i].value = titles[i];
    }
    Window* win = TestWindowOpen(app, host, 400, 300, 1);
    auto* state = view->select.Get(app);
    state->Focus(win);
    TestDraw(win);
    TestSimulateKeystrokes(win, "down");
    TestDraw(win);
    utassert(state->state.open);
    TestSimulateKeystrokes(win, "end");
    utassert(state->state.list.selected == 2);
    TestDraw(win);
    TestSimulateKeystrokes(win, "home");
    utassert(state->state.list.selected == 0);
    TestDraw(win);
    TestSimulateKeystrokes(win, "down enter");
    utassert(!state->state.open);
    utassert(StrEq(state->SelectedValue(), StrL("Beta")));
    TestAppFree(app);
}

// select.rs: the_popup_rows_are_named_after_their_titles. Searchable rows
// carry the platform's listbox option role in the C++ port.
static void ThePopupRowsAreNamedAfterTheirTitles() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<DelegateSelectView>(app);
    auto* view = entity.Get(app);
    view->select = component::SelectState::New(app);
    view->starred = true;
    const Str titles[] = {StrL("Rust"), StrL("Go"), StrL("C++")};
    for (int i = 0; i < dimofi(titles); i++) {
        view->items[i].title = titles[i];
        view->items[i].value = titles[i];
    }
    Window* win = TestWindowOpen(app, entity, 400, 300);
    auto* state = view->select.Get(app);
    Ctx cx = {app, win, win->frameArena, view->select.id};
    state->SetSelectedIndex(1, &cx);
    state->SetOpen(true, &cx);
    TestAdvanceClock(app, 200);
    TestDraw(win);

    Bounds rust = {};
    int rows = 0;
    for (const AccessibilityNode& node : win->accessibility) {
        if (node.info.role != AccessibilityRole::ListBoxOption) continue;
        utassert(rows < dimofi(titles) && StrEq(node.info.label, titles[rows]));
        utassert(bool(node.info.selected) == (rows == 1));
        if (StrEq(node.info.label, StrL("Rust"))) rust = node.bounds;
        rows++;
    }
    utassert(rows == dimofi(titles));
    utassert(rust.w > 0);
    TestSimulateClick(win, {rust.CenterX(), rust.CenterY()});
    utassert(StrEq(state->SelectedValue(), StrL("Rust")));
    TestAppFree(app);
}

struct SelectOverdrawView {
    struct RowProbe {
        Bounds bounds;
        Bounds mask;
        int clickId;
    };

    Entity<component::SelectState> select;
    component::SearchableItem items[30];
    char titles[30][12];
    RowProbe rows[30];
    int rowCount = 0;
    bool atBottom = false;

    static Rgba RowColor() { return Rgb(255, 0, 0); }

    static void CaptureRow(PaintCtx* paint, El* row, void* data) {
        auto* self = (SelectOverdrawView*)data;
        if (self->rowCount >= dimofi(self->rows)) return;
        Bounds mask = paint->hasHitMask
                          ? paint->hitMask
                          : Bounds{0, 0, paint->viewW, paint->viewH};
        self->rows[self->rowCount++] = {row->Bounds(), mask, row->clickId};
    }

    static El* Row(void* user, Ctx* cx, IndexPath,
                   const component::SearchableListItem* item, bool) {
        El* row = Div(cx->a)
                      ->W(kFill)
                      ->H(24)
                      ->Bg(RowColor())
                      ->Child(TextEl(cx->a, item->title));
        row->customUser = user;
        row->customPaint = &CaptureRow;
        return row;
    }

    static El* Render(SelectOverdrawView* self, Ctx* cx) {
        auto delegate = component::SearchableListDelegate::Items(
            self->items, dimofi(self->items));
        delegate.user = self;
        delegate.renderItem = &Row;
        return Div(cx->a)
            ->SizeFull()
            ->PadT(self->atBottom ? 330.f : 8.f)
            ->Child(
                component::Select::New(cx, StrL("painted-select"), self->select)
                    ->Delegate(delegate)
                    ->W(200)
                    ->MenuMaxH(160)
                    ->IntoEl());
    }
};

struct SelectOverdrawPaint {
    Bounds viewport;
    int count = 0;

    static void Visit(SelectOverdrawPaint* self,
                      const scene::PaintedShape& shape) {
        if (!RgbaEq(shape.color, SelectOverdrawView::RowColor())) return;
        self->count++;
        utassert(shape.visible.y >= self->viewport.y - 0.001f);
        utassert(shape.visible.Bottom() <= self->viewport.Bottom() + 0.001f);
    }
};

// select.rs the_popup_clips_the_virtual_list_overdraw. The C++ Select
// currently builds the rows eagerly, so the row probe records their actual
// paint bounds under the scroll clip instead of GPUI's virtual prepaint.
static void ThePopupClipsItsRows() {
    for (bool searchable : {false, true}) {
        for (bool atBottom : {false, true}) {
            App* app = TestAppNew();
            component::Init(app);
            auto view = EntityNew<SelectOverdrawView>(app);
            auto* self = view.Get(app);
            self->select = component::SelectState::New(app);
            self->atBottom = atBottom;
            auto* state = self->select.Get(app);
            state->Searchable(searchable);
            for (int i = 0; i < dimofi(self->items); i++) {
                snprintf(self->titles[i], sizeof(self->titles[i]), "Item %d",
                         i);
                self->items[i].title = self->items[i]
                                           .value = Str(self->titles[i]);
            }
            Window* win = TestWindowOpen(app, view, 400, 420, 1);
            Ctx cx = {app, win, win->frameArena, self->select.id};
            state->SetOpen(true, &cx);
            TestDraw(win);
            TestAdvanceClock(app, 151);
            self->rowCount = 0;
            scene::FrameBegin(&win->paint);
            TestDraw(win);
            scene::FrameEnd(&win->paint, nullptr);

            Placement side = atBottom ? Placement::Top : Placement::Bottom;
            utassert(state->state.menuPlacement == (int8_t)side);
            bool hasQuery = false;
            for (const InputState* input : win->paint.inputs) {
                if (input == &state->queryInput) hasQuery = true;
            }
            utassert(hasQuery == searchable);

            Bounds viewport;
            for (const ScrollRect& scroll : win->paint.scrolls) {
                if (scroll.contentH > scroll.bounds.h) {
                    viewport = scroll.bounds;
                    break;
                }
            }
            utassert(viewport.h > 0 && viewport.h <= 160);
            const SelectOverdrawView::RowProbe* lowest = nullptr;
            for (int i = 0; i < self->rowCount; i++) {
                const auto& row = self->rows[i];
                if (!lowest || row.bounds.y > lowest->bounds.y) lowest = &row;
            }
            utassert(lowest && lowest->bounds.y >= lowest->mask.Bottom());
            if (lowest) utassertnear(lowest->mask.Bottom(), viewport.Bottom());

            SelectOverdrawPaint paint = {viewport};
            scene::VisitPaintedShapes(
                &win->paint, MkFunc1(&SelectOverdrawPaint::Visit, &paint));
            utassert(paint.count > 0);

            int hitRows = 0;
            for (const HitRect& hit : win->paint.hits) {
                if (!hit.id || hit.bounds.w <= 0 || hit.bounds.h <= 0) continue;
                for (int i = 0; i < self->rowCount; i++) {
                    if (hit.id != self->rows[i].clickId) continue;
                    hitRows++;
                    utassert(hit.bounds.y >= viewport.y - 0.001f);
                    utassert(hit.bounds.Bottom() <= viewport.Bottom() + 0.001f);
                    break;
                }
            }
            utassert(hitRows > 0);
            TestAppFree(app);
        }
    }
}

// crates/component/tests/combobox_editor_semantics.rs. An editable combobox
// must expose one control to assistive technology.
struct EditorSemanticsHarness {
    Entity<component::ComboboxState> state = {};
    InputState editor;
    bool editable = false;

    static El* Trigger(Ctx* cx, void* data,
                       const component::ComboboxTriggerContext*) {
        auto* self = (EditorSemanticsHarness*)data;
        return component::Input::New(cx, StrL("editor"), &self->editor)
            ->IntoEl();
    }

    static El* Render(EditorSemanticsHarness* self, Ctx* cx) {
        static const component::SearchableItem items[] = {
            {StrL("Rust"), StrL("rust")}};
        auto* box = component::Combobox::New(cx, StrL("combobox"), self->state)
                        ->Items(items, 1);
        if (self->editable) {
            box->RenderTrigger(self, &EditorSemanticsHarness::Trigger);
        }
        return Div(cx->a)->SizeFull()->Child(box->IntoEl());
    }
};

static int CountRole(const Window* win, AccessibilityRole role,
                     const AccessibilityNode** found = nullptr) {
    int n = 0;
    for (const AccessibilityNode& node : win->accessibility) {
        if (node.info.role != role) continue;
        n++;
        if (found) *found = &node;
    }
    return n;
}

static void AnEditableTriggerOwnsTheComboBoxSemantics() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<EditorSemanticsHarness>(app);
    auto* self = view.Get(app);
    self->state = component::ComboboxState::New(app);
    self->editable = true;
    Window* win = TestWindowOpen(app, view, 640, 480);
    TestDraw(win);
    // One editable combo box, reporting the closed popup.
    const AccessibilityNode* node = nullptr;
    utassert(CountRole(win, AccessibilityRole::ComboBox) == 0);
    utassert(CountRole(win, AccessibilityRole::EditableComboBox, &node) == 1);
    utassert(node && node->info.hasExpanded && !node->info.expanded);
    utassert(node && (node->actions & AccessibilityActionExpand) &&
             (node->actions & AccessibilityActionSetValue));

    self->state.Get(app)->Focus(win);
    TestSimulateKeystrokes(win, "down");
    TestDraw(win);
    node = nullptr;
    utassert(self->state.Get(app)->state.open);
    utassert(CountRole(win, AccessibilityRole::EditableComboBox, &node) == 1);
    utassert(node && node->info.hasExpanded && node->info.expanded);
    utassert(CountRole(win, AccessibilityRole::ComboBox) == 0);

    // The editor's own Collapse closes the popup the way the root's did.
    if (node) {
        utassert(WindowAccessibilityPerform(win, node->id,
                                            AccessibilityAction::Collapse));
        utassert(!self->state.Get(app)->state.open);
    }
    TestAppFree(app);
}

// crates/component/tests/combobox_editor_semantics.rs
// a_presentational_editable_trigger_keeps_its_text.
struct PresentationalHarness {
    Entity<component::ComboboxState> state = {};
    InputState editor;

    static El* Trigger(Ctx* cx, void* data,
                       const component::ComboboxTriggerContext*) {
        auto* self = (PresentationalHarness*)data;
        return component::Input::New(cx, StrL("editor"), &self->editor)
            ->Role(AccessibilityRole::None)
            ->IntoEl();
    }

    static El* Render(PresentationalHarness* self, Ctx* cx) {
        static const component::SearchableItem items[] = {
            {StrL("Rust"), StrL("rust")}};
        return Div(cx->a)
            ->SizeFull()
            ->Child(component::Combobox::New(cx, StrL("combobox"), self->state)
                        ->Items(items, 1)
                        ->RenderTrigger(self, &PresentationalHarness::Trigger)
                        ->IntoEl());
    }
};

static void APresentationalEditableTriggerKeepsItsText() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<PresentationalHarness>(app);
    auto* self = view.Get(app);
    self->state = component::ComboboxState::New(app);
    InputSetValue(&self->editor, StrL("typed"));
    Window* win = TestWindowOpen(app, view, 640, 480);
    TestDraw(win);
    const AccessibilityNode* node = nullptr;
    utassert(CountRole(win, AccessibilityRole::EditableComboBox, &node) == 1);
    utassert(node && node->info.hasExpanded && !node->info.expanded);
    utassert(node && StrEq(WindowAccessibilityTextValue(*node), "typed"));
    TestAppFree(app);
}

// select.rs outside_triggers: a search field in a popup under the root never
// takes the root's semantics, whether the popup is deferred or not. Rust
// changed positioner.rs and select.rs for this without a test.
struct PopupEditorHarness {
    InputState search;
    bool deferred = false;

    static El* Render(PopupEditorHarness* self, Ctx* cx) {
        El* popup =
            Positioner::Side(cx, {0, 0, 200, 32})
                ->Placement(Placement::Bottom)
                ->Child(component::Input::New(cx, StrL("search"), &self->search)
                            ->IntoEl())
                ->IntoEl();
        if (self->deferred) popup->Deferred();
        return Div(cx->a)
            ->SizeFull()
            ->Child(gpui::Select::New(cx, StrL("root"), true)
                        ->W(200)
                        ->Child(Div(cx->a)->H(32))
                        ->Child(popup));
    }
};

static void APopupEditorKeepsTheRootComboBox() {
    for (bool deferred : {false, true}) {
        App* app = TestAppNew();
        component::Init(app);
        auto view = EntityNew<PopupEditorHarness>(app);
        view.Get(app)->deferred = deferred;
        Window* win = TestWindowOpen(app, view, 640, 480);
        TestDraw(win);
        utassert(CountRole(win, AccessibilityRole::ComboBox) == 1);
        utassert(CountRole(win, AccessibilityRole::EditableComboBox) == 0);
        utassert(CountRole(win, AccessibilityRole::TextInput) == 1);
        TestAppFree(app);
    }
}

static void ASelectOnlyTriggerKeepsTheRootComboBox() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<EditorSemanticsHarness>(app);
    view.Get(app)->state = component::ComboboxState::New(app);
    Window* win = TestWindowOpen(app, view, 640, 480);
    TestDraw(win);
    const AccessibilityNode* node = nullptr;
    utassert(CountRole(win, AccessibilityRole::ComboBox, &node) == 1);
    utassert(node && node->info.hasExpanded && !node->info.expanded);
    utassert(CountRole(win, AccessibilityRole::EditableComboBox) == 0);
    TestAppFree(app);
}

// select.rs: open a select from the keyboard, so its list has the focus.
struct TypeSelectView {
    Entity<component::SelectState> select;
    component::SearchableItem items[41];
    char titles[41][16];
    int n = 0;
    bool searchable = false;
    bool grouped = false;
    component::SearchableGroup* groups[2] = {};

    static El* Render(TypeSelectView* self, Ctx* cx) {
        auto* select =
            component::Select::New(cx, StrL("type-select"), self->select)
                ->W(200);
        if (self->grouped) {
            select->Delegate(
                component::SearchableListDelegate::Groups(self->groups, 2));
        } else {
            select->Items(self->items, self->n);
        }
        return Div(cx->a)->SizeFull()->Child(select->IntoEl());
    }
};

static void OpenSelectFromKeyboard(Window* win, component::SelectState* state) {
    state->Focus(win);
    TestDraw(win);
    TestSimulateKeystrokes(win, "enter");
    TestDraw(win);
    utassert(state->state.open);
}

static Str HighlightedTitle(component::SelectState* state) {
    if (state->state.list.selected < 0 ||
        state->state.list.selected >= len(state->state.matches) ||
        !state->state.items) {
        return {};
    }
    int ix = state->state.matches[state->state.list.selected];
    if (ix < 0 || ix >= state->state.nItems) {
        return {};
    }
    return state->state.items[ix].title;
}

static bool OptionVisible(Window* win, Str label) {
    Bounds viewport = {};
    for (const ScrollRect& scroll : win->paint.scrolls) {
        if (scroll.contentH > scroll.bounds.h) {
            viewport = scroll.bounds;
            break;
        }
    }
    for (const AccessibilityNode& node : win->accessibility) {
        if (node.info.role != AccessibilityRole::ListBoxOption ||
            !StrEq(node.info.label, label)) {
            continue;
        }
        if (viewport.h <= 0) {
            return node.bounds.w > 0 && node.bounds.h > 0;
        }
        Bounds hit = BoundsIntersect(node.bounds, viewport);
        return hit.w > 0 && hit.h > 0;
    }
    return false;
}

// select.rs typing_a_letter_highlights_the_next_option_that_starts_with_it.
static void TypingALetterHighlightsTheNextOptionThatStartsWithIt() {
    App* app = TestAppNew();
    component::Init(app);
    auto host = EntityNew<TypeSelectView>(app);
    auto* view = host.Get(app);
    view->select = component::SelectState::New(app);
    view->grouped = true;
    auto choice = [](Str title, bool unavailable) {
        component::SearchableListItem item;
        item.title = title;
        item.value = title;
        item.disabled = unavailable;
        return item;
    };
    view->groups[0] = component::SearchableGroup::New(StrL("Basket"))
                          ->Item(choice(StrL("Apple"), false))
                          ->Item(choice(StrL("Banana"), false));
    view->groups[1] = component::SearchableGroup::New(StrL("Berries"))
                          ->Item(choice(StrL("Blackberry"), true))
                          ->Item(choice(StrL("blueberry"), false))
                          ->Item(choice(StrL("Cherry"), false));
    Window* win = TestWindowOpen(app, host, 400, 300, 1);
    auto* state = view->select.Get(app);
    Ctx cx = {app, win, win->frameArena, view->select.id};
    // The grouped rows are flattened on the open list's first frame, so the
    // committed Banana is chosen after that.
    OpenSelectFromKeyboard(win, state);
    IndexPath banana = IndexPathNew(1);
    state->SetSelectedIndex(&banana, &cx);
    TestDraw(win);
    utassert(StrEq(HighlightedTitle(state), StrL("Banana")));

    // Passes over the group's header and the disabled Blackberry, then
    // continues from the first option after the last one.
    TestSimulateKeystrokes(win, "b");
    TestDraw(win);
    utassert(StrEq(HighlightedTitle(state), StrL("blueberry")));
    TestSimulateKeystrokes(win, "b");
    TestDraw(win);
    utassert(StrEq(HighlightedTitle(state), StrL("Banana")));

    // The same after a pause, and whatever the case of the letter.
    TestAdvanceClock(app, 1000);
    TestSimulateKeystrokes(win, "shift-b");
    TestDraw(win);
    utassert(StrEq(HighlightedTitle(state), StrL("blueberry")));

    // Nothing starts with it.
    TestAdvanceClock(app, 1000);
    TestSimulateKeystrokes(win, "x");
    TestDraw(win);
    utassert(StrEq(HighlightedTitle(state), StrL("blueberry")));

    // Typing only moves the highlight; Enter chooses.
    TestAdvanceClock(app, 1000);
    TestSimulateKeystrokes(win, "c");
    TestDraw(win);
    utassert(StrEq(HighlightedTitle(state), StrL("Cherry")));
    utassert(StrEq(state->SelectedValue(), StrL("Banana")));
    TestSimulateKeystrokes(win, "enter");
    utassert(StrEq(state->SelectedValue(), StrL("Cherry")));
    utassert(!state->state.open);
    delete view->groups[0];
    delete view->groups[1];
    TestAppFree(app);
}

// select.rs letters_typed_without_a_pause_form_a_prefix.
static void LettersTypedWithoutAPauseFormAPrefix() {
    App* app = TestAppNew();
    component::Init(app);
    auto host = EntityNew<TypeSelectView>(app);
    auto* view = host.Get(app);
    view->select = component::SelectState::New(app);
    const Str titles[] = {StrL("Lemon"), StrL("Banana"), StrL("Blackberry"),
                          StrL("Blueberry"), StrL("Cherry")};
    view->n = dimofi(titles);
    for (int i = 0; i < view->n; i++) {
        view->items[i].title = titles[i];
        view->items[i].value = titles[i];
    }
    Window* win = TestWindowOpen(app, host, 400, 300, 1);
    auto* state = view->select.Get(app);
    OpenSelectFromKeyboard(win, state);

    TestSimulateKeystrokes(win, "b l u");
    TestDraw(win);
    utassert(StrEq(HighlightedTitle(state), StrL("Blueberry")));

    // The highlight stays while its option starts with the longer prefix,
    // even with another such option before it.
    TestAdvanceClock(app, 1000);
    TestSimulateKeystrokes(win, "up b l");
    TestDraw(win);
    utassert(StrEq(HighlightedTitle(state), StrL("Blueberry")));

    // After a pause, the letters start a new prefix.
    TestAdvanceClock(app, 1000);
    TestSimulateKeystrokes(win, "c");
    TestDraw(win);
    utassert(StrEq(HighlightedTitle(state), StrL("Cherry")));

    // Closing the menu ends the prefix.
    TestSimulateKeystrokes(win, "escape enter l");
    TestDraw(win);
    utassert(StrEq(HighlightedTitle(state), StrL("Lemon")));
    TestAppFree(app);
}

// select.rs typing_leaves_shortcuts_and_whitespace_alone.
static void TypingLeavesShortcutsAndWhitespaceAlone() {
    App* app = TestAppNew();
    component::Init(app);
    auto host = EntityNew<TypeSelectView>(app);
    auto* view = host.Get(app);
    view->select = component::SelectState::New(app);
    const Str titles[] = {StrL("Banana"), StrL("Blackberry")};
    view->n = dimofi(titles);
    for (int i = 0; i < view->n; i++) {
        view->items[i].title = titles[i];
        view->items[i].value = titles[i];
    }
    Window* win = TestWindowOpen(app, host, 400, 300, 1);
    auto* state = view->select.Get(app);
    OpenSelectFromKeyboard(win, state);
    TestSimulateKeystrokes(win, "b");
    TestDraw(win);
    utassert(StrEq(HighlightedTitle(state), StrL("Banana")));

    // A modifier makes a shortcut of a key, even of one that types a
    // letter, as Option does on macOS.
    WindowKeyDown(win, 'B', false, true, false, false, false);
    WindowChar(win, 'b', true, false);
    utassert(StrEq(HighlightedTitle(state), StrL("Banana")));
    WindowKeyDown(win, 'B', false, false, true, false, false);
    WindowChar(win, 'b', false, true);
    utassert(StrEq(HighlightedTitle(state), StrL("Banana")));
    WindowKeyDown(win, 'B', false, false, false, true, false);
    utassert(StrEq(HighlightedTitle(state), StrL("Banana")));
    WindowKeyDown(win, 'B', false, false, false, false, true);
    utassert(StrEq(HighlightedTitle(state), StrL("Banana")));
    WindowChar(win, 0x3000, false, false);
    utassert(StrEq(HighlightedTitle(state), StrL("Banana")));

    // None of them became part of the prefix.
    TestSimulateKeystrokes(win, "l");
    TestDraw(win);
    utassert(StrEq(HighlightedTitle(state), StrL("Blackberry")));

    // Space still chooses the highlighted option.
    TestSimulateKeystrokes(win, "space");
    utassert(StrEq(state->SelectedValue(), StrL("Blackberry")));
    utassert(!state->state.open);
    TestAppFree(app);
}

// select.rs typing_scrolls_the_highlighted_option_into_view.
static void TypingScrollsTheHighlightedOptionIntoView() {
    App* app = TestAppNew();
    component::Init(app);
    auto host = EntityNew<TypeSelectView>(app);
    auto* view = host.Get(app);
    view->select = component::SelectState::New(app);
    view->n = 41;
    for (int i = 0; i < 40; i++) {
        snprintf(view->titles[i], sizeof(view->titles[i]), "Item %d", i);
        view->items[i].title = view->items[i].value = Str(view->titles[i]);
    }
    view->items[40].title = view->items[40].value = StrL("Zebra");
    Window* win = TestWindowOpen(app, host, 400, 420, 1);
    auto* state = view->select.Get(app);
    OpenSelectFromKeyboard(win, state);
    TestDraw(win);
    utassert(!OptionVisible(win, StrL("Zebra")));
    TestSimulateKeystrokes(win, "z");
    TestDraw(win);
    TestDraw(win);
    TestDraw(win);
    utassert(OptionVisible(win, StrL("Zebra")));
    TestAppFree(app);
}

// select.rs typing_in_a_searchable_select_searches.
static void TypingInASearchableSelectSearches() {
    App* app = TestAppNew();
    component::Init(app);
    auto host = EntityNew<TypeSelectView>(app);
    auto* view = host.Get(app);
    view->select = component::SelectState::New(app);
    view->searchable = true;
    view->select.Get(app)->Searchable(true);
    const Str titles[] = {StrL("Apple"), StrL("Cranberry"), StrL("Banana")};
    view->n = dimofi(titles);
    for (int i = 0; i < view->n; i++) {
        view->items[i].title = titles[i];
        view->items[i].value = titles[i];
    }
    Window* win = TestWindowOpen(app, host, 400, 300, 1);
    auto* state = view->select.Get(app);
    OpenSelectFromKeyboard(win, state);
    TestSimulateKeystrokes(win, "b");
    TestDraw(win);
    utassert(StrEq(InputValue(&state->queryInput), StrL("b")));
    utassert(StrEq(HighlightedTitle(state), StrL("Cranberry")));
    TestAppFree(app);
}

void TestSelect() {
    OpeningTheMenuRevealsTheSelectedItem();
    SelectMenuKeepsItsOpeningSideAndHoldsHeightAbove();
    AListWithoutRoomOnEitherSideIsShortenedBesideItsTrigger();
    AListKeptInItsWindowIsShortenedToTheWindow();
    AListWithoutRoomOnEitherSideIsShortenedBesideTheField();
    ADelegateSelectKeepsItsItemsAcrossFrames();
    HomeAndEndMoveTheHighlightOfAnOpenSelect();
    VariableItemHeightSizesEachItemToItsContent();
    VariableItemHeightWrapsTextAtTheMenuWidth();
    ThePopupRowsAreNamedAfterTheirTitles();
    TestSuite("select");
    ThePopupClipsItsRows();
    AnEditableTriggerOwnsTheComboBoxSemantics();
    APresentationalEditableTriggerKeepsItsText();
    ASelectOnlyTriggerKeepsTheRootComboBox();
    APopupEditorKeepsTheRootComboBox();
    TheRootProjectsApplicationOwnedAccessibleState();
    ExpandAndCollapseChangeTheStateOnce();
    ComboboxNamesTheRootAndReportsItsValue();
    SelectAccessibilityValueTracksPlaceholderAndSelection();
    TheTriggerStaysOnTheCommittedValueWhileSearching();
    ArrowsOpenAClosedSelect();
    EnterOpensThenConfirms();
    EscapeOnlyCountsWhileOpen();
    ADisabledSelectAnswersToNothing();
    OtherKeysAreNotTheSelects();
    SpaceOpensAndConfirmsANonSearchableSelect();
    SpaceInASelectSearchInputRemainsText();
    ConfirmIsConsumedWhenOpeningAndAccepting();
    ReplacingItemsReconcilesTheCursorAndSelection();
    DisabledItemsCannotBeConfirmed();
    TheListPassesOverADisabledOption();
    TheListInsideASelectIsTheContentHandle();
    CaretKeepsTheSourceSizeScale();
    SelectStateOwnsCommittedSelectionAndEvents();
    ClosingASearchableSelectClearsItsQueryAndRestoresItsCursor();
    SelectEmitsOneDismissEventForEachOpenToClosedTransition();
    SourceSelectBuilderWritesItsOwnState();
    ComboboxOwnsStateEventsAndTriggerContext();
    ClearingTheSelectionNotifiesTheSelect();
    RemovingASelectedIndexNotifiesTheCombobox();
    AComboboxConfirmsWhenItClosesOnBlur();
    ReplacingItemsReconcilesTheSelectionAndSnapshot();
    SingleSelectConfirmsDelegateReplacement();
    FilteredRowReplacementSelectsTheVisibleValue();
    ComboboxAddsTheValueAtTheFilteredRow();
    TypingALetterHighlightsTheNextOptionThatStartsWithIt();
    LettersTypedWithoutAPauseFormAPrefix();
    TypingLeavesShortcutsAndWhitespaceAlone();
    TypingScrollsTheHighlightedOptionIntoView();
    TypingInASearchableSelectSearches();
}
