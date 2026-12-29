#include "ui/button.h"
#include "base/layout_direction.h"
#include "ui/dialog.h"
#include "ui/i18n.h"
#include "ui/icon.h"
#include "ui/kbd.h"
#include "ui/menu.h"
#include "ui/progress.h"
#include "ui/spinner.h"
#include "ui/styled.h"

namespace gpui {

namespace component {

ButtonCustomVariant ButtonCustomVariant::New(const App* app) {
    ButtonCustomVariant out;
    out.color = Rgba8(0, 0, 0, 0);
    out.foreground = ThemeNow(app).foreground;
    out.hover = Rgba8(0, 0, 0, 0);
    out.active = Rgba8(0, 0, 0, 0);
    return out;
}

ButtonCustomVariant ButtonCustomVariant::Color(Rgba value) const {
    ButtonCustomVariant out = *this;
    out.color = value;
    return out;
}

ButtonCustomVariant ButtonCustomVariant::Foreground(Rgba value) const {
    ButtonCustomVariant out = *this;
    out.foreground = value;
    return out;
}

ButtonCustomVariant ButtonCustomVariant::HoverForeground(Rgba value) const {
    ButtonCustomVariant out = *this;
    out.hoverForeground = value;
    out.hasHoverForeground = true;
    return out;
}

ButtonCustomVariant ButtonCustomVariant::Hover(Rgba value) const {
    ButtonCustomVariant out = *this;
    out.hover = value;
    return out;
}

ButtonCustomVariant ButtonCustomVariant::Active(Rgba value) const {
    ButtonCustomVariant out = *this;
    out.active = value;
    return out;
}

ButtonCustomVariant ButtonCustomVariant::Shadow(bool value) const {
    ButtonCustomVariant out = *this;
    out.shadow = value;
    return out;
}

static ButtonIcon* ButtonIconAlloc(Ctx* cx, ButtonIconVariant variant) {
    ButtonIcon* out = ArenaNew<ButtonIcon>(cx->a);
    out->cx = cx;
    out->variant = variant;
    return out;
}

ButtonIcon* ButtonIcon::New(Ctx* cx, IconName value) {
    ButtonIcon* out = ButtonIconAlloc(cx, ButtonIconVariant::Icon);
    out->iconName = value;
    return out;
}

ButtonIcon* ButtonIcon::New(Ctx* cx, component::Icon* value) {
    ButtonIcon* out = ButtonIconAlloc(cx, ButtonIconVariant::Icon);
    out->icon = value;
    return out;
}

ButtonIcon* ButtonIcon::New(Ctx* cx, component::Spinner* value) {
    ButtonIcon* out = ButtonIconAlloc(cx, ButtonIconVariant::Spinner);
    out->spinner = value;
    return out;
}

ButtonIcon* ButtonIcon::New(Ctx* cx, component::ProgressCircle* value) {
    ButtonIcon* out = ButtonIconAlloc(cx, ButtonIconVariant::Progress);
    out->progress = value;
    return out;
}

ButtonIcon* ButtonIcon::LoadingIcon(IconName value) {
    loadingIconName = value;
    loadingIcon = nullptr;
    return this;
}

ButtonIcon* ButtonIcon::LoadingIcon(component::Icon* value) {
    loadingIcon = value;
    loadingIconName = IconName::None;
    return this;
}

ButtonIcon* ButtonIcon::Loading(bool value) {
    loading = value;
    return this;
}

ButtonIcon* ButtonIcon::WithSize(UiSize value) {
    size = value;
    sizePx = 0;
    return this;
}

ButtonIcon* ButtonIcon::Size(float value) {
    sizePx = value;
    return this;
}

// Icon::with_size: size_3 / size_3p5 / size_6 / size_4.
static float ButtonIconSizePx(const Ctx* cx, UiSize size, float exact) {
    if (exact > 0) return exact;
    if (size == UiSize::XSmall) return Rems(cx, 0.75f);
    if (size == UiSize::Small) return Rems(cx, 0.875f);
    if (size == UiSize::Large) return Rems(cx, 1.5f);
    return Rems(cx, 1);
}

El* ButtonIcon::IntoEl() {
    float px = ButtonIconSizePx(cx, size, sizePx);
    if (loading && variant == ButtonIconVariant::Icon) {
        Spinner* wait = Spinner::New(cx)->Size(px);
        if (loadingIcon) {
            if (loadingIcon->source == component::IconSource::Data) {
                wait->IconData(loadingIcon->data);
            } else if (loadingIcon->name != IconName::None) {
                wait->Icon(loadingIcon->name);
            }
            if (loadingIcon->hasColor) wait->Color(loadingIcon->color);
        } else if (loadingIconName != IconName::None) {
            wait->Icon(loadingIconName);
        }
        return wait->IntoEl();
    }
    if (variant == ButtonIconVariant::Spinner) {
        return spinner ? spinner->Size(px)->IntoEl()
                       : Spinner::New(cx)->Size(px)->IntoEl();
    }
    if (variant == ButtonIconVariant::Progress) {
        return progress ? progress->Size(px)->IntoEl() : nullptr;
    }
    if (icon) return icon->Size(px)->IntoEl();
    return IconEl(cx->a, iconName, px);
}

Button* ButtonVariants::WithVariant(Button* button, ButtonVariant variant) {
    return button ? button->WithVariant(variant) : nullptr;
}
Button* ButtonVariants::Primary(Button* button) {
    return button ? button->Primary() : nullptr;
}
Button* ButtonVariants::Secondary(Button* button) {
    return button ? button->Secondary() : nullptr;
}
Button* ButtonVariants::Danger(Button* button) {
    return button ? button->Danger() : nullptr;
}
Button* ButtonVariants::Warning(Button* button) {
    return button ? button->Warning() : nullptr;
}
Button* ButtonVariants::Success(Button* button) {
    return button ? button->Success() : nullptr;
}
Button* ButtonVariants::Info(Button* button) {
    return button ? button->Info() : nullptr;
}
Button* ButtonVariants::Ghost(Button* button) {
    return button ? button->Ghost() : nullptr;
}
Button* ButtonVariants::Link(Button* button) {
    return button ? button->Link() : nullptr;
}
Button* ButtonVariants::Text(Button* button) {
    return button ? button->Text() : nullptr;
}
Button* ButtonVariants::Custom(Button* button,
                               const ButtonCustomVariant& variant) {
    return button ? button->Custom(variant) : nullptr;
}

Button* Button::New(Ctx* cx, Str id) {
    Arena* a = cx->a;
    Button* b = ArenaNew<Button>(a);
    b->a = a;
    b->cx = cx;
    b->id = id;
    return b;
}

Button* Button::Label(Str s) {
    label = s;
    return this;
}
Button* Button::Icon(IconName n) {
    icon = n;
    buttonIcon = nullptr;
    return this;
}
Button* Button::Icon(ButtonIcon* value) {
    buttonIcon = value;
    icon = IconName::None;
    return this;
}
Button* Button::WithVariant(ButtonVariant value) {
    variant = value;
    if (value != ButtonVariant::Custom) hasCustom = false;
    return this;
}

Button* Button::IconColor(Rgba c) {
    hasIconColor = true;
    iconColor = c;
    return this;
}
Button* Button::IconRight(IconName n) {
    iconRight = n;
    return this;
}
Button* Button::Primary() {
    return WithVariant(ButtonVariant::Primary);
}
Button* Button::Secondary() {
    return WithVariant(ButtonVariant::Secondary);
}
Button* Button::Danger() {
    return WithVariant(ButtonVariant::Danger);
}
Button* Button::Warning() {
    return WithVariant(ButtonVariant::Warning);
}
Button* Button::Success() {
    return WithVariant(ButtonVariant::Success);
}
Button* Button::Info() {
    return WithVariant(ButtonVariant::Info);
}
Button* Button::Ghost() {
    return WithVariant(ButtonVariant::Ghost);
}
Button* Button::Link() {
    return WithVariant(ButtonVariant::Link);
}
Button* Button::Text() {
    return WithVariant(ButtonVariant::Text);
}
Button* Button::Outline() {
    outline = true;
    return this;
}
Button* Button::Rounded(ButtonRounded value) {
    rounded = value;
    if (value != ButtonRounded::Size) roundedPx = 0;
    return this;
}
Button* Button::Rounded(float px) {
    rounded = ButtonRounded::Size;
    roundedPx = px;
    return this;
}
Button* Button::JustifyStart(bool v) {
    justifyStart = v;
    return this;
}
Button* Button::Compact() {
    compact = true;
    return this;
}
Button* Button::Selected(bool v) {
    selected = v;
    return this;
}
Button* Button::Open(bool v) {
    open = v;
    popupTrigger = true;
    return this;
}
bool Button::ShowsSelectedStyle() const {
    return selected || open;
}

Button* Button::SelectedStyle(const StateStyle& s) {
    selectedStyle = s;
    return this;
}

Button* Button::DisabledStyle(const StateStyle& s) {
    disabledStyle = s;
    return this;
}

Button* Button::ActiveStyle(const StateStyle& s) {
    activeStyle = s;
    hasActiveStyle = true;
    return this;
}
Button* Button::DropdownCaret(bool v) {
    dropdown = v;
    return this;
}
Button* Button::Custom(Rgba c) {
    return Custom(ButtonCustomVariant::New(cx->app)
                      .Color(c)
                      .Foreground(c)
                      .Hover(RgbaOpacity(c, 0.1f))
                      .Active(RgbaOpacity(c, 0.2f)));
}
Button* Button::Custom(const ButtonCustomVariant& value) {
    customVariant = value;
    custom = value.color;
    hasCustom = true;
    variant = ButtonVariant::Custom;
    return this;
}
Button* Button::Extra(El* e) {
    extra = e;
    if (e) children.Append(a, e);
    return this;
}
Button* Button::Child(El* e) {
    if (e) {
        if (!extra) extra = e;
        children.Append(a, e);
    }
    return this;
}
Button* Button::Children(El** values, int count) {
    for (int i = 0; values && i < count; i++) Child(values[i]);
    return this;
}
Button* Button::Loading(bool v) {
    loading = v;
    return this;
}
Button* Button::Disabled(bool v) {
    disabled = v;
    return this;
}
Button* Button::Bg(Background c) {
    callerBg = c;
    hasCallerBg = true;
    return this;
}
Button* Button::Bg(Rgba c) {
    return Bg(Background(c));
}
Button* Button::WithSize(UiSize s) {
    size = s;
    return this;
}
Button* Button::Size(float px) {
    sizePx = px;
    return this;
}
Button* Button::LoadingIcon(IconName n) {
    loadingIcon = n;
    return this;
}
Button* Button::TabIndex(int v) {
    tabIndex = v;
    return this;
}
Button* Button::TabStop(bool v) {
    tabStop = v;
    return this;
}
Button* Button::FocusRing(bool v) {
    focusRing = v;
    return this;
}
Button* Button::TrackFocus(FocusHandle handle) {
    focus = handle;
    hasFocus = handle.IsValid();
    return this;
}
Button* Button::Tooltip(Str s) {
    return TooltipWithAction(s, 0);
}
Button* Button::TooltipWithAction(Str s, uint32_t action, const char* context) {
    tooltip = s;
    tooltipAction = action;
    tooltipActionContext = context;
    return this;
}
Button* Button::TooltipPlacement(gpui::Placement placement) {
    tooltipPlacement = (int8_t)placement;
    return this;
}
Button* Button::TooltipShowDelay(int ms) {
    tooltipShowDelayMs = ms;
    return this;
}
Button* Button::AccessibilityLabel(Str s) {
    accessibilityLabel = s;
    return this;
}
Button* Button::AccessibilityId(Str s) {
    accessibilityId = s;
    return this;
}
Button* Button::Role(AccessibilityRole value) {
    accessibilityRole = value;
    hasAccessibilityRole = true;
    return this;
}
Button* Button::Toggled(bool v) {
    accessibilityToggled = v;
    hasAccessibilityToggled = true;
    return this;
}
Button* Button::AriaExpanded(bool expanded) {
    accessibilityExpanded = expanded;
    hasAccessibilityExpanded = true;
    return this;
}
Button* Button::AriaSelected(bool value) {
    accessibilitySelected = value;
    hasAccessibilitySelected = true;
    return this;
}
Button* Button::ActiveDescendant(bool active) {
    accessibilityActiveDescendant = active;
    return this;
}
Button* Button::HoverGroup(bool v) {
    hoverGroup = v;
    return this;
}
Button* Button::HoverGroupHeld(bool v) {
    hoverGroupHeld = v;
    return this;
}
Button* Button::OnClick(Listener l) {
    onClick = l;
    return this;
}
Button* Button::OnHover(Listener l) {
    onHover = l;
    return this;
}
Button* Button::OnClickAction(uint32_t action, int64_t arg) {
    clickAction = action;
    clickActionArg = arg;
    return this;
}

// A disabled button keeps Enter and Space from the elements around it, as a
// click already stays on the button.
static void SwallowDisabledActivation(void*, Ctx* cx, const KeyEvent* ev) {
    if (!ev || !cx) {
        return;
    }
    if ((ev->vk == KeyReturn || ev->vk == KeySpace) && !ev->shift &&
        !ev->ctrl && !ev->alt && !ev->platform && !ev->function) {
        // Key handlers stop the bubble with propagate, not the mouse flag.
        const_cast<KeyEvent*>(ev)->propagate = false;
    }
}

El* Button::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    const Rgba clear = Rgba8(0, 0, 0, 0);
    const Rgba transparentWhite = Rgba8(255, 255, 255, 0);
    const bool dark = ThemeGet(cx->app) == ThemeMode::Dark;
    // ButtonVariant::bg_color / hovered / active / border_color / text_color,
    // in button.rs. Every fill a variant paints is a *token* there —
    // `tokens.button_primary_hover` and not a mix computed at the call — so
    // that a theme file naming `button.primary.hover.background` is honoured.
    // The mixes this used to do are still the numbers, but they live in
    // `ThemeFillDerived` as the fallbacks schema.rs spells, which is the one
    // place they belong.
    //
    // bg, hover and press are Backgrounds, not colours: a theme may spell any
    // of them as a gradient, and a button is where most of them land.
    Background bg = th.tokens.button, hover = th.tokens.buttonHover,
               press = th.tokens.buttonActive;
    Rgba fg = th.buttonFg, bd = th.inputBorder;
    // Built-in variants that change their ink on hover.
    Rgba fgHover = {};
    bool hasFgHover = false;
    // The status variants keep their accent around because `outline` re-derives
    // its three fills from it — `outline_background` is written against
    // `tokens.danger` and friends, not against the `button_danger` family.
    Background accent = {};
    bool hasAccent = false;
    switch (variant) {
        case ButtonVariant::Secondary:
            bg = th.tokens.buttonSecondary;
            fg = th.buttonSecondaryFg;
            hover = th.tokens.buttonSecondaryHover;
            press = th.tokens.buttonSecondaryActive;
            bd = th.border;
            break;
        case ButtonVariant::Primary:
            bg = th.tokens.buttonPrimary;
            fg = th.buttonPrimaryFg;
            hover = th.tokens.buttonPrimaryHover;
            press = th.tokens.buttonPrimaryActive;
            bd = th.primary;
            break;
        case ButtonVariant::Danger:
            accent = th.tokens.danger;
            hasAccent = true;
            bg = th.tokens.buttonDanger;
            fg = th.buttonDangerFg;
            hover = th.tokens.buttonDangerHover;
            press = th.tokens.buttonDangerActive;
            bd = th.buttonDanger;
            break;
        case ButtonVariant::Success:
            accent = th.tokens.success;
            hasAccent = true;
            bg = th.tokens.buttonSuccess;
            fg = th.buttonSuccessFg;
            hover = th.tokens.buttonSuccessHover;
            press = th.tokens.buttonSuccessActive;
            bd = th.buttonSuccess;
            break;
        case ButtonVariant::Warning:
            accent = th.tokens.warning;
            hasAccent = true;
            bg = th.tokens.buttonWarning;
            fg = th.buttonWarningFg;
            hover = th.tokens.buttonWarningHover;
            press = th.tokens.buttonWarningActive;
            bd = th.buttonWarning;
            break;
        case ButtonVariant::Info:
            accent = th.tokens.info;
            hasAccent = true;
            bg = th.tokens.buttonInfo;
            fg = th.buttonInfoFg;
            hover = th.tokens.buttonInfoHover;
            press = th.tokens.buttonInfoActive;
            bd = th.buttonInfo;
            break;
        case ButtonVariant::Ghost:
            bg = clear;
            fg = th.secondaryFg;
            hover = dark ? BackgroundOpacity(th.tokens.accent, 0.5f)
                         : th.tokens.accent;
            press = th.tokens.buttonActive;
            fgHover = th.accentFg;
            hasFgHover = true;
            bd = clear;
            break;
        case ButtonVariant::Text:
            // Link and Text paint no fill in any state — what changes under
            // the pointer is the text colour, which `HoverFg` carries.
            bg = clear;
            fg = RgbaOpacity(th.foreground, 0.9f);
            fgHover = th.foreground;
            hasFgHover = true;
            hover = clear;
            press = clear;
            bd = clear;
            break;
        case ButtonVariant::Link:
            bg = clear;
            fg = th.link;
            fgHover = th.linkHover;
            hasFgHover = true;
            hover = clear;
            press = clear;
            bd = clear;
            break;
        default:
            break;
    }
    if (hasCustom) {
        fg = customVariant.foreground;
        bd = outline ? RgbaMixOklab(customVariant.color, transparentWhite, 0.4f)
                     : customVariant.color;
        bg = RgbaMixOklab(customVariant.color, clear, 0.2f);
        hover = customVariant.hover;
        press = customVariant.active;
    }
    if (outline && !hasCustom) {
        // outline_background(state): the semantic token at 0.1 / 0.2 / 0.4,
        // and Default on the input colour mixed toward transparent instead.
        if (hasAccent) {
            bg = BackgroundOpacity(accent, 0.1f);
            bd = RgbaOpacity(accent.color, 0.6f);
            hover = BackgroundOpacity(accent, 0.2f);
            press = BackgroundOpacity(accent, 0.4f);
        } else if (variant == ButtonVariant::Primary) {
            bg = BackgroundOpacity(th.tokens.primary, 0.1f);
            fg = th.primary;
            hover = BackgroundOpacity(th.tokens.primaryHover, 0.2f);
            press = BackgroundOpacity(th.tokens.primaryActive, 0.4f);
        } else if (variant == ButtonVariant::Secondary) {
            bg = BackgroundOpacity(th.tokens.secondary, 0.1f);
            fg = th.secondaryFg;
            hover = BackgroundOpacity(th.tokens.secondaryHover, 0.2f);
            press = BackgroundOpacity(th.tokens.secondaryActive, 0.4f);
        } else if (variant == ButtonVariant::Ghost ||
                   variant == ButtonVariant::Link ||
                   variant == ButtonVariant::Text) {
            // Transparent in every state, outlined or not.
        } else {
            bg = th.inputBg;
            hover = RgbaMixOklab(th.inputBorder, clear, 0.5f);
            press = RgbaMixOklab(th.inputBorder, clear, 0.7f);
        }
    }
    // normal_style.fg: what the focus line is drawn in, before a selected or
    // disabled state recolours the label.
    Rgba normalFg = fg;
    bool showsSelected = ShowsSelectedStyle();
    if (showsSelected) {
        // ButtonVariant::selected: Ghost keeps its distinct persistent
        // secondary surface, while Link and Text remain transparent.
        switch (variant) {
            case ButtonVariant::Ghost:
                bg = th.tokens.secondaryActive;
                break;
            case ButtonVariant::Link:
            case ButtonVariant::Text:
                bg = clear;
                break;
            default:
                bg = press;
                break;
        }
    }
    Rgba enabledFg = fg;
    if (disabled) {
        // ButtonVariant::disabled: the enabled look at DISABLED_OPACITY.
        // Text on a fill is composited onto the theme background so the
        // faded fill does not show through. Only Default and outlined
        // variants keep a faded border; the others have none.
        bool transparentFill = !bg.gradient && bg.color.a == 0;
        fg = transparentFill ? RgbaOpacity(fg, kDisabledOpacity)
                             : DisabledOnFill(fg, th);
        bg = BackgroundOpacity(bg, kDisabledOpacity);
        if (outline || variant == ButtonVariant::Default) {
            bd = RgbaOpacity(bd, kDisabledOpacity);
        } else {
            bd = clear;
        }
        if (hasCallerBg) {
            // The caller's fill stays as it is, so the text has to show
            // the state.
            bg = callerBg;
            fg = RgbaOpacity(enabledFg, kDisabledOpacity);
        }
    } else if (hasCallerBg) {
        bg = callerBg;
    }
    // state_style.rs resolve_style: whatever the caller asked for goes on last
    // and only for the fields it named — the value state, then disabled.
    const StateStyle* active[2] = {showsSelected ? &selectedStyle : nullptr,
                                   disabled ? &disabledStyle : nullptr};
    StateStyle resolved = StateStyleResolve(StateStyle{}, active, 2);
    float borderW = 1;
    if (resolved.Has(StateFieldBg)) {
        bg = resolved.style.bg;
    }
    if (resolved.Has(StateFieldFg)) {
        fg = resolved.style.color;
    }
    if (resolved.Has(StateFieldBorder)) {
        borderW = resolved.style.border;
        bd = resolved.style.borderColor;
    }
    if (resolved.Has(StateFieldHoverBg)) {
        hover = resolved.style.hoverBg;
    }
    if (resolved.Has(StateFieldActiveBg)) {
        press = resolved.style.activeBg;
    }
    // crates/ui/src/button: h_5/px_1, h_6/px_2, h_8/px_2p5, h_8/px_3, with a
    // tighter px when compact. Buttons do not use the generic control height.
    float h = Rems(cx, 2);
    float padX = Rems(cx, compact ? 0.5f : 0.625f);
    if (size == UiSize::XSmall) {
        h = Rems(cx, 1.25f);
        padX = Rems(cx, 0.25f);
    } else if (size == UiSize::Small) {
        h = Rems(cx, 1.5f);
        padX = Rems(cx, compact ? 0.375f : 0.5f);
    } else if (size == UiSize::Large) {
        padX = Rems(cx, compact ? 0.5f : 0.75f);
    }
    // button.rs: `label.is_none() && children.is_empty()` is an Icon Button —
    // a square of the size's own side and no padding at all, rather than the
    // h/px pair a labelled button takes. `.icon()` is not a child in Rust, so
    // an icon alone still lands here; `extra` is what a `.child()` is here.
    bool iconOnly = !label.s && len(children) == 0;
    if (iconOnly) {
        h = Rems(cx, size == UiSize::XSmall  ? 1.25f
                     : size == UiSize::Small ? 1.5f
                                             : 2.f);
        padX = 0;
    }
    if (variant == ButtonVariant::Text || variant == ButtonVariant::Link) {
        padX = 0;
        h = 0;
        iconOnly = false;
    }
    // Size::Size(px): a square of that size, with no room for a label.
    if (sizePx > 0) {
        h = sizePx;
        padX = 0;
    }
    // button.rs: gap_1 at the two small sizes, gap_2 above them.
    float gap = Rems(
        cx, (size == UiSize::XSmall || size == UiSize::Small) ? 0.25f : 0.5f);
    // `icon_size`: the button's own size, and three quarters of it when the
    // caller gave a pixel size. Icon::with_size then resolves it —
    // size_3 / size_3p5 / size_4 / size_6.
    float iconPx = ButtonIconSizePx(cx, size, 0);
    if (sizePx > 0) {
        iconPx = sizePx * 0.75f;
    }
    if (contentIconPx > 0) {
        iconPx = contentIconPx;
    }
    if (contentGap > 0) {
        gap = contentGap;
    }
    // The unstyled Button takes the interaction gate here. Loading is inert
    // without taking disabled styling, so its visual state stays separate
    // while Base still removes its focus and activation behavior.
    bool interactive = !(disabled || loading);
    float rounding = th.radius;
    if (rounded == ButtonRounded::None)
        rounding = 0;
    else if (rounded == ButtonRounded::Small)
        rounding = th.radius * 0.5f;
    else if (rounded == ButtonRounded::Large)
        rounding = th.radius * 2.f;
    else if (rounded == ButtonRounded::Size)
        rounding = roundedPx;
    if (resolved.Has(StateFieldRadius)) rounding = resolved.style.radius;
    // Only borderless variants use this; the others tint their border. Text
    // and Link have no padding, so their line goes outside; a ghost has no
    // fill, so its line sits on the edge; a filled variant draws it inside
    // in its normal foreground at FOCUS_LINE_OPACITY, which the theme keeps
    // legible on that fill.
    FocusLine focusLine = FocusLine::Inside;
    if (variant == ButtonVariant::Text || variant == ButtonVariant::Link) {
        focusLine = FocusLine::Outside;
    } else if (variant == ButtonVariant::Ghost) {
        focusLine = FocusLine::Edge;
    }
    AccessibilityRole role = hasAccessibilityRole ? accessibilityRole
                             : variant == ButtonVariant::Link
                                 ? AccessibilityRole::Link
                                 : AccessibilityRole::Button;
    El* e = gpui::Button::New(cx, id, !interactive)
                ->Role(role)
                ->AriaDisabled(!interactive)
                ->TabIndex(tabIndex)
                // Base already drops a disabled button out of the tab order.
                // Restoring the caller's stop here would put it back.
                ->TabStop(tabStop && interactive);
    KeyboardFocusRing(e, focusRing)
        ->FocusLineStyle(focusLine, RgbaOpacity(normalFg, kFocusLineOpacity));
    // PathId already named the button's own focus. A caller handle replaces
    // it, the way Button::track_focus replaces the keyed handle at render.
    if (hasFocus) {
        e->TrackFocus(focus);
    }
    bool rtl = LayoutIsRtl(cx->app);
    e = e->FlexRowDir(cx->app)
            ->H(h > 0 ? h : kAuto)
            ->PadX(padX)
            ->ItemsCenter()
            ->JustifyCenter()
            ->LineHeight(1.25f)
            ->Gap(gap)
            ->Corners((rtl ? cornerTR : cornerTL) ? rounding : 0.f,
                      (rtl ? cornerTL : cornerTR) ? rounding : 0.f,
                      (rtl ? cornerBL : cornerBR) ? rounding : 0.f,
                      (rtl ? cornerBR : cornerBL) ? rounding : 0.f);
    if (accessibilityId.s) {
        e->AccessibilityId(accessibilityId);
    }
    if (hasAccessibilityToggled) {
        e->AriaToggled(accessibilityToggled ? AccessibilityToggled::True
                                            : AccessibilityToggled::False);
    }
    if (hasAccessibilityExpanded) {
        e->AriaExpanded(accessibilityExpanded);
    }
    if (hasAccessibilitySelected) {
        e->AriaSelected(accessibilitySelected);
    }
    if (accessibilityActiveDescendant) {
        e->AriaActiveDescendant();
    }
    if (accessibilityLabel.s) {
        e->AriaLabel(accessibilityLabel);
    } else if (label.s) {
        e->AriaLabel(label);
    } else if (tooltip.s) {
        // Icon-only buttons use their tooltip as the accessible name, the
        // same fallback `Button::accessibility_label` takes upstream.
        e->AriaLabel(tooltip);
    }
    if (justifyStart) {
        e->JustifyStart();
    }
    if (sizePx > 0) {
        e->W(sizePx);
    } else if (iconOnly) {
        e->W(h);
    } else if (compact && h > 0) {
        // button.rs: compact is `min_w_5` / `min_w_6` / `min_w_8` beside the
        // tighter px, so a labelled compact button is never narrower than it
        // is tall — which is what keeps a pagination page number square.
        e->MinW(h);
    }
    // button.rs gives a border width only to the Default variant and to an
    // outlined one — `when(variant.is_default() || outline, border_*_1)`;
    // every other variant names a border colour and has no border to paint
    // it on. A state style that names a border brings its own width.
    bool hasBorder = variant == ButtonVariant::Default || outline ||
                     resolved.Has(StateFieldBorder);
    if (bd.a && hasBorder) {
        if (joined) {
            // A joined child draws only the edges the group left it, and
            // keeps only the corner radii the group assigned it.
            if (edgeT) {
                e->BorderT(borderW, bd);
            }
            if (edgeB) {
                e->BorderB(borderW, bd);
            }
            if (edgeL) {
                e->BorderS(borderW, bd, cx->app);
            }
            if (edgeR) {
                e->BorderE(borderW, bd, cx->app);
            }
        } else {
            e->Border(borderW, bd);
        }
    }
    if (bg.gradient || bg.color.a) {
        e->Bg(bg);
    }
    if (!disabled && th.shadow && variant == ButtonVariant::Custom &&
        customVariant.shadow) {
        // Styled::shadow_xs at the pinned GPUI checkin: Tailwind's
        // 0 1px 2px 0 black/5%. This was retained but could not be painted
        // before El acquired the source BoxShadow value above.
        BoxShadow shadow = {0, 1, 2, 0, Rgba8(0, 0, 0, 13), false};
        e->Shadows(&shadow, 1);
    }
    if (interactive && onClick.IsValid()) {
        e->OnClick(onClick);
    }
    if (interactive && clickAction) {
        e->OnClickAction(clickAction, clickActionArg);
    }
    // `when(loading, on_click(stop_propagation))`: a loading button neither
    // activates nor lets the click reach whatever wraps it — a DialogClose
    // wrapper must not close the dialog for a button that is busy.
    if (loading) {
        e->StopClick();
    }
    // The ink the label and the icons inherit, so the pointer can move it:
    // `text_color(normal_style.fg)` on the root, with `hover` and `active`
    // refining it. Only the caret names a colour of its own, since Rust
    // builds it from `normal_style.fg` and it does not follow the state.
    e->Fg(fg);
    // button.rs always registers hover, and leaves that style empty while
    // the button is selected, disabled or loading. GPUI only refreshes its
    // cached hover bit while a hover style is present, so skipping the
    // registration left the last hover colour on after unselect. Hover here
    // is the hit test each frame, so the fill is simply not set in those
    // states and the next frame already agrees with the pointer. Active
    // stays on the interactive button only.
    if (interactive && !showsSelected) {
        e->HoverBg(hover);
        // A caller background replaces the variant's pressed fill. Otherwise
        // the fill stays the variant's active color.
        if (!(hasActiveStyle && activeStyle.Has(StateFieldBg))) {
            e->ActiveBg(press);
        }
        if (hasCustom && customVariant.hasHoverForeground) {
            // Active applies after hover, so pressing the button restores
            // the normal ink even while it remains under the pointer.
            e->Hover(StateStyle().Fg(customVariant.hoverForeground))
                ->Active(StateStyle().Fg(fg));
        } else if (hasFgHover) {
            e->HoverFg(fgHover);
        }
        // Registered beside hover and active, so it yields to selected,
        // disabled and loading the way Rust's `when(!disabled && !selected)`
        // and `when(interactive)` do. The paint asks the group only where the
        // element's own hover and active have nothing to say, which is the
        // order the two refinements are applied in.
        if (hoverGroup) {
            Background idle = BackgroundOpacity(hover, 0.5f);
            if (hoverGroupHeld) {
                e->Bg(idle);
            }
            e->GroupHoverBg(idle);
        }
    }
    // Pressed refinements apply to a normal button, and to a selected or
    // open one when the caller asked. Disabled and loading are not
    // interactive, so they never take the extra style.
    if (interactive && (!showsSelected || hasActiveStyle) && hasActiveStyle &&
        activeStyle.set) {
        e->Active(activeStyle);
    }
    if (interactive && onHover.IsValid()) e->OnHover(onHover);
    // Base keeps the pointer from what is around a disabled button. A button
    // disabled while it holds focus keeps its activation keys the same way.
    if (disabled) {
        e->OnKeyDown(Listen(cx, &SwallowDisabledActivation))
            ->OnKeyUp(Listen(cx, &SwallowDisabledActivation));
    }
    // button.rs: `cursor_default`, and the hand only for the two variants that
    // look like a link rather than a button. A ghost button is still a button,
    // so it keeps the arrow.
    if (interactive &&
        (variant == ButtonVariant::Link || variant == ButtonVariant::Text)) {
        e->Cursor(CursorKind::Pointer);
    }
    if (tooltip.s) {
        Str shortcut;
        BoundKeystrokes binding;
        if (tooltipAction &&
            KeystrokesForAction(tooltipAction, tooltipActionContext,
                                &binding)) {
            shortcut = KbdFormatStr(cx, binding);
        }
        e->Tip(tooltip, shortcut);
        // A button named by its tooltip needs no repeated description.
        if (accessibilityLabel.s || label.s) e->AriaDescription(tooltip);
        if (tooltipPlacement >= 0) {
            e->TipPlacement(tooltipPlacement);
        }
        if (tooltipShowDelayMs >= 0) {
            e->TipShowDelay(tooltipShowDelayMs);
        }
    }
    // button.rs fades the whole button while it loads rather than dimming its
    // colours one by one, and says why: Ghost, Link and Text have no
    // background for an alpha to show up on.
    if (loading && !disabled) {
        e->Opacity(0.8f);
    }
    // An otherwise text-only loading button reserves the same leading slot
    // for the spinner as a button with an icon.
    if (buttonIcon) {
        buttonIcon->Loading(loading)->Size(iconPx);
        if (loadingIcon != IconName::None) buttonIcon->LoadingIcon(loadingIcon);
        if (El* ic = buttonIcon->IntoEl()) e->Child(ic);
    } else if (loading || icon != IconName::None) {
        El* ic = nullptr;
        if (loading) {
            Spinner* wait = Spinner::New(cx)->Size(iconPx);
            if (loadingIcon != IconName::None) wait->Icon(loadingIcon);
            ic = wait->IntoEl();
        } else {
            ic = IconEl(a, icon, iconPx);
        }
        if (hasIconColor && !loading) {
            ic->Fg(iconColor);
        }
        e->Child(ic);
    }
    if (label.s) {
        // button_text_size: text_xs, text_sm for Small and Medium, then
        // text_base — the Input ladder.
        float textPx = contentTextPx > 0 ? contentTextPx : UiButtonTextPx(size);
        El* text = TextEl(a, label)->Font(textPx)->Truncate();
        if (contentLineH > 0) {
            text->LineHeight(contentLineH / textPx);
        }
        // ButtonVariant::underline: only the link looks like a link.
        if (variant == ButtonVariant::Link) {
            text->Underline();
        }
        e->Child(text);
    }
    for (El* child : children) e->Child(child);
    if (iconRight != IconName::None) {
        e->Child(IconEl(a, iconRight, iconPx));
    }
    if (dropdown) {
        // dropdown_caret adds the caret and nothing else: a DropdownButton's
        // seam is the border between its two buttons, not a rule inside one.
        // Caret::new(size): xs and sm keep their own icon size, everything
        // else — Large included — takes the medium one, at three quarters of
        // the button's own ink.
        float caretPx = Rems(cx, size == UiSize::XSmall  ? 0.75f
                                 : size == UiSize::Small ? 0.875f
                                                         : 1.f);
        e->Child(IconEl(a, IconName::ChevronDown, caretPx)
                     ->Fg(RgbaOpacity(fg, 0.75f)));
        // caret_color: disabled uses the disabled foreground, still at 0.75.
    }
    // A primary button that can be activated offers itself to the dialog
    // whose footer is being built. The last of several wins. A popup trigger
    // commits nothing, so it is no default action.
    if (variant == ButtonVariant::Primary && interactive && tabStop &&
        !popupTrigger) {
        DialogNotePrimaryButton(e);
    }
    return e;
}

Toggle* Toggle::New(Ctx* cx, Str id) {
    Toggle* out = ArenaNew<Toggle>(cx->a);
    out->a = cx->a;
    out->cx = cx;
    out->id = id;
    return out;
}

Toggle* Toggle::TooltipShowDelay(int ms) {
    tooltipShowDelayMs = ms;
    return this;
}

Toggle* Toggle::Tooltip(Str value) {
    tooltip = value;
    return this;
}
Toggle* Toggle::Label(Str value) {
    if (!label.s) label = value;
    if (value.s) {
        El* text = TextEl(a, value);
        labelChildren.Append(a, text);
        Child(text);
    }
    return this;
}
Toggle* Toggle::Icon(IconName value) {
    icon = value;
    return this;
}
Toggle* Toggle::Child(El* value) {
    if (value) children.Append(a, value);
    return this;
}
Toggle* Toggle::Checked(bool value) {
    checked = value;
    return this;
}
Toggle* Toggle::W(float value) {
    width = value;
    return this;
}
Toggle* Toggle::OnClick(Listener value) {
    onClick = value;
    return this;
}
Toggle* Toggle::BorderCorners(bool tl, bool tr, bool br, bool bl) {
    cornerTL = tl;
    cornerTR = tr;
    cornerBR = br;
    cornerBL = bl;
    return this;
}
Toggle* Toggle::BorderEdges(bool top, bool right, bool bottom, bool left) {
    edgeT = top;
    edgeR = right;
    edgeB = bottom;
    edgeL = left;
    return this;
}
Toggle* Toggle::WithVariant(ToggleVariant value) {
    variant = value;
    return this;
}
Toggle* Toggle::Ghost() {
    return WithVariant(ToggleVariant::Ghost);
}
Toggle* Toggle::Outline() {
    return WithVariant(ToggleVariant::Outline);
}
Toggle* Toggle::Disabled(bool value) {
    disabled = value;
    return this;
}
Toggle* Toggle::WithSize(UiSize value) {
    size = value;
    return this;
}
Toggle* Toggle::BorderColor(Rgba value) {
    callerBorder = value;
    hasCallerBorder = true;
    return this;
}

El* Toggle::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    StateStyle pressed;
    pressed.Bg(th.tokens.accent).Fg(th.accentFg);
    gpui::ToggleStyles styles;
    styles.Pressed(pressed);
    StateStyle instance;
    instance.Fg(th.foreground);
    if (variant == ToggleVariant::Outline && edgeL && edgeR && edgeT && edgeB) {
        // All four edges: one border, which follows the rounded corners the
        // way Rust's four border_*_1 do. Fewer edges paint as per-side
        // widths, which follow the corners as well.
        instance.Border(1, th.border);
        instance.Bg(th.tokens.background);
    } else if (variant == ToggleVariant::Outline) {
        bool rtl = LayoutIsRtl(cx->app);
        if (rtl ? edgeR : edgeL) instance.BorderL(1, th.border);
        if (rtl ? edgeL : edgeR) instance.BorderR(1, th.border);
        if (edgeT) instance.BorderT(1, th.border);
        if (edgeB) instance.BorderB(1, th.border);
        instance.Bg(th.tokens.background);
    }
    StateStyle disabledLook;
    Rgba disabledFg = checked ? DisabledOnFill(th.accentFg, th)
                              : RgbaOpacity(th.foreground, kDisabledOpacity);
    disabledLook.Fg(disabledFg);
    if (checked) {
        disabledLook.Bg(BackgroundOpacity(th.tokens.accent, kDisabledOpacity));
    }
    if (variant == ToggleVariant::Outline) {
        disabledLook.Border(1, RgbaOpacity(th.border, kDisabledOpacity));
    }
    styles.Disabled(disabledLook);
    El* root = gpui::Toggle::New(cx, id, checked, disabled, onClick, &styles,
                                 &instance)
                   ->FlexRowDir(cx->app)
                   ->LineHeight(1.25f)
                   ->ItemsCenter()
                   ->JustifyCenter();

