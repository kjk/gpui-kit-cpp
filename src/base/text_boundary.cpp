#include "base/text_boundary.h"
#include "base/grapheme_data.h"
#include "base/identifier_word_data.h"
#include "base/word_break_data.h"

namespace gpui {

template <typename Range, size_t N>
static const Range* BoundaryRangeAt(const Range (&ranges)[N], uint32_t code) {
    int first = 0;
    int last = (int)N;
    while (first < last) {
        int mid = first + (last - first) / 2;
        const auto& range = ranges[mid];
        if (code < range.first) {
            last = mid;
        } else if (code > range.last) {
            first = mid + 1;
        } else {
            return &range;
        }
    }
    return nullptr;
}

template <typename Kind, size_t N>
static Kind GraphemeRangeKind(const GraphemeRange<Kind> (&ranges)[N],
                              uint32_t code) {
    const auto* range = BoundaryRangeAt(ranges, code);
    return range ? range->kind : Kind::Other;
}

static GraphemeCategory GraphemeCategoryOf(uint32_t code) {
    using Cat = GraphemeCategory;
    if (code < 0x80) {
        if (code == '\r') return Cat::Cr;
        if (code == '\n') return Cat::Lf;
        return code < 0x20 || code == 0x7f ? Cat::Control : Cat::Other;
    }
    if (code >= 0xac00 && code <= 0xd7a3) {
        return (code - 0xac00) % 28 == 0 ? Cat::Lv : Cat::Lvt;
    }
    return GraphemeRangeKind(kGraphemeRanges, code);
}

static GraphemeCategory GraphemeCategoryAt(Str text, int offset) {
    uint32_t code = 0;
    Utf8At(text, offset, &code);
    return GraphemeCategoryOf(code);
}

static bool GraphemeControl(GraphemeCategory value) {
    using Cat = GraphemeCategory;
    return value == Cat::Control || value == Cat::Cr || value == Cat::Lf;
}

// GB9c looks back through an Indic linking sequence.
static bool GraphemeFollowsIndicLinker(Str text, int offset) {
    bool hasLinker = false;
    while (offset > 0) {
        offset = Utf8Prev(text, offset);
        uint32_t code = 0;
        Utf8At(text, offset, &code);
        IndicBreakCategory kind = GraphemeRangeKind(kIndicBreakRanges, code);
        if (kind == IndicBreakCategory::Linker) {
            hasLinker = true;
        } else if (kind != IndicBreakCategory::Extend) {
            return hasLinker &&
                   GraphemeCategoryOf(code) == GraphemeCategory::IndicConsonant;
        }
    }
    return false;
}

// GB11 looks left from the ZWJ for its pictograph.
static bool GraphemeZwjFollowsPictograph(Str text, int offset) {
    while (offset > 0) {
        offset = Utf8Prev(text, offset);
        GraphemeCategory kind = GraphemeCategoryAt(text, offset);
        if (kind != GraphemeCategory::Extend) {
            return kind == GraphemeCategory::ExtendedPictographic;
        }
    }
    return false;
}

static bool GraphemeOddRegionalPrefix(Str text, int offset) {
    bool odd = false;
    while (offset > 0) {
        offset = Utf8Prev(text, offset);
        if (GraphemeCategoryAt(text, offset) !=
            GraphemeCategory::RegionalIndicator) {
            break;
        }
        odd = !odd;
    }
    return odd;
}

// UAX #29 revision 47, extended grapheme clusters. Evaluate pair rules
// first and inspect earlier code points only for the contextual rules.
static bool GraphemeBreakAt(Str text, int offset) {
    if (offset <= 0 || offset >= len(text)) return true;
    using Cat = GraphemeCategory;
    int leftOffset = Utf8Prev(text, offset);
    Cat left = GraphemeCategoryAt(text, leftOffset);
    Cat right = GraphemeCategoryAt(text, offset);
    if (left == Cat::Cr && right == Cat::Lf) return false;
    if (GraphemeControl(left) || GraphemeControl(right)) return true;
    if (left == Cat::L && (right == Cat::L || right == Cat::V ||
                           right == Cat::Lv || right == Cat::Lvt))
        return false;
    if ((left == Cat::Lv || left == Cat::V) &&
        (right == Cat::V || right == Cat::T))
        return false;
    if ((left == Cat::Lvt || left == Cat::T) && right == Cat::T) return false;
    if (right == Cat::Extend || right == Cat::Zwj ||
        right == Cat::SpacingMark || left == Cat::Prepend)
        return false;
    if (right == Cat::IndicConsonant) {
        return !GraphemeFollowsIndicLinker(text, offset);
    }
    if (left == Cat::Zwj && right == Cat::ExtendedPictographic) {
        return !GraphemeZwjFollowsPictograph(text, leftOffset);
    }
    if (left == Cat::RegionalIndicator && right == Cat::RegionalIndicator) {
        return !GraphemeOddRegionalPrefix(text, offset);
    }
    return true;
}

bool TextIsGraphemeBoundary(Str text, int offset) {
    return Utf8IsCharBoundary(text, offset) && GraphemeBreakAt(text, offset);
}

int TextPreviousGraphemeBoundary(Str text, int offset) {
    offset = std::min(std::max(offset, 0), len(text));
    while (!Utf8IsCharBoundary(text, offset)) {
        offset++;
    }
    do {
        offset = Utf8Prev(text, offset);
    } while (!GraphemeBreakAt(text, offset));
    return offset;
}

int TextNextGraphemeBoundary(Str text, int offset) {
    offset = Utf8ClipLeft(text, offset);
    while (offset < len(text)) {
        uint32_t code = 0;
        offset += Utf8At(text, offset, &code);
        if (GraphemeBreakAt(text, offset)) break;
    }
    return offset;
}

enum class WordState : uint8_t {
    Stop,
    Other,
    Letter,
    Hebrew,
    Numeric,
    Katakana,
    ExtendNumLet,
    HalfFlag,
    Space,
    RequireLetter,
    RequireHebrew,
    RequireNumeric,
    AfterHebrewQuote,
};

static WordCategory WordCategoryOf(uint32_t code) {
    const auto* range = BoundaryRangeAt(kWordBreakRanges, code);
    return range ? range->kind : WordCategory::Other;
}

static bool WordCategoryIgnored(WordCategory word) {
    using Cat = WordCategory;
    return word == Cat::Extend || word == Cat::Format || word == Cat::Zwj;
}

static WordState WordStart(WordCategory word) {
    using Cat = WordCategory;
    using State = WordState;
    switch (word) {
        case Cat::Letter:
            return State::Letter;
        case Cat::Hebrew:
            return State::Hebrew;
        case Cat::Numeric:
            return State::Numeric;
        case Cat::Katakana:
            return State::Katakana;
        case Cat::ExtendNumLet:
            return State::ExtendNumLet;
        case Cat::Regional:
            return State::HalfFlag;
        case Cat::Space:
            return State::Space;
        default:
            return State::Other;
    }
}

static WordState WordContinue(WordState state, WordCategory previous,
                              WordCategory word) {
    using Cat = WordCategory;
    using State = WordState;
    switch (state) {
        case State::Letter:
        case State::Hebrew:
            if (state == State::Hebrew) {
                if (word == Cat::SingleQuote) return State::AfterHebrewQuote;
                if (word == Cat::DoubleQuote) return State::RequireHebrew;
            }
            if (word == Cat::MidLetter || word == Cat::MidNumLet ||
                word == Cat::SingleQuote)
                return State::RequireLetter;
            [[fallthrough]];
        case State::Numeric:
            if (state == State::Numeric &&
                (word == Cat::MidNum || word == Cat::MidNumLet ||
                 word == Cat::SingleQuote))
                return State::RequireNumeric;
            if (word == Cat::Letter || word == Cat::Hebrew ||
                word == Cat::Numeric || word == Cat::ExtendNumLet)
                return WordStart(word);
            break;
        case State::Katakana:
            if (word == Cat::Katakana || word == Cat::ExtendNumLet)
                return WordStart(word);
            break;
        case State::ExtendNumLet:
            if (word == Cat::Letter || word == Cat::Hebrew ||
                word == Cat::Numeric || word == Cat::Katakana ||
                word == Cat::ExtendNumLet)
                return WordStart(word);
            break;
        case State::HalfFlag:
            if (word == Cat::Regional) return State::Other;
            break;
        case State::Space:
            if (word == Cat::Space && previous == Cat::Space) return state;
            break;
        case State::RequireLetter:
        case State::AfterHebrewQuote:
            if (word == Cat::Letter || word == Cat::Hebrew)
                return WordStart(word);
            break;
        case State::RequireHebrew:
            if (word == Cat::Hebrew) return State::Hebrew;
            break;
        case State::RequireNumeric:
            if (word == Cat::Numeric) return State::Numeric;
            break;
        case State::Other:
        case State::Stop:
            break;
    }
    return State::Stop;
}

// Forward split_word_bounds from unicode-segmentation 1.13.3 (UAX #29).
// Tentative punctuation joins only if a matching letter or number follows.
int TextNextUnicodeWordBoundary(Str text, int offset) {
    using Cat = WordCategory;
    using State = WordState;
    offset = std::min(std::max(offset, 0), len(text));
    if (offset == len(text)) return offset;

    uint32_t code = 0;
    offset += Utf8At(text, offset, &code);
    Cat previous = WordCategoryOf(code);
    if (previous == Cat::Cr) {
        return offset < len(text) && text.s[offset] == '\n' ? offset + 1
                                                            : offset;
    }
    if (previous == Cat::Lf || previous == Cat::Newline) return offset;

    State state = WordStart(previous);
    int pending = -1;
    while (offset < len(text)) {
        int bytes = Utf8At(text, offset, &code);
        Cat word = WordCategoryOf(code);
        if (!WordCategoryIgnored(word)) {
            // WB3c checks the immediate predecessor before applying WB4.
            if (previous == Cat::Zwj &&
                BoundaryRangeAt(kWordPictographRanges, code)) {
                state = State::Other;
            } else {
                state = WordContinue(state, previous, word);
                if (state == State::Stop) break;
            }
            pending = state == State::RequireLetter ||
                              state == State::RequireHebrew ||
                              state == State::RequireNumeric
                          ? offset
                          : -1;
        }
        previous = word;
        offset += bytes;
    }
    return pending < 0 ? offset : pending;
}

// text_boundary.rs is_hebrew_or_arabic_word_character: within the Hebrew
// and Arabic blocks, supplements and presentation forms, intersect the
// upstream blocks with Rust's Unicode 17 alphanumerics or unicode-bidi
// 0.3.18's Unicode 16 nonspacing marks.
struct WordCharacterRange {
    uint32_t first;
    uint32_t last;
};

static constexpr WordCharacterRange kHebrewArabicWordRanges[] = {
    {0x0591, 0x05bd},   {0x05bf, 0x05bf},   {0x05c1, 0x05c2}, {0x05c4, 0x05c5},
    {0x05c7, 0x05c7},   {0x05d0, 0x05ea},   {0x05ef, 0x05f2}, {0x0610, 0x061a},
    {0x0620, 0x0669},   {0x066e, 0x06d3},   {0x06d5, 0x06dc}, {0x06df, 0x06e8},
    {0x06ea, 0x06fc},   {0x06ff, 0x06ff},   {0x0750, 0x077f}, {0x0870, 0x0887},
    {0x0889, 0x088f},   {0x0897, 0x08e1},   {0x08e3, 0x08ff}, {0xfb1d, 0xfb28},
    {0xfb2a, 0xfb36},   {0xfb38, 0xfb3c},   {0xfb3e, 0xfb3e}, {0xfb40, 0xfb41},
    {0xfb43, 0xfb44},   {0xfb46, 0xfbb1},   {0xfbd3, 0xfd3d}, {0xfd50, 0xfd8f},
    {0xfd92, 0xfdc7},   {0xfdf0, 0xfdfb},   {0xfe70, 0xfe74}, {0xfe76, 0xfefc},
    {0x10ec2, 0x10ec7}, {0x10efa, 0x10eff},
};

// Greek and Greek Extended letters, digits and nonspacing marks from the
// same tables. Greek punctuation, including U+037E, stays a boundary.
static constexpr WordCharacterRange kGreekWordRanges[] = {
    {0x0370, 0x0374}, {0x0376, 0x0377}, {0x037a, 0x037d}, {0x037f, 0x037f},
    {0x0386, 0x0386}, {0x0388, 0x038a}, {0x038c, 0x038c}, {0x038e, 0x03a1},
    {0x03a3, 0x03f5}, {0x03f7, 0x03ff}, {0x1f00, 0x1f15}, {0x1f18, 0x1f1d},
    {0x1f20, 0x1f45}, {0x1f48, 0x1f4d}, {0x1f50, 0x1f57}, {0x1f59, 0x1f59},
    {0x1f5b, 0x1f5b}, {0x1f5d, 0x1f5d}, {0x1f5f, 0x1f7d}, {0x1f80, 0x1fb4},
    {0x1fb6, 0x1fbc}, {0x1fbe, 0x1fbe}, {0x1fc2, 0x1fc4}, {0x1fc6, 0x1fcc},
    {0x1fd0, 0x1fd3}, {0x1fd6, 0x1fdb}, {0x1fe0, 0x1fec}, {0x1ff2, 0x1ff4},
    {0x1ff6, 0x1ffc},
};

// Devanagari letters, digits and marks. The danda (U+0964), double danda
// (U+0965) and abbreviation sign (U+0970) stay boundaries. Ranges are the
// block intersected with Rust is_alphanumeric, unicode-bidi 0.3.18 NSM, and
// the spacing vowel signs the word function names.
static constexpr WordCharacterRange kDevanagariWordRanges[] = {
    {0x0900, 0x0963},
    {0x0966, 0x096F},
    {0x0971, 0x097F},
};

// crates/base/src/text_boundary.rs. Two characters join into one word only
// when they are the same kind and that kind is Word or Whitespace, so a double
// click on a letter takes the word, one on a space takes the run of spaces,
// and one on punctuation or a CJK character takes just that character.

CharKind CharKindOf(uint32_t c) {
    bool word =
        c == '_' || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
        (c >= 'A' && c <= 'Z') ||
        // Latin-1 Supplement through Latin Extended-B, the combining
        // marks, Cyrillic, and Latin Extended Additional: the ranges
        // CharacterKind::from spells out. Every character in them is a
        // letter or a nonspacing mark except the signs `×`, `÷` and `҂`,
        // which break words.
        (c >= 0x00C0 && c <= 0x024F && c != 0x00D7 && c != 0x00F7) ||
        (c >= 0x0300 && c <= 0x036F) ||
        (c >= 0x0400 && c <= 0x04FF && c != 0x0482) ||
        (c >= 0x1E00 && c <= 0x1EFF) ||
        (c >= 0x0591 && BoundaryRangeAt(kHebrewArabicWordRanges, c)) ||
        (((c >= 0x0370 && c <= 0x03ff) || (c >= 0x1f00 && c <= 0x1fff)) &&
         BoundaryRangeAt(kGreekWordRanges, c)) ||
        ((c >= 0x0900 && c <= 0x097F) &&
         BoundaryRangeAt(kDevanagariWordRanges, c)) ||
        // Hangul syllables, conjoining and compatibility jamo form
        // space-delimited words in Korean.
        (c >= 0x1100 && c <= 0x11FF) || (c >= 0x3130 && c <= 0x318F) ||
        (c >= 0xAC00 && c <= 0xD7A3);
    if (word) {
        return CharKind::Word;
    }
    if (c == '\n' || c == '\r') {
        return CharKind::Newline;
    }
    // Rust's char::is_whitespace (the newlines are answered above).
    return IsUnicodeWhitespace(c) ? CharKind::Whitespace : CharKind::Other;
}

// Unicode 17.0 simple lowercase mappings, from Rust char::to_lowercase.
struct CaseMapRange {
    uint32_t first;
    uint32_t last;
    int32_t delta;
    uint8_t step;
};

static const CaseMapRange kLowercaseRanges[] = {
    {0x00c0, 0x00d6, 32, 1},     {0x00d8, 0x00de, 32, 1},
    {0x0100, 0x012e, 1, 2},      {0x0132, 0x0136, 1, 2},
    {0x0139, 0x0147, 1, 2},      {0x014a, 0x0176, 1, 2},
    {0x0178, 0x0178, -121, 1},   {0x0179, 0x017d, 1, 2},
    {0x0181, 0x0181, 210, 1},    {0x0182, 0x0184, 1, 2},
    {0x0186, 0x0186, 206, 1},    {0x0187, 0x0187, 1, 1},
    {0x0189, 0x018a, 205, 1},    {0x018b, 0x018b, 1, 1},
    {0x018e, 0x018e, 79, 1},     {0x018f, 0x018f, 202, 1},
    {0x0190, 0x0190, 203, 1},    {0x0191, 0x0191, 1, 1},
    {0x0193, 0x0193, 205, 1},    {0x0194, 0x0194, 207, 1},
    {0x0196, 0x0196, 211, 1},    {0x0197, 0x0197, 209, 1},
    {0x0198, 0x0198, 1, 1},      {0x019c, 0x019c, 211, 1},
    {0x019d, 0x019d, 213, 1},    {0x019f, 0x019f, 214, 1},
    {0x01a0, 0x01a4, 1, 2},      {0x01a6, 0x01a6, 218, 1},
    {0x01a7, 0x01a7, 1, 1},      {0x01a9, 0x01a9, 218, 1},
    {0x01ac, 0x01ac, 1, 1},      {0x01ae, 0x01ae, 218, 1},
    {0x01af, 0x01af, 1, 1},      {0x01b1, 0x01b2, 217, 1},
    {0x01b3, 0x01b5, 1, 2},      {0x01b7, 0x01b7, 219, 1},
    {0x01b8, 0x01b8, 1, 1},      {0x01bc, 0x01bc, 1, 1},
    {0x01c4, 0x01c4, 2, 1},      {0x01c5, 0x01c5, 1, 1},
    {0x01c7, 0x01c7, 2, 1},      {0x01c8, 0x01c8, 1, 1},
    {0x01ca, 0x01ca, 2, 1},      {0x01cb, 0x01db, 1, 2},
    {0x01de, 0x01ee, 1, 2},      {0x01f1, 0x01f1, 2, 1},
    {0x01f2, 0x01f4, 1, 2},      {0x01f6, 0x01f6, -97, 1},
    {0x01f7, 0x01f7, -56, 1},    {0x01f8, 0x021e, 1, 2},
    {0x0220, 0x0220, -130, 1},   {0x0222, 0x0232, 1, 2},
    {0x023a, 0x023a, 10795, 1},  {0x023b, 0x023b, 1, 1},
    {0x023d, 0x023d, -163, 1},   {0x023e, 0x023e, 10792, 1},
    {0x0241, 0x0241, 1, 1},      {0x0243, 0x0243, -195, 1},
    {0x0244, 0x0244, 69, 1},     {0x0245, 0x0245, 71, 1},
    {0x0246, 0x024e, 1, 2},      {0x0370, 0x0372, 1, 2},
    {0x0376, 0x0376, 1, 1},      {0x037f, 0x037f, 116, 1},
    {0x0386, 0x0386, 38, 1},     {0x0388, 0x038a, 37, 1},
    {0x038c, 0x038c, 64, 1},     {0x038e, 0x038f, 63, 1},
    {0x0391, 0x03a1, 32, 1},     {0x03a3, 0x03ab, 32, 1},
    {0x03cf, 0x03cf, 8, 1},      {0x03d8, 0x03ee, 1, 2},
    {0x03f4, 0x03f4, -60, 1},    {0x03f7, 0x03f7, 1, 1},
    {0x03f9, 0x03f9, -7, 1},     {0x03fa, 0x03fa, 1, 1},
    {0x03fd, 0x03ff, -130, 1},   {0x0400, 0x040f, 80, 1},
    {0x0410, 0x042f, 32, 1},     {0x0460, 0x0480, 1, 2},
    {0x048a, 0x04be, 1, 2},      {0x04c0, 0x04c0, 15, 1},
    {0x04c1, 0x04cd, 1, 2},      {0x04d0, 0x052e, 1, 2},
    {0x0531, 0x0556, 48, 1},     {0x10a0, 0x10c5, 7264, 1},
    {0x10c7, 0x10c7, 7264, 1},   {0x10cd, 0x10cd, 7264, 1},
    {0x13a0, 0x13ef, 38864, 1},  {0x13f0, 0x13f5, 8, 1},
    {0x1c89, 0x1c89, 1, 1},      {0x1c90, 0x1cba, -3008, 1},
    {0x1cbd, 0x1cbf, -3008, 1},  {0x1e00, 0x1e94, 1, 2},
    {0x1e9e, 0x1e9e, -7615, 1},  {0x1ea0, 0x1efe, 1, 2},
    {0x1f08, 0x1f0f, -8, 1},     {0x1f18, 0x1f1d, -8, 1},
    {0x1f28, 0x1f2f, -8, 1},     {0x1f38, 0x1f3f, -8, 1},
    {0x1f48, 0x1f4d, -8, 1},     {0x1f59, 0x1f5f, -8, 2},
    {0x1f68, 0x1f6f, -8, 1},     {0x1f88, 0x1f8f, -8, 1},
    {0x1f98, 0x1f9f, -8, 1},     {0x1fa8, 0x1faf, -8, 1},
    {0x1fb8, 0x1fb9, -8, 1},     {0x1fba, 0x1fbb, -74, 1},
    {0x1fbc, 0x1fbc, -9, 1},     {0x1fc8, 0x1fcb, -86, 1},
    {0x1fcc, 0x1fcc, -9, 1},     {0x1fd8, 0x1fd9, -8, 1},
    {0x1fda, 0x1fdb, -100, 1},   {0x1fe8, 0x1fe9, -8, 1},
    {0x1fea, 0x1feb, -112, 1},   {0x1fec, 0x1fec, -7, 1},
    {0x1ff8, 0x1ff9, -128, 1},   {0x1ffa, 0x1ffb, -126, 1},
    {0x1ffc, 0x1ffc, -9, 1},     {0x2126, 0x2126, -7517, 1},
    {0x212a, 0x212a, -8383, 1},  {0x212b, 0x212b, -8262, 1},
    {0x2132, 0x2132, 28, 1},     {0x2160, 0x216f, 16, 1},
    {0x2183, 0x2183, 1, 1},      {0x24b6, 0x24cf, 26, 1},
    {0x2c00, 0x2c2f, 48, 1},     {0x2c60, 0x2c60, 1, 1},
    {0x2c62, 0x2c62, -10743, 1}, {0x2c63, 0x2c63, -3814, 1},
    {0x2c64, 0x2c64, -10727, 1}, {0x2c67, 0x2c6b, 1, 2},
    {0x2c6d, 0x2c6d, -10780, 1}, {0x2c6e, 0x2c6e, -10749, 1},
    {0x2c6f, 0x2c6f, -10783, 1}, {0x2c70, 0x2c70, -10782, 1},
    {0x2c72, 0x2c72, 1, 1},      {0x2c75, 0x2c75, 1, 1},
    {0x2c7e, 0x2c7f, -10815, 1}, {0x2c80, 0x2ce2, 1, 2},
    {0x2ceb, 0x2ced, 1, 2},      {0x2cf2, 0x2cf2, 1, 1},
    {0xa640, 0xa66c, 1, 2},      {0xa680, 0xa69a, 1, 2},
    {0xa722, 0xa72e, 1, 2},      {0xa732, 0xa76e, 1, 2},
    {0xa779, 0xa77b, 1, 2},      {0xa77d, 0xa77d, -35332, 1},
    {0xa77e, 0xa786, 1, 2},      {0xa78b, 0xa78b, 1, 1},
    {0xa78d, 0xa78d, -42280, 1}, {0xa790, 0xa792, 1, 2},
    {0xa796, 0xa7a8, 1, 2},      {0xa7aa, 0xa7aa, -42308, 1},
    {0xa7ab, 0xa7ab, -42319, 1}, {0xa7ac, 0xa7ac, -42315, 1},
    {0xa7ad, 0xa7ad, -42305, 1}, {0xa7ae, 0xa7ae, -42308, 1},
    {0xa7b0, 0xa7b0, -42258, 1}, {0xa7b1, 0xa7b1, -42282, 1},
    {0xa7b2, 0xa7b2, -42261, 1}, {0xa7b3, 0xa7b3, 928, 1},
    {0xa7b4, 0xa7c2, 1, 2},      {0xa7c4, 0xa7c4, -48, 1},
    {0xa7c5, 0xa7c5, -42307, 1}, {0xa7c6, 0xa7c6, -35384, 1},
    {0xa7c7, 0xa7c9, 1, 2},      {0xa7cb, 0xa7cb, -42343, 1},
    {0xa7cc, 0xa7da, 1, 2},      {0xa7dc, 0xa7dc, -42561, 1},
    {0xa7f5, 0xa7f5, 1, 1},      {0xff21, 0xff3a, 32, 1},
    {0x10400, 0x10427, 40, 1},   {0x104b0, 0x104d3, 40, 1},
    {0x10570, 0x1057a, 39, 1},   {0x1057c, 0x1058a, 39, 1},
    {0x1058c, 0x10592, 39, 1},   {0x10594, 0x10595, 39, 1},
    {0x10c80, 0x10cb2, 64, 1},   {0x10d50, 0x10d65, 32, 1},
    {0x118a0, 0x118bf, 32, 1},   {0x16e40, 0x16e5f, 32, 1},
    {0x16ea0, 0x16eb8, 27, 1},   {0x1e900, 0x1e921, 34, 1},
};

static uint32_t MapSimpleCase(uint32_t c, const CaseMapRange* ranges, int hi) {
    int lo = 0;
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        const CaseMapRange& range = ranges[mid];
        if (c < range.first) {
            hi = mid;
        } else if (c > range.last) {
            lo = mid + 1;
        } else {
            return (c - range.first) % range.step == 0
                       ? (uint32_t)((int32_t)c + range.delta)
                       : c;
        }
    }
    return c;
}

