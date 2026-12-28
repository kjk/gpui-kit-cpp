/* Ported from crates/ui/src/tab/tab.rs and tab_bar.rs.
 *
 * A variant is its numbers: how tall the tab is, how tall the box inside it
 * is, what it pads by, what the bar puts between two of them and how round
 * either is. Rust writes each of those as a match on the variant and the size;
 * this is the same table read back. */

#include "Test.h"

using namespace gpui::component;

static void UnderlineIsTallerThanEveryOtherVariant() {
    // The four sizes, and the one variant that stands apart from the rest.
    utassertnear(TabHeight(TabVariant::Tab, UiSize::XSmall), 20.f);
    utassertnear(TabHeight(TabVariant::Underline, UiSize::XSmall), 26.f);
    utassertnear(TabHeight(TabVariant::Pill, UiSize::Small), 24.f);
    utassertnear(TabHeight(TabVariant::Underline, UiSize::Small), 30.f);
    utassertnear(TabHeight(TabVariant::Segmented, UiSize::Medium), 32.f);
    utassertnear(TabHeight(TabVariant::Underline, UiSize::Medium), 36.f);
    utassertnear(TabHeight(TabVariant::Outline, UiSize::Large), 36.f);
    utassertnear(TabHeight(TabVariant::Underline, UiSize::Large), 44.f);
}

// tab.rs: the_tab_foreground_follows_the_selected_state.
static void TheTabForegroundFollowsTheSelectedState() {
    App app;
    Init(&app);
    const Theme& th = ThemeNow(&app);
    utassert(RgbaEq(TabForeground(TabVariant::Pill, true, th), th.primaryFg));
    utassert(RgbaEq(TabForeground(TabVariant::Pill, false, th), th.foreground));
    EntityDropAll(&app);
}

static void TheInnerBoxIsShorterThanTheTab() {
    // Medium is the one row where all five differ.
    utassertnear(TabInnerHeight(TabVariant::Tab, UiSize::Medium), 30.f);
    utassertnear(TabInnerHeight(TabVariant::Outline, UiSize::Medium), 26.f);
    utassertnear(TabInnerHeight(TabVariant::Pill, UiSize::Medium), 26.f);
    utassertnear(TabInnerHeight(TabVariant::Segmented, UiSize::Medium), 24.f);
    utassertnear(TabInnerHeight(TabVariant::Folder, UiSize::Medium), 24.f);
    utassertnear(TabInnerHeight(TabVariant::Underline, UiSize::Medium), 26.f);
    // Segmented is the short one at every size; the boxed three share theirs.
    utassertnear(TabInnerHeight(TabVariant::Segmented, UiSize::XSmall), 16.f);
    utassertnear(TabInnerHeight(TabVariant::Folder, UiSize::XSmall), 16.f);
    utassertnear(TabInnerHeight(TabVariant::Folder, UiSize::Large), 28.f);
    utassertnear(TabInnerHeight(TabVariant::Tab, UiSize::XSmall), 18.f);
    utassertnear(TabInnerHeight(TabVariant::Underline, UiSize::XSmall), 20.f);
    utassertnear(TabInnerHeight(TabVariant::Pill, UiSize::Large), 36.f);
    utassertnear(TabInnerHeight(TabVariant::Segmented, UiSize::Large), 28.f);
}

static void UnderlinePadsFromTheBarInstead() {
    // Every other variant pads its own label...
    utassertnear(TabPadX(TabVariant::Tab, UiSize::Medium), 12.f);
    utassertnear(TabPadX(TabVariant::Pill, UiSize::XSmall), 8.f);
    utassertnear(TabPadX(TabVariant::Outline, UiSize::Large), 16.f);
    // ...but the underline has none, and the bar's gap does that job with the
    // same numbers.
    utassertnear(TabPadX(TabVariant::Underline, UiSize::Medium), 0.f);
    utassertnear(TabPadX(TabVariant::Folder, UiSize::Medium), 0.f);
    utassertnear(TabBarGap(TabVariant::Underline, UiSize::Medium), 16.f);
    utassertnear(TabBarGap(TabVariant::Underline, UiSize::XSmall), 10.f);
    // And it is the only variant with a margin above and below its box.
    utassertnear(TabMarginTop(TabVariant::Underline, UiSize::Medium), 3.f);
    utassertnear(TabMarginBottom(TabVariant::Underline, UiSize::Medium), 4.f);
    utassertnear(TabMarginTop(TabVariant::Tab, UiSize::Medium), 0.f);
}

static void OnlyTheStripsThatNeedGapsHaveThem() {
    // Plain tabs sit against each other. Folder tabs leave 4px for a
    // separator. Segmented ones are two apart and pills four; outline
    // takes the default gap for its size.
    utassertnear(TabBarGap(TabVariant::Tab, UiSize::Medium), 0.f);
    utassertnear(TabBarGap(TabVariant::Folder, UiSize::Medium), 4.f);
    utassertnear(TabBarGap(TabVariant::Folder, UiSize::Large), 4.f);
    utassertnear(TabBarGap(TabVariant::Segmented, UiSize::Medium), 2.f);
    utassertnear(TabBarGap(TabVariant::Pill, UiSize::Medium), 4.f);
    utassertnear(TabBarGap(TabVariant::Outline, UiSize::Medium), 12.f);
    utassertnear(TabBarGap(TabVariant::Outline, UiSize::Small), 8.f);
    utassertnear(TabBarGap(TabVariant::Outline, UiSize::Large), 16.f);
    // Only the segmented bar pads itself, because only it has a background
    // the tabs sit inside.
    utassertnear(TabBarPadX(TabVariant::Segmented, UiSize::XSmall), 2.f);
    utassertnear(TabBarPadX(TabVariant::Segmented, UiSize::Small), 3.f);
    utassertnear(TabBarPadX(TabVariant::Segmented, UiSize::Large), 4.f);
    utassertnear(TabBarPadX(TabVariant::Tab, UiSize::Medium), 0.f);
}

static void OnlySegmentedRoundsItsBar() {
    const float r = 6, rlg = 8;
    utassertnear(TabBarRadius(TabVariant::Tab, UiSize::Medium, r, rlg), 0.f);
    utassertnear(TabBarRadius(TabVariant::Segmented, UiSize::Small, r, rlg), r);
    utassertnear(TabBarRadius(TabVariant::Segmented, UiSize::Medium, r, rlg),
                 rlg);
    // A pill and an outline tab are fully round whatever the theme says.
    utassertnear(TabRadius(TabVariant::Pill, UiSize::Medium, r, rlg), 99.f);
    utassertnear(TabRadius(TabVariant::Outline, UiSize::Medium, r, rlg), 99.f);
    utassertnear(TabRadius(TabVariant::Tab, UiSize::Medium, r, rlg), 0.f);
    // The chip inside a segmented bar is rounder by the padding around it —
    // two, or three at the large size.
    utassertnear(TabInnerRadius(TabVariant::Segmented, UiSize::Medium, r, rlg),
                 rlg - 2);
    utassertnear(TabInnerRadius(TabVariant::Segmented, UiSize::Large, r, rlg),
                 rlg - 3);
    utassertnear(TabInnerRadius(TabVariant::Pill, UiSize::Medium, r, rlg), 0.f);
    // Folder curves use the theme radius, and never more than a third of
    // the tab. Medium is 32px tall, so the cap is about 10.7 and radius_lg
    // wins. XSmall is 20px, so the cap is about 6.7 and the small radius
    // wins.
    FolderTabMetrics medium = FolderTabMetricsFor(UiSize::Medium, r, rlg);
    utassertnear(medium.topPadding, 4.f);
    utassertnear(medium.paddingX, 12.f);
    utassertnear(medium.separatorHeight, 16.f);
    utassertnear(medium.radius, rlg);
    FolderTabMetrics xs = FolderTabMetricsFor(UiSize::XSmall, r, rlg);
    utassertnear(xs.topPadding, 2.f);
    utassertnear(xs.paddingX, 8.f);
    utassertnear(xs.separatorHeight, 12.f);
    utassertnear(xs.radius, r);
    utassertnear(TabOverhang(TabVariant::Folder, UiSize::Medium, r, rlg), rlg);
    utassertnear(TabOverhang(TabVariant::Tab, UiSize::Medium, r, rlg), 0.f);
}

static El* FindNamedTab(El* root, const char* name) {
    if (!root) {
        return nullptr;
    }
    if (root->id.s && base::StrEqI(root->id, name)) {
        return root;
    }
    for (El* c = root->first; c; c = c->next) {
        if (El* hit = FindNamedTab(c, name)) {
            return hit;
        }
    }
    return nullptr;
}

// The overflow menu is `more`, `more-btn` and `menu` in every bar, and the
// bar's own name over them is what keeps two strips' menus apart -- both the
// element and the PopupMenuState behind it, which is why the name is pushed
// on the id stack and not only onto the tree.
static void TwoBarsHaveTwoOverflowMenus() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.app = &app;
    cx.win = win;
    cx.a = a;

    El* page = Div(a);
    El* left = component::Tabs::New(&cx, StrL("left"))
                   ->Menu()
                   ->Tab(StrL("One"))
                   ->Tab(StrL("Two"))
                   ->IntoEl();
    uint32_t leftPath = cx.path;
    El* right = component::Tabs::New(&cx, StrL("right"))
                    ->Menu()
                    ->Tab(StrL("One"))
                    ->Tab(StrL("Two"))
                    ->IntoEl();
    // The scope is off the stack again once a bar is built.
    utassert(leftPath == 0 && cx.path == 0);
    page->Child(left)->Child(right);
    IdsCollect(page);

    // The dropdown takes the trigger as it is, so the name the bar asked
    // for is the one in the tree.
    El* btnL = FindNamedTab(left, "more-btn");
    El* btnR = FindNamedTab(right, "more-btn");
    utassert(btnL && btnR);
    if (btnL && btnR) {
        utassert(btnL->clickId != 0 && btnR->clickId != 0);
        utassert(btnL->clickId != btnR->clickId);
    }

    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

namespace {
struct TabCallbackRecorder {
    int child = 0;
    int group = 0;
    int scroll = 0;

    static void Child(TabCallbackRecorder* self, Ctx*, const ClickEvent*) {
        self->child++;
    }
    static void Group(TabCallbackRecorder* self, Ctx*, const ClickEvent*,
                      int64_t ix) {
        self->group = (int)ix + 1;
    }
    static void Scroll(TabCallbackRecorder* self, Ctx*, const ScrollEvent*) {
        self->scroll++;
    }
};
} // namespace

