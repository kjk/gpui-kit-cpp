/* gpui's window example, ported: zed-industries/zed,
   crates/gpui/examples/window.rs.

   The window-options matrix: thirteen buttons, each opening a subwindow with a
   different WindowOptions — normal, popup, floating, dialog, custom titlebar,
   invisible, unmovable, unresizable, unminimizable, hide the application,
   resize, and two prompts (one with non-English button labels).

   Rust:

       fn button(text: &str, on_click: impl Fn(&mut Window, &mut App) + 'static) -> impl IntoElement
       .. .child(button("Normal", |_, cx| cx.open_window(WindowOptions {
               window_bounds: Some(window_bounds),
               ..Default::default()
           }, |_, cx| cx.new(|_| SubWindow { custom_titlebar: false, is_dialog: false }))))
       .. .child(button("Hide Application", |window, cx| {
               cx.hide();
               window.spawn(cx, async move |cx| { .. timer(3s) .. cx.update(|_, cx| cx.activate(false)) })
           }))
       .. .child(button("Resize", |window, _| {
               let content_size = window.bounds().size;
               window.resize(size(content_size.height, content_size.width));
           }))
       .. .child(button("Prompt", |window, cx| {
               let answer = window.prompt(PromptLevel::Info, "Are you sure?", None, &["OK", "Cancel"], cx);
               cx.spawn(async move |_| { if answer.await.unwrap() == 0 { .. } })
           }))

   Each button is one handler here (`cx.open_window` becomes `WindowOpenView`
   with `WinOpts`), `cx.hide()`/`cx.activate(false)` are `AppHide`/`AppUnhide`,
   `window.resize` is `WindowResize`, `window.prompt` is `WindowPrompt` whose
   answer arrives at a `PromptResponse` listener, and `window.spawn` plus a
   three-second timer is `WindowSetTimeout`. A subwindow's "Close" button is
   `AppClose`. */

#include "gpui.h"

using namespace gpui;

struct SubWindow {
    bool customTitlebar = false;
    bool isDialog = false;

    static void OnClose(SubWindow*, Ctx* cx, const ClickEvent*) {
        AppClose(cx->win);
    }

    static void OnOpenDialog(SubWindow*, Ctx* cx, const ClickEvent*) {
        WinOpts opts = {};
        opts.kind = WindowKind::Dialog;
        // Rust opens this one centred (Bounds::centered) with the Dialog
        // taking the active window as its parent; an empty bounds is centred
        // here, and the parent is named explicitly.
        opts.parent = cx->win;
        Entity<SubWindow> view = EntityNew<SubWindow>(cx->app);
        SubWindow* self = view.Get(cx->app);
        if (self) {
            self->isDialog = true;
        }
        WindowOpenView(cx->app, StrL("SubWindow"), 250, 200, view.id, opts);
    }

    static El* Button(Ctx* cx, const char* label, int kind) {
        return Div(cx->a)
            ->Id(Str(label))
            ->Click(kind)
            ->PadX(8)
            ->Bg(RgbaHex(0xf7f7f7))
            ->Border(1, RgbaHex(0xe0e0e0))
            ->Radius(4)
            ->Cursor(CursorKind::Pointer)
            ->Child(TextEl(cx->a, Str(label)));
    }

    static El* Render(SubWindow* self, Ctx* cx) {
        Arena* a = cx->a;
        El* root = Div(a)->FlexCol()->Bg(RgbaHex(0xffffff))->SizeFull()->Gap(8);
        if (self->customTitlebar) {
            root->Child(Div(a)
                            ->FlexRow()
                            ->H(32)
                            ->PadX(16)
                            ->Bg(RgbaHex(0x0000ff))
                            ->Fg(RgbaHex(0xffffff))
                            ->W(kFill)
                            ->Child(Div(a)
                                        ->FlexRow()
                                        ->ItemsCenter()
                                        ->JustifyCenter()
                                        ->SizeFull()
                                        ->Child(TextEl(a, StrL("Custom Titlebar")))));
        }
        El* body = Div(a)->Pad(32)->FlexCol()->Gap(8)->Child(
            TextEl(a, StrL("SubWindow")));
        if (self->isDialog) {
            El* openDialog = Button(cx, "Open Nested Dialog", 1);
            openDialog->OnClick(Listen(cx, &OnOpenDialog));
            body->Child(openDialog);
        }
        El* close = Button(cx, "Close", 2);
        close->OnClick(Listen(cx, &OnClose));
        body->Child(close);
        root->Child(body);
        return root;
    }

