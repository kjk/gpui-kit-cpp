/* Ported from crates/kit/tests/integration/virtual_list_selection.rs: a text
 * selection over the rows of a virtual list that scrolls them out of view.
 *
 * What Rust does with uniform_list and list is one VirtualList here, with and
 * without a size array. The tests of blank space beside a row's text are not
 * ported: an end of this window's selection is an offset into the text, so it
 * stays with the nearest text where Rust's stays in place. */

#include "Test.h"

#include <math.h>

namespace {

enum class RowText : uint8_t {
    // The view keeps its document in the element's own state.
    Markdown,
    // The application keeps the document of each row.
    MarkdownState,
    Plain
};

const RowText kKinds[] = {RowText::Markdown, RowText::MarkdownState,
                          RowText::Plain};
const int kRowCount = 200;
const float kRowHeight = 40;

struct ListView {
    RowText kind = RowText::Markdown;
    int rows[kRowCount] = {};
    int count = kRowCount;
    Entity<TextViewState> states[kRowCount];
    float sizes[kRowCount] = {};
    VirtualListScrollHandle list;
    VirtualListScrollHandle side;
    float rowHeight = kRowHeight;
    bool uneven = false;
    bool header = false;
    // Clips the text of each row to the row, as a card or a bubble does.
    bool clipped = false;
    // Selectable text over the list that does not scroll.
    bool overlay = false;
    // Draws every row, in a plain scroll container.
    bool drawsAll = false;
    // The plain container is as tall as its rows.
    bool fitsRows = false;
    // The row with a line of its own above its text.
    int thinking = -1;
    // Another list beside it, that scrolls along or on its own.
    bool beside = false;
    bool together = false;
    // What the list gives up at the bottom.
    float composer = 0;

    static El* Text(ListView* self, Ctx* cx, Str id, Str text, int state) {
        El* e = nullptr;
        if (self->kind == RowText::Plain) {
            e = SelectableText::New(cx, StrL("text"), text)
                    ->InPaintOrder()
                    ->IntoEl();
        } else if (self->kind == RowText::MarkdownState && state >= 0) {
            e = TextView::New(cx, self->states[state])->Selectable()->IntoEl();
        } else {
            e = TextView::New(cx, text)->Selectable()->IntoEl();
        }
        return Div(cx->a)->Id(id)->W(kFill)->Child(e);
    }

    static El* Row(void* user, Ctx* cx, int ix) {
        auto* self = (ListView*)user;
        int row = self->rows[ix];
        El* box = Div(cx->a)
                      ->W(kFill)
                      ->H(self->uneven ? self->sizes[ix] : self->rowHeight);
        if (self->clipped) box->ClipX()->ClipY();
        if (row == self->thinking) {
            box->H(self->rowHeight * 2)
                ->Child(Div(cx->a)
                            ->W(kFill)
                            ->H(self->rowHeight)
                            ->Child(Text(self, cx, StrL("thinking"),
                                         StrL("Thinking"), -1)));
        }
        return box->Child(
            Text(self, cx, StrDup(cx->a, fmt("row-%d", row)),
                 StrDup(cx->a, fmt("Row %d: some text to select", row)), row));
    }

    static El* SideRow(void* user, Ctx* cx, int ix) {
        return Div(cx->a)
            ->W(kFill)
            ->H(kRowHeight)
            ->Child(Text((ListView*)user, cx, StrDup(cx->a, fmt("side-%d", ix)),
                         StrDup(cx->a, fmt("Side %d", ix)), -1));
    }

    static void OnScroll(ListView* self, Ctx* cx, const ScrollEvent* ev) {
        self->list.offset = ev->offsetY;
        if (self->together) self->side.offset = ev->offsetY;
        Notify(cx);
    }

    static void OnSideScroll(ListView* self, Ctx* cx, const ScrollEvent* ev) {
        self->side.offset = ev->offsetY;
        if (self->together) self->list.offset = ev->offsetY;
        Notify(cx);
    }