    // toggle.rs: text_xs / text_sm / text_sm / text_base, the Input ladder,
    // with h_5/px_0p5, h_6/px_1, h_8/px_2 and h_9/px_3.
    float h = Rems(cx, 2);
    float pad = Rems(cx, 0.5f);
    float font = 14.f;
    if (size == UiSize::XSmall) {
        h = Rems(cx, 1.25f);
        pad = Rems(cx, 0.125f);
        font = 12.f;
    } else if (size == UiSize::Small) {
        h = Rems(cx, 1.5f);
        pad = Rems(cx, 0.25f);
        font = 14.f;
    } else if (size == UiSize::Large) {
        h = Rems(cx, 2.25f);
        pad = Rems(cx, 0.75f);
        font = 16.f;
    }
    bool rtl = LayoutIsRtl(cx->app);
    root->MinW(h)->H(h)->PadX(pad)->Corners(
        (rtl ? cornerTR : cornerTL) ? th.radius : 0.f,
        (rtl ? cornerTL : cornerTR) ? th.radius : 0.f,
        (rtl ? cornerBL : cornerBR) ? th.radius : 0.f,
        (rtl ? cornerBR : cornerBL) ? th.radius : 0.f);
    if (width != kAuto) root->W(width);
    // Always register hover. GPUI refreshes a cached hover style only while
    // one is present, so a checked toggle that skipped it kept the accent
    // colour after another item unchecked it while the pointer rested
    // elsewhere. The style is a no-op unless the item can hover. This tree
    // reads hover from the pointer each frame, and the no-op is that gate.
    if (!disabled && !checked) {
        root->HoverBg(th.tokens.accent)->HoverFg(th.accentFg);
    }
    KeyboardFocusRing(root)->FocusLineStyle(FocusLine::Edge);
    if (label.s) root->AriaLabel(label);
    if (tooltip.s) {
        root->Tip(tooltip);
        if (label.s) {
            root->AriaDescription(tooltip);
        } else {
            root->AriaLabel(tooltip);
        }
        if (tooltipShowDelayMs >= 0) {
            root->TipShowDelay(tooltipShowDelayMs);
        }
    }
    if (icon != IconName::None) root->Child(IconEl(a, icon, Rems(cx, 1)));
    for (El* text : labelChildren) text->Font(font);
    for (El* child : children) root->Child(child);
    if (hasCallerBorder) {
        // Paint reapplies a semantic refinement after the chained style, so
        // the caller's border has to be that refinement to outrank disabled.
        Style caller = {};
        caller.border = 1;
        caller.borderColor = callerBorder;
        root->Refine(caller, StyleFieldBorder | StyleFieldBorderColor);
        root->Border(1, callerBorder);
    }
    return root;
}

