/* Ported from crates/ui/src/button/button.rs. */

#include "Test.h"

using namespace gpui::component;

static bool SameBackground(Background a, Background b) {
    if (a.gradient != b.gradient || !RgbaEq(a.color, b.color)) {
        return false;
    }
    if (!a.gradient) {
        return true;
    }
    return RgbaEq(a.from.color, b.from.color) &&
           RgbaEq(a.to.color, b.to.color) &&
           a.from.percentage == b.from.percentage &&
           a.to.percentage == b.to.percentage && a.angle == b.angle;
}

// button.rs a_disabled_button_fades_its_enabled_look.
static void ADisabledButtonFadesItsEnabledLook() {
    App app;
    Init(&app);
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx{&app, win, arena, {}};

    for (bool selected : {false, true}) {
        El* enabled = component::Button::New(&cx, StrL("enabled"))
                          ->Primary()
                          ->Selected(selected)
                          ->IntoEl();
        El* disabled = component::Button::New(&cx, StrL("disabled"))
                           ->Primary()
                           ->Selected(selected)
                           ->Disabled(true)
                           ->IntoEl();
        utassert(SameBackground(disabled->style.bg,
                                BackgroundOpacity(enabled->style.bg, 0.5f)));
        utassert(disabled->style.color.a == 255);
        utassert(disabled->style.border == 0 || disabled->style.borderColor
                                                        .a == 0);
    }

    El* ghost = component::Button::New(&cx, StrL("ghost"))->Ghost()->IntoEl();
    El* ghostOff = component::Button::New(&cx, StrL("ghost-off"))
                       ->Ghost()
                       ->Disabled(true)
                       ->IntoEl();
    utassert(
        RgbaEq(ghostOff->style.color, RgbaOpacity(ghost->style.color, 0.5f)));

    ArenaDelete(arena);
    delete win;
    EntityDropAll(&app);
}

void TestButton() {
    TestSuite("button");
    ADisabledButtonFadesItsEnabledLook();
}
