/* Ported from crates/ui/src/menu/popup_menu.rs.
 *
 * Rust binds enter, escape, up, down, left and right in the "PopupMenu" key
 * context, and so does this — the element declares the context, the keymap
 * resolves the chord against it, and the menu reads the action. select_up and
 * select_down walk only the clickable rows — a separator and a label are
 * stepped over — and both ends wrap to another clickable row. With nothing
 * selected, down takes the first clickable row and up the last. Left and
 * Right depend on the side the submenus open towards. */

#include "Test.h"

using namespace gpui::component;

// The chord, through the keymap, to the thing the menu does about it —
// which is the whole path a keystroke takes now that the menu binds its keys
// instead of translating them.
static PopupMenuAction ForChord(const char* spec, Side side) {
    KeyChord c = {};
    utassert(KeyChordParse(Str(spec), &c));
    uint32_t ctx = KeyContextOf(PopupMenuContext());
    return PopupMenuActionOf(KeymapMatch(c, &ctx, 1).action, side);
}

static void TheBindingsAreTheOnesRustBinds() {
    PopupMenuInitKeys();

    utassert(ForChord("up", Side::Right) == PopupMenuAction::SelectPrev);
    utassert(ForChord("down", Side::Right) == PopupMenuAction::SelectNext);
    utassert(ForChord("enter", Side::Right) == PopupMenuAction::Confirm);
    utassert(ForChord("escape", Side::Right) == PopupMenuAction::Cancel);

    // A menu that opens to the right is reached into with Right.
    utassert(ForChord("right", Side::Right) == PopupMenuAction::OpenSubmenu);
    utassert(ForChord("left", Side::Right) == PopupMenuAction::CloseSubmenu);
    // One that opens to the left swaps them.
    utassert(ForChord("left", Side::Left) == PopupMenuAction::OpenSubmenu);
    utassert(ForChord("right", Side::Left) == PopupMenuAction::CloseSubmenu);

    utassert(ForChord("home", Side::Right) == PopupMenuAction::SelectFirst);
    utassert(ForChord("end", Side::Right) == PopupMenuAction::SelectLast);

    // Nothing is bound to space in a menu, and an action from somewhere else
    // is not one of the menu's.
    utassert(ForChord("space", Side::Right) == PopupMenuAction::None);
    utassert(PopupMenuActionOf(ActionOf(StrL("ui::SelectPageUp")),
                               Side::Right) == PopupMenuAction::None);

    // Outside the menu's context the same chords resolve to nothing, which is
    // what keeps an arrow key from being the menu's while focus is elsewhere.
    KeyChord up = {};
    KeyChordParse(StrL("up"), &up);
    utassert(KeymapMatch(up, nullptr, 0).action == 0);
}

static void TheWalkStepsOverWhatCannotBeClicked() {
    // item, separator, item, label, item
    const bool clickable[5] = {true, false, true, false, true};

    utassert(PopupMenuNextIndex(clickable, 5, 0) == 2);
    utassert(PopupMenuNextIndex(clickable, 5, 2) == 4);
    // Past the last, back to the top.
    utassert(PopupMenuNextIndex(clickable, 5, 4) == 0);

    utassert(PopupMenuPrevIndex(clickable, 5, 4) == 2);
    utassert(PopupMenuPrevIndex(clickable, 5, 2) == 0);
    // Before the first, round to the last clickable one.
    utassert(PopupMenuPrevIndex(clickable, 5, 0) == 4);
}

static void NothingSelectedYet() {
    // select_down takes the first clickable row, not a leading separator.
    const bool clickable[3] = {false, true, true};
    utassert(PopupMenuNextIndex(clickable, 3, -1) == 1);
    utassert(PopupMenuNextIndex(clickable, 3, 2) == 1);
    // select_up takes the last clickable row instead.
    utassert(PopupMenuPrevIndex(clickable, 3, -1) == 2);
    // No clickable row: the index stays unset.
    const bool none[2] = {false, false};
    utassert(PopupMenuNextIndex(none, 2, -1) == -1);
    utassert(PopupMenuPrevIndex(none, 2, -1) == -1);
    utassert(PopupMenuNextIndex(none, 2, 1) == -1);
}

static void AMenuWithNoRows() {
    utassert(PopupMenuNextIndex(nullptr, 0, -1) == -1);
    utassert(PopupMenuPrevIndex(nullptr, 0, -1) == -1);
}

static void ALongStoryMenuFitsWithoutTruncation() {
    // There is no cap to fit inside any more; what this pins is that there
    // is not one. A hundred rows go in and a hundred come back out.
    PopupMenuState s;
    PopupMenuBeginRows(&s);
    for (int i = 0; i < 100; i++) {
        PopupMenuRow row;
        row.clickable = true;
        PopupMenuAddRow(&s, row);
    }
    utassert(len(s.rows) == 100);
    PopupMenuBeginRows(&s);
    utassert(len(s.rows) == 0);
}

// The whole path, as the element lays it out: a focusable root inside the
// "PopupMenu" context with the six actions on it, and a chord that walks in
// from the window. The themed element needs a paint backend to measure its
// rows, so this builds the same shape by hand.
static El* MenuLikeEl(Arena* a, Entity<PopupMenuState> menu, int focusId) {
    Listener onAction = ListenTo(menu, &PopupMenuState::OnAction);
    return Div(a)
        ->KeyContext(PopupMenuContext())
        ->FocusId(focusId)
        ->OnAction(action::Confirm(), onAction)
        ->OnAction(action::Cancel(), onAction)
        ->OnAction(action::SelectUp(), onAction)
        ->OnAction(action::SelectDown(), onAction);
}

static void AnOpenMenuAnswersTheChordItself() {
    KeymapClear();
    PopupMenuInitKeys();

    Arena* a = ArenaNew();
    App app;
    Window* win = new Window();
    win->app = &app;
    Entity<PopupMenuState> menu = EntityNewState<PopupMenuState>(&app);
    PopupMenuState* s = menu.Get(&app);
    s->open = true;
    // Three clickable rows, as the element would have recorded them.
    PopupMenuBeginRows(s);
    for (int i = 0; i < 3; i++) {
        PopupMenuRow row;
        row.clickable = true;
        PopupMenuAddRow(s, row);
    }

    El* root = Div(a)->Child(MenuLikeEl(a, menu, 7));
    FocusCollect(win, root);
    win->focusId = 7;

    // down, down: Rust's select_down takes row 0 first and then walks.
    utassert(WindowDispatchKeyAction(win, KeyDown, false, false, false));
    utassert(s->selected == 0);
    utassert(WindowDispatchKeyAction(win, KeyDown, false, false, false));
    utassert(s->selected == 1);
    utassert(WindowDispatchKeyAction(win, KeyUp, false, false, false));
    utassert(s->selected == 0);
    // escape closes it, and a menu that closes forgets its selection.
    utassert(WindowDispatchKeyAction(win, KeyEscape, false, false, false));
    utassert(!s->open && s->selected == -1);

    // Closed, the menu wants none of it: the action carries on outwards, the
    // way cx.propagate() does, and nothing else here keeps it.
    utassert(!WindowDispatchKeyAction(win, KeyDown, false, false, false));
    utassert(s->selected == -1);

    // And with focus outside the menu the chord is not even the menu's: the
    // context is not on the ancestry, so no binding matches at all.
    s->open = true;
    win->focusId = 0;
    utassert(!WindowDispatchKeyAction(win, KeyDown, false, false, false));
    utassert(s->selected == -1);

    delete win;
    ArenaDelete(a);
    KeymapClear();
}

// crates/kit/tests/rendering.rs `menu_highlight_is_the_keyboard_cursor`: a
// menu has one highlight, and it is the keyboard cursor. The pointer moves it
// on hover and keys move it from wherever it is; a key press under a still
// pointer ends the hover (GPUI's keyboard modality) and must not put the
// highlight out. Rust reads pixels; this reads the selection the rows are lit
// from, driving the window the way the platform does.
static void MenuHighlightIsTheKeyboardCursor() {
    KeymapClear();
    PopupMenuInitKeys();

    Arena* a = ArenaNew();
    App app;
    Window* win = new Window();
    win->app = &app;
    Entity<PopupMenuState> menu = EntityNewState<PopupMenuState>(&app);
    PopupMenuState* s = menu.Get(&app);
    s->open = true;
    PopupMenuBeginRows(s);
    Listener hover = ListenTo(menu, &PopupMenuState::OnItemHover, 0);
    for (int i = 0; i < 4; i++) {
        PopupMenuRow row;
        row.clickable = true;
        PopupMenuAddRow(s, row);
        HitRect hr = {};
        hr.id = 100 + i;
        hr.bounds = {0, (float)i * 26, 200, 26};
        hr.onHover = ListenerArg(hover, i);
        VecAppend(win->paint.hits, hr);
    }
    El* root = Div(a)->Child(MenuLikeEl(a, menu, 7));
    FocusCollect(win, root);
    win->focusId = 7;

    auto moveTo = [&](int row) {
        PlatformInput in = {};
        in.kind = PlatformInputKind::MouseMove;
        in.mouseMove.x = 20;
        in.mouseMove.y = (float)row * 26 + 13;
        WindowDispatchInput(win, &in);
    };

    moveTo(1);
    utassert(s->selected == 1 && !WindowLastInputWasKeyboard(win));
    // `down` moves the highlight on, and the hovered row is not lit beside
    // it: the key ended the hover.
    WindowKeyDown(win, KeyDown, false, false, false);
    utassert(s->selected == 2 && WindowLastInputWasKeyboard(win));
    utassert(win->hoverId == 0);
    // Moving the pointer brings the highlight back to the row under it.
    moveTo(1);
    utassert(s->selected == 1 && !WindowLastInputWasKeyboard(win));
    // An unbound key under a still pointer keeps it there...
    WindowKeyDown(win, KeyX, false, false, false);
    utassert(s->selected == 1 && WindowLastInputWasKeyboard(win));
    // ...so `down` moves on from it rather than restarting at the top.
    WindowKeyDown(win, KeyDown, false, false, false);
    utassert(s->selected == 2);
    // A modifier on its own is ModifiersChanged in GPUI, not a key press.
    moveTo(2);
    WindowKeyDown(win, KeyShift, true, false, false);
    utassert(!WindowLastInputWasKeyboard(win) && win->hoverId == 102);

    VecReset(win->paint.hits);
    delete win;
    ArenaDelete(a);
    EntityDropAll(&app);
    KeymapClear();
}

static void TheMenuBarWrapsBothWays() {
    using namespace gpui::component;
    // on_move_right / on_move_left, over three titles.
    utassert(AppMenuBarNextIndex(0, 3) == 1);
    utassert(AppMenuBarNextIndex(2, 3) == 0);
    utassert(AppMenuBarPrevIndex(1, 3) == 0);
    utassert(AppMenuBarPrevIndex(0, 3) == 2);
    // Neither moves while nothing is open: Rust returns early on a None
    // selected_index.
    utassert(AppMenuBarNextIndex(-1, 3) == -1);
    utassert(AppMenuBarPrevIndex(-1, 3) == -1);
    // And an empty bar has nothing to move to.
    utassert(AppMenuBarNextIndex(0, 0) == 0);
}

// DropdownMenuPopover's trigger: `state.set_open(open); state.toggle_open()`,
// where `open` is what the frame that drew the trigger had. The trigger sits
// outside the menu, so the outside dismissal has already closed the menu by
// the time the trigger's click lands; the toggle is computed from the drawn
// state rather than the live one, which is what stops the press from
// reopening what the dismissal just closed. Nothing here asks who was hit.
static void ATriggerTogglesTheMenuAsItWasDrawn() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Ctx cx = {};
    cx.app = &app;
    cx.win = win;

    PopupMenuState s;
    // Drawn closed: the press opens it.
    PopupMenuState::OnTriggerClick(&s, &cx, nullptr, 0);
    utassert(s.open);

    // Drawn open, and the outside dismissal has already run — so the flag
    // says closed by the time the click arrives. It still closes.
    s.open = false;
    PopupMenuState::OnTriggerClick(&s, &cx, nullptr, 1);
    utassert(!s.open);

    // Drawn open with no dismissal in between is the same answer.
    s.open = true;
    PopupMenuState::OnTriggerClick(&s, &cx, nullptr, 1);
    utassert(!s.open);

    delete win;
    EntityDropAll(&app);
}

static void SourceMenuItemKindsRemainDistinct() {
    PopupMenuItem item = PopupMenuItem::Item;
    PopupMenuItem element = PopupMenuItem::ElementItem;
    PopupMenuItem submenu = PopupMenuItem::Submenu;
    PopupMenuItem label = PopupMenuItem::Label;
    PopupMenuItem separator = PopupMenuItem::Separator;
    utassert(item != element);
    utassert(submenu != label);
    utassert(separator != item);
}

// menu/popup_menu.rs only_actionable_rows_are_menu_items.
static void OnlyActionableRowsAreMenuItems() {
    Arena* arena = ArenaNew();
    PopupMenu menu;
    menu.a = arena;
    menu.Menu(StrL("Fast"))
        ->Menu(StrL("Off"))
        ->Disabled(true)
        ->Submenu(StrL("More"), nullptr)
        ->Element(Div(arena))
        ->Label(StrL("Recommended"))
        ->Separator();
    for (int i = 0; i < len(menu.items); i++) {
        utassert(menu.items[i].IsMenuItem() == (i < 4));
    }
    ArenaDelete(arena);
}

// menu/popup_menu.rs popup_menu_item_a11y_label_uses_visible_label.
static void PopupMenuItemA11yLabelUsesVisibleLabel() {
    Arena* arena = ArenaNew();
    PopupMenu menu;
    menu.a = arena;
    menu.Menu(StrL("Open"))
        ->ItemAccessibilityLabel(StrL("Ignored"))
        ->Link(StrL("Docs"), StrL("https://example.com"))
        ->Label(StrL("Recent files"))
        ->Submenu(StrL("More"), nullptr)
        ->Separator()
        ->ItemAccessibilityLabel(StrL("Ignored"))
        ->Element(Div(arena))
        ->Element(Div(arena))
        ->ItemAccessibilityLabel(StrL("Custom"));
    utassert(StrEq(menu.items[0].A11yLabel(), StrL("Open")));
    utassert(StrEq(menu.items[1].A11yLabel(), StrL("Docs")));
    utassert(StrEq(menu.items[2].A11yLabel(), StrL("Recent files")));
    utassert(StrEq(menu.items[3].A11yLabel(), StrL("More")));
    utassert(!menu.items[4].A11yLabel().s);
    utassert(!menu.items[5].A11yLabel().s);
    utassert(StrEq(menu.items[6].A11yLabel(), StrL("Custom")));
    ArenaDelete(arena);
}

static void ContextMenuStateOwnsThePointerOpeningContract() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Ctx cx = {};
    cx.app = &app;
    cx.win = win;
    Entity<PopupMenuState> menu = EntityNewState<PopupMenuState>(&app);

    ContextMenuState state;
    state.menu = menu;
    MouseDownEvent ev = {};
    ev.button = MouseButton::Left;
    ContextMenuState::OnMouseDown(&state, &cx, &ev);
    utassert(!state.open && !menu.Get(&app)->open);

    ev.button = MouseButton::Right;
    ev.x = 42;
    ev.y = 35;
    ev.el = {10, 7, 80, 60};
    ContextMenuState::OnMouseDown(&state, &cx, &ev);
    utassert(state.open && menu.Get(&app)->open);
    utassert(state.position.x == 32 && state.position.y == 28);
    utassert(menu.Get(&app)->x == 32 && menu.Get(&app)->y == 28);

    delete win;
    EntityDropAll(&app);
}

// item_click_fires_once_from_rows_without_an_id (context_menu.rs). Rust's
// rows shared one ContextMenuState because an id-less trigger falls back to
// its code location, and every row then drew the open menu. A trigger here
// always names itself, so rows built from one call site keep a state each and
// the right press opens only the menu of the row it landed on.
static void EachContextMenuTriggerKeepsItsOwnState() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    Entity<PopupMenuState> menus[3];
    Entity<ContextMenuState> states[3];
    for (int i = 0; i < 3; i++) {
        menus[i] = EntityNewState<PopupMenuState>(&app);
        component::ContextMenu* row =
            component::ContextMenu::New(&cx, StrDup(arena, fmt("row-%d", i)));
        states[i] = row->state;
    }
    utassert(!(states[0].id == states[1].id));
    utassert(!(states[1].id == states[2].id));
    for (int i = 0; i < 3; i++) {
        states[i].Get(&app)->menu = menus[i];
    }

    MouseDownEvent ev = {};
    ev.button = MouseButton::Right;
    ContextMenuState::OnMouseDown(states[1].Get(&app), &cx, &ev);
    utassert(!menus[0].Get(&app)->open);
    utassert(menus[1].Get(&app)->open);
    utassert(!menus[2].Get(&app)->open);

    WindowKeyedFree(win);
    ArenaDelete(arena);
    delete win;
    EntityDropAll(&app);
}

static PopupMenuAction AppBarChord(AppMenuBarState* state, Ctx* cx,
                                   uint32_t actionId) {
    ActionEvent ev = {};
    ev.action = actionId;
    AppMenuBarState::OnAction(state, cx, &ev);
    return ev.propagate ? PopupMenuAction::None : PopupMenuAction::Confirm;
}

static void AppMenuBarBindsAndHandlesItsSourceActions() {
    KeymapClear();
    app_menu_bar::init();
    uint32_t context = KeyContextOf(AppMenuBarContext());
    KeyChord chord = {};
    utassert(KeyChordParse(StrL("right"), &chord));
    utassert(KeymapMatch(chord, &context, 1).action == action::SelectRight());
    utassert(KeyChordParse(StrL("escape"), &chord));
    utassert(KeymapMatch(chord, &context, 1).action == action::Cancel());
    utassert(KeyChordParse(StrL("down"), &chord));
    utassert(KeymapMatch(chord, &context, 1).action == action::SelectDown());
    utassert(KeyChordParse(StrL("up"), &chord));
    utassert(KeymapMatch(chord, &context, 1).action == action::SelectUp());
    utassert(KeyChordParse(StrL("enter"), &chord));
    utassert(KeymapMatch(chord, &context, 1).action == action::Confirm());

    App app;
    Window* win = new Window();
    win->app = &app;
    Ctx cx = {};
    cx.app = &app;
    cx.win = win;
    AppMenuBarState state;
    state.count = 3;
    state.selected = 0;
    utassert(AppBarChord(&state, &cx, action::SelectRight()) ==
             PopupMenuAction::Confirm);
    utassert(state.selected == 1);
    AppBarChord(&state, &cx, action::SelectLeft());
    utassert(state.selected == 0);
    AppBarChord(&state, &cx, action::SelectLeft());
    utassert(state.selected == 2);
    AppBarChord(&state, &cx, action::Cancel());
    utassert(state.selected == -1);
    utassert(AppBarChord(&state, &cx, action::SelectRight()) ==
             PopupMenuAction::None);

    Arena* a = ArenaNew();
    cx.a = a;
    DropdownMenuPopover* dropdown =
        DropdownMenuPopover::New(&cx, StrL("source-popover"));
    dropdown->Anchor(Anchor::TopRight);
    utassert(dropdown->anchorRight);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    KeymapClear();
}

static void RootPopupPropagatesUnusedHorizontalActionsToTheMenuBar() {
    PopupMenuState menu;
    menu.open = true;
    menu.side = Side::Right;
    PopupMenuBeginRows(&menu);
    PopupMenuRow row;
    row.clickable = true;
    PopupMenuAddRow(&menu, row);
    menu.selected = 0;

    ActionEvent left = {};
    left.action = action::SelectLeft();
    PopupMenuState::OnAction(&menu, nullptr, &left);
    utassert(left.propagate);
    ActionEvent right = {};
    right.action = action::SelectRight();
    PopupMenuState::OnAction(&menu, nullptr, &right);
    utassert(right.propagate);

    menu.rows[0].submenu = true;
    right.propagate = false;
    PopupMenuState::OnAction(&menu, nullptr, &right);
    utassert(!right.propagate && menu.openSubmenu == 0);
}