Toggle* ToggleVariants::WithVariant(Toggle* toggle, ToggleVariant variant) {
    return toggle ? toggle->WithVariant(variant) : nullptr;
}
Toggle* ToggleVariants::Ghost(Toggle* toggle) {
    return toggle ? toggle->Ghost() : nullptr;
}
Toggle* ToggleVariants::Outline(Toggle* toggle) {
    return toggle ? toggle->Outline() : nullptr;
}

ToggleGroup* ToggleGroup::New(Ctx* cx, Str id) {
    ToggleGroup* out = ArenaNew<ToggleGroup>(cx->a);
    out->a = cx->a;
    out->cx = cx;
    out->id = id;
    return out;
}
ToggleGroup* ToggleGroup::Child(Toggle* value) {
    if (value) items.Append(a, value);
    return this;
}
ToggleGroup* ToggleGroup::Children(Toggle** values, int count) {
    for (int i = 0; values && i < count; i++) Child(values[i]);
    return this;
}
ToggleGroup* ToggleGroup::OnClick(Listener value) {
    onClick = value;
    return this;
}
ToggleGroup* ToggleGroup::Segmented(bool value) {
    segmented = value;
    return this;
}
ToggleGroup* ToggleGroup::Single(bool value) {
    single = value;
    return this;
}
ToggleGroup* ToggleGroup::WithSize(UiSize value) {
    size = value;
    return this;
}
ToggleGroup* ToggleGroup::WithVariant(ToggleVariant value) {
    variant = value;
    return this;
}
ToggleGroup* ToggleGroup::Ghost() {
    return WithVariant(ToggleVariant::Ghost);
}
ToggleGroup* ToggleGroup::Outline() {
    return WithVariant(ToggleVariant::Outline);
}
ToggleGroup* ToggleGroup::Disabled(bool value) {
    disabled = value;
    return this;
}
ToggleGroup* ToggleGroup::AccessibilityLabel(Str value) {
    accessibilityLabel = value;
    return this;
}
ToggleGroup* ToggleGroup::AccessibilityId(Str value) {
    accessibilityId = value;
    return this;
}