uint32_t CharLowerSimple(uint32_t c) {
    if (c < 0x80) {
        return c >= 'A' && c <= 'Z' ? c + 0x20 : c;
    }
    return MapSimpleCase(c, kLowercaseRanges, dimofi(kLowercaseRanges));
}

// Unicode 17.0 uppercase mappings from Rust char::to_uppercase.
static const CaseMapRange kUppercaseRanges[] = {
    {0x00b5, 0x00b5, 743, 1},    {0x00e0, 0x00f6, -32, 1},
    {0x00f8, 0x00fe, -32, 1},    {0x00ff, 0x00ff, 121, 1},
    {0x0101, 0x012f, -1, 2},     {0x0131, 0x0131, -232, 1},
    {0x0133, 0x0137, -1, 2},     {0x013a, 0x0148, -1, 2},
    {0x014b, 0x0177, -1, 2},     {0x017a, 0x017e, -1, 2},
    {0x017f, 0x017f, -300, 1},   {0x0180, 0x0180, 195, 1},
    {0x0183, 0x0185, -1, 2},     {0x0188, 0x0188, -1, 1},
    {0x018c, 0x018c, -1, 1},     {0x0192, 0x0192, -1, 1},
    {0x0195, 0x0195, 97, 1},     {0x0199, 0x0199, -1, 1},
    {0x019a, 0x019a, 163, 1},    {0x019b, 0x019b, 42561, 1},
    {0x019e, 0x019e, 130, 1},    {0x01a1, 0x01a5, -1, 2},
    {0x01a8, 0x01a8, -1, 1},     {0x01ad, 0x01ad, -1, 1},
    {0x01b0, 0x01b0, -1, 1},     {0x01b4, 0x01b6, -1, 2},
    {0x01b9, 0x01b9, -1, 1},     {0x01bd, 0x01bd, -1, 1},
    {0x01bf, 0x01bf, 56, 1},     {0x01c5, 0x01c5, -1, 1},
    {0x01c6, 0x01c6, -2, 1},     {0x01c8, 0x01c8, -1, 1},
    {0x01c9, 0x01c9, -2, 1},     {0x01cb, 0x01cb, -1, 1},
    {0x01cc, 0x01cc, -2, 1},     {0x01ce, 0x01dc, -1, 2},
    {0x01dd, 0x01dd, -79, 1},    {0x01df, 0x01ef, -1, 2},
    {0x01f2, 0x01f2, -1, 1},     {0x01f3, 0x01f3, -2, 1},
    {0x01f5, 0x01f5, -1, 1},     {0x01f9, 0x021f, -1, 2},
    {0x0223, 0x0233, -1, 2},     {0x023c, 0x023c, -1, 1},
    {0x023f, 0x0240, 10815, 1},  {0x0242, 0x0242, -1, 1},
    {0x0247, 0x024f, -1, 2},     {0x0250, 0x0250, 10783, 1},
    {0x0251, 0x0251, 10780, 1},  {0x0252, 0x0252, 10782, 1},
    {0x0253, 0x0253, -210, 1},   {0x0254, 0x0254, -206, 1},
    {0x0256, 0x0257, -205, 1},   {0x0259, 0x0259, -202, 1},
    {0x025b, 0x025b, -203, 1},   {0x025c, 0x025c, 42319, 1},
    {0x0260, 0x0260, -205, 1},   {0x0261, 0x0261, 42315, 1},
    {0x0263, 0x0263, -207, 1},   {0x0264, 0x0264, 42343, 1},
    {0x0265, 0x0265, 42280, 1},  {0x0266, 0x0266, 42308, 1},
    {0x0268, 0x0268, -209, 1},   {0x0269, 0x0269, -211, 1},
    {0x026a, 0x026a, 42308, 1},  {0x026b, 0x026b, 10743, 1},
    {0x026c, 0x026c, 42305, 1},  {0x026f, 0x026f, -211, 1},
    {0x0271, 0x0271, 10749, 1},  {0x0272, 0x0272, -213, 1},
    {0x0275, 0x0275, -214, 1},   {0x027d, 0x027d, 10727, 1},
    {0x0280, 0x0280, -218, 1},   {0x0282, 0x0282, 42307, 1},
    {0x0283, 0x0283, -218, 1},   {0x0287, 0x0287, 42282, 1},
    {0x0288, 0x0288, -218, 1},   {0x0289, 0x0289, -69, 1},
    {0x028a, 0x028b, -217, 1},   {0x028c, 0x028c, -71, 1},
    {0x0292, 0x0292, -219, 1},   {0x029d, 0x029d, 42261, 1},
    {0x029e, 0x029e, 42258, 1},  {0x0345, 0x0345, 84, 1},
    {0x0371, 0x0373, -1, 2},     {0x0377, 0x0377, -1, 1},
    {0x037b, 0x037d, 130, 1},    {0x03ac, 0x03ac, -38, 1},
    {0x03ad, 0x03af, -37, 1},    {0x03b1, 0x03c1, -32, 1},
    {0x03c2, 0x03c2, -31, 1},    {0x03c3, 0x03cb, -32, 1},
    {0x03cc, 0x03cc, -64, 1},    {0x03cd, 0x03ce, -63, 1},
    {0x03d0, 0x03d0, -62, 1},    {0x03d1, 0x03d1, -57, 1},
    {0x03d5, 0x03d5, -47, 1},    {0x03d6, 0x03d6, -54, 1},
    {0x03d7, 0x03d7, -8, 1},     {0x03d9, 0x03ef, -1, 2},
    {0x03f0, 0x03f0, -86, 1},    {0x03f1, 0x03f1, -80, 1},
    {0x03f2, 0x03f2, 7, 1},      {0x03f3, 0x03f3, -116, 1},
    {0x03f5, 0x03f5, -96, 1},    {0x03f8, 0x03f8, -1, 1},
    {0x03fb, 0x03fb, -1, 1},     {0x0430, 0x044f, -32, 1},
    {0x0450, 0x045f, -80, 1},    {0x0461, 0x0481, -1, 2},
    {0x048b, 0x04bf, -1, 2},     {0x04c2, 0x04ce, -1, 2},
    {0x04cf, 0x04cf, -15, 1},    {0x04d1, 0x052f, -1, 2},
    {0x0561, 0x0586, -48, 1},    {0x10d0, 0x10fa, 3008, 1},
    {0x10fd, 0x10ff, 3008, 1},   {0x13f8, 0x13fd, -8, 1},
    {0x1c80, 0x1c80, -6254, 1},  {0x1c81, 0x1c81, -6253, 1},
    {0x1c82, 0x1c82, -6244, 1},  {0x1c83, 0x1c84, -6242, 1},
    {0x1c85, 0x1c85, -6243, 1},  {0x1c86, 0x1c86, -6236, 1},
    {0x1c87, 0x1c87, -6181, 1},  {0x1c88, 0x1c88, 35266, 1},
    {0x1c8a, 0x1c8a, -1, 1},     {0x1d79, 0x1d79, 35332, 1},
    {0x1d7d, 0x1d7d, 3814, 1},   {0x1d8e, 0x1d8e, 35384, 1},
    {0x1e01, 0x1e95, -1, 2},     {0x1e9b, 0x1e9b, -59, 1},
    {0x1ea1, 0x1eff, -1, 2},     {0x1f00, 0x1f07, 8, 1},
    {0x1f10, 0x1f15, 8, 1},      {0x1f20, 0x1f27, 8, 1},
    {0x1f30, 0x1f37, 8, 1},      {0x1f40, 0x1f45, 8, 1},
    {0x1f51, 0x1f57, 8, 2},      {0x1f60, 0x1f67, 8, 1},
    {0x1f70, 0x1f71, 74, 1},     {0x1f72, 0x1f75, 86, 1},
    {0x1f76, 0x1f77, 100, 1},    {0x1f78, 0x1f79, 128, 1},
    {0x1f7a, 0x1f7b, 112, 1},    {0x1f7c, 0x1f7d, 126, 1},
    {0x1fb0, 0x1fb1, 8, 1},      {0x1fbe, 0x1fbe, -7205, 1},
    {0x1fd0, 0x1fd1, 8, 1},      {0x1fe0, 0x1fe1, 8, 1},
    {0x1fe5, 0x1fe5, 7, 1},      {0x214e, 0x214e, -28, 1},
    {0x2170, 0x217f, -16, 1},    {0x2184, 0x2184, -1, 1},
    {0x24d0, 0x24e9, -26, 1},    {0x2c30, 0x2c5f, -48, 1},
    {0x2c61, 0x2c61, -1, 1},     {0x2c65, 0x2c65, -10795, 1},
    {0x2c66, 0x2c66, -10792, 1}, {0x2c68, 0x2c6c, -1, 2},
    {0x2c73, 0x2c73, -1, 1},     {0x2c76, 0x2c76, -1, 1},
    {0x2c81, 0x2ce3, -1, 2},     {0x2cec, 0x2cee, -1, 2},
    {0x2cf3, 0x2cf3, -1, 1},     {0x2d00, 0x2d25, -7264, 1},
    {0x2d27, 0x2d27, -7264, 1},  {0x2d2d, 0x2d2d, -7264, 1},
    {0xa641, 0xa66d, -1, 2},     {0xa681, 0xa69b, -1, 2},
    {0xa723, 0xa72f, -1, 2},     {0xa733, 0xa76f, -1, 2},
    {0xa77a, 0xa77c, -1, 2},     {0xa77f, 0xa787, -1, 2},
    {0xa78c, 0xa78c, -1, 1},     {0xa791, 0xa793, -1, 2},
    {0xa794, 0xa794, 48, 1},     {0xa797, 0xa7a9, -1, 2},
    {0xa7b5, 0xa7c3, -1, 2},     {0xa7c8, 0xa7ca, -1, 2},
    {0xa7cd, 0xa7db, -1, 2},     {0xa7f6, 0xa7f6, -1, 1},
    {0xab53, 0xab53, -928, 1},   {0xab70, 0xabbf, -38864, 1},
    {0xff41, 0xff5a, -32, 1},    {0x10428, 0x1044f, -40, 1},
    {0x104d8, 0x104fb, -40, 1},  {0x10597, 0x105a1, -39, 1},
    {0x105a3, 0x105b1, -39, 1},  {0x105b3, 0x105b9, -39, 1},
    {0x105bb, 0x105bc, -39, 1},  {0x10cc0, 0x10cf2, -64, 1},
    {0x10d70, 0x10d85, -32, 1},  {0x118c0, 0x118df, -32, 1},
    {0x16e60, 0x16e7f, -32, 1},  {0x16ebb, 0x16ed3, -27, 1},
    {0x1e922, 0x1e943, -34, 1},
};

