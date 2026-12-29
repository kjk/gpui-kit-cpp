#ifndef GPUI_BASE_POPUP_MENU_H_
#define GPUI_BASE_POPUP_MENU_H_
/* Unstyled popup menu — crates/ui/src/menu/popup_menu.rs */

#include "gpui/gpui.h"

namespace gpui {

// What a keystroke asks an open menu to do. Rust binds enter, escape, up,
// down, home, end, left and right in the "PopupMenu" key context; this is that
// table, read as an answer rather than routed as an action.
enum class PopupMenuAction : uint8_t {
    None,
    SelectPrev,
    SelectNext,
    SelectFirst,
    SelectLast,
    Confirm,
    Cancel,
    // The arrow that reaches into the selected item's submenu, and the one
    // that steps back out of it. Which arrow is which depends on the side the
    // the submenu was drawn on.
    OpenSubmenu,
    CloseSubmenu
};

// popup_menu.rs::init. The chords Rust binds in the "PopupMenu" key
// context, bound here the same way; the element declares the context and the
// dispatch finds them while focus is in the menu. Called as a menu builds,
// and does its work once.
void PopupMenuInitKeys();

// The name of that context, for the element that declares it.
Str PopupMenuContext();

// The action the keymap resolved, read as something to do. `side` is the side
// submenus open towards, which decides which arrow reaches into one and which
// steps out — Rust reads the same off submenu_anchor inside select_left and
// select_right.
PopupMenuAction PopupMenuActionOf(uint32_t id, Side side);
Edges PopupMenuSubmenuOutsets(float rem);
Side PopupMenuSideOf(Bounds submenu, Bounds parent);

// select_down / select_up over the clickable items. A separator, a label or
// a disabled row is stepped over; both ends wrap to the next clickable row.
// With nothing selected, down takes the first clickable row and up the last.
// No clickable row answers -1, and the selection stays where it was.
int PopupMenuNextIndex(const bool* clickable, int n, int selected);
int PopupMenuPrevIndex(const bool* clickable, int n, int selected);

// The most rows the keyboard reads off a menu. The themed menu builds at most
// this many, and a menu longer than a screen scrolls rather than growing.

struct PopupMenuState;

// The longest pause between two typed letters that keeps them in one prefix.
// After a longer pause, the next letter starts a new prefix.
constexpr int kTypeSelectTimeoutMs = 1000;

// What one row looks like to the keyboard. Rust's PopupMenu owns its items,
// so select_down and confirm read them off itself; the rows belong to the
// caller here, so the element copies the part the actions need onto the state
// as it builds.
struct PopupMenuRow {
    // What typing the start of a label finds the row by. An item with a
    // label of its own, a submenu, or a custom item with an accessibility
    // label has one.
    Str label = {};
    bool clickable = false;
    bool submenu = false;
    // A checkbox or radio row. Not in Rust: in a Filterable menu with no
    // filter text, Space runs it and leaves the menu open.
    bool checkable = false;
    bool link = false;
    Str href = {};
    // The row's own handler, PopupMenuItem::on_click, which confirm runs
    // in place of the action.
    Listener handler = {};
    // PopupMenuItem::action, for a row with no handler. Confirm dispatches
    // it. A handler, a link and a submenu leave this at zero.
    uint32_t action = 0;
    int64_t actionArg = 0;
    // The focus that action is dispatched from when the menu named an action
    // context: the focus the menu took, walked up through parent menus. An
    // invalid handle dispatches from the focus the menu is holding.
    FocusHandle actionFocus = {};
    // The submenu this row opens, and the first clickable row inside it.
    // -1 when that menu has none. Activation selects it and focuses the
    // child; hover only shows the child.
    Entity<PopupMenuState> submenuState = {};
    int submenuSelect = -1;
};

// What a menu is between frames. Rust keeps this in the PopupMenu entity
// along with its items; the items are the caller's here, so this is the part
// that answers keys and clicks.
struct PopupMenuState {
    bool open = false;
    // selected_index: none is -1.
    int selected = -1;
    // The item whose submenu is showing, or -1.
    int openSubmenu = -1;
    // The side of the parent this submenu was drawn on.
    Side side = Side::Right;
    // Predicted side for a keyboard-opened child while it has no bounds yet.
    Side submenuSide = Side::Right;
    // Where the menu opens, relative to the element it belongs to. A dropdown
    // hangs under its trigger and leaves this at zero; a context menu opens at
    // the pointer, which is what Rust's ContextMenuState keeps as `position`.
    float x = 0;
    float y = 0;
    // ScrollHandle offset for a scrollable menu. Kept with the menu entity so
    // rebuilding the frame does not jump a long menu back to the top.
    float scrollY = 0;
    // Frames left to scroll the checked item into view on open. Zero once
    // done, so the user's scrolling is not overridden afterwards.
    uint8_t scrollToCheckedFrames = 4;
    // True until the first draw after the menu opens. On that draw, a menu that
    // opens on its checked item highlights it.
    bool highlightsCheckedItem = true;
    // Item to bring into view, or -1. set_selected_index calls
    // scroll_handle.scroll_to_item: the row stays on screen, and a row
    // already on screen does not move the menu.
    int scrollToIx = -1;
    // The item list those frames were spent on. A rebuild replaces the list
    // without reopening, and the new list gets its own budget.
    uint64_t scrollItemsKey = 0;
    bool scrollItemsNoted = false;
    // Last frame's item boxes and the scrolling list, so the next frame can
    // put the checked item where the first one sat. A trailing separator is
    // not rendered, so an item's index is its index here.
    Vec<Bounds> itemBounds;
    Bounds scrollBounds = {};
    // The menu's own focus handle and where focus was before it came up.
    // Rust's PopupMenu holds both; so does this now, rather than deriving the
    // first from the element's name — the state is what outlives the frame,
    // so it is the right thing to own a handle.
    FocusHandle focus = {};
    FocusHandle previousFocus = {};
    // The open submenu's focus, recorded while that submenu is built.
    // Hovering a different row closes it; if the keyboard had moved focus
    // into it, the parent takes focus back in the same turn (popup_menu.rs).
    FocusHandle submenuFocus = {};
    // Registered on the trigger's dispatch path without taking focus. The
    // trigger existed in the previous frame, so context-scoped shortcut hints
    // can resolve on the first frame this menu appears.
    FocusHandle triggerFocus = {};
    // A submenu dismisses through its parents after an item is confirmed,
    // just as Rust's dismiss_all walks parent_menu.
    Entity<PopupMenuState> parent = {};
    // Where the menu was drawn, which handle_dismiss reads off the parent: a
    // press inside the menu a submenu came out of belongs to that menu.
    Bounds bounds = {};
    // What a confirmed item reports: the item's index, bound with
    // ListenerFill the way a component hands its caller the value it made.
    Listener onConfirm = {};
    // The rows as they were last built, which is what an action reads.
    // The rows as the last frame built them, as many as it built. Rust's
    // PopupMenu holds a Vec of menu items.
    Vec<PopupMenuRow> rows;
    // Type-to-filter, for a menu built with Filterable: the text typed while
    // it is open, UTF-8. Opening and closing the menu clear it.
    char filter[64] = {};
    int filterLen = 0;
    // Letters typed since the last pause, lowercase UTF-8. The menu
    // highlights the first item that starts with them.
    char typedPrefix[64] = {};
    int typedPrefixLen = 0;
    // Clears `typedPrefix` after a pause.
    int typeSelectTimer = 0;

