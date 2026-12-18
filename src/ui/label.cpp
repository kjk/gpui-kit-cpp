#include "ui/label.h"
#include "base/layout_direction.h"
#include "base/text_boundary.h"

namespace gpui {

namespace component {

HighlightsMatch HighlightsMatch::Prefix(Str text) {
    HighlightsMatch out;
    out.kind = HighlightsMatchKind::Prefix;
    out.text = text;
    return out;
}

HighlightsMatch HighlightsMatch::Full(Str text) {
    HighlightsMatch out;
    out.text = text;
    return out;
}

HighlightsMatch HighlightsMatch::From(Str text) {
    return Full(text);
}

Str HighlightsMatch::AsStr() const {
    return text;
}

bool HighlightsMatch::IsPrefix() const {
    return kind == HighlightsMatchKind::Prefix;
}

Label* Label::New(Ctx* cx, Str text, const char* file, int line, int column) {
    Arena* a = cx->a;
    Label* l = ArenaNew<Label>(a);
    l->a = a;
    l->cx = cx;
    l->id = StrDup(a, fmt("label:%s:%d:%d", Str(file), line, column));
    l->text = text;
    return l;
}

Label* Label::Id(Str value) {
    id = value;
    return this;
}

Label* Label::Secondary(Str s) {
    secondary = s;
    hasSecondary = true;
    return this;
}

Label* Label::Masked(bool v) {
    masked = v;
    return this;
}

Label* Label::Selectable(bool v) {
    selectable = v;
    return this;
}

Label* Label::Semibold() {
    semibold = true;
    return this;
}

Label* Label::Font(float px) {
    font = px;
    return this;
}

Label* Label::Highlights(HighlightsMatch matched) {
    highlight = matched;
    hasHighlight = true;
    return this;
}

Label* Label::Highlights(Str matched, bool prefix) {
    return Highlights(prefix ? HighlightsMatch::Prefix(matched)
                             : HighlightsMatch::Full(matched));
}

Label* Label::TextCenter() {
    align = 1;
    return this;
}

Label* Label::TextRight() {
    align = 2;
    return this;
}

Label* Label::LineHeight(float mult) {
    lineHeight = mult;
    return this;
}

Str Label::FullText() const {
    if (!hasSecondary) {
        return text;
    }
    int n = len(text) + 1 + len(secondary);
    char* out = (char*)Alloc(a, n);
    if (!out) {
        return {};
    }
    if (len(text) > 0) {
        memcpy(out, text.s, len(text));
    }
    out[len(text)] = ' ';
    if (len(secondary) > 0) {
        memcpy(out + len(text) + 1, secondary.s, len(secondary));
    }
    return Str(out, n);
}

static int LowerLabelCharacter(uint32_t cp, uint32_t out[2]);

static bool LowerLabelText(Str text, Vec<uint32_t>& lowered,
                           Vec<Selection>* offsets = nullptr) {
    for (int at = 0; at < len(text);) {
        uint32_t cp = 0;
        int bytes = Utf8At(text, at, &cp);
        if (bytes <= 0) return false;
        uint32_t lower[2];
        int count = LowerLabelCharacter(cp, lower);
        for (int i = 0; i < count; i++) {
            VecAppend(lowered, lower[i]);
            if (offsets) VecAppend(*offsets, Selection{at, at + bytes});
        }
        at += bytes;
    }
    return true;
}

static int LabelHighlightRanges(const Label* label, Str full, int totalLength,
                                Selection* out, int capacity) {
    int count = 0;
    auto append = [&](int start, int end) {
        if (out && count < capacity) {
            out[count] = {start, end};
        }
        count++;
    };
    if (label->hasSecondary) {
        append(0, len(label->text));
        append(len(label->text), totalLength);
    }
    if (!label->hasHighlight || len(label->highlight.text) == 0) {
        return count;
    }

    Vec<uint32_t> needle;
    Vec<uint32_t> haystack;
    Vec<Selection> offsets;
    if (!LowerLabelText(label->highlight.AsStr(), needle) ||
        !LowerLabelText(full, haystack, &offsets)) {
        return count;
    }
    // Test every lowercased scalar boundary, including overlaps and matches
    // that cover part of an expansion. Project both ends to the source.
    int last = len(haystack) - len(needle);
    if (label->highlight.IsPrefix()) last = std::min(last, 0);
    for (int at = 0; at <= last; at++) {
        if (memcmp(&haystack[at], needle.els,
                   (size_t)len(needle) * sizeof(uint32_t)) == 0) {
            append(offsets[at].start, offsets[at + len(needle) - 1].end);
        }
    }
    return count;
}

int Label::HighlightRanges(int totalLength, Selection* out,
                           int capacity) const {
    return LabelHighlightRanges(this, FullText(), totalLength, out, capacity);
}

static Str LabelMasked(Arena* a, Str text) {
    int chars = 0;
    for (int at = 0; at < len(text);) {
        uint32_t c = 0;
        int n = Utf8At(text, at, &c);
        at += n > 0 ? n : 1;
        chars++;
    }
    if (chars == 0) {
        return StrL("");
    }
    char* out = (char*)Alloc(a, chars * 3);
    static const char bullet[] = "\xe2\x80\xa2";
    for (int i = 0; i < chars; i++) {
        // U+2022 BULLET, the pinned MASKED string.
        char* dst = out + (size_t)i * 3;
        dst[0] = bullet[0];
        dst[1] = bullet[1];
        dst[2] = bullet[2];
    }
    return Str(out, chars * 3);
}

static int LabelSpans(Label* label, Str full, Str shown, const Theme& th,
                      TextSpan* spans, int capacity) {
    // measure_highlights: a masked label draws uniform bullets. Source byte
    // offsets mean nothing in the bullet string, and a styled range would
    // show the structure of what is concealed.
    if (label->masked) {
        return 0;
    }
    int maxRanges = len(full) + 2;
    Selection* ranges =
        (Selection*)Alloc(label->a, (int)sizeof(Selection) * maxRanges);
    int nRanges =
        LabelHighlightRanges(label, full, len(shown), ranges, maxRanges);
    int firstMatch = label->hasSecondary ? 2 : 0;
    int pointsCap = 3 + 2 * (nRanges - firstMatch);
    int* points = (int*)Alloc(label->a, (int)sizeof(int) * pointsCap);
    int nPoints = 0;
    points[nPoints++] = 0;
    points[nPoints++] = len(shown);
    if (label->hasSecondary) {
        points[nPoints++] = len(label->text);
    }
    for (int i = firstMatch; i < nRanges; i++) {
        int lo = std::max(0, std::min(len(shown), ranges[i].start));
        int hi = std::max(0, std::min(len(shown), ranges[i].end));
        points[nPoints++] = lo;
        points[nPoints++] = hi;
    }
    std::sort(points, points + nPoints);
    int unique = 0;
    for (int i = 0; i < nPoints; i++) {
        if (unique == 0 || points[i] != points[unique - 1]) {
            points[unique++] = points[i];
        }
    }

    int nSpans = 0;
    for (int i = 0; i + 1 < unique; i++) {
        int lo = points[i];
        int hi = points[i + 1];
        if (hi <= lo) {
            continue;
        }
        bool matched = false;
        for (int r = firstMatch; r < nRanges; r++) {
            if (ranges[r].start <= lo && ranges[r].end >= hi) {
                matched = true;
                break;
            }
        }
        bool muted = label->hasSecondary && lo >= len(label->text);
        if (!matched && !muted) {
            continue;
        }
        Rgba color = matched ? th.blue : th.mutedFg;
        if (nSpans > 0 && spans[nSpans - 1].hi == lo &&
            RgbaEq(spans[nSpans - 1].color, color)) {
            spans[nSpans - 1].hi = hi;
            continue;
        }
        if (nSpans >= capacity) {
            break;
        }
        spans[nSpans].lo = lo;
        spans[nSpans].hi = hi;
        spans[nSpans].color = color;
        spans[nSpans].bg = Rgba8(0, 0, 0, 0);
        nSpans++;
    }
    return nSpans;
}

static int LowerLabelCharacter(uint32_t cp, uint32_t out[2]) {
    // The full lowercase mapping for capital I with dot uses two scalars.
    if (cp == 0x0130) {
        out[0] = 'i';
        out[1] = 0x0307;
        return 2;
    }
    out[0] = CharLowerSimple(cp);
    return 1;
}

// A scalar that changes under simple case mapping. Final sigma looks for one
// of these on either side, the way Unicode's Final_Sigma context does.
static bool LabelCased(uint32_t cp) {
    if (CharLowerSimple(cp) != cp) return true;
    uint32_t upper[3];
    int n = CharUpper(cp, upper);
    return n != 1 || upper[0] != cp;
}

// Case-ignorable characters Final_Sigma skips: combining marks, a few
// format characters, and the word-break punctuation in the middle of a word.
static bool LabelCaseIgnorable(uint32_t cp) {
    if ((cp >= 0x0300 && cp <= 0x036F) || (cp >= 0x1AB0 && cp <= 0x1AFF) ||
        (cp >= 0x1DC0 && cp <= 0x1DFF) || (cp >= 0x20D0 && cp <= 0x20FF) ||
        (cp >= 0x200B && cp <= 0x200F) || (cp >= 0x202A && cp <= 0x202E) ||
        (cp >= 0x2060 && cp <= 0x2064) || (cp >= 0xFE20 && cp <= 0xFE2F)) {
        return true;
    }
    switch (cp) {
        case 0x0027:
        case 0x002E:
        case 0x003A:
        case 0x00AD:
        case 0x00B7:
        case 0x0387:
        case 0x05F4:
        case 0x2018:
        case 0x2019:
        case 0x2024:
        case 0x2027:
        case 0xFE13:
        case 0xFE52:
        case 0xFE55:
        case 0xFEFF:
        case 0xFF07:
        case 0xFF0E:
        case 0xFF1A:
            return true;
        default:
            return false;
    }
}

static bool LabelCasedNeighbor(Str text, int from, int dir) {
    int at = from;
    while (dir < 0 ? at > 0 : at < len(text)) {
        int index = dir < 0 ? Utf8Prev(text, at) : at;
        uint32_t cp = 0;
        int bytes = Utf8At(text, index, &cp);
        if (bytes <= 0) return false;
        if (LabelCased(cp)) return true;
        if (!LabelCaseIgnorable(cp)) return false;
        at = dir < 0 ? index : index + bytes;
    }
    return false;
}

// str::to_lowercase, including the context-sensitive final sigma. The byte
// length matches a per-character lowercase, which is what lets the offset
// map below stay aligned with this string.
static bool AppendLabelLower(StrBuilder& out, Str text) {
    for (int at = 0; at < len(text);) {
        uint32_t cp = 0;
        int bytes = Utf8At(text, at, &cp);
        if (bytes <= 0) return false;
        if (cp == 0x03A3 && LabelCasedNeighbor(text, at, -1) &&
            !LabelCasedNeighbor(text, at + bytes, 1)) {
            out.AppendUtf8(0x03C2);
        } else {
            uint32_t lower[2];
            int count = LowerLabelCharacter(cp, lower);
            for (int i = 0; i < count; i++) out.AppendUtf8(lower[i]);
        }
        at += bytes;
    }
    return true;
}

static void FreeLabelBuilder(StrBuilder& b) {
    VecReset(static_cast<Vec<char>&>(b));
}

void LabelMatchRanges(Str text, Str query, Vec<Selection>* out) {
    if (!out) return;
    VecClear(*out);
    if (!len(query) || !len(text)) return;
    StrBuilder lower;
    StrBuilder pattern;
    if (!AppendLabelLower(lower, text) || !AppendLabelLower(pattern, query) ||
        len(pattern) == 0) {
        FreeLabelBuilder(lower);
        FreeLabelBuilder(pattern);
        return;
    }
    // One source range per byte of the lowercase text. A character that
    // expands (İ) repeats its range for every byte of the expansion.
    Vec<Selection> offsets;
    for (int at = 0; at < len(text);) {
        uint32_t cp = 0;
        int bytes = Utf8At(text, at, &cp);
        if (bytes <= 0) break;
        uint32_t lowerCp[2];
        int count = LowerLabelCharacter(cp, lowerCp);
        int lowerBytes = 0;
        for (int i = 0; i < count; i++) {
            char encoded[4];
            lowerBytes += Utf8Encode(encoded, lowerCp[i]);
        }
        for (int i = 0; i < lowerBytes; i++) {
            VecAppend(offsets, Selection{at, at + bytes});
        }
        at += bytes;
    }
    Str hay(lower.els, len(lower));
    Str needle(pattern.els, len(pattern));
    int search = 0;
    while (search < len(offsets)) {
        Str rest(hay.s + search, len(hay) - search);
        int pos = StrFind(rest, needle);
        if (pos < 0) break;
        int start = search + pos;
        int end = start + len(needle);
        if (end > len(offsets)) break;
        VecAppend(*out, Selection{offsets[start].start, offsets[end - 1].end});
        // A match can end inside a character whose lowercase expands. Skip
        // the rest of that character so the next range does not overlap it.
        search = end > start + 1 ? end : start + 1;
        while (search < len(offsets) &&
               offsets[search].start == offsets[search - 1].start &&
               offsets[search].end == offsets[search - 1].end) {
            search++;
        }
    }
    VecReset(offsets);
    FreeLabelBuilder(lower);
    FreeLabelBuilder(pattern);
}

static bool AsciiLabel(Str text) {
    for (int i = 0; i < len(text); i++) {
        if ((uint8_t)text.s[i] > 0x7f) return false;
    }
    return true;
}

bool LabelQueryMatches(Str text, Str query) {
    if (!len(query)) return true;
    if (AsciiLabel(text) && AsciiLabel(query)) return StrContainsI(text, query);
    // The same whole-string lowercase the highlight uses, so a row the filter
    // keeps is a row the highlight can paint.
    StrBuilder haystack;
    StrBuilder needle;
    bool ok = AppendLabelLower(haystack, text) &&
              AppendLabelLower(needle, query) &&
              StrFind(Str(haystack.els, len(haystack)),
                      Str(needle.els, len(needle))) >= 0;
    FreeLabelBuilder(haystack);
    FreeLabelBuilder(needle);
    return ok;
}

El* HighlightedLabel(Ctx* cx, Str text, Str query) {
    El* label = TextEl(cx->a, text);
    Vec<Selection> ranges;
    LabelMatchRanges(text, query, &ranges);
    if (len(ranges) > 0) {
        TextSpan* spans =
            (TextSpan*)Alloc(cx->a, len(ranges) * (int)sizeof(TextSpan));
        if (spans) {
            Rgba color = ThemeNow(cx->app).listHighlightFg;
            for (int i = 0; i < len(ranges); i++) {
                spans[i] = {ranges[i].start, ranges[i].end, color};
            }
            label->Spans(spans, len(ranges));
        }
    }
    return label;
}

El* Label::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    Str full = FullText();
    Str shown = masked ? LabelMasked(a, full) : full;

