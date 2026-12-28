#include "base/regex.h"

#include <cstdint>
#include <cstring>

#include "base/text_boundary.h"

namespace gpui {

// ─── characters ───────────────────────────────────────────────────────────

struct RegexRange {
    uint32_t lo;
    uint32_t hi;
};

template <int N>
static bool RegexRangesHave(const RegexRange (&ranges)[N], uint32_t c) {
    int lo = 0;
    int hi = N;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (c > ranges[mid].hi) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo < N && c >= ranges[lo].lo;
}

// Decimal_Number: every one of them comes in runs of ten, by first digit.
static const uint32_t kDigitRuns[] = {
    0x30,    0x660,   0x6F0,   0x7C0,   0x966,   0x9E6,   0xA66,   0xAE6,
    0xB66,   0xBE6,   0xC66,   0xCE6,   0xD66,   0xDE6,   0xE50,   0xED0,
    0xF20,   0x1040,  0x1090,  0x17E0,  0x1810,  0x1946,  0x19D0,  0x1A80,
    0x1A90,  0x1B50,  0x1BB0,  0x1C40,  0x1C50,  0xA620,  0xA8D0,  0xA900,
    0xA9D0,  0xA9F0,  0xAA50,  0xABF0,  0xFF10,  0x104A0, 0x10D30, 0x10D40,
    0x11066, 0x110F0, 0x11136, 0x111D0, 0x112F0, 0x11450, 0x114D0, 0x11650,
    0x116C0, 0x116D0, 0x116DA, 0x11730, 0x118E0, 0x11950, 0x11BF0, 0x11C50,
    0x11D50, 0x11DA0, 0x11DE0, 0x11F50, 0x16130, 0x16A60, 0x16AC0, 0x16B50,
    0x16D70, 0x1CCF0, 0x1D7CE, 0x1D7D8, 0x1D7E2, 0x1D7EC, 0x1D7F6, 0x1E140,
    0x1E2F0, 0x1E4F0, 0x1E5F1, 0x1E950, 0x1FBF0,
};

static bool RegexIsDigit(uint32_t c) {
    if (c < 0x80) return c >= '0' && c <= '9';
    const int count = (int)(sizeof(kDigitRuns) / sizeof(kDigitRuns[0]));
    int lo = 0;
    int hi = count;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (c >= kDigitRuns[mid] + 10) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo < count && c >= kDigitRuns[lo];
}

// White_Space.
static bool RegexIsSpace(uint32_t c) {
    return (c >= 9 && c <= 13) || c == ' ' || c == 0x85 || c == 0xA0 ||
           c == 0x1680 || (c >= 0x2000 && c <= 0x200A) || c == 0x2028 ||
           c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000;
}

// Other_Number: numbers, but not word characters of \w.
static const RegexRange kOtherNumbers[] = {
    {0xB2, 0xB3},       {0xB9, 0xB9},       {0xBC, 0xBE},
    {0x9F4, 0x9F9},     {0xB72, 0xB77},     {0xBF0, 0xBF2},
    {0xC78, 0xC7E},     {0xD58, 0xD5E},     {0xD70, 0xD78},
    {0xF2A, 0xF33},     {0x1369, 0x137C},   {0x17F0, 0x17F9},
    {0x19DA, 0x19DA},   {0x2070, 0x2070},   {0x2074, 0x2079},
    {0x2080, 0x2089},   {0x2150, 0x215F},   {0x2189, 0x2189},
    {0x2460, 0x249B},   {0x24EA, 0x24FF},   {0x2776, 0x2793},
    {0x2CFD, 0x2CFD},   {0x3192, 0x3195},   {0x3220, 0x3229},
    {0x3248, 0x324F},   {0x3251, 0x325F},   {0x3280, 0x3289},
    {0x32B1, 0x32BF},   {0xA830, 0xA835},   {0x10107, 0x10133},
    {0x10175, 0x10178}, {0x1018A, 0x1018B}, {0x102E1, 0x102FB},
    {0x10320, 0x10323}, {0x10858, 0x1085F}, {0x10879, 0x1087F},
    {0x108A7, 0x108AF}, {0x108FB, 0x108FF}, {0x10916, 0x1091B},
    {0x109BC, 0x109BD}, {0x109C0, 0x109CF}, {0x109D2, 0x109FF},
    {0x10A40, 0x10A48}, {0x10A7D, 0x10A7E}, {0x10A9D, 0x10A9F},
    {0x10AEB, 0x10AEF}, {0x10B58, 0x10B5F}, {0x10B78, 0x10B7F},
    {0x10BA9, 0x10BAF}, {0x10CFA, 0x10CFF}, {0x10E60, 0x10E7E},
    {0x10F1D, 0x10F26}, {0x10F51, 0x10F54}, {0x10FC5, 0x10FCB},
    {0x11052, 0x11065}, {0x111E1, 0x111F4}, {0x1173A, 0x1173B},
    {0x118EA, 0x118F2}, {0x11C5A, 0x11C6C}, {0x11FC0, 0x11FD4},
    {0x16B5B, 0x16B61}, {0x16E80, 0x16E96}, {0x1D2C0, 0x1D2D3},
    {0x1D2E0, 0x1D2F3}, {0x1D360, 0x1D378}, {0x1E8C7, 0x1E8CF},
    {0x1EC71, 0x1ECAB}, {0x1ECAD, 0x1ECAF}, {0x1ECB1, 0x1ECB4},
    {0x1ED01, 0x1ED2D}, {0x1ED2F, 0x1ED3D}, {0x1F100, 0x1F10C},
};

static const RegexRange kLetterNumbers[] = {
    {0x16EE, 0x16F0},   {0x2160, 0x2182},   {0x2185, 0x2188},
    {0x3007, 0x3007},   {0x3021, 0x3029},   {0x3038, 0x303A},
    {0xA6E6, 0xA6EF},   {0x10140, 0x10174}, {0x10341, 0x10341},
    {0x1034A, 0x1034A}, {0x103D1, 0x103D5}, {0x12400, 0x1246E},
};

// Connector_Punctuation, Join_Control and Enclosing_Mark, which are word
// characters of \w but neither letters, numbers nor nonspacing marks.
static const RegexRange kOtherWord[] = {
    {0x488, 0x489},   {0x200C, 0x200D}, {0x203F, 0x2040}, {0x2054, 0x2054},
    {0x20DD, 0x20E0}, {0x20E2, 0x20E4}, {0xA670, 0xA672}, {0xFE33, 0xFE34},
    {0xFE4D, 0xFE4F}, {0xFF3F, 0xFF3F},
};

// \w: Alphabetic, marks, decimal digits, connectors and join controls.
static bool RegexIsWord(uint32_t c) {
    if (c < 0x80) {
        return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
               (c >= 'a' && c <= 'z') || c == '_';
    }
    if (TextIsIdentifierWord(c)) return !RegexRangesHave(kOtherNumbers, c);
    return RegexRangesHave(kOtherWord, c);
}

static bool RegexIsLetter(uint32_t c) {
    if (c < 0x80) return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
    if (!TextIsIdentifierWord(c) || RegexIsDigit(c)) return false;
    // Alphabetic symbols, such as the circled and the squared letters.
    if ((c >= 0x24B6 && c <= 0x24E9) || (c >= 0x1F130 && c <= 0x1F189)) {
        return false;
    }
    if (RegexRangesHave(kOtherNumbers, c) ||
        RegexRangesHave(kLetterNumbers, c)) {
        return false;
    }
    // The half-width voiced marks are letters that extend a word.
    return !TextExtendsWord(c) || c == 0xFF9E || c == 0xFF9F;
}

static const RegexRange kHan[] = {
    {0x2E80, 0x2E99},   {0x2E9B, 0x2EF3},   {0x2F00, 0x2FD5},
    {0x3005, 0x3005},   {0x3007, 0x3007},   {0x3021, 0x3029},
    {0x3038, 0x303B},   {0x3400, 0x4DBF},   {0x4E00, 0x9FFF},
    {0xF900, 0xFA6D},   {0xFA70, 0xFAD9},   {0x16FE2, 0x16FE3},
    {0x16FF0, 0x16FF6}, {0x20000, 0x2A6DF}, {0x2A700, 0x2EE5D},
    {0x2F800, 0x2FA1D}, {0x30000, 0x33479},
};
static const RegexRange kHiragana[] = {
    {0x3041, 0x3096},   {0x309D, 0x309F},   {0x1B001, 0x1B11F},
    {0x1B132, 0x1B132}, {0x1B150, 0x1B152}, {0x1F200, 0x1F200},
};
static const RegexRange kKatakana[] = {
    {0x30A1, 0x30FA},   {0x30FD, 0x30FF},   {0x31F0, 0x31FF},
    {0x32D0, 0x32FE},   {0x3300, 0x3357},   {0xFF66, 0xFF6F},
    {0xFF71, 0xFF9D},   {0x1AFF0, 0x1AFF3}, {0x1AFF5, 0x1AFFB},
    {0x1AFFD, 0x1AFFE}, {0x1B000, 0x1B000}, {0x1B120, 0x1B122},
    {0x1B155, 0x1B155}, {0x1B164, 0x1B167},
};
static const RegexRange kHangul[] = {
    {0x1100, 0x11FF}, {0x302E, 0x302F}, {0x3131, 0x318E}, {0x3200, 0x321E},
    {0x3260, 0x327E}, {0xA960, 0xA97C}, {0xAC00, 0xD7A3}, {0xD7B0, 0xD7C6},
    {0xD7CB, 0xD7FB}, {0xFFA0, 0xFFBE}, {0xFFC2, 0xFFC7}, {0xFFCA, 0xFFCF},
    {0xFFD2, 0xFFD7}, {0xFFDA, 0xFFDC},
};
static const RegexRange kCyrillic[] = {
    {0x400, 0x484},     {0x487, 0x52F},     {0x1C80, 0x1C8A}, {0x1D2B, 0x1D2B},
    {0x1D78, 0x1D78},   {0x2DE0, 0x2DFF},   {0xA640, 0xA69F}, {0xFE2E, 0xFE2F},
    {0x1E030, 0x1E06D}, {0x1E08F, 0x1E08F},
};
static const RegexRange kGreek[] = {
    {0x370, 0x373},     {0x375, 0x377},     {0x37A, 0x37D},
    {0x37F, 0x37F},     {0x384, 0x384},     {0x386, 0x386},
    {0x388, 0x38A},     {0x38C, 0x38C},     {0x38E, 0x3A1},
    {0x3A3, 0x3E1},     {0x3F0, 0x3FF},     {0x1D26, 0x1D2A},
    {0x1D5D, 0x1D61},   {0x1D66, 0x1D6A},   {0x1DBF, 0x1DBF},
    {0x1F00, 0x1F15},   {0x1F18, 0x1F1D},   {0x1F20, 0x1F45},
    {0x1F48, 0x1F4D},   {0x1F50, 0x1F57},   {0x1F59, 0x1F59},
    {0x1F5B, 0x1F5B},   {0x1F5D, 0x1F5D},   {0x1F5F, 0x1F7D},
    {0x1F80, 0x1FB4},   {0x1FB6, 0x1FC4},   {0x1FC6, 0x1FD3},
    {0x1FD6, 0x1FDB},   {0x1FDD, 0x1FEF},   {0x1FF2, 0x1FF4},
    {0x1FF6, 0x1FFE},   {0x2126, 0x2126},   {0xAB65, 0xAB65},
    {0x10140, 0x1018E}, {0x101A0, 0x101A0}, {0x1D200, 0x1D245},
};
static const RegexRange kLatin[] = {
    {0x41, 0x5A},       {0x61, 0x7A},       {0xAA, 0xAA},
    {0xBA, 0xBA},       {0xC0, 0xD6},       {0xD8, 0xF6},
    {0xF8, 0x2B8},      {0x2E0, 0x2E4},     {0x1D00, 0x1D25},
    {0x1D2C, 0x1D5C},   {0x1D62, 0x1D65},   {0x1D6B, 0x1D77},
    {0x1D79, 0x1DBE},   {0x1E00, 0x1EFF},   {0x2071, 0x2071},
    {0x207F, 0x207F},   {0x2090, 0x209C},   {0x212A, 0x212B},
    {0x2132, 0x2132},   {0x214E, 0x214E},   {0x2160, 0x2188},
    {0x2C60, 0x2C7F},   {0xA722, 0xA787},   {0xA78B, 0xA7DC},
    {0xA7F1, 0xA7FF},   {0xAB30, 0xAB5A},   {0xAB5C, 0xAB64},
    {0xAB66, 0xAB69},   {0xFB00, 0xFB06},   {0xFF21, 0xFF3A},
    {0xFF41, 0xFF5A},   {0x10780, 0x10785}, {0x10787, 0x107B0},
    {0x107B2, 0x107BA}, {0x1DF00, 0x1DF1E}, {0x1DF25, 0x1DF2A},
};

// One key for the characters that are the same without their case.
static uint32_t RegexFold(uint32_t c, bool unicode) {
    if (c < 0x80) return c >= 'A' && c <= 'Z' ? c + 32 : c;
    if (!unicode) return c;
    if (c == 0x212A) return 'k';
    if (c == 0x212B) return 0xE5;
    if (c == 0x2126) return 0x3C9;
    uint32_t upper[3] = {};
    if (CharUpper(c, upper) == 1) c = upper[0];
    return CharLowerSimple(c);
}

// ─── classes ──────────────────────────────────────────────────────────────

// What a leaf of a class matches, besides a range.
enum class RegexProp : uint8_t {
    None,
    // The Perl classes, in Unicode.
    Digit,
    Space,
    Word,
    // [:name:], in ASCII.
    Alnum,
    Alpha,
    Ascii,
    Blank,
    Cntrl,
    AsciiDigit,
    Graph,
    Lower,
    Print,
    Punct,
    AsciiSpace,
    Upper,
    AsciiWord,
    XDigit,
    // \p{..}
    Any,
    Letter,
    Uppercase,
    Lowercase,
    Mark,
    Number,
    LetterNumber,
    OtherNumber,
    Han,
    Hiragana,
    Katakana,
    Hangul,
    Cyrillic,
    Greek,
    Latin,
};

struct RegexPropName {
    const char* name;
    RegexProp prop;
};

static const RegexPropName kPosixNames[] = {
    {"alnum", RegexProp::Alnum},      {"alpha", RegexProp::Alpha},
    {"ascii", RegexProp::Ascii},      {"blank", RegexProp::Blank},
    {"cntrl", RegexProp::Cntrl},      {"digit", RegexProp::AsciiDigit},
    {"graph", RegexProp::Graph},      {"lower", RegexProp::Lower},
    {"print", RegexProp::Print},      {"punct", RegexProp::Punct},
    {"space", RegexProp::AsciiSpace}, {"upper", RegexProp::Upper},
    {"word", RegexProp::AsciiWord},   {"xdigit", RegexProp::XDigit},
};

// Compared without case, spaces, '-' and '_', as Unicode names are.
static const RegexPropName kUnicodeNames[] = {
    {"any", RegexProp::Any},
    {"ascii", RegexProp::Ascii},
    {"l", RegexProp::Letter},
    {"letter", RegexProp::Letter},
    {"lu", RegexProp::Uppercase},
    {"uppercaseletter", RegexProp::Uppercase},
    {"uppercase", RegexProp::Uppercase},
    {"ll", RegexProp::Lowercase},
    {"lowercaseletter", RegexProp::Lowercase},
    {"lowercase", RegexProp::Lowercase},
    {"m", RegexProp::Mark},
    {"mark", RegexProp::Mark},
    {"n", RegexProp::Number},
    {"number", RegexProp::Number},
    {"nd", RegexProp::Digit},
    {"decimalnumber", RegexProp::Digit},
    {"nl", RegexProp::LetterNumber},
    {"letternumber", RegexProp::LetterNumber},
    {"no", RegexProp::OtherNumber},
    {"othernumber", RegexProp::OtherNumber},
    {"whitespace", RegexProp::Space},
    {"space", RegexProp::Space},
    {"han", RegexProp::Han},
    {"hani", RegexProp::Han},
    {"hiragana", RegexProp::Hiragana},
    {"hira", RegexProp::Hiragana},
    {"katakana", RegexProp::Katakana},
    {"kana", RegexProp::Katakana},
    {"hangul", RegexProp::Hangul},
    {"hang", RegexProp::Hangul},
    {"cyrillic", RegexProp::Cyrillic},
    {"cyrl", RegexProp::Cyrillic},
    {"greek", RegexProp::Greek},
    {"grek", RegexProp::Greek},
    {"latin", RegexProp::Latin},
    {"latn", RegexProp::Latin},
};

static bool RegexAsciiPropHas(RegexProp prop, uint32_t c) {
    if (c >= 0x80) return false;
    bool lower = c >= 'a' && c <= 'z';
    bool upper = c >= 'A' && c <= 'Z';
    bool digit = c >= '0' && c <= '9';
    switch (prop) {
        case RegexProp::Alnum:
            return lower || upper || digit;
        case RegexProp::Alpha:
            return lower || upper;
        case RegexProp::Ascii:
            return true;
        case RegexProp::Blank:
            return c == ' ' || c == '\t';
        case RegexProp::Cntrl:
            return c < ' ' || c == 0x7F;
        case RegexProp::AsciiDigit:
            return digit;
        case RegexProp::Graph:
            return c > ' ' && c < 0x7F;
        case RegexProp::Lower:
            return lower;
        case RegexProp::Print:
            return c >= ' ' && c < 0x7F;
        case RegexProp::Punct:
            return c > ' ' && c < 0x7F && !lower && !upper && !digit;
        case RegexProp::AsciiSpace:
            return (c >= 9 && c <= 13) || c == ' ';
        case RegexProp::Upper:
            return upper;
        case RegexProp::AsciiWord:
            return lower || upper || digit || c == '_';
        case RegexProp::XDigit:
            return digit || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        default:
            return false;
    }
}

static bool RegexPropHas(RegexProp prop, uint32_t c) {
    switch (prop) {
        case RegexProp::Digit:
            return RegexIsDigit(c);
        case RegexProp::Space:
            return RegexIsSpace(c);
        case RegexProp::Word:
            return RegexIsWord(c);
        case RegexProp::Any:
            return true;
        case RegexProp::Letter:
            return RegexIsLetter(c);
        case RegexProp::Uppercase:
            return RegexIsLetter(c) && CharLowerSimple(c) != c;
        case RegexProp::Lowercase: {
            uint32_t upper[3] = {};
            return RegexIsLetter(c) &&
                   (CharUpper(c, upper) != 1 || upper[0] != c);
        }
        case RegexProp::Mark:
            return c != 0x200C && c != 0xFF9E && c != 0xFF9F &&
                   !(c >= 0x1F3FB && c <= 0x1F3FF) && TextExtendsWord(c);
        case RegexProp::Number:
            return RegexIsDigit(c) || RegexRangesHave(kLetterNumbers, c) ||
                   RegexRangesHave(kOtherNumbers, c);
        case RegexProp::LetterNumber:
            return RegexRangesHave(kLetterNumbers, c);
        case RegexProp::OtherNumber:
            return RegexRangesHave(kOtherNumbers, c);
        case RegexProp::Han:
            return RegexRangesHave(kHan, c);
        case RegexProp::Hiragana:
            return RegexRangesHave(kHiragana, c);
        case RegexProp::Katakana:
            return RegexRangesHave(kKatakana, c);
        case RegexProp::Hangul:
            return RegexRangesHave(kHangul, c);
        case RegexProp::Cyrillic:
            return RegexRangesHave(kCyrillic, c);
        case RegexProp::Greek:
            return RegexRangesHave(kGreek, c);
        case RegexProp::Latin:
            return RegexRangesHave(kLatin, c);
        default:
            return RegexAsciiPropHas(prop, c);
    }
}

enum class RegexSetKind : uint8_t {
    Range,
    Prop,
    // The items are linked from a, by next.
    Union,
    Not,
    And,
    Sub,
    Xor,
};

struct RegexSet {
    RegexSetKind kind = RegexSetKind::Range;
    RegexProp prop = RegexProp::None;
    // The leaf matches without case.
    bool fold = false;
    bool unicode = true;
    uint32_t lo = 0;
    uint32_t hi = 0;
    RegexSet* a = nullptr;
    RegexSet* b = nullptr;
    RegexSet* next = nullptr;
};

static bool RegexLeafHas(const RegexSet* set, uint32_t c) {
    if (set->kind == RegexSetKind::Range) return c >= set->lo && c <= set->hi;
    return RegexPropHas(set->prop, c);
}

static bool RegexSetHas(const RegexSet* set, uint32_t c) {
    switch (set->kind) {
        case RegexSetKind::Range:
        case RegexSetKind::Prop: {
            if (RegexLeafHas(set, c)) return true;
            if (!set->fold) return false;
            uint32_t key = RegexFold(c, set->unicode);
            if (RegexLeafHas(set, key)) return true;
            if (key < 0x80) {
                return key >= 'a' && key <= 'z' && RegexLeafHas(set, key - 32);
            }
            if (!set->unicode) return false;
            uint32_t upper[3] = {};
            return CharUpper(key, upper) == 1 && RegexLeafHas(set, upper[0]);
        }
        case RegexSetKind::Union:
            for (const RegexSet* it = set->a; it; it = it->next) {
                if (RegexSetHas(it, c)) return true;
            }
            return false;
        case RegexSetKind::Not:
            return !RegexSetHas(set->a, c);
        case RegexSetKind::And:
            return RegexSetHas(set->a, c) && RegexSetHas(set->b, c);
        case RegexSetKind::Sub:
            return RegexSetHas(set->a, c) && !RegexSetHas(set->b, c);
        case RegexSetKind::Xor:
            return RegexSetHas(set->a, c) != RegexSetHas(set->b, c);
    }
    return false;
}

// ─── the syntax tree ──────────────────────────────────────────────────────

enum class RegexLook : uint8_t {
    Start,
    End,
    StartLF,
    EndLF,
    StartCRLF,
    EndCRLF,
    Word,
    NotWord,
    WordStart,
    WordEnd,
    WordStartHalf,
    WordEndHalf,
};

enum class RegexNodeKind : uint8_t {
    Empty,
    // (?i) without a group, which nothing can repeat.
    Flags,
    Char,
    Set,
    Look,
    Concat,
    Alternate,
    Repeat,
};

struct RegexNode {
    RegexNodeKind kind = RegexNodeKind::Empty;
    RegexLook look = RegexLook::Start;
    bool fold = false;
    bool unicode = true;
    bool greedy = true;
    uint32_t c = 0;
    uint32_t min = 0;
    // UINT32_MAX is no limit.
    uint32_t max = 0;
    RegexSet* set = nullptr;
    // The parts of a Concat or an Alternate are linked by next. A Repeat
    // has one.
    RegexNode* child = nullptr;
    RegexNode* next = nullptr;
    // A capturing group, numbered from 1. 0 is not one.
    int capture = 0;
};

struct RegexFlags {
    bool i = false;
    bool m = false;
    bool s = false;
    bool U = false;
    bool u = true;
    bool x = false;
    bool R = false;
};

// regex_syntax::ast::parse::Parser's default nest limit.
static constexpr int kRegexNestLimit = 250;

struct RegexGroupName {
    Str name;
    int index = 0;
    RegexGroupName* next = nullptr;
};

struct RegexParser {
    Arena* a = nullptr;
    Str text;
    int at = 0;
    int depth = 0;
    bool failed = false;
    RegexFlags flags;
    RegexGroupName* names = nullptr;
    int nGroups = 0;
};

static RegexNode* RegexParseAlternate(RegexParser* ps);

static RegexNode* RegexFail(RegexParser* ps) {
    ps->failed = true;
    return nullptr;
}

static RegexSet* RegexFailSet(RegexParser* ps) {
    ps->failed = true;
    return nullptr;
}

static bool RegexAtEnd(const RegexParser* ps) {
    return ps->at >= len(ps->text);
}

// The character at the cursor, 0 at the end of the pattern.
static uint32_t RegexPeek(const RegexParser* ps) {
    uint32_t c = 0;
    if (RegexAtEnd(ps) || Utf8At(ps->text, ps->at, &c) <= 0) return 0;
    return c;
}

static uint32_t RegexNext(RegexParser* ps) {
    uint32_t c = 0;
    if (RegexAtEnd(ps)) return 0;
    int n = Utf8At(ps->text, ps->at, &c);
    ps->at += n > 0 ? n : 1;
    return c;
}

static bool RegexEat(RegexParser* ps, char c) {
    if (RegexAtEnd(ps) || ps->text.s[ps->at] != c) return false;
    ps->at++;
    return true;
}

// bump_space: with the x flag, spaces and comments are not in the pattern.
static void RegexSkipSpace(RegexParser* ps) {
    if (!ps->flags.x) return;
    while (!RegexAtEnd(ps)) {
        uint32_t c = RegexPeek(ps);
        if (RegexIsSpace(c)) {
            RegexNext(ps);
        } else if (c == '#') {
            while (!RegexAtEnd(ps) && RegexNext(ps) != '\n') {
            }
        } else {
            return;
        }
    }
}

// peek_space: the character after the one at the cursor, past any space.
static uint32_t RegexPeekPastSpace(RegexParser* ps) {
    int at = ps->at;
    RegexNext(ps);
    RegexSkipSpace(ps);
    uint32_t c = RegexPeek(ps);
    ps->at = at;
    return c;
}

static RegexNode* RegexNewNode(RegexParser* ps, RegexNodeKind kind) {
    RegexNode* node = ArenaNew<RegexNode>(ps->a);
    node->kind = kind;
    node->fold = ps->flags.i;
    node->unicode = ps->flags.u;
    return node;
}

static RegexSet* RegexNewSet(RegexParser* ps, RegexSetKind kind) {
    RegexSet* set = ArenaNew<RegexSet>(ps->a);
    set->kind = kind;
    set->fold = ps->flags.i;
    set->unicode = ps->flags.u;
    return set;
}

static RegexSet* RegexNewRange(RegexParser* ps, uint32_t lo, uint32_t hi) {
    RegexSet* set = RegexNewSet(ps, RegexSetKind::Range);
    set->lo = lo;
    set->hi = hi;
    return set;
}

static RegexSet* RegexNegate(RegexParser* ps, RegexSet* set) {
    // Without the u flag it would match bytes that are no character.
    if (!ps->flags.u) return RegexFailSet(ps);
    RegexSet* out = RegexNewSet(ps, RegexSetKind::Not);
    out->a = set;
    return out;
}

static RegexNode* RegexNewSetNode(RegexParser* ps, RegexSet* set) {
    if (!set) return RegexFail(ps);
    RegexNode* node = RegexNewNode(ps, RegexNodeKind::Set);
    node->set = set;
    return node;
}

static RegexNode* RegexNewLook(RegexParser* ps, RegexLook look) {
    RegexNode* node = RegexNewNode(ps, RegexNodeKind::Look);
    node->look = look;
    return node;
}

static int RegexHexValue(uint32_t c) {
    if (c >= '0' && c <= '9') return (int)c - '0';
    if (c >= 'a' && c <= 'f') return (int)c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return (int)c - 'A' + 10;
    return -1;
}

// parse_hex: that many digits, or any number of them in braces.
static bool RegexParseHex(RegexParser* ps, int digits, uint32_t* out) {
    uint32_t value = 0;
    if (RegexEat(ps, '{')) {
        int n = 0;
        while (!RegexAtEnd(ps) && !RegexEat(ps, '}')) {
            int v = RegexHexValue(RegexNext(ps));
            if (v < 0 || value > 0x10FFFF) return false;
            value = value * 16 + (uint32_t)v;
            n++;
        }
        if (n == 0 || ps->text.s[ps->at - 1] != '}') return false;
    } else {
        for (int i = 0; i < digits; i++) {
            int v = RegexHexValue(RegexPeek(ps));
            if (v < 0) return false;
            RegexNext(ps);
            value = value * 16 + (uint32_t)v;
        }
    }
    if (value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF)) return false;
    *out = value;
    return true;
}

