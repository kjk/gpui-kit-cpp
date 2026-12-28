#include "ui/i18n.h"
#include "base/layout_direction.h"
#include "ui/dock.h"
#include "ui/resizable.h"
#include "ui/menu.h"
#include "ui/styled.h"
#include "ui/tab.h"

namespace gpui {

namespace component {

PanelHandle PanelHandle::New(const PanelView& panel) {
    PanelHandle handle;
    handle.view = panel;
    return handle;
}

PanelHandle PanelHandle::FromView(const PanelView& panel) {
    return New(panel);
}

const PanelView* PanelHandle::Of(const PanelView* panel) {
    // Rust needs an Any downcast here because Base erased a sub-trait object.
    // DockPanelDef is the concrete function table in this port, so every
    // panel reaching this seam is already recoverable.
    return panel;
}

const PanelView* PanelHandle::Get() const {
    return &view;
}

PanelView PanelHandle::IntoPanelView() const {
    return view;
}

PanelHandle panel_handle(const PanelView& panel) {
    return PanelHandle::New(panel);
}

DockSkin DockSkin::New(Entity<DockState> state) {
    DockSkin skin;
    skin.state = state;
    return skin;
}

PanelStyle DockSkin::GetPanelStyle(App* app) const {
    DockState* value = state.Get(app);
    return value ? value->panelStyle : PanelStyle::Auto;
}

void DockSkin::SetPanelStyle(App* app, Window* win, PanelStyle style) {
    if (DockState* value = state.Get(app)) {
        value->panelStyle = style;
        NotifyEntity(app, state.id, win);
    }
}

bool DockSkin::IsToggleButtonVisible(App* app) const {
    DockState* value = state.Get(app);
    return value ? value->toggleButtonVisible : true;
}

void DockSkin::SetToggleButtonVisible(App* app, Window* win, bool visible) {
    if (DockState* value = state.Get(app)) {
        value->toggleButtonVisible = visible;
        NotifyEntity(app, state.id, win);
    }
}

bool DockSkin::IsCloseButtonVisible(App* app) const {
    DockState* value = state.Get(app);
    return value ? value->closeButtonVisible : false;
}

void DockSkin::SetCloseButtonVisible(App* app, Window* win, bool visible) {
    if (DockState* value = state.Get(app)) {
        value->closeButtonVisible = visible;
        NotifyEntity(app, state.id, win);
    }
}

bool DockSkin::IsCollapsedTabBarVisible(App* app) const {
    DockState* value = state.Get(app);
    return value ? value->collapsedTabBarVisible : true;
}

void DockSkin::SetCollapsedTabBarVisible(App* app, Window* win, bool visible) {
    if (DockState* value = state.Get(app)) {
        value->collapsedTabBarVisible = visible;
        NotifyEntity(app, state.id, win);
    }
}

bool DockSkin::IsSplitDividerLineVisible(App* app) const {
    DockState* value = state.Get(app);
    return value ? value->splitDividerLineVisible : true;
}

void DockSkin::SetSplitDividerLineVisible(App* app, Window* win, bool visible) {
    if (DockState* value = state.Get(app)) {
        value->splitDividerLineVisible = visible;
        NotifyEntity(app, state.id, win);
    }
}

TabVariant DockSkin::GetTabVariant(App* app) const {
    DockState* value = state.Get(app);
    return value ? (TabVariant)value->tabVariant : TabVariant::Tab;
}

void DockSkin::SetTabVariant(App* app, Window* win, TabVariant variant) {
    if (DockState* value = state.Get(app)) {
        value->tabVariant = (uint8_t)variant;
        NotifyEntity(app, state.id, win);
    }
}

El* DockInvalidPanelRender(Ctx* cx, void* data) {
    (void)data;
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    // py_6, centred, muted. The type name is logged, not shown.
    return Div(a)
        ->SizeFull()
        ->PadY(Rems(cx, 1.5f))
        ->FlexCol()
        ->ItemsCenter()
        ->JustifyCenter()
        ->Child(TextEl(a, Tr("Dock.Unavailable Panel"))->Fg(th.mutedFg));
}

DockArea* DockArea::New(Ctx* cx, Str id, Entity<DockState> state) {
    Arena* a = cx->a;
    DockArea* d = ArenaNew<DockArea>(a);
    d->a = a;
    d->cx = cx;
    d->id = id;
    d->state = state;
    return d;
}

DockArea* DockArea::WithSkin(const DockSkin* value) {
    skin = value;
    return this;
}

// ---------------------------------------------------------------------------
// The theme's skin.
//
// Everything below is one implementation of base's `DockRenderer` — the
// `crates/ui` half of upstream's split, where `crates/base` owns the tree,
// the drag, the drop and the resize and has no opinion at all about how any
// of it looks. The base showcase is the other implementation.

static El* PanelTitle(Ctx* cx, const PanelView* panel, Rgba fallback) {
    if (!panel) {
        return TextEl(cx->a, StrL(""))->Fg(fallback);
    }
    if (panel->titleEl) {
        if (El* title = panel->titleEl(cx, panel->data)) {
            return title;
        }
    }
    Str title = panel->title.s ? panel->title : panel->name;
    return TextEl(cx->a, title)->Fg(fallback);
}

static bool PanelTitleStyle(Ctx* cx, const PanelView* panel, TitleStyle* out) {
    if (!panel || !panel->titleStyle || !out) {
        return false;
    }
    return panel
        ->titleStyle(cx, panel->data, &out->background, &out->foreground);
}

DragPanelPreview* DragPanelPreview::New(Ctx* cx, const PanelView* panel) {
    DragPanelPreview* preview = ArenaNew<DragPanelPreview>(cx->a);
    preview->cx = cx;
    preview->panel = panel;
    return preview;
}

El* DragPanelPreview::IntoEl() {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    return Div(a)
        ->Id(StrL("dock-drag-preview"))
        // The runtime has no grab cursor yet; Arrow is the portable fallback.
        ->Cursor(CursorKind::Arrow)
        // The preview is as wide as its title, up to 16 rem. GPUI draws it
        // outside Root, which sets the font of everything else in the window.
        ->MaxW(Rems(cx, kDragPreviewMaxWidthRem))
        ->Truncate()
        ->PadY(Rems(cx, 0.25f))
        ->PadX(Rems(cx, 0.75f))
        ->FontFamily(th.fontFamily)
        ->Font(14)
        ->Radius(th.radius)
        ->Border(1, th.border)
        ->Bg(th.tokens.tabActiveBg)
        ->Fg(th.tabFg)
        ->Opacity(0.75f)
        ->Child(PanelTitle(cx, panel, th.tabFg)->Font(14)->LineHeight(1.f));
}

// The three toggle buttons Rust hangs off the tab panel it picked for each
// edge (DockArea::toggle_button_panels): an xsmall ghost Button with the
// edge's icon and a Collapse / Expand tooltip.
static El* ToggleButton(const DockTabGroup* g, DockPlacement p, IconName icon,
                        bool open) {
    Ctx* cx = g->cx;
    Arena* a = cx->a;
    return DockBindToggle(
        g, p,
        component::Button::New(cx, StrDup(a, fmt("toggle-dock-%d", (int)p)))
            ->Icon(icon)
            ->WithSize(UiSize::XSmall)
            ->Ghost()
            ->TabStop(false)
            ->Tooltip(open ? Tr("Dock.Collapse") : Tr("Dock.Expand"))
            ->IntoEl());
}

// The leading pair — left and bottom — or the trailing one, right.
static El* RenderToggles(const DockTabGroup* g, bool trailing) {
    Arena* a = g->cx->a;
    DockState* s = g->state.Get(g->cx);
    El* row = Div(a)
                  ->FlexRowDir(g->cx->app)
                  ->ItemsCenter()
                  ->Shrink0()
                  ->Gap(Rems(g->cx, 0.25f));
    if (trailing) {
        if (DockGroupHasToggle(g, DockPlacement::Right)) {
            row->Child(
                ToggleButton(g, DockPlacement::Right,
                             LayoutIsRtl(g->cx->app)
                                 ? (s->right.open ? IconName::PanelLeft
                                                  : IconName::PanelLeftOpen)
                                 : (s->right.open ? IconName::PanelRight
                                                  : IconName::PanelRightOpen),
                             s->right.open));
        }
        return row;
    }
    if (DockGroupHasToggle(g, DockPlacement::Left)) {
        row->Child(ToggleButton(g, DockPlacement::Left,
                                LayoutIsRtl(g->cx->app)
                                    ? (s->left.open ? IconName::PanelRight
                                                    : IconName::PanelRightOpen)
                                    : (s->left.open ? IconName::PanelLeft
                                                    : IconName::PanelLeftOpen),
                                s->left.open));
    }
    if (DockGroupHasToggle(g, DockPlacement::Bottom)) {
        row->Child(ToggleButton(
            g, DockPlacement::Bottom,
            s->bottom.open ? IconName::PanelBottom : IconName::PanelBottomOpen,
            s->bottom.open));
    }
    return row;
}

static bool HasLeadingToggles(const DockTabGroup* g) {
    return DockGroupHasToggle(g, DockPlacement::Left) ||
           DockGroupHasToggle(g, DockPlacement::Bottom);
}

static uint32_t DockToggleZoomAction() {
    return ActionOf(StrL("dock::ToggleZoom"));
}

static uint32_t DockClosePanelAction() {
    return ActionOf(StrL("dock::ClosePanel"));
}

// The action path belongs to the group, independent of the title controls.
static void OnDockPanelAction(DockState* state, Ctx* cx, const ActionEvent* ev,
                              int64_t nodeArg) {
    int node = (int)nodeArg;
    int ix = DockActiveIx(state, node);
    if (ix < 0) return;
    if (ev->action == DockToggleZoomAction()) {
        DockToggleZoom(state, cx, state->nodes[node].panel[ix]);
    } else {
        DockTabGroup group = {cx, Entity<DockState>{cx->self}, {}, node};
        if (DockGroupIsPanelClosable(&group, ix)) {
            DockClosePanel(state, cx, node, ix);
        }
    }
}

// TabPanel::render_toolbar: the panel's zoom button — only where its
// PanelControl says the toolbar is one of the places it shows — and the menu
// beside it. A collapsed group draws neither.
static El* RenderTools(const DockTabGroup* g) {
    Ctx* cx = g->cx;
    Arena* a = cx->a;
    DockState* s = g->state.Get(cx);
    El* row = Div(a)->FlexRowDir(cx->app)->ItemsCenter()->Shrink0()->Gap(
        Rems(cx, 0.25f));
    int activeIx = DockGroupActiveIx(g);
    if (g->collapsed || activeIx < 0) {
        return nullptr;
    }
    int panelIx = s->nodes[g->node].panel[activeIx];
    const DockPanelDef& def = s->panels[panelIx];
    bool zoomed = s->zoomPanel == panelIx;
    // Panel::toolbar_buttons precede the skin's own controls.
    if (def.toolbarButtons) {
        if (El* buttons = def.toolbarButtons(cx, def.data)) {
            row->Child(buttons);
        }
    }
    // `zoomable_toolbar_visible`: a zoomed panel always shows the way back
    // out, and Zoom In is on the bar only for Toolbar and Both.
    if (zoomed || (def.canZoom && DockPanelControlToolbar(def.zoomable))) {
        // An xsmall ghost Button, selected while zoomed, with the way it
        // goes as its tooltip.
        row->Child(DockBindZoom(
            g, panelIx,
            component::Button::New(cx,
                                   zoomed ? StrL("zoom-out") : StrL("zoom-in"))
                ->Icon(zoomed ? IconName::Minimize : IconName::Maximize)
                ->WithSize(UiSize::XSmall)
                ->Ghost()
                ->TabStop(false)
                ->Selected(zoomed)
                ->Tooltip(zoomed ? Tr("Dock.Zoom Out") : Tr("Dock.Zoom In"))
                ->IntoEl()));
    }
    bool menuZoom = def.canZoom && DockPanelControlMenu(def.zoomable);
    bool closable = DockGroupIsPanelClosable(g, activeIx);
    Str menuId = StrDup(a, fmt("menu-%d", g->node));
    Entity<PopupMenuState> state = PopupMenuStateFor(cx, menuId);
    PopupMenuState* stored = state.Get(cx);
    bool hasMenu = menuZoom || closable;
    bool open = stored && stored->open;
    PopupMenu* menu = nullptr;
    if (def.dropdownMenu && (open || !hasMenu)) {
        // A closed menu with no built-in choices only needs a data probe.
        // An open menu builds its panel entries against the live popup.
        menu = component::PopupMenu::New(
            cx, menuId, open ? state : Entity<PopupMenuState>{});
        def.dropdownMenu(cx, def.data, menu);
        hasMenu = hasMenu || menu->HasEnabledItems();
    }
    if (!hasMenu) {
        if (open) {
            Ctx menuCx = *cx;
            menuCx.self = state.id;
            PopupMenuDismiss(stored, &menuCx);
        }
        return row->first ? row : nullptr;
    }
    if (!menu) {
        menu = component::PopupMenu::New(cx, menuId, state);
    } else {
        menu->state = state;
    }
    if (menuZoom) {
        menu->Separator()
            ->MenuWithAction(zoomed ? Tr("Dock.Zoom Out") : Tr("Dock.Zoom In"),
                             DockToggleZoomAction());
    }
    if (closable) {
        menu->Separator()
            ->MenuWithAction(Tr("Dock.Close"), DockClosePanelAction());
    }
    row->Child(component::DropdownMenu::New(cx, menuId)
                   ->Trigger(component::Button::New(cx, menuId)
                                 ->Icon(IconName::Ellipsis)
                                 ->Ghost()
                                 ->Compact()
                                 ->WithSize(UiSize::XSmall)
                                 ->TabStop(false)
                                 ->IntoEl())
                   ->Menu(menu)
                   ->AnchorRight()
                   ->IntoEl());
    return row;
}

// The single-panel branch of render_title_bar: with PanelStyle::Auto — the
// default — a group showing one panel is a plain 30-DIP title row with no tab
// chrome at all, and the title itself is what a drag picks up.
static El* RenderTitleRow(const DockTabGroup* g) {
    Ctx* cx = g->cx;
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    int activeIx = DockGroupActiveIx(g);
    const DockPanelDef* def = DockGroupPanel(g, activeIx);
    if (!def) {
        return Div(a);
    }
    bool leading = HasLeadingToggles(g);
    bool trailing = DockGroupHasToggle(g, DockPlacement::Right);
    TitleStyle titleStyle;
    bool hasTitleStyle = PanelTitleStyle(cx, def, &titleStyle);
    El* row = Div(a)
                  ->FlexRowDir(cx->app)
                  ->ItemsCenter()
                  ->JustifyBetween()
                  ->W(kFill)
                  ->H(30)
                  ->PadY(Rems(cx, 0.5f))
                  ->PadS(Rems(cx, leading ? 0.5f : 0.75f), cx->app)
                  ->PadE(Rems(cx, 0.5f), cx->app);
    if (hasTitleStyle) {
        row->Bg(titleStyle.background)->Fg(titleStyle.foreground);
    }
    if (leading) {
        row->Child(RenderToggles(g, false));
    }
    // No line height of its own: `rems(1.0)` is exactly the 16px font size, so
    // the line box has no room for a descender and an `Agent` or a `Properties`
    // loses the tail of its letters wherever the wrapper clips. The row's own
    // 30px and its centring are what place the title.
    Rgba titleColor = hasTitleStyle ? titleStyle.foreground : th.foreground;
    El* title =
        Div(a)
            ->Flex1()
            ->MinW(Rems(cx, 4.f))
            ->ClipX()
            ->Fg(titleColor)
            ->Child(PanelTitle(cx, def, titleColor)->Font(14)->Truncate());
    row->Child(DockBindTitleDrag(g, activeIx, title));
    if (!g->collapsed && def->titleSuffix) {
        if (El* suffix = def->titleSuffix(cx, def->data)) {
            row->Child(suffix->Shrink0());
        }
    }
    El* tools = Div(a)->FlexRowDir(cx->app)->ItemsCenter()->Shrink0()->Gap(
        Rems(cx, 0.25f));
    tools->Child(RenderTools(g));
    if (trailing) {
        tools->Child(RenderToggles(g, true));
    }
    row->Child(tools);
    // A collapsed bottom dock's title row is the strip: clicking it opens
    // the dock, including a group that does not draw the toggle button.
    if (g->collapsed) {
        DockState* dock = g->state.Get(cx);
        if (dock &&
            DockPlacementOfNode(dock, g->node) == DockPlacement::Bottom) {
            DockSide* side = DockSideOf(dock, DockPlacement::Bottom);
            if (side && !side->open) {
                row->OnClick(ListenTo(g->state, &DockState::OnToggleSide,
                                      (int64_t)DockPlacement::Bottom));
            }
        }
    }
    if (DockGroupDroppable(g)) {
        row->DragOver(kDockPanelDrag, StateStyle().Bg(th.tokens.dropTarget));
    }
    return DockBindTitleDrop(g, row);
}

// A non-Tab dock tab paints that variant's resting face. The label goes on
// the returned element: the tab itself, or the segmented inner box.
static El* StyleVariantTab(Ctx* cx, El* tab, TabVariant v, bool on,
                           const Theme& th, float remScale, Rgba* labelColor) {
    UiSize size = UiSize::Medium;
    float padX = TabPadX(v, size) * remScale;
    *labelColor = TabForeground(v, on, th);
    tab->Gap(4)->Radius(TabRadius(v, size, th.radius, th.radius * 1.5f));
    switch (v) {
        case TabVariant::Outline:
            tab->Border(1, on ? th.primary : th.border);
            if (padX > 0) tab->PadX(padX);
            return tab;
        case TabVariant::Pill:
            tab->Radius(99);
            if (on) tab->Bg(th.primary);
            if (padX > 0) tab->PadX(padX);
            return tab;
        case TabVariant::Segmented: {
            float innerH = TabInnerHeight(v, size) * remScale;
            float innerR = TabInnerRadius(v, size, th.radius, th.radius * 1.5f);
            El* inner = Div(cx->a)
                            ->FlexRowDir(cx->app)
                            ->ItemsCenter()
                            ->H(innerH)
                            ->Radius(innerR);
            if (on) {
                inner->Bg(th.background);
                RaisedShadow(inner);
            }
            if (padX > 0) inner->PadX(padX);
            tab->Child(inner);
            return inner;
        }
        case TabVariant::Underline: {
            tab->PadT(TabMarginTop(v, size) * remScale)
                ->PadB(TabMarginBottom(v, size) * remScale);
            if (on) tab->BorderB(2, th.primary);
            return tab;
        }
        case TabVariant::Folder: {
            FolderTabMetrics m =
                FolderTabMetricsFor(size, th.radius, th.radiusLg);
            tab->PadX(m.paddingX * remScale);
            if (on) tab->Bg(th.tabActiveBg)->Radius(m.radius);
            return tab;
        }
        default:
            return tab;
    }
}

static float DockVariantBarHeight(TabVariant v, const Theme& th,
                                  float remScale) {
    float h = TabHeight(v, UiSize::Medium) * remScale;
    if (v == TabVariant::Folder) {
        FolderTabMetrics m =
            FolderTabMetricsFor(UiSize::Medium, th.radius, th.radiusLg);
        h += m.topPadding * remScale;
    }
    return h;
}

// TabBar::menu for the dock's strip: the same button and rows TabMenuButton
// in tab.cpp makes. A plain tab_name is the row's label. A title that is an
// element is drawn again in the row, cut as a label is.
static El* DockTabMenuButton(Ctx* cx, const DockTabGroup* g, int activeIx) {
    IdScope scope(cx, StrDup(cx->a, fmt("tab-bar-%d", g->node)));
    PopupMenu* menu = PopupMenu::New(cx, StrL("menu"))->Scrollable();
    for (int i = 0; i < DockGroupCount(g); i++) {
        const DockPanelDef* def = DockGroupPanel(g, i);
        if (!def || !def->visible) {
            continue;
        }
        bool checked = i == activeIx && !g->collapsed;
        if (def->tabName.s) {
            menu->MenuWithCheck(def->tabName, checked);
        } else if (def->titleEl) {
            const Theme& th = ThemeNow(cx->app);
            menu->Element(Div(cx->a)->Flex1()->MinW(0)->Truncate()->Child(
                PanelTitle(cx, def, th.tabFg)));
            menu->Checked(checked);
        } else {
            Str label = def->title.s ? def->title : def->name;
            menu->MenuWithCheck(label.s ? label : Tr("Dock.Unnamed"), checked);
        }
        menu->OnClick(
            ListenTo(g->state, &DockState::OnTabClick, DockPack(g->node, i)));
    }
    return DropdownMenu::New(cx, StrL("more"))
        ->Trigger(Button::New(cx, StrL("tab-bar-menu"))
                      ->Ghost()
                      ->WithSize(UiSize::XSmall)
                      ->DropdownCaret()
                      ->IntoEl())
        ->Menu(menu)
        ->AnchorRight()
        ->IntoEl();
}

// TabGroupRenderer::render_tab_bar — the tab bar, or the plain title row a
// lone panel gets.
static El* SkinTabBar(Ctx* cx, void*, const DockTabGroup* g) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    DockState* s = g->state.Get(cx);
    int activeIx = DockGroupActiveIx(g);
    // Only square Tab tabs share the bar's borders and fill. Any other
    // variant gets a plain container and that variant's own face.
    TabVariant variant = (TabVariant)s->tabVariant;
    bool joined = variant == TabVariant::Tab;
    float remScale = Rems(cx, 1.f) / 16.f;

