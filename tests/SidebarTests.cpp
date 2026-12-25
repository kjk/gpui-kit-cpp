/* Ported from crates/ui/src/sidebar/mod.rs.
 *
 * `SidebarLayout::new` is what a collapsible mode and a collapsed flag come
 * to: which rendering the rows take, what the wrapper does with its width, and
 * which end the content is pinned to. Rust's own tests are the five cases
 * below. */

#include "Test.h"

using namespace gpui::component;

static SidebarLayout Layout(SidebarCollapsible collapsible, bool collapsed,
                            float expandedWidth, Side side) {
    return SidebarLayoutFor(collapsible, collapsed, expandedWidth, side);
}

static void IconCollapsedUsesTheIconWidth() {
    SidebarLayout l = Layout(SidebarCollapsible::Icon, true, 240, Side::Left);
    utassert(l.iconCollapsed);
    utassert(!l.offcanvasCollapsed);
    utassert(!l.alignChildToEnd);
    utassert(l.wrapper == SidebarWrapperKind::Animated);
    utassertnear(l.wrapperWidth, kSidebarCollapsedWidth);
}

static void BoolCollapsibleRemainsBackwardCompatible() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.app = &app;
    cx.a = a;
    Sidebar* icon = Sidebar::New(&cx, StrL("icon"))->Collapsible(true);
    Sidebar* fixed = Sidebar::New(&cx, StrL("fixed"))->Collapsible(false);
    utassert(icon->collapsible == SidebarCollapsible::Icon);
    utassert(fixed->collapsible == SidebarCollapsible::None);
    AppGlobalClear(&app);
    ArenaDelete(a);
}

static void IconExpandedUsesTheExpandedWidth() {
    SidebarLayout l = Layout(SidebarCollapsible::Icon, false, 240, Side::Left);
    utassert(!l.iconCollapsed);
    utassert(!l.offcanvasCollapsed);
    utassert(l.wrapper == SidebarWrapperKind::Animated);
    utassertnear(l.wrapperWidth, 240.f);
}

static void AWidthThatIsNotInPixelsLeavesTheWrapperAlone() {
    // Rust's `None` width: the sidebar sizes itself and the wrapper stays out
    // of the way.
    SidebarLayout l = Layout(SidebarCollapsible::Icon, false, 0, Side::Left);
    utassert(!l.iconCollapsed);
    utassert(!l.offcanvasCollapsed);
    utassert(l.wrapper == SidebarWrapperKind::None);
}

static void NoneIgnoresTheCollapsedFlag() {
    SidebarLayout l = Layout(SidebarCollapsible::None, true, 240, Side::Right);
    utassert(!l.iconCollapsed);
    utassert(!l.offcanvasCollapsed);
    // On the right, the content is pinned to the far end.
    utassert(l.alignChildToEnd);
    utassert(l.wrapper == SidebarWrapperKind::None);
}

static void OffcanvasCollapsesToNothing() {
    SidebarLayout l =
        Layout(SidebarCollapsible::Offcanvas, true, 240, Side::Left);
    utassert(!l.iconCollapsed);
    utassert(l.offcanvasCollapsed);
    // Offcanvas flips which end the content is pinned to: on the left, it
    // holds the right edge as the width goes to nothing.
    utassert(l.alignChildToEnd);
    utassert(l.wrapper == SidebarWrapperKind::Animated);
    utassertnear(l.wrapperWidth, 0.f);

    SidebarLayout open =
        Layout(SidebarCollapsible::Offcanvas, false, 240, Side::Left);
    utassert(!open.offcanvasCollapsed);
    utassert(open.wrapper == SidebarWrapperKind::Animated);
    utassertnear(open.wrapperWidth, 240.f);

    // With no width of its own there is nothing to animate, so a collapsed
    // one is simply zero wide.
    SidebarLayout noWidth =
        Layout(SidebarCollapsible::Offcanvas, true, 0, Side::Left);
    utassert(noWidth.wrapper == SidebarWrapperKind::Static);
    utassertnear(noWidth.wrapperWidth, 0.f);
    SidebarLayout noWidthOpen =
        Layout(SidebarCollapsible::Offcanvas, false, 0, Side::Left);
    utassert(noWidthOpen.wrapper == SidebarWrapperKind::None);

    SidebarLayout right =
        Layout(SidebarCollapsible::Offcanvas, true, 240, Side::Right);
    utassert(!right.alignChildToEnd);
}

namespace {
struct CustomSidebarItem {
    int renders = 0;
    bool collapsed = false;
    Str id = {};
};
} // namespace

static El* RenderCustomSidebarItem(void* data, Ctx* cx, Str id,
                                   bool collapsed) {
    CustomSidebarItem* item = (CustomSidebarItem*)data;
    item->renders++;
    item->collapsed = collapsed;
    item->id = id;
    return Div(cx->a)->Id(id)->H(20);
}

static void SidebarItemAllowsGenericNestedContent() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.app = &app;
    cx.a = a;

    CustomSidebarItem nested = {};
    SidebarGroup* group =
        SidebarGroup::New(&cx, StrL("Custom"))
            ->Child(SidebarItem::New(&nested, &RenderCustomSidebarItem));
    El* groupEl = group->IntoEl(StrL("group"));
    utassert(groupEl != nullptr);
    utassert(nested.renders == 1);
    utassert(!nested.collapsed);
    utassert(base::StrEq(nested.id, StrL("0")));

    CustomSidebarItem direct = {};
    Sidebar* sidebar =
        Sidebar::New(&cx, StrL("generic-sidebar"))
            ->Collapsed(true)
            ->Child(SidebarItem::New(&direct, &RenderCustomSidebarItem));
    El* wrapper = sidebar->IntoEl();
    utassert(wrapper != nullptr);
    utassert(direct.renders == 1);
    utassert(direct.collapsed);
    utassert(len(sidebar->content) == 1);

    AppGlobalClear(&app);
    ArenaDelete(a);
}

static int ChildCount(El* e) {
    int count = 0;
    for (El* child = e ? e->first : nullptr; child; child = child->next) {
        count++;
    }
    return count;
}

struct GroupSuffixView {
    bool collapsed = false;
    Bounds suffix = {};
    Bounds name = {};

