/* gpui's active_state_bug example, ported: zed-industries/zed,
   crates/gpui/examples/active_state_bug.rs.

   "Click the button -- the `.active()` background gets stuck on every other
   click." The point is hover/active styling from `.hover(..)` / `.active(..)`,
   not the bug: the port carries the same HoverBg/ActiveBg pair on a div, so the
   colours below are Zed's default dark theme values converted to 8-bit.

   Rust colours:
       bg     hsla(215/360, 0.12, 0.15, 1.)
       text   hsla(221/360, 0.11, 0.86, 1.)
       hover  hsla(225/360, 0.118, 0.267, 1.)
       active hsla(220/360, 0.118, 0.20, 1.) */

#include "gpui.h"

using namespace gpui;

struct Example {
    // Rust's `.on_click(|_, _, _| {})`: the port needs the handler for the
    // box to have a click identity, which HoverBg/ActiveBg test.
    static void OnClick(Example*, Ctx*, const ClickEvent*) {}

    static El* Render(Example*, Ctx* cx) {
        Rgba bg = RgbaHex(0x22252b);
        Rgba text = RgbaHex(0xd7dadf);
        Rgba hover = RgbaHex(0x3c404c);
        Rgba active = RgbaHex(0x2d3139);
        return Div(cx->a)
            ->Bg(Background{bg})
            ->SizeFull()
            ->Pad(4)
            ->Child(Div(cx->a)
                        ->Id(StrL("button"))
                        ->Click(1)
                        ->OnClick(Listen(cx, &OnClick))
                        ->PadX(8)
                        ->PadY(2)
                        ->Radius(6)
                        ->Font(14)
                        ->Fg(text)
                        ->HoverBg(Background{hover})
                        ->ActiveBg(Background{active})
                        ->Child(TextEl(cx->a, StrL("Click me"))));
    }
};

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    return AppRunView(StrL("active_state_bug"), 200, 60,
                      EntityNew<Example>(app).id, app, WinOpts{});
}