static void SourceNamedTabAndTabBarKeepContentAndCallbackRules() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Entity<TabCallbackRecorder> recorder =
        EntityNewState<TabCallbackRecorder>(&app);
    Ctx cx = {&app, win, a, recorder.id};

    El* prefix = Div(a)->Id(StrL("tab-prefix"));
    El* content = Div(a)->Id(StrL("tab-content"));
    El* suffix = Div(a)->Id(StrL("tab-suffix"));
    component::Tab* item =
        component::Tab::New(&cx)
            ->Label(StrL("First"))
            ->AriaLabel(StrL("First accessible"))
            ->Prefix(prefix)
            ->Child(content)
            ->Suffix(suffix)
            ->OnClick(Listen(&cx, &TabCallbackRecorder::Child));
    TabBar* bar = TabBar::New(&cx, StrL("source-tabs"))
                      ->Child(item)
                      ->OnClick(Listen(&cx, &TabCallbackRecorder::Group));
    El* root = bar->IntoEl();
    El* tab = FindNamedTab(root, "0");
    utassert(tab != nullptr);
    utassert(tab &&
             base::StrEq(tab->accessibility.label, StrL("First accessible")));
    El* prefixWrap = tab ? tab->first : nullptr;
    El* inner = prefixWrap ? prefixWrap->next : nullptr;
    El* suffixWrap = inner ? inner->next : nullptr;
    utassert(prefixWrap && prefixWrap->first == prefix);
    utassert(inner && inner->last == content);
    utassert(suffixWrap && suffixWrap->first == suffix);
    utassert(!suffixWrap || suffixWrap->next == nullptr);

    ClickEvent click = {};
    ListenerCall(&app, win, tab->listener, &click);
    TabCallbackRecorder* seen = recorder.Get(&app);
    utassert(seen && seen->child == 0 && seen->group == 1);

    TabBar* childOnly = TabBar::New(&cx, StrL("child-only"))->Child(item);
    El* childTab = FindNamedTab(childOnly->IntoEl(), "0");
    ListenerCall(&app, win, childTab->listener, &click);
    utassert(seen && seen->child == 1 && seen->group == 1);

    item->Disabled();
    El* disabled =
        FindNamedTab(TabBar::New(&cx, StrL("disabled"))
                         ->Child(item)
                         ->OnClick(Listen(&cx, &TabCallbackRecorder::Group))
                         ->IntoEl(),
                     "0");
    utassert(disabled && !disabled->listener.IsValid());

    WindowMotionFree(win);
    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

static void TabBarRetainsStyleSpacingScrollAndUnboundedChildren() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Entity<TabCallbackRecorder> recorder =
        EntityNewState<TabCallbackRecorder>(&app);
    Ctx cx = {&app, win, a, recorder.id};

    component::Tab* item =
        component::Tab::New(&cx, StrL("Many"))->MaxWidth(90)->Selected();
    for (int i = 0; i < 40; i++) {
        item->Child(Div(a));
    }
    Style refinement = {};
    refinement.opacity = 0.5f;
    El* empty = Div(a)->Id(StrL("last-empty"))->W(19);
    TabBar* bar =
        TabBar::New(&cx, StrL("complete-tabs"))
            ->Child(item)
            ->Pill()
            ->Menu()
            ->LastEmptySpace(empty)
            ->TrackScroll(77, 15, Listen(&cx, &TabCallbackRecorder::Scroll))
            ->Refine(refinement, StyleFieldOpacity);
    El* root = bar->IntoEl();
    utassert(root->StyleStates()->refineSet == StyleFieldOpacity);
    El* strip = FindNamedTab(root, "tabs-inner");
    utassert(strip != nullptr);
    utassert(strip && strip->style.overflowX == Overflow::Scroll);
    utassertnear(strip ? strip->scrollX : 0, 15.f);
    utassert(strip && strip->scrollId == 77);
    utassert(strip && strip->onScroll.IsValid());
    utassert(strip && strip->last == empty);

    El* rendered = FindNamedTab(root, "0");
    utassert(rendered && rendered->accessibility.selected);
    El* inner = rendered ? rendered->first : nullptr;
    int innerChildren = 0;
    for (El* child = inner ? inner->first : nullptr; child;
         child = child->next) {
        innerChildren++;
    }
    // Visible label followed by every arbitrary child.
    utassert(innerChildren == 41);

    component::Tab* standalone =
        component::Tab::New(&cx, StrL("Standalone"))->Outline()->Selected();
    El* standaloneEl = standalone->IntoEl();
    utassert(standaloneEl && base::StrEq(standaloneEl->id, StrL("0")));
    utassert(standaloneEl && standaloneEl->accessibility.selected);

    WindowMotionFree(win);
    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

static void TabBarEmptySpaceKeepsTheStripHeight() {
    for (bool rtl : {false, true}) {
        App app;
        if (rtl) LayoutDirectionSetGlobal(&app, LayoutDirection::Rtl);
        Window win;
        win.app = &app;
        win.paint.app = &app;
        Arena* a = ArenaNew();
        Ctx cx = {&app, &win, a, {}};
        El* empty = Div(a)->Flex1()->H(kFill)->MinW(64);
        El* root = TabBar::New(&cx, StrL("empty-space"))
                       ->W(300)
                       ->Tab(StrL("One"))
                       ->Tab(StrL("Two"))
                       ->Suffix(Div(a)->W(24)->H(24))
                       ->LastEmptySpace(empty)
                       ->IntoEl();
        const RuntimeStyle& theme = RuntimeStyleNow(&app);
        LayoutEl(&win.paint, root, 0, 0, 300, 40, theme.fontSize,
                 theme.foreground);
        El* strip = FindNamedTab(root, "tabs-inner");
        El* lastTab = FindNamedTab(root, "1");
        utassert(strip && lastTab);
        utassertnear(empty->h, strip->h);
        if (rtl) {
            utassertnear(empty->x + empty->w, lastTab->x);
        } else {
            utassert(empty->w > 64);
            utassertnear(empty->x + empty->w, strip->x + strip->w);
        }

        WindowMotionFree(&win);
        WindowKeyedFree(&win);
        ArenaDelete(a);
        EntityDropAll(&app);
        AppGlobalClear(&app);
    }
}

static void SegmentedShadowFitsInsideExpandedClips() {
    App app;
    ThemeSet(&app, ThemeMode::Light);
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};

    El* root = TabBar::New(&cx, StrL("segmented-shadow"))
                   ->Segmented()
                   ->Selected(0)
                   ->Tab(StrL("One"))
                   ->IntoEl();
    El* viewport = FindNamedTab(root, "tabs");
    El* strip = FindNamedTab(root, "tabs-inner");
    utassert(viewport && strip);
    utassertnear(viewport ? viewport->style.margin.left : 0, -4.f);
    utassertnear(viewport ? viewport->style.pad.left : 0, 4.f);
    utassertnear(strip ? strip->style.margin.left : 0, -4.f);
    utassertnear(strip ? strip->style.pad.left : 0, 4.f);

    El* tab = FindNamedTab(root, "0");
    El* inner = tab ? tab->first : nullptr;
    utassert(inner && inner->style.shadowCount == 2);
    if (inner && inner->style.shadowCount == 2) {
        utassertnear(inner->style.shadows[0].blur, 1.5f);
        utassertnear(inner->style.shadows[1].blur, 1.f);
        utassertnear(inner->style.shadows[1].spread, -1.f);
    }

    WindowMotionFree(win);
    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

static void FlexTabsGrowForEveryVariant() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    const TabVariant variants[] = {
        TabVariant::Tab,  TabVariant::Outline,   TabVariant::Segmented,
        TabVariant::Pill, TabVariant::Underline, TabVariant::Folder,
    };
    for (const TabVariant variant : variants) {
        TabBar* bar = TabBar::New(&cx, StrL("flex-tabs"))->Variant(variant);
        bar->Tab(StrL("A"))->Flex1();
        bar->Tab(StrL("B"))->Flex1();
        El* root = bar->IntoEl();
        El* first = FindNamedTab(root, "0");
        El* second = FindNamedTab(root, "1");
        utassert(first && second);
        utassert(first && first->style.flexGrow == 1.f &&
                 first->style.flexShrink == 1.f &&
                 first->style.flexBasis == 0.f);
        utassert(second && second->style.flexGrow == 1.f &&
                 second->style.flexShrink == 1.f &&
                 second->style.flexBasis == 0.f);
    }

    WindowMotionFree(win);
    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

static bool HasCustomPaint(El* root) {
    if (!root) {
        return false;
    }
    if (root->customPaint) {
        return true;
    }
    for (El* c = root->first; c; c = c->next) {
        if (HasCustomPaint(c)) {
            return true;
        }
    }
    return false;
}

static El* FindParent(El* root, const El* child) {
    if (!root || !child) {
        return nullptr;
    }
    for (El* c = root->first; c; c = c->next) {
        if (c == child) {
            return root;
        }
        if (El* hit = FindParent(c, child)) {
            return hit;
        }
    }
    return nullptr;
}

static El* LaidOut(Window* win);

static El* FindWidth(El* root, float w) {
    if (!root) {
        return nullptr;
    }
    if (root->style.width == w) {
        return root;
    }
    for (El* c = root->first; c; c = c->next) {
        if (El* hit = FindWidth(c, w)) {
            return hit;
        }
    }
    return nullptr;
}

