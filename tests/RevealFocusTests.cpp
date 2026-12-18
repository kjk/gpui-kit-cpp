/* Ported from crates/base/src/reveal_tab_focus.rs.
 *
 * Tab through rows taller than the viewport. The focused row scrolls into
 * view; one that is already visible does not move the offset. A modified
 * Tab is not navigation. */

#include "Test.h"

static void AxisShiftRevealsOnlyWhenNeeded() {
    // Already inside [100, 260].
    utassertnear(RevealAxisShift(120, 160, 100, 260), 0);
    // Below the viewport: trailing edges meet.
    utassertnear(RevealAxisShift(300, 340, 100, 260), -80);
    // Above the viewport: leading edges meet.
    utassertnear(RevealAxisShift(40, 80, 100, 260), 60);
    // Taller than the viewport: leading edges meet.
    utassertnear(RevealAxisShift(80, 320, 100, 260), 20);
    utassertnear(RevealAxisShift(100, 340, 100, 260), 0);
    // A degenerate viewport does not move.
    utassertnear(RevealAxisShift(40, 80, 100, 100), 0);
}

struct RevealRows {
    float scrollY = 0;
    FocusHandle rows[12];
    bool made = false;

    static void OnScroll(RevealRows* self, Ctx* cx, const ScrollEvent* ev) {
        if (self->scrollY == ev->offsetY) {
            return;
        }
        self->scrollY = ev->offsetY;
        Notify(cx);
    }

    static El* Render(RevealRows* self, Ctx* cx) {
        if (!self->made) {
            for (int i = 0; i < 12; i++) {
                self->rows[i] = FocusHandleNew(cx);
            }
            self->made = true;
        }
        El* list = Div(cx->a)->FlexCol();
        for (int i = 0; i < 12; i++) {
            list->Child(
                Div(cx->a)->H(40)->W(240)->Shrink0()->TabStop(true)->TrackFocus(
                    self->rows[i]));
        }
        return Scrollbar::Apply(cx, list, StrL("scroll-region"), self->scrollY,
                                0, Listen(cx, &RevealRows::OnScroll),
                                ScrollAxis::Vertical)
            ->H(160)
            ->W(240);
    }
};

// tab_moves_each_row_into_view, the part a headless window can see.
static void TabBringsTheNextRowIntoView() {
    App* app = TestAppNew();
    Entity<RevealRows> view = EntityNew<RevealRows>(app);
    Window* win = TestWindowOpen(app, view, 400, 400);
    TestRunUntilParked(app);
    TestDraw(win);
    RevealRows* rows = view.Get(app);
    utassert(rows && rows->made);

    TestSimulateKeystrokes(win, "tab");
    utassert(win->focusId == rows->rows[0].id);
    utassertnear(rows->scrollY, 0);

    TestSimulateKeystrokes(win, "tab tab tab");
    utassert(win->focusId == rows->rows[3].id);
    utassertnear(rows->scrollY, 0);

    TestSimulateKeystrokes(win, "tab");
    utassert(win->focusId == rows->rows[4].id);
    utassertnear(rows->scrollY, 40);

    TestSimulateKeystrokes(win, "tab");
    utassert(win->focusId == rows->rows[5].id);
    utassertnear(rows->scrollY, 80);
    TestAppFree(app);
}

// A ctrl-tab is a shortcut, not navigation, so the offset stays.
static void ModifiedTabDoesNotReveal() {
    App* app = TestAppNew();
    Entity<RevealRows> view = EntityNew<RevealRows>(app);
    Window* win = TestWindowOpen(app, view, 400, 400);
    TestRunUntilParked(app);
    TestDraw(win);
    RevealRows* rows = view.Get(app);
    TestSimulateKeystrokes(win, "tab");
    utassertnear(rows->scrollY, 0);
    TestSimulateKeystrokes(win, "ctrl-tab");
    utassertnear(rows->scrollY, 0);
    TestAppFree(app);
}

void TestRevealFocus() {
    TestSuite("reveal-focus");
    AxisShiftRevealsOnlyWhenNeeded();
    TabBringsTheNextRowIntoView();
    ModifiedTabDoesNotReveal();
}