    static El* Render(GroupSuffixView* self, Ctx* cx) {
        auto* group =
            SidebarGroup::New(cx, StrL("A project name long enough to shorten"))
                ->Suffix(Div(cx->a)->W(16)->H(16)->BoundsOut(&self->suffix))
                ->Child(SidebarMenu::New(cx));
        group->collapsed = self->collapsed;
        El* el = group->IntoEl(StrL("group"))->W(240);
        if (!self->collapsed && el->first && el->first->first) {
            el->first->first->BoundsOut(&self->name);
        }
        return el;
    }
};

// sidebar/group.rs the_suffix_sits_at_the_end_of_the_header and its
// collapsed counterpart.
static void SidebarGroupShowsTheSuffixBesideAnEllipsizedLabel() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<GroupSuffixView>(app);
    Window* win = TestWindowOpen(app, view, 400, 300, 1);
    auto* self = view.Get(app);
    utassertnear(self->suffix.w, 16.f);
    utassertnear(self->suffix.Right(), 240.f - 8);
    utassert(self->name.Right() < self->suffix.x);
    self->collapsed = true;
    self->suffix = {};
    TestDraw(win);
    utassert(self->suffix.w == 0.f);
    TestAppFree(app);
}

struct MenuLabelView {
    Str label = StrL("A sidebar item name long enough to need an ellipsis");
    bool showSuffix = true;
    El* row = nullptr;
    El* text = nullptr;
    Bounds suffix = {};

    static El* Render(MenuLabelView* self, Ctx* cx) {
        auto* item = SidebarMenuItem::New(cx, self->label);
        if (self->showSuffix) {
            item->Suffix(Div(cx->a)->W(24)->H(16)->BoundsOut(&self->suffix));
        }
        El* el = item->IntoEl(StrL("menu-label"))->W(132);
        self->row = el->first;
        self->text = self->row->first->first->first;
        return el;
    }
};

// sidebar/menu.rs: constrain the text to the space left by the suffix and
// keep the complete label available to assistive technology.
static void SidebarMenuLabelsEllipsizeAtTheAvailableWidth() {
    for (bool rtl : {false, true}) {
        App* app = TestAppNew();
        component::Init(app);
        if (rtl) {
            LayoutDirectionSetGlobal(app, LayoutDirection::Rtl);
        }
        auto view = EntityNew<MenuLabelView>(app);
        Window* win = TestWindowOpen(app, view, 300, 180, 1);
        auto* self = view.Get(app);
        for (Str label : {self->label, StrL("Short")}) {
            self->label = label;
            TestDraw(win);
            El* text = self->text;
            utassert(text->style.truncate && !text->style.wrap);
            utassert(text->style.textAlign ==
                     1 + (int)(rtl ? TextAlign::Right : TextAlign::Left));
            utassertnear(self->suffix.w, 24.f);
            utassertnear(text->w, 132.f - 16.f - 8.f - 24.f);
            if (rtl) {
                utassertnear(text->x, self->suffix.Right() + 8.f);
            } else {
                utassertnear(text->Bounds().Right(), self->suffix.x - 8.f);
            }
            utassert(StrEq(self->row->accessibility.label, label));
        }
        self->showSuffix = false;
        TestDraw(win);
        utassertnear(self->text->w, 132.f - 16.f);
        TestAppFree(app);
    }
}

// sidebar/group.rs the_group_label_names_its_menus.
static void TheGroupLabelNamesItsMenus() {
    App* app = TestAppNew();
    component::Init(app);
    uint32_t groupPath = IdFoldName(0, StrL("group"));
    uint32_t menuPath = IdFoldName(groupPath, StrL("0"));
    for (bool collapsed : {false, true}) {
        auto view = EntityNew<GroupSuffixView>(app);
        view.Get(app)->collapsed = collapsed;
        Window* win = TestWindowOpen(app, view, 400, 300, 1);
        int group = -1;
        int menus = 0;
        for (int i = 0; i < len(win->accessibility); i++) {
            const AccessibilityNode& node = win->accessibility[i];
            if (node.elementPath == groupPath &&
                node.info.role == AccessibilityRole::Group) {
                group = i;
                utassert(StrEq(node.info.label,
                               StrL("A project name long enough to shorten")));
            }
            if (node.info.role == AccessibilityRole::Tree) {
                menus++;
                utassert(node.elementPath == menuPath);
                utassert(group >= 0 && node.parent == group);
            }
        }
        utassert(group >= 0 && menus == 1);
    }
    TestAppFree(app);
}

static void HeaderFooterAndMenuRetainTheirBuilderSurface() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.app = &app;
    cx.a = a;

    Style refined = {};
    refined.pad = EdgesAll(3);
    SidebarHeader* header = SidebarHeader::New(&cx)
                                ->Selected(true)
                                ->Collapsed(true)
                                ->Refine(refined, StyleFieldPad);
    SidebarFooter* footer = SidebarFooter::New(&cx)->Selected(true);
    for (int i = 0; i < 40; i++) {
        header->Child(Div(a));
        footer->Child(Div(a));
    }
    El* headerEl = header->IntoEl();
    El* footerEl = footer->IntoEl();
    utassert(len(header->children) == 40);
    utassert(len(footer->children) == 40);
    utassert(ChildCount(headerEl) == 40);
    utassert(ChildCount(footerEl) == 1);
    utassert(ChildCount(footerEl ? footerEl->first : nullptr) == 40);
    utassertnear(headerEl->style.pad.left, 3);
    utassert(headerEl->style.hasBg);
    utassert(footerEl->style.hasBg);

    Style menuStyle = {};
    menuStyle.gapX = 17;
    menuStyle.gapY = 19;
    El* menuEl = SidebarMenu::New(&cx)
                     ->Refine(menuStyle, StyleFieldGap)
                     ->Child(SidebarMenuItem::New(&cx, StrL("row")))
                     ->IntoEl(StrL("menu"));
    utassertnear(menuEl->style.gapX, 17);
    utassertnear(menuEl->style.gapY, 19);

    AppGlobalClear(&app);
    ArenaDelete(a);
}