// A selected folder tab paints the joining shape. The tab after it, and
// not the selected one, owns the separator in the gap.
static void FolderTabPaintsItsShapeAndTheNextSeparator() {
    App app;
    ThemeSet(&app, ThemeMode::Light);
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    El* root = TabBar::New(&cx, StrL("folder"))
                   ->Folder()
                   ->Selected(0)
                   ->Tab(StrL("Account"))
                   ->Tab(StrL("Profile"))
                   ->Tab(StrL("Mail"))
                   ->IntoEl();
    El* bar = root;
    utassertnear(bar->style.height, 36.f);
    El* strip = FindNamedTab(root, "tabs-inner");
    utassert(strip);
    utassertnear(strip ? strip->style.pad.left : 0, 8.f);
    utassertnear(strip ? strip->style.pad.top : 0, 4.f);
    utassertnear(strip ? strip->style.gapX : 0, 4.f);
    El* selected = FindNamedTab(root, "0");
    El* next = FindNamedTab(root, "1");
    // The bar paints the shape, behind the tab.
    utassert(!HasCustomPaint(selected));
    El* selectedItem = FindParent(root, selected);
    El* nextItem = FindParent(root, next);
    utassert(HasCustomPaint(selectedItem ? selectedItem->first : nullptr));
    utassert(!HasCustomPaint(nextItem ? nextItem->first : nullptr));
    utassertnear(selected ? selected->style.pad.left : 0, 12.f);
    utassertnear(selected ? selected->style.pad.bottom : 0, 4.f);
    utassert(!FindWidth(selected, 1.f));
    El* sep = FindWidth(next, 1.f);
    utassert(sep && sep->style.height == 16.f);

    WindowMotionFree(win);
    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

// tab_bar.rs CappedFolderHarness.
struct CappedFolder {
    int selected = -1;

    static El* Render(CappedFolder* self, Ctx* cx) {
        TabBar* bar = TabBar::New(cx, StrL("capped-tabs"))
                          ->Folder()
                          ->MaxWidth(120)
                          ->Selected(self->selected);
        bar->Child(component::Tab::New(cx, StrL("A"))->Flex1());
        bar->Child(component::Tab::New(cx, StrL("B")));
        return Div(cx->a)->W(600)->Child(bar->IntoEl());
    }
};

struct PaintedOf {
    Rgba color;
    Bounds tab;
    int seen = 0;
    int matches = 0;
};

static void CountPainted(PaintedOf* want, const scene::PaintedShape& shape) {
    if (!RgbaEq(shape.color, want->color)) return;
    want->seen++;
    if (shape.bounds.x == want->tab.x &&
        shape.bounds.Right() == want->tab.Right() &&
        shape.bounds.y == want->tab.y) {
        want->matches++;
    }
}

static void DrawRecorded(Window* win) {
    scene::FrameBegin(&win->paint);
    TestDraw(win);
    scene::FrameEnd(&win->paint, nullptr);
}

static Bounds CappedTabBounds(Window* win) {
    for (const AccessibilityNode& node : win->accessibility) {
        if (node.info.role == AccessibilityRole::Tab &&
            node.info.positionInSet == 1) {
            return node.bounds;
        }
    }
    return {};
}

// tab_bar.rs a_folder_fill_is_as_wide_as_its_tab. The bar paints a folder
// tab's fill, in the item it lays the tab out in. That item can be larger
// than the tab, and the fill is still the tab's.
static void AFolderFillIsAsWideAsItsTab() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<CappedFolder>(app);
    Window* win = TestWindowOpen(app, view, 600, 80, 1);
    TestDraw(win);
    Bounds tab = CappedTabBounds(win);
    utassertnear(tab.w, 120.f);
    TestSimulateMouseMove(win, {tab.x + tab.w * 0.5f, tab.y + tab.h * 0.5f});
    TestDraw(win);
    DrawRecorded(win);
    PaintedOf fill = {ThemeNow(app).secondary, tab};
    scene::VisitPaintedShapes(&win->paint, MkFunc1(CountPainted, &fill));
    utassert(fill.matches == 1);
    TestAppFree(app);
}

// tab.rs a_selected_folder_tab_shows_its_whole_focus_ring. The shape is as
// large as the tab itself, so painted after the focus ring it would hide it.
static void ASelectedFolderTabShowsItsWholeFocusRing() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<CappedFolder>(app);
    view.Get(app)->selected = 0;
    Window* win = TestWindowOpen(app, view, 600, 80, 1);
    DrawRecorded(win);
    PaintedOf ring = {ThemeNow(app).ring, {}};
    auto count = MkFunc1(CountPainted, &ring);
    int before = scene::Stats(&win->paint).prims;
    scene::VisitPaintedShapes(&win->paint, count, true);
    utassert(ring.seen == 0);
    TestSimulateKeystrokes(win, "tab");
    DrawRecorded(win);
    // One more primitive, the ring, and the shape under it.
    utassert(scene::Stats(&win->paint).prims == before + 1);
    El* root = LaidOut(win);
    El* tab = FindNamedTab(root, "0");
    El* item = FindParent(root, tab);
    utassert(item && item->first != tab && HasCustomPaint(item->first));
    utassert(tab && !HasCustomPaint(tab));
    utassert(tab && tab->style.hasCorners && tab->style.corners.tl == 8.f &&
             tab->style.corners.bl == 0.f);
    TestAppFree(app);
}

static void TabSpacingFollowsTheWindowRemSize() {
    App app;
    ThemeSet(&app, ThemeMode::Light);
    Window* win = new Window();
    win->app = &app;
    WindowSetRemSize(win, 24.f);
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};

    El* underline = TabBar::New(&cx, StrL("rem-underline"))
                        ->Underline()
                        ->Tab(StrL("Settings"))
                        ->IntoEl();
    const El* strip = FindNamedTab(underline, "tabs-inner");
    const El* first = FindNamedTab(underline, "0");
    utassertnear(underline->style.height, 54.f);
    utassertnear(strip->style.gapX, 24.f);
    utassertnear(first->style.pad.top, 4.5f);
    utassertnear(first->style.pad.bottom, 6.f);
    utassertnear(first->first->style.height, 39.f);

    El* folder = TabBar::New(&cx, StrL("rem-folder"))
                     ->Folder()
                     ->Selected(0)
                     ->Tab(StrL("Account"))
                     ->Tab(StrL("Profile"))
                     ->Tab(StrL("Mail"))
                     ->IntoEl();
    const El* folderStrip = FindNamedTab(folder, "tabs-inner");
    El* next = FindNamedTab(folder, "1");
    const El* separator = FindWidth(next, 1.f);
    utassertnear(folder->style.height, 54.f);
    utassertnear(folderStrip->style.gapX, 6.f);
    utassertnear(next->style.pad.left, 18.f);
    utassert(separator && separator->style.height == 24.f &&
             separator->style.absRight == -3.f);

    WindowMotionFree(win);
    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

static El* FindTabId(El* e, const char* id) {
    if (!e) {
        return nullptr;
    }
    if (e->id.s && base::StrEq(e->id, Str(id))) {
        return e;
    }
    for (El* c = e->first; c; c = c->next) {
        if (El* hit = FindTabId(c, id)) {
            return hit;
        }
    }
    return nullptr;
}

struct ClickRevealTabs {
    bool group = true;
    float scroll = 0;
    int tabCount = 5;
    float tabWidth = 60;

    static void OnScroll(ClickRevealTabs* self, Ctx*, const ScrollEvent* ev) {
        self->scroll = ev->offsetX;
    }
    static void OnPick(ClickRevealTabs*, Ctx*, const ClickEvent*, int64_t) {}

    static El* Render(ClickRevealTabs* self, Ctx* cx) {
        TabBar* bar = TabBar::New(cx, StrL("click-reveal-tabs"))->WFill();
        bar->TrackScroll(1, self->scroll,
                         Listen(cx, &ClickRevealTabs::OnScroll));
        static const char* kLabels[] = {"Tab 0", "Tab 1", "Tab 2", "Tab 3",
                                        "Tab 4"};
        for (int i = 0; i < self->tabCount; i++) {
            Style width = {};
            width.width = self->tabWidth;
            component::Tab* tab = component::Tab::New(cx, Str(kLabels[i]))
                                      ->Refine(width, StyleFieldWidth);
            if (!self->group) {
                tab->OnClick(Listen(cx, &ClickRevealTabs::OnPick, i));
            }
            bar->Child(tab);
        }
        if (self->group) {
            bar->OnClick(Listen(cx, &ClickRevealTabs::OnPick));
        }
        return Div(cx->a)->W(100)->H(40)->Child(bar->IntoEl());
    }
};

static El* LaidOut(Window* win) {
    El* root = EntityRender(win->app, win, win->frameArena, win->root);
    const RuntimeStyle& th = RuntimeStyleNow(win->app);
    LayoutEl(&win->paint, root, 0, 0, win->paint.viewW, win->paint.viewH,
             th.fontSize, th.foreground);
    return root;
}

// tab_bar.rs: a_right_to_left_bar_starts_at_the_first_tab.
static void ARightToLeftBarStartsAtTheFirstTab() {
    App* app = TestAppNew();
    Init(app);
    LayoutDirectionSetGlobal(app, LayoutDirection::Rtl);
    auto entity = EntityNew<ClickRevealTabs>(app);
    Window* win = TestWindowOpen(app, entity, 100, 40);
    TestDraw(win);
    float scroll = entity.Get(app)->scroll;
    utassert(scroll > 0);
    El* root = LaidOut(win);
    El* tab = FindTabId(root, "0");
    El* strip = FindTabId(root, "tabs-inner");
    utassertnear(scroll, strip->contentW - strip->w);
    utassert(tab->x >= strip->x);
    utassert(tab->Bounds().Right() <= strip->Bounds().Right());
    TestAppFree(app);
}

// tab_bar.rs: a_right_to_left_reveal_shows_a_wide_tabs_start_edge.
static void ARightToLeftRevealShowsAWideTabsStartEdge() {
    App* app = TestAppNew();
    Init(app);
    MotionSetReduced(true, app);
    LayoutDirectionSetGlobal(app, LayoutDirection::Rtl);
    auto entity = EntityNew<ClickRevealTabs>(app);
    auto* view = entity.Get(app);
    view->tabCount = 1;
    view->tabWidth = 150;
    Window* win = TestWindowOpen(app, entity, 100, 40);
    El* root = LaidOut(win);
    El* tab = FindTabId(root, "0");
    El* strip = FindTabId(root, "tabs-inner");
    utassert(tab && strip && tab->w > strip->w);
    TestSimulateClick(win, {tab->Bounds().CenterX(), tab->Bounds().CenterY()});
    TestDraw(win);
    root = LaidOut(win);
    tab = FindTabId(root, "0");
    strip = FindTabId(root, "tabs-inner");
    utassertnear(tab->Bounds().Right(), strip->Bounds().Right());
    utassertnear(view->scroll, strip->contentW - strip->w);
    TestAppFree(app);
}

// clicking_a_clipped_tab_reveals_it_and_part_of_the_next, with motion reduced
// so the strip is there on the frame after the click. Both the tab's own
// handler and the bar's are wrapped.
static void ClickingAClippedTabRevealsItAndPartOfTheNext() {
    for (int group = 0; group < 2; group++) {
        MotionSetReduced(true);
        App* app = TestAppNew();
        Init(app);
        Entity<ClickRevealTabs> view = EntityNew<ClickRevealTabs>(app);
        view.Get(app)->group = group == 1;
        Window* win = TestWindowOpen(app, view, 100, 40, 1);
        El* root = LaidOut(win);
        El* tab = FindTabId(root, "1");
        utassert(tab && tab->x + tab->w > 100.f);
        TestSimulateClick(win,
                          {tab->x + tab->w * 0.5f, tab->y + tab->h * 0.5f});
        ClickRevealTabs* self = view.Get(app);
        utassert(self && TestNear(self->scroll, 52.f));
        TestAppFree(app);
    }
    MotionResetReduceForTest();
}

// clicking_the_last_tab_reveals_the_end_of_the_bar. The strip is already
// most of the way along, and the click takes it the rest of the way. Rust
// checks the scroll offset against the handle's max, not a fixed distance:
// a label that does not fit in the 60px tab sticks out of it, and that
// overflow is part of the end.
static void ClickingTheLastTabRevealsTheEndOfTheBar() {
    MotionSetReduced(true);
    App* app = TestAppNew();
    Init(app);
    Entity<ClickRevealTabs> view = EntityNew<ClickRevealTabs>(app);
    view.Get(app)->group = true;
    view.Get(app)->scroll = 160.f;
    Window* win = TestWindowOpen(app, view, 100, 40, 1);
    El* root = LaidOut(win);
    El* tab = FindTabId(root, "4");
    El* strip = FindTabId(root, "tabs-inner");
    utassert(tab && strip);
    float end = strip->contentW - strip->w;
    if (end < 0.f) {
        end = 0.f;
    }
    TestSimulateClick(win, {tab->x + 10.f, tab->y + 10.f});
    ClickRevealTabs* self = view.Get(app);
    utassert(self && TestNear(self->scroll, end));
    TestAppFree(app);
    MotionResetReduceForTest();
}

