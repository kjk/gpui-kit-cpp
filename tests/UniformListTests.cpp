/* elements/uniform_list.rs: a virtualized list whose rows all have the height
   of item 0. Only the rows the viewport shows are built, the list scrolls on
   its own, and a row is clickable by its index. */

#include "Test.h"

#include <string.h>

struct UniformView {
    // Which indices were built since the last reset, and how many calls that
    // was. Item 0 is built once more than the rest: it is the sample the list
    // measures its row height from.
    bool seen[64] = {};
    int built = 0;
    int lastBuilt = -1;
    int clicked = -1;

    static void OnRow(UniformView* self, Ctx*, const ClickEvent*, int64_t ix) {
        self->clicked = (int)ix;
    }

    static El* Row(void* user, Ctx* cx, int ix) {
        auto* self = (UniformView*)user;
        self->built++;
        self->lastBuilt = ix;
        if (ix >= 0 && ix < 64) {
            self->seen[ix] = true;
        }
        return Div(cx->a)
            ->Click(ix + 1)
            ->H(20)
            ->OnClick(Listen(cx, &OnRow, ix))
            ->Child(TextEl(cx->a, StrL("row")));
    }

    static El* Render(UniformView* self, Ctx* cx) {
        return Div(cx->a)->SizeFull()->Child(
            UniformListEl(cx, StrL("rows"), 1000, &Row, self));
    }
};

void TestUniformList() {
    TestSuite("uniform_list");
    App* app = TestAppNew();
    auto view = EntityNew<UniformView>(app);
    Window* win = TestWindowOpen(app, view, 200, 120, 1);
    UniformView* self = view.Get(app);

    // 120 DIPs of viewport over 20 DIP rows: the rows on screen and the one
    // the overdraw keeps ready, out of a thousand.
    TestDraw(win);
    utassert(self->seen[0] && self->seen[5]);
    utassert(!self->seen[10]);
    utassert(self->built < 20);

    // The wheel scrolls the list itself: no view state, no handle. Forty DIPs
    // of it leaves the list showing rows from 5 — the sample is still built,
    // but the rows between it and the viewport are not.
    TestSimulateScrollWheel(win, {100, 60}, {0, -100});
    memset(self->seen, 0, sizeof(self->seen));
    self->built = 0;
    self->lastBuilt = -1;
    TestDraw(win);
    utassert(self->seen[0]);
    utassert(self->seen[5] && self->seen[8]);
    utassert(!self->seen[1] && !self->seen[4]);
    utassert(self->built < 20);

    // Clicking 70 DIPs down the viewport lands on row 8: the rows start at 5
    // and each is 20 DIPs tall, with the list scrolled by 100.
    self->clicked = -1;
    TestSimulateClick(win, {10, 70});
    utassert(self->clicked == 8);
}