// dropdown_menu.rs `open_without_dismiss_releases_the_menu`: a menu left
// open when its window goes away must go with the window, and so must the
// popover's deferred-popover registration, or every later right-click menu
// steps aside as if a popup were still showing. Rust breaks a strong-handle
// cycle; here the window's keyed state is what owned both entities, so
// closing the window is what has to let them go.
static void OpenWithoutDismissReleasesTheMenu() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Ctx cx = {&app, win, nullptr, {}};
    BaseGlobalStateInit(&app);

    Entity<PopupMenuState> menu = PopupMenuStateFor(&cx, StrL("menu"));
    Entity<PopoverState> popover = ElementStateEntity<PopoverState>(
        &cx, StrL("popover"), StrL("gpui::PopoverState"));
    menu.Get(&app)->open = true;
    PopoverSetOpen(&cx, popover, true);
    utassert(menu.Get(&app) != nullptr);
    utassert(BaseIsInDeferredContext(&app));

    // Close the window without dismissing the menu.
    WindowClosed(win);
    utassert(menu.Get(&app) == nullptr);
    utassert(popover.Get(&app) == nullptr);
    utassert(!BaseIsInDeferredContext(&app));

    WindowKeyedFree(win);
    delete win;
    AppGlobalClear(&app);
    EntityDropAll(&app);
}

// menu.rs long_press_*: a finger has no right button. The trigger's long
// press opens the same menu, unless the point is an input or a glyph, which
// keep their own word selection.
struct LongPressMenus {
    InputState input;
    Entity<ContextMenuState> rowMenu;
    Entity<ContextMenuState> inputMenu;
    Entity<ContextMenuState> textMenu;

    static PopupMenu* CopyMenu(Ctx* cx, Str id) {
        return PopupMenu::New(cx, id)->Menu(StrL("Copy"));
    }

    static El* Render(LongPressMenus* self, Ctx* cx) {
        El* row = Div(cx->a)->W(320)->H(40)->Child(
            TextEl(cx->a, StrL("Long press me")));
        ContextMenu* rowMenu = ContextMenu::New(cx, StrL("row"))
                                   ->Child(row)
                                   ->Menu(CopyMenu(cx, StrL("row-menu")));
        self->rowMenu = rowMenu->state;

        El* field = component::Input::New(cx, StrL("row-input"), &self->input)
                        ->W(320)
                        ->IntoEl();
        ContextMenu* inputMenu = ContextMenu::New(cx, StrL("input-row"))
                                     ->Child(field)
                                     ->Menu(CopyMenu(cx, StrL("input-menu")));
        self->inputMenu = inputMenu->state;

        El* text = Div(cx->a)->W(320)->H(80)->Child(
            TextEl(cx->a, StrL("quick select"))->Selectable());
        ContextMenu* textMenu = ContextMenu::New(cx, StrL("text-row"))
                                    ->Child(text)
                                    ->Menu(CopyMenu(cx, StrL("text-menu")));
        self->textMenu = textMenu->state;

        return Div(cx->a)
            ->SizeFull()
            ->Pad(16)
            ->FlexCol()
            ->Gap(16)
            ->Child(rowMenu->IntoEl()->Click(101))
            ->Child(inputMenu->IntoEl()->Click(102))
            ->Child(textMenu->IntoEl()->Click(103));
    }
};

static Bounds HitBounds(Window* win, int id) {
    for (int i = 0; i < len(win->paint.hits); i++) {
        if (win->paint.hits[i].id == id) {
            return win->paint.hits[i].bounds;
        }
    }
    return {};
}

static void DispatchLongPress(Window* win, App* app, Point at) {
    for (TouchPhase phase : {TouchPhase::Started, TouchPhase::Ended}) {
        PlatformInput in = InputLongPress(phase, at, at);
        WindowDispatchInput(win, &in);
        TestFlushEffects(app);
        TestRunUntilParked(app);
        TestDraw(win);
    }
}

static void LongPressOpensTheContextMenu() {
    App* app = TestAppNew();
    Entity<LongPressMenus> view = EntityNew<LongPressMenus>(app);
    InputSetValue(&view.Get(app)->input, StrL("quick select"));
    Window* win = TestWindowOpen(app, view, 640, 480);
    TestDraw(win);

    Bounds row = HitBounds(win, 101);
    utassert(row.w > 0);
    DispatchLongPress(win, app, {row.CenterX(), row.CenterY()});
    utassert(view.Get(app)->rowMenu.Get(app)->open);
    utassert(!view.Get(app)->inputMenu.Get(app)->open);
    utassert(!view.Get(app)->textMenu.Get(app)->open);
    TestAppFree(app);
}

static void LongPressOnAnInputInAContextMenuTriggerSelects() {
    App* app = TestAppNew();
    Entity<LongPressMenus> view = EntityNew<LongPressMenus>(app);
    InputState* input = &view.Get(app)->input;
    InputSetValue(input, StrL("quick select"));
    Window* win = TestWindowOpen(app, view, 640, 480);
    TestDraw(win);
    utassert(input->inputBounds.w > 0);
    Point at = {input->inputBounds.x + 24, input->inputBounds.CenterY()};
    DispatchLongPress(win, app, at);
    utassert(base::StrEq(InputSelectedValue(input), "quick"));
    utassert(!view.Get(app)->inputMenu.Get(app)->open);
    utassert(!view.Get(app)->rowMenu.Get(app)->open);
    TestAppFree(app);
}

static const TextHit* FindPaintedText(Window* win, const char* want) {
    for (int i = 0; i < len(win->paint.texts); i++) {
        if (base::StrEq(win->paint.texts[i].text, Str(want))) {
            return &win->paint.texts[i];
        }
    }
    return nullptr;
}

static void LongPressOnTextInAContextMenuTriggerSelects() {
    App* app = TestAppNew();
    Entity<LongPressMenus> view = EntityNew<LongPressMenus>(app);
    Window* win = TestWindowOpen(app, view, 640, 480);
    TestDraw(win);
    const TextHit* hit = FindPaintedText(win, "quick select");
    utassert(hit);
    if (!hit) {
        TestAppFree(app);
        return;
    }
    Point at = {hit->bounds.x + 4, hit->bounds.CenterY()};
    DispatchLongPress(win, app, at);
    char buf[32];
    int n = WindowSelectionText(win, buf, 32);
    utassert(base::StrEq(Str(buf, n), StrL("quick")));
    TouchSelectionSnapshot snap = {};
    utassert(WindowSelectionTouchSnapshot(win, &snap));
    utassert(!view.Get(app)->textMenu.Get(app)->open);
    TestAppFree(app);
}

// kit menu.rs nested_context_menu_uses_the_innermost_right_click_target.
// A right click on the inner trigger opens only that menu. A right click on
// the card, away from the button, opens only the ancestor menu.
struct NestedContextMenus {
    int innerChosen = 0;
    int outerChosen = 0;
    Entity<PopupMenuState> innerMenu;
    Entity<PopupMenuState> outerMenu;

    static void OnCopy(NestedContextMenus* self, Ctx* cx, const ClickEvent*) {
        self->innerChosen++;
        Notify(cx);
    }

    static void OnRemove(NestedContextMenus* self, Ctx* cx, const ClickEvent*) {
        self->outerChosen++;
        Notify(cx);
    }

    static El* Render(NestedContextMenus* self, Ctx* cx) {
        PopupMenu* inner =
            PopupMenu::New(cx, StrL("inner-menu"))
                ->Menu(StrL("Copy link"))
                ->OnClick(Listen(cx, &NestedContextMenus::OnCopy));
        self->innerMenu = inner->state;
        El* share = ContextMenu::New(cx, StrL("share-menu"))
                        ->Child(component::Button::New(cx, StrL("share"))
                                    ->Label(StrL("Share"))
                                    ->IntoEl())
                        ->Menu(inner)
                        ->IntoEl();
        El* title = Div(cx->a)
                        ->Id(StrL("card-title"))
                        ->H(40)
                        ->Child(TextEl(cx->a, StrL("Card")));
        PopupMenu* outer =
            PopupMenu::New(cx, StrL("outer-menu"))
                ->Menu(StrL("Remove card"))
                ->OnClick(Listen(cx, &NestedContextMenus::OnRemove));
        self->outerMenu = outer->state;
        El* card = Div(cx->a)
                       ->Id(StrL("card"))
                       ->FlexCol()
                       ->Gap(16)
                       ->W(320)
                       ->Child(title)
                       ->Child(share);
        return Div(cx->a)->SizeFull()->Pad(16)->Child(
            ContextMenu::New(cx, StrL("card-menu"))
                ->Child(card)
                ->Menu(outer)
                ->IntoEl());
    }
};

static void RightClickAt(Window* win, Point at) {
    TestSimulateMouseDown(win, at, MouseButton::Right);
    TestSimulateMouseUp(win, at, MouseButton::Right);
    TestDraw(win);
}

struct ClickBelowContextMenu {
    Entity<PopupMenuState> menu;
    bool occlude = false;
    bool nested = false;
    bool clicked = false;
    int windowClicks = 0;
    int menuClicks = 0;
    int windowWheels = 0;

    static void PressBelow(ClickBelowContextMenu* self, Ctx*,
                           const MouseDownEvent* ev) {
        if (ev->button == MouseButton::Left) self->clicked = true;
    }

    static void ClickWindow(ClickBelowContextMenu* self, Ctx*,
                            const ClickEvent*) {
        self->windowClicks++;
    }

    static void ClickMenu(ClickBelowContextMenu* self, Ctx*,
                          const ClickEvent*) {
        self->menuClicks++;
    }

    static void ScrollWindow(ClickBelowContextMenu* self, Ctx*,
                             const ScrollWheelEvent*) {
        self->windowWheels++;
    }

    static El* Render(ClickBelowContextMenu* self, Ctx* cx) {
        WindowOnUnhandledClick(cx->win, Listen(cx, &ClickWindow));
        WindowOnScrollWheel(cx->win, Listen(cx, &ScrollWindow));
        PopupMenu* menu = PopupMenu::New(cx, StrL("occlude-menu"))
                              ->Menu(StrL("Close"))
                              ->OnClick(Listen(cx, &ClickMenu));
        self->menu = menu->state;
        auto* trigger = ContextMenu::New(cx, StrL("occlude-trigger"))
                            ->Child(Div(cx->a)->H(30))
                            ->Menu(menu);
        if (self->occlude) trigger->Occlude(true);
        El* surface = Div(cx->a)
                          ->FlexCol()
                          ->SizeFull()
                          ->Child(trigger->IntoEl())
                          ->Child(Div(cx->a)->H(100)->OnMouseDown(
                              Listen(cx, &PressBelow)));
        return self->nested ? Div(cx->a)->SizeFull()->Child(surface->Deferred())
                            : surface;
    }
};

static bool ClickBelowOpenContextMenu(bool occlude, bool nested = false) {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<ClickBelowContextMenu>(app);
    auto* host = view.Get(app);
    host->occlude = occlude;
    host->nested = nested;
    Window* win = TestWindowOpen(app, view, 400, 200);
    RightClickAt(win, {50, 15});
    utassert(host->menu.Get(app)->open);
    TestSimulateScrollWheel(win, {50, 100}, {0, -48});
    utassert(host->windowWheels == 0);
    TestSimulateClick(win, {50, 100});
    utassert(!host->menu.Get(app)->open);
    if (occlude) utassert(host->windowClicks == 0);
    if (nested) {
        // The promoted menu still sits above its own backdrop.
        RightClickAt(win, {50, 15});
        auto* menu = host->menu.Get(app);
        Bounds bounds = menu->bounds;
        TestSimulateClick(win,
                          {bounds.x + bounds.w / 2, bounds.y + bounds.h / 2});
        utassert(host->menuClicks == 1 && !menu->open);
    }
    bool clicked = host->clicked;
    TestAppFree(app);
    return clicked;
}

// context_menu.rs
// occlude_keeps_the_click_that_closes_the_menu_from_reaching_the_ui_below.
static void OccludeKeepsTheClickThatClosesTheMenuFromReachingTheUiBelow() {
    utassert(!ClickBelowOpenContextMenu(true));
    utassert(!ClickBelowOpenContextMenu(true, true));
}

// context_menu.rs
// without_occlude_the_click_that_closes_the_menu_reaches_the_ui_below.
static void WithoutOccludeTheClickThatClosesTheMenuReachesTheUiBelow() {
    utassert(ClickBelowOpenContextMenu(false));
}

struct ContextMenuTooltipView {
    Entity<PopupMenuState> menu;
    FocusHandle triggerFocus;
    bool useRootTooltip = false;

    static El* Render(ContextMenuTooltipView* self, Ctx* cx) {
        if (!self->triggerFocus.IsValid()) {
            self->triggerFocus = FocusHandleNew(cx);
        }
        El* trigger = component::Button::New(cx, StrL("tooltip-trigger"))
                          ->Label(StrL("Trigger"))
                          ->Tooltip(StrL("Trigger tip"))
                          ->TrackFocus(self->triggerFocus)
                          ->IntoEl()
                          ->W(200)
                          ->H(40);
        trigger->rootTooltip = self->useRootTooltip;
        PopupMenu* menu = PopupMenu::New(cx, StrL("tip-popup"))
                              ->Label(StrL("Item"));
        self->menu = menu->state;
        El* area = ContextMenu::New(cx, StrL("tip-context"))
                       ->Child(Div(cx->a)->W(200)->H(40)->Child(trigger))
                       ->Menu(menu)
                       ->IntoEl();
        return Div(cx->a)->FlexRow()->Gap(20)->SizeFull()->Child(area)->Child(
            component::Button::New(cx, StrL("unrelated-tip-button"))
                ->Label(StrL("Unrelated"))
                ->Tooltip(StrL("Unrelated tip"))
                ->IntoEl()
                ->W(120)
                ->H(40));
    }
};

static bool ContextMenuTooltipPainted(Window* win) {
    for (const AccessibilityNode& node : win->accessibility) {
        if (node.info.role == AccessibilityRole::Tooltip) {
            return true;
        }
    }
    return false;
}

// context_menu.rs: opening_the_menu_hides_the_triggers_managed_tooltip.
static void OpeningTheMenuHidesTheTriggersManagedTooltip() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<ContextMenuTooltipView>(app);
    auto* host = view.Get(app);
    Window* win = TestWindowOpen(app, view, 400, 200);
    Point at = {50, 20};
    Point outside = {50, 120};
    FocusHandleFocus(win, host->triggerFocus);

    TestSimulateMouseMove(win, at);
    TestAdvanceClock(app, 1000);
    TestDraw(win);
    utassert(ContextMenuTooltipPainted(win));
    RightClickAt(win, at);
    utassert(host->menu.Get(app)->open);
    utassert(FocusHandleIsFocused(win, host->menu.Get(app)->focus));
    utassert(!ContextMenuTooltipPainted(win));
    TestAdvanceClock(app, 1000);
    TestDraw(win);
    utassert(!ContextMenuTooltipPainted(win));

    TestSimulateKeystrokes(win, "escape");
    TestDraw(win);
    utassert(!host->menu.Get(app)->open);
    utassert(FocusHandleIsFocused(win, host->triggerFocus));
    TestSimulateMouseMove(win, at);
    TestAdvanceClock(app, 1000);
    TestDraw(win);
    utassert(!ContextMenuTooltipPainted(win));

    TestSimulateMouseMove(win, outside);
    TestSimulateMouseMove(win, at);
    const auto* tooltip = TooltipShowing(win);
    utassert(tooltip && tooltip->hasPending && tooltip->showTask);
    TestSimulateKeystrokes(win, "shift-f10");
    TestDraw(win);
    utassert(host->menu.Get(app)->open);
    utassert(tooltip && !tooltip->hasPending && !tooltip->showTask);
    TestAdvanceClock(app, 1000);
    TestDraw(win);
    utassert(!ContextMenuTooltipPainted(win));

    TestSimulateKeystrokes(win, "escape");
    TestSimulateMouseMove(win, outside);
    TestSimulateMouseMove(win, at);
    TestAdvanceClock(app, 1000);
    TestDraw(win);
    utassert(ContextMenuTooltipPainted(win));

    // Dispatching the keyboard action while hovering a sibling must leave
    // that sibling's tip alone. No keyboard modality change is simulated.
    TestSimulateMouseMove(win, {270, 20});
    TestAdvanceClock(app, 1000);
    TestDraw(win);
    utassert(TestDispatchAction(win, menu::ShowContextMenu()));
    TestDraw(win);
    tooltip = TooltipShowing(win);
    utassert(tooltip && tooltip->hasContent &&
             StrEq(tooltip->content.text, StrL("Unrelated tip")));
    utassert(ContextMenuTooltipPainted(win));
    TestAppFree(app);
}

static void ContextMenusKeepIndependentTooltipOverlays() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<ContextMenuTooltipView>(app);
    view.Get(app)->useRootTooltip = true;
    Window* win = TestWindowOpen(app, ShellRoot::New(app, view.id), 400, 200);
    Point at = {50, 20};
    TestSimulateMouseMove(win, at);
    TestAdvanceClock(app, 1000);
    TestDraw(win);
    auto* rootTip = Entity<TooltipOverlay>{win->rootTooltip}.Get(app);
    utassert(rootTip && rootTip->hasContent);

    auto programmatic = EntityNew<TooltipOverlay>(app);
    win->tooltip = programmatic.id;
    auto* nativeTip = programmatic.Get(app);
    Ctx cx = {app, win, win->frameArena, programmatic.id};
    TooltipRequest request =
        TooltipRequest::Text({270, 100, 40, 20}, StrL("Programmatic tip"));
    nativeTip->RequestShow(request.WithShowDelay(0), win, &cx);
    TestDraw(win);
    // Opening from the keyboard exercises targeted dismissal without the
    // native mouse-down rule, which clears both overlays.
    FocusHandleFocus(win, view.Get(app)->triggerFocus);
    utassert(TestDispatchAction(win, menu::ShowContextMenu()));
    TestDraw(win);
    utassert(view.Get(app)->menu.Get(app)->open);
    utassert(rootTip && !rootTip->hasContent);
    utassert(nativeTip->hasContent &&
             StrEq(nativeTip->content.text, StrL("Programmatic tip")));
    TestAppFree(app);
}

static void NestedContextMenuUsesTheInnermostRightClick() {
    App* app = TestAppNew();
    Entity<NestedContextMenus> view = EntityNew<NestedContextMenus>(app);
    Window* win = TestWindowOpen(app, view, 640, 480);
    TestDraw(win);
    // Button labels are not text hits. The card is the tall hit; the share
    // button is the short one inside it. The title is the card's top band.
    Bounds card = {};
    Bounds share = {};
    for (int i = 0; i < len(win->paint.hits); i++) {
        Bounds b = win->paint.hits[i].bounds;
        if (b.h > card.h) {
            share = card;
            card = b;
        } else if (b.h > share.h) {
            share = b;
        }
    }
    utassert(card.h > share.h && share.h > 0);
    Point shareAt = {share.CenterX(), share.CenterY()};
    Point titleAt = {card.x + 24, card.y + 12};
    RightClickAt(win, shareAt);
    NestedContextMenus* self = view.Get(app);
    utassert(self->innerMenu.Get(app)->open);
    utassert(!self->outerMenu.Get(app)->open);
    TestSimulateKeystrokes(win, "down");
    TestDraw(win);
    utassert(self->innerMenu.Get(app)->selected == 0);
    TestSimulateKeystrokes(win, "enter");
    TestDraw(win);
    utassert(!self->innerMenu.Get(app)->open);
    utassert(self->innerChosen == 1);
    utassert(self->outerChosen == 0);

    RightClickAt(win, titleAt);
    utassert(!self->innerMenu.Get(app)->open);
    utassert(self->outerMenu.Get(app)->open);
    TestSimulateKeystrokes(win, "escape");
    TestDraw(win);
    utassert(!self->outerMenu.Get(app)->open);
    utassert(self->innerChosen == 1);
    utassert(self->outerChosen == 0);

    RightClickAt(win, titleAt);
    TestSimulateKeystrokes(win, "down");
    TestDraw(win);
    utassert(self->outerMenu.Get(app)->selected == 0);
    TestSimulateKeystrokes(win, "enter");
    TestDraw(win);
    utassert(!self->outerMenu.Get(app)->open);
    utassert(self->innerChosen == 1);
    utassert(self->outerChosen == 1);
    TestAppFree(app);
}

static void LongPressOnBlankSpaceInATextTriggerOpensTheMenu() {
    App* app = TestAppNew();
    Entity<LongPressMenus> view = EntityNew<LongPressMenus>(app);
    Window* win = TestWindowOpen(app, view, 640, 480);
    TestDraw(win);
    Bounds box = HitBounds(win, 103);
    utassert(box.h > 40);
    Point at = {box.Right() - 12, box.Bottom() - 12};
    DispatchLongPress(win, app, at);
    char buf[32];
    int n = WindowSelectionText(win, buf, 32);
    utassert(n == 0);
    utassert(view.Get(app)->textMenu.Get(app)->open);
    utassert(!view.Get(app)->rowMenu.Get(app)->open);
    TestAppFree(app);
}