// reveal_animates_and_yields_to_manual_scrolling. One frame leaves the strip
// between where it started and where it is going, and a scroll written over
// that travel is where it stays.
static void RevealAnimatesAndYieldsToManualScrolling() {
    App* app = TestAppNew();
    Init(app);
    MotionSetReduced(false);
    Entity<ClickRevealTabs> view = EntityNew<ClickRevealTabs>(app);
    view.Get(app)->group = true;
    Window* win = TestWindowOpen(app, view, 100, 40, 1);
    El* root = LaidOut(win);
    El* tab = FindTabId(root, "1");
    utassert(tab);
    TestSimulateClick(win, {tab->x + tab->w * 0.5f, tab->y + 4.f});
    TestAdvanceClock(app, 16);
    ClickRevealTabs* self = view.Get(app);
    utassert(self && self->scroll > 0.f && self->scroll < 52.f);
    self->scroll = 10.f;
    TestDraw(win);
    TestAdvanceClock(app, 500);
    utassert(TestNear(self->scroll, 10.f));

    // A new click travels all the way. The tab has moved with the strip.
    root = LaidOut(win);
    tab = FindTabId(root, "1");
    utassert(tab);
    // Near the top of the tab. Its vertical center sits on the overlay
    // scrollbar, and that press scrolls the strip to the click instead.
    TestSimulateClick(win, {tab->x + 10.f, tab->y + 4.f});
    // One clock jump is capped inside the spring, so this is sixty frames,
    // the same count the Rust test steps.
    for (int frame = 0; frame < 60; frame++) {
        TestAdvanceClock(app, 16);
    }
    utassert(TestNear(self->scroll, 52.f));
    TestAppFree(app);
    MotionResetReduceForTest();
}

struct LateBar {
    bool shown = false;
    float width = 300;

    static El* Render(LateBar* self, Ctx* cx) {
        El* box = Div(cx->a)->W(self->width)->MaxW(self->width)->ClipX();
        if (self->shown) {
            box->Child(TabBar::New(cx, StrL("late-tabs"))
                           ->Underline()
                           ->Selected(0)
                           ->Tab(StrL("First"))
                           ->Tab(StrL("Second"))
                           ->IntoEl());
        }
        return box;
    }
};

static El* FindUnderlineIndicator(El* e) {
    if (!e) return nullptr;
    if (e->style.absolute && e->style.height == 2.f) return e;
    for (El* c = e->first; c; c = c->next) {
        if (El* hit = FindUnderlineIndicator(c)) return hit;
    }
    return nullptr;
}

static Window* ShowLateBar(App* app, Entity<LateBar> bar) {
    Window* win = TestWindowOpen(app, bar, 300, 80);
    TestDraw(win);
    bar.Get(app)->shown = true;
    NotifyEntity(app, bar.id, win);
    TestDraw(win);
    return win;
}

// a_bar_shown_later_draws_its_indicator_on_the_next_frame.
static void ABarShownLaterDrawsItsIndicatorOnTheNextFrame() {
    App* app = TestAppNew();
    ThemeSet(app, ThemeMode::Light);
    component::Init(app);
    Entity<LateBar> bar = EntityNew<LateBar>(app);
    Window* win = ShowLateBar(app, bar);
    utassert(win->animFrame);
    TestDraw(win);
    utassert(!win->animFrame);
    El* root = EntityRender(app, win, win->frameArena, bar.id);
    El* indicator = FindUnderlineIndicator(root);
    utassert(indicator != nullptr);
    utassert(indicator && indicator->style.width > 0);
    utassert(indicator &&
             indicator->style.absLeft + indicator->style.width <= 150.f);
    TestAppFree(app);
}

// a_bar_with_no_width_asks_for_no_frames.
static void ABarWithNoWidthAsksForNoFrames() {
    App* app = TestAppNew();
    ThemeSet(app, ThemeMode::Light);
    component::Init(app);
    Entity<LateBar> bar = EntityNew<LateBar>(app);
    bar.Get(app)->width = 0;
    Window* win = ShowLateBar(app, bar);
    utassert(!win->animFrame);
    TestAppFree(app);
}

// tab_bar.rs RtlIndicatorHarness: a right-to-left bar whose tabs have the
// given widths, the one at `selected` selected. A colored box fills each tab
// in place of a label.
struct RtlIndicator {
    TabVariant variant = TabVariant::Underline;
    float widths[5] = {};
    int count = 3;
    int selected = 0;
    bool menu = false;
    // The width of the box the bar, 400 wide, is centered in.
    float width = 400;

    static Rgba ContentColor(int ix) {
        return Rgb((uint8_t)(200 + ix), 10, 20);
    }

    static El* Render(RtlIndicator* self, Ctx* cx) {
        TabBar* bar = TabBar::New(cx, StrL("rtl-indicator-tabs"))
                          ->WFill()
                          ->Variant(self->variant)
                          ->Menu(self->menu)
                          ->Selected(self->selected);
        for (int i = 0; i < self->count; i++) {
            Style width = {};
            width.width = self->widths[i];
            component::Tab* tab = component::Tab::New(cx, Str{})
                                      ->Refine(width, StyleFieldWidth);
            tab->Child(Div(cx->a)->W(10)->H(10)->Bg(ContentColor(i)));
            bar->Child(tab);
        }
        return Div(cx->a)
            ->W(self->width)
            ->FlexRow()
            ->JustifyCenter()
            ->Child(Div(cx->a)->Shrink0()->W(400)->Child(bar->IntoEl()));
    }
};

// The indicators of the frame drawn last, and the order things came in.
struct PaintedIndicators {
    Rgba fill;
    float height = 0;
    // The place an indicator has to be at, when `at.w` is not 0.
    Bounds at = {};
    Rgba content;
    int step = 0;
    int count = 0;
    int order = -1;
    int contentOrder = -1;
    Bounds bounds = {};

    static void Visit(PaintedIndicators* self,
                      const scene::PaintedShape& shape) {
        self->step++;
        if (RgbaEq(shape.color, self->content)) {
            self->contentOrder = self->step;
        }
        if (!RgbaEq(shape.color, self->fill)) return;
        if (self->height > 0 && shape.bounds.h != self->height) return;
        if (self->at.w > 0 && (fabsf(shape.bounds.x - self->at.x) > 1 ||
                               fabsf(shape.bounds.w - self->at.w) > 1)) {
            return;
        }
        self->count++;
        self->order = self->step;
        self->bounds = shape.bounds;
    }
};

struct RtlIndicatorFixture {
    App* app = nullptr;
    Window* win = nullptr;
    Entity<RtlIndicator> view = {};

    RtlIndicatorFixture(TabVariant variant, float w0, float w1, float w2,
                        int selected, bool menu) {
        app = TestAppNew();
        component::Init(app);
        LayoutDirectionSetGlobal(app, LayoutDirection::Rtl);
        view = EntityNew<RtlIndicator>(app);
        RtlIndicator* self = View();
        self->variant = variant;
        self->widths[0] = w0;
        self->widths[1] = w1;
        self->widths[2] = w2;
        self->selected = selected;
        self->menu = menu;
        win = TestWindowOpen(app, view, 500, 80, 1);
        TestDraw(win);
        Settle();
    }
    ~RtlIndicatorFixture() {
        LayoutDirectionSetGlobal(app, LayoutDirection::Ltr);
        TestAppFree(app);
    }

    RtlIndicator* View() { return view.Get(app); }
    void Draw() { DrawRecorded(win); }
    void Changed() {
        NotifyEntity(app, view.id, win);
        Draw();
    }
    void NextFrame() {
        TestAdvanceClock(app, 16);
        Draw();
    }
    // Draws until the indicator has stopped.
    void Settle() {
        for (int i = 0; i < 120; i++) NextFrame();
        utassert(!win->animFrame);
    }
    Bounds TabAt(int ix) {
        for (const AccessibilityNode& node : win->accessibility) {
            if (node.info.role == AccessibilityRole::Tab &&
                node.info.positionInSet == ix + 1) {
                return node.bounds;
            }
        }
        return {};
    }
    PaintedIndicators Painted(Bounds at = {}) {
        const Theme& th = ThemeNow(app);
        PaintedIndicators out = {};
        RtlIndicator* self = View();
        out.fill =
            self->variant == TabVariant::Segmented ? th.background : th.primary;
        out.height = self->variant == TabVariant::Underline ? 2.f : 0.f;
        out.at = at;
        out.content = RtlIndicator::ContentColor(self->selected);
        scene::VisitPaintedShapes(&win->paint,
                                  MkFunc1(&PaintedIndicators::Visit, &out));
        return out;
    }
    // The underline the frame drawn last painted.
    Bounds Underline() {
        PaintedIndicators painted = Painted();
        utassert(painted.count == 1);
        return painted.bounds;
    }
    void UnderlineIsNear(Bounds want) {
        Bounds got = Underline();
        utassert(want.w > 0);
        utassert(fabsf(got.x - want.x) <= 1 && fabsf(got.w - want.w) <= 1);
    }
};

// tab_bar.rs an_rtl_indicator_is_painted_behind_the_tabs. The indicator is
// painted behind the content of every tab, whichever one is selected. An
// underline lies below the content, so its order says nothing. A bar in the
// other direction is no different.
static void AnIndicatorIsPaintedBehindTheTabs() {
    for (LayoutDirection direction :
         {LayoutDirection::Rtl, LayoutDirection::Ltr}) {
        for (TabVariant variant : {TabVariant::Pill, TabVariant::Segmented}) {
            for (int selected = 0; selected < 3; selected++) {
                RtlIndicatorFixture f(variant, 60, 80, 100, selected, false);
                LayoutDirectionSetGlobal(f.app, direction);
                f.Changed();
                f.Settle();
                PaintedIndicators painted = f.Painted(f.TabAt(selected));
                utassert(painted.count > 0);
                utassert(painted.order >= 0 &&
                         painted.order < painted.contentOrder);
            }
        }
    }
}

