/* gpui's grid_layout example, ported: zed-industries/zed,
   crates/gpui/examples/grid_layout.rs.

   The Holy Grail layout — header, table of contents, content, ad, footer —
   as CSS Grid. Rust:

       container_query(|container_size, _window, _cx| {
           let block = |color| div().size_full().bg(color).border_1()
               .border_dashed().rounded_md().border_color(white())
               .items_center();

           if container_size.width < px(400.) {
               container.flex().flex_col()
                   .child(header.h_12().flex_none())
                   .child(table_of_contents.h_20().flex_none())
                   .child(content.flex_1())
                   .child(ad.h_20().flex_none())
                   .child(footer.h_12().flex_none())
           } else {
               container.grid().grid_cols(5).grid_rows(5)
                   .child(header.row_span(1).col_span_full())
                   .child(table_of_contents.col_span(1).h_56())
                   .child(content.col_span(3).row_span(3))
                   .child(ad.col_span(1).row_span(3))
                   .child(footer.row_span(1).col_span_full())
           }
       })

   `container_query` is the primitive that makes this a layout query rather
   than a window query: the callback gets the size the container was laid out
   at, so resizing the window across 400 px switches the branch on that frame.
   Here the queried box is the root view and fills the window, so the
   container is the client area; the header prints that width the way Rust's
   `Pixels` Display does, "500px".

   `items_center()` on a block is inert in CSS — a block container has no
   align-items — and it is inert here for the same reason. The blocks are
   `size_full()`, which fills the grid area in the grid branch and gives the
   column branch its stretched width.

   Colours: white 0xffffff, red 0xff0000, green 0x00ff00, blue 0x0000ff,
   black 0x000000, the container 0x505050. */

#include "gpui.h"

using namespace gpui;

// `Pixels`' Display: `{value}px`, and f32's Display prints 500.0 as "500".
// A laid-out client width is a whole or half DIP on every platform this tree
// draws on, so one decimal is enough to round-trip it.
static Str PixelsLabel(Ctx* cx, float px) {
    TempStr number = fmt("%.1f", px);
    int n = number.len;
    if (n > 2 && number.s[n - 2] == '.' && number.s[n - 1] == '0') {
        n -= 2;
    }
    StrBuilder out;
    out.Append(Str{number.s, n});
    out.Append(StrL("px"));
    return StrDup(cx->a, Str(out.els, len(out)));
}

struct GridLayout {
    // `block(color)`: size_full, the fill, a dashed 1 px white border,
    // rounded_md and its label. The label wraps because Rust's white_space
    // defaults to normal; this tree's text wraps where `Wrap()` names it, so
    // the label names it — "Table of contents" has to fold in a fifth of the
    // width, as it does upstream.
    static El* Block(Ctx* cx, Rgba color, Str label) {
        return Div(cx->a)
            ->SizeFull()
            ->Bg(color)
            ->Border(1, RgbaHex(0xffffff))
            ->Dashed()
            ->Radius(6)
            ->ItemsCenter()
            ->Child(TextEl(cx->a, label)->Wrap());
    }

    // The two blocks whose text is white: `text_color(gpui::white())`.
    static El* BlockWhiteText(Ctx* cx, Rgba color, Str label) {
        return Block(cx, color, label)->Fg(RgbaHex(0xffffff));
    }

    // The `container_query` callback: everything below is built from the
    // container's size alone, so the two branches are two trees.
    static El* Layout(Ctx* cx, Size size) {
        El* header = Block(
            cx, RgbaHex(0xffffff),
            StrDup(cx->a, Str(fmt("Header — %s", PixelsLabel(cx, size.w)))));
        El* toc = Block(cx, RgbaHex(0xff0000), StrL("Table of contents"));
        El* content = Block(cx, RgbaHex(0x00ff00), StrL("Content"));
        El* ad = BlockWhiteText(cx, RgbaHex(0x0000ff), StrL("AD :("));
        El* footer = BlockWhiteText(cx, RgbaHex(0x000000), StrL("Footer"));

        El* container = Div(cx->a)->Gap(4)->Bg(RgbaHex(0x505050))->SizeFull();
        container->ShadowLg();

        if (size.w < 400) {
            // One stacked column: h_12 / h_20 are 48 and 80 DIPs, and the
            // content takes what is left.
            container->FlexCol();
            container->Child(header->H(48)->FlexNone());
            container->Child(toc->H(80)->FlexNone());
            container->Child(content->Flex1());
            container->Child(ad->H(80)->FlexNone());
            container->Child(footer->H(48)->FlexNone());
            return container;
        }
        // Five equal columns and rows. The header and footer cross all five
        // columns; the table of contents, the content and the ad share the
        // row below them, and the content and the ad are three rows tall.
        container->Grid()->GridCols(5)->GridRows(5);
        container->Child(header->RowSpan(1)->ColSpanFull());
        container->Child(toc->ColSpan(1)->H(224));
        container->Child(content->ColSpan(3)->RowSpan(3));
        container->Child(ad->ColSpan(1)->RowSpan(3));
        container->Child(footer->RowSpan(1)->ColSpanFull());
        return container;
    }

    static El* Build(void*, Ctx* cx, Size size) { return Layout(cx, size); }

    static El* Render(GridLayout*, Ctx* cx) {
        return ContainerQueryEl(cx, &Build, nullptr);
    }
};

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    return AppRunView(StrL("grid_layout"), 500, 500,
                      EntityNew<GridLayout>(app).id, app, WinOpts{});
}