// crates/component/src/menu/context_menu.rs
// menu_takes_focus_before_its_first_frame. The frame that draws the menu
// must begin with focus already on the menu. Recording it at the start of
// render is the stand-in for the accessibility node a frame may claim once.
struct FocusRecordingMenu {
    FocusHandle contentFocus = {};
    bool contentFocusedAtRender = false;
    Entity<PopupMenuState> menu;

    static El* Render(FocusRecordingMenu* self, Ctx* cx) {
        self->contentFocusedAtRender =
            FocusHandleIsFocused(cx->win, self->contentFocus);
        PopupMenu* menu = PopupMenu::New(cx, StrL("close-menu"))
                              ->Menu(StrL("Close"));
        self->menu = menu->state;
        El* content = Div(cx->a)
                          ->Id(StrL("content"))
                          ->H(40)
                          ->W(kFill)
                          ->TrackFocus(self->contentFocus);
        El* tab = Div(cx->a)->Id(StrL("tab"))->H(60)->W(kFill);
        return Div(cx->a)->SizeFull()->FlexCol()->Child(content)->Child(
            ContextMenu::New(cx, StrL("tab-menu"))
                ->Child(tab)
                ->Menu(menu)
                ->IntoEl());
    }
};

static void RightToLeftContextMenuAnchorsAtThePointer() {
    App* app = TestAppNew();
    LayoutDirectionSetGlobal(app, LayoutDirection::Rtl);
    auto view = EntityNew<FocusRecordingMenu>(app);
    Window* win = TestWindowOpen(app, view, 640, 480);
    TestDraw(win);
    PopupMenuState* menu = view.Get(app)->menu.Get(app);
    RightClickAt(win, {280, 70});
    utassert(menu->open);
    utassertnear(menu->bounds.Right(), 280.f);
    TestSimulateKeystrokes(win, "escape");
    TestDraw(win);
    RightClickAt(win, {24, 70});
    utassert(menu->open);
    utassertnear(menu->bounds.x, kPopupWindowMargin);
    TestAppFree(app);
}

// context_menu.rs the_menu_stays_off_the_window_shadow. The shadow of a
// client-decorated window takes no pointer input, so a menu opened by the
// window's corner has to stay inside the visible frame.
struct FullWindowTrigger {
    Entity<PopupMenuState> menu;

    static El* Render(FullWindowTrigger* self, Ctx* cx) {
        // What WindowBorder does each frame.
        cx->win->paint.clientInset = cx->win->clientInset;
        PopupMenu* menu = PopupMenu::New(cx, StrL("full-menu"))
                              ->Menu(StrL("Close"));
        self->menu = menu->state;
        return Div(cx->a)
            ->SizeFull()
            ->Child(ContextMenu::New(cx, StrL("trigger"))
                        ->Child(Div(cx->a)->SizeFull())
                        ->Menu(menu)
                        ->IntoEl());
    }
};

static void TheMenuStaysOffTheWindowShadow(float shadow) {
    App* app = TestAppNew();
    auto view = EntityNew<FullWindowTrigger>(app);
    Window* win = TestWindowOpen(app, view, 640, 480);
    win->opts.clientTitleBar = shadow > 0;
    win->clientInset = shadow;
    TestDraw(win);
#if GPUI_OS_LINUX
    // A window with no X11 window behind it is server-decorated.
    shadow = 0;
#endif
    PopupMenuState* menu = view.Get(app)->menu.Get(app);
    // Find the menu's size, then open it where its bottom edge would land on
    // the shadow without crossing the window's outer edge.
    RightClickAt(win, {100, 100});
    utassert(menu->open);
    utassertnear(menu->bounds.x, 100.f);
    utassertnear(menu->bounds.y, 100.f);
    Bounds size = menu->bounds;
    TestSimulateKeystrokes(win, "escape");
    TestDraw(win);
    RightClickAt(win, {640 - size.w - 2, 480 - size.h - 2});
    utassert(menu->open);
    utassertnear(menu->bounds.Right(), 640 - shadow - kPopupWindowMargin);
    utassertnear(menu->bounds.Bottom(), 480 - shadow - kPopupWindowMargin);
    TestSimulateKeystrokes(win, "escape");
    TestDraw(win);
    // The pointer is outside the menu here. Its release leaves it open.
    RightClickAt(win, {637, 477});
    utassert(menu->open);
    TestAppFree(app);
}

static void MenuTakesFocusBeforeItsFirstFrame() {
    App* app = TestAppNew();
    Entity<FocusRecordingMenu> view = EntityNew<FocusRecordingMenu>(app);
    FocusRecordingMenu* root = view.Get(app);
    root->contentFocus = FocusHandleNew(app);
    Window* win = TestWindowOpen(app, view, 640, 480);
    FocusHandleFocus(win, root->contentFocus);
    TestDraw(win);
    utassert(root->contentFocusedAtRender);

    // The tab sits under the 40px content row. (50, 70) is inside it.
    TestSimulateMouseDown(win, {50, 70}, MouseButton::Right);
    utassert(!root->contentFocusedAtRender);
    PopupMenuState* menu = root->menu.Get(app);
    utassert(menu && menu->open);
    utassert(menu && FocusHandleIsFocused(win, menu->focus));
    utassert(!FocusHandleIsFocused(win, root->contentFocus));
    TestAppFree(app);
}

// crates/kit/tests/menu.rs
// hovering_away_from_a_keyboard_entered_submenu_refocuses_its_parent.
// Entering a submenu with the keyboard and then pointing at another parent
// item closes the submenu while it still holds focus. The parent takes that
// focus back, so Escape still dismisses the menu.
struct SubmenuHoverMenu {
    Entity<PopupMenuState> menu;
    Entity<PopupMenuState> submenu;

    static El* Render(SubmenuHoverMenu* self, Ctx* cx) {
        PopupMenu* sub = PopupMenu::New(cx, StrL("submenu"))
                             ->Menu(StrL("Save copy"));
        PopupMenu* menu = PopupMenu::New(cx, StrL("parent-menu"))
                              ->Menu(StrL("Copy"))
                              ->Submenu(StrL("More"), sub);
        self->menu = menu->state;
        self->submenu = sub->state;
        El* tab = Div(cx->a)->Id(StrL("tab"))->H(80)->W(320);
        return Div(cx->a)->SizeFull()->Child(ContextMenu::New(cx, StrL("wrap"))
                                                 ->Child(tab)
                                                 ->Menu(menu)
                                                 ->IntoEl());
    }
};

static void HoveringAwayFromAKeyboardEnteredSubmenuRefocusesItsParent() {
    App* app = TestAppNew();
    Entity<SubmenuHoverMenu> view = EntityNew<SubmenuHoverMenu>(app);
    Window* win = TestWindowOpen(app, view, 640, 480);
    TestSimulateMouseDown(win, {40, 40}, MouseButton::Right);
    SubmenuHoverMenu* self = view.Get(app);
    PopupMenuState* menu = self->menu.Get(app);
    PopupMenuState* sub = self->submenu.Get(app);
    utassert(menu && menu->open);

    TestSimulateKeystrokes(win, "down down right");
    utassert(menu->openSubmenu == 1);
    utassert(FocusHandleContainsFocused(win, sub->focus));

    Bounds box = menu->bounds;
    utassert(box.h > 20);
    TestSimulateMouseMove(win, {box.x + 12, box.y + 17});
    utassert(menu->openSubmenu < 0);
    utassert(FocusHandleContainsFocused(win, menu->focus));
    utassert(!FocusHandleContainsFocused(win, sub->focus));

    TestSimulateKeystrokes(win, "escape");
    utassert(!menu->open);
    TestAppFree(app);
}

// MenuWithAction used to run from the row's OnClickAction only, so Enter
// closed the menu and never dispatched. The row now carries the action, and
// confirm — click or Enter — dispatches it once before the menu goes.
static uint32_t MenuRowAction() {
    return ActionOf(StrL("test::PopupMenuRow"));
}

struct ActionMenu {
    bool withContext = false;
    int fieldRuns = 0;
    int rootRuns = 0;
    int clicks = 0;
    int64_t arg = 0;
    bool atMenu = false;
    FocusHandle field = {};
    Entity<PopupMenuState> menu;
    Entity<PopupMenuState> sub;

    static void OnField(ActionMenu* self, Ctx* cx, const ActionEvent* ev) {
        self->fieldRuns++;
        self->arg = ev->arg;
        PopupMenuState* menu = self->menu.Get(cx);
        self->atMenu =
            menu && menu->open && FocusHandleIsFocused(cx->win, menu->focus);
        Notify(cx);
    }

    static void OnRoot(ActionMenu* self, Ctx* cx, const ActionEvent* ev) {
        self->rootRuns++;
        self->arg = ev->arg;
        PopupMenuState* menu = self->menu.Get(cx);
        self->atMenu =
            menu && menu->open && FocusHandleIsFocused(cx->win, menu->focus);
        Notify(cx);
    }

    static void OnClick(ActionMenu* self, Ctx* cx, const ClickEvent*) {
        self->clicks++;
        Notify(cx);
    }

    static El* Render(ActionMenu* self, Ctx* cx) {
        PopupMenu* sub =
            PopupMenu::New(cx, StrL("action-sub"))
                ->MenuWithAction(StrL("Nested"), MenuRowAction(), 9);
        PopupMenu* menu = PopupMenu::New(cx, StrL("action-menu"))
                              ->MenuWithAction(StrL("Run"), MenuRowAction(), 7)
                              ->Menu(StrL("Click"))
                              ->OnClick(Listen(cx, &ActionMenu::OnClick))
                              ->Link(StrL("Site"), StrL("https://example.com"))
                              ->Submenu(StrL("More"), sub);
        if (self->withContext) {
            menu->ActionContext("Input");
        }
        self->menu = menu->state;
        self->sub = sub->state;
        El* field =
            Div(cx->a)
                ->Id(StrL("field"))
                ->H(36)
                ->W(kFill)
                ->TrackFocus(self->field)
                ->OnAction(MenuRowAction(), Listen(cx, &ActionMenu::OnField));
        El* page =
            Div(cx->a)
                ->Id(StrL("page"))
                ->SizeFull()
                ->FlexCol()
                ->OnAction(MenuRowAction(), Listen(cx, &ActionMenu::OnRoot))
                ->Child(field)
                ->Child(Div(cx->a)->Id(StrL("pad"))->Flex1()->W(kFill));
        return ContextMenu::New(cx, StrL("action-ctx"))
            ->Child(page)
            ->Menu(menu)
            ->IntoEl();
    }
};

static int ActionRuns(const ActionMenu* self) {
    return self->withContext ? self->fieldRuns : self->rootRuns;
}

static void KeyboardConfirmDispatchesAMenuAction(bool withContext) {
    App* app = TestAppNew();
    Entity<ActionMenu> view = EntityNew<ActionMenu>(app);
    ActionMenu* self = view.Get(app);
    self->withContext = withContext;
    self->field = FocusHandleNew(app);
    Window* win = TestWindowOpen(app, view, 640, 480);
    TestFocus(win, self->field);
    RightClickAt(win, {40, 80});

    PopupMenuState* menu = self->menu.Get(app);
    utassert(menu && menu->open);
    utassert(len(menu->rows) == 4);
    utassert(menu->rows[0].action == MenuRowAction());
    utassert(menu->rows[0].actionArg == 7);
    utassert(!menu->rows[0].handler.IsValid());
    utassert(menu->rows[0].actionFocus.IsValid() == withContext);
    if (withContext) {
        utassert(menu->rows[0].actionFocus == self->field);
    }
    utassert(menu->rows[1].handler.IsValid() && menu->rows[1].action == 0);
    utassert(menu->rows[2].link && menu->rows[2].action == 0);
    utassert(!menu->rows[2].handler.IsValid());
    utassert(menu->rows[3].submenu && menu->rows[3].action == 0);

    TestSimulateKeystrokes(win, "down enter");
    utassert(ActionRuns(self) == 1);
    utassert(self->arg == 7);
    utassert(self->atMenu);
    utassert(self->withContext ? self->rootRuns == 0 : self->fieldRuns == 0);
    utassert(!menu->open);

    RightClickAt(win, {40, 80});
    utassert(menu->open);
    // A menu row suppresses selection, so its label is not a text hit. The
    // first row sits just inside the menu's top edge.
    Bounds box = menu->bounds;
    utassert(box.w > 40 && box.h > 26);
    TestSimulateClick(win, {box.x + 24, box.y + 17});
    utassert(ActionRuns(self) == 2);
    utassert(self->arg == 7);
    utassert(self->atMenu);
    utassert(!menu->open);

    RightClickAt(win, {40, 80});
    TestSimulateKeystrokes(win, "down down enter");
    utassert(self->clicks == 1);
    utassert(ActionRuns(self) == 2);
    utassert(!menu->open);

    RightClickAt(win, {40, 80});
    TestSimulateKeystrokes(win, "down down down down enter");
    utassert(menu->open && menu->openSubmenu == 3);
    utassert(ActionRuns(self) == 2);
    utassert(self->clicks == 1);
    PopupMenuState* sub = self->sub.Get(app);
    utassert(sub && sub->open);
    if (withContext && sub && len(sub->rows) > 0) {
        utassert(sub->rows[0].actionFocus == self->field);
        utassert(sub->rows[0].actionArg == 9);
    }
    TestSimulateKeystrokes(win, "down enter");
    utassert(ActionRuns(self) == 3);
    utassert(self->arg == 9);
    utassert(self->clicks == 1);
    utassert(!menu->open);
    TestAppFree(app);
}

static void KeyboardConfirmDispatchesAMenuActionInContext() {
    KeyboardConfirmDispatchesAMenuAction(true);
}

static void KeyboardConfirmDispatchesAMenuActionWithoutAContext() {
    KeyboardConfirmDispatchesAMenuAction(false);
}

// The listener is on the trigger, which is a sibling of the open menu. The
// page behind both also listens, so an ancestor walk from the menu would
// reach the page and miss the trigger. Naming an action context is what
// sends the action to previousFocus instead.
static uint32_t TriggerMenuAction() {
    return ActionOf(StrL("test::PopupMenuTrigger"));
}

struct TriggerActionMenu {
    bool nested = false;
    int runs = 0;
    int decoy = 0;
    int64_t arg = 0;
    FocusHandle trigger = {};
    Entity<PopupMenuState> menu;
    Entity<PopupMenuState> sub;

    static void OnTrigger(TriggerActionMenu* self, Ctx* cx,
                          const ActionEvent* ev) {
        self->runs++;
        self->arg = ev->arg;
        Notify(cx);
    }

    static void OnDecoy(TriggerActionMenu* self, Ctx* cx, const ActionEvent*) {
        self->decoy++;
        Notify(cx);
    }

    static El* Render(TriggerActionMenu* self, Ctx* cx) {
        PopupMenu* menu = PopupMenu::New(cx, StrL("trigger-menu"))
                              ->ActionContext("Input");
        if (self->nested) {
            PopupMenu* sub =
                PopupMenu::New(cx, StrL("trigger-sub"))
                    ->MenuWithAction(StrL("Nested"), TriggerMenuAction(), 9);
            menu->Submenu(StrL("More"), sub);
            self->sub = sub->state;
        } else {
            menu->MenuWithAction(StrL("Run"), TriggerMenuAction(), 42);
        }
        self->menu = menu->state;
        El* trigger = Div(cx->a)
                          ->Id(StrL("trigger"))
                          ->H(32)
                          ->W(160)
                          ->TrackFocus(self->trigger)
                          ->OnAction(TriggerMenuAction(),
                                     Listen(cx, &TriggerActionMenu::OnTrigger));
        return Div(cx->a)
            ->Id(StrL("page"))
            ->SizeFull()
            ->Pad(8)
            ->OnAction(TriggerMenuAction(),
                       Listen(cx, &TriggerActionMenu::OnDecoy))
            ->Child(DropdownMenu::New(cx, StrL("trigger-drop"))
                        ->Trigger(trigger)
                        ->Menu(menu)
                        ->IntoEl());
    }
};

// The trigger is the 160×32 box. Its label is not painted, so the hit is
// what names it.
static Point TriggerHit(Window* win) {
    for (int i = 0; i < len(win->paint.hits); i++) {
        Bounds b = win->paint.hits[i].bounds;
        if (b.w > 150 && b.w < 170 && b.h > 28 && b.h < 36) {
            return {b.x + b.w * 0.5f, b.y + b.h * 0.5f};
        }
    }
    return {40, 24};
}

static void ConfirmOnTheTriggerRunsItsListenerOnce() {
    App* app = TestAppNew();
    Entity<TriggerActionMenu> view = EntityNew<TriggerActionMenu>(app);
    TriggerActionMenu* self = view.Get(app);
    self->trigger = FocusHandleNew(app);
    Window* win = TestWindowOpen(app, view, 640, 480);
    TestFocus(win, self->trigger);
    TestSimulateClick(win, TriggerHit(win));

    PopupMenuState* menu = self->menu.Get(app);
    utassert(menu && menu->open);
    utassert(menu->previousFocus == self->trigger);
    utassert(len(menu->rows) == 1);
    utassert(menu->rows[0].action == TriggerMenuAction());
    utassert(menu->rows[0].actionArg == 42);
    utassert(!menu->rows[0].handler.IsValid());
    utassert(menu->rows[0].actionFocus == self->trigger);

    TestDispatchAction(win, action::SelectDown());
    utassert(menu->selected == 0);
    TestDispatchAction(win, action::Confirm());
    utassert(self->runs == 1);
    utassert(self->arg == 42);
    utassert(self->decoy == 0);
    utassert(!menu->open);
    TestAppFree(app);
}

static void ConfirmInASubmenuUsesTheRootPreviousFocus() {
    App* app = TestAppNew();
    Entity<TriggerActionMenu> view = EntityNew<TriggerActionMenu>(app);
    TriggerActionMenu* self = view.Get(app);
    self->nested = true;
    self->trigger = FocusHandleNew(app);
    Window* win = TestWindowOpen(app, view, 640, 480);
    TestFocus(win, self->trigger);
    TestSimulateClick(win, TriggerHit(win));

    PopupMenuState* menu = self->menu.Get(app);
    utassert(menu && menu->open);
    utassert(menu->previousFocus == self->trigger);
    utassert(len(menu->rows) == 1);
    utassert(menu->rows[0].submenu);
    utassert(menu->rows[0].action == 0);

    TestDispatchAction(win, action::SelectDown());
    utassert(menu->selected == 0);
    // Right opens the submenu. Its own previousFocus stays empty; the row's
    // action is sent to the root menu's previousFocus, which is the trigger.
    TestDispatchAction(win, action::SelectRight());
    utassert(menu->openSubmenu == 0);
    PopupMenuState* sub = self->sub.Get(app);
    utassert(sub && sub->open);
    utassert(len(sub->rows) == 1);
    utassert(sub->rows[0].action == TriggerMenuAction());
    utassert(sub->rows[0].actionArg == 9);
    utassert(sub->rows[0].actionFocus == menu->previousFocus);
    utassert(sub->rows[0].actionFocus == self->trigger);

    TestDispatchAction(win, action::SelectDown());
    utassert(sub->selected == 0);
    TestDispatchAction(win, action::Confirm());
    utassert(self->runs == 1);
    utassert(self->arg == 9);
    utassert(self->decoy == 0);
    utassert(!menu->open);
    TestAppFree(app);
}

struct ClickEventMenu {
    int n = 0;
    ClickEvent ev = {};

    static void OnItem(ClickEventMenu* self, Ctx*, const ClickEvent* ev) {
        self->n++;
        if (ev) {
            self->ev = *ev;
        }
    }
    static El* Render(ClickEventMenu* self, Ctx* cx) {
        (void)self;
        El* content =
            Div(cx->a)->Id(StrL("custom-menu-content"))->W(100)->H(20);
        return PopupMenu::New(cx, StrL("event-menu"))
            ->Element(content)
            ->ItemAccessibilityLabel(StrL("Custom"))
            ->OnClick(Listen(cx, &ClickEventMenu::OnItem))
            ->IntoEl();
    }
};

