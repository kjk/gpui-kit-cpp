/* gpui's pattern example, ported: zed-industries/zed,
   crates/gpui/examples/pattern.rs.

   Three striped rows of the same height that should line up, the same pattern
   at two different stripe spacings, a flat fill and a linear gradient.

   Rust:

       div().flex().flex_col().gap_3().bg(rgb(0xffffff)).size(px(600.0))
           .justify_center().items_center().shadow_lg().text_xl()
           .text_color(rgb(0x000000))
           .child("Pattern Example")
           .child(div().flex().flex_col().border_1().border_color(blue())
                  .child(div().w(px(54.0)).h(px(18.0))
                         .bg(pattern_slash(red(), 18.0 / 4.0, 18.0 / 4.0)))
                  ... three of those, then one spaced twice as wide ...
           .child(div().flex().flex_col().border_1().border_color(blue())
                  .bg(green().opacity(0.16))
                  .child("Elements the same height should align")
                  .child(div().w(px(256.0)).h(px(56.0))
                         .bg(pattern_slash(red(), 56.0 / 6.0, 56.0 / 6.0)))
                  ... red, green, blue, then a shorter yellow row ...
           .child(div().border_1().border_color(blue())
                  .w(px(240.0)).h(px(40.0)).bg(red()))
           .child(div().border_1().border_color(blue())
                  .w(px(240.0)).h(px(40.0))
                  .bg(linear_gradient(45., linear_color_stop(red(), 0.),
                                      linear_color_stop(blue(), 1.))))

   `pattern_slash` is `BackgroundPatternSlash` here: diagonal stripes of the
   named colour, `width` DIPs across and one every width + interval. They are
   anchored at each box's top-left, which is what makes the rows of one height
   align; the fourth row of the first box spaces them twice as far apart.

   Colours: white 0xffffff, black 0x000000, red 0xff0000, green 0x00ff00,
   blue 0x0000ff, yellow 0xffff00; green at 0.16 is alpha 41 of 255. */

#include "gpui.h"

using namespace gpui;

struct PatternExample {
    // One striped box: `div().w(..).h(..).bg(pattern_slash(color, w, i))`.
    static El* Slash(Ctx* cx, float w, float h, Rgba color, float width,
                     float interval) {
        return Div(cx->a)->W(w)->H(h)->Bg(
            BackgroundPatternSlash(color, width, interval));
    }

    static El* Render(PatternExample*, Ctx* cx) {
        Arena* a = cx->a;
        Rgba blue = RgbaHex(0x0000ff);

        // 18 DIPs tall, stripes 4.5 wide: three rows at the same spacing and
        // one whose gap is doubled.
        El* first = Div(a)->FlexCol()->Border(1, blue);
        for (int i = 0; i < 3; i++) {
            first->Child(Slash(cx, 54, 18, RgbaHex(0xff0000), 4.5f, 4.5f));
        }
        first->Child(Slash(cx, 54, 18, RgbaHex(0xff0000), 4.5f, 9.f));

        El* second = Div(a)
                         ->FlexCol()
                         ->Border(1, blue)
                         ->Bg(Rgba8(0, 255, 0, 41))
                         ->Child(TextEl(a, StrL("Elements the same height "
                                                "should align")));
        const uint32_t colors[3] = {0xff0000, 0x00ff00, 0x0000ff};
        for (int i = 0; i < 3; i++) {
            second->Child(
                Slash(cx, 256, 56, RgbaHex(colors[i]), 56.f / 6.f, 56.f / 6.f));
        }
        second->Child(
            Slash(cx, 256, 26, RgbaHex(0xffff00), 56.f / 6.f, 56.f / 6.f));

        El* flat =
            Div(a)->Border(1, blue)->W(240)->H(40)->Bg(RgbaHex(0xff0000));
        El* gradient = Div(a)->Border(1, blue)->W(240)->H(40)->Bg(
            BackgroundLinear(45, ColorStopAt(RgbaHex(0xff0000), 0),
                             ColorStopAt(RgbaHex(0x0000ff), 1)));

        return Div(a)
            ->FlexCol()
            ->Gap(12)
            ->W(600)
            ->H(600)
            ->JustifyCenter()
            ->ItemsCenter()
            ->ShadowLg()
            ->Bg(RgbaHex(0xffffff))
            ->Fg(RgbaHex(0x000000))
            ->Font(20)
            ->Child(TextEl(a, StrL("Pattern Example")))
            ->Child(first)
            ->Child(second)
            ->Child(flat)
            ->Child(gradient);
    }
};

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    return AppRunView(StrL("pattern"), 600, 600,
                      EntityNew<PatternExample>(app).id, app, WinOpts{});
}
