/* The theme registry, against crates/ui/src/theme/{color,schema,registry}.rs */

#include "Test.h"

// offsetof, for the token table below. MSVC and libc++ hand it over through
// one of the headers base.h already pulls in; libstdc++ does not, so gcc
// wants it named.
#include <stddef.h>
#include <stdio.h>

static Rgba Parsed(const char* s) {
    Rgba c = {};
    utassert(ThemeParseColor(Str(s), &c));
    return c;
}

static bool Is(Rgba c, uint32_t rgb, uint8_t a = 255) {
    return c.r == ((rgb >> 16) & 0xff) && c.g == ((rgb >> 8) & 0xff) &&
           c.b == (rgb & 0xff) && c.a == a;
}

// try_parse_color: the whole grammar a theme file writes a colour in.
static void AColourIsAHexOrAName() {
    utassert(Is(Parsed("#ff8800"), 0xff8800));
    utassert(Is(Parsed("#f80"), 0xff8800));
    // The short forms double each digit, so #f80c is the same as #ff8800cc.
    utassert(Is(Parsed("#f80c"), 0xff8800, 0xcc));
    utassert(Is(Parsed("#ff880080"), 0xff8800, 0x80));
    utassert(Is(Parsed("white"), 0xffffff));
    utassert(Is(Parsed("black"), 0x000000));
    // A name with no scale is the 500 column.
    utassert(Is(Parsed("neutral-500"), 0x737373));
    utassert(Is(Parsed("neutral"), 0x737373));
    utassert(Is(Parsed("neutral-200"), 0xe5e5e5));
    // And a scale no hue carries falls back to 500 rather than failing.
    utassert(Is(Parsed("neutral-123"), 0x737373));
    // Slate, zinc and stone have scales but no ColorName.
    utassert(RgbaEq(Parsed("zinc-800"), Parsed("#27272a")));
    utassert(RgbaEq(Parsed("slate"), Parsed("slate-500")));
    utassert(RgbaEq(Parsed("slate-500"), Parsed("#64748b")));
    utassert(
        RgbaEq(Parsed("stone-300/50"), RgbaOpacity(Parsed("stone-300"), 0.5f)));
    // `/percent` is the alpha, out of a hundred. 50% is 127 rather than 128:
    // Rust holds the alpha as 0.5 and truncates when it makes a byte of it,
    // and so does this.
    utassert(Is(Parsed("red-500/50"), 0xef4444, 127));

    Rgba c = {};
    utassert(!ThemeParseColor(StrL("nosuchcolour-500"), &c));
    utassert(!ThemeParseColor(StrL("#12345"), &c));
    // color.rs test_parse_hex_rejects_non_hex_digits.
    utassert(!ThemeParseColor(StrL("#+f+f+f"), &c));
    utassert(!ThemeParseColor(StrL("#ff00+f"), &c));
    utassert(!ThemeParseColor(StrL("#a\xc3\xa9"
                                   "aaa"),
                              &c));
    utassert(!ThemeParseColor(StrL("#a\xc3\xa9"
                                   "aaaaa"),
                              &c));
    utassert(!ThemeParseColor(StrL(""), &c));
    // An opacity over a hundred is an error, not a clamp.
    utassert(!ThemeParseColor(StrL("red-500/140"), &c));
}

// color.rs try_parse_color_rejects_a_scale_or_opacity_that_is_not_a_number.
static void AScaleOrOpacityThatIsNotANumberIsAnError() {
    // A typo must not turn into an opaque 500 shade.
    const char* bad[] = {"red/abc", "red-500/5O", "red-5OO", "red-5OO/50",
                         "red-",    "red/",       "red/-10", "red/101",
                         "red/ 50", "red/0x10",   "red-+"};
    Rgba c = {};
    for (const char* text : bad) {
        utassert(!ThemeParseColor(Str(text), &c));
    }
    utassert(RgbaEq(Parsed("red/0"), RgbaOpacity(Parsed("red-500"), 0)));
    utassert(RgbaEq(Parsed("red/100"), Parsed("red-500")));
}

// The embedded default-theme.json is what the registry starts with, and its
// two entries are the pair every other theme is resolved against.
static void TheDefaultsAreInTheTable() {
    App app;
    utassert(ThemeRegistryCount(&app) >= 2);
    const ThemeConfig* light = ThemeRegistryFind(&app, StrL("Default Light"));
    const ThemeConfig* dark = ThemeRegistryFind(&app, StrL("Default Dark"));
    utassert(light && dark);
    utassert(light->isDefault && dark->isDefault);
    utassert(light->mode == ThemeMode::Light);
    utassert(dark->mode == ThemeMode::Dark);
    utassert(light->colors && dark->colors);
    // sorted_themes puts the defaults first and light before dark.
    utassert(ThemeRegistryAt(&app, 0) == light);
    utassert(ThemeRegistryAt(&app, 1) == dark);
    utassert(ThemeRegistryFind(&app, StrL("No Such Theme")) == nullptr);
    AppGlobalClear(&app);
}

// wasm_stub.rs editor_keys_match_the_theme_format. The dotted editor
// keys on the default themes are hex, and a name that is not there is not.
static void EditorKeysMatchTheThemeFormat() {
    App app;
    const ThemeConfig* light = ThemeRegistryFind(&app, StrL("Default Light"));
    const ThemeConfig* dark = ThemeRegistryFind(&app, StrL("Default Dark"));
    Rgba c = {};
    utassert(ThemeHighlightColor(light, "editor.background", &c));
    utassert(c.r == 255 && c.g == 255 && c.b == 255 && c.a == 255);
    utassert(ThemeHighlightColor(light, "editor.foreground", &c));
    utassert(c.r == 0 && c.g == 0 && c.b == 0 && c.a == 255);
    utassert(ThemeHighlightColor(light, "editor.active_line.background", &c));
    utassert(c.r == 0xF5 && c.g == 0xF5 && c.b == 0xF5 && c.a == 255);
    utassert(ThemeHighlightColor(light, "editor.line_number", &c));
    utassert(c.r == 0x92 && c.g == 0x92 && c.b == 0x92);
    utassert(ThemeHighlightColor(light, "editor.active_line_number", &c));
    utassert(c.r == 0 && c.g == 0 && c.b == 0);
    utassert(ThemeHighlightColor(light, "editor.invisible", &c));
    utassert(c.r == 0x73 && c.g == 0x73 && c.b == 0x73 && c.a == 0x66);
    utassert(ThemeHighlightColor(dark, "editor.background", &c));
    utassert(c.r == 0x0a && c.g == 0x0a && c.b == 0x0a && c.a == 255);
    utassert(ThemeHighlightColor(dark, "editor.active_line.background", &c));
    utassert(c.r == 0x17 && c.g == 0x17 && c.b == 0x17);
    utassert(!ThemeHighlightColor(light, "editor.not_a_key", &c));
    utassert(!ThemeHighlightColor(nullptr, "editor.background", &c));
    AppGlobalClear(&app);
}

