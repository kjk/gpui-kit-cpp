/* Ported from crates/ui/src/command.
 *
 * The palette's model: which items a query leaves, what the rows around them
 * come to — a heading only for a group that kept something, a separator only
 * where something follows it — and where the highlight goes. An item's index
 * path is its place in the model as it was given, before any filtering, which
 * is what keeps a filtered selection pointing at the right business object. */

#include "Test.h"

using namespace gpui;
using namespace gpui::component;

static const Str kEmojiKeywords[] = {StrL("smile"), StrL("icon")};

static const CommandItem kSuggestions[] = {
    {StrL("Calendar")},
    {StrL("Search Emoji"), kEmojiKeywords, 2},
    // The disabled one, which the highlight skips.
    {StrL("Calculator"), nullptr, 0, IconName::None, 0, 0, nullptr, false,
     true},
};
static const CommandItem kSettings[] = {
    {StrL("Profile")},
    {StrL("Billing")},
};
static const CommandGroup kSuggestionsGroup = {StrL("Suggestions"),
                                               kSuggestions, 3};
static const CommandGroup kSettingsGroup = {StrL("Settings"), kSettings, 2};

static void Install(CommandState* s, const CommandEntry* entries, int n,
                    const char* query) {
    InputSetValue(&s->query, query ? Str(query) : Str{});
    CommandInstall(s, nullptr, entries, n, true);
}

static void TheQueryIsACaseInsensitiveSubstringOfTheLabelOrAKeyword() {
    utassert(CommandItemMatches(&kSuggestions[0], StrL("cal")));
    utassert(CommandItemMatches(&kSuggestions[0], StrL("CALENDAR")));
    // The keywords are searched beside the label, so "smile" finds the emoji
    // item whose label does not contain it.
    utassert(CommandItemMatches(&kSuggestions[1], StrL("smile")));
    utassert(!CommandItemMatches(&kSuggestions[1], StrL("smiley")));
    // An empty query matches everything, as `contains("")` does.
    utassert(CommandItemMatches(&kSuggestions[2], StrL("")));

    CommandItem unicode = {};
    unicode.label = StrL("Über Settings");
    const Str keywords[] = {StrL("命令面板")};
    unicode.keywords = keywords;
    unicode.nKeywords = 1;
    utassert(CommandItemMatches(&unicode, StrL("über")));
    utassert(CommandItemMatches(&unicode, StrL("命令")));
    utassert(!CommandItemMatches(&unicode, StrL("missing")));
}

static void GroupsFlattenIntoHeadingsAndItems() {
    CommandEntry entries[2] = {CommandEntryOf(kSuggestionsGroup),
                               CommandEntryOf(kSettingsGroup)};
    CommandState s;
    Install(&s, entries, 2, nullptr);
    // Two headings and five items.
    utassert(len(s.rows) == 7);
    utassert(s.rows[0].kind == CommandRowKind::Heading);
    utassert(s.rows[1].kind == CommandRowKind::Item);
    utassert(s.rows[4].kind == CommandRowKind::Heading);
    utassert(CommandMatchedCount(&s) == 5);
    // Group and item positions, with no ungrouped section in front of them.
    utassert(s.matched[0].path.section == 0 && s.matched[0].path.row == 0);
    utassert(s.matched[3].path.section == 1 && s.matched[3].path.row == 0);
}

static void AHeadingIsHiddenWhileItsGroupIsFilteredOut() {
    CommandEntry entries[2] = {CommandEntryOf(kSuggestionsGroup),
                               CommandEntryOf(kSettingsGroup)};
    CommandState s;
    Install(&s, entries, 2, "profile");
    // Only the Settings group kept anything, so only its heading is drawn.
    utassert(len(s.rows) == 2);
    utassert(s.rows[0].kind == CommandRowKind::Heading);
    utassert(CommandMatchedCount(&s) == 1);
    // And the item still reports where it was given, not where it landed.
    utassert(s.matched[0].path.section == 1 && s.matched[0].path.row == 0);
}

static void UngroupedItemsKeepTheirGivenRow() {
    CommandItem items[3] = {{StrL("Alpha")}, {StrL("Beta")}, {StrL("Gamma")}};
    CommandEntry entries[3] = {CommandEntryOf(items[0]),
                               CommandEntryOf(items[1]),
                               CommandEntryOf(items[2])};
    CommandState s;
    Install(&s, entries, 3, "gam");
    utassert(CommandMatchedCount(&s) == 1);
    // Section 0 and the position it was given — filtering does not renumber
    // it to 0, which is the whole point of the input-model coordinates.
    utassert(s.matched[0].path.section == 0 && s.matched[0].path.row == 2);
}

static void AnUngroupedSectionComesBeforeTheGroups() {
    CommandItem loose = {StrL("Loose")};
    CommandEntry entries[2] = {CommandEntryOf(loose),
                               CommandEntryOf(kSettingsGroup)};
    CommandState s;
    Install(&s, entries, 2, nullptr);
    utassert(s.matched[0].path.section == 0);
    // The group follows the implicit ungrouped section.
    utassert(s.matched[1].path.section == 1);
}