static El* FindMenuContent(El* e) {
    if (!e) {
        return nullptr;
    }
    if (e->id.s && StrEq(e->id, StrL("custom-menu-content"))) {
        return e;
    }
    for (El* c = e->first; c; c = c->next) {
        if (El* hit = FindMenuContent(c)) {
            return hit;
        }
    }
    return nullptr;
}

// custom_menu_item_preserves_mouse_event. The row's handler sees the click
// that landed on it, including a double click's count and its modifiers.
static void CustomMenuItemPreservesMouseEvent() {
    App* app = TestAppNew();
    Entity<ClickEventMenu> view = EntityNew<ClickEventMenu>(app);
    Window* win = TestWindowOpen(app, view, 400, 240);
    El* root = EntityRender(app, win, win->frameArena, view.id);
    const RuntimeStyle& th = RuntimeStyleNow(app);
    LayoutEl(&win->paint, root, 0, 0, win->paint.viewW, win->paint.viewH,
             th.fontSize, th.foreground);
    El* item = FindMenuContent(root);
    utassert(item && item->w > 0 && item->h > 0);
    if (!item) {
        TestAppFree(app);
        return;
    }
    Point at = {item->x + item->w * 0.5f, item->y + item->h * 0.5f};
    Modifiers shift = {};
    shift.shift = true;
    TestSimulateMouseDown(win, at, MouseButton::Left, shift, 2);
    TestSimulateMouseUp(win, at, MouseButton::Left, shift, 2);
    ClickEventMenu* self = view.Get(app);
    utassert(self->n == 1);
    utassert(self->ev.keyboard == false);
    utassert(self->ev.clickCount == 2);
    utassert(self->ev.modifiers.shift);
    utassert(TestNear(self->ev.x, at.x) && TestNear(self->ev.y, at.y));
    TestAppFree(app);
}

// menu.rs: activating_a_submenu_enters_it_without_dismissing_its_parent
// and submenu_activation_skips_disabled_items. Click and Enter both enter
// an enabled submenu, select its first clickable row and focus it.
struct SubmenuActivationMenu {
    bool saved = false;
    Entity<PopupMenuState> menu;
    Entity<PopupMenuState> more;
    Entity<PopupMenuState> nope;
    Entity<PopupMenuState> commands;

    static void OnSave(SubmenuActivationMenu* self, Ctx* cx,
                       const ClickEvent*) {
        self->saved = true;
        Notify(cx);
    }

    static El* Render(SubmenuActivationMenu* self, Ctx* cx) {
        PopupMenu* more =
            PopupMenu::New(cx, StrL("more-menu"))
                ->Menu(StrL("Save copy"))
                ->OnClick(Listen(cx, &SubmenuActivationMenu::OnSave));
        PopupMenu* nope = PopupMenu::New(cx, StrL("nope-menu"))
                              ->Menu(StrL("Unavailable"));
        PopupMenu* commands =
            PopupMenu::New(cx, StrL("commands-menu"))
                ->Menu(StrL("Unavailable"))
                ->Disabled(true)
                ->Menu(StrL("Save copy"))
                ->OnClick(Listen(cx, &SubmenuActivationMenu::OnSave));
        PopupMenu* menu =
            PopupMenu::New(cx, StrL("parent-menu"))
                ->Menu(StrL("Unavailable"))
                ->Disabled(true)
                ->Menu(StrL("Save"))
                ->OnClick(Listen(cx, &SubmenuActivationMenu::OnSave))
                ->Submenu(StrL("More"), more)
                ->Submenu(StrL("Nope"), nope)
                ->Disabled(true)
                ->Submenu(StrL("More commands"), commands);
        self->menu = menu->state;
        self->more = more->state;
        self->nope = nope->state;
        self->commands = commands->state;
        El* tab = Div(cx->a)->Id(StrL("tab"))->H(80)->W(320);
        return Div(cx->a)->SizeFull()->Child(ContextMenu::New(cx, StrL("wrap"))
                                                 ->Child(tab)
                                                 ->Menu(menu)
                                                 ->IntoEl());
    }
};

static Point MenuRowPoint(Bounds box, int ix) {
    // p_1 and a 26px row with a 2px gap. The first row's centre is 17px
    // in, and each following row is 28px further.
    return {box.x + 24, box.y + 17 + ix * 28.f};
}

static void ActivatingASubmenuEntersItWithoutDismissingItsParent() {
    App* app = TestAppNew();
    Entity<SubmenuActivationMenu> view = EntityNew<SubmenuActivationMenu>(app);
    Window* win = TestWindowOpen(app, view, 640, 480);
    RightClickAt(win, {40, 40});
    SubmenuActivationMenu* self = view.Get(app);
    PopupMenuState* menu = self->menu.Get(app);
    PopupMenuState* more = self->more.Get(app);
    utassert(menu && menu->open && len(menu->rows) == 5);
    utassert(menu->rows[2].submenu && menu->rows[2].submenuSelect == 0);
    utassert(menu->rows[4].submenu && menu->rows[4].submenuSelect == 1);

    TestSimulateKeystrokes(win, "down down");
    utassert(menu->selected == 2);
    TestSimulateKeystrokes(win, "enter");
    utassert(menu->open && menu->openSubmenu == 2);
    utassert(more && more->selected == 0);
    utassert(FocusHandleContainsFocused(win, more->focus));
    utassert(!self->saved);
    TestSimulateKeystrokes(win, "enter");
    utassert(self->saved);
    utassert(!menu->open);

    self->saved = false;
    RightClickAt(win, {40, 40});
    utassert(menu->open);
    Bounds box = menu->bounds;
    utassert(box.h > 80);
    TestSimulateClick(win, MenuRowPoint(box, 2));
    utassert(menu->open && menu->openSubmenu == 2);
    utassert(more->selected == 0);
    utassert(FocusHandleContainsFocused(win, more->focus));
    utassert(!self->saved);
    TestSimulateKeystrokes(win, "escape");
    TestSimulateKeystrokes(win, "escape");

    RightClickAt(win, {40, 40});
    box = menu->bounds;
    TestSimulateMouseMove(win, MenuRowPoint(box, 0));
    utassert(menu->selected == -1);
    TestSimulateKeystrokes(win, "enter");
    utassert(menu->open && !self->saved);

    TestSimulateClick(win, MenuRowPoint(box, 4));
    PopupMenuState* commands = self->commands.Get(app);
    utassert(menu->openSubmenu == 4);
    utassert(commands && commands->selected == 1);
    utassert(FocusHandleContainsFocused(win, commands->focus));
    Bounds child = commands->bounds;
    utassert(child.w > 20);
    // Pointing at a disabled row drops the selection the submenu opened
    // with, so Enter cannot run "Save copy" from under another row.
    TestSimulateMouseMove(win, MenuRowPoint(child, 0));
    utassert(commands->selected == -1);
    utassert(menu->open && menu->openSubmenu == 4);
    TestSimulateKeystrokes(win, "enter");
    utassert(menu->open && menu->openSubmenu == 4);
    utassert(!self->saved);

    // A disabled submenu neither opens on hover nor stays open under the
    // pointer: the row that cannot be chosen clears the selection.
    PopupMenuState* nope = self->nope.Get(app);
    TestSimulateMouseMove(win, MenuRowPoint(box, 3));
    utassert(menu->selected == -1);
    utassert(menu->openSubmenu < 0);
    utassert(nope && !nope->open);
    TestSimulateKeystrokes(win, "enter");
    utassert(menu->open && !self->saved);
    utassert(FocusHandleContainsFocused(win, menu->focus));
    TestAppFree(app);
}

// popup_menu.rs a_disabled_submenu_does_not_open_on_hover.
static void ADisabledSubmenuDoesNotOpenOnHover() {
    App* app = TestAppNew();
    auto entity = EntityNew<SubmenuActivationMenu>(app);
    Window* win = TestWindowOpen(app, entity, 640, 480);
    RightClickAt(win, {40, 40});
    auto* self = entity.Get(app);
    auto* menu = self->menu.Get(app);
    auto* disabled = self->nope.Get(app);
    Bounds box = menu->bounds;
    TestSimulateMouseMove(win, MenuRowPoint(box, 3));
    TestDraw(win);
    utassert(menu->selected == -1);
    utassert(menu->openSubmenu == -1);
    utassert(disabled && !disabled->open);
    TestSimulateMouseMove(win, MenuRowPoint(box, 1));
    TestDraw(win);
    utassert(menu->selected == 1);
    TestAppFree(app);
}

static El* MenuItemNamed(El* e, const char* label) {
    if (!e) {
        return nullptr;
    }
    if (e->accessibility.role == AccessibilityRole::MenuItem &&
        base::StrEq(e->accessibility.label, Str(label))) {
        return e;
    }
    for (El* c = e->first; c; c = c->next) {
        if (El* hit = MenuItemNamed(c, label)) {
            return hit;
        }
    }
    return nullptr;
}

// popup_menu.rs an_item_icon_keeps_the_size_it_was_given.
static void AnItemIconKeepsTheSizeItWasGiven() {
    App* app = TestAppNew();
    Arena* a = ArenaNew();
    Ctx cx = {app, nullptr, a, {}};
    El* menu = PopupMenu::New(&cx, StrL("icon-menu"))
                   ->Menu(StrL("Medium"), Icon::New(&cx, IconName::Search)
                                              ->Size(UiSize::Medium))
                   ->Menu(StrL("Styled"), Icon::New(&cx, IconName::Search)
                                              ->Size(Rems(&cx, 1.25f)))
                   ->Menu(StrL("Default"), IconName::Search)
                   ->IntoEl();
    const char* names[] = {"Medium", "Styled", "Default"};
    const float sizes[] = {16, 20, 12};
    for (int i = 0; i < 3; i++) {
        El* row = MenuItemNamed(menu, names[i]);
        El* icon = row && row->first ? row->first->first : nullptr;
        utassert(icon && icon->kind == ElKind::Icon &&
                 icon->style.width == sizes[i] &&
                 icon->style.height == sizes[i]);
    }
    ArenaDelete(a);
    TestAppFree(app);
}

// popup_menu.rs: a row sits p_1 inside the popup, so its radius is the
// popup's minus that inset. Small uses the same radius.
static void MenuRowsAreConcentricWithThePopup() {
    App* app = TestAppNew();
    component::Init(app);
    Arena* a = ArenaNew();
    Ctx cx = {app, nullptr, a, {}};
    const Theme& th = ThemeNow(app);
    float expect = component::ConcentricRadius(th.radius, Rems(&cx, 0.25f));
    El* menu =
        PopupMenu::New(&cx, StrL("radius-menu"))->Menu(StrL("One"))->IntoEl();
    El* row = MenuItemNamed(menu, "One");
    utassert(row);
    utassertnear(row->style.radius, expect);
    El* smallMenu = PopupMenu::New(&cx, StrL("radius-small"))
                        ->WithSize(UiSize::Small)
                        ->Menu(StrL("Two"))
                        ->IntoEl();
    El* smallRow = MenuItemNamed(smallMenu, "Two");
    utassert(smallRow);
    utassertnear(smallRow->style.radius, expect);
    ArenaDelete(a);
    TestAppFree(app);
}

// kit rendering.rs menu_separator_is_one_line_at_any_radius. Rust reads the
// pixels; this reads the 2px box and the 1px border along its bottom, at any
// theme radius and in a scrolling menu.
struct SeparatorMenu {
    bool scrollable = false;
    Bounds* rule = nullptr;

    static El* Rule(El* e) {
        for (El* c = e ? e->first : nullptr; c; c = c->next) {
            if (c->style.borderB > 0) return c;
            if (El* found = Rule(c)) return found;
        }
        return nullptr;
    }

    static El* Render(SeparatorMenu* self, Ctx* cx) {
        PopupMenu* menu = PopupMenu::New(cx, StrL("separator-menu"))
                              ->Menu(StrL("Alpha"))
                              ->Separator()
                              ->Menu(StrL("Beta"));
        if (self->scrollable) menu->MaxH(120)->Scrollable(true);
        El* root = menu->IntoEl();
        El* rule = Rule(root);
        utassert(rule && rule->style.borderB == 1 && rule->style.radius == 0);
        if (rule) rule->BoundsOut(self->rule);
        return Div(cx->a)->SizeFull()->Child(root);
    }
};

static void MenuSeparatorIsOneLineAtAnyRadius() {
    for (float radius : {0.f, 4.f, 6.f}) {
        for (float scale : {1.f, 2.f}) {
            for (bool scrollable : {false, true}) {
                App* app = TestAppNew();
                component::Init(app);
                ThemeUpdate(app, [&](Theme* t) { t->radius = radius; });
                auto root = EntityNew<SeparatorMenu>(app);
                Bounds rule = {};
                root.Get(app)->scrollable = scrollable;
                root.Get(app)->rule = &rule;
                Window* win = TestWindowOpen(app, root, 320, 240, scale);
                TestDraw(win);
                utassertnear(rule.h, 2.f);
                TestAppFree(app);
            }
        }
    }
}

struct HomeEndMenu {
    Entity<PopupMenuState> menu = {};

    static El* Render(HomeEndMenu* self, Ctx* cx) {
        PopupMenu* menu = PopupMenu::New(cx, StrL("home-end"), self->menu)
                              ->Label(StrL("Recent"))
                              ->Menu(StrL("Off"))
                              ->Disabled(true)
                              ->Menu(StrL("Open"))
                              ->Separator()
                              ->Menu(StrL("Save"))
                              ->Menu(StrL("Close"))
                              ->Menu(StrL("Quit"))
                              ->Disabled(true)
                              ->Separator();
        return Div(cx->a)->SizeFull()->Child(menu->IntoEl());
    }
};

// popup_menu.rs
// home_and_end_select_the_first_and_last_items_that_can_be_chosen.
static void HomeAndEndSelectTheFirstAndLastItemsThatCanBeChosen() {
    App* app = TestAppNew();
    component::Init(app);
    auto root = EntityNew<HomeEndMenu>(app);
    root.Get(app)->menu = EntityNewState<PopupMenuState>(app);
    PopupMenuState* menu = root.Get(app)->menu.Get(app);
    menu->open = true;
    Window* win = TestWindowOpen(app, root, 320, 240);
    TestDraw(win);
    TestDraw(win);
    auto press = [&](const char* keys, const char* label) {
        TestSimulateKeystrokes(win, keys);
        utassert(menu->selected >= 0 &&
                 StrEq(menu->rows[menu->selected].label, Str(label)));
    };
    press("end", "Close");
    press("home", "Open");
    press("down end", "Close");
    TestAppFree(app);
}

struct FruitMenu {
    Entity<PopupMenuState> menu = {};
    bool opensOnCheckedItem = true;
    bool picker = false;

    static El* Render(FruitMenu* self, Ctx* cx) {
        PopupMenu* menu = PopupMenu::New(cx, StrL("fruit"), self->menu)
                              ->MenuWithCheck(StrL("Apple"), false)
                              ->MenuWithCheck(StrL("Banana"), false)
                              ->MenuWithCheck(StrL("Blackberry"), false)
                              ->Disabled(true)
                              ->MenuWithCheck(StrL("Cherry"), true)
                              ->MenuWithCheck(StrL("Blueberry"), false)
                              ->SetOpensOnCheckedItem(self->opensOnCheckedItem);
        if (self->picker) {
            menu->SetPicker();
        }
        return Div(cx->a)->SizeFull()->Child(menu->IntoEl());
    }
};

// popup_menu.rs a_picker_that_opens_on_its_checked_item_highlights_it and
// a_menu_of_commands_opens_with_nothing_highlighted.
static void APickerThatOpensOnItsCheckedItemHighlightsIt() {
    for (bool commands : {false, true}) {
        App* app = TestAppNew();
        component::Init(app);
        auto root = EntityNew<FruitMenu>(app);
        root.Get(app)->menu = EntityNewState<PopupMenuState>(app);
        root.Get(app)->picker = true;
        root.Get(app)->opensOnCheckedItem = !commands;
        PopupMenuState* menu = root.Get(app)->menu.Get(app);
        menu->open = true;
        Window* win = TestWindowOpen(app, root, 320, 240);
        TestDraw(win);
        TestDraw(win);
        utassert(menu->selected == (commands ? -1 : 3));
        if (!commands) {
            TestSimulateKeystrokes(win, "down");
            utassert(menu->selected == 4);
        }
        TestAppFree(app);
    }
}

// popup_menu.rs a_menu_the_application_shows_opens_with_nothing_highlighted.
static void AMenuTheApplicationShowsOpensWithNothingHighlighted() {
    App* app = TestAppNew();
    component::Init(app);
    auto root = EntityNew<FruitMenu>(app);
    root.Get(app)->menu = EntityNewState<PopupMenuState>(app);
    PopupMenuState* menu = root.Get(app)->menu.Get(app);
    menu->open = true;
    Window* win = TestWindowOpen(app, root, 320, 240);
    TestDraw(win);
    TestDraw(win);
    utassert(menu->selected == -1);
    TestSimulateKeystrokes(win, "down");
    utassert(menu->selected == 0);
    TestAppFree(app);
}

struct PickerRoot {
    int picked[4] = {};
    int nPicked = 0;

    static void OnPick(PickerRoot* self, Ctx*, const ClickEvent*, int64_t ix) {
        if (self->nPicked < 4) {
            self->picked[self->nPicked++] = (int)ix;
        }
    }

    static El* Render(PickerRoot*, Ctx* cx) {
        PopupMenu* menu = PopupMenu::New(cx, StrL("sizes"));
        const char* sizes[] = {"Small", "Medium", "Large"};
        for (int i = 0; i < 3; i++) {
            menu->MenuWithCheck(Str(sizes[i]), i == 1)
                ->OnClick(Listen(cx, &PickerRoot::OnPick, i));
        }
        return Div(cx->a)
            ->SizeFull()
            ->Child(DropdownMenu::New(cx, StrL("size-drop"))
                        ->Trigger(component::Button::New(cx, StrL("trigger"))
                                      ->Label(StrL("Size"))
                                      ->IntoEl()
                                      ->W(100)
                                      ->H(30))
                        ->Menu(menu)
                        ->IntoEl());
    }
};

// dropdown_menu.rs a_dropdown_opens_with_its_checked_item_highlighted.
static void ADropdownOpensWithItsCheckedItemHighlighted() {
    App* app = TestAppNew();
    component::Init(app);
    auto root = EntityNew<PickerRoot>(app);
    Window* win = TestWindowOpen(app, root, 320, 240);
    const char* keys[] = {"enter", "down enter"};
    for (int i = 0; i < 2; i++) {
        TestDraw(win);
        TestSimulateClick(win, {10, 10});
        TestSimulateKeystrokes(win, keys[i]);
    }
    PickerRoot* self = root.Get(app);
    utassert(self->nPicked == 2);
    utassert(self->picked[0] == 1);
    utassert(self->picked[1] == 2);
    TestAppFree(app);
}

// popup_menu.rs typing_highlights_the_item_that_starts_with_the_letters.
static void TypingHighlightsTheItemThatStartsWithTheLetters() {
    App* app = TestAppNew();
    component::Init(app);
    auto root = EntityNew<FruitMenu>(app);
    root.Get(app)->menu = EntityNewState<PopupMenuState>(app);
    PopupMenuState* menu = root.Get(app)->menu.Get(app);
    menu->open = true;
    Window* win = TestWindowOpen(app, root, 320, 240);
    TestDraw(win);
    TestDraw(win);
    auto type = [&](const char* keys, const char* label) {
        TestSimulateKeystrokes(win, keys);
        utassert(menu->selected >= 0 &&
                 StrEq(menu->rows[menu->selected].label, Str(label)));
        TestDraw(win);
    };

    // The menu skips the disabled Blackberry. The same letter again moves to
    // the next item that starts with it. After the last item, the search
    // continues from the first item.
    type("b", "Banana");
    type("b", "Blueberry");
    type("b", "Banana");

    // After a pause, the letters start a new prefix.
    TestAdvanceClock(app, kTypeSelectTimeoutMs);
    type("b l", "Blueberry");
    TestAdvanceClock(app, kTypeSelectTimeoutMs);
    type("a", "Apple");
    TestAdvanceClock(app, kTypeSelectTimeoutMs);
    type("shift-c", "Cherry");
    TestAdvanceClock(app, kTypeSelectTimeoutMs);
    type("a", "Apple");

    // A key pressed with a modifier is a shortcut, even when it types a
    // letter, as Option does on macOS.
    TestAdvanceClock(app, kTypeSelectTimeoutMs);
    WindowKeyDown(win, 'B', false, false, true, false, false);
    WindowChar(win, 'b', false, true);
    utassert(menu->selected == 0);
    TestAppFree(app);
}

