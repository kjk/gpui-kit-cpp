/* gpui's anchor example, ported: zed-industries/zed,
   crates/gpui/examples/anchor.rs.

   Nine buttons in a 3x3 grid, each with a label that appears on hover, on a
   deferred layer anchored to one of the eight corners around the button —the
   centre button has none.

   Rust:

       div().relative().child(
           div().id(("button",
   index)).w(button_size.width).h(button_size.height)
               .flex().items_center().justify_center().bg(white())
               .border_1().rounded_lg().border_color(black())
               .hover(|style| style.bg(black()).text_color(white()))
               .on_hover(cx.listener(move |this, hovered, _, cx| { .. }))
               .child(button.label))
       .when_some(self.hovered_button.filter(|_| is_hovered), |this, index| {
           let position = resolved_position(corner, button_size);
           this.child(deferred(
               anchored().anchor(corner).position(position)
                   .position_mode(AnchoredPositionMode::Local)
                   .snap_to_window()
                   .child(div().py_0p5().px_2().bg(black().opacity(0.75))
                       .text_color(rgb(0xffffff)).rounded_sm().shadow_sm()
                       .min_w(px(100.0)).text_sm().child(button.label))))
       })

   `anchored().anchor(corner)` is `AnchorCorner(opposite)`: the port puts the
   popup's named corner on the opposite edge of its parent, so a label for a
   top-left button is anchored by its bottom-left to the button's top-left and
   appears above it —the same side Rust's `resolved_position` aims at, with
   the box flush against the button instead of `button_size` away.
   `resolved_position`'s offsets are what the corner choice replaces. */

#include "gpui.h"

using namespace gpui;

// The eight corners around a button, in the order the grid puts them; -1 is
// the centre, which has no label.
struct AnchorButton {
    const char* label;
    int corner; // index into kAnchors, -1 for none
};

// The opposite edge each label is anchored by, per corner of the button it
// belongs to.
static const Anchor kAnchors[8] = {
    Anchor::BottomLeft,   // above, left-aligned
    Anchor::BottomCenter, // above, centred
    Anchor::BottomRight,  // above, right-aligned
    Anchor::LeftCenter,   // to the right, centred
    Anchor::RightCenter,  // to the left, centred
    Anchor::TopLeft,      // below, left-aligned
    Anchor::TopCenter,    // below, centred
    Anchor::TopRight,     // below, right-aligned
};

static const AnchorButton kButtons[9] = {
    {"TopLeft", 0},    {"TopCenter", 1},    {"TopRight", 2},
    {"LeftCenter", 3}, {"Center", -1},      {"RightCenter", 4},
    {"BottomLeft", 5}, {"BottomCenter", 6}, {"BottomRight", 7},
};

struct AnchorExample {
    int hovered = -1;

    static void OnHover(AnchorExample* self, Ctx* cx, const HoverEvent* ev,
                        intptr_t ix) {
        if (ev->hovered) {
            self->hovered = (int)ix;
        } else if (self->hovered == (int)ix) {
            self->hovered = -1;
        }
        Notify(cx);
    }

    // The label: a small dark pill above, below or beside the button.
    static El* Label(Ctx* cx, const AnchorButton& button) {
        return Div(cx->a)
            ->PadY(2)
            ->PadX(8)
            ->Bg(Rgba8(0, 0, 0, 191))
            ->Fg(RgbaHex(0xffffff))
            ->Radius(2)
            ->ShadowSm()
            ->MinW(100)
            ->Font(14)
            ->Child(TextEl(cx->a, Str(button.label)));
    }

    static El* Cell(AnchorExample* self, Ctx* cx, int ix) {
        const AnchorButton& button = kButtons[ix];
        bool hoverable = button.corner >= 0;

        El* face = Div(cx->a)
                       ->Id(StrDup(cx->a, Str(fmt("button%d", ix))))
                       ->Click(ix + 1)
                       ->W(120)
                       ->H(65)
                       ->Flex()
                       ->ItemsCenter()
                       ->JustifyCenter()
                       ->Bg(RgbaHex(0xffffff))
                       ->Child(TextEl(cx->a, Str(button.label)));
        if (hoverable) {
            face->Border(1, RgbaHex(0x000000))
                ->Radius(8)
                ->HoverBg(RgbaHex(0x000000))
                ->HoverFg(RgbaHex(0xffffff))
                ->OnHover(Listen(cx, &OnHover, ix));
        }

        El* cell = Div(cx->a)->Child(face);
        if (hoverable && self->hovered == ix) {
            El* label = Label(cx, button);
            cell->Child(Div(cx->a)
                            ->Deferred()
                            ->AnchorCorner(kAnchors[button.corner], 0, 0)
                            ->Child(label));
        }
        return cell;
    }

    static El* Render(AnchorExample* self, Ctx* cx) {
        Arena* a = cx->a;
        // Rust lays the nine out with `grid().grid_cols(3).gap_6()`. A flex
        // column of three flex rows is the same 3x3 arrangement: 3 * 120 +
        // 2 * 24 across and 3 * 65 + 2 * 24 down.
        El* grid = Div(a)->FlexCol()->Gap(24)->W(408)->H(243);
        for (int row = 0; row < 3; row++) {
            El* line = Div(a)->FlexRow()->Gap(24)->JustifyCenter();
            for (int col = 0; col < 3; col++) {
                line->Child(Cell(self, cx, row * 3 + col));
            }
            grid->Child(line);
        }
        return Div(a)
            ->FlexCol()
            ->SizeFull()
            ->ItemsCenter()
            ->JustifyCenter()
            ->Bg(RgbaHex(0xffffff))
            ->Gap(16)
            ->Pad(40)
            ->Child(TextEl(a, StrL("Popover with Anchor")))
            ->Child(grid);
    }
};

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    Entity<AnchorExample> view = EntityNew<AnchorExample>(app);
    return AppRunView(StrL("anchor"), 750, 600, view.id, app, WinOpts{});
}