static void ASeparatorIsDrawnOnlyWhereSomethingFollowsIt() {
    CommandEntry entries[5] = {
        CommandSeparatorEntry(), CommandEntryOf(kSuggestionsGroup),
        CommandSeparatorEntry(), CommandEntryOf(kSettingsGroup),
        CommandSeparatorEntry()};
    CommandState s;
    Install(&s, entries, 5, nullptr);
    // The leading and the trailing one are dropped; the one between the two
    // groups is kept.
    int separators = 0;
    for (int i = 0; i < len(s.rows); i++) {
        if (s.rows[i].kind == CommandRowKind::Separator) {
            separators++;
        }
    }
    utassert(separators == 1);
    utassert(s.rows[0].kind == CommandRowKind::Heading);
    utassert(s.rows[len(s.rows) - 1].kind == CommandRowKind::Item);

    // And a query that empties the second group drops that one too.
    Install(&s, entries, 5, "calendar");
    for (int i = 0; i < len(s.rows); i++) {
        utassert(s.rows[i].kind != CommandRowKind::Separator);
    }
}

static void TheHighlightStartsOnTheFirstItemThatCanBeConfirmed() {
    CommandEntry entries[1] = {CommandEntryOf(kSuggestionsGroup)};
    CommandState s;
    Install(&s, entries, 1, nullptr);
    IndexPath path = {};
    utassert(CommandSelectedIndex(&s, &path));
    utassert(path.section == 0 && path.row == 0);

    // A query that leaves only the disabled item leaves nothing highlighted.
    Install(&s, entries, 1, "calculator");
    utassert(CommandMatchedCount(&s) == 1);
    utassert(!CommandSelectedIndex(&s, &path));
}

static void TheArrowsWrapAroundAndSkipTheDisabled() {
    CommandEntry entries[1] = {CommandEntryOf(kSuggestionsGroup)};
    CommandState s;
    Install(&s, entries, 1, nullptr);
    IndexPath path = {};
    CommandSelectBy(&s, nullptr, 1);
    utassert(CommandSelectedIndex(&s, &path) && path.row == 1);
    // Calculator is disabled, so down from Search Emoji wraps to Calendar.
    CommandSelectBy(&s, nullptr, 1);
    utassert(CommandSelectedIndex(&s, &path) && path.row == 0);
    // And up from the first goes to the last one that is not disabled.
    CommandSelectBy(&s, nullptr, -1);
    utassert(CommandSelectedIndex(&s, &path) && path.row == 1);
}

static void TheHighlightFollowsItsItemAcrossAModelInstall() {
    CommandEntry entries[1] = {CommandEntryOf(kSuggestionsGroup)};
    CommandState s;
    Install(&s, entries, 1, nullptr);
    CommandSelectBy(&s, nullptr, 1);
    IndexPath path = {};
    utassert(CommandSelectedIndex(&s, &path) && path.row == 1);
    // The same model again — the highlight is on the item, not on the row.
    CommandInstall(&s, nullptr, entries, 1, true);
    utassert(CommandSelectedIndex(&s, &path) && path.row == 1);
}

static void AClearedHighlightStaysCleared() {
    CommandEntry entries[1] = {CommandEntryOf(kSuggestionsGroup)};
    CommandState s;
    Install(&s, entries, 1, nullptr);
    CommandSetSelectedIndex(&s, nullptr, nullptr);
    IndexPath path = {};
    utassert(!CommandSelectedIndex(&s, &path));
    // An install does not put it back on the first item.
    CommandInstall(&s, nullptr, entries, 1, true);
    utassert(!CommandSelectedIndex(&s, &path));
    // Naming a path highlights it again.
    IndexPath second = IndexPathNew(1).Section(0);
    CommandSetSelectedIndex(&s, nullptr, &second);
    utassert(CommandSelectedIndex(&s, &path) && path.row == 1);
    // A disabled one does not, and clears what there was.
    IndexPath disabled = IndexPathNew(2).Section(0);
    CommandSetSelectedIndex(&s, nullptr, &disabled);
    utassert(!CommandSelectedIndex(&s, &path));
}

static void AQueryChangeResetsTheHighlight() {
    CommandEntry entries[1] = {CommandEntryOf(kSuggestionsGroup)};
    CommandState s;
    Install(&s, entries, 1, nullptr);
    CommandSelectBy(&s, nullptr, 1);
    IndexPath path = {};
    utassert(CommandSelectedIndex(&s, &path) && path.row == 1);
    // A new query re-filters and puts the highlight on the first item that
    // can be confirmed, rather than carrying the old one across.
    Install(&s, entries, 1, "cal");
    utassert(CommandSelectedIndex(&s, &path) && path.row == 0);
}

static void AnUnfilterablePaletteKeepsEveryItem() {
    CommandEntry entries[2] = {CommandEntryOf(kSuggestionsGroup),
                               CommandEntryOf(kSettingsGroup)};
    CommandState s;
    Install(&s, entries, 2, nullptr);
    IndexPath second = IndexPathNew(1).Section(1);
    CommandSetSelectedIndex(&s, nullptr, &second);

    // "Bil" locally matches only Billing. A palette whose source answers the
    // query keeps every row it was given...
    InputSetValue(&s.query, Str("Bil"));
    CommandInstall(&s, nullptr, entries, 2, true, false);
    utassert(CommandMatchedCount(&s) == 5);
    // ...and the highlight goes back to the first item rather than to the
    // textual match.
    IndexPath path = {};
    utassert(CommandSelectedIndex(&s, &path));
    utassert(path.section == 0 && path.row == 0);

    // The same query with the filtering on is the one item it matches.
    CommandInstall(&s, nullptr, entries, 2, true, true);
    utassert(CommandMatchedCount(&s) == 1);
}

