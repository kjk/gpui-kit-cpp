#include "gpui/bidi.h"
#include "gpui/unicode_bidi_data.h"

namespace gpui {

static ParagraphBidi ParagraphBidiClass(uint32_t scalar) {
    int lo = 0, hi = dimofi(kParagraphBidiRanges);
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        const auto& range = kParagraphBidiRanges[mid];
        if (scalar < range.first)
            hi = mid;
        else if (scalar > range.last)
            lo = mid + 1;
        else
            return range.kind;
    }
    return ParagraphBidi::Left;
}

// UAX #9 P2/P3: content inside an isolate cannot choose the direction of
// its surrounding paragraph. Stop at a paragraph separator.
ParagraphBidi FirstStrongBidi(Str text) {
    int isolates = 0;
    for (int at = 0; at < len(text);) {
        uint32_t scalar;
        int bytes = Utf8At(text, at, &scalar);
        if (bytes <= 0) break;
        at += bytes;
        ParagraphBidi kind = ParagraphBidiClass(scalar);
        switch (kind) {
            case ParagraphBidi::Isolate:
                isolates++;
                break;
            case ParagraphBidi::EndIsolate:
                if (isolates > 0) isolates--;
                break;
            case ParagraphBidi::Break:
                return ParagraphBidi::Neutral;
            case ParagraphBidi::Left:
            case ParagraphBidi::Right:
                if (isolates == 0) return kind;
                break;
            case ParagraphBidi::Neutral:
                break;
        }
    }
    return ParagraphBidi::Neutral;
}

bool HasStrongRight(Str text) {
    for (int at = 0; at < len(text);) {
        uint32_t scalar = 0;
        int bytes = Utf8At(text, at, &scalar);
        if (bytes <= 0) break;
        at += bytes;
        if (ParagraphBidiClass(scalar) == ParagraphBidi::Right) return true;
    }
    return false;
}

static bool IsBidiSpace(uint32_t scalar) {
    return scalar == ' ' || scalar == '\t' || scalar == '\n' ||
           scalar == '\r' || scalar == 0xa0 || scalar == 0x2028 ||
           scalar == 0x2029;
}

// Words are runs of non-space text. One with a '/' or '\\' in it is a URL
// or a path, and takes no part.
ParagraphBidi MajorityBidi(Str text) {
    int left = 0;
    int right = 0;
    ParagraphBidi first = ParagraphBidi::Neutral;
    for (int at = 0; at < len(text);) {
        uint32_t scalar = 0;
        int bytes = Utf8At(text, at, &scalar);
        if (bytes <= 0) break;
        if (IsBidiSpace(scalar)) {
            at += bytes;
            continue;
        }
        ParagraphBidi word = ParagraphBidi::Neutral;
        bool path = false;
        while (at < len(text)) {
            bytes = Utf8At(text, at, &scalar);
            if (bytes <= 0 || IsBidiSpace(scalar)) break;
            at += bytes;
            path |= scalar == '/' || scalar == '\\';
            if (word == ParagraphBidi::Neutral) {
                ParagraphBidi kind = ParagraphBidiClass(scalar);
                if (kind == ParagraphBidi::Left || kind == ParagraphBidi::Right)
                    word = kind;
            }
        }
        if (bytes <= 0) break;
        if (path || word == ParagraphBidi::Neutral) continue;
        if (first == ParagraphBidi::Neutral) first = word;
        (word == ParagraphBidi::Right ? right : left)++;
    }
    if (left == right) return first;
    return right > left ? ParagraphBidi::Right : ParagraphBidi::Left;
}

} // namespace gpui