// theme/mod.rs a_config_without_highlight_uses_the_defaults_of_its_mode: not
// the editor colors of the theme before it.
static void AConfigWithoutHighlightUsesTheDefaultsOfItsMode() {
    App app;
    const ThemeMode modes[] = {ThemeMode::Dark, ThemeMode::Light};
    const char* names[] = {"dark", "light"};
    const char* defaults[] = {"Default Dark", "Default Light"};
    for (int i = 0; i < 2; i++) {
        Str doc =
            fmt("{\"name\":\"P\",\"themes\":["
                "{\"name\":\"Styled %s\",\"mode\":\"%s\",\"colors\":{},"
                "\"highlight\":{\"editor.background\":\"#123456\"}},"
                "{\"name\":\"Plain %s\",\"mode\":\"%s\",\"colors\":{}}]}",
                Str(names[i]), Str(names[i]), Str(names[i]), Str(names[i]));
        utassert(ThemeRegistryLoadStr(&app, doc) == 2);
        utassert(ThemeRegistryApply(&app, fmt("Styled %s", Str(names[i]))));
        Rgba c = {};
        utassert(ThemeHighlightColor(ThemeHighlightConfig(&app, modes[i]),
                                     "editor.background", &c));
        utassert(Is(c, 0x123456));
        utassert(ThemeRegistryApply(&app, fmt("Plain %s", Str(names[i]))));
        utassert(ThemeHighlightConfig(&app, modes[i]) ==
                 ThemeRegistryFind(&app, Str(defaults[i])));
    }
    AppGlobalClear(&app);
}

// Resolving the file the hardcoded palette was transcribed from has to give
// the hardcoded palette back. That is the whole point of reading the file:
// the two cannot drift without this failing.
static void TheDefaultThemeResolvesToTheDefaultPalette() {
    App app;
    struct Token {
        const char* name;
        size_t off;
    };
#define TOK(f)                 \
    {                          \
        #f, offsetof(Theme, f) \
    }
    static const Token kTokens[] = {
        TOK(background),
        TOK(foreground),
        TOK(border),
        TOK(mutedFg),
        TOK(inputBorder),
        TOK(inputBg),
        TOK(ring),
        TOK(caret),
        TOK(selection),
        TOK(dragBorder),
        TOK(chart1),
        TOK(chart2),
        TOK(chart3),
        TOK(chart4),
        TOK(chart5),
        TOK(chartBullish),
        TOK(chartBearish),
        TOK(chartGrid),
        TOK(titleBar),
        TOK(titleBarBorder),
        TOK(tabBar),
        TOK(tabActiveBg),
        TOK(tabActiveFg),
        TOK(tabFg),
        TOK(tableBg),
        TOK(tableHead),
        TOK(tableHeadFg),
        TOK(tableRowBorder),
        TOK(tableEven),
        TOK(listActive),
        TOK(listActiveBorder),
        TOK(tableActive),
        TOK(tableActiveBorder),
        TOK(progress),
        TOK(red),
        TOK(green),
        TOK(blue),
        TOK(yellow),
        TOK(cyan),
        TOK(magenta),
        TOK(danger),
        TOK(dangerFg),
        TOK(secondaryHover),
        TOK(secondaryActive),
        TOK(secondaryFg),
        TOK(secondary),
        TOK(muted),
        TOK(accent),
        TOK(primary),
        TOK(primaryFg),
        TOK(sidebar),
        TOK(sidebarFg),
        TOK(sidebarPrimary),
        TOK(sidebarPrimaryFg),
        TOK(sidebarAccent),
        TOK(sidebarAccentFg),
        TOK(sidebarBorder),
        TOK(scrollbarThumb),
        TOK(info),
        TOK(infoFg),
        TOK(success),
        TOK(successFg),
        TOK(warning),
        TOK(warningFg),
        TOK(skeleton),
        TOK(overlay),
        TOK(groupBox),
        TOK(groupBoxFg),
        TOK(descListLabel),
        TOK(descListLabelFg),
        TOK(sliderBar),
    };
#undef TOK

    const char* names[2] = {"Default Light", "Default Dark"};
    const Theme* bases[2] = {&ThemeDefaultLight(), &ThemeDefaultDark()};
    for (int m = 0; m < 2; m++) {
        const ThemeConfig* cfg = ThemeRegistryFind(&app, Str(names[m]));
        utassert(cfg != nullptr);
        if (!cfg) {
            continue;
        }
        Theme got = {};
        ThemeConfigResolve(&got, cfg, *bases[m]);
        for (size_t i = 0; i < sizeof(kTokens) / sizeof(kTokens[0]); i++) {
            Rgba a = *(const Rgba*)((const char*)&got + kTokens[i].off);
            Rgba b = *(const Rgba*)((const char*)bases[m] + kTokens[i].off);
            bool same = a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
            if (!same) {
                printf(
                    "  theme drift %s.%s: file %02x%02x%02x%02x, "
                    "hardcoded %02x%02x%02x%02x\n",
                    names[m], kTokens[i].name, a.r, a.g, a.b, a.a, b.r, b.g,
                    b.b, b.a);
            }
            utassert(same);
        }
    }
    AppGlobalClear(&app);
}

