#include "ui/sidebar.h"
#include "base/layout_direction.h"
#include "base/motion.h"
#include "base/scroll_bounce.h"
#include "ui/button.h"
#include "ui/scroll.h"

namespace gpui {

namespace component {

static Side SidebarPhysicalSide(Side side, const App* app) {
    if (!LayoutIsRtl(app)) {
        return side;
    }
    return SideIsLeft(side) ? Side::Right : Side::Left;
}

// sidebar/mod.rs: SIDEBAR_TRANSITION_DURATION.
static const float kSidebarMotionMs = 200.f;

// DEFAULT_WIDTH is the caller's; COLLAPSED_WIDTH is not.

struct SidebarScrollState {
    float y = 0;

    static void OnScroll(SidebarScrollState* self, Ctx* cx,
                         const ScrollEvent* ev) {
        self->y = ev->offsetY;
        Notify(cx);
    }
};

static void SidebarRevealInViewport(PaintCtx* paint, El* viewport, void* user) {
    auto* scroll = (SidebarScrollState*)user;
    Bounds target;
    if (!WindowTakeAutoscroll(paint->window, &target)) return;
    Bounds view = viewport->Bounds();
    float contentTop = view.y - viewport->PaintedScrollY(paint);
    if (target.Right() <= view.x || target.x >= view.Right() ||
        target.Bottom() <= contentTop ||
        target.y >= contentTop + viewport->contentH) {
        WindowRequestAutoscroll(paint->window, target);
        return;
    }
    float delta = target.y < view.y || target.h > view.h
                      ? target.y - view.y
                      : std::max(target.Bottom() - view.Bottom(), 0.f);
    float maxY = std::max(viewport->contentH - view.h, 0.f);
    float from =
        delta != 0 ? viewport->PaintedScrollY(paint) : viewport->scrollY;
    scroll->y = std::min(std::max(from + delta, 0.f), maxY);
    LayoutSetScrollY(paint, viewport, scroll->y);
}

struct SidebarNavigationRow {
    uint32_t id = 0;
    int parent = -1;
    Listener activate = {};
    Entity<SidebarMenuState> submenu = {};
    Bounds bounds = {};
    bool disabled = false;
    bool active = false;
    bool expanded = false;
    bool collapsed = false;
};

struct SidebarKeyboard;

struct SidebarNavigation {
    FocusHandle focus;
    uint32_t item = 0;
    uint32_t revealed = 0;
    Vec<SidebarNavigationRow> rows;
    // Set when this menu is drawn inside a Sidebar and has an enabled row.
    Entity<SidebarKeyboard> keyboard;
    bool inSidebar = false;

    int Current() const;
    int NextEnabled(int start, int step) const;
    void Remember(Ctx* cx, uint32_t id);

    static void OnClick(SidebarNavigation* self, Ctx* cx,
                        const ClickEvent* event, int64_t index);
    static void OnKeyDown(SidebarNavigation* self, Ctx* cx,
                          const KeyEvent* event);
    static void OnMouseDown(SidebarNavigation* self, Ctx* cx,
                            const MouseDownEvent* event);
};

struct SidebarNavigationBuild {
    Entity<SidebarNavigation> entity;
    SidebarNavigation* state = nullptr;
    ArenaVec<El*> elements;
    int revealIndex = -1;
};

// One menu inside a Sidebar, ordered by the sidebar item that drew it and
// its place among the menus of that item. sidebar/menu.rs SidebarKeyboard.
struct SidebarMenuSlot {
    int item = 0;
    int order = 0;
    Entity<SidebarNavigation> nav;
};

struct SidebarKeyboard {
    Vec<SidebarMenuSlot> menus;
    int currentItem = -1;
    int currentOrder = -1;
    bool hasCurrent = false;
    int tabItem = -1;
    int tabOrder = -1;
    bool hasTab = false;
    int tookCount = 0;
    int drawingItem = -1;
    int drawnThisItem = 0;

