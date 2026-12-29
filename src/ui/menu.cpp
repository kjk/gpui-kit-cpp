#include "ui/menu.h"
#include "base/layout_direction.h"
#include "base/actions.h"
#include "base/focus_trap.h"
#include "base/popup.h"
#include "base/positioner.h"
#include "base/scrollable_mask.h"
#include "base/text_selection.h"
#include "base/tooltip.h"
#include "gpui/keymap.h"
#include "gpui/platform.h"
#include "ui/kbd.h"
#include "ui/styled.h"
#include "ui/window_border.h"
#include "ui/window_ext.h"

namespace gpui {

namespace component {

namespace popup_menu {
void init() {
    PopupMenuInitKeys();
}
} // namespace popup_menu

Str AppMenuBarContext() {
    return StrL("AppMenuBar");
}

namespace app_menu_bar {
void init() {
    static uint32_t bound = 0;
    if (bound == KeymapGeneration()) {
        return;
    }
    bound = KeymapGeneration();
    const char* context = "AppMenuBar";
    KeyBinding bindings[] = {
        {"escape", action::Cancel(), context},
        {"left", action::SelectLeft(), context},
        {"right", action::SelectRight(), context},
        {"down", action::SelectDown(), context},
        {"up", action::SelectUp(), context},
        {"enter", action::Confirm(), context},
    };
    KeymapBind(bindings, (int)(sizeof(bindings) / sizeof(bindings[0])));
}

} // namespace app_menu_bar

Entity<PopupMenuState> PopupMenuStateFor(Ctx* cx, Str id) {
    return KeyedEntity<PopupMenuState>(cx, KeyedName(cx, id));
}

PopupMenu* PopupMenu::New(Ctx* cx, Str id) {
    return New(cx, id, PopupMenuStateFor(cx, id));
}

PopupMenu* PopupMenu::New(Ctx* cx, Str id, Entity<PopupMenuState> state) {
    Arena* a = cx->a;
    PopupMenu* m = ArenaNew<PopupMenu>(a);
    m->a = a;
    m->cx = cx;
    m->id = id;
    m->state = state;
    return m;
}

static MenuItem* MenuAdd(PopupMenu* m, PopupMenuItem kind) {
    MenuItem fresh;
    fresh.kind = kind;
    if (!m->items.Append(m->a, fresh)) {
        return nullptr;
    }
    return &m->items[len(m->items) - 1];
}

PopupMenu* PopupMenu::Menu(Str label, IconName icon) {
    MenuItem* it = MenuAdd(this, MenuItemKind::Item);
    if (it) {
        it->label = label;
        it->icon = icon;
    }
    return this;
}
PopupMenu* PopupMenu::Menu(Str label, component::Icon* icon) {
    MenuItem* it = MenuAdd(this, MenuItemKind::Item);
    if (it) {
        it->label = label;
        MenuItemSetIcon(it, icon);
        if (icon) {
            it->iconSize = icon->size;
            it->hasIconSize = icon->hasSize;
            it->iconColor = icon->color;
            it->hasIconColor = icon->hasColor;
        }
    }
    return this;
}
PopupMenu* PopupMenu::MenuWithCheck(Str label, bool checked) {
    MenuItem* it = MenuAdd(this, MenuItemKind::Item);
    if (it) {
        it->label = label;
        it->checked = checked;
        it->checkable = true;
    }
    return this;
}
PopupMenu* PopupMenu::MenuWithKbd(Str label, Str kbd) {
    MenuItem* it = MenuAdd(this, MenuItemKind::Item);
    if (it) {
        it->label = label;
        it->kbd = kbd;
    }
    return this;
}
PopupMenu* PopupMenu::Link(Str label, Str href, IconName icon) {
    MenuItem* it = MenuAdd(this, MenuItemKind::Item);
    if (it) {
        it->label = label;
        it->icon = icon;
        it->isLink = true;
        it->href = href;
    }
    return this;
}
PopupMenu* PopupMenu::Separator() {
    // Rust ignores a leading separator and coalesces consecutive ones.
    if (len(items) == 0 || items[len(items) - 1]
                                   .kind == MenuItemKind::Separator) {
        return this;
    }
    MenuAdd(this, MenuItemKind::Separator);
    return this;
}
PopupMenu* PopupMenu::Label(Str label) {
    MenuItem* it = MenuAdd(this, MenuItemKind::Label);
    if (it) {
        it->label = label;
    }
    return this;
}
PopupMenu* PopupMenu::Element(El* el) {
    MenuItem* it = MenuAdd(this, PopupMenuItem::ElementItem);
    if (it) {
        it->element = el;
    }
    return this;
}
PopupMenu* PopupMenu::ItemAccessibilityLabel(Str label) {
    if (len(items) > 0) {
        MenuItem& item = items[len(items) - 1];
        if (item.kind == MenuItemKind::ElementItem) {
            item.accessibilityLabel = label;
        }
    }
    return this;
}
bool MenuItem::IsMenuItem() const {
    return kind != MenuItemKind::Separator && kind != MenuItemKind::Label;
}

Str MenuItem::A11yLabel() const {
    if (kind == MenuItemKind::Separator) return {};
    return kind == MenuItemKind::ElementItem ? accessibilityLabel : label;
}
PopupMenu* PopupMenu::Submenu(Str label, PopupMenu* menu) {
    MenuItem* it = MenuAdd(this, PopupMenuItem::Submenu);
    if (it) {
        it->label = label;
        it->submenu = menu;
        PopupMenuState* child =
            menu && state.IsValid() ? menu->state.Get(cx) : nullptr;
        if (child) {
            child->parent = state;
        }
    }
    return this;
}
PopupMenu* PopupMenu::AccessibilityLabel(Str label) {
    accessibilityLabel = label;
    return this;
}
PopupMenu* PopupMenu::AccessibilityId(Str value) {
    accessibilityId = value;
    return this;
}
PopupMenu* PopupMenu::Disabled(bool v) {
    if (len(items) > 0) {
        items[len(items) - 1].disabled = v;
    }
    return this;
}
PopupMenu* PopupMenu::Danger() {
    if (len(items) > 0) {
        MenuItem& item = items[len(items) - 1];
        if (item.kind == MenuItemKind::Item) {
            item.danger = true;
        }
    }
    return this;
}

PopupMenu* PopupMenu::Checked(bool v) {
    if (len(items) > 0) {
        items[len(items) - 1].checked = v;
    }
    return this;
}
PopupMenu* PopupMenu::Icon(IconName v) {
    if (len(items) > 0) {
        MenuItem& it = items[len(items) - 1];
        it.icon = v;
        it.iconPath = {};
        it.iconSvg = {};
        it.hasIconSize = false;
        it.hasIconColor = false;
    }
    return this;
}
PopupMenu* PopupMenu::ActionContext(const char* ctx) {
    actionContext = ctx;
    return this;
}

PopupMenu* PopupMenu::MenuWithAction(Str label, uint32_t action, int64_t arg) {
    Menu(label);
    return Action(action, arg);
}

PopupMenu* PopupMenu::Action(uint32_t action, int64_t arg) {
    if (len(items) > 0) {
        MenuItem* it = &items[len(items) - 1];
        it->action = action;
        it->actionArg = arg;
    }
    return this;
}

PopupMenu* PopupMenu::OnClick(Listener l) {
    if (len(items) > 0) {
        items[len(items) - 1].onClick = l;
    }
    return this;
}

PopupMenu* PopupMenu::Kbd(Str v) {
    if (len(items) > 0) {
        items[len(items) - 1].kbd = v;
    }
    return this;
}
PopupMenu* PopupMenu::WithSize(UiSize s) {
    size = s;
    return this;
}
PopupMenu* PopupMenu::MinW(float v) {
    minW = v;
    return this;
}
PopupMenu* PopupMenu::MaxH(float v) {
    maxH = v;
    return this;
}
PopupMenu* PopupMenu::MaxW(float v) {
    maxW = v;
    return this;
}
PopupMenu* PopupMenu::Scrollable(bool v) {
    scrollable = v;
    return this;
}
PopupMenu* PopupMenu::SetOpensOnCheckedItem(bool v) {
    opensOnCheckedItem = v;
    return this;
}
PopupMenu* PopupMenu::SetPicker() {
    isPicker = true;
    return this;
}
PopupMenu* PopupMenu::CheckSide(Side s) {
    checkSide = s;
    return this;
}
PopupMenu* PopupMenu::Filterable(bool v) {
    filterable = v;
    return this;
}
PopupMenu* PopupMenu::ExternalLinkIcon(bool v) {
    externalLinkIcon = v;
    return this;
}

static bool MenuItemClickable(const MenuItem& item) {
    return item.kind != PopupMenuItem::Separator &&
           item.kind != PopupMenuItem::Label && !item.disabled;
}

bool PopupMenu::HasEnabledItems() const {
    for (const MenuItem& item : items) {
        if (MenuItemClickable(item)) return true;
    }
    return false;
}

// The focus a row's action is dispatched from. An action context sends it to
// the focus the menu took; a submenu walks up to a parent that parked one, so
// the root's focus wins. No context leaves the handle invalid, and confirm
// dispatches from whatever the menu is holding. The key and the click both
// read the handle off the row, so this is the only place it is decided.
static FocusHandle MenuActionFocus(PopupMenuState* s, Ctx* cx,
                                   const char* actionContext) {
    FocusHandle target = {};
    if (!actionContext || !s || !cx) {
        return target;
    }
    target = s->previousFocus;
    Entity<PopupMenuState> parent = s->parent;
    while (parent.IsValid()) {
        PopupMenuState* up = parent.Get(cx);
        if (!up) {
            break;
        }
        if (up->previousFocus.IsValid()) {
            target = up->previousFocus;
        }
        parent = up->parent;
    }
    return target;
}

static void OnPopupLinkClick(PopupMenuState* state, Ctx* cx, const ClickEvent*,
                             int64_t hrefPtr) {
    const Str* href = (const Str*)hrefPtr;
    if (href && href->s) {
        OpenUrl(*href);
    }
    // A link has its own handler rather than an action. Dismiss the menu
    // chain without reporting one of the caller's action indexes.
    PopupMenuDismissAll(state, cx);
}

// A row the filter keeps: its label has the text, or it opens a submenu
// with a row that does. Separators and headings go while filtering.
static bool MenuItemMatches(const MenuItem& it, Str f) {
    if (it.kind == MenuItemKind::Separator || it.kind == MenuItemKind::Label) {
        return false;
    }
    if (it.label.s && StrContainsI(it.label, f)) {
        return true;
    }
    if (it.submenu) {
        for (const MenuItem& child : it.submenu->items) {
            if (MenuItemMatches(child, f)) {
                return true;
            }
        }
    }
    return false;
}

// What a submenu row hands its menu: nothing when its own label matched,
// so every row under it shows.
static Str MenuSubmenuFilter(const MenuItem& it, Str f) {
    if (len(f) == 0 || (it.label.s && StrContainsI(it.label, f))) {
        return {};
    }
    return f;
}

static El* PopupMenuFilterRow(Ctx* cx, Arena* a, Str f) {
    const Theme& th = ThemeNow(cx->app);
    float icon = UiIconPx(cx, UiSize::XSmall);
    El* text = Div(a)->FlexRowDir(cx->app)->Flex1()->MinW(0)->ItemsCenter();
    if (len(f) == 0) {
        text->Child(
            TextEl(a, StrL("Type to filter"))->Font(12)->Fg(th.mutedFg));
    } else {
        text->Child(TextEl(a, f)->Font(12)->Fg(th.foreground)->Truncate());
        text->Child(
            Div(a)->W(1)->H(Rems(cx, 0.875f))->Shrink0()->Bg(th.foreground));
    }
    El* row = Div(a)
                  ->FlexRowDir(cx->app)
                  ->W(kFill)
                  ->H(Rems(cx, 1.5f))
                  ->PadX(Rems(cx, 0.75f))
                  ->Gap(Rems(cx, 0.375f))
                  ->ItemsCenter()
                  ->Child(IconEl(a, IconName::Search, icon)->Fg(th.mutedFg))
                  ->Child(text);
    return Div(a)->FlexCol()->W(kFill)->Child(row)->Child(
        Div(a)->W(kFill)->H(1)->Bg(th.border));
}

static bool PopupMenuHasIcon(const MenuItem& item) {
    return item.icon != IconName::None || item.iconSvg.s || item.iconPath.s ||
           item.hasIconSize;
}

static float PopupMenuItemIconSize(const MenuItem& item, float fallback) {
    return item.hasIconSize ? item.iconSize : fallback;
}

// The width IntoEl assigns, which is also the width a submenu is measured
// by before it has been drawn (popup_menu.rs update_submenu_menu_anchor).
static float PopupMenuWidth(Ctx* cx, PopupMenu* menu) {
    if (!menu) {
        return 0;
    }
    bool leftGutter = false;
    for (const MenuItem& it : menu->items) {
        if (PopupMenuHasIcon(it) ||
            (SideIsLeft(menu->checkSide) && it.checked)) {
            leftGutter = true;
        }
    }
    float menuW = menu->minW > 0 ? menu->minW : Rems(cx, 8.f);
    float icon = UiIconPx(cx, UiSize::XSmall);
    float gap = Rems(cx, 0.25f);
    float kbdPadX = Rems(cx, 0.25f);
    float kbdMinW = Rems(cx, 1.25f);
    if (cx->win) {
        for (const MenuItem& it : menu->items) {
            if (!it.label.s || it.kind == MenuItemKind::Separator) {
                continue;
            }
            // text_sm / text_xs. Border + item-list padding (p_1) + row
            // padding (0.5rem on each side).
            Size label =
                MeasureText(&cx->win->paint, it.label, Rems(cx, 0.875f), 0);
            float need = 2 + Rems(cx, 0.5f) + Rems(cx, 1.f) + label.w;
            if (leftGutter) {
                need += PopupMenuItemIconSize(it, icon) + gap;
            }
            if (it.kbd.s) {
                Size key =
                    MeasureText(&cx->win->paint, it.kbd, Rems(cx, 0.75f), 0);
                float kbdW = key.w + kbdPadX * 2;
                need += (kbdW > kbdMinW ? kbdW : kbdMinW) + gap;
            }
            if ((!SideIsLeft(menu->checkSide) && it.checked) || it.submenu ||
                (it.isLink && menu->externalLinkIcon)) {
                need += icon + gap;
            }
            if (need > menuW) {
                menuW = need;
            }
        }
    }
    // max_w(rems(31.25)): 500px at the default 16px rem.
    float maxW = menu->maxW > 0 ? menu->maxW : Rems(cx, 31.25f);
    if (menuW > maxW) {
        menuW = maxW;
    }
    return menuW;
}

static void PopupMenuSubmenuPlaced(void* data, AnchoredPosition placed,
                                   Bounds target) {
    auto* submenu = (PopupMenuState*)data;
    submenu->side = PopupMenuSideOf(placed.bounds, target);
}

// Labels and kinds, in order. A checked flag is not part of it: toggling a
// row is not a new list. Two lists that build the same rows share a key, so
// an ordinary frame does not restart the scroll.
static uint64_t MenuScrollItemsKey(const ArenaVec<MenuItem>& items) {
    uint64_t h = 14695981039346656037ull;
    for (int i = 0; i < len(items); i++) {
        const MenuItem& it = items[i];
        h ^= (uint64_t)it.kind;
        h *= 1099511628211ull;
        for (int c = 0; c < len(it.label); c++) {
            h ^= (uint8_t)it.label.s[c];
            h *= 1099511628211ull;
        }
        h ^= 0x1f;
        h *= 1099511628211ull;
    }
    return h;
}

// popup_menu.rs rebuild: the measurements went with the items, so a checked
// item in the new content is scrolled to even if the old content spent the
// frames. The first list is the open, which already has a fresh budget.
static void PopupMenuNoteRebuiltItems(PopupMenuState* s,
                                      const ArenaVec<MenuItem>& items) {
    if (!s) {
        return;
    }
    uint64_t key = MenuScrollItemsKey(items);
    if (s->scrollItemsNoted && s->scrollItemsKey == key) {
        return;
    }
    bool first = !s->scrollItemsNoted;
    s->scrollItemsNoted = true;
    s->scrollItemsKey = key;
    if (first) {
        return;
    }
    s->scrollToCheckedFrames = 4;
    s->highlightsCheckedItem = true;
    VecClear(s->itemBounds);
}

// Highlight the checked item as a picker opens, so the arrow keys move from
// the current value.
static void PopupMenuHighlightChecked(PopupMenuState* s,
                                      const ArenaVec<MenuItem>& items,
                                      bool opensOnCheckedItem, bool isPicker) {
    if (!s || !s->highlightsCheckedItem) {
        return;
    }
    s->highlightsCheckedItem = false;
    if (!opensOnCheckedItem || !isPicker || s->selected >= 0) {
        return;
    }
    for (int i = 0; i < len(items); i++) {
        if (items[i].checked) {
            s->selected = i;
            return;
        }
    }
}

// Scroll a menu that overflows once, as it opens, so its checked item is the
// first one in view. The offset is the distance between the first item and
// the checked one, measured in the same frame, so it does not depend on
// where the menu was anchored. Items are measured while the frame paints,
// so until then this asks for another frame, up to four times.
static void PopupMenuScrollToChecked(PopupMenuState* s, Ctx* cx,
                                     const ArenaVec<MenuItem>& items) {
    if (!s || s->scrollToCheckedFrames == 0) {
        return;
    }
    int ix = -1;
    for (int i = 0; i < len(items); i++) {
        if (items[i].checked) {
            ix = i;
            break;
        }
    }
    if (ix <= 0) {
        s->scrollToCheckedFrames = 0;
        return;
    }
    bool ready = ix < len(s->itemBounds) && s->itemBounds.els[0].h > 0 &&
                 s->itemBounds.els[ix].h > 0 && s->scrollBounds.h > 0;
    if (!ready) {
        s->scrollToCheckedFrames--;
        if (cx && cx->win) {
            AppInvalidate(cx->win);
        }
        return;
    }
    float delta = s->itemBounds.els[ix].y - s->itemBounds.els[0].y;
    int last = len(s->itemBounds) - 1;
    float topPad = s->itemBounds.els[0].y - s->scrollBounds.y;
    float contentH = s->itemBounds.els[last].y + s->itemBounds.els[last].h +
                     topPad - s->scrollBounds.y;
    float maxScroll = contentH - s->scrollBounds.h;
    if (maxScroll < 0) {
        maxScroll = 0;
    }
    if (delta < 0) {
        delta = 0;
    }
    if (delta > maxScroll) {
        delta = maxScroll;
    }
    s->scrollY = delta;
    s->scrollToCheckedFrames = 0;
}

// scroll_handle.scroll_to_item: move only enough that the row sits inside
// the menu. A row above the view aligns with the top, one below with the
// bottom, and one already inside does not move. Item boxes are this frame's
// parents of the previous paint, so a box that has not been measured yet
// waits for another frame.
static void PopupMenuScrollSelectionIntoView(PopupMenuState* s, Ctx* cx,
                                             const bool* shown,
                                             const ArenaVec<MenuItem>& items) {
    if (!s || s->scrollToIx < 0) {
        return;
    }
    int want = s->scrollToIx;
    if (want >= len(items) || !shown[want]) {
        s->scrollToIx = -1;
        return;
    }
    int found = -1;
    int rendered = 0;
    for (int k = 0; k < len(items); k++) {
        if (!shown[k] ||
            (items[k].kind == MenuItemKind::Separator && k + 1 == len(items))) {
            continue;
        }
        if (k == want) {
            found = rendered;
        }
        rendered++;
    }
    bool ready = found >= 0 && found < len(s->itemBounds) &&
                 s->itemBounds.els[found].h > 0 && s->scrollBounds.h > 0 &&
                 len(s->itemBounds) > 0 && s->itemBounds.els[0].h > 0;
    if (!ready) {
        if (cx && cx->win) {
            AppInvalidate(cx->win);
        }
        return;
    }
    Bounds b = s->itemBounds.els[found];
    Bounds v = s->scrollBounds;
    float delta = 0;
    if (b.y < v.y) {
        delta = b.y - v.y;
    } else if (b.y + b.h > v.y + v.h) {
        delta = (b.y + b.h) - (v.y + v.h);
    }
    float painted =
        ScrollPainted(cx && cx->win ? &cx->win->paint : nullptr, s->scrollY);
    float next = delta != 0 ? painted + delta : s->scrollY;
    int last = len(s->itemBounds) - 1;
    float span = (s->itemBounds.els[last].y + s->itemBounds.els[last].h) -
                 s->itemBounds.els[0].y;
    float topPad = s->itemBounds.els[0].y + painted - v.y;
    if (topPad < 0) {
        topPad = 0;
    }
    float maxScroll = span + 2 * topPad - v.h;
    if (maxScroll < 0) {
        maxScroll = 0;
    }
    if (next < 0) {
        next = 0;
    }
    if (next > maxScroll) {
        next = maxScroll;
    }
    s->scrollY = next;
    s->scrollToIx = -1;
}

static const int kScrollableItemCount = 20;

// Distance kept between a menu and the window edge, as its popup keeps it.
static const float kMenuWindowMargin = kPopupWindowMargin;

// Distance kept between a submenu and the window edge.
static const float kSubmenuWindowMargin = 4;

// popup_menu.rs height_limit: the tallest the menu may be. Popups are fitted
// in the window here, so the room is the window's visible frame; Rust also has
// a menu shown beyond the window, which learns its room as it is drawn.
static float PopupMenuHeightLimit(Ctx* cx, const PopupMenu* menu,
                                  bool isSubmenu) {
    float preferred = menu->maxH;
    if (!cx->win || cx->win->paint.viewH <= 0) {
        return preferred > 0 ? preferred : Rems(cx, 28.125f);
    }
    float margin = isSubmenu ? kSubmenuWindowMargin : kMenuWindowMargin;
    float room = std::max(WindowVisibleFrame(cx->win).h - margin * 2, 0.f);
    if (preferred <= 0 && menu->scrollable) {
        preferred = std::min(cx->win->paint.viewH * 0.5f, Rems(cx, 28.125f));
    }
    return preferred > 0 ? std::min(preferred, room) : room;
}

El* PopupMenu::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    PopupMenuState* s = state.Get(cx);
    bool rootFilter = filterable && s && !s->parent.IsValid();
    Str f = rootFilter ? PopupMenuFilter(s) : filter;
    bool filtering = len(f) > 0;
    int nItems = len(items);
    // Menus with more items than this count as scrollable, whichever way they
    // were filled: they stop at half the window's height. Shorter ones grow as
    // tall as the window allows, unless the caller asked for Scrollable(true).
    if (nItems > kScrollableItemCount) {
        scrollable = true;
    }
    bool* shown = (bool*)Alloc(a, nItems + 1);
    bool anyShown = false;
    // Number visible items, excluding separators and group labels.
    int setSize = 0;
    for (int k = 0; k < nItems; k++) {
        shown[k] = !filtering || MenuItemMatches(items[k], f);
        anyShown |= shown[k];
        if (shown[k] && items[k].IsMenuItem()) {
            setSize++;
        }
    }
    int openSubmenu = s ? s->openSubmenu : -1;
    // Filled again below if a submenu of this menu is on screen. A hover
    // between frames reads the handle the last frame recorded.
    if (s) {
        s->submenuFocus = {};
    }
    // has_left_icon: the gutter exists only if some row needs it, so a menu
    // of plain labels is not indented for nothing.
    bool leftGutter = false;
    for (const MenuItem& it : items) {
        if (PopupMenuHasIcon(it) || (SideIsLeft(checkSide) && it.checked)) {
            leftGutter = true;
        }
    }
    // min_w is a floor, not a fixed menu width. Shape the labels that are
    // present and let a context menu or submenu grow up to Rust's default
    // 31.25rem maximum. Custom rows in the story already carry an explicit
    // 250px minimum, so their own content fits within that floor.
    // `min_w(rems(8.))` unless the caller set one.
    // The rem lengths the rows below are built from: the icon and the gap
    // after it, and the kbd's padding and floor.
    // Unsized icons, checks and submenu chevrons use `.xsmall()`, size_3.
    float menuW = PopupMenuWidth(cx, this);
    float icon = UiIconPx(cx, UiSize::XSmall);
    float gap = Rems(cx, 0.25f);
    float kbdPadX = Rems(cx, 0.25f);
    float kbdMinW = Rems(cx, 1.25f);
    // Predict the side for a keyboard action before there is an open
    // submenu to draw. The drawn submenu uses its final laid-out width.
    if (s && cx->win) {
        float selfW = s->bounds.w > 0 ? s->bounds.w : menuW;
        float subW = selfW;
        int ix = s->selected >= 0 ? s->selected : s->openSubmenu;
        if (ix >= 0 && ix < len(items) && items[ix].submenu) {
            PopupMenu* child = items[ix].submenu;
            PopupMenuState* childState = child->state.Get(cx);
            float childW = childState && childState->bounds.w > 0
                               ? childState->bounds.w
                               : PopupMenuWidth(cx, child);
            if (childW > 0) {
                subW = childW;
            }
        }
        Bounds room = WindowVisibleFrame(cx->win);
        bool openLeft = LayoutIsRtl(cx->app)
                            ? s->bounds.x - room.x >= subW
                            : s->bounds.Right() + subW > room.Right();
        s->submenuSide = openLeft ? Side::Left : Side::Right;
    }
    // 1.25rem / 1.625rem: 20px / 26px at the default 16px rem.
    float itemH = Rems(cx, size == UiSize::Small ? 1.25f : 1.625f);
    // Rows sit the items list's p_1 inside the popup's corners. Small and
    // the default size share that inset and the popup's radius.
    float radius = ConcentricRadius(th.radius, Rems(cx, 0.25f));