static void CollapsedTooltipRequiresAnIconAndContentScrolls() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.app = &app;
    cx.a = a;

    // Set collapsed before rendering, as SidebarItem::Render does.
    SidebarMenuItem* iconItem = SidebarMenuItem::New(&cx, StrL("Projects"))
                                    ->Icon(IconName::Folder);
    iconItem->collapsed = true;
    El* iconRow = iconItem->IntoEl(StrL("collapsed-icon"))->first;
    SidebarMenuItem* plainItem = SidebarMenuItem::New(&cx, StrL("Plain"));
    plainItem->collapsed = true;
    El* plainRow = plainItem->IntoEl(StrL("collapsed-plain"))->first;
    utassert(iconRow && base::StrEq(iconRow->style.tooltip, StrL("Projects")));
    utassert(plainRow && !plainRow->style.tooltip.s);
    utassert(iconRow && base::StrEq(iconRow->id, StrL("item")));
    utassert(plainRow && base::StrEq(plainRow->id, StrL("item")));
    El* activeRow = SidebarMenuItem::New(&cx, StrL("Active"))
                        ->Active(true)
                        ->IntoEl(StrL("active"))
                        ->first;
    utassert(activeRow && activeRow->style.fontMedium);

    // menu.rs after 4bb44c7b: the item implements Styled, and label_style
    // refines the label's box on its own — the row keeps its border while
    // the label alone changes colour.
    Style outlined = {};
    outlined.border = 1;
    outlined.borderColor = Rgb(0xff, 0xff, 0xff);
    Style redLabel = {};
    redLabel.color = Rgb(0xef, 0x44, 0x44);
    El* styledRow =
        SidebarMenuItem::New(&cx, StrL("Styled"))
            ->Refine(outlined, StyleFieldBorder | StyleFieldBorderColor)
            ->LabelStyle(redLabel, StyleFieldColor)
            ->IntoEl(StrL("styled"))
            ->first;
    utassert(styledRow && styledRow->style.border == 1);
    utassert(styledRow && styledRow->style.borderColor.r == 0xff);
    // row > mid > label box > text.
    El* labelBox =
        styledRow && styledRow->first ? styledRow->first->first : nullptr;
    El* labelText = labelBox ? labelBox->first : nullptr;
    utassert(labelBox && labelBox->style.color.r == 0xef);
    utassert(labelText && labelText->style.color.r == 0xef &&
             labelText->style.color.g == 0x44);

    Sidebar* sidebar = Sidebar::New(&cx, StrL("scrolling-sidebar"))
                           ->Collapsible(SidebarCollapsible::None)
                           ->Child(SidebarMenuItem::New(&cx, StrL("Direct")));
    El* root = sidebar->IntoEl();
    El* content = root ? root->first : nullptr;
    El* viewport = content ? content->first : nullptr;
    utassert(root && base::StrEq(root->id, StrL("scrolling-sidebar")));
    utassert(content && content->style.minH == 0);
    utassert(viewport && viewport->style.overflowY == Overflow::Scroll);
    utassert(viewport && viewport->onScroll.IsValid());

    Style fill = {};
    fill.width = kFill;
    fill.borderR = 5;
    fill.pad = EdgesAll(99);
    El* nonPixel =
        Sidebar::New(&cx, StrL("fill-sidebar"))
            ->Refine(fill, StyleFieldWidth | StyleFieldBorderR | StyleFieldPad)
            ->IntoEl();
    utassert(nonPixel && base::StrEq(nonPixel->id, StrL("fill-sidebar")));
    utassertnear(nonPixel->style.width, kFill);
    utassertnear(nonPixel->style.borderR, 5);
    utassertnear(nonPixel->style.pad.left, 0);

    AppGlobalClear(&app);
    ArenaDelete(a);
}

// 06a56068 (no Rust test): a menu item's row is a selectable tree item named
// by its label unless given a name of its own, and the icon-only toggle and a
// list row take the name they are given.
static void ItemsCarryTheirAccessibleNames() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Window win;
    win.app = &app;
    Ctx cx = {&app, &win, a, {}};

    El* item = SidebarMenuItem::New(&cx, StrL("Inbox"))
                   ->Active(true)
                   ->IntoEl(StrL("inbox"));
    El* row = item ? item->first : nullptr;
    utassert(row && row->accessibility.role == AccessibilityRole::TreeItem);
    utassert(base::StrEq(row->accessibility.label, StrL("Inbox")));
    utassert(row->accessibility.hasSelected && row->accessibility.selected);
    El* named = SidebarMenuItem::New(&cx, StrL("Inbox"))
                    ->AccessibilityLabel(StrL("Inbox, 3 unread"))
                    ->IntoEl(StrL("named"));
    utassert(named && named->first &&
             base::StrEq(named->first->accessibility.label,
                         StrL("Inbox, 3 unread")));

    El* toggle = SidebarToggleButton::New(&cx)
                     ->AccessibilityLabel(StrL("Toggle sidebar"))
                     ->IntoEl();
    utassert(toggle &&
             base::StrEq(toggle->accessibility.label, StrL("Toggle sidebar")));
    utassert(toggle->accessibility.hasExpanded && toggle->accessibility
                                                      .expanded);
    El* shut = SidebarToggleButton::New(&cx)->Collapsed(true)->IntoEl();
    utassert(shut && shut->accessibility.hasExpanded &&
             !shut->accessibility.expanded);

    El* listRow = component::ListItem::New(&cx, Div(a))
                      ->AccessibilityLabel(StrL("Row"))
                      ->IntoEl(StrL("row"), Listener{}, Listener{});
    utassert(listRow && base::StrEq(listRow->accessibility.label, StrL("Row")));

    WindowKeyedFree(&win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(a);
}

static El* FindId(El* root, const char* name) {
    if (!root) return nullptr;
    if (root->id.s && base::StrEq(root->id, name)) return root;
    for (El* c = root->first; c; c = c->next) {
        if (El* hit = FindId(c, name)) return hit;
    }
    return nullptr;
}

