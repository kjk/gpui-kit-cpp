/* gpui's text_wrapper example, ported: zed-industries/zed,
   crates/gpui/examples/text_wrapper.rs.

   One long paragraph under every way of handling text that does not fit: a
   flex row of three ellipsis boxes, a one-line truncate, a two-line
   ellipsis, a truncate and a three-line truncate, a nowrap box, and finally
   the paragraph wrapping in a full-width box.

   Rust:

       div().id("page").size_full().flex().flex_col().p_2().gap_2()
           .bg(white())
           .child(div().flex().flex_row().flex_shrink_0().gap_2()
                  .child(div().flex().border_1().border_color(red())
                         .text_ellipsis().child("longer text in flex 1"))
                  .child(div().flex().border_1().border_color(red())
                         .text_ellipsis().child("short flex"))
                  .child(div().overflow_hidden().border_1()
                         .border_color(red()).text_ellipsis().w_full()
                         .child("A short text in normal div")))
           .child(div().flex_shrink_0().text_xl().truncate()
                  .border_1().border_color(blue())
                  .child("ELLIPSIS: ".to_owned() + text))
           .child(div().flex_shrink_0().text_xl().overflow_hidden()
                  .text_ellipsis().line_clamp(2).border_1()
                  .border_color(blue()).child("ELLIPSIS 2 lines: " + text))
           .child(div().flex_shrink_0().text_xl().overflow_hidden()
                  .text_overflow(TextOverflow::Truncate("".into()))
                  .border_1().border_color(green())
                  .child("TRUNCATE: " + text))
           .child(div().flex_shrink_0().text_xl().overflow_hidden()
                  .text_overflow(TextOverflow::Truncate("".into()))
                  .line_clamp(3).border_1().border_color(green())
                  .child("TRUNCATE 3 lines: " + text))
           .child(div().flex_shrink_0().text_xl().whitespace_nowrap()
                  .overflow_hidden().border_1().border_color(black())
                  .child("NOWRAP: " + text))
           .child(div().text_xl().w_full().child(text))

   The styles are the boxes' and cascade to the text below them:
   `WhitespaceNowrap()` / `WhitespaceNormal()` are white_space, and
   `LineClampLines(n)` is line_clamp, turned into the height this tree clamps
   at. `TextEllipsis()` is the one truncation the port has — one line, an
   ellipsis at its end, which is also what `El::Truncate()` sets alone. So:

   - `truncate()` is overflow hidden, nowrap and `text_ellipsis()`, which the
     port spells `OverflowHidden()`, `WhitespaceNowrap()` and
     `TextEllipsis()`: the blue one-line box ends in an ellipsis.
   - `text_overflow(Truncate(""))` wraps and cuts with an empty truncation
     string. This tree has no custom truncation string — its ellipsis is the
     fixed end-of-line one — so those two rows wrap and clip instead, which
     paints the same thing as truncating to "".
   - `text_ellipsis()` (the red row) is the one that draws an ellipsis. The
     second blue row asks for per-line ellipses on wrapped text; this tree's
     ellipsis is a single line, so it wraps and clamps instead, without the
     ellipsis. */

#include "gpui.h"

using namespace gpui;

static Str LongText() {
    return StrL(
        "The longest word 你好世界这段是中文，こんにちはこの段落は日本語です "
        "in "
        "any of the major English language dictionaries is "
        "pneumonoultramicroscopicsilicovolcanoconiosis, a word that refers to "
        "a lung disease contracted from the inhalation of very fine silica "
        "particles, a url "
        "https://github.com/zed-industries/zed/pull/35724?query=foo&bar=2, "
        "specifically from a volcano; medically, it is the same as "
        "silicosis.");
}

// `"PREFIX: ".to_owned() + text`, which every box below is labelled with.
static Str Prefixed(Arena* a, const char* prefix, Str text) {
    StrBuilder out;
    out.Append(Str(prefix));
    out.Append(text);
    return StrDup(a, Str(out.els, len(out)));
}

struct TextWrapper {
    static El* Render(TextWrapper*, Ctx* cx) {
        Arena* a = cx->a;
        Rgba red = RgbaHex(0xff0000);
        Rgba blue = RgbaHex(0x0000ff);
        Rgba green = RgbaHex(0x00ff00);
        Rgba black = RgbaHex(0x000000);
        Str text = LongText();

        El* page = Div(a)
                       ->Id(StrL("page"))
                       ->SizeFull()
                       ->FlexCol()
                       ->Pad(8)
                       ->Gap(8)
                       ->Bg(RgbaHex(0xffffff));

        // Three ellipsis boxes in a row that does not shrink. The last one
        // takes the row's remaining width.
        El* row = Div(a)->FlexRow()->Shrink0()->Gap(8);
        row->Child(Div(a)->Flex()->Border(1, red)->TextEllipsis()->Child(
            TextEl(a, StrL("longer text in flex 1"))));
        row->Child(Div(a)->Flex()->Border(1, red)->TextEllipsis()->Child(
            TextEl(a, StrL("short flex"))));
        row->Child(Div(a)
                       ->OverflowHidden()
                       ->Border(1, red)
                       ->TextEllipsis()
                       ->W(kFill)
                       ->Child(TextEl(a, StrL("A short text in normal div"))));
        page->Child(row);

        // `truncate()`: one line with an ellipsis, cut at the box.
        page->Child(Div(a)
                        ->Shrink0()
                        ->Font(20)
                        ->WhitespaceNowrap()
                        ->OverflowHidden()
                        ->TextEllipsis()
                        ->Border(1, blue)
                        ->Child(TextEl(a, Prefixed(a, "ELLIPSIS: ", text))));
        // Two lines of wrapped text, clamped at the second.
        page->Child(
            Div(a)
                ->Shrink0()
                ->Font(20)
                ->WhitespaceNormal()
                ->OverflowHidden()
                ->LineClampLines(2)
                ->Border(1, blue)
                ->Child(TextEl(a, Prefixed(a, "ELLIPSIS 2 lines: ", text))));
        // `text_overflow(Truncate(""))`: wrapped, and a line too wide for the
        // box — the long word — is cut at its edge.
        page->Child(Div(a)
                        ->Shrink0()
                        ->Font(20)
                        ->WhitespaceNormal()
                        ->OverflowHidden()
                        ->Border(1, green)
                        ->Child(TextEl(a, Prefixed(a, "TRUNCATE: ", text))));
        page->Child(
            Div(a)
                ->Shrink0()
                ->Font(20)
                ->WhitespaceNormal()
                ->OverflowHidden()
                ->LineClampLines(3)
                ->Border(1, green)
                ->Child(TextEl(a, Prefixed(a, "TRUNCATE 3 lines: ", text))));
        // Nowrap: one line, clipped.
        page->Child(Div(a)
                        ->Shrink0()
                        ->Font(20)
                        ->WhitespaceNowrap()
                        ->OverflowHidden()
                        ->Border(1, black)
                        ->Child(TextEl(a, Prefixed(a, "NOWRAP: ", text))));
        // And the paragraph at full width, wrapping in as many lines as it
        // needs.
        page->Child(Div(a)->Font(20)->W(kFill)->WhitespaceNormal()->Child(
            TextEl(a, text)));
        return page;
    }
};

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    return AppRunView(StrL("text_wrapper"), 800, 600,
                      EntityNew<TextWrapper>(app).id, app, WinOpts{});
}
