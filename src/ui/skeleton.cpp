#include "ui/skeleton.h"
#include "base/motion.h"

namespace gpui {

namespace component {

// skeleton.rs: a two-second loop of bounce(ease_in_out).
static const float kSkeletonPeriodMs = 2000.f;

Skeleton* Skeleton::New(Ctx* cx) {
    Arena* a = cx->a;
    Skeleton* s = ArenaNew<Skeleton>(a);
    s->a = a;
    s->cx = cx;
    s->h = Rems(cx, 1.f); // h_4
    return s;
}

Skeleton* Skeleton::Secondary() {
    secondary = true;
    return this;
}

Skeleton* Skeleton::W(float v) {
    w = v;
    return this;
}

Skeleton* Skeleton::H(float v) {
    h = v;
    return this;
}

El* Skeleton::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    Background bg = th.tokens.skeleton;
    if (secondary) {
        bg = BackgroundOpacity(bg, 0.5f);
    }
    // `1 - delta * 0.5` of the caller's opacity, pulsing there and back.
    // The animation used to replace the element's opacity, so
    // `opacity(0.5)` painted fully opaque at the bright end. Rust names
    // the animation "skeleton"; every block on a page shares the phase,
    // which is what makes a stack of them read as one thing loading.
    float delta = MotionRepeat(cx, MotionId(StrL("skeleton")),
                               kSkeletonPeriodMs, EaseBounceInOut);
    float baseOpacity = (styleSet & StyleFieldOpacity) ? style.opacity : 1.f;
    El* el = Div(a)->W(w)->H(h)->Bg(bg)->Radius(4);
    if (styleSet) {
        el->Refine(style, styleSet);
    }
    el->Opacity(baseOpacity * (1.f - delta * 0.5f));
    return el;
}

} // namespace component
} // namespace gpui