struct ToggleGroupState {
    Vec<bool> checked;
    Listener onClick = {};
    bool single = false;

    ~ToggleGroupState() { VecReset(checked); }

    static void OnChildClick(ToggleGroupState* self, Ctx* cx, const ClickEvent*,
                             int64_t ix) {
        int count = len(self->checked);
        if (ix < 0 || ix >= count) return;
        // The current render supplies one shared snapshot for the group.
        // Every activation derives its result from that snapshot.
        Vec<bool> next;
        VecResize(next, count);
        for (int i = 0; i < count; i++) {
            next[i] = !self->single && self->checked[i];
        }
        next[(int)ix] = !self->checked[(int)ix];
        ToggleGroupEvent event{next.els, count};
        ListenerCall(cx->app, cx->win, self->onClick, &event);
        VecReset(next);
    }
};

El* ToggleGroup::IntoEl() {
    Entity<ToggleGroupState> state;
    ToggleGroupState* stored = nullptr;
    if (onClick.IsValid() && !disabled) {
        state = ElementStateEntity<ToggleGroupState>(
            cx, id, StrL("gpui::component::ToggleGroupState"));
        stored = state.Get(cx);
        if (stored) {
            VecClear(stored->checked);
            for (Toggle* item : items)
                VecAppend(stored->checked, item->checked);
            stored->onClick = onClick;
            stored->single = single;
        }
    }

    El* root = gpui::ToggleGroup::New(cx, id, Axis::Horizontal);
    if (accessibilityLabel.s) root->AriaLabel(accessibilityLabel);
    if (accessibilityId.s) root->AccessibilityId(accessibilityId);
    El* row = Div(a)->FlexRowDir(cx->app)->ItemsCenter();
    if (!segmented) row->Gap(Rems(cx, 0.5f));
    int n = len(items);
    for (int i = 0; i < n; i++) {
        Toggle* item = items[i];
        item->Disabled(disabled || item->disabled)
            ->WithSize(size)
            ->WithVariant(variant);
        if (segmented && n > 1) {
            if (i == 0) {
                item->BorderCorners(true, false, false, true)
                    ->BorderEdges(true, true, true, true);
            } else if (i == n - 1) {
                item->BorderCorners(false, true, true, false)
                    ->BorderEdges(true, true, true, false);
            } else {
                item->BorderCorners(false, false, false, false)
                    ->BorderEdges(true, true, true, false);
            }
        }
        item->OnClick(stored
                          ? ListenTo(state, &ToggleGroupState::OnChildClick, i)
                          : Listener{});
        row->Child(item->IntoEl());
    }
    if (segmented && n > 1) {
        PaintChildFocusRingsAbove(row);
    }
    return root->Child(row);
}