    static void OnPromptAnswer(SubWindow*, Ctx*, const PromptResponse* r) {
        logf("SubWindow prompt answered: %d", r->ix);
    }
};

struct WindowDemo {
    // One `cx.open_window(WindowOptions { .. })` per button.
    static void Open(App* app, const WinOpts& opts, const char* title,
                     bool customTitlebar, bool isDialog) {
        Entity<SubWindow> view = EntityNew<SubWindow>(app);
        SubWindow* self = view.Get(app);
        if (self) {
            self->customTitlebar = customTitlebar;
            self->isDialog = isDialog;
        }
        WindowOpenView(app, Str(title), 250, 200, view.id, opts);
    }

    static void OnNormal(WindowDemo*, Ctx* cx, const ClickEvent*) {
        Open(cx->app, WinOpts{}, "Normal", false, false);
    }
    static void OnPopup(WindowDemo*, Ctx* cx, const ClickEvent*) {
        WinOpts o = {};
        o.kind = WindowKind::PopUp;
        Open(cx->app, o, "Popup", false, false);
    }
    static void OnFloating(WindowDemo*, Ctx* cx, const ClickEvent*) {
        WinOpts o = {};
        o.kind = WindowKind::Floating;
        Open(cx->app, o, "Floating", false, false);
    }
    static void OnDialog(WindowDemo*, Ctx* cx, const ClickEvent*) {
        WinOpts o = {};
        o.kind = WindowKind::Dialog;
        Open(cx->app, o, "Dialog", false, true);
    }
    static void OnCustomTitlebar(WindowDemo*, Ctx* cx, const ClickEvent*) {
        WinOpts o = {};
        o.clientTitleBar = true;
        Open(cx->app, o, "Custom Titlebar", true, false);
    }
    static void OnInvisible(WindowDemo*, Ctx* cx, const ClickEvent*) {
        WinOpts o = {};
        o.show = false;
        Open(cx->app, o, "Invisible", false, false);
    }
    static void OnUnmovable(WindowDemo*, Ctx* cx, const ClickEvent*) {
        WinOpts o = {};
        o.movable = false;
        o.clientTitleBar = true;
        Open(cx->app, o, "Unmovable", false, false);
    }
    static void OnUnresizable(WindowDemo*, Ctx* cx, const ClickEvent*) {
        WinOpts o = {};
        o.resizable = false;
        Open(cx->app, o, "Unresizable", false, false);
    }
    static void OnUnminimizable(WindowDemo*, Ctx* cx, const ClickEvent*) {
        WinOpts o = {};
        o.minimizable = false;
        Open(cx->app, o, "Unminimizable", false, false);
    }
    static void OnHideApplication(WindowDemo*, Ctx* cx, const ClickEvent*) {
        AppHide(cx->app);
        // Restore after three seconds, the way Rust's cx.hide() does.
        WindowSetTimeout(cx->win, 3000, Listen(cx, &OnRestore));
    }
    static void OnRestore(WindowDemo*, Ctx* cx, const ClickEvent*) {
        AppUnhide(cx->app);
        AppActivate(cx->win);
    }
    static void OnResize(WindowDemo*, Ctx* cx, const ClickEvent*) {
        // WindowFrameBounds is in screen units, WindowResize takes DIPs:
        // divide out the window's scale factor before swapping the sides, as
        // Rust does with the logical content size.
        ScreenBounds bounds = WindowFrameBounds(cx->win);
        float scale = WindowScaleFactor(cx->win);
        if (scale <= 0) {
            scale = 1;
        }
        WindowResize(cx->win, (float)bounds.h / scale, (float)bounds.w / scale);
    }
    static void OnPrompt(WindowDemo* self, Ctx* cx, const ClickEvent*) {
        (void)self;
        PromptButton answers[2] = {PromptButton::From(StrL("OK")),
                                   PromptButton::From(StrL("Cancel"))};
        WindowPrompt(cx->win, PromptLevel::Info, StrL("Are you sure?"), Str{},
                     answers, 2, Listen(cx, &OnPromptAnswer));
    }
    static void OnPromptNonEnglish(WindowDemo* self, Ctx* cx,
                                   const ClickEvent*) {
        (void)self;
        PromptButton answers[2] = {PromptButton::Ok(StrL("确定")),
                                   PromptButton::Cancel(StrL("取消"))};
        WindowPrompt(cx->win, PromptLevel::Info, StrL("Are you sure?"), Str{},
                     answers, 2, Listen(cx, &OnPromptAnswer));
    }
    static void OnPromptAnswer(WindowDemo*, Ctx*, const PromptResponse* r) {
        // Rust prints; a log line is the port's print.
        logf("You have clicked %s", Str(r->ix == 0 ? "OK" : "Cancel"));
    }