// menu.rs `submenu_caret_is_named_after_the_item`: the icon-only caret is
// named for the item it opens.
static void SubmenuCaretIsNamedAfterTheItem() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Window win;
    win.app = &app;
    Ctx cx = {&app, &win, a, {}};
    El* item = SidebarMenuItem::New(&cx, StrL("Projects"))
                   ->Child(SidebarMenuItem::New(&cx, StrL("Overview")))
                   ->IntoEl(StrL("projects"));
    El* caret = FindId(item, "caret");
    utassert(caret && base::StrEq(caret->accessibility.label,
                                  StrL("Toggle Projects submenu")));
    WindowKeyedFree(&win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(a);
}

// sidebar/menu.rs menu_has_tree_role and
// open_submenu_is_a_group_and_its_item_is_expanded.
static void MenuExposesTheOpenSubmenuToAccessibility() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Window win;
    win.app = &app;
    Ctx cx = {&app, &win, a, {}};
    for (bool collapsed : {false, true}) {
        auto* menu = SidebarMenu::New(&cx);
        menu->collapsed = collapsed;
        menu->Child(SidebarMenuItem::New(&cx, StrL("Projects"))
                        ->DefaultOpen(true)
                        ->Child(SidebarMenuItem::New(&cx, StrL("Overview"))));
        menu->Child(SidebarMenuItem::New(&cx, StrL("Archive"))
                        ->Child(SidebarMenuItem::New(&cx, StrL("2025"))));
        menu->Child(SidebarMenuItem::New(&cx, StrL("Inbox")));
        AccessibilityCollect(menu->IntoEl(StrL("menu")), &win.accessibility);
        int trees = 0;
        int groups = 0;
        int items = 0;
        int carets = 0;
        for (const auto& node : win.accessibility) {
            switch (node.info.role) {
                case AccessibilityRole::Tree:
                    trees++;
                    break;
                case AccessibilityRole::Group:
                    groups++;
                    break;
                case AccessibilityRole::TreeItem: {
                    items++;
                    bool projects = StrEq(node.info.label, StrL("Projects"));
                    bool archive = StrEq(node.info.label, StrL("Archive"));
                    utassert(bool(node.info.hasExpanded) ==
                             (!collapsed && (projects || archive)));
                    if (node.info.hasExpanded)
                        utassert(bool(node.info.expanded) == projects);
                    break;
                }
                case AccessibilityRole::Button:
                    if (StrStartsWith(node.info.label, StrL("Toggle "))) {
                        carets++;
                        utassert(node.info.hasExpanded &&
                                 bool(node.info.expanded) ==
                                     StrEq(node.info.label,
                                           StrL("Toggle Projects submenu")));
                    }
                    break;
                default:
                    break;
            }
        }
        utassert(trees == 1 && groups == (collapsed ? 0 : 1));
        utassert(items == (collapsed ? 3 : 4) && carets == (collapsed ? 0 : 2));
    }
    VecReset(win.accessibility);
    WindowKeyedFree(&win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(a);
}

// sidebar/menu.rs a_disabled_item_marks_its_tree_item_node_disabled.
static void DisabledMenuItemsExposeTheirStateToAccessibility() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Window win;
    win.app = &app;
    Ctx cx = {&app, &win, a, {}};
    auto* menu =
        SidebarMenu::New(&cx)
            ->Child(SidebarMenuItem::New(&cx, StrL("Inbox")))
            ->Child(SidebarMenuItem::New(&cx, StrL("Archive"))->Disabled(true))
            ->Child(SidebarMenuItem::New(&cx, StrL("Deleted"))
                        ->Disabled(true)
                        ->ContextMenu(component::PopupMenu::New(
                            &cx, StrL("deleted-menu"))));
    AccessibilityCollect(menu->IntoEl(StrL("menu")), &win.accessibility);
    int items = 0;
    for (const auto& node : win.accessibility) {
        if (node.info.role != AccessibilityRole::TreeItem) continue;
        bool disabled = StrEq(node.info.label, StrL("Archive")) ||
                        StrEq(node.info.label, StrL("Deleted"));
        utassert(disabled || StrEq(node.info.label, StrL("Inbox")));
        utassert((node.info.disabled != 0) == disabled);
        items++;
    }
    utassert(items == 3);
    VecReset(win.accessibility);
    WindowKeyedFree(&win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(a);
}

struct SidebarNavigationTestView {
    struct Activation {
        int64_t row;
        int key;
    };
    Vec<Activation> activations;
    El* before = nullptr;
    El* after = nullptr;
    El* menu = nullptr;
    bool useSidebar = false;
    bool allDisabled = false;

    static void Activate(SidebarNavigationTestView* self, Ctx*,
                         const ClickEvent* event, int64_t row) {
        if (event->keyboard) {
            utassert(event->el.h > 0);
            VecAppend(self->activations, Activation{row, event->keyboardKey});
        }
    }

    static El* Render(SidebarNavigationTestView* self, Ctx* cx) {
        auto item = [&](Str label, int row) {
            return SidebarMenuItem::New(cx, label)
                ->OnClick(Listen(cx, &SidebarNavigationTestView::Activate, row))
                ->Disabled(self->allDisabled);
        };
        auto* menu = SidebarMenu::New(cx)
                         ->Child(item(StrL("Disabled"), 0)->Disabled(true))
                         ->Child(item(StrL("Projects"), 1)
                                     ->Child(item(StrL("Overview"), 2)))
                         ->Child(item(StrL("Inbox"), 3));
        if (self->useSidebar) {
            for (int i = 0; i < 12; i++) {
                menu->Child(item(StrL("Other"), 4));
            }
            menu->Child(item(StrL("Last"), 5));
        }
        El* root = Div(cx->a)->SizeFull()->FlexCol();
        self->before = component::Button::New(cx, StrL("before"))
                           ->Label(StrL("Before"))
                           ->IntoEl();
        self->after = component::Button::New(cx, StrL("after"))
                          ->Label(StrL("After"))
                          ->IntoEl();
        root->Child(self->before);
        if (self->useSidebar) {
            El* body = Sidebar::New(cx, StrL("sidebar"))
                           ->W(240)
                           ->Child(menu)
                           ->IntoEl();
            root->Child(Div(cx->a)->H(120)->FlexRow()->Child(body));
            self->menu = FindId(body, "0");
        } else {
            self->menu = menu->IntoEl(StrL("sidebar-menu"));
            root->Child(self->menu);
        }
        return root->Child(self->after);
    }
};

