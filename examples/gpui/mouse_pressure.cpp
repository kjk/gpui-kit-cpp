/* gpui's mouse_pressure example, ported: zed-industries/zed,
   crates/gpui/examples/mouse_pressure.rs.

   Rust:

       div()
           .flex().flex_col().gap_3().bg(rgb(0x505050)).size(px(500.0))
           .justify_center().items_center().shadow_lg()
           .border_1().border_color(rgb(0x0000ff)).text_xl()
           .text_color(rgb(0xffffff))
           .child(format!("Pressure stage: {:?}", self.pressure_stage))
           .child(format!("Pressure amount: {:.2}", self.pressure_amount))
           .on_mouse_pressure(cx.listener(Self::on_mouse_pressure))

   A Force Touch trackpad reports how hard it is pressed: `pressure` runs from
   0 to 1 and `stage` is Zero, Normal or Force — the stage a force click
   fires at. The two lines show the last event the view was told about.

   Only one platform reports the event, upstream and here: macOS, from an
   NSEvent's pressure change (window_mac.cpp). On Windows and Linux nothing
   sends one, so the lines stay at Zero / 0.00, exactly as the Rust example
   does there; the dispatch itself is platform-free and is what
   tests/MousePressureTests.cpp drives. */

#include "gpui.h"

using namespace gpui;

// PressureStage's Debug, which the first line prints: `{:?}`.
static Str StageName(PressureStage stage) {
    switch (stage) {
        case PressureStage::Normal:
            return StrL("Normal");
        case PressureStage::Force:
            return StrL("Force");
        default:
            return StrL("Zero");
    }
}

struct MousePressure {
    PressureStage stage = PressureStage::Zero;
    float amount = 0;

    static void OnPressure(MousePressure* self, Ctx* cx,
                           const MousePressureEvent* ev) {
        self->amount = ev->pressure;
        self->stage = ev->stage;
        Notify(cx);
    }

    static El* Render(MousePressure* self, Ctx* cx) {
        Arena* a = cx->a;
        return Div(a)
            ->FlexCol()
            ->Gap(12)
            ->W(500)
            ->H(500)
            ->JustifyCenter()
            ->ItemsCenter()
            ->ShadowLg()
            ->Border(1, RgbaHex(0x0000ff))
            ->Bg(RgbaHex(0x505050))
            ->Fg(RgbaHex(0xffffff))
            ->Font(20)
            ->OnMousePressure(Listen(cx, &OnPressure))
            ->Child(TextEl(a, StrDup(a, Str(fmt("Pressure stage: %s",
                                                StageName(self->stage))))))
            ->Child(TextEl(
                a, StrDup(a, Str(fmt("Pressure amount: %.2f", self->amount)))));
    }
};

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    Entity<MousePressure> root = EntityNew<MousePressure>(app);
    return AppRunView(StrL("mouse_pressure"), 500, 500, root.id, app,
                      WinOpts{});
}
