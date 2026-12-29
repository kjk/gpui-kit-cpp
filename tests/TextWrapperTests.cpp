/* Ported from crates/base/src/input/editor/display_map/text_wrapper.rs and
 * the line_wrapper.rs it wraps with (gpui text_system).
 *
 * GPUI's wrap_line tests measure .ZedMono at 16px, whose every glyph is
 * 9.6px wide; the width function here answers that, so the boundaries are
 * the wrapper's own arithmetic and no font is involved. */

#include "Test.h"

#include <math.h>

namespace {

float MonoWidth(void*, uint32_t) {
    return 9.6f;
}

bool BoundariesAre(std::initializer_list<LineFragment> fragments, float width,
                   std::initializer_list<WrapBoundary> want) {
    Vec<WrapBoundary> got;
    LineWrapperWrapLine(fragments.begin(), (int)fragments.size(), width,
                        &MonoWidth, nullptr, &got);
    if (len(got) != (int)want.size()) {
        return false;
    }
    int i = 0;
    for (const WrapBoundary& b : want) {
        if (!(got[i++] == b)) {
            return false;
        }
    }
    return true;
}

bool TextBoundariesAre(const char* text, float width,
                       std::initializer_list<WrapBoundary> want) {
    return BoundariesAre({LineFragment::Text(Str(text))}, width, want);
}

} // namespace

// line_wrapper.rs test_wrap_line.
static void WrapLine() {
    utassert(TextBoundariesAre("aa bbb cccc ddddd eeee", 72,
                               {{7, 0}, {12, 0}, {18, 0}}));
    utassert(TextBoundariesAre("aaa aaaaaaaaaaaaaaaaaa", 72,
                               {{4, 0}, {11, 0}, {18, 0}}));
    utassert(TextBoundariesAre("     aaaaaaa", 72, {{7, 5}, {9, 5}, {11, 5}}));
    utassert(TextBoundariesAre("                            ", 72,
                               {{7, 0}, {14, 0}, {21, 0}}));
    utassert(TextBoundariesAre("          aaaaaaaaaaaaaa", 72,
                               {{7, 0}, {14, 3}, {18, 3}, {22, 3}}));

    // Several text fragments.
    utassert(BoundariesAre({LineFragment::Text(StrL("aa bbb ")),
                            LineFragment::Text(StrL("cccc ddddd eeee"))},
                           72, {{7, 0}, {12, 0}, {18, 0}}));
    // Text and elements mixed.
    utassert(BoundariesAre(
        {LineFragment::Text(StrL("aa ")), LineFragment::Element(20, 1),
         LineFragment::Text(StrL(" bbb ")), LineFragment::Element(30, 1),
         LineFragment::Text(StrL(" cccc"))},
        72, {{5, 0}, {9, 0}, {11, 0}}));
    // An element first, then text.
    utassert(BoundariesAre({LineFragment::Element(50, 1),
                            LineFragment::Text(StrL(" aaaa bbbb cccc dddd"))},
                           72, {{2, 0}, {7, 0}, {12, 0}, {17, 0}}));
    // An element wide enough to force a wrap on its own.
    utassert(BoundariesAre(
        {LineFragment::Text(StrL("short text ")), LineFragment::Element(100, 1),
         LineFragment::Text(StrL(" more text"))},
        72, {{6, 0}, {11, 0}, {12, 0}, {18, 0}}));
    // Non-breaking glue: 3, 2 and 3 bytes, so the boundary lands at 12.
    utassert(
        TextBoundariesAre("a\xE2\x80\xAF"
                          "b\xC2\xA0"
                          "c\xE2\x80\x91"
                          "d e",
                          72, {{12, 0}}));
}

namespace {

bool AllWordChars(const char* word) {
    Str s = Str(word);
    for (int i = 0; i < len(s);) {
        uint32_t c = 0;
        int n = Utf8At(s, i, &c);
        if (!LineWrapperIsWordChar(c)) {
            return false;
        }
        i += n > 0 ? n : 1;
    }
    return true;
}

} // namespace

// line_wrapper.rs test_is_word_char.
static void IsWordChar() {
    // Vietnamese (zed-industries/zed#23245), named so it is not one array
    // element glued out of two literals.
    const char* vietnamese =
        "ThậmchíđếnkhithuachạychúngcònnhẫntâmgiếtnốtsốđôngtùchínhtrịởYênBáivàCa"
        "oBằng";
    const char* words[] = {
        "Hello123", "non-English", "var_name", "123456", "3.1415", "10^2",
        "1~2", "100%", "@mention", "#hashtag", "$variable", "a=1",
        "Self::is_word_char", "on;", "more⋯", "won’t", "‘twas", "plz!", "see)",
        "quoted”", "well…", "github.com",
        // Latin-1 Supplement, Latin Extended-A and -B, Cyrillic.
        "ÀÁÂÃÄÅÆÇÈÉÊËÌÍÎÏ", "ĀāĂăĄąĆćĈĉĊċČčĎď", "ƀƁƂƃƄƅƆƇƈƉƊƋƌƍƎƏ",
        "АБВГДЕЖЗИЙКЛМНОП", vietnamese,
        // Bengali.
        "গিয়েছিলেন", "ছেলে", "হচ্ছিল",
        // Non-breaking glue (UAX #14; zed-industries/zed#59664): NNBSP,
        // NBSP and NBH.
        "\xE2\x80\xAF", "\xC2\xA0", "\xE2\x80\x91"};
    for (const char* w : words) {
        utassert(AllWordChars(w));
    }
    const char* notWords[] = {"foo bar",
                              "zed-industries/zed",
                              "zed-industries\\zed",
                              "a=1&b=2",
                              "foo?b=2",
                              "你好",
                              "안녕하세요",
                              "こんにちは",
                              "😀😁😂",
                              "()[]{}<>"};
    for (const char* w : notWords) {
        utassert(!AllWordChars(w));
    }
}

namespace {

// text_wrapper.rs's fake_wrap_line: an indented line breaks once at 5 with
// an indent of 2, any other every 8 bytes.
void FakeWrapLine(void*, Str line, int, Vec<WrapBoundary>* out) {
    if (len(line) > 0 && line.s[0] == ' ') {
        VecAppend(*out, WrapBoundary{5, 2});
        return;
    }
    for (int i = 8; i < len(line); i += 8) {
        VecAppend(*out, WrapBoundary{i, 0});
    }
}

bool RowsAre(const Vec<int>& rows, std::initializer_list<int> want) {
    if (len(rows) != (int)want.size()) {
        return false;
    }
    int i = 0;
    for (int w : want) {
        if (rows[i++] != w) {
            return false;
        }
    }
    return true;
}

} // namespace

