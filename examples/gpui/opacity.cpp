/* gpui's opacity example, ported: zed-industries/zed,
   crates/gpui/examples/opacity.rs.

   A panel over background text, drawn at half opacity; clicking it starts an
   animation that raises the opacity from 0 to 1 a hundredth at a time, one
   frame per step. Everything inside the panel is drawn at the panel's
   opacity, so the panel's white, the blue block, its shadow, the text and the
   icons all fade together.

   Rust:

       div().id("panel").on_click(cx.listener(Self::start_animation))
           .absolute().top_8().left_8().right_8().bottom_8()
           .opacity(self.opacity)
           .. .child(div().size(px(300.)).bg(blue()).border_3().border_color(black())
               .shadow(vec![BoxShadow::new(px(10.), px(10.), hsla(0,0,0,0.5))
                   .blur_radius(px(1.)).spread_radius(px(5.))])
               .child(img("image/app-icon.png").size_8())
               .. .child(div().text_decoration_2().text_decoration_wavy()
                   .text_decoration_color(red()).child("opacity: 0.5"))
               .. .child(svg().path("image/arrow_circle.svg").size_8())
               .. .child(img("image/black-cat-typing.gif").size_12()))

   Three deliberate substitutions, recorded in port-status.md: the example's
   images (`app-icon.png`, `black-cat-typing.gif`) are not in this repo, so
   two compiled icons stand in; the wavy, 2-DIP red underline becomes the
   port's plain underline (width and wave are not element properties here);
   and the emoji row's hover opacity is left out (no per-element hover style
   hook on text). The opacity of the tree and the click animation are
   gpui's own and are what the example is about. */

#include "gpui.h"

using namespace gpui;

struct OpacityExample {
    float opacity = 0.5f;
    bool animating = false;

    static void OnClick(OpacityExample* self, Ctx* cx, const ClickEvent*) {
        self->opacity = 0.f;
        self->animating = true;
        Notify(cx);
    }

    static El* Icon(Ctx* cx, IconName name, float size) {
        return IconEl(cx->a, name, size)->Fg(RgbaHex(0x000000));
    }

    static El* Render(OpacityExample* self, Ctx* cx) {
        Arena* a = cx->a;
        // The animation Rust drives with request_animation_frame: 0.005 a
        // frame until 1, then it stops asking.
        if (self->animating) {
            self->opacity += 0.005f;
            if (self->opacity >= 1.f) {
                self->animating = false;
                self->opacity = 1.f;
            } else {
                WindowRequestAnimationFrame(cx->win);
            }
        }

        // The background layer: full size, blue text, a hairline border.
        El* background = Div(a)
                             ->Flex()
                             ->SizeFull()
                             ->JustifyCenter()
                             ->ItemsCenter()
                             ->Border(1, Rgba8(0, 0, 0, 26))
                             ->Fg(RgbaHex(0x0000ff))
                             ->Child(Div(a)->Child(
                                 TextEl(a, StrL("This is background text."))));

        // The blue block: 300 square, black border, one hard shadow.
        BoxShadow shadow = {};
        shadow.x = 10;
        shadow.y = 10;
        shadow.blur = 1;
        shadow.spread = 5;
        shadow.color = Rgba8(0, 0, 0, 128);

        El* blueBlock = Div(a)
                            ->FlexCol()
                            ->Gap(8)
                            ->JustifyCenter()
                            ->ItemsCenter()
                            ->W(300)
                            ->H(300)
                            ->Bg(RgbaHex(0x0000ff))
                            ->Border(3, RgbaHex(0x000000))
                            ->Shadows(&shadow, 1)
                            ->Child(Icon(cx, IconName::CircleAlert, 32))
                            ->Child(TextEl(a, StrL("Opacity Panel (Click to test)")));

        // The deep-level text: black box, white text, underlined. Rust's wavy
        // 2-DIP red decoration is the port's plain underline.
        Str opacityLabel = Str(fmt("opacity: %.1f", (double)self->opacity));
        blueBlock->Child(Div(a)
                             ->Flex()
                             ->JustifyCenter()
                             ->ItemsCenter()
                             ->Pad(16)
                             ->Bg(RgbaHex(0x000000))
                             ->Fg(RgbaHex(0xffffff))
                             ->Child(TextEl(a, opacityLabel)->Underline()));
        blueBlock->Child(Icon(cx, IconName::Ban, 32));

        // The emoji row: Rust fades each one on hover; the port has no
        // per-element hover opacity on text, so they are plain.
        El* emojiRow = Div(a)->FlexRow()->Gap(4);
        const char* emoji[6] = {"🌄", "✅", "🎉", "🐿", "🐵", "🐶"};
        for (int i = 0; i < 6; i++) {
            emojiRow->Child(TextEl(a, Str(emoji[i])));
        }
        blueBlock->Child(emojiRow);
        blueBlock->Child(Icon(cx, IconName::CircleAlert, 48));

        // The panel: absolute, 32 DIPs in from each side (Rust's top_8 etc.),
        // painted at self.opacity. Everything below inherits it.
        El* panel = Div(a)
                        ->Id(StrL("panel"))
                        ->Click(1)
                        ->OnClick(Listen(cx, &OnClick))
                        ->Absolute()
                        ->Top(32)
                        ->Left(32)
                        ->Right(32)
                        ->Bottom(32)
                        ->Opacity(self->opacity)
                        ->Flex()
                        ->JustifyCenter()
                        ->ItemsCenter()
                        ->Bg(RgbaHex(0xffffff))
                        ->Border(3, RgbaHex(0xff0000))
                        ->Fg(RgbaHex(0xffff00))
                        ->Child(blueBlock);

        return Div(a)
            ->FlexRow()
            ->SizeFull()
            ->Bg(RgbaHex(0xe0e0e0))
            ->Font(20)
            ->Child(background)
            ->Child(panel);
    }
};

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    Entity<OpacityExample> view = EntityNew<OpacityExample>(app);
    return AppRunView(StrL("opacity"), 500, 500, view.id, app, WinOpts{});
}
