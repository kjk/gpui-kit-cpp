/* elements/div.rs `focus_visible`, and focus_visible.rs: the focus refinement
 * that only keyboard focus shows. The border is four DIPs a side, so a frame's
 * own geometry says whether the refinement applied: 40 tall without it, 48
 * with. A keyboard event turns it on, a press turns it off again, and Tab
 * walks the tab stops the elements declared. */

#include "Test.h"

static uint32_t FvTabAction() {
    return ActionOf(StrL("test::FvTab"));
}

struct FvView {
    FocusHandle first = {};
    FocusHandle second = {};
    Bounds firstBox = {};
    Bounds secondBox = {};
    int clicks = 0;

    static void OnClick(FvView* self, Ctx* cx, const ClickEvent*) {
        self->clicks++;
        Notify(cx);
    }

    static void OnTab(FvView*, Ctx* cx, const ActionEvent*) {
        FocusNext(cx->win, 0, false);
        Notify(cx);
    }

    static El* Button(FvView*, Ctx* cx, int ix, FocusHandle focus,
                      Bounds* out) {
        // The border is on an auto-sized box around a fixed 40-DIP row, so the
        // frame's own height says whether it applied: 40 without, 48 with.
        El* button = Div(cx->a)
                         ->Click(ix)
                         ->W(120)
                         ->FocusOnPress()
                         ->TabIndex(ix)
                         ->TrackFocus(focus)
                         ->BoundsOut(out)
                         ->OnClick(Listen(cx, &OnClick));
        if (ix == 1) {
            button->FocusVisibleBorder(4, RgbaHex(0x10b981));
        }
        return button->Child(Div(cx->a)->H(40)->W(120));
    }

    static El* Render(FvView* self, Ctx* cx) {
        return Div(cx->a)
            ->SizeFull()
            ->FlexCol()
            ->OnAction(FvTabAction(), Listen(cx, &OnTab))
            ->Child(Button(self, cx, 1, self->first, &self->firstBox))
            ->Child(Button(self, cx, 2, self->second, &self->secondBox));
    }
};

void TestFocusVisible() {
    TestSuite("focus_visible");
    App* app = TestAppNew();
    auto view = EntityNew<FvView>(app);
    FvView* self = view.Get(app);
    self->first = FocusHandleNew(app);
    self->second = FocusHandleNew(app);
    Window* win = TestWindowOpen(app, view, 300, 300, 1);
    FocusHandleFocus(win, self->first);

    // Pointer or nothing has focused it: the refinement stays off, so the box
    // is its 40 DIPs.
    TestDraw(win);
    utassert(self->firstBox.h == 40.f);

    // A keystroke is keyboard input, and the focused element draws the border.
    TestSimulateKeystrokes(win, "a");
    TestDraw(win);
    utassert(self->firstBox.h == 48.f);

    // Tab moves to the second stop, whose box carries no refinement.
    TestSimulateKeystrokes(win, "tab");
    TestDraw(win);
    utassert(FocusHandleIsFocused(win, self->second));
    utassert(self->secondBox.h == 40.f);

    // A press on the first button focuses it again, as a pointer does: the
    // border goes away and the click still runs.
    TestSimulateClick(win, {10, 10});
    TestDraw(win);
    utassert(self->clicks == 1);
    utassert(FocusHandleIsFocused(win, self->first));
    utassert(self->firstBox.h == 40.f);

    // ... and a keystroke brings it back.
    TestSimulateKeystrokes(win, "a");
    TestDraw(win);
    utassert(self->firstBox.h == 48.f);
}