static const AccessibilityNode* SidebarAccessNode(Window* win, Str label) {
    for (const AccessibilityNode& node : win->accessibility) {
        if (StrEq(node.info.label, label)) return &node;
    }
    return nullptr;
}

struct SidebarContextMenuView {
    int clicks = 0;

    static void Favorite(SidebarContextMenuView* self, Ctx*,
                         const ClickEvent*) {
        self->clicks++;
    }

    static El* Render(SidebarContextMenuView*, Ctx* cx) {
        auto* menu = component::PopupMenu::New(cx, StrL("inbox-menu"));
        menu->Menu(StrL("Favorite"))->OnClick(Listen(cx, &Favorite));
        return SidebarMenu::New(cx)
            ->Child(SidebarMenuItem::New(cx, StrL("Inbox"))->ContextMenu(menu))
            ->IntoEl(StrL("menu"));
    }
};

// sidebar/menu.rs: a_context_menu_row_still_opens_its_menu.
static void AContextMenuRowStillOpensItsMenu() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<SidebarContextMenuView>(app);
    Window* win = TestWindowOpen(app, entity, 320, 400);
    const AccessibilityNode* row = SidebarAccessNode(win, StrL("Inbox"));
    utassert(row && row->info.role == AccessibilityRole::TreeItem);
    if (row) {
        Point press = {row->bounds.x + 10.f, row->bounds.y + 10.f};
        TestSimulateMouseDown(win, press, MouseButton::Right);
        TestSimulateMouseUp(win, press, MouseButton::Right);
        TestDraw(win);
        Point item = {press.x + 30.f, press.y + 17.f};
        TestSimulateMouseMove(win, item);
        TestSimulateClick(win, item);
        utassert(entity.Get(app)->clicks == 1);
    }
    TestAppFree(app);
}

static void ExpectSidebarActiveItem(Window* win, Str label) {
    const AccessibilityNode* node = SidebarAccessNode(win, label);
    utassert(node && node->info.activeDescendant);
}

static bool SidebarProjectsExpanded(Window* win) {
    const AccessibilityNode* node = SidebarAccessNode(win, StrL("Projects"));
    utassert(node && node->info.hasExpanded);
    return node && node->info.expanded;
}

struct GroupedSidebarView {
    struct Activation {
        const char* label;
        int key;
    };
    Vec<Activation> activations;
    bool addButton = false;
    El* before = nullptr;
    El* after = nullptr;
    El* add = nullptr;

    ~GroupedSidebarView() { VecReset(activations); }

    static void Activate(GroupedSidebarView* self, Ctx*,
                         const ClickEvent* event, int64_t row) {
        static const char* kLabels[] = {"A1", "A2", "B1", "B2"};
        if (!event || !event->keyboard || row < 0 || row >= 4) return;
        Activation hit;
        hit.label = kLabels[row];
        hit.key = event->keyboardKey;
        VecAppend(self->activations, hit);
    }

    static El* Render(GroupedSidebarView* self, Ctx* cx) {
        auto item = [&](Str label, int row) {
            return SidebarMenuItem::New(cx, label)
                ->OnClick(Listen(cx, &GroupedSidebarView::Activate, row));
        };
        SidebarGroup* shared = SidebarGroup::New(cx, StrL("Shared"))
                                   ->Child(SidebarMenu::New(cx)
                                               ->Child(item(StrL("B1"), 2))
                                               ->Child(item(StrL("B2"), 3)));
        self->add = nullptr;
        if (self->addButton) {
            self->add = component::Button::New(cx, StrL("add"))
                            ->Label(StrL("Add"))
                            ->IntoEl();
            shared->Suffix(self->add);
        }
        self->before = component::Button::New(cx, StrL("before"))
                           ->Label(StrL("Before"))
                           ->IntoEl();
        self->after = component::Button::New(cx, StrL("after"))
                          ->Label(StrL("After"))
                          ->IntoEl();
        El* side = Sidebar::New(cx, StrL("sidebar"))
                       ->W(240)
                       ->Child(SidebarGroup::New(cx, StrL("My lists"))
                                   ->Child(SidebarMenu::New(cx)
                                               ->Child(item(StrL("A1"), 0))
                                               ->Child(item(StrL("A2"), 1))))
                       ->Child(shared)
                       ->IntoEl();
        return Div(cx->a)
            ->SizeFull()
            ->FlexCol()
            ->Child(self->before)
            ->Child(side)
            ->Child(self->after);
    }
};

static bool SidebarRowActive(Window* win, Str label) {
    const AccessibilityNode* node = SidebarAccessNode(win, label);
    return node && node->info.activeDescendant;
}

// collections.rs sidebar_moves_through_all_groups_with_one_tab_stop.
static void SidebarMovesThroughAllGroupsWithOneTabStop() {
    App* app = TestAppNew();
    Entity<GroupedSidebarView> view = EntityNew<GroupedSidebarView>(app);
    auto* self = view.Get(app);
    Window* win = TestWindowOpen(app, view, 640, 400);
    auto press = [&](const char* key) {
        TestSimulateKeystrokes(win, key);
        TestDraw(win);
    };
    press("tab");
    utassert(win->focusId == self->before->style.focusId);
    press("tab");
    utassert(SidebarRowActive(win, StrL("A1")));
    press("down");
    utassert(SidebarRowActive(win, StrL("A2")));
    press("down");
    utassert(SidebarRowActive(win, StrL("B1")));
    press("up");
    utassert(SidebarRowActive(win, StrL("A2")));
    press("end");
    utassert(SidebarRowActive(win, StrL("B2")));
    press("home");
    utassert(SidebarRowActive(win, StrL("A1")));
    press("end");
    press("tab");
    utassert(win->focusId == self->after->style.focusId);
    press("shift-tab");
    utassert(SidebarRowActive(win, StrL("B2")));
    press("shift-tab");
    utassert(win->focusId == self->before->style.focusId);
    TestAppFree(app);
}

struct LongSidebarView {
    int clicked = 0;

    static void OnItem(LongSidebarView* self, Ctx*, const ClickEvent*,
                       int64_t item) {
        self->clicked = (int)item;
    }