struct UppercaseExpansion {
    uint32_t source;
    uint32_t mapping[3];
};

static const UppercaseExpansion kUppercaseExpansions[] = {
    {0x00df, {0x0053, 0x0053, 0x0000}}, {0x0149, {0x02bc, 0x004e, 0x0000}},
    {0x01f0, {0x004a, 0x030c, 0x0000}}, {0x0390, {0x0399, 0x0308, 0x0301}},
    {0x03b0, {0x03a5, 0x0308, 0x0301}}, {0x0587, {0x0535, 0x0552, 0x0000}},
    {0x1e96, {0x0048, 0x0331, 0x0000}}, {0x1e97, {0x0054, 0x0308, 0x0000}},
    {0x1e98, {0x0057, 0x030a, 0x0000}}, {0x1e99, {0x0059, 0x030a, 0x0000}},
    {0x1e9a, {0x0041, 0x02be, 0x0000}}, {0x1f50, {0x03a5, 0x0313, 0x0000}},
    {0x1f52, {0x03a5, 0x0313, 0x0300}}, {0x1f54, {0x03a5, 0x0313, 0x0301}},
    {0x1f56, {0x03a5, 0x0313, 0x0342}}, {0x1f80, {0x1f08, 0x0399, 0x0000}},
    {0x1f81, {0x1f09, 0x0399, 0x0000}}, {0x1f82, {0x1f0a, 0x0399, 0x0000}},
    {0x1f83, {0x1f0b, 0x0399, 0x0000}}, {0x1f84, {0x1f0c, 0x0399, 0x0000}},
    {0x1f85, {0x1f0d, 0x0399, 0x0000}}, {0x1f86, {0x1f0e, 0x0399, 0x0000}},
    {0x1f87, {0x1f0f, 0x0399, 0x0000}}, {0x1f88, {0x1f08, 0x0399, 0x0000}},
    {0x1f89, {0x1f09, 0x0399, 0x0000}}, {0x1f8a, {0x1f0a, 0x0399, 0x0000}},
    {0x1f8b, {0x1f0b, 0x0399, 0x0000}}, {0x1f8c, {0x1f0c, 0x0399, 0x0000}},
    {0x1f8d, {0x1f0d, 0x0399, 0x0000}}, {0x1f8e, {0x1f0e, 0x0399, 0x0000}},
    {0x1f8f, {0x1f0f, 0x0399, 0x0000}}, {0x1f90, {0x1f28, 0x0399, 0x0000}},
    {0x1f91, {0x1f29, 0x0399, 0x0000}}, {0x1f92, {0x1f2a, 0x0399, 0x0000}},
    {0x1f93, {0x1f2b, 0x0399, 0x0000}}, {0x1f94, {0x1f2c, 0x0399, 0x0000}},
    {0x1f95, {0x1f2d, 0x0399, 0x0000}}, {0x1f96, {0x1f2e, 0x0399, 0x0000}},
    {0x1f97, {0x1f2f, 0x0399, 0x0000}}, {0x1f98, {0x1f28, 0x0399, 0x0000}},
    {0x1f99, {0x1f29, 0x0399, 0x0000}}, {0x1f9a, {0x1f2a, 0x0399, 0x0000}},
    {0x1f9b, {0x1f2b, 0x0399, 0x0000}}, {0x1f9c, {0x1f2c, 0x0399, 0x0000}},
    {0x1f9d, {0x1f2d, 0x0399, 0x0000}}, {0x1f9e, {0x1f2e, 0x0399, 0x0000}},
    {0x1f9f, {0x1f2f, 0x0399, 0x0000}}, {0x1fa0, {0x1f68, 0x0399, 0x0000}},
    {0x1fa1, {0x1f69, 0x0399, 0x0000}}, {0x1fa2, {0x1f6a, 0x0399, 0x0000}},
    {0x1fa3, {0x1f6b, 0x0399, 0x0000}}, {0x1fa4, {0x1f6c, 0x0399, 0x0000}},
    {0x1fa5, {0x1f6d, 0x0399, 0x0000}}, {0x1fa6, {0x1f6e, 0x0399, 0x0000}},
    {0x1fa7, {0x1f6f, 0x0399, 0x0000}}, {0x1fa8, {0x1f68, 0x0399, 0x0000}},
    {0x1fa9, {0x1f69, 0x0399, 0x0000}}, {0x1faa, {0x1f6a, 0x0399, 0x0000}},
    {0x1fab, {0x1f6b, 0x0399, 0x0000}}, {0x1fac, {0x1f6c, 0x0399, 0x0000}},
    {0x1fad, {0x1f6d, 0x0399, 0x0000}}, {0x1fae, {0x1f6e, 0x0399, 0x0000}},
    {0x1faf, {0x1f6f, 0x0399, 0x0000}}, {0x1fb2, {0x1fba, 0x0399, 0x0000}},
    {0x1fb3, {0x0391, 0x0399, 0x0000}}, {0x1fb4, {0x0386, 0x0399, 0x0000}},
    {0x1fb6, {0x0391, 0x0342, 0x0000}}, {0x1fb7, {0x0391, 0x0342, 0x0399}},
    {0x1fbc, {0x0391, 0x0399, 0x0000}}, {0x1fc2, {0x1fca, 0x0399, 0x0000}},
    {0x1fc3, {0x0397, 0x0399, 0x0000}}, {0x1fc4, {0x0389, 0x0399, 0x0000}},
    {0x1fc6, {0x0397, 0x0342, 0x0000}}, {0x1fc7, {0x0397, 0x0342, 0x0399}},
    {0x1fcc, {0x0397, 0x0399, 0x0000}}, {0x1fd2, {0x0399, 0x0308, 0x0300}},
    {0x1fd3, {0x0399, 0x0308, 0x0301}}, {0x1fd6, {0x0399, 0x0342, 0x0000}},
    {0x1fd7, {0x0399, 0x0308, 0x0342}}, {0x1fe2, {0x03a5, 0x0308, 0x0300}},
    {0x1fe3, {0x03a5, 0x0308, 0x0301}}, {0x1fe4, {0x03a1, 0x0313, 0x0000}},
    {0x1fe6, {0x03a5, 0x0342, 0x0000}}, {0x1fe7, {0x03a5, 0x0308, 0x0342}},
    {0x1ff2, {0x1ffa, 0x0399, 0x0000}}, {0x1ff3, {0x03a9, 0x0399, 0x0000}},
    {0x1ff4, {0x038f, 0x0399, 0x0000}}, {0x1ff6, {0x03a9, 0x0342, 0x0000}},
    {0x1ff7, {0x03a9, 0x0342, 0x0399}}, {0x1ffc, {0x03a9, 0x0399, 0x0000}},
    {0xfb00, {0x0046, 0x0046, 0x0000}}, {0xfb01, {0x0046, 0x0049, 0x0000}},
    {0xfb02, {0x0046, 0x004c, 0x0000}}, {0xfb03, {0x0046, 0x0046, 0x0049}},
    {0xfb04, {0x0046, 0x0046, 0x004c}}, {0xfb05, {0x0053, 0x0054, 0x0000}},
    {0xfb06, {0x0053, 0x0054, 0x0000}}, {0xfb13, {0x0544, 0x0546, 0x0000}},
    {0xfb14, {0x0544, 0x0535, 0x0000}}, {0xfb15, {0x0544, 0x053b, 0x0000}},
    {0xfb16, {0x054e, 0x0546, 0x0000}}, {0xfb17, {0x0544, 0x053d, 0x0000}},
};