// tab_bar.rs an_rtl_indicator_stays_on_its_tab_as_the_end_changes. Tabs added
// and removed at the end leave the indicator on its tab in every frame,
// whether the others stay in place or move.
static void AnRtlIndicatorStaysOnItsTabAsTheEndChanges() {
    // With room to spare, overflowing, and with the menu at the end.
    for (bool menu : {false, true}) {
        for (float width : {50.f, 130.f}) {
            for (int selected = 0; selected < 3; selected++) {
                RtlIndicatorFixture f(TabVariant::Underline, width, width + 10,
                                      width + 20, selected, menu);
                for (bool add : {true, false}) {
                    if (add) {
                        f.View()->widths[3] = width + 30;
                        f.View()->count = 4;
                    } else {
                        f.View()->count = 3;
                    }
                    f.Changed();
                    for (int frame = 0; frame < 30; frame++) {
                        Bounds tab = f.TabAt(selected);
                        // A tab pushed out of the bar takes the indicator
                        // along.
                        if (tab.w > 0 && tab.x < 400) {
                            f.UnderlineIsNear(tab);
                        } else {
                            utassert(f.Painted().count == 0);
                        }
                        f.NextFrame();
                    }
                }
            }
        }
    }
}

// tab_bar.rs an_rtl_indicator_slides_from_where_it_was. Selecting another tab
// slides the indicator there from where it was, also when tabs are added or
// removed in the same frame.
static void AnRtlIndicatorSlidesFromWhereItWas() {
    using Change = void (*)(RtlIndicator*);
    struct Case {
        int selected;
        Change change;
    };
    const Case cases[] = {
        // Toward the end, and toward the start.
        {0, [](RtlIndicator* v) { v->selected = 2; }},
        {2, [](RtlIndicator* v) { v->selected = 0; }},
        // Add a tab and select another.
        {0,
         [](RtlIndicator* v) {
             v->widths[v->count++] = 90;
             v->selected = 1;
         }},
        // Remove the selected last tab.
        {2,
         [](RtlIndicator* v) {
             v->count--;
             v->selected = 1;
         }},
        // Remove the first tab. The tab selected before stays selected.
        {2,
         [](RtlIndicator* v) {
             v->widths[0] = v->widths[1];
             v->widths[1] = v->widths[2];
             v->count--;
             v->selected = 1;
         }},
    };
    for (const Case& c : cases) {
        RtlIndicatorFixture f(TabVariant::Underline, 50, 60, 80, c.selected,
                              false);
        Bounds from = f.Underline();
        f.UnderlineIsNear(f.TabAt(c.selected));
        c.change(f.View());
        f.Changed();
        f.UnderlineIsNear(from);
        Bounds to = f.TabAt(f.View()->selected);
        Bounds last = from;
        for (int i = 0; i < 120; i++) {
            f.NextFrame();
            Bounds next = f.Underline();
            utassert(fabsf(next.x - to.x) <= fabsf(last.x - to.x) + 1);
            last = next;
        }
        f.UnderlineIsNear(to);
    }
}

// tab_bar.rs an_indicator_follows_a_change_of_direction. Changing the
// direction puts the indicator on its tab at once.
static void AnIndicatorFollowsAChangeOfDirection() {
    for (int selected = 0; selected < 3; selected++) {
        RtlIndicatorFixture f(TabVariant::Underline, 50, 60, 80, selected,
                              false);
        for (LayoutDirection direction :
             {LayoutDirection::Ltr, LayoutDirection::Rtl}) {
            LayoutDirectionSetGlobal(f.app, direction);
            f.Changed();
            for (int frame = 0; frame < 30; frame++) {
                f.NextFrame();
                f.UnderlineIsNear(f.TabAt(selected));
            }
        }
    }
}

// tab_bar.rs an_rtl_indicator_shares_the_pixels_of_its_tab. A bar that starts
// between two device pixels keeps the indicator on the pixels of its tab.
static void AnRtlIndicatorSharesThePixelsOfItsTab() {
    for (int selected = 0; selected < 3; selected++) {
        RtlIndicatorFixture f(TabVariant::Underline, 100, 100, 100, selected,
                              false);
        f.View()->width = 400.5f;
        f.Changed();
        f.Settle();
        Bounds tab = f.TabAt(selected);
        Bounds line = f.Underline();
        utassert(roundf(line.x) == roundf(tab.x));
        utassert(roundf(line.Right()) == roundf(tab.Right()));
    }
}

struct OverflowMenuTabs {
    bool group = false;
    int tabs = 0;
    int bars = 0;
    int ix = -1;

    static void OnTab(OverflowMenuTabs* self, Ctx*, const ClickEvent*,
                      int64_t ix) {
        self->tabs++;
        self->ix = (int)ix;
    }
    static void OnBar(OverflowMenuTabs* self, Ctx*, const ClickEvent*,
                      int64_t ix) {
        self->bars++;
        self->ix = (int)ix;
    }
    static El* Render(OverflowMenuTabs* self, Ctx* cx) {
        TabBar* bar = TabBar::New(cx, StrL("menu-tabs"))->W(240)->Menu(true);
        bar->Child(component::Tab::New(cx, StrL("First"))
                       ->OnClick(Listen(cx, &OverflowMenuTabs::OnTab, 0)));
        bar->Child(component::Tab::New(cx, StrL("Second"))
                       ->OnClick(Listen(cx, &OverflowMenuTabs::OnTab, 1)));
        if (self->group) {
            bar->OnClick(Listen(cx, &OverflowMenuTabs::OnBar));
        }
        return Div(cx->a)->SizeFull()->Child(bar->IntoEl());
    }
};

// overflow_menu_runs_the_tab_callback_without_a_bar_callback and
// overflow_menu_prefers_the_bar_callback. The menu's first row is First.
static void ChooseFirstOverflowItem(bool group, int* tabs, int* bars, int* ix) {
    App* app = TestAppNew();
    Init(app);
    Entity<OverflowMenuTabs> view = EntityNew<OverflowMenuTabs>(app);
    view.Get(app)->group = group;
    Window* win = TestWindowOpen(app, view, 400, 240);
    El* root = LaidOut(win);
    El* btn = FindTabId(root, "more-btn");
    utassert(btn);
    if (btn) {
        TestSimulateClick(win,
                          {btn->x + btn->w * 0.5f, btn->y + btn->h * 0.5f});
    }
    TestDispatchAction(win, action::SelectDown());
    TestDispatchAction(win, action::Confirm());
    OverflowMenuTabs* self = view.Get(app);
    *tabs = self->tabs;
    *bars = self->bars;
    *ix = self->ix;
    TestAppFree(app);
}

static void OverflowMenuRunsTheTabCallbackWithoutABarCallback() {
    int tabs = 0;
    int bars = 0;
    int ix = -1;
    ChooseFirstOverflowItem(false, &tabs, &bars, &ix);
    utassert(tabs == 1 && bars == 0 && ix == 0);
}

static void OverflowMenuPrefersTheBarCallback() {
    int tabs = 0;
    int bars = 0;
    int ix = -1;
    ChooseFirstOverflowItem(true, &tabs, &bars, &ix);
    utassert(tabs == 0 && bars == 1 && ix == 0);
}

struct RoundedTab {
    TabVariant variant = TabVariant::Tab;

    static El* Render(RoundedTab* self, Ctx* cx) {
        Style style = {};
        style.radius = 12;
        TabBar* bar = TabBar::New(cx, StrL("rounded-tabs"))
                          ->W(240)
                          ->Variant(self->variant)
                          ->Selected(0);
        bar->Child(component::Tab::New(cx, StrL("Video"))
                       ->Refine(style, StyleFieldRadius));
        return Div(cx->a)->SizeFull()->Child(bar->IntoEl());
    }
};

// Counts the rounded boxes painted under `e`; each must have 12px corners.
static int CountRoundedBoxes(const El* e) {
    int n = 0;
    const Style& style = e->style;
    if ((style.hasBg || style.border > 0) && style.radius != 0) {
        utassertnear(style.radius, 12.f);
        n++;
    }
    for (const El* c = e->first; c; c = c->next) {
        n += CountRoundedBoxes(c);
    }
    return n;
}

// tab.rs a_tab_keeps_the_radius_its_caller_sets. The first frame draws the
// highlight in the tab, the settled one through the bar's indicator.
static void ATabKeepsTheRadiusItsCallerSets() {
    for (TabVariant variant :
         {TabVariant::Tab, TabVariant::Outline, TabVariant::Pill,
          TabVariant::Segmented, TabVariant::Underline, TabVariant::Folder}) {
        App* app = TestAppNew();
        Init(app);
        Entity<RoundedTab> view = EntityNew<RoundedTab>(app);
        view.Get(app)->variant = variant;
        Window* win = TestWindowOpen(app, view, 400, 240);
        for (int i = 0; i < 3; i++) {
            El* strip = FindTabId(LaidOut(win), "tabs-inner");
            utassert(strip);
            int rounded = strip ? CountRoundedBoxes(strip) : 0;
            // Underline marks the selection with a line and Folder with a
            // path.
            if (variant != TabVariant::Underline &&
                variant != TabVariant::Folder) {
                utassert(rounded > 0);
            }
            TestDraw(win);
        }
        TestAppFree(app);
    }
}

struct OverflowHarness {
    int tabs = 2;
    bool suffix = false;

    static El* Render(OverflowHarness* self, Ctx* cx) {
        TabBar* bar = TabBar::New(cx, StrL("overflow-tabs"))
                          ->W(240)
                          ->MenuWhenOverflowing();
        for (int i = 0; i < self->tabs; i++) {
            bar->Tab(StrDup(cx->a, fmt("Tab %d", i)));
        }
        if (self->suffix) {
            bar->Suffix(Div(cx->a)->W(10)->Shrink0());
        }
        return Div(cx->a)->SizeFull()->Child(bar->IntoEl());
    }
};

// overflow_menu_shows_only_when_tabs_do_not_fit.
static void OverflowMenuShowsOnlyWhenTabsDoNotFit() {
    App* app = TestAppNew();
    Init(app);
    Entity<OverflowHarness> view = EntityNew<OverflowHarness>(app);
    Window* win = TestWindowOpen(app, view, 400, 240);
    auto shown = [&](int tabs) {
        view.Get(app)->tabs = tabs;
        NotifyEntity(app, view.id, win);
        for (int i = 0; i < 3; i++) {
            TestDraw(win);
        }
        // Settled: the last frame asks for no other.
        utassert(!win->animFrame);
        return FindTabId(LaidOut(win), "more-btn") != nullptr;
    };
    utassert(!shown(2));
    utassert(shown(20));
    utassert(!shown(2));
    TestAppFree(app);
}

// The next frame keeps the tabs in place under the narrower strip. Rust
// checks this through the dock's right-to-left tests.
static void ARightToLeftOverflowMenuKeepsTheTabsInPlace() {
    App* app = TestAppNew();
    Init(app);
    LayoutDirectionSetGlobal(app, LayoutDirection::Rtl);
    Entity<OverflowHarness> view = EntityNew<OverflowHarness>(app);
    view.Get(app)->tabs = 20;
    view.Get(app)->suffix = true;
    Window* win = TestWindowOpen(app, view, 400, 240);
    for (int i = 0; i < 4; i++) {
        TestDraw(win);
    }
    El* root = LaidOut(win);
    El* tab = FindTabId(root, "0");
    El* strip = FindTabId(root, "tabs-inner");
    utassert(FindTabId(root, "more-btn") != nullptr);
    // Within the rounding of 20 tab widths.
    utassert(fabsf(tab->Bounds().Right() - strip->Bounds().Right()) < 0.5f);
    TestAppFree(app);
}

