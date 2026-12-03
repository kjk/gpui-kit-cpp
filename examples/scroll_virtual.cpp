/* Issue 17's first case on its own: five 50px rows in a *virtualized* scroll
   list, the way story's Scrollbar page builds one - a spacer for the rows above
   the window, the rows themselves, a spacer for the rest - inside a frame that
   scrolls both ways.

   Shrink the window until about one and a half rows fit and wheel to the
   bottom. The list has to settle on Item 4, the last row; it must not spring
   back to an earlier offset, and the header's scrollY has to be the frame's
   scroll maximum.

   A non-virtualized list of the same size does not show it, so the range and
   the spacers are what matter here: `VirtualListVisibleRows` picks the rows
   from the view's own offset, which is the number the list was scrolled to. */

#include "gpui.h"

using namespace gpui;

// The story's ITEM_HEIGHT and its widest dataset, so both bars exist.
static const int kCount = 5;
static const float kItemH = 50.f;
static const float kRowW = 3000.f;

struct ScrollVirtual {
    float scrollY = 0;
    float scrollX = 0;

    static El* Render(ScrollVirtual* self, Ctx* cx);
};

static void OnScroll(ScrollVirtual* self, Ctx* cx, const ScrollEvent* ev) {
    self->scrollY = ev->offsetY;
    self->scrollX = ev->offsetX;
    Notify(cx);
}

El* ScrollVirtual::Render(ScrollVirtual* self, Ctx* cx) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    WinSize win = WindowSize(cx->win);

    TempStr status = fmt("scrollY: %.0f  (shrink, then wheel to the bottom)",
                         self->scrollY);
    El* header = Div(a)
                     ->H(48)
                     ->W(kFill)
                     ->Shrink0()
                     ->PadX(16)
                     ->ItemsCenter()
                     ->BorderB(1, th.border)
                     ->Child(TextEl(a, Str(status.s))
                                 ->Font(14)
                                 ->Fg(th.foreground));

    El* frame = Div(a)
                    ->FlexCol()
                    ->W(kFill)
                    ->Flex1()
                    ->MinH(0)
                    ->PadX(12)
                    ->PadY(4)
                    ->Border(1, th.border)
                    ->ClipY()
                    ->ScrollY(self->scrollY)
                    ->ScrollX(self->scrollX)
                    ->ScrollPlacement(ScrollbarPlacement::BottomRight)
                    ->ScrollId(HashClickId(StrL("virtual-list")))
                    ->OnScroll(Listen(cx, &OnScroll));

    // What a virtualized list does: only the rows the window can show exist,
    // with a spacer standing in for the rest.
    float frameH = win.dipH;
    VirtualRange range =
        VirtualListVisibleRows(kCount, kItemH, self->scrollY, frameH);
    if (range.first > 0) {
        // The spacers must not shrink either: the frame is shorter than the
        // list, and a spacer that gave back its height would make the scroll
        // extent depend on the offset being scrolled.
        frame->Child(Div(a)
                         ->W(kFill)
                         ->H((float)range.first * kItemH)
                         ->Shrink0());
    }
    for (int i = range.first; i < range.end; i++) {
        TempStr label = fmt("Item %d", i);
        frame->Child(Div(a)
                         ->H(kItemH)
                         ->W(kRowW)
                         ->Shrink0()
                         ->PadT(4)
                         ->ItemsCenter()
                         ->Child(Div(a)
                                     ->W(kFill)
                                     ->Pad(8)
                                     ->Bg(th.tokens.secondary)
                                     ->Child(TextEl(a, Str(label.s))
                                                 ->Font(14)
                                                 ->Fg(th.foreground))));
    }
    if (range.end < kCount) {
        frame->Child(Div(a)
                         ->W(kFill)
                         ->H((float)(kCount - range.end) * kItemH)
                         ->Shrink0());
    }

    return Div(a)
        ->FlexCol()
        ->SizeFull()
        ->Bg(th.tokens.background)
        ->Fg(th.foreground)
        ->Child(header)
        ->Child(frame);
}

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    component::Init(app);
    auto view = EntityNew<ScrollVirtual>(app);
    return KitRunView(StrL("Scroll virtual"), 600, 320, view.id, app, {});
}
