/* gpui's window_movable example, ported: zed-industries/zed,
   crates/gpui/examples/window_movable.rs.

   Four windows in a 2x2 grid, each saying how it was opened: native titlebar
   movable, native titlebar unmovable, custom titlebar movable, custom
   titlebar unmovable. Drag a caption and compare.

   Rust:

       open_test_window(cx, bounds, label, is_movable, appears_transparent,
                        app_owns_titlebar_drag) {
           WindowOptions {
               window_bounds: Some(WindowBounds::Windowed(bounds)),
               is_movable,
               app_owns_titlebar_drag,
               titlebar: Some(TitlebarOptions {
                   title: Some(label.clone()),
                   appears_transparent,
                   ..Default::default()
               }),
               ..
           }
           .. cx.new(|cx| ExampleWindow { label, focus_handle })
       }
       for (label, is_movable, appears_transparent, app_owns_titlebar_drag,
            col, row) in windows { .. }

   `is_movable` is `WinOpts::movable` and `app_owns_titlebar_drag` is
   `WinOpts::appOwnsTitlebarDrag`; a `TitlebarOptions` with
   `appears_transparent` is `WinOpts::clientTitleBar` here, which is also what
   makes the view draw the titlebar itself. On Windows the caption reports
   `HTCLIENT` when the window is not movable, and `AppDrag` refuses — so a
   custom-titlebar window that starts its own drag is the only way an
   unmovable one could be moved by its titlebar.

   The label is the same four-line summary Rust prints; it is built once when
   the window opens, kept in the view, and also used as the window title. */

#include "gpui.h"

using namespace gpui;

struct ExampleWindow {
    // Rust's label: the four-line summary, used as the window title and as
    // the body text.
    Str label = {};
    FocusHandle focus = {};

    static El* Render(ExampleWindow* self, Ctx* cx) {
        Arena* a = cx->a;
        return Div(a)
            ->TrackFocus(self->focus)
            ->FlexCol()
            ->Gap(12)
            ->Bg(RgbaHex(0x2e2e2e))
            ->Fg(RgbaHex(0xffffff))
            ->SizeFull()
            ->JustifyCenter()
            ->ItemsCenter()
            ->Pad(32)
            ->Font(18)
            ->Child(TextEl(a, self->label)->Wrap())
            ->Child(Div(a)
                        ->Font(14)
                        ->Fg(RgbaHex(0xb0b0b0))
                        ->Child(TextEl(a, StrL("Try to drag the titlebar, and "
                                               "check the Window menu."))
                                    ->Wrap()));
    }
};

// One window: `open_test_window`, with the flags applied to WinOpts.
static void OpenTestWindow(App* app, ScreenBounds bounds, const char* label,
                           bool movable, bool transparent, bool appOwnsDrag) {
    WinOpts opts = {};
    opts.bounds = bounds;
    opts.movable = movable;
    opts.appOwnsTitlebarDrag = appOwnsDrag;
    // `titlebar: Some(TitlebarOptions { appears_transparent })`: the view
    // draws the caption, so the window has no native one.
    opts.clientTitleBar = transparent;
    // Rust's titlebar label and the view's text are the same four-line
    // summary; the booleans print the way Rust's bool Display does.
    Str summary = StrDup(fmt("%s\nis_movable: %s\nappears_transparent: %s\n"
                             "app_owns_titlebar_drag: %s",
                             Str(label), Str(movable ? "true" : "false"),
                             Str(transparent ? "true" : "false"),
                             Str(appOwnsDrag ? "true" : "false")));
    FocusHandle focus = FocusHandleNew(app);
    Entity<ExampleWindow> view = EntityNew<ExampleWindow>(app);
    ExampleWindow* self = view.Get(app);
    if (self) {
        self->label = summary;
        self->focus = focus;
    }
    Window* win = WindowOpenView(app, summary, 420, 280, view.id, opts);
    // Rust focuses the handle in its view constructor; here the window exists
    // only once WindowOpenView has returned.
    if (win) {
        FocusHandleFocus(win, focus);
    }
}

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    const int w = 420;
    const int h = 280;
    // Bounds::centered(None, ..) centers on the first screen's work area; a
    // window has to exist before that is known, so the grid starts at a fixed
    // place and steps by one window each way.
    ScreenBounds base = {200, 160, w, h};

    struct Spec {
        const char* label;
        bool movable;
        bool transparent;
        bool appOwnsDrag;
        int col;
        int row;
    };
    const Spec specs[4] = {
        {"Native titlebar, movable", true, false, false, 0, 0},
        {"Native titlebar, NOT movable", false, false, false, 1, 0},
        {"Custom titlebar, movable", true, true, false, 0, 1},
        {"Custom titlebar, NOT movable", false, true, false, 1, 1},
    };
    for (int i = 0; i < 4; i++) {
        ScreenBounds b = base;
        b.x += w * specs[i].col;
        b.y += h * specs[i].row;
        OpenTestWindow(app, b, specs[i].label, specs[i].movable,
                       specs[i].transparent, specs[i].appOwnsDrag);
    }
    int rc = AppRun(app);
    AppFree(app);
    return rc;
}
