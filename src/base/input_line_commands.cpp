/* crates/base/src/input/editor/line_commands.rs. Commands that move, copy and
   delete whole lines. */

#include "base/input_commands.h"
#include "base/text_boundary.h"

namespace gpui {

namespace {

// Lines that a command puts in another place as one.
struct MovedRows {
    Selection rows;
    // How many rows the lines and their selections go down, or up when
    // negative.
    int by = 0;
    // The same for a copy of the lines, which their selections don't go to.
    int copyBy = 0;
    bool copied = false;
    // The same for the lines from here to the next ones of the command.
    int belowBy = 0;
};

// The edits of a command, whose texts live in `arena`.
struct LineEdits {
    Arena* arena = nullptr;
    Vec<Selection> ranges;
    Vec<Str> texts;

    LineEdits() { arena = ArenaNew(); }
    ~LineEdits() { ArenaDelete(arena); }
    void Add(int start, int end, Str text = {}) {
        VecAppend(ranges, Selection{start, end});
        VecAppend(texts, text);
    }
};

enum class FoldTouch {
    Any,
    HiddenOnly
};

} // namespace

// `rows`, extended to the whole of each fold that starts above their end and
// that they touch.
static Selection ExtendOverFolds(Selection rows, const Vec<FoldRange>& folds,
                                 FoldTouch touch) {
    for (;;) {
        Selection extended = rows;
        for (const FoldRange& fold : folds) {
            // The last line of a folded range is still visible on its own.
            bool touches = touch == FoldTouch::Any ? fold.endLine >= rows.start
                                                   : fold.endLine > rows.start;
            if (fold.startLine >= rows.end || !touches) continue;
            extended.start = std::min(extended.start, fold.startLine);
            extended.end = std::max(extended.end, fold.endLine + 1);
        }
        if (extended.start == rows.start && extended.end == rows.end) {
            return rows;
        }
        rows = extended;
    }
}

// selected_row_blocks over the folds, with those joined that overlap, or that
// only touch.
static Vec<Selection> SelectedBlocks(const InputState* s, FoldTouch touch,
                                     bool joinTouching) {
    Vec<Selection> merged;
    for (Selection rows : InputSelectedRowBlocks(s)) {
        rows = ExtendOverFolds(rows, s->folds.folded, touch);
        Selection* last = len(merged) > 0 ? &merged[len(merged) - 1] : nullptr;
        if (last &&
            (joinTouching ? rows.start <= last->end : rows.start < last->end)) {
            last->start = std::min(last->start, rows.start);
            last->end = std::max(last->end, rows.end);
        } else {
            VecAppend(merged, rows);
        }
    }
    return merged;
}

// Where the text of `row` ends, before its line break.
static int ContentEnd(const InputState* s, int row) {
    Str line = InputSliceLine(s, row);
    int end = InputLineStartOffset(s, row) + len(line);
    bool isCrlf = StrEndsWith(line, StrL("\r")) && row + 1 < InputLinesLen(s);
    return end - isCrlf;
}

static Str TextOf(const InputState* s, int start, int end) {
    return Str(InputValue(s).s + start, end - start);
}

static Str RowsText(const InputState* s, Selection rows) {
    return TextOf(s, InputLineStartOffset(s, rows.start),
                  ContentEnd(s, rows.end - 1));
}

// The line break after `row`. The last line has none, and takes the one above.
static Str LineBreakAfter(const InputState* s, int row) {
    if (row + 1 >= InputLinesLen(s)) {
        if (row == 0) return StrL("\n");
        row--;
    }
    return TextOf(s, ContentEnd(s, row), InputLineStartOffset(s, row + 1));
}

// RopeExt::point_to_offset.
static int OffsetOfPoint(const InputState* s, RopePoint point) {
    if (point.row >= InputLinesLen(s)) return len(InputValue(s));
    return InputLineStartOffset(s, point.row) +
           std::min(point.column, len(InputSliceLine(s, point.row)));
}

// The first of `moved` that ends below `row`, which holds it or is after it.
static int MovedRowsFrom(const Vec<MovedRows>& moved, int row) {
    int lo = 0;
    int hi = len(moved);
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (moved[mid].rows.end <= row) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

static const MovedRows* MovedRowsAt(const Vec<MovedRows>& moved, int row) {
    int ix = MovedRowsFrom(moved, row);
    return ix < len(moved) && moved[ix].rows.start <= row ? &moved[ix]
                                                          : nullptr;
}

static void AppendFold(Vec<FoldRange>* out, FoldRange fold, int by) {
    VecAppend(*out, FoldRange{fold.startLine + by, fold.endLine + by});
}

// Applies `edits` in one undo step, and puts the selections and the folds
// where their lines went. `moved` is in order.
static void EditLines(InputState* s, App* app, Window* win,
                      const LineEdits& edits, const Vec<MovedRows>& moved) {
    if (len(edits.ranges) == 0) return;
    // The end of a selection goes with its start, also when it is at the start
    // of the line after the selected ones.
    int n = 0;
    CursorSelection* before = InputAllCursors(edits.arena, s, &n);
    Vec<RopePoint> points;
    for (int i = 0; i < n; i++) {
        RopePoint start = InputOffsetToPoint(s, before[i].range.start);
        RopePoint end = InputOffsetToPoint(s, before[i].range.end);
        const MovedRows* rows = MovedRowsAt(moved, start.row);
        int by = rows ? rows->by : 0;
        start.row += by;
        end.row += by;
        VecAppend(points, start);
        VecAppend(points, end);
    }
    // The lines took in every fold they touch, so a fold is among them as a
    // whole or not at all.
    Vec<FoldRange> folds;
    for (const FoldRange& fold : s->folds.folded) {
        if (const MovedRows* rows = MovedRowsAt(moved, fold.startLine)) {
            AppendFold(&folds, fold, rows->by);
            if (rows->copied) AppendFold(&folds, fold, rows->copyBy);
        } else {
            int above = MovedRowsFrom(moved, fold.startLine);
            AppendFold(&folds, fold, above > 0 ? moved[above - 1].belowBy : 0);
        }
    }

    InputBeginCommand(s);
    InputReplaceTextInRanges(s, app, win, edits.ranges.els, edits.texts.els,
                             len(edits.ranges));
    int nAfter = 0;
    CursorSelection* after =
        (CursorSelection*)Alloc(edits.arena, n * (int)sizeof(CursorSelection));
    for (; nAfter < n; nAfter++) {
        after[nAfter] = CursorSelection{};
        after[nAfter].range = {OffsetOfPoint(s, points[nAfter * 2]),
                               OffsetOfPoint(s, points[nAfter * 2 + 1])};
        after[nAfter].reversed = before[nAfter].reversed;
    }
    // The edits open the folds they touch. The next command may come before
    // the highlighter finds them again.
    FoldMapInsertFolds(&s->folds, folds.els, len(folds));
    InputEndCommand(s, app, win, before, after, n, false);
}

bool InputMoveLines(InputState* s, App* app, Window* win, bool down) {
    if (s->kind != InputKind::Editor || !InputIsEditable(s)) return false;
    // A folded range moves as one, and so does one that the lines pass.
    const Vec<FoldRange>& folds = s->folds.folded;
    LineEdits edits;
    Vec<MovedRows> moved;
    for (Selection rows : SelectedBlocks(s, FoldTouch::Any, true)) {
        Selection upper = rows;
        Selection lower = rows;
        if (down) {
            if (rows.end >= InputLinesLen(s)) continue;
            lower = ExtendOverFolds({rows.end, rows.end + 1}, folds,
                                    FoldTouch::Any);
        } else {
            if (rows.start == 0) continue;
            upper = ExtendOverFolds({rows.start - 1, rows.start}, folds,
                                    FoldTouch::Any);
        }

        // The passed lines are the ones to edit, so that everything attached
        // to the moved text goes with it.
        Str lineBreak = LineBreakAfter(s, upper.end - 1);
        int start = InputLineStartOffset(s, upper.start);
        if (down) {
            // Both are at one offset when a blank line moves. The removal
            // comes first, or it would take the line that is added there.
            edits.Add(ContentEnd(s, upper.end - 1),
                      ContentEnd(s, lower.end - 1));
            edits.Add(start, start,
                      StrDup(edits.arena,
                             fmt("%s%s", RowsText(s, lower), lineBreak)));
        } else {
            edits.Add(start, InputLineStartOffset(s, lower.start));
            int end = ContentEnd(s, lower.end - 1);
            edits.Add(end, end,
                      StrDup(edits.arena,
                             fmt("%s%s", lineBreak, RowsText(s, upper))));
        }
        MovedRows one;
        one.rows = upper;
        one.by = lower.Len();
        VecAppend(moved, one);
        one.rows = lower;
        one.by = -upper.Len();
        VecAppend(moved, one);
    }
    EditLines(s, app, win, edits, moved);
    return true;
}

bool InputCopyLines(InputState* s, App* app, Window* win, bool down) {
    if (s->kind != InputKind::Editor || !InputIsEditable(s)) return false;
    LineEdits edits;
    Vec<MovedRows> moved;
    int copied = 0;
    for (Selection rows : SelectedBlocks(s, FoldTouch::HiddenOnly, false)) {
        int end = ContentEnd(s, rows.end - 1);
        edits.Add(
            end, end,
            StrDup(edits.arena, fmt("%s%s", LineBreakAfter(s, rows.end - 1),
                                    RowsText(s, rows))));
        int upper = copied;
        int lower = copied + rows.Len();
        copied += rows.Len();
        MovedRows one;
        one.rows = rows;
        one.by = down ? lower : upper;
        one.copyBy = down ? upper : lower;
        one.copied = true;
        one.belowBy = lower;
        VecAppend(moved, one);
    }
    EditLines(s, app, win, edits, moved);
    return true;
}

// The row `row` is in after `blocks` are gone, and whether it is still the
// same. `deleted` is how many rows each block, and the end, has gone above it.
static int RowAfter(const Vec<Selection>& blocks, const Vec<int>& deleted,
                    int row, bool* same) {
    int lo = 0;
    int hi = len(blocks);
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (blocks[mid].end <= row) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    bool gone = lo < len(blocks) && blocks[lo].start <= row;
    if (same) *same = !gone;
    return (gone ? blocks[lo].start : row) - deleted[lo];
}

// The offset after `column` characters of `row`, moved into the text and out of
// any grapheme.
static int OffsetInRow(const InputState* s, int row, int column) {
    row = std::min(row, InputLinesLen(s) - 1);
    int start = InputLineStartOffset(s, row);
    Str line = TextOf(s, start, ContentEnd(s, row));
    int at = 0;
    while (at < len(line) && column > 0) {
        at++;
        while (at < len(line) && ((uint8_t)line.s[at] & 0xC0) == 0x80) at++;
        column--;
    }
    if (at == 0) return start;
    int previous = TextPreviousGraphemeBoundary(line, at);
    bool boundary = TextNextGraphemeBoundary(line, previous) == at;
    return start + (boundary ? at : previous);
}

// Deletes the selected lines with their line breaks. The caret stays in its
// column, in the line that takes their place.
bool InputDeleteLine(InputState* s, App* app, Window* win) {
    if (s->kind != InputKind::Editor || !InputIsEditable(s)) return false;
    Vec<Selection> blocks = SelectedBlocks(s, FoldTouch::HiddenOnly, true);
    LineEdits edits;
    Vec<int> deleted;
    int rowsGone = 0;
    for (Selection rows : blocks) {
        VecAppend(deleted, rowsGone);
        rowsGone += rows.Len();
        int start = InputLineStartOffset(s, rows.start);
        int end = len(InputValue(s));
        if (rows.end < InputLinesLen(s)) {
            end = InputLineStartOffset(s, rows.end);
        } else if (rows.start > 0) {
            // The last line has no line break of its own.
            start = ContentEnd(s, rows.start - 1);
        }
        if (start < end) edits.Add(start, end);
    }
    VecAppend(deleted, rowsGone);
    if (len(edits.ranges) == 0) return true;

    int n = 0;
    CursorSelection* before = InputAllCursors(edits.arena, s, &n);
    CursorSelection* after = InputAllCursors(edits.arena, s, &n);
    Vec<RopePoint> carets;
    for (int i = 0; i < n; i++) {
        int first = InputOffsetToPoint(s, before[i].range.start).row;
        int caret = before[i].Cursor();
        int line = InputLineStartOffset(s, InputOffsetToPoint(s, caret).row);
        RopePoint place;
        place.row = RowAfter(blocks, deleted, first, nullptr);
        // Counted in characters.
        place.column = Utf8CharCount(TextOf(s, line, caret));
        VecAppend(carets, place);
    }
    Vec<FoldRange> folds;
    for (const FoldRange& fold : s->folds.folded) {
        bool start = false;
        bool end = false;
        FoldRange kept = {RowAfter(blocks, deleted, fold.startLine, &start),
                          RowAfter(blocks, deleted, fold.endLine, &end)};
        if (start && end) VecAppend(folds, kept);
    }

    InputBeginCommand(s);
    InputReplaceTextInRanges(s, app, win, edits.ranges.els, edits.texts.els,
                             len(edits.ranges));
    for (int i = 0; i < n; i++) {
        int at = OffsetInRow(s, carets[i].row, carets[i].column);
        after[i] = CursorSelection{};
        after[i].range = {at, at};
    }
    // An edit that ends at the start of a line opens the fold there.
    FoldMapInsertFolds(&s->folds, folds.els, len(folds));
    // Lines next to each other leave their carets in one place.
    InputEndCommand(s, app, win, before, after, n, true);
    return true;
}

} // namespace gpui
