#include "ui/rating.h"
#include "base/layout_direction.h"
#include "ui/i18n.h"
#include "ui/styled.h"

namespace gpui {

namespace component {

void RatingState::OnStarHover(RatingState* self, Ctx* cx, const HoverEvent* ev,
                              int64_t ix) {
    // Rust sets this from each star's on_mouse_move and clears it from the
    // row's on_hover. A hover here is reported as a leave on the star being
    // left before the enter on the one being reached, so the star can do
    // both ends itself.
    int v = ev->hovered ? (int)ix : 0;
    if (self->hoveredValue == v) {
        return;
    }
    self->hoveredValue = v;
    Notify(cx);
}

void RatingState::OnStarClick(RatingState* self, Ctx* cx, const ClickEvent*,
                              int64_t ix) {
    // Clicking the star the rating already reaches gives up that star, which
    // is the only way to get back to none.
    int v = self->value >= (int)ix ? (int)ix - 1 : (int)ix;
    self->value = v;
    Notify(cx);
    if (self->onClick.IsValid()) {
        ClickEvent ev = {};
        ListenerCall(cx->app, cx->win, ListenerFill(self->onClick, v), &ev);
    }
}

static void RatingStarFocusShadow(PaintCtx* paint, El* star, void*) {
    if (!paint) return;
    Window* win = paint->window;
    if (!star->style.focusId || star->style.focusId != WindowFocusedId(win) ||
        !WindowLastInputWasKeyboard(win)) {
        return;
    }
    BoxShadow shadow{0, 0, 0, 2, ThemeNow(paint->app).ring};
    star->Shadows(&shadow, 1);
}

Rating* Rating::New(Ctx* cx, Str id) {
    Arena* a = cx->a;
    Rating* r = ArenaNew<Rating>(a);
    r->a = a;
    r->cx = cx;
    r->id = id;
    return r;
}
Rating* Rating::Value(int v) {
    value = v;
    return this;
}
Rating* Rating::Max(int v) {
    max = v;
    return this;
}
Rating* Rating::Disabled(bool v) {
    disabled = v;
    return this;
}
Rating* Rating::Color(Rgba c) {
    color = c;
    hasColor = true;
    return this;
}
Rating* Rating::WithSize(UiSize s) {
    size = s;
    return this;
}
Rating* Rating::OnClick(Listener fn) {
    onClick = fn;
    return this;
}

El* Rating::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    Entity<RatingState> st = KeyedEntity<RatingState>(cx, KeyedName(cx, id));
    RatingState* s = st.Get(cx);
    // Clamp here rather than in the builders, so Value(7)->Max(10) keeps 7
    // instead of clamping to the default max of 5 first.
    int defaultValue = value < max ? value : max;
    int shown = defaultValue;
    if (s) {
        // The caller's value wins whenever it moves, which is how two
        // ratings over one field stay in step.
        if (s->defaultValue != defaultValue) {
            s->defaultValue = defaultValue;
            s->value = defaultValue;
        }
        s->onClick = onClick;
        shown = s->value;
    }
    int hovered = s ? s->hoveredValue : 0;
    Rgba activeC = hasColor ? color : th.yellow;

    El* row = Div(a)->Id(id)->FlexRowDir(cx->app)->ItemsCenter();
    if (disabled) {
        row->Opacity(kDisabledOpacity);
    }
    for (int i = 1; i <= max; i++) {
        bool filled = i <= shown;
        // A hovered star and everything before it previews the value the
        // pointer is offering, without committing to it.
        bool lit = filled || (hovered >= i && !disabled);
        TrArg args[] = {{"value", fmt("%d", i)}, {"max", fmt("%d", max)}};
        El* star =
            gpui::Button::New(cx, ElementIdInteger(a, (uint64_t)i), disabled,
                              ListenTo(st, &RatingState::OnStarClick, i))
                ->AriaLabel(
                    StrDup(a, TrFmtTemp("Rating.Star", args, dimofi(args))))
                ->Pad(Rems(cx, 0.125f))
                ->Shrink0()
                ->AriaToggled(filled ? AccessibilityToggled::True
                                     : AccessibilityToggled::False)
                ->AriaSelected(filled)
                ->Child(IconEl(a, filled ? IconName::StarFill : IconName::Star,
                               UiIconPx(cx, size))
                            ->Fg(lit ? activeC : th.foreground));
        if (!disabled) {
            star->OnHover(ListenTo(st, &RatingState::OnStarHover, i));
            star->Radius(th.radius);
            star->prePaint = &RatingStarFocusShadow;
        }
        row->Child(star);
    }
    return row;
}

} // namespace component
} // namespace gpui
