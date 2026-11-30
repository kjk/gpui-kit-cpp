/* gpui's window_positioning example, ported: zed-industries/zed,
   crates/gpui/examples/window_positioning.rs.

   Nine popup windows per display, placed at the corners, the edge centres and
   the middle of that display's screen rectangle. Each one says where it was
   put and what frame it ended up with, so a multi-monitor setup can show the
   placement working on each screen.

   Rust:

       for screen in cx.displays() {
           let bounds = Bounds {
               origin: screen.bounds().origin + point(margin_offset, margin_offset),
               size,
           };
           cx.open_window(WindowOptions {
               window_bounds: Some(WindowBounds::Windowed(bounds)),
               display_id: Some(screen.id()),
               titlebar: None,
               window_background: WindowBackgroundAppearance::Transparent,
               focus: false,
               kind: WindowKind::PopUp,
               is_movable: false,
               ..
           }, |_, cx| cx.new(|_| WindowContent { text, bg, bounds }))
       }

   `cx.displays()` is `AppDisplayCount` + `AppDisplayBoundsAt`; the bounds a
   window is opened with are `WinOpts::bounds` in screen units, which is also
   how the port places a window on a particular display — there is no
   DisplayId parameter, the rectangle names the screen. `titlebar: None` is
   `clientTitleBar == true`, which drops the native caption and leaves the view
   to draw a titlebar if it wants one (this view draws none), `Transparent` is
   `WinOpts::transparent`, `focus: false` is `WinOpts::focus`, `PopUp` is
   `WindowKind::PopUp`, and `is_movable: false` is `WinOpts::movable`. */

#include "gpui.h"

using namespace gpui;

static const float kSizeW = 350.f;
// Rust: 75. A little taller so a screenshot harness that skips windows under
// 80 px can see one; the placement is what the example shows.
static const float kSizeH = 96.f;
static const float kMargin = 150.f;

struct WindowContent {
    const char* text = "";
    uint32_t bg = 0x000000;
    // The bounds the window was asked for.
    ScreenBounds asked = {};

    static El* Render(WindowContent* self, Ctx* cx) {
        Arena* a = cx->a;
        ScreenBounds now = WindowFrameBounds(cx->win);
        Str asked = Str(fmt("origin: %.0f, %.0f size: %.0f, %.0f",
                            (double)self->asked.x, (double)self->asked.y,
                            (double)self->asked.w, (double)self->asked.h));
        Str frame = Str(fmt("cx.bounds() origin: %.0f, %.0f size %.0f, %.0f",
                            (double)now.x, (double)now.y, (double)now.w,
                            (double)now.h));
        return Div(a)
            ->FlexCol()
            ->Bg(RgbaHex(self->bg))
            ->Fg(RgbaHex(0xffffff))
            ->SizeFull()
            ->ItemsCenter()
            ->Child(TextEl(a, Str(self->text)))
            ->Child(Div(a)
                        ->FlexCol()
                        ->Font(12)
                        ->ItemsCenter()
                        ->Child(TextEl(a, asked))
                        ->Child(TextEl(a, frame)));
    }
};

// One placement: `bounds` in screen units, the colour, and the label.
static void Place(App* app, int display, ScreenBounds bounds, uint32_t bg,
                  const char* label) {
    WinOpts opts = {};
    opts.bounds = bounds;
    opts.transparent = true;
    opts.focus = false;
    opts.kind = WindowKind::PopUp;
    opts.movable = false;
    opts.clientTitleBar = true;
    Entity<WindowContent> view = EntityNew<WindowContent>(app);
    WindowContent* self = view.Get(app);
    if (self) {
        self->text = label;
        self->bg = bg;
        self->asked = bounds;
    }
    // A title lives as long as the window, so it is copied out of the temp
    // arena fmt uses.
    TempStr fmtTitle = fmt("%s [display %d]", Str(label), display);
    Str title = StrDup(fmtTitle);
    WindowOpenView(app, title, (int)kSizeW, (int)kSizeH, view.id, opts);
}

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    int displays = AppDisplayCount(app);
    for (int i = 0; i < displays; i++) {
        ScreenBounds screen = AppDisplayBoundsAt(app, i);
        int left = screen.x;
        int top = screen.y;
        int right = screen.x + screen.w;
        int bottom = screen.y + screen.h;
        int cx = screen.x + screen.w / 2;
        int cy = screen.y + screen.h / 2;

        // Screen units are integers here, so the placements round: a screen
        // rectangle at 125% DPI is not a whole number of DIPs away from its
        // corner, and a window's outer frame is whole units anyway.
        int L = left, T = top, R = right, B = bottom;
        int MX = cx, MY = cy;
        int W = (int)kSizeW, H = (int)kSizeH, M = (int)kMargin;
        ScreenBounds topLeft = {L + M, T + M, W, H};
        ScreenBounds topRight = {R - W - M, T + M, W, H};
        ScreenBounds bottomLeft = {L + M, B - H - M, W, H};
        ScreenBounds bottomRight = {R - W - M, B - H - M, W, H};
        ScreenBounds topCenter = {MX - W / 2, T + M, W, H};
        ScreenBounds leftCenter = {L + M, MY - H / 2, W, H};
        ScreenBounds center = {MX - W / 2, MY - H / 2, W, H};
        ScreenBounds rightCenter = {R - W - M, MY - H / 2, W, H};
        ScreenBounds bottomCenter = {MX - W / 2, B - H - M, W, H};

        Place(app, i, topLeft, 0xff0000, "Top Left");
        Place(app, i, topRight, 0xff0000, "Top Right");
        Place(app, i, bottomLeft, 0x0000ff, "Bottom Left");
        Place(app, i, bottomRight, 0x0000ff, "Bottom Right");
        Place(app, i, topCenter, 0x000000, "Top Center");
        Place(app, i, leftCenter, 0x000000, "Left Center");
        Place(app, i, center, 0x000000, "Center");
        Place(app, i, rightCenter, 0x000000, "Right Center");
        Place(app, i, bottomCenter, 0x000000, "Bottom Center");
    }
    int rc = AppRun(app);
    AppFree(app);
    return rc;
}