    static El* Button(Ctx* cx, const char* label, uint32_t kind) {
        El* b = Div(cx->a)
                    ->Id(Str(label))
                    ->Click((int)kind)
                    ->PadX(8)
                    ->Bg(RgbaHex(0xf7f7f7))
                    ->Border(1, RgbaHex(0xe0e0e0))
                    ->Radius(4)
                    ->Cursor(CursorKind::Pointer)
                    ->Child(TextEl(cx->a, Str(label)));
        switch (kind) {
            case 1: b->OnClick(Listen(cx, &OnNormal)); break;
            case 2: b->OnClick(Listen(cx, &OnPopup)); break;
            case 3: b->OnClick(Listen(cx, &OnFloating)); break;
            case 4: b->OnClick(Listen(cx, &OnDialog)); break;
            case 5: b->OnClick(Listen(cx, &OnCustomTitlebar)); break;
            case 6: b->OnClick(Listen(cx, &OnInvisible)); break;
            case 7: b->OnClick(Listen(cx, &OnUnmovable)); break;
            case 8: b->OnClick(Listen(cx, &OnUnresizable)); break;
            case 9: b->OnClick(Listen(cx, &OnUnminimizable)); break;
            case 10: b->OnClick(Listen(cx, &OnHideApplication)); break;
            case 11: b->OnClick(Listen(cx, &OnResize)); break;
            case 12: b->OnClick(Listen(cx, &OnPrompt)); break;
            default: b->OnClick(Listen(cx, &OnPromptNonEnglish)); break;
        }
        return b;
    }

    static El* Render(WindowDemo* self, Ctx* cx) {
        (void)self;
        Arena* a = cx->a;
        // `flex flex_wrap justify_center content_center`, exactly as Rust
        // spells the page: the lines wrap, and the wrapped lines sit together
        // in the middle of the box rather than being spread down it.
        El* root = Div(a)
                       ->Pad(16)
                       ->FlexRow()
                       ->FlexWrap()
                       ->Bg(RgbaHex(0xffffff))
                       ->SizeFull()
                       ->JustifyCenter()
                       ->ContentCenter()
                       ->Gap(8);
        struct Spec {
            const char* label;
            uint32_t kind;
        };
        const Spec specs[13] = {
            {"Normal", 1},          {"Popup", 2},
            {"Floating", 3},        {"Dialog", 4},
            {"Custom Titlebar", 5}, {"Invisible", 6},
            {"Unmovable", 7},       {"Unresizable", 8},
            {"Unminimizable", 9},   {"Hide Application", 10},
            {"Resize", 11},         {"Prompt", 12},
            {"Prompt (non-English)", 13},
        };
        for (const Spec& spec : specs) {
            root->Child(Button(cx, spec.label, spec.kind));
        }
        return root->Id(StrL("window-demo"));
    }

};

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    Entity<WindowDemo> view = EntityNew<WindowDemo>(app);
    return AppRunView(StrL("window"), 800, 600, view.id, app, WinOpts{});
}