// try_parse_background: everything above, and a two-stop linear-gradient.
// The two cases here are upstream's own tests in color.rs.
static Background Bg(const char* str) {
    Background b;
    utassert(ThemeParseBackground(Str(str), &b));
    return b;
}

static void ABackgroundIsAColourOrAGradient() {
    // A plain colour is a solid fill and nothing more.
    Background solid = Bg("#4F46E5");
    utassert(BackgroundIsSolid(solid) && Is(solid.color, 0x4f46e5));

    // test_try_parse_background_linear_gradient
    Background g = Bg("linear-gradient(135deg, #4F46E5, #06B6D4)");
    utassert(g.gradient);
    utassertnear(g.angle, 135.f);
    utassert(Is(g.from.color, 0x4f46e5));
    utassertnear(g.from.percentage, 0.f);
    utassert(Is(g.to.color, 0x06b6d4));
    utassertnear(g.to.percentage, 1.f);
    // try_parse_theme_color: the flat colour is the first stop.
    utassert(Is(g.color, 0x4f46e5));

    // test_try_parse_background_linear_gradient_direction_and_stops
    Background d = Bg("linear-gradient(to right, red-500 25%, blue-600 75%)");
    utassertnear(d.angle, 90.f);
    utassert(Is(d.from.color, 0xef4444));
    utassertnear(d.from.percentage, 0.25f);
    utassert(Is(d.to.color, 0x2563eb));
    utassertnear(d.to.percentage, 0.75f);

    // Two stops and no angle is `to bottom`, which is 180.
    utassertnear(Bg("linear-gradient(#fff, #000)").angle, 180.f);
    // The eight directions, and a negative angle wrapping the way
    // rem_euclid(360) does.
    utassertnear(Bg("linear-gradient(to top, #fff, #000)").angle, 0.f);
    utassertnear(Bg("linear-gradient(to bottom left, #fff, #000)").angle,
                 225.f);
    utassertnear(Bg("linear-gradient(-90deg, #fff, #000)").angle, 270.f);
    // Case and spacing are the file's business, not the parser's.
    utassertnear(Bg("  LINEAR-GRADIENT( TO RIGHT , #fff , #000 )").angle, 90.f);

    // What the grammar refuses, which is what leaves a token on its fallback.
    Background junk;
    utassert(!ThemeParseBackground(StrL("linear-gradient(#fff)"), &junk));
    utassert(!ThemeParseBackground(StrL("linear-gradient(#fff, #000, #123)"),
                                   &junk));
    utassert(!ThemeParseBackground(StrL("linear-gradient(9turn, #fff, #000)"),
                                   &junk));
    utassert(!ThemeParseBackground(StrL("linear-gradient(to sideways, a, b)"),
                                   &junk));
    utassert(!ThemeParseBackground(StrL("linear-gradient(#fff, notacolour)"),
                                   &junk));
    utassert(!ThemeParseBackground(StrL("radial-gradient(#fff, #000)"), &junk));

    // color.rs gradients_require_finite_angles_and_stops.
    const char* notFinite[] = {
        "linear-gradient(NaNdeg, black, white)",
        "linear-gradient(1e99deg, black, white)",
        "linear-gradient(-1e99deg, black, white)",
        "linear-gradient(black NaN%, white)",
        "linear-gradient(black, white inf%)",
        "linear-gradient(black, white -inf%)",
    };
    for (const char* input : notFinite) {
        utassert(!ThemeParseBackground(Str(input), &junk));
    }
    utassert(ThemeParseBackground(
        StrL("linear-gradient(-45deg, black 10%, white)"), &junk));
}

// apply_background_color!: the token carries the gradient, the flat field
// beside it carries its first stop, and a token nobody named falls back
// through the same chain the colours do.
static void AGradientReachesTheTokenAndItsFallbacks() {
    App app;
    const char* doc =
        "{ \"name\": \"grad-set\", \"themes\": [ { \"name\": \"Grad\", "
        "\"mode\": \"light\", \"colors\": { "
        "\"primary.background\": \"linear-gradient(180deg, #1E293B, "
        "#0F172A)\", "
        "\"title_bar.background\": \"linear-gradient(to right, #FFFFFF, "
        "#F8FAFC)\", "
        "\"list.active.background\": \"#FF0000\", "
        "\"table.active.background\": \"linear-gradient(#BFDBFE33, #3B82F6)\", "
        "\"selection.background\": \"linear-gradient(180deg, #3B82F600, "
        "#3B82F6)\" "
        "} } ] }";
    utassert(ThemeRegistryLoadStr(&app, Str(doc)) >= 1);
    const ThemeConfig* cfg = ThemeRegistryFind(&app, StrL("Grad"));
    utassert(cfg != nullptr);

    Theme t = {};
    ThemeConfigResolve(&t, cfg, ThemeDefaultLight());

    // The gradient lands on the token; the flat field is its first stop, so
    // code that wants one colour still gets a sensible one.
    utassert(t.tokens.primary.gradient);
    utassert(Is(t.tokens.primary.from.color, 0x1e293b));
    utassert(Is(t.tokens.primary.to.color, 0x0f172a));
    utassert(Is(t.primary, 0x1e293b));
    utassertnear(t.tokens.titleBar.angle, 90.f);

    // A token the file leaves out falls back through the chain, gradient and
    // all: progress.bar and the sidebar's primary both fall back to primary.
    utassert(t.tokens.progress.gradient);
    utassert(Is(t.tokens.progress.to.color, 0x0f172a));
    utassert(t.tokens.sidebarPrimary.gradient);
    // status_bar falls back to the title bar, which the file did name.
    utassertnear(t.tokens.statusBar.angle, 90.f);
    utassert(t.tokens.statusBar.gradient);

    // And one nobody touched is simply its flat colour.
    utassert(!t.tokens.tableHead.gradient);
    utassert(Is(t.tokens.tableHead.color,
                (uint32_t)((t.tableHead.r << 16) | (t.tableHead.g << 8) |
                           t.tableHead.b),
                t.tableHead.a));

    // Row highlights stay translucent. An explicit selection keeps both stops.
    utassert(Is(t.listActive, 0xff0000, 0x33));
    utassert(Is(t.tokens.tableActive.from.color, 0xbfdbfe, 0x33));
    utassert(Is(t.tokens.tableActive.to.color, 0x3b82f6, 0x33));
    utassert(t.tokens.selection.gradient);
    utassert(Is(t.selection, 0x3b82f6, 0));
    utassert(Is(t.tokens.selection.from.color, 0x3b82f6, 0));
    utassert(Is(t.tokens.selection.to.color, 0x3b82f6));
    AppGlobalClear(&app);
}

