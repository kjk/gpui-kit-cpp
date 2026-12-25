/* Port of the tests of crates/base/src/input/editor/lsp/document_highlights.rs
   and of the highlight tests of crates/base/src/input/element.rs. The uses of
   the name at the caret.

   A provider answers at once here, so late_answers_are_dropped keeps only its
   parts about a caret that moves before the question. The request is state of
   the editor and not a task of the window, so closing_the_window_forgets_its
   _request has nothing to test. */

#include "Test.h"

namespace {

DocumentHighlight Highlight(int start, int end, bool isWrite) {
    return {
        {start, end},
        isWrite ? DocumentHighlightKind::Write : DocumentHighlightKind::Text};
}

bool RangesAre(const Vec<DocumentHighlightRange>& got,
               const DocumentHighlightRange* want, int n) {
    if (len(got) != n) return false;
    for (int i = 0; i < n; i++) {
        if (got[i].range.start != want[i].range.start ||
            got[i].range.end != want[i].range.end ||
            got[i].isWrite != want[i].isWrite) {
            return false;
        }
    }
    return true;
}

// test_ranges_from_response, whose columns are bytes here.
void RangesFromResponse() {
    Str text = StrL(
        "\xF0\x9F\x98\x80 = \xF0\x9F\x98\x80 + 1\r\n"
        "last");
    Vec<DocumentHighlight> answer;
    for (DocumentHighlight one : {
             Highlight(17, 99, false),
             Highlight(7, 13, false),
             // Read and written at once.
             Highlight(0, 4, false),
             Highlight(0, 4, true),
             // Overlaps the range before it.
             Highlight(12, 15, true),
             // Empty, inverted and past the end of the text.
             Highlight(14, 14, false),
             Highlight(20, 18, false),
             Highlight(70, 74, false),
         }) {
        VecAppend(answer, one);
    }
    Vec<DocumentHighlightRange> ranges;
    HighlightRangesFromResponse(text, answer, &ranges);
    const DocumentHighlightRange want[] = {
        {{0, 4}, true}, {{7, 13}, false}, {{13, 15}, true}, {{17, 21}, false}};
    utassert(RangesAre(ranges, want, 4));
}

void CombiningMarksAloneAreNoWord() {
    Str text = StrL("\xE2\x9D\xA4\xEF\xB8\x8F e\xCC\x81 ");
    const struct {
        int caret;
        bool want;
    } cases[] = {{0, false}, {6, false}, {7, true}, {10, true}, {11, false}};
    for (const auto& test : cases) {
        utassert(HighlightIsAtWord(text, SelectionAt(test.caret)) == test.want);
    }
}

void AWordIsReadUpToALimit() {
    constexpr int kMax = kMaxHighlightNameLen;
    StrBuilder letters;
    for (int i = 0; i < 2 * kMax; i++) letters.AppendChar('a');
    Str text = Str(letters.els, len(letters));
    utassert(HighlightIsAtWord(text, {0, kMax}));
    utassert(!HighlightIsAtWord(text, {0, kMax + 1}));
    utassert(HighlightIsAtWord(text, SelectionAt(kMax)));

    StrBuilder marks;
    marks.AppendChar('a');
    for (int i = 0; i < kMax; i++) marks.Append(StrL("\xCC\x81"));
    text = Str(marks.els, len(marks));
    utassert(!HighlightIsAtWord(text, SelectionAt(len(text))));
}

const char kText[] = "sum = a; sum::b + c";
// What Uses answers in any text: a write, and a range over two words.
const DocumentHighlightRange kUses[2] = {{{0, 3}, true}, {{9, 15}, false}};

struct Uses {
    Vec<int> requests;
    char text[64] = {};

    static void Answer(void* data, Str text, int offset,
                       Vec<DocumentHighlight>* out) {
        auto* self = (Uses*)data;
        VecAppend(self->requests, offset);
        int n = std::min(len(text), (int)sizeof(self->text) - 1);
        memcpy(self->text, text.s, n);
        self->text[n] = 0;
        for (const auto& use : kUses) {
            VecAppend(*out,
                      Highlight(use.range.start, use.range.end, use.isWrite));
        }
    }

    // Whether these are the offsets asked about since the last call.
    // -1 is none.
    bool Asked(int offset) {
        bool same = offset < 0 ? len(requests) == 0
                               : len(requests) == 1 && requests[0] == offset;
        VecClear(requests);
        return same;
    }
};

struct HighlightView {
    InputState editor;

