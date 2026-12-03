/* The smallest case of the story gallery's page scroller: an
   `overflow_y_scroll` box whose content is taller than the window at first and
   shorter after the window is made taller.

   Reproduce: drag the window short (about 400 DIP tall), scroll the list to the
   bottom, then drag it taller (about 800). The list must show its top again and
   the scrollbar must go away; the header prints the offset the view owns, which
   has to be 0 afterwards.

   gpui clamps a scroll handle in `clamp_scroll_position` while laying the box
   out ("Clamp scroll offset in case scroll max is smaller now (e.g., ... the
   bounds became larger)"), so a grown box never keeps a stale offset. Rust has
   no example this small; `StoryRoot`'s page scroller is the case it comes
   from. */

#include "gpui.h"

using namespace gpui;

static const int kRows = 6;
static const float kRowH = 100.f;
static const float kHeaderH = 48.f;

struct ScrollClamp {
    float scrollY = 0;

    static El* Render(ScrollClamp* self, Ctx* cx);
};

static void OnScroll(ScrollClamp* self, Ctx* cx, const ScrollEvent* ev) {
    self->scrollY = ev->offsetY;
    Notify(cx);
}

El* ScrollClamp::Render(ScrollClamp* self, Ctx* cx) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);

    El* rows = Div(a)->FlexCol()->W(kFill);
    for (int i = 0; i < kRows; i++) {
        TempStr label = fmt("Row %d", i + 1);
        rows->Child(Div(a)
                        ->H(kRowH)
                        ->W(kFill)
                        ->Shrink0()
                        ->ItemsCenter()
                        ->JustifyCenter()
                        ->BorderB(1, th.border)
                        ->Child(TextEl(a, Str(label.s))->Font(20)->Fg(th.foreground)));
    }

    El* scroller = Div(a)
                       ->FlexCol()
                       ->Flex1()
                       ->MinH(0)
                       ->W(kFill)
                       ->ClipY()
                       ->ScrollY(self->scrollY)
                       ->ScrollId(HashClickId(StrL("scroll-clamp")))
                       ->OnScroll(Listen(cx, &OnScroll));
    scroller->Child(rows);

    TempStr status = fmt("scrollY: %.0f  (scroll to the bottom, then grow the "
                         "window)",
                         self->scrollY);
    El* header = Div(a)
                     ->H(kHeaderH)
                     ->W(kFill)
                     ->Shrink0()
                     ->PadX(16)
                     ->ItemsCenter()
                     ->BorderB(1, th.border)
                     ->Child(TextEl(a, Str(status.s))->Font(14)->Fg(th.foreground));

    return Div(a)
        ->FlexCol()
        ->SizeFull()
        ->Bg(th.tokens.background)
        ->Fg(th.foreground)
        ->Child(header)
        ->Child(scroller);
}

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    component::Init(app);
    auto view = EntityNew<ScrollClamp>(app);
    return KitRunView(StrL("Scroll clamp"), 600, 400, view.id, app, {});
}
