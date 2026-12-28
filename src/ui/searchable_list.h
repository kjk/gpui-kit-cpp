#ifndef GPUI_SRC_UI_SEARCHABLE_LIST_H_
#define GPUI_SRC_UI_SEARCHABLE_LIST_H_
/* Themed searchable list — crates/ui/src/searchable_list

   The machinery behind a Select and a ComboBox: a list with a query field,
   items in sections, one or many of them selected, and the hooks that decide
   what a click on a row changes. Rust makes it a delegate over a ListState;
   the items are the caller's array here, and the state is what is searched,
   what is selected and whether the list is open. */

#include "ui/list.h"

namespace gpui {

namespace component {

// One row. `value` is what identifies it — Rust's `SearchableListItem::value`,
// which is what a selection is compared by, and `title` is what it shows.
struct SearchableListItem {
    Str title = {};
    Str value = {};
    // The section it belongs to. Items are given in section order.
    int section = 0;
    bool disabled = false;
    // SearchableListItem::render: the story's Industry rows draw a small
    // muted icon before the label, which is all any of them add.
    IconName icon = IconName::None;
    // is_item_checked / is_item_enabled: a row whose check is somebody else's
    // to decide. It always reads as selected and never answers a click, which
    // is what a delegate that pins an item does with the two hooks.
    bool pinned = false;
    // render_item: the pill a row draws after its label. Rust's delegate
    // returns a whole element for the row; the only thing any of them add is
    // this badge, so the item carries the text instead.
    Str badge = {};
    // SelectItem::display_title: what the trigger shows for this row when it
    // is not the row's own title. The select page's countries list the name
    // in the menu and the name with its code in the trigger.
    Str display = {};
};

// Compatibility spelling used by the first port. It is the same item value,
// not an adapter or a second representation.
using SearchableItem = SearchableListItem;

// The dependency-free counterpart of SearchableListDelegate for the common
// in-memory case. Rust expresses these operations as a generic trait; the
// port keeps the same queries over POD item/group arrays.
struct SearchableGroup;
struct SearchableListState;
struct SearchableListChange;
struct SearchableListDelegate {
    void* user = nullptr;
    const SearchableListItem* items = nullptr;
    int nItems = 0;
    SearchableGroup* const* groups = nullptr;
    int nGroups = 0;
    int (*sectionsCount)(void* user, const App* app) = nullptr;
    Str (*sectionTitle)(void* user, int section) = nullptr;
    int (*itemsCount)(void* user, int section) = nullptr;
    const SearchableListItem* (*item)(void* user, IndexPath path) = nullptr;
    bool (*position)(void* user, Str value, IndexPath* out) = nullptr;
    bool (*matches)(void* user, const SearchableListItem* item,
                    Str query) = nullptr;
    El* (*renderItem)(void* user, Ctx* cx, IndexPath path,
                      const SearchableListItem* item, bool checked) = nullptr;
    El* (*renderSectionHeader)(void* user, Ctx* cx, int section) = nullptr;
    // SearchableListItem::render: the content of one row inside the standard
    // row, whose check, highlight and size stay the list's. Null, or a null
    // answer, keeps the default content — the title with its icon and badge.
    // `renderItem` above replaces the whole row instead.
    El* (*renderItemContent)(void* user, Ctx* cx, IndexPath path,
                             const SearchableListItem* item) = nullptr;
    bool (*isItemEnabled)(void* user, IndexPath path,
                          const SearchableListItem* item,
                          const App* app) = nullptr;
    bool (*isItemChecked)(void* user, IndexPath path,
                          const SearchableListItem* item,
                          const SearchableListState* state,
                          const App* app) = nullptr;
    void (*onWillChange)(void* user, SearchableListState* state,
                         const SearchableListChange* changes, int n) = nullptr;
    void (*onConfirm)(void* user, const SearchableListState* state,
                      IndexPath path, bool secondary) = nullptr;
    // The optional highlighted variant of renderItemContent receives the
    // query actually used to filter the rows.
    El* (*renderHighlightedItem)(void* user, Ctx* cx, IndexPath path,
                                 const SearchableListItem* item,
                                 Str query) = nullptr;

