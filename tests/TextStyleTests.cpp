/* styled.rs's text style as this tree's El methods: white_space
   (WhitespaceNormal / WhitespaceNowrap), overflow_hidden, text_ellipsis,
   line_clamp, and the text decoration a box hands to the text below it. The
   examples text_layout and text_wrapper are written against these. */

#include "Test.h"

// The fields each setter names, which is what the shell's style ops set too.
static void TextStyleFields() {
    Arena* arena = ArenaNew();
    El* e = Div(arena)->WhitespaceNowrap();
    utassert(!e->style.wrap && e->style.whiteSpaceSet);
    e = Div(arena)->WhitespaceNormal();
    utassert(e->style.wrap && e->style.whiteSpaceSet);
    e = Div(arena)->OverflowHidden();
    utassert(e->style.overflowX == Overflow::Hidden &&
             e->style.overflowY == Overflow::Hidden);
    // text_ellipsis: one line, an ellipsis at its end.
    e = Div(arena)->TextEllipsis();
    utassert(e->style.truncate && !e->style.wrap && e->style.whiteSpaceSet);
    // line_clamp(3) at 20 DIP is three phi lines — the default line height —
    // and the box's 1 DIP border adds to them, since it is the text that is
    // clamped and not the frame around it.
    e = Div(arena)->Font(20)->Border(1, Rgba{})->LineClampLines(3);
    utassertnear(e->style.maxH, 3 * 20 * 1.618034f + 2);
    // No border, no padding: exactly the lines.
    e = Div(arena)->Font(20)->LineClampLines(2);
    utassertnear(e->style.maxH, 2 * 20 * 1.618034f);
    // A line height this element named replaces phi.
    e = Div(arena)->Font(20)->LineHeight(1.5f)->LineClampLines(2);
    utassertnear(e->style.maxH, 60);
    ArenaDelete(arena);
}

// text_decoration_1() and line_through() are text style: the box around a
// string decorates the string, exactly as `div().line_through().child(..)`
// does in Rust.
static void TextDecorationCascades() {
    Arena* arena = ArenaNew();
    El* plain = Div(arena)->Child(TextEl(arena, StrL("a")));
    El* underlined = Div(arena)->Underline()->Child(TextEl(arena, StrL("b")));
    El* struck = Div(arena)->Strikethrough()->Child(TextEl(arena, StrL("c")));
    El* nowrap = Div(arena)->WhitespaceNowrap()->Child(
        TextEl(arena, StrL("a long line")));
    El* wrapping =
        Div(arena)->WhitespaceNormal()->Child(TextEl(arena, StrL("wrapped")));
    El* box = Div(arena)
                  ->FlexCol()
                  ->Child(plain)
                  ->Child(underlined)
                  ->Child(struck)
                  ->Child(nowrap)
                  ->Child(wrapping);
    LayoutEl(nullptr, box, 0, 0, 200, 100, 14, Rgba{});

    utassert(!plain->first->style.strike && !plain->first->style.underline);
    utassert(underlined->first->style.underline);
    utassert(struck->first->style.strike);
    // white_space cascades: the text below a nowrap box is measured as one
    // line, and the one below a normal box may wrap.
    utassert(!nowrap->first->style.wrap && nowrap->first->style.whiteSpaceSet);
    utassert(wrapping->first->style.wrap &&
             wrapping->first->style.whiteSpaceSet);
    ArenaDelete(arena);
}

void TestTextStyle() {
    TestSuite("text_style");
    TextStyleFields();
    TextDecorationCascades();
}
