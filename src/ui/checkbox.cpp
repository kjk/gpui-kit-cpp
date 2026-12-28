#include "ui/checkbox.h"
#include "base/layout_direction.h"
#include "base/motion.h"
#include "ui/styled.h"

namespace gpui {

namespace component {

// checkbox.rs no longer names a spring of its own: the tick's fade is the
// theme's `spring_control`, the policy every control that answers a click
// shares. Critically damped, because an opacity that overshoots would clip
// at 1 and come back — a flicker rather than a flourish.

Checkbox* Checkbox::Indeterminate(bool value) {
    indeterminate = value;
    return this;
}

Checkbox* Checkbox::Child(El* e) {
    child = e;
    return this;
}
Checkbox* Checkbox::W(float v) {
    w = v;
    return this;
}
Checkbox* Checkbox::Role(AccessibilityRole value) {
    accessibilityRole = value;
    return this;
}
El* ChoiceRow(Ctx* cx, El* row, const ChoiceFields& f) {
    KeyboardFocusRing(row, f.focusRing)
        ->TabIndex(f.tabIndex)
        ->TabStop(f.tabStop && !f.disabled)
        ->FlexRowDir(cx->app)
        ->ItemsStart()
        ->Gap(Rems(cx, 0.5f));
    Str name = f.accessibilityLabel.s ? f.accessibilityLabel : f.label;
    if (name.s) {
        row->AriaLabel(name);
    }
    if (f.accessibilityId.s) {
        row->AccessibilityId(f.accessibilityId);
    }
    if (f.tooltip.s) {
        row->Tip(f.tooltip);
        if (f.tooltipShowDelayMs >= 0) {
            row->TipShowDelay(f.tooltipShowDelayMs);
        }
    }
    return row;
}

El* ChoiceLabelColumn(Ctx* cx, Str label, Str hint, UiSize size, bool disabled,
                      bool wrapLabel, float labelFont) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    El* col = Div(a)->FlexCol()->Gap(Rems(cx, 0.25f))->LineHeight(1.25f);
    if (label.s) {
        // input_text_size: the Input/Select ladder. A custom Size sets no
        // size and inherits.
        El* text = TextEl(a, label)->Fg(th.foreground);
        if (wrapLabel) {
            text->Wrap();
        }
        if (size != UiSize::Size) {
            text->Font(labelFont > 0 ? labelFont : UiInputFontPx(size));
        }
        col->Child(text);
    }
    if (hint.s) {
        col->Child(TextEl(a, hint)
                       ->Font(12)
                       ->LineHeight(1.2f)
                       ->Fg(th.mutedFg)
                       ->Wrap());
    }
    if (disabled) {
        col->Opacity(kDisabledOpacity);
    }
    return col;
}

struct ChoiceMarkState {
    IconName last = IconName::Check;
};

El* ChoiceMark(Ctx* cx, Str id, IconName mark, bool disabled, float size) {
    const Theme& theme = ThemeNow(cx->app);
    float opacity = mark == IconName::None ? 0.f : 1.f;
    IconName drawn = mark;
    if (cx->win) {
        uint32_t key = MotionName(cx, fmt("choice-mark-%s", id));
        auto* state = FrameKeyedState<ChoiceMarkState>(cx, key);
        if (mark != IconName::None) state->last = mark;
        drawn = state->last;
        if (!disabled) {
            opacity = SpringValue(cx, key, opacity, theme.motion.springControl);
        }
    }
    if (opacity <= 0.01f) return nullptr;
    Rgba color =
        disabled ? DisabledOnFill(theme.primaryFg, theme) : theme.primaryFg;
    return IconEl(cx->a, drawn, size)->Fg(color)->Opacity(opacity);
}

El* Checkbox::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    float indicatorRem = size == UiSize::XSmall  ? 0.75f
                         : size == UiSize::Small ? 0.875f
                         : size == UiSize::Large ? 1.125f
                                                 : 1.f;
    float labelRem = size == UiSize::Size ? 1.f : UiInputFontPx(size) / 16.f;
    float box = Rems(cx, indicatorRem);
    float labelFont = Rems(cx, labelRem);
    // The muted foreground gives an unchecked outline sufficient contrast.
    CheckboxState state = indeterminate ? CheckboxState::Indeterminate
                          : checked     ? CheckboxState::Checked
                                        : CheckboxState::Unchecked;
    bool filled = state != CheckboxState::Unchecked;
    Rgba border = filled ? th.primary : th.mutedFg;
    Background fill = filled ? th.tokens.primary : Background(th.inputBg);
    if (disabled) {
        // A filled mark drops its outline: a translucent border over the
        // same faded fill would come out darker than the fill.
        border =
            filled ? th.transparent : RgbaOpacity(th.mutedFg, kDisabledOpacity);
        fill = BackgroundOpacity(fill, kDisabledOpacity);
    }
    float radius = th.radius < 4.f ? th.radius : 4.f;
    El* ind = CheckboxIndicator::New(cx, state, disabled)
                  ->W(box)
                  ->H(box)
                  ->Shrink0()
                  ->ItemsCenter()
                  ->JustifyCenter()
                  ->Border(1, border)
                  ->Radius(radius);
    ind->Bg(fill);
    IconName glyph = indeterminate ? IconName::Minus
                     : checked     ? IconName::Check
                                   : IconName::None;
    if (El* icon = ChoiceMark(cx, id, glyph, disabled, box - Rems(cx, 0.25f))) {
        ind->Child(icon);
    }
    // Base returns Checked for a mixed activation and the opposite value
    // for a regular one. Both map directly to the boolean listener payload.
    // h_flex().gap_2().items_start(): the box lines up with the *first* line
    // of the label, not with the middle of the block. Centring looks the same
    // on a one-line label and drops the box half a description lower on a
    // labelled one, which is what it was doing.
    El* row = ChoiceRow(cx,
                        gpui::Checkbox::New(cx, id, state, disabled, onClick)
                            ->Role(accessibilityRole),
                        *this);
    row->Child(ind);
    if (w > 0) {
        row->W(w);
    }
    if (label.s || hint.s || child) {
        // The text and indicator use different size ladders. Center on the
        // first 1.25em line and keep the offset when the label wraps.
        ind->MarginT(std::max((labelFont * 1.25f - box) * 0.5f, 0.f));
        // Rust also puts flex_1 on this column; here that would make every
        // checkbox row claim the whole width of whatever holds it, which lays
        // a row of them out as a column, so the label measures itself
        // instead.
        El* col =
            ChoiceLabelColumn(cx, label, hint, size, disabled, true, labelFont);
        if (child) {
            col->Child(child);
        }
        row->Child(col);
    }
    return row;
}

} // namespace component
} // namespace gpui