    // The menu's actions, all through one handler. Rust has a method per action
    // because it dispatches on the type; there is one id to switch on here,
    // and one place that switches on it.
    static void OnAction(PopupMenuState* self, Ctx* cx, const ActionEvent* ev);

    static void OnItemClick(PopupMenuState* self, Ctx* cx, const ClickEvent* ev,
                            int64_t ix);
    static void OnItemHover(PopupMenuState* self, Ctx* cx, const HoverEvent* ev,
                            int64_t ix);
    // A separator, a group label or a disabled row cannot be chosen. Hovering
    // it leaves no row selected, so Enter cannot run the row the pointer left.
    static void OnUnselectableHover(PopupMenuState* self, Ctx* cx,
                                    const HoverEvent* ev, int64_t ix);
    static void OnSubmenuClick(PopupMenuState* self, Ctx* cx,
                               const ClickEvent* ev, int64_t ix);
    static void OnSubmenuHover(PopupMenuState* self, Ctx* cx,
                               const HoverEvent* ev, int64_t ix);
    static void OnScroll(PopupMenuState* self, Ctx* cx, const ScrollEvent* ev);
    // Characters typed into a filterable menu, and Backspace and Escape over
    // them. The arrows and Enter stay with the menu's actions.
    static void OnFilterKey(PopupMenuState* self, Ctx* cx, const KeyEvent* ev);
    // popup_menu.rs on_key_down. Highlights the first enabled item whose label
    // starts with the letters typed since the last pause. Typing the same
    // letter again moves to the next item that starts with it.
    static void OnTypeSelect(PopupMenuState* self, Ctx* cx, const KeyEvent* ev);
    static void OnTypeSelectTimeout(PopupMenuState* self, Ctx* cx,
                                    const TickEvent* ev);
    // A trigger that opens and closes the menu, and a right press that opens
    // it where the pointer is — the two ways Rust puts a PopupMenu on screen
    // (DropdownMenu and ContextMenu).
    // `wasOpen` is the menu as the frame that drew this trigger had it —
    // Rust's `state.set_open(open)` before `toggle_open`, where `open` was
    // read at render time.
    static void OnTriggerClick(PopupMenuState* self, Ctx* cx,
                               const ClickEvent* ev, int64_t wasOpen);
    // on_mouse_down_out: the press that lands past the menu closes it. Here
    // it is the release rather than the press, because that is the outside
    // event this tree reports, and it runs before the click the same release
    // makes -- so a row still gets to run after the menu it was in has gone.
    static void OnPressOutside(PopupMenuState* self, Ctx* cx,
                               const MouseUpEvent* ev);
    static void OnContextDown(PopupMenuState* self, Ctx* cx,
                              const MouseDownEvent* ev);