    static SearchableListDelegate Items(const SearchableListItem* items,
                                        int nItems);
    static SearchableListDelegate Groups(SearchableGroup* const* groups,
                                         int nGroups);
    int SectionsCount(const App* app = nullptr) const;
    Str SectionTitle(int section) const;
    int ItemsCount(int section) const;
    const SearchableListItem* Item(IndexPath path) const;
    bool Position(Str value, IndexPath* out) const;
    bool Matches(const SearchableListItem* value, Str query) const;
    El* RenderItem(Ctx* cx, IndexPath path, const SearchableListItem* value,
                   bool checked) const;
    El* RenderSectionHeader(Ctx* cx, int section) const;
    bool IsItemEnabled(IndexPath path, const SearchableListItem* value,
                       const App* app) const;
    bool IsItemChecked(IndexPath path, const SearchableListItem* value,
                       const SearchableListState* state, const App* app) const;
    void OnWillChange(SearchableListState* state,
                      const SearchableListChange* changes, int n) const;
    void OnConfirm(const SearchableListState* state, IndexPath path,
                   bool secondary) const;
};

// A named section. The builder owns copied POD items so Item() really appends
// as Rust's fluent value builder does; callers delete it explicitly.
struct SearchableGroup {
    Str title = {};
    Vec<SearchableListItem> items;

    static SearchableGroup* New(Str title);
    SearchableGroup* Item(const SearchableListItem& item);
    SearchableGroup* Items(const SearchableListItem* items, int nItems);
    bool Matches(Str query) const;
    // vec.rs matched_rows: the rows matching `query`, appended to `rows`,
    // or false when neither the title nor any row matches and the whole
    // group is hidden.
    bool MatchedRows(Str query, Vec<int>* rows) const;
    ~SearchableGroup() { VecReset(items); }
};

// SearchableVec's in-memory item specialization. Generic Rust item traits
// become the concrete SearchableListItem value above; filtering rebuilds a
// matched view while retaining the master item list. The view is indices
// into `items` (vec.rs `Matched`), so a search copies no items.
struct SearchableVec {
    Vec<SearchableListItem> items;
    Vec<int> matched;

    static SearchableVec* New(const SearchableListItem* items, int nItems);
    SearchableVec* Push(const SearchableListItem& item);
    void PerformSearch(Str query);
    int ItemsCount(int section = 0) const;
    const SearchableListItem* Item(IndexPath path) const;
    bool Position(Str value, IndexPath* out) const;
    ~SearchableVec() {
        VecReset(items);
        VecReset(matched);
    }
};

// SearchableVec<SearchableGroup<I>>: sections that filter down to their
// matching rows. It owns the groups it is given. A matched section is
// vec.rs `Matched { ix, rows }`: the group's index and its matching rows,
// kept as a run of the flat `rows` array rather than a Vec per section.
struct SearchableGroupMatch {
    int ix = 0;
    // -1 keeps every row of the group (`rows: None`).
    int rowsStart = -1;
    int rowsLen = 0;
};

struct SearchableGroupVec {
    Vec<SearchableGroup*> groups;
    Vec<SearchableGroupMatch> matched;
    Vec<int> rows;

    static SearchableGroupVec* New(SearchableGroup* const* groups, int nGroups);
    void PerformSearch(Str query);
    int SectionsCount() const;
    Str SectionTitle(int section) const;
    int ItemsCount(int section) const;
    const SearchableListItem* Item(IndexPath path) const;
    bool Position(Str value, IndexPath* out) const;
    ~SearchableGroupVec();
};

// A single standard row. It reserves the trailing check icon even when the
// icon is invisible, so checked and unchecked titles line up exactly.
struct SearchableListItemElement {
    Ctx* cx = nullptr;
    size_t index = 0;
    UiSize size = UiSize::Medium;
    bool selected = false;
    bool checked = false;
    bool disabled = false;
    IconName checkIcon = IconName::Check;
    ArenaVec<El*> children;
    Style style = {};
    uint32_t styleSet = 0;