// theme/schema.rs test_selection_alpha_is_kept_and_only_the_fallback_is_capped.
static void SelectionAlphaIsKeptAndOnlyTheFallbackIsCapped() {
    App app;
    const char* doc =
        "{\"name\":\"Selection\",\"themes\":["
        "{\"name\":\"Explicit\",\"mode\":\"light\",\"colors\":{"
        "\"selection.background\":\"#b3d4ff\"}},"
        "{\"name\":\"Derived\",\"mode\":\"light\",\"colors\":{"
        "\"primary.background\":\"#b3d4ff\"}},"
        "{\"name\":\"Invalid\",\"mode\":\"light\",\"colors\":{"
        "\"primary.background\":\"#b3d4ff\",\"selection.background\":"
        "\"invalid\"}}]}";
    utassert(ThemeRegistryLoadStr(&app, Str(doc)) == 3);
    const struct {
        const char* name;
        uint8_t alpha;
    } cases[] = {{"Explicit", 0xff}, {"Derived", 0x4c}, {"Invalid", 0x4c}};
    for (const auto& test : cases) {
        const ThemeConfig* cfg = ThemeRegistryFind(&app, Str(test.name));
        utassert(cfg);
        Theme t = {};
        ThemeConfigResolve(&t, cfg, ThemeDefaultLight());
        utassert(Is(t.selection, 0xb3d4ff, test.alpha));
        utassert(Is(t.tokens.selection.color, 0xb3d4ff, test.alpha));
    }
    AppGlobalClear(&app);
}

// is_explicit, which the theme viewer's `Inherited Colors` toggle is the
// other side of: whether the file names this token itself or leaves it to
// the fallback chain. Rust builds the set from the config struct the file
// deserialized into, so an alias counts under the name schema.rs renamed it
// to; the registry keeps the parsed `colors` object and asks it the same
// question.
static void AConfigKnowsWhichKeysItsFileNamed() {
    App app;
    const char* doc =
        "{ \"name\": \"named-set\", \"themes\": [ { \"name\": \"Named\", "
        "\"mode\": \"light\", \"colors\": { "
        "\"primary\": \"#1E293B\", "
        "\"button.primary.hover.background\": \"#334155\", "
        "\"selection.background\": \"#1D4ED8\" "
        "} } ] }";
    utassert(ThemeRegistryLoadStr(&app, Str(doc)) >= 1);
    const ThemeConfig* cfg = ThemeRegistryFind(&app, StrL("Named"));
    utassert(cfg != nullptr);

    // Named by the file, and so shown whether or not the toggle is on.
    utassert(ThemeConfigNames(cfg, "primary"));
    utassert(ThemeConfigNames(cfg, "button.primary.hover.background"));
    utassert(ThemeConfigNames(cfg, "selection.background"));
    // Not named: these come out of the chain, and are the rows the toggle
    // hides. `primary.hover.background` is the one worth pinning — the file
    // named the *button's* hover and not the semantic one behind it, and the
    // two are separate keys.
    utassert(!ThemeConfigNames(cfg, "primary.hover.background"));
    utassert(!ThemeConfigNames(cfg, "background"));
    utassert(!ThemeConfigNames(cfg, "title_bar.background"));
    // A key no schema has is named by nothing.
    utassert(!ThemeConfigNames(cfg, "not.a.token"));
    // And a null config names nothing rather than crashing, which is what the
    // viewer holds before a theme has been picked.
    utassert(!ThemeConfigNames(nullptr, "primary"));
    AppGlobalClear(&app);
}

static void RegistriesAreIsolatedPerApplication() {
    App first;
    App second;
    const char* doc =
        "{\"themes\":[{\"name\":\"Only First\",\"mode\":\"light\"}]}";
    utassert(ThemeRegistryLoadStr(&first, Str(doc)) == 1);
    utassert(ThemeRegistryFind(&first, StrL("Only First")) != nullptr);
    utassert(ThemeRegistryFind(&second, StrL("Only First")) == nullptr);
    utassert(ThemeRegistryCount(&first) == ThemeRegistryCount(&second) + 1);
    AppGlobalClear(&first);
    AppGlobalClear(&second);
}

// A reload keeps nothing it replaced. The documents are parsed into a fresh
// arena and the replaced one is freed, so reading the same themes again
// costs the same memory however many times it happens; and the strings a
// theme hands out are interned for the App's life, so a name read before a
// reload is the same string after it rather than a pointer into a freed
// document.
static void AReloadKeepsNothingItReplaced() {
    App app;
    ThemeRegistry* r = ThemeRegistry::Global(&app);
    Str light = ThemeRegistryActive(&app, ThemeMode::Light);
    utassert(len(light) > 0);
    ThemeRegistryReload(&app);
    uint64_t docs = ArenaUsed(r->arena);
    uint64_t names = ArenaUsed(r->names);
    for (int i = 0; i < 5; i++) {
        Arena* replaced = r->arena;
        ThemeRegistryReload(&app);
        utassert(r->arena != replaced);
        utassert(ArenaUsed(r->arena) == docs);
        utassert(ArenaUsed(r->names) == names);
    }
    utassert(ThemeRegistryActive(&app, ThemeMode::Light).s == light.s);
    const ThemeConfig* cfg = ThemeRegistryFind(&app, light);
    utassert(cfg && cfg->name.s == light.s);
    AppGlobalClear(&app);
}

