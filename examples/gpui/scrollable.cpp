/* gpui's scrollable example, ported: zed-industries/zed,
   crates/gpui/examples/scrollable.rs.

   Rust:

       div()
           .size_full().id("vertical").p_4().overflow_scroll()
           .bg(gpui::white())
           .child("Example for test 2 way scroll in nested layout")
           .child(div().h(px(5000.)).border_1().border_color(blue())
                  .bg(blue().opacity(0.05)).p_4()
                  .child(div().mb_5().w_full().id("horizontal")
                         .overflow_scroll()
                         .child(div().w(px(2000.)).h(px(150.))
                                .bg(green().opacity(0.1))
                                .hover(|this| this.bg(green().opacity(0.2)))
                                .border_1().border_color(green()).p_4()
                                .child("Scroll Horizontal")))
                  .child("Scroll Vertical"))

   A 5000 px page scrolled two ways with a 2000 px strip scrolled sideways
   inside it, so scrolling the page down has to work with the pointer over the
   strip.

   `overflow_scroll()` is the offset pair here — `ScrollX` and `ScrollY` both
   mark the box as a scroll container and carry the offset the box is scrolled
   to, because the offset belongs to the view (ScrollRect, gpui.h), not to the
   element. The wheel reports where the box should be through `OnScroll`, and
   the two handlers below store it; that is the same contract
   `track_scroll(&handle)` has with a ScrollHandle in Rust, one frame later.

   Two differences the port needs, both about who receives the wheel:

   - `HideScrollbar()`. Rust paints a bar only where a `Scrollbar` element asks
     for one; the port draws an integrated bar down every scroll box, so it has
     to be turned off to match.
   - `ScrollMask(Axis::Horizontal)` on the strip. Rust's wheel reaches every
     scroller under the pointer — the strip takes no vertical delta because it
     has no vertical overflow, and the page scrolls. The port gives a gesture
     to one scroller, the innermost with a listener, so the strip has to say
     that the horizontal axis is the only one it owns; a vertical wheel then
     passes to the page. That is the same mark `ScrollableMask::Apply` puts on
     gpui-kit's horizontal scroll areas (base/scrollable_mask.cpp). Without it
     a plain wheel over the strip would be read as a sideways swipe and the
     page would never scroll while the pointer is on the strip.

   Colours: white 0xffffff, blue 0x0000ff, green 0x00ff00. `opacity(0.05)`,
   `0.1` and `0.2` are alpha 13, 26 and 51 of 255. */

#include "gpui.h"

using namespace gpui;

struct Scrollable {
    // The page's offset and the strip's, each remembered across frames.
    float pageX = 0;
    float pageY = 0;
    float stripX = 0;
    float stripY = 0;

    static void OnPageScroll(Scrollable* self, Ctx* cx, const ScrollEvent* ev) {
        self->pageY = ev->offsetY;
        self->pageX = ev->offsetX;
        Notify(cx);
    }

    static void OnStripScroll(Scrollable* self, Ctx* cx,
                              const ScrollEvent* ev) {
        self->stripY = ev->offsetY;
        self->stripX = ev->offsetX;
        Notify(cx);
    }

    static El* Render(Scrollable* self, Ctx* cx) {
        Arena* a = cx->a;
        Rgba green = RgbaHex(0x00ff00);
        Rgba blue = RgbaHex(0x0000ff);
        // `div().w(px(2000.)).h(px(150.))`: wider than the strip's viewport,
        // which is what makes the strip scroll.
        El* wide = Div(a)
                       ->Id(StrL("horizontal-content"))
                       ->Click(HashClickId(StrL("horizontal-content")))
                       ->W(2000)
                       ->H(150)
                       ->Bg(Background{Rgba8(0, 255, 0, 26)})
                       ->HoverBg(Background{Rgba8(0, 255, 0, 51)})
                       ->Border(1, green)
                       ->Pad(16)
                       ->Child(TextEl(a, StrL("Scroll Horizontal")));
        // `.mb_5()` — 1.25rem, 20 px — and `.w_full()`.
        El* strip = Div(a)
                        ->MarginB(20)
                        ->W(kFill)
                        ->Id(StrL("horizontal"))
                        ->ScrollX(self->stripX)
                        ->ScrollY(self->stripY)
                        ->ScrollMask(Axis::Horizontal)
                        ->HideScrollbar()
                        ->OnScroll(Listen(cx, &OnStripScroll))
                        ->Child(wide);
        El* page = Div(a)
                       ->H(5000)
                       ->Border(1, blue)
                       ->Bg(Background{Rgba8(0, 0, 255, 13)})
                       ->Pad(16)
                       ->Child(strip)
                       ->Child(TextEl(a, StrL("Scroll Vertical")));
        return Div(a)
            ->SizeFull()
            ->Id(StrL("vertical"))
            ->Pad(16)
            ->ScrollX(self->pageX)
            ->ScrollY(self->pageY)
            ->HideScrollbar()
            ->Bg(Background{RgbaHex(0xffffff)})
            ->OnScroll(Listen(cx, &OnPageScroll))
            ->Child(TextEl(a, StrL("Example for test 2 way scroll in nested "
                                   "layout")))
            ->Child(page);
    }
};

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    return AppRunView(StrL("scrollable"), 500, 500,
                      EntityNew<Scrollable>(app).id, app, WinOpts{});
}
