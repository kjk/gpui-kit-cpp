#include "ui/plot.h"
#include "ui/popover.h"
#include "base/motion.h"

#include <math.h>
#include <string.h>

namespace gpui {

namespace component {

Point PlotTooltipPlace(Point cursor, Size within, Size box, float gap) {
    Point at;
    // Left of the middle, the box sits to the right of the cursor; past it,
    // the box's right edge is what hugs the cursor instead.
    if (cursor.x < within.w * 0.5f) {
        at.x = cursor.x + gap;
    } else {
        at.x = cursor.x - gap - box.w;
    }
    if (cursor.y < within.h * 0.5f) {
        at.y = cursor.y + gap;
    } else {
        at.y = cursor.y - gap - box.h;
    }
    // The flip is what keeps it inside; this is only for a box too big for
    // the plot to hold either way.
    if (at.x < 0) {
        at.x = 0;
    }
    if (at.y < 0) {
        at.y = 0;
    }
    return at;
}

namespace plot {

CrossLine CrossLine::New(Point value) {
    CrossLine out;
    out.point = value;
    return out;
}

CrossLine* CrossLine::Band(float value) {
    thickness = value;
    dashed = false;
    return this;
}

CrossLine* CrossLine::Horizontal() {
    direction = CrossLineAxis::Horizontal;
    return this;
}

CrossLine* CrossLine::Both() {
    direction = CrossLineAxis::Both;
    return this;
}

CrossLine* CrossLine::Height(float value) {
    hasVerticalLength = true;
    verticalLength = value;
    return this;
}

CrossLine* CrossLine::Width(float value) {
    hasHorizontalLength = true;
    horizontalLength = value;
    return this;
}

CrossLine* CrossLine::Span(float start, float length) {
    verticalStart = start;
    hasVerticalLength = true;
    verticalLength = length;
    return this;
}

CrossLine* CrossLine::HSpan(float start, float length) {
    horizontalStart = start;
    hasHorizontalLength = true;
    horizontalLength = length;
    return this;
}

bool CrossLine::ShowVertical() const {
    return direction == CrossLineAxis::Vertical ||
           direction == CrossLineAxis::Both;
}

bool CrossLine::ShowHorizontal() const {
    return direction == CrossLineAxis::Horizontal ||
           direction == CrossLineAxis::Both;
}

El* CrossLine::IntoEl(Ctx* cx) const {
    const Theme& theme = ThemeNow(cx->app);
    Rgba color = dashed ? RgbaMixHsl(theme.border, theme.foreground, .8f)
                        : RgbaOpacity(theme.foreground, .08f);
    float width = dashed ? 0 : thickness;
    El* root = Div(cx->a)->SizeFull()->Absolute()->Top(0)->Left(0);
    if (ShowVertical()) {
        El* line = Div(cx->a)
                       ->Absolute()
                       ->Left(point.x - width * .5f)
                       ->Top(verticalStart)
                       ->W(width)
                       ->H(hasVerticalLength ? verticalLength : kFill);
        if (dashed) {
            line->BorderL(1, color)->Dashed();
        } else {
            line->Bg(color);
        }
        root->Child(line);
    }
    if (ShowHorizontal()) {
        El* line = Div(cx->a)
                       ->Absolute()
                       ->Left(horizontalStart)
                       ->Top(point.y - width * .5f)
                       ->W(hasHorizontalLength ? horizontalLength : kFill)
                       ->H(width);
        if (dashed) {
            line->BorderT(1, color)->Dashed();
        } else {
            line->Bg(color);
        }
        root->Child(line);
    }
    return root;
}

Dot Dot::New(Point value) {
    Dot out;
    out.point = value;
    return out;
}

Dot* Dot::Size(float value) {
    size = value;
    return this;
}

Dot* Dot::Stroke(Rgba value) {
    stroke = value;
    return this;
}

Dot* Dot::Fill(Rgba value) {
    fill = value;
    return this;
}

Dot* Dot::Halo(float value) {
    halo = value;
    return this;
}

El* Dot::IntoEl(Ctx* cx) const {
    float offset = size * .5f - .5f;
    El* dot = Div(cx->a)
                  ->Absolute()
                  ->W(size)
                  ->H(size)
                  ->Radius(size * .5f)
                  ->Border(1, stroke)
                  ->Bg(fill)
                  ->Left(point.x - offset)
                  ->Top(point.y - offset);
    if (halo <= 0) {
        return dot;
    }
    El* ring = Div(cx->a)
                   ->Absolute()
                   ->W(halo)
                   ->H(halo)
                   ->Radius(halo * .5f)
                   ->Bg(RgbaOpacity(fill, 0.2f))
                   ->Left(point.x - halo * .5f)
                   ->Top(point.y - halo * .5f);
    return Div(cx->a)->Absolute()->Top(0)->Left(0)->Child(ring)->Child(dot);
}

Tooltip* Tooltip::New(Ctx* cx, Point cursor, Size within) {
    Tooltip* out = ArenaNew<Tooltip>(cx->a);
    out->a = cx->a;
    out->cx = cx;
    out->cursor = cursor;
    out->within = within;
    return out;
}

Tooltip* Tooltip::Title(Str value) {
    hasTitle = true;
    title = value;
    return this;
}

bool TooltipHasSwatches(const ArenaVec<TooltipRow>& rows) {
    for (const TooltipRow& row : rows) {
        if (row.hasColor) {
            return true;
        }
    }
    return false;
}

Tooltip* Tooltip::PlainRow(Str label, Str value) {
    TooltipRow row;
    row.label = label;
    row.value = value;
    rows.Append(a, row);
    return this;
}

Tooltip* Tooltip::ValueColor(Rgba color) {
    if (len(rows) > 0) {
        rows[len(rows) - 1].valueColor = color;
        rows[len(rows) - 1].hasValueColor = true;
    }
    return this;
}

Tooltip* Tooltip::Row(Rgba color, Str label, Str value) {
    TooltipRow row;
    row.color = color;
    row.hasColor = true;
    row.label = label;
    row.value = value;
    rows.Append(a, row);
    return this;
}

Tooltip* Tooltip::Gap(float value) {
    gap = value;
    return this;
}

Tooltip* Tooltip::Cross(const plot::CrossLine& value) {
    hasCrossLine = true;
    crossLine = value;
    return this;
}

Tooltip* Tooltip::Dots(const Dot* values, int count) {
    if (values && count > 0) {
        dots.AppendMany(a, values, count);
    }
    return this;
}

Tooltip* Tooltip::Appearance(bool value) {
    appearance = value;
    return this;
}

Tooltip* Tooltip::Child(El* value) {
    if (value) {
        children.Append(a, value);
    }
    return this;
}

Tooltip* Tooltip::Progress(float value) {
    value = ClampF(value, 0, 1);
    progress = value;
    return this;
}

Tooltip* Tooltip::Focus(float value) {
    return Progress(value);
}

Tooltip* Tooltip::Glide(bool value) {
    glide = value;
    return this;
}

El* Tooltip::IntoEl() {
    const Theme& theme = ThemeNow(cx->app);
    // Rendered within the plot's id scope, so this is the fade the plot
    // tracked for it this frame; fully opaque outside a plot.
    float overlay = progress >= 0 ? progress : HoverProgress(cx);
    bool entering = IsHoverEntering(cx);
    // Glide the crosshair along the axis it marks and each dot on both, on
    // the pointer spring, adopting the datum on the entering frame. GLIDE:
    // the spring ids a tooltip glides its crosshair with.
    if (glide && cx && cx->win) {
        Spring policy = PointerSpring(cx->app).WithTravel(!entering);
        if (hasCrossLine) {
            if (crossLine.ShowVertical()) {
                crossLine.point.x =
                    motion::spring(cx,
                                   motion::TransitionId(
                                       StrL("__plot-tooltip-glide"), StrL("x")),
                                   crossLine.point.x, policy);
            }
            if (crossLine.ShowHorizontal()) {
                crossLine.point.y =
                    motion::spring(cx,
                                   motion::TransitionId(
                                       StrL("__plot-tooltip-glide"), StrL("y")),
                                   crossLine.point.y, policy);
            }
        }
        for (int i = 0; i < len(dots); i++) {
            Str ix = StrDup(a, fmt("%d", i));
            dots[i].point.x = motion::spring(
                cx, motion::TransitionId(StrL("__plot-hover-dot-x"), ix),
                dots[i].point.x, policy);
            dots[i].point.y = motion::spring(
                cx, motion::TransitionId(StrL("__plot-hover-dot-y"), ix),
                dots[i].point.y, policy);
        }
    }
    El* root =
        Div(a)->SizeFull()->Absolute()->Top(0)->Left(0)->Opacity(overlay);
    if (hasCrossLine) {
        root->Child(crossLine.IntoEl(cx));
    }
    for (const Dot& dot : dots) {
        // The ring grows out of the dot as the hover fades in.
        Dot shown = dot;
        shown.halo = dot.halo * overlay;
        root->Child(shown.IntoEl(cx));
    }
    // v_flex().gap_y_1(): the row rhythm the structured content lays out
    // with, so a tooltip built from freeform children keeps it too. And one
    // size for every tooltip, structured or freeform, boxed or bare: the
    // compact text_xs tier.
    El* content = Div(a)->FlexCol()->Gap(Rems(cx, 0.25f))->Font(12);
    if (hasTitle || len(rows) > 0) {
        if (hasTitle) {
            content->Child(TextEl(a, title)->Semibold());
        }
        bool swatched = TooltipHasSwatches(rows);
        for (const TooltipRow& row : rows) {
            El* left = Div(a)->FlexRow()->ItemsCenter()->Gap(Rems(cx, 0.375f));
            if (swatched) {
                El* swatch = Div(a)
                                 ->W(Rems(cx, 0.5f))
                                 ->H(Rems(cx, 0.5f))
                                 ->Radius(theme.radius * .5f);
                if (row.hasColor) {
                    swatch->Bg(row.color);
                }
                left->Child(swatch);
            }
            left->Child(TextEl(a, row.label)->Fg(theme.mutedFg));
            El* value = TextEl(a, row.value);
            if (row.hasValueColor) {
                value->Fg(row.valueColor);
            }
            content->Child(Div(a)
                               ->FlexRow()
                               ->ItemsCenter()
                               ->JustifyBetween()
                               ->Gap(Rems(cx, 0.75f))
                               ->Child(left)
                               ->Child(value));
        }
    } else {
        for (El* child : children) {
            content->Child(child);
        }
    }
    if (!appearance) {
        content->SizeFull()->Opacity(overlay);
    } else {
        PopoverSurface(cx, content)
            ->Absolute()
            ->MinW(150)
            ->Pad(Rems(cx, 0.5f))
            ->Opacity(overlay);
        if (cursor.x < within.w * .5f) {
            content->Left(cursor.x + gap);
        } else {
            content->Right(within.w - cursor.x + gap);
        }
        if (cursor.y < within.h * .5f) {
            content->Top(cursor.y + gap);
        } else {
            content->Bottom(within.h - cursor.y + gap);
        }
    }
    root->Child(content->Deferred());
    return root;
}

void PlotOverlayAttach(PaintCtx* ctx, El* plot, Bounds bounds, El* overlay) {
    if (!ctx || !plot || !overlay) {
        return;
    }
    // Laid out under the plot's own text style, as a virtual list lays out
    // the rows it binds while it paints.
    LayoutEl(ctx, overlay, bounds.x, bounds.y, bounds.w, bounds.h,
             plot->laidFont, plot->style.color);
    plot->Child(overlay);
}

} // namespace plot

} // namespace component
} // namespace gpui