int CharUpper(uint32_t c, uint32_t out[3]) {
    if (c < 0x80) {
        out[0] = c >= 'a' && c <= 'z' ? c - 0x20 : c;
        return 1;
    }
    int lo = 0;
    int hi = dimofi(kUppercaseExpansions);
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        const auto& expansion = kUppercaseExpansions[mid];
        if (c < expansion.source) {
            hi = mid;
        } else if (c > expansion.source) {
            lo = mid + 1;
        } else {
            memcpy(out, expansion.mapping, sizeof(expansion.mapping));
            return out[2] == 0 ? 2 : 3;
        }
    }
    out[0] = MapSimpleCase(c, kUppercaseRanges, dimofi(kUppercaseRanges));
    return 1;
}

// clip_offset_left: into the string, then back to a character boundary.
int Utf8ClipLeft(Str s, int off) {
    if (off > len(s)) {
        off = len(s);
    }
    if (off < 0) {
        off = 0;
    }
    while (off > 0 && off < len(s) && ((uint8_t)s.s[off] & 0xC0) == 0x80) {
        off--;
    }
    return off;
}

// Rust stops after 128 characters in each direction; a word longer than that
// is a wall of text, not something a double click should sweep up.
static const int kWordScanMax = 128;

int TextOffsetBesideText(Str text, int offset) {
    offset = Utf8ClipLeft(text, offset);
    if (offset < len(text)) {
        uint32_t c = 0;
        Utf8At(text, offset, &c);
        CharKind kind = CharKindOf(c);
        if (kind != CharKind::Whitespace && kind != CharKind::Newline) {
            return offset;
        }
    }
    int last = -1;
    int i = offset;
    while (i > 0) {
        int prev = Utf8Prev(text, i);
        uint32_t c = 0;
        Utf8At(text, prev, &c);
        CharKind kind = CharKindOf(c);
        if (kind == CharKind::Whitespace || kind == CharKind::Newline) {
            break;
        }
        if (last < 0) last = prev;
        if (kind == CharKind::Word) return prev;
        i = prev;
    }
    return last >= 0 ? last : offset;
}

