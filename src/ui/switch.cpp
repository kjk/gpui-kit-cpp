#include "ui/switch.h"
#include "base/layout_direction.h"
#include "base/motion.h"
#include "ui/styled.h"

namespace gpui {

namespace component {

// switch.rs no longer names a spring of its own: the thumb travels under the
// theme's `spring_move`, the policy everything that goes from one place to
// another shares.

Switch* Switch::New(Ctx* cx, Str id) {
    Arena* a = cx->a;
    Switch* s = ArenaNew<Switch>(a);
    s->a = a;
    s->cx = cx;
    s->id = id;
    return s;
}

Switch* Switch::Label(Str s) {
    label = s;
    return this;
}
Switch* Switch::LabelSide(Side side) {
    labelSide = side;
    return this;
}
Switch* Switch::AccessibilityLabel(Str s) {
    accessibilityLabel = s;
    return this;
}
Switch* Switch::AccessibilityId(Str value) {
    accessibilityId = value;
    return this;
}
Switch* Switch::Checked(bool v) {
    checked = v;
    return this;
}
Switch* Switch::Disabled(bool v) {
    disabled = v;
    return this;
}
Switch* Switch::WithSize(UiSize s) {
    size = s;
    return this;
}
Switch* Switch::Color(Rgba c) {
    color = c;
    hasColor = true;
    return this;
}
Switch* Switch::TooltipShowDelay(int ms) {
    tooltipShowDelayMs = ms;
    return this;
}

Switch* Switch::Tooltip(Str s) {
    tooltip = s;
    return this;
}
Switch* Switch::FocusRing(bool v) {
    focusRing = v;
    return this;
}
Switch* Switch::TabIndex(int v) {
    tabIndex = v;
    return this;
}
Switch* Switch::TabStop(bool v) {
    tabStop = v;
    return this;
}
Switch* Switch::OnClick(Listener fn) {
    return OnChange(fn);
}
Switch* Switch::OnChange(Listener fn) {
    onClick = fn;
    return this;
}

struct SwitchFocusState {
    FocusHandle handle = {};
};

El* Switch::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    Background on = hasColor ? Background(color) : th.tokens.primary;
    // In rems, like the label beside the track and the checkbox and radio
    // indicators, so the control follows the window's rem size. At the
    // default 16px rem: 28x16, 36x20 and 44x24 tracks, 12, 16 and 20px
    // thumbs, and a 2px inset.
    float trackWRems = 2.25f;
    float trackHRems = 1.25f;
    float thumbRems = 1.f;
    if (size == UiSize::Small || size == UiSize::XSmall) {
        trackWRems = 1.75f;
        trackHRems = 1.f;
        thumbRems = 0.75f;
    } else if (size == UiSize::Large) {
        trackWRems = 2.75f;
        trackHRems = 1.5f;
        thumbRems = 1.25f;
    }
    const float insetRems = 0.125f;
    float trackW = Rems(cx, trackWRems);
    float trackH = Rems(cx, trackHRems);
    float thumb = Rems(cx, thumbRems);
    float inset = Rems(cx, insetRems);
    float radius = th.radius >= 4.f ? trackH : th.radius;
    // The unstyled parts own semantic-state priority. The unchecked fill is
    // the instance baseline; checked replaces it and disabled replaces that.
    //
    // Element opacity multiplies each primitive's alpha instead of
    // compositing the subtree as one group, so fading the whole control would
    // let the track show through the thumb. Fading the track alone — either
    // fill, not just the checked one — lands on the pixels a grouped fade
    // would, because the thumb is the background colour.
    Background trackBg = checked ? on : Background(th.tokens.secondary);
    SwitchTrackStyles trackStyles;
    trackStyles.Checked(StateStyle().Bg(on));
    trackStyles.Disabled(StateStyle()
                             .Bg(BackgroundOpacity(trackBg, kDisabledOpacity)));
    SwitchThumbStyles thumbStyles;
    // use_keyed_state(id) + track_focus: the UI layer and the base switch
    // must share one handle, or the ring would not know when the track is
    // focused. A keyed handle created here lives at a different path from
    // one the base would create on its own.
    SwitchFocusState* focusState =
        ElementState<SwitchFocusState>(cx, id, StrL("Switch"));
    if (!focusState->handle.IsValid()) {
        focusState->handle = FocusHandleNew(cx);
    }
    FocusHandle focus = focusState->handle;
    // Rust builds the track's id from `(id, "track")`, so the part is named
    // apart from the switch it sits in.
    El* track = SwitchTrack::New(cx, StrDup(a, fmt("%s-track", id)), checked,
                                 disabled, &trackStyles)
                    ->W(trackW)
                    ->H(trackH)
                    // A long label in a narrow row must not squeeze the track
                    // into a circle.
                    ->Shrink0()
                    // The thumb inset is a 1px border plus padding, not a
                    // wider border: the focus ring tints the border solid, and
                    // that 1px line is what keeps the ring visible on an
                    // unchecked track. Its 50% halo alone lands within a few
                    // values of `switch.background` in both default modes.
                    ->Border(1, th.transparent)
                    ->Pad(inset - 1.f)
                    ->Radius(radius)
                    ->ItemsCenter();
    if (focusRing) {
        // The ring hugs the track, not the row, so the label stays outside
        // it. The track is not a tab stop: it shares the switch's handle so
        // El::FocusRing paints here while keyboard focus stays on the root.
        KeyboardFocusRing(track)->TrackFocus(focus)->TabStop(false);
    }
    if (!checked) {
        track->Bg(th.tokens.secondary);
    }
    float maxX = trackWRems - thumbRems - insetRems * 2;
    // The travel is in rems, and spring_move settles within a tolerance in
    // pixels, so the tolerance is converted along with it.
    Spring springMove = th.motion.springMove;
    springMove = springMove.WithEpsilon(springMove.Epsilon() / Rems(cx, 1.f));
    // Keep the spring in sync even when a disabled switch snaps to its target.
    float x = Rems(cx, SpringValue(cx, MotionId(id, StrL("switch-thumb")),
                                   checked ? maxX : 0.f,
                                   springMove.WithTravel(!disabled)));
    // Absolutely placed, since what moves is an offset rather than which end
    // of the track the thumb is packed against.
    // A disabled thumb is translucent, so an opaque disc keeps the track
    // from showing through it. The two fade on their own.
    El* thumbEl = SwitchThumb::New(cx, checked, disabled, &thumbStyles)
                      ->Absolute()
                      ->InsetS(inset + x, cx->app)
                      ->Top(inset)
                      ->W(thumb)
                      ->H(thumb)
                      ->Radius(radius)
                      ->Bg(th.tokens.switchThumb);
    if (disabled) {
        thumbEl->Bg(OpaqueBackground(th))
            ->Child(Div(a)->Absolute()->Inset0()->Radius(radius)->Bg(
                BackgroundOpacity(th.tokens.switchThumb, kDisabledOpacity)));
    }
    track->Child(thumbEl);
    // `cursor_not_allowed()` has no seam: StateStyle carries fills, borders
    // and radii, not a cursor, so a disabled switch keeps the arrow rather
    // than showing the barred pointer.
    SwitchStyles rootStyles;
    // gpui_base::Switch owns identity, focus and activation, and hands the
    // handler the value the activation produces.
    Str name = accessibilityLabel.s ? accessibilityLabel : label;
    El* root =
        gpui::Switch::New(cx, id, checked, disabled, onClick, &rootStyles,
                          nullptr, name, tabIndex, tabStop, focus)
            ->AccessibilityId(accessibilityId)
            ->ItemsCenter()
            ->Gap(Rems(cx, 0.5f));
    if ((labelSide == Side::Left) != LayoutIsRtl(cx->app)) {
        root->FlexRowReverse();
    } else {
        root->FlexRow();
    }
    root->Child(track);
    // The tooltip belongs to the whole control, label included, not just
    // the track. The root is the hit target for the row.
    if (tooltip.s) {
        root->Tip(tooltip);
        if (tooltipShowDelayMs >= 0) {
            root->TipShowDelay(tooltipShowDelayMs);
        }
    }
    if (label.s) {
        // input_text_size: the Input/Select ladder, Medium's for a custom
        // Size. A disabled switch mutes the label along with the track it
        // names.
        float labelFont =
            UiInputFontPx(size == UiSize::Size ? UiSize(UiSize::Medium) : size);
        // min_w_0: the label shrinks to what the row has left and wraps
        // there, rather than pushing past the container.
        El* labelEl = TextEl(a, label)
                          ->Font(labelFont)
                          // line_height(bg_height): one line is the track
                          // tall. Both follow the rem.
                          ->LineHeight(trackHRems * 16.f / labelFont)
                          ->MinW(0)
                          ->Wrap()
                          ->Fg(th.foreground);
        if (disabled) {
            labelEl->Opacity(kDisabledOpacity);
        }
        root->Child(labelEl);
    }
    return root;
}

} // namespace component
} // namespace gpui