// text_wrapper.rs test_wrapping_indent_same_keeps_indent_reserved and
// test_wrapping_indent_none_continuation_lines_wrapped_at_full_width. The
// rows are the starts of `wrapped_lines`: [0..5, 5..24] is {0, 5}.
static void WrappingIndentSameAndNone() {
    Str text = StrL("  abcdefghijklmnopqrstuv");
    Vec<int> rows;
    int indent = -1;
    TextWrapperWrapItem(text, true, WrappingIndent::Same, &FakeWrapLine,
                        nullptr, &rows, &indent);
    utassert(indent == 2);
    utassert(RowsAre(rows, {0, 5}));

    TextWrapperWrapItem(text, true, WrappingIndent::None, &FakeWrapLine,
                        nullptr, &rows, &indent);
    utassert(indent == 0);
    utassert(RowsAre(rows, {0, 5, 13, 21}));

    // No wrap width: one row, however long the line.
    TextWrapperWrapItem(text, false, WrappingIndent::Same, &FakeWrapLine,
                        nullptr, &rows, &indent);
    utassert(RowsAre(rows, {0}) && indent == 0);
    // An empty line is still one row.
    TextWrapperWrapItem(Str{}, true, WrappingIndent::Same, &FakeWrapLine,
                        nullptr, &rows, &indent);
    utassert(RowsAre(rows, {0}));
}

// The rows a whole re-wrap of `s`'s text gives, against the rows `s` holds.
static bool WrapMatchesFreshWrap(const InputState& s, float width) {
    InputState fresh;
    fresh.kind = InputKind::Editor;
    fresh.softWrap = true;
    fresh.mode.tabSize = s.mode.tabSize;
    fresh.wrappingIndent = s.wrappingIndent;
    InputSetValue(&fresh, InputValue(&s));
    InputUpdateWrapMap(&fresh, nullptr, width, s.wrap.fontSize,
                       s.wrap.fontWord);
    const InputWrapMap& a = s.wrap;
    const InputWrapMap& b = fresh.wrap;
    if (a.tree.LineCount() != b.tree.LineCount() || a.totalRows != b.totalRows)
        return false;
    for (int i = 0; i < a.tree.LineCount(); i++) {
        const InputWrapLine& x = *a.tree.Line(i);
        const InputWrapLine& y = *b.tree.Line(i);
        if (x.nRows != y.nRows || x.indent != y.indent ||
            a.tree.RowsAbove(i) != b.tree.RowsAbove(i))
            return false;
        for (int j = 0; j < x.nRows; j++) {
            if (x.starts[j] != y.starts[j]) return false;
        }
    }
    return true;
}

struct WrapEdit {
    int start;
    int end;
    const char* text;
};

// text_wrapper.rs `update`: an edit re-wraps the buffer rows it replaced and
// keeps every other row's wrap. Whatever the edit -- inside a line, across
// lines, adding or joining them, at either end, several before the rows are
// asked for -- the rows come out as a whole re-wrap of the new text would
// give them.
static void EditsRewrapTheLinesTheyTouched() {
    const float width = 120;
    InputState s;
    s.kind = InputKind::Editor;
    s.softWrap = true;
    InputSetValue(&s, StrL("fn main() {\n"
                           "    let one = alpha + beta + gamma + delta;\n"
                           "    short\n"
                           "\n"
                           "    let two = epsilon * zeta * eta * theta;\n"
                           "}\n"
                           "tail line with several words in it"));
    InputUpdateWrapMap(&s, nullptr, width, 14, 0);
    utassert(s.wrap.totalRows > s.wrap.tree.LineCount());
    // Each group is applied in full before the rows are brought up to date.
    const WrapEdit groups[][3] = {
        {{20, 20, "x"}, {-1, 0, nullptr}, {}},
        {{12, 12, "split\nhere and there and everywhere "}, {-1, 0, nullptr}},
        {{30, 70, ""}, {-1, 0, nullptr}},
        {{0, 0, "new first line, long enough to wrap twice over\n"},
         {-1, 0, nullptr}},
        {{5, 6, ""}, {40, 41, "\n\n"}, {2, 2, "abc def ghi jkl mno"}},
        {{60, 61, ""}, {-1, 0, nullptr}},
    };
    for (const auto& group : groups) {
        for (const WrapEdit& e : group) {
            if (!e.text) {
                break;
            }
            int n = len(InputValue(&s));
            Selection range = {e.start < n ? e.start : n,
                               e.end < n ? e.end : n};
            InputReplaceTextInRange(&s, nullptr, nullptr, &range, Str(e.text));
        }
        InputUpdateWrapMap(&s, nullptr, width, 14, 0);
        utassert(WrapMatchesFreshWrap(s, width));
    }
    // An edit at the very end, and one that empties the document.
    int n = len(InputValue(&s));
    Selection end = {n, n};
    InputReplaceTextInRange(&s, nullptr, nullptr, &end, StrL("\nmore"));
    InputUpdateWrapMap(&s, nullptr, width, 14, 0);
    utassert(WrapMatchesFreshWrap(s, width));
    Selection all = {0, len(InputValue(&s))};
    InputReplaceTextInRange(&s, nullptr, nullptr, &all, Str{});
    InputUpdateWrapMap(&s, nullptr, width, 14, 0);
    utassert(WrapMatchesFreshWrap(s, width));
    utassert(s.wrap.totalRows == 1);
}

namespace {

// One per grapheme: `s.graphemes(true).count()`.
float GraphemeCountWidth(void*, Str text) {
    float n = 0;
    for (int at = 0; at < len(text);) {
        uint32_t c = 0;
        int bytes = Utf8At(text, at, &c);
        at += bytes > 0 ? bytes : 1;
        if (TextIsGraphemeBoundary(text, at)) {
            n += 1;
        }
    }
    return n;
}

// ASCII is one wide and everything else two.
float AsciiOneElseTwoWidth(void*, Str text) {
    float w = 0;
    for (int at = 0; at < len(text);) {
        uint32_t c = 0;
        int bytes = Utf8At(text, at, &c);
        at += bytes > 0 ? bytes : 1;
        w += c < 0x80 ? 1.f : 2.f;
    }
    return w;
}

bool MeasuredIxsAre(const char* text, float width, WrappingIndent indent,
                    std::initializer_list<int> want) {
    Vec<WrapBoundary> got;
    MeasuredWrapBoundaries(Str(text), width, indent, &GraphemeCountWidth,
                           nullptr, &got);
    if (len(got) != (int)want.size()) {
        return false;
    }
    int i = 0;
    for (int ix : want) {
        if (got[i++].ix != ix) {
            return false;
        }
    }
    return true;
}

void MeasuredCjkLatinWrapLine(void*, Str line, int, Vec<WrapBoundary>* out) {
    MeasuredWrapBoundaries(line, 6, WrappingIndent::None, &AsciiOneElseTwoWidth,
                           nullptr, out);
}

} // namespace

// measured_wrap_keeps_cjk_latin_boundary_stable_during_edits: "abcd" and
// U+7684, then Latin letters typed and deleted after it. Rust drives the
// TextWrapper's incremental update; the row builder here is the same item
// builder the wrap map calls for each line it re-wraps.
static void MeasuredWrapKeepsCjkLatinBoundaryStableDuringEdits() {
    const char* values[] = {"abcd\xE7\x9A\x84", "abcd\xE7\x9A\x84s",
                            "abcd\xE7\x9A\x84ss", "abcd\xE7\x9A\x84s",
                            "abcd\xE7\x9A\x84"};
    for (const char* value : values) {
        Str text = Str(value);
        Vec<int> rows;
        int indent = 0;
        TextWrapperWrapItem(text, true, WrappingIndent::None,
                            &MeasuredCjkLatinWrapLine, nullptr, &rows, &indent);
        bool latin = text.s[len(text) - 1] == 's';
        if (latin) {
            // The row with the already-fitting Chinese character keeps it.
            utassert(RowsAre(rows, {0, 7}));
        } else {
            utassert(RowsAre(rows, {0}));
        }
    }
}