static void SourceRegistryAndConfigSettingsAreRetained() {
    App app;
    utassert(ThemeLight(&app).windowRadius == 0);
    const char* doc =
        "{\"themes\":[{\"name\":\"Metrics\",\"mode\":\"light\","
        "\"font.size\":18,\"font.family\":\"Inter\","
        "\"mono_font.family\":\"Cascadia Mono\","
        "\"mono_font.size\":14,\"radius\":9,\"window.radius\":10,"
        "\"shadow\":false,"
        "\"colors\":{\"primary.background\":\"#123456\"}}]}";
    Arena* arena = ArenaNew();
    JsonValue* parsed = JsonParse(arena, Str(doc));
    ThemeSetConfig set;
    utassert(ThemeSetConfigParse(parsed, &set) && set.Count() == 1);
    utassert(ThemeRegistryLoadStr(&app, Str(doc)) == 1);
    ThemeRegistry* registry = ThemeRegistry::Global(&app);
    const ThemeRegistry* read = ThemeRegistry::Global((const App*)&app);
    utassert(registry && read == registry &&
             registry->Count() == ThemeRegistryCount(&app));
    const ThemeConfig* config = ThemeRegistryFind(&app, StrL("Metrics"));
    utassert(config && config->colors && config->fontSize == 18.f &&
             StrEqI(config->fontFamily, "Inter") &&
             StrEqI(config->monoFontFamily, "Cascadia Mono") &&
             config->monoFontSize == 14.f && config->windowRadius == 10.f &&
             config->hasShadow && !config->shadow);
    utassert(ThemeRegistryApply(&app, config));
    const Theme& theme = ThemeLight(&app);
    utassert(theme.mode == ThemeMode::Light && theme.fontSize == 18.f &&
             StrEqI(theme.fontFamily, "Inter") &&
             StrEqI(theme.monoFontFamily, "Cascadia Mono") &&
             theme.monoFontSize == 14.f && theme.radius == 9.f &&
             theme.radiusLg == 11.f && theme.windowRadius == 10.f &&
             !theme.shadow);
    SemanticThemeTokens tokens = ThemeSemanticTokens(theme);
    utassert(len(tokens.shadow.sm) == 0 && len(tokens.shadow.md) == 0 &&
             len(tokens.shadow.lg) == 0);
    utassert(StrEqI(tokens.typography.sans, "Inter") &&
             tokens.typography.md.size == 18.f &&
             tokens.typography.monoMd.size == 14.f);
    ArenaDelete(arena);
    AppGlobalClear(&app);
}

static void ApplyConfigReadsTheChartColors() {
    App app;
    const char* doc =
        "{\"themes\":[{\"name\":\"Palette\",\"mode\":\"light\","
        "\"colors\":{\"chart.1\":\"#111111\",\"chart.2\":\"not a color\","
        "\"chart.3\":\"#333333\",\"chart.bullish\":\"#00ff00\","
        "\"chart.bearish\":\"#ff0000\",\"chart.grid\":\"#eeeeee\"}}]}";
    utassert(ThemeRegistryLoadStr(&app, Str(doc)) == 1);
    const ThemeConfig* config = ThemeRegistryFind(&app, StrL("Palette"));
    utassert(config && ThemeRegistryApply(&app, config));
    const Theme& theme = ThemeLight(&app);
    utassert(theme.chart1.r == 0x11 && theme.chart1.g == 0x11 &&
             theme.chart1.b == 0x11);
    Rgba chart2 = RgbaLighten(theme.blue, 0.2f);
    utassert(theme.chart2.r == chart2.r && theme.chart2.g == chart2.g &&
             theme.chart2.b == chart2.b);
    utassert(theme.chart3.r == 0x33 && theme.chart3.g == 0x33 &&
             theme.chart3.b == 0x33);
    Rgba chart4 = RgbaDarken(theme.blue, 0.2f);
    utassert(theme.chart4.r == chart4.r && theme.chart4.g == chart4.g &&
             theme.chart4.b == chart4.b);
    utassert(theme.chartBullish.r == 0 && theme.chartBullish.g == 255 &&
             theme.chartBullish.b == 0);
    utassert(theme.chartBearish.r == 255 && theme.chartBearish.g == 0 &&
             theme.chartBearish.b == 0);
    utassert(theme.chartGrid.r == 0xee && theme.chartGrid.g == 0xee &&
             theme.chartGrid.b == 0xee && theme.chartGrid.a == 0xff);

    // A theme that leaves chart.grid out falls back to border at 60%.
    const char* bare =
        "{\"themes\":[{\"name\":\"Bare\",\"mode\":\"light\","
        "\"colors\":{}}]}";
    utassert(ThemeRegistryLoadStr(&app, Str(bare)) == 1);
    const ThemeConfig* bareConfig = ThemeRegistryFind(&app, StrL("Bare"));
    utassert(bareConfig && ThemeRegistryApply(&app, bareConfig));
    const Theme& fallback = ThemeLight(&app);
    Rgba grid = RgbaOpacity(fallback.border, 0.6f);
    utassert(fallback.chartGrid.r == grid.r && fallback.chartGrid.g == grid.g &&
             fallback.chartGrid.b == grid.b && fallback.chartGrid.a == grid.a);
    AppGlobalClear(&app);
}

// \u2500\u2500\u2500 watch_dir
// \u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500

// Rust's watcher sends into a one-slot channel with try_send, so a burst of
// events is one reload; these stand in for the OS with DirWatchSignal.
static int gWatchCalls = 0;
static DirWatchId gWatchResignal = 0;

static void CountWatchCall() {
    gWatchCalls++;
    // An event that lands while the reload runs is one more reload.
    if (gWatchResignal) {
        DirWatchId id = gWatchResignal;
        gWatchResignal = 0;
        DirWatchSignal(id);
        DirWatchSignal(id);
    }
}

