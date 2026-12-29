/* Ported from crates/base/src/toolbar.rs and crates/component/src/toolbar.rs.
 *
 * Base's toolbar owns the toolbar role and roving focus among the
 * focusables its handle contains, wrapping at either end. Horizontal uses
 * Left and Right; vertical uses Up and Down. A group is a named
 * Group. Component's toolbar passes one density to every sized control,
 * whatever order the builder calls came in, caps it at Medium, and turns a
 * hosted Button into a compact ghost command. */

#include "Test.h"

namespace {

// toolbar.rs's harness: a toolbar of `count` 20px tab stops, here with one
// more tab stop on either side of it, which roving must never reach.
struct RoveView {
    FocusHandle before = {};
    FocusHandle items[3] = {};
    FocusHandle after = {};
    int count = 3;
    bool disabled = false;
    Axis axis = Axis::Horizontal;

    static El* Item(Arena* a, FocusHandle h) {
        return Div(a)->W(20)->H(20)->TrackFocus(h)->TabStop(true);
    }

    static El* Render(RoveView* self, Ctx* cx) {
        Arena* a = cx->a;
        Toolbar* bar = Toolbar::New(cx, StrL("toolbar"))
                           ->Disabled(self->disabled)
                           ->Axis(self->axis);
        for (int i = 0; i < self->count; i++) {
            bar->Child(Item(a, self->items[i]));
        }
        return Div(a)
            ->FlexRow()
            ->Child(Item(a, self->before))
            ->Child(bar->IntoEl())
            ->Child(Item(a, self->after));
    }
};

struct Rove {
    App* app = nullptr;
    Window* win = nullptr;
    Entity<RoveView> view = {};

    RoveView* View() const { return view.Get(app); }
    bool Focused(FocusHandle h) const { return FocusHandleIsFocused(win, h); }
};

Rove RoveOpen(int count, bool disabled = false, Axis axis = Axis::Horizontal) {
    Rove r;
    r.app = TestAppNew();
    r.view = EntityNew<RoveView>(r.app);
    RoveView* v = r.View();
    v->count = count;
    v->disabled = disabled;
    v->axis = axis;
    v->before = FocusHandleNew(r.app);
    v->after = FocusHandleNew(r.app);
    for (FocusHandle& h : v->items) {
        h = FocusHandleNew(r.app);
    }
    r.win = TestWindowOpen(r.app, r.view);
    TestFocus(r.win, v->items[0]);
    return r;
}

struct ClickView {
    FocusHandle outside = {};
    FocusHandle item = {};

    static El* Render(ClickView* self, Ctx* cx) {
        Toolbar* bar = Toolbar::New(cx, StrL("click-toolbar"));
        bar->root->FlexRow()->W(100)->H(20);
        // A click id is what makes the item a hit. FocusOnPress is how a
        // tracked handle here takes the press; GPUI does that for every
        // track_focus.
        bar->Child(Div(cx->a)
                       ->W(20)
                       ->H(20)
                       ->Click(1)
                       ->TrackFocus(self->item)
                       ->TabStop(true)
                       ->FocusOnPress(true));
        return Div(cx->a)
            ->Child(Div(cx->a)
                        ->W(20)
                        ->H(20)
                        ->TrackFocus(self->outside)
                        ->TabStop(true))
            ->Child(bar->IntoEl());
    }
};

// arrow_keys_wrap_inside_the_toolbar_among_many_page_stops.
constexpr int kBusyStops = 120;

struct BusyPage {
    FocusHandle before[kBusyStops] = {};
    FocusHandle items[3] = {};
    FocusHandle after[kBusyStops] = {};

    static El* Stop(Arena* a, FocusHandle h) {
        return Div(a)->W(1)->H(1)->TrackFocus(h)->TabStop(true);
    }

    static El* Render(BusyPage* self, Ctx* cx) {
        Arena* a = cx->a;
        Toolbar* bar = Toolbar::New(cx, StrL("busy-toolbar"));
        for (FocusHandle h : self->items) {
            bar->Child(Div(a)->W(20)->H(20)->TrackFocus(h)->TabStop(true));
        }
        El* col = Div(a)->FlexCol();
        for (FocusHandle h : self->before) {
            col->Child(Stop(a, h));
        }
        col->Child(bar->IntoEl());
        for (FocusHandle h : self->after) {
            col->Child(Stop(a, h));
        }
        return col;
    }
};

} // namespace