    static El* Render(HighlightView* self, Ctx* cx) {
        InputState* s = &self->editor;
        bool interactive = !s->disabled;
        El* frame = InputBase::New(cx, StrL("input-state"), interactive)
                        ->BindInputText(interactive ? s : nullptr)
                        ->Flex1()
                        ->W(kFill)
                        ->H(kFill)
                        ->ClipY()
                        ->ScrollY(InputLayoutScrollY(s))
                        ->ScrollFromPath();
        if (!s->softWrap) frame->ScrollX(s->scrollX);
        return Div(cx->a)->SizeFull()->Child(frame->Child(Editor::New(cx, s)));
    }
};

struct HighlightFixture {
    App* app = nullptr;
    Window* win = nullptr;
    InputState* s = nullptr;
    Uses provider;

    // A focused editor with the caret at the start of kText, before the
    // provider was asked.
    explicit HighlightFixture(Str text = Str(kText), float w = 800,
                              float h = 480, bool wrap = false) {
        app = TestAppNew();
        auto entity = EntityNew<HighlightView>(app);
        s = &entity.Get(app)->editor;
        s->kind = InputKind::Editor;
        s->mode.kind = LayoutModeKind::CodeEditor;
        s->mode.lineNumber = true;
        s->mode.folding = true;
        s->softWrap = wrap;
        InputSetValue(s, text);
        DocumentHighlightProvider{&provider, &Uses::Answer}.Install(s);
        win = TestWindowOpen(app, entity, w, h, 1);
        WindowSetActive(win, true);
        InputFocus(s, app, win);
        InputSetSelectedRange(s, app, win, 0, 0);
        Wait(0);
    }
    ~HighlightFixture() { TestAppFree(app); }