    // `visible_panels.len() == 1 && panel_style == PanelStyle::default()`.
    if (DockVisibleCount(s, g->node) == 1 &&
        s->panelStyle == DockPanelStyle::Auto) {
        const DockPanelDef* def = DockGroupPanel(g, activeIx);
        if (def && !def->titleBar) {
            return nullptr;
        }
        return RenderTitleRow(g);
    }

    El* bar = Div(a)->FlexRowDir(cx->app)->ItemsCenter()->W(kFill)->H(
        joined ? kDockTabBarH : DockVariantBarHeight(variant, th, remScale));
    if (joined) {
        bar->Bg(th.tokens.tabBar)->BorderB(1, th.border);
    } else if (variant == TabVariant::Folder) {
        bar->Bg(th.tokens.tabBar);
    } else if (variant == TabVariant::Segmented) {
        bar->Bg(th.tokens.tabBarSegmented);
        float pad = TabBarPadX(variant, UiSize::Medium) * remScale;
        if (pad > 0) bar->PadX(pad);
    } else if (variant == TabVariant::Underline) {
        bar->BorderB(1, th.border);
    }
    if (HasLeadingToggles(g)) {
        bar->Child(RenderToggles(g, false)->PadX(Rems(cx, 0.5f)));
    }
    // TabBar::track_scroll: a row of tabs wider than the bar scrolls sideways
    // rather than being squeezed, and the wheel over it moves it.
    bool rtl = LayoutIsRtl(cx->app);
    bool overflowing = DockGroupTabsOverflow(g);
    El* strip = DockBindTabStrip(g, Div(a)
                                        ->FlexRow()
                                        ->ItemsCenter()
                                        ->Flex1()
                                        ->H(kFill)
                                        ->MinW(0)
                                        ->ClipX()
                                        ->HideScrollbar());
    // ScrollX uses a physical left origin in both directions. Keep the
    // empty space at the logical end, and record tab boxes left to right.
    if (!joined) {
        float gap = TabBarGap(variant, UiSize::Medium) * remScale;
        if (gap > 0) strip->Gap(gap);
        if (variant == TabVariant::Folder) {
            FolderTabMetrics m =
                FolderTabMetricsFor(UiSize::Medium, th.radius, th.radiusLg);
            strip->PadX(m.radius)->PadT(m.topPadding * remScale);
        }
    }
    El* rest =
        DockBindTabRest(g, Div(a)->Flex1()->H(kFill)->MinW(Rems(cx, 4.f)));
    if (DockGroupDroppable(g)) {
        rest->DragOver(kDockPanelDrag, StateStyle().Bg(th.tokens.dropTarget));
    }
    if (rtl) strip->Child(rest);
    int count = DockGroupCount(g);
    for (int order = 0; order < count; order++) {
        int i = rtl ? count - 1 - order : order;
        const DockPanelDef* def = DockGroupPanel(g, i);
        // A hidden panel has no tab at all.
        if (!def->visible) {
            continue;
        }
        // "Always not show active tab style, if the panel is collapsed".
        bool on = i == activeIx && !g->collapsed;
        // A tab keeps its own width: a row too wide for the bar scrolls
        // rather than squeezing its labels.
        El* tab =
            Div(a)->FlexRowDir(cx->app)->ItemsCenter()->Shrink0()->H(kFill);
        Rgba labelColor = on ? th.tabActiveFg : th.tabFg;
        El* labelHost = tab;
        if (joined) {
            tab->Gap(4)->PadX(10)->Bg(on ? th.tabActiveBg : th.tabBar);
            if (i > 0) tab->BorderS(1, th.border, cx->app);
        } else {
            labelHost = StyleVariantTab(cx, tab, variant, on, th, remScale,
                                        &labelColor);
        }
        DockBindTab(g, i, tab);
        // `.drag_over::<DragPanel>(|this, ..| this.border_l_2()
        // .border_color(cx.theme().drag_border))`: the tab a drop would land
        // before is marked down its left edge, and the mark is a refinement
        // the element carries rather than a question the bar asks the window
        // while it builds.
        if (DockGroupDroppable(g)) {
            tab->DragOver(kDockPanelDrag, StateStyle()
                                              .BorderL(2, th.dragBorder));
        }
        // Tab::new().label(..): a tab's label is the tab bar's own size,
        // which is text_sm at Medium. `tab_name` is the short form a panel
        // offers for the bar; the title is the fallback.
        if (def->tabName.s) {
            labelHost->Child(TextEl(a, def->tabName)
                                 ->Font(14)
                                 ->Fg(labelColor)
                                 ->LineHeight(1.f));
        } else {
            labelHost->Fg(labelColor)
                ->Child(
                    PanelTitle(cx, def, labelColor)->Font(14)->LineHeight(1.f));
        }
        // Per-tab close (X) button. The gate mirrors TabGroup::close_panel,
        // plus !collapsed, since a collapsed strip is a way back in, not a
        // place to close. DockBindClose stops the click so it closes by
        // index without also selecting the tab.
        if (!g->collapsed && s->closeButtonVisible &&
            DockGroupIsPanelClosable(g, i)) {
            // The regular ghost hover matches the inactive tab bar background
            // in the default theme. Use a stronger theme surface while keeping
            // a transparent idle background and no border.
            // Tab keeps its secondary foreground. Any other variant takes
            // the colour its own tab text resolves to.
            Rgba closeFg =
                joined ? th.secondaryFg : TabForeground(variant, on, th);
            ButtonCustomVariant closeStyle = ButtonCustomVariant::New(cx->app)
                                                 .Foreground(closeFg)
                                                 .Hover(th.secondaryHover)
                                                 .Active(th.secondaryActive);
            El* close = component::Button::New(
                            cx, StrDup(a, fmt("close-tab-%d-%d", g->node, i)))
                            ->Icon(IconName::Close)
                            ->WithSize(UiSize::XSmall)
                            ->AccessibilityLabel(Tr("Dock.Close"))
                            ->Custom(closeStyle)
                            ->TabStop(false)
                            ->IntoEl();
            // The 20px XS button has a 12px icon: 4px inside plus 8px outside
            // matches the label's 12px leading padding. Offset the label's
            // own right padding (12px on Tab, and the same -8px) and the
            // tab's 4px gap so the text-to-icon distance matches that padding.
            float lead = joined
                             ? -8.f
                             : 4.f * remScale -
                                   TabPadX(variant, UiSize::Medium) * remScale;
            close->MarginS(lead, cx->app)->MarginE(Rems(cx, 0.5f), cx->app);
            tab->Child(DockBindClose(g, i, close));
        }
        strip->Child(tab);
    }
    if (!rtl) strip->Child(rest);
    bar->Child(strip);
    if (overflowing) {
        bar->Child(DockTabMenuButton(cx, g, activeIx));
    }
    // `.when(!self.collapsed, |this| this.suffix(..))`: the active panel's own
    // bar content, then the group's tools, then the right dock's toggle.
    if (!g->collapsed) {
        const DockPanelDef* def = DockGroupPanel(g, activeIx);
        El* titleSuffix =
            def && def->titleSuffix ? def->titleSuffix(cx, def->data) : nullptr;
        El* toolbar = RenderTools(g);
        El* rightToggle = DockGroupHasToggle(g, DockPlacement::Right)
                              ? RenderToggles(g, true)
                              : nullptr;
        // Keep the suffix even when it takes no room. The drop target stays
        // in the strip past the last tab.
        El* suffix = Div(a)
                         ->Id(StrL("dock-tab-bar-suffix"))
                         ->FlexRowDir(cx->app)
                         ->ItemsCenter()
                         ->Shrink0()
                         ->H(kFill)
                         ->Gap(Rems(cx, 0.25f))
                         ->Child(titleSuffix ? titleSuffix->Shrink0() : nullptr)
                         ->Child(toolbar)
                         ->Child(rightToggle);
        if (titleSuffix || toolbar || rightToggle) {
            suffix->PadX(Rems(cx, 0.5f));
            if (joined) suffix->BorderS(1, th.border, cx->app);
        }
        bar->Child(suffix);
    }
    return bar;
}

static El* SkinFrame(Ctx* cx, void*) {
    return Div(cx->a)->Bg(ThemeNow(cx->app).tokens.background);
}

static El* SkinTabGroupFrame(Ctx* cx, void*, const DockTabGroup* group) {
    El* frame = Div(cx->a)->Bg(ThemeNow(cx->app).tokens.background);
    if (!group->collapsed) {
        Listener action =
            ListenTo(group->state, &OnDockPanelAction, group->node);
        frame->OnAction(DockToggleZoomAction(), action)
            ->OnAction(DockClosePanelAction(), action);
    }
    return frame;
}

// content_frame: the fill, the clip and the collapsed-group exception are
// base's; the padding is this skin's, and is the only reason this hook is
// implemented.
static El* SkinTabContent(Ctx* cx, void*, const DockTabGroup* g) {
    El* frame = Div(cx->a)
                    ->Id(StrL("active-panel"))
                    ->Bg(ThemeNow(cx->app).tokens.background);
    // Padding follows the header: a tab strip, including one panel drawn as
    // a tab bar, and not a title row left when the other panels are hidden.
    const DockPanelDef* active = DockGroupPanel(g, DockGroupActiveIx(g));
    DockState* s = g->state.Get(cx);
    int visible = DockVisibleCount(s, g->node);
    bool strip = visible > 1 ||
                 (visible == 1 && s && s->panelStyle == DockPanelStyle::TabBar);
    if (strip && (!active || active->innerPadding)) {
        frame->PadT(Rems(cx, 0.5f));
    }
    return frame;
}

// render_split_handle: base keeps the four-DIP grab, the cursor and the drag;
// all this says is what it looks like under the pointer.
static El* SkinSplitHandle(Ctx* cx, void*, const DockHandleCtx* h) {
    // render_resize_handle: the hairline, and the indicator that grows on it
    // as the pointer hovers, presses and drags.
    ResizeHandleContext handle = {h->axis, h->state};
    bool line = DockSkin::New(h->dock).IsSplitDividerLineVisible(cx->app);
    return RenderResizeHandleWith(cx, &handle, line);
}

// DockSkin::render_resize_handle. One id per placement: the docks all render
// under the same area, so a shared name would collapse the handles into one
// element state, and a press on the left handle would start the right one's
// drag. Every dock's handle lives inside the dock, because DockFrame clips to
// the dock's box: the left dock hugs its trailing edge, the right and bottom
// docks their leading one. The hairline is the seam between the dock and the
// centre, which is why the dock draws no border of its own.
static ResizeHandle* SkinDockResizeHandle(Ctx* cx, const DockCtx* d) {
    Str id = StrL("resize-handle-center");
    HandleEdge edge = HandleEdge::Leading;
    Axis axis = Axis::Horizontal;
    switch (d->placement) {
        case DockPlacement::Left:
            id = StrL("resize-handle-left");
            edge = HandleEdge::Trailing;
            break;
        case DockPlacement::Right:
            id = StrL("resize-handle-right");
            break;
        case DockPlacement::Bottom:
            id = StrL("resize-handle-bottom");
            axis = Axis::Vertical;
            break;
        case DockPlacement::Center:
            break;
    }
    DockPlacement physical = DockPhysicalPlacement(d->placement, cx->app);
    if (physical != d->placement) {
        edge = physical == DockPlacement::Left ? HandleEdge::Trailing
                                               : HandleEdge::Leading;
    }
    // `gpui::` — `component::resize_handle` is the same band with the
    // divider already on it, and an unqualified call is ambiguous.
    ResizeHandle* h = gpui::resize_handle(cx, id, axis)
                          ->WithAppearance(nullptr, ResizeHandleAppearance())
                          ->Inside(edge);
    return DockBindResizeHandle(d, h);
}

// render_dock: the content and the edge you drag, nothing else. No box here
// any more. A dock's extent is structural, so base's RenderDock applies
// DockFrame around whatever this returns -- which also means a skin that draws
// no chrome still gets a dock the right shape. A shut side dock never reaches
// here; a shut bottom dock is its tab bar, and keeps its handle, since
// dragging that strip up is how it opens again.
static El* SkinDock(Ctx* cx, void*, const DockCtx* d, El* content) {
    El* handle = SkinDockResizeHandle(cx, d)->IntoEl();
    return Div(cx->a)->FlexRowDir(cx->app)->SizeFull()->Child(content)->Child(
        handle);
}

static El* SkinDropIndicator(Ctx* cx, void*, Bounds) {
    // The same token the dock's tab-rest drop target uses, and the one the
    // showcase example paints with its Accent@0x33 drop colour. Reading it
    // from the theme keeps VS's drop indicator in step with a custom theme.
    return Div(cx->a)->Bg(ThemeNow(cx->app).tokens.dropTarget);
}

// TabPanel::render_drag_panel: the title, padded, on the active tab's
// surface, at 0.75 of the opacity. Base puts it under the pointer.
static El* SkinDragPreview(Ctx* cx, void*, const DockPanelDef* def) {
    return DragPanelPreview::New(cx, def)->IntoEl();
}

static float SkinClosedDockExtent(void*, const DockCtx* dock) {
    DockSkin skin = DockSkin::New(dock->state);
    return dock->placement == DockPlacement::Bottom &&
                   skin.IsCollapsedTabBarVisible(dock->cx->app)
               ? kClosedBottomStrip
               : 0;
}

// render_float: a floating panel's chrome. The title strip is what picks the
// float up (and also a panel drag source, so dropping it on a dock puts the
// whole float back), the button docks it again, and the corner resizes it.
// Base owns the box, the position and the drag; every element here is handed
// back to a DockBindFloat* call, which is what wires the gesture onto it.
static El* SkinFloatFrame(Ctx* cx, void*, const DockFloatCtx* f, El* content) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    DockState* s = f->state.Get(cx);
    Str title = {};
    if (s && f->ix >= 0 && f->ix < len(s->floats)) {
        int group = DockFirstTabs(s, s->floats[f->ix].node);
        int active = group >= 0 ? DockActiveIx(s, group) : -1;
        if (group >= 0 && active >= 0 && active < len(s->nodes[group].panel)) {
            int panelIx = s->nodes[group].panel[active];
            if (panelIx >= 0 && panelIx < len(s->panels)) {
                const DockPanelDef& p = s->panels[panelIx];
                title = len(p.title) > 0 ? p.title : p.name;
            }
        }
    }
    El* box = Div(a)
                  ->FlexCol()
                  ->SizeFull()
                  ->ClipX()
                  ->ClipY()
                  ->Bg(th.tokens.background)
                  ->Border(1, th.border)
                  ->Radius(th.radiusLg);
    // The shadow is what makes it read as a window over the workspace rather
    // than a hole in it; the same one a dialog uses, for the same reason.
    if (BoxShadow* sh = ArenaNew<BoxShadow>(a)) {
        sh->y = 6;
        sh->blur = 18;
        sh->spread = 0;
        sh->color = Rgba{0, 0, 0, 70};
        box->Shadows(sh, 1);
    }