static void ABurstOfChangesIsOneReload() {
    // A stack App does not go through AppNew, which is what names the main
    // thread; nothing is delivered until something has.
    ExecInit();
    ExecDrain();
    gWatchCalls = 0;
    int before = DirWatchCount();
    DirWatchId id = DirWatchAdd(MkFunc0Void(CountWatchCall));
    utassert(id != 0 && DirWatchCount() == before + 1);

    // Delivered on the main thread, when the queue is drained, and once.
    DirWatchSignal(id);
    DirWatchSignal(id);
    DirWatchSignal(id);
    utassert(gWatchCalls == 0);
    utassert(ExecQueued() == 1);
    ExecDrain();
    utassert(gWatchCalls == 1);

    // The slot is empty again once the call has started.
    gWatchResignal = id;
    DirWatchSignal(id);
    ExecDrain();
    utassert(gWatchCalls == 2);
    utassert(ExecQueued() == 1);
    ExecDrain();
    utassert(gWatchCalls == 3);

    // A stop drops a call already queued, and later signals go nowhere.
    DirWatchSignal(id);
    DirWatchStop(id);
    ExecDrain();
    utassert(gWatchCalls == 3);
    DirWatchSignal(id);
    utassert(ExecQueued() == 0);
    utassert(DirWatchCount() == before);
    // 0 and unknown handles are ignored.
    DirWatchStop(0);
    DirWatchStop(id);
    DirWatchSignal(0);
    utassert(ExecQueued() == 0);
}

// A folder of its own under the system temp directory, named after the
// process so two test runs sharing that directory never see each other's
// files. It is made by the watch (Rust's create_dir_all) and removed by
// WatchTempDirDrop afterwards.
static const char kWatchSep = GPUI_OS_WINDOWS ? '\\' : '/';

static Str WatchTempDir(const char* leaf) {
    const char* names[] = {"TMPDIR", "TEMP", "TMP"};
    for (int i = 0; i < 3; i++) {
        const char* value = getenv(names[i]);
        if (value && *value) {
            return StrDup(fmt("%s%c%s-%llu", Str(value), kWatchSep, Str(leaf),
                              (unsigned long long)PlatProcessId()));
        }
    }
    return StrDup(
        fmt("/tmp/%s-%llu", Str(leaf), (unsigned long long)PlatProcessId()));
}

static void WatchTempDirDrop(Str dir) {
    gpui::shell::DependencyRemoveTree(dir);
    StrFree(dir);
}

static bool WriteTheme(Str dir, const char* file, const char* json) {
    TempStr path = fmt("%s%c%s", dir, kWatchSep, Str(file));
    FILE* f = PlatFileOpen(path, "wb");
    if (!f) {
        return false;
    }
    size_t n = strlen(json);
    bool ok = fwrite(json, 1, n, f) == n;
    return fclose(f) == 0 && ok;
}

static void RemoveTheme(Str dir, const char* file) {
    TempStr path = fmt("%s%c%s", dir, kWatchSep, Str(file));
    PlatFileRemove(path);
}

static const char* WatchedLight(const char* bg) {
    return fmt("{\"themes\":[{\"name\":\"Watched Light\",\"mode\":\"light\","
               "\"colors\":{\"background\":\"%s\"}}]}",
               Str(bg))
        .s;
}

static const char* WatchedDark(const char* bg) {
    return fmt("{\"themes\":[{\"name\":\"Watched Dark\",\"mode\":\"dark\","
               "\"colors\":{\"background\":\"%s\"}}]}",
               Str(bg))
        .s;
}

static int gOnLoadCalls = 0;
static void CountOnLoad() {
    gOnLoadCalls++;
}

// theme/registry.rs
// reload_says_which_file_each_theme_came_from_and_which_did_not_load.
static void ReloadSaysWhichFileEachThemeCameFromAndWhichDidNotLoad() {
#if !GPUI_OS_WASM
    App app;
    Str dir = WatchTempDir("gpui-kit-themes");
    gpui::shell::DependencyRemoveTree(dir);
    bool created = gpui::shell::DependencyMakeDirectories(dir, nullptr);
    utassert(created);
    if (!created) {
        StrFree(dir);
        return;
    }
    // The scan must reach theme files beyond the old 128-entry limit.
    for (int i = 0; i < 128; i++) {
        utassert(WriteTheme(dir, fmt("a-%03d.txt", i).s, ""));
    }
    const char* ocean =
        "{\"name\": \"Ocean\", \"themes\": [{\"name\": \"Ocean Dark\", "
        "\"mode\": \"dark\", \"colors\": {}}]}";
    utassert(WriteTheme(dir, "ocean.json", ocean));
    utassert(WriteTheme(dir, "broken.json", "{ not json"));
    ThemeRegistryLoadDir(&app, dir);
    ThemeRegistryReload(&app);

    const ThemeRegistry* registry = ThemeRegistry::Global(&app);
    Str good = fmt("%s%cocean.json", dir, kWatchSep);
    Str bad = fmt("%s%cbroken.json", dir, kWatchSep);
    utassert(StrEq(registry->ThemePath(StrL("Ocean Dark")), good));
    utassert(!registry->ThemePath(StrL("Default Dark")).s);
    const auto& failures = registry->FailedFiles();
    utassert(len(failures) == 1 && StrEq(failures[0].path, bad) &&
             len(failures[0].message) > 0);

    utassert(ThemeRegistryLoadStr(
                 &app, StrL("{\"themes\":[{\"name\":\"From String\"}]}")) == 1);
    utassert(!registry->ThemePath(StrL("From String")).s);
    RemoveTheme(dir, "broken.json");
    // A file whose contents cannot be read as UTF-8 is reported separately
    // from a malformed JSON document. Skip uppercase extensions as Rust does.
    utassert(WriteTheme(dir, "encoding.json", "\xff"));
    utassert(WriteTheme(dir, "ignored.JSON", "{ not json"));
    ThemeRegistryReload(&app);
    Str encoding = fmt("%s%cencoding.json", dir, kWatchSep);
    utassert(len(failures) == 1 && StrEq(failures[0].path, encoding) &&
             StrEq(failures[0].message, StrL("theme file is not UTF-8")));
    RemoveTheme(dir, "encoding.json");
    ThemeRegistryReload(&app);
    utassert(len(registry->FailedFiles()) == 0);
    utassert(StrEq(registry->ThemePath(StrL("Ocean Dark")), good));

    RemoveTheme(dir, "ocean.json");
    ThemeRegistryReload(&app);
    utassert(!registry->ThemePath(StrL("Ocean Dark")).s);
    WatchTempDirDrop(dir);
    AppGlobalClear(&app);
#endif
}

