/* Ports crates/base/src/text_boundary.rs (word_range_at, line_range_at) and
   the word table in crates/ui/src/text/selection.rs — the boundaries a double
   click and a triple click select. */

#include "Test.h"

static void CheckWord(const char* text, int off, const char* want) {
    Str s = Str(text);
    int a = 0;
    int b = 0;
    bool got = TextWordRangeAt(s, off, &a, &b);
    utassert(got);
    if (!got) {
        return;
    }
    int wantLen = (int)strlen(want);
    utassert(b - a == wantLen);
    if (b - a == wantLen) {
        utassert(StrEq(Str(text + a, wantLen), Str(want, wantLen)));
    }
}

static void CheckLine(const char* text, int off, int wantA, int wantB) {
    int a = 0;
    int b = 0;
    TextLineRangeAt(Str(text), off, &a, &b);
    utassert(a == wantA);
    utassert(b == wantB);
}

// text_boundary.rs RTL_WORD_CASES. A missing click lands at the end.
void ForEachRtlWordCase(void (*check)(Str text, int offset, Str expected)) {
    const struct {
        Str text;
        Str clicked;
        Str expected;
    } cases[] = {
        {StrL("مرحبا بالعالم"), StrL("حبا"), StrL("مرحبا")},
        {StrL("مرحبا بالعالم"), StrL("بالعالم"), StrL("بالعالم")},
        {StrL("قَالَ مُحَمَّدٌ"), StrL("حَمَّدٌ"), StrL("مُحَمَّدٌ")},
        {StrL("قَالَ مُحَمَّدٌ"), StrL("\u064f"), StrL("مُحَمَّدٌ")},
        {StrL("שלום עולם"), StrL("לום"), StrL("שלום")},
        {StrL("שָׁלוֹם עוֹלָם"), StrL("וֹלָם"), StrL("עוֹלָם")},
        {StrL("مرحبا، كيف حالك؟"), StrL("حبا"), StrL("مرحبا")},
        {StrL("مرحبا، كيف حالك؟"), StrL("،"), StrL("،")},
        {StrL("مرحبا، كيف حالك؟"), StrL("حالك"), StrL("حالك")},
        {StrL("العام ٢٠٢٦"), StrL("٢٠"), StrL("٢٠٢٦")},
        {StrL("Hello مرحبا world"), StrL("مرحبا"), StrL("مرحبا")},
        {StrL("Hello مرحبا world"), StrL("world"), StrL("world")},
        {StrL("Hello שלום, world"), StrL("שלום"), StrL("שלום")},
        {StrL("تجربة اللغة العربية 2026"), {}, StrL("2026")},
        {StrL("مرحبا GPUI"), {}, StrL("GPUI")},
        {StrL("שלום עולם"), {}, StrL("עולם")},
        {StrL("hello "), {}, StrL(" ")},
        {StrL(""), {}, {}},
        {StrL("مرحبا\n"), {}, {}},
        {StrL("مرحبا\r\n"), {}, {}},
    };
    for (const auto& test : cases) {
        int offset =
            test.clicked.s ? StrFind(test.text, test.clicked) : len(test.text);
        utassert(offset >= 0);
        if (offset >= 0) check(test.text, offset, test.expected);
    }
}

// text_boundary.rs test_word_range_at_rtl.
static void AClickBesideTheTextLandsOnTheLastWordBeforeIt() {
    Str text = StrL("see the notes.\nnext");
    int end = 0;
    while (end < len(text) && text.s[end] != '\n') end++;
    int a = 0, b = 0;
    utassert(TextWordRangeAt(text, TextOffsetBesideText(text, end), &a, &b));
    utassert(a == 8 && b == 13);
    utassert(TextOffsetBesideText(text, 4) == 4);
    utassert(TextOffsetBesideText(StrL("a !?"), 4) == 3);
}

static void WordRangeAtRtl() {
    ForEachRtlWordCase([](Str text, int offset, Str expected) {
        int start = 0;
        int end = 0;
        bool found = TextWordRangeAt(text, offset, &start, &end);
        utassert(found == (expected.s != nullptr));
        if (found) utassert(StrEq(Str(text.s + start, end - start), expected));
    });

    // text/selection.rs also classifies marks, letters and punctuation.
    const uint32_t word[] = {0x0645, 0x064e, 0x0662, 0x05e9, 0x05b8};
    for (uint32_t c : word) utassert(CharKindOf(c) == CharKind::Word);
    const uint32_t punctuation[] = {0x060c, 0x061f, 0x05be};
    for (uint32_t c : punctuation) utassert(CharKindOf(c) == CharKind::Other);
    const char* text = "قَالَ مُحَمَّدٌ، שָׁלוֹם GPUI";
    CheckWord(text, StrFind(Str(text), "قَالَ"), "قَالَ");
    CheckWord(text, StrFind(Str(text), "حَمَّدٌ"), "مُحَمَّدٌ");
    CheckWord(text, StrFind(Str(text), "،"), "،");
    CheckWord(text, StrFind(Str(text), "לוֹם"), "שָׁלוֹם");
    CheckWord(text, len(Str(text)), "GPUI");
}

