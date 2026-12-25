#include "ui/badge.h"
#include "base/layout_direction.h"

#include <math.h>

namespace gpui {

namespace component {

Badge* Badge::New(Ctx* cx) {
    Arena* a = cx->a;
    Badge* b = ArenaNew<Badge>(a);
    b->a = a;
    b->cx = cx;
    return b;
}

// Sets the count on a number badge. A zero count hides it. A dot or icon stays
// visible regardless of the count or the order of the calls.
Badge* Badge::Count(uint64_t n) {
    count = n;
    return this;
}
Badge* Badge::Max(uint64_t n) {
    max = n;
    return this;
}
Badge* Badge::Dot() {
    kind = BadgeKind::Dot;
    return this;
}
Badge* Badge::Icon(IconName n) {
    icon = n;
    kind = BadgeKind::Icon;
    return this;
}
Badge* Badge::Color(Rgba c) {
    color = c;
    hasColor = true;
    return this;
}
Badge* Badge::WithSize(UiSize s) {
    size = s;
    return this;
}
Badge* Badge::Child(El* c) {
    if (c) children.Append(a, c);
    return this;
}

El* Badge::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    // A number badge with nothing to say is not drawn; a dot or an icon is
    // always there.
    bool visible = kind != BadgeKind::Number || count > 0;
    El* root = Div(a);
    for (El* child : children) {
        root->Child(child);
    }
    if (!visible) {
        return root;
    }
    // (size, text_size) for the icon variant. The number's own text is 10
    // whatever the badge's size is.
    float box = 16;
    if (size == UiSize::Large) {
        box = 24;
    } else if (size == UiSize::Small || size == UiSize::XSmall) {
        box = 10;
    }
    // The default red badge keeps white content in every theme. A custom
    // fill gets whichever of black and white reads better on what shows: the
    // fill over the theme's background.
    Rgba bg = hasColor ? color : th.red;
    Rgba ink = hasColor ? ReadableColorOn(RgbaBlend(th.background, color))
                        : Rgba{255, 255, 255, 255};
    El* mark = Div(a)
                   ->Absolute()
                   ->FlexRow()
                   ->ItemsCenter()
                   ->JustifyCenter()
                   ->Bg(bg)
                   ->Fg(ink);
    if (kind == BadgeKind::Dot) {
        mark->Top(0)->InsetE(0, cx->app)->W(6)->H(6)->Radius(3);
    } else if (kind == BadgeKind::Icon) {
        // The ring in the page's own background is what separates the glyph
        // from whatever it sits on.
        mark->InsetE(0, cx->app)
            ->Bottom(0)
            ->W(box)
            ->H(box)
            ->Radius(th.radiusFull)
            ->Border(1, th.background)
            ->Child(IconEl(a, icon, box * 0.6f));
    } else {
        uint64_t shown = count > max ? max : count;
        Str txt = count > max
                      ? StrDup(a, fmt("%llu+", (unsigned long long)shown))
                      : StrDup(a, fmt("%llu", (unsigned long long)shown));
        // The chip hangs off the corner by a step per digit, so a longer
        // count grows leftwards rather than pushing past the child.
        float step = 3, top = -3;
        if (size == UiSize::Large) {
            step = 1;
            top = 2;
        } else if (size == UiSize::Small || size == UiSize::XSmall) {
            step = 4;
            top = -4;
        }
        // py_0p5 / px_0p5 / min_w_3p5 are rems; text_size(px(10.)) is not.
        mark->Top(top)
            ->InsetE(-step * (float)len(txt), cx->app)
            ->Pad(Rems(cx, 0.125f))
            ->MinW(Rems(cx, 0.875f))
            ->Radius(7)
            ->Child(TextEl(a, txt)->Font(FontPx(cx, 10))->LineHeight(1.f));
    }
    root->Child(mark);
    return root;
}

static float BadgeSrgbChannel(float value) {
    return value <= 0.04045f ? value / 12.92f
                             : powf((value + 0.055f) / 1.055f, 2.4f);
}

Rgba ReadableColorOn(Rgba background) {
    float lum = 0.2126f * BadgeSrgbChannel((float)background.r / 255.f) +
                0.7152f * BadgeSrgbChannel((float)background.g / 255.f) +
                0.0722f * BadgeSrgbChannel((float)background.b / 255.f);
    // Contrast with black is (L + 0.05) / 0.05 and with white
    // 1.05 / (L + 0.05). They meet where (L + 0.05)^2 = 0.0525.
    if ((lum + 0.05f) * (lum + 0.05f) > 0.0525f) {
        return Rgba{0, 0, 0, 255};
    }
    return Rgba{255, 255, 255, 255};
}

} // namespace component
} // namespace gpui
