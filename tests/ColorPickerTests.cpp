/* Ported from crates/base/src/color_picker.rs.
 *
 * The committed color and the transient preview beside it are the module's
 * interaction model: a hover previews, leaving restores, and only a click
 * commits. Rust's own cases there drive a window; these are the rules the
 * state follows underneath. */

#include "Test.h"

static void APreviewHidesTheValueWithoutReplacingIt() {
    ColorPickerState s;
    ColorPickerSetValue(&s, 0x6366f0);
    uint32_t shown = 0;
    utassert(ColorPickerShown(&s, &shown) && shown == 0x6366f0);

    ColorPickerPreview(&s, 0x16a34a);
    utassert(ColorPickerShown(&s, &shown) && shown == 0x16a34a);
    // The committed color is untouched underneath.
    utassert(s.value == 0x6366f0);

    utassert(ColorPickerClearPreview(&s));
    utassert(ColorPickerShown(&s, &shown) && shown == 0x6366f0);
}

static void ClearingAPreviewOfTheCommittedColorChangesNothing() {
    ColorPickerState s;
    ColorPickerSetValue(&s, 0x6366f0);
    ColorPickerPreview(&s, 0x6366f0);
    // Rust returns early here: the pointer crossed the swatch that is already
    // picked, so there is nothing to restore and nothing to repaint.
    utassert(!ColorPickerClearPreview(&s));
    // `update_value` leaves the preview *at* the value rather than dropping
    // it, so what is displayed is still the committed colour.
    uint32_t shown = 0;
    utassert(ColorPickerShown(&s, &shown) && shown == 0x6366f0);
    // And with nothing to restore there is still nothing to do.
    utassert(!ColorPickerClearPreview(&s));
}

static void CommittingCarriesThePreviewWithIt() {
    ColorPickerState s;
    ColorPickerSetValue(&s, 0x6366f0);
    ColorPickerPreview(&s, 0x16a34a);
    ColorPickerSetValue(&s, 0x16a34a);
    uint32_t shown = 0;
    utassert(ColorPickerShown(&s, &shown) && shown == 0x16a34a);
    utassert(s.value == 0x16a34a);
}

// parses_every_supported_hex_width / rejects_malformed_hex.
static void HexParsing() {
    uint32_t c = 0;
    utassert(ColorPickerParseHex(StrL("#fff"), &c) && c == 0xffffff);
    utassert(ColorPickerParseHex(StrL("ffffff"), &c) && c == 0xffffff);
    utassert(ColorPickerParseHex(StrL("#6366F1"), &c) && c == 0x6366f1);
    // The alpha widths carry theirs in the top byte, and an opaque colour
    // packs the same as a plain six-digit one.
    utassert(ColorPickerParseHex(StrL("#ff000080"), &c) && c == 0x80ff0000);
    utassert(ColorPickerParseHex(StrL("#f008"), &c) && c == 0x88ff0000);
    utassert(ColorPickerParseHex(StrL("#ff0000ff"), &c) && c == 0xff0000);
    static const char* kBad[] = {"#nope", "#12",     "#1234567",
                                 "",      "#+f0000", "#-fffff"};
    for (int i = 0; i < 6; i++) {
        utassert(!ColorPickerParseHex(Str(kBad[i]), &c));
    }
}

// default_value_reaches_the_hex_field_and_sliders.
static void SyncPendingSeedsTheFieldAndSliders() {
    ColorPickerState s;
    s.value = 0xff0000;
    s.hasValue = true;
    ColorPickerSyncPending(&s);
    utassert(StrEqI(InputValue(&s.hexInput), "#FF0000"));
    // hsla(0, 1, 0.5): the lightness slider lands at a half.
    utassertnear(s.sliders.lightness.value.End(), 0.5f);
    // And it is a no-op the second time.
    utassert(!s.needsSliderSync);
}

// formats_alpha_only_when_translucent.
static void HexStringWidth() {
    Arena* a = ArenaNew();
    utassert(StrEqI(ColorPickerHexString(a, 0xff0000), "#FF0000"));
    utassert(StrEqI(ColorPickerHexString(a, 0x7fff0000), "#FF00007F"));
    // hsla(0, 1, 0.5, 0.5) is halfway between 7F and 80. Rounding prints 80.
    ColorPickerState halfway;
    halfway.sliders.Write(Hsla{0.f, 1.f, 0.5f, 1.f});
    utassert(StrEqI(ColorPickerHexString(a, ColorPickerSliderColor(&halfway)),
                    "#FF0000"));
    halfway.sliders.Write(Hsla{0.f, 1.f, 0.5f, 0.5f});
    utassert(StrEqI(ColorPickerHexString(a, ColorPickerSliderColor(&halfway)),
                    "#FF000080"));
    ArenaDelete(a);
}