// state.rs after 466e6da8: a hover selection does not scroll, and neither
// does the model reinstall the notify it causes — otherwise the list moves a
// frame later and slides the next row under the resting cursor.
static void AReinstalledModelDoesNotScrollAPreservedSelection() {
    CommandEntry entries[1] = {CommandEntryOf(kSuggestionsGroup)};
    CommandState s;
    Install(&s, entries, 1, nullptr);
    // The install seeds the highlight and asks for the scroll that goes with
    // it; the frame that renders consumes it.
    s.pendingScroll = -1;

    // A pointer-style selection: the highlight moves, nothing scrolls.
    HoverEvent hover = {};
    hover.hovered = true;
    CommandState::OnRowHover(&s, nullptr, &hover, 1);
    IndexPath path = {};
    utassert(CommandSelectedIndex(&s, &path) && path.row == 1);
    utassert(s.pendingScroll == -1);

    // The host re-render that notify causes reinstalls the model with the
    // selection preserved. That must not scroll either.
    CommandInstall(&s, nullptr, entries, 1, true);
    utassert(CommandSelectedIndex(&s, &path) && path.row == 1);
    utassert(s.pendingScroll == -1);

    // Keyboard navigation still reveals what it moves to.
    CommandSelectBy(&s, nullptr, 1);
    utassert(CommandSelectedIndex(&s, &path) && path.row == 0);
    utassert(s.pendingScroll == s.matched[s.selected].row);
}

static void AQueryIsTrimmedBeforeItIsMatched() {
    CommandEntry entries[1] = {CommandEntryOf(kSuggestionsGroup)};
    CommandState s;
    Install(&s, entries, 1, "  calendar  ");
    utassert(CommandMatchedCount(&s) == 1);
}

// A custom row of a stated height: Rust's tests build theirs as
// `div().h(px(84.))`, with the item row's own py_1p5 around it.
static El* TallRow(Ctx* cx, const CommandItem*) {
    return Div(cx->a)->W(kFill)->H(72);
}
static El* ShortRow(Ctx* cx, const CommandItem*) {
    return Div(cx->a)->W(kFill)->H(32);
}

// state.rs reinstalling_an_unchanged_model_keeps_the_measured_rows (#3268):
// a host re-render hands the palette an equal model, and its rows and their
// sizes stay as they were without being measured again. A custom row, a
// changed label and a changed disabled flag are measured again, and the
// matches stay right.
static void ReinstallingAnUnchangedModelKeepsTheMeasuredRows() {
    CommandEntry entries[2] = {CommandEntryOf(kSuggestionsGroup),
                               CommandEntryOf(kSettingsGroup)};
    CommandState s;
    Install(&s, entries, 2, nullptr);
    utassert(CommandMatchedCount(&s) == 5);
    utassert(s.measureCount == 1);
    float sizes[8] = {};
    int nSizes = len(s.rowSizes);
    utassert(nSizes == 7);
    for (int i = 0; i < nSizes && i < 8; i++) {
        sizes[i] = s.rowSizes[i];
    }

    // A freshly built but equal model: no measuring.
    CommandEntry again[2] = {CommandEntryOf(kSuggestionsGroup),
                             CommandEntryOf(kSettingsGroup)};
    Install(&s, again, 2, nullptr);
    utassert(s.measureCount == 1);
    utassert(CommandMatchedCount(&s) == 5);
    utassert(len(s.rowSizes) == nSizes);
    for (int i = 0; i < nSizes && i < 8; i++) {
        utassertnear(s.rowSizes[i], sizes[i]);
    }

    // A changed label is measured again.
    CommandItem renamed[2] = {{StrL("Profile and account")}, {StrL("Billing")}};
    CommandGroup renamedGroup = {StrL("Settings"), renamed, 2};
    CommandEntry relabeled[2] = {CommandEntryOf(kSuggestionsGroup),
                                 CommandEntryOf(renamedGroup)};
    Install(&s, relabeled, 2, nullptr);
    utassert(s.measureCount == 2);
    // So is a changed disabled flag, and it is what the matches see.
    renamed[1].disabled = true;
    Install(&s, relabeled, 2, nullptr);
    utassert(s.measureCount == 3);
    utassert(s.matched[4].disabled);
    Install(&s, relabeled, 2, nullptr);
    utassert(s.measureCount == 3);

    // A new query is new rows.
    Install(&s, relabeled, 2, "bill");
    utassert(s.measureCount == 4);
    utassert(len(s.rowSizes) == len(s.rows));
}

