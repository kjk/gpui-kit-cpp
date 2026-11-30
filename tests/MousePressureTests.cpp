/* MousePressureEvent and div().on_mouse_pressure (gpui interactive.rs,
   elements/div.rs). macOS reports pressure changes from a Force Touch
   trackpad; this drives the shared dispatch — capture outward, then bubble
   inward — and the view state the handler wrote. */

#include "Test.h"

struct PressureView {
    int inner = 0;
    int outer = 0;
    int capture = 0;
    float pressure = 0;
    PressureStage stage = PressureStage::Zero;
    Bounds el = {};
    DispatchPhase phase = DispatchPhase::Bubble;

    static void OnInner(PressureView* self, Ctx*,
                        const MousePressureEvent* ev) {
        self->inner++;
        self->pressure = ev->pressure;
        self->stage = ev->stage;
        self->el = ev->el;
        self->phase = ev->phase;
    }

    static void OnOuter(PressureView* self, Ctx*, const MousePressureEvent*) {
        self->outer++;
    }

    static void OnCapture(PressureView* self, Ctx*, const MousePressureEvent*) {
        self->capture++;
    }

    static El* Render(PressureView*, Ctx* cx) {
        // One listener per element and pass: capture is Rust's
        // `capture_mouse_pressure`, and an element names one or the other.
        El* inner = Div(cx->a)->W(100)->H(100)->OnMousePressure(
            Listen(cx, &PressureView::OnInner));
        El* captureBox =
            Div(cx->a)
                ->SizeFull()
                ->OnMousePressure(Listen(cx, &PressureView::OnCapture),
                                  DispatchPhase::Capture)
                ->Child(inner);
        return Div(cx->a)
            ->SizeFull()
            ->OnMousePressure(Listen(cx, &PressureView::OnOuter))
            ->Child(captureBox);
    }
};

void TestMousePressure() {
    TestSuite("mouse_pressure");
    App* app = TestAppNew();
    auto view = EntityNew<PressureView>(app);
    Window* win = TestWindowOpen(app, view, 400, 300, 1);
    PressureView* self = view.Get(app);

    // A normal click's pressure, then the hard press that follows it. The
    // inner box is under the pointer, so it hears both; the box around it
    // hears the capture pass and the root hears the bubble pass.
    TestSimulateMousePressure(win, {50, 50}, 0.5f, PressureStage::Normal);
    utassert(self->inner == 1);
    utassert(self->outer == 1);
    utassert(self->capture == 1);
    utassertnear(self->pressure, 0.5f);
    utassert(self->stage == PressureStage::Normal);
    utassert(self->phase == DispatchPhase::Bubble);
    // The box that heard it is the inner one: (0, 0) at its origin, 100 by
    // 100.
    utassertnear(self->el.x, 0);
    utassertnear(self->el.y, 0);
    utassertnear(self->el.w, 100);
    utassertnear(self->el.h, 100);

    TestSimulateMousePressure(win, {50, 50}, 1.f, PressureStage::Force);
    utassert(self->inner == 2);
    utassert(self->outer == 2);
    utassert(self->capture == 2);
    utassertnear(self->pressure, 1.f);
    utassert(self->stage == PressureStage::Force);

    // Pressure outside the inner box still reaches the two boxes that
    // contain the pointer, and only them.
    TestSimulateMousePressure(win, {300, 250}, 0.25f, PressureStage::Zero);
    utassert(self->inner == 2);
    utassert(self->outer == 3);
    utassert(self->capture == 3);
    utassertnear(self->pressure, 1.f);
}