ToggleGroup* ToggleVariants::WithVariant(ToggleGroup* group,
                                         ToggleVariant variant) {
    return group ? group->WithVariant(variant) : nullptr;
}
ToggleGroup* ToggleVariants::Ghost(ToggleGroup* group) {
    return group ? group->Ghost() : nullptr;
}
ToggleGroup* ToggleVariants::Outline(ToggleGroup* group) {
    return group ? group->Outline() : nullptr;
}

DropdownButton* DropdownButton::New(Ctx* cx, Str id) {
    DropdownButton* d = ArenaNew<DropdownButton>(cx->a);
    d->a = cx->a;
    d->cx = cx;
    d->id = id;
    return d;
}
DropdownButton* DropdownButton::Button_(Button* b) {
    button = b;
    return this;
}
DropdownButton* DropdownButton::Menu(PopupMenu* m) {
    menu = m;
    return this;
}
DropdownButton* DropdownButton::Selected(bool v) {
    selected = v;
    return this;
}
DropdownButton* DropdownButton::Disabled(bool v) {
    disabled = v;
    return this;
}
DropdownButton* DropdownButton::MenuAccessibilityLabel(Str label) {
    menuAccessibilityLabel = label;
    return this;
}

// The props the two halves share. An outer variant or size applies to both;
// when either is unset the inner button's own becomes the shared value, so a
// caller can style the split from either level. Nothing here is invented for
// the caret: `compact`, `loading` and the tooltip stay on the action button.
static ButtonVariant DropdownVariant(const DropdownButton& d) {
    if (d.hasVariant) {
        return d.variant;
    }
    return d.button ? d.button->variant : ButtonVariant::Default;
}
static UiSize DropdownSize(const DropdownButton& d) {
    if (d.hasSize) {
        return d.size;
    }
    return d.button ? d.button->size : UiSize(UiSize::Medium);
}
static ButtonCustomVariant DropdownCustom(const DropdownButton& d) {
    if (d.hasVariant && d.variant == ButtonVariant::Custom) {
        return d.customVariant;
    }
    if (d.button && d.button->hasCustom) return d.button->customVariant;
    return {};
}

