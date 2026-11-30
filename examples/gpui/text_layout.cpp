/* gpui's text_layout example, ported: zed-industries/zed,
   crates/gpui/examples/text_layout.rs.

   Nine one-line texts — left, centre and right, then the same three
   underlined and the same three struck through — a row of non-wrapping text
   with its overflow hidden, and one `StyledText` whose first letter is extra
   bold and whose third is italic.

   Rust:

       div().bg(white()).flex().flex_col().gap_2().p_4().size_full()
           .child(div().child("Text left"))
           .child(div().text_center().child("Text center"))
           ...
           .child(div().text_decoration_1().child("Text left (underline)"))
           ...
           .child(div().line_through().child("Text left (line_through)"))
           ...
           .child(div().flex().gap_2().justify_between()
                  .child(div().w(px(400.)).border_1().border_color(blue())
                         .p_1().whitespace_nowrap().overflow_hidden()
                         .text_center()
                         .child("A long non-wrapping text align center"))
                  .child(div().w_32().border_1().border_color(blue())
                         .p_1().whitespace_nowrap().overflow_hidden()
                         .text_right().child("100%")))
           .child(div().flex().gap_2().justify_between().child(
               StyledText::new("ABCD").with_highlights([
                   (0..1, FontWeight::EXTRA_BOLD.into()),
                   (2..3, FontStyle::Italic.into()),
               ])))

   Every one of those is a text style on the box around the string, and this
   tree's styles cascade to the text below: `TextCenter()` / `TextRight()`,
   `Underline()` / `Strikethrough()`, `WhitespaceNowrap()` and
   `OverflowHidden()` are the same names styled.rs gives them.

   `StyledText` is a text element plus the highlights over it here — the very
   runs an editor's syntax highlighting paints with — so "ABCD" is
   `TextEl(..)->Highlights(..)` with a weight on byte 0 and an italic slant on
   byte 2. */

#include "gpui.h"

using namespace gpui;

struct TextLayoutExample {
    static El* Row(Ctx* cx, El* left, El* right) {
        return Div(cx->a)
            ->FlexRow()
            ->Gap(8)
            ->JustifyBetween()
            ->Child(left)
            ->Child(right);
    }

    static El* Render(TextLayoutExample*, Ctx* cx) {
        Arena* a = cx->a;
        Rgba blue = RgbaHex(0x0000ff);
        El* root = Div(a)
                       ->Bg(RgbaHex(0xffffff))
                       ->FlexCol()
                       ->Gap(8)
                       ->Pad(16)
                       ->SizeFull();
        const char* lines[3] = {"Text left", "Text center", "Text right"};
        for (int i = 0; i < 3; i++) {
            El* box = Div(a);
            if (i == 1) box->TextCenter();
            if (i == 2) box->TextRight();
            root->Child(box->Child(TextEl(a, Str(lines[i]))));
        }
        // The same three, underlined.
        const char* underlined[3] = {"Text left (underline)",
                                     "Text center (underline)",
                                     "Text right (underline)"};
        for (int i = 0; i < 3; i++) {
            El* box = Div(a)->Underline();
            if (i == 1) box->TextCenter();
            if (i == 2) box->TextRight();
            root->Child(box->Child(TextEl(a, Str(underlined[i]))));
        }
        // And struck through.
        const char* struck[3] = {"Text left (line_through)",
                                 "Text center (line_through)",
                                 "Text right (line_through)"};
        for (int i = 0; i < 3; i++) {
            El* box = Div(a)->Strikethrough();
            if (i == 1) box->TextCenter();
            if (i == 2) box->TextRight();
            root->Child(box->Child(TextEl(a, Str(struck[i]))));
        }
        // Two fixed widths that cannot wrap: the text is measured as one line
        // and what does not fit is clipped by the box.
        El* wide = Div(a)
                       ->W(400)
                       ->Border(1, blue)
                       ->Pad(4)
                       ->WhitespaceNowrap()
                       ->OverflowHidden()
                       ->TextCenter()
                       ->Child(TextEl(a, StrL("A long non-wrapping text align "
                                              "center")));
        El* narrow = Div(a)
                         ->W(128)
                         ->Border(1, blue)
                         ->Pad(4)
                         ->WhitespaceNowrap()
                         ->OverflowHidden()
                         ->TextRight()
                         ->Child(TextEl(a, StrL("100%")));
        root->Child(Row(cx, wide, narrow));

        // StyledText: a run's weight and slant are shaping, which is what
        // HighlightStyle's weight and fontStyle are for.
        TextHighlight runs[2] = {};
        runs[0].lo = 0;
        runs[0].hi = 1;
        runs[0].style.weight = FontWeight::ExtraBold;
        runs[1].lo = 2;
        runs[1].hi = 3;
        runs[1].style.fontStyle = HighlightFontStyle::Italic;
        El* styled = TextEl(a, StrL("ABCD"))->Highlights(runs, 2);
        root->Child(Row(cx, styled, Div(a)));
        return root;
    }
};

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    return AppRunView(StrL("text_layout"), 800, 600,
                      EntityNew<TextLayoutExample>(app).id, app, WinOpts{});
}
