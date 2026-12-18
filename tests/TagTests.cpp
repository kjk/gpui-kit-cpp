/* Ported from crates/component/src/tag.rs tests. */
#include "Test.h"

static bool SameColor(Rgba a, Rgba b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

// tag.rs every_color_chip_keeps_its_text_readable. White and black have no
// tonal ramp, so a chip that took its text from the same color as its fill
// would draw one flat block, and an outline chip would match the page.
static void EveryColorChipKeepsItsTextReadable() {
    App* app = TestAppNew();
    component::Init(app);
    Arena* arena = ArenaNew();
    Window win;
    win.app = app;
    Ctx cx = {app, &win, arena, {}};
    const ThemeMode modes[] = {ThemeMode::Light, ThemeMode::Dark};
    for (ThemeMode mode : modes) {
        ThemeSet(app, mode);
        int count = 0;
        const ColorName* names = ColorNameAll(&count);
        for (int pass = 0; pass < count + 2; pass++) {
            ColorName name = pass < count    ? names[pass]
                             : pass == count ? ColorName::White
                                             : ColorName::Black;
            for (int outlined = 0; outlined < 2; outlined++) {
                arena->Reset();
                component::Tag* tag = component::Tag::New(&cx, StrL("chip"))
                                          ->Color(name);
                if (outlined) tag->Outline();
                El* chip = tag->IntoEl();
                const Theme& th = ThemeNow(app);
                Rgba behind = outlined ? th.background : chip->style.bg.color;
                Rgba text = chip->first ? chip->first->style.color : Rgba{};
                utassert(!SameColor(behind, text));
            }
        }
    }
    ArenaDelete(arena);
    TestAppFree(app);
}

void TestTag() {
    TestSuite("tag");
    EveryColorChipKeepsItsTextReadable();
}