bool TextWordRangeAt(Str s, int off, int* outA, int* outB) {
    if (!s.s || len(s) <= 0) {
        return false;
    }
    off = Utf8ClipLeft(s, off);
    bool atEnd = off == len(s);
    // The caret after the last character selects the word that ends there.
    if (atEnd) off = Utf8Prev(s, off);
    uint32_t c = 0;
    int clen = Utf8At(s, off, &c);
    CharKind kind = CharKindOf(c);
    if (atEnd && kind == CharKind::Newline) return false;
    bool joins = kind == CharKind::Word || kind == CharKind::Whitespace;
    int a = off;
    int b = off + clen;
    for (int i = 0; joins && a > 0 && i < kWordScanMax; i++) {
        int prev = Utf8Prev(s, a);
        uint32_t pc = 0;
        Utf8At(s, prev, &pc);
        if (CharKindOf(pc) != kind) {
            break;
        }
        a = prev;
    }
    for (int i = 0; joins && b < len(s) && i < kWordScanMax; i++) {
        uint32_t nc = 0;
        int nlen = Utf8At(s, b, &nc);
        if (CharKindOf(nc) != kind) {
            break;
        }
        b += nlen;
    }
    *outA = a;
    *outB = b;
    return true;
}

bool TextExtendsWord(uint32_t code) {
    return WordCategoryOf(code) == WordCategory::Extend;
}

