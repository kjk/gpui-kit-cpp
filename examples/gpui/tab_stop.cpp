/* gpui's tab_stop example, ported: zed-industries/zed,
   crates/gpui/examples/tab_stop.rs.

   Tab order in one window: five plain rows at tab indices 1, 2, 3, 0 and 2 —
   the index-0 row is not a tab stop; two buttons at 4 and 5; and two tab
   groups (6 and 7) whose children carry their own 1, 2, 3 and are each one
   stop for the Tab walk.

   Rust:

       actions!(example, [Tab, TabPrev]);
       cx.bind_keys([KeyBinding::new("tab", Tab, None),
                     KeyBinding::new("shift-tab", TabPrev, None)]);
       let items = vec![cx.focus_handle().tab_index(1).tab_stop(true), ..,
                        cx.focus_handle(),                       // index 0
                        .., cx.focus_handle().tab_index(2).tab_stop(true)];
       div().id("app").track_focus(&self.focus_handle)
           .on_action(cx.listener(Self::on_tab)) ...
           .child(self.message.clone())
           .children(self.items.iter().enumerate().map(|(ix, item_handle)| {
               div().id(("item", ix)).track_focus(item_handle)
                   .when(item_handle.tab_stop && item_handle.is_focused(window),
                         tab_stop_style)
                   .map(|this| match item_handle.tab_stop {
                       true => this.hover(..).child(format!("tab_index: {}",
   ..)), false => this.opacity(0.4).child("tab_stop: false"),
                   })
           }))
           .child(button("el1").tab_index(4).child("Button 1")..)
           .child(button("el2").tab_index(5).child("Button 2")..)
           .child(div().id("group-1").tab_index(6).tab_group().tab_stop(false)
               .child(button("group-1-button-1").tab_index(1).child("Tab index
   [6, 1]"))
               ..)

   The port reads the tab index and the stop flag off the element
   (`El::TabIndex` / `El::TabStop`) where Rust keeps them on the focus handle,
   and `tab_group()` is `El::TabGroup`, which makes the children one stop the
   walk enters at the child it left from — so a group is a stop wherever its
   own tab index says, not where its children's indices would sort. */

#include "gpui.h"

using namespace gpui;

static uint32_t TabAction() {
    return ActionOf(StrL("example::Tab"));
}
static uint32_t TabPrevAction() {
    return ActionOf(StrL("example::TabPrev"));
}

// What the example says when a key arrives.
static const char* kInitialMessage =
    "Press `Tab`, `Shift-Tab` to switch focus.";

struct TabStopExample {
    FocusHandle root = {};
    FocusHandle items[5] = {};
    FocusHandle buttons[2] = {};
    FocusHandle group[2][3] = {};
    const char* message = kInitialMessage;

    static void OnTab(TabStopExample* self, Ctx* cx, const ActionEvent*) {
        FocusNext(cx->win, 0, false);
        self->message = "You have pressed `Tab`.";
        Notify(cx);
    }

    static void OnTabPrev(TabStopExample* self, Ctx* cx, const ActionEvent*) {
        FocusNext(cx->win, 0, true);
        self->message = "You have pressed `Shift-Tab`.";
        Notify(cx);
    }

    static void OnClick(TabStopExample* self, Ctx* cx, const ClickEvent*) {
        self->message = "You have clicked a button.";
        Notify(cx);
    }

    // `button(id)`: a black row that shows the blue border when focused.
    static El* Button(Ctx* cx, Str id, int click, FocusHandle focus,
                      Str label) {
        return (Div(cx->a)
                    ->Id(id)
                    ->Click(click)
                    ->H(40)
                    ->Flex1()
                    ->Flex()
                    ->JustifyCenter()
                    ->ItemsCenter()
                    ->Border(1, RgbaHex(0x000000))
                    ->Bg(RgbaHex(0x000000))
                    ->Fg(RgbaHex(0xffffff))
                    ->ShadowSm()
                    ->TrackFocus(focus)
                    ->FocusOnPress()
                    ->FocusBorder(3, RgbaHex(0x0000ff))
                    ->OnClick(Listen(cx, &OnClick)))
            ->Child(TextEl(cx->a, label));
    }