    El* strip = Div(a)
                    ->FlexRow()
                    ->W(kFill)
                    ->H(28)
                    ->Shrink0()
                    ->ItemsCenter()
                    ->Gap(6)
                    ->PadX(8)
                    ->Bg(th.tokens.tabBar)
                    ->BorderB(1, th.border);
    strip->Child(IconEl(a, IconName::SquareTerminal, 13)->Fg(th.mutedFg));
    strip->Child(TextEl(a, title)->Font(12)->Medium()->Fg(th.foreground));
    strip->Child(Div(a)->Flex1());
    El* back =
        Div(a)
            ->W(18)
            ->H(18)
            ->ItemsCenter()
            ->JustifyCenter()
            ->Radius(3)
            ->Cursor(CursorKind::Pointer)
            ->HoverBg(RgbaMix(th.tokens.tabBar.color, th.foreground, 0.12f))
            ->Child(IconEl(a, IconName::PanelLeftClose, 13)->Fg(th.mutedFg));
    strip->Child(DockBindFloatDock(f, back));
    DockBindFloatTitle(f, strip);

    El* corner =
        Div(a)
            ->Absolute()
            ->Right(2)
            ->Bottom(2)
            ->W(14)
            ->H(14)
            ->ItemsCenter()
            ->JustifyCenter()
            ->Child(IconEl(a, IconName::ResizeCorner, 12)->Fg(th.mutedFg));

    box->Child(strip);
    box->Child(Div(a)->Flex1()->MinH(0)->W(kFill)->Child(content));
    box->Child(DockBindFloatResize(f, corner));
    return box;
}

static const DockRenderer& ThemedRenderer() {
    static const DockRenderer r = {
        nullptr, SkinFrame, nullptr, nullptr, SkinSplitHandle, SkinDock,
        SkinTabGroupFrame, SkinTabContent, SkinTabBar,
        // render_empty: the themed skin draws nothing for a group with
        // nothing to show, which is what base's own default did.
        nullptr, SkinDropIndicator, SkinDragPreview, SkinClosedDockExtent,
        SkinFloatFrame};
    return r;
}

const DockRenderer* DockSkin::Renderer() const {
    return &ThemedRenderer();
}

El* DockArea::IntoEl() {
    const DockRenderer* renderer = skin ? skin->Renderer() : &ThemedRenderer();
    return gpui::DockArea::New(cx, id, state, renderer);
}

} // namespace component
} // namespace gpui
