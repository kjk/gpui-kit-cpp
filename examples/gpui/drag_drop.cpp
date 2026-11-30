/* gpui's drag_drop example, ported: zed-industries/zed,
   crates/gpui/examples/drag_drop.rs.

   Three coloured boxes that can be dragged onto a drop target: the target
   takes the dragged box's colour and says which one it got, and a translucent
   copy of the box follows the pointer while the drag is in flight.

   Rust:

       div().id(("item", ix)).size_32().border_2().border_color(color)
           .text_color(color).cursor_move()
           .hover(|this| this.bg(color.opacity(0.2)))
           .child(format!("Item ({})", ix))
           .on_drag(drag_info, |info: &DragInfo, position, _, cx| {
               cx.new(|_| info.position(position))
           })
       ...
       div().id("drop-target").w_128().h_32()
           .border_3().border_color(self.drop_on.map(..).unwrap_or(black()))
           .when_some(self.drop_on, |this, info|
   this.bg(info.color.opacity(0.5))) .on_drop(cx.listener(|this, info:
   &DragInfo, _, _| { this.drop_on = Some(*info);
           }))
           .child("Drop items here")

   The payload is `OnDrag(<kind>, <ix>, <data>)` here and the target's
   `OnDrop(<kind>, ..)` gets a `DropEvent` with the same payload; `DropEvent`
   and `DragOver` replace `drag_over::<T>`. The drag view is where the two
   differ: Rust's `on_drag` returns a view that follows the pointer, and an
   element here carries no view — the view that started the drag paints the
   preview itself, from `WindowActiveDrag` and `WindowPointerPosition`, on a
   deferred layer above the page. See port-status.md. */

#include "gpui.h"

using namespace gpui;

// The payload names its kind by string and its item by index, and carries the
// colour so a drop handler needs nothing else.
struct DragInfo {
    Rgba color = {};
};

static const char* kDragKind = "DragInfo";

struct DragDropExample {
    DragInfo items[3] = {};
    // Some(ix) once a drop landed: which item the target holds.
    int dropped = -1;

    static void OnDropItem(DragDropExample* self, Ctx* cx,
                           const DropEvent* ev) {
        if (ev->drag.data) {
            self->dropped = ev->drag.ix;
            Notify(cx);
        }
    }

    // The 120x50 preview that follows the pointer, centred on it.
    static El* Preview(Ctx* cx, const DragInfo& info, int ix, Point at) {
        return Div(cx->a)
            ->Absolute()
            ->Deferred()
            ->DeferredLayer(8)
            ->Left(at.x - 60)
            ->Top(at.y - 25)
            ->Flex()
            ->JustifyCenter()
            ->ItemsCenter()
            ->W(120)
            ->H(50)
            ->Bg(Rgba8(info.color.r, info.color.g, info.color.b, 128))
            ->Fg(RgbaHex(0xffffff))
            ->Font(12)
            ->ShadowMd()
            ->Child(TextEl(cx->a, StrDup(cx->a, Str(fmt("Item %d", ix)))));
    }

    static El* Render(DragDropExample* self, Ctx* cx) {
        Arena* a = cx->a;
        const uint32_t colors[3] = {0x0000ff, 0xff0000, 0x00ff00};

        El* row =
            Div(a)->W(kFill)->MarginB(40)->JustifyCenter()->FlexRow()->Gap(16);
        for (int ix = 0; ix < 3; ix++) {
            Rgba color = RgbaHex(colors[ix]);
            row->Child(
                Div(a)
                    ->Id(StrDup(a, Str(fmt("item%d", ix))))
                    ->Click(100 + ix)
                    ->W(128)
                    ->H(128)
                    ->Flex()
                    ->JustifyCenter()
                    ->ItemsCenter()
                    ->Border(2, color)
                    ->Fg(color)
                    ->Cursor(CursorKind::ClosedHand)
                    ->HoverBg(Rgba8(color.r, color.g, color.b, 51))
                    ->OnDrag(Str(kDragKind), ix, &self->items[ix])
                    ->Child(TextEl(a, StrDup(a, Str(fmt("Item (%d)", ix))))));
        }

        Rgba targetColor = self->dropped >= 0 ? self->items[self->dropped].color
                                              : RgbaHex(0x000000);
        El* target = Div(a)
                         ->Id(StrL("drop-target"))
                         ->Click(500)
                         ->W(512)
                         ->H(128)
                         ->Flex()
                         ->JustifyCenter()
                         ->ItemsCenter()
                         ->Border(3, targetColor)
                         ->OnDrop(Str(kDragKind), Listen(cx, &OnDropItem))
                         ->Child(TextEl(a, StrL("Drop items here")));
        if (self->dropped >= 0) {
            Rgba c = self->items[self->dropped].color;
            target->Bg(Rgba8(c.r, c.g, c.b, 128));
        }

        El* root =
            Div(a)
                ->SizeFull()
                ->FlexCol()
                ->Gap(20)
                ->Bg(RgbaHex(0xffffff))
                ->JustifyCenter()
                ->ItemsCenter()
                ->Fg(RgbaHex(0x333333))
                ->Child(Div(a)->Font(20)->Child(TextEl(a, StrL("Drop & Drop"))))
                ->Child(row)
                ->Child(target);

        // The drag view, painted above the page while a drag is in flight:
        // Rust's `on_drag` render fn, rendered by the view that started it.
        const DragPayload* drag = WindowActiveDrag(cx);
        if (drag && StrEq(drag->kind, Str(kDragKind)) && drag->ix >= 0 &&
            drag->ix < 3) {
            Point at = WindowPointerPosition(cx);
            root->Child(Preview(cx, self->items[drag->ix], drag->ix, at));
        }
        return root;
    }
};

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    Entity<DragDropExample> view = EntityNew<DragDropExample>(app);
    DragDropExample* self = view.Get(app);
    const uint32_t colors[3] = {0x0000ff, 0xff0000, 0x00ff00};
    for (int i = 0; i < 3; i++) {
        self->items[i].color = RgbaHex(colors[i]);
    }
    return AppRunView(StrL("drag_drop"), 800, 600, view.id, app, WinOpts{});
}