static RegexProp RegexFindProp(const RegexPropName* names, int n, Str name) {
    for (int i = 0; i < n; i++) {
        if (StrEq(name, Str(names[i].name))) return names[i].prop;
    }
    return RegexProp::None;
}

// \pL, \p{Greek}, \p{^Greek}, \p{Script=Greek} and \p{Script!=Greek}.
static RegexSet* RegexParseProperty(RegexParser* ps, bool negated) {
    if (!ps->flags.u || RegexAtEnd(ps)) return RegexFailSet(ps);
    char name[40];
    int n = 0;
    if (RegexEat(ps, '{')) {
        if (RegexEat(ps, '^')) negated = !negated;
        bool closed = false;
        while (!RegexAtEnd(ps)) {
            uint32_t c = RegexNext(ps);
            if (c == '}') {
                closed = true;
                break;
            }
            if (c == '=' || c == ':') {
                // The value says it all for the ones there are.
                if (n > 0 && name[n - 1] == '!') negated = !negated;
                n = 0;
                continue;
            }
            if (c == ' ' || c == '-' || c == '_') continue;
            if (c >= 0x80 || n >= (int)sizeof(name)) return RegexFailSet(ps);
            name[n++] = (char)RegexFold(c, false);
        }
        if (!closed) return RegexFailSet(ps);
    } else {
        uint32_t c = RegexNext(ps);
        if (c >= 0x80) return RegexFailSet(ps);
        name[n++] = (char)RegexFold(c, false);
    }
    RegexSet* set = RegexNewSet(ps, RegexSetKind::Prop);
    set->prop = RegexFindProp(
        kUnicodeNames, (int)(sizeof(kUnicodeNames) / sizeof(kUnicodeNames[0])),
        Str(name, n));
    if (set->prop == RegexProp::None) return RegexFailSet(ps);
    return negated ? RegexNegate(ps, set) : set;
}

