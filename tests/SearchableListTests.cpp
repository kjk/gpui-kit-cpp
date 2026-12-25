/* Ported from crates/ui/src/searchable_list.
 *
 * A click on a row is worked out into atomic changes by the mode — Single
 * replaces the selection, Multi toggles the row — and the delegate's default
 * `on_will_change` then applies them: a Select whose value is already
 * selected changes nothing, and a Deselect takes out whatever carries that
 * value, falling back to the index when nothing does. */

#include "Test.h"

using namespace gpui::component;

static const SearchableItem kItems[] = {
    {StrL("Apple"), StrL("apple"), 0, false},
    {StrL("Banana"), StrL("banana"), 0, false},
    {StrL("Cherry"), StrL("cherry"), 0, true},
    // Two rows for the same value, which is what makes "by value" and "by
    // index" different answers.
    {StrL("Apple (again)"), StrL("apple"), 1, false},
};
static const int kN = 4;

static void Apply(SearchableListState* s, int index) {
    Vec<SearchableListChange> changes;
    SearchableListChangesFor(s, kItems, kN, index, &changes);
    SearchableListApply(s, kItems, kN, changes.els, len(changes));
    VecReset(changes);
}

static void TheQueryIsACaseInsensitiveSubstringOfTheTitle() {
    utassert(SearchableItemMatches(&kItems[0], StrL("app")));
    utassert(SearchableItemMatches(&kItems[0], StrL("APPLE")));
    utassert(SearchableItemMatches(&kItems[0], StrL("ple")));
    utassert(!SearchableItemMatches(&kItems[0], StrL("banana")));
    // An empty query matches everything, as `contains("")` does.
    utassert(SearchableItemMatches(&kItems[1], StrL("")));
}

static void SearchLeavesTheMatchesInOrder() {
    SearchableListState s;
    SearchableListSearch(&s, kItems, kN, StrL("an"));
    // Banana, and nothing else.
    utassert(len(s.matches) == 1);
    utassert(s.matches[0] == 1);
    // The list is told how many rows it has, since that is what its keys walk.
    utassert(s.list.count == 1);

    SearchableListSearch(&s, kItems, kN, StrL(""));
    utassert(len(s.matches) == kN);
    utassert(s.matches[3] == 3);
}

static void SingleReplacesTheSelection() {
    SearchableListState s;
    Apply(&s, 0);
    utassert(len(s.selected) == 1 && s.selected[0] == 0);
    // Picking another one deselects what was there first.
    Apply(&s, 1);
    utassert(len(s.selected) == 1 && s.selected[0] == 1);
    // Picking the same one again leaves it selected: the Deselect takes it
    // out and the Select puts it straight back.
    Apply(&s, 1);
    utassert(len(s.selected) == 1 && s.selected[0] == 1);
}

static void MultiTogglesOnlyTheRowThatWasClicked() {
    SearchableListState s;
    s.mode = SearchableListMode::Multi;
    Apply(&s, 0);
    Apply(&s, 1);
    utassert(len(s.selected) == 2 && s.selected[0] == 0 && s.selected[1] == 1);
    // The second click on the first row takes only that one out.
    Apply(&s, 0);
    utassert(len(s.selected) == 1 && s.selected[0] == 1);
}

static void ASelectionIsComparedByValue() {
    SearchableListState s;
    s.mode = SearchableListMode::Multi;
    Apply(&s, 0);
    // Row 3 carries the same value as row 0, so it is already checked...
    utassert(SearchableListIsChecked(&s, kItems, kN, 3));
    // ...and selecting it adds nothing.
    Apply(&s, 3);
    utassert(len(s.selected) == 0);
    // Which is to say the toggle deselected it: a value already in the
    // selection is what the click was toggling.
    utassert(!SearchableListIsChecked(&s, kItems, kN, 0));
}

static void SourceDelegateQueriesFlatAndGroupedItems() {
    SearchableListDelegate flat = SearchableListDelegate::Items(kItems, kN);
    utassert(flat.SectionsCount() == 1);
    utassert(flat.ItemsCount(0) == kN);
    utassert(flat.Item(IndexPathNew(1)) == &kItems[1]);
    IndexPath path;
    utassert(flat.Position(StrL("banana"), &path));
    utassert(path == IndexPathNew(1));

    SearchableGroup* fruit = SearchableGroup::New(StrL("Fruit"))
                                 ->Items(kItems, 2);
    SearchableGroup* more = SearchableGroup::New(StrL("More"))->Item(kItems[3]);
    SearchableGroup* groups[] = {fruit, more};
    SearchableListDelegate grouped = SearchableListDelegate::Groups(groups, 2);
    utassert(grouped.SectionsCount() == 2);
    utassert(grouped.ItemsCount(1) == 1);
    utassert(grouped.Item(IndexPathNew(0).Section(1)) == &more->items[0]);
    utassert(grouped.Position(StrL("apple"), &path));
    utassert(path == IndexPathNew(0).Section(0));
    utassert(fruit->Matches(StrL("FRU")));
    utassert(fruit->Matches(StrL("nan")));
    utassert(!fruit->Matches(StrL("stone")));
    delete fruit;
    delete more;
}

