/* elements/animation.rs `with_animation`: an element restyled with the
 * progress of an Animation, whose state is kept by its id, and whose window is
 * asked for the next frame only while the animation runs. The clock is the
 * test harness's, so the progress at a given advance is exact. */

#include "Test.h"

struct AnimView {
    float lastDelta = 0;
    int calls = 0;

    static void Apply(void* user, El*, float delta) {
        auto* self = (AnimView*)user;
        self->lastDelta = delta;
        self->calls++;
    }

    static El* Render(AnimView* self, Ctx* cx) {
        El* box = Div(cx->a)->W(100)->H(100);
        return WithAnimation(cx, box, StrL("anim"),
                             Animation::New(100.f).WithEasing(&EaseLinear),
                             &Apply, self);
    }
};

void TestAnimation() {
    TestSuite("animation");
    App* app = TestAppNew();
    auto view = EntityNew<AnimView>(app);
    AnimView* self = view.Get(app);

    // TestWindowOpen draws once, and that frame starts the animation: the
    // progress is zero there.
    Window* win = TestWindowOpen(app, view, 200, 200, 1);
    utassert(self->calls == 1);
    utassert(self->lastDelta == 0.f);

    // Halfway through the 100 ms duration, the linear curve is halfway.
    TestAdvanceClock(app, 50);
    TestDraw(win);
    utassert(self->calls > 1);
    utassert(self->lastDelta > 0.4f && self->lastDelta < 0.6f);

    // Past the end the value is the target.
    TestAdvanceClock(app, 200);
    TestDraw(win);
    utassert(self->lastDelta == 1.f);

    // A finished animation still restyles the element each frame it is built
    // in — it just no longer asks for more frames, which is why the value
    // stays at the target instead of moving on.
    int before = self->calls;
    TestDraw(win);
    utassert(self->calls == before + 1);
    utassert(self->lastDelta == 1.f);
}
