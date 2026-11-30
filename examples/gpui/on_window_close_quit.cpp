/* gpui's on_window_close_quit example, ported: zed-industries/zed,
   crates/gpui/examples/on_window_close_quit.rs.

   Two windows, each holding a focus handle and each closing on `cmd-w`; when
   the last one goes, the application quits.

   Rust:

       actions!(example, [CloseWindow]);
       div().on_action(|_: &CloseWindow, window, _| window.remove_window())
           .track_focus(&self.focus_handle)
           .flex().flex_col().gap_3().bg(rgb(0x505050)).size(px(500.0))
           .justify_center().items_center().shadow_lg()
           .border_1().border_color(rgb(0x0000ff)).text_xl()
           .text_color(rgb(0xffffff))
           .child("Closing this window with cmd-w or the traffic lights should
   quit the application!")

       cx.bind_keys([KeyBinding::new("cmd-w", CloseWindow, None)]);
       cx.on_window_closed(|cx, _window_id| {
           if cx.windows().is_empty() { cx.quit(); }
       }).detach();
       // two windows, the second beside the first, each focused

   An action is its name hashed here — `ActionOf("example::CloseWindow")`
   — and `KeyBinding`/`KeymapBind` are gpui.h's spelling of `cx.bind_keys`.
   Closing a window is `AppQuit(win)`; the run loop ends when the last window
   has gone, which is what `cx.quit()` adds to the Rust example. The
   `on_window_closed` hook is registered the same way, and counts down the two
   windows it opened: on the port the quit is the loop's own. */

#include "gpui.h"

using namespace gpui;

// actions!(example, [CloseWindow]).
static uint32_t CloseWindowAction() {
    return ActionOf(StrL("example::CloseWindow"));
}

// What the closed-window hook counts. The example opened two, and the loop
// ends when the last has gone.
struct CloseQuitState {
    int open = 0;
};

static void OnWindowClosed(void* data, Window*) {
    auto* st = (CloseQuitState*)data;
    if (st->open > 0) {
        st->open--;
    }
    logf("window closed; %d still open", st->open);
}

struct ExampleWindow {
    FocusHandle focus = {};

    // `window.remove_window()`: close the window this handler ran in.
    static void OnClose(ExampleWindow*, Ctx* cx, const ActionEvent*) {
        AppQuit(cx->win);
    }

    static El* Render(ExampleWindow* self, Ctx* cx) {
        return Div(cx->a)
            ->OnAction(CloseWindowAction(), Listen(cx, &OnClose))
            ->TrackFocus(self->focus)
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
            ->Child(TextEl(cx->a,
                           StrL("Closing this window with cmd-w or the traffic "
                                "lights should quit the application!"))
                        ->Wrap());
    }
};

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    static CloseQuitState closed;
    closed.open = 2;

    KeyBinding bindings[1] = {{"cmd-w", CloseWindowAction(), nullptr, 0}};
    KeymapBind(bindings, 1);
    AppOnWindowClosed(app, &OnWindowClosed, &closed);

    Entity<ExampleWindow> first = EntityNew<ExampleWindow>(app);
    first.Get(app)->focus = FocusHandleNew(app);
    Window* winA = WindowOpenView(app, StrL("Example Window"), 500, 500,
                                  first.id, WinOpts{});
    if (winA) {
        FocusHandleFocus(winA, first.Get(app)->focus);
    }

    // The second beside the first, the way the Rust example moves its bounds
    // by one window width.
    WinOpts beside = {};
    if (winA) {
        ScreenBounds frame = WindowFrameBounds(winA);
        beside.bounds = {frame.x + frame.w, frame.y, frame.w, frame.h};
    }
    Entity<ExampleWindow> second = EntityNew<ExampleWindow>(app);
    second.Get(app)->focus = FocusHandleNew(app);
    Window* winB = WindowOpenView(app, StrL("Example Window"), 500, 500,
                                  second.id, beside);
    if (winB) {
        FocusHandleFocus(winB, second.Get(app)->focus);
    }

    int rc = AppRun(app);
    AppFree(app);
    return rc;
}
