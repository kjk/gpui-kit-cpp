/* crates/gpui's elements/list.rs and elements/uniform_list.rs, the two
   virtualized lists an application builds with `list(state, ..)` and
   `uniform_list(id, count, ..)`.

   Both are the same element: a box the size its parent gives it, whose
   children are only the rows the viewport shows, placed at the offset the
   list has scrolled to. What differs is where a row's height comes from -
   `uniform_list` measures item 0 on every prepaint and lays every row out at
   that height, as Rust does, while `list` is handed one height per item.

   This engine lives here, in gpui, because that is where Rust keeps it: the
   list elements are gpui's, and gpui does not build them on crates/base's
   `VirtualList` (base has a virtual list of its own, and keeps it). */

#include "gpui/gpui.h"

namespace gpui {
namespace {

// One list's state: where it has scrolled to, what it reports to its caller,
// and the row builder. `ElementStateEntity` keys it by the list's id under the
// view that rendered the list, so it lives as long as that view keeps asking.
struct ListElState {
    // DIPs from the top of the content.
    float offset = 0;
    // What the last layout measured, which is what `ListScroll` carries out.
    float contentSize = 0;
    float viewport = 0;
    const float* sizes = nullptr;  // one height per item; null means uniform
    float rowH = 32;               // uniform height, or item 0's
    bool uniform = false;
    bool seeded = false;
    int count = 0;
    EntityId view = {};  // cx->self of the view that rendered the list
    ListRowFn row = nullptr;
    void* user = nullptr;
    ListScroll* out = nullptr;
};

// Frame-arena: what the prepaint hook needs, handed to it as the element's
// `customUser` the way the port's other prepaint-built elements do.
struct ListPaintData {
    App* app = nullptr;
    Window* win = nullptr;
    Arena* a = nullptr;
    ListElState* st = nullptr;
};

static float ListRowExtent(const ListElState& st, int ix) {
    if (st.uniform) {
        return st.rowH;
    }
    return ix >= 0 && ix < st.count ? st.sizes[ix] : st.rowH;
}

static float ListContentSize(const ListElState& st) {
    if (st.uniform) {
        return (float)st.count * st.rowH;
    }
    float total = 0;
    for (int i = 0; i < st.count; i++) {
        total += st.sizes[i];
    }
    return total;
}

// Where item `ix` starts, from the top of the content.
static float ListOrigin(const ListElState& st, int ix) {
    if (st.uniform) {
        return (float)ix * st.rowH;
    }
    float y = 0;
    for (int i = 0; i < ix && i < st.count; i++) {
        y += st.sizes[i];
    }
    return y;
}

// The first item whose bottom edge is past `offset`.
static int ListFirstAt(const ListElState& st, float offset) {
    if (st.uniform) {
        if (st.rowH <= 0) {
            return 0;
        }
        int ix = (int)(offset / st.rowH);
        if (ix < 0) ix = 0;
        if (ix > st.count) ix = st.count;
        return ix;
    }
    float y = 0;
    for (int i = 0; i < st.count; i++) {
        y += st.sizes[i];
        if (y > offset) {
            return i;
        }
    }
    return st.count;
}

// One wheel notch into the list: the offset moves and the view draws again.
// This is what makes the list scrollable at all - a scrolled box with no
// listener is skipped by the wheel.
static void ListOnScroll(ListElState* st, Ctx* cx, const ScrollEvent* ev) {
    st->offset = ev->offsetY;
    if (st->out) {
        st->out->offset = ev->offsetY;
    }
    Notify(cx);
}

// The list's prepaint: clamp the offset to what fits, report the three
// numbers a scrollbar needs, and build the rows the viewport shows.
static void ListPrePaint(PaintCtx* ctx, El* e, void* user) {
    auto* data = (ListPaintData*)user;
    if (!ctx || !e || !data || !data->st) {
        return;
    }
    ListElState* st = data->st;
    if (st->count <= 0) {
        e->contentH = 0;
        e->contentW = e->w;
        e->scrollY = 0;
        if (st->out) {
            st->out->offset = 0;
            st->out->contentSize = 0;
            st->out->viewport = e->h;
        }
        return;
    }
    // uniform_list measures item 0 on every prepaint and lays every row out at
    // that height, so a row whose font changes moves the rows with it. The
    // measurement is laid out with the list's own inherited text style, so a
    // row of bare text takes the frame's line height rather than the 0-font
    // fallback an unparented measure would take.
    if (st->uniform && st->row) {
        Ctx sampleCx = {};
        sampleCx.app = data->app;
        sampleCx.win = data->win;
        sampleCx.a = data->a;
        sampleCx.self = st->view;
        El* sample = st->row(st->user, &sampleCx, 0);
        if (sample) {
            LayoutEl(ctx, sample, 0, 0, e->w, 0, e->laidFont, e->style.color);
            if (sample->h > 0) {
                st->rowH = sample->h;
            }
        }
    }
    float viewport = e->h;
    float contentSize = ListContentSize(*st);
    if (st->uniform && st->rowH <= 0) {
        contentSize = 0;
    }
    float maxOffset = contentSize - viewport;
    if (maxOffset < 0) {
        maxOffset = 0;
    }
    if (st->offset > maxOffset) {
        st->offset = maxOffset;
    }
    if (st->offset < 0) {
        st->offset = 0;
    }
    st->contentSize = contentSize;
    st->viewport = viewport;
    e->contentH = contentSize;
    e->contentW = e->w;
    // The scroll region reads its position from the element each frame.
    e->scrollY = st->offset;
    if (st->out) {
        st->out->offset = st->offset;
        st->out->contentSize = contentSize;
        st->out->viewport = viewport;
    }

    // Only the rows the viewport shows, plus one past each end so a row's
    // box or a half-scrolled line is there to draw.
    int first = ListFirstAt(*st, st->offset);
    int last = first;
    float along = ListOrigin(*st, first) - st->offset;
    while (last < st->count && along < viewport) {
        along += ListRowExtent(*st, last);
        last++;
    }
    if (last < st->count) {
        last++;
    }
    if (first > last) {
        return;
    }

    Ctx rowCx = {};
    rowCx.app = data->app;
    rowCx.win = data->win;
    rowCx.a = data->a;
    rowCx.self = st->view;

    // Rows outside the list's box must not take hits: the row above the fold
    // is built to draw its bottom edge, not to be clicked through the header.
    Bounds savedMask = ctx->hitMask;
    bool hadMask = ctx->hasHitMask;
    ctx->hitMask = hadMask ? BoundsIntersect(savedMask, e->Bounds()) : e->Bounds();
    ctx->hasHitMask = true;

    e->first = nullptr;
    e->last = nullptr;
    for (int ix = first; ix < last; ix++) {
        El* rowEl = st->row ? st->row(st->user, &rowCx, ix) : nullptr;
        if (!rowEl) {
            continue;
        }
        float top = ListOrigin(*st, ix) - st->offset;
        float extent = ListRowExtent(*st, ix);
        LayoutEl(ctx, rowEl, e->x, e->y + top, e->w, extent, e->laidFont,
                 e->style.color);
        e->Child(rowEl);
    }

    ctx->hitMask = savedMask;
    ctx->hasHitMask = hadMask;
}

// The state a list keeps between frames, under `id` in the view's scope.
static ListElState* ListStateFor(Ctx* cx, Str id, Str kind, bool* fresh) {
    Entity<ListElState> entity = ElementStateEntity<ListElState>(cx, id, kind);
    ListElState* st = entity.Get(cx);
    if (fresh) {
        *fresh = !st || !st->seeded;
    }
    return st;
}

static El* ListBuild(Ctx* cx, Str id, int count, const float* sizes,
                     float rowH, ListScroll* scroll, ListRowFn row,
                     void* user, bool uniform) {
    if (!cx || !cx->a) {
        return nullptr;
    }
    bool fresh = false;
    ListElState* st =
        ListStateFor(cx, id, uniform ? StrL("uniform-list") : StrL("list"),
                     &fresh);
    if (!st) {
        return nullptr;
    }
    if (fresh && scroll) {
        // The caller's first offset is where the list starts: a large value
        // opens it at the bottom once the first layout clamps it.
        st->offset = scroll->offset;
    }
    st->seeded = true;
    st->count = count;
    st->sizes = uniform ? nullptr : sizes;
    st->uniform = uniform;
    st->rowH = rowH > 0 ? rowH : 32;
    st->row = row;
    st->user = user;
    st->view = cx->self;
    st->out = scroll;

    ListPaintData* data =
        (ListPaintData*)Alloc(cx->a, (int)sizeof(ListPaintData));
    if (!data) {
        return nullptr;
    }
    data->app = cx->app;
    data->win = cx->win;
    data->a = cx->a;
    data->st = st;

    // The state the wheel reports into: the listener has to be bound to the
    // entity, so the list can answer a scroll that arrives after its view has
    // been rebuilt.
    Entity<ListElState> scrollEntity =
        ElementStateEntity<ListElState>(cx, id,
                                        uniform ? StrL("uniform-list")
                                                : StrL("list"));
    El* e = Div(cx->a);
    e->Id(id);
    // A list fills the box its parent gives it, as Rust's size_full base style
    // does; the rows inside it are placed at prepaint.
    e->SizeFull();
    e->style.overflowY = Overflow::Scroll;
    e->style.overflowX = Overflow::Hidden;
    e->scrollId = HashClickId(id);
    e->onScroll = ListenTo(scrollEntity, &ListOnScroll);
    e->prePaint = &ListPrePaint;
    e->customUser = data;
    return e;
}
}  // namespace

// uniform_list: every row as tall as item 0, which prepaint measures again
// each frame - a font change moves the rows with it.
El* UniformListEl(Ctx* cx, Str id, int count, UniformListRowFn row,
                  void* user) {
    // The row builders share a signature; the element measures item 0 at
    // prepaint, so `rowH` starts at the port's default and is replaced there.
    return ListBuild(cx, id, count, nullptr, 0, nullptr,
                     (ListRowFn)row, user, true);
}

// list: one height per item, and the numbers written back into the caller's
// `ListScroll`.
El* ListEl(Ctx* cx, Str id, int count, const float* sizes, float rowH,
           ListScroll* scroll, ListRowFn row, void* user) {
    return ListBuild(cx, id, count, sizes, rowH, scroll, row, user, false);
}

}  // namespace gpui