// The escapes that mean the same in a class and out of one: a character in
// *c, or a set. The cursor is after the backslash.
static bool RegexParseEscape(RegexParser* ps, uint32_t* c, RegexSet** set) {
    *set = nullptr;
    uint32_t e = RegexNext(ps);
    switch (e) {
        case 'n':
            *c = '\n';
            return true;
        case 'r':
            *c = '\r';
            return true;
        case 't':
            *c = '\t';
            return true;
        case 'f':
            *c = 0x0C;
            return true;
        case 'v':
            *c = 0x0B;
            return true;
        case 'a':
            *c = 0x07;
            return true;
        case 'x':
            return RegexParseHex(ps, 2, c);
        case 'u':
            return RegexParseHex(ps, 4, c);
        case 'U':
            return RegexParseHex(ps, 8, c);
        case 'p':
        case 'P':
            *set = RegexParseProperty(ps, e == 'P');
            return *set != nullptr;
        case 'd':
        case 'D':
        case 's':
        case 'S':
        case 'w':
        case 'W': {
            bool u = ps->flags.u;
            RegexSet* out = RegexNewSet(ps, RegexSetKind::Prop);
            out->fold = false;
            if (e == 'd' || e == 'D') {
                out->prop = u ? RegexProp::Digit : RegexProp::AsciiDigit;
            } else if (e == 's' || e == 'S') {
                out->prop = u ? RegexProp::Space : RegexProp::AsciiSpace;
            } else {
                out->prop = u ? RegexProp::Word : RegexProp::AsciiWord;
            }
            *set = e < 'a' ? RegexNegate(ps, out) : out;
            return *set != nullptr;
        }
        default:
            break;
    }
    // is_escapeable_character: other letters and digits are kept for what
    // the syntax may take later, and '<' and '>' are assertions.
    if (e == 0 || e >= 0x80 || RegexAsciiPropHas(RegexProp::Alnum, e) ||
        e == '<' || e == '>') {
        return false;
    }
    *c = e;
    return true;
}

