/* Ported from crates/ui/src/title_bar.rs, mod tests.
 *
 * `default_title_bar_background` mixes the two colours' channels by hand
 * rather than through `Colorize::mix`, so what it asks for is RgbaMix — the
 * plain channel blend, not the HSL arc RgbaMixHsl walks (ColorTests has that
 * one). This is the assertion upstream makes about it. */

#include "Test.h"

static void DefaultTitleBarBackground() {
    // Black title bar over a white background, 55% of the way to the title
    // bar, is the 0.45 grey Rust asserts: 0.45 * 255 = 114.75.
    Rgba mixed = RgbaMix(Rgb(0, 0, 0), Rgb(255, 255, 255), 0.55f);
    utassert(mixed.r == 115);
    utassert(mixed.g == 115);
    utassert(mixed.b == 115);
    utassert(mixed.a == 255);

    // The ends of the blend are the inputs themselves.
    Rgba all = RgbaMix(Rgb(0x0a, 0x0a, 0x0a), Rgb(0xfa, 0xfa, 0xfa), 1.f);
    utassert(all.r == 0x0a && all.g == 0x0a && all.b == 0x0a);
    Rgba none = RgbaMix(Rgb(0x0a, 0x0a, 0x0a), Rgb(0xfa, 0xfa, 0xfa), 0.f);
    utassert(none.r == 0xfa && none.g == 0xfa && none.b == 0xfa);
}

struct TitleBarClickView {
    int clicks = 0;

    static void OnOpen(TitleBarClickView* self, Ctx*, const ClickEvent*) {
        self->clicks++;
    }

    static El* Render(TitleBarClickView*, Ctx* cx) {
        return component::TitleBar::New(cx)
            ->Child(Div(cx->a)->W(200)->Child(TextEl(cx->a, StrL("App"))
                                                  ->Selectable()))
            ->Child(component::Button::New(cx, StrL("open"))
                        ->Label(StrL("Open"))
                        ->OnClick(Listen(cx, &TitleBarClickView::OnOpen))
                        ->IntoEl())
            ->IntoEl();
    }
};

// title_bar.rs a_press_on_a_control_keeps_its_click and
// a_press_on_the_bar_itself_still_moves_the_window. C++ native backends use
// WindowChromeHit to decide which presses start a window move.
static void TitleBarSeparatesControlClicksFromWindowMoves() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<TitleBarClickView>(app);
    Window* win = TestWindowOpen(app, view, 600, 200, 1);
    Bounds button = {};
    for (const AccessibilityNode& node : win->accessibility) {
        if (node.info.role == AccessibilityRole::Button &&
            StrEq(node.info.label, StrL("Open"))) {
            button = node.bounds;
            break;
        }
    }
    utassert(button.w > 1);
    Point at = {button.CenterX(), button.CenterY()};
    Point drift = {at.x + 1, at.y};
    utassert(WindowChromeHit(win, 150, at.y) == ClickWinCaption);
    utassert(WindowChromeHit(win, at.x, at.y) == 0);
    utassert(WindowChromeHit(win, drift.x, drift.y) == 0);
    TestSimulateMouseDown(win, at);
    TestSimulateMouseMove(win, drift, true);
    TestSimulateMouseUp(win, drift);
    utassert(view.Get(app)->clicks == 1);
    // title_bar.rs a_press_on_the_bar_does_not_start_a_text_selection.
    Bounds title = {};
    for (const TextHit& hit : win->paint.texts) {
        if (StrEq(hit.text, StrL("App"))) title = hit.bounds;
    }
    utassert(title.w > 0);
    Point titleCenter = {title.CenterX(), title.CenterY()};
    utassert(WindowChromeHit(win, titleCenter.x, titleCenter.y) ==
             ClickWinCaption);
    TestSimulateMouseDown(win, titleCenter);
    utassert(!win->sel || !win->sel->gesture.selecting);
    TestSimulateMouseUp(win, titleCenter);
    TestAppFree(app);
}