// registry.rs reload_keeps_the_themes_loaded_from_a_string.
static void ReloadKeepsTheThemesLoadedFromAString() {
#if !GPUI_OS_WASM
    App app;
    Str dir = WatchTempDir("gpui-kit-string-themes");
    gpui::shell::DependencyRemoveTree(dir);
    bool created = gpui::shell::DependencyMakeDirectories(dir, nullptr);
    utassert(created);
    if (!created) {
        StrFree(dir);
        return;
    }
    utassert(
        WriteTheme(dir, "ocean.json",
                   "{\"name\": \"Set\", \"themes\": [{\"name\": \"Ocean\", "
                   "\"mode\": \"dark\", \"colors\": {}}]}"));
    utassert(ThemeRegistryLoadStr(
                 &app, StrL("{\"name\": \"Set\", \"themes\": [{\"name\": "
                            "\"Built In\", \"mode\": \"dark\", \"colors\": "
                            "{\"background\": \"#123456\"}}]}")) == 1);
    utassert(ThemeRegistryLoadStr(
                 &app, StrL("{\"name\": \"Set\", \"themes\": [{\"name\": "
                            "\"Ocean\", \"mode\": \"light\", \"colors\": "
                            "{}}]}")) == 1);
    ThemeRegistryLoadDir(&app, dir);
    ThemeRegistryReload(&app);

    const ThemeRegistry* registry = ThemeRegistry::Global(&app);
    utassert(ThemeRegistryFind(&app, StrL("Built In")) != nullptr);
    utassert(!registry->ThemePath(StrL("Built In")).s);
    // The file wins over a string theme of the same name while it is there.
    utassert(StrEq(registry->ThemePath(StrL("Ocean")),
                   fmt("%s%cocean.json", dir, kWatchSep)));
    const ThemeConfig* ocean = ThemeRegistryFind(&app, StrL("Ocean"));
    utassert(ocean && ocean->mode == ThemeMode::Dark);

    RemoveTheme(dir, "ocean.json");
    ThemeRegistryReload(&app);
    const ThemeConfig* builtIn = ThemeRegistryFind(&app, StrL("Built In"));
    // Its colors still point into the document it came with.
    utassert(
        builtIn && builtIn->colors &&
        StrEq(JsonString(JsonGet(builtIn->colors, "background")), "#123456"));
    ocean = ThemeRegistryFind(&app, StrL("Ocean"));
    utassert(ocean && ocean->mode == ThemeMode::Light);
    WatchTempDirDrop(dir);
    AppGlobalClear(&app);
#endif
}

// reload_themes and the registry observer, driven directly: a file edited in
// the folder is read again and the installed theme is re-applied by name in
// both modes; a file that is gone drops out of the table and leaves the
// palette it had.
static void AReloadReappliesTheInstalledThemes() {
    App app;
    Str dir = WatchTempDir("gpui-theme-reload-test");
    // What an interrupted earlier run left behind.
    RemoveTheme(dir, "light.json");
    RemoveTheme(dir, "dark.json");
    gOnLoadCalls = 0;
    // The folder is made by the watch where there is one; elsewhere there is
    // no folder to write into, and nothing more to check here.
    bool watched = ThemeRegistryWatchDir(&app, dir, MkFunc0Void(CountOnLoad));
    utassert(gOnLoadCalls == 1);
    utassert(watched ==
             (bool)(GPUI_OS_WINDOWS || GPUI_OS_LINUX || GPUI_OS_MAC));
    if (!watched) {
        WatchTempDirDrop(dir);
        AppGlobalClear(&app);
        return;
    }
    utassert(WriteTheme(dir, "light.json", WatchedLight("#112233")));
    utassert(WriteTheme(dir, "dark.json", WatchedDark("#223344")));
    int defaults = ThemeRegistryCount(&app);
    utassert(ThemeRegistryReload(&app) == defaults + 2);

    utassert(ThemeRegistryApply(&app, StrL("Watched Dark")));
    utassert(ThemeRegistryApply(&app, StrL("Watched Light")));
    ThemeSet(&app, ThemeMode::Light);
    utassert(Is(ThemeLight(&app).background, 0x112233));
    utassert(Is(ThemeDark(&app).background, 0x223344));

    utassert(WriteTheme(dir, "light.json", WatchedLight("#445566")));
    utassert(WriteTheme(dir, "dark.json", WatchedDark("#556677")));
    utassert(ThemeRegistryReload(&app) == defaults + 2);
    utassert(ThemeGet(&app) == ThemeMode::Light);
    utassert(Is(ThemeNow(&app).background, 0x445566));
    // The mode not showing is re-resolved too, so switching shows the edit.
    utassert(Is(ThemeDark(&app).background, 0x556677));
    utassert(StrEq(ThemeRegistryActive(&app, ThemeMode::Light),
                   StrL("Watched Light")));
    // The same files again cost nothing more, and a name a caller kept
    // across the reload still reads.
    Str kept = ThemeRegistryActive(&app, ThemeMode::Light);
    ThemeRegistry* registry = ThemeRegistry::Global(&app);
    uint64_t docs = ArenaUsed(registry->arena);
    uint64_t names = ArenaUsed(registry->names);
    utassert(ThemeRegistryReload(&app) == defaults + 2);
    utassert(ArenaUsed(registry->arena) == docs);
    utassert(ArenaUsed(registry->names) == names);
    utassert(StrEq(kept, StrL("Watched Light")));

    RemoveTheme(dir, "light.json");
    RemoveTheme(dir, "dark.json");
    utassert(ThemeRegistryReload(&app) == defaults);
    utassert(!ThemeRegistryFind(&app, StrL("Watched Light")));
    utassert(Is(ThemeNow(&app).background, 0x445566));

    // Nothing the OS reported about those writes outlives the registry.
    AppGlobalClear(&app);
    ExecDrain();
    WatchTempDirDrop(dir);
}