// icon_only_tabs_keep_their_width. The inner box asks for 1.25 times its
// height, and the laid-out tab is at least that wide.
struct IconOnlyTab {
    TabVariant variant = TabVariant::Tab;

    static El* Render(IconOnlyTab* self, Ctx* cx) {
        return Div(cx->a)->W(400)->H(80)->Child(
            TabBar::New(cx, StrL("icon-tabs"))
                ->Variant(self->variant)
                ->Child(component::Tab::New(cx)->Icon(IconName::BookOpen))
                ->IntoEl());
    }
};

static void IconOnlyTabsKeepTheirWidth() {
    const TabVariant variants[] = {
        TabVariant::Tab,  TabVariant::Outline,   TabVariant::Segmented,
        TabVariant::Pill, TabVariant::Underline, TabVariant::Folder,
    };
    for (const TabVariant variant : variants) {
        App* app = TestAppNew();
        ThemeSet(app, ThemeMode::Light);
        Init(app);
        Entity<IconOnlyTab> view = EntityNew<IconOnlyTab>(app);
        view.Get(app)->variant = variant;
        Window* win = TestWindowOpen(app, view, 400, 80);
        El* root = LaidOut(win);
        El* tab = FindTabId(root, "0");
        float content = TabInnerHeight(variant, UiSize::Medium) * 1.25f;
        utassert(tab && tab->w + 0.01f >= content);
        TestAppFree(app);
    }
}

// Keyboard tests from crates/base/src/tabs.rs.
struct TabKeyboardView {
    Axis axis = Axis::Horizontal;
    int selected = 0;
    int activated = -1;
    int activationCount = 0;
    FocusHandle before;
    FocusHandle after;
    bool styled = false;
    bool tabStop = true;

    static void Activate(TabKeyboardView* self, Ctx* cx, const ClickEvent*,
                         int64_t index) {
        self->activated = (int)index;
        self->activationCount++;
        self->selected = (int)index;
        Notify(cx);
    }

    FocusHandle nested;
    bool nestedReceivedDefault = false;

    static void FocusNested(TabKeyboardView* self, Ctx* cx,
                            const MouseDownEvent*) {
        self->nestedReceivedDefault = !WindowDefaultPrevented(cx->win);
        if (!self->nestedReceivedDefault) return;
        FocusHandleFocus(cx->win, self->nested);
        WindowPreventDefault(cx);
    }

    static El* Render(TabKeyboardView* self, Ctx* cx) {
        Listener activate = Listen(cx, &TabKeyboardView::Activate);
        El* list = nullptr;
        if (self->styled) {
            list = TabBar::New(cx, StrL("tabs"))
                       ->W(200)
                       ->Selected(self->selected)
                       ->OnChange(activate)
                       ->Tab(StrL("A"))
                       ->Tab(StrL("B"))
                       ->Tab(StrL("C"))
                       ->Tab(StrL("D"))
                       ->Disabled(2)
                       ->IntoEl();
        } else {
            list = gpui::Tabs::New(cx, StrL("tabs"), self->axis, self->tabStop);
            if (self->axis == Axis::Vertical) {
                list->FlexCol();
            } else {
                list->FlexRowDir(cx->app);
            }
            for (int i = 0; i < 4; i++) {
                El* tab = gpui::Tab::New(cx, StrDup(cx->a, fmt("tab-%d", i)),
                                         i == 2, ListenerArg(activate, i),
                                         i == self->selected, {}, i + 1, 4)
                              ->W(20)
                              ->H(20);
                if (i == 1 && self->nested.id) {
                    tab->Child(Div(cx->a)
                                   ->W(12)
                                   ->H(12)
                                   ->TrackFocus(self->nested)
                                   ->OnMouseDown(Listen(cx, &FocusNested)));
                }
                // Tabs inside ordinary wrapper elements join the same list.
                list->Child(Div(cx->a)->Child(tab));
            }
        }
        return Div(cx->a)
            ->FlexCol()
            ->Child(Div(cx->a)
                        ->W(10)
                        ->H(10)
                        ->TrackFocus(self->before)
                        ->TabStop(true))
            ->Child(list)
            ->Child(Div(cx->a)
                        ->W(10)
                        ->H(10)
                        ->TrackFocus(self->after)
                        ->TabStop(true));
    }
};

struct TabKeyboardFixture {
    App* app = nullptr;
    Window* win = nullptr;
    TabKeyboardView* view = nullptr;

    ~TabKeyboardFixture() { TestAppFree(app); }

    void Open(int selected, Axis axis = Axis::Horizontal, bool rtl = false,
              bool styled = false, bool nested = false, bool tabStop = true) {
        app = TestAppNew();
        component::Init(app);
        if (rtl) LayoutDirectionSetGlobal(app, LayoutDirection::Rtl);
        auto root = EntityNew<TabKeyboardView>(app);
        view = root.Get(app);
        view->selected = selected;
        view->axis = axis;
        view->styled = styled;
        view->tabStop = tabStop;
        view->before = FocusHandleNew(app);
        view->after = FocusHandleNew(app);
        if (nested) view->nested = FocusHandleNew(app);
        win = TestWindowOpen(app, root, 400, 200);
        TestFocus(win, view->before);
        TestDraw(win);
        Press("tab");
    }

    void Press(const char* keys) { TestSimulateKeystrokes(win, keys); }

    Point TabCenter(int index) const {
        for (const AccessibilityNode& node : win->accessibility) {
            if (node.info.role == AccessibilityRole::Tab &&
                node.info.positionInSet == index + 1) {
                return {node.bounds.x + node.bounds.w / 2,
                        node.bounds.y + node.bounds.h / 2};
            }
        }
        return {};
    }

    int FocusedTab() const {
        for (const AccessibilityNode& node : win->accessibility) {
            if (node.info.role == AccessibilityRole::Tab && node.focusId &&
                node.focusId == win->focusId) {
                return node.info.positionInSet - 1;
            }
        }
        return -1;
    }
};

static void TabEntersOnTheSelectedTabAndLeavesInOnePress() {
    TabKeyboardFixture f;
    f.Open(1);
    utassert(f.FocusedTab() == 1);
    f.Press("right");
    utassert(f.FocusedTab() == 3);
    f.Press("tab");
    utassert(FocusHandleIsFocused(f.win, f.view->after));
    f.Press("shift-tab");
    utassert(f.FocusedTab() == 1);
}

// tabs.rs tab_skips_a_list_that_is_not_a_tab_stop.
static void TabSkipsAListThatIsNotATabStop() {
    TabKeyboardFixture f;
    f.Open(1, Axis::Horizontal, false, false, false, false);
    utassert(FocusHandleIsFocused(f.win, f.view->after));
    utassert(f.FocusedTab() == -1);
    f.Press("shift-tab");
    utassert(FocusHandleIsFocused(f.win, f.view->before));

    TestSimulateClick(f.win, f.TabCenter(1));
    utassert(f.FocusedTab() == 1);
    f.Press("right");
    utassert(f.FocusedTab() == 3);
    TestFocus(f.win, f.view->before);
    f.Press("tab");
    utassert(FocusHandleIsFocused(f.win, f.view->after));
}

static void ArrowsSkipDisabledTabsAndWrapWithoutActivating() {
    TabKeyboardFixture f;
    f.Open(-1);
    utassert(f.FocusedTab() == 0);
    f.Press("right");
    utassert(f.FocusedTab() == 1);
    f.Press("right");
    utassert(f.FocusedTab() == 3);
    f.Press("right");
    utassert(f.FocusedTab() == 0);
    f.Press("left");
    utassert(f.FocusedTab() == 3);
    f.Press("left");
    utassert(f.FocusedTab() == 1);
    f.Press("down ctrl-right");
    utassert(f.FocusedTab() == 1);
    utassert(f.view->activationCount == 0 && f.view->selected == -1);
    f.Press("end");
    utassert(f.FocusedTab() == 3);
    f.Press("home");
    utassert(f.FocusedTab() == 0);
}

static void ActivatingATabKeepsItsFocusThroughTheSelectionUpdate() {
    TabKeyboardFixture f;
    f.Open(0);
    f.Press("right space");
    WindowKeyUp(f.win, KeySpace, false, false, false);
    TestDraw(f.win);
    utassert(f.view->activated == 1 && f.view->activationCount == 1);
    utassert(f.FocusedTab() == 1);
    f.Press("right enter");
    WindowKeyUp(f.win, KeyReturn, false, false, false);
    TestDraw(f.win);
    utassert(f.view->activated == 3 && f.view->activationCount == 2);
    utassert(f.FocusedTab() == 3);
}

static void TabsRoveAlongTheirAxisAndRightToLeftDirection() {
    TabKeyboardFixture column;
    column.Open(0, Axis::Vertical);
    column.Press("right");
    utassert(column.FocusedTab() == 0);
    column.Press("down");
    utassert(column.FocusedTab() == 1);
    column.Press("up up");
    utassert(column.FocusedTab() == 3);
    const AccessibilityNode* list = nullptr;
    for (const AccessibilityNode& node : column.win->accessibility) {
        if (node.info.role == AccessibilityRole::TabList) list = &node;
    }
    utassert(list &&
             list->info.orientation == AccessibilityOrientation::Vertical);
}

static void RightToLeftTabsMoveLeftToTheNextLogicalTab() {
    for (bool styled : {false, true}) {
        TabKeyboardFixture f;
        f.Open(0, Axis::Horizontal, true, styled);
        f.Press("left");
        utassert(f.FocusedTab() == 1);
        f.Press("right");
        utassert(f.FocusedTab() == 0);
    }
}

// kit/tests/integration/tab_focus.rs: pointer focus, disabled tabs and
// nested controls, on the same window input path as a native press.
static void PointerDownFocusesTheRovingTab() {
    for (bool styled : {false, true}) {
        TabKeyboardFixture f;
        f.Open(0, Axis::Horizontal, false, styled);
        TestFocus(f.win, f.view->before);
        TestSimulateClick(f.win, f.TabCenter(2));
        utassert(FocusHandleIsFocused(f.win, f.view->before));
        utassert(f.view->activationCount == 0);

        Point second = f.TabCenter(1);
        TestSimulateMouseDown(f.win, second);
        utassert(f.FocusedTab() == 1);
        utassert(f.view->selected == 0);
        TestSimulateMouseUp(f.win, second);
        utassert(f.view->selected == 1);
        f.Press("left");
        utassert(f.FocusedTab() == 0 && f.view->selected == 1);
        f.Press("space");
        WindowKeyUp(f.win, KeySpace, false, false, false);
        utassert(f.view->selected == 0);
        f.Press("right enter");
        WindowKeyUp(f.win, KeyReturn, false, false, false);
        utassert(f.view->selected == 1);
    }
    TabKeyboardFixture f;
    f.Open(0, Axis::Horizontal, false, false, true);
    TestFocus(f.win, f.view->before);
    TestSimulateMouseDown(f.win, f.TabCenter(1));
    utassert(f.view->nestedReceivedDefault);
    utassert(FocusHandleIsFocused(f.win, f.view->nested));
    TestSimulateMouseUp(f.win, {390, 180});
}

