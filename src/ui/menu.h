#ifndef GPUI_UI_MENU_H_
#define GPUI_UI_MENU_H_
/* Themed menu — crates/ui/src/menu */

#include "ui/sizing.h"
#include "ui/popup_menu.h"
#include "ui/icon.h"

namespace gpui {

namespace component {

// PopupMenuItem, the enum: a row is a real item, a rule between groups, or a
// heading that is not clickable.
enum class PopupMenuItem : uint8_t {
    Item,
    Separator,
    Label,
    ElementItem,
    Submenu
};

using MenuItemKind = PopupMenuItem;

struct PopupMenu;

struct MenuItem {
    MenuItemKind kind = MenuItemKind::Item;
    Str label = {};
    IconName icon = IconName::None;
    // A row's icon as `PopupMenuItem::icon(impl Into<Icon>)` gave it: an
    // asset path, or SVG source (`Icon::data`), which wins over both.
    Str iconPath = {};
    Str iconSvg = {};
    float iconSize = 0;
    Rgba iconColor = {};
    bool hasIconSize = false;
    bool hasIconColor = false;
    // The keystroke shown on the right. Rust derives it from the item's
    // action rather than storing one — `Kbd::binding_for_action_in` — and so
    // does a row that names an action; this is what a row that names none
    // shows, and what an explicit `Kbd(..)` overrides it with.
    Str kbd = {};
    // PopupMenuItem::action. Choosing the row dispatches it, which is how
    // upstream wires a menu: the row carries no handler and the same
    // `on_action` the keyboard reaches is what runs.
    uint32_t action = 0;
    int64_t actionArg = 0;
    // PopupMenuItem::on_click: runs instead of the action when the row is
    // chosen, by a click or by Enter.
    Listener onClick = {};
    bool checked = false;
    // menu_with_check: an option, so an unchecked row still reports its
    // state. A plain item, including one built with checked(false), does not.
    bool checkable = false;
    bool disabled = false;
    bool danger = false;
    bool isLink = false;
    Str href = {};
    // A row that opens onto another menu instead of running.
    PopupMenu* submenu = nullptr;
    // An item that renders its own content (PopupMenuItem::ElementItem).
    El* element = nullptr;
    Str accessibilityLabel = {};

    Str A11yLabel() const;
    bool IsMenuItem() const;
};

// A row's icon (MenuItem's or NativeMenuItem's) from the Icon a builder was
// handed: its name, and its SVG source or else its asset path. Null leaves
// the row without one.
template <typename Item>
void MenuItemSetIcon(Item* it, const Icon* icon) {
    if (!icon) {
        return;
    }
    it->icon = icon->name;
    if (icon->source == IconSource::Data) {
        it->iconSvg = icon->data;
    } else {
        it->iconPath = icon->path;
    }
}

struct PopupMenu {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Str id = {};
    Entity<PopupMenuState> state = {};
    Str accessibilityLabel = {};
    Str accessibilityId = {};
    // As many items as the caller adds; the builder is on the frame arena.
    ArenaVec<MenuItem> items;
    UiSize size = UiSize::Medium;
    // 0 is Rust's default, min_w(rems(8.)).
    float minW = 0;
    // 0 is Rust's default: the height of the window, and for a scrollable menu
    // half of it, at most 28.125rem (450px at a 16px rem). A caller sets this
    // in DIPs, the same way max_h takes pixels. A menu taller than this or
    // than the window scrolls.
    float maxH = 0;
    // 0 is Rust's default, max_w(rems(31.25)).
    float maxW = 0;
    // Whether the menu stops at half the window's height by default and
    // scrolls from there. A menu with more than 20 items always does.
    bool scrollable = false;
    // Whether a menu that overflows opens scrolled to its checked item, as a
    // picker opens on its current value. A context menu holds commands, where
    // a check shows a toggle's state, so it opens on its first item instead,
    // and so do its submenus.
    bool opensOnCheckedItem = true;
    // Whether the menu drops down from a button, as a picker of one value
    // does. An application that shows a PopupMenu itself may use checks as
    // toggles, where Enter would clear a highlighted one, so nothing is
    // highlighted there.
    bool isPicker = false;
    bool externalLinkIcon = true;
    // check_side: which edge a checked row's tick sits on.
    Side checkSide = Side::Left;
    // `menu.action_context(handle)`: the key context a row's action is looked
    // up in, so a menu over a text field shows the field's own chords. Null
    // asks only about the bindings that named no context.
    const char* actionContext = nullptr;
    // Not in Rust: typing while the menu is open filters its rows by label,
    // shown in a compact row at the top. A submenu row stays while its label
    // or one of its own rows matches. `filter` is what a parent hands an
    // open submenu.
    bool filterable = false;
    Str filter = {};
    // Typed letters highlight the item that starts with them, unless they go
    // to the filter of this menu or of the one it came out of.
    bool typeSelects = true;

