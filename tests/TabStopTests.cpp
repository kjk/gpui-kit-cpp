/* elements/div.rs `tab_group` and the Tab walk: a group is one stop, entered
 * at the child it left from, and its children cycle inside it. The order of
 * the whole walk is the tab index first and the tree order within it, so a
 * skipped stop (tab_stop(false)) is passed over and a group sorts where its
 * own index puts it — not where its children's indices would. */

#include "Test.h"

static uint32_t TsTabAction() {
    return ActionOf(StrL("test::TsTab"));
}
static uint32_t TsTabPrevAction() {
    return ActionOf(StrL("test::TsTabPrev"));
}

struct TsView {
    FocusHandle root = {};
    FocusHandle first = {};
    FocusHandle skipped = {};
    FocusHandle third = {};
    FocusHandle g1 = {};
    FocusHandle g2 = {};

    static void OnTab(TsView*, Ctx* cx, const ActionEvent*) {
        FocusNext(cx->win, 0, false);
        Notify(cx);
    }
    static void OnTabPrev(TsView*, Ctx* cx, const ActionEvent*) {
        FocusNext(cx->win, 0, true);
        Notify(cx);
    }

    static El* Stop(Ctx* cx, FocusHandle focus, int tabIndex, bool tabStop) {
        return Div(cx->a)
            ->Click(tabIndex + 1)
            ->H(20)
            ->W(100)
            ->TrackFocus(focus)
            ->TabIndex(tabIndex)
            ->TabStop(tabStop);
    }

    static El* Render(TsView* self, Ctx* cx) {
        El* group = Div(cx->a)
                        ->Id(StrL("group"))
                        ->Click(99)
                        ->TabGroup()
                        ->TabIndex(4)
                        ->TabStop(false)
                        ->FlexCol()
                        ->Child(Stop(cx, self->g1, 1, true))
                        ->Child(Stop(cx, self->g2, 2, true));
        return Div(cx->a)
            ->Id(StrL("root"))
            ->TrackFocus(self->root)
            ->OnAction(TsTabAction(), Listen(cx, &OnTab))
            ->OnAction(TsTabPrevAction(), Listen(cx, &OnTabPrev))
            ->FlexCol()
            ->SizeFull()
            ->Child(Stop(cx, self->first, 1, true))
            ->Child(Stop(cx, self->skipped, 2, false))
            ->Child(Stop(cx, self->third, 3, true))
            ->Child(group);
    }
};

void TestTabStop() {
    TestSuite("tab_stop");
    App* app = TestAppNew();
    auto view = EntityNew<TsView>(app);
    TsView* self = view.Get(app);
    self->root = FocusHandleNew(app);
    self->first = FocusHandleNew(app);
    self->skipped = FocusHandleNew(app);
    self->third = FocusHandleNew(app);
    self->g1 = FocusHandleNew(app);
    self->g2 = FocusHandleNew(app);
    Window* win = TestWindowOpen(app, view, 300, 300, 1);
    FocusHandleFocus(win, self->root);
    TestDraw(win);

    // From the root: the index-1 stop, the index-3 stop (the index-2 one is
    // not a tab stop), then into the group at its first child.
    TestSimulateKeystrokes(win, "tab");
    utassert(FocusHandleIsFocused(win, self->first));
    TestSimulateKeystrokes(win, "tab");
    utassert(FocusHandleIsFocused(win, self->third));
    TestSimulateKeystrokes(win, "tab");
    utassert(FocusHandleIsFocused(win, self->g1));
    // Inside the group the walk moves to its next child, not out of it.
    TestSimulateKeystrokes(win, "tab");
    utassert(FocusHandleIsFocused(win, self->g2));
    // The group is one stop: past its last child the walk leaves it.
    TestSimulateKeystrokes(win, "tab");
    utassert(FocusHandleIsFocused(win, self->root));

    // Backwards: out of the root is the group again, and the group is entered
    // where it was left — at its last child.
    TestSimulateKeystrokes(win, "shift-tab");
    utassert(FocusHandleIsFocused(win, self->g2));
    // And back again gives the group's other child, then leaves.
    TestSimulateKeystrokes(win, "shift-tab");
    utassert(FocusHandleIsFocused(win, self->g1));
    TestSimulateKeystrokes(win, "shift-tab");
    utassert(FocusHandleIsFocused(win, self->third));

    // A group whose children change keeps working: nothing here moves, so the
    // remembered child is still the one Tab must land on.
    TestDraw(win);
    TestSimulateKeystrokes(win, "tab");
    TestSimulateKeystrokes(win, "tab");
    utassert(FocusHandleIsFocused(win, self->g2));
}