// tab/tab_bar.rs a_right_clicked_tab_opens_the_menu_built_for_it.
struct TabContextMenuView {
    int closed = -1;
    int closeCount = 0;
    int selected = 0;
    int builds[3] = {};

    static void Close(TabContextMenuView* self, Ctx*, const ClickEvent*,
                      int64_t index) {
        self->closed = (int)index;
        self->closeCount++;
    }

    static void Select(TabContextMenuView* self, Ctx* cx, const ClickEvent*,
                       int64_t index) {
        self->selected = (int)index;
        Notify(cx);
    }

    static PopupMenu* BuildMenu(void* user, Ctx* cx, int index,
                                PopupMenu* menu) {
        auto* self = static_cast<TabContextMenuView*>(user);
        self->builds[index]++;
        if (index == 2) return menu;
        return menu->Menu(StrL("Close"))
            ->OnClick(Listen(cx, &TabContextMenuView::Close, index));
    }

    static El* Render(TabContextMenuView* self, Ctx* cx) {
        TabBar* tabs = TabBar::New(cx, StrL("context-tabs"))
                           ->Tab(StrL("First"))
                           ->Tab(StrL("Second"))
                           ->Tab(StrL("Third"))
                           ->Selected(self->selected)
                           ->OnChange(Listen(cx, &Select))
                           ->ContextMenu(&BuildMenu, self);
        return Div(cx->a)->SizeFull()->Child(tabs->IntoEl());
    }
};

static void ARightClickedTabOpensTheMenuBuiltForIt() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<TabContextMenuView>(app);
    auto* self = entity.Get(app);
    Window* win = TestWindowOpen(app, entity, 640, 480);
    utassert(self->builds[0] == 0 && self->builds[1] == 0 &&
             self->builds[2] == 0);
    FocusHandle first, second, third;
    Bounds target;
    for (const AccessibilityNode& node : win->accessibility) {
        if (node.info.role != AccessibilityRole::Tab) continue;
        if (node.info.positionInSet == 1) first = {node.focusId};
        if (node.info.positionInSet == 3) third = {node.focusId};
        if (node.info.positionInSet == 2) {
            second = {node.focusId};
            target = node.bounds;
        }
    }
    utassert(first.IsValid() && second.IsValid() && target.w > 0);
    if (first.IsValid() && second.IsValid() && target.w > 0) {
        TestFocus(win, first);
        Point press = {target.CenterX(), target.CenterY()};
        TestSimulateMouseDown(win, press, MouseButton::Right);
        TestSimulateMouseUp(win, press, MouseButton::Right);
        Point item = {press.x + 30.f, press.y + 17.f};
        TestSimulateMouseMove(win, item);
        TestSimulateClick(win, item);
        utassert(self->closeCount == 1 && self->closed == 1);
        utassert(self->selected == 0 && FocusHandleIsFocused(win, first));
        utassert(self->builds[0] == 0 && self->builds[1] > 0 &&
                 self->builds[2] == 0);

        // A tab with an attached menu still uses the bar's roving focus.
        TestSimulateKeystrokes(win, "right");
        utassert(FocusHandleIsFocused(win, second));
        TestSimulateKeystrokes(win, "shift-f10");
        TestSimulateKeystrokes(win, "down enter");
        utassert(self->closeCount == 2 && self->closed == 1);
        utassert(self->selected == 0 && FocusHandleIsFocused(win, second));
        TestSimulateKeystrokes(win, "enter");
        WindowKeyUp(win, KeyReturn, false, false, false);
        TestDraw(win);
        utassert(self->selected == 1);
        TestSimulateKeystrokes(win, "right shift-f10");
        utassert(third.IsValid() && FocusHandleIsFocused(win, third));
        utassert(self->builds[0] == 0 && self->builds[2] == 1);
        utassert(self->closeCount == 2 && self->selected == 1);
    }
    TestAppFree(app);
}

// tabs.rs tabs_report_positions_and_list_size and
// standalone_tab_keeps_its_set_size. The position stays 1-based.
struct TabSetSizeHost {
    static El* Render(TabSetSizeHost*, Ctx* cx) {
        El* alone = gpui::Tab::New(cx, StrL("alone"), false, {}, false,
                                   StrL("Alone"), 3, 3);
        El* list = gpui::Tabs::New(cx, StrL("group"))
                       ->Child(gpui::Tab::New(cx, StrL("last"), false, {},
                                              false, StrL("Last"), 3, 3));
        return Div(cx->a)->Child(alone)->Child(list);
    }
};

static void TabsReportPositionsAndListSize() {
    App* app = TestAppNew();
    auto host = EntityNew<TabSetSizeHost>(app);
    Window* win = TestWindowOpen(app, host, 320, 200);
    int alone = 0;
    int grouped = 0;
    int lists = 0;
    for (const AccessibilityNode& node : win->accessibility) {
        if (node.info.role == AccessibilityRole::Tab &&
            node.info.positionInSet == 3) {
            if (node.info.hasSizeOfSet && node.info.sizeOfSet == 3) alone++;
            if (!node.info.hasSizeOfSet) grouped++;
        }
        if (node.info.role == AccessibilityRole::TabList &&
            node.info.hasSizeOfSet && node.info.sizeOfSet == 3) {
            lists++;
        }
    }
    utassert(alone == 1 && grouped == 1 && lists == 1);
    TestAppFree(app);
}

static void OnReorderRecordsTheDropIndex() {
    utassert(TabBarReorderTo(0, 2, false) == 1);
    utassert(TabBarReorderTo(2, 0, false) == 0);
    utassert(TabBarReorderTo(1, 2, false) == 1);
    utassert(TabBarReorderTo(2, 1, false) == 1);
    utassert(TabBarReorderTo(0, 2, true) == 2);
    utassert(TabBarReorderTo(1, 0, true) == 1);
    utassert(TabBarReorderTo(3, 0, true) == 1);
    utassert(TabBarReorderTo(1, 2, true) == 2);
    utassert(TabBarReorderTo(1, 1, false) == 1);
    utassert(TabBarReorderTo(1, 1, true) == 1);
    utassert(TabBarReorderTo(3, 3, false) == 3);
    utassert(TabBarReorderTo(3, 3, true) == 3);
    utassert(TabBarReorderTo(0, 0, false) == 0);

    Bounds box = {100, 0, 60, 32};
    utassert(!TabBarDropsAfter(110, box, false));
    utassert(TabBarDropsAfter(150, box, false));
    utassert(!TabBarDropsAfter(130, box, false));
    utassert(TabBarDropsAfter(110, box, true));
    utassert(!TabBarDropsAfter(150, box, true));
    utassert(TabBarDropsAfter(130, box, true));
}

struct DragReorderTabs {
    int from[4] = {};
    int to[4] = {};
    int n = 0;
    // Give every tab a prefix and a suffix.
    bool slots = false;

    static void OnReorder(DragReorderTabs* self, Ctx*,
                          const TabReorderEvent* ev) {
        if (!ev || self->n >= 4) {
            return;
        }
        self->from[self->n] = ev->from;
        self->to[self->n] = ev->to;
        self->n++;
    }

    static El* Render(DragReorderTabs* self, Ctx* cx) {
        if (!self) {
            return nullptr;
        }
        TabBar* bar = TabBar::New(cx, StrL("drag-tabs"))
                          ->W(360)
                          ->OnReorder(Listen(cx, &DragReorderTabs::OnReorder));
        for (Str label : {StrL("First"), StrL("Second"), StrL("Third")}) {
            component::Tab* tab = component::Tab::New(cx)->Label(label);
            if (self->slots) {
                tab->Prefix(Div(cx->a)->W(16)->H(16))
                    ->Suffix(Div(cx->a)->W(16)->H(16));
            }
            bar->Child(tab);
        }
        return bar->IntoEl();
    }
};

static Bounds TabDragBounds(Window* win, int ix) {
    Bounds box = {};
    for (int i = 0; i < len(win->paint.hits); i++) {
        const HitRect& hit = win->paint.hits[i];
        if (hit.drag.IsValid() && hit.drag.ix == ix && hit.bounds.w > 0) {
            return hit.bounds;
        }
    }
    return box;
}

static El* FindTabEl(El* e, const char* id) {
    if (!e) return nullptr;
    if (e->id.s && base::StrEq(e->id, Str(id))) return e;
    for (El* c = e->first; c; c = c->next) {
        if (El* hit = FindTabEl(c, id)) return hit;
    }
    return nullptr;
}

struct OneDragTab {
    Str label = {};

    static El* Render(OneDragTab* self, Ctx* cx) {
        return TabBar::New(cx, StrL("one-tab"))
            ->W(360)
            ->OnReorder(Listen(cx, &OneDragTab::OnReorder))
            ->Child(component::Tab::New(cx)->Label(self->label))
            ->IntoEl();
    }

    static void OnReorder(OneDragTab*, Ctx*, const TabReorderEvent*) {}
};

static float TabPreviewWidth(Str label) {
    App* app = TestAppNew();
    component::Init(app);
    auto host = EntityNew<OneDragTab>(app);
    host.Get(app)->label = label;
    Window* win = TestWindowOpen(app, host, 480, 120);
    TestDraw(win);
    Bounds tab = TabDragBounds(win, 0);
    Point from = {tab.x + tab.w * 0.5f, tab.y + tab.h * 0.5f};
    TestSimulateMouseDown(win, from);
    TestSimulateMouseMove(win, {from.x + 20, from.y + 40}, true);
    TestDraw(win);
    El* root = EntityRender(app, win, win->frameArena, win->root);
    const RuntimeStyle& th = RuntimeStyleNow(app);
    LayoutEl(&win->paint, root, 0, 0, win->paint.viewW, win->paint.viewH,
             th.fontSize, th.foreground);
    El* preview = FindTabEl(root, "tab-bar-drag-preview");
    float w = preview ? preview->w : 0;
    TestSimulateMouseUp(win, from);
    TestAppFree(app);
    return w;
}

// tab_bar.rs: the_drag_preview_fits_its_label.
static void TheDragPreviewFitsItsLabel() {
    float shortW = TabPreviewWidth(StrL("Todo"));
    float longW = TabPreviewWidth(StrL("Quarterly budget overview"));
    float endlessW = TabPreviewWidth(
        StrL("A label that is far longer than any drag preview should ever be "
             "allowed to grow"));
    utassert(shortW > 0 && shortW < longW);
    utassert(longW < endlessW);
    utassertnear(endlessW, 256.f);
}

