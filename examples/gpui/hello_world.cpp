/* gpui's own hello_world, ported: zed-industries/zed,
   crates/gpui/examples/hello_world.rs.

   Rust:

       div()
           .flex().flex_col().gap_3().bg(rgb(0x505050)).size(px(500.0))
           .justify_center().items_center().shadow_lg()
           .border_1().border_color(rgb(0x0000ff))
           .text_xl().text_color(rgb(0xffffff))
           .child(format!("Hello, {}!", self.text))
           .child(div().flex().gap_2().child(...six 8x8 swatches...))

   The window is a plain `div` tree: no component library, no theme. The six
   swatches are `size_8` (32 px) boxes with a dashed 1 px border and
   `rounded_md` (6 px). `ShadowLg()` is gpui's own large shadow, one of the
   few things this example exercises beyond layout. */

#include "gpui.h"

using namespace gpui;

struct HelloWorld {
    Str text = StrL("World");

    // A swatch: `div().size_8().bg(c).border_1().border_dashed().rounded_md()
    // .border_color(border)`.
    static El* Swatch(Arena* a, uint32_t fill, uint32_t border) {
        return Div(a)
            ->W(32)
            ->H(32)
            ->Radius(6)
            ->Bg(Background{RgbaHex(fill)})
            ->Border(1, RgbaHex(border))
            ->Dashed();
    }

    static El* Render(HelloWorld* self, Ctx* cx) {
        El* swatches = Div(cx->a)->FlexRow()->Gap(8);
        const uint32_t fills[] = {0xff0000, 0x00ff00, 0x0000ff,
                                  0xffff00, 0x000000, 0xffffff};
        const uint32_t borders[] = {0xffffff, 0xffffff, 0xffffff,
                                    0xffffff, 0xffffff, 0x000000};
        for (int i = 0; i < 6; i++) {
            swatches->Child(Swatch(cx->a, fills[i], borders[i]));
        }
        return Div(cx->a)
            ->FlexCol()
            ->Gap(12)
            ->W(500)
            ->H(500)
            ->JustifyCenter()
            ->ItemsCenter()
            ->ShadowLg()
            ->Border(1, RgbaHex(0x0000ff))
            ->Bg(Background{RgbaHex(0x505050)})
            ->Fg(RgbaHex(0xffffff))
            ->Font(20)
            ->Child(TextEl(cx->a, StrDup(cx->a, Str(fmt("Hello, %s!", self->text)))))
            ->Child(swatches);
    }
};

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    Entity<HelloWorld> root = EntityNew<HelloWorld>(app);
    root.Get(app)->text = StrL("World");
    return AppRunView(StrL("Hello World"), 500, 500, root.id, app, WinOpts{});
}
