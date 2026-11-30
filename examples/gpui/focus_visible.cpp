/* gpui's focus_visible example, ported: zed-industries/zed,
   crates/gpui/examples/focus_visible.rs.

   Three buttons, each showing a focus border in its own way: the first on
   plain focus (always when focused), the second only on keyboard focus (CSS's
   :focus-visible), the third both — yellow on a click, green after Tab.

   Rust:

       actions!(example, [Tab, TabPrev, Quit]);
       cx.bind_keys([
           KeyBinding::new("tab", Tab, None),
           KeyBinding::new("shift-tab", TabPrev, None),
           KeyBinding::new("cmd-q", Quit, None),
       ]);
       div().id("app").track_focus(&self.focus_handle)
           .on_action(cx.listener(Self::on_tab)) ...
           .size_full().flex().flex_col().p_8().gap_6().bg(rgb(0xf3f4f6))
           .child(... "CSS focus-visible Demo" ...)
           .child(... self.message ...)
           .child(button 1 .focus(|s| s.border_4().border_color(rgb(0xfbbf24))))
           .child(button 2 .focus_visible(|s|
   s.border_4().border_color(rgb(0x10b981)))) .child(button 3 with both)

       fn on_tab(..) { window.focus_next(cx); self.message = "Pressed Tab -
   ..."; } fn on_tab_prev(..) { window.focus_prev(cx); ... }

   `focus(..)` and `focus_visible(..)` are `El::FocusBorder` and
   `El::FocusVisibleBorder` — the same two refinements `El::Focus` and
   `El::FocusVisible` take, for an example that has nothing but gpui.h.
   `window.focus_next/prev(cx)` is `FocusNext(win, trapId, backward)`, and the
   three chords are a `KeymapBind` over `ActionOf("example::Tab")` and
   friends. `tab_index(n)`/`tab_stop(true)` on the focus handles are
   `El::TabIndex`/`El::TabStop` on the buttons, which is where the port's tab
   walk reads them. */

#include "gpui.h"

using namespace gpui;

// actions!(example, [Tab, TabPrev, Quit]).
static uint32_t TabAction() {
    return ActionOf(StrL("example::Tab"));
}
static uint32_t TabPrevAction() {
    return ActionOf(StrL("example::TabPrev"));
}
static uint32_t QuitAction() {
    return ActionOf(StrL("example::Quit"));
}

// Tailwind's spacing at 4 DIPs to the step: p-8 32, gap-6 24, gap-4 16,
// gap-2 8, h-16 64, p-4 16; text-2xl 24, text-sm 14.
struct FocusVisibleExample {
    FocusHandle root = {};
    FocusHandle items[3] = {};
    // The line in the blue box: a static string, so it outlives the frame.
    const char* message =
        "Try clicking vs tabbing! Click shows no border, Tab shows border.";

    static void OnTab(FocusVisibleExample* self, Ctx* cx, const ActionEvent*) {
        FocusNext(cx->win, 0, false);
        self->message = "Pressed Tab - focus-visible border should appear!";
        Notify(cx);
    }

    static void OnTabPrev(FocusVisibleExample* self, Ctx* cx,
                          const ActionEvent*) {
        FocusNext(cx->win, 0, true);
        self->message =
            "Pressed Shift-Tab - focus-visible border should appear!";
        Notify(cx);
    }

    static void OnQuit(FocusVisibleExample*, Ctx* cx, const ActionEvent*) {
        AppQuitAll(cx->app);
    }

    static void OnClick1(FocusVisibleExample* self, Ctx* cx,
                         const ClickEvent*) {
        self->message = "Clicked button 1 - focus border is visible!";
        Notify(cx);
    }

    static void OnClick2(FocusVisibleExample* self, Ctx* cx,
                         const ClickEvent*) {
        self->message = "Clicked button 2 - no border! Try Tab instead.";
        Notify(cx);
    }

    static void OnClick3(FocusVisibleExample* self, Ctx* cx,
                         const ClickEvent*) {
        self->message = "Clicked button 3 - yellow border. Tab shows green!";
        Notify(cx);
    }

