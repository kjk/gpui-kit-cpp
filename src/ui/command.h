#ifndef GPUI_UI_COMMAND_H_
#define GPUI_UI_COMMAND_H_
/* Themed command palette — crates/ui/src/command

   A search field over a filtered list of commands: groups, separators,
   keybinding hints and keyboard navigation. Rust splits it in two —
   `Command` owns the entries and the rendering policy and is pushed into
   `CommandState` on every render, and `CommandState` keeps the interaction
   state: the query, the selection, focus, loading and scrolling. The same
   split holds here, except that the model is not copied into the state: the
   entries are the caller's array, the way a SearchableList's items are, so
   they have to outlive the frame. */

#include "ui/sizing.h"
#include "ui/kbd.h"
#include "base/index_path.h"
#include "base/virtual_list.h"

namespace gpui {

namespace component {

// A single command. Rust's CommandItem is a render element rather than a
// business object: the application keeps its own model and answers a select
// or a confirm through the IndexPath it is told about.
struct CommandItem {
    Str label = {};
    // CommandItem::keywords: extra terms the search matches besides the
    // label. The caller's array, like everything else on an item.
    const Str* keywords = nullptr;
    int nKeywords = 0;
    IconName icon = IconName::None;
    // CommandItem::action: what a confirm dispatches, and whose binding the
    // row shows at its trailing end. An action here is the hash of its name
    // and `actionArg` is the rest of it — ActionEvent::arg.
    uint32_t action = 0;
    int64_t actionArg = 0;
    // The context the binding is looked up in, for a chord bound under one.
    const char* actionContext = nullptr;
    // A check at the right end of the row. A resolved binding takes that
    // slot, so an item with one shows no check.
    bool checked = false;
    bool disabled = false;
    // CommandItem::child: the whole row drawn by the caller in place of the
    // icon and the label — including any keybinding hint, which only the
    // default row adds. Rust's is a closure; a builder here is handed the
    // item it is drawing. The row may be any height: the palette lays it out
    // on its own to learn it, as Rust measures every row with
    // `layout_as_root` once they scroll into view.
    El* (*content)(Ctx* cx, const CommandItem* item) = nullptr;
    // What the caller knows the row by, for one that would rather not map an
    // IndexPath back to its own model. Rides along on every event.
    int64_t data = 0;
};

// A titled section of items. The heading is hidden while every item in the
// group is filtered out.
struct CommandGroup {
    Str heading = {};
    const CommandItem* items = nullptr;
    int nItems = 0;
};

enum class CommandEntryKind : uint8_t {
    Item,
    Group,
    // A divider. One that ends up leading, trailing or next to another
    // separator once the query has filtered the list is not drawn.
    Separator
};

// A top-level entry. Rust's is an enum of the three; a tagged struct here,
// since a caller writes them out as one static array.
struct CommandEntry {
    CommandEntryKind kind = CommandEntryKind::Item;
    CommandItem item = {};
    CommandGroup group = {};
};

CommandEntry CommandEntryOf(const CommandItem& item);
CommandEntry CommandEntryOf(const CommandGroup& group);
CommandEntry CommandSeparatorEntry();

// CommandItem::matches: a case-insensitive substring of the label or of one
// of the keywords. An empty query matches everything.
bool CommandItemMatches(const CommandItem* item, Str query);

// One rendered line. Groups are flattened into headings and items so the list
// is a single sequence of rows, which is what the virtual list scrolls over.
enum class CommandRowKind : uint8_t {
    Heading,
    Item,
    Separator
};

struct CommandRow {
    CommandRowKind kind = CommandRowKind::Item;
    Str heading = {};
    // Which match this row shows, for CommandRowKind::Item.
    int match = 0;
};

// An item that survived the current query, and where it landed.
struct CommandMatch {
    int entry = 0;
    int itemIx = 0;
    // The item's place in the model as it was given, before any filtering:
    // an ungrouped item is section 0 and its own position, a grouped one is
    // its group and its position in it. This is what a select or a confirm
    // reports.
    IndexPath path = {};
    int row = 0;
    bool disabled = false;
    int64_t data = 0;
};

enum class CommandEventKind : uint8_t {
    Query,
    Select,
    Confirm,
    Cancel
};

struct CommandEvent {
    CommandEventKind kind = CommandEventKind::Select;
    IndexPath path = {};
    Str query = {};
    int64_t data = 0;
};

// command/state.rs CONTEXT and init: escape, enter, up and down under
// "Command".
Str CommandContext();
void CommandInitKeys();

// measured_rows: one slot per row. `set` means it was laid out at the
// current list width; `stroke` is the hint it showed then.
struct CommandRowMeasure {
    bool set = false;
    bool hasStroke = false;
    Keystroke stroke = {};
};

struct CommandState {
    // Rust's CommandState owns its query input and subscribes to its Change
    // event; the field is a member here, and a change is what `applied` no
    // longer matches — the same test its `applied_query` makes.
    InputState query;
    VirtualListScrollHandle scroll = {};
    // The model the last Command render installed. The caller's array.
    const CommandEntry* entries = nullptr;
    int nEntries = 0;
    bool searchable = true;
    // Command::filterable: whether the query filters the entries here. Off is
    // a palette whose source already answered the query — an async search —
    // where a local substring pass only drops matches the source understood.
    bool filterable = true;
    bool highlightMatches = false;
    Str HighlightedQuery() const;
    Vec<CommandRow> rows;
    Vec<CommandMatch> matched;
    // Each row's height: Rust's `row_sizes`. Standard rows start at the
    // template height. Visible rows are laid out once the list width is
    // known; before that they keep the template. An equal model is not measured
    // again (#3268). A model with a custom row is never equal, since the row
    // can read state outside the item.
    Vec<float> rowSizes;
    // The list's max height, used to guess which rows are visible before the
    // scroll handle has a viewport. -1 until a command render sets it.
    float listMaxH = -1;
    // The row a scroll this frame is bringing into view, so a resize of a
    // row above it can ask for that scroll again.
    int scrolledRow = -1;
    // measured_rows: whether each row has been laid out at the current width,
    // and the keystroke its hint showed then.
    Vec<CommandRowMeasure> measuredRows;
    bool needsMeasure = true;
    // The rows are the ones `rowSizes` was built for, so the next measure can
    // start from those heights rather than from the templates. `rowsKey` is
    // what tells: the rows and the paths of their items, folded into one
    // number, since the previous rows point into a model that may be gone.
    bool keepsRowSizes = false;
    uint64_t rowsKey = 0;
    // CommandEntry::same_layout over the whole model, as a fingerprint of
    // what filters and measures: the caller's array may be gone by the next
    // render, so the previous model is kept as its hash rather than itself.
    // 0 is a model that is never equal to another.
    uint64_t layoutKey = 0;
    // ListMeasurementKey: the list's content width, the rem size and the
    // font its rows inherit where it was laid out last frame, and the ones the
    // sizes were measured with. A width of -1 is not laid out yet, which
    // measures at MinContent as Rust does before the list's first prepaint.
    float listW = -1;
    float listFont = 0;
    float measuredW = -1;
    float measuredFont = 0;
    // The rem size the rows were measured at: their padding is in rems.
    float measuredRem = 0;
    // Cached single-line template heights for the current font and rem size.
    // 0 means not measured yet.
    float templateHeading = 0;
    float templateItem = 0;
    float templateFont = -1;
    float templateRem = -1;
    // How many times the rows have been measured, for the tests.
    int measureCount = 0;
    // Which match is highlighted, as an index into `matched`.
    int selected = -1;
    // set_selected_index(None): an owner that cleared the highlight keeps it
    // cleared through the next model install, rather than the install putting
    // it back on the first item.
    bool preserveNoSelection = false;
    bool loading = false;
    // deferred_scroll_to_item: the row to bring into view at the next layout.
    int pendingScroll = -1;
    // The query the matches were last worked out for, owned so that a change
    // can be seen. Rust's `applied_query`.
    Vec<char> applied;
    Listener onQuery = {};
    Listener onSelect = {};
    Listener onConfirm = {};
    Listener onCancel = {};

