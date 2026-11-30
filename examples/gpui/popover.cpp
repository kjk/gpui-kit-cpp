/* gpui's popover example, ported: zed-industries/zed,
   crates/gpui/examples/popover.rs.

   Popovers on a deferred layer: one always open under its button, one that
   opens on click, and a second level opened from inside the first, each drawn
   above the page's text and lines and above the one before it.

   Rust:

       fn button(id) {
   div().id(id).bg(black()).text_color(white()).px_3().py_1() } fn popover() {
           div().flex().flex_col().items_center().justify_center()
               .shadow_lg().p_3().rounded_md().bg(white()).text_color(black())
               .border_1().text_sm().border_color(black().opacity(0.1))
       }
       button("popover0").child("Opened Popover").child(
           deferred(anchored().anchor(Anchor::TopLeft)
               .snap_to_window_with_margin(px(8.))
               .child(popover().w_96().gap_3().child("..")))
               .priority(0))
       button("popover1").child("Open Popover")
           .on_click(|..| this.open = true)
           .when(self.open, |this| this.child(
               deferred(anchored().anchor(Anchor::TopLeft)
                   .snap_to_window_with_margin(px(8.))
                   .child(popover().w_96().gap_3().child("..")
                       .child(self.render_secondary_popover(window, cx))))
                   .priority(1)))

   `anchored().anchor(TopLeft)` with no position is `AnchorBelow(0)` here: the
   popup's top-left goes on the parent's bottom-left, and `AnchorMargin` is the
   `snap_to_window_with_margin`. Deferred and `priority` are
   `Div(cx->a)->Deferred()` and `DeferredLayer(n)`; `on_mouse_down_out` is
   `OnMouseDownOut`. The card's text is wrapped here, because a text element in
   this tree wraps only where it is told to. */

#include "gpui.h"

using namespace gpui;

struct PopoverExample {
    bool open = false;
    bool secondaryOpen = false;

    // fn button(id): the black pill a popover hangs under.
    static El* Button(Ctx* cx, Str id, Str label) {
        return Div(cx->a)
            ->Id(id)
            ->Click(HashClickId(id))
            ->Bg(RgbaHex(0x000000))
            ->Fg(RgbaHex(0xffffff))
            ->PadX(12)
            ->PadY(4)
            ->Child(TextEl(cx->a, label));
    }

    // fn popover(): the floating card itself.
    static El* Popover(Ctx* cx) {
        return Div(cx->a)
            ->FlexCol()
            ->ItemsCenter()
            ->JustifyCenter()
            ->ShadowLg()
            ->Pad(12)
            ->Radius(6)
            ->Bg(RgbaHex(0xffffff))
            ->Fg(RgbaHex(0x000000))
            ->Border(1, Rgba8(0, 0, 0, 26))
            ->Font(14);
    }

    // fn line(color): one of the coloured rules under the buttons.
    static El* Line(Ctx* cx, Rgba color) {
        return Div(cx->a)->W(480)->H(2)->Bg(
            Rgba8(color.r, color.g, color.b, 64));
    }

    static void OnOpen(PopoverExample* self, Ctx* cx, const ClickEvent*) {
        self->open = true;
        Notify(cx);
    }

    static void OnOpenSecondary(PopoverExample* self, Ctx* cx,
                                const ClickEvent*) {
        self->secondaryOpen = true;
        Notify(cx);
    }

    // Clicking outside the first popover closes that level only (Rust's
    // on_mouse_down_out sets `open = false`). The handler is bound only while
    // the second level is closed, since that one lives inside the first.
    static void OnClose(PopoverExample* self, Ctx* cx, const MouseDownEvent*) {
        self->open = false;
        Notify(cx);
    }

    static void OnCloseSecondary(PopoverExample* self, Ctx* cx,
                                 const MouseDownEvent*) {
        self->secondaryOpen = false;
        Notify(cx);
    }

    // The second level, opened from inside the first: a nested deferred, one
    // layer above its parent.
    static El* Secondary(PopoverExample* self, Ctx* cx) {
        El* button = Button(cx, StrL("secondary-btn"), StrL("Child Popover"));
        button->MarginT(8)->OnClick(Listen(cx, &OnOpenSecondary));
        if (self->secondaryOpen) {
            El* card = Popover(cx)
                           ->Fg(RgbaHex(0x000000))
                           ->Border(1, RgbaHex(0x0000ff))
                           ->OnMouseDownOut(Listen(cx, &OnCloseSecondary))
                           ->Child(TextEl(cx->a, StrL("This is second level "
                                                      "Popover with nested "
                                                      "deferred!"))
                                       ->Wrap());
            button->Child(Div(cx->a)
                              ->Deferred()
                              ->DeferredLayer(2)
                              ->AnchorBelow(0)
                              ->AnchorMargin(8)
                              ->Child(card));
        }
        return button;
    }

    static El* Render(PopoverExample* self, Ctx* cx) {
        Arena* a = cx->a;

        // The always-open popover: deferred under its button from the first
        // frame on, at the lowest layer.
        El* alwaysOpen = Button(cx, StrL("popover0"), StrL("Opened Popover"));
        alwaysOpen->Child(Div(cx->a)
                              ->Deferred()
                              ->DeferredLayer(0)
                              ->AnchorBelow(0)
                              ->AnchorMargin(8)
                              ->Child(Popover(cx)->W(384)->Gap(12)->Child(
                                  TextEl(a, StrL("This is a default opened "
                                                 "Popover, we can use "
                                                 "deferred to render it in a "
                                                 "floating layer."))
                                      ->Wrap())));

        El* opener = Button(cx, StrL("popover1"), StrL("Open Popover"));
        opener->OnClick(Listen(cx, &OnOpen));
        if (self->open) {
            El* card = Popover(cx)->W(384)->Gap(12)->Child(
                TextEl(a, StrL("This is first level "
                               "Popover, we can use "
                               "deferred to render it in a "
                               "floating layer.\nClick "
                               "outside to close."))
                    ->Wrap());
            if (!self->secondaryOpen) {
                card->OnMouseDownOut(Listen(cx, &OnClose));
            }
            // The second level is rendered after the content, so it is on top.
            card->Child(Secondary(self, cx));
            opener->Child(Div(cx->a)
                              ->Deferred()
                              ->DeferredLayer(1)
                              ->AnchorBelow(0)
                              ->AnchorMargin(8)
                              ->Child(card));
        }

        return Div(a)
            ->FlexCol()
            ->Gap(12)
            ->SizeFull()
            ->Bg(RgbaHex(0xffffff))
            ->Fg(RgbaHex(0x000000))
            ->JustifyCenter()
            ->ItemsCenter()
            ->Child(
                Div(a)->FlexRow()->Gap(16)->Child(alwaysOpen)->Child(opener))
            ->Child(TextEl(a, StrL("Here is an example text rendered, to "
                                   "ensure the Popover will float above this "
                                   "contents.")))
            ->Child(Line(cx, RgbaHex(0xff0000)))
            ->Child(Line(cx, RgbaHex(0xffff00)))
            ->Child(Line(cx, RgbaHex(0x0000ff)))
            ->Child(Line(cx, RgbaHex(0x00ff00)));
    }
};

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    Entity<PopoverExample> view = EntityNew<PopoverExample>(app);
    return AppRunView(StrL("popover"), 800, 600, view.id, app, WinOpts{});
}