    static El* Render(ListView* self, Ctx* cx) {
        float height = 400 - self->composer - (self->header ? kRowHeight : 0);
        El* content = nullptr;
        if (self->drawsAll) {
            float fits = (float)self->count * self->rowHeight;
            content = Div(cx->a)
                          ->Id(StrL("all-rows"))
                          ->W(kFill)
                          ->H(self->fitsRows ? fits : height)
                          ->FlexCol()
                          ->ScrollY(self->list.offset)
                          ->ScrollId(HashClickId(StrL("all-rows")))
                          ->OnScroll(Listen(cx, &OnScroll));
            for (int i = 0; i < self->count; i++)
                content->Child(Row(self, cx, i)->Shrink0());
        } else {
            VirtualListOpts opts;
            opts.count = self->count;
            opts.rowH = self->rowHeight;
            opts.viewH = height;
            if (self->uneven) opts.sizes = self->sizes;
            opts.handle = &self->list;
            opts.scrollId = HashClickId(StrL("rows"));
            opts.onScroll = Listen(cx, &OnScroll);
            opts.row = &Row;
            opts.user = self;
            content = VirtualList::New(cx, StrL("rows"), opts);
        }
        El* body = Div(cx->a)->W(kFill)->H(height)->FlexRow()->Child(
            Div(cx->a)->Flex1()->H(height)->Child(content));
        if (self->beside) {
            VirtualListOpts opts;
            opts.count = kRowCount;
            opts.rowH = kRowHeight;
            opts.viewH = height;
            opts.handle = &self->side;
            opts.scrollId = HashClickId(StrL("side"));
            opts.onScroll = Listen(cx, &OnSideScroll);
            opts.row = &SideRow;
            opts.user = self;
            body->Child(Div(cx->a)->W(300)->H(height)->Child(
                VirtualList::New(cx, StrL("side"), opts)));
        }
        El* root = Div(cx->a)->W(600)->H(400)->FlexCol();
        if (self->header) {
            root->Child(Div(cx->a)
                            ->W(kFill)
                            ->H(kRowHeight)
                            ->Shrink0()
                            ->Child(Text(self, cx, StrL("header"),
                                         StrL("Header"), -1)));
        }
        root->Child(body);
        if (self->overlay) {
            root->Child(
                Div(cx->a)->Absolute()->Right(0)->Bottom(0)->W(80)->Child(
                    Text(self, cx, StrL("overlay"), StrL("Overlay"), -1)));
        }
        return root;
    }
};

struct ListFixture {
    App* app = nullptr;
    Window* win = nullptr;
    Entity<ListView> entity;

    explicit ListFixture(RowText kind, bool uneven = false,
                         bool header = false) {
        app = TestAppNew();
        entity = EntityNew<ListView>(app);
        ListView* view = View();
        view->kind = kind;
        view->uneven = uneven;
        view->header = header;
        for (int i = 0; i < kRowCount; i++) {
            view->rows[i] = i;
            view->sizes[i] = kRowHeight + (float)(i % 3) * 10;
            if (kind == RowText::MarkdownState) {
                view->states[i] = TextViewState::Markdown(
                    app, fmt("Row %d: some text to select", i));
            }
        }
        win = TestWindowOpen(app, entity, 600, 400, 1);
        Draw();
    }
    ~ListFixture() { TestAppFree(app); }

    ListView* View() { return entity.Get(app); }

    // Every row but `removed`, and with -1 all of them.
    void SetRows(int removed) {
        ListView* view = View();
        view->count = 0;
        for (int i = 0; i < kRowCount; i++) {
            if (i != removed) view->rows[view->count++] = i;
        }
        Draw();
    }