    static El* Render(LongSidebarView* self, Ctx* cx) {
        (void)self;
        Sidebar* side = Sidebar::New(cx, StrL("long"));
        for (int g = 1; g <= 6; g++) {
            SidebarMenu* menu = SidebarMenu::New(cx);
            for (int i = 1; i <= 12; i++) {
                menu->Child(SidebarMenuItem::New(
                                cx, StrDup(cx->a, fmt("Item %d.%d", g, i)))
                                ->OnClick(Listen(cx, &LongSidebarView::OnItem,
                                                 g * 100 + i)));
            }
            side->Child(SidebarGroup::New(cx, StrDup(cx->a, fmt("Group %d", g)))
                            ->Child(menu));
        }
        return side->IntoEl();
    }
};

// sidebar/mod.rs the_keyboard_reaches_groups_scrolled_out_of_view. End, Home
// and the arrow keys scroll the target group in and focus its row.
static void TheKeyboardReachesGroupsScrolledOutOfView() {
    // Groups 1 to 2 fit at 600; at 160 a group is taller than the sidebar.
    for (float height : {600.f, 160.f}) {
        App* app = TestAppNew();
        component::Init(app);
        auto view = EntityNew<LongSidebarView>(app);
        auto* self = view.Get(app);
        Window* win = TestWindowOpen(app, view, 300, height);
        TestDraw(win);
        TestDraw(win);
        auto press = [&](const char* key, int times, int group, int item) {
            for (int i = 0; i < times; i++) {
                TestSimulateKeystrokes(win, key);
                TestDraw(win);
            }
            char label[32];
            snprintf(label, sizeof(label), "Item %d.%d", group, item);
            const AccessibilityNode* row = SidebarAccessNode(win, Str(label));
            utassert(row && row->info.activeDescendant);
            utassert(row && row->bounds.y >= 0 &&
                     row->bounds.Bottom() <= height + 0.5f);
            self->clicked = 0;
            TestSimulateKeystrokes(win, "enter");
            TestDraw(win);
            utassert(self->clicked == group * 100 + item);
        };
        TestSimulateClick(win, {60, 60});
        TestDraw(win);
        utassert(self->clicked == 101);
        press("end", 1, 6, 12);
        press("up", 1, 6, 11);
        press("home", 1, 1, 1);
        press("down", 12 * 4, 5, 1);
        press("up", 1, 4, 12);
        press("down", 1, 5, 1);
        press("up", 12 * 3, 2, 1);
        press("end", 1, 6, 12);
        TestAppFree(app);
    }
}

// collections.rs sidebar_group_header_buttons_keep_their_tab_stop.
static void SidebarGroupHeaderButtonsKeepTheirTabStop() {
    App* app = TestAppNew();
    Entity<GroupedSidebarView> view = EntityNew<GroupedSidebarView>(app);
    auto* self = view.Get(app);
    self->addButton = true;
    Window* win = TestWindowOpen(app, view, 640, 400);
    auto press = [&](const char* key) {
        TestSimulateKeystrokes(win, key);
        TestDraw(win);
    };
    press("tab");
    press("tab");
    utassert(SidebarRowActive(win, StrL("A1")));
    press("tab");
    utassert(self->add && win->focusId == self->add->style.focusId);
    press("tab");
    utassert(win->focusId == self->after->style.focusId);
    press("shift-tab");
    press("shift-tab");
    press("end");
    utassert(SidebarRowActive(win, StrL("B2")));
    press("shift-tab");
    utassert(self->add && win->focusId == self->add->style.focusId);
    press("tab");
    utassert(SidebarRowActive(win, StrL("B2")));
    press("tab");
    utassert(win->focusId == self->after->style.focusId);
    TestAppFree(app);
}

// collections.rs sidebar_menu_navigates_and_activates_with_one_tab_stop.
static void SidebarMenuNavigatesAndActivatesWithOneTabStop() {
    App* app = TestAppNew();
    Entity<SidebarNavigationTestView> view =
        EntityNew<SidebarNavigationTestView>(app);
    auto* self = view.Get(app);
    Window* win = TestWindowOpen(app, view, 320, 400);
    auto press = [&](const char* key) {
        TestSimulateKeystrokes(win, key);
        TestDraw(win);
    };
    press("tab");
    utassert(win->focusId == self->before->style.focusId);
    press("tab");
    utassert(win->focusId == self->menu->style.focusId);
    ExpectSidebarActiveItem(win, StrL("Projects"));

    press("right");
    utassert(SidebarProjectsExpanded(win));
    press("right");
    ExpectSidebarActiveItem(win, StrL("Overview"));
    press("enter");
    press("left");
    press("left");
    utassert(!SidebarProjectsExpanded(win));
    press("down");
    ExpectSidebarActiveItem(win, StrL("Inbox"));
    press("space");
    utassert(len(self->activations) == 2);
    if (len(self->activations) == 2) {
        utassert(self->activations[0].row == 2 && self->activations[0]
                                                          .key == KeyReturn);
        utassert(self->activations[1].row == 3 && self->activations[1]
                                                          .key == KeySpace);
    }

    press("tab");
    utassert(win->focusId == self->after->style.focusId);
    press("shift-tab");
    utassert(win->focusId == self->menu->style.focusId);
    ExpectSidebarActiveItem(win, StrL("Inbox"));
    press("shift-tab");
    utassert(win->focusId == self->before->style.focusId);

    self->allDisabled = true;
    AppInvalidate(win);
    TestDraw(win);
    press("tab");
    utassert(win->focusId == self->after->style.focusId);
    TestAppFree(app);
}

