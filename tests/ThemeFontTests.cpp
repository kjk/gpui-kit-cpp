/* crates/component/src/theme/system_font.rs */

#include "Test.h"

static void KeepsTheSystemFontWhenItResolvesToItself() {
    Str got =
        ThemeSubstituteSystemFont(StrL(".SystemUIFont"), StrL(".SystemUIFont"));
    utassert(!got.s);
}

static void NamesTheInstalledFamilyTheSystemFontFellBackTo() {
    Str got =
        ThemeSubstituteSystemFont(StrL(".SystemUIFont"), StrL("Noto Sans"));
    utassert(StrEq(got, StrL("Noto Sans")));
}

static bool AlwaysBold(void*, Str) {
    return true;
}
static bool NeverBold(void*, Str) {
    return false;
}
static bool OnlyDejaVu(void*, Str family) {
    return StrEq(family, StrL("DejaVu Sans"));
}

static void KeepsAFamilyWithABoldFace() {
    Str alternates[] = {StrL("Noto Sans")};
    Str got = ThemeFontWithBoldFace(StrL("Ubuntu"), alternates, 1, AlwaysBold,
                                    nullptr);
    utassert(StrEq(got, StrL("Ubuntu")));
}

static void PassesOverAFamilyWithoutABoldFace() {
    Str alternates[] = {StrL("Noto Sans"), StrL("DejaVu Sans")};
    Str got = ThemeFontWithBoldFace(StrL("Ubuntu"), alternates, 2, OnlyDejaVu,
                                    nullptr);
    utassert(StrEq(got, StrL("DejaVu Sans")));
}

static void KeepsTheFamilyWhenNoAlternateHasABoldFace() {
    Str alternates[] = {StrL("Noto Sans")};
    Str got = ThemeFontWithBoldFace(StrL("Ubuntu"), alternates, 1, NeverBold,
                                    nullptr);
    utassert(StrEq(got, StrL("Ubuntu")));
}

static void KeepsTheSystemFontWhenNothingResolves() {
    Str got = ThemeSubstituteSystemFont(StrL(".SystemUIFont"), {});
    utassert(!got.s);
}

// theme/mono_font.rs nothing_is_installed_on_a_stub_text_system.
static void NoFontCanResolveWithoutATextSystem() {
    for (Str name : {StrL("Menlo"), StrL("Monaco"),
                     StrL("gpui-kit-font-that-is-not-installed")}) {
        utassert(!PaintFontFamilyInstalled(nullptr, name));
    }
}

#if GPUI_OS_WINDOWS || GPUI_OS_LINUX || GPUI_OS_MAC
// theme/mono_font.rs real_families_answer_through_their_resolutions.
static void FontFamilyResolutionMatchesTheDesktopList() {
    PaintApp* paint = PaintAppNew();
    utassert(paint != nullptr);
    if (!paint) return;
    int count = 0;
    const Str* names = PaintInstalledFontNames(paint, &count);
    auto compare = [&](Str asked) {
        bool listed = false;
        for (int i = 0; i < count; i++) listed |= StrEqI(names[i], asked);
        utassert(PaintFontFamilyInstalled(paint, asked) == listed);
    };
    compare(Str(PlatMonoFontName()));
    for (auto alternate = PlatMonoFontAlternates(); *alternate; alternate++) {
        compare(Str(*alternate));
    }
    utassert(!PaintFontFamilyInstalled(paint, StrL("not-a-real-family")));
    PaintAppFree(paint);
}
#endif