// title_bar.rs linux_window_controls_follow_layout_order_and_capabilities.
static void DesktopButtonLayoutKeepsBothSidesAndOrder() {
    WindowButtonLayout layout;
    utassert(WindowButtonLayoutParse(
        StrL("close, menu,minimize:maximize,close"), &layout));
    utassert(layout.physicalSides);
    utassert(layout.left[0] == WindowButton::Close);
    utassert(layout.left[1] == WindowButton::Minimize);
    utassert(layout.left[2] == WindowButton::Unset);
    utassert(layout.right[0] == WindowButton::Maximize);
    utassert(layout.right[1] == WindowButton::Close);
    utassert(layout.right[2] == WindowButton::Unset);
    WindowButtonSupport support = {true, false};
    for (WindowButton button : layout.left)
        utassert(support.Has(button) == (button != WindowButton::Unset));
    utassert(!support.Has(layout.right[0]));
    utassert(support.Has(layout.right[1]));
    utassert(!WindowButtonLayoutParse(StrL("invalid"), &layout));
    utassert(WindowButtonLayoutParse(StrL(":close"), &layout));
    utassert(layout.left[0] == WindowButton::Unset &&
             layout.right[0] == WindowButton::Close);
}

struct TitleBarGeometryView {
    bool windowControls = true;
    float startPadding = -1;
    bool usePaddingRefinement = false;
    bool hasStartControls = false;
    bool hasEndControls = false;
    Bounds content = {};
    Bounds band = {};

    static El* Render(TitleBarGeometryView* self, Ctx* cx) {
        auto* title = component::TitleBar::New(cx);
        title->WindowControls(self->windowControls);
        if (self->startPadding >= 0) {
            if (self->usePaddingRefinement) {
                Style style = {};
                style.pad =
                    Edges::New(self->startPadding, self->startPadding, 0, 0);
                title->bar->Refine(style, StyleFieldPad);
            } else {
                title->bar->PadS(self->startPadding, cx->app);
            }
        }
        title->content->BoundsOut(&self->band);
        title->Child(Div(cx->a)->W(100)->H(20)->BoundsOut(&self->content));
        El* bar = title->IntoEl();
        self->hasStartControls = false;
        self->hasEndControls = false;
        for (const El* child = bar->first; child; child = child->next) {
            self->hasStartControls |=
                StrEq(child->id, StrL("window-controls-start"));
            self->hasEndControls |= StrEq(child->id, StrL("window-controls"));
        }
        return bar;
    }
};

// title_bar.rs window_controls_are_named_buttons.
static bool NamedButton(const Window* win, Str name) {
    for (const AccessibilityNode& node : win->accessibility) {
        if (node.info.role == AccessibilityRole::Button &&
            StrEq(node.info.label, name)) {
            return true;
        }
    }
    return false;
}

static void WindowControlsAreNamedButtons() {
    if (!base::PlatShowsWindowControls()) {
        return;
    }
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<TitleBarGeometryView>(app);
    Window* win = TestWindowOpen(app, view, 520, 200);
    win->opts.clientTitleBar = true;
    TestDraw(win);
    // A headless Linux window stays server-decorated, so the bar adds no
    // controls of its own. WindowBorderTests pins that.
    if (!WindowClientDecorated(win)) {
        TestAppFree(app);
        return;
    }
    utassert(NamedButton(win, StrL("Minimize")));
    utassert(NamedButton(win, StrL("Maximize")));
    utassert(!NamedButton(win, StrL("Restore")));
    utassert(NamedButton(win, StrL("Close")));
    win->maximized = true;
    TestDraw(win);
    utassert(NamedButton(win, StrL("Restore")));
    utassert(!NamedButton(win, StrL("Maximize")));
    utassert(NamedButton(win, StrL("Close")));
    TestAppFree(app);
}