    static SearchableListItemElement* New(Ctx* cx, size_t index);
    SearchableListItemElement* Checked(bool value);
    SearchableListItemElement* CheckIcon(IconName value);
    SearchableListItemElement* Disabled(bool value);
    SearchableListItemElement* Selected(bool value);
    bool IsSelected() const;
    SearchableListItemElement* WithSize(UiSize value);
    SearchableListItemElement* Child(El* child);
    SearchableListItemElement* Refine(const Style& value, uint32_t fields);
    El* IntoEl();
};

// Single replaces the selection, Multi toggles the row that was clicked.
enum class SearchableListMode : uint8_t {
    Single,
    Multi
};

// SearchableListChange: the atomic changes the mode works a click out to,
// which the delegate is then free to apply, ignore or rewrite.
enum class SearchableListChangeKind : uint8_t {
    Select,
    Deselect
};

struct SearchableListChange {
    SearchableListChangeKind kind = SearchableListChangeKind::Select;
    int index = 0;
};

// SearchableListItem::matches: a case-insensitive substring of the title. An
// empty query matches everything, as `contains("")` does.
bool SearchableItemMatches(const SearchableItem* it, Str query);

struct SearchableListState {
    // The row highlight and the arrow keys are a list's, so the list is what
    // holds them.
    ListState list;
    SearchableListMode mode = SearchableListMode::Single;
    // Which items are selected, as indices into the caller's array. It grows
    // with the selection: a list is as long as the caller's array, and a
    // multi-select one can have all of it picked.
    Vec<int> selected;
    bool open = false;
    bool revealSelectedOnOpen = false;
    // Type-select moved the highlight: the next paint brings that row into
    // view. Rust's `_set_selected_index` scrolls as it sets the index.
    bool revealHighlight = false;
    // The menu prefers its opening side. Above the trigger, the first items
    // height also holds so filtering does not move the search box.
    int8_t menuPlacement = -1;
    float heldItemsHeight = 0;
    float menuItemsMaxH = -1;
    void ResetMenuGeometry() {
        menuPlacement = -1;
        heldItemsHeight = 0;
        menuItemsMaxH = -1;
    }
    // Where a Select's trigger was laid out last, which its menu takes its
    // width from when the caller names none (menu_width's Length::Auto).
    Bounds triggerBounds = {};
    // Set while onChange hears a confirm that just closed an open list, so a
    // Select can emit DismissEvent after its SelectEvent.
    bool closedByConfirm = false;
    // close_on_select: a single-select list closes when something is picked.
    bool closeOnSelect = true;
    // Which items the query left — the matches the rows are built from,
    // worked out once per frame.
    Vec<int> matches;
    // The query the last search ran, so a changed query can highlight the
    // first match the way ListState::search does.
    Str lastQuery = {};
    // The items being shown, written by whatever renders the list each frame
    // so a click can work out what it changed. They have to outlive the frame:
    // a static array, not one built on the frame arena.
    const SearchableItem* items = nullptr;
    int nItems = 0;
    // A delegate's items flattened, which `items` points into when the list
    // has a delegate: owned here so they outlive the frame, rebuilt each
    // time the open list renders.
    Vec<SearchableListItem> delegateItems;
    // on_will_change: how many values the selection will hold. A Select past
    // the limit is dropped rather than applied, and the rows that are not
    // already in it stop answering. 0 is no limit.
    int maxSelected = 0;
    // What the caller hears once a click has been applied, carrying the item
    // it was about. Rust's `on_confirm`.
    Listener onChange = {};
    // A Select owns the query that filters this list. Let it restore the
    // complete delegate and committed cursor on every close path, including
    // Cancel handled directly by SearchableListState.
    Listener onClose = {};
    // The select's focus handles, which are handles now rather than ids
    // standing in for them. Rust's Select focuses its `content` handle when
    // the list comes up — `tracked_focus_handle` — and puts focus back on the
    // trigger when it goes away. Both are asked for once and kept here,
    // because the state is what outlives the frame the elements are built in.
    FocusHandle triggerFocus = {};
    FocusHandle contentFocus = {};
    FocusHandle previousFocus = {};
    // The query a searchable list focuses when it opens. Rust's
    // ListState::focus_handle is the query input while the list is searchable.
    InputState* searchQuery = nullptr;
    // SearchableListState::new's three cx.on_blur subscriptions — the list,
    // its query field and the trigger — and the window they are on. Rust
    // makes them with the state; this state is made without a window, so the
    // first render (or WatchBlur) makes them instead.
    Window* blurWin = nullptr;
    int blurQueryFocus = 0;
    // `onBlur` hears each of the three lose the focus.
    void WatchBlur(Window* win, InputState* query, Listener onBlur);
    // Whether one of the three has it.
    bool HoldsFocus(Window* win, const InputState* query) const;
    // Close the menu for Tab or Shift-Tab, which then move on from the trigger.
    void LeaveMenu(Ctx* cx, bool backward);
    SearchableListDelegate delegate = {};
    bool hasDelegate = false;
    // Combobox adapts the list's confirmation into its own Change/Confirm
    // boundary and calls the delegate only when a single selection closes.
    bool suppressDelegateConfirm = false;