// state.rs custom rows: each one is laid out on its own and the list is
// handed that height, the standard rows beside them keeping theirs. That
// holds before the list width is known too, or the list would open at one
// height and settle at another. A model with a custom row is measured on every
// install, since the row can read state outside the item.
static void ACustomRowIsMeasured() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.app = &app;
    cx.a = a;

    CommandItem tall = {StrL("Tall")};
    tall.content = &TallRow;
    CommandItem shortRow = {StrL("Short")};
    shortRow.content = &ShortRow;
    CommandItem plain = {StrL("Plain")};
    CommandEntry entries[4] = {CommandEntryOf(tall), CommandSeparatorEntry(),
                               CommandEntryOf(plain), CommandEntryOf(shortRow)};
    CommandState s;
    CommandInstall(&s, &cx, entries, 4, true);
    utassert(len(s.rows) == 4 && len(s.rowSizes) == 4);
    float itemH = 14.f * kLineHeight + 12.f;
    utassertnear(s.rowSizes[0], 84.f);
    utassertnear(s.rowSizes[1], 9.f);
    utassertnear(s.rowSizes[2], itemH);
    utassertnear(s.rowSizes[3], 44.f);
    int measured = s.measureCount;
    CommandInstall(&s, &cx, entries, 4, true);
    utassert(s.measureCount == measured + 1);
    utassertnear(s.rowSizes[0], 84.f);

    s.listW = 240;
    CommandInstall(&s, &cx, entries, 4, true);
    utassert(s.measureCount == measured + 2);
    utassertnear(s.rowSizes[0], 84.f);
    utassertnear(s.rowSizes[1], 9.f);
    utassertnear(s.rowSizes[2], itemH);
    utassertnear(s.rowSizes[3], 44.f);

    // The rows are measured at the width the list's content had last
    // frame, and a new width is measured again.
    CommandItem plainOnly[1] = {{StrL("Plain")}};
    CommandEntry one[1] = {CommandEntryOf(plainOnly[0])};
    CommandState w;
    CommandInstall(&w, &cx, one, 1, true);
    utassert(w.measuredW < 0);
    int before = w.measureCount;
    w.listW = 240;
    CommandInstall(&w, &cx, one, 1, true);
    utassert(w.measureCount == before + 1 && w.measuredW == 240.f);
    CommandInstall(&w, &cx, one, 1, true);
    utassert(w.measureCount == before + 1);

    AppGlobalClear(&app);
    ArenaDelete(a);
}

// state.rs off_screen_custom_rows_are_not_measured_until_scrolled_into_view.
// The last row is custom and below a 200px viewport, so installing the model
// must not build it. Selecting it does.
static int gOffscreenBuilds = 0;
static El* OffscreenTall(Ctx* cx, const CommandItem*) {
    gOffscreenBuilds++;
    return Div(cx->a)->W(kFill)->H(72);
}

static void OffScreenCustomRowIsNotMeasuredUntilScrolled() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.app = &app;
    cx.a = a;

    CommandItem items[100] = {};
    CommandEntry entries[100] = {};
    for (int i = 0; i < 100; i++) {
        items[i].label = StrL("Command item");
    }
    items[99].content = &OffscreenTall;
    for (int i = 0; i < 100; i++) {
        entries[i] = CommandEntryOf(items[i]);
    }
    CommandState s;
    s.listMaxH = 200;
    s.listW = 240;
    gOffscreenBuilds = 0;
    CommandInstall(&s, &cx, entries, 100, false);
    utassert(gOffscreenBuilds == 0);
    utassert(len(s.rowSizes) == 100);

    s.selected = 99;
    s.pendingScroll = 99;
    CommandInstall(&s, &cx, entries, 100, false);
    utassert(gOffscreenBuilds > 0);
    utassertnear(s.rowSizes[99], 84.f);

    AppGlobalClear(&app);
    ArenaDelete(a);
}

static void CollectRole(El* e, AccessibilityRole role, El** out, int* n,
                        int cap) {
    if (!e || *n >= cap) {
        return;
    }
    if (e->accessibility.role == role) {
        out[(*n)++] = e;
    }
    for (El* c = e->first; c; c = c->next) {
        CollectRole(c, role, out, n, cap);
    }
}

// search.rs command_rows_are_named_after_their_items. The row text is not
// its own accessibility node, so each option carries the item's label,
// including a disabled row. Custom content with no label stays unnamed.
static void CommandRowsAreNamedAfterTheirItems() {
    App app = {};
    component::Init(&app);
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* a = ArenaNew();
    win->frameArena = a;
    Ctx cx = {&app, win, a, {}};
    Entity<CommandState> state = EntityNewState<CommandState>(&app);
    CommandItem items[4] = {};
    items[0].label = StrL("Open");
    items[1].label = StrL("Delete");
    items[1].disabled = true;
    items[2].label = StrL("Save");
    items[3].content = [](Ctx* rowCx, const CommandItem*) {
        return Div(rowCx->a)->Child(TextEl(rowCx->a, StrL("custom")));
    };
    El* root =
        Command::New(&cx, StrL("named"), state)->Items(items, 4)->IntoEl();
    LayoutEl(&win->paint, root, 0, 0, 320, 400, 14, Rgba{});
    El* rows[8] = {};
    int n = 0;
    CollectRole(root, AccessibilityRole::ListBoxOption, rows, &n, 8);
    utassert(n == 4);
    if (n == 4) {
        utassert(rows[0]
                     ->accessibility.role == AccessibilityRole::ListBoxOption);
        utassert(StrEq(rows[0]->accessibility.label, StrL("Open")));
        utassert(StrEq(rows[1]->accessibility.label, StrL("Delete")));
        utassert(rows[1]->accessibility.disabled);
        utassert(StrEq(rows[2]->accessibility.label, StrL("Save")));
        utassert(len(rows[3]->accessibility.label) == 0);
    }
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(a);
}

struct CommandSearchView {
    Entity<CommandState> command;
    Str placeholder;
    Str ariaLabel;
    bool searchable = true;

