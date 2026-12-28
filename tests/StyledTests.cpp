/* Ported from crates/ui/src/styled.rs.
 *
 * Disabled controls fade once, as a whole. Element opacity multiplies each
 * primitive, so a mark on a fill takes DisabledOnFill and a filled mark
 * drops its outline. The tests walk the laid-out tree and fade each fill by
 * the opacity of the element and its ancestors, which is the colour a
 * painted quad would carry.
 */

#include "Test.h"

using namespace gpui::component;

struct StyledQuad {
    Background bg = {};
    // A quad with no border is transparent, as a painted quad is.
    Rgba border = {0, 0, 0, 0};
    Bounds bounds = {};
};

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

static bool SameQuad(const StyledQuad& a, const StyledQuad& b) {
    return SameBackground(a.bg, b.bg) && RgbaEq(a.border, b.border);
}

static void CollectQuads(const El* el, float opacity, Vec<StyledQuad>* out) {
    if (!el) {
        return;
    }
    float faded = opacity * el->style.opacity;
    bool hasBorder = el->style.border > 0 || el->style.borderT > 0 ||
                     el->style.borderB > 0 || el->style.borderL > 0 ||
                     el->style.borderR > 0;
    if (el->style.hasBg || hasBorder) {
        StyledQuad quad;
        if (el->style.hasBg) {
            quad.bg = BackgroundOpacity(el->style.bg, faded);
        }
        if (hasBorder) {
            quad.border = RgbaOpacity(el->style.borderColor, faded);
        }
        quad.bounds = el->Bounds();
        VecAppend(*out, quad);
    }
    for (const El* child = el->first; child; child = child->next) {
        CollectQuads(child, faded, out);
    }
}

static void UseGradientPrimary(App* app) {
    const char* doc =
        "{ \"themes\": [ { \"name\": \"Gradient Primary\", \"mode\": "
        "\"light\", \"colors\": { \"primary.background\": "
        "\"linear-gradient(180deg, #111827, #020617)\" } } ] }";
    utassert(ThemeRegistryLoadStr(app, Str(doc)) >= 1);
    const ThemeConfig* cfg = ThemeRegistryFind(app, StrL("Gradient Primary"));
    utassert(cfg != nullptr);
    ThemeUpdate(app, [&](Theme* t) { ThemeApplyConfig(app, t, cfg); });
}

enum class StyledKind : uint8_t {
    Slider,
    Toggle,
    Stepper,
    Checkbox,
    Radio,
    Switch,
    PillTab,
    PillBar,
    UnderlineBar,
    SettingSwitch,
    InputGroup,
    ButtonFill,
};

struct StyledHarness {
    SliderState slider = {};
    El* root = nullptr;
    bool on = true;
    bool disabled = false;
    StyledKind kind = StyledKind::Slider;

    static El* Render(StyledHarness* self, Ctx* cx) {
        bool disabled = self->disabled;
        self->root = Build(self, cx, disabled);
        return self->root;
    }

