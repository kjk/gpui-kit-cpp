#ifndef GPUI_BASE_INPUT_HIGHLIGHTS_H_
#define GPUI_BASE_INPUT_HIGHLIGHTS_H_

/* crates/base/src/input/editor/lsp/document_highlights.rs. The uses of the
   name at the caret, from the answer of the provider to the ranges to fill. */

#include "gpui/gpui.h"

namespace gpui {

// The bytes read of a selection, and the characters beside a caret, to find a
// name. This runs on each change of the selection, and a word can be as long
// as the document.
constexpr int kMaxHighlightNameLen = 1024;

// is_at_word: whether `selection` is a caret on or beside a word, or lies
// inside a word.
bool HighlightIsAtWord(Str text, Selection selection);
// ranges_from_response: the ranges of `answer`, sorted, without overlaps.
void HighlightRangesFromResponse(Str text, const Vec<DocumentHighlight>& answer,
                                 Vec<DocumentHighlightRange>* out);

void InputClearDocumentHighlights(InputState* s);
// sync_document_highlights: drops the highlights that no longer belong to the
// text and caret, and asks the provider about the word the caret is at now.
// Called as each frame is built.
void InputSyncDocumentHighlights(InputState* s, Window* win);
// document_highlight_fills: the highlights that reach the sorted, disjoint
// `spans`.
void InputDocumentHighlightsIn(const InputState* s, const Window* win,
                               const Selection* spans, int nSpans,
                               Vec<DocumentHighlightRange>* out);

} // namespace gpui
#endif // GPUI_BASE_INPUT_HIGHLIGHTS_H_
