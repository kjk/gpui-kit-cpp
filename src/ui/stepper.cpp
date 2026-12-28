#include "ui/stepper.h"
#include "base/layout_direction.h"
#include "ui/styled.h"

namespace gpui {

namespace component {

// StepperItem::render: the indicator's box.
static float StepperIconPx(UiSize s) {
    switch (s) {
        case UiSize::XSmall:
            return 8;
        case UiSize::Small:
            return 18;
        case UiSize::Large:
            return 32;
        default:
            return 24;
    }
}

// StepperSeparator::render: how thick the connector is.
static float StepperSepPx(UiSize s) {
    switch (s) {
        case UiSize::XSmall:
            return 1.5f;
        case UiSize::Large:
            return 3;
        default:
            return 2;
    }
}

// input_text_size(size.smaller()) on the trigger.
static float StepperTextPx(UiSize s) {
    switch (s) {
        case UiSize::XSmall:
        case UiSize::Small:
            return 12;
        default:
            return 14;
    }
}

// The gap the connector leaves on each side of an indicator.
static const float kStepperGap = 4;

StepperItem* StepperItem::New(Ctx* cx) {
    Arena* a = cx->a;
    StepperItem* it = ArenaNew<StepperItem>(a);
    it->a = a;
    it->cx = cx;
    return it;
}
StepperItem* StepperItem::Icon(IconName v) {
    icon = v;
    return this;
}
StepperItem* StepperItem::Child(El* e) {
    if (e) {
        children.Append(a, e);
    }
    return this;
}
StepperItem* StepperItem::Disabled(bool v) {
    disabled = v;
    return this;
}

// StepperSeparator: absolutely placed, so the line runs from one indicator to
// the next whatever the content under them is as wide as.
static El* StepperSep(Ctx* cx, const Theme& th, UiSize size, Axis layout,
                      bool textCenter, bool checked, bool disabled) {
    float icon = StepperIconPx(size);
    float wide = StepperSepPx(size);
    El* sep = Div(cx->a)->Absolute()->Bg(checked ? th.primary : th.border);
    if (disabled) {
        sep->Opacity(kDisabledOpacity);
    }
    if (layout == Axis::Horizontal) {
        sep->H(wide)->Top(icon * 0.5f);
        if (!textCenter) {
            sep->InsetS(icon + kStepperGap, cx->app)
                ->InsetE(kStepperGap, cx->app);
        } else {
            // Centered steps put the indicator in the middle of the step, so
            // the line spans from this middle to the next one.
            // `mx(..)` with `left(relative(0.5)).right(relative(-0.5))`:
            // the pixels are margins, the insets pure fractions.
            sep->MarginX(icon * 0.5f + kStepperGap);
            if (LayoutIsRtl(cx->app)) {
                sep->RightRel(0.5f)->LeftRel(-0.5f);
            } else {
                sep->LeftRel(0.5f)->RightRel(-0.5f);
            }
        }
    } else {
        sep->W(wide)->InsetS((icon - wide) * 0.5f, cx->app);
        sep->Top(icon + kStepperGap)->Bottom(kStepperGap);
    }
    return sep;
}

// StepperTrigger: the indicator and the step's content, and the only part of
// a step that takes a click.
static El* StepperTrigger(Arena* a, const Theme& th, StepperItem* it) {
    float icon = StepperIconPx(it->size);
    float font = StepperTextPx(it->size);
    bool checked = it->step <= it->checkedStep;

    Background bg = checked ? th.tokens.primary : th.tokens.secondary;
    Rgba fg = checked ? th.primaryFg : th.secondaryFg;
    if (it->disabled) {
        bg = BackgroundOpacity(bg, kDisabledOpacity);
        fg = DisabledOnFill(fg, th);
    }
    El* ind = Div(a)
                  ->W(icon)
                  ->H(icon)
                  ->Shrink0()
                  ->Radius(icon * 0.5f)
                  ->ItemsCenter()
                  ->JustifyCenter()
                  ->Bg(bg);
    if (!it->disabled && !checked) {
        ind->HoverBg(th.secondaryHover);
    }
    // An XSmall indicator is a dot: too small for a number or an icon.
    if (it->size != UiSize::XSmall) {
        if (it->icon != IconName::None) {
            ind->Child(IconEl(a, it->icon, icon * 0.6f)->Fg(fg));
        } else {
            ind->Child(TextEl(a, StrDup(a, fmt("%d", it->step + 1)))
                           ->Font(font)
                           ->LineHeight(1.f)
                           ->Fg(fg));
        }
    }

    El* trig = Div(a)
                   ->Id(ElementIdNamed(a, StrL("trigger"), (uint64_t)it->step))
                   ->Role(AccessibilityRole::Button)
                   ->AriaDisabled(it->disabled);
    if (it->layout == Axis::Horizontal) {
        trig->FlexCol()->Gap(Rems(it->cx, 0.25f));
    } else {
        trig->FlexRowDir(it->cx->app)->Gap(Rems(it->cx, 0.5f));
    }
    trig->ItemsStart();
    if (it->textCenter) {
        trig->ItemsCenter();
    }
    trig->Font(font);
    if (it->disabled) {
        trig->Fg(RgbaOpacity(th.foreground, kDisabledOpacity));
    }
    trig->Child(ind);
    for (El* child : it->children) {
        trig->Child(child);
    }
    return trig;
}

El* StepperItem::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    El* root = Div(a)
                   ->Id(ElementIdNamed(a, StrL("stepper-item"), (uint64_t)step))
                   ->Role(AccessibilityRole::ListItem)
                   ->AriaPositionInSet(step + 1)
                   ->AriaDisabled(disabled);
    if (totalItems > 0) root->AriaSizeOfSet(totalItems);
    if (layout == Axis::Horizontal) {
        root->FlexRowDir(cx->app);
    } else {
        root->FlexCol();
    }
    // flex_1() is GPUI's zero-percent basis.
    if (!isLast) {
        root->Flex1Rel();
    }
    root->ItemsStart();
    if (textCenter) {
        root->Flex1Rel()->JustifyCenter();
    }
    refiner.Apply(root);
    El* trig = StepperTrigger(a, th, this);
    if (cx->win) {
        uint32_t key = KeyedKey(KeyedName(cx, trig->id),
                                (uint32_t)HashClickId(StrL("stepper-focus")));
        FocusHandle* focus = KeyedState<FocusHandle>(cx, key);
        if (!focus->IsValid()) *focus = FocusHandleNew(cx->app);
        if (!disabled || FocusHandleIsFocused(cx->win, *focus)) {
            KeyboardFocusRing(trig)
                ->TrackFocus(*focus)
                ->TabIndex(0)
                ->TabStop(!disabled)
                ->FocusOnPress(!disabled);
        }
    }
    if (!disabled) {
        BindClick(trig, trig->id, ListenerFill(onClick, step));
    }
    root->Child(trig);
    if (!isLast) {
        // is_passed: the connector behind a step that is already done.
        root->Child(StepperSep(cx, th, size, layout, textCenter,
                               step < checkedStep, disabled));
    }
    return root;
}

Stepper* Stepper::New(Ctx* cx, Str id) {
    Arena* a = cx->a;
    Stepper* s = ArenaNew<Stepper>(a);
    s->a = a;
    s->cx = cx;
    s->id = id;
    return s;
}
Stepper* Stepper::Item(StepperItem* item) {
    if (item) {
        items.Append(a, item);
    }
    return this;
}
Stepper* Stepper::SelectedIndex(int i) {
    step = i;
    return this;
}
Stepper* Stepper::Layout(Axis v) {
    layout = v;
    return this;
}
Stepper* Stepper::Vertical() {
    layout = Axis::Vertical;
    return this;
}
Stepper* Stepper::ItemsCenter(bool v) {
    itemsCenter = v;
    return this;
}
Stepper* Stepper::TextCenter(bool v) {
    textCenter = v;
    return this;
}
Stepper* Stepper::Disabled(bool v) {
    disabled = v;
    return this;
}
Stepper* Stepper::WithSize(UiSize s) {
    size = s;
    return this;
}
Stepper* Stepper::W(float px) {
    width = px;
    return this;
}
Stepper* Stepper::OnClick(Listener fn) {
    onClick = fn;
    return this;
}

El* Stepper::IntoEl() {
    IdScope scope(cx, id);
    El* root = Div(a)->Id(id)->Role(AccessibilityRole::List)->W(width);
    if (layout == Axis::Horizontal) {
        root->FlexRowDir(cx->app);
    } else {
        root->FlexCol();
    }
    if (itemsCenter) {
        root->ItemsCenter();
    }
    for (int i = 0; i < len(items); i++) {
        StepperItem* it = items[i];
        it->step = i;
        it->checkedStep = step;
        it->totalItems = len(items);
        it->layout = layout;
        it->size = size;
        it->textCenter = textCenter;
        it->isLast = i + 1 == len(items);
        // A stepper-level disabled turns every step off; a step can also say
        // so for itself, which Rust lets override the stepper's.
        it->disabled = it->disabled || disabled;
        it->onClick = onClick;
        root->Child(it->IntoEl());
    }
    return root;
}

} // namespace component
} // namespace gpui