// toolbar.rs: clicking_blank_toolbar_space_keeps_focus_outside.
static void ClickingBlankToolbarSpaceKeepsFocusOutside() {
    App* app = TestAppNew();
    Entity<ClickView> view = EntityNew<ClickView>(app);
    ClickView* v = view.Get(app);
    v->outside = FocusHandleNew(app);
    v->item = FocusHandleNew(app);
    Window* win = TestWindowOpen(app, view);
    TestFocus(win, v->outside);
    TestDraw(win);
    // Blank space to the right of the 20px item, inside the 20px-tall bar.
    TestSimulateClick(win, {80, 30});
    utassert(FocusHandleIsFocused(win, v->outside));
    TestDraw(win);
    TestSimulateClick(win, {10, 30});
    utassert(FocusHandleIsFocused(win, v->item));
    TestAppFree(app);
}

// toolbar.rs: test_toolbar_builder, test_toolbar_defaults,
// test_toolbar_group_builder.
static void BaseToolbarBuilders() {
    App app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, nullptr, a, {}};
    Toolbar* bar = Toolbar::New(&cx, StrL("toolbar"));
    utassert(!bar->disabled && bar->axis == Axis::Horizontal &&
             bar->root->first == nullptr);
    utassert(Toolbar::New(&cx, StrL("vertical"))->Axis(Axis::Vertical)->axis ==
             Axis::Vertical);
    bar->Disabled(true)->Child(Div(a));
    utassert(bar->disabled && bar->root->first != nullptr);

    ToolbarGroup* group = ToolbarGroup::New(&cx, StrL("history-group"))
                              ->Label(StrL("History"))
                              ->Child(Div(a))
                              ->Child(Div(a));
    utassert(StrEq(group->label, StrL("History")));
    utassert(group->root->first && group->root->first->next &&
             !group->root->first->next->next);
    ArenaDelete(a);
    EntityDropAll(&app);
}

// arrow_keys_wrap_inside_the_toolbar_among_many_page_stops. More stops
// than the hundred hops the search used to give up after.
static void ArrowKeysWrapAmongManyPageStops() {
    App* app = TestAppNew();
    Entity<BusyPage> view = EntityNew<BusyPage>(app);
    BusyPage* page = view.Get(app);
    for (int i = 0; i < kBusyStops; i++) {
        page->before[i] = FocusHandleNew(app);
        page->after[i] = FocusHandleNew(app);
    }
    for (FocusHandle& h : page->items) {
        h = FocusHandleNew(app);
    }
    Window* win = TestWindowOpen(app, view);
    TestFocus(win, page->items[0]);
    TestDraw(win);
    TestSimulateKeystrokes(win, "right");
    utassert(FocusHandleIsFocused(win, page->items[1]));
    TestSimulateKeystrokes(win, "right");
    utassert(FocusHandleIsFocused(win, page->items[2]));
    TestSimulateKeystrokes(win, "right");
    utassert(FocusHandleIsFocused(win, page->items[0]));
    TestSimulateKeystrokes(win, "left");
    utassert(FocusHandleIsFocused(win, page->items[2]));
    TestAppFree(app);
}

// toolbar.rs: arrow_keys_rove_focus_across_items.
static void ArrowKeysRoveFocusAcrossItems() {
    Rove r = RoveOpen(3);
    RoveView* v = r.View();
    TestSimulateKeystrokes(r.win, "right");
    utassert(r.Focused(v->items[1]));
    TestSimulateKeystrokes(r.win, "right");
    utassert(r.Focused(v->items[2]));
    // Wrapping: past the last item, focus returns to the first, and never
    // reaches the tab stops on either side of the toolbar.
    TestSimulateKeystrokes(r.win, "right");
    utassert(r.Focused(v->items[0]));
    TestSimulateKeystrokes(r.win, "left");
    utassert(r.Focused(v->items[2]));
    // The toolbar itself is not a tab stop: Tab leaves through its items.
    TestSimulateKeystrokes(r.win, "tab");
    utassert(r.Focused(v->after));
    TestAppFree(r.app);
}

// toolbar.rs: arrow_keys_follow_global_rtl_direction.
static void ArrowKeysFollowRightToLeftDirection() {
    Rove r = RoveOpen(3);
    RoveView* v = r.View();
    LayoutDirectionSetGlobal(r.app, LayoutDirection::Rtl);
    TestSimulateKeystrokes(r.win, "left");
    utassert(r.Focused(v->items[1]));
    TestSimulateKeystrokes(r.win, "left");
    utassert(r.Focused(v->items[2]));
    TestSimulateKeystrokes(r.win, "right");
    utassert(r.Focused(v->items[1]));
    TestSimulateKeystrokes(r.win, "right right");
    utassert(r.Focused(v->items[2]));
    TestAppFree(r.app);
}