    // The rows drawn again take the selection over once they painted.
    void Draw() {
        TestDraw(win);
        TestDraw(win);
    }
    void Press(float x, float y) {
        TestSimulateMouseDown(win, {x, y});
        Draw();
    }
    void Move(float x, float y) {
        TestSimulateMouseMove(win, {x, y}, true);
        Draw();
    }
    void Release(float x, float y) {
        TestSimulateMouseUp(win, {x, y});
        Draw();
    }
    // From before the first character at `from` to past the last at `to`.
    void Select(float from, float to) {
        Press(1, from);
        Move(280, to);
        Release(280, to);
    }
    void LongPress(TouchPhase phase, Point start, Point at) {
        PlatformInput in = InputLongPress(phase, start, at);
        WindowDispatchInput(win, &in);
        Draw();
    }
    // The handles take a drag of a finger.
    void DragHandle(Point from, Point to) {
        for (TouchPhase phase :
             {TouchPhase::Started, TouchPhase::Moved, TouchPhase::Ended}) {
            PlatformInput in = InputTouchDrag(
                phase, from, phase == TouchPhase::Started ? from : to);
            WindowDispatchInput(win, &in);
            Draw();
        }
    }
    void Wheel(float x, float y, float distance) {
        TestSimulateScrollWheel(win, {x, y}, {0, -distance});
        Draw();
    }
    void Scroll(float distance) {
        int steps = (int)ceilf(fabsf(distance) / 60);
        for (int i = 0; i < steps; i++)
            Wheel(150, 200, distance / (float)steps);
    }
    // What Copy writes. Empty when it writes nothing.
    TempStr Copy() {
        TestWriteToClipboard(StrL(""));
        TestSimulateKeystrokes(win, "secondary-c");
        return TestReadFromClipboard(GetTempArena());
    }
    bool HasSelection() { return TextSelection::HasSelection(win, app); }
    // How many runs in view the selection covers some of.
    int Highlights() {
        int n = 0;
        int lo = std::min(win->paint.selA, win->paint.selB);
        int hi = std::max(win->paint.selA, win->paint.selB);
        for (const TextHit& hit : win->paint.texts) {
            float bottom =
                std::min(hit.bounds.Bottom(), hit.contentMask.Bottom());
            if (lo < hit.docOff + len(hit.text) && hi > hit.docOff &&
                bottom > std::max(hit.bounds.y, hit.contentMask.y))
                n++;
        }
        return n;
    }
};

TempStr Lines(int first, int last, const char* before = "",
              const char* name = "Row %d: some text to select") {
    StrBuilder out(GetTempArena());
    out.Append(Str(before));
    for (int i = first; i <= last; i++) {
        if (len(out)) out.AppendChar('\n');
        out.Append(fmt(name, i));
    }
    return Str(out.els, len(out));
}

int LineCount(Str text) {
    int n = len(text) > 0 ? 1 : 0;
    for (int i = 0; i < len(text); i++) n += text.s[i] == '\n';
    return n;
}

void ASelectionOutlivesTheRowsAtItsEnds() {
    for (RowText kind : kKinds) {
        ListFixture list(kind);
        list.Select(41, 330);
        utassert(StrEq(list.Copy(), Lines(1, 8)));
        utassert(list.Highlights() == 8);

        // The first rows leave, the last ones stay.
        list.Scroll(160);
        utassert(list.Highlights() == 5);
        utassert(StrEq(list.Copy(), Lines(1, 8)));

        // All of them leave.
        list.Scroll(600);
        utassert(list.Highlights() == 0);
        utassert(StrEq(list.Copy(), Lines(1, 8)));

        // And come back, from the last to the first.
        list.Scroll(-600);
        utassert(list.Highlights() == 5);
        utassert(StrEq(list.Copy(), Lines(1, 8)));
        list.Scroll(-160);
        utassert(list.Highlights() == 8);
        utassert(StrEq(list.Copy(), Lines(1, 8)));
    }
}

void ASelectionKeepsTheCharactersItEndsAt() {
    for (RowText kind : kKinds) {
        ListFixture list(kind);
        // From within row 5 up to within row 2.
        list.Press(60, 205);
        list.Move(90, 85);
        list.Release(90, 85);
        Str selected = StrDup(list.Copy());
        utassert(LineCount(selected) == 4);
        utassert(!StrStartsWith(selected, StrL("Row 2")));
        utassert(!StrEndsWith(selected, StrL("select")));
        for (float distance : {90.f, 60.f, 400.f, -400.f, -60.f, -90.f}) {
            list.Scroll(distance);
            utassert(StrEq(list.Copy(), selected));
        }
        utassert(list.Highlights() == 4);
        StrFree(selected);
    }
}

void ASelectionLeavesByTheBottomToo() {
    for (RowText kind : kKinds) {
        ListFixture list(kind);
        list.Scroll(800);
        list.Select(41, 330);
        utassert(StrEq(list.Copy(), Lines(21, 28)));
        for (float distance : {-120.f, -400.f, 400.f, 120.f}) {
            list.Scroll(distance);
            utassert(StrEq(list.Copy(), Lines(21, 28)));
        }
        utassert(list.Highlights() == 8);
    }
}

void ADragThatScrollsSelectsMoreThanIsInView() {
    for (RowText kind : kKinds) {
        ListFixture list(kind);
        list.Press(1, 41);
        list.Move(280, 50);
        // The pointer stays near the top, where the rows leave.
        list.Scroll(1200);
        list.Move(280, 330);
        list.Release(280, 330);
        utassert(StrEq(list.Copy(), Lines(1, 38)));
        list.Scroll(-1200);
        utassert(StrEq(list.Copy(), Lines(1, 38)));
    }
}

void ADragScrolledBackDropsTheRowsPastThePointer() {
    for (RowText kind : kKinds) {
        ListFixture list(kind);
        list.Scroll(800);
        list.Press(1, 41);
        list.Move(280, 90);
        list.Scroll(600);
        list.Scroll(-1200);
        // Row 21 is the anchor, out of view below; the pointer is on row 7.
        list.Move(1, 90);
        list.Release(1, 90);
        utassert(StrEq(list.Copy(), Lines(7, 20)));
    }
}

void RowsOfDifferentHeightsKeepTheirSelection() {
    for (RowText kind : kKinds) {
        ListFixture list(kind, true, true);
        // From the header down into the list.
        list.Select(1, 330);
        Str selected = StrDup(list.Copy());
        utassert(StrStartsWith(selected, StrL("Header\nRow 0")));
        int highlights = list.Highlights();
        for (float distance : {200.f, 700.f, -700.f, -200.f}) {
            list.Scroll(distance);
            utassert(StrEq(list.Copy(), selected));
        }
        utassert(list.Highlights() == highlights);
        StrFree(selected);
    }
}

void ARemovedRowStillEndsTheSelection() {
    for (RowText kind : kKinds) {
        // In view, in the middle and at the very top, where removing a row
        // moves the others as a scroll does.
        for (int removed : {1, 0}) {
            ListFixture list(kind);
            list.Select((float)removed * 40 + 1, 330);
            utassert(StrEq(list.Copy(), Lines(removed, 8)));
            list.SetRows(removed);
            utassert(!list.HasSelection());
            list.SetRows(-1);
            utassert(!list.HasSelection());
        }
        {
            // Nor does a scroll that scrolled nothing explain where it went.
            ListFixture list(kind);
            list.Select(1, 330);
            for (float distance : {0.f, -60.f})
                TestSimulateScrollWheel(list.win, {150, 200}, {0, -distance});
            TestAdvanceClock(list.app, 1000);
            list.SetRows(0);
            utassert(!list.HasSelection());
        }
        // Out of view, as soon as its place comes back into view.
        ListFixture list(kind);
        list.Select(41, 330);
        list.Scroll(160);
        utassert(StrEq(list.Copy(), Lines(1, 8)));
        list.SetRows(1);
        list.Scroll(-160);
        utassert(!list.HasSelection());
    }
}

void AJumpPastEveryRowInViewClearsTheSelection() {
    for (RowText kind : kKinds) {
        ListFixture list(kind);
        list.Select(41, 330);
        list.Wheel(150, 200, 4000);
        utassert(!list.HasSelection());
        utassert(!len(list.Copy()));
    }
}

void APressAfterScrollingStartsOver() {
    for (RowText kind : kKinds) {
        ListFixture list(kind);
        list.Select(41, 330);
        list.Scroll(600);
        list.Select(41, 90);
        utassert(StrEq(list.Copy(), Lines(16, 17)));
    }
}

void AShiftClickFarFromTheSelectionStartsOver() {
    for (RowText kind : kKinds) {
        ListFixture list(kind);
        list.Select(41, 130);
        list.Scroll(1200);
        Modifiers shift;
        shift.shift = true;
        TestSimulateMouseDown(list.win, {280, 90}, MouseButton::Left, shift);
        list.Draw();
        TestSimulateMouseUp(list.win, {280, 90}, MouseButton::Left, shift);
        list.Draw();
        utassert(!list.HasSelection());
    }
}

void ADragHeldAtTheEdgeScrollsAndSelectsEveryRow() {
    for (RowText kind : kKinds) {
        ListFixture list(kind);
        // Rows without a gap: the edge that scrolls is one that cuts text off.
        list.View()->rowHeight = 26;
        list.Draw();
        list.Press(1, 1);
        list.Move(280, 396);
        for (int i = 0; i < 300; i++) {
            TestAdvanceClock(list.app, 16);
            list.Draw();
        }
        list.Release(280, 396);
        Str copied = StrDup(list.Copy());
        int rows = LineCount(copied);
        utassert(rows > 20);
        // The pointer may sit within the last row.
        utassert(StrStartsWith(Lines(0, rows - 1), copied));
        StrFree(copied);
    }
}

void RowsThatClipTheirTextEndTheSelectionOutOfView() {
    for (RowText kind : kKinds) {
        for (bool uneven : {false, true}) {
            ListFixture list(kind, uneven, true);
            list.View()->clipped = true;
            list.Draw();
            list.Select(41, 330);
            Str selected = StrDup(list.Copy());
            utassert(StrStartsWith(selected, StrL("Row 0")));
            list.Scroll(10);
            utassert(StrEq(list.Copy(), selected));
            for (float distance : {120.f, 700.f, -700.f, -120.f}) {
                list.Scroll(distance);
                utassert(!list.HasSelection());
            }
            StrFree(selected);
        }
    }
}

// The text over the list stays, but says nothing about where the rows went.
void TextThatDoesNotScrollIsNotMistakenForARow() {
    for (RowText kind : kKinds) {
        ListFixture list(kind);
        list.View()->overlay = true;
        list.Draw();
        list.Select(41, 330);
        for (float distance : {160.f, 600.f, -600.f, -160.f}) {
            list.Scroll(distance);
            utassert(StrEq(list.Copy(), Lines(1, 8)));
        }
        list.Scroll(160);
        list.Wheel(150, 200, 4000);
        utassert(!len(list.Copy()));
    }
}

// A scroll container that draws all of its rows drops one only when it is
// removed, in view or not.
void ARowRemovedFromAPlainContainerEndsTheSelection() {
    for (RowText kind : kKinds) {
        ListFixture list(kind);
        list.View()->drawsAll = true;
        list.View()->count = 30;
        list.Draw();
        list.Select(41, 330);
        list.Scroll(600);
        utassert(StrEq(list.Copy(), Lines(1, 8)));
        list.Scroll(-600);
        list.Scroll(800);
        list.Select(241, 390);
        utassert(StrEq(list.Copy(), Lines(26, 29)));
        list.Scroll(-800);
        list.View()->count = 29;
        list.Draw();
        utassert(!list.HasSelection());
    }
}

// Once a list scrolled rows out, others that go without a scroll may belong
// between those and the ones in view.
void RowsPushedOutNeverLeaveAHole() {
    for (RowText kind : kKinds) {
        for (bool clipped : {false, true}) {
            ListFixture list(kind);
            list.View()->clipped = clipped;
            list.Draw();
            list.Press(1, 1);
            list.Move(280, 50);
            list.Scroll(800);
            list.Move(280, 390);
            list.Release(280, 390);
            list.Scroll(-400);
            utassert(StrEq(list.Copy(), Lines(0, 29)) == !clipped);
            list.View()->composer = 100;
            list.Draw();
            Str copied = list.Copy();
            utassert(!len(copied) || StrEq(copied, Lines(0, 29)));
        }
        // The application scrolls under a selection from the header.
        ListFixture list(kind, false, true);
        list.Select(1, 330);
        Str selected = StrDup(list.Copy());
        list.Scroll(60);
        utassert(StrEq(list.Copy(), selected));
        list.View()->list.offset = 120;
        list.Draw();
        Str copied = list.Copy();
        utassert(!len(copied) || StrEq(copied, selected));
        StrFree(selected);
    }
}

void ADragGoesOnWhenARowItNeverReachedIsPushedOut() {
    for (RowText kind : kKinds) {
        ListFixture list(kind);
        list.Press(1, 201);
        list.Move(280, 210);
        list.Scroll(60);
        // The last rows in view leave, below the pointer.
        list.View()->composer = 100;
        list.Draw();
        list.Move(280, 250);
        list.Release(280, 250);
        utassert(StrEq(list.Copy(), Lines(5, 7)));
    }
}

// Two lists that scroll together, as the sides of a diff.
void RowsOfAListBesideStayInOrder() {
    for (RowText kind : {RowText::Markdown, RowText::Plain}) {
        ListFixture list(kind);
        list.View()->beside = true;
        list.View()->together = true;
        list.Draw();
        list.Press(1, 41);
        list.Move(590, 130);
        list.Release(590, 130);
        // Paint order: the rest of one side comes before the other.
        Str selected = StrDup(list.Copy());
        utassert(StrStartsWith(selected, StrL("Row 1:")));
        utassert(StrEndsWith(selected, StrL("Side 3")));
        for (float distance : {60.f, 60.f, 600.f, -600.f, -120.f}) {
            list.Scroll(distance);
            Str copied = list.Copy();
            utassert(StrStartsWith(copied, StrL("Row 1:")));
            utassert(StrEndsWith(copied, Lines(1, 3, "", "Side %d")));
        }
        StrFree(selected);
    }
}

void ScrollingSomethingElseLeavesTheRowsOutOfViewAlone() {
    for (RowText kind : kKinds) {
        ListFixture list(kind, true);
        list.View()->beside = true;
        list.Draw();
        // Rust ends it at 330, in the blank between two rows. An end sticks to
        // the nearest text here, which is that of the other list.
        list.Select(51, 345);
        Str selected = StrDup(list.Copy());
        list.Scroll(160);
        for (float distance : {60.f, 60.f, 60.f, -60.f, -60.f, -60.f, -60.f}) {
            list.Wheel(540, 200, distance);
            utassert(StrEq(list.Copy(), selected));
        }
        list.Scroll(20);
        utassert(StrEq(list.Copy(), selected));
        list.Scroll(-180);
        utassert(StrEq(list.Copy(), selected));
        StrFree(selected);
    }
}

// Selecting text focuses its view. Copy still finds the selection once that
// row is gone, as when nothing drawn has the focus.
void ARowOutOfViewAnswersForItsDocument() {
    ListFixture list(RowText::MarkdownState);
    list.Select(41, 130);
    list.Scroll(600);
    TextViewState* state = list.View()->states[2].Get(list.app);
    char text[64];
    int n = state->SelectedText(list.win, text, (int)sizeof(text));
    utassert(StrEq(Str(text, n), Lines(2, 2)));
    state = list.View()->states[5].Get(list.app);
    utassert(state->SelectedText(list.win, text, (int)sizeof(text)) == 0);
}

// SelectableText draws no handles.
const RowText kTouchKinds[] = {RowText::Markdown, RowText::MarkdownState};

void ATouchHandleDragsOnFromAnEndOutOfView() {
    for (RowText kind : kTouchKinds) {
        ListFixture list(kind);
        // A long press on the first word of row 1, dragged on to row 8.
        Point start = {10, 50};
        list.LongPress(TouchPhase::Started, start, start);
        list.LongPress(TouchPhase::Moved, start, {400, 330});
        list.LongPress(TouchPhase::Ended, start, {400, 330});
        utassert(LineCount(list.Copy()) == 8);
        list.Scroll(160);
        TouchSelectionSnapshot handles;
        utassert(WindowSelectionTouchSnapshot(list.win, &handles));
        utassert(!handles.IsEdgeVisible(SelectionEdge::Start));
        utassert(handles.IsEdgeVisible(SelectionEdge::End));

        Point knob = {handles.end.x, handles.end.Bottom() + 6};
        list.DragHandle(knob, {knob.x, knob.y + 80});
        Str copied = list.Copy();
        utassert(LineCount(copied) == 10);
        // The knob may sit within the last word.
        utassert(StrStartsWith(Lines(1, 10), copied));
    }
}

// The finger is on the handle, not on the text that the handle reaches.
void ATouchHandleDraggedToAHeaderKeepsTheRows() {
    for (RowText kind : kTouchKinds) {
        ListFixture list(kind, false, true);
        Point start = {10, 250};
        list.LongPress(TouchPhase::Started, start, start);
        list.LongPress(TouchPhase::Ended, start, start);
        TouchSelectionSnapshot handles;
        utassert(WindowSelectionTouchSnapshot(list.win, &handles));
        Point knob = {handles.start.x, handles.start.y - 6};
        list.DragHandle(knob, {knob.x, knob.y - handles.start.y + 4});
        Str selected = StrDup(list.Copy());
        utassert(StrStartsWith(selected, StrL("Header\nRow 0")));
        for (float distance : {60.f, 60.f, 400.f, -400.f, -120.f}) {
            list.Scroll(distance);
            utassert(StrEq(list.Copy(), selected));
        }
        StrFree(selected);
    }
}

// A container as tall as its rows shrinks along when it loses the last one.
void TheLastRowRemovedEndsTheSelection() {
    for (RowText kind : kKinds) {
        ListFixture list(kind);
        list.View()->drawsAll = true;
        list.View()->fitsRows = true;
        list.View()->count = 5;
        list.Draw();
        list.Select(41, 190);
        utassert(StrEq(list.Copy(), Lines(1, 4)));
        list.View()->count = 4;
        list.Draw();
        utassert(!list.HasSelection());
    }
}

// Removed at rest, and scrolled so that its place is out of view.
void TextRemovedOutsideAVirtualListLeavesTheRestSelected() {
    for (RowText kind : {RowText::Markdown, RowText::Plain}) {
        for (float scrolled : {0.f, 60.f}) {
            ListFixture page(kind);
            page.View()->drawsAll = true;
            page.View()->count = 30;
            page.View()->thinking = 1;
            page.Draw();
            page.Select(1, 185);
            Str want = fmt("%s\nThinking\n%s", Lines(0, 0), Lines(1, 3));
            utassert(StrEq(page.Copy(), want));
            page.Scroll(scrolled);
            page.View()->thinking = -1;
            page.Draw();
            utassert(StrEq(page.Copy(), Lines(0, 3)));
        }
    }
}

// The row is still drawn, so the line did not scroll out with it.
void TextRemovedFromARowInViewLeavesTheRestSelected() {
    for (RowText kind : {RowText::Markdown, RowText::Plain}) {
        ListFixture list(kind, true);
        for (float& size : list.View()->sizes) size = kRowHeight;
        list.View()->sizes[6] = kRowHeight * 2;
        list.View()->thinking = 6;
        list.Draw();
        list.Select(1, 385);
        list.Scroll(120);
        Str want = fmt("%s\nThinking\n%s", Lines(0, 5), Lines(6, 8));
        utassert(StrEq(list.Copy(), want));
        list.View()->thinking = -1;
        list.View()->sizes[6] = kRowHeight;
        list.Draw();
        utassert(StrEq(list.Copy(), Lines(0, 8)));
        list.Scroll(-120);
        utassert(StrEq(list.Copy(), Lines(0, 8)));
    }
}

} // namespace