// measured_wrap_preserves_words_graphemes_and_indentation
static void MeasuredWrapPreservesWordsGraphemesAndIndentation() {
    utassert(MeasuredIxsAre("hello world", 8, WrappingIndent::None, {6}));
    // Hebrew letters must not break after a hyphen (LB21a).
    utassert(MeasuredIxsAre("\xD7\x90-bc def", 4, WrappingIndent::None, {5}));
    // Numeric prefixes/postfixes stay with the number (LB25).
    utassert(MeasuredIxsAre("a $12% b", 5, WrappingIndent::None, {2, 7}));
    // "a", the woman-technologist ZWJ sequence, "b".
    const char* emoji =
        "a\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x92\xBB"
        "b";
    utassert(MeasuredIxsAre(emoji, 2, WrappingIndent::None, {12}));
    utassert(MeasuredIxsAre("a\U0001f1fa\U0001f1f8\U0001f1e8\U0001f1e6b", 1,
                            WrappingIndent::None, {1, 9, 17}));
    utassert(MeasuredIxsAre("a\u0915\u094d\u0937\u0915\u0903b", 1,
                            WrappingIndent::None, {1, 10, 16}));
    // ZWJ joins to the character before it, but does not join these letters.
    utassert(MeasuredIxsAre("a\u200db", 1, WrappingIndent::None, {4}));
    utassert(MeasuredIxsAre("  abcdefgh", 5, WrappingIndent::Same, {5, 8}));
    utassert(MeasuredIxsAre("  abcdefgh", 5, WrappingIndent::None, {2, 7}));
    utassert(MeasuredIxsAre("", 0, WrappingIndent::None, {}));
    utassert(MeasuredIxsAre("abc", 0, WrappingIndent::None, {1, 2}));
    // Closing punctuation stays with the preceding Chinese character:
    // U+4F60 U+597D U+FF0C U+4E16 U+754C.
    utassert(MeasuredIxsAre(
        "\xE4\xBD\xA0\xE5\xA5\xBD\xEF\xBC\x8C\xE4\xB8\x96\xE7\x95\x8C", 2,
        WrappingIndent::None, {3, 9}));
}

static void WrapTreeKeepsSuffixStorageAndSummaries() {
    InputWrapTree tree;
    int starts[] = {0, 4, 9};
    for (int i = 0; i < 10000; i++) tree.Insert(i, starts, 1 + i % 3, 0);
    const int* suffix = tree.Line(9999)->starts;
    int originalRows = tree.RowCount();
    utassert(tree.Height() < 20);
    tree.Remove(0, 1);
    tree.Insert(0, starts, 3, 0);
    utassert(tree.Line(9999)->starts == suffix);
    utassert(tree.RowCount() == originalRows + 2);
    int rows = 0;
    for (int i = 0; i < tree.LineCount(); i++) {
        utassert(tree.RowsAbove(i) == rows);
        for (int j = 0; j < tree.Line(i)->nRows; j++)
            utassert(tree.LineAtRow(rows + j) == i);
        rows += tree.Line(i)->nRows;
    }
    tree.Remove(123, 7000);
    utassert(tree.LineCount() == 3000);
    utassert(tree.Height() < 17);
    utassert(tree.Line(2999)->starts == suffix);
    rows = 0;
    for (int i = 0; i < tree.LineCount(); i++) {
        utassert(tree.RowsAbove(i) == rows);
        rows += tree.Line(i)->nRows;
    }
    utassert(tree.RowCount() == rows);
    tree.Clear();
    utassert(tree.LineCount() == 0 && tree.RowCount() == 0);
}

static float ByteWidth(void*, Str text) {
    return (float)len(text);
}

struct ProbeMeasure {
    int bytes = 0;
    int longest = 0;
};

static float ProbeByteWidth(void* user, Str text) {
    ProbeMeasure* probe = (ProbeMeasure*)user;
    probe->bytes += len(text);
    if (len(text) > probe->longest) {
        probe->longest = len(text);
    }
    return (float)len(text);
}

static bool SameBreaks(Str text, float width, WrappingIndent indent,
                       WrapMeasureFn measure, void* user) {
    Vec<WrapBoundary> measured;
    Vec<WrapBoundary> original;
    MeasuredWrap(text, width, indent, measure, user, &measured, nullptr);
    MeasuredWrapBoundaries(text, width, indent, measure, user, &original);
    if (len(measured) != len(original)) {
        return false;
    }
    for (int i = 0; i < len(measured); i++) {
        if (!(measured[i] == original[i])) {
            return false;
        }
    }
    return true;
}

// wrap_width/tests.rs oversized_words_keep_measurement_work_local.
static void OversizedWordsKeepMeasurementWorkLocal() {
    const int lengths[] = {8192, 16384};
    const char* prefixes[] = {"", "short ", "    "};
    const float widths[] = {80.f, 256.f, 512.f};
    const WrappingIndent indents[] = {WrappingIndent::None,
                                      WrappingIndent::Same};
    for (int length : lengths) {
        for (const char* prefix : prefixes) {
            int prefixLen = (int)strlen(prefix);
            char* text = (char*)Alloc(nullptr, prefixLen + length + 1);
            memcpy(text, prefix, (size_t)prefixLen);
            memset(text + prefixLen, 'x', (size_t)length);
            text[prefixLen + length] = 0;
            Str line = Str(text, prefixLen + length);
            for (WrappingIndent indent : indents) {
                for (float width : widths) {
                    ProbeMeasure probe;
                    utassert(SameBreaks(line, width, indent, &ProbeByteWidth,
                                        &probe));
                    utassert(probe.longest <= (int)(4.f * width));
                    utassert(probe.bytes <= 32 * len(line));
                }
            }
            Free(nullptr, text);
        }
    }
    utassert(SameBreaks(StrL("hello world"), 8, WrappingIndent::None,
                        &ByteWidth, nullptr));
}

// One grapheme's fractional width, minus the "fi" ligature rust subtracts.
static float FractionalWidth(void*, Str text) {
    float width = 0;
    int at = 0;
    while (at < len(text)) {
        int start = at;
        do {
            uint32_t c = 0;
            int n = Utf8At(text, at, &c);
            at += n > 0 ? n : 1;
        } while (at < len(text) && !TextIsGraphemeBoundary(text, at));
        Str grapheme = Str(text.s + start, at - start);
        bool ascii = true;
        for (int i = 0; i < len(grapheme); i++) {
            if ((unsigned char)grapheme.s[i] >= 0x80) {
                ascii = false;
            }
        }
        if (len(grapheme) == 1 && grapheme.s[0] == '\t') {
            width += 28.25f;
        } else if (ascii) {
            width += 7.125f;
        } else {
            width += 15.75f;
        }
    }
    int fi = 0;
    for (int i = 0; i + 1 < len(text); i++) {
        if (text.s[i] == 'f' && text.s[i + 1] == 'i') {
            fi++;
        }
    }
    return width - (float)fi * 0.875f;
}