// toolbar.rs: a_vertical_toolbar_roves_with_up_and_down.
static void AVerticalToolbarRovesWithUpAndDown() {
    Rove r = RoveOpen(3, false, Axis::Vertical);
    RoveView* v = r.View();
    TestSimulateKeystrokes(r.win, "right");
    utassert(r.Focused(v->items[0]));
    TestSimulateKeystrokes(r.win, "down");
    utassert(r.Focused(v->items[1]));
    TestSimulateKeystrokes(r.win, "down down");
    utassert(r.Focused(v->items[0]));
    TestSimulateKeystrokes(r.win, "up");
    utassert(r.Focused(v->items[2]));
    TestAppFree(r.app);
}

// toolbar.rs: toolbar_with_a_single_item_keeps_focus_on_it.
static void AToolbarWithOneItemKeepsFocusOnIt() {
    Rove r = RoveOpen(1);
    RoveView* v = r.View();
    TestSimulateKeystrokes(r.win, "right");
    utassert(r.Focused(v->items[0]));
    TestSimulateKeystrokes(r.win, "left");
    utassert(r.Focused(v->items[0]));
    TestSimulateKeystrokes(r.win, "home end");
    utassert(r.Focused(v->items[0]));
    TestAppFree(r.app);
}

// toolbar.rs: disabled_toolbar_ignores_navigation_keys.
static void ADisabledToolbarIgnoresArrowKeys() {
    Rove r = RoveOpen(2, true);
    RoveView* v = r.View();
    TestSimulateKeystrokes(r.win, "right end");
    utassert(r.Focused(v->items[0]));
    TestAppFree(r.app);
}

namespace {

// home_and_end_focus_the_first_and_last_enabled_item. The items at both
// ends are not tab stops.
struct EdgeView {
    FocusHandle before = {};
    FocusHandle items[5] = {};
    FocusHandle after = {};
    Axis axis = Axis::Horizontal;

    static El* Item(Arena* a, FocusHandle h, bool tab) {
        return Div(a)->W(20)->H(20)->TrackFocus(h)->TabStop(tab);
    }

    static El* Render(EdgeView* self, Ctx* cx) {
        Arena* a = cx->a;
        Toolbar* bar = Toolbar::New(cx, StrL("toolbar"))->Axis(self->axis);
        for (int i = 0; i < 5; i++) {
            bar->Child(Item(a, self->items[i], i != 0 && i != 4));
        }
        return Div(a)
            ->FlexRow()
            ->Child(Item(a, self->before, true))
            ->Child(bar->IntoEl())
            ->Child(Item(a, self->after, true));
    }
};

struct InputToolbarView {
    FocusHandle first = {};
    FocusHandle last = {};
    InputState input;

    static El* Render(InputToolbarView* self, Ctx* cx) {
        Toolbar* bar = Toolbar::New(cx, StrL("input-toolbar"));
        bar->Child(
            Div(cx->a)->W(20)->H(20)->TrackFocus(self->first)->TabStop(true));
        bar->Child(Input::New(cx, &self->input));
        bar->Child(
            Div(cx->a)->W(20)->H(20)->TrackFocus(self->last)->TabStop(true));
        return bar->IntoEl();
    }
};

} // namespace

// toolbar.rs: home_and_end_focus_the_first_and_last_enabled_item.
static void HomeAndEndFocusTheFirstAndLastEnabledItem() {
    App* app = TestAppNew();
    Entity<EdgeView> view = EntityNew<EdgeView>(app);
    EdgeView* page = view.Get(app);
    page->before = FocusHandleNew(app);
    page->after = FocusHandleNew(app);
    for (FocusHandle& h : page->items) {
        h = FocusHandleNew(app);
    }
    Window* win = TestWindowOpen(app, view);
    for (Axis axis : {Axis::Horizontal, Axis::Vertical}) {
        page->axis = axis;
        NotifyEntity(app, view.id, win);
        TestFocus(win, page->items[2]);
        TestDraw(win);
        TestSimulateKeystrokes(win, "end");
        utassert(FocusHandleIsFocused(win, page->items[3]));
        TestSimulateKeystrokes(win, "end");
        utassert(FocusHandleIsFocused(win, page->items[3]));
        TestSimulateKeystrokes(win, "home");
        utassert(FocusHandleIsFocused(win, page->items[1]));
        TestSimulateKeystrokes(win, "home");
        utassert(FocusHandleIsFocused(win, page->items[1]));
        TestSimulateKeystrokes(win, "shift-end");
        utassert(FocusHandleIsFocused(win, page->items[1]));
    }
    TestAppFree(app);
}