static void SearchableVecRebuildsItsMatchedView() {
    SearchableVec* values = SearchableVec::New(kItems, 3);
    utassert(values->ItemsCount() == 3);
    values->PerformSearch(StrL("app"));
    utassert(values->ItemsCount() == 1);
    utassert(base::StrEq(values->Item(IndexPathNew(0))->value, StrL("apple")));
    IndexPath path;
    utassert(!values->Position(StrL("banana"), &path));

    // Pinned SearchableVec::push appends to both master and current views;
    // it does not re-run the last query.
    SearchableListItem blueberry = {StrL("Blueberry"), StrL("blue")};
    values->Push(blueberry);
    utassert(values->ItemsCount() == 2);
    utassert(values->Position(StrL("blue"), &path));
    utassert(path == IndexPathNew(1));
    values->PerformSearch(Str{});
    utassert(values->ItemsCount() == 4);
    delete values;
}

static SearchableListItem SlNamed(const char* s) {
    SearchableListItem item;
    item.title = Str(s);
    item.value = Str(s);
    return item;
}

// vec.rs flat_delegates_have_no_second_section.
static void FlatDelegatesHaveNoSecondSection() {
    SearchableListItem first = SlNamed("first");
    SearchableListDelegate items = SearchableListDelegate::Items(&first, 1);
    utassert(items.ItemsCount(0) == 1 && items.ItemsCount(1) == 0);
    utassert(!items.Item(IndexPathNew(0).Section(1)));
    utassert(items.Item(IndexPathNew(0)) == &first);
    SearchableVec* vec = SearchableVec::New(&first, 1);
    utassert(vec->ItemsCount(0) == 1 && vec->ItemsCount(1) == 0);
    utassert(!vec->Item(IndexPathNew(0).Section(1)));
    utassert(StrEq(vec->Item(IndexPathNew(0))->value, StrL("first")));
    delete vec;
}

// vec.rs test_searchable_vec_maps_matched_rows_to_items.
static void SearchableVecMapsMatchedRowsToItems() {
    SearchableListItem langs[3] = {SlNamed("Rust"), SlNamed("Go"),
                                   SlNamed("Ruby")};
    SearchableVec* items = SearchableVec::New(langs, 3);
    items->PerformSearch(StrL("ru"));
    utassert(items->ItemsCount(0) == 2);
    utassert(base::StrEq(items->Item(IndexPathNew(1))->value, StrL("Ruby")));
    IndexPath path;
    utassert(items->Position(StrL("Ruby"), &path) && path == IndexPathNew(1));
    utassert(!items->Position(StrL("Go"), &path));

    items->Push(SlNamed("Rune"));
    utassert(base::StrEq(items->Item(IndexPathNew(2))->value, StrL("Rune")));

    items->PerformSearch(Str{});
    utassert(items->ItemsCount(0) == 4);
    delete items;
}

// vec.rs test_searchable_group_keeps_matched_rows.
static void SearchableGroupKeepsMatchedRows() {
    SearchableListItem fruits[2] = {SlNamed("Apple"), SlNamed("Banana")};
    SearchableListItem berries[2] = {SlNamed("Blueberry"),
                                     SlNamed("Cranberry")};
    SearchableListItem nuts[1] = {SlNamed("Almond")};
    SearchableGroup* all[3] = {
        SearchableGroup::New(StrL("Fruits"))->Items(fruits, 2),
        SearchableGroup::New(StrL("Berries"))->Items(berries, 2),
        SearchableGroup::New(StrL("Nuts"))->Items(nuts, 1),
    };
    SearchableGroupVec* groups = SearchableGroupVec::New(all, 3);
    IndexPath path;

    groups->PerformSearch(StrL("cran"));
    utassert(groups->SectionsCount() == 1);
    utassert(groups->ItemsCount(0) == 1);
    utassert(
        base::StrEq(groups->Item(IndexPathNew(0))->value, StrL("Cranberry")));
    utassert(groups->Position(StrL("Cranberry"), &path) &&
             path == IndexPathNew(0));
    utassert(!groups->Position(StrL("Blueberry"), &path));

    // A title-only match keeps the section and its rows.
    groups->PerformSearch(StrL("nuts"));
    utassert(groups->SectionsCount() == 1);
    utassert(groups->ItemsCount(0) == 1);

    groups->PerformSearch(StrL("b"));
    utassert(groups->SectionsCount() == 2);
    utassert(groups->ItemsCount(1) == 2);
    utassert(groups->Position(StrL("Cranberry"), &path) &&
             path == IndexPathNew(1).Section(1));
    delete groups;
}

