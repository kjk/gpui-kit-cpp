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

static void RatingSetValue(RatingState* self, Ctx* cx, int value) {
    self->value = value;
    Notify(cx);
    if (self->onClick.IsValid()) {
        ClickEvent ev = {};
        ListenerCall(cx->app, cx->win, ListenerFill(self->onClick, value), &ev);
    }
}

void RatingState::OnStarClick(RatingState* self, Ctx* cx, const ClickEvent*,
                              int64_t ix) {
    // Clicking the star the rating already reaches gives up that star, which
    // is the only way to get back to none. Focus stays on the star clicked.
    self->focusedStar = (int)ix;
    int v = self->value >= (int)ix ? (int)ix - 1 : (int)ix;
    RatingSetValue(self, cx, v);
}

void RatingState::OnStarMouseDown(RatingState* self, Ctx* cx,
                                  const MouseDownEvent* ev, int64_t ix) {
    if (!ev || ev->button != MouseButton::Left) {
        return;
    }
    if (cx->win && cx->win->defaultPrevented) {
        return;
    }
    WindowPreventDefault(cx);
    self->focusedStar = (int)ix;
    if (cx->win && self->focus.IsValid()) {
        FocusHandleFocus(cx->win, self->focus);
    }
    Notify(cx);
}

// rating.rs value_for_key: the value a key sets, or -1 for a key the rating
// does not use. Left and Right swap in a right-to-left layout.
static int RatingValueForKey(const KeyEvent* ev, int value, int max, bool rtl) {
    if (!ev || ev->shift || ev->ctrl || ev->alt || ev->platform ||
        ev->function) {
        return -1;
    }
    int raised = value + 1 < max ? value + 1 : max;
    int lowered = value > 0 ? value - 1 : 0;
    if (ev->vk == KeyRight) {
        return rtl ? lowered : raised;
    }
    if (ev->vk == KeyLeft) {
        return rtl ? raised : lowered;
    }
    if (ev->vk == KeyUp) {
        return raised;
    }
    if (ev->vk == KeyDown) {
        return lowered;
    }
    if (ev->vk == KeyHome) {
        return 0;
    }
    if (ev->vk == KeyEnd) {
        return max;
    }
    return -1;
}

void RatingState::OnKeyDown(RatingState* self, Ctx* cx, const KeyEvent* ev) {
    // A parent that already handled the key owns it, as in RadioGroup.
    if (!ev || (cx->win && cx->win->defaultPrevented)) {
        return;
    }
    int max = self->max > 0 ? self->max : 1;
    int value = self->value < max ? self->value : max;
    int next = RatingValueForKey(ev, value, max, LayoutIsRtl(cx->app));
    if (next < 0) {
        return;
    }
    const_cast<KeyEvent*>(ev)->propagate = false;
    WindowPreventDefault(cx);
    // Zero has no star of its own, so its focus is on the first one.
    self->focusedStar = next > 1 ? next : 1;
    if (next != value) {
        RatingSetValue(self, cx, next);
    } else {
        Notify(cx);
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
        s->max = max;
        if (!s->focus.IsValid()) {
            s->focus = FocusHandleNew(cx);
        }
        shown = s->value;
    }
    int hovered = s ? s->hoveredValue : 0;
    Rgba activeC = hasColor ? color : th.yellow;
    bool focused =
        !disabled && s && cx->win && FocusHandleIsFocused(cx->win, s->focus);
    // The single tab stop: the focused star, otherwise the star of the
    // value, or the first star when the value is zero.
    int tabStop = focused && s->focusedStar > 0 ? s->focusedStar : shown;
    if (tabStop > max) tabStop = max;
    if (tabStop < 1) tabStop = 1;
    int remember = focused ? tabStop : 0;
    if (s && !disabled && s->focusedStar != remember) {
        s->focusedStar = remember;
    }
    // C++ drops focus when the focused handle is not collected. Keep the
    // remembered star tracking it while the rating is disabled, so enabling
    // it again returns focus to that star. Rust leaves the handle untracked
    // and GPUI keeps the focus.
    int trackStar = s && s->focusedStar > 0 ? s->focusedStar : tabStop;
    if (trackStar > max) trackStar = max;
    if (trackStar < 1) trackStar = 1;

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
                ->TabStop(!disabled && i == tabStop)
                ->AriaToggled(filled ? AccessibilityToggled::True
                                     : AccessibilityToggled::False)
                ->AriaSelected(filled)
                ->Child(IconEl(a, filled ? IconName::StarFill : IconName::Star,
                               UiIconPx(cx, size))
                            ->Fg(lit ? activeC : th.foreground));
        if (s && i == trackStar) {
            star->TrackFocus(s->focus);
        }
        if (!disabled) {
            star->OnMouseDown(ListenTo(st, &RatingState::OnStarMouseDown, i));
            star->OnHover(ListenTo(st, &RatingState::OnStarHover, i));
            star->Radius(th.radius);
            star->prePaint = &RatingStarFocusShadow;
        }
        row->Child(star);
    }
    // Keys only get here while a star has focus.
    if (focused && s) {
        row->OnKeyDown(ListenTo(st, &RatingState::OnKeyDown));
    }
    return row;
}

} // namespace component
} // namespace gpui