static void SidebarMenuRevealsKeyboardFocusAndFollowsRtl() {
    App* app = TestAppNew();
    LayoutDirectionSetGlobal(app, LayoutDirection::Rtl);
    Entity<SidebarNavigationTestView> view =
        EntityNew<SidebarNavigationTestView>(app);
    auto* self = view.Get(app);
    self->useSidebar = true;
    Window* win = TestWindowOpen(app, view, 320, 240);
    auto press = [&](const char* key) {
        TestSimulateKeystrokes(win, key);
        TestDraw(win);
    };
    press("tab tab");
    ExpectSidebarActiveItem(win, StrL("Projects"));
    press("left");
    utassert(SidebarProjectsExpanded(win));
    press("left");
    ExpectSidebarActiveItem(win, StrL("Overview"));
    press("right right");
    utassert(!SidebarProjectsExpanded(win));

    const auto* projects = SidebarAccessNode(win, StrL("Projects"));
    utassert(projects);
    if (!projects) {
        TestAppFree(app);
        return;
    }
    float topY = projects->bounds.y;
    press("end");
    const auto* last = SidebarAccessNode(win, StrL("Last"));
    utassert(last && last->info.activeDescendant);
    utassert(last && last->bounds.y >= 0 && last->bounds.Bottom() < 180);
    // End scrolls the sidebar far enough to show Last, so Projects moves up.
    projects = SidebarAccessNode(win, StrL("Projects"));
    utassert(projects && projects->bounds.y < topY);

    TestSimulateScrollWheel(win, {200, 80}, {0, 1000});
    TestDraw(win);
    ExpectSidebarActiveItem(win, StrL("Last"));
    press("home");
    ExpectSidebarActiveItem(win, StrL("Projects"));

    const auto* caret = SidebarAccessNode(win, StrL("Toggle Projects submenu"));
    utassert(caret && (caret->actions & AccessibilityActionDefault));
    if (caret) {
        Point center = {caret->bounds.x + caret->bounds.w / 2,
                        caret->bounds.y + caret->bounds.h / 2};
        TestSimulateClick(win, center);
        TestDraw(win);
        utassert(SidebarProjectsExpanded(win));
        utassert(len(self->activations) == 0);
    }
    TestAppFree(app);
}

struct DisabledSidebarCaretView {
    static El* Render(DisabledSidebarCaretView*, Ctx* cx) {
        return SidebarMenu::New(cx)
            ->Child(SidebarMenuItem::New(cx, StrL("Archived"))
                        ->Disabled(true)
                        ->Child(SidebarMenuItem::New(cx, StrL("Old"))))
            ->IntoEl(StrL("disabled-menu"));
    }
};

// sidebar/menu.rs a_disabled_item_caret_keeps_its_submenu_closed.
static void ADisabledItemCaretKeepsItsSubmenuClosed() {
    App* app = TestAppNew();
    auto entity = EntityNew<DisabledSidebarCaretView>(app);
    Window* win = TestWindowOpen(app, entity, 300, 240);
    const auto* caret = SidebarAccessNode(win, StrL("Toggle Archived submenu"));
    utassert(caret && caret->info.disabled);
    if (caret) {
        Bounds b = caret->bounds;
        TestSimulateClick(win, {b.x + b.w * 0.5f, b.y + b.h * 0.5f});
        TestDraw(win);
    }
    utassert(!SidebarAccessNode(win, StrL("Old")));
    const auto* row = SidebarAccessNode(win, StrL("Archived"));
    utassert(row && row->info.hasExpanded && !row->info.expanded);
    TestAppFree(app);
}

// sidebar/menu.rs stores_an_explicit_item_id.
static void StoresAnExplicitItemId() {
    App app = {};
    Arena* a = ArenaNew();
    Ctx cx = {&app, nullptr, a, {}};
    auto* item = SidebarMenuItem::New(&cx, StrL("Inbox"));
    utassert(StrEq(item->IntoEl(StrL("0"))->id, StrL("0")));
    item->Id(StrL("inbox"));
    Str named = item->IntoEl(StrL("0"))->id;
    utassert(StrEndsWith(named, StrL("inbox")));
    utassert(StrEq(item->IntoEl(StrL("1"))->id, named));
    AppGlobalClear(&app);
    ArenaDelete(a);
}

// sidebar/menu.rs an_integer_id_and_a_string_id_are_two_rows.
static void AnIntegerIdAndAStringIdAreTwoRows() {
    App app = {};
    Arena* a = ArenaNew();
    Ctx cx = {&app, nullptr, a, {}};
    auto row = [&](SidebarMenuItem* item, Str scope = StrL("menu")) {
        IdScope menuScope(&cx, scope);
        Str id = item->IntoEl(ElementIdInteger(a, 5))->id;
        return KeyedName(&cx, id);
    };
    auto item = [&](Str label) { return SidebarMenuItem::New(&cx, label); };
    uint32_t number = row(item(StrL("Five"))->Id(5));
    uint32_t text = row(item(StrL("Five"))->Id(StrL("5")));
    uint32_t position = row(item(StrL("Five")));
    utassert(number != text && number != position && text != position);
    uint32_t inbox = row(item(StrL("Inbox"))->Id(StrL("inbox")));
    utassert(inbox != row(item(StrL("Inbox"))));
    utassert(inbox == row(item(StrL("Inbox, renamed"))->Id(StrL("inbox"))));
    utassert(inbox !=
             row(item(StrL("Inbox"))->Id(StrL("inbox")), StrL("other menu")));
    AppGlobalClear(&app);
    ArenaDelete(a);
}

struct SidebarAccountsView {
    bool insert = false;
    Vec<int> activations;

    static void Activate(SidebarAccountsView* self, Ctx*, const ClickEvent* ev,
                         int64_t account) {
        if (ev->keyboard) VecAppend(self->activations, (int)account);
    }

    static El* Render(SidebarAccountsView* self, Ctx* cx) {
        static constexpr Str names[] = {StrL("Alice"), StrL("Bob"),
                                        StrL("Carol"), StrL("Dave")};
        auto* menu = SidebarMenu::New(cx);
        auto add = [&](int i) {
            menu->Child(
                SidebarMenuItem::New(cx, names[i])
                    ->Id(names[i])
                    ->OnClick(Listen(cx, &SidebarAccountsView::Activate, i)));
        };
        if (self->insert) add(3);
        add(0);
        add(1);
        add(2);
        return menu->IntoEl(StrL("sidebar-menu"));
    }
};