    static El* Render(CommandSearchView* self, Ctx* cx) {
        static const CommandItem items[] = {{StrL("Open")}, {StrL("Save")}};
        return Command::New(cx, StrL("commands"), self->command)
            ->Items(items, dimofi(items))
            ->Searchable(self->searchable)
            ->Placeholder(self->placeholder)
            ->AriaLabel(self->ariaLabel)
            ->IntoEl();
    }
};

// search.rs command_search_name_is_independent_of_its_placeholder.
static void CommandSearchNameIsIndependentOfItsPlaceholder() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<CommandSearchView>(app);
    auto* self = view.Get(app);
    self->command = EntityNewState<CommandState>(app);
    auto* command = self->command.Get(app);
    Window* win = TestWindowOpen(app, view, 640, 480, 1);
    InputFocus(&command->query, app, win);

    const Str first = StrL("Find an action...");
    const Str second = StrL("Search actions by name...");
    const Str label = StrL("Command search");
    const Str quick = StrL("Quick actions");
    const struct {
        Str label;
        Str placeholder;
        Str expected;
    } cases[] = {{},
                 {{}, first, first},
                 {label, first, label},
                 {label, second, label},
                 {quick, second, quick},
                 {StrL(""), second, StrL("")},
                 {{}, second, second}};
    const Str values[] = {StrL(""), StrL("Save")};
    for (Str value : values) {
        if (len(value)) TestSimulateInput(win, value);
        for (const auto& test : cases) {
            self->placeholder = test.placeholder;
            self->ariaLabel = test.label;
            TestDraw(win);
            const AccessibilityNode* input = nullptr;
            int inputIndex = -1;
            for (int i = 0; i < len(win->accessibility); i++) {
                const auto& node = win->accessibility[i];
                if (node.info.role == AccessibilityRole::TextInput) {
                    utassert(!input);
                    input = &node;
                    inputIndex = i;
                }
            }
            utassert(input);
            if (!input) continue;
            Str placeholder = test.placeholder.s ? test.placeholder
                                                 : Tr("Command.placeholder");
            Str expected = test.expected.s ? test.expected : placeholder;
            utassert(input->info.label.s && StrEq(input->info.label, expected));
            utassert(StrEq(input->info.placeholder, placeholder));
            utassert(StrEq(WindowAccessibilityTextValue(*input), value));
            utassert(WindowAccessibilityFocusIndex(win) == inputIndex);
        }
        utassert(CommandMatchedCount(command) == (len(value) ? 1 : 2));
    }

    self->ariaLabel = label;
    self->searchable = false;
    TestDraw(win);
    for (const auto& node : win->accessibility) {
        utassert(node.info.role != AccessibilityRole::TextInput);
        utassert(!StrEq(node.info.label, label));
    }
    TestAppFree(app);
}

struct CommandOpeningView {
    Entity<CommandState> command;
    bool open = false;
    Bounds bounds = {};

    static El* Row(Ctx* cx, const CommandItem*) {
        return Div(cx->a)->H(16)->Child(TextEl(cx->a, StrL("Item")));
    }

    static El* Render(CommandOpeningView* self, Ctx* cx) {
        static CommandItem items[] = {{StrL("Item 0")},
                                      {StrL("Item 1")},
                                      {StrL("Item 2")},
                                      {StrL("Item 3")}};
        El* root = Div(cx->a)->SizeFull()->FlexCol();
        if (!self->open) {
            return root;
        }
        for (CommandItem& item : items) item.content = &Row;
        return root->Child(
            Div(cx->a)
                ->W(300)
                ->BoundsOut(&self->bounds)
                ->Child(Command::New(cx, StrL("commands"), self->command)
                            ->Items(items, dimofi(items))
                            ->MaxH(200)
                            ->IntoEl()));
    }
};

// state.rs custom_rows_open_at_their_settled_height. A popup sized by its
// command must not change height right after it opens, so custom rows need
// their own height from the first frame.
static void CustomRowsOpenAtTheirSettledHeight() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<CommandOpeningView>(app);
    auto* self = view.Get(app);
    self->command = EntityNewState<CommandState>(app);
    Window* win = TestWindowOpen(app, view, 640, 480, 1);
    TestDraw(win);
    for (int openIx = 0; openIx < 2; openIx++) {
        self->open = true;
        float heights[3] = {};
        for (float& height : heights) {
            TestDraw(win);
            height = self->bounds.h;
        }
        utassert(heights[2] > 4 * 16.f);
        utassertnear(heights[0], heights[2]);
        utassertnear(heights[1], heights[2]);
        self->open = false;
        TestDraw(win);
    }
    TestAppFree(app);
}

static const int kScrollRows = 60;

struct CommandScrollView {
    Entity<CommandState> command;
    CommandItem items[kScrollRows];
    float maxH = 350;
    float width = 400;
    static float contentH;

    static El* Row(Ctx* cx, const CommandItem*) {
        return Div(cx->a)->H(contentH)->Child(TextEl(cx->a, StrL("Item")));
    }

    static El* Render(CommandScrollView* self, Ctx* cx) {
        for (int i = 0; i < kScrollRows; i++) {
            self->items[i].label = StrDup(cx->a, fmt("Item %d", i));
            self->items[i].content = &Row;
        }
        return Div(cx->a)
            ->W(self->width)
            ->Child(Command::New(cx, StrL("commands"), self->command)
                        ->Items(self->items, kScrollRows)
                        ->MaxH(self->maxH)
                        ->IntoEl());
    }
};
float CommandScrollView::contentH = 20;