// cached_resize_matches_cold_unicode_wrapping_at_fractional_thresholds,
// one logical line at a time: the new probe and the character-first oracle.
static void CachedResizeMatchesColdUnicodeWrapping() {
    const char* text =
        "    alphabet \xE4\xB8\xAD\xE6\x96\x87\xF0\x9F\x98\x80 e\xCC\x81 "
        "family \xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x92\xBB finish\n"
        "\tfi ffi office\n"
        "\xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7 "
        "\xD8\xA8\xD8\xA7\xD9\x84\xD8\xB9\xD8\xA7\xD9\x84\xD9\x85\n"
        "\r\n"
        "end";
    const WrappingIndent indents[] = {WrappingIndent::None,
                                      WrappingIndent::Same};
    for (WrappingIndent indent : indents) {
        int lineStart = 0;
        for (int i = 0; i <= (int)strlen(text); i++) {
            if (i < (int)strlen(text) && text[i] != '\n') {
                continue;
            }
            int lineEnd = i;
            if (lineEnd > lineStart && text[lineEnd - 1] == '\r') {
                lineEnd--;
            }
            Str line = Str(text + lineStart, lineEnd - lineStart);
            for (int value = 1; value < 240; value++) {
                float base = (float)value / 8.f;
                float widths[] = {base, nextafterf(base, HUGE_VALF),
                                  nextafterf(base, -HUGE_VALF)};
                for (float width : widths) {
                    utassert(SameBreaks(line, width, indent, &FractionalWidth,
                                        nullptr));
                }
            }
            lineStart = i + 1;
        }
    }
}

// set_wrap_width reuses rows while every line still fits, and a width that
// leaves that range matches a cold wrap of the same text.
static void WidthDragReusesMeasuredLines() {
    InputState warm;
    warm.kind = InputKind::Editor;
    warm.softWrap = true;
    InputSetValue(&warm,
                  StrL("short\n"
                       "    a longer line containing words and more words\n"
                       "last\n"));
    InputUpdateWrapMap(&warm, nullptr, 1000, 14, 0);
    uint64_t shaped = warm.wrap.wrappedLines;
    for (int width = 999; width >= 800; width--) {
        InputUpdateWrapMap(&warm, nullptr, (float)width, 14, 0);
    }
    utassert(warm.wrap.wrappedLines == shaped);
    utassert(WrapMatchesFreshWrap(warm, 800));
    InputUpdateWrapMap(&warm, nullptr, 40, 14, 0);
    utassert(warm.wrap.wrappedLines > shaped);
    utassert(WrapMatchesFreshWrap(warm, 40));
    warm.mode.tabSize = 8;
    uint64_t beforeTab = warm.wrap.wrappedLines;
    InputUpdateWrapMap(&warm, nullptr, 40, 14, 0);
    utassert(warm.wrap.wrappedLines > beforeTab);
    utassert(WrapMatchesFreshWrap(warm, 40));
    // A font or indent change drops the measured rows, same as set_font and
    // set_wrapping_indent.
    uint64_t beforeFont = warm.wrap.wrappedLines;
    InputUpdateWrapMap(&warm, nullptr, 40, 22, 0);
    utassert(warm.wrap.wrappedLines > beforeFont);
    utassert(WrapMatchesFreshWrap(warm, 40));
    warm.wrappingIndent = 0;
    uint64_t beforeIndent = warm.wrap.wrappedLines;
    InputUpdateWrapMap(&warm, nullptr, 40, 22, 0);
    utassert(warm.wrap.wrappedLines > beforeIndent);
    utassert(WrapMatchesFreshWrap(warm, 40));
}

// Lines of many lengths, with wide characters, ligatures and indentation, and
// empty lines.
static void SetMixedText(InputState* s) {
    s->kind = InputKind::Editor;
    s->softWrap = true;
    const char* lines[] = {
        "    a much longer line that wraps at narrower widths 中文 and office "
        "files",
        "short",
        "",
        "an even longer line, one that keeps going well past the narrowest "
        "widths used here, with a few more words to wrap 😀 and some final "
        "words at its end",
        "\tindented with a tab and long enough to wrap at a narrow width",
    };
    StrBuilder text;
    for (int row = 0; row < 200; row++) {
        if (row > 0) text.AppendChar('\n');
        text.Append(Str(lines[row % 5]));
    }
    Str value = text.TakeStr();
    InputSetValue(s, value);
    StrFree(value);
}

// Wrap the waiting lines one call at a time with no time left, so each call
// wraps one line, starting again from the top once the end is reached. Returns
// the number of calls.
static int WrapALinePerCall(InputState* s) {
    int calls = 0;
    int line = 0;
    int end = s->wrap.tree.LineCount();
    while (InputHasStaleWrapLines(s) && calls <= 2 * end + 2) {
        calls++;
        line = InputWrapStaleLines(s, nullptr, {line, end}, TimeNow());
        if (line >= end) line = 0;
    }
    // Every call must wrap a line.
    utassert(calls <= 2 * end + 2);
    return calls;
}

static bool WrapLineIs(const InputState& a, const InputState& b, int line) {
    const InputWrapLine& x = *a.wrap.tree.Line(line);
    const InputWrapLine& y = *b.wrap.tree.Line(line);
    return x.nRows == y.nRows &&
           memcmp(x.starts, y.starts, sizeof(int) * (size_t)x.nRows) == 0;
}

// wrap_width/tests.rs lines_wrapped_a_few_at_a_time_end_as_a_full_wrap.
static void LinesWrappedAFewAtATimeEndAsAFullWrap() {
    InputState s;
    SetMixedText(&s);
    InputUpdateWrapMap(&s, nullptr, 400, 14, 0);
    for (float width : {120.f, 300.f, 90.5f}) {
        InputBeginWrapWidth(&s, nullptr, width, 14, 0);
        utassert(InputHasStaleWrapLines(&s));
        utassert(WrapALinePerCall(&s) > 1);
        utassert(WrapMatchesFreshWrap(s, width));
    }
}

// wrap_width/tests.rs the_rows_asked_for_are_wrapped_first.
static void TheRowsAskedForAreWrappedFirst() {
    InputState s, before, full;
    SetMixedText(&s);
    SetMixedText(&before);
    SetMixedText(&full);
    InputUpdateWrapMap(&s, nullptr, 400, 14, 0);
    InputUpdateWrapMap(&before, nullptr, 400, 14, 0);
    InputUpdateWrapMap(&full, nullptr, 120, 14, 0);
    InputBeginWrapWidth(&s, nullptr, 120, 14, 0);
    // No line is wrapped until asked for.
    for (int line = 0; line < 200; line++) {
        utassert(WrapLineIs(s, before, line));
    }
    Selection visible = {40, 60};
    utassert(InputWrapStaleLines(&s, nullptr, visible) == visible.end);
    // The other lines still wait.
    utassert(InputHasStaleWrapLines(&s));
    for (int line = 0; line < 200; line++) {
        bool wrapped = line >= visible.start && line < visible.end;
        utassert(WrapLineIs(s, wrapped ? full : before, line));
    }
}