static void ItemElementReservesItsCheckAndUsesListSizing() {
    App app;
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.app = &app;
    cx.a = a;

    El* row = SearchableListItemElement::New(&cx, 7)
                  ->WithSize(UiSize::Small)
                  ->Child(TextEl(a, StrL("Seven")))
                  ->IntoEl();
    utassertnear(row->style.pad.left, 5.f);
    utassertnear(row->style.radius,
                 component::ConcentricRadius(ThemeNow(&app).radius,
                                             kDropdownListPadding));
    utassertnear(row->style.pad.top, 2.f);
    utassertnear(row->style.fontSize, 14.f);
    El* inner = row->first;
    utassert(inner != nullptr && inner->next == nullptr);
    El* invisibleCheck = inner->first->next;
    utassert(invisibleCheck != nullptr && invisibleCheck->next == nullptr);
    utassertnear(invisibleCheck->style.width, 12.f);
    utassertnear(invisibleCheck->style.opacity, 0.f);

    El* checked = SearchableListItemElement::New(&cx, 8)
                      ->WithSize(UiSize::Large)
                      ->Checked(true)
                      ->Selected(true)
                      ->CheckIcon(IconName::CircleCheck)
                      ->IntoEl();
    utassertnear(checked->style.pad.left, 9.f);
    utassertnear(checked->style.pad.top, 8.f);
    utassertnear(checked->style.fontSize, 16.f);
    El* visibleCheck = checked->first->first->next;
    utassertnear(visibleCheck->style.opacity, 1.f);
    utassert(base::StrEq(visibleCheck->iconPath,
                         IconNamePath(IconName::CircleCheck)));

    ArenaDelete(a);
}

// searchable_list/item.rs
// a_disabled_searchable_list_item_marks_its_node_disabled.
static void ItemElementReportsDisabledAccessibilityState() {
    App app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, nullptr, a, {}};
    El* rows = Div(a);
    for (int i = 0; i < 2; i++) {
        rows->Child(SearchableListItemElement::New(&cx, (size_t)i)
                        ->Disabled(i == 1)
                        ->IntoEl());
    }
    Vec<AccessibilityNode> nodes;
    AccessibilityCollect(rows, &nodes);
    utassert(len(nodes) == 2);
    if (len(nodes) == 2) {
        utassert(nodes[0].info.role == AccessibilityRole::ListBoxOption);
        utassert(nodes[1].info.role == AccessibilityRole::ListBoxOption);
        utassert(!nodes[0].info.disabled);
        utassert(nodes[1].info.disabled);
    }
    ArenaDelete(a);
    AppGlobalClear(&app);
}

static void StateAccessorsUseGroupedIndexPaths() {
    SearchableListState s;
    SearchableListSearch(&s, kItems, kN, Str{});
    utassert(s.AddSelectedIndex(IndexPathNew(0).Section(1)));
    utassert(!s.AddSelectedIndex(IndexPathNew(0).Section(1)));
    Vec<Str> values;
    s.SelectedValues(&values);
    utassert(len(values) == 1 && base::StrEq(values[0], StrL("apple")));
    utassert(s.RemoveSelectedIndex(IndexPathNew(0).Section(1)));
    utassert(!s.RemoveSelectedIndex(IndexPathNew(0).Section(1)));

    IndexPath selection[] = {IndexPathNew(1), IndexPathNew(0).Section(1)};
    s.SetSelectedIndices(selection, 2);
    utassert(s.Selection().len == 2);
    s.SelectedValues(&values);
    utassert(len(values) == 2);
    utassert(base::StrEq(values[0], StrL("banana")));
    utassert(base::StrEq(values[1], StrL("apple")));
    utassert(!s.IsOpen());
    utassert(s.Focus() == &s.triggerFocus);
    VecReset(values);
}

