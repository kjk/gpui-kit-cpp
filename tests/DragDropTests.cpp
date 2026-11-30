/* elements/div.rs `on_drag` / `on_drop`: a press on an element with a payload
 * starts a drag, a move carries it, and the release hands the payload to the
 * drop target under the pointer. A view can see the drag while it is in
 * flight through `WindowActiveDrag`, which is where a drag preview is drawn
 * from — the port has no per-drag view. */

#include "Test.h"

struct DdView {
    int dropped = -1;
    int previewFrames = 0;

    static void OnDrop(DdView* self, Ctx* cx, const DropEvent* ev) {
        self->dropped = ev->drag.ix;
        Notify(cx);
    }

    static El* Render(DdView* self, Ctx* cx) {
        El* root = Div(cx->a)
                       ->SizeFull()
                       ->FlexCol()
                       ->Child(Div(cx->a)
                                   ->Click(1)
                                   ->W(100)
                                   ->H(80)
                                   ->OnDrag(StrL("TestDrag"), 7, nullptr)
                                   ->Child(TextEl(cx->a, StrL("drag me"))))
                       ->Child(Div(cx->a)->Click(2)->W(200)->H(80)->OnDrop(
                           StrL("TestDrag"), Listen(cx, &OnDrop)));
        if (WindowActiveDrag(cx)) {
            self->previewFrames++;
        }
        return root;
    }
};

void TestDragDrop() {
    TestSuite("drag_drop");
    App* app = TestAppNew();
    auto view = EntityNew<DdView>(app);
    DdView* self = view.Get(app);
    Window* win = TestWindowOpen(app, view, 400, 400, 1);
    TestDraw(win);

    // Press inside the source, then move: the drag is in flight, and the view
    // that renders while it is sees it.
    TestSimulateMouseDown(win, {50, 40});
    TestSimulateMouseMove(win, {150, 150}, true);
    TestDraw(win);
    utassert(self->previewFrames > 0);
    utassert(self->dropped == -1);

    // The release over the target hands it the payload.
    TestSimulateMouseUp(win, {150, 150});
    TestDraw(win);
    utassert(self->dropped == 7);
    // And the drag is over: the next frame has nothing in flight.
    int seen = self->previewFrames;
    TestDraw(win);
    utassert(self->previewFrames == seen);
}