    int spanCap = len(shown) + 1;
    TextSpan* spans = (TextSpan*)Alloc(a, (int)sizeof(TextSpan) * spanCap);
    int nSpans = LabelSpans(this, full, shown, th, spans, spanCap);
    El* styled = TextEl(a, shown);
    if (nSpans > 0) {
        styled->Spans(spans, nSpans);
    }
    // in_paint_order: the run is recorded while it paints, in the same
    // document as a selectable TextView. A masked or empty label stays out.
    if (selectable && !masked && len(shown)) {
        styled->Selectable();
    }

    El* root = Div(a)
                   ->Id(id)
                   ->FlexRow()
                   ->ItemsCenter()
                   ->LineHeight(lineHeight)
                   ->Fg(th.foreground);
    if (!masked && len(full)) {
        root->Role(AccessibilityRole::Label)->AriaValue(full);
    }
    if (font > 0) {
        root->Font(font);
    }
    if (semibold) {
        root->Semibold();
    }
    // text_center / text_right: the run is placed by the row and its wrapped
    // lines by the text alignment the row hands down.
    if (align == 1) {
        root->JustifyCenter()->TextCenter();
    } else if (align == 2) {
        root->JustifyEnd()->TextRight();
    } else if (LayoutIsRtl(cx->app)) {
        root->JustifyEnd()->TextStart(cx->app);
    }
    return root->Child(styled);
}

} // namespace component
} // namespace gpui