static void NoValueAndNoPreviewShowsNothing() {
    ColorPickerState s;
    uint32_t shown = 0xdeadbeef;
    // Rust's None, which draws as the empty square.
    utassert(!ColorPickerShown(&s, &shown));

    ColorPickerSetValue(&s, 0x123456);
    ColorPickerClearValue(&s);
    utassert(!ColorPickerShown(&s, &shown));
    // A preview still shows over no value at all.
    ColorPickerPreview(&s, 0x16a34a);
    utassert(ColorPickerShown(&s, &shown) && shown == 0x16a34a);
}

namespace {
struct ColorSink {
    int count = 0;
    int openChanges = 0;
    bool open = false;
    bool hasColor = false;
    Hsla color = {};

    static void OnChange(ColorSink* self, Ctx*, const ColorPickerEvent* ev) {
        self->count++;
        self->hasColor = ev->hasColor;
        self->color = ev->color;
    }

    static void OnOpen(ColorSink* self, Ctx*, const ClickEvent*, int64_t open) {
        self->openChanges++;
        self->open = open != 0;
    }
};
} // namespace

// ColorPickerState owns the four named slider states and emits the source's
// typed event through its entity, rather than relying on a frame callback.
static void RetainedSlidersEmitTypedChanges() {
    App app = {};
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};

    Entity<ColorPickerState> picker = ColorPickerStateNew(&cx);
    Entity<ColorSink> sink = EntityNewState<ColorSink>(&app);
    SubscribeTo(&app, picker, sink, &ColorSink::OnChange);
    ColorPickerState* state = picker.Get(&app);
    cx.self = picker.id;
    utassert(state && state->self.id == picker.id);
    utassert(state && state->focus.IsValid());
    utassert(state && state->sliders.At(0) == &state->sliders.hue);
    utassert(state && state->sliders.At(1) == &state->sliders.saturation);
    utassert(state && state->sliders.At(2) == &state->sliders.lightness);
    utassert(state && state->sliders.At(3) == &state->sliders.alpha);
    utassert(state && state->sliders.At(4) == nullptr);

    state->open = true;
    state->sliders.Write(Hsla{0.2f, 0.3f, 0.4f, 0.5f});
    SliderEvent slider = {};
    ColorPickerState::OnSlider(state, &cx, &slider);
    ColorSink* received = sink.Get(&app);
    utassert(received && received->count == 1 && received->hasColor);
    utassertnear(received->color.h, 0.2f);
    utassertnear(received->color.s, 0.3f);
    utassertnear(received->color.l, 0.4f);
    utassertnear(received->color.a, 0.5f);
    utassert(state->open);

    ClickEvent click = {};
    ColorPickerState::OnSwatchClick(state, &cx, &click, 0x6366f1);
    utassert(received->count == 2 && !state->open);
    utassertnear(received->color.a, 1.f);

    EntityDropAll(&app);
    ArenaDelete(arena);
    delete win;
}

// theme/color.rs hex_colors_have_at_most_one_prefix.
static void HexColorsHaveAtMostOnePrefix() {
    uint32_t color = 0;
    utassert(!ColorPickerParseHex(StrL("##0099ff"), &color));
    utassert(!ColorPickerParseHex(StrL("###0099ff80"), &color));
    uint32_t bare = 1;
    utassert(ColorPickerParseHex(StrL("#0099ff"), &color));
    utassert(ColorPickerParseHex(StrL("0099ff"), &bare));
    utassert(color == bare && color == 0x0099ff);
    Rgba parsed = {};
    utassert(!ThemeParseColor(StrL("##0099ff"), &parsed));
}