    static void OnRowClick(CommandState* self, Ctx* cx, const ClickEvent* ev,
                           int64_t match);
    static void OnRowHover(CommandState* self, Ctx* cx, const HoverEvent* ev,
                           int64_t match);
    static void OnAction(CommandState* self, Ctx* cx, const ActionEvent* ev);

    ~CommandState() {
        VecReset(rows);
        VecReset(matched);
        VecReset(rowSizes);
        VecReset(measuredRows);
        VecReset(applied);
    }
};

// install_model: the entries this render is showing, the matches they come to
// under the query, and the selection carried across — by the item's path, so
// filtering does not move the highlight onto somebody else.
void CommandInstall(CommandState* s, Ctx* cx, const CommandEntry* entries,
                    int nEntries, bool searchable, bool filterable = true);
// The highlighted item's path in the model as it was given, before filtering.
// False when nothing is highlighted.
bool CommandSelectedIndex(const CommandState* s, IndexPath* out);
// Highlight an item by that path, or clear the highlight with null. A path
// that is filtered out or disabled clears it; a visible one is scrolled to.
void CommandSetSelectedIndex(CommandState* s, Ctx* cx, const IndexPath* path);
// select_by: the highlight moves `step` items on, wrapping around and
// skipping the disabled ones. Private in Rust; the seam the arrow keys and
// the tests both go through here.
void CommandSelectBy(CommandState* s, Ctx* cx, int step);
// The number of items matching the current query.
int CommandMatchedCount(const CommandState* s);
// Replace the query, as if it had been typed.
void CommandSetQuery(CommandState* s, Ctx* cx, Str query);
// Show or hide the field's spinner, which also suppresses the empty message:
// a search in flight has nothing to show yet, which is not the same as no
// match.
void CommandSetLoading(CommandState* s, Ctx* cx, bool loading);

struct Command {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Str id = {};
    Entity<CommandState> state = {};
    const CommandEntry* entries = nullptr;
    int nEntries = 0;
    bool searchable = true;
    bool filterable = true;
    bool highlightMatches = false;
    Str placeholder = {};
    Str ariaLabel = {};
    Str accessibilityId = {};
    // Command::empty / header / footer: Rust builds them from a closure it
    // hands the state; they are elements here, built by the caller for this
    // frame like every other child.
    El* empty = nullptr;
    El* header = nullptr;
    El* footer = nullptr;
    // The header built the way Rust builds it: from the state, once this
    // render has installed the model — so a header that reports
    // `matched_count` counts the matches for the query now in the field
    // rather than the last frame's. Takes precedence over `header`.
    El* (*headerFn)(Ctx* cx, const CommandState* s) = nullptr;
    // CommandOptions::max_h; below 0 is the default, rems(18.75).
    float maxH = -1;
    UiSize size = UiSize::Medium;
    bool bordered = true;
    // -1 defers to the platform. 0 off, 1 on.
    int scrollBounce = -1;
    float w = kFill;
    // impl Styled for Command: the refinement Rust keeps in
    // `CommandOptions::style` and lays over the palette's box after its
    // surface and border (`.refine_style(&self.options.style)`).
    Style style = {};
    uint32_t styleSet = 0;
    Listener onQuery = {};
    Listener onSelect = {};
    Listener onConfirm = {};
    Listener onCancel = {};