struct CustomBananaMenu {
    Entity<PopupMenuState> menu = {};

    static El* Render(CustomBananaMenu* self, Ctx* cx) {
        auto custom = [&]() {
            return Div(cx->a)->Child(TextEl(cx->a, StrL("Banana")));
        };
        PopupMenu* menu = PopupMenu::New(cx, StrL("custom-banana"), self->menu)
                              ->Label(StrL("Berries"))
                              ->Element(custom())
                              ->Element(custom())
                              ->ItemAccessibilityLabel(StrL("Banana"))
                              ->Disabled(true)
                              ->Element(custom())
                              ->ItemAccessibilityLabel(StrL("Banana"));
        return Div(cx->a)->SizeFull()->Child(menu->IntoEl());
    }
};

// popup_menu.rs typing_highlights_a_custom_item_by_its_accessibility_label.
static void TypingHighlightsACustomItemByItsAccessibilityLabel() {
    App* app = TestAppNew();
    component::Init(app);
    auto root = EntityNew<CustomBananaMenu>(app);
    root.Get(app)->menu = EntityNewState<PopupMenuState>(app);
    PopupMenuState* menu = root.Get(app)->menu.Get(app);
    menu->open = true;
    Window* win = TestWindowOpen(app, root, 320, 240);
    TestDraw(win);
    TestDraw(win);

    // Only the last item is both enabled and named.
    TestSimulateKeystrokes(win, "b");
    utassert(menu->selected == 3);
    TestAppFree(app);
}

struct CityMenu {
    Entity<PopupMenuState> menu = {};
    int activated[2] = {};

    static void OnPick(CityMenu* self, Ctx*, const ClickEvent*, int64_t ix) {
        self->activated[ix]++;
    }

    static El* Render(CityMenu* self, Ctx* cx) {
        PopupMenu* menu = PopupMenu::New(cx, StrL("cities"), self->menu)
                              ->Menu(StrL("Newark"))
                              ->OnClick(Listen(cx, &OnPick, 0))
                              ->Menu(StrL("New York"))
                              ->OnClick(Listen(cx, &OnPick, 1));
        return Div(cx->a)->SizeFull()->Child(menu->IntoEl());
    }
};

// popup_menu.rs
// space_activates_the_highlighted_item_unless_letters_come_before_it.
static void SpaceActivatesTheHighlightedItemUnlessLettersComeBeforeIt() {
    App* app = TestAppNew();
    component::Init(app);
    auto root = EntityNew<CityMenu>(app);
    CityMenu* self = root.Get(app);
    self->menu = EntityNewState<PopupMenuState>(app);
    PopupMenuState* menu = self->menu.Get(app);
    menu->open = true;
    Window* win = TestWindowOpen(app, root, 320, 240);
    TestDraw(win);
    TestDraw(win);

    // With nothing highlighted a space does nothing.
    TestSimulateKeystrokes(win, "space");
    utassert(menu->open && !self->activated[0] && !self->activated[1]);

    TestSimulateKeystrokes(win, "n e w space y");
    utassert(menu->selected == 1);
    utassert(menu->open && !self->activated[0] && !self->activated[1]);

    TestAdvanceClock(app, kTypeSelectTimeoutMs);
    TestSimulateKeystrokes(win, "space");
    utassert(!menu->open && !self->activated[0] && self->activated[1] == 1);
    TestAppFree(app);
}

// menu.rs a_checked_menu_item_reports_its_check. The check mark is drawn
// beside the row; the node has to say it is toggled or a screen reader
// cannot tell which option is chosen. An option left unchecked says so,
// and a plain command has no check state.
static void ACheckedMenuItemReportsItsCheck() {
    App* app = TestAppNew();
    Arena* a = ArenaNew();
    Window* win = new Window();
    win->app = app;
    Ctx cx = {app, win, a, {}};
    El* menu = PopupMenu::New(&cx, StrL("place"))
                   ->MenuWithCheck(StrL("Left"), true)
                   ->MenuWithCheck(StrL("Right"), false)
                   ->Separator()
                   ->Menu(StrL("Reset"))
                   ->IntoEl();
    El* left = MenuItemNamed(menu, "Left");
    El* right = MenuItemNamed(menu, "Right");
    El* reset = MenuItemNamed(menu, "Reset");
    utassert(left && left->accessibility.toggled == AccessibilityToggled::True);
    utassert(right && right->accessibility
                              .toggled == AccessibilityToggled::False);
    utassert(reset && reset->accessibility
                              .toggled == AccessibilityToggled::Unset);
    // checked(false) on a plain item is not an option. checked(true) still
    // reports on, which is how an application menu marks one action.
    El* commands = PopupMenu::New(&cx, StrL("commands"))
                       ->Menu(StrL("Go"))
                       ->Checked(false)
                       ->Menu(StrL("Stop"))
                       ->Checked(true)
                       ->IntoEl();
    El* go = MenuItemNamed(commands, "Go");
    El* stop = MenuItemNamed(commands, "Stop");
    utassert(go && go->accessibility.toggled == AccessibilityToggled::Unset);
    utassert(stop && stop->accessibility.toggled == AccessibilityToggled::True);
    delete win;
    ArenaDelete(a);
    TestAppFree(app);
}

// menu.rs a_submenu_with_room_opens_on_the_right,
// a_submenu_by_the_window_s_edge_opens_on_the_left and
// submenus_with_different_widths_choose_the_side_that_fits.
struct SubmenuSideMenu {
    float parentW = 128;
    float subW = 128;
    bool twoRows = false;
    Entity<PopupMenuState> menu;
    Entity<PopupMenuState> submenu;

    static El* Render(SubmenuSideMenu* self, Ctx* cx) {
        PopupMenu* sub = PopupMenu::New(cx, StrL("submenu"))
                             ->MinW(self->subW)
                             ->Menu(StrL("Save copy"));
        PopupMenu* menu = PopupMenu::New(cx, StrL("parent-menu"))
                              ->MinW(self->parentW);
        if (self->twoRows) menu->Menu(StrL("About"));
        menu->Submenu(StrL("More"), sub);
        self->menu = menu->state;
        self->submenu = sub->state;
        El* tab = Div(cx->a)->Id(StrL("window-menu"))->SizeFull();
        return Div(cx->a)->SizeFull()->Child(ContextMenu::New(cx, StrL("wrap"))
                                                 ->Child(tab)
                                                 ->Menu(menu)
                                                 ->IntoEl());
    }
};

static void OpenSubmenuAt(float x, float parentW, float subW, Bounds* item,
                          Bounds* submenu) {
    App* app = TestAppNew();
    Entity<SubmenuSideMenu> view = EntityNew<SubmenuSideMenu>(app);
    SubmenuSideMenu* self = view.Get(app);
    self->parentW = parentW;
    self->subW = subW;
    Window* win = TestWindowOpen(app, view, 800, 480);
    TestSimulateMouseDown(win, {x, 40}, MouseButton::Right);
    TestDraw(win);
    self = view.Get(app);
    PopupMenuState* opened = self->menu.Get(app);
    utassert(opened && opened->open && opened->bounds.w > 0);
    // Hover selects the row, which is what opens its submenu. Left and
    // Right would follow the side, so they cannot open both cases.
    TestSimulateMouseMove(win, {opened->bounds.x + opened->bounds.w * 0.5f,
                                opened->bounds.y + 14});
    TestDraw(win);
    self = view.Get(app);
    PopupMenuState* menu = self->menu.Get(app);
    PopupMenuState* sub = self->submenu.Get(app);
    utassert(menu && sub && menu->open && menu->openSubmenu == 0);
    if (item && menu) {
        *item = menu->bounds;
    }
    if (submenu && sub) {
        *submenu = sub->bounds;
    }
    TestAppFree(app);
}

static void ASubmenuWithRoomOpensOnTheRight() {
    Bounds item = {};
    Bounds sub = {};
    OpenSubmenuAt(400, 128, 128, &item, &sub);
    utassert(item.x + 500 > 800);
    utassert(item.Right() + sub.w < 800);
    utassert(sub.x + sub.w * 0.5f > item.Right());
}

static void ASubmenuByTheWindowEdgeOpensOnTheLeft() {
    Bounds item = {};
    Bounds sub = {};
    OpenSubmenuAt(790, 128, 128, &item, &sub);
    utassert(sub.x + sub.w * 0.5f < item.x);
}

static void SubmenusWithDifferentWidthsChooseTheSideThatFits() {
    Bounds item = {};
    Bounds sub = {};
    OpenSubmenuAt(420, 128, 320, &item, &sub);
    utassert(sub.Right() <= item.x);
    OpenSubmenuAt(330, 300, 128, &item, &sub);
    utassert(sub.x + sub.w * 0.5f > item.Right());
}

static void SubmenuRoomFixture(float width, Side side) {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<SubmenuSideMenu>(app);
    auto* host = view.Get(app);
    host->parentW = 230;
    host->twoRows = true;
    Window* win = TestWindowOpen(app, view, width, 300);
    RightClickAt(win, {150, 20});
    auto* menu = host->menu.Get(app);
    utassertnear(menu->bounds.Right(), 380.f);
    TestSimulateMouseMove(win, {250, menu->bounds.y + 42.f});
    auto* sub = host->submenu.Get(app);
    utassert(menu->openSubmenu == 1 && sub->open);
    utassert(sub->side == side && sub->bounds.w < 160.f);
    if (SideIsLeft(side)) {
        utassertnear(sub->bounds.Right(), menu->bounds.x - 4.f);
        TestFocus(win, menu->focus);
        TestDispatchAction(win, action::SelectLeft());
        utassert(FocusHandleIsFocused(win, sub->focus));
        TestDispatchAction(win, action::SelectRight());
        utassert(FocusHandleIsFocused(win, menu->focus));
    } else {
        utassertnear(sub->bounds.x, menu->bounds.Right() + 4.f);
    }
    TestAppFree(app);
}

// popup_menu.rs a_submenu_opens_on_the_side_with_room_for_it.
static void ASubmenuOpensOnTheSideWithRoomForIt() {
    SubmenuRoomFixture(540, Side::Right);
}

// popup_menu.rs a_submenu_without_room_on_the_right_opens_on_the_left.
static void ASubmenuWithoutRoomOnTheRightOpensOnTheLeft() {
    SubmenuRoomFixture(430, Side::Left);
}

// popup_menu.rs test_submenu_placement.
static void TestSubmenuPlacement() {
    Bounds item = {104, 50, 182, 26};
    Bounds target = PositionerOutset(item, PopupMenuSubmenuOutsets(16));
    utassertnear(target.x, 96.f);
    utassertnear(target.y, 46.f);
    utassertnear(target.Right(), 294.f);
    utassertnear(target.Bottom(), 80.f);
    Bounds parent = {100, 20, 190, 260};
    utassert(PopupMenuSideOf({294, 46, 128, 134}, parent) == Side::Right);
    utassert(PopupMenuSideOf({-32, 46, 128, 134}, parent) == Side::Left);
}

// menu_item.rs danger_item_sets_danger_flag.
static void DangerItemSetsDangerFlag() {
    Arena* arena = ArenaNew();
    PopupMenu menu;
    menu.a = arena;
    menu.Danger()
        ->Menu(StrL("Open"))
        ->Menu(StrL("Delete"))
        ->Danger()
        ->Link(StrL("Danger docs"), StrL("https://example.com"))
        ->Danger()
        ->Separator()
        ->Danger()
        ->Element(Div(arena))
        ->Danger();
    utassert(!menu.items[0].danger);
    utassert(menu.items[1].danger);
    utassert(menu.items[2].isLink && menu.items[2].danger);
    utassert(menu.items[3].kind == MenuItemKind::Separator && !menu.items[3]
                                                                   .danger);
    utassert(!menu.items[4].danger);
    ArenaDelete(arena);
}

struct DangerPopupMenu {
    Entity<PopupMenuState> menu;
    El* popup = nullptr;
    int activations = 0;

    static void Activate(DangerPopupMenu* self, Ctx*, const ClickEvent*) {
        self->activations++;
    }

    static El* Render(DangerPopupMenu* self, Ctx* cx) {
        PopupMenu* menu = PopupMenu::New(cx, StrL("danger-menu"));
        self->menu = menu->state;
        auto icon = [&] {
            return Icon::New(cx, IconName::Delete)->Color(Rgb(10, 20, 30));
        };
        self->popup = menu->Menu(StrL("Open"), icon())
                          ->Menu(StrL("Delete"), icon())
                          ->Danger()
                          ->OnClick(Listen(cx, &DangerPopupMenu::Activate))
                          ->Menu(StrL("Delete Permanently"), icon())
                          ->Danger()
                          ->Disabled(true)
                          ->OnClick(Listen(cx, &DangerPopupMenu::Activate))
                          ->IntoEl();
        return Div(cx->a)->SizeFull()->FlexCol()->ItemsStart()->Child(
            self->popup);
    }
};

// popup_menu.rs danger_items_use_theme_danger_color_only_when_actionable.
static void DangerItemsUseThemeDangerColorOnlyWhenActionable() {
    App* app = TestAppNew();
    Entity<DangerPopupMenu> view = EntityNew<DangerPopupMenu>(app);
    Window* win = TestWindowOpen(app, view, 400, 240);
    const Theme& th = ThemeNow(app);
    DangerPopupMenu* self = view.Get(app);
    PopupMenuState* menu = self->menu.Get(app);
    El* normal = self->popup->first->first;
    El* danger = normal->next;
    El* disabled = danger->next;
    utassert(RgbaEq(normal->first->last->style.color, th.foreground));
    utassert(RgbaEq(normal->first->first->style.color, Rgb(10, 20, 30)));
    utassert(RgbaEq(danger->first->last->style.color, th.danger));
    utassert(RgbaEq(danger->first->first->style.color, th.danger));
    utassert(RgbaEq(disabled->first->last->style.color, th.mutedFg));
    utassert(RgbaEq(disabled->first->first->style.color, th.mutedFg));
    utassert(!danger->style.hasBg && !disabled->style.hasBg);
    utassert(StrEq(danger->accessibility.label, StrL("Delete")));
    utassert(StrEq(disabled->accessibility.label, StrL("Delete Permanently")));
    utassert(disabled->accessibility.disabled);

    const Point dangerCenter = {danger->x + 8, danger->y + 8};
    const Point disabledCenter = {disabled->x + 8, disabled->y + 8};
    TestSimulateMouseMove(win, dangerCenter);
    TestDraw(win);
    danger = self->popup->first->first->next;
    const Rgba highlight = RgbaOpacity(th.danger, 0.12f);
    utassert(danger->style.hasBg && RgbaEq(danger->style.bg.color, highlight));

    TestSimulateMouseMove(win, disabledCenter);
    TestDraw(win);
    disabled = self->popup->first->first->next->next;
    utassert(!disabled->style.hasBg);
    TestSimulateClick(win, disabledCenter);
    utassert(self->activations == 0);

    TestSimulateMouseMove(win, {350, 200});
    menu->open = true;
    FocusHandleFocus(win, menu->focus);
    TestDraw(win);
    TestSimulateKeystrokes(win, "down down");
    TestDraw(win);
    danger = self->popup->first->first->next;
    utassert(menu->selected == 1);
    utassert(danger->style.hasBg && RgbaEq(danger->style.bg.color, highlight));
    TestSimulateKeystrokes(win, "enter");
    utassert(self->activations == 1);
    TestAppFree(app);
}

// popup_menu.rs max_w: 31.25rem unless set by the caller.
struct LongLabelMenu {
    Str label = {};
    float maxW = 0;
    Entity<PopupMenuState> menu;

    static El* Render(LongLabelMenu* self, Ctx* cx) {
        PopupMenu* menu = PopupMenu::New(cx, StrL("long-menu"))
                              ->Menu(self->label);
        if (self->maxW > 0) {
            menu->MaxW(self->maxW);
        }
        self->menu = menu->state;
        El* tab = Div(cx->a)->Id(StrL("window-menu"))->SizeFull();
        return Div(cx->a)->SizeFull()->Child(ContextMenu::New(cx, StrL("wrap"))
                                                 ->Child(tab)
                                                 ->Menu(menu)
                                                 ->IntoEl());
    }
};

static Bounds OpenLongLabelMenu(Str label, float maxW) {
    App* app = TestAppNew();
    Entity<LongLabelMenu> view = EntityNew<LongLabelMenu>(app);
    LongLabelMenu* self = view.Get(app);
    self->label = label;
    self->maxW = maxW;
    Window* win = TestWindowOpen(app, view, 1200, 480);
    TestSimulateMouseDown(win, {10, 40}, MouseButton::Right);
    TestDraw(win);
    TestDraw(win);
    PopupMenuState* opened = view.Get(app)->menu.Get(app);
    utassert(opened && opened->open && opened->bounds.w > 0);
    Bounds b = opened->bounds;
    TestAppFree(app);
    return b;
}

static void ALongLabelTruncatesAtTheMaxWidth() {
    Str longLabel = StrL(
        "Footprint Footprint Footprint Footprint Footprint Footprint "
        "Footprint Footprint Footprint Footprint Footprint Footprint");
    Bounds one = OpenLongLabelMenu(StrL("Footprint"), 0);
    Bounds capped = OpenLongLabelMenu(longLabel, 0);
    utassert(capped.w <= 500.5f);
    utassert(capped.h < one.h + 1);
    Bounds wide = OpenLongLabelMenu(longLabel, 1000);
    utassert(wide.w > 500.5f);
    utassert(wide.h < one.h + 1);
}

static constexpr Str kLongMenuItemLabel =
    StrL("A very long menu item label that should truncate with an ellipsis");
static constexpr Str kLongMenuLinkLabel =
    StrL("A very long external link label that should also truncate cleanly");

struct BoundedLabelMenu {
    El* popup = nullptr;

    static El* Render(BoundedLabelMenu* self, Ctx* cx) {
        self->popup =
            PopupMenu::New(cx, StrL("long-menu"))
                ->MaxW(160)
                ->Menu(kLongMenuItemLabel)
                ->Icon(IconName::Delete)
                ->Kbd(StrL("ctrl-shift-k"))
                ->Link(kLongMenuLinkLabel, StrL("https://example.com"))
                ->Element(
                    Div(cx->a)
                        ->Id(StrL("long-element"))
                        ->MinW(0)
                        ->Truncate()
                        ->Child(TextEl(
                            cx->a, StrL("A very long title drawn by an "
                                        "element that should truncate too"))))
                ->IntoEl();
        return Div(cx->a)->SizeFull()->FlexCol()->ItemsStart()->Child(
            self->popup);
    }
};

static El* FindMenuEl(El* e, const char* id) {
    if (!e) return nullptr;
    if (e->id.s && StrEq(e->id, Str(id))) return e;
    for (El* c = e->first; c; c = c->next) {
        if (El* hit = FindMenuEl(c, id)) return hit;
    }
    return nullptr;
}

// popup_menu.rs long_menu_item_labels_stay_within_max_width.
static void LongMenuItemLabelsStayWithinMaxWidth() {
    App* app = TestAppNew();
    Entity<BoundedLabelMenu> view = EntityNew<BoundedLabelMenu>(app);
    TestWindowOpen(app, view, 400, 240);
    El* popup = view.Get(app)->popup;
    utassert(popup->w > 0 && popup->w <= 162);
    utassert(popup->h > 0 && popup->h < 106);
    El* element = FindMenuEl(popup, "long-element");
    utassert(element && element->x + element->w < popup->x + popup->w);

    El* rows = popup->first;
    El* item = rows->first;
    El* link = item->next;
    utassert(StrEq(item->accessibility.label, kLongMenuItemLabel));
    utassert(StrEq(link->accessibility.label, kLongMenuLinkLabel));

    El* leadingIcon = item->first->first;
    El* itemLabel = leadingIcon->next;
    El* shortcut = item->first->next;
    El* linkLabel = link->first->last;
    El* linkIcon = link->first->next;
    utassert(leadingIcon->icon == IconName::Delete && leadingIcon->w > 0);
    utassert(itemLabel->style.truncate && !itemLabel->style.wrap);
    utassert(linkLabel->style.truncate && !linkLabel->style.wrap);
    utassert(itemLabel->w > 0 && itemLabel->x + itemLabel->w <= shortcut->x);
    utassert(shortcut->w > 0 && shortcut->x + shortcut->w <= item->x + item->w);
    utassert(linkLabel->w > 0 && linkLabel->x + linkLabel->w <= linkIcon->x);
    utassert(linkIcon->icon == IconName::ExternalLink && linkIcon->w > 0);
    utassert(linkIcon->x + linkIcon->w <= link->x + link->w);
    TestAppFree(app);
}

