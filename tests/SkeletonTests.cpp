/* Ported from crates/component/src/skeleton.rs. */

#include "Test.h"
#include <math.h>

using namespace gpui::component;

struct SkeletonOpacityView {
    static El* Render(SkeletonOpacityView*, Ctx* cx) {
        Style dim = {};
        dim.opacity = 0.5f;
        return Div(cx->a)
            ->W(200)
            ->FlexCol()
            ->Child(Skeleton::New(cx)->W(100)->H(10)->IntoEl())
            ->Child(Skeleton::New(cx)
                        ->Refine(dim, StyleFieldOpacity)
                        ->W(100)
                        ->H(10)
                        ->IntoEl());
    }
};

struct SkeletonAlphaCapture {
    uint8_t alphas[4] = {};
    int n = 0;

    static void Visit(SkeletonAlphaCapture* self,
                      const scene::PaintedShape& shape) {
        if (self->n >= 4) {
            return;
        }
        if (TestNear(shape.bounds.w, 100.f) && TestNear(shape.bounds.h, 10.f)) {
            self->alphas[self->n++] = shape.color.a;
        }
    }
};

// skeleton.rs a_callers_opacity_is_kept_under_the_pulse.
static void ACallersOpacityIsKeptUnderThePulse() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<SkeletonOpacityView>(app);
    Window* win = TestWindowOpen(app, entity, 400, 200);
    scene::FrameBegin(&win->paint);
    TestDraw(win);
    scene::FrameEnd(&win->paint, nullptr);
    SkeletonAlphaCapture capture;
    scene::VisitPaintedShapes(&win->paint,
                              MkFunc1(&SkeletonAlphaCapture::Visit, &capture));
    utassert(capture.n == 2);
    uint8_t full = ThemeNow(app).skeleton.a;
    uint8_t half = (uint8_t)lroundf((float)full * 0.5f);
    utassert(capture.alphas[0] == full);
    utassert(capture.alphas[1] == half);
    TestAppFree(app);
}

void TestSkeleton() {
    TestSuite("skeleton");
    ACallersOpacityIsKeptUnderThePulse();
}