    static Command* New(Ctx* cx, Str id, Entity<CommandState> state);
    Command* Entries(const CommandEntry* entries, int n);
    // The ungrouped form: the items occupy section 0 and keep the position
    // they were given, which is what Rust's `.items(..)` comes to.
    Command* Items(const CommandItem* items, int n);
    Command* Searchable(bool v);
    // Keep the field, the spinner and the keys, and leave the filtering to
    // whoever answers `OnQuery`. A query change then hands the highlight back
    // to the first item rather than to a local textual match.
    Command* Filterable(bool v);
    Command* HighlightMatches(bool v = true);
    Command* Placeholder(Str s);
    // Sets the search field's accessible name. When unset, the name follows
    // the placeholder. Applies only when the search field is shown.
    Command* AriaLabel(Str label);
    // The author id platform accessibility clients read.
    Command* AccessibilityId(Str value);
    Command* Empty(El* e);
    Command* Header(El* e);
    Command* Header(El* (*build)(Ctx* cx, const CommandState* s));
    Command* Footer(El* e);
    Command* MaxH(float v);
    // Sizes the search field, including its text and icon.
    Command* WithSize(UiSize value);
    Command* Bordered(bool v);
    Command* ScrollBounce(bool v);
    Command* W(float v);
    Command* Refine(const Style& s, uint32_t fields);
    Command* OnQuery(Listener fn);
    Command* OnSelect(Listener fn);
    Command* OnConfirm(Listener fn);
    Command* OnCancel(Listener fn);
    El* IntoEl();
};

} // namespace component
} // namespace gpui
#endif // GPUI_UI_COMMAND_H_