    ~PopupMenuState() {
        VecReset(rows);
        VecReset(itemBounds);
    }
};

// Open and close, which are `PopupMenu::show` and `dismiss(&Cancel)`. A menu
// that closes forgets what was selected in it.
void PopupMenuOpen(PopupMenuState* s, Ctx* cx);
void PopupMenuDismiss(PopupMenuState* s, Ctx* cx);
void PopupMenuDismissAll(PopupMenuState* s, Ctx* cx);
// Close the submenu `s` is showing, if any: `openSubmenu` goes to -1 and the
// child state is dismissed with it. Every path that drops a submenu goes
// through here, so a child never stays `open` after its parent let it go.
void PopupMenuCloseSubmenu(PopupMenuState* s, Ctx* cx);

// The action, applied. `clickable` is the mask over the items as the caller
// built them this frame; `hasSubmenu` says which of them open onto one.
void PopupMenuPerform(PopupMenuState* s, Ctx* cx, PopupMenuAction act,
                      const bool* clickable, const bool* hasSubmenu, int n);

// The same, over the rows the element recorded. This is the one the actions
// take, and it is where the two things a row can be — a link, and a submenu
// whose parent is the menu that has to close it — are answered.
void PopupMenuPerformRows(PopupMenuState* s, Ctx* cx, PopupMenuAction act);
// _select_submenu: show `ix`, select its first clickable row, and focus
// the child. The parent stays open. A row that is not a submenu only
// records the selection.
void PopupMenuEnterSubmenu(PopupMenuState* s, Ctx* cx, int ix);

// What the element records as it builds, in row order. Rust's menu owns its
// items; this is the copy the keyboard reads.
void PopupMenuBeginRows(PopupMenuState* s);
void PopupMenuAddRow(PopupMenuState* s, const PopupMenuRow& row);

Str PopupMenuFilter(const PopupMenuState* s);
// Replaces the filter text. The open submenu closes, focus comes back to `s`
// and the next frame selects the first row that matches.
void PopupMenuSetFilter(PopupMenuState* s, Ctx* cx, Str filter);

// confirm: run the item and dismiss the menu. A pointer click passes the
// event that hit the row. Enter passes null, which is ClickEvent::default().
void PopupMenuConfirm(PopupMenuState* s, Ctx* cx, int ix,
                      const ClickEvent* ev = nullptr);

} // namespace gpui
#endif // GPUI_BASE_POPUP_MENU_H_