// TextStyle::font_family. A name interns once into the id the weight word
// carries; the id cascades through the text style like the weight; and the
// backend draws the run in that family, or in the run's default face when
// the family is not installed.
static void AFontFamilyIsInternedCascadesAndShapes() {
    uint8_t courier = FontFamilyIntern(StrL("Courier New"));
    utassert(courier != 0);
    utassert(FontFamilyIntern(StrL("Courier New")) == courier);
    utassert(FontFamilyIntern(StrL("NoSuchFamilyForGpuiTests")) != courier);
    utassert(FontFamilyIntern(Str{}) == 0);
    utassert(StrEq(FontFamilyName(courier), StrL("Courier New")));
    utassert(len(FontFamilyName(0)) == 0);
    uint16_t word = (uint16_t)((int)kFontMono | (int)kFontTabularNums |
                               (int)kFontWeightBold | FontFamilyBits(courier));
    utassert(FontFamilyOf(word) == courier);
    utassert((word & kFontWeightMask) == kFontWeightBold);
    utassert((word & kFontMono) && (word & kFontTabularNums));

    App app = {};
    app.paint = PaintAppNew();
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    win->paint.pa = app.paint;
    Arena* a = ArenaNew();
    El* inherits = TextEl(a, StrL("iiii"))->Mono();
    El* plain = TextEl(a, StrL("iiii"))->Mono();
    El* root = Div(a)
                   ->FlexCol()
                   ->ItemsStart()
                   ->Child(Div(a)
                               ->FontFamily(StrL("Courier New"))
                               ->Child(Div(a)->Child(inherits)))
                   ->Child(plain);
    LayoutEl(&win->paint, root, 0, 0, 400, 200, 14, Rgba{});
    utassert(inherits->style.fontFamily == courier);
    utassert(plain->style.fontFamily == 0);

    uint16_t mono = kFontMono;
    Size base = MeasureText(&win->paint, StrL("iiii"), 14, 0, false, mono);
    utassert(base.w > 0);
#if !GPUI_OS_WASM
    Size missing =
        MeasureText(&win->paint, StrL("iiii"), 14, 0, false,
                    (uint16_t)(mono | FontFamilyBits(FontFamilyIntern(
                                          StrL("NoSuchFamilyForGpuiTests")))));
    utassertnear(missing.w, base.w);
#endif
#if GPUI_OS_WINDOWS
    // Courier New ships with Windows and advances 0.6 em where Consolas
    // advances 0.55, so the family is what moves the run.
    Size named = MeasureText(&win->paint, StrL("iiii"), 14, 0, false,
                             (uint16_t)(mono | FontFamilyBits(courier)));
    utassert(named.w > base.w + 1.f);
    utassert(inherits->w > plain->w + 1.f);
#endif

    ArenaDelete(a);
    delete win;
    PaintAppFree(app.paint);
    app.paint = nullptr;
}

// theme/mod.rs an_app_font_named_after_init_is_not_probed.
static void AnAppFontNamedAfterInitIsNotProbed() {
    App* app = TestAppNew();
    component::Init(app);
    utassert(StrEq(ThemeNow(app).fontFamily, StrL(".SystemUIFont")));
    ThemeUpdate(app, [](Theme* theme) {
        theme->fontFamily = StrL("Noto Sans");
        theme->monoFontFamily = StrL("My Embedded Mono");
    });
    TestRunUntilParked(app);
    utassert(StrEq(ThemeNow(app).fontFamily, StrL("Noto Sans")));
    utassert(StrEq(ThemeNow(app).monoFontFamily, StrL("My Embedded Mono")));
    TestAppFree(app);
}

void TestThemeFont() {
    TestSuite("theme_font");
    AFontFamilyIsInternedCascadesAndShapes();
    KeepsTheSystemFontWhenItResolvesToItself();
    NamesTheInstalledFamilyTheSystemFontFellBackTo();
    KeepsAFamilyWithABoldFace();
    PassesOverAFamilyWithoutABoldFace();
    KeepsTheFamilyWhenNoAlternateHasABoldFace();
    KeepsTheSystemFontWhenNothingResolves();
    NoFontCanResolveWithoutATextSystem();
#if GPUI_OS_WINDOWS || GPUI_OS_LINUX || GPUI_OS_MAC
    FontFamilyResolutionMatchesTheDesktopList();
#endif
    AnAppFontNamedAfterInitIsNotProbed();
}