    // Lets the time pass and draws a frame.
    void Wait(int ms) {
        TestAdvanceClock(app, ms);
        TestRunUntilParked(app);
        AppInvalidate(win);
        TestDraw(win);
    }
    void Select(int start, int end) {
        InputSetSelectedRange(s, app, win, start, end);
        Wait(0);
    }
    Vec<DocumentHighlightRange> Highlighted() const {
        Vec<DocumentHighlightRange> out;
        Selection all = {0, len(InputValue(s))};
        InputDocumentHighlightsIn(s, win, &all, 1, &out);
        return out;
    }
    bool HighlightsUses() const { return RangesAre(Highlighted(), kUses, 2); }
    bool HighlightsNone() const { return len(Highlighted()) == 0; }
    int Fills() const {
        int fills = 0;
        utassert(InputLastRangeDecorationPaths(s, win, &fills, nullptr));
        return fills;
    }
};

void TheWordAtTheCaretIsAskedAbout() {
    HighlightFixture f;
    // Once the caret has rested, not in every frame.
    f.Wait(98);
    utassert(f.provider.Asked(-1));
    f.Wait(3);
    f.Wait(100);
    utassert(f.provider.Asked(0));
    utassert(f.HighlightsUses());
    utassert(f.Fills() == 2);

    // A selection, whether the highlights stay, and the offset asked about.
    const struct {
        Selection selection;
        bool stays;
        int asked;
    } cases[] = {
        // The end of another use, a place in it beside no word, a double click
        // on it, and a part of it.
        {{15, 15}, true, -1},
        {{13, 13}, true, -1},
        {{9, 12}, true, -1},
        {{10, 11}, true, -1},
        // Another word.
        {{6, 6}, false, 6},
        // Two words, although one use covers both.
        {{9, 15}, false, -1},
        // One word again, asked about at its start.
        {{9, 12}, false, 9},
        // The end of the text, beside its last word.
        {{19, 19}, false, 19},
        // Beside no word.
        {{16, 16}, false, -1},
    };
    for (const auto& test : cases) {
        f.Select(test.selection.start, test.selection.end);
        utassert(f.HighlightsNone() != test.stays);
        f.Wait(101);
        utassert(f.provider.Asked(test.asked));
    }

    // Of two carets, the active one counts.
    InputSelection cursors[2] = {{{18, 18}}, {{6, 6}}};
    InputSetSelections(f.s, f.app, f.win, cursors, 2);
    f.Wait(0);
    f.Wait(101);
    utassert(f.provider.Asked(18));
}

void OnlyAnEnabledEditorWithFocusAsksAndHighlights() {
    HighlightFixture f;
    // A read-only editor asks like any other.
    f.s->readonly = true;
    auto turn = [&](int which, bool on) {
        if (which == 0) {
            if (on) {
                InputFocus(f.s, f.app, f.win);
            } else {
                InputBlur(f.s, f.app, f.win);
            }
        } else if (which == 1) {
            WindowSetActive(f.win, on);
        } else {
            f.s->disabled = !on;
            InputFocus(f.s, f.app, f.win);
        }
        f.Wait(0);
    };
    for (int which = 0; which < 3; which++) {
        f.Select(18, 18);
        f.Wait(101);
        utassert(f.provider.Asked(18));
        turn(which, false);
        utassert(f.HighlightsNone());
        utassert(f.Fills() == 0);
        turn(which, true);
        utassert(f.HighlightsUses());

        // Off while the caret rests, which leaves the request for later.
        f.Select(6, 6);
        f.Wait(50);
        turn(which, false);
        f.Wait(101);
        utassert(f.provider.Asked(-1));
        turn(which, true);
        f.Wait(101);
        utassert(f.provider.Asked(6));
    }
}

void EditsAndAnotherProviderAskAgain() {
    HighlightFixture f;
    f.Wait(101);
    utassert(f.provider.Asked(0));
    utassert(f.HighlightsUses());

    auto asksAgainAt = [&](int offset) {
        f.Wait(0);
        utassert(f.HighlightsNone());
        f.Wait(101);
        utassert(f.provider.Asked(offset));
        utassert(StrEq(Str(f.provider.text), InputValue(f.s)));
        utassert(f.HighlightsUses());
    };
    TestSimulateInput(f.win, StrL("n"));
    asksAgainAt(1);
    TestDispatchAction(f.win, input::Undo());
    asksAgainAt(0);

    // The preedit of an input method asks nothing, and its commit does.
    InputReplaceAndMarkText(f.s, f.app, f.win, nullptr, StrL("\xE3\x81\xAB"),
                            nullptr);
    f.Wait(0);
    utassert(f.HighlightsNone());
    f.Wait(101);
    utassert(f.provider.Asked(-1));
    InputReplaceTextInRange(f.s, f.app, f.win, nullptr, StrL("n"));
    asksAgainAt(1);

    Uses other;
    DocumentHighlightProvider{&other, &Uses::Answer}.Install(f.s);
    f.Wait(0);
    utassert(f.HighlightsNone());
    f.Wait(101);
    utassert(other.Asked(1));
    utassert(f.HighlightsUses());
    DocumentHighlightProvider{}.Install(f.s);
    f.Wait(0);
    utassert(f.HighlightsNone());
}

// late_answers_are_dropped.
void ACaretThatMovedIsAskedAboutAtItsPlace() {
    HighlightFixture f;
    // The caret has moved since the last layout: its old place is not asked
    // about, and the new one is after the next layout.
    f.s->selectedRange = SelectionAt(6);
    f.Wait(101);
    utassert(f.provider.Asked(-1));
    f.Wait(101);
    utassert(f.provider.Asked(6));

    // Without focus, the caret leaves its place and comes back. The request
    // that waited is gone, and focus makes another.
    f.Select(18, 18);
    f.Wait(50);
    InputBlur(f.s, f.app, f.win);
    f.Wait(0);
    f.Select(6, 6);
    f.Select(18, 18);
    f.Wait(101);
    utassert(f.provider.Asked(-1));
    InputFocus(f.s, f.app, f.win);
    f.Wait(0);
    utassert(f.provider.Asked(-1));
    f.Wait(101);
    utassert(f.provider.Asked(18));
    utassert(f.HighlightsUses());
}

// Answers with every `name` in the text.
void Names(void*, Str text, int, Vec<DocumentHighlight>* out) {
    for (int at = 0;;) {
        int found = StrFind(Str(text.s + at, len(text) - at), StrL("name"));
        if (found < 0) return;
        VecAppend(*out, Highlight(at + found, at + found + 4, false));
        at += found + 4;
    }
}

// How many of the names the last frame has in view, over its shaped rows.
int NamesInView(HighlightFixture& f) {
    Bounds mask = {};
    utassert(InputLastTextMask(f.s, f.win, &mask));
    Vec<DocumentHighlight> names;
    Names(nullptr, InputValue(f.s), 0, &names);
    Selection rows[256] = {};
    int nRows = InputLastPaintedRows(f.s, f.win, rows, 256);
    utassert(nRows <= 256);
    int count = 0;
    int row = 0;
    for (const DocumentHighlight& name : names) {
        while (row < nRows && rows[row].end < name.range.start) row++;
        if (row == nRows) break;
        if (name.range.start < rows[row].start) continue;
        Vec<RangeCorners> corners;
        InputLastRangeCorners(f.s, f.win, name.range, &corners);
        bool inView = false;
        for (const RangeCorners& c : corners) {
            inView = inView ||
                     (c.topRight.x > c.topLeft.x && c.topRight.x > mask.x &&
                      c.topLeft.x < mask.Right() && c.bottomLeft.y > mask.y &&
                      c.topLeft.y < mask.Bottom());
        }
        if (inView) count++;
    }
    return count;
}

// document_highlights_outside_the_visible_lines_get_no_layout.
void OnlyTheVisibleLinesAreFilled() {
    StrBuilder text;
    for (int i = 0; i < 10000; i++) text.Append(StrL("name\n"));
    HighlightFixture f(Str(text.els, len(text)), 240, 140);
    DocumentHighlightProvider{nullptr, &Names}.Install(f.s);
    f.Wait(0);
    f.Wait(101);
    for (bool fold : {false, true}) {
        if (fold) {
            // Its lines are between two visible ones, but not visible.
            FoldRange range = {1, 9000};
            InputSetFoldCandidates(f.s, &range, 1);
            utassert(InputSetFolded(f.s, f.app, f.win, 1, true));
            f.Wait(0);
        }
        int inView = NamesInView(f);
        utassert(inView > 2 && inView < 100);
        utassert(f.Fills() == inView);
    }
}

// document_highlights_out_of_view_in_a_long_line_get_no_layout.
void OnlyTheNamesInViewOfALongLineAreFilled() {
    StrBuilder names;
    for (int i = 0; i < 1000; i++) names.Append(StrL("name "));
    int plain = len(names);
    names.AppendChar('\t');
    const struct {
        int length;
        bool wrap;
        Point scroll;
    } cases[] = {
        // Below a hundred rows.
        {plain, true, {0, 1000}},
        // Shaped around the view.
        {plain, false, {2000, 0}},
        // A tab is not one cell wide, so its line is shaped whole.
        {plain + 1, false, {2000, 0}},
    };
    for (const auto& test : cases) {
        HighlightFixture f(Str(names.els, test.length), 240, 140, test.wrap);
        DocumentHighlightProvider{nullptr, &Names}.Install(f.s);
        f.Wait(0);
        f.Wait(101);
        f.s->scrollX = test.scroll.x;
        f.s->scrollY = test.scroll.y;
        f.Wait(0);
        f.Wait(0);
        utassertnear(f.s->scrollX, test.scroll.x);
        utassertnear((float)f.s->scrollY, test.scroll.y);
        int inView = NamesInView(f);
        utassert(inView > 3 && inView < 100);
        utassert(f.Fills() == inView);
    }
}

// Two hints right beside the name in `f(name)`, one on each side of it.
int HintsBesideName(void*, Str, Selection, InlayHint* out, int cap) {
    if (cap >= 2) {
        out[0] = {};
        out[0].position.column = 2;
        out[0].label = StrL("'a ");
        out[0].kind = InlayHintKind::Other;
        out[1] = {};
        out[1].position.column = 6;
        out[1].label = StrL("last:");
        out[1].kind = InlayHintKind::Parameter;
    }
    return 2;
}

void HighlightsLeaveOutTheHintsBesideAName() {
    HighlightFixture f(StrL("f(name)"), 240, 140);
    DocumentHighlightProvider{nullptr, &Names}.Install(f.s);
    f.Wait(0);
    f.Wait(101);
    // The left edge and the width of the only highlight.
    auto highlight = [&] {
        utassert(f.Fills() == 1);
        Vec<RangeCorners> corners;
        utassert(InputLastRangeCorners(f.s, f.win, {2, 6}, &corners) == 1);
        return Point{corners[0].topLeft.x,
                     corners[0].topRight.x - corners[0].topLeft.x};
    };
    Point before = highlight();
    InlayHintProvider{nullptr, &HintsBesideName}.Install(f.s);
    f.Wait(0);
    f.Wait(101);
    f.Wait(0);
    Point after = highlight();
    utassert(after.x > before.x);
    utassert(fabsf(after.y - before.y) < 0.01f);

    // Away from the name, its highlight is no longer painted.
    f.Select(1, 1);
    utassert(f.Fills() == 0);
}

} // namespace

void TestInputHighlights() {
    RangesFromResponse();
    CombiningMarksAloneAreNoWord();
    AWordIsReadUpToALimit();
    TheWordAtTheCaretIsAskedAbout();
    OnlyAnEnabledEditorWithFocusAsksAndHighlights();
    EditsAndAnotherProviderAskAgain();
    ACaretThatMovedIsAskedAboutAtItsPlace();
    OnlyTheVisibleLinesAreFilled();
    OnlyTheNamesInViewOfALongLineAreFilled();
    HighlightsLeaveOutTheHintsBesideAName();
}