// title_bar.rs::tests::test_title_bar_builder.
static void TheTitleBarBuilderDefaultsToWindowControls() {
    App app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, nullptr, arena};
    auto* title = component::TitleBar::New(&cx);
    utassert(title->windowControls);
    utassert(title->WindowControls(false) == title && !title->windowControls);
    ArenaDelete(arena);
}

// title_bar.rs::tests::window_controls_can_be_turned_off.
static void WindowControlsCanBeTurnedOff() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<TitleBarGeometryView>(app);
    auto* self = view.Get(app);
    Window* win = TestWindowOpen(app, view, 520, 200);
    win->opts.clientTitleBar = true;
    TestDraw(win);
    utassert(self->hasEndControls == base::PlatShowsWindowControls());
    utassert(self->hasStartControls == WindowGetButtonLayout().physicalSides);
    if (base::PlatIsWindows()) {
        utassert(WindowChromeHit(win, 500, 16) == ClickWinClose);
    }

    self->windowControls = false;
    TestDraw(win);
    utassert(!self->hasStartControls && !self->hasEndControls);
    utassert(WindowChromeHit(win, 500, 16) == ClickWinCaption);

    // Client controls are still subject to the backend's decoration policy.
    win->opts.clientTitleBar = false;
    self->windowControls = true;
    TestDraw(win);
    utassert(WindowChromeHit(win, 500, 16) == ClickWinCaption);
    TestAppFree(app);
}

// title_bar.rs::tests::fullscreen_adds_an_inset_to_the_default_padding and
// a_set_padding_covers_the_fullscreen_inset.
static void TitleBarFullscreenInsetAndExplicitPadding() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<TitleBarGeometryView>(app);
    auto* self = view.Get(app);
    Window* win = TestWindowOpen(app, view, 520, 200);
    WindowSetRemSize(win, 20);
    const float inset = WindowRemSize(win) * 0.75f;
    TestDraw(win);
    utassertnear(self->content.x, component::TitleBarLeftPad());
    win->fullScreen = true;
    TestDraw(win);
    utassertnear(self->content.x, component::TitleBarLeftPad() + inset);
    bool physicalSides = WindowGetButtonLayout().physicalSides;
    utassertnear(self->band.x,
                 component::TitleBarLeftPad() + (physicalSides ? 0 : inset));

    self->windowControls = false;
    self->startPadding = 8;
    for (bool refine : {false, true}) {
        self->usePaddingRefinement = refine;
        for (bool fullscreen : {false, true}) {
            win->fullScreen = fullscreen;
            TestDraw(win);
            utassertnear(self->content.x,
                         8 + (physicalSides && fullscreen ? inset : 0));
        }
    }

    if (PlatSecondaryIsCommand()) {
        LayoutDirectionSetGlobal(app, LayoutDirection::Rtl);
        self->startPadding = -1;
        win->fullScreen = false;
        TestDraw(win);
        utassertnear(self->band.x, component::TitleBarLeftPad());
        utassertnear(self->content.Right(), 520);
        win->fullScreen = true;
        TestDraw(win);
        utassertnear(self->band.x, component::TitleBarLeftPad());
        utassertnear(self->content.Right(), 520 - inset);
        self->startPadding = 8;
        self->usePaddingRefinement = false;
        TestDraw(win);
        utassertnear(self->band.x, component::TitleBarLeftPad());
        utassertnear(self->content.Right(), 512);
    }
    TestAppFree(app);
}

// title_bar.rs wide_content_stays_inside_the_window.
struct WideBarView {
    Bounds end = {};

    static El* Render(WideBarView* self, Ctx* cx) {
        Arena* a = cx->a;
        El* tabs = Div(a)->Flex1()->MinW(0)->Child(
            Div(a)->W(5000)->Child(TextEl(a, StrL("Tabs"))));
        El* end = Div(a)->W(10)->H(10)->Shrink0()->BoundsOut(&self->end);
        return component::TitleBar::New(cx)
            ->Child(HFlex(a)->W(kFill)->MinW(0)->Child(tabs)->Child(end))
            ->IntoEl();
    }
};

