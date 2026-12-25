/* crates/base/src/input/editor/occurrences.rs. Selecting the other places where
   the selected text occurs. */

#include "base/input_commands.h"
#include "base/input_rope.h"

namespace gpui {

static int CompareRanges(const void* a, const void* b) {
    return ((const Selection*)a)->start - ((const Selection*)b)->start;
}

static Vec<Selection> SelectedRangesSorted(const InputState* s) {
    Vec<Selection> ranges;
    VecAppend(ranges, s->selectedRange);
    for (const CursorSelection& extra : s->extraCursors) {
        VecAppend(ranges, extra.range);
    }
    if (len(ranges) > 1) {
        qsort(ranges.els, (size_t)len(ranges), sizeof(Selection),
              &CompareRanges);
    }
    return ranges;
}

static bool SameRanges(const Vec<Selection>& a, const Vec<Selection>& b) {
    if (len(a) != len(b)) return false;
    for (int i = 0; i < len(a); i++) {
        if (a[i].start != b[i].start || a[i].end != b[i].end) return false;
    }
    return true;
}

// The word around `offset`, or the one that ends there.
static bool WordRangeAtCaret(const InputState* s, int offset, Selection* out) {
    RopeExt text = RopeExt::Of(InputValue(s));
    if (text.WordRange(offset, out)) return true;
    int before = InputPreviousBoundary(s, offset);
    return text.WordRange(before, out) && out->end == offset;
}

// Turns each caret in a word into a selection of the word. Returns whether
// there was any.
static bool SelectWordsAtCarets(InputState* s, App* app, Window* win) {
    // Shift-click can leave the active selection over the others.
    InputMergeOverlappingCursors(s);
    bool found = false;
    int n = 0;
    CursorSelection* all = InputAllCursors(GetTempArena(), s, &n);
    for (int i = 0; i < n; i++) {
        Selection word = {};
        if (!all[i].IsEmpty() ||
            !WordRangeAtCaret(s, all[i].range.start, &word)) {
            continue;
        }
        all[i].range = word;
        all[i].preferredColumn = -1;
        all[i].preferredX = -1;
        found = true;
    }
    if (!found) return false;

    InputReplaceCursors(s, all, n);
    InputMergeOverlappingCursors(s);
    InputBeginOccurrenceSelection(s, app, win);
    s->selectedWords = SelectedRangesSorted(s);
    InputScrollToCursor(s, InputMoveDir::None);
    return true;
}

// The matches of the selected text outside the selections, in order. None when
// the selections hold different texts.
//
// The search starts over after each selection, so one right after it is found
// where the text repeats itself, as in `aaa`. Selections that started as the
// words at the carets match whole words.
static void OtherOccurrences(const InputState* s, Vec<Selection>* out) {
    Vec<Selection> selected = SelectedRangesSorted(s);
    Str text = InputValue(s);
    Str query = Str(text.s + selected[0].start, selected[0].Len());
    if (len(query) == 0) return;
    for (Selection range : selected) {
        if (!StrEq(Str(text.s + range.start, range.Len()), query)) return;
    }

    bool wholeWords = SameRanges(selected, s->selectedWords);
    int start = 0;
    for (int i = 0; i <= len(selected); i++) {
        int end = i < len(selected) ? selected[i].start : len(text);
        while (start < end) {
            int ix = StrFind(Str(text.s + start, end - start), query);
            if (ix < 0) break;
            Selection match = {start + ix, start + ix + len(query)};
            start = match.end;
            if (!wholeWords || InputHasWholeWordBoundaries(text, match)) {
                VecAppend(*out, match);
            }
        }
        if (i < len(selected)) start = selected[i].end;
    }
}

// Adds `ranges` as selections with the caret on the side of the first one, and
// returns the caret of the last one, or -1 without any.
static int AddOccurrences(InputState* s, App* app, Window* win,
                          const Selection* ranges, int n) {
    if (n == 0) return -1;
    bool areWords = SameRanges(SelectedRangesSorted(s), s->selectedWords);
    int added = -1;
    for (int i = 0; i < n; i++) {
        // A folded match would be edited unseen.
        if (len(s->folds.folded) > 0) {
            InputUnfoldAt(s, app, win, InputOffsetToPoint(s, ranges[i].start));
        }
        CursorSelection one;
        one.range = ranges[i];
        one.reversed = s->selectionReversed;
        added = one.Cursor();
        VecAppend(s->extraCursors, one);
    }
    InputBeginOccurrenceSelection(s, app, win);
    if (areWords) s->selectedWords = SelectedRangesSorted(s);
    return added;
}

void InputSelectNextOccurrence(InputState* s, App* app, Window* win) {
    if (SelectWordsAtCarets(s, app, win)) return;
    Vec<Selection> matches;
    OtherOccurrences(s, &matches);
    if (len(matches) == 0) return;
    // The selection added last is where the search goes on.
    int nExtra = len(s->extraCursors);
    int lastEnd = nExtra > 0 ? s->extraCursors[nExtra - 1].range.end
                             : s->selectedRange.end;
    Selection next = matches[0];
    for (Selection match : matches) {
        if (match.start >= lastEnd) {
            next = match;
            break;
        }
    }
    int added = AddOccurrences(s, app, win, &next, 1);
    InputScrollToOffsetWithPadding(s, added, InputMoveDir::None,
                                   InputScrollPadding::SurroundingLines);
}

void InputSelectAllOccurrences(InputState* s, App* app, Window* win) {
    SelectWordsAtCarets(s, app, win);
    Vec<Selection> matches;
    OtherOccurrences(s, &matches);
    if (AddOccurrences(s, app, win, matches.els, len(matches)) >= 0) {
        // The view stays where the user is, also when a fold above opened.
        InputScrollToCursor(s, InputMoveDir::None);
    }
}

} // namespace gpui