    // The state behind one menu id. Rust's `window.use_keyed_state(id)`, so a
    // page gets a menu's selection and submenu without declaring a field; a
    // caller that owns the state itself passes it instead.
    static PopupMenu* New(Ctx* cx, Str id);
    static PopupMenu* New(Ctx* cx, Str id, Entity<PopupMenuState> state);
    PopupMenu* Menu(Str label, IconName icon = IconName::None);
    // The same row with an Icon in its slot — a path or `Data` icon.
    PopupMenu* Menu(Str label, component::Icon* icon);
    PopupMenu* MenuWithCheck(Str label, bool checked);
    PopupMenu* MenuWithKbd(Str label, Str kbd);
    // `menu(label, action)`: choosing the row dispatches the action, and the
    // shortcut shown beside it is whatever the keymap has bound to it — so
    // the hint cannot drift from the binding and follows a rebinding.
    PopupMenu* MenuWithAction(Str label, uint32_t action, int64_t arg = 0);
    // Applies to the last row added, for the builders that add one first.
    PopupMenu* Action(uint32_t action, int64_t arg = 0);
    // Applies to the last row added: PopupMenuItem::on_click.
    PopupMenu* OnClick(Listener l);
    PopupMenu* Link(Str label, Str href, IconName icon = IconName::None);
    PopupMenu* Separator();
    PopupMenu* Label(Str label);
    PopupMenu* Element(El* el);
    // Sets the name announced for the last item when it was added with
    // Element(). The name is independent of the custom element's display.
    // Typing the start of the name highlights the item.
    PopupMenu* ItemAccessibilityLabel(Str label);
    PopupMenu* Submenu(Str label, PopupMenu* menu);
    // Name announced by assistive technology. A submenu defaults to its row's
    // label.
    PopupMenu* AccessibilityLabel(Str label);
    // The author id platform accessibility clients read.
    PopupMenu* AccessibilityId(Str value);
    // Applies to the last row added.
    PopupMenu* Disabled(bool v);
    // Marks the last regular item or link as a destructive action.
    PopupMenu* Danger();
    PopupMenu* Checked(bool v);
    PopupMenu* Icon(IconName v);
    PopupMenu* Kbd(Str v);
    PopupMenu* WithSize(UiSize s);
    PopupMenu* MinW(float v);
    PopupMenu* MaxH(float v);
    PopupMenu* MaxW(float v);
    PopupMenu* Scrollable(bool v = true);
    // Set whether a scrollable menu opens on its checked item (the default)
    // or on its first item. Menus of commands, such as a context menu, pass
    // false: their checks show toggles rather than a current value. Their
    // submenus follow when the menu is drawn. Crate-private in Rust.
    PopupMenu* SetOpensOnCheckedItem(bool v);
    // Set that the menu drops down from a button, so it opens with its
    // checked item highlighted. Its submenus follow when the menu is drawn.
    // Crate-private in Rust.
    PopupMenu* SetPicker();
    PopupMenu* CheckSide(Side s);
    PopupMenu* ActionContext(const char* ctx);
    PopupMenu* ExternalLinkIcon(bool v);
    PopupMenu* Filterable(bool v = true);
    bool HasEnabledItems() const;
    El* IntoEl();
};

// The same keyed state, for a page that has to drive the menu itself — the
// key handler that walks it, or the trigger that opens it.
Entity<PopupMenuState> PopupMenuStateFor(Ctx* cx, Str id);

// dropdown_menu.rs: a trigger with a PopupMenu hanging off it. Rust hangs the
// menu in a Popover anchored to the trigger's corner; here the menu is a
// deferred child of the wrapper, which is the same layering.
struct DropdownMenu {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Str id = {};
    El* trigger = nullptr;
    PopupMenu* menu = nullptr;
    // Anchor::TopRight rather than TopLeft: the menu's right edge lines up
    // with the trigger's.
    bool anchorRight = false;
    // Anchor::BottomLeft / BottomRight: the menu's bottom edge goes on the
    // trigger's top, so it opens upward. Like the downward one it is clamped
    // into the window, not flipped.
    bool anchorAbove = false;
    float gap = 4;

    static DropdownMenu* New(Ctx* cx, Str id);
    DropdownMenu* Trigger(El* e);
    DropdownMenu* Menu(PopupMenu* m);
    DropdownMenu* AnchorRight(bool v = true);
    DropdownMenu* AnchorAbove(bool v = true);
    El* IntoEl();
};

// Rust names the concrete wrapper produced by its DropdownMenu trait
// DropdownMenuPopover. The C++ builder above already accepts any El trigger;
// this source-named subtype exposes the same storage and behavior.
struct DropdownMenuPopover : DropdownMenu {
    static DropdownMenuPopover* New(Ctx* cx, Str id);
    DropdownMenuPopover* Anchor(gpui::Anchor value);
};

struct ContextMenuState {
    Entity<PopupMenuState> menu = {};
    // Set by a builder that can determine the current menu's item count.
    bool empty = false;
    bool (*canOpen)(Ctx* cx, void* data, Entity<PopupMenuState> menu) = nullptr;
    void* openData = nullptr;
    // Mirrors of the PopupMenuState's open flag and pointer position, kept
    // in step by ContextMenuOpenAt and ContextMenu::IntoEl. The menu state
    // keeps the focus to give back (PopupMenuState::previousFocus).
    bool open = false;
    Point position = {};
    Point windowPosition = {};
    FocusHandle triggerFocus = {};