static void WideContentStaysInsideTheWindow() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<WideBarView>(app);
    Window* win = TestWindowOpen(app, view, 520, 200);
    win->opts.clientTitleBar = true;
    TestDraw(win);
    Bounds end = view.Get(app)->end;
    utassert(end.w > 0 && end.Right() <= 520);
    TestAppFree(app);
}

// title_bar.rs fullscreen_adds_the_inset_after_the_start_controls_in_rtl.
static void FullscreenAddsTheInsetAfterTheStartControlsInRtl() {
    if (!WindowGetButtonLayout().physicalSides) return;
    App* app = TestAppNew();
    component::Init(app);
    LayoutDirectionSetGlobal(app, LayoutDirection::Rtl);
    auto entity = EntityNew<TitleBarGeometryView>(app);
    auto* view = entity.Get(app);
    Window* win = TestWindowOpen(app, entity, 520, 200);
    WindowSetRemSize(win, 20);
    TestDraw(win);
    float oldStart = view->content.x;
    utassertnear(oldStart, view->band.x);
    win->fullScreen = true;
    TestDraw(win);
    float inset = WindowRemSize(win) * 0.75f;
    utassertnear(view->content.x, oldStart + inset);
    TestAppFree(app);
}

static El* FindIcon(El* e) {
    if (!e) return nullptr;
    if (e->kind == ElKind::Icon) return e;
    for (El* child = e->first; child; child = child->next) {
        if (El* found = FindIcon(child)) return found;
    }
    return nullptr;
}

struct TitleBarColorView {
    bool tint = false;
    El* icon = nullptr;

    static El* Render(TitleBarColorView* self, Ctx* cx) {
        El* bar = component::TitleBar::New(cx)->IntoEl();
        if (self->tint) bar->Fg(Rgb(0, 0, 255));
        self->icon = FindIcon(bar);
        // An ancestor color must not win: the bar names its own foreground,
        // and the controls inherit that rather than this red.
        return Div(cx->a)->Fg(Rgb(255, 0, 0))->Child(bar);
    }
};

// title_bar.rs: a text color on the bar reaches the window-control icons.
static void WindowControlsFollowTheBarTextColor() {
    if (!base::PlatShowsWindowControls()) return;
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<TitleBarColorView>(app);
    auto* self = view.Get(app);
    Window* win = TestWindowOpen(app, view, 520, 200);
    win->opts.clientTitleBar = true;
    TestDraw(win);
    // A headless Linux window stays server-decorated, so there is no
    // window-control icon to color. WindowBorderTests pins that.
    if (!WindowClientDecorated(win)) {
        TestAppFree(app);
        return;
    }
    El* icon = self->icon;
    utassert(icon);
    if (icon) {
        utassert(icon->style.color.r == ThemeNow(app).foreground.r &&
                 icon->style.color.g == ThemeNow(app).foreground.g &&
                 icon->style.color.b == ThemeNow(app).foreground.b);
    }
    self->tint = true;
    TestDraw(win);
    icon = self->icon;
    utassert(icon);
    if (icon) {
        utassert(icon->style.color.r == 0 && icon->style.color.g == 0 &&
                 icon->style.color.b == 255);
    }
    TestAppFree(app);
}

void TestTitleBar() {
    DesktopButtonLayoutKeepsBothSidesAndOrder();
    TestSuite("title_bar");
    DefaultTitleBarBackground();
    TitleBarSeparatesControlClicksFromWindowMoves();
    TheTitleBarBuilderDefaultsToWindowControls();
    WindowControlsCanBeTurnedOff();
    WindowControlsFollowTheBarTextColor();
    WindowControlsAreNamedButtons();
    TitleBarFullscreenInsetAndExplicitPadding();
    WideContentStaysInsideTheWindow();
    FullscreenAddsTheInsetAfterTheStartControlsInRtl();
}