    static El* Build(StyledHarness* self, Ctx* cx, bool disabled) {
        switch (self->kind) {
            case StyledKind::Slider:
                return component::Slider::New(cx, StrL("slider"), &self->slider)
                    ->Disabled(disabled)
                    ->IntoEl();
            case StyledKind::Toggle:
                return component::Toggle::New(cx, StrL("toggle"))
                    ->Outline()
                    ->Disabled(disabled)
                    ->IntoEl();
            case StyledKind::Stepper:
                return Stepper::New(cx, StrL("stepper"))
                    ->SelectedIndex(1)
                    ->Disabled(disabled)
                    ->Item(StepperItem::New(cx))
                    ->Item(StepperItem::New(cx))
                    ->Item(StepperItem::New(cx))
                    ->IntoEl();
            case StyledKind::Checkbox:
                return component::Checkbox::New(cx, StrL("checkbox"))
                    ->Checked(true)
                    ->Disabled(disabled)
                    ->IntoEl();
            case StyledKind::Radio:
                return component::Radio::New(cx, StrL("radio"))
                    ->Checked(true)
                    ->Disabled(disabled)
                    ->IntoEl();
            case StyledKind::Switch:
                return component::Switch::New(cx, StrL("switch"))
                    ->Checked(true)
                    ->Disabled(disabled)
                    ->IntoEl();
            case StyledKind::PillTab:
                // C++ Tab::IntoEl returns the tab so a bar can take it.
                // A selected pill's fill is the bar's indicator, so the
                // test paints that bar.
                return TabBar::New(cx, StrL("pill-tab"))
                    ->Pill()
                    ->Selected(0)
                    ->Child(component::Tab::New(cx, StrL("Tab"))
                                ->Disabled(disabled))
                    ->IntoEl();
            case StyledKind::PillBar:
                return TabBar::New(cx, StrL("tabs"))
                    ->Pill()
                    ->Selected(0)
                    ->Child(component::Tab::New(cx, StrL("One"))
                                ->Disabled(disabled))
                    ->Child(component::Tab::New(cx, StrL("Two")))
                    ->IntoEl();
            case StyledKind::UnderlineBar:
                return TabBar::New(cx, StrL("tabs"))
                    ->Underline()
                    ->Selected(0)
                    ->Child(component::Tab::New(cx, StrL("One"))
                                ->Disabled(disabled))
                    ->Child(component::Tab::New(cx, StrL("Two")))
                    ->IntoEl();
            case StyledKind::SettingSwitch:
                return Settings::New(cx, StrL("settings"))
                    ->Searchable(false)
                    ->Page(StrL("General"))
                    ->Group(StrL(""))
                    ->Item(StrL("Auto save"), StrL(""))
                    ->SwitchField(&self->on)
                    ->Disabled(disabled)
                    ->IntoEl();
            case StyledKind::InputGroup:
                return InputGroup::New(cx, StrL("group"))
                    ->Disabled(disabled)
                    ->Addon(
                        InputGroupAddon::New(cx, StrL("addon"))
                            ->Child(
                                Div(cx->a)->H(16)->Flex1()->Bg(Rgb(255, 0, 0)))
                            ->Child(InputGroupButton::New(cx, StrL("button"))
                                        ->WithVariant(ButtonVariant::Primary)
                                        ->Label(StrL("Run")))
                            ->Child(Div(cx->a)->W(16)->H(16)->MlAuto()->Bg(
                                Rgb(0, 0, 255))))
                    ->IntoEl();
            case StyledKind::ButtonFill:
                return component::Button::New(cx, StrL("button"))
                    ->Primary()
                    ->Bg(Rgb(0, 128, 0))
                    ->Disabled(disabled)
                    ->Child(Div(cx->a)->W(7)->H(7)->Shrink0())
                    ->IntoEl();
        }
        return Div(cx->a);
    }
};

static const El* ViewRoot(StyledHarness* self) {
    return self ? self->root : nullptr;
}

static Window* OpenStyled(App* app, Entity<StyledHarness> view, bool settle) {
    Window* win = TestWindowOpen(app, view, 600, 400, 1);
    if (settle) {
        TestDraw(win);
    }
    return win;
}

static void Painted(App* app, StyledKind kind, bool disabled, bool settle,
                    Vec<StyledQuad>* out) {
    auto view = EntityNew<StyledHarness>(app);
    StyledHarness* self = view.Get(app);
    self->kind = kind;
    self->disabled = disabled;
    self->slider = SliderStateNew(0, 100, SliderSingle(50));
    OpenStyled(app, view, settle);
    CollectQuads(ViewRoot(view.Get(app)), 1.f, out);
}

// styled.rs a_disabled_control_does_not_look_enabled.
static void ADisabledControlDoesNotLookEnabled() {
    const StyledKind kinds[] = {StyledKind::Slider, StyledKind::Toggle,
                                StyledKind::Stepper};
    for (StyledKind kind : kinds) {
        App* app = TestAppNew();
        Init(app);
        Vec<StyledQuad> enabled;
        Vec<StyledQuad> disabled;
        Painted(app, kind, false, false, &enabled);
        Painted(app, kind, true, false, &disabled);
        utassert(len(enabled) > 0);
        bool same = len(enabled) == len(disabled);
        for (int i = 0; same && i < len(enabled); i++) {
            same = SameQuad(enabled[i], disabled[i]);
        }
        utassert(!same);
        VecReset(enabled);
        VecReset(disabled);
        TestAppFree(app);
    }
}

static const StyledQuad* FindGradient(const Vec<StyledQuad>& quads) {
    for (int i = 0; i < len(quads); i++) {
        if (quads[i].bg.gradient) {
            return &quads[i];
        }
    }
    return nullptr;
}

