/* gpui's uniform_list example, ported: zed-industries/zed,
   crates/gpui/examples/uniform_list.rs.

   Rust:

       div().size_full().bg(rgb(0xffffff)).child(
           uniform_list("entries", 50, cx.processor(|_this, range, _window, _cx|
   { let mut items = Vec::new(); for ix in range { let item = ix + 1;
                   items.push(div().id(ix).px_2().cursor_pointer()
                       .on_click(move |_event, _window, _cx| {
                           println!("clicked Item {item:?}");
                       })
                       .child(format!("Item {item}")))
               }
               items
           }))
           .h_full(),
       )

   Fifty rows in a 300 by 300 window: `uniform_list` builds only the rows the
   viewport shows, all of them at the height it measured from item 0, and
   scrolls on its own. Here `UniformListEl` is that element — the same
   virtual list the port's `List` and `TableView` render through, with one
   row height instead of a size per item — and `row` builds one item where
   Rust hands its closure the visible range.

   The click prints through `logf` (out/gpui.log beside the working
   directory), since a windowed example has no console on Windows. */

#include "gpui.h"

using namespace gpui;

struct UniformListExample {
    // println!("clicked Item {}"), with `item` the one-based row.
    static void OnRowClick(UniformListExample*, Ctx*, const ClickEvent*,
                           int64_t ix) {
        logf("clicked Item %d", (int)ix + 1);
    }

    // One row: `div().id(ix).px_2().cursor_pointer()...child("Item n")`. The
    // row's id is its position, and the listener carries it as its argument.
    static El* Row(void*, Ctx* cx, int ix) {
        return Div(cx->a)
            ->Click(ix + 1)
            ->PadX(8)
            ->Cursor(CursorKind::Pointer)
            ->OnClick(Listen(cx, &OnRowClick, ix))
            ->Child(TextEl(cx->a, StrDup(cx->a, Str(fmt("Item %d", ix + 1)))));
    }

    static El* Render(UniformListExample*, Ctx* cx) {
        return Div(cx->a)
            ->SizeFull()
            ->Bg(RgbaHex(0xffffff))
            ->Child(UniformListEl(cx, StrL("entries"), 50, &Row, nullptr));
    }
};

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    return AppRunView(StrL("uniform_list"), 300, 300,
                      EntityNew<UniformListExample>(app).id, app, WinOpts{});
}
