/* gpui's gradient example, ported: zed-industries/zed,
   crates/gpui/examples/gradient.rs.

   The gradient matrix: two solid boxes, four diagonal gradients, four
   axis-aligned ones, two with colour stops inside the box, a pair of
   offset-stop squares, and one painted on a path in a canvas.

   Rust:

       div().bg(linear_gradient(45., linear_color_stop(red(), 0.),
                                linear_color_stop(blue(), 1.))
                    .color_space(color_space))
       .. .child(div().h_24().child(canvas(.. |bounds, ..| {
               let mut builder = gpui::PathBuilder::fill();
               builder.move_to(square_bounds.bottom_left());
               builder.line_to(square_bounds.origin + point(horizontal_offset, vertical_offset));
               .. window.paint_path(path, linear_gradient(180., ..))
           })))

   `linear_gradient(angle, stop, stop)` is `BackgroundLinear` here, and a stop
   is `ColorStopAt`. The `ColorSpace` toggle is left out: gradient
   interpolation here is sRGB, which is what gpui's default is; the Oklab
   interpolation the button switches to needs multi-stop gradient support in
   the paint backends, and is recorded in port-status.md. The canvas path is
   built with `PathBuilder` and painted by `PathBuilderPaint`. */

#include "gpui.h"

using namespace gpui;

static Background Grad(float angle, uint32_t from, float fromPct,
                       uint32_t to, float toPct) {
    return BackgroundLinear(angle, ColorStopAt(RgbaHex(from), fromPct),
                            ColorStopAt(RgbaHex(to), toPct));
}

struct GradientExample {
    // One gradient box at `flex: 1`, with the label a solid one shows.
    static El* Solid(Ctx* cx, uint32_t color) {
        return Div(cx->a)
            ->Flex1()
            ->Radius(12)
            ->Bg(RgbaHex(color))
            ->Fg(RgbaHex(0xffffff))
            ->Flex()
            ->ItemsCenter()
            ->JustifyCenter()
            ->Child(TextEl(cx->a, StrL("Solid Color")));
    }

    static El* Box(Ctx* cx, Background bg) {
        return Div(cx->a)->Flex1()->Radius(12)->Bg(bg);
    }

    static El* Render(GradientExample* self, Ctx* cx) {
        (void)self;
        Arena* a = cx->a;

        // Two solids.
        El* solids = Div(a)->Flex1()->FlexRow()->Gap(12);
        solids->Child(Solid(cx, 0xff0000))->Child(Solid(cx, 0x0000ff));

        // Four diagonal gradients.
        El* diagonals = Div(a)->Flex1()->FlexRow()->Gap(12)->H(96);
        diagonals->Child(Box(cx, Grad(45, 0xff0000, 0, 0x0000ff, 1)));
        diagonals->Child(Box(cx, Grad(135, 0xff0000, 0, 0x00ff00, 1)));
        diagonals->Child(Box(cx, Grad(225, 0x00ff00, 0, 0x0000ff, 1)));
        diagonals->Child(Box(cx, Grad(315, 0x00ff00, 0, 0xffff00, 1)));

        // Four axis-aligned ones.
        El* axes = Div(a)->Flex1()->FlexRow()->Gap(12)->H(96);
        axes->Child(Box(cx, Grad(0, 0xff0000, 0, 0xffffff, 1)));
        axes->Child(Box(cx, Grad(90, 0x0000ff, 0, 0xffffff, 1)));
        axes->Child(Box(cx, Grad(180, 0x00ff00, 0, 0xffffff, 1)));
        axes->Child(Box(cx, Grad(360, 0xffff00, 0, 0xffffff, 1)));

        // Stops inside the box.
        El* inside = Div(a)->Flex1()->Radius(12)->Bg(
            Grad(0, 0x00ff00, 0.05f, 0xffff00, 0.95f));
        El* inside2 = Div(a)->Flex1()->Radius(12)->Bg(
            Grad(90, 0x0000ff, 0.05f, 0xff0000, 0.95f));

        // The pair of half-and-half gradients.
        El* halves = Div(a)->Flex1()->FlexRow()->Gap(12);
        halves->Child(Div(a)->Flex1()->Radius(12)->Bg(
            Grad(90, 0x0000ff, 0.5f, 0xff0000, 0.5f)));
        halves->Child(Div(a)->Flex1()->Radius(12)->Bg(
            Grad(180, 0x00ff00, 0, 0x0000ff, 0.5f)));

        // The path gradient in a canvas.
        El* canvas = CanvasEl(a, &PaintPath, nullptr);
        canvas->H(96)->W(kFill);

        return Div(a)
            ->Bg(RgbaHex(0xffffff))
            ->Fg(RgbaHex(0x000000))
            ->SizeFull()
            ->Pad(16)
            ->FlexCol()
            ->Gap(12)
            ->Child(Div(a)->FlexRow()->JustifyBetween()->ItemsCenter()->Child(
                TextEl(a, StrL("Gradient Examples"))))
            ->Child(solids)
            ->Child(diagonals)
            ->Child(axes)
            ->Child(inside)
            ->Child(inside2)
            ->Child(halves)
            ->Child(canvas);
    }

    // The path the last row draws: a trapezoid whose top edge is inset by the
    // height, filled with a vertical red → blue gradient.
    static void PaintPath(PaintCtx* ctx, El* el, void*) {
        if (!ctx || !el) {
            return;
        }
        float w = el->w * 0.8f;
        float h = 80.f;
        float x = el->x + (el->w - w) * 0.5f;
        float y = el->y;
        float offset = h;
        float vOffset = 30.f;
        // The builder records into the frame arena at paint time here, which
        // is fine: the path is built once and freed with the frame.
        PathBuilder* b = PathBuilderNew(el->arena);
        PathBuilderMoveTo(b, Point{x, y + h});
        PathBuilderLineTo(b, Point{x + offset, y + vOffset});
        PathBuilderLineTo(b, Point{x + w - offset, y + vOffset});
        PathBuilderLineTo(b, Point{x + w, y + h});
        PathBuilderLineTo(b, Point{x, y + h});
        PathBuilderPaint(ctx, b, Grad(180, 0xff0000, 0, 0x0000ff, 1));
    }
};

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    Entity<GradientExample> view = EntityNew<GradientExample>(app);
    return AppRunView(StrL("gradient"), 800, 600, view.id, app, WinOpts{});
}