    static El* Render(TabStopExample* self, Ctx* cx) {
        Arena* a = cx->a;
        El* root = Div(a)
                       ->Id(StrL("app"))
                       ->TrackFocus(self->root)
                       ->TabStop(false)
                       ->OnAction(TabAction(), Listen(cx, &OnTab))
                       ->OnAction(TabPrevAction(), Listen(cx, &OnTabPrev))
                       ->SizeFull()
                       ->FlexCol()
                       ->Pad(16)
                       ->Gap(12)
                       ->Bg(RgbaHex(0xffffff))
                       ->Fg(RgbaHex(0x000000))
                       ->Child(TextEl(a, Str(self->message)));

        // The five plain stops. The fourth is the plain focus handle: index 0
        // with tab_stop false, so Tab skips it and it is drawn faded. The
        // last is index 2 and a stop.
        struct ItemSpec {
            int tabIndex;
            bool tabStop;
            const char* text;
        };
        const ItemSpec specs[5] = {
            {1, true, "tab_index: 1"},      {2, true, "tab_index: 2"},
            {3, true, "tab_index: 3"},      {0, false, "tab_stop: false"},
            {2, true, "tab_index: 2"},
        };
        for (int i = 0; i < 5; i++) {
            El* item = Div(a)
                           ->Id(StrDup(a, Str(fmt("item%d", i))))
                           ->Click(100 + i)
                           ->H(40)
                           ->W(kFill)
                           ->Flex()
                           ->JustifyCenter()
                           ->ItemsCenter()
                           ->Border(1, RgbaHex(0x000000))
                           ->TrackFocus(self->items[i])
                           ->FocusOnPress()
                           ->TabIndex(specs[i].tabIndex)
                           ->TabStop(specs[i].tabStop)
                           ->FocusBorder(3, RgbaHex(0x0000ff))
                           ->Child(TextEl(a, Str(specs[i].text)));
            if (specs[i].tabStop) {
                item->HoverBg(Rgba8(0, 0, 0, 26));
            } else {
                item->Opacity(0.4f);
            }
            root->Child(item);
        }

        // Button 1 and Button 2 at tab indices 4 and 5.
        El* row = Div(a)->FlexRow()->Gap(12);
        row->Child(
            Button(cx, StrL("el1"), 201, self->buttons[0], StrL("Button 1"))
                ->TabIndex(4));
        row->Child(
            Button(cx, StrL("el2"), 202, self->buttons[1], StrL("Button 2"))
                ->TabIndex(5));
        root->Child(row);

        // The two tab groups: each is one stop, at its own index, whose
        // children cycle 1, 2, 3 once the walk is inside.
        for (int g = 0; g < 2; g++) {
            El* group = Div(a)
                            ->Id(StrDup(a, Str(fmt("group-%d", g + 1))))
                            ->Click(300 + g)
                            ->TabIndex(6 + g)
                            ->TabGroup()
                            ->TabStop(false)
                            ->FlexCol()
                            ->Gap(12);
            for (int k = 0; k < 3; k++) {
                group->Child(
                    Button(
                        cx,
                        StrDup(a, Str(fmt("group-%d-button-%d", g + 1, k + 1))),
                        400 + g * 10 + k, self->group[g][k],
                        StrDup(a, Str(fmt("Tab index [%d, %d]", 6 + g, k + 1))))
                        ->TabIndex(k + 1));
            }
            root->Child(group);
        }
        return root;
    }
};

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    KeyBinding bindings[2] = {
        {"tab", TabAction(), nullptr, 0},
        {"shift-tab", TabPrevAction(), nullptr, 0},
    };
    KeymapBind(bindings, 2);

    Entity<TabStopExample> view = EntityNew<TabStopExample>(app);
    TabStopExample* self = view.Get(app);
    self->root = FocusHandleNew(app);
    for (int i = 0; i < 5; i++) {
        self->items[i] = FocusHandleNew(app);
    }
    for (int i = 0; i < 2; i++) {
        self->buttons[i] = FocusHandleNew(app);
    }
    for (int g = 0; g < 2; g++) {
        for (int k = 0; k < 3; k++) {
            self->group[g][k] = FocusHandleNew(app);
        }
    }
    Window* win =
        WindowOpenView(app, StrL("tab_stop"), 800, 600, view.id, WinOpts{});
    if (win) {
        FocusHandleFocus(win, self->root);
    }
    int rc = AppRun(app);
    AppFree(app);
    return rc;
}