// collections.rs sidebar_menu_keeps_keyboard_focus_on_an_item_by_its_id.
static void SidebarMenuKeepsKeyboardFocusOnAnItemByItsId() {
    App* app = TestAppNew();
    auto view = EntityNew<SidebarAccountsView>(app);
    auto* self = view.Get(app);
    Window* win = TestWindowOpen(app, view, 320, 400);
    TestSimulateKeystrokes(win, "tab down down");
    TestDraw(win);
    ExpectSidebarActiveItem(win, StrL("Carol"));

    self->insert = true;
    TestDraw(win);
    ExpectSidebarActiveItem(win, StrL("Carol"));
    TestSimulateKeystrokes(win, "enter");
    utassert(len(self->activations) == 1 && self->activations[0] == 2);
    TestAppFree(app);
}

struct SidebarSubmenuIdsView {
    bool insert = false;

    static El* Render(SidebarSubmenuIdsView* self, Ctx* cx) {
        auto item = [&](Str label, Str id) {
            return SidebarMenuItem::New(cx, label)->Id(id);
        };
        auto* menu = SidebarMenu::New(cx);
        auto* projects = item(StrL("Projects"), StrL("projects"));
        if (self->insert) {
            menu->Child(item(StrL("Archive"), StrL("archive"))
                            ->Child(item(StrL("History"), StrL("history"))));
            projects->Child(item(StrL("Overview"), StrL("overview")));
        }
        projects->Child(item(StrL("Inbox"), StrL("inbox"))
                            ->Child(item(self->insert ? StrL("Weekly reports")
                                                      : StrL("Reports"),
                                         StrL("reports"))));
        menu->Child(projects);
        menu->Child(item(StrL("Other"), StrL("other"))
                        ->DefaultOpen(true)
                        ->Child(item(StrL("Secondary inbox"), StrL("inbox"))
                                    ->Child(item(StrL("Other reports"),
                                                 StrL("reports")))));
        return menu->IntoEl(StrL("sidebar-menu"));
    }
};

static void OpenSidebarSubmenusFollowTheirIdsAcrossInsertions() {
    App* app = TestAppNew();
    auto view = EntityNew<SidebarSubmenuIdsView>(app);
    auto* self = view.Get(app);
    Window* win = TestWindowOpen(app, view, 320, 400);
    TestSimulateKeystrokes(win, "tab right right right right");
    TestDraw(win);
    ExpectSidebarActiveItem(win, StrL("Reports"));

    self->insert = true;
    TestDraw(win);
    utassert(SidebarProjectsExpanded(win));
    const auto* inbox = SidebarAccessNode(win, StrL("Inbox"));
    utassert(inbox && inbox->info.hasExpanded && inbox->info.expanded);
    const auto* archive = SidebarAccessNode(win, StrL("Archive"));
    utassert(archive && archive->info.hasExpanded && !archive->info.expanded);
    const auto* secondary = SidebarAccessNode(win, StrL("Secondary inbox"));
    utassert(secondary && secondary->info.hasExpanded &&
             !secondary->info.expanded);
    ExpectSidebarActiveItem(win, StrL("Weekly reports"));
    TestAppFree(app);
}

// crates/component/src/sidebar/menu.rs:
// children_keeps_the_items_added_before_it.
static void ChildrenKeepsTheItemsAddedBeforeIt() {
    App app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, nullptr, arena, {}};
    SidebarMenuItem* archive[] = {SidebarMenuItem::New(&cx, StrL("Archive"))};
    SidebarMenu* menu = SidebarMenu::New(&cx)
                            ->Child(SidebarMenuItem::New(&cx, StrL("Inbox")))
                            ->Children(archive, dimof(archive))
                            ->Child(SidebarMenuItem::New(&cx, StrL("Trash")));
    utassert(len(menu->items) == 3);
    if (len(menu->items) == 3) {
        utassert(StrEq(menu->items[0]->label, StrL("Inbox")));
        utassert(StrEq(menu->items[1]->label, StrL("Archive")));
        utassert(StrEq(menu->items[2]->label, StrL("Trash")));
    }
    SidebarMenuItem* design[] = {SidebarMenuItem::New(&cx, StrL("Design"))};
    SidebarMenuItem* engineering[] = {
        SidebarMenuItem::New(&cx, StrL("Engineering"))};
    SidebarMenuItem* projects = SidebarMenuItem::New(&cx, StrL("Projects"))
                                    ->Children(design, dimof(design))
                                    ->Children(engineering, dimof(engineering));
    utassert(len(projects->children) == 2);
    if (len(projects->children) == 2) {
        utassert(StrEq(projects->children[0]->label, StrL("Design")));
        utassert(StrEq(projects->children[1]->label, StrL("Engineering")));
    }
    ArenaDelete(arena);
}

void TestSidebar() {
    ChildrenKeepsTheItemsAddedBeforeIt();
    TestSuite("sidebar");
    BoolCollapsibleRemainsBackwardCompatible();
    IconCollapsedUsesTheIconWidth();
    IconExpandedUsesTheExpandedWidth();
    AWidthThatIsNotInPixelsLeavesTheWrapperAlone();
    NoneIgnoresTheCollapsedFlag();
    OffcanvasCollapsesToNothing();
    SidebarItemAllowsGenericNestedContent();
    HeaderFooterAndMenuRetainTheirBuilderSurface();
    SidebarGroupShowsTheSuffixBesideAnEllipsizedLabel();
    SidebarMenuLabelsEllipsizeAtTheAvailableWidth();
    TheGroupLabelNamesItsMenus();
    CollapsedTooltipRequiresAnIconAndContentScrolls();
    ItemsCarryTheirAccessibleNames();
    SubmenuCaretIsNamedAfterTheItem();
    ADisabledItemCaretKeepsItsSubmenuClosed();
    MenuExposesTheOpenSubmenuToAccessibility();
    DisabledMenuItemsExposeTheirStateToAccessibility();
    AContextMenuRowStillOpensItsMenu();
    SidebarMovesThroughAllGroupsWithOneTabStop();
    TheKeyboardReachesGroupsScrolledOutOfView();
    SidebarGroupHeaderButtonsKeepTheirTabStop();
    SidebarMenuNavigatesAndActivatesWithOneTabStop();
    SidebarMenuRevealsKeyboardFocusAndFollowsRtl();
    StoresAnExplicitItemId();
    AnIntegerIdAndAStringIdAreTwoRows();
    SidebarMenuKeepsKeyboardFocusOnAnItemByItsId();
    OpenSidebarSubmenusFollowTheirIdsAcrossInsertions();
}