    // `button_base`: the blue rounded row every button starts from.
    static El* ButtonBase(Ctx* cx, Str id, Str label) {
        return Div(cx->a)
            ->Id(id)
            ->H(64)
            ->W(kFill)
            ->Flex()
            ->JustifyCenter()
            ->ItemsCenter()
            ->Bg(RgbaHex(0x2563eb))
            ->Fg(RgbaHex(0xffffff))
            ->Radius(6)
            ->Cursor(CursorKind::Pointer)
            ->FocusOnPress()
            ->HoverBg(RgbaHex(0x1d4ed8))
            ->Child(TextEl(cx->a, label));
    }

    static El* Section(Ctx* cx, Str title) {
        return Div(cx->a)->FlexCol()->Gap(8)->Child(
            Div(cx->a)
                ->Fg(RgbaHex(0x374151))
                ->Font(14)
                ->Bold()
                ->Child(TextEl(cx->a, title)));
    }

    static El* Render(FocusVisibleExample* self, Ctx* cx) {
        Arena* a = cx->a;
        El* section1 = Section(cx, StrL("1. Regular .focus() - always "
                                        "visible:"));
        section1->Child(ButtonBase(cx, StrL("button1"),
                                   StrL("Button with .focus() - always shows "
                                        "border when focused"))
                            ->TabIndex(1)
                            ->Click(1)
                            ->TrackFocus(self->items[0])
                            ->FocusBorder(4, RgbaHex(0xfbbf24))
                            ->OnClick(Listen(cx, &OnClick1)));

        El* section2 = Section(cx, StrL("2. New .focus_visible() - only "
                                        "keyboard:"));
        section2->Child(ButtonBase(cx, StrL("button2"),
                                   StrL("Button with .focus_visible() - only "
                                        "shows border with keyboard"))
                            ->TabIndex(2)
                            ->Click(2)
                            ->TrackFocus(self->items[1])
                            ->FocusVisibleBorder(4, RgbaHex(0x10b981))
                            ->OnClick(Listen(cx, &OnClick2)));

        El* section3 = Section(
            cx,
            StrL("3. Both .focus() (yellow) and .focus_visible() (green):"));
        section3->Child(
            ButtonBase(cx, StrL("button3"),
                       StrL("Button with both .focus() and .focus_visible()"))
                ->TabIndex(3)
                ->Click(3)
                ->TrackFocus(self->items[2])
                ->FocusBorder(4, RgbaHex(0xfbbf24))
                ->FocusVisibleBorder(4, RgbaHex(0x10b981))
                ->OnClick(Listen(cx, &OnClick3)));

        return Div(a)
            ->Id(StrL("app"))
            ->TrackFocus(self->root)
            ->TabStop(false)
            ->OnAction(TabAction(), Listen(cx, &OnTab))
            ->OnAction(TabPrevAction(), Listen(cx, &OnTabPrev))
            ->OnAction(QuitAction(), Listen(cx, &OnQuit))
            ->SizeFull()
            ->FlexCol()
            ->Pad(32)
            ->Gap(24)
            ->Bg(RgbaHex(0xf3f4f6))
            ->Child(Div(a)
                        ->Fg(RgbaHex(0x111827))
                        ->Font(24)
                        ->Bold()
                        ->Child(TextEl(a, StrL("CSS focus-visible Demo"))))
            ->Child(Div(a)
                        ->Pad(16)
                        ->Radius(6)
                        ->Bg(RgbaHex(0xdbeafe))
                        ->Fg(RgbaHex(0x1e3a8a))
                        ->Child(TextEl(a, Str(self->message))))
            ->Child(Div(a)
                        ->FlexCol()
                        ->Gap(16)
                        ->Child(section1)
                        ->Child(section2)
                        ->Child(section3));
    }
};

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    KeyBinding bindings[3] = {
        {"tab", TabAction(), nullptr, 0},
        {"shift-tab", TabPrevAction(), nullptr, 0},
        {"cmd-q", QuitAction(), nullptr, 0},
    };
    KeymapBind(bindings, 3);

    Entity<FocusVisibleExample> view = EntityNew<FocusVisibleExample>(app);
    FocusVisibleExample* self = view.Get(app);
    self->root = FocusHandleNew(app);
    for (int i = 0; i < 3; i++) {
        self->items[i] = FocusHandleNew(app);
    }
    Window* win = WindowOpenView(app, StrL("focus_visible"), 800, 600, view.id,
                                 WinOpts{});
    if (win) {
        FocusHandleFocus(win, self->root);
    }
    int rc = AppRun(app);
    AppFree(app);
    return rc;
}