// toolbar.rs: a_hosted_input_keeps_home_and_end.
static void AHostedInputKeepsHomeAndEnd() {
    App* app = TestAppNew();
    Entity<InputToolbarView> view = EntityNew<InputToolbarView>(app);
    InputToolbarView* page = view.Get(app);
    page->first = FocusHandleNew(app);
    page->last = FocusHandleNew(app);
    InputSetValue(&page->input, StrL("abc"));
    Window* win = TestWindowOpen(app, view);
    TestDraw(win);
    InputFocus(&page->input, app, win);
    TestDraw(win);
    const char* keys[] = {"end", "home", "end"};
    int carets[] = {3, 0, 3};
    for (int i = 0; i < 3; i++) {
        TestSimulateKeystrokes(win, keys[i]);
        utassert(FocusHandleIsFocused(win, page->input.focus));
        utassert(InputCursor(&page->input) == carets[i]);
    }
    TestAppFree(app);
}

// FocusHandle::contains: the toolbar's handle contains its items and not the
// stops beside it, which is what keeps the roving inside.
static void TheToolbarHandleContainsItsItems() {
    Rove r = RoveOpen(3);
    RoveView* v = r.View();
    FocusHandle bar = {};
    for (int i = 0; i < len(r.win->focusEls); i++) {
        if (!r.win->focusEls[i].tabStop) {
            bar.id = r.win->focusEls[i].id;
        }
    }
    utassert(bar.IsValid());
    utassert(FocusHandleContains(r.win, bar, v->items[0]));
    utassert(FocusHandleContains(r.win, bar, v->items[2]));
    utassert(!FocusHandleContains(r.win, bar, v->before));
    utassert(!FocusHandleContains(r.win, bar, v->after));
    utassert(!FocusHandleContains(r.win, v->items[0], bar));
    utassert(FocusHandleContainsFocused(r.win, bar));
    TestFocus(r.win, v->after);
    utassert(!FocusHandleContainsFocused(r.win, bar));
    TestAppFree(r.app);
}

namespace {

// A window for the builders that read keyed element state.
struct Fixture {
    App app;
    Window* win = nullptr;
    Arena* arena = nullptr;
    Ctx cx = {};

    Fixture() {
        win = new Window();
        win->app = &app;
        arena = ArenaNew();
        cx = {&app, win, arena, {}};
    }
    ~Fixture() {
        WindowKeyedFree(win);
        EntityDropAll(&app);
        delete win;
        ArenaDelete(arena);
    }
};

} // namespace

// toolbar.rs: group_exposes_group_role_and_accessible_name. The toolbar
// itself is a horizontal Toolbar.
static void RolesAndNames() {
    Fixture f;
    El* group = ToolbarGroup::New(&f.cx, StrL("history"))
                    ->Label(StrL("History"))
                    ->Child(Div(f.arena)->W(20)->H(20))
                    ->IntoEl();
    utassert(group->accessibility.role == AccessibilityRole::Group);
    utassert(StrEq(group->accessibility.label, StrL("History")));
    El* bar = Toolbar::New(&f.cx, StrL("toolbar"))->IntoEl();
    utassert(bar->accessibility.role == AccessibilityRole::Toolbar);
    utassert(bar->accessibility
                 .orientation == AccessibilityOrientation::Horizontal);
}

namespace {
UiSize gProbeSizes[4];
int gProbeCount = 0;

struct SizeProbe {
    Ctx* cx = nullptr;
    UiSize size = UiSize::Medium;
    SizeProbe* WithSize(UiSize value) {
        size = value;
        return this;
    }
    El* IntoEl() {
        if (gProbeCount < 4) gProbeSizes[gProbeCount++] = size;
        return Div(cx->a);
    }
};
} // namespace