// ─── classes in brackets ──────────────────────────────────────────────────

// [:alpha:] and [:^alpha:]. Null, with the cursor back, when it is not one.
static RegexSet* RegexParsePosix(RegexParser* ps) {
    int at = ps->at;
    if (!RegexEat(ps, '[') || !RegexEat(ps, ':')) {
        ps->at = at;
        return nullptr;
    }
    bool negated = RegexEat(ps, '^');
    int start = ps->at;
    while (!RegexAtEnd(ps) && ps->text.s[ps->at] != ':') ps->at++;
    Str name = Str(ps->text.s + start, ps->at - start);
    RegexProp prop = RegexFindProp(
        kPosixNames, (int)(sizeof(kPosixNames) / sizeof(kPosixNames[0])), name);
    if (prop == RegexProp::None || !RegexEat(ps, ':') || !RegexEat(ps, ']')) {
        ps->at = at;
        return nullptr;
    }
    RegexSet* set = RegexNewSet(ps, RegexSetKind::Prop);
    set->prop = prop;
    return negated ? RegexNegate(ps, set) : set;
}

// One character or escape in a class. *isChar tells which.
static RegexSet* RegexParseSetItem(RegexParser* ps, bool* isChar) {
    uint32_t c = RegexNext(ps);
    RegexSet* set = nullptr;
    if (c == '\\') {
        if (RegexAtEnd(ps) || !RegexParseEscape(ps, &c, &set)) {
            return RegexFailSet(ps);
        }
    }
    *isChar = !set;
    return set ? set : RegexNewRange(ps, c, c);
}

// parse_set_class_range: an item, or two characters with '-' between them.
static RegexSet* RegexParseSetRange(RegexParser* ps) {
    bool isChar = false;
    RegexSet* first = RegexParseSetItem(ps, &isChar);
    if (!first) return nullptr;
    RegexSkipSpace(ps);
    if (RegexAtEnd(ps)) return RegexFailSet(ps);
    if (RegexPeek(ps) != '-') return first;
    uint32_t after = RegexPeekPastSpace(ps);
    if (after == ']' || after == '-') return first;
    RegexNext(ps);
    RegexSkipSpace(ps);
    if (!isChar || RegexAtEnd(ps)) return RegexFailSet(ps);
    RegexSet* last = RegexParseSetItem(ps, &isChar);
    if (!last || !isChar || last->lo < first->lo) return RegexFailSet(ps);
    first->hi = last->lo;
    return first;
}

static bool RegexEatSetOp(RegexParser* ps, RegexSetKind* op) {
    if (ps->at + 1 >= len(ps->text)) return false;
    char c = ps->text.s[ps->at];
    if (c != ps->text.s[ps->at + 1]) return false;
    if (c == '&') {
        *op = RegexSetKind::And;
    } else if (c == '-') {
        *op = RegexSetKind::Sub;
    } else if (c == '~') {
        *op = RegexSetKind::Xor;
    } else {
        return false;
    }
    ps->at += 2;
    return true;
}

// parse_set_class, from the '['. The operators bind the same, to the left,
// and items side by side are one operand.
static RegexSet* RegexParseSet(RegexParser* ps) {
    if (++ps->depth > kRegexNestLimit) return RegexFailSet(ps);
    RegexNext(ps);
    RegexSkipSpace(ps);
    bool negated = RegexEat(ps, '^');
    if (negated) RegexSkipSpace(ps);

    RegexSet* left = nullptr;
    RegexSetKind op = RegexSetKind::Union;
    RegexSet* items = RegexNewSet(ps, RegexSetKind::Union);
    RegexSet** tail = &items->a;
    // Any number of '-' at the start, or else one ']', is the character.
    while (RegexPeek(ps) == '-') {
        RegexNext(ps);
        RegexSkipSpace(ps);
        *tail = RegexNewRange(ps, '-', '-');
        tail = &(*tail)->next;
    }
    if (!items->a && RegexPeek(ps) == ']') {
        RegexNext(ps);
        RegexSkipSpace(ps);
        *tail = RegexNewRange(ps, ']', ']');
        tail = &(*tail)->next;
    }
    for (;;) {
        RegexSkipSpace(ps);
        if (RegexAtEnd(ps)) return RegexFailSet(ps);
        RegexSetKind nextOp = RegexSetKind::Union;
        bool closed = RegexEat(ps, ']');
        if (closed || RegexEatSetOp(ps, &nextOp)) {
            if (left) {
                RegexSet* joined = RegexNewSet(ps, op);
                joined->a = left;
                joined->b = items;
                left = joined;
            } else {
                left = items;
            }
            if (closed) break;
            op = nextOp;
            items = RegexNewSet(ps, RegexSetKind::Union);
            tail = &items->a;
            continue;
        }
        RegexSet* item = nullptr;
        if (RegexPeek(ps) == '[') {
            item = RegexParsePosix(ps);
            if (!item && !ps->failed) item = RegexParseSet(ps);
        } else {
            item = RegexParseSetRange(ps);
        }
        if (!item || ps->failed) return RegexFailSet(ps);
        *tail = item;
        tail = &item->next;
    }
    ps->depth--;
    return negated ? RegexNegate(ps, left) : left;
}