struct BoundedSubmenu {
    El* popup = nullptr;

    static El* Render(BoundedSubmenu* self, Ctx* cx) {
        PopupMenu* child = PopupMenu::New(cx, StrL("child"))
                               ->Menu(StrL("Copy Path"));
        self->popup = PopupMenu::New(cx, StrL("menu"))
                          ->MaxW(160)
                          ->Submenu(kLongMenuItemLabel, child)
                          ->IntoEl();
        return Div(cx->a)->SizeFull()->FlexCol()->ItemsStart()->Child(
            self->popup);
    }
};

// popup_menu.rs long_submenu_labels_stay_within_max_width.
static void LongSubmenuLabelsStayWithinMaxWidth() {
    for (LayoutDirection direction :
         {LayoutDirection::Ltr, LayoutDirection::Rtl}) {
        App* app = TestAppNew();
        LayoutDirectionSetGlobal(app, direction);
        auto view = EntityNew<BoundedSubmenu>(app);
        TestWindowOpen(app, view, 400, 240);
        El* popup = view.Get(app)->popup;
        El* row = popup->first->first;
        El* label = row->first->last;
        El* arrow = row->last;
        bool rtl = direction == LayoutDirection::Rtl;
        utassert(popup->w > 0 && popup->w <= 162);
        utassert(popup->h > 0 && popup->h < 48);
        utassert(StrEq(row->accessibility.label, kLongMenuItemLabel));
        utassert(label->style.truncate && !label->style.wrap && label->w > 0);
        utassert(arrow->w > 0 && arrow->x >= row->x &&
                 arrow->x + arrow->w <= row->x + row->w);
        utassert(arrow->icon ==
                 (rtl ? IconName::ChevronLeft : IconName::ChevronRight));
        utassert(rtl ? arrow->x + arrow->w <= label->x
                     : label->x + label->w <= arrow->x);
        TestAppFree(app);
    }
}

// menu.rs a_scrollable_menu_opens_on_its_checked_item.
struct ScrollableOptionsMenu {
    int checked = -1;
    int count = 48;
    float maxH = 160;
    Entity<PopupMenuState> menu = {};

    static El* Render(ScrollableOptionsMenu* self, Ctx* cx) {
        PopupMenu* menu = PopupMenu::New(cx, StrL("options"))->Scrollable(true);
        if (self->maxH > 0) menu->MaxH(self->maxH);
        self->menu = menu->state;
        for (int ix = 0; ix < self->count; ix++) {
            menu->MenuWithCheck(fmt("Option %d", ix), ix == self->checked);
        }
        return Div(cx->a)->SizeFull()->Pad(16)->Child(menu->IntoEl());
    }
};

// dropdown_button.rs a_long_dropdown_menu_stays_on_screen_and_scrolls.
// Item-by-item menus (every dropdown) never called Scrollable, so more than
// twenty items still have to cap and scroll, and Down walks the last row
// into view.
struct LongItemMenu {
    int count = 24;
    Entity<PopupMenuState> menu = {};

    static El* Render(LongItemMenu* self, Ctx* cx) {
        PopupMenu* menu = PopupMenu::New(cx, StrL("long-items"));
        self->menu = menu->state;
        for (int ix = 0; ix < self->count; ix++) {
            menu->Menu(fmt("Item %d", ix));
        }
        return Div(cx->a)->SizeFull()->Child(menu->IntoEl());
    }
};

static bool MenuItemVisible(PopupMenuState* s, int ix);

static void ALongMenuBuiltItemByItemScrolls() {
    for (float height : {240.f, 1000.f}) {
        App* app = TestAppNew();
        auto root = EntityNew<LongItemMenu>(app);
        Window* win = TestWindowOpen(app, root, 640, height);
        TestDraw(win);
        PopupMenuState* menu = root.Get(app)->menu.Get(app);
        utassert(menu);
        if (menu) {
            utassertnear(menu->scrollBounds.h, std::min(height * 0.5f, 450.f));
        }
        TestAppFree(app);
    }

    App* app = TestAppNew();
    auto root = EntityNew<LongItemMenu>(app);
    root.Get(app)->count = 20;
    Window* win = TestWindowOpen(app, root, 640, 1000);
    TestDraw(win);
    PopupMenuState* shortMenu = root.Get(app)->menu.Get(app);
    // It does not count as scrollable, so it passes the half-height cap.
    utassert(shortMenu && shortMenu->scrollBounds.h > 500);
    utassert(shortMenu && MenuItemVisible(shortMenu, 19));
    TestAppFree(app);

    app = TestAppNew();
    root = EntityNew<LongItemMenu>(app);
    win = TestWindowOpen(app, root, 640, 1000);
    TestDraw(win);
    PopupMenuState* menu = root.Get(app)->menu.Get(app);
    utassert(menu && len(menu->itemBounds) >= 24);
    if (menu) {
        menu->open = true;
        TestFocus(win, menu->focus);
        char downs[24 * 5];
        int n = 0;
        for (int i = 0; i < 24; i++) {
            if (i) {
                downs[n++] = ' ';
            }
            downs[n++] = 'd';
            downs[n++] = 'o';
            downs[n++] = 'w';
            downs[n++] = 'n';
        }
        downs[n] = 0;
        TestSimulateKeystrokes(win, downs);
        TestDraw(win);
        utassert(menu->selected == 23);
        utassert(MenuItemVisible(menu, 23));
        utassert(!MenuItemVisible(menu, 0));
    }
    TestAppFree(app);
}

static void AScrollableMenuFitsHalfTheWindowByDefault() {
    for (float height : {240.f, 1000.f}) {
        App* app = TestAppNew();
        auto root = EntityNew<ScrollableOptionsMenu>(app);
        auto* host = root.Get(app);
        host->maxH = 0;
        Window* win = TestWindowOpen(app, root, 640, height);
        TestDraw(win);
        auto* menu = host->menu.Get(app);
        utassert(menu);
        if (menu) {
            utassertnear(menu->scrollBounds.h, std::min(height * 0.5f, 450.f));
            host->maxH = 160;
            TestDraw(win);
            utassertnear(menu->scrollBounds.h, 160.f);
        }
        TestAppFree(app);
    }
}

static float MenuItemTop(PopupMenuState* s, int ix) {
    return s->itemBounds.els[ix].y - s->scrollBounds.y;
}

static bool MenuItemVisible(PopupMenuState* s, int ix) {
    Bounds b = s->itemBounds.els[ix];
    Bounds v = s->scrollBounds;
    return b.y + b.h > v.y + 0.5f && b.y < v.y + v.h - 0.5f;
}

static void AScrollableMenuOpensOnItsCheckedItem() {
    App* app = TestAppNew();
    Entity<ScrollableOptionsMenu> root = EntityNew<ScrollableOptionsMenu>(app);
    Window* win = TestWindowOpen(app, root);
    TestDraw(win);
    TestDraw(win);
    PopupMenuState* plain = root.Get(app)->menu.Get(app);
    utassert(plain && len(plain->itemBounds) >= 1);
    float firstTop = 0;
    if (plain) {
        utassert(MenuItemVisible(plain, 0));
        firstTop = MenuItemTop(plain, 0);
        TestDraw(win);
        utassert(MenuItemVisible(plain, 0));
        utassert(fabsf(MenuItemTop(plain, 0) - firstTop) < 0.5f);
    }
    TestAppFree(app);

    app = TestAppNew();
    root = EntityNew<ScrollableOptionsMenu>(app);
    root.Get(app)->checked = 30;
    win = TestWindowOpen(app, root);
    // The items are measured on the menu's first frame, and it scrolls on
    // the next one.
    TestDraw(win);
    PopupMenuState* checked = root.Get(app)->menu.Get(app);
    utassert(checked && len(checked->itemBounds) > 30);
    if (checked) {
        utassert(MenuItemVisible(checked, 30));
        utassert(!MenuItemVisible(checked, 0));
        utassert(fabsf(MenuItemTop(checked, 30) - firstTop) < 1.f);

        Point at = {checked->scrollBounds.x + checked->scrollBounds.w * 0.5f,
                    checked->scrollBounds.y + checked->scrollBounds.h * 0.5f};
        TestSimulateScrollWheel(win, at, Point{0, 60});
        TestDraw(win);
        utassert(fabsf(MenuItemTop(checked, 30) - (firstTop + 60.f)) < 1.f);
        TestDraw(win);
        utassert(fabsf(MenuItemTop(checked, 30) - (firstTop + 60.f)) < 1.f);
    }
    TestAppFree(app);
}

static Point Middle(Bounds b) {
    return {b.CenterX(), b.CenterY()};
}

static const AccessibilityNode* MenuItemNode(Window* win, Str label) {
    for (const AccessibilityNode& node : win->accessibility) {
        if (node.info.role == AccessibilityRole::MenuItem &&
            StrEq(node.info.label, label)) {
            return &node;
        }
    }
    return nullptr;
}

static PopupMenu* FortyEightCommands(Ctx* cx, Str id, int checked) {
    PopupMenu* menu = PopupMenu::New(cx, id)->Scrollable(true)->MaxH(160);
    for (int ix = 0; ix < 48; ix++) {
        menu->MenuWithCheck(StrDup(cx->a, fmt("Command %d", ix)),
                            ix == checked);
    }
    return menu;
}

// kit menu.rs CheckedCommands and CheckedSubmenuCommands: 48 commands behind
// a context menu, or behind its first row, that shows about five at a time,
// with one a toggle that is on.
struct CheckedCommands {
    bool inSubmenu = false;
    Entity<PopupMenuState> commands = {};

    static El* Render(CheckedCommands* self, Ctx* cx) {
        PopupMenu* commands = FortyEightCommands(cx, StrL("commands"), 46);
        self->commands = commands->state;
        PopupMenu* menu = commands;
        if (self->inSubmenu) {
            menu = PopupMenu::New(cx, StrL("outer"))
                       ->Submenu(StrL("More"), commands);
        }
        return ContextMenu::New(cx, StrL("commands-trigger"))
            ->Child(Div(cx->a)->SizeFull())
            ->Menu(menu)
            ->IntoEl();
    }
};

static void OpensOnItsFirstItem(Window* win, PopupMenuState* menu) {
    // A picker scrolls to its checked item by now.
    TestDraw(win);
    TestDraw(win);
    TestDraw(win);
    utassert(menu && menu->open && len(menu->itemBounds) == 48);
    if (menu && len(menu->itemBounds) == 48) {
        utassert(MenuItemVisible(menu, 0));
        utassert(!MenuItemVisible(menu, 46));
        utassert(menu->scrollY == 0);
    }
}

// kit menu.rs a_scrollable_context_menu_opens_on_its_first_item. A context
// menu holds commands, and its checks show toggles rather than a current
// value, so it opens on its first command however far down a checked one is.
static void AScrollableContextMenuOpensOnItsFirstItem() {
    App* app = TestAppNew();
    auto root = EntityNew<CheckedCommands>(app);
    Window* win = TestWindowOpen(app, root, 640, 480);
    RightClickAt(win, {100, 100});
    PopupMenuState* menu = root.Get(app)->commands.Get(app);
    OpensOnItsFirstItem(win, menu);
    // Not in Rust, whose menu is built again for each show: the state is
    // kept here, and a menu left scrolled still opens at its top.
    menu->scrollY = 400;
    TestSimulateKeystrokes(win, "escape");
    utassert(!menu->open);
    RightClickAt(win, {100, 100});
    OpensOnItsFirstItem(win, menu);
    TestAppFree(app);
}

// kit menu.rs a_scrollable_context_submenu_opens_on_its_first_item.
static void AScrollableContextSubmenuOpensOnItsFirstItem() {
    App* app = TestAppNew();
    component::Init(app);
    auto root = EntityNew<CheckedCommands>(app);
    root.Get(app)->inSubmenu = true;
    Window* win = TestWindowOpen(app, root, 640, 480);
    RightClickAt(win, {100, 100});
    const AccessibilityNode* more = MenuItemNode(win, StrL("More"));
    utassert(more);
    if (more) {
        TestSimulateMouseMove(win, Middle(more->bounds));
        OpensOnItsFirstItem(win, root.Get(app)->commands.Get(app));
    }
    TestAppFree(app);
}

// kit menu.rs ShortWindowMenus: a menu of 20 items, the most that does not
// mark it scrollable, that opens as a dropdown, as a context menu and as a
// submenu, with `checked` as the current option.
struct ShortWindowMenus {
    int checked = -1;
    bool filterable = false;
    Entity<PopupMenuState> dropdown = {};
    Entity<PopupMenuState> parent = {};
    Entity<PopupMenuState> submenu = {};
    Entity<PopupMenuState> context = {};

    static constexpr int kLast = 19;

    PopupMenu* Items(Ctx* cx, Str id, Entity<PopupMenuState>* out) {
        PopupMenu* menu = PopupMenu::New(cx, id);
        for (int ix = 0; ix <= kLast; ix++) {
            menu->MenuWithCheck(StrDup(cx->a, fmt("Item %d", ix)),
                                ix == checked);
        }
        *out = menu->state;
        return menu;
    }
    static El* Trigger(Ctx* cx, Str label) {
        return component::Button::New(cx, label)->Label(label)->IntoEl();
    }

    static El* Render(ShortWindowMenus* self, Ctx* cx) {
        PopupMenu* parent = PopupMenu::New(cx, StrL("parent-menu"));
        parent->Submenu(StrL("More"),
                        self->Items(cx, StrL("sub"), &self->submenu));
        self->parent = parent->state;
        PopupMenu* dropdown =
            self->Items(cx, StrL("dropdown-menu"), &self->dropdown);
        if (self->filterable) dropdown->Filterable();
        return Div(cx->a)
            ->SizeFull()
            ->FlexCol()
            ->Pad(8)
            ->Child(DropdownMenu::New(cx, StrL("dropdown"))
                        ->Trigger(Trigger(cx, StrL("Dropdown")))
                        ->Menu(dropdown)
                        ->IntoEl())
            ->Child(DropdownMenu::New(cx, StrL("parent"))
                        ->Trigger(Trigger(cx, StrL("Parent")))
                        ->Menu(parent)
                        ->IntoEl())
            ->Child(ContextMenu::New(cx, StrL("context"))
                        ->Child(Div(cx->a)->W(80)->H(80))
                        ->Menu(self->Items(cx, StrL("context-menu"),
                                           &self->context))
                        ->IntoEl());
    }
};

static Point ButtonMiddle(Window* win, Str label) {
    for (const AccessibilityNode& node : win->accessibility) {
        if (node.info.role == AccessibilityRole::Button &&
            StrEq(node.info.label, label)) {
            return Middle(node.bounds);
        }
    }
    utassert(false);
    return {};
}

static Window* OpenShortWindow(App* app, float height, int checked,
                               ShortWindowMenus** out) {
    component::Init(app);
    auto root = EntityNew<ShortWindowMenus>(app);
    root.Get(app)->checked = checked;
    *out = root.Get(app);
    Window* win = TestWindowOpen(app, root, 750, height, 1);
    TestDraw(win);
    return win;
}

// The menu keeps `margin` from the edges of a window it would be taller than,
// and the wheel and the keyboard both bring its last item into view.
static void ScrollsToItsLastItem(Window* win, PopupMenuState* menu,
                                 float margin) {
    const int kLast = ShortWindowMenus::kLast;
    TestDraw(win);
    TestDraw(win);
    utassert(menu && menu->open && len(menu->itemBounds) == kLast + 1);
    if (!menu || len(menu->itemBounds) != kLast + 1) return;
    utassert(menu->bounds.y >= margin - 0.5f);
    utassert(menu->bounds.Bottom() <= win->paint.viewH - margin + 0.5f);
    utassert(!MenuItemVisible(menu, kLast));
    auto lastInView = [&] {
        return MenuItemVisible(menu, kLast) &&
               menu->itemBounds.els[kLast]
                       .Bottom() <= menu->scrollBounds.Bottom() + 0.5f;
    };
    TestSimulateKeystrokes(win, "end");
    TestDraw(win);
    TestDraw(win);
    utassert(lastInView());
    TestSimulateKeystrokes(win, "home");
    TestDraw(win);
    TestDraw(win);
    utassert(!MenuItemVisible(menu, kLast));
    TestSimulateScrollWheel(win, Middle(menu->scrollBounds), {0, -2000});
    TestDraw(win);
    utassert(lastInView());
}

// kit menu.rs a_menu_taller_than_the_window_scrolls, however it was opened.
static void AMenuTallerThanTheWindowScrolls() {
    // The last round is not in Rust: a filter row takes its share of the room.
    for (int how = 0; how < 4; how++) {
        App* app = TestAppNew();
        ShortWindowMenus* view = nullptr;
        Window* win = OpenShortWindow(app, 320, -1, &view);
        view->filterable = how == 3;
        if (how == 1) {
            RightClickAt(win, {40, 100});
            ScrollsToItsLastItem(win, view->context.Get(app), 8);
        } else if (how == 2) {
            TestSimulateClick(win, ButtonMiddle(win, StrL("Parent")));
            TestDraw(win);
            TestSimulateKeystrokes(win, "down right");
            ScrollsToItsLastItem(win, view->submenu.Get(app), 4);
        } else {
            TestSimulateClick(win, ButtonMiddle(win, StrL("Dropdown")));
            ScrollsToItsLastItem(win, view->dropdown.Get(app), 8);
        }
        TestAppFree(app);
    }
}

// kit menu.rs a_menu_that_fits_the_window_keeps_its_height, even past the half
// of the window a scrollable menu is capped at, and has nothing to scroll.
static void AMenuThatFitsTheWindowKeepsItsHeight() {
    float heights[2] = {};
    for (int i = 0; i < 2; i++) {
        App* app = TestAppNew();
        ShortWindowMenus* view = nullptr;
        Window* win = OpenShortWindow(app, i == 0 ? 700.f : 1400.f,
                                      ShortWindowMenus::kLast, &view);
        TestSimulateClick(win, ButtonMiddle(win, StrL("Dropdown")));
        for (int k = 0; k < 4; k++) TestDraw(win);
        PopupMenuState* menu = view->dropdown.Get(app);
        utassert(len(menu->itemBounds) == 20 && MenuItemVisible(menu, 0));
        float top = MenuItemTop(menu, 0);
        TestSimulateScrollWheel(win, Middle(menu->scrollBounds), {0, -100});
        TestDraw(win);
        utassertnear(MenuItemTop(menu, 0), top);
        heights[i] = menu->bounds.h;
        TestAppFree(app);
    }
    utassertnear(heights[0], heights[1]);
    utassert(heights[0] > 450);
}

// kit menu.rs a_menu_taller_than_the_window_opens_on_its_checked_item, as one
// marked scrollable does.
static void AMenuTallerThanTheWindowOpensOnItsCheckedItem() {
    App* app = TestAppNew();
    ShortWindowMenus* view = nullptr;
    Window* win = OpenShortWindow(app, 320, ShortWindowMenus::kLast, &view);
    TestSimulateClick(win, ButtonMiddle(win, StrL("Dropdown")));
    // Measured on the first frame, scrolled on the next one.
    TestDraw(win);
    TestDraw(win);
    utassert(MenuItemVisible(view->dropdown.Get(app), ShortWindowMenus::kLast));
    TestAppFree(app);
}

// kit menu.rs CheckedMenuBar: a menu bar whose only menu has 48 commands.
struct CheckedMenuBar {
    Entity<AppMenuBarState> bar = {};
    Entity<PopupMenuState> menu = {};

    static El* Render(CheckedMenuBar* self, Ctx* cx) {
        // The menu grows past the item count that makes a menu scroll.
        PopupMenu* menu = FortyEightCommands(cx, StrL("view"), 46)
                              ->Scrollable(false)
                              ->MaxH(0);
        self->menu = menu->state;
        return Div(cx->a)
            ->SizeFull()
            ->Child(AppMenuBar::New(cx, StrL("menu-bar"), self->bar)
                        ->Menu(StrL("View"), menu)
                        ->IntoEl());
    }
};

// kit menu.rs a_menu_bar_title_is_a_menu_item_that_says_whether_it_is_open.
struct FileMenuBar {
    Entity<AppMenuBarState> bar = {};
    Entity<PopupMenuState> menu = {};

