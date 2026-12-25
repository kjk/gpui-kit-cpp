#include "base/popup_menu.h"
#include "base/actions.h"
#include "base/text_boundary.h"
#include "gpui/keymap.h"

namespace gpui {

Str PopupMenuContext() {
    return StrL("PopupMenu");
}

void PopupMenuInitKeys() {
    static uint32_t bound = 0;
    if (bound == KeymapGeneration()) {
        return;
    }
    bound = KeymapGeneration();
    const char* ctx = "PopupMenu";
    KeyBinding bindings[] = {
        {"enter", action::Confirm(), ctx},
        {"escape", action::Cancel(), ctx},
        {"up", action::SelectUp(), ctx},
        {"down", action::SelectDown(), ctx},
        {"home", action::SelectFirst(), ctx},
        {"end", action::SelectLast(), ctx},
        {"left", action::SelectLeft(), ctx},
        {"right", action::SelectRight(), ctx},
    };
    KeymapBind(bindings, (int)(sizeof(bindings) / sizeof(bindings[0])));
}

PopupMenuAction PopupMenuActionOf(uint32_t id, Side side) {
    if (id == action::SelectUp()) {
        return PopupMenuAction::SelectPrev;
    }
    if (id == action::SelectDown()) {
        return PopupMenuAction::SelectNext;
    }
    if (id == action::SelectFirst()) {
        return PopupMenuAction::SelectFirst;
    }
    if (id == action::SelectLast()) {
        return PopupMenuAction::SelectLast;
    }
    if (id == action::Confirm()) {
        return PopupMenuAction::Confirm;
    }
    if (id == action::Cancel()) {
        return PopupMenuAction::Cancel;
    }
    if (id == action::SelectLeft()) {
        // A menu whose submenus open to the right is stepped out of with
        // Left; one that opens to the left reaches in with it.
        return SideIsLeft(side) ? PopupMenuAction::OpenSubmenu
                                : PopupMenuAction::CloseSubmenu;
    }
    if (id == action::SelectRight()) {
        return SideIsLeft(side) ? PopupMenuAction::CloseSubmenu
                                : PopupMenuAction::OpenSubmenu;
    }
    return PopupMenuAction::None;
}

Edges PopupMenuSubmenuOutsets(float rem) {
    return Edges::New(rem * 0.5f, rem * 0.5f, rem * 0.25f, rem * 0.25f);
}

Side PopupMenuSideOf(Bounds submenu, Bounds parent) {
    return submenu.CenterX() < parent.CenterX() ? Side::Left : Side::Right;
}

int PopupMenuNextIndex(const bool* clickable, int n, int selected) {
    if (n <= 0) {
        return -1;
    }
    int start = selected < 0 ? -1 : selected;
    for (int i = start + 1; i < n; i++) {
        if (clickable && clickable[i]) {
            return i;
        }
    }
    // Wrap, and the first step when nothing is selected: the first
    // clickable row. None at all stays unselected.
    if (selected >= 0) {
        for (int i = 0; i < n; i++) {
            if (clickable && clickable[i]) {
                return i;
            }
        }
    }
    return -1;
}

int PopupMenuPrevIndex(const bool* clickable, int n, int selected) {
    if (n <= 0) {
        return -1;
    }
    // Nothing selected starts the search at 0, so the row before it is
    // the wrap to the last clickable one.
    int ix = selected < 0 ? 0 : selected;
    for (int i = ix - 1; i >= 0; i--) {
        if (clickable && clickable[i]) {
            return i;
        }
    }
    for (int i = n - 1; i >= 0; i--) {
        if (clickable && clickable[i]) {
            return i;
        }
    }
    return -1;
}

// The submenu `s` is showing, closed: its row stops showing it and the child
// state forgets it was up, so the child's own handlers see it as closed and
// its next open starts from nothing. Rust drops the submenu entity instead.
void PopupMenuCloseSubmenu(PopupMenuState* s, Ctx* cx) {
    if (!s) {
        return;
    }
    int ix = s->openSubmenu;
    s->openSubmenu = -1;
    if (ix < 0 || !cx || ix >= len(s->rows)) {
        return;
    }
    PopupMenuState* child = s->rows[ix].submenuState.Get(cx);
    if (child && child->open) {
        PopupMenuDismiss(child, cx);
    }
}

// Rust builds a fresh PopupMenu, and its submenus, for every show, so a
// scrollable menu starts at the top and scrolls to its checked item each time
// it opens, not only the first. Last open's item boxes say nothing about this
// one.
static void PopupMenuResetScroll(PopupMenuState* s, Ctx* cx, int depth) {
    s->scrollY = 0;
    s->scrollToIx = -1;
    s->scrollToCheckedFrames = 4;
    s->highlightsCheckedItem = true;
    VecClear(s->itemBounds);
    s->scrollBounds = {};
    if (!cx || depth >= 16) {
        return;
    }
    for (int i = 0; i < len(s->rows); i++) {
        PopupMenuState* child = s->rows[i].submenuState.Get(cx);
        if (child && child != s) {
            PopupMenuResetScroll(child, cx, depth + 1);
        }
    }
}

void PopupMenuOpen(PopupMenuState* s, Ctx* cx) {
    if (!s->open) {
        // previous_focus_handle: where focus was, so dismissing can put it
        // back. A submenu opening does not park anything — the menu it came
        // out of already has focus, and it is what focus goes back to.
        s->previousFocus = WindowFocused(cx->win);
        PopupMenuResetScroll(s, cx, 0);
    }
    s->open = true;
    s->selected = -1;
    s->filterLen = 0;
    s->filter[0] = 0;
    s->typedPrefixLen = 0;
    PopupMenuCloseSubmenu(s, cx);
    Notify(cx);
}

void PopupMenuDismiss(PopupMenuState* s, Ctx* cx) {
    // The menu takes focus while it is up, so it is the one giving it back.
    // Focus that has already moved somewhere else is left where it is.
    if (s->open && s->previousFocus.IsValid() &&
        FocusHandleContainsFocused(cx->win, s->focus)) {
        FocusHandleRestore(cx->win, s->previousFocus);
    }
    s->previousFocus = {};
    s->open = false;
    s->selected = -1;
    // Rust's submenu keeps its highlight while its parent is up. This one lost
    // it just now, so showing it again starts from the checked item.
    s->highlightsCheckedItem = true;
    s->filterLen = 0;
    s->filter[0] = 0;
    s->typedPrefixLen = 0;
    PopupMenuCloseSubmenu(s, cx);
    Notify(cx);
}

void PopupMenuDismissAll(PopupMenuState* s, Ctx* cx) {
    Entity<PopupMenuState> parent = s->parent;
    PopupMenuDismiss(s, cx);
    while (parent.IsValid()) {
        PopupMenuState* p = parent.Get(cx);
        if (!p) {
            break;
        }
        parent = p->parent;
        PopupMenuDismiss(p, cx);
    }
}

// The row's handler, onConfirm and action, leaving the menu open.
static void PopupMenuRunRow(PopupMenuState* s, Ctx* cx, int ix,
                            const ClickEvent* ev) {
    // Copied out first. Dismiss clears the focus a context names, and the
    // handler below can rebuild the rows before the action is sent.
    PopupMenuRow row = {};
    bool have = ix >= 0 && ix < len(s->rows);
    if (have) {
        row = s->rows[ix];
    }
    // activate(event): the click that hit the row, or ClickEvent::default()
    // when Enter confirmed it. The handler used to see a fresh empty event
    // either way, so a shift-click arrived as a plain one.
    ClickEvent fallback = {};
    const ClickEvent* use = ev ? ev : &fallback;
    if (have && row.handler.IsValid()) {
        ListenerCall(cx->app, cx->win, row.handler, use);
    }
    if (s->onConfirm.IsValid()) {
        ListenerCall(cx->app, cx->win, ListenerFill(s->onConfirm, ix), use);
    }
    // The action, in place of the handler. A click and Enter both arrive
    // here; the row carries the focus the click used to attach, so the two
    // dispatch from the same place. This is before the menu goes, which is
    // Rust's confirm: the action runs, then dismiss.
    if (have && row.action && !row.handler.IsValid()) {
        if (row.actionFocus.IsValid()) {
            WindowDispatchActionAtFocus(cx->win, row.actionFocus, row.action,
                                        row.actionArg);
        } else {
            WindowDispatchAction(cx->win, row.action, row.actionArg);
        }
    }
}

void PopupMenuConfirm(PopupMenuState* s, Ctx* cx, int ix,
                      const ClickEvent* ev) {
    PopupMenuRunRow(s, cx, ix, ev);
    // The item ran, so this menu and every parent go. Rust spells this
    // dismiss_all; without it, choosing a nested item leaves the top-level
    // dropdown behind.
    PopupMenuDismissAll(s, cx);
}

// set_selected_index. The same row again is a wrap onto the only clickable
// item. Leave the open submenu alone; Rust does not notify when the index did
// not change.
static void PopupMenuSelect(PopupMenuState* s, Ctx* cx, int ix) {
    if (ix < 0 || ix == s->selected) {
        return;
    }
    s->selected = ix;
    s->scrollToIx = ix;
    PopupMenuCloseSubmenu(s, cx);
    Notify(cx);
}

void PopupMenuPerform(PopupMenuState* s, Ctx* cx, PopupMenuAction act,
                      const bool* clickable, const bool* hasSubmenu, int n) {
    switch (act) {
        case PopupMenuAction::SelectPrev:
            PopupMenuSelect(s, cx,
                            PopupMenuPrevIndex(clickable, n, s->selected));
            break;
        case PopupMenuAction::SelectNext:
            PopupMenuSelect(s, cx,
                            PopupMenuNextIndex(clickable, n, s->selected));
            break;
        case PopupMenuAction::SelectFirst:
            // Home: the first item that can be chosen, as in native menus.
            PopupMenuSelect(s, cx, PopupMenuNextIndex(clickable, n, -1));
            break;
        case PopupMenuAction::SelectLast:
            // End: the last item that can be chosen.
            PopupMenuSelect(s, cx, PopupMenuPrevIndex(clickable, n, -1));
            break;
        case PopupMenuAction::Confirm:
            // A separator, a label or a disabled row is not clickable.
            if (s->selected >= 0 && s->selected < n && clickable[s->selected]) {
                if (hasSubmenu && hasSubmenu[s->selected]) {
                    PopupMenuEnterSubmenu(s, cx, s->selected);
                } else {
                    PopupMenuConfirm(s, cx, s->selected);
                }
            }
            break;
        case PopupMenuAction::Cancel:
            // Escape closes the submenu first, and the menu itself only once
            // there is no submenu left to close.
            if (s->openSubmenu >= 0) {
                PopupMenuCloseSubmenu(s, cx);
                Notify(cx);
            } else {
                PopupMenuDismiss(s, cx);
            }
            break;
        case PopupMenuAction::OpenSubmenu:
            if (s->selected >= 0 && s->selected < n && hasSubmenu &&
                hasSubmenu[s->selected]) {
                PopupMenuEnterSubmenu(s, cx, s->selected);
            }
            break;
        case PopupMenuAction::CloseSubmenu:
            if (s->openSubmenu >= 0) {
                PopupMenuCloseSubmenu(s, cx);
                Notify(cx);
            }
            break;
        default:
            break;
    }
}

void PopupMenuBeginRows(PopupMenuState* s) {
    if (s) {
        VecClear(s->rows);
    }
}

void PopupMenuAddRow(PopupMenuState* s, const PopupMenuRow& row) {
    if (s) {
        VecAppend(s->rows, row);
    }
}

void PopupMenuPerformRows(PopupMenuState* s, Ctx* cx, PopupMenuAction act) {
    if (!s) {
        return;
    }
    int n = len(s->rows);
    // Escape, or the arrow that steps out, inside a submenu: the row that
    // opened it lives in the parent, so that is who closes it. Rust dismisses
    // the submenu entity, which its parent is watching; here the parent holds
    // the flag, and focus follows it back on the next frame.
    if ((act == PopupMenuAction::Cancel ||
         act == PopupMenuAction::CloseSubmenu) &&
        s->openSubmenu < 0 && s->parent.IsValid()) {
        PopupMenuState* parent = s->parent.Get(cx);
        if (parent) {
            PopupMenuCloseSubmenu(parent, cx);
            Notify(cx);
            return;
        }
    }
    // A link row is PopupMenuItem::ElementItem upstream, and its handler
    // opens the URL rather than reporting an index — so Enter on one has to
    // do what the click does.
    int sel = s->selected;
    if (act == PopupMenuAction::Confirm && sel >= 0 && sel < n &&
        s->rows[sel].link && s->rows[sel].href.s) {
        OpenUrl(s->rows[sel].href);
        PopupMenuDismissAll(s, cx);
        return;
    }
    Arena* ta = GetTempArena();
    bool* clickable = (bool*)Alloc(ta, n + 1);
    bool* hasSubmenu = (bool*)Alloc(ta, n + 1);
    for (int i = 0; i < n; i++) {
        clickable[i] = s->rows[i].clickable;
        hasSubmenu[i] = s->rows[i].submenu;
    }
    PopupMenuPerform(s, cx, act, clickable, hasSubmenu, n);
}

void PopupMenuState::OnAction(PopupMenuState* self, Ctx* cx,
                              const ActionEvent* ev) {
    if (!self || !self->open) {
        // Not on screen: the action belongs to whatever is, which is
        // cx.propagate().
        const_cast<ActionEvent*>(ev)->propagate = true;
        return;
    }
    bool left = ev->action == action::SelectLeft();
    bool right = ev->action == action::SelectRight();
    if (!left && !right) {
        PopupMenuPerformRows(self, cx,
                             PopupMenuActionOf(ev->action, self->side));
        return;
    }
    int selected = self->selected;
    const PopupMenuRow* row = selected >= 0 && selected < len(self->rows)
                                  ? &self->rows[selected]
                                  : nullptr;
    bool hasChild = row && row->submenu;
    PopupMenuState* child =
        hasChild && cx ? row->submenuState.Get(cx) : nullptr;
    Side side = child && child->open ? child->side : self->submenuSide;
    PopupMenuState* parent = cx ? self->parent.Get(cx) : nullptr;
    if (hasChild && left == SideIsLeft(side)) {
        PopupMenuEnterSubmenu(self, cx, selected);
    } else if (child) {
        child->selected = -1;
        PopupMenuCloseSubmenu(child, cx);
        Notify(cx);
    }
    if (parent && left != SideIsLeft(self->side)) {
        self->selected = -1;
        PopupMenuCloseSubmenu(self, cx);
        FocusHandleFocus(cx->win, parent->focus);
        Notify(cx);
    }
    if (!parent && !hasChild) {
        // AppMenuBar binds the same actions for switching root menus.
        const_cast<ActionEvent*>(ev)->propagate = true;
    }
}

void PopupMenuState::OnItemClick(PopupMenuState* self, Ctx* cx,
                                 const ClickEvent* ev, int64_t ix) {
    self->selected = (int)ix;
    PopupMenuConfirm(self, cx, (int)ix, ev);
}

void PopupMenuState::OnTriggerClick(PopupMenuState* self, Ctx* cx,
                                    const ClickEvent*, int64_t wasOpen) {
    // `state.set_open(open); state.toggle_open()`: the toggle is computed
    // from the menu as it was *drawn*, not from what the state has become
    // since the release began. The trigger sits outside the menu, so the
    // outside dismissal has already closed it by the time this click lands;
    // without the rewind the toggle would only ever reopen what that
    // dismissal had just closed. Only the flag is rewound — set_open is a
    // plain setter in Rust too, so the focus a dismissal put back stays put.
    self->open = wasOpen != 0;
    if (self->open) {
        PopupMenuDismiss(self, cx);
    } else {
        self->x = 0;
        self->y = 0;
        PopupMenuOpen(self, cx);
    }
}

// PopupMenu::handle_dismiss, with the two cases Rust refuses to close on: a
// press inside the menu this one came out of, and a press while a submenu of
// this one is up -- that one is the submenu's to answer, and closing first
// would take the row's own click with it.
void PopupMenuState::OnPressOutside(PopupMenuState* self, Ctx* cx,
                                    const MouseUpEvent* ev) {
    if (!self->open || self->openSubmenu >= 0) {
        return;
    }
    if (PopupMenuState* p = self->parent.Get(cx)) {
        if (p->open && p->bounds.Contains({ev->x, ev->y})) {
            return;
        }
    }
    PopupMenuDismissAll(self, cx);
}

void PopupMenuState::OnContextDown(PopupMenuState* self, Ctx* cx,
                                   const MouseDownEvent* ev) {
    // on_mouse_down(MouseButton::Right): the menu opens where the pointer is,
    // inside the element that owns it.
    if (ev->button != MouseButton::Right) {
        return;
    }
    self->x = ev->x - ev->el.x;
    self->y = ev->y - ev->el.y;
    PopupMenuOpen(self, cx);
}

// Pointing at a different row closes the open submenu. When the keyboard
// had moved focus into that submenu, take it back before the row changes,
// or Escape and the arrows land on a menu that is no longer on screen.
static void RefocusLeavingSubmenu(PopupMenuState* self, Ctx* cx, int ix) {
    if (!self || !cx || !cx->win || self->selected == ix) {
        return;
    }
    if (!FocusHandleContainsFocused(cx->win, self->submenuFocus)) {
        return;
    }
    if (!self->focus.IsValid()) {
        self->focus = FocusHandleNew(cx);
    }
    FocusHandleFocus(cx->win, self->focus);
}

void PopupMenuState::OnItemHover(PopupMenuState* self, Ctx* cx,
                                 const HoverEvent* ev, int64_t ix) {
    // The hovered row is the selected one; leaving it deselects, unless it is
    // a submenu row, which stays selected while the pointer travels into the
    // submenu it opened.
    // A key press ends hover under a still pointer; keep the highlight then,
    // so the next arrow key moves on from this item (popup_menu.rs).
    if (ev->hovered) {
        RefocusLeavingSubmenu(self, cx, (int)ix);
        if (self->selected != (int)ix) {
            self->scrollToIx = (int)ix;
        }
        self->selected = (int)ix;
        PopupMenuCloseSubmenu(self, cx);
    } else if (self->selected == (int)ix && self->openSubmenu != (int)ix &&
               !WindowLastInputWasKeyboard(cx->win)) {
        self->selected = -1;
    }
    Notify(cx);
}

void PopupMenuState::OnUnselectableHover(PopupMenuState* self, Ctx* cx,
                                         const HoverEvent* ev, int64_t) {
    // popup_menu.rs: pointing at a row that cannot be chosen leaves no row
    // selected. The submenu is drawn while its row is selected, so it closes
    // too, and focus comes back from it before it leaves the screen.
    if (!self || !ev || !ev->hovered) {
        return;
    }
    if (cx && cx->win &&
        FocusHandleContainsFocused(cx->win, self->submenuFocus)) {
        if (!self->focus.IsValid()) {
            self->focus = FocusHandleNew(cx);
        }
        FocusHandleFocus(cx->win, self->focus);
    }
    self->selected = -1;
    PopupMenuCloseSubmenu(self, cx);
    Notify(cx);
}

void PopupMenuEnterSubmenu(PopupMenuState* s, Ctx* cx, int ix) {
    if (!s) {
        return;
    }
    s->selected = ix;
    if (s->openSubmenu != ix) {
        PopupMenuCloseSubmenu(s, cx);
    }
    s->openSubmenu = ix;
    PopupMenuState* child = nullptr;
    int first = -1;
    if (cx && ix >= 0 && ix < len(s->rows)) {
        child = s->rows[ix].submenuState.Get(cx);
        first = s->rows[ix].submenuSelect;
    }
    if (child) {
        child->open = true;
        if (first >= 0 && child->selected != first) {
            child->scrollToIx = first;
        }
        child->selected = first;
        if (cx && !child->focus.IsValid()) {
            child->focus = FocusHandleNew(cx);
        }
        if (cx && cx->win && child->focus.IsValid()) {
            FocusHandleFocus(cx->win, child->focus);
        }
    }
    Notify(cx);
}

void PopupMenuState::OnSubmenuClick(PopupMenuState* self, Ctx* cx,
                                    const ClickEvent*, int64_t ix) {
    // The same activate path Enter uses. The parent stays open.
    PopupMenuEnterSubmenu(self, cx, (int)ix);
}

void PopupMenuState::OnSubmenuHover(PopupMenuState* self, Ctx* cx,
                                    const HoverEvent* ev, int64_t ix) {
    // Rust renders a submenu as soon as its row becomes selected. Keep it
    // selected while the pointer crosses from the row into the child menu.
    if (ev->hovered) {
        RefocusLeavingSubmenu(self, cx, (int)ix);
        if (self->selected != (int)ix) {
            self->scrollToIx = (int)ix;
        }
        self->selected = (int)ix;
        if (self->openSubmenu != (int)ix) {
            PopupMenuCloseSubmenu(self, cx);
        }
        self->openSubmenu = (int)ix;
        Notify(cx);
    }
}

Str PopupMenuFilter(const PopupMenuState* s) {
    if (!s || s->filterLen <= 0) {
        return {};
    }
    return Str(s->filter, s->filterLen);
}

void PopupMenuSetFilter(PopupMenuState* s, Ctx* cx, Str filter) {
    if (!s) {
        return;
    }
    int n = len(filter);
    int cap = (int)sizeof(s->filter) - 1;
    if (n > cap) {
        // Cut at a code point boundary.
        n = cap;
        while (n > 0 && ((uint8_t)filter.s[n] & 0xC0) == 0x80) {
            n--;
        }
    }
    if (n > 0) {
        memcpy(s->filter, filter.s, n);
    }
    s->filter[n] = 0;
    s->filterLen = n;
    // The element picks the first matching row once it knows which match.
    s->selected = -1;
    s->scrollY = 0;
    s->scrollToCheckedFrames = 0;
    PopupMenuCloseSubmenu(s, cx);
    if (cx && cx->win && s->focus.IsValid()) {
        FocusHandleFocus(cx->win, s->focus);
    }
    Notify(cx);
}

void PopupMenuState::OnFilterKey(PopupMenuState* self, Ctx* cx,
                                 const KeyEvent* ev) {
    KeyEvent* e = const_cast<KeyEvent*>(ev);
    if (!self || !self->open || !ev->down) {
        return;
    }
    if (ev->ch) {
        if (ev->ch < 32 || ev->ch == 127) {
            return;
        }
        // The key-down below leaves a leading Space alone; so does its
        // character, or an empty filter would start with a space.
        if (ev->ch == ' ' && self->filterLen == 0) {
            return;
        }
        char buf[8];
        int n = Utf8Encode(buf, ev->ch);
        if (n > 0 && self->filterLen + n < (int)sizeof(self->filter)) {
            char tmp[sizeof(self->filter)];
            memcpy(tmp, self->filter, self->filterLen);
            memcpy(tmp + self->filterLen, buf, n);
            PopupMenuSetFilter(self, cx, Str(tmp, self->filterLen + n));
        }
        e->propagate = false;
        return;
    }
    bool chord = (ev->ctrl || ev->alt || ev->platform || ev->function) &&
                 !ev->preferCharacterInput;
    if (chord) {
        return;
    }
    if (ev->vk == KeyBack) {
        if (self->filterLen > 0) {
            int n = self->filterLen - 1;
            while (n > 0 && ((uint8_t)self->filter[n] & 0xC0) == 0x80) {
                n--;
            }
            PopupMenuSetFilter(self, cx, Str(self->filter, n));
        }
        e->propagate = false;
        return;
    }
    if (ev->vk == KeyEscape) {
        // Escape clears the filter first, and closes the menu once empty.
        if (self->filterLen > 0) {
            PopupMenuSetFilter(self, cx, {});
            e->propagate = false;
        }
        return;
    }
    if (ev->vk == KeyReturn || ev->vk == KeyTab || ev->vk == KeyApps ||
        !KeyIsPrintable(ev->vk)) {
        return;
    }
    // Space only once there is something to separate. Before that it
    // toggles a selected checkable row in place, in the innermost submenu the
    // keyboard entered.
    if (ev->vk == KeySpace && self->filterLen == 0) {
        PopupMenuState* t = self;
        while (t->openSubmenu >= 0 && t->openSubmenu < len(t->rows)) {
            PopupMenuState* child = t->rows[t->openSubmenu]
                                        .submenuState.Get(cx);
            if (!child || !child->open || child->selected < 0) {
                break;
            }
            t = child;
        }
        int sel = t->selected;
        if (sel >= 0 && sel < len(t->rows) && t->rows[sel].clickable &&
            t->rows[sel].checkable) {
            PopupMenuRunRow(t, cx, sel, nullptr);
            e->propagate = false;
            Notify(cx);
        }
        return;
    }
    // A printable key: the keymap does not get it, the character does.
    e->propagate = false;
    e->keepChar = true;
}

// label.trim_start().to_lowercase().starts_with(prefix), with `prefix`
// lowercase already.
static bool LabelStartsWith(Str label, Str prefix) {
    int at = 0;
    while (at < len(label) && (label.s[at] == ' ' || label.s[at] == '\t')) {
        at++;
    }
    int p = 0;
    while (p < len(prefix)) {
        uint32_t want = 0;
        uint32_t have = 0;
        int wantN = Utf8At(prefix, p, &want);
        int haveN = at < len(label) ? Utf8At(label, at, &have) : 0;
        if (wantN <= 0 || haveN <= 0 || CharLowerSimple(have) != want) {
            return false;
        }
        p += wantN;
        at += haveN;
    }
    return true;
}

void PopupMenuState::OnTypeSelectTimeout(PopupMenuState* self, Ctx*,
                                         const TickEvent*) {
    self->typeSelectTimer = 0;
    self->typedPrefixLen = 0;
}

void PopupMenuState::OnTypeSelect(PopupMenuState* self, Ctx* cx,
                                  const KeyEvent* ev) {
    // Rust reads the character off the key down. Here it is an event of its
    // own, which a chord does not send.
    if (!self || !self->open || ev->ch < 32 || ev->ch == 127) {
        return;
    }
    // A space before any letters activates the highlighted item. After
    // letters it is part of the label, i.e. "New York".
    if (self->typedPrefixLen == 0 && ev->ch == ' ') {
        if (self->selected >= 0) {
            const_cast<KeyEvent*>(ev)->propagate = false;
            PopupMenuPerformRows(self, cx, PopupMenuAction::Confirm);
        }
        return;
    }
    char buf[8];
    int n = Utf8Encode(buf, CharLowerSimple(ev->ch));
    if (n > 0 && self->typedPrefixLen + n <= (int)sizeof(self->typedPrefix)) {
        memcpy(self->typedPrefix + self->typedPrefixLen, buf, n);
        self->typedPrefixLen += n;
    }
    if (self->typeSelectTimer) {
        WindowCancelTimer(cx->win, self->typeSelectTimer);
    }
    Entity<PopupMenuState> state = {cx->self};
    self->typeSelectTimer =
        WindowSetTimeout(cx->win, kTypeSelectTimeoutMs,
                         ListenTo(state, &PopupMenuState::OnTypeSelectTimeout));

    Str prefix(self->typedPrefix, self->typedPrefixLen);
    uint32_t first = 0;
    int firstN = Utf8At(prefix, 0, &first);
    bool repeatsOneLetter = firstN > 0 && len(prefix) > firstN;
    for (int at = firstN; repeatsOneLetter && at < len(prefix);) {
        uint32_t c = 0;
        int step = Utf8At(prefix, at, &c);
        repeatsOneLetter = step > 0 && c == first;
        at += step;
    }
    int start = 0;
    if (repeatsOneLetter) {
        prefix = Str(self->typedPrefix, firstN);
        start = self->selected >= 0 ? self->selected + 1 : 0;
    }
    int count = len(self->rows);
    for (int offset = 0; offset < count; offset++) {
        int ix = (start + offset) % count;
        const PopupMenuRow& row = self->rows[ix];
        if (row.clickable && row.label.s &&
            LabelStartsWith(row.label, prefix)) {
            PopupMenuSelect(self, cx, ix);
            const_cast<KeyEvent*>(ev)->propagate = false;
            return;
        }
    }
}

void PopupMenuState::OnScroll(PopupMenuState* self, Ctx* cx,
                              const ScrollEvent* ev) {
    self->scrollY = ev->offsetY;
    Notify(cx);
}

} // namespace gpui
