/* gpui's animation example, ported: zed-industries/zed,
   crates/gpui/examples/animation.rs.

   Two kinds of motion side by side. A springed dot and a springed bar follow
   a target phase that a press cycles, with a drag-controlled damping ratio;
   the bar's width and colour interpolate across the phase. Below them an SVG
   turns forever, with an animation whose curve is bounce(ease_in_out).

   Rust:

       let spring = SpringConfig::new(170.0, spring_damping, 1.0);
       let (_, damping_ratio) = spring.canonical();
       .. .on_mouse_down(Left, |..| { this.spring_phase = (this.spring_phase + 1) % 3; })
       .. .child(div().absolute().top_1().size(px(24.)).rounded_full()
           .with_spring("spring-position",
               SpringAnimation::new(spring).to(spring_position).with_epsilon(0.25),
               |this, left| this.left(left)))
       .. .child(div().h(px(24.)).rounded_sm().with_spring("spring-phase",
               SpringAnimation::new(spring).to(AnimationPhase(f32::from(phase)))
                   .with_epsilon(0.001),
               |this, phase| { .. this.w(width).bg(color) }))
       .. .child(svg().size_20().path(ARROW_CIRCLE_SVG).with_animation(
               "image_circle",
               Animation::new(Duration::from_secs(2)).repeat()
                   .with_easing(bounce(ease_in_out)),
               |svg, delta| svg.with_transformation(Transformation::rotate(
                   percentage(delta)))))

   `with_spring` is `WithSpring` — the same keyed state and the same
   `SpringAdvance` — and `SpringConfig`/`SpringAnimation` are gpui's. The
   rotating SVG is `SvgEl` with `Rotate` applied each animated frame: rotation
   is a property of the icon painter here, which is exactly what the SVG
   element is. A general rotate of an arbitrary subtree is not ported
   (port-status.md).

   The damping slider is a press-drag over a 224-DIP track; the content above
   the footer scrolls, as Rust's does. */

#include "gpui.h"

using namespace gpui;

static const float kMinimumDamping = 2.f;
static const float kMaximumDamping = 32.f;
static const float kDampingSliderWidth = 224.f;

static float Mix(float from, float to, float t) {
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    return from + (to - from) * t;
}

struct AnimationExample {
    int springPhase = 0;
    float springDamping = 14.f;
    float contentScrollY = 0;
    // The press that started a damping drag: where it was and what the ratio
    // was then, so the drag is relative to its start.
    bool dragging = false;
    float dragStartX = 0;
    float dragStartDamping = 0;

    // Where the dot is, on its way to 98 * phase.
    static void ApplyLeft(void*, El* el, float value) { el->Left(value); }

    // The phase bar: width and colour interpolate across the phase fraction.
    static void ApplyPhase(void*, El* el, float phase) {
        float width;
        Rgba color;
        if (phase <= 1.f) {
            float t = phase < 0 ? 0 : phase;
            width = Mix(48, 224, t);
            color = RgbaMixHsl(RgbaHex(0xf97316), RgbaHex(0x22c55e), t);
        } else {
            float t = phase - 1.f;
            width = Mix(224, 96, t);
            color = RgbaMixHsl(RgbaHex(0x22c55e), RgbaHex(0xa855f7), t);
        }
        el->W(width)->Bg(color);
    }

    // The SVG turning forever: delta is in turns.
    static void ApplyRotate(void*, El* el, float delta) { el->Rotate(delta); }

    static void OnClickPhase(AnimationExample* self, Ctx* cx,
                             const ClickEvent*) {
        self->springPhase = (self->springPhase + 1) % 3;
        Notify(cx);
    }

    // The controls column's `on_click(|_, _, cx| cx.stop_propagation())`: the
    // stop itself is `El::StopClick()`, this only gives it a click to stop.
    static void OnStopControls(AnimationExample*, Ctx*, const ClickEvent*) {}

    static void OnDampingDown(AnimationExample* self, Ctx* cx,
                              const MouseDownEvent* ev) {
        self->dragging = true;
        self->dragStartX = ev->x;
        self->dragStartDamping = self->springDamping;
        Notify(cx);
    }

    static void OnDampingMove(AnimationExample* self, Ctx* cx,
                              const MouseMoveEvent* ev) {
        if (!self->dragging) {
            return;
        }
        float delta = (ev->x - self->dragStartX) / kDampingSliderWidth;
        float damping = self->dragStartDamping +
                        delta * (kMaximumDamping - kMinimumDamping);
        if (damping < kMinimumDamping) damping = kMinimumDamping;
        if (damping > kMaximumDamping) damping = kMaximumDamping;
        self->springDamping = damping;
        Notify(cx);
    }

    static void OnDampingUp(AnimationExample* self, Ctx* cx,
                            const MouseUpEvent*) {
        self->dragging = false;
        Notify(cx);
    }

    static void OnContentScroll(AnimationExample* self, Ctx* cx,
                                const ScrollEvent* ev) {
        self->contentScrollY = ev->offsetY;
        Notify(cx);
    }