// The real thing: a file written into the watched folder reaches the main
// thread as a reload, which re-applies the theme. Bounded: the queue is
// pumped for up to five seconds, which is two orders of magnitude more than
// ReadDirectoryChangesW, inotify, kqueue or FSEvents (50 ms latency) take.
// Every platform but wasm has a watcher.
static void AFileWrittenIntoTheFolderReloadsIt() {
#if !GPUI_OS_WASM
    ExecInit();
    App app;
    Str dir = WatchTempDir("gpui-theme-watch-test");
    RemoveTheme(dir, "light.json");
    utassert(ThemeRegistryWatchDir(&app, dir));
    utassert(WriteTheme(dir, "light.json", WatchedLight("#101010")));
    const int waitMs = 5000;
    for (int t = 0;
         t < waitMs && !ThemeRegistryFind(&app, StrL("Watched Light"));
         t += 10) {
        ExecDrain();
        PlatSleepMs(10);
    }
    utassert(ThemeRegistryApply(&app, StrL("Watched Light")));
    ThemeSet(&app, ThemeMode::Light);
    utassert(Is(ThemeNow(&app).background, 0x101010));

    utassert(WriteTheme(dir, "light.json", WatchedLight("#202020")));
    for (int t = 0; t < waitMs && !Is(ThemeNow(&app).background, 0x202020);
         t += 10) {
        ExecDrain();
        PlatSleepMs(10);
    }
    utassert(Is(ThemeNow(&app).background, 0x202020));

    RemoveTheme(dir, "light.json");
    AppGlobalClear(&app);
    ExecDrain();
    WatchTempDirDrop(dir);
#endif
}

// theme/schema.rs test_apply_config_reads_the_list_highlight_foreground_color.
static void ApplyConfigReadsTheListHighlightForegroundColor() {
    App app;
    const char* themes =
        "{\"themes\":["
        "{\"name\":\"Highlight\",\"mode\":\"light\","
        "\"colors\":{\"list.highlight.foreground\":\"#ff8800\"}},"
        "{\"name\":\"Blue Fallback\",\"mode\":\"light\","
        "\"colors\":{\"base.blue\":\"#0088cc\"}}]}";
    utassert(ThemeRegistryLoadStr(&app, Str(themes)) == 2);
    utassert(ThemeRegistryApply(&app, StrL("Highlight")));
    ThemeSet(&app, ThemeMode::Light);
    utassert(Is(ThemeLight(&app).listHighlightFg, 0xff8800));
    Arena* arena = ArenaNew();
    Ctx cx = {&app, nullptr, arena, {}};
    El* title = component::HighlightedLabel(&cx, StrL("Rust"), StrL("ru"));
    utassert(title->nSpans == 1 && Is(title->spans[0].color, 0xff8800));
    utassert(ThemeRegistryApply(&app, StrL("Blue Fallback")));
    utassert(Is(ThemeLight(&app).blue, 0x0088cc));
    utassert(Is(ThemeLight(&app).listHighlightFg, 0x0088cc));
    ArenaDelete(arena);
    AppGlobalClear(&app);
}

// registry.rs the_default_theme_declares_only_color_keys_the_schema_reads.
// Serde drops an unknown key, so a stale spelling kept the fallback.
static void TheDefaultThemeDeclaresOnlyColorKeysTheSchemaReads() {
    App app;
    const ThemeConfig* light = ThemeRegistryFind(&app, StrL("Default Light"));
    const ThemeConfig* dark = ThemeRegistryFind(&app, StrL("Default Dark"));
    utassert(light && dark);
    const char* both[] = {
        "description_list.label.foreground",
        "drag.border",
        "progress.bar.background",
        "slider.background",
    };
    for (const char* key : both) {
        utassert(ThemeConfigNames(light, key));
        utassert(ThemeConfigNames(dark, key));
    }
    utassert(!ThemeConfigNames(light, "description_list.label.background"));
    utassert(ThemeConfigNames(dark, "description_list.label.background"));
    utassert(!ThemeConfigNames(light, "drag_border"));
    utassert(!ThemeConfigNames(light, "progress_bar.background"));
    utassert(!ThemeConfigNames(light, "slider.bar.background"));
    utassert(!ThemeConfigNames(light, "description_list_label.foreground"));
    AppGlobalClear(&app);
}

void TestThemeRegistry() {
    ApplyConfigReadsTheListHighlightForegroundColor();
    TestSuite("theme_registry");
    AColourIsAHexOrAName();
    AScaleOrOpacityThatIsNotANumberIsAnError();
    TheDefaultsAreInTheTable();
    EditorKeysMatchTheThemeFormat();
    AConfigWithoutHighlightUsesTheDefaultsOfItsMode();
    TheDefaultThemeResolvesToTheDefaultPalette();
    TheDefaultThemeDeclaresOnlyColorKeysTheSchemaReads();
    ABackgroundIsAColourOrAGradient();
    AGradientReachesTheTokenAndItsFallbacks();
    SelectionAlphaIsKeptAndOnlyTheFallbackIsCapped();
    AConfigKnowsWhichKeysItsFileNamed();
    RegistriesAreIsolatedPerApplication();
    AReloadKeepsNothingItReplaced();
    SourceRegistryAndConfigSettingsAreRetained();
    ApplyConfigReadsTheChartColors();
    ABurstOfChangesIsOneReload();
    ReloadSaysWhichFileEachThemeCameFromAndWhichDidNotLoad();
    ReloadKeepsTheThemesLoadedFromAString();
    AReloadReappliesTheInstalledThemes();
    AFileWrittenIntoTheFolderReloadsIt();
}