El* DropdownButton::IntoEl() {
    ButtonVariant v = DropdownVariant(*this);
    ButtonCustomVariant customValue = DropdownCustom(*this);
    UiSize sz = DropdownSize(*this);
    // An inner selected state is the split's, rather than being cleared by the
    // DropdownButton's own default.
    bool isSelected = selected || (button && button->selected);
    // The two halves stay visually joined for every variant. Only a ghost
    // split has no surface at rest, so only it needs hovering one half to
    // reveal the other, and the action half to stay revealed while the menu
    // holds the trigger pressed.
    bool isGhost = v == ButtonVariant::Ghost;
    // Rust records the menu's open state in keyed state and follows it
    // through `DropdownMenuPopover::on_open_change`; the menu's own state is
    // that value, and it is already in hand here.
    PopupMenuState* menuState = menu ? menu->state.Get(cx) : nullptr;
    bool menuOpen = menuState && menuState->open;

    IdScope scope(cx, id);
    El* row = Div(a)->Id(id)->FlexRowDir(cx->app)->ItemsCenter();
    if (isGhost) {
        // div().group(HALVES_GROUP): the row is what a half's group_hover is
        // resolved against.
        row->Group();
    }
    if (button) {
        button->Selected(isSelected)
            ->Disabled(disabled || button->disabled)
            ->WithSize(sz);
        if (v == ButtonVariant::Custom)
            button->Custom(customValue);
        else
            button->WithVariant(v);
        if (outline) {
            button->Outline();
        }
        button->joined = true;
        button->cornerTL = true;
        button->cornerTR = false;
        button->cornerBL = true;
        button->cornerBR = false;
        if (isGhost) {
            button->HoverGroup()->HoverGroupHeld(menuOpen);
        }
        row->Child(button->IntoEl());
    }

    // The trigger renders on its own account rather than disappearing with the
    // action button, and a loading action button leaves it available: loading
    // is action-specific, `Disabled(true)` is what shuts both halves.
    if (menu) {
        Str menuName = menuAccessibilityLabel.s
                           ? menuAccessibilityLabel
                           : Tr("DropdownButton.more_options");
        Button* caret = Button::New(cx, StrL("popup"))
                            ->DropdownCaret()
                            ->AccessibilityLabel(menuName)
                            ->Selected(isSelected)
                            ->Disabled(disabled)
                            ->AriaExpanded(menuOpen)
                            ->Open(menuOpen)
                            ->WithSize(sz);
        if (v == ButtonVariant::Custom)
            caret->Custom(customValue);
        else
            caret->WithVariant(v);
        if (outline) {
            caret->Outline();
        }
        caret->joined = true;
        caret->edgeL = false;
        caret->cornerTL = false;
        caret->cornerTR = true;
        caret->cornerBL = false;
        caret->cornerBR = true;
        if (isGhost) {
            caret->HoverGroup();
        }
        El* trigger = caret->IntoEl();
        if (disabled) {
            row->Child(trigger);
        } else {
            row->Child(DropdownMenu::New(cx, StrL("menu"))
                           ->Trigger(trigger)
                           ->Menu(menu)
                           ->AnchorRight(anchorRight)
                           ->AnchorAbove(anchorAbove)
                           ->IntoEl());
        }
    }
    return row;
}