// color_picker.rs a_slider_of_an_empty_picker_starts_from_opaque_black: not
// from a transparent one or from the color that was cleared.
static void ASliderOfAnEmptyPickerStartsFromOpaqueBlack() {
    App app = {};
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    Entity<ColorPickerState> picker = ColorPickerStateNew(&cx);
    ColorPickerState* state = picker.Get(&app);
    cx.self = picker.id;
    auto setLightness = [&]() {
        SliderSetValue(&state->sliders.lightness, SliderSingle(0.5f));
        SliderEvent slider = {};
        ColorPickerState::OnSlider(state, &cx, &slider);
        utassert(state->hasValue);
        Hsla color = state->sliders.Read();
        utassertnear(color.h, 0.f);
        utassertnear(color.s, 0.f);
        utassertnear(color.l, 0.5f);
        utassertnear(color.a, 1.f);
    };
    setLightness();
    ColorPickerSetValue(state, 0x33a0c0f0);
    ColorPickerClearValue(state);
    utassert(!state->hasValue);
    setLightness();

    EntityDropAll(&app);
    ArenaDelete(arena);
    delete win;
}

// The unstyled root owns the source ColorPicker key context: Confirm requests
// the opposite controlled state and Cancel dismisses only while open.
static void ConfirmTogglesAndCancelDismisses() {
    KeymapClear();
    App app = {};
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    Entity<ColorSink> sink = EntityNewState<ColorSink>(&app);
    FocusHandle focus = FocusHandleNew(&cx);
    Listener open = ListenTo(sink, &ColorSink::OnOpen);

    El* root =
        ColorPicker::New(&cx, StrL("picker"), false, false, StrL("Theme color"),
                         AccessibilityRole::Button, open, focus, 3, false);
    utassert(root->style.focusId == focus.id);
    utassert(root->style.tabIndex == 3 && !root->style.tabStop);
    FocusCollect(win, root);
    win->focusId = focus.id;
    utassert(WindowDispatchKeyAction(win, KeyReturn, false, false, false));
    ColorSink* received = sink.Get(&app);
    utassert(received && received->openChanges == 1 && received->open);

    root =
        ColorPicker::New(&cx, StrL("picker"), true, false, StrL("Theme color"),
                         AccessibilityRole::Button, open, focus);
    FocusCollect(win, root);
    win->focusId = focus.id;
    utassert(WindowDispatchKeyAction(win, KeyEscape, false, false, false));
    utassert(received->openChanges == 2 && !received->open);

    EntityDropAll(&app);
    ArenaDelete(arena);
    delete win;
    KeymapClear();
}

// crates/component/src/color_picker.rs test_color_select_builder: the
// builder sets the field flag, and its size, placeholder, name and featured
// colors reach the picker underneath.
static void ColorSelectBuilder() {
    App app;
    component::Init(&app);
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};

    Entity<ColorPickerState> state = ColorPickerStateNew(&cx);
    static const uint32_t kFeatured[] = {0xff0000};
    component::ColorSelect* select =
        component::ColorSelect::New(&cx, state)
            ->WithSize(UiSize::Large)
            ->Placeholder(StrL("Pick a color"))
            ->AccessibilityLabel(StrL("Theme color"))
            ->FeaturedColors(kFeatured, 1);
    utassert(select->picker->field);
    utassert(select->picker->size == UiSize::Large);
    utassert(StrEq(select->picker->placeholder, "Pick a color"));
    utassert(StrEq(select->picker->accessibilityLabel, "Theme color"));
    utassert(select->picker->nFeatured == 1);

    EntityDropAll(&app);
    ArenaDelete(arena);
    delete win;
}

static const El* ClickTargetAt(const El* e, float x, float y) {
    if (!e) {
        return nullptr;
    }
    for (const El* c = e->first; c; c = c->next) {
        if (const El* hit = ClickTargetAt(c, x, y)) {
            return hit;
        }
    }
    if (e->listener.IsValid() && e->Bounds().Contains({x, y})) {
        return e;
    }
    return nullptr;
}

// color_picker.rs a_click_anywhere_on_the_color_select_opens_the_picker:
// Rust clicks far from the swatch, where only the field frame can take the
// click. There is no simulated click here, so the check is the one under
// it: the element holding the open toggle spans the whole 400px field, and
// the toggle it holds opens the picker.
static void AClickAnywhereOnTheColorSelectOpensThePicker() {
    App app;
    component::Init(&app);
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};

    Entity<ColorPickerState> state = ColorPickerStateNew(&cx);
    El* page = Div(arena)->W(400)->Child(component::ColorSelect::New(&cx, state)
                                             ->IntoEl());
    LayoutEl(nullptr, page, 0, 0, 400, 400, 14, Rgba{});
    ColorPickerState* s = state.Get(&app);
    utassert(s && !s->open);

    const El* target = ClickTargetAt(page, 300, 16);
    utassert(target != nullptr);
    utassertnear(target->w, 400.f);
    utassertnear(target->h, 32.f);
    ClickEvent click = {};
    ColorPickerState::OnToggleOpen(s, &cx, &click);
    utassert(s->open);

    EntityDropAll(&app);
    ArenaDelete(arena);
    delete win;
}