// wrap_width/tests.rs a_new_width_or_an_edit_midway_still_ends_as_a_full_wrap.
static void ANewWidthOrAnEditMidwayStillEndsAsAFullWrap() {
    InputState s;
    SetMixedText(&s);
    InputUpdateWrapMap(&s, nullptr, 400, 14, 0);
    InputBeginWrapWidth(&s, nullptr, 120, 14, 0);
    InputWrapStaleLines(&s, nullptr, {0, 30});
    InputBeginWrapWidth(&s, nullptr, 150, 14, 0);
    InputWrapStaleLines(&s, nullptr, {100, 130});

    // An edit that joins two lines and adds one, among lines still waiting.
    Selection range = {InputLineStartOffset(&s, 70) + 3,
                       InputLineStartOffset(&s, 72)};
    InputReplaceTextInRange(
        &s, nullptr, nullptr, &range,
        StrL("joined 中文 text\nand a new line long enough to wrap"));
    InputBeginWrapWidth(&s, nullptr, 150, 14, 0);
    utassert(InputHasStaleWrapLines(&s));
    WrapALinePerCall(&s);
    utassert(WrapMatchesFreshWrap(s, 150));
}

// wrap_width/tests.rs a_new_font_midway_still_ends_as_a_full_wrap.
static void ANewFontMidwayStillEndsAsAFullWrap() {
    InputState s, before;
    SetMixedText(&s);
    SetMixedText(&before);
    InputUpdateWrapMap(&s, nullptr, 300, 14, 0);
    InputUpdateWrapMap(&before, nullptr, 300, 14, 0);

    // The width still fits the breaks measured in the old font, but they
    // don't count.
    InputBeginWrapWidth(&s, nullptr, 300, 18, 0);
    for (int line = 0; line < 200; line++) {
        utassert(WrapLineIs(s, before, line));
    }
    InputWrapStaleLines(&s, nullptr, {0, 30});
    InputBeginWrapWidth(&s, nullptr, 310, 18, 0);
    InputWrapStaleLines(&s, nullptr, {20, 60});
    InputBeginWrapWidth(&s, nullptr, 310, 22, 0);
    InputWrapStaleLines(&s, nullptr, {100, 130});
    InputBeginWrapWidth(&s, nullptr, 305, 22, 0);

    Selection range = {InputLineStartOffset(&s, 70) + 3,
                       InputLineStartOffset(&s, 70) + 3};
    InputReplaceTextInRange(
        &s, nullptr, nullptr, &range,
        StrL("inserted 中文 text\nand a new line long enough to wrap"));
    InputBeginWrapWidth(&s, nullptr, 305, 22, 0);
    utassert(InputHasStaleWrapLines(&s));
    WrapALinePerCall(&s);
    utassert(WrapMatchesFreshWrap(s, 305));
}

// wrap_width/tests.rs turning_wrapping_on_leaves_every_line_to_wrap.
static void TurningWrappingOnLeavesEveryLineToWrap() {
    InputState s, wrapped;
    SetMixedText(&s);
    SetMixedText(&wrapped);
    InputBeginWrapWidth(&s, nullptr, 0, 14, 0);
    InputBeginWrapWidth(&s, nullptr, 120, 14, 0);
    utassert(InputHasStaleWrapLines(&s));

    // Until wrapped, a line's rows are estimated from its length, cut at
    // characters.
    Str text = InputValue(&s);
    int lines = s.wrap.tree.LineCount();
    for (int line = 0; line < lines; line++) {
        const InputWrapLine& rows = *s.wrap.tree.Line(line);
        int start = InputLineStartOffset(&s, line);
        int length = len(InputSliceLine(&s, line));
        utassert(rows.starts[0] == 0);
        for (int k = 1; k < rows.nRows; k++) {
            utassert(rows.starts[k] > rows.starts[k - 1]);
            utassert(rows.starts[k] < length);
            utassert(RopeClipOffset(text, start + rows.starts[k], Bias::Left) ==
                     start + rows.starts[k]);
        }
    }
    int estimated = s.wrap.totalRows;
    InputUpdateWrapMap(&wrapped, nullptr, 120, 14, 0);
    int rows = wrapped.wrap.totalRows;
    utassert(estimated > lines && estimated * 2 >= rows &&
             estimated <= rows * 2);

    WrapALinePerCall(&s);
    utassert(WrapMatchesFreshWrap(s, 120));
}

// wrap_width/tests.rs positions_in_lines_not_wrapped_yet_are_characters.
static void PositionsInLinesNotWrappedYetAreCharacters() {
    InputState s;
    SetMixedText(&s);
    InputBeginWrapWidth(&s, nullptr, 0, 14, 0);
    InputBeginWrapWidth(&s, nullptr, 120, 14, 0);
    // Only the first lines are wrapped, as a first frame does.
    InputWrapStaleLines(&s, nullptr, {0, 5});
    utassert(InputHasStaleWrapLines(&s));

    Str text = InputValue(&s);
    InputDisplayMapRef map = InputDisplayMap(&s);
    // Every row starts and ends on a character, which maps back to that row.
    for (int row = 0; row < InputDisplayRowCount(map); row++) {
        for (int column : {0, INT_MAX / 2}) {
            int offset = InputDisplayRowColumnToOffset(map, row, column);
            utassert(RopeClipOffset(text, offset, Bias::Left) == offset);
            int back = InputOffsetToDisplayRow(map, offset);
            // A row's end is also the next row's start.
            utassert(back == row || back == row + 1);
        }
    }
    // Every character offset, as a search match would give, maps to a row of
    // its line.
    for (int offset = 0; offset <= len(text); offset++) {
        if (RopeClipOffset(text, offset, Bias::Left) != offset) continue;
        int line = InputOffsetToPoint(&s, offset).row;
        Selection rows;
        utassert(InputBufferLineDisplayRows(map, line, &rows));
        int row = InputOffsetToDisplayRow(map, offset);
        utassert(row >= rows.start && row < rows.end);
    }
}

// wrap_width/tests.rs lines_with_inline_elements_stop_waiting_once_wrapped:
// lines with inline elements never count as keeping their breaks, but once
// wrapped at the current width they no longer wait.
static void LinesWithInlineElementsStopWaitingOnceWrapped() {
    auto setUp = [](InputState* s) {
        SetMixedText(s);
        s->kind = InputKind::Textarea;
        int start = InputLineStartOffset(s, 3) + 3;
        utassert(InputReplaceRangeWithToken(
                     s, nullptr, nullptr, start, start + 4,
                     InlineToken::New(StrL("chip"), StrL("even"))) ==
                 InlineTokenError::Ok);
        VecAppend(s->wrap.tokenWidths, 60.f);
    };
    InputState s;
    setUp(&s);
    InputUpdateWrapMap(&s, nullptr, 400, 14, 0);
    utassert(!s.wrap.tree.Line(3)->validWidths.Contains(400));
    for (float width : {120.f, 121.f}) {
        InputBeginWrapWidth(&s, nullptr, width, 14, 0);
        WrapALinePerCall(&s);
        utassert(!InputHasStaleWrapLines(&s));
        InputState full;
        setUp(&full);
        InputUpdateWrapMap(&full, nullptr, width, 14, 0);
        for (int line = 0; line < 200; line++) {
            utassert(WrapLineIs(s, full, line));
        }
    }
}