    static void OnMouseDown(ContextMenuState* self, Ctx* cx,
                            const MouseDownEvent* ev);
    static void OnLongPress(ContextMenuState* self, Ctx* cx,
                            const LongPressEvent* ev);
    static void OnMouseUpOut(ContextMenuState* self, Ctx* cx,
                             const MouseUpEvent* ev);
    static void OnShowContextMenu(ContextMenuState* self, Ctx* cx,
                                  const ActionEvent* ev);
};

namespace menu {
uint32_t ShowContextMenu();
}

void ContextMenuInitKeys();
bool ContextMenuOpenFromKeyboard(Ctx* cx, Entity<ContextMenuState> state);
// Open the menu of `state` from the keyboard at `at`, a window position
// inside its trigger, as a right click there would. Whether the trigger had
// been painted, and so could be opened.
bool ContextMenuOpenAtPosition(Ctx* cx, Entity<ContextMenuState> state,
                               Point at);

// context_menu.rs: an element whose right press opens a menu where the
// pointer is.
struct ContextMenu {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Str id = {};
    Entity<ContextMenuState> state = {};
    El* child = nullptr;
    PopupMenu* menu = nullptr;
    bool occlude = false;
    // Off when the element inside answers ShowContextMenu itself.
    bool keyboard = true;

    static ContextMenu* New(Ctx* cx, Str id);
    ContextMenu* Child(El* e);
    ContextMenu* Menu(PopupMenu* m);
    // Outside clicks dismiss the open menu without reaching controls below.
    ContextMenu* Occlude(bool value);
    El* IntoEl();
};

// Rust's blanket extension trait becomes one explicit wrapper operation over
// this tree's common El type. It derives the same stable id from the caller.
struct ContextMenuExt {
    static ContextMenu* Wrap(Ctx* cx, Str id, El* child, PopupMenu* menu);
};

// app_menu_bar.rs: the row of menus across the top of a window. One is open at
// a time; the arrows walk them and Escape closes.
struct AppMenuBarItem {
    Str title = {};
    PopupMenu* menu = nullptr;
};

struct AppMenuBarState {
    int selected = -1;
    int count = 0;
    // The popup currently mounted under the selected title.
    Entity<PopupMenuState> openedMenu = {};
    float scrollX = 0;
    FocusHandle focus = {};
    FocusHandle previousFocus = {};
    // The bar has the keyboard (Alt tapped or F10), and `cursor` is the
    // title the keys act on. -1 is none.
    bool keyboard = false;
    int cursor = -1;
    // The held Alt was for something else, so its release is not a tap.
    bool altUsed = false;
    Subscription blurSub = {};
    Vec<FocusHandle> titleFocus;
    // Rust's reload_pending. The caller supplies the menus each frame, which
    // is `reload` here. An open menu or the keyboard on the bar keeps the
    // menus it started with.
    bool reloadPending = false;
    Arena* held = nullptr;
    ArenaVec<AppMenuBarItem> heldItems;

    ~AppMenuBarState();

    static void OnScroll(AppMenuBarState* self, Ctx* cx, const ScrollEvent* ev);
    static void OnMenuClick(AppMenuBarState* self, Ctx* cx,
                            const ClickEvent* ev, int64_t ix);
    // Once one menu is open, moving over another switches to it, which is
    // what a menu bar does everywhere.
    static void OnMenuHover(AppMenuBarState* self, Ctx* cx,
                            const HoverEvent* ev, int64_t ix);
    static void OnAction(AppMenuBarState* self, Ctx* cx, const ActionEvent* ev);
    static void OnBlur(AppMenuBarState* self, Ctx* cx, const FocusHandle* lost);
};

// on_move_left / on_move_right: both wrap, and neither does anything while no
// menu is open.
int AppMenuBarNextIndex(int selected, int count);
int AppMenuBarPrevIndex(int selected, int count);
// Escape, and the click that opens or closes one.
void AppMenuBarSelect(AppMenuBarState* s, Ctx* cx, int ix);

struct AppMenuBar {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Str id = {};
    Entity<AppMenuBarState> state = {};
    ArenaVec<AppMenuBarItem> items;

    static AppMenuBar* New(Ctx* cx, Str id, Entity<AppMenuBarState> state);
    AppMenuBar* Menu(Str title, PopupMenu* menu);
    El* IntoEl();
};

// The two private Rust modules each expose `init`; namespaces retain that
// source shape while avoiding a collision in the amalgamated translation unit.
namespace popup_menu {
void init();
}
namespace app_menu_bar {
void init();
}
Str AppMenuBarContext();

// window_menu.rs set_window_menu. Makes the top-level menu named `name` the
// macOS Window menu, which the system fills with the open windows and its
// window-arranging commands.
//
// The platform only recognizes a top-level menu literally named "Window", so
// an application that localizes the name calls this after each AppSetMenus;
// that call replaces the whole menu bar. Other platforms have no such menu
// and ignore it.
void SetWindowMenu(Str name, App* app);

} // namespace component
} // namespace gpui
#endif // GPUI_UI_MENU_H_