// color_picker.rs first_hex_edit_after_set_value_previews: set_value writes
// the field and emits no change. The typed edit that follows (new text and
// its change event) still previews.
static void FirstHexEditAfterSetValuePreviews() {
    App app = {};
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};

    Entity<ColorPickerState> picker = ColorPickerStateNew(&cx);
    ColorPickerState* state = picker.Get(&app);
    utassert(state);
    // hsla(0, 1, 0.5, 1) is pure red.
    ColorPickerSetValue(state, 0xff0000);

    InputSetValue(&state->hexInput, StrL("#00FF00"));
    InputEvent change = {};
    ColorPickerState::OnHexChange(state, &cx, &change);

    uint32_t shown = 0;
    utassert(ColorPickerShown(state, &shown) && shown == 0x00ff00);
    utassert(StrEqI(ColorPickerHexString(arena, shown), "#00FF00"));

    EntityDropAll(&app);
    ArenaDelete(arena);
    delete win;
}

// crates/base/src/color_picker.rs: disabled_controls_mark_their_nodes_disabled.
static void DisabledControlsMarkTheirNodesDisabled() {
    Arena* arena = ArenaNew();
    Ctx cx = {nullptr, nullptr, arena, {}};
    const bool disabledStates[] = {false, true};
    for (bool disabled : disabledStates) {
        const El* picker = ColorPicker::New(
            &cx, StrL("picker"), false, disabled, {}, AccessibilityRole::Button,
            {}, {}, 0, true, nullptr);
        const El* swatch = ColorSwatch::New(&cx, StrL("swatch"), {}, {},
                                            0xff0000, false, disabled);
        utassert(picker->accessibility.role == AccessibilityRole::Button);
        utassert(bool(picker->accessibility.disabled) == disabled);
        utassert(swatch->accessibility.role == AccessibilityRole::RadioButton);
        utassert(bool(swatch->accessibility.disabled) == disabled);
    }
    ArenaDelete(arena);
}

struct ColorPickerAnchorView {
    Entity<ColorPickerState> state = {};
    PopupAnchor anchor = PopupAnchor::TopLeft;
    Bounds panel = {};

    static El* Render(ColorPickerAnchorView* self, Ctx* cx) {
        if (!self->state.Get(cx->app)) {
            self->state = ColorPickerStateNew(cx);
            ColorPickerSetOpen(self->state.Get(cx->app), true);
        }
        El* picker = component::ColorPicker::New(cx, self->state)
                         ->Anchor(self->anchor)
                         ->IntoEl();
        El* popup = picker->first;
        if (popup->first != popup->last) {
            popup->last->BoundsOut(&self->panel);
        }
        return Div(cx->a)
            ->SizeFull()
            ->Child(Div(cx->a)->Absolute()->Left(400)->Top(200)->Child(picker));
    }
};

struct FeaturedSwatchSizeView {
    Entity<ColorPickerState> state = {};
    Bounds first = {};
    Bounds last = {};

    static void NoteSwatches(El* e, El** found, int* n) {
        if (!e || *n >= 12) {
            return;
        }
        if (e->style.width == 20.f && e->style.height == 20.f) {
            found[(*n)++] = e;
        }
        for (El* c = e->first; c && *n < 12; c = c->next) {
            NoteSwatches(c, found, n);
        }
    }

    static El* Render(FeaturedSwatchSizeView* self, Ctx* cx) {
        if (!self->state.Get(cx->app)) {
            self->state = ColorPickerStateNew(cx);
            ColorPickerSetOpen(self->state.Get(cx->app), true);
        }
        El* picker = component::ColorPicker::New(cx, self->state)->IntoEl();
        El* swatches[12] = {};
        int n = 0;
        NoteSwatches(picker, swatches, &n);
        if (n == 12) {
            swatches[0]->BoundsOut(&self->first);
            swatches[11]->BoundsOut(&self->last);
        }
        return Div(cx->a)
            ->SizeFull()
            ->Child(Div(cx->a)->Absolute()->Left(400)->Top(200)->Child(picker));
    }
};