// ─── the rest of the syntax ───────────────────────────────────────────────

// parse_decimal: spaces around it do not count. False when it is too large,
// and *found when there is none.
static bool RegexParseDecimal(RegexParser* ps, bool* found, uint32_t* out) {
    while (!RegexAtEnd(ps) && RegexIsSpace(RegexPeek(ps))) RegexNext(ps);
    uint64_t value = 0;
    *found = false;
    while (!RegexAtEnd(ps)) {
        uint32_t c = RegexPeek(ps);
        if (c < '0' || c > '9') break;
        RegexNext(ps);
        value = value * 10 + (c - '0');
        if (value >= UINT32_MAX) return false;
        *found = true;
    }
    while (!RegexAtEnd(ps) && RegexIsSpace(RegexPeek(ps))) RegexNext(ps);
    *out = (uint32_t)value;
    return true;
}

// {n}, {n,}, {n,m} and {,m}, from after the '{'.
static bool RegexParseCount(RegexParser* ps, uint32_t* min, uint32_t* max) {
    bool found = false;
    if (!RegexParseDecimal(ps, &found, min)) return false;
    bool open = !found;
    if (!found && RegexPeek(ps) != ',') return false;
    *max = *min;
    RegexSkipSpace(ps);
    if (RegexEat(ps, ',')) {
        if (!RegexParseDecimal(ps, &found, max)) return false;
        if (!found) {
            if (open) return false;
            *max = UINT32_MAX;
        }
    }
    RegexSkipSpace(ps);
    return RegexEat(ps, '}') && *min <= *max;
}

// \b{start} and the like, from after the \b. A count, as in \b{2}, is left
// for the repetition.
static bool RegexParseWordLook(RegexParser* ps, RegexLook* look) {
    int at = ps->at;
    if (!RegexEat(ps, '{')) return true;
    RegexSkipSpace(ps);
    int start = ps->at;
    while (!RegexAtEnd(ps)) {
        uint32_t c = RegexPeek(ps);
        if (!RegexAsciiPropHas(RegexProp::Alpha, c) && c != '-') break;
        RegexNext(ps);
    }
    if (ps->at == start) {
        bool any = !RegexAtEnd(ps);
        ps->at = at;
        return any;
    }
    Str name = Str(ps->text.s + start, ps->at - start);
    RegexSkipSpace(ps);
    if (!RegexEat(ps, '}')) return false;
    if (StrEq(name, StrL("start"))) {
        *look = RegexLook::WordStart;
    } else if (StrEq(name, StrL("end"))) {
        *look = RegexLook::WordEnd;
    } else if (StrEq(name, StrL("start-half"))) {
        *look = RegexLook::WordStartHalf;
    } else if (StrEq(name, StrL("end-half"))) {
        *look = RegexLook::WordEndHalf;
    } else {
        return false;
    }
    return true;
}

static RegexNode* RegexParseBackslash(RegexParser* ps) {
    RegexNext(ps);
    uint32_t c = RegexPeek(ps);
    switch (c) {
        case 'A':
            RegexNext(ps);
            return RegexNewLook(ps, RegexLook::Start);
        case 'z':
            RegexNext(ps);
            return RegexNewLook(ps, RegexLook::End);
        case 'B':
            RegexNext(ps);
            return RegexNewLook(ps, RegexLook::NotWord);
        case '<':
            RegexNext(ps);
            return RegexNewLook(ps, RegexLook::WordStart);
        case '>':
            RegexNext(ps);
            return RegexNewLook(ps, RegexLook::WordEnd);
        case 'b': {
            RegexNext(ps);
            RegexLook look = RegexLook::Word;
            if (!RegexParseWordLook(ps, &look)) return RegexFail(ps);
            return RegexNewLook(ps, look);
        }
        default:
            break;
    }
    RegexSet* set = nullptr;
    if (!RegexParseEscape(ps, &c, &set)) return RegexFail(ps);
    if (set) return RegexNewSetNode(ps, set);
    RegexNode* node = RegexNewNode(ps, RegexNodeKind::Char);
    node->c = c;
    return node;
}

static bool* RegexFlagOf(RegexFlags* flags, uint32_t c) {
    switch (c) {
        case 'i':
            return &flags->i;
        case 'm':
            return &flags->m;
        case 's':
            return &flags->s;
        case 'U':
            return &flags->U;
        case 'u':
            return &flags->u;
        case 'x':
            return &flags->x;
        case 'R':
            return &flags->R;
        default:
            return nullptr;
    }
}

static bool RegexParseGroupName(RegexParser* ps) {
    int start = ps->at;
    while (!RegexAtEnd(ps) && RegexPeek(ps) != '>') {
        bool isFirst = ps->at == start;
        uint32_t c = RegexNext(ps);
        if (c == '_' || RegexIsLetter(c)) continue;
        bool rest = RegexIsDigit(c) || c == '.' || c == '[' || c == ']';
        if (isFirst || !rest) return false;
    }
    Str name = Str(ps->text.s + start, ps->at - start);
    if (len(name) == 0 || !RegexEat(ps, '>')) return false;
    for (RegexGroupName* it = ps->names; it; it = it->next) {
        if (StrEq(it->name, name)) return false;
    }
    RegexGroupName* added = ArenaNew<RegexGroupName>(ps->a);
    added->name = name;
    added->next = ps->names;
    ps->names = added;
    return true;
}

// parse_group, from the '('.
static RegexNode* RegexParseGroup(RegexParser* ps) {
    if (++ps->depth > kRegexNestLimit) return RegexFail(ps);
    RegexNext(ps);
    RegexSkipSpace(ps);
    RegexFlags outer = ps->flags;
    bool capturing = true;
    if (RegexEat(ps, '?')) {
        bool named = RegexEat(ps, 'P');
        if (RegexEat(ps, '<')) {
            // Look-behind fails here, as no name starts with '=' or '!'.
            if (!RegexParseGroupName(ps)) return RegexFail(ps);
        } else {
            if (named) return RegexFail(ps);
            capturing = false;
            RegexFlags flags = ps->flags;
            RegexFlags seen;
            seen.u = false;
            bool negated = false;
            bool any = false;
            bool dangling = false;
            for (;;) {
                if (RegexAtEnd(ps)) return RegexFail(ps);
                uint32_t c = RegexNext(ps);
                if (c == ':' || c == ')') {
                    if (dangling) return RegexFail(ps);
                    if (c == ':') break;
                    if (!any) return RegexFail(ps);
                    ps->depth--;
                    ps->flags = flags;
                    return RegexNewNode(ps, RegexNodeKind::Flags);
                }
                if (c == '-') {
                    if (negated) return RegexFail(ps);
                    negated = true;
                    dangling = true;
                    continue;
                }
                bool* flag = RegexFlagOf(&flags, c);
                if (!flag || *RegexFlagOf(&seen, c)) return RegexFail(ps);
                *RegexFlagOf(&seen, c) = true;
                *flag = !negated;
                any = true;
                dangling = false;
            }
            ps->flags = flags;
        }
    }
    // The number is the order of the opening parenthesis, before what is
    // inside it is read.
    int capture = 0;
    if (capturing) {
        capture = ++ps->nGroups;
        if (ps->names && ps->names->index == 0) ps->names->index = capture;
    }
    RegexNode* inner = RegexParseAlternate(ps);
    if (!inner || !RegexEat(ps, ')')) return RegexFail(ps);
    ps->flags = outer;
    ps->depth--;
    // The group is a node of its own, so what is in it can be repeated even
    // when that is nothing but flags.
    RegexNode* group = RegexNewNode(ps, RegexNodeKind::Concat);
    group->child = inner;
    group->capture = capture;
    return group;
}

