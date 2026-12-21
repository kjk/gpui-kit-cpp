// UAX #9 paragraph direction: what the first strong character of a text
// decides. Inputs align by it; paint backends lay paragraphs out in it.
#ifndef GPUI_GPUI_BIDI_H_
#define GPUI_GPUI_BIDI_H_

#include "base.h"

namespace gpui {
using namespace base;

enum class ParagraphBidi : uint8_t {
    Left,
    Right,
    Break,
    Isolate,
    EndIsolate,
    Neutral
};

// Left, Right, or Neutral when no strong character precedes a paragraph break.
ParagraphBidi FirstStrongBidi(Str text);

// The direction most words of a text are in: a word goes by its first
// strong character, and URLs and paths do not count. A tie goes to the
// first word's direction. Left, Right, or Neutral when no word has a strong
// character. No Rust twin: what a paragraph of mixed text that starts with
// a word of the other direction (an Arabic sentence that opens with an
// English term) is laid out in, where FirstStrongBidi would take the term's.
ParagraphBidi MajorityBidi(Str text);

// Whether any character of `text` is strong right to left (Bidi_Class R or
// AL): text that needs reordering when it is laid out.
bool HasStrongRight(Str text);

} // namespace gpui
#endif // GPUI_GPUI_BIDI_H_