// A headless large document uses the available advances, respects tab stops,
// and produces the same breaks when resized or wrapped from scratch.
static void LargeDocumentWrapKeepsRowsInsideTheViewport() {
    Str repeated =
        StrL("some words that wrap and aVeryLongWordThatDoesNotFitOnARow\n");
    Vec<char> text;
    while (len(text) < 200 * 1024) {
        for (int i = 0; i < len(repeated); i++) {
            VecAppend(text, repeated.s[i]);
        }
    }
    for (char c : {'\t', '\t', '\t', '\t', 'x'}) {
        VecAppend(text, c);
    }
    InputState s;
    s.kind = InputKind::Editor;
    s.softWrap = true;
    s.mode.tabSize = 4;
    InputSetValue(&s, Str(text.els, len(text)));
    float fontSize = 14;
    float charWidth = fontSize * 0.6f;
    float width = charWidth * 12;
    InputUpdateWrapMap(&s, nullptr, width, fontSize, 0);
    const Vec<int>& lineStarts = InputLineStarts(&s);
    utassert(s.wrap.totalRows > len(lineStarts));
    for (int line = 0; line + 1 < len(lineStarts); line++) {
        const InputWrapLine& rows = *s.wrap.tree.Line(line);
        int lineLen = lineStarts[line + 1] - 1 - lineStarts[line];
        for (int r = 0; r < rows.nRows; r++) {
            int end = r + 1 < rows.nRows ? rows.starts[r + 1] : lineLen;
            utassert(end > rows.starts[r]);
            utassert(end - rows.starts[r] <= 12);
        }
    }
    const InputWrapLine& tabs = *s.wrap.tree.Line(len(lineStarts) - 1);
    utassert(tabs.nRows > 1);
    InputUpdateWrapMap(&s, nullptr, width * 2, fontSize, 0);
    utassert(WrapMatchesFreshWrap(s, width * 2));
}

// What a shaper would break a row at becomes space of the same byte length.
static void RowsKeepTheirLengthWithoutLineBreaks() {
    Arena* a = ArenaNew();
    Str same = StrL("plain \xc2\xa0 \xe2\x80\x82 text");
    utassert(TextNoLineBreaks(a, same).s == same.s);
    Str out = TextNoLineBreaks(a, StrL("a\x0b"
                                       "b\x0c"
                                       "c\r"
                                       "d\xc2\x85"
                                       "e\xe2\x80\xa8"
                                       "f\xe2\x80\xa9"
                                       "g"));
    utassert(StrEq(out, StrL("a b c d\xc2\xa0"
                             "e\xe2\x80\x82"
                             "f\xe2\x80\x82"
                             "g")));
    ArenaDelete(a);
}

// Every distinct character past what a small table holds keeps its width: a
// document with thousands of them doesn't shape each one again.
static void CharacterWidthsGrowPastTheFirstTable() {
    InputState s;
    s.kind = InputKind::Editor;
    s.softWrap = true;
    Vec<char> text;
    while (len(text) < 200 * 1024) {
        VecAppend(text, 'x');
    }
    for (uint32_t c = 0x4e00; c < 0x4e00 + 4000; c++) {
        VecAppend(text, (char)(0xe0 | (c >> 12)));
        VecAppend(text, (char)(0x80 | ((c >> 6) & 0x3f)));
        VecAppend(text, (char)(0x80 | (c & 0x3f)));
    }
    InputSetValue(&s, Str(text.els, len(text)));
    InputUpdateWrapMap(&s, nullptr, 500, 14, 0);
    utassert(s.wrap.totalRows > 1);
}

// tab_stops.rs: fractional positions can land just short of an exact stop.
static void StopsKeepTheirWidthAtFractionalGlyphPositions() {
    char line[202];
    memset(line, 'a', sizeof(line));
    float xs[202];
    for (float advance : {6.6f, 7.2f, 7.8f, 8.4f}) {
        for (int columns : {2, 6, 12, 22, 44, 88, 199, 200}) {
            line[columns] = '\t';
            int count = 0;
            float width = 0;
            utassert(TabExpandGlyphXs(Str(line, columns + 2), 2 * advance,
                                      advance, 0, xs, 202, &count, &width));
            utassert(count == columns + 2);
            int nextColumn = (columns / 2 + 1) * 2;
            utassert(fabsf(xs[columns + 1] - advance * nextColumn) < 0.05f);
            line[columns] = 'a';
        }
    }
}

struct ShapedWrapReference {
    PaintCtx paint;
    float tabStop = 0;

    static float Advance(void* user, Str text) {
        auto* self = (ShapedWrapReference*)user;
        float x = 0, y = 0, h = 0;
        TextPointAt(&self->paint, text, 14, 0, false, len(text), &x, &y, &h,
                    kFontMono);
        return x;
    }

    static float Width(void* user, Str text) {
        auto* self = (ShapedWrapReference*)user;
        return TabExpandedWidth(text, self->tabStop, &Advance, self);
    }
};

// wrap_width/tests.rs: the fast paths keep the same breaks as shaping every
// probe. Include contextual text so a fallback line is checked as well.
static void FastWrapMatchesShapingAcrossTabAndUnicodeLines() {
    App* app = TestAppNew();
    ShapedWrapReference reference;
    reference.paint.app = app;
    reference.paint.pa = app->paint;
    reference.tabStop = 4 * ShapedWrapReference::Advance(&reference, StrL(" "));
    if (reference.tabStop <= 0) {
        TestAppFree(app);
        return;
    }
    Str lines[] = {StrL("    multi word line with a long_identifier"),
                   StrL("\tfirst word\tsecond word three"),
                   StrL("\t\xe4\xb8\xad\xe6\x96\x87\tword after"),
                   StrL("\xc3\xa9\xc3\xaf\tlatin with accents"),
                   StrL("Press ⌘⇧P → pick ▶ Run; − and ● work too"),
                   StrL("a\xcc\x81 and \xf0\x9f\x98\x80 after a space")};
    for (Str text : lines) {
        InputState state;
        state.kind = InputKind::Editor;
        state.softWrap = true;
        state.mode.tabSize = 4;
        InputSetValue(&state, text);
        for (float width : {67.3f, 124.7f, 254.2f}) {
            InputUpdateWrapMap(&state, &reference.paint, width, 14, kFontMono);
            Vec<WrapBoundary> expected;
            WidthRange valid;
            MeasuredWrap(text, width, WrappingIndent::Same,
                         &ShapedWrapReference::Width, &reference, &expected,
                         &valid);
            const InputWrapLine* line = state.wrap.tree.Line(0);
            utassert(line && line->nRows == len(expected) + 1);
            if (!line || line->nRows != len(expected) + 1) continue;
            for (int r = 0; r < len(expected); r++)
                utassert(line->starts[r + 1] == expected[r].ix);
        }
    }
    TestAppFree(app);
}

struct ProspectiveWrapView {
    InputState input;

    static El* Render(ProspectiveWrapView* self, Ctx* cx) {
        InputEditorStyle style;
        style.fontSize = 14;
        return gpui::Editor::New(cx, &self->input, style)->SizeFull();
    }
};