    const Vec<int>& Selection() const { return selected; }
    void SelectedValues(Vec<Str>* out) const;
    bool IsOpen() const { return open; }
    const FocusHandle* Focus() const { return &triggerFocus; }
    // Add a visible row, retaining selection by item value across searches.
    bool AddSelectedIndex(IndexPath index);
    bool RemoveSelectedIndex(IndexPath index);
    void SetSelectedIndices(const IndexPath* indices, int n);

    static void OnRowClick(SearchableListState* self, Ctx* cx,
                           const ClickEvent* ev, int64_t match);

    // The Select's five bindings, arriving as actions. Rust's Select root
    // hears Confirm and Cancel and hands the arrows to the content it
    // focused; this is that root and that content in one, since the list and
    // the select share a state here.
    static void OnAction(SearchableListState* self, Ctx* cx,
                         const ActionEvent* ev);
    // The same, for a list that is not inside a select: the five "List"
    // bindings, over the row highlight this state already holds.
    static void OnListAction(SearchableListState* self, Ctx* cx,
                             const ActionEvent* ev);

    ~SearchableListState() {
        VecReset(selected);
        VecReset(matches);
        StrFree(lastQuery);
    }
};

// An item's place in the caller's flat array from its section and row, -1
// when there is none; and back. Rows count within a section in array order.
int SearchableListFlatIndex(const SearchableListState* s, IndexPath path);
IndexPath SearchableListPath(const SearchableListState* s, int flat);
// multiple(..): a multi-select list keeps its menu open as items are picked.
void SearchableListSetMultiple(SearchableListState* s, bool multiple);

// The selection replaced by the one index, which is what a single-select list
// holds and what a caller seeding one wants. A negative index selects nothing.
void SearchableListSelectOnly(SearchableListState* s, int index);

// The changes a click on `index` comes to under this mode. Single deselects
// whatever was selected and selects the one clicked; Multi toggles it — by
// the item's value, so a second row carrying a selected value toggles that
// value off rather than adding it again. `out` is cleared first.
void SearchableListChangesFor(const SearchableListState* s,
                              const SearchableItem* items, int nItems,
                              int index, Vec<SearchableListChange>* out);
// on_will_change's default: apply them in order. A Select whose value is
// already in the selection changes nothing, and a Deselect takes out whatever
// carries that value — by value first, then by index, which is what Rust's
// two branches do.
void SearchableListApply(SearchableListState* s, const SearchableItem* items,
                         int nItems, const SearchableListChange* changes,
                         int n);
// Whether the item at `index` carries a value that is selected. A pinned
// item always does — that is what is_item_checked returning true for it means.
bool SearchableListIsChecked(const SearchableListState* s,
                             const SearchableItem* items, int nItems,
                             int index);
// is_item_enabled: whether a click on the row does anything. A disabled item
// never answers, a pinned one never answers, and once the selection is at its
// limit only the rows already in it do.
bool SearchableListIsEnabled(const SearchableListState* s,
                             const SearchableItem* items, int nItems,
                             int index);
// A click on the item at `index`: the changes its mode comes to, applied.
// Answers whether the list should close, which is `close_on_select` for a
// single-select list and never for a multiple one.
bool SearchableListClick(SearchableListState* s, int index);
// perform_search: which items the query leaves, written into `matches`.
void SearchableListSearch(SearchableListState* s, const SearchableItem* items,
                          int nItems, Str query);

// What a searchable list shows and how: its items and their sections, the
// query field, the footer, the check mark, the size and the delegate. A
// Select holds the same and hands it whole to the list it opens.
struct SearchableListContent {
    // The items, which are the caller's: they have to outlive the frame, so a
    // static array rather than one built on the frame arena.
    const SearchableItem* items = nullptr;
    int nItems = 0;
    // The section headings, one per section index; null for a list with none.
    const Str* sections = nullptr;
    int nSections = 0;
    // searchable(true): a query field at the top of the list, which is what
    // makes a Select a ComboBox in all but name.
    InputState* query = nullptr;
    Listener onQueryFocus = {};
    // Combobox::footer: an action under the option list.
    El* footer = nullptr;
    // Combobox::check_icon: what marks a selected row.
    IconName checkIcon = IconName::Check;
    UiSize size = UiSize::Medium;
    bool highlightMatches = false;
    // variable_item_height: a title that does not fit wraps, and its row
    // grows. Off, it is truncated.
    bool variableItemHeight = false;
    SearchableListDelegate delegate = {};
    bool hasDelegate = false;
};

// The setters of that content, on whichever builder holds it (`Base`
// derives from SearchableListContent); each returns the builder.
template <typename Self, typename Base>
struct SearchableContentBuilder : Base {
    Self* This() { return static_cast<Self*>(this); }
    Self* Items(const SearchableItem* it, int n) {
        this->items = it;
        this->nItems = n;
        return This();
    }
    Self* Sections(const Str* titles, int n) {
        this->sections = titles;
        this->nSections = n;
        return This();
    }
    Self* Footer(El* e) {
        this->footer = e;
        return This();
    }
    Self* CheckIcon(IconName n) {
        this->checkIcon = n;
        return This();
    }
    Self* WithSize(UiSize s) {
        this->size = s;
        return This();
    }
    Self* HighlightMatches(bool on = true) {
        this->highlightMatches = on;
        return This();
    }
    // Size each item to its own content, default is false. Text that does not
    // fit the menu's width then wraps instead of being truncated.
    //
    // Rust measures the items one by one for this, since its list is virtual
    // and otherwise as tall as the first item throughout. The rows here are
    // laid out by the column they are in, so custom content has its own
    // height with or without this, and a relative menu width works too.
    Self* VariableItemHeight(bool on = true) {
        this->variableItemHeight = on;
        return This();
    }
    Self* Delegate(const SearchableListDelegate& value) {
        this->delegate = value;
        this->hasDelegate = true;
        return This();
    }
};

El* SearchableListPlaceMenu(Ctx* cx, El* menu, SearchableListState* state,
                            El* items = nullptr);

struct SearchableList
    : SearchableContentBuilder<SearchableList, SearchableListContent> {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Str id = {};
    Entity<SearchableListState> state = {};
    El* empty = nullptr;
    float w = 240;
    float maxH = 320;
    El** itemsPaneOut = nullptr;
    bool revealSelected = false;
    // Whether a Select encloses this list. One inside a select leaves the
    // keyboard to the select's own context — escape there closes the popup
    // rather than clearing the highlight — while one standing on its own
    // declares the "List" context and answers for itself.
    bool inSelect = false;
    // None defers to the platform. 0 off, 1 on.
    int scrollBounce = -1;

    static SearchableList* New(Ctx* cx, Str id, Entity<SearchableListState> st,
                               InputState* query);
    SearchableList* OnQueryFocus(Listener fn);
    SearchableList* Empty(El* e);
    SearchableList* W(float v);
    SearchableList* MaxH(float v);
    SearchableList* InSelect(bool v);
    // Bounce the option list at its vertical boundaries. On by default on
    // iOS, Android and macOS, off elsewhere.
    SearchableList* ScrollBounce(bool v);
    El* IntoEl();
};

} // namespace component
} // namespace gpui
#endif // GPUI_SRC_UI_SEARCHABLE_LIST_H_