ButtonGroup* ButtonGroup::New(Ctx* cx, Str id) {
    ButtonGroup* g = ArenaNew<ButtonGroup>(cx->a);
    g->a = cx->a;
    g->cx = cx;
    g->id = id;
    return g;
}
ButtonGroup* ButtonGroup::Child(Button* b) {
    if (b) {
        children.Append(a, b);
    }
    return this;
}
ButtonGroup* ButtonGroup::Children(Button** values, int count) {
    for (int i = 0; values && i < count; i++) {
        if (values[i]) children.Append(a, values[i]);
    }
    return this;
}
ButtonGroup* ButtonGroup::Multiple(bool v) {
    multiple = v;
    return this;
}
ButtonGroup* ButtonGroup::Disabled(bool v) {
    disabled = v;
    return this;
}
ButtonGroup* ButtonGroup::Vertical(bool v) {
    vertical = v;
    return this;
}
ButtonGroup* ButtonGroup::Layout(Axis value) {
    vertical = value == Axis::Vertical;
    return this;
}
ButtonGroup* ButtonGroup::Compact() {
    compact = true;
    return this;
}
ButtonGroup* ButtonGroup::OnClick(Listener l) {
    onClick = l;
    return this;
}

// The keyed entity holds the rendered selection shared by the child listeners.
// Each activation derives its result from this snapshot.
struct ButtonGroupState {
    Vec<int> selected;
    bool multiple = false;
    bool disabled = false;
    Listener onClick;