    ~SidebarKeyboard() { VecReset(menus); }
};

struct SidebarDrawFrame {
    SidebarKeyboard* kb = nullptr;
    Entity<SidebarKeyboard> entity;
    SidebarDrawFrame* outer = nullptr;
};

// Render is synchronous on the main thread, matching Rust's thread local.
static SidebarDrawFrame* gSidebarDraw = nullptr;

struct SidebarFlatRow {
    Entity<SidebarNavigation> nav;
    uint32_t id = 0;
};

int SidebarNavigation::Current() const {
    int first = -1;
    int active = -1;
    for (int i = 0; i < len(rows); i++) {
        const SidebarNavigationRow& row = rows[i];
        if (row.disabled) continue;
        if (row.id == item) return i;
        if (first < 0) first = i;
        if (active < 0 && row.active) active = i;
    }
    return active >= 0 ? active : first;
}

int SidebarNavigation::NextEnabled(int start, int step) const {
    for (int i = start; i >= 0 && i < len(rows); i += step) {
        if (!rows[i].disabled) return i;
    }
    return -1;
}

void SidebarNavigation::Remember(Ctx* cx, uint32_t id) {
    if (item != id) {
        item = id;
        revealed = 0;
        Notify(cx);
    }
}

static bool SidebarSlotHas(const SidebarMenuSlot& slot, Ctx* cx, bool active) {
    SidebarNavigation* nav = slot.nav.Get(cx);
    if (!nav) return false;
    for (int i = 0; i < len(nav->rows); i++) {
        if (nav->rows[i].disabled) continue;
        if (!active || nav->rows[i].active) return true;
    }
    return false;
}

static int SidebarFindTabStop(SidebarKeyboard* kb, Ctx* cx) {
    int focused = -1;
    int current = -1;
    int active = -1;
    int first = -1;
    for (int i = 0; i < len(kb->menus); i++) {
        if (!SidebarSlotHas(kb->menus[i], cx, false)) continue;
        if (first < 0) first = i;
        SidebarNavigation* nav = kb->menus[i].nav.Get(cx);
        if (focused < 0 && nav && FocusHandleIsFocused(cx->win, nav->focus)) {
            focused = i;
        }
        if (current < 0 && kb->hasCurrent &&
            kb->menus[i].item == kb->currentItem &&
            kb->menus[i].order == kb->currentOrder) {
            current = i;
        }
        if (active < 0 && SidebarSlotHas(kb->menus[i], cx, true)) active = i;
    }
    if (focused >= 0) return focused;
    if (current >= 0) return current;
    if (active >= 0) return active;
    return first;
}

static void SidebarRetainMenus(SidebarKeyboard* kb, int dropItem, bool byLen,
                               int lenLimit) {
    for (int i = len(kb->menus) - 1; i >= 0; i--) {
        int item = kb->menus[i].item;
        bool drop = byLen ? item >= lenLimit : item == dropItem;
        if (drop) VecRemoveAt(kb->menus, i);
    }
}

static void SidebarKeyboardBegin(SidebarKeyboard* kb, int count) {
    SidebarRetainMenus(kb, 0, true, count);
    kb->hasTab = false;
    kb->tookCount = 0;
    kb->drawingItem = -1;
    kb->drawnThisItem = 0;
}

static void SidebarKeyboardDrawBegin(SidebarKeyboard* kb, int ix) {
    SidebarRetainMenus(kb, ix, false, 0);
    kb->drawingItem = ix;
    kb->drawnThisItem = 0;
}

static void SidebarKeyboardDrawEnd(SidebarKeyboard* kb, Ctx* cx) {
    Window* win = cx ? cx->win : nullptr;
    int found = SidebarFindTabStop(kb, cx);
    bool same = found < 0
                    ? !kb->hasTab
                    : kb->hasTab && kb->menus[found].item == kb->tabItem &&
                          kb->menus[found].order == kb->tabOrder;
    bool foundDrawn = found >= 0 && kb->menus[found].item == kb->drawingItem;
    // An earlier menu in this frame may have taken a stop that now belongs
    // to a menu drawn later, leaving two stops until the next frame.
    if (win && ((!same && (kb->hasTab || foundDrawn)) || kb->tookCount > 1)) {
        WindowRequestAnimationFrame(win);
    }
    kb->drawingItem = -1;
}

static void SidebarInsertSlot(SidebarKeyboard* kb, SidebarMenuSlot slot) {
    int at = 0;
    for (; at < len(kb->menus); at++) {
        const SidebarMenuSlot& m = kb->menus[at];
        if (slot.item < m.item ||
            (slot.item == m.item && slot.order < m.order)) {
            break;
        }
        if (slot.item == m.item && slot.order == m.order) {
            kb->menus[at] = slot;
            return;
        }
    }
    VecAppend(kb->menus, slot);
    for (int i = len(kb->menus) - 1; i > at; i--) {
        kb->menus[i] = kb->menus[i - 1];
    }
    kb->menus[at] = slot;
}

static bool SidebarTakeTabStop(SidebarKeyboard* kb, int item, int order,
                               Ctx* cx) {
    int found = SidebarFindTabStop(kb, cx);
    bool take = found >= 0 && kb->menus[found].item == item &&
                kb->menus[found].order == order;
    if (take) {
        kb->hasTab = true;
        kb->tabItem = item;
        kb->tabOrder = order;
        kb->tookCount++;
    }
    return take;
}

// Up, down, Home and End walk every enabled row in the sidebar when this
// menu is one of them. Returns false when the menu is on its own.
static bool SidebarNavigateAcross(SidebarNavigation* self, Ctx* cx, int key,
                                  uint32_t rowId) {
    SidebarKeyboard* kb = self->keyboard.Get(cx);
    if (!kb) return false;
    bool foundSelf = false;
    Vec<SidebarFlatRow> flat;
    for (int i = 0; i < len(kb->menus); i++) {
        SidebarNavigation* nav = kb->menus[i].nav.Get(cx);
        if (!nav) continue;
        if (nav == self) foundSelf = true;
        for (int r = 0; r < len(nav->rows); r++) {
            if (nav->rows[r].disabled) continue;
            SidebarFlatRow row;
            row.nav = kb->menus[i].nav;
            row.id = nav->rows[r].id;
            VecAppend(flat, row);
        }
    }
    if (!foundSelf) {
        VecReset(flat);
        return false;
    }
    int ix = -1;
    for (int i = 0; i < len(flat); i++) {
        if (flat[i].nav.Get(cx) == self && flat[i].id == rowId) {
            ix = i;
            break;
        }
    }
    int target = -1;
    if (key == KeyUp) {
        if (ix > 0) target = ix - 1;
    } else if (key == KeyDown) {
        if (ix >= 0 && ix + 1 < len(flat)) target = ix + 1;
    } else if (key == KeyHome) {
        if (len(flat) > 0) target = 0;
    } else if (key == KeyEnd) {
        if (len(flat) > 0) target = len(flat) - 1;
    }
    if (target >= 0) {
        SidebarNavigation* dest = flat[target].nav.Get(cx);
        if (dest) {
            dest->Remember(cx, flat[target].id);
            if (dest != self) FocusHandleFocus(cx->win, dest->focus);
        }
    }
    VecReset(flat);
    return true;
}

static void SidebarSetSubmenuOpen(Entity<SidebarMenuState> submenu, Ctx* cx,
                                  bool open) {
    SidebarMenuState* state = submenu.Get(cx);
    if (state && state->open != open) {
        state->open = open;
        NotifyEntity(cx->app, submenu.id, cx->win);
    }
}

void SidebarNavigation::OnClick(SidebarNavigation* self, Ctx* cx,
                                const ClickEvent* event, int64_t index) {
    if (index < 0 || index >= len(self->rows)) return;
    const SidebarNavigationRow row = self->rows[(int)index];
    if (row.disabled) return;
    self->Remember(cx, row.id);
    if (row.activate.IsValid()) {
        ListenerCall(cx->app, cx->win, row.activate, event);
    }
}

// GPUI focuses an element's tracked handle on a press inside it, so the
// arrow keys go on from the row that was clicked.
void SidebarNavigation::OnMouseDown(SidebarNavigation* self, Ctx* cx,
                                    const MouseDownEvent* event) {
    if (!event || event->button != MouseButton::Left ||
        WindowDefaultPrevented(cx->win)) {
        return;
    }
    FocusHandleFocus(cx->win, self->focus);
}

void SidebarNavigation::OnKeyDown(SidebarNavigation* self, Ctx* cx,
                                  const KeyEvent* event) {
    Window* win = cx->win;
    if (!event || !win || win->defaultPrevented || event->shift ||
        event->ctrl || event->alt || event->platform || event->function ||
        !FocusHandleIsFocused(win, self->focus)) {
        return;
    }
    int current = self->Current();
    if (current < 0) return;
    const SidebarNavigationRow row = self->rows[current];
    bool rtl = LayoutIsRtl(cx->app);
    int openKey = rtl ? KeyLeft : KeyRight;
    int closeKey = rtl ? KeyRight : KeyLeft;
    int key = event->vk;
    if (key != KeyUp && key != KeyDown && key != KeyHome && key != KeyEnd &&
        key != closeKey && (key != openKey || row.collapsed) &&
        key != KeyReturn && key != KeySpace) {
        return;
    }

    WindowPreventDefault(cx);
    const_cast<KeyEvent*>(event)->propagate = false;
    if ((key == KeyUp || key == KeyDown || key == KeyHome || key == KeyEnd) &&
        self->inSidebar && SidebarNavigateAcross(self, cx, key, row.id)) {
        return;
    }
    int target = -1;
    if (key == KeyUp) {
        target = self->NextEnabled(current - 1, -1);
    } else if (key == KeyDown) {
        target = self->NextEnabled(current + 1, 1);
    } else if (key == KeyHome) {
        target = self->NextEnabled(0, 1);
    } else if (key == KeyEnd) {
        target = self->NextEnabled(len(self->rows) - 1, -1);
    } else if (key == openKey) {
        if (row.expanded) {
            for (int i = current + 1; i < len(self->rows); i++) {
                if (self->rows[i].parent == current && !self->rows[i]
                                                            .disabled) {
                    target = i;
                    break;
                }
            }
        } else {
            SidebarSetSubmenuOpen(row.submenu, cx, true);
        }
    } else if (key == closeKey) {
        if (row.expanded) {
            SidebarSetSubmenuOpen(row.submenu, cx, false);
        } else {
            for (int i = row.parent; i >= 0; i = self->rows[i].parent) {
                if (!self->rows[i].disabled) {
                    target = i;
                    break;
                }
            }
        }
    } else if (!event->held && row.activate.IsValid()) {
        ClickEvent click;
        click.keyboard = true;
        click.keyboardKey = key;
        click.el = row.bounds;
        ListenerCall(cx->app, win, row.activate, &click);
    }
    if (target >= 0) {
        self->Remember(cx, self->rows[target].id);
    }
}

static void SidebarMenuCaptureBounds(PaintCtx* paint, El*, void* user) {
    auto* build = (SidebarNavigationBuild*)user;
    SidebarNavigation* state = build->state;
    for (int i = 0; i < len(build->elements); i++) {
        state->rows[i].bounds = build->elements[i]->Bounds();
    }
    if (build->revealIndex >= 0) {
        const SidebarNavigationRow& row = state->rows[build->revealIndex];
        if (state->revealed != row.id) {
            state->revealed = row.id;
            WindowRequestAutoscroll(paint->window, row.bounds);
        }
    }
}

SidebarItem SidebarItem::New(void* value, SidebarItemRender render) {
    SidebarItem item;
    item.value = value;
    item.render = render;
    return item;
}

static El* RenderSidebarMenuItem(void* value, Ctx*, Str id, bool collapsed) {
    SidebarMenuItem* item = (SidebarMenuItem*)value;
    item->collapsed = collapsed;
    return item->IntoEl(id);
}

static El* RenderSidebarMenu(void* value, Ctx*, Str id, bool collapsed) {
    SidebarMenu* menu = (SidebarMenu*)value;
    menu->collapsed = collapsed;
    return menu->IntoEl(id);
}

static El* RenderSidebarGroup(void* value, Ctx*, Str id, bool collapsed) {
    SidebarGroup* group = (SidebarGroup*)value;
    group->collapsed = collapsed;
    return group->IntoEl(id);
}

SidebarItem SidebarItem::From(SidebarMenuItem* item) {
    return New(item, item ? &RenderSidebarMenuItem : nullptr);
}

SidebarItem SidebarItem::From(SidebarMenu* menu) {
    return New(menu, menu ? &RenderSidebarMenu : nullptr);
}

SidebarItem SidebarItem::From(SidebarGroup* group) {
    return New(group, group ? &RenderSidebarGroup : nullptr);
}

El* SidebarItem::Render(Ctx* cx, Str id, bool collapsed) const {
    return IsValid() ? render(value, cx, id, collapsed) : nullptr;
}

void SidebarMenuState::OnItemClick(SidebarMenuState* self, Ctx* cx,
                                   const ClickEvent* ev) {
    // click_to_open opens and leaves it open; click_to_toggle flips it. The
    // caller's handler runs either way, which is what Rust's closure does
    // after it has dealt with the submenu.
    if (self->clickToOpen) {
        self->open = true;
    } else if (self->clickToToggle) {
        self->open = !self->open;
    }
    Notify(cx);
    if (self->onClick.IsValid()) {
        ListenerCall(cx->app, cx->win, self->onClick, ev);
    }
}

void SidebarMenuState::OnCaretClick(SidebarMenuState* self, Ctx* cx,
                                    const ClickEvent*) {
    // stop_propagation: the caret expands the submenu and is not a click on
    // the item. Here the caret is the innermost hit rect, so the item never
    // hears it in the first place.
    self->open = !self->open;
    Notify(cx);
}

SidebarMenuItem* SidebarMenuItem::New(Ctx* cx, Str label) {
    Arena* a = cx->a;
    SidebarMenuItem* it = ArenaNew<SidebarMenuItem>(a);
    it->a = a;
    it->cx = cx;
    it->label = label;
    return it;
}
SidebarMenuItem* SidebarMenuItem::Id(Str value) {
    // The tags keep string, integer and positional IDs distinct in release
    // builds. Length delimits names that contain the scope separator.
    stableId =
        value.s ? StrDup(a, fmt("text-%d:%s", len(value), value)) : Str{};
    return this;
}
SidebarMenuItem* SidebarMenuItem::Id(uint64_t value) {
    stableId = ElementIdNamed(a, StrL("number"), value);
    return this;
}
SidebarMenuItem* SidebarMenuItem::Icon(IconName v) {
    icon = v;
    return this;
}
SidebarMenuItem* SidebarMenuItem::Refine(const Style& v, uint32_t fields) {
    StyleApplyFields(&style, v, fields);
    styleSet |= fields;
    return this;
}
SidebarMenuItem* SidebarMenuItem::LabelStyle(const Style& v, uint32_t fields) {
    StyleApplyFields(&labelStyle, v, fields);
    labelStyleSet |= fields;
    return this;
}
SidebarMenuItem* SidebarMenuItem::AccessibilityLabel(Str v) {
    accessibilityLabel = v;
    return this;
}
SidebarMenuItem* SidebarMenuItem::AccessibilityId(Str value) {
    accessibilityId = value;
    return this;
}
SidebarMenuItem* SidebarMenuItem::Active(bool v) {
    active = v;
    return this;
}
SidebarMenuItem* SidebarMenuItem::Disabled(bool v) {
    disabled = v;
    return this;
}
SidebarMenuItem* SidebarMenuItem::DefaultOpen(bool v) {
    defaultOpen = v;
    return this;
}
SidebarMenuItem* SidebarMenuItem::ClickToOpen(bool v) {
    clickToOpen = v;
    return this;
}
SidebarMenuItem* SidebarMenuItem::ClickToToggle(bool v) {
    clickToToggle = v;
    return this;
}
SidebarMenuItem* SidebarMenuItem::Suffix(El* e) {
    suffix = e;
    return this;
}
SidebarMenuItem* SidebarMenuItem::Child(SidebarMenuItem* item) {
    if (item) {
        children.Append(a, item);
    }
    return this;
}
SidebarMenuItem* SidebarMenuItem::Children(SidebarMenuItem* const* additions,
                                           int count) {
    for (int i = 0; i < count; i++) Child(additions[i]);
    return this;
}

SidebarMenuItem* SidebarMenuItem::OnClick(Listener fn) {
    onClick = fn;
    return this;
}

El* SidebarMenuItem::IntoEl(Str id) {
    return IntoEl(id, nullptr, -1);
}

El* SidebarMenuItem::IntoEl(Str id, SidebarNavigationBuild* navigation,
                            int parent) {
    if (stableId.s) id = stableId;
    const Theme& th = ThemeNow(cx->app);
    bool isSubmenu = len(children) > 0;
    Entity<SidebarMenuState> st = {};
    bool isOpen = false;
    if (isSubmenu) {
        st = KeyedEntity<SidebarMenuState>(cx, KeyedName(cx, id));
        SidebarMenuState* s = st.Get(cx);
        if (s) {
            if (!s->seeded) {
                s->seeded = true;
                s->open = defaultOpen;
            }
            if (openRequest) s->open = true;
            s->clickToOpen = clickToOpen;
            s->clickToToggle = clickToToggle;
            s->onClick = onClick;
            isOpen = !collapsed && s->open;
        }
    }

    uint32_t rowId = KeyedName(cx, id);
    // The item names itself, so the row, its caret, the context menu over it
    // and every child under it share this scope.
    IdScope scope(cx, id);
    El* root = Div(a)->Id(id)->FlexCol()->W(kFill);
    El* row = Div(a)
                  ->FlexRowDir(cx->app)
                  ->W(kFill)
                  ->Shrink0()
                  // p_2 / gap_x_2
                  ->Pad(Rems(cx, 0.5f))
                  ->Gap(Rems(cx, 0.5f))
                  ->ItemsCenter()
                  ->Radius(th.radius)
                  ->Font(14)
                  ->PathId(StrL("item"))
                  ->Role(AccessibilityRole::TreeItem)
                  ->AccessibilityId(accessibilityId.s ? accessibilityId
                                                      : StrL("sidebar-item"))
                  ->AriaLabel(accessibilityLabel.s ? accessibilityLabel : label)
                  ->AriaDisabled(disabled)
                  ->AriaSelected(active);
    if (isSubmenu && !collapsed) {
        row->AriaExpanded(isOpen);
    }
    // refine_style(&self.style): after the row's own styling, before its
    // hover and active states, which is where Rust applies it.
    StyleApplyFields(&row->style, style, styleSet);
    bool hoverable = !active && !disabled;
    if (hoverable) {
        row->HoverBg(BackgroundOpacity(th.tokens.sidebarAccent, 0.8f))
            ->HoverFg(th.sidebarAccentFg);
    }
    if (active) {
        row->Bg(th.tokens.sidebarAccent)->Fg(th.sidebarAccentFg)->Medium();
    }
    Rgba fg =
        disabled ? th.mutedFg : (active ? th.sidebarAccentFg : th.sidebarFg);
    row->Fg(fg);
    // An Icon with no size of its own takes the row's text_sm.
    if (icon != IconName::None) {
        row->Child(IconEl(a, icon)->Fg(fg));
    }
    if (collapsed) {
        row->JustifyCenter();
        // The label has nowhere to go, so it becomes the tooltip. Rust places
        // it to the right of the item; a tip here sits where the window puts
        // it.
        if (icon != IconName::None) {
            row->Tip(label);
        }
    } else {
        row->H(Rems(cx, 1.75f)); // h_7
        El* mid = Div(a)
                      ->FlexRowDir(cx->app)
                      ->Flex1()
                      ->Gap(Rems(cx, 0.5f))
                      ->JustifyBetween()
                      ->ClipX();
        // refine_style(&self.label_style) on the label's own box. The text
        // takes the row's colour unless the refinement names one.
        El* labelBox = Div(a)->FlexCol()->Flex1()->MinW(0);
        StyleApplyFields(&labelBox->style, labelStyle, labelStyleSet);
        Rgba labelFg =
            (labelStyleSet & StyleFieldColor) ? labelStyle.color : fg;
        mid->Child(labelBox->Child(
            TextEl(a, label)->W(kFill)->Truncate()->TextStart(cx->app)->Fg(
                labelFg)));
        if (suffix) {
            mid->Child(suffix);
        }
        row->Child(mid);
        if (isSubmenu) {
            // The caret is its own button: it opens the submenu without
            // being a click on the item.
            row->Child(
                Button::New(cx, StrL("caret"))
                    ->Icon(isOpen ? IconName::ChevronDown
                                  : DirectionalChevron(cx->app, true))
                    ->Ghost()
                    ->WithSize(UiSize::XSmall)
                    ->TabStop(navigation == nullptr)
                    ->Disabled(disabled)
                    // The caret is icon-only, so assistive tech needs the
                    // item it toggles: "Toggle {label} submenu".
                    ->AccessibilityLabel(fmt("Toggle %s submenu", label))
                    ->AriaExpanded(isOpen)
                    ->OnClick(
                        disabled
                            ? Listener{}
                            : ListenTo(st, &SidebarMenuState::OnCaretClick))
                    ->IntoEl()
                    // "without being a click on the item" is what
                    // stop_propagation says now that a click bubbles.
                    ->StopClick());
        }
    }
    // A submenu item's click applies the open rules before calling the
    // handler. Both pointer and keyboard activation use the same listener.
    Listener activate =
        isSubmenu ? ListenTo(st, &SidebarMenuState::OnItemClick) : onClick;
    int index = -1;
    Listener click = activate;
    if (navigation) {
        index = len(navigation->state->rows);
        SidebarNavigationRow entry;
        entry.id = rowId;
        entry.parent = parent;
        entry.activate = activate;
        entry.submenu = st;
        entry.disabled = disabled;
        entry.active = active;
        entry.expanded = isOpen;
        entry.collapsed = collapsed;
        VecAppend(navigation->state->rows, entry);
        navigation->elements.Append(a, row);
        click =
            ListenTo(navigation->entity, &SidebarNavigation::OnClick, index);
    }
    if (!disabled) {
        BindClick(row, StrL("item"), click);
    }
    if (navigation) {
        // The row keeps its hit identity. The menu owns keyboard focus.
        row->FocusId(0);
    }
    // context_menu(..): a right press on the row opens the caller's menu
    // where the pointer is.
    if (contextMenu) {
        row = ContextMenu::New(cx, StrL("ctx"))
                  ->Child(row)
                  ->Menu(contextMenu)
                  ->IntoEl();
    }
    root->Child(row);

    if (isOpen) {
        // gap_1 / py_0p5 / pl_2p5
        El* sub = Div(a)
                      ->Id(StrL("sidebar-submenu"))
                      ->Role(AccessibilityRole::Group)
                      ->FlexCol()
                      ->Gap(Rems(cx, 0.25f))
                      ->PadY(Rems(cx, 0.125f))
                      ->PadS(Rems(cx, 0.625f), cx->app)
                      ->BorderS(1, th.sidebarBorder, cx->app);
        for (int i = 0; i < len(children); i++) {
            children[i]->collapsed = collapsed;
            sub->Child(children[i]->IntoEl(ElementIdInteger(a, (uint64_t)i),
                                           navigation, index));
        }
        // ml_3p5: the rule down the submenu sits in from the parent's edge,
        // under the icon column rather than beside it.
        root->Child(
            Div(a)->PadS(Rems(cx, 0.875f), cx->app)->W(kFill)->Child(sub));
    }
    return root;
}

SidebarMenuItem* SidebarMenuItem::ContextMenu(PopupMenu* menu) {
    contextMenu = menu;
    return this;
}

SidebarMenu* SidebarMenu::Child(SidebarMenuItem* item) {
    if (item) {
        items.Append(a, item);
    }
    return this;
}
SidebarMenu* SidebarMenu::Children(SidebarMenuItem* const* additions,
                                   int count) {
    for (int i = 0; i < count; i++) Child(additions[i]);
    return this;
}

SidebarMenu* SidebarMenu::TrackFocus(FocusHandle handle) {
    trackedFocus = handle;
    hasTrackedFocus = handle.IsValid();
    return this;
}

El* SidebarMenu::IntoEl(Str id) {
    IdScope scope(cx, id);
    El* col = Div(a)
                  ->Id(id)
                  ->Role(AccessibilityRole::Tree)
                  ->FlexCol()
                  ->W(kFill)
                  ->Gap(Rems(cx, 0.5f)); // gap_2
    StyleApplyFields(&col->style, style, styleSet);
    refiner.Apply(col);
    SidebarNavigationBuild* navigation = nullptr;
    if (cx->win) {
        auto entity = ElementStateEntity<SidebarNavigation>(
            cx, StrL("keyboard-focus"), StrL("SidebarNavigation"));
        SidebarNavigation* state = entity.Get(cx);
        if (state) {
            // A caller-owned handle replaces the one this menu made. The
            // keyed state is created once, so a later owner still wins.
            if (hasTrackedFocus) {
                if (state->focus != trackedFocus) state->focus = trackedFocus;
            } else if (!state->focus.IsValid()) {
                state->focus = FocusHandleNew(cx);
            }
            VecClear(state->rows);
            navigation = ArenaNew<SidebarNavigationBuild>(a);
            navigation->entity = entity;
            navigation->state = state;
        }
    }
    for (int i = 0; i < len(items); i++) {
        items[i]->collapsed = collapsed;
        col->Child(
            items[i]->IntoEl(ElementIdInteger(a, (uint64_t)i), navigation, -1));
    }
    if (navigation) {
        SidebarNavigation* state = navigation->state;
        int current = state->Current();
        bool focused = FocusHandleIsFocused(cx->win, state->focus);
        state->inSidebar = false;
        state->keyboard = {};
        bool tabStop = current >= 0;
        SidebarDrawFrame* draw = gSidebarDraw;
        if (draw && draw->kb && draw->kb->drawingItem >= 0) {
            SidebarKeyboard* kb = draw->kb;
            int item = kb->drawingItem;
            int order = kb->drawnThisItem++;
            tabStop = false;
            if (current >= 0) {
                SidebarMenuSlot slot;
                slot.item = item;
                slot.order = order;
                slot.nav = navigation->entity;
                SidebarInsertSlot(kb, slot);
                if (focused) {
                    kb->hasCurrent = true;
                    kb->currentItem = item;
                    kb->currentOrder = order;
                }
                tabStop = SidebarTakeTabStop(kb, item, order, cx);
                state->inSidebar = true;
                state->keyboard = draw->entity;
            }
        }
        if (!focused) state->revealed = 0;
        if (current >= 0 || focused) {
            col->TrackFocus(state->focus)
                ->TabStop(tabStop)
                ->OnMouseDown(ListenTo(navigation->entity,
                                       &SidebarNavigation::OnMouseDown));
        }
        if (current >= 0) {
            col->OnKeyDown(
                ListenTo(navigation->entity, &SidebarNavigation::OnKeyDown));
        }
        for (int i = 0; i < len(state->rows); i++) {
            navigation->elements[i]->BoundsOut(&state->rows[i].bounds);
        }
        if (focused && current >= 0) {
            El* row = navigation->elements[current];
            row->AriaActiveDescendant();
            if (WindowLastInputWasKeyboard(cx->win)) {
                row->FocusRing(true);
                row->focusRingVisible = true;
                navigation->revealIndex = current;
            }
        }
        col->prePaint = SidebarMenuCaptureBounds;
        col->customUser = navigation;
    }
    return col;
}

SidebarGroup* SidebarGroup::New(Ctx* cx, Str label) {
    Arena* a = cx->a;
    SidebarGroup* g = ArenaNew<SidebarGroup>(a);
    g->a = a;
    g->cx = cx;
    g->label = label;
    return g;
}
SidebarGroup* SidebarGroup::Suffix(El* child) {
    suffix = child;
    return this;
}

SidebarGroup* SidebarGroup::Child(SidebarMenu* menu) {
    if (menu) {
        menus.Append(a, menu);
        children.Append(a, SidebarItem::From(menu));
    }
    return this;
}
SidebarGroup* SidebarGroup::Child(SidebarMenuItem* item) {
    return Child(SidebarItem::From(item));
}
SidebarGroup* SidebarGroup::Child(SidebarItem item) {
    if (item.IsValid()) {
        children.Append(a, item);
    }
    return this;
}

El* SidebarGroup::IntoEl(Str id) {
    const Theme& th = ThemeNow(cx->app);
    IdScope scope(cx, id);
    // Name the group even when the collapsed sidebar hides the header.
    El* col = Div(a)
                  ->Id(id)
                  ->Role(AccessibilityRole::Group)
                  ->AriaLabel(label)
                  ->FlexCol()
                  ->W(kFill);
    if (!collapsed && (label.s || suffix)) {
        El* header = Div(a)
                         ->FlexRowDir(cx->app)
                         ->Shrink0()
                         // h_8 / px_2
                         ->H(Rems(cx, 2.f))
                         ->PadX(Rems(cx, 0.5f))
                         ->ItemsCenter()
                         ->Radius(th.radius);
        El* title =
            TextEl(a, label)->Font(12)->Fg(RgbaOpacity(th.sidebarFg, 0.7f));
        if (suffix) {
            header->Gap(Rems(cx, 0.5f))
                ->JustifyBetween()
                ->Child(title->Flex1()->MinW(0)->Truncate())
                ->Child(
                    Div(a)->FlexRow()->Shrink0()->ItemsCenter()->Child(suffix));
        } else {
            header->Child(title);
        }
        col->Child(header);
    }
    El* inner = Div(a)->FlexCol()->W(kFill)->Gap(Rems(cx, 0.5f)); // gap_2
    for (int i = 0; i < len(children); i++) {
        inner
            ->Child(children[i].Render(cx, StrDup(a, fmt("%d", i)), collapsed));
    }
    col->Child(inner);
    return col;
}

static El* SidebarBand(Ctx* cx, const ArenaVec<El*>& children, bool selected,
                       Listener onClick, Str id, const Style& style,
                       uint32_t styleSet, ElRefiner refiner = {}) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    El* row = Div(a)
                  ->FlexRowDir(cx->app)
                  ->W(kFill)
                  // gap_2 / p_2
                  ->Gap(Rems(cx, 0.5f))
                  ->Pad(Rems(cx, 0.5f))
                  ->ItemsCenter()
                  ->JustifyBetween()
                  ->Radius(th.radius)
                  ->HoverBg(th.tokens.sidebarAccent)
                  ->HoverFg(th.sidebarAccentFg);
    StyleApplyFields(&row->style, style, styleSet);
    refiner.Apply(row);
    if (selected) {
        row->Bg(th.tokens.sidebarAccent)->Fg(th.sidebarAccentFg);
    }
    for (int i = 0; i < len(children); i++) {
        row->Child(children[i]);
    }
    return BindClick(row, id, onClick);
}

El* SidebarHeader::IntoEl() {
    return SidebarBand(cx, children, selected, onClick, StrL("sidebar-header"),
                       style, styleSet, refiner);
}

El* SidebarFooter::IntoEl() {
    // Footer's Styled/InteractiveElement implementation belongs to `base`,
    // which the themed outer row wraps as one child upstream.
    El* base = Div(a)->FlexRowDir(cx->app)->Gap(Rems(cx, 0.5f))->W(kFill);
    StyleApplyFields(&base->style, style, styleSet);
    refiner.Apply(base);
    for (int i = 0; i < len(children); i++) {
        base->Child(children[i]);
    }
    if (onClick.IsValid()) {
        BindClick(base, StrL("sidebar-footer-base"), onClick);
    }
    ArenaVec<El*> one;
    one.Append(a, base);
    return SidebarBand(cx, one, selected, {}, StrL("sidebar-footer"), {}, 0);
}

SidebarToggleButton* SidebarToggleButton::New(Ctx* cx) {
    Arena* a = cx->a;
    SidebarToggleButton* b = ArenaNew<SidebarToggleButton>(a);
    b->a = a;
    b->cx = cx;
    return b;
}
SidebarToggleButton* SidebarToggleButton::Collapsed(bool v) {
    collapsed = v;
    return this;
}
SidebarToggleButton* SidebarToggleButton::WithSide(Side v) {
    side = v;
    return this;
}
SidebarToggleButton* SidebarToggleButton::OnClick(Listener fn) {
    onClick = fn;
    return this;
}
SidebarToggleButton* SidebarToggleButton::AccessibilityLabel(Str v) {
    accessibilityLabel = v;
    return this;
}
SidebarToggleButton* SidebarToggleButton::AccessibilityId(Str value) {
    accessibilityId = value;
    return this;
}

El* SidebarToggleButton::IntoEl() {
    IconName icon;
    if (collapsed) {
        icon = SideIsLeft(SidebarPhysicalSide(side, cx->app))
                   ? IconName::PanelLeftOpen
                   : IconName::PanelRightOpen;
    } else {
        icon = SideIsLeft(SidebarPhysicalSide(side, cx->app))
                   ? IconName::PanelLeftClose
                   : IconName::PanelRightClose;
    }
    Button* btn = Button::New(cx, StrL("collapse"))
                      ->Icon(icon)
                      ->Ghost()
                      ->WithSize(UiSize::Small)
                      ->AriaExpanded(!collapsed)
                      ->OnClick(onClick);
    if (accessibilityLabel.s) {
        btn->AccessibilityLabel(accessibilityLabel);
    }
    return btn->AccessibilityId(accessibilityId)->IntoEl();
}

Sidebar* Sidebar::New(Ctx* cx, Str id) {
    Arena* a = cx->a;
    Sidebar* s = ArenaNew<Sidebar>(a);
    s->a = a;
    s->cx = cx;
    s->id = id;
    return s;
}
Sidebar* Sidebar::WithSide(Side v) {
    side = v;
    return this;
}
Sidebar* Sidebar::Collapsible(SidebarCollapsible v) {
    collapsible = v;
    return this;
}
Sidebar* Sidebar::Collapsible(bool v) {
    collapsible = v ? SidebarCollapsible::Icon : SidebarCollapsible::None;
    return this;
}
Sidebar* Sidebar::Collapsed(bool v) {
    collapsed = v;
    return this;
}
Sidebar* Sidebar::Header(El* e) {
    header = e;
    return this;
}
Sidebar* Sidebar::Header(SidebarHeader* e) {
    return Header(e ? e->IntoEl() : nullptr);
}
Sidebar* Sidebar::Footer(El* e) {
    footer = e;
    return this;
}
Sidebar* Sidebar::Footer(SidebarFooter* e) {
    return Footer(e ? e->IntoEl() : nullptr);
}
Sidebar* Sidebar::Child(SidebarGroup* group) {
    if (group) {
        groups.Append(a, group);
        content.Append(a, SidebarItem::From(group));
    }
    return this;
}
Sidebar* Sidebar::Child(SidebarMenu* menu) {
    return Child(SidebarItem::From(menu));
}
Sidebar* Sidebar::Child(SidebarMenuItem* item) {
    return Child(SidebarItem::From(item));
}
Sidebar* Sidebar::Child(SidebarItem item) {
    if (item.IsValid()) {
        content.Append(a, item);
    }
    return this;
}
Sidebar* Sidebar::W(float px) {
    width = px;
    style.width = px;
    styleSet |= StyleFieldWidth;
    return this;
}
Sidebar* Sidebar::Refine(const Style& v, uint32_t fields) {
    StyleApplyFields(&style, v, fields);
    styleSet |= fields;
    if ((fields & StyleFieldWidth) && v.width > 0) {
        width = v.width;
    }
    return this;
}

SidebarLayout SidebarLayoutFor(SidebarCollapsible collapsible, bool collapsed,
                               float expandedWidth, Side side) {
    SidebarLayout out;
    // A collapsible of None ignores the flag entirely.
    bool isCollapsed = collapsed && collapsible != SidebarCollapsible::None;
    bool hasWidth = expandedWidth > 0;
    switch (collapsible) {
        case SidebarCollapsible::None:
            break;
        case SidebarCollapsible::Icon:
            if (hasWidth) {
                out.wrapper = SidebarWrapperKind::Animated;
                out.wrapperWidth =
                    isCollapsed ? kSidebarCollapsedWidth : expandedWidth;
            }
            break;
        case SidebarCollapsible::Offcanvas:
            if (hasWidth) {
                out.wrapper = SidebarWrapperKind::Animated;
                out.wrapperWidth = isCollapsed ? 0.f : expandedWidth;
            } else if (isCollapsed) {
                out.wrapper = SidebarWrapperKind::Static;
                out.wrapperWidth = 0;
            }
            break;
    }
    // Offcanvas on the left and everything else on the right: the side the
    // content is pinned to while the width changes under it.
    out.alignChildToEnd = collapsible == SidebarCollapsible::Offcanvas
                              ? SideIsLeft(side)
                              : !SideIsLeft(side);
    out.iconCollapsed = isCollapsed && collapsible == SidebarCollapsible::Icon;
    out.offcanvasCollapsed =
        isCollapsed && collapsible == SidebarCollapsible::Offcanvas;
    return out;
}

El* Sidebar::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    // SidebarLayout::new says what the mode and the flag come to: the width
    // the wrapper takes, which rendering the rows use, and which end the
    // content is pinned to.
    float expandedWidth = (styleSet & StyleFieldWidth)
                              ? (style.width > 0 ? style.width : 0.f)
                              : width;
    Side physicalSide = SidebarPhysicalSide(side, cx->app);
    SidebarLayout layout =
        SidebarLayoutFor(collapsible, collapsed, expandedWidth, physicalSide);
    bool iconCollapsed = layout.iconCollapsed;
    // EffectTransition::width over SIDEBAR_TRANSITION_DURATION: the box around
    // the sidebar takes the width and clips, while the sidebar inside keeps
    // its own — which is what slides the content out of view rather than
    // squeezing it. The end the content is pinned to is what decides which way
    // it goes.
    float wrapW = layout.wrapperWidth;
    if (layout.wrapper == SidebarWrapperKind::Animated) {
        Motion motion = MotionNew(kSidebarMotionMs).Ease(EaseInOutCubic);
        wrapW = MotionValue(cx, MotionId(id, StrL("sidebar-width")),
                            layout.wrapperWidth, motion);
    }
    // render_child: the sidebar is still built while it is on its way out, and
    // only dropped once there is no room left to show it in.
    if (layout.offcanvasCollapsed && wrapW <= 0.5f) {
        return Div(a)->W(0)->H(kFill)->Shrink0();
    }
    // The sidebar's own width is the one it is heading for, so its rows are
    // laid out at their final size while the wrapper reveals them.
    float natural = iconCollapsed ? kSidebarCollapsedWidth : width;

