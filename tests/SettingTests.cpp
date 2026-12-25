/* Ported from crates/ui/src/setting/item.rs, settings.rs and tests.rs.
 *
 * `SettingItem::is_match` is what the search box filters on: the title, the
 * description and the keywords, all lowercased. SettingsFilter keeps original
 * page and group indexes and remaps selection onto the pages that still match.
 */

#include "Test.h"

using namespace gpui::component;

static SettingItem Item(const char* title, const char* desc) {
    SettingItem it;
    it.title = Str(title);
    it.description = Str(desc);
    return it;
}

static void TheQueryMatchesTitleDescriptionAndKeywords() {
    Arena* a = ArenaNew();
    SettingItem it = Item("Dark Mode", "Switch between light and dark themes.");
    it.keywords.Append(a, StrL("appearance"));

    // An empty query matches everything, which is what an unfiltered list is.
    utassert(SettingItemMatches(&it, StrL("")));
    // The title, in any case.
    utassert(SettingItemMatches(&it, StrL("dark")));
    utassert(SettingItemMatches(&it, StrL("DARK")));
    utassert(SettingItemMatches(&it, StrL("Mode")));
    // The description.
    utassert(SettingItemMatches(&it, StrL("themes")));
    // And the keywords, which is the whole point of having them: nothing the
    // item shows says "appearance".
    utassert(SettingItemMatches(&it, StrL("APPEAR")));
    // Anything else does not.
    utassert(!SettingItemMatches(&it, StrL("font")));
    // A query longer than what it is matched against cannot be in it.
    utassert(!SettingItemMatches(&it, StrL("Dark Mode and then some")));
    ArenaDelete(a);
}

static void AGroupIsShownWhenAnythingInItIs() {
    Arena* a = ArenaNew();
    SettingGroup g;
    g.title = StrL("Appearance");
    g.items.Append(a, Item("Dark Mode", "Switch between themes."));
    g.items.Append(a, Item("Auto Switch", "Follow the system."));

    utassert(SettingGroupMatches(&g, StrL("")));
    utassert(SettingGroupMatches(&g, StrL("auto")));
    utassert(SettingGroupMatches(&g, StrL("system")));
    // Nothing in it matches, so the group goes — and Rust drops its header
    // and footer with it.
    utassert(!SettingGroupMatches(&g, StrL("font")));
    // An empty group has nothing to match.
    SettingGroup empty;
    utassert(!SettingGroupMatches(&empty, StrL("dark")));
    utassert(SettingGroupMatches(&empty, StrL("")));
    ArenaDelete(a);
}

static void APageIsShownWhenAnyGroupIs() {
    Arena* a = ArenaNew();
    SettingPage p;
    p.title = StrL("General");
    SettingGroup appearance;
    appearance.title = StrL("Appearance");
    appearance.items.Append(a, Item("Dark Mode", "Switch between themes."));
    SettingGroup font;
    font.title = StrL("Font");
    font.items.Append(a, Item("Font Size", "How big the text is."));
    p.groups.Append(a, appearance);
    p.groups.Append(a, font);

    utassert(SettingPageMatches(&p, StrL("dark")));
    utassert(SettingPageMatches(&p, StrL("font")));
    // The page's own title is not what a search matches on; the items are.
    utassert(!SettingPageMatches(&p, StrL("general")));
    utassert(!SettingPageMatches(&p, StrL("network")));
    ArenaDelete(a);
}

struct BoolSettingTarget {
    bool value = false;
    int sets = 0;
    bool customDirty = false;
    int customResets = 0;
};

static bool GetBoolSetting(void* user, const App*) {
    return ((BoolSettingTarget*)user)->value;
}

static void SetBoolSetting(void* user, bool value, App*) {
    BoolSettingTarget* target = (BoolSettingTarget*)user;
    target->value = value;
    target->sets++;
}

static bool IsCustomSettingDirty(void* user, const App*) {
    return ((BoolSettingTarget*)user)->customDirty;
}

static void ResetCustomSetting(void* user, Ctx*) {
    ((BoolSettingTarget*)user)->customResets++;
}

static void TypedFieldsRetainSourceResetSemanticsWithoutRtti() {
    BoolSettingTarget target;
    SettingField<bool> field = SettingField<bool>::New(
        SettingFieldType::Switch, &target, GetBoolSetting, SetBoolSetting);
    utassert(field.fieldType == SettingFieldType::Switch);
    utassert(!field.IsResettable(nullptr));

    field.DefaultValue(false);
    utassert(!field.IsResettable(nullptr));
    target.value = true;
    utassert(field.IsResettable(nullptr));

    AnySettingField any = EraseSettingField(&field);
    utassert(any.IsValid());
    utassert(any.typeId == SettingFieldTypeOf<bool>());
    utassert(any.fieldType == SettingFieldType::Switch);
    utassert(any.IsResettable(nullptr));
    any.Reset(nullptr);
    utassert(!target.value && target.sets == 1);

    field.OnReset(IsCustomSettingDirty, ResetCustomSetting);
    target.customDirty = false;
    utassert(!any.IsResettable(nullptr));
    target.customDirty = true;
    utassert(any.IsResettable(nullptr));
    any.Reset(nullptr);
    utassert(target.customResets == 1 && target.sets == 1);

    SettingField<Str> element = SettingField<Str>::New(
        SettingFieldType::Element, nullptr, nullptr, nullptr);
    element.DefaultValue(StrL("unused"));
    utassert(!element.IsResettable(nullptr));
    utassert(SettingFieldTypeOf<Str>() != SettingFieldTypeOf<bool>());
}

struct FieldElementCapture {
    RenderOptions options = {};
    int calls = 0;
};

static El* CaptureFieldOptions(void* user, const RenderOptions* options, Ctx*) {
    FieldElementCapture* capture = (FieldElementCapture*)user;
    capture->options = *options;
    capture->calls++;
    return nullptr;
}

static void RenderOptionsNarrowCopiesAndReachCustomFields() {
    RenderOptions base = RenderOptions::New();
    RenderOptions item = base.WithPageIx(2)
                             .WithGroupIx(3)
                             .WithItemIx(4)
                             .WithSize(UiSize::Large)
                             .WithGroupVariant(GroupBoxVariant::Outline)
                             .WithLayout(Axis::Vertical)
                             .WithDisabled(true);
    utassert(base.pageIx == 0 && base.layout == Axis::Horizontal &&
             !base.disabled && base.size == UiSize::Medium);
    utassert(item.pageIx == 2 && item.groupIx == 3 && item.itemIx == 4);
    utassert(item.size == UiSize::Large &&
             item.groupVariant == GroupBoxVariant::Outline);
    utassert(item.layout == Axis::Vertical && item.disabled);

    FieldElementCapture capture;
    SettingFieldElement element = {&capture, CaptureFieldOptions};
    utassert(element.IsValid());
    utassert(element.Render(&item, nullptr) == nullptr);
    utassert(capture.calls == 1 && capture.options.pageIx == 2 &&
             capture.options.itemIx == 4 && capture.options.disabled);

    SelectIndex selected;
    utassert(selected.pageIx == 0 && selected.groupIx == -1);
    selected = {3, 2};
    utassert(selected.pageIx == 3 && selected.groupIx == 2);
}

static El* FindSettingElement(El* root, const char* id) {
    if (!root) {
        return nullptr;
    }
    if (root->id.s && StrEqI(root->id, id)) {
        return root;
    }
    for (El* child = root->first; child; child = child->next) {
        if (El* found = FindSettingElement(child, id)) {
            return found;
        }
    }
    return nullptr;
}