    static El* Render(AnimationExample* self, Ctx* cx) {
        Arena* a = cx->a;
        SpringConfig config =
            SpringConfig::New(170.f, self->springDamping, 1.f);
        float omega0 = 0;
        float dampingRatio = 0;
        config.Canonical(&omega0, &dampingRatio);
        (void)omega0;
        float dampingFraction =
            (self->springDamping - kMinimumDamping) /
            (kMaximumDamping - kMinimumDamping);

        // The spring demo card: a mouse-down cycles the target phase.
        El* card = Div(a)
                       ->Id(StrL("spring-demo"))
                       ->Click(1)
                       ->FlexCol()
                       ->Gap(8)
                       ->Pad(8)
                       ->W(240)
                       ->Radius(6)
                       ->Bg(Rgba8(0, 0, 0, 16))
                       ->Cursor(CursorKind::Pointer)
                       ->OnMouseDown(Listen(cx, &OnClickPhase));
        card->Child(TextEl(a, StrDup(a, Str(fmt(
                            "Target phase %d: click rapidly to redirect momentum",
                            self->springPhase))))
                        ->Wrap());

        // The damping slider: a press-drag over a 224-DIP track. The press
        // stops at the slider (Rust's on_mouse_down does cx.stop_propagation)
        // so it never reaches the card and cycles the phase.
        El* slider = Div(a)
                         ->Id(StrL("spring-damping"))
                         ->Click(2)
                         ->H(20)
                         ->W(kDampingSliderWidth)
                         ->Cursor(CursorKind::Pointer)
                         ->StopMouseDown()
                         ->OnMouseDown(Listen(cx, &OnDampingDown))
                         ->OnMouseMove(Listen(cx, &OnDampingMove))
                         ->OnMouseUp(Listen(cx, &OnDampingUp))
                         ->OnMouseUpOut(Listen(cx, &OnDampingUp));
        slider->Child(Div(a)
                          ->Absolute()
                          ->Top(8)
                          ->H(4)
                          ->W(kFill)
                          ->Radius(kRadiusFull)
                          ->Bg(Rgba8(0, 0, 0, 48)));
        slider->Child(Div(a)
                          ->Absolute()
                          ->Top(8)
                          ->H(4)
                          ->WFrac(dampingFraction)
                          ->Radius(kRadiusFull)
                          ->Bg(RgbaHex(0x3b82f6)));
        slider->Child(Div(a)
                          ->Absolute()
                          ->Top(3)
                          ->LeftRel(dampingFraction)
                          ->MarginL(-7)
                          ->W(14)
                          ->H(14)
                          ->Radius(kRadiusFull)
                          ->Bg(RgbaHex(0x2563eb)));
        Str dampingLabel = StrDup(
            a, Str(fmt("Drag damping: %.1f (zeta %.2f)", self->springDamping,
                       dampingRatio)));
        card->Child(Div(a)
                        ->Id(StrL("spring-damping-controls"))
                        ->Click(3)
                        ->OnClick(Listen(cx, &OnStopControls))
                        ->StopClick()
                        ->FlexCol()
                        ->Gap(4)
                        ->Font(14)
                        ->Child(TextEl(a, dampingLabel))
                        ->Child(slider));

        // The springed dot, on a 32-DIP track.
        El* dot = Div(a)
                      ->Absolute()
                      ->Top(4)
                      ->W(24)
                      ->H(24)
                      ->Radius(kRadiusFull)
                      ->Bg(RgbaHex(0x3b82f6))
                      ->Cursor(CursorKind::Pointer);
        WithSpring(cx, dot, StrL("spring-position"),
                   SpringAnimation::New(config)
                       .To(98.f * (float)self->springPhase)
                       .WithEpsilon(0.25f),
                   &ApplyLeft, nullptr);
        card->Child(Div(a)->H(32)->W(kFill)->Child(dot));

        // The phase bar: width and colour springed across the phase.
        El* bar = Div(a)->H(24)->Radius(4);
        WithSpring(cx, bar, StrL("spring-phase"),
                   SpringAnimation::New(config)
                       .To((float)self->springPhase)
                       .WithEpsilon(0.001f),
                   &ApplyPhase, nullptr);
        card->Child(bar);

        // The forever-turning SVG: two seconds a turn, bounce(ease_in_out).
        El* arrow = SvgEl(a, StrL("icons/arrow-left.svg"), 80);
        arrow->Fg(RgbaHex(0x000000));
        WithAnimation(cx, arrow, StrL("image_circle"),
                      Animation::New(2000.f)
                          .WithEasing(&EaseBounceInOut)
                          .Repeat(-1, false),
                      &ApplyRotate, nullptr);

        // The content above the footer scrolls: the box is the scroller and
        // the column inside it is what scrolls, so the first screen is the top
        // of the column rather than its middle.
        El* column = Div(a)
                         ->FlexCol()
                         ->W(kFill)
                         ->JustifyCenter()
                         ->ItemsCenter()
                         ->Font(20)
                         ->Gap(16)
                         ->Child(TextEl(a, StrL("Hello Animation")))
                         ->Child(card)
                         ->Child(arrow);
        El* content = Div(a)
                          ->Id(StrL("content"))
                          ->ScrollY(self->contentScrollY)
                          ->ScrollId(HashClickId(StrL("content")))
                          ->OnScroll(Listen(cx, &OnContentScroll))
                          ->W(kFill)
                          ->Flex1()
                          ->Child(column);

        return Div(a)
            ->FlexCol()
            ->SizeFull()
            ->Bg(RgbaHex(0xffffff))
            ->Fg(RgbaHex(0x000000))
            ->Child(content)
            ->Child(Div(a)
                        ->Flex()
                        ->H(64)
                        ->W(kFill)
                        ->Pad(8)
                        ->JustifyCenter()
                        ->ItemsCenter()
                        ->BorderT(1, Rgba8(0, 0, 0, 26))
                        ->Bg(Rgba8(0, 0, 0, 13))
                        ->Child(TextEl(a, StrL("Other Panel"))));
    }
};

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    Entity<AnimationExample> view = EntityNew<AnimationExample>(app);
    return AppRunView(StrL("animation"), 300, 300, view.id, app, WinOpts{});
}