    static El* Render(FileMenuBar* self, Ctx* cx) {
        PopupMenu* menu = PopupMenu::New(cx, StrL("file"));
        self->menu = menu->state;
        return Div(cx->a)
            ->SizeFull()
            ->Child(AppMenuBar::New(cx, StrL("menu-bar"), self->bar)
                        ->Menu(StrL("File"), menu)
                        ->IntoEl());
    }
};

// kit menu.rs a_menu_bar_menu_opens_afresh_after_moving_away.
struct FileEditMenuBar {
    Entity<AppMenuBarState> bar = {};
    Entity<PopupMenuState> file = {};
    Entity<PopupMenuState> edit = {};

    static El* Render(FileEditMenuBar* self, Ctx* cx) {
        uint32_t save = ActionOf(StrL("menu_test::Save"));
        PopupMenu* file = PopupMenu::New(cx, StrL("file"))
                              ->MenuWithAction(StrL("Save"), save);
        PopupMenu* edit = PopupMenu::New(cx, StrL("edit"))
                              ->MenuWithAction(StrL("Save"), save);
        self->file = file->state;
        self->edit = edit->state;
        return Div(cx->a)
            ->SizeFull()
            ->Child(AppMenuBar::New(cx, StrL("menu-bar"), self->bar)
                        ->Menu(StrL("File"), file)
                        ->Menu(StrL("Edit"), edit)
                        ->IntoEl());
    }
};

// kit menu.rs an_open_menu_bar_menu_survives_a_reload.
struct ReloadMenuBar {
    Str item = StrL("Save");
    Entity<AppMenuBarState> bar = {};

    static El* Render(ReloadMenuBar* self, Ctx* cx) {
        uint32_t save = ActionOf(StrL("menu_test::Save"));
        PopupMenu* menu = PopupMenu::New(cx, StrL("file"))
                              ->MenuWithAction(self->item, save);
        return Div(cx->a)
            ->SizeFull()
            ->Child(AppMenuBar::New(cx, StrL("menu-bar"), self->bar)
                        ->Menu(StrL("File"), menu)
                        ->IntoEl());
    }
};

static void AnOpenMenuBarMenuSurvivesAReload() {
    App* app = TestAppNew();
    component::Init(app);
    auto root = EntityNew<ReloadMenuBar>(app);
    root.Get(app)->bar = EntityNewState<AppMenuBarState>(app);
    Window* win = TestWindowOpen(app, root, 640, 480);
    const AccessibilityNode* file = MenuItemNode(win, StrL("File"));
    utassert(file);
    if (file) {
        TestSimulateClick(win, Middle(file->bounds));
        TestDraw(win);
        utassert(MenuItemNode(win, StrL("Save")));
        root.Get(app)->item = StrL("Save all");
        TestDraw(win);
        utassert(MenuItemNode(win, StrL("Save")));
        utassert(!MenuItemNode(win, StrL("Save all")));
        file = MenuItemNode(win, StrL("File"));
        utassert(file);
        if (file) {
            TestSimulateClick(win, Middle(file->bounds));
            TestDraw(win);
            utassert(!MenuItemNode(win, StrL("Save")));
            utassert(!MenuItemNode(win, StrL("Save all")));
            file = MenuItemNode(win, StrL("File"));
            utassert(file);
            if (file) {
                TestSimulateClick(win, Middle(file->bounds));
                TestDraw(win);
                utassert(MenuItemNode(win, StrL("Save all")));
            }
        }
    }
    TestAppFree(app);
}

static void AMenuBarMenuOpensAfreshAfterMovingAway() {
    App* app = TestAppNew();
    component::Init(app);
    auto root = EntityNew<FileEditMenuBar>(app);
    root.Get(app)->bar = EntityNewState<AppMenuBarState>(app);
    Window* win = TestWindowOpen(app, root, 640, 480);
    const AccessibilityNode* file = MenuItemNode(win, StrL("File"));
    utassert(file);
    if (file) {
        TestSimulateClick(win, Middle(file->bounds));
        TestDraw(win);
        TestSimulateKeystrokes(win, "down");
        TestDraw(win);
        const AccessibilityNode* save = MenuItemNode(win, StrL("Save"));
        utassert(save && save->info.hasSelected && save->info.selected);
        TestSimulateKeystrokes(win, "right");
        TestDraw(win);
        TestSimulateKeystrokes(win, "left");
        TestDraw(win);
        save = MenuItemNode(win, StrL("Save"));
        utassert(save && save->info.hasSelected && !save->info.selected);
    }
    TestAppFree(app);
}

// kit menu.rs a_menu_bar_disables_what_nothing_handles.
struct FocusedMenuBar {
    Entity<AppMenuBarState> bar = {};
    FocusHandle focus = {};
    bool wantFocus = false;

    static El* Render(FocusedMenuBar* self, Ctx* cx) {
        if (!self->focus.IsValid()) {
            self->focus = FocusHandleNew(cx);
        }
        if (self->wantFocus) {
            FocusHandleFocus(cx->win, self->focus);
            self->wantFocus = false;
        }
        uint32_t save = ActionOf(StrL("menu_test::Save"));
        uint32_t copy = ActionOf(StrL("menu_test::Copy"));
        uint32_t unavailable = ActionOf(StrL("menu_test::Unavailable"));
        PopupMenu* menu = PopupMenu::New(cx, StrL("file"))
                              ->MenuWithAction(StrL("Focused"), save)
                              ->MenuWithAction(StrL("Global"), copy)
                              ->MenuWithAction(StrL("Unhandled"), unavailable);
        return Div(cx->a)
            ->SizeFull()
            ->Child(AppMenuBar::New(cx, StrL("menu-bar"), self->bar)
                        ->Menu(StrL("File"), menu)
                        ->IntoEl())
            ->Child(Div(cx->a)
                        ->TrackFocus(self->focus)
                        ->OnAction(save, Listen(cx, &FocusedMenuBar::OnSave)));
    }

    static void OnSave(FocusedMenuBar*, Ctx*, const ActionEvent*) {}
};

static void AMenuBarDisablesWhatNothingHandles() {
    uint32_t copy = ActionOf(StrL("menu_test::Copy"));
    AppOnAction(copy, [](Window*, ActionEvent*) {});
    for (bool focused : {true, false}) {
        App* app = TestAppNew();
        component::Init(app);
        auto root = EntityNew<FocusedMenuBar>(app);
        root.Get(app)->bar = EntityNewState<AppMenuBarState>(app);
        root.Get(app)->wantFocus = focused;
        Window* win = TestWindowOpen(app, root, 640, 480);
        const AccessibilityNode* file = MenuItemNode(win, StrL("File"));
        utassert(file);
        if (file) {
            TestSimulateClick(win, Middle(file->bounds));
            TestDraw(win);
            const AccessibilityNode* focusedItem =
                MenuItemNode(win, StrL("Focused"));
            const AccessibilityNode* globalItem =
                MenuItemNode(win, StrL("Global"));
            const AccessibilityNode* unhandled =
                MenuItemNode(win, StrL("Unhandled"));
            utassert(focusedItem && !focusedItem->info.disabled);
            utassert(globalItem && !globalItem->info.disabled);
            utassert(unhandled && (unhandled->info.disabled != 0) == focused);
        }
        TestAppFree(app);
    }
}

// kit menu.rs a_menu_bar_item_is_the_same_after_moving_from_another_menu.
// Save is handled on the title bar, a sibling of the focused field, so the
// row is disabled whether the menu opens directly or after Right.
struct TitleBarMenuBar {
    Entity<AppMenuBarState> bar = {};
    FocusHandle focus = {};
    bool wantFocus = true;

    static El* Render(TitleBarMenuBar* self, Ctx* cx) {
        if (!self->focus.IsValid()) {
            self->focus = FocusHandleNew(cx);
        }
        if (self->wantFocus) {
            FocusHandleFocus(cx->win, self->focus);
            self->wantFocus = false;
        }
        uint32_t save = ActionOf(StrL("menu_test::Save"));
        PopupMenu* file = PopupMenu::New(cx, StrL("file"))
                              ->MenuWithAction(StrL("Title bar only"), save);
        PopupMenu* edit = PopupMenu::New(cx, StrL("edit"))
                              ->MenuWithAction(StrL("Title bar only"), save);
        return Div(cx->a)
            ->SizeFull()
            ->Child(Div(cx->a)
                        ->OnAction(save, Listen(cx, &TitleBarMenuBar::OnSave))
                        ->Child(AppMenuBar::New(cx, StrL("menu-bar"), self->bar)
                                    ->Menu(StrL("File"), file)
                                    ->Menu(StrL("Edit"), edit)
                                    ->IntoEl()))
            ->Child(Div(cx->a)->TrackFocus(self->focus));
    }

    static void OnSave(TitleBarMenuBar*, Ctx*, const ActionEvent*) {}
};

static void AMenuBarItemIsTheSameAfterMovingFromAnotherMenu() {
    App* app = TestAppNew();
    component::Init(app);
    auto root = EntityNew<TitleBarMenuBar>(app);
    root.Get(app)->bar = EntityNewState<AppMenuBarState>(app);
    Window* win = TestWindowOpen(app, root, 640, 480);
    const AccessibilityNode* file = MenuItemNode(win, StrL("File"));
    utassert(file);
    if (file) {
        TestSimulateClick(win, Middle(file->bounds));
        TestDraw(win);
        const AccessibilityNode* item =
            MenuItemNode(win, StrL("Title bar only"));
        utassert(item && item->info.disabled);
        TestSimulateKeystrokes(win, "right");
        TestDraw(win);
        item = MenuItemNode(win, StrL("Title bar only"));
        utassert(item && item->info.disabled);
    }
    TestAppFree(app);
}

// app_menu_bar.rs keyboard tests.
struct KeyboardMenuBar {
    Entity<AppMenuBarState> bar = {};
    FocusHandle focus = {};
    bool wantFocus = true;

    static El* Render(KeyboardMenuBar* self, Ctx* cx) {
        if (!self->focus.IsValid()) {
            self->focus = FocusHandleNew(cx);
        }
        if (self->wantFocus) {
            FocusHandleFocus(cx->win, self->focus);
            self->wantFocus = false;
        }
        uint32_t item = ActionOf(StrL("app_menu_bar_test::TestItem"));
        PopupMenu* file = PopupMenu::New(cx, StrL("file"))
                              ->MenuWithAction(StrL("Item"), item);
        PopupMenu* edit = PopupMenu::New(cx, StrL("edit"))
                              ->MenuWithAction(StrL("Item"), item);
        return Div(cx->a)
            ->SizeFull()
            ->Child(Div(cx->a)
                        ->Id(StrL("content"))
                        ->TrackFocus(self->focus)
                        ->W(40)
                        ->H(40))
            ->Child(AppMenuBar::New(cx, StrL("menu-bar"), self->bar)
                        ->Menu(StrL("File"), file)
                        ->Menu(StrL("Edit"), edit)
                        ->IntoEl());
    }
};

static void PressMenuKey(Window* win, int key) {
    WindowKeyDown(win, key, false, false, false, false, false);
    WindowKeyUp(win, key, false, false, false, false, false);
    TestDraw(win);
}

static void ALoneAltOrF10GivesTheBarTheKeyboard() {
    App* app = TestAppNew();
    component::Init(app);
    auto root = EntityNew<KeyboardMenuBar>(app);
    root.Get(app)->bar = EntityNewState<AppMenuBarState>(app);
    Window* win = TestWindowOpen(app, root, 640, 480);
    AppMenuBarState* bar = root.Get(app)->bar.Get(app);
    TestSetWindowActive(win, true);
    TestDraw(win);

    Modifiers alt = {};
    alt.alt = true;
    TestSimulateModifiersChange(win, alt);
    TestSimulateModifiersChange(win, {});
    TestDraw(win);
    bar = root.Get(app)->bar.Get(app);
    utassert(bar && bar->keyboard && bar->cursor == 0);

    TestSimulateKeystrokes(win, "f10");
    TestDraw(win);
    bar = root.Get(app)->bar.Get(app);
    utassert(bar && !bar->keyboard && bar->cursor < 0);

    TestSimulateKeystrokes(win, "f10");
    TestDraw(win);
    bar = root.Get(app)->bar.Get(app);
    utassert(bar && bar->keyboard && bar->cursor == 0);

    TestSimulateKeystrokes(win, "escape");
    TestDraw(win);
    bar = root.Get(app)->bar.Get(app);
    utassert(bar && !bar->keyboard && bar->cursor < 0);

    TestSimulateModifiersChange(win, alt);
    TestSimulateKeystrokes(win, "alt-x");
    TestSimulateModifiersChange(win, {});
    TestDraw(win);
    bar = root.Get(app)->bar.Get(app);
    utassert(bar && !bar->keyboard && bar->cursor < 0);

    FocusHandle appFocus = root.Get(app)->focus;
    Ctx cx = {};
    cx.app = app;
    cx.win = win;
    cx.self = root.id;
    AppMenuBarSelect(bar, &cx, 0);
    TestDraw(win);
    TestSetWindowActive(win, false);
    TestDraw(win);
    TestSetWindowActive(win, true);
    TestDraw(win);
    bar = root.Get(app)->bar.Get(app);
    utassert(bar && !bar->keyboard && bar->cursor < 0);
    utassert(WindowFocused(win).id == appFocus.id);
    TestAppFree(app);
}

static void AnAltUsedForSomethingElseLeavesTheBarAlone() {
    App* app = TestAppNew();
    component::Init(app);
    auto root = EntityNew<KeyboardMenuBar>(app);
    root.Get(app)->bar = EntityNewState<AppMenuBarState>(app);
    Window* win = TestWindowOpen(app, root, 640, 480);
    TestSetWindowActive(win, true);
    TestDraw(win);
    Modifiers alt = {};
    alt.alt = true;
    Point at = {300, 300};

    TestSimulateModifiersChange(win, alt);
    TestSimulateClick(win, at, alt);
    TestSimulateModifiersChange(win, {});
    TestDraw(win);
    AppMenuBarState* bar = root.Get(app)->bar.Get(app);
    utassert(bar && !bar->keyboard);

    TestSimulateModifiersChange(win, alt);
    TestSimulateScrollWheel(win, at, {0, -1}, alt);
    TestSimulateModifiersChange(win, {});
    TestDraw(win);
    bar = root.Get(app)->bar.Get(app);
    utassert(bar && !bar->keyboard);

    TestSimulateModifiersChange(win, alt);
    TestSimulatePinch(win, at, 0.1f, TouchPhase::Moved, alt);
    TestSimulateModifiersChange(win, {});
    TestDraw(win);
    bar = root.Get(app)->bar.Get(app);
    utassert(bar && !bar->keyboard);

    TestSimulateModifiersChange(win, alt);
    TestSimulateResize(win, 700, 500);
    TestSimulateModifiersChange(win, {});
    TestDraw(win);
    bar = root.Get(app)->bar.Get(app);
    utassert(bar && !bar->keyboard);

    TestSimulateModifiersChange(win, alt);
    TestSetWindowActive(win, false);
    TestDraw(win);
    bar = root.Get(app)->bar.Get(app);
    if (bar) {
        bar->altUsed = true;
    }
    TestSimulateMouseMove(win, at);
    TestSimulateModifiersChange(win, {});
    TestDraw(win);
    bar = root.Get(app)->bar.Get(app);
    utassert(bar && !bar->keyboard);

    TestSetWindowActive(win, true);
    TestDraw(win);
    TestSimulateMouseMove(win, at);
    TestSimulateModifiersChange(win, alt);
    TestSimulateModifiersChange(win, {});
    TestDraw(win);
    bar = root.Get(app)->bar.Get(app);
    utassert(bar && bar->keyboard);
    TestAppFree(app);
}

static bool gMenuBarF10Ran = false;

static void OnMenuBarF10(Window*, ActionEvent*) {
    gMenuBarF10Ran = true;
}

static void AnAppThatUsesF10KeepsIt() {
    App* app = TestAppNew();
    component::Init(app);
    gMenuBarF10Ran = false;
    KeyBinding binding = {"f10", ActionOf(StrL("app_menu_bar_test::TestItem")),
                          nullptr};
    KeymapBind(&binding, 1);
    AppOnAction(ActionOf(StrL("app_menu_bar_test::TestItem")), &OnMenuBarF10);
    auto root = EntityNew<KeyboardMenuBar>(app);
    root.Get(app)->bar = EntityNewState<AppMenuBarState>(app);
    Window* win = TestWindowOpen(app, root, 640, 480);
    TestSimulateKeystrokes(win, "f10");
    TestDraw(win);
    AppMenuBarState* bar = root.Get(app)->bar.Get(app);
    utassert(gMenuBarF10Ran);
    utassert(bar && !bar->keyboard);
    TestAppFree(app);
    KeymapClear();
}

static void ATitleReachedWithTabKeepsItsKeys() {
    App* app = TestAppNew();
    component::Init(app);
    auto root = EntityNew<KeyboardMenuBar>(app);
    root.Get(app)->bar = EntityNewState<AppMenuBarState>(app);
    Window* win = TestWindowOpen(app, root, 640, 480);
    AppMenuBarState* bar = root.Get(app)->bar.Get(app);

    FocusNext(win, 0, false);
    TestDraw(win);
    FocusHandle title = WindowFocused(win);
    PressMenuKey(win, KeyEscape);
    utassert(title.IsValid());
    utassert(WindowFocused(win).id == title.id);
    PressMenuKey(win, KeyReturn);
    bar = root.Get(app)->bar.Get(app);
    utassert(bar && bar->selected == 0);
    PressMenuKey(win, KeyEscape);

    PressMenuKey(win, KeyF1 + 9);
    FocusNext(win, 0, false);
    FocusNext(win, 0, false);
    TestDraw(win);
    bar = root.Get(app)->bar.Get(app);
    utassert(bar && !FocusHandleIsFocused(win, bar->focus));
    PressMenuKey(win, KeyReturn);
    bar = root.Get(app)->bar.Get(app);
    utassert(bar && bar->selected == 1);
    TestAppFree(app);
}

static void AMenuBarTitleIsAMenuItemThatSaysWhetherItIsOpen() {
    App* app = TestAppNew();
    component::Init(app);
    auto root = EntityNew<FileMenuBar>(app);
    root.Get(app)->bar = EntityNewState<AppMenuBarState>(app);
    Window* win = TestWindowOpen(app, root, 640, 480);
    const AccessibilityNode* title = MenuItemNode(win, StrL("File"));
    utassert(title && title->info.role == AccessibilityRole::MenuItem);
    utassert(title && title->info.hasExpanded && !title->info.expanded);
    if (title) {
        TestSimulateClick(win, Middle(title->bounds));
        TestDraw(win);
        title = MenuItemNode(win, StrL("File"));
        utassert(title && title->info.hasExpanded && title->info.expanded);
    }
    TestAppFree(app);
}

// kit menu.rs a_long_menu_bar_menu_opens_on_its_first_item, as native menu
// bar menus do.
static void ALongMenuBarMenuOpensOnItsFirstItem() {
    App* app = TestAppNew();
    component::Init(app);
    auto root = EntityNew<CheckedMenuBar>(app);
    root.Get(app)->bar = EntityNewState<AppMenuBarState>(app);
    Window* win = TestWindowOpen(app, root, 640, 480);
    const AccessibilityNode* view = MenuItemNode(win, StrL("View"));
    utassert(view);
    if (view) {
        TestSimulateClick(win, Middle(view->bounds));
        OpensOnItsFirstItem(win, root.Get(app)->menu.Get(app));
    }
    TestAppFree(app);
}

// menu/popup_menu.rs rebuilding_a_menu_scrolls_to_its_checked_item.
struct RebuiltCheckedMenu {
    bool loaded = false;
    Entity<PopupMenuState> menu = {};

    static El* Render(RebuiltCheckedMenu* self, Ctx* cx) {
        PopupMenu* menu = PopupMenu::New(cx, StrL("rebuilt-checked"))
                              ->Scrollable(true)
                              ->MaxH(80);
        self->menu = menu->state;
        if (!self->loaded) {
            menu->Menu(StrL("Loading..."));
        } else {
            for (int ix = 0; ix < 10; ix++) {
                menu->MenuWithCheck(fmt("Option %d", ix), ix == 9);
            }
        }
        return Div(cx->a)->SizeFull()->Child(menu->IntoEl());
    }
};