void TestVirtualListSelection() {
    TestSuite("virtual_list_selection");
    ASelectionOutlivesTheRowsAtItsEnds();
    ASelectionKeepsTheCharactersItEndsAt();
    ASelectionLeavesByTheBottomToo();
    ADragThatScrollsSelectsMoreThanIsInView();
    ADragScrolledBackDropsTheRowsPastThePointer();
    RowsOfDifferentHeightsKeepTheirSelection();
    ARemovedRowStillEndsTheSelection();
    AJumpPastEveryRowInViewClearsTheSelection();
    APressAfterScrollingStartsOver();
    AShiftClickFarFromTheSelectionStartsOver();
    ADragHeldAtTheEdgeScrollsAndSelectsEveryRow();
    RowsThatClipTheirTextEndTheSelectionOutOfView();
    TextThatDoesNotScrollIsNotMistakenForARow();
    ARowRemovedFromAPlainContainerEndsTheSelection();
    RowsPushedOutNeverLeaveAHole();
    ADragGoesOnWhenARowItNeverReachedIsPushedOut();
    RowsOfAListBesideStayInOrder();
    ScrollingSomethingElseLeavesTheRowsOutOfViewAlone();
    ARowOutOfViewAnswersForItsDocument();
    ATouchHandleDragsOnFromAnEndOutOfView();
    ATouchHandleDraggedToAHeaderKeepsTheRows();
    TheLastRowRemovedEndsTheSelection();
    TextRemovedOutsideAVirtualListLeavesTheRestSelected();
    TextRemovedFromARowInViewLeavesTheRestSelected();
}