// color_picker.rs featured_colors_keep_their_swatch_size_in_the_palette.
static void FeaturedColorsKeepTheirSwatchSizeInThePalette() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<FeaturedSwatchSizeView>(app);
    Window* win = TestWindowOpen(app, entity, 850, 600);
    TestDraw(win);
    TestDraw(win);
    auto* view = entity.Get(app);
    utassertnear(view->first.w, 20.f);
    utassertnear(view->first.h, 20.f);
    utassertnear(view->last.w, 20.f);
    utassertnear(view->last.h, 20.f);
    TestAppFree(app);
}

// color_picker.rs every_slider_is_named.
static void EverySliderIsNamed() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<FeaturedSwatchSizeView>(app);
    Window* win = TestWindowOpen(app, entity, 850, 600);
    entity.Get(app)->state.Get(app)->activeTab = 1;
    TestDraw(win);
    TestDraw(win);
    const char* keys[] = {"ColorPicker.Hue", "ColorPicker.Saturation",
                          "ColorPicker.Lightness", "ColorPicker.Alpha"};
    int sliders = 0;
    for (const AccessibilityNode& node : win->accessibility) {
        if (node.info.role != AccessibilityRole::Slider) continue;
        utassert(sliders < 4 &&
                 StrEq(node.info.label, component::Tr(keys[sliders])));
        sliders++;
    }
    utassert(sliders == 4);
    TestAppFree(app);
}

// crates/component/src/color_picker.rs
// anchor_places_the_popover_on_the_named_corner.
static void AnchorPlacesThePopoverOnTheNamedCorner() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<ColorPickerAnchorView>(app);
    Window* win = TestWindowOpen(app, entity, 850, 600);
    TestDraw(win);
    auto* view = entity.Get(app);
    Bounds topLeft = view->panel;
    view->anchor = PopupAnchor::BottomRight;
    TestDraw(win);
    utassert(topLeft.w > 0 && view->panel.w > 0);
    utassert(view->panel.x < topLeft.x - 50);
    TestAppFree(app);
}

// color_picker.rs a_swatch_tracks_the_focus_handle_it_is_given.
static void ASwatchTracksTheFocusHandleItIsGiven() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    FocusHandle red = FocusHandleNew(&cx);
    FocusHandle blue = FocusHandleNew(&cx);
    El* row = Div(a);
    row->Child(ColorSwatch::New(&cx, StrL("red"), {}, {}, 0xffff0000u, false,
                                false, {}, 0, true,
                                AccessibilityRole::RadioButton, red));
    row->Child(ColorSwatch::New(&cx, StrL("blue"), {}, {}, 0xff0000ffu, false,
                                false, {}, 0, true,
                                AccessibilityRole::RadioButton, blue));
    FocusCollect(win, row);
    FocusHandleFocus(win, red);
    utassert(FocusHandleIsFocused(win, red));
    FocusNext(win, 0, false);
    utassert(FocusHandleIsFocused(win, blue));
    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

void TestColorPicker() {
    TestSuite("color_picker");
    ASwatchTracksTheFocusHandleItIsGiven();
    FirstHexEditAfterSetValuePreviews();
    APreviewHidesTheValueWithoutReplacingIt();
    ClearingAPreviewOfTheCommittedColorChangesNothing();
    CommittingCarriesThePreviewWithIt();
    HexParsing();
    SyncPendingSeedsTheFieldAndSliders();
    HexStringWidth();
    NoValueAndNoPreviewShowsNothing();
    RetainedSlidersEmitTypedChanges();
    HexColorsHaveAtMostOnePrefix();
    ASliderOfAnEmptyPickerStartsFromOpaqueBlack();
    ConfirmTogglesAndCancelDismisses();
    ColorSelectBuilder();
    AClickAnywhereOnTheColorSelectOpensThePicker();
    DisabledControlsMarkTheirNodesDisabled();
    AnchorPlacesThePopoverOnTheNamedCorner();
    FeaturedColorsKeepTheirSwatchSizeInThePalette();
    EverySliderIsNamed();
}
