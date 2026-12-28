// crates/kit/tests/integration/menu_a11y.rs

#include "Test.h"

using namespace gpui::component;

struct SortMenuAccessibilityView {
    Bounds trigger;
    bool nameSubmenu = false;

    static El* Render(SortMenuAccessibilityView* self, Ctx* cx) {
        uint32_t choose = ActionOf(StrL("menu_a11y_test::Choose"));
        PopupMenu* groups = PopupMenu::New(cx, StrL("submenu"))
                                ->MenuWithAction(StrL("Kind"), choose);
        if (self->nameSubmenu) {
            groups->AccessibilityLabel(StrL("Grouping options"));
        }
        PopupMenu* menu = PopupMenu::New(cx, StrL("popup-menu"))
                              ->AccessibilityLabel(StrL("Sort"))
                              ->Label(StrL("Order"))
                              ->MenuWithCheck(StrL("Name"), true)
                              ->Action(choose)
                              ->MenuWithCheck(StrL("Date"), false)
                              ->Action(choose)
                              ->Separator()
                              ->Element(TextEl(cx->a, StrL("Custom content")))
                              ->ItemAccessibilityLabel(StrL("Custom"))
                              ->Action(choose)
                              ->Submenu(StrL("Group by"), groups)
                              ->Separator()
                              ->MenuWithAction(StrL("Reset"), choose);
        El* trigger = component::Button::New(cx, StrL("sort"))
                          ->Label(StrL("Sort"))
                          ->IntoEl()
                          ->BoundsOut(&self->trigger);
        return Div(cx->a)->SizeFull()->Child(DropdownMenu::New(cx, StrL("sort"))
                                                 ->Trigger(trigger)
                                                 ->Menu(menu)
                                                 ->IntoEl());
    }
};

static void AMenuIsNamedAndNumbersItsItemsWithoutSeparatorsOrLabels() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<SortMenuAccessibilityView>(app);
    Window* win = TestWindowOpen(app, view, 640, 480);
    auto* self = view.Get(app);
    Bounds trigger = self->trigger;
    TestSimulateClick(win,
                      {trigger.x + trigger.w / 2, trigger.y + trigger.h / 2});
    TestDraw(win);

    const char* labels[] = {"Name", "Date", "Custom", "Group by", "Reset"};
    constexpr int expectedCount = (int)dimof(labels);
    int menu = -1;
    int count = 0;
    Bounds group = {};
    for (int i = 0; i < len(win->accessibility); i++) {
        const auto& node = win->accessibility[i];
        const auto& info = node.info;
        if (info.role == AccessibilityRole::Menu) {
            utassert(StrEq(info.label, "Sort"));
            menu = i;
        } else if (node.parent == menu && menu >= 0) {
            utassert(info.role == AccessibilityRole::MenuItem);
            utassert(count < expectedCount && StrEq(info.label, labels[count]));
            utassert(info.hasPositionInSet && info.positionInSet == count + 1);
            utassert(info.hasSizeOfSet && info.sizeOfSet == expectedCount);
            if (StrEq(info.label, "Custom")) {
                utassert(node.actions & AccessibilityActionDefault);
            }
            if (StrEq(info.label, "Group by")) {
                group = node.bounds;
            }
            count++;
        }
    }
    utassert(menu >= 0 && count == expectedCount);
    utassert(group.w > 0);

    auto activeItem = [win]() -> Str {
        for (const auto& node : win->accessibility) {
            if (node.info.activeDescendant) {
                return node.info.label;
            }
        }
        return {};
    };
    TestSimulateKeystrokes(win, "home");
    TestDraw(win);
    utassert(StrEq(activeItem(), StrL("Name")));
    TestSimulateKeystrokes(win, "down");
    TestDraw(win);
    utassert(StrEq(activeItem(), StrL("Date")));

    TestSimulateClick(win, {group.x + group.w / 2, group.y + group.h / 2});
    TestDraw(win);

    bool named = false;
    for (const auto& node : win->accessibility) {
        named |= node.info.role == AccessibilityRole::Menu &&
                 StrEq(node.info.label, "Group by");
    }
    utassert(named);

    self->nameSubmenu = true;
    TestDraw(win);
    named = false;
    for (const auto& node : win->accessibility) {
        named |= node.info.role == AccessibilityRole::Menu &&
                 StrEq(node.info.label, "Grouping options");
    }
    utassert(named);
    TestAppFree(app);
}

struct DisabledMenuAccessibilityView {
    static El* Render(DisabledMenuAccessibilityView*, Ctx* cx) {
        uint32_t action = ActionOf(StrL("menu_a11y_test::Open"));
        return PopupMenu::New(cx, StrL("menu"))
            ->MenuWithAction(StrL("Open"), action)
            ->MenuWithAction(StrL("Open"), action)
            ->Disabled(true)
            ->IntoEl();
    }
};

// crates/component/src/menu/menu_item.rs:
// a_disabled_item_marks_its_node_disabled.
static void ADisabledItemMarksItsNodeDisabled() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<DisabledMenuAccessibilityView>(app);
    Window* win = TestWindowOpen(app, view, 640, 480);

    int item = 0;
    for (const auto& node : win->accessibility) {
        if (node.info.role == AccessibilityRole::MenuItem) {
            bool disabled = item == 1;
            utassert(StrEq(node.info.label, StrL("Open")));
            utassert((node.info.disabled != 0) == disabled);
            utassert(bool(node.actions & AccessibilityActionDefault) ==
                     !disabled);
            item++;
        }
    }
    utassert(item == 2);
    TestAppFree(app);
}

struct RebuiltMenuAccessibilityView {
    bool option = true;

    static El* Render(RebuiltMenuAccessibilityView* self, Ctx* cx) {
        uint32_t action = ActionOf(StrL("popup_menu_test::CheckItem"));
        auto* menu = PopupMenu::New(cx, StrL("rebuild-menu"));
        if (self->option) {
            menu->MenuWithCheck(StrL("Option"), true)->Action(action);
        } else {
            menu->MenuWithAction(StrL("Plain"), action);
        }
        return menu->IntoEl();
    }
};

// menu/popup_menu.rs rebuilding_a_menu_forgets_which_items_were_options.
static void RebuildingAMenuForgetsWhichItemsWereOptions() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<RebuiltMenuAccessibilityView>(app);
    Window* win = TestWindowOpen(app, entity, 640, 480);
    auto item = [win](Str label) -> const AccessibilityNode* {
        for (const auto& node : win->accessibility) {
            if (node.info.role == AccessibilityRole::MenuItem &&
                StrEq(node.info.label, label)) {
                return &node;
            }
        }
        return nullptr;
    };
    const auto* option = item(StrL("Option"));
    utassert(option && option->info.toggled == AccessibilityToggled::True);
    entity.Get(app)->option = false;
    AppInvalidate(win);
    TestDraw(win);
    const auto* plain = item(StrL("Plain"));
    utassert(plain && plain->info.toggled == AccessibilityToggled::Unset);
    TestAppFree(app);
}

void TestMenuA11y() {
    TestSuite("menu_a11y");
    AMenuIsNamedAndNumbersItsItemsWithoutSeparatorsOrLabels();
    ADisabledItemMarksItsNodeDisabled();
    RebuildingAMenuForgetsWhichItemsWereOptions();
}