// styled.rs a_disabled_selected_fill_keeps_a_gradient_and_has_no_outline.
static void ADisabledSelectedFillKeepsAGradientAndHasNoOutline() {
    const StyledKind kinds[] = {StyledKind::Checkbox, StyledKind::Radio,
                                StyledKind::Switch, StyledKind::PillTab};
    for (StyledKind kind : kinds) {
        for (bool disabled : {false, true}) {
            App* app = TestAppNew();
            Init(app);
            UseGradientPrimary(app);
            Background primary = ThemeNow(app).tokens.primary;
            Vec<StyledQuad> quads;
            Painted(app, kind, disabled, kind == StyledKind::PillTab, &quads);
            const StyledQuad* fill = FindGradient(quads);
            utassert(fill != nullptr);
            if (disabled && fill) {
                utassert(SameBackground(
                    fill->bg, BackgroundOpacity(primary, kDisabledOpacity)));
                utassert(fill->border.a == 0);
            }
            VecReset(quads);
            TestAppFree(app);
        }
    }
}

static Background IndicatorFill(App* app, StyledKind kind, bool disabled) {
    auto view = EntityNew<StyledHarness>(app);
    StyledHarness* self = view.Get(app);
    self->kind = kind;
    self->disabled = disabled;
    OpenStyled(app, view, true);
    Vec<StyledQuad> quads;
    CollectQuads(ViewRoot(view.Get(app)), 1.f, &quads);
    Background found = {};
    int count = 0;
    Background last = {};
    bool haveLast = false;
    for (int i = 0; i < len(quads); i++) {
        if (!quads[i].bg.gradient) {
            continue;
        }
        if (haveLast && SameBackground(last, quads[i].bg)) {
            continue;
        }
        last = quads[i].bg;
        haveLast = true;
        found = quads[i].bg;
        count++;
    }
    utassert(count == 1);
    VecReset(quads);
    return found;
}

// styled.rs a_disabled_selected_tab_keeps_a_dimmed_indicator.
static void ADisabledSelectedTabKeepsADimmedIndicator() {
    const StyledKind kinds[] = {StyledKind::PillBar, StyledKind::UnderlineBar};
    for (StyledKind kind : kinds) {
        App* app = TestAppNew();
        Init(app);
        UseGradientPrimary(app);
        Background primary = ThemeNow(app).tokens.primary;
        utassert(SameBackground(IndicatorFill(app, kind, false), primary));
        utassert(SameBackground(IndicatorFill(app, kind, true),
                                BackgroundOpacity(primary, kDisabledOpacity)));
        TestAppFree(app);
    }
}

// styled.rs a_caller_style_outranks_the_disabled_look.
static void ACallerStyleOutranksTheDisabledLook() {
    struct CallerToggle {
        El* root = nullptr;
        static El* Render(CallerToggle* self, Ctx* cx) {
            self->root = component::Toggle::New(cx, StrL("toggle"))
                             ->Outline()
                             ->Disabled(true)
                             ->BorderColor(Rgb(255, 0, 0))
                             ->IntoEl();
            return self->root;
        }
    };
    App* app = TestAppNew();
    Init(app);
    auto caller = EntityNew<CallerToggle>(app);
    TestWindowOpen(app, caller, 600, 400, 1);
    Vec<StyledQuad> quads;
    CollectQuads(caller.Get(app)->root, 1.f, &quads);
    bool sawRed = false;
    for (int i = 0; i < len(quads); i++) {
        if (RgbaEq(quads[i].border, Rgb(255, 0, 0))) {
            sawRed = true;
        }
    }
    utassert(sawRed);
    VecReset(quads);
    TestAppFree(app);
}

static Background TrackFill(App* app, StyledKind kind) {
    Vec<StyledQuad> quads;
    Painted(app, kind, true, false, &quads);
    Background track = {};
    const StyledQuad* fill = FindGradient(quads);
    utassert(fill != nullptr);
    if (fill) {
        track = fill->bg;
    }
    VecReset(quads);
    return track;
}

// styled.rs a_disabled_setting_fades_its_field_once.
static void ADisabledSettingFadesItsFieldOnce() {
    App* app = TestAppNew();
    Init(app);
    UseGradientPrimary(app);
    utassert(SameBackground(TrackFill(app, StyledKind::SettingSwitch),
                            TrackFill(app, StyledKind::Switch)));
    TestAppFree(app);
}

