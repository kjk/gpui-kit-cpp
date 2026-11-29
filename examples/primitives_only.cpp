// Primitive-only UI: every element here is built from gpui primitives
// (Div / TextEl + the chainable style methods). Nothing from
// gpui::component is used -- the C++ counterpart of writing a Rust GPUI
// example with `div()` / `text()` only.
//
// Shows: flex layout, padding/gap/border/radius, colours, click handlers,
// state in the view struct and Notify().

#include "gpui.h"

using namespace gpui;

namespace {

const Rgba kCanvas = RgbaHex(0xF6F7F9);
const Rgba kCard = RgbaHex(0xFFFFFF);
const Rgba kSidebar = RgbaHex(0xECEFF3);
const Rgba kText = RgbaHex(0x1F2329);
const Rgba kMuted = RgbaHex(0x7A828E);
const Rgba kAccent = RgbaHex(0x2563EB);
const Rgba kBorder = RgbaHex(0xE6E8EC);

struct PrimitivesOnly {
    int page = 0;
    int clicks = 0;

    static Str NavLabel(int i) {
        switch (i) {
            case 0:
                return StrL("Overview");
            case 1:
                return StrL("Tables");
            case 2:
                return StrL("Forms");
            default:
                return StrL("Settings");
        }
    }

    static void OnNav(PrimitivesOnly* self, Ctx* cx, const ClickEvent*, int64_t i) {
        self->page = (int)i;
        Notify(cx);
    }

    // Immediate-mode drawing inside a gpui::canvas(): gpui lays the box out and
    // calls back; the bars are painted with the paint.h helpers.
    static void PaintBars(PaintCtx* ctx, El* e, void* user) {
        auto* self = (PrimitivesOnly*)user;
        const int n = 12;
        const float gap = 4;
        const float bw = (e->w - gap * (float)(n - 1)) / (float)n;
        for (int i = 0; i < n; i++) {
            float hh = 8.f + (float)((i * 37 + self->clicks * 11) % 40);
            CanvasFillRect(ctx, e->x + (float)i * (bw + gap),
                           e->y + e->h - hh, bw, hh, kAccent);
        }
    }

    static void OnClick(PrimitivesOnly* self, Ctx* cx, const ClickEvent*) {
        self->clicks++;
        Notify(cx);
    }

    static El* Render(PrimitivesOnly* self, Ctx* cx) {
        El* nav = Div(cx->a)
                      ->FlexCol()
                      ->W(200)
                      ->H(kFill)
                      ->Pad(12)
                      ->Gap(4)
                      ->Bg(Background{kSidebar});
        for (int i = 0; i < 4; i++) {
            const bool active = self->page == i;
            nav->Child(Div(cx->a)
                           ->Pad(8)
                           ->Radius(6)
                           ->Bg(Background{active ? kAccent : kSidebar})
                           ->OnClick(Listen(cx, &PrimitivesOnly::OnNav, (int64_t)i))
                           ->Child(TextEl(cx->a, NavLabel(i))
                                       ->Font(13)
                                       ->Fg(active ? kCard : kText)));
        }

        El* card = Div(cx->a)
                       ->FlexCol()
                       ->Gap(10)
                       ->Pad(16)
                       ->Radius(10)
                       ->Border(1, kBorder)
                       ->Bg(Background{kCard})
                       ->Child(TextEl(cx->a, StrL("Primitive-only UI"))->Font(20)->Fg(kText))
                       ->Child(TextEl(cx->a, StrL("Div + TextEl, no component::"))
                                   ->Font(12)
                                   ->Fg(kMuted))
                       ->Child(CanvasEl(cx->a, 300, 60, &PrimitivesOnly::PaintBars, self)
                                   ->W(300)
                                   ->H(60))
                       ->Child(Div(cx->a)
                                   ->FlexRow()
                                   ->Gap(10)
                                   ->Child(Div(cx->a)
                                               ->Pad(8)
                                               ->Radius(6)
                                               ->Bg(Background{kAccent})
                                               ->OnClick(Listen(cx, &PrimitivesOnly::OnClick))
                                               ->Child(TextEl(cx->a, StrL("Click me"))
                                                           ->Font(13)
                                                           ->Fg(kCard)))
                                   ->Child(TextEl(cx->a, fmt("clicks: %d", self->clicks))
                                               ->Font(13)
                                               ->Fg(kMuted)));

        El* content = Div(cx->a)
                          ->FlexCol()
                          ->Flex1()
                          ->Pad(24)
                          ->Gap(16)
                          ->Bg(Background{kCanvas})
                          ->Child(TextEl(cx->a, NavLabel(self->page))->Font(24)->Fg(kText))
                          ->Child(card);

        return Div(cx->a)->FlexRow()->SizeFull()->Bg(Background{kCanvas})->Child(nav)->Child(content);
    }
};

} // namespace

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    Entity<PrimitivesOnly> view = EntityNew<PrimitivesOnly>(app);
    return AppRunView(StrL("Primitives Only"), 900, 600, view.id, app, WinOpts{});
}