static void DragTab(Window* win, Point from, Point at) {
    TestSimulateMouseDown(win, from);
    TestSimulateMouseMove(win, {from.x + 10, from.y}, true);
    TestSimulateMouseMove(win, at, true);
    TestSimulateMouseMove(win, at, true);
    TestSimulateMouseUp(win, at);
}

static void ADropLandsOnTheHalfThePointerReleasedOver() {
    App* app = TestAppNew();
    component::Init(app);
    auto host = EntityNew<DragReorderTabs>(app);
    Window* win = TestWindowOpen(app, host, 480, 120);
    TestDraw(win);
    DragReorderTabs* self = host.Get(app);
    Bounds first = TabDragBounds(win, 0);
    Bounds third = TabDragBounds(win, 2);
    utassert(first.w > 0 && third.w > 0);
    Point origin = {first.x + first.w * 0.5f, first.y + first.h * 0.5f};
    Point after = {third.x + third.w * 0.5f + 10, third.y + third.h * 0.5f};
    Point before = {third.x + third.w * 0.5f - 10, third.y + third.h * 0.5f};
    DragTab(win, origin, after);
    DragTab(win, origin, before);
    utassert(self->n == 2);
    utassert(self->from[0] == 0 && self->to[0] == 2);
    utassert(self->from[1] == 0 && self->to[1] == 1);
    TestAppFree(app);
}

static void CollectDropLines(El* el, Rgba color, Vec<El*>* out) {
    if (!el) {
        return;
    }
    if (el->style.absolute && el->style.width == 2 &&
        RgbaEq(el->style.bg.color, color)) {
        VecAppend(*out, el);
    }
    for (El* child = el->first; child; child = child->next) {
        CollectDropLines(child, color, out);
    }
}

// a_drag_marks_the_side_a_drop_lands_on. The line that marks where a drop
// lands follows the pointer from one side of a tab to the other, and goes
// when the drag ends.
static void ADragMarksTheSideADropLandsOn() {
    App* app = TestAppNew();
    component::Init(app);
    auto host = EntityNew<DragReorderTabs>(app);
    host.Get(app)->slots = true;
    Window* win = TestWindowOpen(app, host, 480, 120);
    TestDraw(win);
    Bounds first = TabDragBounds(win, 0);
    Bounds third = TabDragBounds(win, 2);
    float y = third.y + third.h * 0.5f;
    Rgba color = ThemeNow(app).dragBorder;
    // The middle of each line that is drawn.
    auto lines = [&](float* middle) {
        El* root = EntityRender(app, win, win->frameArena, win->root);
        const RuntimeStyle& th = RuntimeStyleNow(app);
        LayoutEl(&win->paint, root, 0, 0, win->paint.viewW, win->paint.viewH,
                 th.fontSize, th.foreground);
        Vec<El*> found;
        CollectDropLines(root, color, &found);
        int n = len(found);
        if (n > 0) {
            *middle = found[0]->x + found[0]->w * 0.5f;
        }
        return n;
    };
    float middle = 0;
    utassert(lines(&middle) == 0);

    TestSimulateMouseDown(win, {first.x + first.w * 0.5f, y});
    const float at[] = {third.Right() - 10, third.x + 10};
    const float edge[] = {third.Right(), third.x};
    for (int i = 0; i < 2; i++) {
        TestSimulateMouseMove(win, {at[i], y}, true);
        TestSimulateMouseMove(win, {at[i], y}, true);
        utassert(lines(&middle) == 1);
        utassert(fabsf(middle - edge[i]) < 3);
    }
    TestSimulateMouseUp(win, {third.x, y});
    utassert(lines(&middle) == 0);
    TestAppFree(app);
}

struct TwoReorderBars {
    // The bar and the indexes of every reorder, bar 0 above bar 1.
    int calls[4][3] = {};
    int n = 0;

    static void OnReorder(TwoReorderBars* self, Ctx*, const TabReorderEvent* ev,
                          int64_t bar) {
        if (!ev || self->n >= 4) {
            return;
        }
        int* call = self->calls[self->n++];
        call[0] = (int)bar;
        call[1] = ev->from;
        call[2] = ev->to;
    }

    static El* Render(TwoReorderBars* self, Ctx* cx) {
        if (!self) {
            return nullptr;
        }
        El* root = Div(cx->a)->FlexCol();
        const Str names[] = {StrL("Upper"), StrL("Lower")};
        for (int bar = 0; bar < 2; bar++) {
            root->Child(
                TabBar::New(cx, names[bar])
                    ->W(360)
                    ->OnReorder(Listen(cx, &TwoReorderBars::OnReorder, bar))
                    ->Child(StrL("First"))
                    ->Child(StrL("Second"))
                    ->IntoEl());
        }
        return root;
    }
};

// a_tab_dropped_on_another_bar_reorders_nothing. The index a drag carries
// counts in the bar it started from, so a tab let go over another bar moves
// nothing in either.
static void ATabDroppedOnAnotherBarReordersNothing() {
    App* app = TestAppNew();
    component::Init(app);
    auto host = EntityNew<TwoReorderBars>(app);
    Window* win = TestWindowOpen(app, host, 480, 160);
    TestDraw(win);
    TwoReorderBars* self = host.Get(app);
    // The first and the second tab of each bar, a little past the middle.
    Point tabs[2][2] = {};
    int seen[2] = {};
    for (int i = 0; i < len(win->paint.hits); i++) {
        const HitRect& hit = win->paint.hits[i];
        int ix = hit.drag.ix;
        if (!hit.drag.IsValid() || ix < 0 || ix > 1 || seen[ix] > 1) {
            continue;
        }
        tabs[seen[ix]++][ix] = {hit.bounds.x + hit.bounds.w * 0.5f + 5,
                                hit.bounds.y + hit.bounds.h * 0.5f};
    }
    utassert(seen[0] == 2 && seen[1] == 2);
    if (tabs[0][0].y > tabs[1][0].y) {
        std::swap(tabs[0][0], tabs[1][0]);
        std::swap(tabs[0][1], tabs[1][1]);
    }
    utassert(tabs[0][0].y < tabs[1][0].y);
    DragTab(win, tabs[0][0], tabs[1][1]);
    utassert(self->n == 0);
    DragTab(win, tabs[0][0], tabs[0][1]);
    utassert(self->n == 1);
    utassert(self->calls[0][0] == 0 && self->calls[0][1] == 0 &&
             self->calls[0][2] == 1);
    TestAppFree(app);
}

static void AnRtlBarMirrorsTheDropHalves() {
    App* app = TestAppNew();
    component::Init(app);
    LayoutDirectionSetGlobal(app, LayoutDirection::Rtl);
    auto host = EntityNew<DragReorderTabs>(app);
    Window* win = TestWindowOpen(app, host, 480, 120);
    TestDraw(win);
    DragReorderTabs* self = host.Get(app);
    Bounds first = TabDragBounds(win, 0);
    Bounds third = TabDragBounds(win, 2);
    utassert(first.w > 0 && third.w > 0);
    Point origin = {first.x + first.w * 0.5f, first.y + first.h * 0.5f};
    Point before = {third.x + third.w * 0.5f + 10, third.y + third.h * 0.5f};
    Point after = {third.x + third.w * 0.5f - 10, third.y + third.h * 0.5f};
    DragTab(win, origin, before);
    DragTab(win, origin, after);
    utassert(self->n == 2);
    utassert(self->from[0] == 0 && self->to[0] == 1);
    utassert(self->from[1] == 0 && self->to[1] == 2);
    LayoutDirectionSetGlobal(app, LayoutDirection::Ltr);
    TestAppFree(app);
}

void TestTab() {
    TestSuite("tab");
    UnderlineIsTallerThanEveryOtherVariant();
    TheTabForegroundFollowsTheSelectedState();
    TabsReportPositionsAndListSize();
    OnReorderRecordsTheDropIndex();
    ADropLandsOnTheHalfThePointerReleasedOver();
    TheDragPreviewFitsItsLabel();
    ADragMarksTheSideADropLandsOn();
    ATabDroppedOnAnotherBarReordersNothing();
    AnRtlBarMirrorsTheDropHalves();
    TheInnerBoxIsShorterThanTheTab();
    UnderlinePadsFromTheBarInstead();
    OnlyTheStripsThatNeedGapsHaveThem();
    OnlySegmentedRoundsItsBar();
    TwoBarsHaveTwoOverflowMenus();
    SourceNamedTabAndTabBarKeepContentAndCallbackRules();
    TabBarRetainsStyleSpacingScrollAndUnboundedChildren();
    SegmentedShadowFitsInsideExpandedClips();
    TabBarEmptySpaceKeepsTheStripHeight();
    FlexTabsGrowForEveryVariant();
    IconOnlyTabsKeepTheirWidth();
    FolderTabPaintsItsShapeAndTheNextSeparator();
    AFolderFillIsAsWideAsItsTab();
    ASelectedFolderTabShowsItsWholeFocusRing();
    TabSpacingFollowsTheWindowRemSize();
    ClickingAClippedTabRevealsItAndPartOfTheNext();
    ARightToLeftRevealShowsAWideTabsStartEdge();
    ARightToLeftBarStartsAtTheFirstTab();
    ClickingTheLastTabRevealsTheEndOfTheBar();
    RevealAnimatesAndYieldsToManualScrolling();
    ABarShownLaterDrawsItsIndicatorOnTheNextFrame();
    AnIndicatorIsPaintedBehindTheTabs();
    AnRtlIndicatorStaysOnItsTabAsTheEndChanges();
    AnRtlIndicatorSlidesFromWhereItWas();
    AnIndicatorFollowsAChangeOfDirection();
    AnRtlIndicatorSharesThePixelsOfItsTab();
    ABarWithNoWidthAsksForNoFrames();
    OverflowMenuRunsTheTabCallbackWithoutABarCallback();
    OverflowMenuPrefersTheBarCallback();
    ATabKeepsTheRadiusItsCallerSets();
    OverflowMenuShowsOnlyWhenTabsDoNotFit();
    ARightToLeftOverflowMenuKeepsTheTabsInPlace();
    TabEntersOnTheSelectedTabAndLeavesInOnePress();
    TabSkipsAListThatIsNotATabStop();
    ArrowsSkipDisabledTabsAndWrapWithoutActivating();
    ActivatingATabKeepsItsFocusThroughTheSelectionUpdate();
    TabsRoveAlongTheirAxisAndRightToLeftDirection();
    PointerDownFocusesTheRovingTab();
    RightToLeftTabsMoveLeftToTheNextLogicalTab();
    ARightClickedTabOpensTheMenuBuiltForIt();
}