static const StyledQuad* FindFill(const Vec<StyledQuad>& quads,
                                  Background color) {
    for (int i = 0; i < len(quads); i++) {
        if (SameBackground(quads[i].bg, color)) {
            return &quads[i];
        }
    }
    return nullptr;
}

// styled.rs a_disabled_group_fades_each_addon_child_once.
static void ADisabledGroupFadesEachAddonChildOnce() {
    App* app = TestAppNew();
    Init(app);
    Vec<StyledQuad> enabled;
    Vec<StyledQuad> disabled;
    Painted(app, StyledKind::InputGroup, false, false, &enabled);
    Painted(app, StyledKind::InputGroup, true, false, &disabled);
    Background primary = ThemeNow(app).tokens.buttonPrimary;
    Background colors[] = {Background(Rgb(255, 0, 0)),
                           Background(Rgb(0, 0, 255)), primary};
    for (Background color : colors) {
        const StyledQuad* on = FindFill(enabled, color);
        const StyledQuad* off =
            FindFill(disabled, BackgroundOpacity(color, kDisabledOpacity));
        utassert(on != nullptr);
        utassert(off != nullptr);
        if (on && off) {
            utassertnear(on->bounds.x, off->bounds.x);
            utassertnear(on->bounds.y, off->bounds.y);
            utassertnear(on->bounds.w, off->bounds.w);
            utassertnear(on->bounds.h, off->bounds.h);
        }
    }
    VecReset(enabled);
    VecReset(disabled);
    TestAppFree(app);
}

// styled.rs a_mark_stays_visible_on_a_transparent_background.
static void AMarkStaysVisibleOnATransparentBackground() {
    App* app = TestAppNew();
    Init(app);
    const float alphas[] = {0.f, 0.5f};
    for (float alpha : alphas) {
        ThemeUpdate(app, [&](Theme* theme) {
            theme->background = RgbaOpacity(Rgb(255, 255, 255), alpha);
        });
        const Theme& th = ThemeNow(app);
        utassert(
            RgbaEq(DisabledOnFill(Rgb(255, 255, 255), th), Rgb(255, 255, 255)));
        utassert(DisabledOnFill(Rgb(0, 0, 0), th).a == 255);
    }
    auto view = EntityNew<StyledHarness>(app);
    view.Get(app)->kind = StyledKind::Switch;
    view.Get(app)->disabled = true;
    TestWindowOpen(app, view, 600, 400, 1);
    Vec<StyledQuad> quads;
    CollectQuads(ViewRoot(view.Get(app)), 1.f, &quads);
    bool sawWhite = false;
    for (int i = 0; i < len(quads); i++) {
        if (SameBackground(quads[i].bg, Background(Rgb(255, 255, 255)))) {
            sawWhite = true;
        }
    }
    utassert(sawWhite);
    VecReset(quads);
    TestAppFree(app);
}

// styled.rs a_disabled_button_on_its_own_fill_fades_its_text.
static void ADisabledButtonOnItsOwnFillFadesItsText() {
    App* app = TestAppNew();
    Init(app);
    Rgba enabled = {};
    Rgba disabled = {};
    for (bool off : {false, true}) {
        auto view = EntityNew<StyledHarness>(app);
        view.Get(app)->kind = StyledKind::ButtonFill;
        view.Get(app)->disabled = off;
        TestWindowOpen(app, view, 600, 400, 1);
        const El* root = ViewRoot(view.Get(app));
        utassert(root && root->style.hasColor);
        if (root && root->style.hasColor) {
            if (off) {
                disabled = root->style.color;
            } else {
                enabled = root->style.color;
            }
        }
    }
    utassert(RgbaEq(disabled, RgbaOpacity(enabled, kDisabledOpacity)));
    TestAppFree(app);
}

void TestStyled() {
    TestSuite("styled");
    ADisabledControlDoesNotLookEnabled();
    ADisabledSelectedFillKeepsAGradientAndHasNoOutline();
    ADisabledSelectedTabKeepsADimmedIndicator();
    ACallerStyleOutranksTheDisabledLook();
    ADisabledSettingFadesItsFieldOnce();
    ADisabledGroupFadesEachAddonChildOnce();
    AMarkStaysVisibleOnATransparentBackground();
    ADisabledButtonOnItsOwnFillFadesItsText();
}
