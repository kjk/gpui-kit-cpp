#ifndef GPUI_BASE_TEXT_BOUNDARY_H_
#define GPUI_BASE_TEXT_BOUNDARY_H_
/* Word and line boundaries — crates/base/src/text_boundary.rs
 *
 * What a double click takes, and what a triple click takes. `CharKind`
 * itself is in `gpui/gpui.h`: Rust keeps a `CharacterKind` private to
 * this module and the input engine keeps another, and this tree has the
 * one both walk the text with. `Utf8At` and `Utf8Prev` stay there too —
 * they are the `char` iteration Rust gets from `str`, not part of this
 * module. */

#include "gpui/gpui.h"

namespace gpui {

// CharacterKind::from: which of the four classes a character is in.
CharKind CharKindOf(uint32_t c);
// A dependency-free simple lowercase: ASCII, Latin-1, the alternating pairs
// of Latin Extended-A, Greek, Cyrillic and Armenian. Every mapping keeps the
// encoded UTF-8 width, so byte offsets into the lowered text are offsets into
// the original. Rust's `char::to_lowercase` covers the rest of Unicode and
// has a few expanding mappings (U+0130); those stay unmapped here.
uint32_t CharLowerSimple(uint32_t c);

// Unicode 17 uppercase for a single scalar, including expanding mappings.
int CharUpper(uint32_t c, uint32_t out[3]);
// clip_offset_left: into the string, then back to a character boundary.
int Utf8ClipLeft(Str s, int off);

// Unicode 17 extended grapheme boundaries, as used for caret movement in
// crates/base/src/input/base/rope_ext.rs. Offsets are UTF-8 byte positions.
bool TextIsGraphemeBoundary(Str text, int offset);
int TextPreviousGraphemeBoundary(Str text, int offset);
int TextNextGraphemeBoundary(Str text, int offset);

// Unicode 17 word segments, including punctuation and whitespace.
// Pass a segment start as a UTF-8 byte offset, starting at zero.
int TextNextUnicodeWordBoundary(Str text, int offset);

// word_range_at: the byte range of the word around `off`
// — a run of word characters, or the run of spaces when the offset is in
// one, or the single character otherwise. False when there is nothing there.
bool TextWordRangeAt(Str s, int off, int* outA, int* outB);
// offset_beside_text: a click past the glyphs lands on the word that ends
// there. On a word character it stays put. On punctuation alone, that.
int TextOffsetBesideText(Str text, int offset);
// RopeExt::word_range: the contiguous identifier touching a byte offset.
// Includes Unicode letters, numbers, nonspacing marks and underscores.
bool TextIdentifierWordRangeAt(Str text, int offset, int* start, int* end);
// Letters, digits, '_' and the nonspacing marks in that same table.
// Search whole-word uses it as Rust's is_alphanumeric() || '_'.
bool TextIsIdentifierWord(uint32_t code);
// The marks that extend a word: WordBreak=Extend.
bool TextExtendsWord(uint32_t code);
// The same for the line: back to the previous newline, on to the next.
void TextLineRangeAt(Str s, int off, int* outA, int* outB);

} // namespace gpui
#endif // GPUI_BASE_TEXT_BOUNDARY_H_
