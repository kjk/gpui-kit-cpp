/* Ported from crates/kit/tests/integration/virtual_list_selection.rs: a text
 * selection over the rows of a virtual list that scrolls them out of view.
 *
 * What Rust does with uniform_list and list is one VirtualList here, with and
 * without a size array. */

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
    // Other text that scrolls, beside the list.
    bool sidebar = false;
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
        Notify(cx);
    }

    static void OnSideScroll(ListView* self, Ctx* cx, const ScrollEvent* ev) {
        self->side.offset = ev->offsetY;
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
        if (self->sidebar) {
            VirtualListOpts opts;
            opts.count = kRowCount;
            opts.rowH = kRowHeight;
            opts.viewH = height;
            opts.handle = &self->side;
            opts.scrollId = HashClickId(StrL("side"));
            opts.onScroll = Listen(cx, &OnSideScroll);
            opts.row = &SideRow;
            opts.user = self;
            body->Child(Div(cx->a)
                            ->W(120)
                            ->H(height)
                            ->ContainTextSelection(StrL("sidebar-text"))
                            ->Child(VirtualList::New(cx, StrL("side"), opts)));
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

// What the tests compare, which outlives the frames that a copy draws.
Arena* gText = nullptr;

struct SelectionFixture {
    App* app = nullptr;
    Window* win = nullptr;

    ~SelectionFixture() { TestAppFree(app); }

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
        Move(400, to);
        Release(400, to);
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
    // What Copy writes, less the blank lines Markdown copies between rows.
    // Empty when it writes nothing.
    Str Copy() {
        TestWriteToClipboard(StrL(""));
        TestSimulateKeystrokes(win, "secondary-c");
        Str copied = TestReadFromClipboard(gText);
        StrBuilder out(gText);
        for (int i = 0; i < len(copied); i++) {
            bool blank = copied.s[i] == '\n' &&
                         (!len(out) || out.els[len(out) - 1] == '\n' ||
                          i + 1 == len(copied));
            if (!blank) out.AppendChar(copied.s[i]);
        }
        return Str(out.els, len(out));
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
            int from = 0;
            int to = 0;
            if (hi > lo &&
                TextHitSelected(&win->paint, lo, hi, hit.docOff, len(hit.text),
                                &from, &to) &&
                bottom > std::max(hit.bounds.y, hit.contentMask.y))
                n++;
        }
        return n;
    }
};

struct ListFixture : SelectionFixture {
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
};

// Any other layout, of texts and lists that a test makes up.
struct PageView {
    RowText kind = RowText::Markdown;
    El* (*content)(PageView* self, Ctx* cx) = nullptr;
    El* (*row)(PageView* self, Ctx* cx, int ix) = nullptr;
    VirtualListScrollHandle lists[2];
    int count = kRowCount;
    float rowHeight = kRowHeight;
    const float* sizes = nullptr;
    // What a list draws just out of view.
    float overdraw = 0;
    // Draws every row, in a plain scroll container.
    bool drawsAll = false;
    // The lists scroll together, or the one beside the other at all.
    bool together = false;
    bool scrolls = false;
    bool clipsSize = false;
    int clippedRow = -1;

    static void OnScroll(PageView* self, Ctx* cx, const ScrollEvent* ev,
                         int64_t list) {
        bool sideways = self->lists[list].axis == Axis::Horizontal;
        float offset = sideways ? ev->offsetX : ev->offsetY;
        self->lists[list].offset = offset;
        if (self->together) self->lists[1 - list].offset = offset;
        Notify(cx);
    }

    static El* Text(PageView* self, Ctx* cx, Str id, Str text) {
        ListView view;
        view.kind = self->kind;
        return ListView::Text(&view, cx, id, text, -1);
    }

    static El* Row(void* user, Ctx* cx, int ix) {
        auto* self = (PageView*)user;
        return self->row(self, cx, ix);
    }

    // A list as tall as `height`, or a container with all of its rows.
    static El* Rows(PageView* self, Ctx* cx, Str id, int list, float height,
                    VirtualRowFn row = &Row) {
        if (self->drawsAll) {
            El* all = Div(cx->a)
                          ->Id(id)
                          ->W(kFill)
                          ->H(height)
                          ->FlexCol()
                          ->ScrollY(self->lists[list].offset)
                          ->ScrollId(HashClickId(id))
                          ->OnScroll(Listen(cx, &OnScroll, list));
            for (int i = 0; i < self->count; i++)
                all->Child(row(self, cx, i)->Shrink0());
            return all;
        }
        VirtualListOpts opts;
        opts.count = self->count;
        opts.rowH = self->rowHeight;
        opts.sizes = self->sizes;
        opts.viewH = height;
        opts.overdraw = self->overdraw;
        opts.handle = &self->lists[list];
        opts.scrollId = HashClickId(id);
        opts.onScroll = Listen(cx, &OnScroll, list);
        opts.row = row;
        opts.user = self;
        return VirtualList::New(cx, id, opts);
    }

    static El* Render(PageView* self, Ctx* cx) {
        return Div(cx->a)->W(600)->H(400)->FlexCol()->Child(
            self->content(self, cx));
    }
};

struct PageFixture : SelectionFixture {
    Entity<PageView> entity;

    // The page draws nothing until Open.
    explicit PageFixture(RowText kind) {
        app = TestAppNew();
        entity = EntityNew<PageView>(app);
        View()->kind = kind;
    }
    PageView* View() { return entity.Get(app); }
    void Open() {
        win = TestWindowOpen(app, entity, 600, 400, 1);
        Draw();
    }
};

Str Lines(int first, int last, const char* before = "",
          const char* name = "Row %d: some text to select") {
    StrBuilder out(gText);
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
            list.Scroll(20);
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
            // The application scrolls under a selection from the header.
            for (bool uneven : {false, true}) {
                ListFixture header(kind, uneven, true);
                header.View()->clipped = clipped;
                header.Draw();
                header.Select(1, 330);
                Str selected = StrDup(header.Copy());
                utassert(StrStartsWith(selected, StrL("Header")));
                header.Scroll(60);
                utassert(StrEq(header.Copy(), selected) == !clipped);
                header.View()->list.offset = 120;
                header.Draw();
                Str left = header.Copy();
                utassert(!len(left) || StrEq(left, selected));
                StrFree(selected);
            }
        }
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

void ScrollingSomethingElseLeavesTheRowsOutOfViewAlone() {
    for (RowText kind : kKinds) {
        ListFixture list(kind, true);
        list.View()->sidebar = true;
        list.Draw();
        // It ends in the blank between two rows.
        list.Select(51, 330);
        Str selected = StrDup(list.Copy());
        list.Scroll(160);
        for (float distance :
             {60.f, 60.f, 60.f, 60.f, -60.f, -60.f, -60.f, -60.f, -60.f}) {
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
        // The last in a frame that scrolls.
        for (float scrolled : {0.f, 60.f, 30.f}) {
            ListFixture page(kind);
            page.View()->drawsAll = true;
            page.View()->count = 30;
            page.View()->thinking = 1;
            page.Draw();
            page.Select(1, 185);
            Str want = StrDup(
                gText, fmt("%s\nThinking\n%s", Lines(0, 0), Lines(1, 3)));
            utassert(StrEq(page.Copy(), want));
            page.Scroll(scrolled);
            page.View()->thinking = -1;
            if (scrolled == 30) page.Wheel(150, 200, 20);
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
        Str want =
            StrDup(gText, fmt("%s\nThinking\n%s", Lines(0, 5), Lines(6, 8)));
        utassert(StrEq(list.Copy(), want));
        list.View()->thinking = -1;
        list.View()->sizes[6] = kRowHeight;
        list.Draw();
        utassert(StrEq(list.Copy(), Lines(0, 8)));
        list.Scroll(-120);
        utassert(StrEq(list.Copy(), Lines(0, 8)));
    }
}

// The word of a double click is a TextView's own, and goes with it. Plain text
// hands it to the window, which follows its row.
void ADoubleClickedWordGoesWithItsView() {
    for (RowText kind : kKinds) {
        ListFixture list(kind);
        TestSimulateMouseDown(list.win, {10, 50}, MouseButton::Left, {}, 2);
        TestSimulateMouseUp(list.win, {10, 50}, MouseButton::Left, {}, 2);
        list.Draw();
        utassert(StrEq(list.Copy(), StrL("Row")));
        list.Scroll(120);
        utassert(StrEq(list.Copy(), StrL("Row")) == (kind == RowText::Plain));
        list.Scroll(-120);
        utassert(list.HasSelection() == (kind == RowText::Plain));
    }
}

const RowText kPageKinds[] = {RowText::Markdown, RowText::Plain};

Str Id(Ctx* cx, const char* name, int ix) {
    return StrDup(cx->a, fmt("%s-%d", Str(name), ix));
}

// A row may hold text the selection passes beside, which is not highlighted
// and must not be copied once the row is out of view either.
void ARowOutOfViewCopiesOnlyWhatItHadHighlighted() {
    for (RowText kind : kPageKinds) {
        PageFixture list(kind);
        list.View()->rowHeight = kRowHeight * 2;
        list.View()->row = [](PageView* self, Ctx* cx, int ix) {
            El* row = Div(cx->a)
                          ->Id(Id(cx, "row", ix))
                          ->W(kFill)
                          ->H(kRowHeight * 2)
                          ->FlexRow();
            for (const char* name : {"L", "R"}) {
                El* column = Div(cx->a)->W(300)->FlexCol();
                for (int line = 0; line < 2; line++) {
                    column
                        ->Child(Div(cx->a)
                                    ->W(kFill)
                                    ->H(kRowHeight)
                                    ->Child(PageView::Text(
                                        self, cx, Id(cx, name, line),
                                        StrDup(cx->a, fmt("%d%s%d", ix,
                                                          Str(name), line)))));
                }
                row->Child(column);
            }
            return row;
        };
        list.View()->content = [](PageView* self, Ctx* cx) {
            return PageView::Rows(self, cx, StrL("rows"), 0, 400);
        };
        list.Open();
        // From the second line on the left of row 0 to the first of row 2, and
        // from the second line on the right of row 1 up to the same.
        const Point drags[][2] = {{{1, 45}, {290, 170}}, {{590, 130}, {1, 45}}};
        for (const auto& drag : drags) {
            list.Press(drag[0].x, drag[0].y);
            list.Move(drag[1].x, drag[1].y);
            list.Release(drag[1].x, drag[1].y);
            Str selected = StrDup(list.Copy());
            int highlights = list.Highlights();
            utassert(StrStartsWith(selected, StrL("0L1\n0R1\n1L0")));
            for (float distance : {90.f, 400.f, -400.f, -90.f}) {
                list.Scroll(distance);
                utassert(StrEq(list.Copy(), selected));
            }
            utassert(list.Highlights() == highlights);
            StrFree(selected);
        }
    }
}

template <char kName>
El* SideRow(void* user, Ctx* cx, int ix) {
    const char name[] = {kName, 0};
    return Div(cx->a)
        ->W(kFill)
        ->H(kRowHeight)
        ->Child(PageView::Text((PageView*)user, cx, Id(cx, "row", ix),
                               StrDup(cx->a, fmt("%s%d", Str(name), ix))));
}

// Two lists that scroll together, as the sides of a diff.
void RowsOfAListBesideStayOutOfTheSelection() {
    for (RowText kind : kPageKinds) {
        PageFixture lists(kind);
        lists.View()->together = true;
        lists.View()->content = [](PageView* self, Ctx* cx) {
            return Div(cx->a)
                ->FlexRow()
                ->Child(Div(cx->a)->W(300)->H(400)->Child(
                    PageView::Rows(self, cx, StrL("L"), 0, 400, &SideRow<'L'>)))
                ->Child(Div(cx->a)->W(300)->H(400)->Child(PageView::Rows(
                    self, cx, StrL("R"), 1, 400, &SideRow<'R'>)));
        };
        lists.Open();

        // A drag down the left side, held while it scrolls.
        lists.Press(1, 41);
        lists.Move(200, 330);
        utassert(StrEq(lists.Copy(), Lines(1, 8, "", "L%d")));
        lists.Scroll(200);
        lists.Move(200, 331);
        utassert(StrEq(lists.Copy(), Lines(1, 13, "", "L%d")));
        lists.Release(200, 331);
        for (float distance : {600.f, -600.f, -200.f}) {
            lists.Scroll(distance);
            utassert(StrEq(lists.Copy(), Lines(1, 13, "", "L%d")));
        }

        // The same up the right side, where the rows leave by the bottom.
        lists.Scroll(800);
        lists.Press(590, 330);
        lists.Move(301, 41);
        lists.Scroll(-200);
        lists.Move(301, 42);
        lists.Release(301, 42);
        utassert(StrEq(lists.Copy(), Lines(16, 28, "", "R%d")));
        lists.Scroll(-600);
        utassert(StrEq(lists.Copy(), Lines(16, 28, "", "R%d")));
        lists.Scroll(-200);

        // Across both.
        lists.Press(1, 41);
        lists.Move(590, 130);
        lists.Release(590, 130);
        for (float distance : {0.f, 60.f, 60.f, 600.f, -600.f, -120.f}) {
            lists.Scroll(distance);
            Str want = StrDup(gText, fmt("%s\n%s", Lines(1, 3, "", "L%d"),
                                         Lines(1, 3, "", "R%d")));
            utassert(StrEq(lists.Copy(), want));
        }
    }
}

// Rows leave by the side, each with lines above and below one another.
void ASelectionOutlivesTheColumnsOfAHorizontalList() {
    for (RowText kind : kPageKinds) {
        PageFixture list(kind);
        list.View()->lists[0].axis = Axis::Horizontal;
        list.View()->content = [](PageView* self, Ctx* cx) {
            VirtualListOpts opts;
            opts.count = 50;
            opts.rowH = 150;
            opts.viewW = 600;
            opts.handle = &self->lists[0];
            opts.scrollId = HashClickId(StrL("columns"));
            opts.onScroll = Listen(cx, &PageView::OnScroll, 0);
            opts.row = [](void* user, Ctx* cx, int ix) {
                El* column = Div(cx->a)->W(150)->H(400)->FlexCol();
                for (int line = 0; line < 4; line++) {
                    column->Child(Div(cx->a)
                                      ->W(kFill)
                                      ->H(kRowHeight)
                                      ->Child(PageView::Text(
                                          (PageView*)user, cx,
                                          StrDup(cx->a, fmt("%d-%d", ix, line)),
                                          StrDup(cx->a, fmt("Column %d line %d",
                                                            ix, line)))));
                }
                return column;
            };
            opts.user = self;
            return Div(cx->a)->W(600)->H(400)->Child(
                h_virtual_list(cx, StrL("columns"), opts));
        };
        list.Open();
        list.Press(1, 5);
        list.Move(590, 130);
        list.Release(590, 130);
        Str selected = StrDup(list.Copy());
        utassert(LineCount(selected) == 16);
        for (float distance : {60.f, 60.f, 60.f, 60.f, 200.f, -200.f, -60.f,
                               -60.f, -60.f, -60.f}) {
            TestSimulateScrollWheel(list.win, {300, 100}, {-distance, 0});
            list.Draw();
            utassert(StrEq(list.Copy(), selected));
        }
        StrFree(selected);
    }
}

// Text beside the list that stays where it is, or scrolls on its own, has
// other rows level with it after every scroll. What is copied is what is
// highlighted, until an end of the selection leaves.
void ASelectionFromTextBesideTheListDoesNotFollowItsRows() {
    for (RowText kind : kPageKinds) {
        for (bool scrolls : {false, true}) {
            PageFixture list(kind);
            list.View()->scrolls = scrolls;
            list.View()->content = [](PageView* self, Ctx* cx) {
                El* beside = Div(cx->a)->W(300)->H(400);
                if (self->scrolls) {
                    beside->Child(PageView::Rows(self, cx, StrL("L"), 0, 400,
                                                 &SideRow<'L'>));
                } else {
                    beside->PadT(80)->Child(
                        PageView::Text(self, cx, StrL("label"), StrL("Label")));
                }
                return Div(cx->a)->FlexRow()->Child(beside)->Child(
                    Div(cx->a)->W(300)->H(400)->Child(PageView::Rows(
                        self, cx, StrL("R"), 1, 400, &SideRow<'R'>)));
            };
            list.Open();
            list.Press(1, 85);
            list.Move(590, 290);
            list.Release(590, 290);
            Str selected = list.Copy();
            utassert(!StrContains(selected, StrL("R1\n")));
            utassert(StrEndsWith(selected, StrL("R2\nR3\nR4\nR5\nR6\nR7")));
            list.Wheel(400, 200, 60);
            Str copied = list.Copy();
            utassert(!StrContains(copied, StrL("R1\n")));
            utassert(StrEndsWith(copied, StrL("R7")));
            for (int i = 0; i < 7; i++) list.Wheel(400, 200, 400.f / 7);
            utassert(!list.HasSelection());
        }
    }
}

// Rows may be grouped by an element id of their own. Those of the same group
// that are still in view do not tell why one was dropped.
void RowsOfAGroupPushedOutNeverLeaveAHole() {
    for (RowText kind : kPageKinds) {
        PageFixture list(kind);
        list.View()->overdraw = 100;
        list.View()->row = [](PageView* self, Ctx* cx, int ix) {
            return Div(cx->a)
                ->Id(Id(cx, "group", (ix + 4) / 5))
                ->W(kFill)
                ->H(kRowHeight)
                ->Child(PageView::Text(
                    self, cx, Id(cx, "row", ix),
                    StrDup(cx->a, fmt("Row %d: some text to select", ix))));
        };
        list.View()->content = [](PageView* self, Ctx* cx) {
            return PageView::Rows(self, cx, StrL("rows"), 0, 400);
        };
        list.Open();
        list.Select(1, 330);
        list.Scroll(45);
        utassert(StrEq(list.Copy(), Lines(0, 8)));
        list.View()->lists[0].offset += 80;
        list.Draw();
        Str copied = list.Copy();
        utassert(!len(copied) || StrEq(copied, Lines(0, 8)));
    }
}

// The rows of one list in `copied` are in order. Their count.
int OrderedRows(Str copied, char name) {
    int count = 0;
    int last = -1;
    for (int i = 0; i < len(copied); i++) {
        if (copied.s[i] != name || (i > 0 && copied.s[i - 1] != '\n')) continue;
        int row = 0;
        for (i++; i < len(copied) && copied.s[i] != '\n'; i++)
            row = row * 10 + copied.s[i] - '0';
        utassert(row > last);
        last = row;
        count++;
    }
    return count;
}

// Lists without an element id of their own, where only their viewports tell
// two apart.
void RowsOfAListBelowStayInOrder() {
    for (RowText kind : kPageKinds) {
        PageFixture lists(kind);
        lists.View()->overdraw = 100;
        lists.View()->content = [](PageView* self, Ctx* cx) {
            return Div(cx->a)
                ->FlexCol()
                ->Child(
                    PageView::Rows(self, cx, StrL("A"), 0, 200, &SideRow<'A'>))
                ->Child(
                    PageView::Rows(self, cx, StrL("B"), 1, 200, &SideRow<'B'>));
        };
        lists.Open();
        lists.Wheel(100, 100, 80);
        lists.Wheel(100, 300, 120);
        lists.Select(41, 290);
        Str selected = lists.Copy();
        utassert(StrStartsWith(selected, StrL("A3")));
        utassert(StrEndsWith(selected, StrL("B5")));
        for (float y : {100.f, 300.f}) {
            lists.Wheel(100, y, -80);
            Str copied = lists.Copy();
            utassert(OrderedRows(copied, 'A') > 0);
            utassert(OrderedRows(copied, 'B') > 0);
            int lastA = -1;
            int firstB = -1;
            for (int i = 0; i < len(copied); i++) {
                if (copied.s[i] == 'A') lastA = i;
                if (copied.s[i] == 'B' && firstB < 0) firstB = i;
            }
            utassert(lastA < firstB);
        }

        // Down to the space below the text of B4, which then leaves by the
        // top, and rows of A by the bottom.
        lists.Wheel(100, 100, 80);
        lists.Select(41, 314);
        int rows = OrderedRows(lists.Copy(), 'A');
        utassert(rows > 0);
        lists.Wheel(100, 300, 100);
        lists.Wheel(100, 300, 100);
        lists.Wheel(100, 100, -80);
        utassert(OrderedRows(lists.Copy(), 'A') == rows);
    }
}

// Text in a pane of its own reaches down past the list, but does not show
// there.
void ASelectionFromAPaneAboveKeepsItsRows() {
    for (RowText kind : kPageKinds) {
        PageFixture list(kind);
        list.View()->row = [](PageView* self, Ctx* cx, int ix) {
            return Div(cx->a)
                ->W(kFill)
                ->H(kRowHeight)
                ->Child(PageView::Text(
                    self, cx, Id(cx, "row", ix),
                    StrDup(cx->a, fmt("Row %d: some text to select", ix))));
        };
        list.View()->content = [](PageView* self, Ctx* cx) {
            StrBuilder intro(cx->a);
            for (int i = 0; i < 160; i++) intro.Append(StrL("introduction "));
            return Div(cx->a)
                ->FlexCol()
                ->Child(Div(cx->a)
                            ->Id(StrL("intro"))
                            ->W(kFill)
                            ->H(100)
                            ->Shrink0()
                            ->FlexCol()
                            ->ScrollY(self->lists[1].offset)
                            ->ScrollId(HashClickId(StrL("intro")))
                            ->OnScroll(Listen(cx, &PageView::OnScroll, 1))
                            ->Child(PageView::Text(self, cx, StrL("text"),
                                                   Str(intro.els, len(intro)))
                                        ->Shrink0()))
                ->Child(PageView::Rows(self, cx, StrL("rows"), 0, 300));
        };
        list.Open();
        list.Select(5, 330);
        for (float distance : {0.f, 45.f, 100.f, 400.f, -400.f, -145.f}) {
            list.Scroll(distance);
            Str copied = list.Copy();
            utassert(StrStartsWith(copied, StrL("introduction")));
            // The first line is as much of it as the points reach.
            int rows = 0;
            while (rows < len(copied) && copied.s[rows] != '\n') rows++;
            rows = std::min(rows + 1, len(copied));
            utassert(
                StrEq(Str(copied.s + rows, len(copied) - rows), Lines(0, 5)));
        }
    }
}

// What a drag copies, then after each scroll.
struct Copies {
    Str text[10];
    int count = 0;

    ~Copies() {
        for (int i = 0; i < count; i++) StrFree(text[i]);
    }
    void Add(Str copy) { text[count++] = StrDup(copy); }
};

// A list copied the same as a container that draws all of its rows, up to
// where it gave the selection up, if it may.
void CheckCopies(const Copies& list, const Copies& container, bool mayClear) {
    int kept = list.count;
    while (mayClear && kept > 0 && !len(list.text[kept - 1])) kept--;
    for (int i = 0; i < kept; i++)
        utassert(StrEq(list.text[i], container.text[i]));
}

// The cells of a row may clip their text, each to itself, as in a list of
// files. A copy never mixes them up.
void CellsThatClipTheirTextAreNeverCopiedOutOfOrder() {
    const float cases[][3] = {{0, 5, 95}, {240, 65, 185}, {240, 185, 65}};
    for (RowText kind : kPageKinds) {
        for (bool clipsSize : {false, true}) {
            for (float overdraw : {0.f, 60.f}) {
                for (const auto& at : cases) {
                    Copies copies[2];
                    for (int drawsAll = 0; drawsAll < 2; drawsAll++) {
                        PageFixture page(kind);
                        PageView* view = page.View();
                        view->count = 60;
                        view->rowHeight = 30;
                        view->overdraw = overdraw;
                        view->drawsAll = drawsAll != 0;
                        view->clipsSize = clipsSize;
                        view->row = [](PageView* self, Ctx* cx, int ix) {
                            El* name =
                                Div(cx->a)->Flex1()->MinW(0)->ClipX()->ClipY();
                            El* size = Div(cx->a)->W(100);
                            if (self->clipsSize) size->ClipX()->ClipY();
                            name->Child(PageView::Text(
                                self, cx, Id(cx, "name", ix),
                                StrDup(cx->a, fmt("name %d", ix))));
                            size->Child(PageView::Text(
                                self, cx, Id(cx, "size", ix),
                                StrDup(cx->a, fmt("size %d", ix))));
                            return Div(cx->a)
                                ->W(kFill)
                                ->H(30)
                                ->FlexRow()
                                ->Child(name)
                                ->Child(size);
                        };
                        view->content = [](PageView* self, Ctx* cx) {
                            return PageView::Rows(self, cx, StrL("files"), 0,
                                                  400);
                        };
                        page.Open();
                        page.Scroll(at[0]);
                        page.Press(1, at[1]);
                        page.Move(590, at[2]);
                        page.Release(590, at[2]);
                        copies[drawsAll].Add(page.Copy());
                        for (float distance : {30.f, 330.f, -30.f, -30.f, -60.f,
                                               -240.f, 300.f, -60.f}) {
                            page.Scroll(distance);
                            copies[drawsAll].Add(page.Copy());
                        }
                    }
                    utassert(StrContains(copies[0].text[0], StrL("size")));
                    CheckCopies(copies[0], copies[1], true);
                }
            }
        }
    }
}

// Under a title, a list of rows with a name and a size, one or all of whose
// names are clipped to their cell.
const int kAllRows = -2;

void OpenPageOfFiles(PageFixture* page, float overdraw, int clippedRow) {
    PageView* view = page->View();
    view->count = 60;
    view->rowHeight = 30;
    view->overdraw = overdraw;
    view->clippedRow = clippedRow;
    view->row = [](PageView* self, Ctx* cx, int ix) {
        El* name = Div(cx->a)->Flex1()->MinW(0);
        if (self->clippedRow == ix || self->clippedRow == kAllRows)
            name->ClipX()->ClipY();
        name->Child(PageView::Text(self, cx, Id(cx, "name", ix),
                                   StrDup(cx->a, fmt("name %d", ix))));
        return Div(cx->a)->W(kFill)->H(30)->FlexRow()->Child(name)->Child(
            Div(cx->a)->W(100)->Child(
                PageView::Text(self, cx, Id(cx, "size", ix),
                               StrDup(cx->a, fmt("size %d", ix)))));
    };
    view->content = [](PageView* self, Ctx* cx) {
        return Div(cx->a)
            ->FlexCol()
            ->Child(Div(cx->a)->W(kFill)->H(40)->Shrink0()->Child(
                PageView::Text(self, cx, StrL("title"), StrL("Title"))))
            ->Child(PageView::Rows(self, cx, StrL("files"), 0, 360));
    };
    page->Open();
}

Str Files(int first, int last) {
    StrBuilder out(gText);
    out.Append(StrL("Title"));
    for (int i = first; i <= last; i++)
        out.Append(fmt("\nname %d\nsize %d", i, i));
    return Str(out.els, len(out));
}

// A drag passes rows that clip their text, then goes on to a title. The rows
// out of view are left out as a whole, not just the text they clip.
void ADragPastRowsThatClipTheirTextLeavesNoHole() {
    for (RowText kind : kPageKinds) {
        for (float overdraw : {0.f, 60.f}) {
            for (int clippedRow : {kAllRows, 1}) {
                PageFixture page(kind);
                OpenPageOfFiles(&page, overdraw, clippedRow);
                page.Press(590, 200);
                page.Move(590, 230);
                page.Scroll(60);
                page.Move(1, 5);
                page.Release(1, 5);
                utassert(StrEq(page.Copy(), Files(2, 5)));
                page.Scroll(-30);
                utassert(StrEq(page.Copy(), Files(1, 5)));
                page.Scroll(-30);
                utassert(StrEq(page.Copy(), Files(0, 5)));
            }
        }
    }
}

// A row that clips its text comes back into view next to rows that do not and
// are still out of view.
void ARowThatClipsItsTextReturnsAfterTheRowsOutOfView() {
    for (RowText kind : kPageKinds) {
        for (float overdraw : {0.f, 60.f}) {
            PageFixture page(kind);
            OpenPageOfFiles(&page, overdraw, 12);
            page.Scroll(240);
            page.Press(590, 145);
            page.Move(1, 5);
            page.Release(1, 5);
            utassert(StrEq(page.Copy(), Files(8, 11)));
            for (float distance : {180.f, -30.f, -30.f, -30.f, -90.f}) {
                page.Scroll(distance);
                utassert(StrEq(page.Copy(), Files(8, 11)));
            }
        }
    }
}

Str RowOf(Ctx* cx, int ix) {
    return StrDup(cx->a, fmt("Row %d: some text to select", ix));
}

// Rows with a space above their text.
El* PaddedRow(PageView* self, Ctx* cx, int ix) {
    return Div(cx->a)->W(kFill)->H(60)->PadT(20)->Child(
        PageView::Text(self, cx, Id(cx, "row", ix), RowOf(cx, ix)));
}

// Messages, one of them long, which ends well before its row does.
El* MessageRow(PageView* self, Ctx* cx, int ix) {
    Str body =
        ix == 1 ? StrL("Long\n\nLong\n\nLong\n\nLong\n\nLong") : RowOf(cx, ix);
    return Div(cx->a)
        ->W(kFill)
        ->H(ix == 1 ? 300.f : 60.f)
        ->Child(PageView::Text(self, cx, Id(cx, "row", ix), body));
}

// Cards that clip their text, with a space around each.
El* CardRow(PageView* self, Ctx* cx, int ix) {
    return Div(cx->a)->W(kFill)->H(70)->Pad(5)->Child(
        Div(cx->a)->SizeFull()->ClipX()->ClipY()->Child(
            PageView::Text(self, cx, Id(cx, "row", ix), RowOf(cx, ix))));
}

// Rows of which every other one clips its text.
El* MixedRow(PageView* self, Ctx* cx, int ix) {
    El* row = Div(cx->a)->W(kFill)->H(60);
    if (ix % 2 == 1) row->ClipX()->ClipY();
    return row
        ->Child(PageView::Text(self, cx, Id(cx, "row", ix), RowOf(cx, ix)));
}

// A drag that ends in a blank space of a list may end in the text before it, a
// title over the list. The list then selects what it would if it drew all of
// its rows, whatever that is after a scroll.
void ASelectionEndingInABlankSpaceIsThatOfAPlainContainer() {
    // How far the list is scrolled, and where the blank space and the text at
    // the other end are in the window.
    struct Layout {
        El* (*row)(PageView*, Ctx*, int);
        float height;
        bool mayClear;
        float scrolled;
        float blank;
        float last;
    };
    const Layout layouts[] = {{&PaddedRow, 60, false, 120, 50, 245},
                              {&MessageRow, 60, false, 120, 260, 350},
                              {&CardRow, 70, true, 410, 45, 270},
                              {&CardRow, 70, true, 415, 42, 265},
                              {&CardRow, 70, true, 350, 43, 270},
                              // Below the title, over the list.
                              {&MixedRow, 60, true, 120, 36, 225}};
    for (RowText kind : kPageKinds) {
        for (const Layout& layout : layouts) {
            for (int mode = 0; mode < 4; mode++) {
                bool down = (mode & 1) != 0;
                bool wheelInDrag = (mode & 2) != 0;
                Copies copies[2];
                for (int drawsAll = 0; drawsAll < 2; drawsAll++) {
                    PageFixture page(kind);
                    float sizes[40];
                    for (float& size : sizes) size = layout.height;
                    if (layout.row == &MessageRow) sizes[1] = 300;
                    PageView* view = page.View();
                    view->count = 40;
                    view->sizes = sizes;
                    view->overdraw = 60;
                    view->drawsAll = drawsAll != 0;
                    view->row = layout.row;
                    view->content = [](PageView* self, Ctx* cx) {
                        return Div(cx->a)
                            ->FlexCol()
                            ->Child(Div(cx->a)
                                        ->W(kFill)
                                        ->H(kRowHeight)
                                        ->Shrink0()
                                        ->Child(PageView::Text(self, cx,
                                                               StrL("title"),
                                                               StrL("Title"))))
                            ->Child(
                                PageView::Rows(self, cx, StrL("rows"), 0, 360));
                    };
                    page.Open();
                    page.Scroll(layout.scrolled);
                    Point blank = {400, layout.blank};
                    Point last = {6, layout.last};
                    Point from = down ? blank : last;
                    Point to = down ? last : blank;
                    page.Press(from.x, from.y);
                    page.Move(to.x, to.y);
                    if (wheelInDrag) {
                        page.Scroll(-90);
                        page.Scroll(90);
                    }
                    page.Release(to.x, to.y);
                    copies[drawsAll].Add(page.Copy());
                    for (float distance : {30.f, 30.f, 200.f, 300.f, -300.f,
                                           -200.f, -260.f, 200.f}) {
                        page.Scroll(distance);
                        copies[drawsAll].Add(page.Copy());
                    }
                }
                bool any = false;
                for (const Str& copy : copies[0].text) any |= len(copy) > 0;
                utassert(any || layout.mayClear);
                CheckCopies(copies[0], copies[1], layout.mayClear);
            }
        }
    }
}

} // namespace

void TestVirtualListSelection() {
    TestSuite("virtual_list_selection");
    gText = ArenaNew();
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
    ScrollingSomethingElseLeavesTheRowsOutOfViewAlone();
    ARowOutOfViewAnswersForItsDocument();
    ATouchHandleDragsOnFromAnEndOutOfView();
    ATouchHandleDraggedToAHeaderKeepsTheRows();
    TheLastRowRemovedEndsTheSelection();
    TextRemovedOutsideAVirtualListLeavesTheRestSelected();
    TextRemovedFromARowInViewLeavesTheRestSelected();
    ADoubleClickedWordGoesWithItsView();
    ARowOutOfViewCopiesOnlyWhatItHadHighlighted();
    RowsOfAListBesideStayOutOfTheSelection();
    ASelectionOutlivesTheColumnsOfAHorizontalList();
    ASelectionFromTextBesideTheListDoesNotFollowItsRows();
    RowsOfAGroupPushedOutNeverLeaveAHole();
    RowsOfAListBelowStayInOrder();
    ASelectionFromAPaneAboveKeepsItsRows();
    CellsThatClipTheirTextAreNeverCopiedOutOfOrder();
    ADragPastRowsThatClipTheirTextLeavesNoHole();
    ARowThatClipsItsTextReturnsAfterTheRowsOutOfView();
    ASelectionEndingInABlankSpaceIsThatOfAPlainContainer();
    ArenaDelete(gText);
}