    // The menu is placed out of flow, so it has no parent width to fill: its
    // own is the width Rust's min_w asks for. It does not clip: a submenu
    // hangs off the row it belongs to and reaches past the right edge, and a
    // box that clipped would cut it off. Rust clips the item list instead,
    // and only when the menu scrolls,
    // which is where the clip is below.
    // `popover_style`: a menu floats over the page, so it takes the one popup
    // surface rather than the window's. Both default themes give them the
    // same colour.
    // `v_flex().id("popup-menu")` over `v_flex().id("items")`. Upstream's
    // menu is a view, so rendering it pushes its identity and a bare
    // `popup-menu` is enough; the port has no entity to push, so the menu's
    // own name stands in for one.
    El* root = PopoverSurface(cx, Div(a)
                                      ->Id(id)
                                      ->Role(AccessibilityRole::Menu)
                                      ->AriaLabel(accessibilityLabel)
                                      ->AccessibilityId(accessibilityId)
                                      ->FlexCol()
                                      ->W(menuW));
    // The menu's own name, so a row is `("item", ix)` and two menus on one
    // page do not have to be told apart by their rows' spelling.
    root->Id(id);
    // .key_context(CONTEXT).track_focus(&self.focus_handle) and the
    // on_action handlers behind it. The menu is its own focus trap and the
    // only focusable inside it, so arming the trap while it is the deepest
    // menu on screen is `focus_handle.focus(window)` — and a submenu that
    // opens takes the focus off its parent, which is what makes escape close
    // one level at a time without anything walking the tree.
    PopupMenuInitKeys();
    // The handle the state owns — asked for once and kept, which is what lets
    // dismissal put focus back without the menu having to be found by name.
    // The trap is keyed on the same number, since a trap is the container the
    // focus is held inside.
    if (s && !s->focus.IsValid()) {
        s->focus = FocusHandleNew(cx);
    }
    FocusHandle focus = s ? s->focus : FocusHandle{};
    root->KeyContext(PopupMenuContext())->TrackFocus(focus)->TrapId(focus.id);
    if (s) {
        root->BoundsOut(&s->bounds)
            ->OnMouseUpOut(ListenTo(state, &PopupMenuState::OnPressOutside));
    }
    // A submenu that is only showing — hover selected its row — does not
    // take focus. Activation focuses the child, and this arms the trap
    // once that focus is already inside it. The root menu still arms
    // while none of its submenus is up.
    bool focusedHere = cx->win && FocusHandleContainsFocused(cx->win, focus);
    if (s && s->openSubmenu < 0 && (!s->parent.IsValid() || focusedHere)) {
        FocusTrapArm(cx->win, focus.id);
    }
    if (rootFilter) typeSelects = false;
    if (typeSelects) {
        root->OnKeyDown(ListenTo(state, &PopupMenuState::OnTypeSelect));
    }
    Listener onAction = ListenTo(state, &PopupMenuState::OnAction);
    root->OnAction(action::Confirm(), onAction)
        ->OnAction(action::Cancel(), onAction)
        ->OnAction(action::SelectUp(), onAction)
        ->OnAction(action::SelectDown(), onAction)
        ->OnAction(action::SelectFirst(), onAction)
        ->OnAction(action::SelectLast(), onAction)
        ->OnAction(action::SelectLeft(), onAction)
        ->OnAction(action::SelectRight(), onAction);
    // The rows, as the keyboard sees them. Rust's menu owns its items; here
    // they are the caller's, so what an action needs is copied across.
    // One focus for every action row: Enter and the click both confirm the
    // row, and confirm dispatches from this handle.
    FocusHandle actionFocus = MenuActionFocus(s, cx, actionContext);
    PopupMenuBeginRows(s);
    int firstShown = -1;
    for (int ri = 0; ri < nItems; ri++) {
        const MenuItem& it = items[ri];
        PopupMenuRow row;
        // Typing the start of a name highlights the row. A custom item is
        // found by the accessibility label it was given.
        if (it.element) {
            row.label = it.accessibilityLabel;
        } else if (it.kind == MenuItemKind::Item || it.submenu) {
            row.label = it.label;
        }
        row.clickable = MenuItemClickable(it) && shown[ri];
        if (row.clickable && firstShown < 0) {
            firstShown = ri;
        }
        row.submenu = it.submenu != nullptr;
        row.checkable = it.checkable && !it.submenu;
        if (it.submenu) {
            row.submenuState = it.submenu->state;
            row.submenuSelect = -1;
            Str childFilter = MenuSubmenuFilter(it, f);
            for (int k = 0; k < len(it.submenu->items); k++) {
                const MenuItem& child = it.submenu->items[k];
                if (!MenuItemClickable(child)) {
                    continue;
                }
                if (len(childFilter) > 0 &&
                    !MenuItemMatches(child, childFilter)) {
                    continue;
                }
                row.submenuSelect = k;
                break;
            }
        }
        row.link = it.isLink;
        row.href = it.href;
        row.handler = it.onClick;
        // A handler, a link and a submenu keep the paths they already have.
        // An action row has none of those, so confirm is what runs it.
        if (it.action && !it.onClick.IsValid() && !it.submenu &&
            !(it.isLink && it.href.s)) {
            row.action = it.action;
            row.actionArg = it.actionArg;
            row.actionFocus = actionFocus;
        }
        PopupMenuAddRow(s, row);
    }
    // A filter keeps a matching row selected, so Enter runs the first match.
    if (s && filtering) {
        int sel = s->selected;
        if (sel < 0 || sel >= len(s->rows) || !s->rows[sel].clickable) {
            s->selected = firstShown;
        }
    }
    PopupMenuNoteRebuiltItems(s, items);
    if (!filtering) {
        PopupMenuHighlightChecked(s, items, opensOnCheckedItem, isPicker);
    }
    int selected = s ? s->selected : -1;
    // p_1().gap_y_0p5()
    El* rows = Div(a)
                   ->Id(StrL("items"))
                   ->FlexCol()
                   ->W(kFill)
                   ->Pad(Rems(cx, 0.25f))
                   ->Gap(Rems(cx, 0.125f));
    float heightLimit =
        PopupMenuHeightLimit(cx, this, s && s->parent.IsValid());
    El* filterRow = nullptr;
    if (rootFilter) {
        filterRow = PopupMenuFilterRow(cx, a, f);
        // The filter row sits above the list and takes its share of the room.
        heightLimit = std::max(heightLimit - Rems(cx, 1.5f) - 1, 0.f);
    }
    // A menu that does not open on its checked item is left at the top.
    if (!filtering && opensOnCheckedItem) {
        PopupMenuScrollToChecked(s, cx, items);
    }
    PopupMenuScrollSelectionIntoView(s, cx, shown, items);
    int nRendered = 0;
    for (int k = 0; k < len(items); k++) {
        if (!shown[k] ||
            (items[k].kind == MenuItemKind::Separator && k + 1 == len(items))) {
            continue;
        }
        nRendered++;
    }
    if (s && len(s->itemBounds) != nRendered) {
        VecResize(s->itemBounds, nRendered);
    }
    rows->ClipY()
        ->MaxH(heightLimit)
        ->ScrollY(s ? s->scrollY : 0)
        ->ScrollFromPath()
        ->OnScroll(ListenTo(state, &PopupMenuState::OnScroll));
    if (s) {
        rows->BoundsOut(&s->scrollBounds);
    }
    Listener click = ListenTo(state, &PopupMenuState::OnItemClick, 0);
    Listener linkClick = ListenTo(state, &OnPopupLinkClick, 0);
    Listener hover = ListenTo(state, &PopupMenuState::OnItemHover, 0);
    Listener clearHover =
        ListenTo(state, &PopupMenuState::OnUnselectableHover, 0);
    Listener submenuClick = ListenTo(state, &PopupMenuState::OnSubmenuClick, 0);
    Listener submenuHover = ListenTo(state, &PopupMenuState::OnSubmenuHover, 0);
    int i = -1;
    int rendered = 0;
    int position = 0;
    for (const MenuItem& it : items) {
        i++;
        if (!shown[i]) {
            continue;
        }
        if (it.kind == MenuItemKind::Separator) {
            if (i + 1 == len(items)) {
                continue;
            }
            // A 2px row drawing a 1px line along its bottom. Square, so the
            // line does not depend on the menu radius. A scroll container
            // shrinks rows that allow it. my_0p5 and mx_neg_1 put air around
            // it and take it across the list's own padding.
            El* rule = Div(a)
                           ->H(2)
                           ->Shrink0()
                           ->MarginY(Rems(cx, 0.125f))
                           ->MarginX(-Rems(cx, 0.25f))
                           ->BorderB(1, th.border)
                           ->OnHover(ListenerArg(clearHover, i));
            if (s && rendered < len(s->itemBounds)) {
                rule->BoundsOut(&s->itemBounds.els[rendered]);
            }
            rendered++;
            rows->Child(rule);
            continue;
        }
        bool lit =
            selected == i && !it.disabled && it.kind != PopupMenuItem::Label;
        El* row = Div(a)
                      ->FlexRowDir(cx->app)
                      ->W(kFill)
                      ->MinH(itemH)
                      ->Shrink0() // Overflowing rows scroll, not shrink.
                      ->PadX(Rems(cx, 0.5f))
                      ->Gap(gap) // gap_x_1
                      ->ItemsCenter()
                      ->JustifyBetween()
                      ->Radius(radius)
                      // Buttons do this so a click does not start a selection,
                      // and so the arrow stays over the row instead of the
                      // I-beam of selectable text on the page the menu covers.
                      ->SuppressTextSelection();
        if (it.IsMenuItem()) {
            row->Role(AccessibilityRole::MenuItem)
                ->AriaLabel(it.A11yLabel())
                ->AriaPositionInSet(++position)
                ->AriaSizeOfSet(setSize)
                ->AriaSelected(lit)
                ->AriaActiveDescendant(lit)
                ->AriaDisabled(it.disabled)
                ->AriaToggled((it.checked || it.checkable)
                                  ? (it.checked ? AccessibilityToggled::True
                                                : AccessibilityToggled::False)
                                  : AccessibilityToggled::Unset);
        }
        bool danger = it.kind == MenuItemKind::Item && it.danger;
        if (lit) {
            row->Bg(danger ? Background(RgbaOpacity(th.danger, 0.12f))
                           : th.tokens.accent);
        }
        // `PopupMenuItem::Label(..) => this.disabled(true).cursor_default()`:
        // a heading is a disabled row, which is what makes it read lighter
        // than the rows under it. Nothing else about a Label differs — the
        // gutter keeps its width so the labels still line up.
        bool muted = it.disabled || it.kind == MenuItemKind::Label;
        Rgba fg = th.foreground;
        if (muted) {
            fg = th.mutedFg;
        } else if (danger) {
            fg = th.danger;
        }
        El* left = Div(a)
                       ->FlexRowDir(cx->app)
                       ->Flex1()
                       ->MinW(0)
                       ->Gap(gap)
                       ->ItemsCenter();
        bool truncateLabel = it.kind == MenuItemKind::Item || it.submenu;
        if (leftGutter) {
            if (PopupMenuHasIcon(it)) {
                Rgba iconFg = !danger && it.hasIconColor ? it.iconColor : fg;
                El* ic = IconEl(a, it.icon, PopupMenuItemIconSize(it, icon))
                             ->Fg(iconFg);
                if (it.iconSvg.s) {
                    ic->iconSvg = it.iconSvg;
                } else if (it.iconPath.s) {
                    ic->iconPath = it.iconPath;
                }
                left->Child(ic);
            } else if (SideIsLeft(checkSide) && it.checked) {
                left->Child(IconEl(a, IconName::Check, icon)->Fg(fg));
            } else {
                left->Child(Div(a)->W(icon)->H(icon)->Shrink0());
            }
        }
        if (it.element) {
            left->Child(it.element);
        } else {
            El* label = TextEl(a, it.label)->Font(14)->Fg(fg);
            if (truncateLabel) {
                label->Flex1()->MinW(0)->ClipX()->Truncate();
            } else {
                label->Wrap()->W(kFill);
            }
            left->Child(label);
        }
        row->Child(left);
        // What the row shows on the right: the string a caller set, or —
        // for a row that names an action — whatever the keymap has bound to
        // it, which is `Kbd::binding_for_action_in`.
        El* kbdEl = nullptr;
        if (it.kbd.s) {
            kbdEl = Kbd::New(cx, it.kbd)->Appearance(false)->IntoEl();
        } else if (it.action) {
            component::Kbd* k = nullptr;
            if (actionContext) {
                k = Kbd::ForAction(cx, it.action, actionContext);
            }
            if (!k && s && s->triggerFocus.IsValid()) {
                k = Kbd::ForActionAtFocus(cx, it.action, s->triggerFocus);
            }
            if (!k && s && s->previousFocus.IsValid()) {
                k = Kbd::ForActionAtFocus(cx, it.action, s->previousFocus);
            }
            if (!k && s && s->focus.IsValid()) {
                k = Kbd::ForActionAtFocus(cx, it.action, s->focus);
            }
            if (!k) {
                // A binding with no context applies on every dispatch path.
                k = Kbd::ForAction(cx, it.action, nullptr);
            }
            kbdEl = k ? k->Appearance(false)->IntoEl() : nullptr;
        }
        if (kbdEl) {
            // PopupMenu clears Kbd's background and border while retaining
            // its compact padding and minimum width.
            El* shortcut = Div(a)
                               // px_1 / py_0p5 / min_w_5
                               ->PadX(kbdPadX)
                               ->PadY(Rems(cx, 0.125f))
                               ->MinW(kbdMinW)
                               ->ItemsCenter()
                               ->JustifyCenter()
                               ->Child(kbdEl);
            if (truncateLabel) {
                shortcut->Shrink0();
            }
            row->Child(shortcut);
        }
        if (it.isLink && externalLinkIcon) {
            row->Child(IconEl(a, IconName::ExternalLink, Rems(cx, 0.75f))
                           ->Fg(th.mutedFg));
        }
        if (!SideIsLeft(checkSide) && it.checked) {
            row->Child(IconEl(a, IconName::Check, icon)->Fg(fg));
        }
        if (it.submenu) {
            row->Gap(Rems(cx, 0.5f))
                ->Child(IconEl(a, DirectionalChevron(cx->app, true), icon)
                            ->Fg(th.mutedFg)
                            ->Shrink0());
        }
        if (it.kind == PopupMenuItem::Label || it.disabled) {
            row->OnHover(ListenerArg(clearHover, i));
        }
        if (it.kind != PopupMenuItem::Label) {
            if (it.disabled) {
                row->PathId(StrDup(a, fmt("%d", i)));
            } else if (it.submenu) {
                BindClick(row, StrDup(a, fmt("%d", i)),
                          ListenerArg(submenuClick, i));
                row->OnHover(ListenerArg(submenuHover, i));
            } else if (it.isLink && it.href.s) {
                BindClick(row, StrDup(a, fmt("%d", i)),
                          ListenerArg(linkClick, (int64_t)&it.href));
                row->OnHover(ListenerArg(hover, i));
            } else {
                BindClick(row, StrDup(a, fmt("%d", i)), ListenerArg(click, i));
                // The action is on the row, and this click confirms it.
                // Confirm dispatches from MenuActionFocus — the focus this
                // used to attach with OnClickAction — so the hit must not
                // dispatch that action a second time after the listener.
                row->OnHover(ListenerArg(hover, i));
            }
        }
        if (it.submenu && openSubmenu == i) {
            // The submenu hangs off the row it belongs to, on the side the
            // menu opens towards. It is open because this row says so, so it
            // is this menu that escape inside it has to reach — Rust keeps
            // the same link as parent_menu.
            // A submenu with no context of its own uses the nearest parent's
            // for shortcut hints. Its own context still wins.
            if (!it.submenu->actionContext && actionContext) {
                it.submenu->actionContext = actionContext;
            }
            it.submenu->filter = MenuSubmenuFilter(it, f);
            if (!typeSelects) it.submenu->typeSelects = false;
            // A submenu of a menu that opens on its first item, such as a
            // context menu's, opens on its first item too.
            if (!opensOnCheckedItem) {
                it.submenu->opensOnCheckedItem = false;
            }
            if (isPicker) {
                it.submenu->SetPicker();
            }
            PopupMenuState* subState = it.submenu->state.Get(cx);
            if (subState && s) {
                subState->parent = state;
                subState->triggerFocus = s->triggerFocus;
                subState->open = true;
            }
            El* sub = it.submenu->IntoEl();
            if (!it.submenu->accessibilityLabel.s) {
                sub->AriaLabel(it.label);
            }
            if (s && subState && subState->focus.IsValid()) {
                s->submenuFocus = subState->focus;
            }
            Placement preferred =
                LayoutIsRtl(cx->app) ? Placement::Left : Placement::Right;
            PositionerAttachSide(sub, preferred,
                                 PopupMenuSubmenuOutsets(Rems(cx, 1.f)),
                                 kSubmenuWindowMargin);
            if (subState) {
                auto* hook = ArenaNew<AnchoredPlacedHook>(a);
                hook->fn = &PopupMenuSubmenuPlaced;
                hook->user = subState;
                sub->onPlaced = hook;
            }
            sub->Deferred(true);
            row->Child(sub);
        }
        if (s && rendered < len(s->itemBounds)) {
            row->BoundsOut(&s->itemBounds.els[rendered]);
        }
        rendered++;
        rows->Child(row);
    }
    if (rootFilter) {
        root->OnKeyDown(ListenTo(state, &PopupMenuState::OnFilterKey));
        root->Child(filterRow);
        if (!anyShown) {
            rows->Child(Div(a)
                            ->W(kFill)
                            ->MinH(itemH)
                            ->PadX(Rems(cx, 0.5f))
                            ->ItemsCenter()
                            ->Child(TextEl(a, StrL("No matches"))
                                        ->Font(14)
                                        ->Fg(th.mutedFg)));
        }
    }
    root->Child(rows);
    return root;
}

DropdownMenu* DropdownMenu::New(Ctx* cx, Str id) {
    Arena* a = cx->a;
    DropdownMenu* d = ArenaNew<DropdownMenu>(a);
    d->a = a;
    d->cx = cx;
    d->id = id;
    return d;
}
DropdownMenu* DropdownMenu::Trigger(El* e) {
    trigger = e;
    return this;
}
DropdownMenu* DropdownMenu::Menu(PopupMenu* m) {
    menu = m;
    return this;
}
DropdownMenu* DropdownMenu::AnchorRight(bool v) {
    anchorRight = v;
    return this;
}
DropdownMenu* DropdownMenu::AnchorAbove(bool v) {
    anchorAbove = v;
    return this;
}

El* DropdownMenu::IntoEl() {
    // The trigger and the open transition are named inside the dropdown, so
    // two dropdowns with the same local name are still two dropdowns.
    IdScope scope(cx, id);
    El* wrap = Div(a)->Id(id)->FlexCol();
    PopupMenuState* st = menu ? menu->state.Get(cx) : nullptr;
    if (menu) {
        menu->SetPicker();
    }
    if (st && !st->triggerFocus.IsValid()) {
        st->triggerFocus = FocusHandleNew(cx);
    }
    if (st) {
        // This handle only names the trigger's dispatch path. It never takes
        // focus and must not enter tab traversal.
        wrap->TrackFocus(st->triggerFocus)->TabStop(false);
    }
    if (trigger) {
        // The trigger opens and closes the menu it holds; a caller that wants
        // to know can subscribe to the menu itself.
        if (st) {
            // `self.base.child(self.trigger)`: Rust's Popup takes the trigger
            // as it is. It arrives with a name of its own -- a Button carries
            // the id its caller gave it -- and renaming it here threw that
            // away, so a caller's name never reached the tree. Only a trigger
            // that came without one is named, and `trigger` is the name its
            // place in the dropdown asks for.
            if (!trigger->clickId && !trigger->clickFromPath) {
                trigger->PathClick(StrL("trigger"));
            }
            // The menu as this frame has it goes with the handler, the way
            // Rust's Popover captures `open` at render time and hands it to
            // the trigger's press.
            trigger
                ->OnClick(ListenTo(menu->state, &PopupMenuState::OnTriggerClick,
                                   (int64_t)st->open));
        }
        wrap->Child(trigger);
    }
    if (menu && st && st->open) {
        // `anchored().anchor(TopLeft).snap_to_window_with_margin(px(8.))`:
        // every menu upstream is placed this way -- the dropdown menu through
        // Popover, the app menu bar and the context menu directly -- and
        // `anchored` clamps into the window rather than taking the other
        // side. `dropdown_positioner`, which does flip, is reached by the
        // three dropdowns and by nothing else.
        El* el = DropdownOpen(cx, menu->IntoEl(), MotionName(cx, StrL("open")));
        // popup.rs anchor_position: a Top* anchor hangs the menu from the
        // trigger's bottom edge, a Bottom* one stands it on the top edge.
        if (anchorAbove) {
            el->AnchorAbove(gap);
        } else {
            el->AnchorBelow(gap);
        }
        el->Deferred();
        el->style.anchorMargin = kMenuWindowMargin;
        if (anchorRight != LayoutIsRtl(cx->app)) {
            el->Right(0);
        } else {
            el->Left(0);
        }
        wrap->Child(el);
    }
    return wrap;
}

DropdownMenuPopover* DropdownMenuPopover::New(Ctx* cx, Str id) {
    Arena* a = cx->a;
    DropdownMenuPopover* d = ArenaNew<DropdownMenuPopover>(a);
    d->a = a;
    d->cx = cx;
    d->id = id;
    return d;
}

DropdownMenuPopover* DropdownMenuPopover::Anchor(gpui::Anchor value) {
    anchorRight =
        value == gpui::Anchor::TopRight || value == gpui::Anchor::BottomRight;
    anchorAbove = value == gpui::Anchor::BottomLeft ||
                  value == gpui::Anchor::BottomCenter ||
                  value == gpui::Anchor::BottomRight;
    return this;
}

ContextMenu* ContextMenu::New(Ctx* cx, Str id) {
    ContextMenuInitKeys();
    Arena* a = cx->a;
    ContextMenu* c = ArenaNew<ContextMenu>(a);
    c->a = a;
    c->cx = cx;
    c->id = id;
    c->state = ElementStateEntity<ContextMenuState>(
        cx, id, StrL("gpui::ContextMenuState"));
    return c;
}
ContextMenu* ContextMenu::Child(El* e) {
    child = e;
    return this;
}
ContextMenu* ContextMenu::Occlude(bool value) {
    occlude = value;
    return this;
}

ContextMenu* ContextMenu::Menu(PopupMenu* m) {
    menu = m;
    if (ContextMenuState* st = state.Get(cx)) {
        st->menu = m ? m->state : Entity<PopupMenuState>{};
        if (!st->triggerFocus.IsValid()) {
            st->triggerFocus = FocusHandleNew(cx);
        }
        if (PopupMenuState* menuState = st->menu.Get(cx)) {
            menuState->triggerFocus = st->triggerFocus;
        }
    }
    return this;
}

static bool ContextMenuOpenAt(ContextMenuState* self, Ctx* cx, float x, float y,
                              Bounds el) {
    PopupMenuState* menu = self->menu.Get(cx);
    if (!menu || (self->canOpen ? !self->canOpen(cx, self->openData, self->menu)
                                : self->empty)) {
        self->open = false;
        if (menu && menu->open) {
            PopupMenuDismiss(menu, cx);
        }
        return false;
    }
    // A context menu can open from the pointer or the focused trigger.
    // Hide its hover tip before the menu takes focus and draws underneath it.
    TooltipDismissForTrigger(cx->win,
                             ListenTo(Entity<ContextMenuState>{cx->self},
                                      &ContextMenuState::OnMouseDown));
    self->position = {x - el.x, y - el.y};
    self->windowPosition = {x, y};
    self->open = true;
    menu->x = self->position.x;
    menu->y = self->position.y;
    PopupMenuOpen(menu, cx);
    if (!menu->focus.IsValid()) {
        menu->focus = FocusHandleNew(cx);
    }
    // Keep the field's selection and ring while this menu has focus. The
    // caret stays with the field. An explicit action target would win; this
    // menu's target is the key context, so the press has to land in the field.
    InputState* field = cx->win ? cx->win->input : nullptr;
    if (field && field->focused && field->inputBounds.Contains({x, y})) {
        field->SetSelectionFocus(menu->focus);
    }
    // Focus before the menu's first frame, not while building it: a frame
    // reports one focused accessibility node, and the element that held
    // focus may already have claimed it by the time the menu is drawn.
    // Doing this on every frame used to pull focus back whenever the
    // application moved it off the open menu.
    FocusHandleFocus(cx->win, menu->focus);
    return true;
}

namespace menu {
uint32_t ShowContextMenu() {
    return ActionOf(StrL("menu::ShowContextMenu"));
}
} // namespace menu

void ContextMenuInitKeys() {
    static uint32_t bound = 0;
    if (bound == KeymapGeneration()) return;
    bound = KeymapGeneration();
    KeyBinding binding = {"shift-f10", menu::ShowContextMenu(), nullptr};
    KeymapBind(&binding, 1);
}

static bool ContextMenuOpenKeyboard(Ctx* cx, Entity<ContextMenuState> state,
                                    const Point* at) {
    ContextMenuState* context = state.Get(cx);
    if (!context || !cx->win || !WindowFocused(cx->win).IsValid()) return false;
    // The trigger must have painted in this window. This also keeps an
    // unpainted virtual row from opening a menu at its previous position.
    const Listener trigger = ListenTo(state, &ContextMenuState::OnMouseDown);
    const auto& hits = cx->win->paint.hits;
    for (int i = len(hits) - 1; i >= 0; i--) {
        const HitRect& hit = hits[i];
        if (hit.onMouseDown.view != state.id ||
            hit.onMouseDown.Fn() != trigger.Fn() || hit.bounds.w <= 0 ||
            hit.bounds.h <= 0) {
            continue;
        }
        Bounds bounds = hit.bounds;
        // The hit can be clipped by a scrolling viewport. Position the menu
        // relative to the trigger's full layout box, including that clip.
        for (const FocusRect& focus : cx->win->focusEls) {
            if (focus.id == hit.focusId) {
                bounds = focus.bounds;
                break;
            }
        }
        Ctx menuCx = *cx;
        menuCx.self = state.id;
        if (at) {
            return ContextMenuOpenAt(context, &menuCx, at->x, at->y, bounds);
        }
        // The menu anchor is logical. The trigger's right edge is exclusive.
        float x = LayoutIsRtl(cx->app)
                      ? std::max(bounds.x, bounds.Right() - 1.f)
                      : bounds.x;
        return ContextMenuOpenAt(context, &menuCx, x,
                                 std::max(bounds.y, bounds.Bottom() - 1.f),
                                 bounds);
    }
    return false;
}

bool ContextMenuOpenFromKeyboard(Ctx* cx, Entity<ContextMenuState> state) {
    return ContextMenuOpenKeyboard(cx, state, nullptr);
}

bool ContextMenuOpenAtPosition(Ctx* cx, Entity<ContextMenuState> state,
                               Point at) {
    return ContextMenuOpenKeyboard(cx, state, &at);
}

void ContextMenuState::OnShowContextMenu(ContextMenuState*, Ctx* cx,
                                         const ActionEvent* ev) {
    if (!ContextMenuOpenFromKeyboard(cx, {cx->self})) {
        const_cast<ActionEvent*>(ev)->propagate = true;
    }
}

void ContextMenuState::OnMouseDown(ContextMenuState* self, Ctx* cx,
                                   const MouseDownEvent* ev) {
    if (!self || !ev || ev->button != MouseButton::Right ||
        ev->phase != DispatchPhase::Bubble) {
        return;
    }
    // The bubble sees the innermost trigger first. An empty trigger lets
    // the enclosing trigger see the same press.
    if (ContextMenuOpenAt(self, cx, ev->x, ev->y, ev->el)) {
        WindowStopPropagation(cx);
    }
}

void ContextMenuState::OnLongPress(ContextMenuState* self, Ctx* cx,
                                   const LongPressEvent* ev) {
    if (!self || !ev || ev->phase != TouchPhase::Started || !cx->win) {
        return;
    }
    if (cx->win->defaultPrevented) {
        return;
    }
    // A glyph keeps the window's touch selection. Blank space opens the menu.
    if (TextSelectionIsSelectableAt(cx->win, ev->startPosition.x,
                                    ev->startPosition.y)) {
        return;
    }
    // prevent_default, so the window does not also select a nearby word.
    if (ContextMenuOpenAt(self, cx, ev->startPosition.x, ev->startPosition.y,
                          ev->el)) {
        WindowPreventDefault(cx);
    }
}

void ContextMenuState::OnMouseUpOut(ContextMenuState* self, Ctx* cx,
                                    const MouseUpEvent* ev) {
    // A menu kept inside the window can end short of the opening pointer, and
    // an RTL menu ends right at it, where its edge is excluded from hit
    // testing. The stationary release must leave either open.
    if (ev->button == MouseButton::Right && ev->x == self->windowPosition.x &&
        ev->y == self->windowPosition.y) {
        return;
    }
    if (PopupMenuState* menu = self->menu.Get(cx)) {
        PopupMenuState::OnPressOutside(menu, cx, ev);
    }
}

ContextMenu* ContextMenuExt::Wrap(Ctx* cx, Str id, El* child, PopupMenu* menu) {
    return ContextMenu::New(cx, id)->Child(child)->Menu(menu);
}

static void StopContextMenuBackdropScroll(ContextMenuState*, Ctx*,
                                          const ScrollWheelEvent* event) {
    const_cast<ScrollWheelEvent*>(event)->propagate = false;
}

// The wheel over an open menu scrolls the menu, or nothing: at its edge the
// page behind stays where it is. An element hears the wheel here before the
// scroll box inside it does, so this lets through only what a menu can take.
static void ContextMenuScroll(ContextMenuState* self, Ctx* cx,
                              const ScrollWheelEvent* event) {
    PopupMenuState* menu = self->menu.Get(cx);
    while (menu) {
        if (menu->scrollBounds.Contains({event->x, event->y})) {
            for (const ScrollRect& scroll : cx->win->paint.scrolls) {
                if (scroll.bounds.x != menu->scrollBounds.x ||
                    scroll.bounds.y != menu->scrollBounds.y ||
                    scroll.bounds.h != menu->scrollBounds.h) {
                    continue;
                }
                float most = std::max(scroll.contentH - scroll.bounds.h, 0.f);
                float next = scroll.scrollY - event->deltaY;
                next = std::max(0.f, std::min(next, most));
                if (next != scroll.scrollY) return;
            }
        }
        int open = menu->openSubmenu;
        menu = open >= 0 && open < len(menu->rows)
                   ? menu->rows[open].submenuState.Get(cx)
                   : nullptr;
    }
    const_cast<ScrollWheelEvent*>(event)->propagate = false;
}

El* ContextMenu::IntoEl() {
    El* box = child ? child : Div(a);
    PopupMenuState* st = menu ? menu->state.Get(cx) : nullptr;
    ContextMenuState* context = state.Get(cx);
    if (!st || !context) {
        return box;
    }
    context->menu = menu->state;
    context->empty = len(menu->items) == 0;
    context->open = st->open;
    context->position = {st->x, st->y};
    if (!context->triggerFocus.IsValid()) {
        context->triggerFocus = FocusHandleNew(cx);
    }
    // The element needs identity for the press to reach it.
    if (!box->style.focusId && !box->style.focusFromPath) {
        box->TrackFocus(context->triggerFocus)->TabStop(false);
    }
    st->triggerFocus = {box->style.focusId};
    if (keyboard) {
        box->OnAction(menu::ShowContextMenu(),
                      ListenTo(state, &ContextMenuState::OnShowContextMenu));
    }
    box->PathClick(box->style.focusFromPath ? box->id : id)
        ->OnMouseDown(ListenTo(state, &ContextMenuState::OnMouseDown))
        ->OnLongPress(ListenTo(state, &ContextMenuState::OnLongPress));
    if (st->open) {
        // The window backdrop always stops wheel input. Unless opted in to
        // occlusion it has no pointer hitbox, so a closing click passes
        // through.
        WinSize window = WindowSize(cx->win);
        Listener stopWheel = ListenTo(state, &StopContextMenuBackdropScroll);
        El* backdrop = Div(a)
                           ->Fixed()
                           ->Top(0)
                           ->Left(0)
                           ->W(window.dipW)
                           ->H(window.dipH)
                           ->Deferred(true)
                           ->OnScrollWheel(stopWheel, !occlude);
        if (occlude) {
            backdrop->StopMouseDown()
                ->SuppressTextSelection()
                ->StopClick()
                ->OnClick(MkFunc0Void([] {}));
            backdrop->lifecycle->preventDefaultOnMouseDown = true;
        }
        box->Child(backdrop);
        // Its checks are toggles, not a value to open on: keep the first
        // command in view.
        menu->SetOpensOnCheckedItem(false);
        El* popup = menu->IntoEl();
        El* content = Div(a)
                          ->Child(popup)
                          ->OnScrollWheel(ListenTo(state, &ContextMenuScroll));
        popup->OnMouseUpOut(ListenTo(state, &ContextMenuState::OnMouseUpOut));
        // Kept inside the visible frame: the shadow around it takes no
        // pointer input.
        El* positioned =
            Positioner::Corner(cx, LogicalAnchor(Anchor::TopLeft, cx->app),
                               context->windowPosition)
                ->Margin(kMenuWindowMargin)
                ->Child(content)
                ->IntoEl();
        box->Child(positioned->Deferred(true));
    }
    return box;
}

int AppMenuBarNextIndex(int selected, int count) {
    if (count <= 0 || selected < 0) {
        return selected;
    }
    return selected + 1 >= count ? 0 : selected + 1;
}

int AppMenuBarPrevIndex(int selected, int count) {
    if (count <= 0 || selected < 0) {
        return selected;
    }
    return selected == 0 ? count - 1 : selected - 1;
}

static bool AppMenuBarIsActive(const AppMenuBarState* s) {
    return s && (s->keyboard || s->selected >= 0);
}

static void AppMenuBarRememberFocus(AppMenuBarState* s, Ctx* cx) {
    if (!s || s->previousFocus.IsValid() || !cx || !cx->win) {
        return;
    }
    FocusHandle focused = WindowFocused(cx->win);
    if (focused.IsValid() && focused.id != s->focus.id) {
        s->previousFocus = focused;
    }
}

void AppMenuBarSelect(AppMenuBarState* s, Ctx* cx, int ix) {
    if (!s) {
        return;
    }
    if (ix >= 0) {
        AppMenuBarRememberFocus(s, cx);
        s->cursor = ix;
        if (s->focus.IsValid() && cx && cx->win) {
            FocusHandleFocus(cx->win, s->focus);
        }
    } else {
        if (s->previousFocus.IsValid() && cx && cx->win) {
            FocusHandleRestore(cx->win, s->previousFocus);
        } else if (AppMenuBarIsActive(s) && cx && cx->win &&
                   FocusHandleContainsFocused(cx->win, s->focus)) {
            // Nothing to give the focus back to; kept, the bar's bindings
            // would swallow keys.
            WindowSetFocusId(cx->win, 0);
        }
        s->previousFocus = {};
        s->keyboard = false;
        s->cursor = -1;
    }
    s->selected = ix;
    // The menus that arrived while the bar was in use apply once it lets go.
    if (ix < 0) {
        s->reloadPending = false;
    }
    Notify(cx);
}

AppMenuBarState::~AppMenuBarState() {
    if (held) {
        ArenaDelete(held);
        held = nullptr;
    }
    heldItems = {};
    VecReset(titleFocus);
}

static Str HoldStr(Arena* a, Str s) {
    return s.s ? StrDup(a, s) : Str{};
}

static const char* HoldCStr(Arena* a, const char* s) {
    return s ? StrDup(a, Str(s)).s : nullptr;
}

static bool SameCStr(const char* a, const char* b) {
    if (a == b) {
        return true;
    }
    if (!a || !b) {
        return false;
    }
    return StrEq(Str(a), Str(b));
}

static PopupMenu* CopyPopupMenu(Arena* a, Ctx* cx, const PopupMenu* src);

static MenuItem CopyMenuItem(Arena* a, Ctx* cx, const MenuItem& src) {
    MenuItem it = src;
    it.label = HoldStr(a, src.label);
    it.iconPath = HoldStr(a, src.iconPath);
    it.iconSvg = HoldStr(a, src.iconSvg);
    it.kbd = HoldStr(a, src.kbd);
    it.href = HoldStr(a, src.href);
    it.accessibilityLabel = HoldStr(a, src.accessibilityLabel);
    it.submenu = src.submenu ? CopyPopupMenu(a, cx, src.submenu) : nullptr;
    return it;
}

static PopupMenu* CopyPopupMenu(Arena* a, Ctx* cx, const PopupMenu* src) {
    if (!src) {
        return nullptr;
    }
    PopupMenu* m = ArenaNew<PopupMenu>(a);
    *m = *src;
    m->a = a;
    m->cx = cx;
    m->id = HoldStr(a, src->id);
    m->accessibilityLabel = HoldStr(a, src->accessibilityLabel);
    m->accessibilityId = HoldStr(a, src->accessibilityId);
    m->actionContext = HoldCStr(a, src->actionContext);
    m->filter = HoldStr(a, src->filter);
    m->items = {};
    for (int i = 0; i < len(src->items); i++) {
        m->items.Append(a, CopyMenuItem(a, cx, src->items[i]));
    }
    return m;
}

static bool MenuItemSame(const MenuItem& a, const MenuItem& b);

static bool PopupMenuSame(const PopupMenu* a, const PopupMenu* b) {
    if (a == b) {
        return true;
    }
    if (!a || !b) {
        return false;
    }
    if (!StrEq(a->id, b->id) || len(a->items) != len(b->items) ||
        a->scrollable != b->scrollable ||
        a->opensOnCheckedItem != b->opensOnCheckedItem ||
        a->isPicker != b->isPicker || a->filterable != b->filterable ||
        a->typeSelects != b->typeSelects || a->minW != b->minW ||
        a->maxH != b->maxH || a->maxW != b->maxW || a->size != b->size ||
        a->checkSide != b->checkSide ||
        a->externalLinkIcon != b->externalLinkIcon ||
        !SameCStr(a->actionContext, b->actionContext) ||
        !StrEq(a->accessibilityLabel, b->accessibilityLabel) ||
        !StrEq(a->filter, b->filter)) {
        return false;
    }
    for (int i = 0; i < len(a->items); i++) {
        if (!MenuItemSame(a->items[i], b->items[i])) {
            return false;
        }
    }
    return true;
}

static bool MenuItemSame(const MenuItem& a, const MenuItem& b) {
    return a.kind == b.kind && StrEq(a.label, b.label) && a.icon == b.icon &&
           StrEq(a.iconPath, b.iconPath) && StrEq(a.iconSvg, b.iconSvg) &&
           a.iconSize == b.iconSize && a.hasIconSize == b.hasIconSize &&
           a.iconColor.r == b.iconColor.r && a.iconColor.g == b.iconColor.g &&
           a.iconColor.b == b.iconColor.b && a.iconColor.a == b.iconColor.a &&
           a.hasIconColor == b.hasIconColor && StrEq(a.kbd, b.kbd) &&
           a.action == b.action && a.actionArg == b.actionArg &&
           a.checked == b.checked && a.checkable == b.checkable &&
           a.disabled == b.disabled && a.danger == b.danger &&
           a.isLink == b.isLink && StrEq(a.href, b.href) &&
           StrEq(a.accessibilityLabel, b.accessibilityLabel) &&
           PopupMenuSame(a.submenu, b.submenu);
}

static bool AppMenuBarItemsSame(const ArenaVec<AppMenuBarItem>& a,
                                const ArenaVec<AppMenuBarItem>& b) {
    if (len(a) != len(b)) {
        return false;
    }
    for (int i = 0; i < len(a); i++) {
        if (!StrEq(a[i].title, b[i].title) ||
            !PopupMenuSame(a[i].menu, b[i].menu)) {
            return false;
        }
    }
    return true;
}

static void AppMenuBarHold(AppMenuBarState* s, Ctx* cx,
                           const ArenaVec<AppMenuBarItem>& items) {
    if (s->held) {
        ArenaDelete(s->held);
    }
    s->held = ArenaNew();
    s->heldItems = {};
    for (int i = 0; i < len(items); i++) {
        AppMenuBarItem item;
        item.title = HoldStr(s->held, items[i].title);
        item.menu = CopyPopupMenu(s->held, cx, items[i].menu);
        s->heldItems.Append(s->held, item);
    }
}

// Rebuild the held menus on this frame's arena so IntoEl can draw them.
static void AppMenuBarReplayHeld(AppMenuBarState* s, Ctx* cx,
                                 ArenaVec<AppMenuBarItem>* out) {
    *out = {};
    if (!s->held) {
        return;
    }
    for (int i = 0; i < len(s->heldItems); i++) {
        AppMenuBarItem item;
        item.title = HoldStr(cx->a, s->heldItems[i].title);
        item.menu = CopyPopupMenu(cx->a, cx, s->heldItems[i].menu);
        out->Append(cx->a, item);
    }
}

// Rust's AppMenuBar::reload reads GlobalState and waits while a menu is
// open. Here the caller hands the menus in each frame. Keep the ones the
// open menu started with, and take the new ones when it closes. True when
// the caller should draw the held menus instead of the ones just supplied.
static bool AppMenuBarApplyReload(AppMenuBarState* s, Ctx* cx,
                                  const ArenaVec<AppMenuBarItem>& items) {
    if (!AppMenuBarIsActive(s)) {
        AppMenuBarHold(s, cx, items);
        s->reloadPending = false;
        return false;
    }
    if (!s->held) {
        AppMenuBarHold(s, cx, items);
        return false;
    }
    if (!AppMenuBarItemsSame(s->heldItems, items)) {
        s->reloadPending = true;
    }
    if (s->reloadPending) {
        return true;
    }
    AppMenuBarHold(s, cx, items);
    return false;
}

void AppMenuBarState::OnScroll(AppMenuBarState* self, Ctx* cx,
                               const ScrollEvent* ev) {
    self->scrollX = ev->offsetX;
    Notify(cx);
}

void AppMenuBarState::OnMenuClick(AppMenuBarState* self, Ctx* cx,
                                  const ClickEvent*, int64_t ix) {
    // A second click on the open menu closes it.
    AppMenuBarSelect(self, cx, self->selected == (int)ix ? -1 : (int)ix);
}

void AppMenuBarState::OnMenuHover(AppMenuBarState* self, Ctx* cx,
                                  const HoverEvent* ev, int64_t ix) {
    if (!ev->hovered || self->selected < 0 || self->selected == (int)ix) {
        return;
    }
    AppMenuBarSelect(self, cx, (int)ix);
}

static int AppMenuBarCursor(AppMenuBarState* s, Ctx* cx) {
    if (!s || s->cursor < 0 || !cx || !cx->win ||
        !FocusHandleIsFocused(cx->win, s->focus)) {
        return -1;
    }
    return s->cursor;
}

static void AppMenuBarMoveTo(AppMenuBarState* s, Ctx* cx, int ix) {
    if (s->selected >= 0) {
        AppMenuBarSelect(s, cx, ix);
    } else {
        s->cursor = ix;
        Notify(cx);
    }
}

void AppMenuBarState::OnAction(AppMenuBarState* self, Ctx* cx,
                               const ActionEvent* ev) {
    if (!self) {
        const_cast<ActionEvent*>(ev)->propagate = true;
        return;
    }
    int at = self->selected >= 0 ? self->selected : AppMenuBarCursor(self, cx);
    if (ev->action == action::Cancel()) {
        if (!AppMenuBarIsActive(self)) {
            const_cast<ActionEvent*>(ev)->propagate = true;
            return;
        }
        AppMenuBarSelect(self, cx, -1);
    } else if (ev->action == action::SelectLeft()) {
        if (at < 0) {
            const_cast<ActionEvent*>(ev)->propagate = true;
            return;
        }
        AppMenuBarMoveTo(self, cx, AppMenuBarPrevIndex(at, self->count));
    } else if (ev->action == action::SelectRight()) {
        if (at < 0) {
            const_cast<ActionEvent*>(ev)->propagate = true;
            return;
        }
        AppMenuBarMoveTo(self, cx, AppMenuBarNextIndex(at, self->count));
    } else if (ev->action == action::SelectDown() ||
               ev->action == action::SelectUp() ||
               ev->action == action::Confirm()) {
        int cursor = AppMenuBarCursor(self, cx);
        if (cursor < 0) {
            // The key belongs to a title reached with Tab, which opens its
            // own menu.
            const_cast<ActionEvent*>(ev)->propagate = true;
            return;
        }
        AppMenuBarSelect(self, cx, cursor);
    } else {
        const_cast<ActionEvent*>(ev)->propagate = true;
    }
}

void AppMenuBarState::OnBlur(AppMenuBarState* self, Ctx* cx,
                             const FocusHandle*) {
    if (!self || !cx || !cx->win) {
        return;
    }
    // The popup and the titles sit inside the bar. Focus moving onto one of
    // them is not the bar letting go.
    if (FocusHandleContainsFocused(cx->win, self->focus)) {
        return;
    }
    if (!cx->win->active) {
        // Nothing else took the focus: without this the window comes back
        // with none.
        AppMenuBarSelect(self, cx, -1);
        return;
    }
    self->selected = -1;
    self->previousFocus = {};
    self->keyboard = false;
    self->cursor = -1;
    self->openedMenu = {};
    if (self->reloadPending) {
        self->reloadPending = false;
    }
    Notify(cx);
}

static bool AppMenuBarTakesKeys() {
    double now = 0;
    if (TestPlatformNow(&now)) {
        return true;
    }
    return PlatAppMenuBarTakesKeys();
}

static bool FocusInPopupMenu(Window* win) {
    if (!win || !win->focusId) {
        return false;
    }
    int ix = -1;
    for (int i = 0; i < len(win->focusEls); i++) {
        if (win->focusEls[i].id == win->focusId) {
            ix = win->focusEls[i].dispatchIx;
            break;
        }
    }
    if (ix < 0) {
        return false;
    }
    uint32_t popup = KeyContextOf(PopupMenuContext());
    for (int i = ix - 1; i >= 0; i--) {
        if (win->dispatch[i].subtreeEnd > ix && win->dispatch[i]
                                                        .context == popup) {
            return true;
        }
    }
    return false;
}

static bool AppMenuBarToggleKeyboard(AppMenuBarState* s, Window* win,
                                     EntityId bar) {
    if (!s || !win || !win->app || s->count <= 0) {
        return false;
    }
    Ctx cx = {};
    cx.app = win->app;
    cx.win = win;
    cx.self = bar;
    if (AppMenuBarIsActive(s)) {
        AppMenuBarSelect(s, &cx, -1);
        return true;
    }
    AppMenuBarRememberFocus(s, &cx);
    s->keyboard = true;
    s->cursor = 0;
    if (s->focus.IsValid()) {
        FocusHandleFocus(win, s->focus);
    }
    Notify(&cx);
    return true;
}

// has_modal: WindowState::try_read, so a window whose root is not a Base
// Root has no dialog or sheet. WindowHasActiveDialog panics on that window.
static bool AppMenuBarHasModal(Window* win) {
    WindowLayers* layers = WindowLayersOf(win);
    if (!layers) {
        return false;
    }
    if (layers->hasSheet) {
        return true;
    }
    for (int i = 0; i < len(layers->dialogs); i++) {
        if (!layers->dialogs[i].closing) {
            return true;
        }
    }
    return false;
}

static void AppMenuBarOnKeystroke(Window* win, KeystrokeEvent* ev) {
    if (!win || !ev || !win->app || !AppMenuBarTakesKeys()) {
        return;
    }
    Entity<AppMenuBarState> bar = {};
    bar.id = win->appMenuBar;
    AppMenuBarState* s = bar.Get(win->app);
    if (!s || !s->focus.IsValid()) {
        return;
    }
    // A bar kept alive but no longer drawn must not take the keyboard.
    if (!WindowIsActionAvailableIn(win, action::Cancel(), s->focus)) {
        return;
    }
    bool altUsed = s->altUsed || win->altUsed;
    s->altUsed = false;
    win->altUsed = false;
    if (ev->action || AppMenuBarHasModal(win)) {
        return;
    }
    if (FocusInPopupMenu(win) && !AppMenuBarIsActive(s)) {
        return;
    }
    const Modifiers& m = ev->modifiers;
    bool bare = !(m.control || m.alt || m.shift || m.platform);
    if (!bare) {
        return;
    }
    if ((ev->key == KeyAlt && !altUsed) || ev->key == KeyF1 + 9) {
        bool acted = AppMenuBarToggleKeyboard(s, win, bar.id);
        if (acted && ev->key == KeyF1 + 9) {
            ev->propagate = false;
        }
    }
}

// popup_menu.rs with_menu_items: without a context the action runs from this
// menu, which isn't drawn yet to ask. With one, Rust focuses that context
// and asks whether the action is available from there. C++ asks in that
// focus without moving it: the open menu already holds the keyboard, and
// asking from the current path would treat a title-bar handler as available
// after moving from another menu.
static bool AppMenuActionHandled(Ctx* cx, uint32_t action,
                                 FocusHandle context) {
    if (!context.IsValid()) {
        return true;
    }
    return cx && cx->win && WindowIsActionAvailableIn(cx->win, action, context);
}

static void AppMenuDisableUnhandled(PopupMenu* menu, Ctx* cx,
                                    FocusHandle context) {
    if (!menu) {
        return;
    }
    for (int i = 0; i < len(menu->items); i++) {
        MenuItem& it = menu->items[i];
        if (it.action && !AppMenuActionHandled(cx, it.action, context)) {
            it.disabled = true;
        }
        if (it.submenu) {
            AppMenuDisableUnhandled(it.submenu, cx, context);
        }
    }
}

AppMenuBar* AppMenuBar::New(Ctx* cx, Str id, Entity<AppMenuBarState> state) {
    Arena* a = cx->a;
    AppMenuBar* b = ArenaNew<AppMenuBar>(a);
    b->a = a;
    b->cx = cx;
    b->id = id;
    b->state = state;
    return b;
}
AppMenuBar* AppMenuBar::Menu(Str title, PopupMenu* menu) {
    items.Append(a, AppMenuBarItem{title, menu});
    return this;
}

static void SyncAppMenuBarPopup(AppMenuBarState* s, Ctx* cx,
                                const ArenaVec<AppMenuBarItem>& items) {
    Entity<PopupMenuState> next;
    if (s->selected >= 0 && s->selected < len(items) &&
        items[s->selected].menu) {
        next = items[s->selected].menu->state;
    }
    PopupMenuState* opened = s->openedMenu.Get(cx);
    if (!(next.id == s->openedMenu.id)) {
        if (opened && opened->open) {
            PopupMenuDismiss(opened, cx);
        }
        s->openedMenu = next;
        if (PopupMenuState* popup = next.Get(cx)) {
            PopupMenuOpen(popup, cx);
        }
    } else if (opened && !opened->open) {
        // A popup normally restores focus to the bar. If an action already
        // focused another control, keep that focus when clearing the title.
        FocusHandle focused = WindowFocused(cx->win);
        if (focused.IsValid() &&
            !FocusHandleContainsFocused(cx->win, s->focus)) {
            s->previousFocus = {};
        }
        AppMenuBarSelect(s, cx, -1);
        s->openedMenu = {};
    }
}

El* AppMenuBar::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    AppMenuBarState* s = state.Get(cx);
    app_menu_bar::init();
    if (cx->app) {
        AppObserveKeystrokes(cx->app, &AppMenuBarOnKeystroke);
    }
    if (s && !s->focus.IsValid()) {
        s->focus = FocusHandleNew(cx);
    }
    if (s && cx->win) {
        cx->win->appMenuBar = state.id;
        if (!s->blurSub.IsValid() && s->focus.IsValid()) {
            s->blurSub = WindowOnBlur(
                cx->win, s->focus, ListenTo(state, &AppMenuBarState::OnBlur));
        }
        if (!cx->win->active && AppMenuBarIsActive(s)) {
            AppMenuBarSelect(s, cx, -1);
        }
    }
    ArenaVec<AppMenuBarItem> heldShown;
    const ArenaVec<AppMenuBarItem>* shown = &items;
    if (s) {
        if (AppMenuBarApplyReload(s, cx, items)) {
            AppMenuBarReplayHeld(s, cx, &heldShown);
            shown = &heldShown;
        }
        s->count = len(*shown);
        SyncAppMenuBarPopup(s, cx, *shown);
    }
    // The bar carries the name, so a title is `0`, `1`, `2` inside it.
    IdScope scope(cx, id);
    El* bar = Div(a)
                  ->Id(id)
                  ->Role(AccessibilityRole::MenuBar)
                  ->FlexRowDir(cx->app)
                  ->ItemsCenter()
                  ->Gap(2)
                  ->H(28)
                  ->W(kFill);
    // overflow_x_scroll + lock_scroll_axis, with ScrollableMask::vertical_wheel
    // over the row so a plain wheel moves it sideways and then the page.
    if (s) {
        bar->ScrollX(s->scrollX)
            ->ScrollFromPath()
            ->OnScroll(ListenTo(state, &AppMenuBarState::OnScroll));
        // A deferred popup can extend past the titles. Its width should
        // not show a thumb behind the open menu.
        if (s->openedMenu.IsValid()) {
            bar->HideScrollbarX();
        }
        ScrollableMask::ApplyVerticalWheel(bar);
    }
    if (s) {
        Listener actionListener = ListenTo(state, &AppMenuBarState::OnAction);
        // FocusHandle::new is not a tab stop: Tab reaches the titles, and
        // Alt or F10 focuses the bar itself.
        bar->KeyContext(AppMenuBarContext())
            ->TrackFocus(s->focus)
            ->TabStop(false)
            ->OnAction(action::Cancel(), actionListener)
            ->OnAction(action::SelectLeft(), actionListener)
            ->OnAction(action::SelectRight(), actionListener)
            ->OnAction(action::SelectDown(), actionListener)
            ->OnAction(action::SelectUp(), actionListener)
            ->OnAction(action::Confirm(), actionListener);
    }
    Listener click = ListenTo(state, &AppMenuBarState::OnMenuClick, 0);
    Listener hover = ListenTo(state, &AppMenuBarState::OnMenuHover, 0);
    for (int i = 0; i < len(*shown); i++) {
        // is_open: this title's popup is the one the menu bar currently has
        // open, not an application-level selection.
        bool isOpen = s && s->selected == i;
        bool onCursor = s && s->keyboard && s->cursor == i &&
                        FocusHandleIsFocused(cx->win, s->focus);
        if (s) {
            while (len(s->titleFocus) <= i) {
                FocusHandle h = FocusHandleNew(cx);
                VecAppend(s->titleFocus, h);
            }
        }
        El* wrap = Div(a)->FlexCol();
        El* item = Div(a)
                       ->Role(AccessibilityRole::MenuItem)
                       ->AriaLabel((*shown)[i].title)
                       ->AriaExpanded(isOpen)
                       ->AriaSelected(isOpen)
                       ->FlexRowDir(cx->app)
                       // A small Button: h_6.
                       ->H(Rems(cx, 1.5f))
                       ->PadX(8)
                       ->ItemsCenter()
                       ->Radius(th.radius)
                       ->HoverBg(th.tokens.secondary);
        if (s) {
            item->TrackFocus(s->titleFocus[i])->TabIndex(0);
        }
        if (onCursor && !isOpen) {
            item->AriaActiveDescendant();
        }
        if (isOpen || onCursor) {
            item->Bg(th.tokens.secondary);
        }
        item->Child(TextEl(a, (*shown)[i].title)->Font(14)->Fg(th.foreground));
        BindClick(item, StrDup(a, fmt("%d", i)), ListenerArg(click, i));
        item->OnHover(ListenerArg(hover, i));
        wrap->Child(item);
        if (isOpen && (*shown)[i].menu) {
            // The menu of the open title hangs under it, over everything the
            // frame drew after it.
            PopupMenu* menu = (*shown)[i].menu;
            // Like a context menu, a menu bar menu holds commands, and its
            // checks are toggles: keep the first command in view.
            menu->SetOpensOnCheckedItem(false);
            // with_menu_items: an action nothing handles from the focus the
            // bar took is disabled. No previous focus leaves the row as the
            // caller built it.
            AppMenuDisableUnhandled(menu, cx,
                                    s ? s->previousFocus : FocusHandle{});
            El* popup = menu->IntoEl();
            if (!menu->accessibilityLabel.s) {
                popup->AriaLabel((*shown)[i].title);
            }
            popup->AnchorBelow(2)->Left(0)->Deferred();
            popup->style.anchorMargin = kMenuWindowMargin;
            wrap->Child(popup);
        }
        bar->Child(wrap);
    }
    return bar;
}

void SetWindowMenu(Str name, App* app) {
    (void)app;
    PlatSetWindowMenu(name);
}

} // namespace component
} // namespace gpui
