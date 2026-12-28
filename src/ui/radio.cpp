#include "ui/radio.h"
#include "base/layout_direction.h"
#include "ui/checkbox.h"
#include "ui/styled.h"

namespace gpui {

namespace component {

Radio* Radio::Child(El* child) {
    if (child) {
        children.Append(a, child);
    }
    return this;
}

El* Radio::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    // A checked radio is a filled circle with the same check a checkbox
    // carries, not a dot: primary fill and border, white tick.
    // The indicator and the label text come from different ladders: at
    // Medium a 1rem indicator sits beside 0.875rem text. Center the
    // indicator on the label's first 1.25em line. A custom size sets no
    // text size, so it keeps the previous 1rem gap.
    float indicatorRem = size == UiSize::XSmall  ? 0.75f
                         : size == UiSize::Small ? 0.875f
                         : size == UiSize::Large ? 1.125f
                                                 : 1.f;
    float labelRem = size == UiSize::Size ? 1.f : UiInputFontPx(size) / 16.f;
    float box = Rems(cx, indicatorRem);
    Background primary = th.tokens.primary;
    Rgba uncheckedBorder = th.mutedFg;
    Background uncheckedBg = th.inputBg;
    Rgba border = {};
    Background fill = {};
    if (checked && !disabled) {
        border = th.primary;
        fill = primary;
    } else if (checked) {
        border = th.transparent;
        fill = BackgroundOpacity(primary, kDisabledOpacity);
    } else if (!disabled) {
        border = uncheckedBorder;
        fill = uncheckedBg;
    } else {
        border = RgbaOpacity(uncheckedBorder, kDisabledOpacity);
        fill = BackgroundOpacity(uncheckedBg, kDisabledOpacity);
    }
    El* dot = Div(a)
                  ->W(box)
                  ->H(box)
                  ->Radius(th.radiusFull)
                  ->Border(1, border)
                  ->Bg(fill)
                  ->ItemsCenter()
                  ->JustifyCenter()
                  ->Shrink0();
    IconName glyph = checked ? IconName::Check : IconName::None;
    if (El* icon =
            ChoiceMark(cx, id, glyph, disabled, box - Rems(cx, 0.3125f))) {
        dot->Child(icon);
    }
    // gpui_base::Radio owns identity, focus and activation, and refuses the
    // click to the option that is already picked.
    El* row = ChoiceRow(
        cx, gpui::Radio::New(cx, id, checked, disabled, onClick), *this);
    refiner.Apply(row);
    row->Child(dot);
    if (label.s || hint.s || len(children) > 0) {
        dot->MarginT(std::max((Rems(cx, labelRem) * 1.25f - box) * 0.5f, 0.f));
        El* col = ChoiceLabelColumn(cx, label, hint, size, disabled, false);
        for (El* child : children) {
            col->Child(child);
        }
        row->Child(col);
    }
    return row;
}

static RadioGroup* RadioGroupNew(Ctx* cx, Str id, bool horizontal) {
    RadioGroup* g = ArenaNew<RadioGroup>(cx->a);
    g->a = cx->a;
    g->cx = cx;
    g->id = id;
    g->horizontal = horizontal;
    return g;
}
RadioGroup* RadioGroup::New(Ctx* cx, Str id) {
    return RadioGroupNew(cx, id, false);
}
RadioGroup* RadioGroup::Vertical(Ctx* cx, Str id) {
    return New(cx, id);
}
RadioGroup* RadioGroup::Horizontal(Ctx* cx, Str id) {
    return RadioGroupNew(cx, id, true);
}
RadioGroup* RadioGroup::Child(Radio* r) {
    if (r) {
        radios.Append(a, r);
    }
    return this;
}
RadioGroup* RadioGroup::Child(Str label) {
    return Child(Radio::New(cx, label)->Label(label));
}
RadioGroup* RadioGroup::Selected(int ix) {
    selected = ix;
    return this;
}
RadioGroup* RadioGroup::Disabled(bool v) {
    disabled = v;
    return this;
}
RadioGroup* RadioGroup::WithSize(UiSize s) {
    size = s;
    hasSize = true;
    return this;
}
RadioGroup* RadioGroup::OnClick(Listener fn) {
    return OnChange(fn);
}
RadioGroup* RadioGroup::OnChange(Listener fn) {
    onClick = fn;
    return this;
}

El* RadioGroup::IntoEl() {
    // Radio ids are local to the group, including their keyed mark animations.
    IdScope scope(cx, id);
    El* group = gpui::RadioGroup::New(
        cx, id, horizontal ? Axis::Horizontal : Axis::Vertical);
    group->Gap(Rems(cx, 0.75f));
    if (horizontal) {
        group->FlexRowDir(cx->app)->ItemsCenter()->FlexWrap();
    } else {
        group->FlexCol();
    }
    for (int i = 0; i < len(radios); i++) {
        Radio* r = radios[i];
        // A radio disabled on its own stays disabled in an enabled group.
        r->Checked(selected == i)->Disabled(disabled || r->disabled);
        if (hasSize) {
            r->WithSize(size);
        }
        if (onClick.IsValid()) {
            r->OnClick(ListenerArg(onClick, i));
        }
        group->Child(
            r->IntoEl()->AriaPositionInSet(i + 1)->AriaSizeOfSet(len(radios)));
    }
    return group;
}

} // namespace component
} // namespace gpui