static RegexNode* RegexParseAtom(RegexParser* ps) {
    uint32_t c = RegexPeek(ps);
    const RegexFlags& f = ps->flags;
    switch (c) {
        case '(':
            return RegexParseGroup(ps);
        case '[': {
            RegexSet* set = RegexParseSet(ps);
            return ps->failed ? nullptr : RegexNewSetNode(ps, set);
        }
        case '\\':
            return RegexParseBackslash(ps);
        case '^':
            RegexNext(ps);
            return RegexNewLook(ps, !f.m  ? RegexLook::Start
                                    : f.R ? RegexLook::StartCRLF
                                          : RegexLook::StartLF);
        case '$':
            RegexNext(ps);
            return RegexNewLook(ps, !f.m  ? RegexLook::End
                                    : f.R ? RegexLook::EndCRLF
                                          : RegexLook::EndLF);
        case '.': {
            RegexNext(ps);
            if (f.s) {
                if (!f.u) return RegexFail(ps);
                return RegexNewSetNode(ps, RegexNewRange(ps, 0, 0x10FFFF));
            }
            RegexSet* breaks = RegexNewSet(ps, RegexSetKind::Union);
            breaks->a = RegexNewRange(ps, '\n', '\n');
            if (f.R) breaks->a->next = RegexNewRange(ps, '\r', '\r');
            return RegexNewSetNode(ps, RegexNegate(ps, breaks));
        }
        default:
            break;
    }
    RegexNode* node = RegexNewNode(ps, RegexNodeKind::Char);
    node->c = RegexNext(ps);
    return node;
}

static RegexNode* RegexParseConcat(RegexParser* ps) {
    RegexNode* concat = RegexNewNode(ps, RegexNodeKind::Concat);
    // Where the last part is linked from, which is what an operator repeats.
    RegexNode** last = nullptr;
    int lastDepth = 0;
    for (;;) {
        RegexSkipSpace(ps);
        if (RegexAtEnd(ps)) return concat;
        uint32_t c = RegexPeek(ps);
        if (c == '|' || c == ')') return concat;
        if (c != '*' && c != '+' && c != '?' && c != '{') {
            RegexNode* atom = RegexParseAtom(ps);
            if (!atom || ps->failed) return RegexFail(ps);
            last = last ? &(*last)->next : &concat->child;
            *last = atom;
            lastDepth = 0;
            continue;
        }
        RegexNext(ps);
        if (!last || (*last)->kind == RegexNodeKind::Flags) {
            return RegexFail(ps);
        }
        if (ps->depth + ++lastDepth > kRegexNestLimit) return RegexFail(ps);
        RegexNode* repeat = RegexNewNode(ps, RegexNodeKind::Repeat);
        repeat->min = c == '+' ? 1 : 0;
        repeat->max = c == '?' ? 1 : UINT32_MAX;
        if (c == '{' && !RegexParseCount(ps, &repeat->min, &repeat->max)) {
            return RegexFail(ps);
        }
        RegexSkipSpace(ps);
        repeat->greedy = !RegexEat(ps, '?');
        if (ps->flags.U) repeat->greedy = !repeat->greedy;
        repeat->child = *last;
        *last = repeat;
    }
}

static RegexNode* RegexParseAlternate(RegexParser* ps) {
    RegexNode* first = RegexParseConcat(ps);
    if (!first || RegexPeek(ps) != '|') return first;
    RegexNode* alternate = RegexNewNode(ps, RegexNodeKind::Alternate);
    alternate->child = first;
    RegexNode* last = first;
    while (RegexEat(ps, '|')) {
        RegexNode* branch = RegexParseConcat(ps);
        if (!branch) return nullptr;
        last->next = branch;
        last = branch;
    }
    return alternate;
}

// ─── the program ──────────────────────────────────────────────────────────

// The crate refuses what takes more than 10 MB to compile. This is about as
// much, and keeps a count such as {9999}{9999} from holding the screen.
static constexpr int kRegexMaxInsts = 100000;

enum class RegexOp : uint8_t {
    Char,
    // The character has the fold key in x.
    Fold,
    // The set at x.
    Set,
    // Go on at x, and at y if that does not match.
    Split,
    Jump,
    Look,
    // Record the position in slot x.
    Save,
    Match,
};

struct RegexInst {
    RegexOp op = RegexOp::Match;
    RegexLook look = RegexLook::Start;
    bool unicode = true;
    int x = 0;
    int y = 0;
};

struct RegexCompiledSet {
    const RegexSet* set = nullptr;
    // The answers for ASCII.
    uint32_t ascii[4] = {};
};

struct RegexThread {
    int pc = 0;
    int start = 0;
};

// The threads at one place in the text, the preferred ones first. seen has
// the stamp for the instructions already followed there.
struct RegexThreads {
    RegexThread* els = nullptr;
    int n = 0;
    uint32_t* seen = nullptr;
    uint32_t stamp = 0;
};

struct Regex {
    Arena* a = nullptr;
    Vec<RegexInst> insts;
    Vec<RegexCompiledSet> sets;
    RegexThreads now;
    RegexThreads then;
    int* stack = nullptr;
    int nGroups = 0;
    RegexGroupName* names = nullptr;
    // Capture scratch, allocated on the first RegexCapturesAt.
    int nSlots = 0;
    int* capNow = nullptr;
    int* capThen = nullptr;
    int* capStackPc = nullptr;
    int* capStackSlots = nullptr;
    int* capCur = nullptr;
    // The bytes a match can start with. Unused while it can be empty.
    uint32_t first[8] = {};
    bool hasFirst = false;
};

struct RegexCompiler {
    Regex* re = nullptr;
    // What was emitted, and the steps that emitted nothing.
    int work = 0;
};

static int RegexEmit(RegexCompiler* cc, RegexOp op, int x, int y) {
    int at = len(cc->re->insts);
    cc->work++;
    if (at >= kRegexMaxInsts) return at - 1;
    RegexInst inst;
    inst.op = op;
    inst.x = x;
    inst.y = y;
    VecAppend(cc->re->insts, inst);
    return at;
}

static bool RegexTooLarge(const RegexCompiler* cc) {
    return cc->work >= kRegexMaxInsts;
}

static bool RegexCanBeEmpty(const RegexNode* node) {
    switch (node->kind) {
        case RegexNodeKind::Char:
        case RegexNodeKind::Set:
            return false;
        case RegexNodeKind::Concat:
            for (const RegexNode* it = node->child; it; it = it->next) {
                if (!RegexCanBeEmpty(it)) return false;
            }
            return true;
        case RegexNodeKind::Alternate:
            for (const RegexNode* it = node->child; it; it = it->next) {
                if (RegexCanBeEmpty(it)) return true;
            }
            return false;
        case RegexNodeKind::Repeat:
            return node->min == 0 || RegexCanBeEmpty(node->child);
        default:
            return true;
    }
}

static int RegexEmitSet(RegexCompiler* cc, const RegexSet* set) {
    Regex* re = cc->re;
    // A repeated class is emitted for each time, over the same set.
    for (int i = len(re->sets) - 1; i >= 0; i--) {
        if (re->sets[i].set == set) return RegexEmit(cc, RegexOp::Set, i, 0);
    }
    RegexCompiledSet compiled;
    compiled.set = set;
    for (uint32_t c = 0; c < 0x80; c++) {
        if (RegexSetHas(set, c)) compiled.ascii[c >> 5] |= 1u << (c & 31);
    }
    VecAppend(re->sets, compiled);
    return RegexEmit(cc, RegexOp::Set, len(re->sets) - 1, 0);
}

static int RegexEmitSplit(RegexCompiler* cc) {
    return RegexEmit(cc, RegexOp::Split, -1, -1);
}

static void RegexPatchSplit(RegexCompiler* cc, int at, bool greedy, int body,
                            int after) {
    RegexInst& split = cc->re->insts[at];
    split.x = greedy ? body : after;
    split.y = greedy ? after : body;
}

static void RegexCompileNode(RegexCompiler* cc, const RegexNode* node);

// x+: the body, and back to it.
static void RegexCompilePlus(RegexCompiler* cc, const RegexNode* node) {
    int body = len(cc->re->insts);
    RegexCompileNode(cc, node->child);
    int split = RegexEmitSplit(cc);
    if (RegexTooLarge(cc)) return;
    RegexPatchSplit(cc, split, node->greedy, body, split + 1);
}

static void RegexCompileRepeat(RegexCompiler* cc, const RegexNode* node) {
    Vec<RegexInst>& insts = cc->re->insts;
    if (node->max == UINT32_MAX) {
        if (node->min > 0) {
            for (uint32_t i = 1; i < node->min && !RegexTooLarge(cc); i++) {
                cc->work++;
                RegexCompileNode(cc, node->child);
            }
            RegexCompilePlus(cc, node);
            return;
        }
        int split = RegexEmitSplit(cc);
        if (RegexCanBeEmpty(node->child)) {
            // (x+)?, because the loop of x* would take the empty match of x
            // for its end, ahead of what x still prefers.
            RegexCompilePlus(cc, node);
        } else {
            RegexCompileNode(cc, node->child);
            RegexEmit(cc, RegexOp::Jump, split, 0);
        }
        if (RegexTooLarge(cc)) return;
        RegexPatchSplit(cc, split, node->greedy, split + 1, len(insts));
        return;
    }
    for (uint32_t i = 0; i < node->min && !RegexTooLarge(cc); i++) {
        cc->work++;
        RegexCompileNode(cc, node->child);
    }
    // Each optional one goes to the end when it does not match. Until that
    // is known they are chained by y.
    int chain = -1;
    for (uint32_t i = node->min; i < node->max && !RegexTooLarge(cc); i++) {
        int split = RegexEmitSplit(cc);
        insts[split].y = chain;
        chain = split;
        RegexCompileNode(cc, node->child);
    }
    if (RegexTooLarge(cc)) return;
    while (chain >= 0) {
        int previous = insts[chain].y;
        RegexPatchSplit(cc, chain, node->greedy, chain + 1, len(insts));
        chain = previous;
    }
}