    // The sidebar names itself, and the groups under it are named by their
    // place in it.
    IdScope scope(cx, id);
    El* root = Div(a)
                   ->Id(id)
                   ->FlexCol()
                   ->Shrink0()
                   ->W(natural)
                   ->H(kFill)
                   ->ClipX()
                   ->ClipY()
                   ->Bg(th.sidebar)
                   ->Fg(th.sidebarFg);
    if (SideIsLeft(physicalSide)) {
        root->BorderR(1, th.sidebarBorder);
    } else {
        root->BorderL(1, th.sidebarBorder);
    }
    // Sidebar clears caller padding before refine_style. The C++ Style is a
    // field mask rather than Option<Edge>, so omitting that bit is the same
    // reset. Every other Styled field is retained. The refinement follows
    // the side border upstream, so callers may replace that border too.
    StyleApplyFields(&root->style, style, styleSet & ~StyleFieldPad);
    if (refiner.IsSet()) {
        Edges pad = root->style.pad;
        refiner.Apply(root);
        root->style.pad = pad;
    }
    if (iconCollapsed) {
        root->W(kSidebarCollapsedWidth);
    }
    // The rem steps the bands are spaced by: _2 and _3.
    float r2 = Rems(cx, 0.5f);
    float r3 = Rems(cx, 0.75f);
    if (iconCollapsed) {
        root->Gap(r2);
    }
    if (header) {
        El* box = Div(a)->FlexRowDir(cx->app)->W(kFill)->Gap(r2);
        if (iconCollapsed) {
            box->PadT(r2)->PadX(r2);
        } else {
            box->PadT(r3)->PadX(r3);
        }
        box->Child(header);
        root->Child(box);
    }
    El* body = Div(a)->FlexCol()->W(kFill)->Flex1()->MinH(0);
    El* inner = Div(a)->FlexCol()->W(kFill)->Shrink0();
    if (iconCollapsed) {
        inner->Pad(r2);
    } else {
        inner->PadX(r3);
    }
    Entity<SidebarKeyboard> keyboardEntity = KeyedEntity<SidebarKeyboard>(
        cx, KeyedName(cx, StrL("sidebar-keyboard")));
    SidebarKeyboard* keyboard = keyboardEntity.Get(cx);
    if (keyboard) SidebarKeyboardBegin(keyboard, len(this->content));
    for (int i = 0; i < len(this->content); i++) {
        // The groups are rows of a `list(..)` in Rust, which has no gap of
        // its own: `pt_3` on the first and `pb_3` on the last are the whole
        // of the spacing around them, and two groups touch. `inner`'s
        // `gap_y_3` never applies, since the list is its only child.
        SidebarDrawFrame draw;
        if (keyboard) {
            SidebarKeyboardDrawBegin(keyboard, i);
            draw.kb = keyboard;
            draw.entity = keyboardEntity;
            draw.outer = gSidebarDraw;
            gSidebarDraw = &draw;
        }
        El* box = Div(a)->FlexCol()->W(kFill)->Child(this->content[i].Render(
            cx, StrDup(a, fmt("%d", i)), iconCollapsed));
        if (keyboard) {
            gSidebarDraw = draw.outer;
            SidebarKeyboardDrawEnd(keyboard, cx);
        }
        if (i == 0) {
            box->PadT(r3);
        }
        if (i + 1 == len(this->content)) {
            box->PadB(r3);
        }
        inner->Child(box);
    }
    Entity<SidebarScrollState> scrollState = KeyedEntity<SidebarScrollState>(
        cx, KeyedName(cx, StrL("sidebar-content-scroll")));
    SidebarScrollState* scroll = scrollState.Get(cx);
    Listener onScroll = ListenTo(scrollState, &SidebarScrollState::OnScroll);
    El* viewport = gpui::Scrollbar::Vertical(cx, StrL("sidebar-content-scroll"),
                                             scroll ? scroll->y : 0, onScroll)
                       ->W(kFill)
                       ->H(kFill)
                       ->Child(inner);
    if (scroll) {
        viewport->prePaint = SidebarRevealInViewport;
        viewport->customUser = scroll;
    }
    Entity<ScrollBounceMetrics> met =
        ScrollBounceMetricsEntity(cx, StrL("sidebar-content-scroll"), true);
    ScrollBounceMetrics* m = met.Get(cx);
    if (m) {
        m->offset = scroll ? scroll->y : 0;
        viewport = ScrollBounce::New(cx, StrL("sidebar-bounce"),
                                     PositiveScrollHandle(&m->slot), viewport)
                       ->Measure(&m->slot)
                       ->OnScroll(onScroll)
                       ->IntoEl();
        viewport->W(kFill)->H(kFill);
    }
    body->Child(viewport);
    root->Child(body);
    if (footer) {
        El* box = Div(a)->FlexRowDir(cx->app)->W(kFill)->PadX(
            iconCollapsed ? r2 : r3);
        if (iconCollapsed) {
            box->PadT(r2);
        }
        box->PadB(r3);
        box->Child(footer);
        root->Child(box);
    }
    if (layout.wrapper == SidebarWrapperKind::None) {
        return root;
    }
    if (layout.wrapper == SidebarWrapperKind::Static) {
        return Div(a)
            ->FlexRowDir(cx->app)
            ->W(layout.wrapperWidth)
            ->H(kFill)
            ->Shrink0()
            ->ClipX();
    }
    // sidebar_wrapper: a clipping box of the animated width, with the sidebar
    // pinned to whichever end it slides from. At rest it is exactly the
    // sidebar's own width, so nothing moves that was not moving anyway.
    El* wrapper =
        Div(a)->FlexRowDir(cx->app)->W(wrapW)->H(kFill)->Shrink0()->ClipX();
    if (layout.alignChildToEnd) {
        wrapper->JustifyEnd();
    }
    return wrapper->Child(root);
}

} // namespace component
} // namespace gpui
