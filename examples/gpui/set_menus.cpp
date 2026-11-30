/* gpui's set_menus example, ported: zed-industries/zed,
   crates/gpui/examples/set_menus.rs.

   The application's own menu bar: a Services row, separators, a disabled row
   and submenu, a checkable "List Mode" row, a "Mode" submenu whose two rows
   are checked from the same state, and Quit. Choosing ToggleCheck flips the
   state and installs the menus again; Quit ends the application.

   Rust:

       cx.set_global(AppState::new());
       cx.on_action(quit);
       cx.on_action(toggle_check);
       set_app_menus(cx);
       cx.set_menus([Menu::new("set_menus").items([
           MenuItem::os_submenu("Services", SystemMenuType::Services),
           MenuItem::separator(),
           MenuItem::action("Disabled Item", gpui::NoAction).disabled(true),
           MenuItem::submenu(Menu::new("Disabled Submenu").disabled(true)),
           MenuItem::separator(),
           MenuItem::action("List Mode", ToggleCheck)
               .checked(app_state.view_mode == ViewMode::List),
           MenuItem::submenu(Menu::new("Mode").items([
               MenuItem::action(ViewMode::List, ToggleCheck).checked(..),
               MenuItem::action(ViewMode::Grid, ToggleCheck).checked(..),
           ])),
           MenuItem::separator(),
           MenuItem::action("Quit", Quit),
       ])]);

   `cx.set_global`/`cx.global` are `AppGlobalEnsure`/`AppGlobalGet`, and an
   action is `ActionOf("set_menus::Quit")`. The bar is only on screen where
   the platform has one — macOS — so the window shows the example's text
   everywhere while the menus live in the app on every platform; a window
   with no bar can draw them with component::AppMenuBar.

   A disabled `Menu::new(..)` with no items is a disabled row here: a row
   with no rows under it has nothing to open. */

#include "gpui.h"

using namespace gpui;

// actions!(set_menus, [Quit, ToggleCheck]), by name.
static uint32_t QuitAction() {
    return ActionOf(StrL("set_menus::Quit"));
}

static uint32_t ToggleCheckAction() {
    return ActionOf(StrL("set_menus::ToggleCheck"));
}

// The state the check marks read: GPUI's `cx.global::<AppState>()`.
enum ViewMode {
    ViewModeList = 0,
    ViewModeGrid = 1
};

struct AppState {
    int viewMode = ViewModeList;
};

// A row that does nothing — MenuItem::separator().
static MenuRow SeparatorRow() {
    MenuRow row = {};
    row.separator = true;
    return row;
}

// MenuItem::action(label, action).
static MenuRow ActionRow(Str label, uint32_t action, bool checked = false,
                         bool disabled = false) {
    MenuRow row = {};
    row.label = label;
    row.action = action;
    row.checked = checked;
    row.disabled = disabled;
    return row;
}

// MenuItem::submenu(Menu::new(label).items(..)).
static MenuRow SubmenuRow(Str label, const MenuRow* items, int count,
                          bool disabled = false) {
    MenuRow row = {};
    row.label = label;
    row.submenu = items;
    row.submenuN = count;
    row.disabled = disabled;
    return row;
}

static void SetAppMenus(App* app) {
    AppState* state = AppGlobalEnsure<AppState>(app);
    bool list = state->viewMode == ViewModeList;

    // The two rows of the Mode submenu, checked from the same state as the
    // "List Mode" row above them.
    MenuRow modeRows[2] = {};
    modeRows[0] = ActionRow(StrL("List"), ToggleCheckAction(), list);
    modeRows[1] = ActionRow(StrL("Grid"), ToggleCheckAction(), !list);

    MenuRow rows[9] = {};
    int n = 0;
    // MenuItem::os_submenu("Services", SystemMenuType::Services): the row the
    // OS draws and runs itself.
    MenuRow services = {};
    services.label = StrL("Services");
    services.role = MenuRole::Services;
    rows[n++] = services;
    rows[n++] = SeparatorRow();
    // NoAction is action 0, and a disabled row.
    rows[n++] = ActionRow(StrL("Disabled Item"), 0, false, true);
    rows[n++] = SubmenuRow(StrL("Disabled Submenu"), nullptr, 0, true);
    rows[n++] = SeparatorRow();
    rows[n++] = ActionRow(StrL("List Mode"), ToggleCheckAction(), list);
    rows[n++] = SubmenuRow(StrL("Mode"), modeRows, 2);
    rows[n++] = SeparatorRow();
    rows[n++] = ActionRow(StrL("Quit"), QuitAction());

    MenuDef menu = {};
    menu.name = StrL("set_menus");
    menu.items = rows;
    menu.n = n;
    AppSetMenus(app, &menu, 1);
}

// fn quit(_: &Quit, cx: &mut App)
static void Quit(Window* win, ActionEvent*) {
    logf("Gracefully quitting the application...");
    if (win) {
        AppQuitAll(win->app);
    }
}

// fn toggle_check(_: &ToggleCheck, cx: &mut App)
static void ToggleCheck(Window* win, ActionEvent*) {
    App* app = win ? win->app : nullptr;
    AppState* state = app ? AppGlobalGet<AppState>(app) : nullptr;
    if (!state) {
        return;
    }
    state->viewMode =
        state->viewMode == ViewModeList ? ViewModeGrid : ViewModeList;
    SetAppMenus(app);
    AppRefreshWindows(app);
}

struct SetMenus {
    static El* Render(SetMenus*, Ctx* cx) {
        return Div(cx->a)
            ->Flex()
            ->SizeFull()
            ->JustifyCenter()
            ->ItemsCenter()
            ->Bg(RgbaHex(0xffffff))
            ->Fg(RgbaHex(0x000000))
            ->Font(20)
            ->Child(TextEl(cx->a, StrL("Set Menus Example")));
    }
};

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    AppGlobalEnsure<AppState>(app);
    AppOnAction(QuitAction(), &Quit);
    AppOnAction(ToggleCheckAction(), &ToggleCheck);
    SetAppMenus(app);
    Entity<SetMenus> root = EntityNew<SetMenus>(app);
    return AppRunView(StrL("set_menus"), 800, 600, root.id, app, WinOpts{});
}