static void RegexCompileNode(RegexCompiler* cc, const RegexNode* node) {
    if (RegexTooLarge(cc)) return;
    Vec<RegexInst>& insts = cc->re->insts;
    switch (node->kind) {
        case RegexNodeKind::Empty:
        case RegexNodeKind::Flags:
            return;
        case RegexNodeKind::Char: {
            int at = 0;
            if (node->fold) {
                at = RegexEmit(cc, RegexOp::Fold,
                               (int)RegexFold(node->c, node->unicode), 0);
            } else {
                at = RegexEmit(cc, RegexOp::Char, (int)node->c, 0);
            }
            insts[at].unicode = node->unicode;
            return;
        }
        case RegexNodeKind::Set:
            RegexEmitSet(cc, node->set);
            return;
        case RegexNodeKind::Look: {
            int at = RegexEmit(cc, RegexOp::Look, 0, 0);
            insts[at].look = node->look;
            insts[at].unicode = node->unicode;
            return;
        }
        case RegexNodeKind::Concat:
            if (node->capture > 0) {
                RegexEmit(cc, RegexOp::Save, 2 * node->capture, 0);
            }
            for (const RegexNode* it = node->child; it; it = it->next) {
                RegexCompileNode(cc, it);
            }
            if (node->capture > 0) {
                RegexEmit(cc, RegexOp::Save, 2 * node->capture + 1, 0);
            }
            return;
        case RegexNodeKind::Alternate: {
            // The jumps to the end are chained by x until it is known.
            int chain = -1;
            for (const RegexNode* it = node->child; it; it = it->next) {
                int split = it->next ? RegexEmitSplit(cc) : -1;
                RegexCompileNode(cc, it);
                if (!it->next) break;
                chain = RegexEmit(cc, RegexOp::Jump, chain, 0);
                if (RegexTooLarge(cc)) return;
                RegexPatchSplit(cc, split, true, split + 1, len(insts));
            }
            if (RegexTooLarge(cc)) return;
            while (chain >= 0) {
                int previous = insts[chain].x;
                insts[chain].x = len(insts);
                chain = previous;
            }
            return;
        }
        case RegexNodeKind::Repeat:
            RegexCompileRepeat(cc, node);
            return;
    }
}

static void RegexSetFirst(Regex* re, int lo, int hi) {
    for (int b = lo; b <= hi; b++) re->first[b >> 5] |= 1u << (b & 31);
}

// Collect the bytes a match can start with. A byte that is not ASCII stands
// for any character that is not.
static void RegexFindFirst(Regex* re) {
    re->hasFirst = true;
    re->then.stamp++;
    int n = 0;
    re->stack[n++] = 0;
    while (n > 0) {
        int pc = re->stack[--n];
        if (re->then.seen[pc] == re->then.stamp) continue;
        re->then.seen[pc] = re->then.stamp;
        const RegexInst& inst = re->insts[pc];
        switch (inst.op) {
            case RegexOp::Match:
                re->hasFirst = false;
                return;
            case RegexOp::Jump:
                re->stack[n++] = inst.x;
                break;
            case RegexOp::Split:
                re->stack[n++] = inst.x;
                re->stack[n++] = inst.y;
                break;
            case RegexOp::Look:
            case RegexOp::Save:
                re->stack[n++] = pc + 1;
                break;
            case RegexOp::Char:
                if (inst.x < 0x80) {
                    RegexSetFirst(re, inst.x, inst.x);
                } else {
                    RegexSetFirst(re, 0x80, 0xFF);
                }
                break;
            case RegexOp::Fold:
                if (inst.x < 0x80) {
                    RegexSetFirst(re, inst.x, inst.x);
                    if (inst.x >= 'a' && inst.x <= 'z') {
                        RegexSetFirst(re, inst.x - 32, inst.x - 32);
                    }
                }
                RegexSetFirst(re, 0x80, 0xFF);
                break;
            case RegexOp::Set: {
                const RegexCompiledSet& set = re->sets[inst.x];
                for (int i = 0; i < 4; i++) re->first[i] |= set.ascii[i];
                RegexSetFirst(re, 0x80, 0xFF);
                break;
            }
        }
    }
}

Regex* RegexNew(Str pattern, const RegexOptions& options) {
    // The crate takes a &str, which is always valid.
    for (int i = 0; i < len(pattern);) {
        uint32_t c = 0;
        int n = Utf8At(pattern, i, &c);
        if (n <= 0) return nullptr;
        i += n;
    }
    Regex* re = new Regex();
    re->a = ArenaNew();
    RegexParser ps;
    ps.a = re->a;
    ps.text = pattern;
    ps.flags.i = options.caseInsensitive;
    ps.flags.m = options.multiLine;
    ps.flags.R = options.crlf;
    RegexNode* root = RegexParseAlternate(&ps);
    // What is left is a ')' that nothing opened.
    if (!root || ps.failed || !RegexAtEnd(&ps)) {
        RegexFree(re);
        return nullptr;
    }
    re->nGroups = ps.nGroups;
    re->names = ps.names;
    RegexCompiler cc;
    cc.re = re;
    RegexEmit(&cc, RegexOp::Save, 0, 0);
    RegexCompileNode(&cc, root);
    RegexEmit(&cc, RegexOp::Save, 1, 0);
    RegexEmit(&cc, RegexOp::Match, 0, 0);
    if (RegexTooLarge(&cc)) {
        RegexFree(re);
        return nullptr;
    }
    size_t n = (size_t)len(re->insts);
    re->now.els = (RegexThread*)calloc(n, sizeof(RegexThread));
    re->then.els = (RegexThread*)calloc(n, sizeof(RegexThread));
    re->now.seen = (uint32_t*)calloc(n, sizeof(uint32_t));
    re->then.seen = (uint32_t*)calloc(n, sizeof(uint32_t));
    // Every instruction is followed once, and leads to two at the most.
    re->stack = (int*)calloc(2 * n + 1, sizeof(int));
    if (!re->now.els || !re->then.els || !re->now.seen || !re->then.seen ||
        !re->stack) {
        RegexFree(re);
        return nullptr;
    }
    RegexFindFirst(re);
    return re;
}

void RegexFree(Regex* re) {
    if (!re) return;
    VecReset(re->insts);
    VecReset(re->sets);
    free(re->now.els);
    free(re->then.els);
    free(re->now.seen);
    free(re->then.seen);
    free(re->stack);
    free(re->capNow);
    free(re->capThen);
    free(re->capStackPc);
    free(re->capStackSlots);
    free(re->capCur);
    ArenaDelete(re->a);
    delete re;
}

// ─── the search ───────────────────────────────────────────────────────────

static bool RegexWordAt(Str text, int at, bool unicode) {
    if (at >= len(text)) return false;
    uint32_t c = 0;
    if (Utf8At(text, at, &c) <= 0) return false;
    return unicode ? RegexIsWord(c)
                   : RegexAsciiPropHas(RegexProp::AsciiWord, c);
}

static bool RegexWordBefore(Str text, int at, bool unicode) {
    return at > 0 && RegexWordAt(text, Utf8Prev(text, at), unicode);
}

static bool RegexLookHolds(const RegexInst& inst, Str text, int at) {
    char before = at > 0 ? text.s[at - 1] : 0;
    char after = at < len(text) ? text.s[at] : 0;
    bool u = inst.unicode;
    switch (inst.look) {
        case RegexLook::Start:
            return at == 0;
        case RegexLook::End:
            return at == len(text);
        case RegexLook::StartLF:
            return at == 0 || before == '\n';
        case RegexLook::EndLF:
            return at == len(text) || after == '\n';
        case RegexLook::StartCRLF:
            return at == 0 || before == '\n' ||
                   (before == '\r' && (at == len(text) || after != '\n'));
        case RegexLook::EndCRLF:
            return at == len(text) || after == '\r' ||
                   (after == '\n' && (at == 0 || before != '\r'));
        case RegexLook::Word:
            return RegexWordBefore(text, at, u) != RegexWordAt(text, at, u);
        case RegexLook::NotWord:
            return RegexWordBefore(text, at, u) == RegexWordAt(text, at, u);
        case RegexLook::WordStart:
            return !RegexWordBefore(text, at, u) && RegexWordAt(text, at, u);
        case RegexLook::WordEnd:
            return RegexWordBefore(text, at, u) && !RegexWordAt(text, at, u);
        case RegexLook::WordStartHalf:
            return !RegexWordBefore(text, at, u);
        case RegexLook::WordEndHalf:
            return !RegexWordAt(text, at, u);
    }
    return false;
}

static void RegexClearThreads(RegexThreads* list) {
    list->n = 0;
    list->stamp++;
}