// wrap_width/tests.rs
// text_replaced_before_the_first_layout_drops_rows_wrapped_for_the_old_text.
static void TextReplacedBeforeTheFirstLayoutDropsOldWrappedRows() {
    constexpr float kWidth = 240;
    App* app = TestAppNew();
    for (bool useDefaultValue : {true, false}) {
        auto view = EntityNew<ProspectiveWrapView>(app);
        InputState& input = view.Get(app)->input;
        input.kind = InputKind::Editor;
        input.mode.lineNumber = false;
        InputDefaultValue(&input, StrL("one\ntwo\nthree\nfour\nfive\nsix\n"));
        InputPrewrap(&input, nullptr, 14, 0, kWidth);
        float prospectiveWidth = input.wrap.width;
        InputDisplayMapRef map = InputDisplayMap(&input);
        utassert(InputWrapRowCount(map) == 7);
        uint64_t before = InputDisplayMapVersion(map);

        if (useDefaultValue) {
            InputDefaultValue(&input, StrL("a\n\nb"));
        } else {
            InputSetValue(&input, StrL("a\n\nb"));
        }
        utassert(InputWrapRowCount(map) == 0);
        utassert(input.wrap.tree.LineCount() == 0);
        utassert(InputDisplayMapVersion(map) != before);

        Window* win = TestWindowOpen(app, view, kWidth, 240, 1);
        // The first real layout uses the same width as the prewrap.
        utassertnear(input.wrap.width, prospectiveWidth);
        utassert(input.wrap.tree.LineCount() == 3);
        utassert(InputWrapRowCount(map) == 3);
        InputPaintedVisualRow rows[4] = {};
        int count = InputLastVisualRows(&input, win, rows, dimofi(rows));
        utassert(count == 3);
        if (count == 3) {
            utassert(rows[0].start == 0 && rows[0].len == 1);
            utassert(rows[1].start == 2 && rows[1].len == 0);
            utassert(rows[2].start == 3 && rows[2].len == 1);
        }
    }
    TestAppFree(app);
}

// Without wrapping no line item is kept, and what the map answers matches a
// line by line reading of the text.
static bool UnwrappedRowsMatch(InputState* s) {
    InputUpdateWrapMap(s, nullptr, 0, 14, 0);
    if (s->wrap.tree.root) return false;
    Str text = InputValue(s);
    InputDisplayMapRef map = InputDisplayMap(s);
    int lines = 0;
    int longest = -1;
    int longestRow = 0;
    for (int start = 0; start <= len(text); lines++) {
        int end = start;
        while (end < len(text) && text.s[end] != '\n') end++;
        if (end - start > longest) {
            longest = end - start;
            longestRow = lines;
        }
        const int* starts = nullptr;
        float indent = 1;
        Selection rows = {};
        if (InputWrapRows(s, lines, &starts, &indent) != 1 || starts[0] != 0 ||
            indent != 0 || !InputBufferLineDisplayRows(map, lines, &rows) ||
            rows.start != lines || rows.end != lines + 1 ||
            InputDisplayRowBufferLine(map, lines) != lines ||
            InputOffsetToDisplayRow(map, end) != lines) {
            return false;
        }
        BufferPoint point = InputDisplayToBufferPoint(map, {lines, 0});
        if (point.line != lines || point.col != 0) return false;
        start = end + 1;
    }
    return InputWrapRowCount(map) == lines &&
           InputDisplayRowCount(map) == lines &&
           InputLongestRow(s) == longestRow;
}

// text_wrapper.rs unwrapped_rows_follow_edits_without_line_items.
static void UnwrappedRowsFollowEditsWithoutLineItems() {
    InputState s;
    s.kind = InputKind::Editor;
    s.softWrap = false;
    InputSetValue(&s, StrL("a\nbb\nthe longest\nccc\n"));
    utassert(UnwrappedRowsMatch(&s));

    // A range in the current text, and its replacement.
    const WrapEdit edits[] = {
        // Rows before the longest shift it down.
        {0, 0, "new first\nline\n"},
        // A row before it changes.
        {0, 1, ""},
        // More rows before it.
        {16, 16, "x\ny\nz\n"},
        // A later row becomes the longest.
        {30, 30, "this one is longer still"},
        // Delete across rows, touching the longest.
        {2, 20, ""},
        // A tie keeps the first row.
        {0, 0, "tie!"},
    };
    for (const WrapEdit& edit : edits) {
        int n = len(InputValue(&s));
        Selection range = {std::min(edit.start, n), std::min(edit.end, n)};
        InputReplaceTextInRange(&s, nullptr, nullptr, &range, Str(edit.text));
        utassert(UnwrappedRowsMatch(&s));
    }

    // Turning soft wrap on makes the items from the text, and turning it off
    // drops them again.
    InputSetValue(&s, StrL("one two three four five six\n\nseven"));
    utassert(UnwrappedRowsMatch(&s));
    s.softWrap = true;
    InputUpdateWrapMap(&s, nullptr, 60, 14, 0);
    utassert(s.wrap.tree.LineCount() == 3);
    utassert(s.wrap.totalRows > 3);
    utassert(WrapMatchesFreshWrap(s, 60));
    s.softWrap = false;
    utassert(UnwrappedRowsMatch(&s));

    Selection all = {0, len(InputValue(&s))};
    InputReplaceTextInRange(&s, nullptr, nullptr, &all, Str{});
    utassert(UnwrappedRowsMatch(&s));
}

// text_wrapper.rs unwrapped_blocks_match_a_full_scan: many lines, through
// edits that shrink, grow, split and join them, the longest one included.
static void UnwrappedRowsMatchAcrossManyEdits() {
    InputState s;
    s.kind = InputKind::Editor;
    s.softWrap = false;
    StrBuilder text;
    for (int i = 0; i < 1500; i++) {
        if (i > 0) text.AppendChar('\n');
        for (int j = (i * 7919) % 97; j > 0; j--) text.AppendChar('x');
    }
    InputSetValue(&s, Str(text.els, len(text)));

    uint64_t seed = 7;
    auto next = [&seed](int bound) {
        seed = seed * 6364136223846793005ull + 1442695040888963407ull;
        return (int)((seed >> 33) % (uint64_t)std::max(bound, 1));
    };
    bool same = true;
    for (int step = 0; step < 80; step++) {
        StrBuilder insert;
        Selection range = {};
        if (step % 4 == 0) {
            // Shrink the longest line, so another one has to be found.
            int row = InputLongestRow(&s);
            range.end = RopeLineEndOffset(InputValue(&s), row);
            range
                .start = std::max(InputLineStartOffset(&s, row), range.end - 5);
        } else if (step % 4 == 1) {
            // Grow a line.
            range.start = range.end =
                RopeLineEndOffset(InputValue(&s), next(InputLinesLen(&s)));
            for (int n = next(150); n > 0; n--) insert.AppendChar('y');
        } else if (step % 4 == 2) {
            // Split lines, sometimes many at once.
            range.start = range.end =
                InputLineStartOffset(&s, next(InputLinesLen(&s)));
            for (int n = 1 + next(300) * (step % 3); n > 0; n--) {
                insert.Append(StrL("a\n"));
            }
        } else {
            // Join lines across a range.
            range.start = InputLineStartOffset(&s, next(InputLinesLen(&s)));
            range.end = std::min(range.start + next(2000), len(InputValue(&s)));
        }
        InputReplaceTextInRange(&s, nullptr, nullptr, &range,
                                Str(insert.els, len(insert)));
        same = same && UnwrappedRowsMatch(&s);
    }
    utassert(same);
}