struct DelegateHooks {
    int renderedItems = 0;
    int renderedHeaders = 0;
    int willChange = 0;
    int confirmed = 0;
};

static bool HookMatches(void*, const SearchableListItem* item, Str) {
    return base::StrEq(item->value, StrL("banana"));
}

static Str HookSectionTitle(void*, int) {
    return StrL("Fruit");
}

static El* HookRenderItem(void* user, Ctx* cx, IndexPath,
                          const SearchableListItem* item, bool checked) {
    DelegateHooks* hooks = (DelegateHooks*)user;
    hooks->renderedItems++;
    return Div(cx->a)->Child(TextEl(cx->a, item->title))->AriaSelected(checked);
}

static El* HookRenderHeader(void* user, Ctx* cx, int) {
    DelegateHooks* hooks = (DelegateHooks*)user;
    hooks->renderedHeaders++;
    return TextEl(cx->a, StrL("Custom header"));
}

static bool HookChecked(void*, IndexPath, const SearchableListItem*,
                        const SearchableListState*, const App*) {
    return true;
}

static void HookWillChange(void* user, SearchableListState*,
                           const SearchableListChange*, int) {
    // Leaving the selection untouched is the source delegate's veto seam.
    ((DelegateHooks*)user)->willChange++;
}

static void HookConfirm(void* user, const SearchableListState*, IndexPath,
                        bool) {
    ((DelegateHooks*)user)->confirmed++;
}

static void DelegateHooksDriveSearchRenderingAndSelection() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.app = &app;
    cx.win = win;
    cx.a = a;

    DelegateHooks hooks;
    SearchableListDelegate delegate = SearchableListDelegate::Items(kItems, 2);
    delegate.user = &hooks;
    delegate.sectionTitle = &HookSectionTitle;
    delegate.matches = &HookMatches;
    delegate.renderItem = &HookRenderItem;
    delegate.renderSectionHeader = &HookRenderHeader;
    delegate.isItemChecked = &HookChecked;
    delegate.onWillChange = &HookWillChange;
    delegate.onConfirm = &HookConfirm;

    Entity<SearchableListState> entity =
        EntityNewState<SearchableListState>(&app);
    El* box = SearchableList::New(&cx, StrL("hook-list"), entity, nullptr)
                  ->Delegate(delegate)
                  ->IntoEl();
    SearchableListState* state = entity.Get(&app);
    utassert(state->hasDelegate);
    utassert(len(state->matches) == 1 && state->matches[0] == 1);
    utassert(hooks.renderedHeaders == 1);
    utassert(hooks.renderedItems == 1);
    // The rows sit under the bounce and its scroll pane. The header is the
    // text element the delegate returned, and the item is its sibling.
    El* header = nullptr;
    struct Find {
        static El* Text(El* e, Str text) {
            if (!e) return nullptr;
            if (e->text.s && base::StrEq(e->text, text)) return e;
            for (El* c = e->first; c; c = c->next) {
                if (El* hit = Text(c, text)) return hit;
            }
            return nullptr;
        }
    };
    header = Find::Text(box, StrL("Custom header"));
    utassert(header != nullptr && header->next != nullptr);
    utassert(header && header->next && header->next->accessibility.selected);

    utassert(SearchableListClick(state, 1));
    utassert(hooks.willChange == 1);
    utassert(len(state->selected) == 0);
    delegate.OnConfirm(state, IndexPathNew(1), false);
    utassert(hooks.confirmed == 1);

    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

// accent_fill_rows.rs
// searchable_list_cursor_and_hover_rows_use_accent_foreground. A light
// theme whose accent foreground is white and whose page foreground is
// near black. The cursor row takes the accent foreground. A plain row
// keeps the page foreground and stores the accent foreground as its
// hover color, which paint applies while the pointer is on the row.
static void SearchableListCursorAndHoverRowsUseAccentForeground() {
    App app;
    ThemeSet(&app, ThemeMode::Light);
    Rgba foreground = Rgb(0x0a, 0x0a, 0x0a);
    Rgba accentForeground = Rgb(0xff, 0xff, 0xff);
    Rgba accent = Rgb(0x25, 0x63, 0xeb);
    ThemeUpdate(&app, [&](Theme* t) {
        t->foreground = foreground;
        t->accentFg = accentForeground;
        t->accent = accent;
    });
    Arena* a = ArenaNew();
    Ctx cx = {&app, nullptr, a, {}};

    El* cursor = SearchableListItemElement::New(&cx, 0)
                     ->Selected(true)
                     ->Child(Div(a))
                     ->IntoEl();
    utassert(cursor->style.hasColor &&
             RgbaEq(cursor->style.color, accentForeground));

    El* plain = SearchableListItemElement::New(&cx, 1)
                    ->Selected(false)
                    ->Child(Div(a))
                    ->IntoEl();
    utassert(plain->style.hasColor && RgbaEq(plain->style.color, foreground));
    utassert(plain->style.hasHoverFg &&
             RgbaEq(plain->style.hoverFg, accentForeground));

    ArenaDelete(a);
    AppGlobalClear(&app);
}