void TestTextBoundary() {
    TestSuite("text_boundary");

    // ui/src/text/selection.rs, test_word_range_at: one string, every kind of
    // boundary in it. The offsets are byte offsets, as they are in Rust.
    const char* t =
        "test text\nabcde 中文🎉 test\nhello[()]\ntest_connector "
        "____\nRope\nrök\n"
        "grande île";
    CheckWord(t, 0, "test");
    CheckWord(t, 4, " ");
    CheckWord(t, 10, "abcde");
    CheckWord(t, 15, " ");
    // A CJK character is Other: it joins nothing, so a double click takes one.
    CheckWord(t, 16, "中");
    CheckWord(t, 19, "文");
    CheckWord(t, 22, "🎉");
    CheckWord(t, 27, "test");
    CheckWord(t, 37, "[");
    CheckWord(t, 38, "(");
    CheckWord(t, 39, ")");
    CheckWord(t, 40, "]");
    // '_' is a word character, so an identifier comes out whole — and a run
    // of underscores is a word of its own.
    CheckWord(t, 42, "test_connector");
    CheckWord(t, 56, " ");
    CheckWord(t, 57, "____");
    CheckWord(t, 62, "Rope");
    // Latin-1 and beyond: accented letters stay inside the word.
    CheckWord(t, 67, "rök");
    CheckWord(t, 79, "île");

    // text_selection.rs, double_click_expands_a_plain_run_to_the_input_word
    // _boundary: clicking inside "café" takes bytes 4..9, the é included.
    CheckWord("one café, three", 6, "café");
    // The comma is Other, so it is a word by itself.
    CheckWord("one café, three", 9, ",");

    // A run of spaces is one word, the way Whitespace connects to Whitespace.
    CheckWord("a   b", 2, "   ");

    // An offset inside a multi-byte character clips left to its start.
    CheckWord("café au lait", 4, "café");

    CheckWord("abc", 3, "abc");
    CheckWord("Ελληνικά είναι ωραία", 2, "Ελληνικά");
    CheckWord("Ελληνικά είναι ωραία", 31, "ωραία");
    CheckWord("Ἑλληνικὴ γλῶσσα", 3, "Ἑλληνικὴ");
    CheckWord("κάνεις; ναι", 2, "κάνεις");
    CheckWord("κάνεις; ναι", 12, ";");
    // text_boundary.rs test_word_range_at_math_signs.
    CheckWord("1920×1080", 0, "1920");
    CheckWord("1920×1080", StrFind(Str("1920×1080"), "1080"), "1080");
    CheckWord("6÷3", 0, "6");
    // Accented Latin and Cyrillic letters still join their words.
    CheckWord("naïve café", StrFind(Str("naïve café"), "fé"), "café");
    CheckWord("Ёлка ёж", StrFind(Str("Ёлка ёж"), "лка"), "Ёлка");
    AClickBesideTheTextLandsOnTheLastWordBeforeIt();
    WordRangeAtRtl();
    // text_boundary.rs test_word_range_at_hangul. The last word uses
    // conjoining jamo instead of precomposed Hangul syllables.
    const char* text = "GPUI 안녕하세요, ㅋㅋㅋ 한글";
    CheckWord(text, StrFind(Str(text), "녕하"), "안녕하세요");
    CheckWord(text, StrFind(Str(text), "ㅋ"), "ㅋㅋㅋ");
    CheckWord(text, StrFind(Str(text), "ᅡ"), "한글");

    // text_boundary.rs test_word_range_at_devanagari. Matras stay in the
    // word; the danda is punctuation.
    CheckWord("नमस्ते दुनिया", StrFind(Str("नमस्ते दुनिया"), "मस्त"), "नमस्ते");
    CheckWord("नमस्ते दुनिया", StrFind(Str("नमस्ते दुनिया"), "निया"), "दुनिया");
    CheckWord("नमस्ते। दुनिया", StrFind(Str("नमस्ते। दुनिया"), "स्ते"), "नमस्ते");

    // text_boundary.rs, line_range_at: the logical line, not the visual row.
    CheckLine("first line\nsecond line\nthird", 15, 11, 22);
    CheckLine("first line\nsecond line\nthird", 0, 0, 10);
    CheckLine("first line\nsecond line\nthird", 23, 23, 28);
    // test_line_range_at_leaves_out_the_carriage_return_of_crlf.
    const char* crlf = "first\r\nsecond\r\n\r\nthird";
    CheckLine(crlf, 2, 0, 5);
    CheckLine(crlf, 5, 0, 5);
    CheckLine(crlf, 9, 7, 13);
    CheckLine(crlf, 16, 15, 15);
    CheckLine(crlf, 18, 17, 22);
    // A carriage return inside a line is not a line ending.
    CheckLine("a\rb\nc", 0, 0, 3);
    // No newline at all: the whole run, which is what a triple click on a
    // paragraph element gets.
    CheckLine("second line", 4, 0, 11);
}