// The rows drawn in the last frame, by index: their boxes, empty for one that
// was not drawn. `list` is the box they scroll in.
static void CommandRowBoxes(Window* win, Bounds* rows, Bounds* list) {
    for (int i = 0; i < kScrollRows; i++) rows[i] = {};
    for (const AccessibilityNode& node : win->accessibility) {
        if (node.info.role == AccessibilityRole::ListBox) *list = node.bounds;
        if (node.info.role != AccessibilityRole::ListBoxOption) continue;
        if (!StrStartsWith(node.info.label, StrL("Item "))) continue;
        int ix = atoi(node.info.label.s + 5);
        if (ix >= 0 && ix < kScrollRows) rows[ix] = node.bounds;
    }
}

static bool CommandRowVisible(const Bounds& row, const Bounds& list) {
    return row.h > 31.9f && row.y >= list.y + 3.9f &&
           row.Bottom() <= list.Bottom() - 3.9f;
}

// state.rs custom_rows_stay_put_after_a_keyboard_scroll. The template is
// taller than these rows, and a host re-render measures custom rows again, so
// any height that falls back to the template shows up as the selected row
// moving after the key press.
static void CustomRowsStayPutAfterAKeyboardScroll() {
    CommandScrollView::contentH = 20;
    for (float maxH : {200.f, 350.f, 382.f}) {
        App* app = TestAppNew();
        component::Init(app);
        auto view = EntityNew<CommandScrollView>(app);
        auto* self = view.Get(app);
        self->maxH = maxH;
        self->command = EntityNewState<CommandState>(app);
        CommandState* s = self->command.Get(app);
        Window* win = TestWindowOpen(app, view, 500, 900, 1);
        InputFocus(&s->query, app, win);
        TestDraw(win);
        int last = kScrollRows - 1;
        int middle = last / 2;
        // Through the whole list and back, then up from a row selected in the
        // middle, above which nothing has been measured yet.
        for (int pass = 0; pass < 2; pass++) {
            int start = pass == 0 ? 0 : middle;
            int steps = pass == 0 ? last * 2 : middle;
            // A fresh model forgets the heights of the previous pass.
            s->keepsRowSizes = false;
            s->rowSizes.len = 0;
            s->needsMeasure = true;
            s->selected = start;
            s->pendingScroll = start;
            for (int i = 0; i < 3; i++) TestDraw(win);
            Bounds before[kScrollRows], after[kScrollRows], list = {};
            CommandRowBoxes(win, before, &list);
            for (int step = 0; step < steps; step++) {
                bool down = pass == 0 && step < last;
                TestSimulateKeystrokes(win, down ? "down" : "up");
                int ix = s->selected;
                float top = 0;
                for (int frame = 0; frame < 3; frame++) {
                    TestDraw(win);
                    CommandRowBoxes(win, after, &list);
                    if (frame == 0) top = after[ix].y;
                    utassertnear(after[ix].y, top);
                }
                utassert(CommandRowVisible(after[ix], list));
                // A row that was already fully visible needs no scroll.
                if (CommandRowVisible(before[ix], list)) {
                    utassertnear(after[ix].y, before[ix].y);
                }
                memcpy(before, after, sizeof(before));
            }
        }
        TestAppFree(app);
    }
}

// state.rs scrolled_custom_rows_stay_put_when_measured_again. Rows measured
// again at another width, or with other content, must not move from one frame
// to the next.
static void ScrolledCustomRowsStayPutWhenMeasuredAgain() {
    const struct {
        float contentH, width, nextContentH;
    } cases[] = {{20, 401, 20}, {50, 400, 20}};
    for (const auto& c : cases) {
        CommandScrollView::contentH = c.contentH;
        App* app = TestAppNew();
        component::Init(app);
        auto view = EntityNew<CommandScrollView>(app);
        auto* self = view.Get(app);
        self->command = EntityNewState<CommandState>(app);
        CommandState* s = self->command.Get(app);
        Window* win = TestWindowOpen(app, view, 500, 900, 1);
        InputFocus(&s->query, app, win);
        TestDraw(win);
        for (int i = 0; i < 40; i++) TestSimulateKeystrokes(win, "down");
        TestDraw(win);
        TestDraw(win);
        Bounds before[kScrollRows], first[kScrollRows], next[kScrollRows];
        Bounds list = {};
        CommandRowBoxes(win, before, &list);
        self->width = c.width;
        CommandScrollView::contentH = c.nextContentH;
        for (int frame = 0; frame < 4; frame++) {
            TestDraw(win);
            CommandRowBoxes(win, frame == 0 ? first : next, &list);
            utassert((frame == 0 ? first : next)[40].h > 0);
            if (frame == 0) continue;
            for (int i = 0; i < kScrollRows; i++) {
                if (first[i].h > 0 && next[i].h > 0) {
                    utassertnear(next[i].y, first[i].y);
                }
            }
        }
        if (c.contentH == c.nextContentH) {
            utassertnear(first[40].y, before[40].y);
        }
        CommandScrollView::contentH = 20;
        TestAppFree(app);
    }
}

static El* FindRole(El* e, AccessibilityRole role) {
    if (!e) {
        return nullptr;
    }
    if (e->accessibility.role == role) {
        return e;
    }
    for (El* c = e->first; c; c = c->next) {
        if (El* found = FindRole(c, role)) {
            return found;
        }
    }
    return nullptr;
}