static void RebuildingAMenuScrollsToItsCheckedItem() {
    App* app = TestAppNew();
    auto root = EntityNew<RebuiltCheckedMenu>(app);
    Window* win = TestWindowOpen(app, root, 320, 240);
    // The placeholder has nothing checked, so the menu spends its frames.
    TestDraw(win);
    root.Get(app)->loaded = true;
    // The new items are measured on the first frame and scrolled on the next.
    TestDraw(win);
    TestDraw(win);
    PopupMenuState* menu = root.Get(app)->menu.Get(app);
    utassert(menu && menu->scrollY > 0);
    TestAppFree(app);
}

// menu/popup_menu.rs scrollable_menu_that_fits_has_nothing_to_scroll.
static void AShortScrollableMenuHasNoScrollRange() {
    App* app = TestAppNew();
    Entity<ScrollableOptionsMenu> root = EntityNew<ScrollableOptionsMenu>(app);
    root.Get(app)->count = 3;
    Window* win = TestWindowOpen(app, root);
    TestDraw(win);
    PopupMenuState* menu = root.Get(app)->menu.Get(app);
    utassert(menu && len(menu->itemBounds) == 3);
    if (menu && len(menu->itemBounds) == 3) {
        Point middle = {menu->scrollBounds.CenterX(), menu->scrollBounds
                                                          .CenterY()};
        float top = MenuItemTop(menu, 0);
        TestSimulateScrollWheel(win, middle, {0, -72});
        TestDraw(win);
        utassert(menu->scrollY == 0.f);
        utassertnear(MenuItemTop(menu, 0), top);
        utassert(MenuItemVisible(menu, 2));
        for (const ScrollRect& scroll : win->paint.scrolls) {
            if (scroll.bounds.Contains(middle))
                utassert(scroll.contentH <= scroll.bounds.h);
        }
    }
    TestAppFree(app);
}

struct EmptyContextMenuView {
    FocusHandle content;
    Entity<PopupMenuState> menu;

    static El* Render(EmptyContextMenuView* self, Ctx* cx) {
        if (!self->content.IsValid()) {
            self->content = FocusHandleNew(cx);
        }
        auto* menu = component::PopupMenu::New(cx, StrL("empty"));
        self->menu = menu->state;
        El* target = component::ContextMenu::New(cx, StrL("trigger"))
                         ->Child(Div(cx->a)->W(kFill)->H(60))
                         ->Menu(menu)
                         ->IntoEl();
        return Div(cx->a)
            ->FlexCol()
            ->SizeFull()
            ->Child(Div(cx->a)->H(40)->TrackFocus(self->content))
            ->Child(target);
    }
};

// menu/context_menu.rs an_empty_menu_leaves_focus_where_it_was.
static void AnEmptyContextMenuLeavesFocusWhereItWas() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<EmptyContextMenuView>(app);
    auto* view = entity.Get(app);
    Window* win = TestWindowOpen(app, entity, 240, 180);
    TestDraw(win);
    FocusHandleFocus(win, view->content);
    TestSimulateMouseDown(win, {50, 70}, MouseButton::Right);
    TestSimulateMouseUp(win, {50, 70}, MouseButton::Right);
    TestRunUntilParked(app);
    utassert(WindowFocused(win).id == view->content.id);
    utassert(view->menu.Get(app) && !view->menu.Get(app)->open);
    TestAppFree(app);
}

// Not in Rust: a Filterable menu narrows its rows to the typed text. The
// arrows, Enter and Escape keep working over the rows that are left, and a
// submenu row stays while one of its own rows matches.
struct FilterMenuView {
    int chosen = -1;
    Entity<PopupMenuState> menu;
    Entity<PopupMenuState> sendTo;

    static void OnPick(FilterMenuView* self, Ctx* cx, const ClickEvent*,
                       int64_t ix) {
        self->chosen = (int)ix;
        Notify(cx);
    }

    static El* Render(FilterMenuView* self, Ctx* cx) {
        PopupMenu* sub = PopupMenu::New(cx, StrL("filter-send-to"))
                             ->Menu(StrL("Desktop"))
                             ->OnClick(Listen(cx, &OnPick, 10))
                             ->Menu(StrL("Mail recipient"))
                             ->OnClick(Listen(cx, &OnPick, 11));
        self->sendTo = sub->state;
        PopupMenu* menu = PopupMenu::New(cx, StrL("filter-menu"))
                              ->Filterable()
                              ->Menu(StrL("Copy"))
                              ->OnClick(Listen(cx, &OnPick, 0))
                              ->Menu(StrL("Cut"))
                              ->OnClick(Listen(cx, &OnPick, 1))
                              ->Menu(StrL("Paste"))
                              ->OnClick(Listen(cx, &OnPick, 2))
                              ->Separator()
                              ->Submenu(StrL("Send to"), sub);
        self->menu = menu->state;
        El* area = Div(cx->a)->Id(StrL("filter-area"))->W(300)->H(200);
        return Div(cx->a)
            ->SizeFull()
            ->Child(ContextMenu::New(cx, StrL("filter-ctx"))
                        ->Child(area)
                        ->Menu(menu)
                        ->IntoEl());
    }
};

// Not in Rust: with no filter text, Space on a checkable row of a Filterable
// menu runs it and leaves the menu open.
struct CheckMenuView {
    bool wrap = false;
    int plain = 0;
    Entity<PopupMenuState> menu;

    static void OnWrap(CheckMenuView* self, Ctx* cx, const ClickEvent*) {
        self->wrap = !self->wrap;
        Notify(cx);
    }
    static void OnPlain(CheckMenuView* self, Ctx* cx, const ClickEvent*) {
        self->plain++;
        Notify(cx);
    }

    static El* Render(CheckMenuView* self, Ctx* cx) {
        PopupMenu* menu = PopupMenu::New(cx, StrL("check-menu"))
                              ->Filterable()
                              ->MenuWithCheck(StrL("Word wrap"), self->wrap)
                              ->OnClick(Listen(cx, &OnWrap))
                              ->Menu(StrL("Reload"))
                              ->OnClick(Listen(cx, &OnPlain));
        self->menu = menu->state;
        El* area = Div(cx->a)->Id(StrL("check-area"))->W(300)->H(200);
        return Div(cx->a)
            ->SizeFull()
            ->Child(ContextMenu::New(cx, StrL("check-ctx"))
                        ->Child(area)
                        ->Menu(menu)
                        ->IntoEl());
    }
};

static void SpaceTogglesACheckableRowInAFilterableMenu() {
    App* app = TestAppNew();
    component::Init(app);
    Entity<CheckMenuView> view = EntityNew<CheckMenuView>(app);
    Window* win = TestWindowOpen(app, view, 640, 480);
    TestDraw(win);
    CheckMenuView* self = view.Get(app);
    Point at = {40, 40};

    RightClickAt(win, at);
    PopupMenuState* m = self->menu.Get(app);
    utassert(m->open);
    TestSimulateKeystrokes(win, "down");
    TestDraw(win);
    utassert(m->selected == 0 && m->rows[0].checkable);
    TestSimulateKeystrokes(win, "space");
    TestDraw(win);
    utassert(self->wrap && m->open && len(PopupMenuFilter(m)) == 0);
    TestSimulateKeystrokes(win, "space");
    TestDraw(win);
    utassert(!self->wrap && m->open);

    // Nothing is bound to Space, so a plain row ignores it.
    TestSimulateKeystrokes(win, "down");
    TestDraw(win);
    utassert(m->selected == 1 && !m->rows[1].checkable);
    TestSimulateKeystrokes(win, "space");
    TestDraw(win);
    utassert(self->plain == 0 && m->open);
    TestSimulateKeystrokes(win, "escape");
    TestDraw(win);
    utassert(!m->open);

    // With filter text Space types into the filter.
    RightClickAt(win, at);
    TestSimulateInput(win, StrL("word "));
    TestDraw(win);
    utassert(StrEq(PopupMenuFilter(m), "word "));
    utassert(!self->wrap && m->open);

    TestAppFree(app);
}

static void AFilterableMenuNarrowsToTheTypedText() {
    App* app = TestAppNew();
    component::Init(app);
    Entity<FilterMenuView> view = EntityNew<FilterMenuView>(app);
    Window* win = TestWindowOpen(app, view, 640, 480);
    TestDraw(win);
    FilterMenuView* self = view.Get(app);
    Point at = {40, 40};

    RightClickAt(win, at);
    PopupMenuState* m = self->menu.Get(app);
    utassert(m->open);
    TestSimulateInput(win, StrL("pa"));
    TestDraw(win);
    utassert(StrEq(PopupMenuFilter(m), "pa"));
    utassert(m->selected == 2);
    utassert(!m->rows[0].clickable && !m->rows[1].clickable);
    TestSimulateKeystrokes(win, "enter");
    TestDraw(win);
    utassert(self->chosen == 2);
    utassert(!m->open && len(PopupMenuFilter(m)) == 0);

    // "C" keeps Copy, Cut and Send to, for its "Mail recipient"; down walks
    // over Paste.
    RightClickAt(win, at);
    TestSimulateInput(win, StrL("C"));
    TestDraw(win);
    utassert(m->selected == 0);
    TestSimulateKeystrokes(win, "down");
    TestDraw(win);
    utassert(m->selected == 1);
    TestSimulateKeystrokes(win, "down");
    TestDraw(win);
    utassert(m->selected == 4);
    TestSimulateKeystrokes(win, "down");
    TestDraw(win);
    utassert(m->selected == 0);
    // Backspace and Escape edit the filter before Escape closes.
    TestSimulateKeystrokes(win, "backspace");
    TestDraw(win);
    utassert(len(PopupMenuFilter(m)) == 0);
    TestSimulateInput(win, StrL("zz"));
    TestDraw(win);
    utassert(m->selected == -1);
    TestSimulateKeystrokes(win, "escape");
    TestDraw(win);
    utassert(m->open && len(PopupMenuFilter(m)) == 0);
    TestSimulateKeystrokes(win, "escape");
    TestDraw(win);
    utassert(!m->open);

    // A row inside a submenu keeps the submenu row, and right enters it.
    RightClickAt(win, at);
    TestSimulateInput(win, StrL("desk"));
    TestDraw(win);
    utassert(m->selected == 4);
    TestSimulateKeystrokes(win, "right");
    TestDraw(win);
    PopupMenuState* sub = self->sendTo.Get(app);
    utassert(sub->open && sub->selected == 0);
    utassert(!sub->rows[1].clickable);
    TestSimulateKeystrokes(win, "enter");
    TestDraw(win);
    utassert(self->chosen == 10);
    utassert(!m->open);
    TestAppFree(app);
}

// menu/context_menu.rs shift_f10_opens_the_menu_of_the_focused_element.
struct KeyboardContextMenuRoot {
    FocusHandle field = {};
    Entity<ContextMenuState> context = {};
    bool received = false;
    float inset = 0;

    static void RemoveTab(KeyboardContextMenuRoot* self, Ctx*,
                          const ActionEvent*) {
        self->received = true;
    }

    static El* Render(KeyboardContextMenuRoot* self, Ctx* cx) {
        uint32_t removeTab = ActionOf(StrL("test::RemoveTab"));
        auto* menu = PopupMenu::New(cx, StrL("close-menu"))
                         ->MenuWithAction(StrL("Close"), removeTab);
        auto* trigger = ContextMenu::New(cx, StrL("tab"))
                            ->Child(Div(cx->a)->W(100)->H(30)->Child(
                                Div(cx->a)
                                    ->Id(StrL("field"))
                                    ->SizeFull()
                                    ->TrackFocus(self->field)))
                            ->Menu(menu);
        self->context = trigger->state;
        return Div(cx->a)
            ->SizeFull()
            ->Pad(self->inset)
            ->OnAction(removeTab,
                       Listen(cx, &KeyboardContextMenuRoot::RemoveTab))
            ->Child(trigger->IntoEl());
    }
};

static void ShiftF10OpensTheMenuOfTheFocusedElement() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<KeyboardContextMenuRoot>(app);
    auto* self = entity.Get(app);
    self->field = FocusHandleNew(app);
    Window* win = TestWindowOpen(app, entity, 640, 480);
    TestFocus(win, self->field);

    TestSimulateKeystrokes(win, "shift-f10");
    auto* context = self->context.Get(app);
    utassert(context && context->open);
    if (context) {
        utassertnear(context->position.x, 0.f);
        utassertnear(context->position.y, 29.f);
    }
    TestSimulateKeystrokes(win, "down enter");
    utassert(self->received);
    utassert(FocusHandleIsFocused(win, self->field));
    TestAppFree(app);
}

// menu/context_menu.rs
// shift_f10_opens_the_menu_from_the_triggers_start_corner_in_rtl.
static void ShiftF10OpensTheMenuAtTheLogicalStartCorner() {
    for (LayoutDirection direction :
         {LayoutDirection::Ltr, LayoutDirection::Rtl}) {
        App* app = TestAppNew();
        component::Init(app);
        LayoutDirectionSetGlobal(app, direction);
        auto entity = EntityNew<KeyboardContextMenuRoot>(app);
        auto* view = entity.Get(app);
        view->field = FocusHandleNew(app);
        view->inset = 200;
        Window* win = TestWindowOpen(app, entity, 640, 480);
        TestFocus(win, view->field);
        TestSimulateKeystrokes(win, "shift-f10");
        TestDraw(win);
        auto* context = view->context.Get(app);
        bool rtl = direction == LayoutDirection::Rtl;
        utassert(context && context->open);
        if (context) {
            const auto* menu = context->menu.Get(app);
            utassertnear(context->position.x, rtl ? 99.f : 0.f);
            utassertnear(context->position.y, 29);
            utassert(menu && menu->bounds.w > 0);
            if (menu) {
                utassertnear(rtl ? menu->bounds.Right() : menu->bounds.x,
                             context->windowPosition.x);
            }
        }
        TestAppFree(app);
    }
}

struct AppMenuDismissView {
    Entity<AppMenuBarState> bar;
    FocusHandle editor;

    static El* Render(AppMenuDismissView* self, Ctx* cx) {
        self->bar =
            KeyedEntity<AppMenuBarState>(cx, KeyedName(cx, StrL("bar")));
        if (!self->editor.IsValid()) {
            self->editor = FocusHandleNew(cx);
        }
        auto* menu = PopupMenu::New(cx, StrL("probe-menu"))->Menu(StrL("One"));
        El* bar = AppMenuBar::New(cx, StrL("probe-bar"), self->bar)
                      ->Menu(StrL("File"), menu)
                      ->IntoEl();
        return Div(cx->a)->FlexCol()->SizeFull()->Child(bar)->Child(
            Div(cx->a)->H(40)->W(120)->TrackFocus(self->editor));
    }
};

static void OutsideClickClosesAppMenuAndRestoresFocus() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<AppMenuDismissView>(app);
    Window* win = TestWindowOpen(app, entity, 420, 300, 1);
    auto* view = entity.Get(app);
    auto* bar = view ? view->bar.Get(app) : nullptr;
    utassert(bar);
    if (bar) {
        FocusHandleFocus(win, view->editor);
        TestSimulateClick(win, {24, 14});
        utassert(bar->selected == 0 && bar->openedMenu.IsValid());
        TestSimulateClick(win, {345, 240});
        utassert(bar->selected == -1 && !bar->openedMenu.IsValid());
        utassert(WindowFocused(win) == view->editor);
    }
    TestAppFree(app);
}

void TestPopupMenu() {
    OutsideClickClosesAppMenuAndRestoresFocus();
    ShiftF10OpensTheMenuOfTheFocusedElement();
    ShiftF10OpensTheMenuAtTheLogicalStartCorner();
    AnItemIconKeepsTheSizeItWasGiven();
    MenuRowsAreConcentricWithThePopup();
    TheBindingsAreTheOnesRustBinds();
    AScrollableMenuOpensOnItsCheckedItem();
    AScrollableContextMenuOpensOnItsFirstItem();
    AMenuTallerThanTheWindowScrolls();
    AMenuThatFitsTheWindowKeepsItsHeight();
    AMenuTallerThanTheWindowOpensOnItsCheckedItem();
    AScrollableContextSubmenuOpensOnItsFirstItem();
    ALongMenuBarMenuOpensOnItsFirstItem();
    RebuildingAMenuScrollsToItsCheckedItem();
    AScrollableMenuFitsHalfTheWindowByDefault();
    ALongMenuBuiltItemByItemScrolls();
    AShortScrollableMenuHasNoScrollRange();
    MenuSeparatorIsOneLineAtAnyRadius();
    APickerThatOpensOnItsCheckedItemHighlightsIt();
    AMenuTheApplicationShowsOpensWithNothingHighlighted();
    ADropdownOpensWithItsCheckedItemHighlighted();
    TypingHighlightsTheItemThatStartsWithTheLetters();
    TypingHighlightsACustomItemByItsAccessibilityLabel();
    SpaceActivatesTheHighlightedItemUnlessLettersComeBeforeIt();
    HomeAndEndSelectTheFirstAndLastItemsThatCanBeChosen();
    ACheckedMenuItemReportsItsCheck();
    AnEmptyContextMenuLeavesFocusWhereItWas();
    ASubmenuWithRoomOpensOnTheRight();
    ASubmenuByTheWindowEdgeOpensOnTheLeft();
    SubmenusWithDifferentWidthsChooseTheSideThatFits();
    ASubmenuOpensOnTheSideWithRoomForIt();
    ASubmenuWithoutRoomOnTheRightOpensOnTheLeft();
    TestSubmenuPlacement();
    ALongLabelTruncatesAtTheMaxWidth();
    LongMenuItemLabelsStayWithinMaxWidth();
    LongSubmenuLabelsStayWithinMaxWidth();
    TheWalkStepsOverWhatCannotBeClicked();
    NothingSelectedYet();
    AMenuWithNoRows();
    ALongStoryMenuFitsWithoutTruncation();
    AnOpenMenuAnswersTheChordItself();
    MenuHighlightIsTheKeyboardCursor();
    ATriggerTogglesTheMenuAsItWasDrawn();
    TheMenuBarWrapsBothWays();
    SourceMenuItemKindsRemainDistinct();
    OnlyActionableRowsAreMenuItems();
    DangerItemSetsDangerFlag();
    DangerItemsUseThemeDangerColorOnlyWhenActionable();
    PopupMenuItemA11yLabelUsesVisibleLabel();
    ContextMenuStateOwnsThePointerOpeningContract();
    EachContextMenuTriggerKeepsItsOwnState();
    LongPressOpensTheContextMenu();
    LongPressOnAnInputInAContextMenuTriggerSelects();
    LongPressOnTextInAContextMenuTriggerSelects();
    LongPressOnBlankSpaceInATextTriggerOpensTheMenu();
    NestedContextMenuUsesTheInnermostRightClick();
    OccludeKeepsTheClickThatClosesTheMenuFromReachingTheUiBelow();
    WithoutOccludeTheClickThatClosesTheMenuReachesTheUiBelow();
    OpeningTheMenuHidesTheTriggersManagedTooltip();
    ContextMenusKeepIndependentTooltipOverlays();
    RightToLeftContextMenuAnchorsAtThePointer();
    TheMenuStaysOffTheWindowShadow(0);
    TheMenuStaysOffTheWindowShadow(20);
    MenuTakesFocusBeforeItsFirstFrame();
    HoveringAwayFromAKeyboardEnteredSubmenuRefocusesItsParent();
    KeyboardConfirmDispatchesAMenuActionInContext();
    KeyboardConfirmDispatchesAMenuActionWithoutAContext();
    ConfirmOnTheTriggerRunsItsListenerOnce();
    ConfirmInASubmenuUsesTheRootPreviousFocus();
    AppMenuBarBindsAndHandlesItsSourceActions();
    AMenuBarTitleIsAMenuItemThatSaysWhetherItIsOpen();
    AMenuBarDisablesWhatNothingHandles();
    AMenuBarItemIsTheSameAfterMovingFromAnotherMenu();
    ALoneAltOrF10GivesTheBarTheKeyboard();
    AnAltUsedForSomethingElseLeavesTheBarAlone();
    AnAppThatUsesF10KeepsIt();
    ATitleReachedWithTabKeepsItsKeys();
    AMenuBarMenuOpensAfreshAfterMovingAway();
    AnOpenMenuBarMenuSurvivesAReload();
    RootPopupPropagatesUnusedHorizontalActionsToTheMenuBar();
    OpenWithoutDismissReleasesTheMenu();
    CustomMenuItemPreservesMouseEvent();
    ActivatingASubmenuEntersItWithoutDismissingItsParent();
    ADisabledSubmenuDoesNotOpenOnHover();
    AFilterableMenuNarrowsToTheTypedText();
    SpaceTogglesACheckableRowInAFilterableMenu();
}