// component toolbar.rs: test_toolbar_builder, test_toolbar_default,
// large_size_falls_back_to_medium,
// toolbar_prepares_buttons_as_compact_ghost_commands,
// toolbar_size_propagates_to_items_independent_of_builder_order and
// toolbar_group_propagates_its_size_to_items.
static void StyledToolbarSizesItsControls() {
    Fixture f;
    component::Init(&f.app);
    component::Toolbar* fresh = component::Toolbar::New(&f.cx, StrL("t"));
    utassert(fresh->size == UiSize::Small && !fresh->disabled &&
             len(fresh->items) == 0);
    component::Toolbar* built = component::Toolbar::New(&f.cx, StrL("t"))
                                    ->Content(TextEl(f.arena, StrL("New")))
                                    ->Content(TextEl(f.arena, StrL("Open")))
                                    ->Content(TextEl(f.arena, StrL("Settings")))
                                    ->WithSize(UiSize::Small);
    utassert(len(built->items) == 3 && built->size == UiSize::Small);
    utassert(component::Toolbar::New(&f.cx, StrL("t"))
                 ->WithSize(UiSize::Large)
                 ->size == UiSize::Medium);
    utassert(component::ToolbarGroup::New(&f.cx, StrL("g"))
                 ->WithSize(UiSize::Large)
                 ->size == UiSize::Medium);

    component::Button* button =
        component::PrepareForToolbar(component::Button::New(&f.cx, StrL("c")));
    utassert(button->variant == component::ButtonVariant::Ghost);
    utassert(button->compact);

    // The size is applied when the toolbar is built, after every child was
    // added, so it reaches them all whatever came first.
    SizeProbe probes[3];
    gProbeCount = 0;
    component::Toolbar* sized = component::Toolbar::New(&f.cx, StrL("sized"));
    for (SizeProbe& p : probes) {
        p.cx = &f.cx;
        sized->Child(&p);
    }
    sized->WithSize(UiSize::Small)->IntoEl();
    utassert(gProbeCount == 3);
    for (int i = 0; i < 3; i++) utassert(gProbeSizes[i] == UiSize::Small);

    SizeProbe groupProbe;
    groupProbe.cx = &f.cx;
    gProbeCount = 0;
    component::ToolbarGroup::New(&f.cx, StrL("group"))
        ->Child(&groupProbe)
        ->WithSize(UiSize::Small)
        ->IntoEl();
    utassert(gProbeCount == 1 && gProbeSizes[0] == UiSize::Small);
    AppGlobalClear(&f.app);
}

// toolbar.rs: the three sizes are minimums. A short bar stays at that
// height; content taller than it grows the bar.
static void ToolbarGrowsWithTallerContent() {
    Fixture f;
    component::Init(&f.app);
    El* xs = component::Toolbar::New(&f.cx, StrL("xs"))
                 ->WithSize(UiSize::XSmall)
                 ->IntoEl();
    utassert(xs->style.height == kAuto);
    utassertnear(xs->style.minH, 28.f);
    El* sm = component::Toolbar::New(&f.cx, StrL("sm"))->IntoEl();
    utassertnear(sm->style.minH, 32.f);
    El* md = component::Toolbar::New(&f.cx, StrL("md"))
                 ->WithSize(UiSize::Medium)
                 ->IntoEl();
    utassertnear(md->style.minH, 48.f);

    El* shortHost = Div(f.arena)->Child(xs);
    LayoutEl(nullptr, shortHost, 0, 0, 400, 200, 16, Rgba{});
    utassertnear(xs->h, 28.f);

    El* tall = component::Toolbar::New(&f.cx, StrL("tall"))
                   ->WithSize(UiSize::XSmall)
                   ->Content(Div(f.arena)->H(80))
                   ->IntoEl();
    El* tallHost = Div(f.arena)->Child(tall);
    LayoutEl(nullptr, tallHost, 0, 0, 400, 200, 16, Rgba{});
    utassert(tall->h > 28.f);
    AppGlobalClear(&f.app);
}

void TestToolbar() {
    ToolbarGrowsWithTallerContent();
    TestSuite("toolbar");
    BaseToolbarBuilders();
    ArrowKeysRoveFocusAcrossItems();
    ArrowKeysFollowRightToLeftDirection();
    AVerticalToolbarRovesWithUpAndDown();
    ArrowKeysWrapAmongManyPageStops();
    AToolbarWithOneItemKeepsFocusOnIt();
    HomeAndEndFocusTheFirstAndLastEnabledItem();
    AHostedInputKeepsHomeAndEnd();
    TheToolbarHandleContainsItsItems();
    ADisabledToolbarIgnoresArrowKeys();
    ClickingBlankToolbarSpaceKeepsFocusOutside();
    RolesAndNames();
    StyledToolbarSizesItsControls();
}