// command/state.rs: the empty list is padded only while the empty state
// shows. A loading list with no rows leaves the container unpadded.
static void LoadingEmptyListIsNotPadded() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.app = &app;
    cx.a = a;
    Entity<CommandState> state = EntityNewState<CommandState>(&app);
    CommandState* s = state.Get(&app);
    utassert(s);
    s->loading = true;
    El* loading = Command::New(&cx, StrL("loading"), state)->IntoEl();
    El* list = FindRole(loading, AccessibilityRole::ListBox);
    utassert(list && list->style.pad.top == 0.f && list->first == nullptr);

    s->loading = false;
    El* empty = Command::New(&cx, StrL("empty"), state)->IntoEl();
    El* emptyList = FindRole(empty, AccessibilityRole::ListBox);
    utassert(emptyList && emptyList->style.pad.top == 4.f);
    utassert(emptyList->first != nullptr);

    AppGlobalClear(&app);
    ArenaDelete(a);
}

// command/state.rs: a_right_to_left_command_puts_its_shortcut_on_the_left.
static void ARightToLeftCommandPutsItsShortcutOnTheLeft() {
    App app;
    component::Init(&app);
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* arena = ArenaNew();
    win->frameArena = arena;
    Ctx cx = {&app, win, arena, {}};
    auto entity = EntityNewState<CommandState>(&app);
    CommandItem item = {};
    item.label = StrL("Item");
    item.action = ActionOf(StrL("test::OpenCommandItem"));
    KeyBinding binding = {"ctrl-o", item.action, nullptr};
    KeymapBind(&binding, 1);
    const LayoutDirection directions[] = {LayoutDirection::Ltr,
                                          LayoutDirection::Rtl};
    for (LayoutDirection direction : directions) {
        LayoutDirectionSetGlobal(&app, direction);
        El* root = Command::New(&cx, StrL("command"), entity)
                       ->Items(&item, 1)
                       ->W(320)
                       ->IntoEl();
        LayoutEl(&win->paint, root, 0, 0, 320, 400, 14, Rgba{});
        El* row = FindRole(root, AccessibilityRole::ListBoxOption);
        El* hint = row ? row->last : nullptr;
        utassert(hint && hint != row->first && hint->w > 0);
        if (hint) {
            if (direction == LayoutDirection::Rtl)
                utassert(hint->Bounds().CenterX() < 160.f);
            else
                utassert(hint->Bounds().CenterX() > 160.f);
        }
    }

    WindowKeyedFree(win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(arena);
    delete win;
    KeymapClear();
}

// impl Styled for Command: `.refine_style(&self.options.style)` lands on the
// palette's box after its popover surface and its border, so a caller's
// `min_h` or `rounded` wins over what the palette chose. And
// `.text_color(popover_foreground)` is what the rows inherit.
static void ACommandIsStyled() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.app = &app;
    cx.a = a;
    const Theme& th = ThemeNow(&app);

    Style refine = {};
    refine.minH = 320;
    refine.radius = 0;
    El* box = Command::New(&cx, StrL("styled"), {})
                  ->Refine(refine, StyleFieldMinHeight)
                  ->Refine(refine, StyleFieldRadius)
                  ->IntoEl();
    utassert(box->style.hasColor && RgbaEq(box->style.color, th.popoverFg));
    utassertnear(box->style.radius, th.radiusLg);
    ElStyleStates* states = box->StyleStates();
    utassert(states &&
             states->refineSet == (StyleFieldMinHeight | StyleFieldRadius));
    utassert(states && states->refine.minH == 320.f);
    utassert(states && states->refine.radius == 0.f);

    // Unstyled, the palette carries no refinement at all.
    El* plain = Command::New(&cx, StrL("plain"), {})->IntoEl();
    utassert(!plain->StyleStates() || plain->StyleStates()->refineSet == 0);

    // The new size fields refine the way the rest do, fraction and all.
    Style over = {};
    over.minW = 10;
    over.maxW = 20;
    over.maxWFrac = 0.5f;
    over.maxH = 30;
    over.relLengths = kRelMinW;
    Style into = {};
    StyleApplyFields(
        &into, over,
        StyleFieldMinWidth | StyleFieldMaxWidth | StyleFieldMaxHeight);
    utassert(into.minW == 10.f && into.maxW == 20.f && into.maxWFrac == 0.5f &&
             into.maxH == 30.f);
    utassert(into.minH == kAuto && into.relLengths == kRelMinW);

    AppGlobalClear(&app);
    ArenaDelete(a);
}