// text_wrapper.rs font_spans_follow_edits_like_decorations.
static void FontSpansFollowEditsLikeDecorations() {
    Vec<TextFontRange> spans;
    VecAppend(spans, {2, 6, kFontWeightBold});
    VecAppend(spans, {10, 12, kFontWeightBold});
    AdjustFontSpans(&spans, {2, 2}, 3);
    AdjustFontSpans(&spans, {8, 8}, 1);
    utassert(len(spans) == 2);
    if (len(spans) != 2) return;
    utassert(spans[0].lo == 5 && spans[0].hi == 10);
    utassert(spans[1].lo == 14 && spans[1].hi == 16);
    AdjustFontSpans(&spans, {4, 15}, 0);
    utassert(len(spans) == 1);
    if (len(spans) != 1) return;
    utassert(spans[0].lo == 4 && spans[0].hi == 5);
    utassert(spans[0].weight == kFontWeightBold);
}

// monospace/tests.rs line widths may differ only by f32 rounding.
static void MonospaceWrapWidthsAcceptFloatRounding() {
    utassert(InputWrapMonospaceWidthsAgree(85.68001f, 85.68f));
    utassert(InputWrapMonospaceWidthsAgree(783.36005f, 783.3596f));
    utassert(!InputWrapMonospaceWidthsAgree(49.f, 49.01f));
    utassert(!InputWrapMonospaceWidthsAgree(0.f, 0.0001f));
}

// char_widths/tests.rs fast_characters_cover_each_row_of_the_table and
// characters_that_combine_or_join_are_not_fast.
static void WrapWidthSumsTextSymbolsWithoutDefaultEmoji() {
    for (uint32_t c :
         {0x2190u, 0x2192u, 0x21e7u, 0x2212u, 0x22ffu, 0x2300u, 0x2303u,
          0x2318u, 0x2325u, 0x23ceu, 0x23f4u, 0x23fbu, 0x23ffu, 0x2500u,
          0x25b6u, 0x25beu, 0x25cfu, 0x25fcu, 0x25ffu})
        utassert(InputWrapAdditiveCharacter(c));
    for (uint32_t c : {0xfe0fu, 0x231au, 0x231bu, 0x23e9u, 0x23f3u, 0x23f8u,
                       0x23fau, 0x25fdu, 0x25feu, 0x2715u, 0x2601u})
        utassert(!InputWrapAdditiveCharacter(c));
}

// monospace/tests.rs f32_summed_starts: a line width summed in f32, as
// cosmic-text does: each word adds up its letters, then the words. The
// pattern takes a twentieth of a pixel where it is found.
struct F32SummedShaper {
    float advance = 0;
    Str pattern = {};

    static float Measure(void* user, Str text) {
        auto* self = (F32SummedShaper*)user;
        float width = 0, word = 0;
        for (int i = 0; i < len(text); i++) {
            word += self->advance;
            if (text.s[i] == ' ') {
                width += word;
                word = 0;
            }
        }
        width += word;
        int step = len(self->pattern);
        for (int i = 0; step > 0 && i + step <= len(text); i++) {
            if (StrEq(Str(text.s + i, step), self->pattern)) {
                width -= 0.05f;
                i += step - 1;
            }
        }
        return width;
    }
};

// monospace/tests.rs a_shaper_whose_rounding_grows_with_the_line_is_accepted.
static void AShaperWhoseRoundingGrowsWithTheLineIsAccepted() {
    // JetBrains Mono at 14px and Liberation Mono at 13px, on Linux.
    for (float advance : {8.4f, 7.8012695f}) {
        F32SummedShaper shaper = {advance};
        auto exact = [&](int chars) {
            return (float)((double)chars * (double)advance);
        };
        StrBuilder zeros;
        for (int i = 0; i < 4096; i++) zeros.AppendChar('0');
        float drift = fabsf(
            F32SummedShaper::Measure(&shaper, Str(zeros.els, len(zeros))) -
            exact(4096));
        utassert(drift > 0.5f);

        // The table takes the true widths, not those of the drifting run.
        const int counts[] = {0, 1, 80, 200, 1000, 4096};
        float widths[dimofi(counts)] = {};
        utassert(InputDetectMonospace(&F32SummedShaper::Measure, &shaper,
                                      counts, widths, dimofi(counts)));
        for (int i = 0; i < dimofi(counts); i++) {
            utassert(widths[i] == exact(counts[i]));
        }
        // Rows of prose stay within a hundredth of a pixel of their shaped
        // width.
        StrBuilder prose;
        for (int i = 0; i < 16; i++) {
            prose.Append(StrL("the quiet river carried lanterns "));
        }
        for (int chars = 0; chars < len(prose); chars++) {
            float shaped =
                F32SummedShaper::Measure(&shaper, Str(prose.els, chars));
            utassert(fabsf(exact(chars) - shaped) < 0.01f);
        }
    }
}

// monospace/tests.rs growing_rounding_does_not_hide_kerning_or_ligatures.
static void GrowingRoundingDoesNotHideKerningOrLigatures() {
    // A twentieth of a pixel, about four units of a 1000 unit em at 14px.
    for (Str pattern : {StrL("AV"), StrL("==="), StrL("fi")}) {
        F32SummedShaper shaper = {8.4f, pattern};
        utassert(!InputDetectMonospace(&F32SummedShaper::Measure, &shaper,
                                       nullptr, nullptr, 0));
    }
}

void TestTextWrapper() {
    WrapWidthSumsTextSymbolsWithoutDefaultEmoji();
    MonospaceWrapWidthsAcceptFloatRounding();
    TestSuite("text_wrapper");
    TextReplacedBeforeTheFirstLayoutDropsOldWrappedRows();
    UnwrappedRowsFollowEditsWithoutLineItems();
    UnwrappedRowsMatchAcrossManyEdits();
    FontSpansFollowEditsLikeDecorations();
    StopsKeepTheirWidthAtFractionalGlyphPositions();
    FastWrapMatchesShapingAcrossTabAndUnicodeLines();
    RowsKeepTheirLengthWithoutLineBreaks();
    CharacterWidthsGrowPastTheFirstTable();
    LargeDocumentWrapKeepsRowsInsideTheViewport();
    WrapTreeKeepsSuffixStorageAndSummaries();
    MeasuredWrapKeepsCjkLatinBoundaryStableDuringEdits();
    MeasuredWrapPreservesWordsGraphemesAndIndentation();
    WrapLine();
    IsWordChar();
    WrappingIndentSameAndNone();
    EditsRewrapTheLinesTheyTouched();
    OversizedWordsKeepMeasurementWorkLocal();
    CachedResizeMatchesColdUnicodeWrapping();
    WidthDragReusesMeasuredLines();
    LinesWrappedAFewAtATimeEndAsAFullWrap();
    TheRowsAskedForAreWrappedFirst();
    ANewWidthOrAnEditMidwayStillEndsAsAFullWrap();
    ANewFontMidwayStillEndsAsAFullWrap();
    TurningWrappingOnLeavesEveryLineToWrap();
    PositionsInLinesNotWrappedYetAreCharacters();
    LinesWithInlineElementsStopWaitingOnceWrapped();
    AShaperWhoseRoundingGrowsWithTheLineIsAccepted();
    GrowingRoundingDoesNotHideKerningOrLigatures();
}