// Follow what takes no character from pc, and add what does in the order of
// preference.
static void RegexFollow(Regex* re, RegexThreads* list, Str text, int at, int pc,
                        int start) {
    int n = 0;
    re->stack[n++] = pc;
    while (n > 0) {
        pc = re->stack[--n];
        if (list->seen[pc] == list->stamp) continue;
        list->seen[pc] = list->stamp;
        const RegexInst& inst = re->insts[pc];
        switch (inst.op) {
            case RegexOp::Jump:
                re->stack[n++] = inst.x;
                break;
            case RegexOp::Split:
                re->stack[n++] = inst.y;
                re->stack[n++] = inst.x;
                break;
            case RegexOp::Look:
                if (RegexLookHolds(inst, text, at)) re->stack[n++] = pc + 1;
                break;
            case RegexOp::Save:
                re->stack[n++] = pc + 1;
                break;
            default:
                list->els[list->n++] = RegexThread{pc, start};
                break;
        }
    }
}

static bool RegexTakes(const Regex* re, const RegexInst& inst, uint32_t c) {
    if (inst.op == RegexOp::Char) return (uint32_t)inst.x == c;
    if (inst.op == RegexOp::Fold) {
        return (uint32_t)inst.x == RegexFold(c, inst.unicode);
    }
    const RegexCompiledSet& set = re->sets[inst.x];
    if (c < 0x80) return (set.ascii[c >> 5] >> (c & 31)) & 1;
    return RegexSetHas(set.set, c);
}

bool RegexFindAt(Regex* re, Str text, int start, Selection* out) {
    if (!re || start < 0 || start > len(text)) return false;
    RegexThreads* now = &re->now;
    RegexThreads* then = &re->then;
    RegexClearThreads(now);
    bool found = false;
    for (int at = start;;) {
        if (now->n == 0) {
            if (found) return true;
            if (re->hasFirst) {
                while (at < len(text)) {
                    uint8_t b = (uint8_t)text.s[at];
                    if ((re->first[b >> 5] >> (b & 31)) & 1) break;
                    at++;
                }
                if (at >= len(text)) return false;
            }
        }
        // A later start is worth less than the ones on their way.
        if (!found) RegexFollow(re, now, text, at, 0, at);
        uint32_t c = 0;
        int step = 0;
        if (at < len(text)) {
            uint8_t b = (uint8_t)text.s[at];
            if (b < 0x80) {
                c = b;
                step = 1;
            } else {
                step = Utf8At(text, at, &c);
                if (step <= 0) {
                    c = 0xFFFD;
                    step = 1;
                }
            }
        }
        RegexClearThreads(then);
        for (int i = 0; i < now->n; i++) {
            RegexThread thread = now->els[i];
            const RegexInst& inst = re->insts[thread.pc];
            if (inst.op == RegexOp::Match) {
                *out = Selection{thread.start, at};
                found = true;
                // The threads after this one are worth less than it.
                break;
            }
            if (step > 0 && RegexTakes(re, inst, c)) {
                RegexFollow(re, then, text, at + step, thread.pc + 1,
                            thread.start);
            }
        }
        if (step == 0) return found;
        at += step;
        RegexThreads* spent = now;
        now = then;
        then = spent;
    }
}

int RegexCapturesLen(const Regex* re) {
    return re ? re->nGroups + 1 : 0;
}

int RegexGroupIndex(const Regex* re, Str name) {
    if (!re) return -1;
    for (RegexGroupName* it = re->names; it; it = it->next) {
        if (StrEq(it->name, name)) return it->index;
    }
    return -1;
}

static bool RegexEnsureCaptures(Regex* re) {
    if (re->capNow) return true;
    int n = len(re->insts);
    int nSlots = 2 * (re->nGroups + 1);
    if (n <= 0 || nSlots <= 0) return false;
    re->nSlots = nSlots;
    re->capNow = (int*)calloc((size_t)n * (size_t)nSlots, sizeof(int));
    re->capThen = (int*)calloc((size_t)n * (size_t)nSlots, sizeof(int));
    re->capStackPc = (int*)calloc((size_t)(2 * n + 1), sizeof(int));
    re->capStackSlots =
        (int*)calloc((size_t)(2 * n + 1) * (size_t)nSlots, sizeof(int));
    re->capCur = (int*)calloc((size_t)nSlots, sizeof(int));
    if (!re->capNow || !re->capThen || !re->capStackPc || !re->capStackSlots ||
        !re->capCur) {
        free(re->capNow);
        free(re->capThen);
        free(re->capStackPc);
        free(re->capStackSlots);
        free(re->capCur);
        re->capNow = nullptr;
        re->capThen = nullptr;
        re->capStackPc = nullptr;
        re->capStackSlots = nullptr;
        re->capCur = nullptr;
        return false;
    }
    return true;
}

static void RegexCopySlots(int* dst, const int* src, int nSlots) {
    memcpy(dst, src, (size_t)nSlots * sizeof(int));
}

// Follow what takes no character, keeping the slots of this path.
static void RegexCapFollow(Regex* re, RegexThreads* list, int* slots, Str text,
                           int at, int pc, int start, const int* from) {
    int nSlots = re->nSlots;
    int n = 0;
    re->capStackPc[n] = pc;
    RegexCopySlots(re->capStackSlots, from, nSlots);
    n++;
    while (n > 0) {
        n--;
        pc = re->capStackPc[n];
        RegexCopySlots(re->capCur, re->capStackSlots + n * nSlots, nSlots);
        if (list->seen[pc] == list->stamp) continue;
        list->seen[pc] = list->stamp;
        const RegexInst& inst = re->insts[pc];
        switch (inst.op) {
            case RegexOp::Save:
                re->capCur[inst.x] = at;
                re->capStackPc[n] = pc + 1;
                RegexCopySlots(re->capStackSlots + n * nSlots, re->capCur,
                               nSlots);
                n++;
                break;
            case RegexOp::Jump:
                re->capStackPc[n] = inst.x;
                RegexCopySlots(re->capStackSlots + n * nSlots, re->capCur,
                               nSlots);
                n++;
                break;
            case RegexOp::Split:
                re->capStackPc[n] = inst.y;
                RegexCopySlots(re->capStackSlots + n * nSlots, re->capCur,
                               nSlots);
                n++;
                re->capStackPc[n] = inst.x;
                RegexCopySlots(re->capStackSlots + n * nSlots, re->capCur,
                               nSlots);
                n++;
                break;
            case RegexOp::Look:
                if (RegexLookHolds(inst, text, at)) {
                    re->capStackPc[n] = pc + 1;
                    RegexCopySlots(re->capStackSlots + n * nSlots, re->capCur,
                                   nSlots);
                    n++;
                }
                break;
            default:
                list->els[list->n] = RegexThread{pc, start};
                RegexCopySlots(slots + list->n * nSlots, re->capCur, nSlots);
                list->n++;
                break;
        }
    }
}

bool RegexCapturesAt(Regex* re, Str text, int start, int* slots, int nSlots) {
    if (!re || !slots || start < 0 || start > len(text)) return false;
    if (nSlots < 2 * (re->nGroups + 1)) return false;
    if (!RegexEnsureCaptures(re)) return false;
    RegexThreads* now = &re->now;
    RegexThreads* then = &re->then;
    int* nowSlots = re->capNow;
    int* thenSlots = re->capThen;
    RegexClearThreads(now);
    bool found = false;
    for (int at = start;;) {
        if (now->n == 0) {
            if (found) return true;
            if (re->hasFirst) {
                while (at < len(text)) {
                    uint8_t b = (uint8_t)text.s[at];
                    if ((re->first[b >> 5] >> (b & 31)) & 1) break;
                    at++;
                }
                if (at >= len(text)) return false;
            }
        }
        if (!found) {
            for (int i = 0; i < re->nSlots; i++) re->capCur[i] = -1;
            RegexCapFollow(re, now, nowSlots, text, at, 0, at, re->capCur);
        }
        uint32_t c = 0;
        int step = 0;
        if (at < len(text)) {
            uint8_t b = (uint8_t)text.s[at];
            if (b < 0x80) {
                c = b;
                step = 1;
            } else {
                step = Utf8At(text, at, &c);
                if (step <= 0) {
                    c = 0xFFFD;
                    step = 1;
                }
            }
        }
        RegexClearThreads(then);
        for (int i = 0; i < now->n; i++) {
            RegexThread thread = now->els[i];
            const RegexInst& inst = re->insts[thread.pc];
            if (inst.op == RegexOp::Match) {
                RegexCopySlots(slots, nowSlots + i * re->nSlots, re->nSlots);
                found = true;
                break;
            }
            if (step > 0 && RegexTakes(re, inst, c)) {
                RegexCapFollow(re, then, thenSlots, text, at + step,
                               thread.pc + 1, thread.start,
                               nowSlots + i * re->nSlots);
            }
        }
        if (step == 0) return found;
        at += step;
        RegexThreads* spent = now;
        now = then;
        then = spent;
        int* spentSlots = nowSlots;
        nowSlots = thenSlots;
        thenSlots = spentSlots;
    }
}

void RegexEscape(StrBuilder* out, Str text) {
    for (int i = 0; i < len(text); i++) {
        char c = text.s[i];
        if (c != 0 && strchr("\\.+*?()|[]{}^$#&-~", c)) out->AppendChar('\\');
        out->AppendChar(c);
    }
}

} // namespace gpui