// adapter.rs rows_highlight_the_query_only_when_enabled.
static void RowsReceiveTheMatchQueryOnlyWhenEnabled() {
    App app;
    component::Init(&app);
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    Entity<SearchableListState> state =
        EntityNewState<SearchableListState>(&app);
    const SearchableItem items[] = {{StrL("Rust"), StrL("rust")}};
    InputState query;
    InputSetValue(&query, StrL(" Rust "));
    struct Probe {
        int normal = 0;
        int highlighted = 0;
        bool trimmed = false;
    };
    Probe probe;
    SearchableListDelegate delegate = SearchableListDelegate::Items(items, 1);
    delegate.user = &probe;
    delegate.renderItemContent = [](void* user, Ctx* rowCx, IndexPath,
                                    const SearchableListItem* item) {
        ((Probe*)user)->normal++;
        return TextEl(rowCx->a, item->title);
    };
    delegate
        .renderHighlightedItem = [](void* user, Ctx* rowCx, IndexPath,
                                    const SearchableListItem* item, Str value) {
        auto* seen = (Probe*)user;
        seen->highlighted++;
        seen->trimmed = StrEq(value, StrL("Rust"));
        return HighlightedLabel(rowCx, item->title, value);
    };
    for (bool enabled : {false, true}) {
        SearchableList::New(&cx, StrL("search"), state, &query)
            ->Delegate(delegate)
            ->HighlightMatches(enabled)
            ->IntoEl();
    }
    utassert(probe.normal == 1 && probe.highlighted == 1 && probe.trimmed);
    WindowKeyedFree(win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(a);
    delete win;
}

// vec.rs test_searchable_group_title_match_shows_its_rows.
static void SearchableGroupTitleMatchShowsItsRows() {
    SearchableListItem fruits[] = {SlNamed("Apple"), SlNamed("Banana")};
    SearchableListItem nuts[] = {SlNamed("Almond"), SlNamed("Walnut")};
    SearchableGroup* all[] = {
        SearchableGroup::New(StrL("Fruits"))->Items(fruits, 2),
        SearchableGroup::New(StrL("Nuts"))->Items(nuts, 2),
    };
    SearchableGroupVec* groups = SearchableGroupVec::New(all, 2);
    groups->PerformSearch(StrL("nuts"));
    utassert(groups->SectionsCount() == 1);
    utassert(groups->ItemsCount(0) == 2);
    const auto* almond = groups->Item(IndexPathNew(0));
    const auto* walnut = groups->Item(IndexPathNew(1));
    utassert(almond && StrEq(almond->value, StrL("Almond")));
    utassert(walnut && StrEq(walnut->value, StrL("Walnut")));
    IndexPath path;
    utassert(groups->Position(StrL("Walnut"), &path) &&
             path == IndexPathNew(1));
    delete groups;
}

void TestSearchableList() {
    RowsReceiveTheMatchQueryOnlyWhenEnabled();
    TestSuite("searchable_list");
    TheQueryIsACaseInsensitiveSubstringOfTheTitle();
    SearchLeavesTheMatchesInOrder();
    SingleReplacesTheSelection();
    MultiTogglesOnlyTheRowThatWasClicked();
    ASelectionIsComparedByValue();
    SourceDelegateQueriesFlatAndGroupedItems();
    SearchableVecRebuildsItsMatchedView();
    SearchableVecMapsMatchedRowsToItems();
    FlatDelegatesHaveNoSecondSection();
    SearchableGroupKeepsMatchedRows();
    SearchableGroupTitleMatchShowsItsRows();
    ItemElementReservesItsCheckAndUsesListSizing();
    ItemElementReportsDisabledAccessibilityState();
    SearchableListCursorAndHoverRowsUseAccentForeground();
    StateAccessorsUseGroupedIndexPaths();
    DelegateHooksDriveSearchRenderingAndSelection();
}