bool TextIsIdentifierWord(uint32_t code) {
    return BoundaryRangeAt(kIdentifierWordRanges, code) != nullptr;
}

bool TextIdentifierWordRangeAt(Str text, int offset, int* start, int* end) {
    int clipped = Utf8ClipLeft(text, offset);
    int a = clipped;
    int b = clipped;
    uint32_t code = 0;
    while (a > 0) {
        int previous = Utf8Prev(text, a);
        Utf8At(text, previous, &code);
        if (!BoundaryRangeAt(kIdentifierWordRanges, code)) break;
        a = previous;
    }
    while (b < len(text)) {
        int count = Utf8At(text, b, &code);
        if (count <= 0 || !BoundaryRangeAt(kIdentifierWordRanges, code)) break;
        b += count;
    }
    if (a == b) return false;
    *start = a;
    *end = b;
    return true;
}

void TextLineRangeAt(Str s, int off, int* outA, int* outB) {
    *outA = 0;
    *outB = 0;
    if (!s.s || len(s) <= 0) {
        return;
    }
    off = Utf8ClipLeft(s, off);
    int a = 0;
    for (int i = off - 1; i >= 0; i--) {
        if (s.s[i] == '\n') {
            a = i + 1;
            break;
        }
    }
    int b = len(s);
    for (int i = off; i < len(s); i++) {
        if (s.s[i] == '\n') {
            b = i;
            break;
        }
    }
    // A CRLF line ends before its `\r`, as a word selection treats it as a
    // break.
    if (b > a && s.s[b - 1] == '\r') b--;
    *outA = a;
    *outB = b;
}

} // namespace gpui
