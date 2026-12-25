/* crates/base/src/input/editor/lsp/document_highlights.rs. */

#include "base/input_highlights.h"
#include "base/input.h"
#include "base/input_rope.h"
#include "base/text_boundary.h"
#include "sys/clock.h"

namespace gpui {

static const double kHighlightDebounceMs = 100;

// Whether the characters from `at`, read forwards or backwards, start with a
// word. Combining marks alone are none: an emoji such as U+2764 U+FE0F ends in
// one.
static bool StartsWithWord(Str text, int at, bool forward) {
    for (int i = 0; i < kMaxHighlightNameLen; i++) {
        if (forward ? at >= len(text) : at <= 0) return false;
        if (!forward) at = Utf8Prev(text, at);
        uint32_t code = 0;
        int count = Utf8At(text, at, &code);
        if (count <= 0 || !TextIsIdentifierWord(code)) return false;
        if (!TextExtendsWord(code)) return true;
        if (forward) at += count;
    }
    return false;
}

bool HighlightIsAtWord(Str text, Selection selection) {
    if (selection.IsEmpty()) {
        return StartsWithWord(text, selection.start, false) ||
               StartsWithWord(text, selection.start, true);
    }
    if (selection.Len() > kMaxHighlightNameLen) return false;
    for (int at = selection.start; at < selection.end;) {
        uint32_t code = 0;
        int count = Utf8At(text, at, &code);
        if (count <= 0 || !TextIsIdentifierWord(code)) return false;
        at += count;
    }
    return true;
}

static int CompareHighlights(const void* va, const void* vb) {
    const auto* a = (const DocumentHighlightRange*)va;
    const auto* b = (const DocumentHighlightRange*)vb;
    if (a->range.start != b->range.start) {
        return a->range.start < b->range.start ? -1 : 1;
    }
    // Of two equal ranges, such as the read and the write of `x += 1`, the
    // write comes first and is the one that stays.
    if (a->isWrite != b->isWrite) return a->isWrite ? -1 : 1;
    return a->range.end - b->range.end;
}

void HighlightRangesFromResponse(Str text, const Vec<DocumentHighlight>& answer,
                                 Vec<DocumentHighlightRange>* out) {
    RopeExt rope = RopeExt::Of(text);
    VecClear(*out);
    for (const DocumentHighlight& highlight : answer) {
        DocumentHighlightRange one;
        one.range = {rope.ClipOffset(highlight.range.start, Bias::Left),
                     rope.ClipOffset(highlight.range.end, Bias::Left)};
        one.isWrite = highlight.kind == DocumentHighlightKind::Write;
        VecAppend(*out, one);
    }
    if (len(*out) > 1) {
        qsort(out->els, (size_t)len(*out), sizeof(DocumentHighlightRange),
              &CompareHighlights);
    }
    int end = 0;
    int kept = 0;
    for (int i = 0; i < len(*out); i++) {
        DocumentHighlightRange one = (*out)[i];
        one.range.start = std::max(one.range.start, end);
        if (one.range.start >= one.range.end) continue;
        end = one.range.end;
        (*out)[kept++] = one;
    }
    VecRemoveAtN(*out, kept, len(*out) - kept);
}

// The index of the first range that starts after `offset`.
static int RangesStartingBy(const Vec<DocumentHighlightRange>& ranges,
                            int offset) {
    int lo = 0;
    int hi = len(ranges);
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (ranges[mid].range.start <= offset) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

// Whether `selection` lies inside one of the ranges.
static bool HighlightsContain(const Vec<DocumentHighlightRange>& ranges,
                              Selection selection) {
    int next = RangesStartingBy(ranges, selection.start);
    return next > 0 && selection.end <= ranges[next - 1].range.end;
}

void InputClearDocumentHighlights(InputState* s) {
    if (!s) return;
    InputDocumentHighlights& highlights = s->documentHighlights;
    VecClear(highlights.ranges);
    highlights.asked = false;
    highlights.pending = false;
}

// Whether the editor asks for highlights and draws them. They belong to the
// caret, so they show where the selection does.
static bool ShowsDocumentHighlights(const InputState* s, const Window* win) {
    return win && !s->disabled && win->active && s->HasSelectionFocus(win);
}

static void AskDocumentHighlights(InputState* s) {
    InputDocumentHighlights& highlights = s->documentHighlights;
    highlights.pending = false;
    DocumentHighlightsFn provider = s->documentHighlightProvider;
    void* data = s->documentHighlightData;
    uint64_t revision = s->docVersion;
    Selection selection = s->selectedRange;
    Vec<DocumentHighlight> answer;
    provider(data, InputValue(s), selection.start, &answer);
    // The provider answers at once, but may have changed the editor.
    if (!highlights.asked || s->docVersion != revision ||
        s->selectedRange.start != selection.start ||
        s->selectedRange.end != selection.end ||
        s->documentHighlightProvider != provider ||
        s->documentHighlightData != data) {
        highlights.asked = false;
        return;
    }
    HighlightRangesFromResponse(InputValue(s), answer, &highlights.ranges);
}

void InputSyncDocumentHighlights(InputState* s, Window* win) {
    InputDocumentHighlights& highlights = s->documentHighlights;
    if (!s->documentHighlightProvider) {
        InputClearDocumentHighlights(s);
        return;
    }
    Selection selection = s->selectedRange;
    bool isSameText = highlights.asked && highlights.revision == s->docVersion;
    bool isSame = isSameText && highlights.selection.start == selection.start &&
                  highlights.selection.end == selection.end;
    if (isSame && !highlights.pending) return;
    // The preedit is not text yet; committing it is an edit that asks again.
    if (!ShowsDocumentHighlights(s, win) || s->imeMarking) {
        // An answer stays for when the focus returns, but a request that still
        // waits was for the old caret.
        if (len(highlights.ranges) == 0) InputClearDocumentHighlights(s);
        return;
    }
    if (isSame) {
        if (TimeNow() < highlights.dueAt) {
            WindowRequestAnimationFrameAt(win, highlights.dueAt);
        } else {
            AskDocumentHighlights(s);
        }
        return;
    }

    bool isAtWord = HighlightIsAtWord(InputValue(s), selection);
    // A marked name can have a place beside no word, such as inside `a::b`.
    bool canStay = isAtWord || selection.IsEmpty();
    if (canStay && isSameText &&
        HighlightsContain(highlights.ranges, selection)) {
        highlights.selection = selection;
        return;
    }

    InputClearDocumentHighlights(s);
    highlights.asked = true;
    highlights.revision = s->docVersion;
    highlights.selection = selection;
    if (!isAtWord) return;
    highlights.pending = true;
    highlights.dueAt = TimeNow() + kHighlightDebounceMs / 1000.0;
    WindowRequestAnimationFrameAt(win, highlights.dueAt);
}

void InputDocumentHighlightsIn(const InputState* s, const Window* win,
                               const Selection* spans, int nSpans,
                               Vec<DocumentHighlightRange>* out) {
    const Vec<DocumentHighlightRange>& ranges = s->documentHighlights.ranges;
    if (len(ranges) == 0 || !ShowsDocumentHighlights(s, win)) return;
    int next = 0;
    for (int i = 0; i < nSpans; i++) {
        // The one before may reach into the span.
        int first = RangesStartingBy(ranges, spans[i].start);
        if (first > 0 && ranges[first - 1].range.end > spans[i].start) first--;
        next = std::max(next, first);
        while (next < len(ranges) && ranges[next].range.start < spans[i].end) {
            VecAppend(*out, ranges[next++]);
        }
    }
}

} // namespace gpui