static void NumberSettingsDelegateStepAndRangeToTheInputEngine() {
    App app;
    component::Init(&app);
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Entity<SettingsState> state = EntityNewState<SettingsState>(&app);
    Ctx cx = {&app, win, arena, {}};

    NumberFieldOptions options;
    options.min = 100;
    options.max = 900;
    options.step = 100;
    El* root = Settings::New(&cx, StrL("number-settings"), state)
                   ->Page(StrL("Editor"))
                   ->Group(StrL("Font"))
                   ->Item(StrL("Weight"), StrL("Font weight"))
                   ->NumberField(StrL("400"), options)
                   ->IntoEl();
    SettingsState* settings = state.Get(&app);
    InputState* input = settings && len(settings->fields) == 1
                            ? settings->fields[0].input
                            : nullptr;
    El* increment = FindSettingElement(root, "increment");
    utassert(input && increment && increment->onClick.IsValid());
    if (input && increment) {
        increment->onClick.Call();
        utassert(StrEqI(InputValue(input), "500"));
        utassert(input->numberHasMin && input->numberMin == 100);
        utassert(input->numberHasMax && input->numberMax == 900);

        // A new range is refreshed by the facade. "1" is not clamped while
        // typing the next digit; the completed "12" survives blur.
        component::NumberInput::New(&cx, StrL("size"), input)
            ->Min(6)
            ->Max(48)
            ->IntoEl();
        InputSetValue(input, StrL("1"));
        utassert(StrEqI(InputValue(input), "1"));
        InputSetValue(input, StrL("12"));
        InputBlur(input, &app, win);
        utassert(StrEqI(InputValue(input), "12"));
        InputSetValue(input, StrL("3"));
        InputBlur(input, &app, win);
        utassert(StrEqI(InputValue(input), "6"));
    }

    WindowKeyedFree(win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(arena);
    delete win;
}

static SettingItem KeywordItem(Arena* a, const char* keyword) {
    SettingItem it;
    it.title = StrL("Setting");
    it.keywords.Append(a, Str(keyword));
    return it;
}

static void AppendKeywordGroup(Arena* a, SettingPage* page, const char* title,
                               const char* k1, const char* k2 = nullptr) {
    SettingGroup g;
    if (title && title[0]) {
        g.title = Str(title);
    }
    g.items.Append(a, KeywordItem(a, k1));
    if (k2) {
        g.items.Append(a, KeywordItem(a, k2));
    }
    page->groups.Append(a, g);
}

static void FillSearchFixture(Arena* a, ArenaVec<SettingPage>& pages) {
    SettingPage general;
    general.title = StrL("General");
    AppendKeywordGroup(a, &general, "", "language");
    pages.Append(a, general);

    SettingPage appearance;
    appearance.title = StrL("Appearance");
    AppendKeywordGroup(a, &appearance, "", "unrelated");
    AppendKeywordGroup(a, &appearance, "Colors", "theme colors");
    AppendKeywordGroup(a, &appearance, "Fonts", "unrelated", "theme font");
    pages.Append(a, appearance);

    SettingPage editor;
    editor.title = StrL("Editor");
    AppendKeywordGroup(a, &editor, "", "theme editor");
    pages.Append(a, editor);
}

// settings.rs groups the visible pages in the order the sidebar renders them.
static void SectionsHeadThePagesAfterThemAndHideWithoutResults() {
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    Settings settings;
    settings.a = a;
    SettingPage editor[2];
    editor[0].title = StrL("font");
    editor[1].title = StrL("theme");
    AppendKeywordGroup(a, &editor[0], "", "font");
    AppendKeywordGroup(a, &editor[1], "", "theme");
    settings.Page(StrL("general"))->Group({})->Item(StrL("general"), {});
    settings
        .Section(*SettingSection::New(&cx, StrL("Editor"))->Pages(editor, 2));
    settings.Section(*SettingSection::New(&cx, StrL("Empty")));
    settings.Section(StrL("Network"))
        ->Page(StrL("proxy"))
        ->Group({})
        ->Item(StrL("proxy"), {})
        ->EndSection()
        ->Page(StrL("about"))
        ->Group({})
        ->Item(StrL("about"), {});
    const auto all = settings.SidebarPages({});
    utassert(len(all) == 5);
    const int headings[] = {-1, 0, 0, 2, -1};
    if (len(all) == dimofi(headings)) {
        for (int i = 0; i < len(all); i++) {
            utassert(all[i].pageIx == i && all[i].sectionIx == headings[i]);
        }
    }
    const auto theme = settings.SidebarPages(StrL("theme"));
    utassert(len(theme) == 1 && theme[0].pageIx == 2 &&
             theme[0].sectionIx == 0);
    const auto proxy = settings.SidebarPages(StrL("proxy"));
    utassert(len(proxy) == 1 && proxy[0].pageIx == 3 &&
             proxy[0].sectionIx == 2);
    utassert(len(settings.SidebarPages(StrL("Network"))) == 0);
    ArenaDelete(a);
}

static void SearchPreservesPageIdentityAndFallsBackToTheFirstMatch() {
    Arena* a = ArenaNew();
    ArenaVec<SettingPage> pages;
    FillSearchFixture(a, pages);
    SelectIndex selected;
    selected.pageIx = 1;
    selected.groupIx = -1;

    // The old numeric index is still in range, but would point to Editor.
    SelectIndex got =
        SettingsResolveSelectedIndex(pages, StrL("theme"), selected);
    utassert(got.pageIx == 1 && got.groupIx == -1);

    got = SettingsResolveSelectedIndex(pages, StrL("font"), selected);
    utassert(got.pageIx == 1 && got.groupIx == -1);

    selected.pageIx = 2;
    got = SettingsResolveSelectedIndex(pages, StrL(""), selected);
    utassert(got.pageIx == 2 && got.groupIx == -1);

    // The current page disappears: choose the first matching page.
    got = SettingsResolveSelectedIndex(pages, StrL("font"), selected);
    utassert(got.pageIx == 1 && got.groupIx == -1);

    // No results keep the selection so clearing the query can restore it.
    selected.pageIx = 1;
    got = SettingsResolveSelectedIndex(pages, StrL("no matching setting"),
                                       selected);
    utassert(got.pageIx == 1 && got.groupIx == -1);
    got = SettingsResolveSelectedIndex(pages, StrL(""), selected);
    utassert(got.pageIx == 1 && got.groupIx == -1);
    ArenaDelete(a);
}

static void SearchPreservesGroupIdentityUntilTheGroupDisappears() {
    Arena* a = ArenaNew();
    ArenaVec<SettingPage> pages;
    FillSearchFixture(a, pages);
    SelectIndex selected;
    selected.pageIx = 1;
    selected.groupIx = 2;

    SelectIndex got =
        SettingsResolveSelectedIndex(pages, StrL("theme"), selected);
    utassert(got.pageIx == 1 && got.groupIx == 2);
    got = SettingsResolveSelectedIndex(pages, StrL("font"), selected);
    utassert(got.pageIx == 1 && got.groupIx == 2);
    got = SettingsResolveSelectedIndex(pages, StrL(""), selected);
    utassert(got.pageIx == 1 && got.groupIx == 2);
    got = SettingsResolveSelectedIndex(pages, StrL("colors"), selected);
    utassert(got.pageIx == 1 && got.groupIx == -1);
    ArenaDelete(a);
}

static void ResettingSearchResultsLeavesHiddenSettingsUnchanged() {
    Arena* a = ArenaNew();
    SettingGroup group;
    SettingItem visible = KeywordItem(a, "theme");
    visible.dirty = false;
    SettingItem hidden = KeywordItem(a, "hidden");
    hidden.dirty = true;
    hidden.onReset.fn = 1;
    group.items.Append(a, visible);
    group.items.Append(a, hidden);

    utassert(!SettingGroupIsResettable(&group, StrL("theme")));
    group.items[0].dirty = true;
    group.items[0].onReset.fn = 1;
    utassert(SettingGroupIsResettable(&group, StrL("theme")));
    utassert(!SettingGroupIsResettable(&group, StrL("missing")));
    ArenaDelete(a);
}

static Settings* SearchTestSettings(Ctx* cx, Entity<SettingsState> state) {
    return Settings::New(cx, StrL("search-test"), state)
        ->Page(StrL("General"))
        ->Group({})
        ->Item(StrL("Language"), {})
        ->Keywords(StrL("language"))
        ->Page(StrL("Appearance"))
        ->Group({})
        ->Item(StrL("Unrelated"), {})
        ->Keywords(StrL("unrelated"))
        ->Group(StrL("Colors"))
        ->Item(StrL("Colors"), {})
        ->Keywords(StrL("theme colors"))
        ->Group(StrL("Fonts"))
        ->Item(StrL("Unrelated"), {})
        ->Keywords(StrL("unrelated"))
        ->Item(StrL("Font"), {})
        ->Keywords(StrL("theme font"))
        ->Page(StrL("Editor"))
        ->Group({})
        ->Item(StrL("Editor"), {})
        ->Keywords(StrL("theme editor"));
}

static int CountRole(El* e, AccessibilityRole role) {
    if (!e) return 0;
    int n = e->accessibility.role == role ? 1 : 0;
    for (El* c = e->first; c; c = c->next) n += CountRole(c, role);
    return n;
}

// settings.rs searchable_false_leaves_out_the_search_field.
static void SearchableFalseLeavesOutTheSearchField() {
    App app;
    component::Init(&app);
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Entity<SettingsState> state = EntityNewState<SettingsState>(&app);
    Ctx cx = {&app, win, arena, {}};
    El* shown = SearchTestSettings(&cx, state)->IntoEl();
    utassert(CountRole(shown, AccessibilityRole::TextInput) == 1);
    SettingsState* settings = state.Get(&app);
    InputSetValue(&settings->search, StrL("theme"));
    El* hidden = SearchTestSettings(&cx, state)->Searchable(false)->IntoEl();
    utassert(CountRole(hidden, AccessibilityRole::TextInput) == 0);
    utassert(FindSettingElement(hidden, "1-1-0"));
    utassert(!FindSettingElement(hidden, "2-0-0"));
    WindowKeyedFree(win);
    ArenaDelete(arena);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

// settings.rs without_the_search_field_the_state_focuses_the_pages.
struct SettingsFocusHost {
    Entity<SettingsState> state = {};

    static El* Render(SettingsFocusHost* self, Ctx* cx) {
        return Div(cx->a)->SizeFull()->Child(Settings::New(cx, StrL("settings"))
                                                 ->State(self->state)
                                                 ->Searchable(false)
                                                 ->Page(StrL("general"))
                                                 ->Group({})
                                                 ->Item(StrL("general"), {})
                                                 ->Section(StrL("Editor"))
                                                 ->Page(StrL("font"))
                                                 ->Group({})
                                                 ->Item(StrL("font"), {})
                                                 ->Page(StrL("theme"))
                                                 ->Group({})
                                                 ->Item(StrL("theme"), {})
                                                 ->IntoEl());
    }
};

static void WithoutTheSearchFieldTheStateFocusesThePages() {
    App* app = TestAppNew();
    component::Init(app);
    auto host = EntityNew<SettingsFocusHost>(app);
    auto state = SettingsState::New(app);
    SettingsFocusHost* view = host.Get(app);
    view->state = state;
    SettingsState* settings = state.Get(app);
    Window* win = TestWindowOpen(app, host, 1000, 700);
    auto pageAfter = [&](const char* keys) {
        FocusHandleFocus(win, settings->FocusHandleOf(app));
        TestDraw(win);
        TestSimulateKeystrokes(win, keys);
        return settings->page;
    };
    utassert(pageAfter("down enter") == 1);
    utassert(pageAfter("down enter") == 2);
    TestAppFree(app);
}

static void SearchRenderKeepsOriginalItemIndexes() {
    App app;
    component::Init(&app);
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Entity<SettingsState> state = EntityNewState<SettingsState>(&app);
    Ctx cx = {&app, win, arena, {}};

    SettingsState* settings = state.Get(&app);
    settings->SetSelectedIndex({1, -1}, &cx);
    SearchTestSettings(&cx, state)->IntoEl();
    utassert(settings && settings->page == 1 && settings->group == -1);
    El* root = nullptr;

    InputSetValue(&settings->search, StrL("theme"));
    root = SearchTestSettings(&cx, state)->IntoEl();
    utassert(settings->page == 1 && settings->group == -1);
    utassert(FindSettingElement(root, "1-1-0"));
    utassert(!FindSettingElement(root, "2-0-0"));

    InputSetValue(&settings->search, StrL("font"));
    root = SearchTestSettings(&cx, state)->IntoEl();
    utassert(settings->page == 1);
    utassert(FindSettingElement(root, "1-2-1"));

    InputSetValue(&settings->search, StrL("theme"));
    root = SearchTestSettings(&cx, state)->IntoEl();
    SettingsState::OnPageClick(settings, &cx, nullptr, 2);
    root = SearchTestSettings(&cx, state)->IntoEl();
    utassert(settings->page == 2);
    utassert(FindSettingElement(root, "2-0-0"));

    InputSetValue(&settings->search, StrL(""));
    root = SearchTestSettings(&cx, state)->IntoEl();
    utassert(settings->page == 2);
    utassert(FindSettingElement(root, "2-0-0"));

    InputSetValue(&settings->search, StrL("font"));
    root = SearchTestSettings(&cx, state)->IntoEl();
    utassert(settings->page == 1);
    utassert(FindSettingElement(root, "1-2-1"));

    InputSetValue(&settings->search, StrL("no matching setting"));
    root = SearchTestSettings(&cx, state)->IntoEl();
    utassert(settings->page == 1);
    utassert(!FindSettingElement(root, "1-2-1"));
    utassert(FindSettingElement(root, "settings-no-results"));

    InputSetValue(&settings->search, StrL(""));
    root = SearchTestSettings(&cx, state)->IntoEl();
    utassert(settings->page == 1);
    utassert(!FindSettingElement(root, "settings-no-results"));

    // search_ignores_spaces_around_the_query.
    InputSetValue(&settings->search, StrL("font "));
    root = SearchTestSettings(&cx, state)->IntoEl();
    utassert(FindSettingElement(root, "1-2-1"));
    utassert(!FindSettingElement(root, "settings-no-results"));
    InputSetValue(&settings->search, StrL("  theme"));
    root = SearchTestSettings(&cx, state)->IntoEl();
    utassert(FindSettingElement(root, "1-1-0"));
    utassert(FindSettingElement(root, "1-2-1"));
    // Spaces alone are no query: every setting shows.
    InputSetValue(&settings->search, StrL("   "));
    root = SearchTestSettings(&cx, state)->IntoEl();
    utassert(FindSettingElement(root, "1-0-0"));
    utassert(!FindSettingElement(root, "settings-no-results"));

    WindowKeyedFree(win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(arena);
    delete win;
}

// settings.rs search_placeholder_follows_the_locale_and_keeps_the_page.
static void SearchPlaceholderFollowsTheLocaleAndKeepsThePage() {
    App app;
    component::Init(&app);
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Entity<SettingsState> state = EntityNewState<SettingsState>(&app);
    Ctx cx = {&app, win, arena, {}};

    SearchTestSettings(&cx, state)->IntoEl();
    SettingsState* settings = state.Get(&app);
    utassert(settings);
    if (settings) {
        settings->SetSelectedIndex({2, -1}, &cx);
        // A state created under another locale. The catalogue's zh-CN
        // placeholder, which is not the English string this process uses.
        InputSetPlaceholder(&settings->search,
                            StrL("\xe6\x90\x9c\xe7\xb4\xa2..."));
        utassert(!StrEq(settings->search.placeholder,
                        Tr("Settings.search_placeholder")));
        SearchTestSettings(&cx, state)->IntoEl();
        utassert(StrEq(settings->search.placeholder,
                       Tr("Settings.search_placeholder")));
        utassert(settings->page == 2 && settings->group == -1);
    }

    WindowKeyedFree(win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(arena);
    delete win;
}

// settings.rs escape_clears_the_search_and_passes_through_when_empty.
// The host's escape binding stands in for a dialog around the pane.
struct SettingsEscapeHost {
    Entity<SettingsState> state = {};
    int dismissed = 0;

    static void OnDismiss(SettingsEscapeHost* self, Ctx*, const ActionEvent*) {
        if (self) {
            self->dismissed++;
        }
    }

    static El* Render(SettingsEscapeHost* self, Ctx* cx) {
        uint32_t dismiss = ActionOf(StrL("settings_test::Dismiss"));
        return Div(cx->a)
            ->SizeFull()
            ->KeyContext(StrL("SettingsHost"))
            ->OnAction(dismiss, Listen(cx, &SettingsEscapeHost::OnDismiss))
            ->Child(SearchTestSettings(cx, self->state)->IntoEl());
    }
};

static void EscapeClearsTheSearchAndPassesThroughWhenEmpty() {
    App* app = TestAppNew();
    utassert(app);
    if (!app) {
        return;
    }
    component::Init(app);
    Entity<SettingsEscapeHost> host = EntityNew<SettingsEscapeHost>(app);
    SettingsEscapeHost* h = host.Get(app);
    utassert(h);
    if (!h) {
        TestAppFree(app);
        return;
    }
    h->state = EntityNewState<SettingsState>(app);
    uint32_t dismiss = ActionOf(StrL("settings_test::Dismiss"));
    KeyBinding bind[] = {{"escape", dismiss, "SettingsHost"}};
    KeymapBind(bind, 1);

    Window* win = TestWindowOpen(app, host, 1000, 700, 1);
    SettingsState* settings = h->state.Get(app);
    utassert(settings && win);
    if (settings && win) {
        InputFocus(&settings->search, app, win);
        TestDraw(win);
        TestSimulateInput(win, StrL("font"));
        El* root = EntityRender(app, win, win->frameArena, host.id);
        utassert(!FindSettingElement(root, "1-1-0"));

        // A query is cleared, and the host does not see the Escape.
        TestSimulateKeystrokes(win, "escape");
        utassert(StrEq(InputValue(&settings->search), StrL("")));
        root = EntityRender(app, win, win->frameArena, host.id);
        utassert(FindSettingElement(root, "1-1-0"));
        utassert(h->dismissed == 0);

        // An empty query leaves Escape to the host.
        TestSimulateKeystrokes(win, "escape");
        utassert(h->dismissed == 1);
    }
    TestAppFree(app);
}

// controls.rs settings_search_is_cleared_by_its_clear_button.
static void SettingsSearchIsClearedByItsClearButton() {
    App* app = TestAppNew();
    utassert(app);
    if (!app) {
        return;
    }
    component::Init(app);
    Entity<SettingsEscapeHost> host = EntityNew<SettingsEscapeHost>(app);
    SettingsEscapeHost* h = host.Get(app);
    utassert(h);
    if (!h) {
        TestAppFree(app);
        return;
    }
    h->state = EntityNewState<SettingsState>(app);
    Window* win = TestWindowOpen(app, host, 1000, 700, 1);
    SettingsState* settings = h->state.Get(app);
    utassert(settings && win);
    if (settings && win) {
        El* root = EntityRender(app, win, win->frameArena, host.id);
        utassert(!FindSettingElement(root, "clean"));

        InputFocus(&settings->search, app, win);
        TestDraw(win);
        TestSimulateInput(win, StrL("font"));
        root = EntityRender(app, win, win->frameArena, host.id);
        utassert(FindSettingElement(root, "1-2-1"));
        utassert(!FindSettingElement(root, "1-1-0"));
        El* clean = FindSettingElement(root, "clean");
        utassert(clean);
        ClickEvent click = {};
        ListenerCall(app, win, clean->listener, &click);
        utassert(StrEq(InputValue(&settings->search), StrL("")));
        root = EntityRender(app, win, win->frameArena, host.id);
        utassert(FindSettingElement(root, "1-1-0"));
        utassert(!FindSettingElement(root, "clean"));
    }
    TestAppFree(app);
}

// settings.rs empty_search_keeps_input_editable_and_restores_selected_page.
struct EmptySearchHost {
    Entity<SettingsState> state = {};

    static El* Render(EmptySearchHost* self, Ctx* cx) {
        return Div(cx->a)->SizeFull()->Child(SearchTestSettings(cx, self->state)
                                                 ->IntoEl());
    }
};

static bool SearchFieldFocused(Window* win, const InputState* s) {
    return win && s && s->focused && win->input == s && s->focus.IsValid() &&
           win->focusId == s->focus.id;
}

static void EmptySearchKeepsInputEditableAndRestoresSelectedPage() {
    App* app = TestAppNew();
    utassert(app);
    if (!app) {
        return;
    }
    component::Init(app);
    Entity<EmptySearchHost> host = EntityNew<EmptySearchHost>(app);
    EmptySearchHost* h = host.Get(app);
    utassert(h);
    if (!h) {
        TestAppFree(app);
        return;
    }
    h->state = SettingsState::New(app);
    if (SettingsState* settings = h->state.Get(app)) {
        settings->SetSelectedIndex({1, -1}, nullptr);
    }
    Window* win = TestWindowOpen(app, host, 1000, 700, 1);
    SettingsState* settings = h->state.Get(app);
    utassert(settings && win);
    if (settings && win) {
        InputFocus(&settings->search, app, win);
        TestDraw(win);
        El* root = EntityRender(app, win, win->frameArena, host.id);
        utassert(!FindSettingElement(root, "settings-no-results"));

        TestSimulateInput(win, StrL("no matching setting"));
        root = EntityRender(app, win, win->frameArena, host.id);
        utassert(FindSettingElement(root, "settings-no-results"));
        utassert(!FindSettingElement(root, "1-2-1"));
        utassert(settings->page == 1 && settings->group == -1);
        utassert(SearchFieldFocused(win, &settings->search));

        // Continue typing without refocusing while the empty state is up.
        TestSimulateInput(win, StrL("x"));
        utassert(
            StrEq(InputValue(&settings->search), StrL("no matching settingx")));
        utassert(SearchFieldFocused(win, &settings->search));
        root = EntityRender(app, win, win->frameArena, host.id);
        utassert(FindSettingElement(root, "settings-no-results"));

        // Select-all is ctrl-a, and cmd-a where the secondary modifier is
        // Command.
        TestSimulateKeystrokes(win, PlatSecondaryIsCommand()
                                        ? "cmd-a backspace"
                                        : "ctrl-a backspace");
        utassert(len(InputValue(&settings->search)) == 0);
        utassert(SearchFieldFocused(win, &settings->search));
        root = EntityRender(app, win, win->frameArena, host.id);
        utassert(!FindSettingElement(root, "settings-no-results"));
        utassert(settings->page == 1 && settings->group == -1);
        utassert(FindSettingElement(root, "1-2-1"));
    }
    TestAppFree(app);
}

static El* FindChild(El* root, const El* wanted) {
    if (!root) {
        return nullptr;
    }
    if (root == wanted) {
        return root;
    }
    for (El* child = root->first; child; child = child->next) {
        if (El* found = FindChild(child, wanted)) {
            return found;
        }
    }
    return nullptr;
}

// footer_follows_group_search_visibility: the footer goes with its group and
// never makes the group match on its own.
static void FooterFollowsGroupSearchVisibility() {
    App app;
    component::Init(&app);
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Entity<SettingsState> state = EntityNewState<SettingsState>(&app);
    Ctx cx = {&app, win, arena, {}};
    auto render = [&](El** footer) {
        *footer = TextEl(arena, StrL("Changes apply to this device only."));
        Settings* s = SearchTestSettings(&cx, state);
        // The Fonts group, which is groups[2] on the Appearance page.
        s->pages[1].groups[2].footer = *footer;
        return s->IntoEl();
    };
    El* footer = nullptr;
    render(&footer);
    SettingsState* settings = state.Get(&app);

    InputSetValue(&settings->search, StrL("font"));
    El* root = render(&footer);
    utassert(FindSettingElement(root, "1-2-1"));
    utassert(FindChild(root, footer));

    // Footer copy does not independently make a group match the query.
    InputSetValue(&settings->search, StrL("colors"));
    root = render(&footer);
    utassert(FindSettingElement(root, "1-1-0"));
    utassert(!FindChild(root, footer));

    InputSetValue(&settings->search, StrL("font"));
    root = render(&footer);
    utassert(FindChild(root, footer));
    utassert(settings->page == 1 && settings->group == -1);

    WindowKeyedFree(win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(arena);
    delete win;
}

static void ResetAllOnSearchResultsLeavesHiddenSettingsUnchanged() {
    App app;
    component::Init(&app);
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Entity<SettingsState> state = EntityNewState<SettingsState>(&app);
    Ctx cx = {&app, win, arena, {}};

    bool visible = true;
    bool hidden = true;
    SettingsState* settings = state.Get(&app);
    utassert(settings);
    InputSetValue(&settings->search, StrL("theme"));
    Settings::New(&cx, StrL("reset-search"), state)
        ->Page(StrL("Appearance"))
        ->Group(StrL("Theme"))
        ->Item(StrL("Visible"), {})
        ->Keywords(StrL("theme"))
        ->SwitchField(&visible, false, true)
        ->Item(StrL("Hidden"), {})
        ->Keywords(StrL("hidden"))
        ->SwitchField(&hidden, false, true)
        ->IntoEl();
    utassert(len(settings->fields) == 1);
    SettingsState::OnResetPage(settings, &cx, nullptr, 0);
    utassert(!visible);
    utassert(hidden);

    WindowKeyedFree(win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(arena);
    delete win;
}

// SettingItem::Element matches a query only by its keywords, and Reset All
// leaves a typed field without a default_value alone.
static void ElementItemsAndFieldsWithoutADefault() {
    Arena* a = ArenaNew();
    SettingItem element;
    element.isElement = true;
    element.title = StrL("hidden title");
    utassert(SettingItemMatches(&element, {}));
    utassert(!SettingItemMatches(&element, StrL("hidden")));
    element.keywords.Append(a, StrL("bar"));
    utassert(SettingItemMatches(&element, StrL("bar")));
    ArenaDelete(a);

    App app;
    component::Init(&app);
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Entity<SettingsState> state = EntityNewState<SettingsState>(&app);
    Ctx cx = {&app, win, arena, {}};
    bool noDefault = true;
    bool withDefault = true;
    Settings::New(&cx, StrL("reset-defaults"), state)
        ->Page(StrL("General"))
        ->Group(StrL("Group"))
        ->Item(StrL("No default"), {})
        ->SwitchField(&noDefault)
        ->Item(StrL("With default"), {})
        ->SwitchField(&withDefault, false, true)
        ->IntoEl();
    SettingsState* settings = state.Get(&app);
    utassert(settings && len(settings->fields) == 2);
    SettingsState::OnResetPage(settings, &cx, nullptr, 0);
    utassert(noDefault);
    utassert(!withDefault);

    WindowKeyedFree(win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(arena);
    delete win;
}

static El* FindParentOf(El* root, const El* wanted) {
    if (!root) {
        return nullptr;
    }
    for (El* child = root->first; child; child = child->next) {
        if (child == wanted) {
            return root;
        }
        if (El* found = FindParentOf(child, wanted)) {
            return found;
        }
    }
    return nullptr;
}

// group_variant_overrides_the_settings_default: with a bordered (Outline)
// default, a group that says Normal presents its items directly -- no border
// and no padding on its surface -- while the group beside it keeps the card.
static void GroupVariantOverridesTheSettingsDefault() {
    App app;
    component::Init(&app);
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Entity<SettingsState> state = EntityNewState<SettingsState>(&app);
    Ctx cx = {&app, win, arena, {}};
    El* root = Settings::New(&cx, StrL("variant-test"), state)
                   ->Bordered(true)
                   ->Page(StrL("General"))
                   ->Group(StrL("First"))
                   ->GroupVariant(GroupBoxVariant::Normal)
                   ->Item(StrL("plain"), StrL("A plain item"))
                   ->Group(StrL("Second"))
                   ->Item(StrL("outlined"), StrL("An outlined item"))
                   ->IntoEl();
    El* plain = FindSettingElement(root, "0-0-0");
    El* outlined = FindSettingElement(root, "0-1-0");
    El* plainCard = FindParentOf(root, plain);
    El* outlinedCard = FindParentOf(root, outlined);
    utassert(plainCard && outlinedCard);
    if (plainCard && outlinedCard) {
        utassertnear(plainCard->style.border, 0.f);
        utassertnear(plainCard->style.pad.top, 0.f);
        utassertnear(outlinedCard->style.border, 1.f);
        utassertnear(outlinedCard->style.pad.top, 16.f);
    }
    WindowKeyedFree(win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(arena);
    delete win;
}

// The search fixture with Colors made 900 tall, which pushes Fonts below a
// 700-high pane.
static Settings* TallColorsSettings(Ctx* cx, Entity<SettingsState> state) {
    return Settings::New(cx, StrL("scroll-test"), state)
        ->H(700)
        ->Page(StrL("General"))
        ->Group({})
        ->Item(StrL("Language"), {})
        ->Page(StrL("Appearance"))
        ->Group({})
        ->Item(StrL("Unrelated"), {})
        ->Group(StrL("Colors"))
        ->Item(StrL("theme colors"), {}, Div(cx->a)->W(40)->H(900))
        ->Group(StrL("Fonts"))
        ->Item(StrL("Unrelated"), {})
        ->Item(StrL("Font"), {});
}

// Build, lay out and paint the page's scroll hook, which is where a jump to a
// group resolves once its place is known.
static El* DrawTallColors(Ctx* cx, Window* win, Entity<SettingsState> state) {
    El* root = TallColorsSettings(cx, state)->IntoEl();
    const RuntimeStyle& th = RuntimeStyleNow(cx->app);
    LayoutEl(&win->paint, root, 0, 0, 900, 700, th.fontSize, th.foreground);
    El* body = FindSettingElement(root, "page-body");
    if (body && body->customPaint) {
        body->customPaint(&win->paint, body, body->customUser);
    }
    return root;
}

// Every prepaint hook in the tree, parents before children, as the frame's
// write-back runs them after layout.
static void PrePaintAll(PaintCtx* paint, El* e) {
    if (!e) {
        return;
    }
    if (e->prePaint) {
        e->prePaint(paint, e, e->customUser);
    }
    for (El* child = e->first; child; child = child->next) {
        PrePaintAll(paint, child);
    }
}

// settings.rs: container_query builds the page from the size layout gave its
// panel, so a page panel no wider than STACKED_LAYOUT_MAX_WIDTH stacks its
// items on the first frame, and one that widens lays them out in a row on
// the frame it widens.
static void ANarrowPageStacksOnTheFrameItIsLaidOut() {
    App app;
    component::Init(&app);
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* arena = ArenaNew();
    Entity<SettingsState> state = EntityNewState<SettingsState>(&app);
    Ctx cx = {&app, win, arena, {}};
    auto frame = [&](float w) {
        arena->Reset();
        El* root = Settings::New(&cx, StrL("stack-test"), state)
                       ->Page(StrL("General"))
                       ->Group(StrL("First"))
                       ->Item(StrL("Language"), StrL("The language"),
                              Div(arena)->W(80)->H(20))
                       ->IntoEl();
        const RuntimeStyle& th = RuntimeStyleNow(&app);
        LayoutEl(&win->paint, root, 0, 0, w, 400, th.fontSize, th.foreground);
        PrePaintAll(&win->paint, root);
        return FindSettingElement(root, "0-0-0");
    };
    // 600 less the 160 sidebar leaves the page 440.
    El* row = frame(600);
    utassert(row && row->style.dir == FlexDir::Col);
    row = frame(900);
    utassert(row && row->style.dir == FlexDir::Row);
    row = frame(900);
    utassert(row && row->style.dir == FlexDir::Row);
    // A page built again binds its fields again, in the same places.
    SettingsState* st = state.Get(&app);
    int fields = st ? len(st->fields) : -1;
    row = frame(600);
    utassert(row && row->style.dir == FlexDir::Col);
    utassert(st && len(st->fields) == fields);

    WindowKeyedFree(win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(arena);
    delete win;
}

// tests.rs: selecting_a_group_from_another_page_scrolls_to_it. Leaving the
// page drops its scroll state; the jump back must not land at the top.
static void SelectingAGroupFromAnotherPageScrollsToIt() {
    App app;
    component::Init(&app);
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* arena = ArenaNew();
    Entity<SettingsState> state = EntityNewState<SettingsState>(&app);
    Ctx cx = {&app, win, arena, {}};
    SettingsState* settings = state.Get(&app);
    settings->SetSelectedIndex({1, -1}, &cx);
    DrawTallColors(&cx, win, state);
    utassert(settings && settings->page == 1);

    settings->SetSelectedIndex({0, -1}, &cx);
    DrawTallColors(&cx, win, state);
    settings->SetSelectedIndex({1, 2}, &cx);
    DrawTallColors(&cx, win, state);
    utassert(settings->scrollY > 0);
    El* root = DrawTallColors(&cx, win, state);
    El* target = FindSettingElement(root, "1-2-1");
    utassert(target);
    if (target) {
        utassert(target->y >= 0 && target->y + target->h <= 700);
    }

    WindowKeyedFree(win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(arena);
    delete win;
}

struct SettingsStateHost {
    Entity<SettingsState> state = {};
    SelectIndex displayed = {};
    Bounds general = {};
    Bounds fonts = {};
    Bounds editor = {};
    int notifications = 0;
    bool notifiedWhileDrawing = false;

    static void OnSelectionChanged(SettingsStateHost* self, Ctx* cx,
                                   const EntityId*) {
        self->notifications++;
        self->notifiedWhileDrawing |= cx->win->inDrawFrame;
    }

    static El* Marker(Ctx* cx, Bounds* bounds) {
        El* el = Div(cx->a)->W(40)->H(20);
        el->customUser = bounds;
        el->customPaint = [](PaintCtx*, El* e, void* out) {
            *(Bounds*)out = e->Bounds();
        };
        return el;
    }

    static El* Render(SettingsStateHost* self, Ctx* cx) {
        if (const auto* settings = self->state.Get(cx)) {
            self->displayed = settings->SelectedIndex();
        }
        self->general = self->fonts = self->editor = {};
        return Div(cx->a)->SizeFull()->Child(
            Settings::New(cx, StrL("state-test"))
                ->State(self->state)
                ->DefaultSelectedIndex({2, -1})
                ->Page(StrL("General"))
                ->Group({})
                ->Item(StrL("language"), {}, Marker(cx, &self->general))
                ->Page(StrL("Appearance"))
                ->Group({})
                ->Item(StrL("unrelated"), {}, Div(cx->a)->W(40)->H(900))
                ->Group(StrL("Fonts"))
                ->Item(StrL("theme font"), {}, Marker(cx, &self->fonts))
                ->Page(StrL("Editor"))
                ->Group({})
                ->Item(StrL("theme editor"), {}, Marker(cx, &self->editor))
                ->IntoEl());
    }
};

// setting/tests.rs: an_application_state_selects_searches_and_reads_the_page.
static void AnApplicationStateSelectsSearchesAndReadsThePage() {
    App* app = TestAppNew();
    component::Init(app);
    auto host = EntityNew<SettingsStateHost>(app);
    auto state = SettingsState::New(app);
    SettingsStateHost* view = host.Get(app);
    SettingsState* settings = state.Get(app);
    view->state = state;
    ObserveTo(app, state, host, &SettingsStateHost::OnSelectionChanged);
    Window* win = TestWindowOpen(app, host, 1000, 700);
    Ctx cx = {app, win, win->frameArena, host.id};
    utassert(settings->SelectedIndex() == SelectIndex{});
    utassert(view->general.h > 0);

    settings->SetSelectedIndex({1, 1}, &cx);
    TestRunUntilParked(app);
    utassert(view->fonts.h > 0 && view->fonts.y >= 0 &&
             view->fonts.Bottom() <= 700.f);
    utassert(view->notifications > 0);

    int notifications = view->notifications;
    view->notifiedWhileDrawing = false;
    settings->SetQuery(StrL("editor"), &cx);
    utassert(view->notifications == notifications + 1);
    TestRunUntilParked(app);
    SelectIndex expected = {2, -1};
    utassert(view->editor.h > 0);
    utassert(settings->SelectedIndex() == expected);
    utassert(view->displayed == expected);
    utassert(view->notifications == notifications + 2);
    utassert(!view->notifiedWhileDrawing);
    utassert(StrEq(InputValue(&settings->search), StrL("editor")));

    FocusHandle handle = settings->FocusHandleOf(app);
    FocusHandleFocus(win, handle);
    utassert(WindowFocusedId(win) == handle.id);
    utassert(win->input == &settings->search);
    TestAppFree(app);
}

// setting/tests.rs the_state_observer_follows_the_search_box.
static void TheStateObserverFollowsTheSearchBox() {
    App* app = TestAppNew();
    component::Init(app);
    auto host = EntityNew<SettingsStateHost>(app);
    auto state = SettingsState::New(app);
    auto* view = host.Get(app);
    auto* settings = state.Get(app);
    view->state = state;
    ObserveTo(app, state, host, &SettingsStateHost::OnSelectionChanged);
    Window* win = TestWindowOpen(app, host, 1000, 700);
    TestFocus(win, settings->FocusHandleOf(app));
    TestRunUntilParked(app);

    view->notifications = 0;
    TestSimulateInput(win, StrL("language"));
    utassert(view->notifications > 0);
    utassert(StrEq(settings->Query(), StrL("language")));
    utassert(settings->SelectedIndex() == SelectIndex{});

    view->notifications = 0;
    Ctx cx = {app, win, win->frameArena, host.id};
    settings->SetQuery(StrL("theme"), &cx);
    utassert(view->notifications == 1);
    utassert(StrEq(settings->Query(), StrL("theme")));
    TestAppFree(app);
}

// tests.rs scrolling_marks_the_group_at_the_top. Wheel scrolling is an
// absolute offset here: OnPageScroll reports where the page should be, and
// the paint after layout marks the titled group at that top.
static void ScrollingMarksTheGroupAtTheTop() {
    App app;
    component::Init(&app);
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* arena = ArenaNew();
    Entity<SettingsState> state = EntityNewState<SettingsState>(&app);
    Ctx cx = {&app, win, arena, {}};
    SettingsState* settings = state.Get(&app);
    settings->SetSelectedIndex({1, -1}, &cx);
    DrawTallColors(&cx, win, state);
    utassert(settings && settings->page == 1 && settings->group == -1);

    auto scrollTo = [&](float offsetY) {
        ScrollEvent ev;
        ev.offsetY = offsetY;
        SettingsState::OnPageScroll(settings, &cx, &ev);
        DrawTallColors(&cx, win, state);
    };
    // Past the untitled first group, Colors reaches the top.
    scrollTo(200);
    utassert(settings->page == 1 && settings->group == 1);
    // At the end of the list, the last group is marked.
    scrollTo(2000);
    utassert(settings->page == 1 && settings->group == 2);
    // Back at the top, the untitled group marks the page itself.
    scrollTo(0);
    utassert(settings->page == 1 && settings->group == -1);

    WindowKeyedFree(win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(arena);
    delete win;
}

struct BoolSettingsView {
    bool dark = false;
    bool autoTheme = true;
    Entity<SettingsState> state;

    static El* Render(BoolSettingsView* self, Ctx* cx) {
        return Settings::New(cx, StrL("bool-settings"), self->state)
            ->Page(StrL("General"))
            ->Group({})
            ->Item(StrL("Dark Mode"), {})
            ->SwitchField(&self->dark, false, true)
            ->Item(StrL("Auto Switch Theme"), {})
            ->CheckboxField(&self->autoTheme, false, true)
            ->IntoEl();
    }
};

static const AccessibilityNode* NamedRole(Window* win, AccessibilityRole role,
                                          Str name) {
    for (int i = 0; i < len(win->accessibility); i++) {
        const AccessibilityNode* node = &win->accessibility[i];
        if (node->info.role == role && StrEq(node->info.label, name)) {
            return node;
        }
    }
    return nullptr;
}

struct ValueSettingsView {
    Entity<SettingsState> state;
    Entity<SearchableListState> themes;

    static El* Render(ValueSettingsView* self, Ctx* cx) {
        static const SearchableItem kThemes[] = {
            {StrL("Dark"), StrL("dark")},
            {StrL("Light"), StrL("light")},
        };
        return Settings::New(cx, StrL("value-settings"), self->state)
            ->Page(StrL("General"))
            ->PageDefaultOpen(true)
            ->Group({})
            ->Item(StrL("Theme"), {})
            ->DropdownField(self->themes, kThemes, 2, 0)
            ->Item(StrL("Font size"), {})
            ->NumberField(StrL("14"))
            ->Item(StrL("User name"), {})
            ->InputField(StrL("Ada"))
            ->IntoEl();
    }
};

// controls.rs value_settings_are_named_after_their_titles. A dropdown's
// button shows only the selected option, so its name has both.
static void ValueSettingsAreNamedAfterTheirTitles() {
    App* app = TestAppNew();
    Init(app);
    Entity<ValueSettingsView> view = EntityNew<ValueSettingsView>(app);
    ValueSettingsView* self = view.Get(app);
    self->state = EntityNewState<SettingsState>(app);
    self->themes = EntityNewState<SearchableListState>(app);
    if (SearchableListState* list = self->themes.Get(app)) {
        VecAppend(list->selected, 0);
    }
    Window* win = TestWindowOpen(app, view, 800, 600);
    utassert(NamedRole(win, AccessibilityRole::Button, StrL("Theme: Dark")));
    utassert(NamedRole(win, AccessibilityRole::SpinButton, StrL("Font size")));
    utassert(NamedRole(win, AccessibilityRole::TextInput, StrL("User name")));
    TestAppFree(app);
}

static void BoolSettingsAreNamedAfterTheirTitles() {
    App* app = TestAppNew();
    Init(app);
    Entity<BoolSettingsView> view = EntityNew<BoolSettingsView>(app);
    BoolSettingsView* self = view.Get(app);
    self->state = EntityNewState<SettingsState>(app);
    Window* win = TestWindowOpen(app, view, 800, 600);
    utassert(NamedRole(win, AccessibilityRole::Switch, StrL("Dark Mode")));
    utassert(
        NamedRole(win, AccessibilityRole::CheckBox, StrL("Auto Switch Theme")));
    TestAppFree(app);
}

struct SettingsFoldHost {
    Entity<SettingsState> state;

    static El* Render(SettingsFoldHost* self, Ctx* cx) {
        return Settings::New(cx, StrL("fold-test"), self->state)
            ->Page(StrL("Appearance"))
            ->PageDefaultOpen(true)
            ->Group(StrL("Colors"))
            ->Item(StrL("Dark mode"), {})
            ->Group(StrL("Fonts"))
            ->Item(StrL("Font size"), {})
            ->Page(StrL("Editor"))
            ->Group({})
            ->Item(StrL("Tab size"), {})
            ->IntoEl();
    }
};

// setting/tests.rs: the_shown_pages_title_folds_and_unfolds_its_groups.
static void TheShownPagesTitleFoldsAndUnfoldsItsGroups() {
    App* app = TestAppNew();
    component::Init(app);
    auto host = EntityNew<SettingsFoldHost>(app);
    auto state = EntityNewState<SettingsState>(app);
    host.Get(app)->state = state;
    Window* win = TestWindowOpen(app, host, 1000, 700, 1);
    auto find = [&](Str name) -> const AccessibilityNode* {
        for (int i = 0; i < len(win->accessibility); i++) {
            const auto& node = win->accessibility[i];
            if (node.info.role == AccessibilityRole::TreeItem &&
                StrEq(node.info.label, name)) {
                return &node;
            }
        }
        return nullptr;
    };
    auto click = [&](Str name) {
        const auto* node = find(name);
        utassert(node);
        if (node) {
            Bounds bounds = node->bounds;
            TestSimulateClick(win, {bounds.x + 25, bounds.CenterY()});
            TestDraw(win);
        }
    };
    SettingsState* settings = state.Get(app);
    Str appearance = StrL("Appearance"), fonts = StrL("Fonts");
    utassert(settings->page == 0 && find(fonts));
    click(appearance);
    utassert(settings->page == 0 && !find(fonts));
    click(StrL("Editor"));
    utassert(settings->page == 1);
    click(appearance);
    utassert(settings->page == 0 && find(fonts));
    click(StrL("Editor"));
    click(appearance);
    utassert(find(fonts));
    click(fonts);
    utassert(settings->group == 1);
    click(appearance);
    utassert(settings->page == 0 && !find(fonts));
    click(appearance);
    utassert(find(fonts));
    TestAppFree(app);
}

struct SettingsRevealView {
    Entity<SettingsState> state;
    El* root = nullptr;
    bool addSibling = false;
    bool duplicateId = false;

    static El* Render(SettingsRevealView* view, Ctx* cx) {
        Settings* settings = Settings::New(cx, StrL("reveal-test"), view->state)
                                 ->Page(StrL("General"))
                                 ->Group({});
        if (view->addSibling)
            settings->Item(StrL("Inserted"), {}, Div(cx->a)->H(24));
        settings->Item(StrL("Plain"), {}, Div(cx->a)->H(24))
            ->Item(StrL("Language"), {}, Div(cx->a)->H(24))
            ->ItemId(StrL("language"))
            ->Page(StrL("Appearance"))
            ->Group(StrL("Theme"))
            ->Item(StrL("Theme preview"), {}, Div(cx->a)->H(900))
            ->Group(StrL("Fonts"))
            ->Item(StrL("Font preview"), {}, Div(cx->a)->H(800))
            ->Item(StrL("Line Height"), {}, Div(cx->a)->H(24))
            ->ItemId(view->duplicateId ? StrL("language") : StrL("line-height"))
            ->Keyword(StrL("font"))
            ->ElementItem(Div(cx->a)->H(24))
            ->ItemId(StrL("custom-font"))
            ->Keyword(StrL("font"))
            ->Item(StrL("Font examples"), {}, Div(cx->a)->H(950))
            ->Page(StrL("Editor"))
            ->Group({})
            ->Item(StrL("Editor tabs"), {}, Div(cx->a)->H(24));
        view->root = settings->IntoEl();
        return view->root;
    }
};

struct SettingsRevealFixture {
    App* app = nullptr;
    Window* win = nullptr;
    SettingsRevealView* view = nullptr;
    SettingsState* state = nullptr;
    Ctx cx;

    void Open(Str earlyReveal = {}, bool duplicateId = false) {
        app = TestAppNew();
        component::Init(app);
        auto host = EntityNew<SettingsRevealView>(app);
        view = host.Get(app);
        view->state = SettingsState::New(app);
        view->duplicateId = duplicateId;
        state = view->state.Get(app);
        if (earlyReveal.s) state->RevealItem(earlyReveal, nullptr);
        win = TestWindowOpen(app, host, 1000, 620, 1);
        cx = {app, win, win->frameArena, host.id};
        TestRunUntilParked(app);
    }

    void Reveal(Str id) {
        state->RevealItem(id, &cx);
        TestRunUntilParked(app);
    }

    void Search(Str query) {
        state->SetQuery(query, &cx);
        TestRunUntilParked(app);
    }

    El* Find(const char* id) const {
        return FindSettingElement(view->root, id);
    }

    bool IsInView(const char* id) const {
        El* item = Find(id);
        El* pane = Find("page-body");
        return item && pane && item->Bounds().y >= pane->Bounds().y &&
               item->Bounds().Bottom() <= pane->Bounds().Bottom();
    }

    const AccessibilityNode* Announcement() const {
        for (const AccessibilityNode& node : win->accessibility) {
            if (node.info.live == AccessibilityLive::Polite &&
                node.info.role == AccessibilityRole::Status) {
                return &node;
            }
        }
        return nullptr;
    }

    void Free() { TestAppFree(app); }
};

// setting/tests.rs revealing_an_item_shows_its_page_and_scrolls_it_into_view.
static void RevealingAnItemShowsItsPageAndScrollsItIntoView() {
    SettingsRevealFixture f;
    f.Open(StrL("line-height"));
    SelectIndex appearance = {1, 1};
    utassert(f.state->SelectedIndex() == appearance);
    utassert(f.IsInView("item:line-height"));
    El* item = f.Find("item:line-height");
    El* pane = f.Find("page-body");
    if (item && pane) utassertnear(item->Bounds().y - pane->Bounds().y, 16.f);

    f.Reveal(StrL("language"));
    utassert(f.state->SelectedIndex() == SelectIndex{});
    utassert(f.IsInView("item:language"));

    f.Search(StrL("editor"));
    SelectIndex editor = {2, -1};
    utassert(f.state->SelectedIndex() == editor);
    FocusHandle search = f.state->FocusHandleOf(f.app);
    TestFocus(f.win, search);
    f.Reveal(StrL("line-height"));
    utassert(len(f.state->Query()) == 0);
    utassert(f.state->SelectedIndex() == appearance);
    utassert(f.IsInView("item:line-height"));
    utassert(WindowFocusedId(f.win) == search.id);

    f.Search(StrL("font"));
    f.Reveal(StrL("line-height"));
    utassert(StrEq(f.state->Query(), StrL("font")));
    utassert(f.state->SelectedIndex() == appearance);

    // Last request wins before the pane builds its next tree.
    f.state->RevealItem(StrL("line-height"), &f.cx);
    f.state->RevealItem(StrL("language"), &f.cx);
    TestRunUntilParked(f.app);
    utassert(f.state->SelectedIndex() == SelectIndex{});
    utassert(f.IsInView("item:language"));
    f.Free();
}

static void RevealingAnUnknownIdChangesNothing() {
    SettingsRevealFixture f;
    f.Open();
    f.Search(StrL("font"));
    SelectIndex before = f.state->SelectedIndex();
    f.Reveal(StrL("unknown"));
    utassert(f.state->SelectedIndex() == before);
    utassert(StrEq(f.state->Query(), StrL("font")));
    utassert(!f.state->reveal.itemId.s && !f.state->reveal.requestedId.s);
    utassert(!f.Announcement());
    f.Free();
}

static void AnIdFollowsItsItemWhenASiblingIsAddedBeforeIt() {
    SettingsRevealFixture f;
    f.Open();
    El* plain = f.Find("0-0-0");
    El* keyed = f.Find("item:language");
    utassert(plain && keyed);
    uint32_t plainId = plain ? plain->pathId : 0;
    uint32_t keyedId = keyed ? keyed->pathId : 0;
    f.view->addSibling = true;
    TestDraw(f.win);
    El* inserted = f.Find("0-0-0");
    plain = f.Find("0-0-1");
    keyed = f.Find("item:language");
    utassert(inserted && plain && keyed);
    if (inserted && plain && keyed) {
        utassert(inserted->pathId == plainId);
        utassert(plain->pathId != plainId);
        utassert(keyed->pathId == keyedId);
    }
    f.Reveal(StrL("language"));
    utassert(f.IsInView("item:language"));
    f.Free();
}

#ifdef NDEBUG
// Debug builds assert on a duplicate, while release uses the first match.
static void ADuplicateIdUsesTheFirstItemInRelease() {
    SettingsRevealFixture f;
    f.Open(StrL("language"), true);
    utassert(f.state->SelectedIndex() == SelectIndex{});
    utassert(f.IsInView("item:language"));
    f.Free();
}
#endif

struct SettingsTintProbe {
    Rgba color;
    int count = 0;

    static void Visit(SettingsTintProbe* self,
                      const scene::PaintedShape& shape) {
        if (RgbaEq(shape.color, self->color)) self->count++;
    }
};

static int SettingsPaintedTint(Window* win) {
    scene::FrameBegin(&win->paint);
    TestDraw(win);
    scene::FrameEnd(&win->paint, nullptr);
    SettingsTintProbe probe = {ThemeNow(win->app).selection};
    scene::VisitPaintedShapes(&win->paint,
                              MkFunc1(&SettingsTintProbe::Visit, &probe));
    return probe.count;
}

static void TheTintFadesInHoldsWithoutFramesAndFadesOut() {
    SettingsRevealFixture f;
    f.Open();
    utassert(SettingsPaintedTint(f.win) == 0);
    f.Reveal(StrL("language"));
    utassert(SettingsPaintedTint(f.win) == 0);
    TestAdvanceClock(f.app, 400);
    utassert(SettingsPaintedTint(f.win) == 1);
    utassert(!f.win->paint.wantsAnimFrame);
    TestAdvanceClock(f.app, 9599);
    utassert(!f.state->reveal.fading);
    TestAdvanceClock(f.app, 2);
    utassert(f.state->reveal.fading);
    TestAdvanceClock(f.app, 100);
    f.Reveal(StrL("language"));
    utassert(!f.state->reveal.fading);
    TestAdvanceClock(f.app, 400);
    utassert(SettingsPaintedTint(f.win) == 1);
    TestAdvanceClock(f.app, 10000);
    utassert(!f.state->reveal.itemId.s);
    utassert(SettingsPaintedTint(f.win) == 0);
    f.Free();
}

static void TheHoldStartsWhenTheWindowIsActive() {
    SettingsRevealFixture f;
    f.Open();
    WindowSetActive(f.win, false);
    f.Reveal(StrL("language"));
    TestAdvanceClock(f.app, 11000);
    utassert(f.state->reveal.itemId.s && !f.state->reveal.fading);
    utassert(!f.state->reveal.holdStarted);
    utassert(SettingsPaintedTint(f.win) == 1);
    WindowSetActive(f.win, true);
    TestRunUntilParked(f.app);
    utassert(f.state->reveal.holdStarted);
    TestAdvanceClock(f.app, 9999);
    utassert(!f.state->reveal.fading);
    TestAdvanceClock(f.app, 2);
    utassert(f.state->reveal.fading);
    f.Free();
}

static void WorkingInTheSettingsEndsTheHold() {
    SettingsRevealFixture f;
    f.Open();
    for (int interaction : {0, 1, 2}) {
        f.Reveal(StrL("line-height"));
        TestAdvanceClock(f.app, 400);
        utassert(!f.state->reveal.fading);
        El* item = f.Find("item:line-height");
        utassert(item != nullptr);
        if (!item) continue;
        Bounds box = item->Bounds();
        Point at = {box.CenterX(), box.CenterY()};
        if (interaction == 0) {
            TestFocus(f.win, f.state->FocusHandleOf(f.app));
            TestSimulateKeystrokes(f.win, "right");
        } else if (interaction == 1) {
            TestSimulateClick(f.win, at);
        } else {
            TestSimulateScrollWheel(f.win, at, {0, -30});
        }
        utassert(f.state->reveal.fading);
        TestAdvanceClock(f.app, 800);
        utassert(!f.state->reveal.itemId.s);
    }
    f.Free();
}

static void ARevealIsAnnounced() {
    SettingsRevealFixture f;
    f.Open();
    // TestWindowOpen keeps the headless accessibility projection connected.
    utassert(WindowAccessibilityActive(f.win));
    utassert(!f.Announcement());
    f.Reveal(StrL("line-height"));
    const AccessibilityNode* first = f.Announcement();
    utassert(first && StrEq(first->info.label, StrL("Line Height")));
    uint32_t generation = f.state->reveal.generation;
    f.Reveal(StrL("line-height"));
    utassert(f.state->reveal.generation == generation + 1);
    f.Reveal(StrL("custom-font"));
    const AccessibilityNode* custom = f.Announcement();
    utassert(custom && StrEq(custom->info.label, StrL("Fonts")));
    f.Free();
}

struct SettingsFoldedPageHost {
    Entity<SettingsState> state;

    static El* Render(SettingsFoldedPageHost* self, Ctx* cx) {
        return Settings::New(cx, StrL("folded-page"), self->state)
            ->Page(StrL("General"))
            ->Group({})
            ->Item(StrL("Language"), {})
            ->Page(StrL("Appearance"))
            ->Group({})
            ->Item(StrL("Theme"), {})
            ->Page(StrL("Editor"))
            ->Group(StrL("Fonts"))
            ->Item(StrL("Font"), {})
            ->Group(StrL("Tabs"))
            ->Item(StrL("Tab size"), {})
            ->Group(StrL("Cursor"))
            ->Item(StrL("Cursor style"), {})
            ->ItemId(StrL("cursor-style"))
            ->IntoEl();
    }
};

struct SettingsFoldedPageFixture {
    App* app = nullptr;
    Window* win = nullptr;
    SettingsState* state = nullptr;
    Ctx cx;

    void Open(bool revealBeforeFirstFrame = false) {
        app = TestAppNew();
        component::Init(app);
        auto host = EntityNew<SettingsFoldedPageHost>(app);
        auto view = host.Get(app);
        view->state = SettingsState::New(app);
        state = view->state.Get(app);
        if (revealBeforeFirstFrame)
            state->RevealItem(StrL("cursor-style"), nullptr);
        win = TestWindowOpen(app, host, 1000, 620, 1);
        cx = {app, win, win->frameArena, host.id};
        TestRunUntilParked(app);
    }

    const AccessibilityNode* Row(Str label) const {
        for (const AccessibilityNode& node : win->accessibility) {
            if (node.info.role == AccessibilityRole::TreeItem &&
                StrEq(node.info.label, label)) {
                return &node;
            }
        }
        return nullptr;
    }

    bool Expanded(Str label, bool yes) const {
        const auto* row = Row(label);
        return row && row->info.hasExpanded && (bool)row->info.expanded == yes;
    }

    bool Selected(Str label) const {
        const auto* row = Row(label);
        return row && row->info.hasSelected && row->info.selected;
    }
};

// setting/tests.rs: the_sidebar_unfolds_the_page_the_state_goes_to.
static void TheSidebarUnfoldsThePageTheStateGoesTo() {
    SettingsFoldedPageFixture f;
    f.Open();
    Str editor = StrL("Editor"), tabs = StrL("Tabs"), cursor = StrL("Cursor");
    utassert(f.Expanded(editor, false));
    utassert(!f.Row(tabs));

    f.state->SetSelectedIndex({2, 1}, &f.cx);
    TestRunUntilParked(f.app);
    utassert(f.Expanded(editor, true));
    utassert(f.Selected(tabs));

    const AccessibilityNode* row = f.Row(editor);
    utassert(row != nullptr);
    if (row) {
        Bounds box = row->bounds;
        TestSimulateClick(f.win, {box.x + 16, box.CenterY()});
    }
    TestRunUntilParked(f.app);
    utassert(f.Expanded(editor, false));
    TestDraw(f.win);
    TestDraw(f.win);
    utassert(f.Expanded(editor, false));
    utassert(f.Selected(editor));

    f.state->SetSelectedIndex({}, &f.cx);
    TestRunUntilParked(f.app);
    f.state->RevealItem(StrL("cursor-style"), &f.cx);
    TestRunUntilParked(f.app);
    SelectIndex revealed = {2, 2};
    utassert(f.state->SelectedIndex() == revealed);
    utassert(f.Expanded(editor, true));
    utassert(f.Selected(cursor));
    TestAppFree(f.app);
}

// setting/tests.rs: a_reveal_before_the_first_frame_unfolds_its_page.
static void ARevealBeforeTheFirstFrameUnfoldsItsPage() {
    SettingsFoldedPageFixture f;
    f.Open(true);
    utassert(f.Expanded(StrL("Editor"), true));
    utassert(f.Selected(StrL("Cursor")));
    TestAppFree(f.app);
}

void TestSetting() {
    TestSuite("setting");
    TheSidebarUnfoldsThePageTheStateGoesTo();
    ARevealBeforeTheFirstFrameUnfoldsItsPage();
    RevealingAnItemShowsItsPageAndScrollsItIntoView();
    RevealingAnUnknownIdChangesNothing();
    AnIdFollowsItsItemWhenASiblingIsAddedBeforeIt();
#ifdef NDEBUG
    ADuplicateIdUsesTheFirstItemInRelease();
#endif
    TheTintFadesInHoldsWithoutFramesAndFadesOut();
    TheHoldStartsWhenTheWindowIsActive();
    WorkingInTheSettingsEndsTheHold();
    ARevealIsAnnounced();
    BoolSettingsAreNamedAfterTheirTitles();
    ValueSettingsAreNamedAfterTheirTitles();
    TheQueryMatchesTitleDescriptionAndKeywords();
    AGroupIsShownWhenAnythingInItIs();
    APageIsShownWhenAnyGroupIs();
    TypedFieldsRetainSourceResetSemanticsWithoutRtti();
    RenderOptionsNarrowCopiesAndReachCustomFields();
    NumberSettingsDelegateStepAndRangeToTheInputEngine();
    SearchPreservesPageIdentityAndFallsBackToTheFirstMatch();
    SectionsHeadThePagesAfterThemAndHideWithoutResults();
    TheShownPagesTitleFoldsAndUnfoldsItsGroups();
    SearchPreservesGroupIdentityUntilTheGroupDisappears();
    ResettingSearchResultsLeavesHiddenSettingsUnchanged();
    SearchRenderKeepsOriginalItemIndexes();
    SearchableFalseLeavesOutTheSearchField();
    WithoutTheSearchFieldTheStateFocusesThePages();
    SearchPlaceholderFollowsTheLocaleAndKeepsThePage();
    EscapeClearsTheSearchAndPassesThroughWhenEmpty();
    SettingsSearchIsClearedByItsClearButton();
    EmptySearchKeepsInputEditableAndRestoresSelectedPage();
    FooterFollowsGroupSearchVisibility();
    ResetAllOnSearchResultsLeavesHiddenSettingsUnchanged();
    ElementItemsAndFieldsWithoutADefault();
    GroupVariantOverridesTheSettingsDefault();
    SelectingAGroupFromAnotherPageScrollsToIt();
    AnApplicationStateSelectsSearchesAndReadsThePage();
    TheStateObserverFollowsTheSearchBox();
    ScrollingMarksTheGroupAtTheTop();
    ANarrowPageStacksOnTheFrameItIsLaidOut();
}
