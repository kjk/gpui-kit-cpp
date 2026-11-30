/* gpui's list_example, ported: zed-industries/zed,
   crates/gpui/examples/list_example.rs.

   A forty-row list that opens scrolled to the bottom, with a hand-drawn
   scrollbar beside it and a readout of what the list reports: the offset, the
   maximum offset and their fraction. The example exists to show how a
   scrollbar is built from `ListState`'s numbers, and how the thumb stays on
   its track while the list is measured.

   Rust:

       let list_state = ListState::new(ITEM_COUNT, ListAlignment::Bottom,
   px(500.)) .measure_all(); let max_offset =
   list_state.max_offset_for_scrollbar().y; let current_offset =
   -list_state.scroll_px_offset_for_scrollbar().y; let viewport_height =
   list_state.viewport_bounds().size.height; let raw_fraction = if max_offset >
   px(0.) { current_offset / max_offset } else { 0. }; let total_height =
   viewport_height + max_offset; let thumb_height = if total_height > px(0.) {
           px(viewport_height.as_f32() * viewport_height.as_f32() /
   total_height.as_f32()) .max(px(30.)) } else { px(30.) }; let track_space =
   viewport_height - thumb_height; let thumb_top = track_space * raw_fraction;
       let bug_detected = raw_fraction > 1.0;
       ... list(self.list_state.clone(), |index, _, _| {
               let height = px(30. + (index % 5) as f32 * 10.);
               div().h(height)...child(format!("Item {index}"))
           }).flex_1()
           ... scrollbar track | thumb

   `ListState` is `ListEl` here: it builds the visible rows out of a size per
   item, scrolls on the wheel, and writes `offset`, `contentSize` and
   `viewport` back into a `ListScroll` the view owns —so `max_offset` is
   `contentSize - viewport`, and the fraction is the offset over it. The rows
   are the same 30 to 70 DIPs tall. The list opens at the bottom because the
   view seeds the scroll with a large offset and the first layout clamps it;
   Rust gets that from `ListAlignment::Bottom`. */

#include "gpui.h"

using namespace gpui;

static const int kItemCount = 40;
static const float kScrollbarWidth = 12.f;

struct ListExample {
    ListScroll scroll = {};
    float sizes[kItemCount] = {};
    bool seeded = false;

    static El* Row(void* user, Ctx* cx, int ix) {
        auto* self = (ListExample*)user;
        return Div(cx->a)
            ->H(self->sizes[ix])
            ->W(kFill)
            ->Flex()
            ->ItemsCenter()
            ->PadX(12)
            ->BorderB(1, RgbaHex(0xeeeeee))
            ->Bg(RgbaHex(ix % 2 == 0 ? 0xfafafa : 0xffffff))
            ->Font(14)
            ->Child(TextEl(cx->a, StrDup(cx->a, Str(fmt("Item %d", ix)))));
    }

    static El* Render(ListExample* self, Ctx* cx) {
        Arena* a = cx->a;
        if (!self->seeded) {
            self->seeded = true;
            // ListAlignment::Bottom: start past the end and let the first
            // layout clamp the offset to the last screenful.
            self->scroll.offset = 1e9f;
        }

        // The scrollbar, from what the list last measured. A list that has not
        // been laid out yet reports zeroes, which the guards below handle.
        float maxOffset = self->scroll.contentSize - self->scroll.viewport;
        if (maxOffset < 0) {
            maxOffset = 0;
        }
        float current = self->scroll.offset;
        float fraction = maxOffset > 0 ? current / maxOffset : 0.f;
        float viewport = self->scroll.viewport;
        float total = viewport + maxOffset;
        float thumb = total > 0 ? viewport * viewport / total : 30.f;
        if (thumb < 30.f) {
            thumb = 30.f;
        }
        float trackSpace = viewport - thumb;
        if (trackSpace < 0) {
            trackSpace = 0;
        }
        float thumbTop = trackSpace * fraction;
        bool bug = fraction > 1.f;

        El* readout = Div(a)->FlexCol()->Gap(4)->Font(14)->Child(
            TextEl(a, StrDup(a, Str(fmt("offset: %.0f / max: %.0f | fraction: "
                                        "%.3f",
                                        current, maxOffset, fraction)))));
        Str bugLine =
            bug ? StrDup(a, Str(fmt("BUG: fraction is %.3f (> 1.0) — thumb is "
                                    "off-track!",
                                    (double)fraction)))
                : StrL("OK: fraction <= 1.0 — thumb is within track.");
        readout->Child(Div(a)->Fg(RgbaHex(bug ? 0xcc0000 : 0x008800))
                           ->Child(TextEl(a, bugLine)));

        El* list = ListEl(cx, StrL("items"), kItemCount, self->sizes, 30.f,
                          &self->scroll, &Row, self);
        list->Flex1();

        El* track = Div(a)
                        ->W(kScrollbarWidth)
                        ->H(kFill)
                        ->Shrink0()
                        ->Bg(RgbaHex(0xe0e0e0))
                        ->Child(Div(a)
                                    ->Absolute()
                                    ->Top(thumbTop)
                                    ->W(kFill)
                                    ->H(thumb)
                                    ->Bg(RgbaHex(bug ? 0xcc0000 : 0x888888))
                                    ->Radius(2));

        return Div(a)
            ->SizeFull()
            ->Bg(RgbaHex(0xffffff))
            ->FlexCol()
            ->Pad(16)
            ->Gap(8)
            ->Child(readout)
            ->Child(Div(a)
                        ->Flex1()
                        ->FlexRow()
                        ->OverflowHidden()
                        ->Border(1, RgbaHex(0xcccccc))
                        ->Radius(2)
                        ->Child(list)
                        ->Child(track));
    }
};

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    Entity<ListExample> view = EntityNew<ListExample>(app);
    // `30 + (index % 5) * 10`: 30, 40, 50, 60, 70, repeating.
    for (int i = 0; i < kItemCount; i++) {
        view.Get(app)->sizes[i] = 30.f + (float)(i % 5) * 10.f;
    }
    return AppRunView(StrL("list_example"), 400, 500, view.id, app, WinOpts{});
}