// command.rs Sizable: the field's dimensions and inherited icon size
// follow the Input. The result list keeps its own height cap.
static void CommandSizeStylesItsSearchField() {
    App app = {};
    component::Init(&app);
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    WindowSetRemSize(win, 20.f);
    Arena* a = ArenaNew();
    win->frameArena = a;
    Ctx cx = {&app, win, a, {}};
    auto state = EntityNewState<CommandState>(&app);
    struct Case {
        UiSize size;
        float height;
        float font;
        float gap;
    };
    Case cases[] = {{UiSize::Medium, 40.f, 17.5f, 6.f},
                    {UiSize::Small, 30.f, 17.5f, 4.f},
                    {UiSize::Large, 55.f, 20.f, 8.f},
                    {UiSize::Custom(16.f), 30.f, 14.f, 6.f}};
    for (const Case& test : cases) {
        auto* command =
            Command::New(&cx, StrL("sized"), state)->W(280)->MaxH(75);
        if (test.size != UiSize::Medium) command->WithSize(test.size);
        El* root = command->IntoEl();
        LayoutEl(&win->paint, root, 0, 0, 320, 400, 16, Rgba{});
        El* field = root->first->first->first;
        El* icon = field->first;
        El* text = FindRole(field, AccessibilityRole::TextInput);
        El* list = FindRole(root, AccessibilityRole::ListBox);
        utassertnear(root->w, 280.f);
        utassert(list && list->style.maxH == 75.f);
        utassertnear(field->h, test.height);
        utassertnear(field->style.gapX, test.gap);
        utassert(text && TestNear(text->laidFont, test.font));
        utassert(icon->icon == IconName::Search);
        utassertnear(icon->w, test.font);
        utassertnear(icon->h, test.font);
    }
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(a);
}

// command/state.rs rows_highlight_the_query_the_palette_filtered_by.
static void CommandHighlightsOnlyItsAppliedFilterQuery() {
    CommandEntry entries[] = {CommandEntryOf(kSuggestions[0])};
    CommandState state;
    CommandInstall(&state, nullptr, entries, 1, true);
    utassert(len(state.HighlightedQuery()) == 0);
    CommandSetQuery(&state, nullptr, StrL(" cal "));
    CommandInstall(&state, nullptr, entries, 1, true);
    utassert(len(state.HighlightedQuery()) == 0);
    state.highlightMatches = true;
    CommandInstall(&state, nullptr, entries, 1, true);
    utassert(StrEq(state.HighlightedQuery(), StrL("cal")));
    CommandInstall(&state, nullptr, entries, 1, true, false);
    utassert(len(state.HighlightedQuery()) == 0);
    CommandInstall(&state, nullptr, entries, 1, false);
    utassert(len(state.HighlightedQuery()) == 0);
}

struct CommandChordView {
    Entity<CommandState> command;
    CommandItem item;

    static El* Render(CommandChordView* self, Ctx* cx) {
        return Div(cx->a)
            ->W(320)
            ->Child(Command::New(cx, StrL("commands"), self->command)
                        ->Items(&self->item, 1)
                        ->IntoEl());
    }
};

// state.rs changing_a_later_keystroke_of_a_chord_remeasures_the_row.
static void ALaterKeystrokeOfAChordRemeasuresTheRow() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<CommandChordView>(app);
    CommandChordView* v = view.Get(app);
    v->command = EntityNewState<CommandState>(app);
    v->item.label = StrL("Item");
    v->item.action = ActionOf(StrL("test::OpenChordItem"));
    Window* win = TestWindowOpen(app, view, 400, 300, 1);
    const char* specs[] = {"ctrl-k v", "ctrl-k s"};
    for (int i = 0; i < 2; i++) {
        KeyBinding binding = {specs[i], v->item.action, nullptr};
        KeymapBind(&binding, 1);
        Ctx cx = {app, win, nullptr, view.id};
        Notify(&cx);
        TestDraw(win);
        TestDraw(win);
        const CommandState* s = v->command.Get(app);
        utassert(len(s->measuredRows) == 1);
        if (len(s->measuredRows) != 1) break;
        const BoundKeystrokes& keys = s->measuredRows[0].keys;
        utassert(keys.n == 2);
        utassert(StrEq(keys.strokes[0].key, StrL("k")));
        utassert(StrEq(keys.strokes[1].key, i == 0 ? StrL("v") : StrL("s")));
    }
    TestAppFree(app);
}

void TestCommand() {
    CommandHighlightsOnlyItsAppliedFilterQuery();
    TestSuite("command");
    CommandRowsAreNamedAfterTheirItems();
    ARightToLeftCommandPutsItsShortcutOnTheLeft();
    CommandSearchNameIsIndependentOfItsPlaceholder();
    CustomRowsOpenAtTheirSettledHeight();
    CustomRowsStayPutAfterAKeyboardScroll();
    ScrolledCustomRowsStayPutWhenMeasuredAgain();
    ALaterKeystrokeOfAChordRemeasuresTheRow();
    LoadingEmptyListIsNotPadded();
    ACommandIsStyled();
    CommandSizeStylesItsSearchField();
    TheQueryIsACaseInsensitiveSubstringOfTheLabelOrAKeyword();
    GroupsFlattenIntoHeadingsAndItems();
    ReinstallingAnUnchangedModelKeepsTheMeasuredRows();
    ACustomRowIsMeasured();
    OffScreenCustomRowIsNotMeasuredUntilScrolled();
    AHeadingIsHiddenWhileItsGroupIsFilteredOut();
    UngroupedItemsKeepTheirGivenRow();
    AnUngroupedSectionComesBeforeTheGroups();
    ASeparatorIsDrawnOnlyWhereSomethingFollowsIt();
    TheHighlightStartsOnTheFirstItemThatCanBeConfirmed();
    TheArrowsWrapAroundAndSkipTheDisabled();
    TheHighlightFollowsItsItemAcrossAModelInstall();
    AClearedHighlightStaysCleared();
    AQueryChangeResetsTheHighlight();
    AnUnfilterablePaletteKeepsEveryItem();
    AReinstalledModelDoesNotScrollAPreservedSelection();
    AQueryIsTrimmedBeforeItIsMatched();
}