    ~ButtonGroupState() { VecReset(selected); }

    static void OnChildClick(ButtonGroupState* self, Ctx* cx, const ClickEvent*,
                             int64_t childIndex) {
        if (self->disabled) return;
        Vec<int> next;
        if (self->multiple) {
            VecAppendVec(next, self->selected);
            if (VecRemove(next, (int)childIndex) < 0) {
                VecAppend(next, (int)childIndex);
            }
        } else {
            VecAppend(next, (int)childIndex);
        }

        ButtonGroupEvent ev{next.els, len(next)};
        ListenerCall(cx->app, cx->win, self->onClick, &ev);
        VecReset(next);
    }
};

El* ButtonGroup::IntoEl() {
    Entity<ButtonGroupState> state;
    ButtonGroupState* stateValue = nullptr;
    if (onClick.IsValid()) {
        state = ElementStateEntity<ButtonGroupState>(
            cx, id, StrL("gpui::component::ButtonGroupState"));
        stateValue = state.Get(cx->app);
        if (stateValue) {
            VecClear(stateValue->selected);
            for (int i = 0; i < len(children); i++) {
                if (children[i]->selected) {
                    VecAppend(stateValue->selected, i);
                }
            }
            stateValue->multiple = multiple;
            stateValue->disabled = disabled;
            stateValue->onClick = onClick;
        }
    }
    El* box = Div(a)->Id(id);
    if (vertical) {
        // Rust's column stretches its children to the widest of them, because
        // taffy's default align_items is Stretch. Layout here only stretches
        // to a cross size the parent already has, and a group shrink-wraps,
        // so a vertical group's buttons stay as wide as their own labels.
        box->FlexCol()->JustifyCenter();
    } else {
        box->FlexRowDir(cx->app)->ItemsCenter();
    }
    for (int i = 0; i < len(children); i++) {
        Button* b = children[i];
        // A button's selected presentation alone is not a toggle state, but
        // membership in ButtonGroup is: upstream stamps every group child.
        b->Toggled(b->selected);
        if (hasSize) {
            b->WithSize(size);
        }
        if (hasVariant) {
            if (variant == ButtonVariant::Custom)
                b->Custom(customVariant);
            else
                b->WithVariant(variant);
        }
        if (compact) {
            b->Compact();
        }
        if (outline) {
            b->Outline();
        }
        b->joined = len(children) > 1;
        if (len(children) > 1) {
            // First / middle / last: the seam between two children is drawn
            // once, by the one after it.
            b->edgeT = vertical ? (i == 0) : true;
            b->edgeL = vertical ? true : (i == 0);
            b->edgeB = true;
            b->edgeR = true;
            if (i == 0) {
                b->cornerTL = true;
                b->cornerTR = vertical;
                b->cornerBL = !vertical;
                b->cornerBR = false;
            } else if (i == len(children) - 1) {
                b->cornerTL = false;
                b->cornerTR = !vertical;
                b->cornerBL = vertical;
                b->cornerBR = true;
            } else {
                b->cornerTL = false;
                b->cornerTR = false;
                b->cornerBL = false;
                b->cornerBR = false;
            }
        }
        if (stateValue) {
            // Installing the group callback replaces a child's callback, as
            // Button::on_click does in the Rust map that builds the group.
            b->OnClick(ListenTo(state, &ButtonGroupState::OnChildClick, i));
        }
        // The group applies its disabled state to every rendered button.
        // Keep the child builder's own state for callers that reuse it.
        bool childDisabled = b->disabled;
        b->Disabled(disabled || childDisabled);
        box->Child(b->IntoEl());
        b->Disabled(childDisabled);
    }
    return box;
}

} // namespace component
} // namespace gpui
