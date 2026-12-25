#include "base/virtual_list.h"
#include "gpui/paint.h"

#include <string.h>

namespace gpui {

static int VirtualListEndsBefore(const float* origins, const float* sizes,
                                 int count, float edge) {
    int low = 0;
    int high = count;
    while (low < high) {
        int mid = low + (high - low) / 2;
        if (origins[mid] + sizes[mid] <= edge) {
            low = mid + 1;
        } else {
            high = mid;
        }
    }
    return low;
}

VirtualRange VirtualListVisibleRangeFromLayout(const float* origins,
                                               const float* sizes, int count,
                                               float offset, float viewport) {
    VirtualRange r;
    if (!origins || !sizes || count <= 0) {
        return r;
    }
    r.first = VirtualListEndsBefore(origins, sizes, count, offset);
    int pastEnd =
        VirtualListEndsBefore(origins, sizes, count, offset + viewport);
    if (pastEnd == count) {
        r.end = count;
    } else if (origins[pastEnd] >= offset + viewport) {
        // This item starts at or past the viewport end, so it is the one
        // overdraw row. Adding another would prepare two.
        r.end = pastEnd + 1;
    } else {
        r.end = pastEnd + 2;
    }
    if (r.end > count) {
        r.end = count;
    }
    if (r.end < r.first) {
        r.end = r.first;
    }
    return r;
}

VirtualRange VirtualListVisibleRange(const float* sizes, int count,
                                     float offset, float viewport) {
    VirtualRange r;
    if (count <= 0) {
        return r;
    }
    // The first item whose end has passed the top edge.
    float cumulative = 0;
    for (int i = 0; i < count; i++) {
        cumulative += sizes[i];
        if (cumulative > offset) {
            r.first = i;
            break;
        }
    }
    // The first whose end has passed the bottom edge. If that item starts
    // at or past the edge it is already the one overdraw row; a crossing
    // item still earns one more.
    cumulative = 0;
    int last = 0;
    bool aligned = false;
    for (int i = 0; i < count; i++) {
        float origin = cumulative;
        cumulative += sizes[i];
        if (cumulative > offset + viewport) {
            last = i + 1;
            aligned = origin >= offset + viewport;
            break;
        }
    }
    if (last == 0) {
        // Nothing crossed the bottom edge, so the rest of the list fits.
        last = count;
    } else if (!aligned) {
        last += 1;
    }
    r.end = last < count ? last : count;
    return r;
}

VirtualRange VirtualListVisibleRows(int count, float rowSize, float offset,
                                    float viewport) {
    VirtualRange r;
    if (count <= 0 || rowSize <= 0) {
        return r;
    }
    // The first row whose end has passed the top edge. Scrolled past the end
    // of the list there is no such row, and Rust's scan leaves the first at
    // zero rather than clamping. The division is in double: an f32 quotient
    // past 2^27 px no longer names the row the pointer is in.
    double row = (double)rowSize;
    double top = (double)offset / row;
    int first = 0;
    if (top > 0 && top < (double)count) {
        first = (int)top;
    }
    r.first = first;
    // The first whose end has passed the bottom edge, counted in, plus one
    // overdraw row. A row that starts exactly on the edge is that overdraw
    // row already, so it does not earn another.
    double bottom = ((double)offset + (double)viewport) / row;
    int last = 0;
    if (bottom > 0) {
        last = bottom >= (double)count ? count : (int)bottom;
    }
    bool aligned = last < count && bottom == (double)last;
    int end = last >= count ? count : last + (aligned ? 1 : 2);
    r.end = end < count ? end : count;
    if (r.end < r.first) {
        r.end = r.first;
    }
    return r;
}

float VirtualListUniformAlong(int ix, float stride, float offset) {
    if (ix < 0 || stride == 0) {
        return 0;
    }
    return (float)((double)ix * (double)stride - (double)offset);
}

float VirtualListItemOrigin(const float* sizes, int count, int ix) {
    double at = 0;
    int n = ix < count ? ix : count;
    for (int i = 0; i < n; i++) {
        at += sizes[i];
    }
    return (float)at;
}

float VirtualListContentSize(const float* sizes, int count) {
    return VirtualListItemOrigin(sizes, count, count);
}

float VirtualListPixelFromLogical(const float* sizes, int count, int item,
                                  float into) {
    item = ClampI(item, 0, count);
    float pixel = 0;
    if (sizes) {
        // A size that is still 0 has not been drawn. Those sit in a prefix
        // ahead of the measured band, or past it: they add nothing, and the
        // walk continues so a logical top inside the band still has a pixel
        // offset. A measured row is at least 1px.
        for (int i = 0; i < item && i < count; i++) {
            if (sizes[i] > 0) pixel += sizes[i];
        }
    }
    return pixel + (into > 0 ? into : 0);
}

void VirtualListLogicalFromPixel(const float* sizes, int count, float rowH,
                                 float pixel, int* item, float* into) {
    if (pixel < 0) pixel = 0;
    int ix = 0;
    float rest = pixel;
    if (sizes) {
        // The unmeasured prefix does not occupy scroll space. Once a measured
        // row has been passed, the next unmeasured row is the end of what a
        // scroll can land on.
        int first = 0;
        while (first < count && sizes[first] <= 0) first++;
        if (first < count) {
            ix = first;
            while (ix < count) {
                float h = sizes[ix];
                if (h <= 0) break;
                if (rest < h) break;
                rest -= h;
                ix++;
            }
        }
    } else if (rowH > 0 && count > 0) {
        ix = (int)(pixel / rowH);
        if (ix >= count) ix = count - 1;
        if (ix < 0) ix = 0;
        rest = pixel - (float)ix * rowH;
    }
    if (item) *item = ix;
    if (into) *into = rest;
}

float VirtualListScrollTo(float origin, float size, float offset,
                          float viewport, float contentSize,
                          ScrollStrategy strategy) {
    float want = offset;
    if (strategy == ScrollStrategy::Center) {
        want = origin + size * 0.5f - viewport * 0.5f;
    } else if (strategy == ScrollStrategy::Start) {
        want = origin;
    } else if (origin < offset) {
        want = origin;
    } else if (origin + size > offset + viewport) {
        want = origin + size - viewport;
    }
    float most = contentSize - viewport;
    if (want > most) {
        want = most;
    }
    return want < 0 ? 0 : want;
}

// A size carries the gap that follows its item. The last item has none.
static float VirtualListAlignedSize(const float* sizes, int count, int ix,
                                    float gap) {
    float size = sizes[ix];
    if (ix + 1 < count) {
        size -= gap;
        if (size < 0) size = 0;
    }
    return size;
}

float VirtualListScrollToItem(const float* sizes, int count, int ix,
                              float offset, float viewport,
                              ScrollStrategy strategy, float gap) {
    if (ix < 0 || ix >= count) {
        return offset;
    }
    return VirtualListScrollTo(VirtualListItemOrigin(sizes, count, ix),
                               VirtualListAlignedSize(sizes, count, ix, gap),
                               offset, viewport,
                               VirtualListContentSize(sizes, count), strategy);
}

float VirtualListScrollToRow(int count, float rowSize, int ix, float offset,
                             float viewport, ScrollStrategy strategy) {
    if (ix < 0 || ix >= count) {
        return offset;
    }
    return VirtualListScrollTo((float)ix * rowSize, rowSize, offset, viewport,
                               (float)count * rowSize, strategy);
}

void VirtualListScrollToItemDeferred(VirtualListScrollHandle* h, int ix,
                                     ScrollStrategy strategy) {
    VirtualListScrollToItemDeferredWithOffset(h, ix, strategy, 0);
}

void VirtualListScrollToItemDeferredWithOffset(VirtualListScrollHandle* h,
                                               int ix, ScrollStrategy strategy,
                                               int offset) {
    if (!h) {
        return;
    }
    h->pending = true;
    h->pendingBottom = false;
    h->pendingIx = ix;
    h->pendingStrategy = strategy;
    h->pendingOffset = offset;
    h->pendingInItem = 0;
}

void VirtualListScrollToBottomDeferred(VirtualListScrollHandle* h) {
    if (!h) {
        return;
    }
    VirtualListScrollToItemDeferred(h, 0, ScrollStrategy::Top);
    h->pendingBottom = true;
}

bool VirtualListHandleLayout(VirtualListScrollHandle* h, const float* sizes,
                             int count, float itemSize, float viewport,
                             float gap) {
    if (!h) {
        return false;
    }
    float before = h->offset;
    h->itemsCount = count;
    h->viewport = viewport;
    h->contentSize =
        sizes ? VirtualListContentSize(sizes, count) : (float)count * itemSize;
    if (h->pending) {
        // The request is taken, whether or not there is an item to answer it
        // with: Rust's `take()` clears it either way.
        h->pending = false;
        int ix = h->pendingBottom ? count - 1 : h->pendingIx + h->pendingOffset;
        h->pendingBottom = false;
        if (ix >= 0 && ix < count) {
            h->offset =
                sizes
                    ? VirtualListScrollToItem(sizes, count, ix, h->offset,
                                              viewport, h->pendingStrategy, gap)
                    : VirtualListScrollToRow(count, itemSize, ix, h->offset,
                                             viewport, h->pendingStrategy);
            // The provisional row extent may be shorter than the saved
            // position. Keep the row in the measurement range and reapply
            // the same request when the row receives its measured extent.
            if (h->pendingStrategy == ScrollStrategy::Start &&
                h->pendingInItem < 0) {
                float origin = sizes ? VirtualListItemOrigin(sizes, count, ix)
                                     : (float)ix * itemSize;
                h->offset = origin + h->pendingInItem;
            } else if (h->pendingInItem > 0) {
                float extent =
                    sizes ? VirtualListAlignedSize(sizes, count, ix, gap)
                          : itemSize;
                h->offset +=
                    h->pendingInItem < extent ? h->pendingInItem : extent;
            }
        }
    }
    // The clamp: there is nothing to see past either end, however the offset
    // got there — a list that shrank under a scrolled view comes back.
    float most = h->contentSize - viewport;
    if (h->offset > most) {
        h->offset = most;
    }
    if (h->offset < 0) {
        h->offset = 0;
    }
    return h->offset != before;
}

VirtualRange VirtualListHandleRange(const VirtualListScrollHandle* h,
                                    const float* sizes, int count,
                                    float itemSize) {
    if (!h) {
        return {};
    }
    if (sizes) {
        return VirtualListVisibleRange(sizes, count, h->offset, h->viewport);
    }
    return VirtualListVisibleRows(count, itemSize, h->offset, h->viewport);
}

void ItemSizeLayoutBuild(ItemSizeLayout* layout, Axis axis,
                         const float* itemSizes, int count,
                         float uniformItemSize, float gap, float crossSize,
                         float scale) {
    if (!layout) {
        return;
    }
    layout->sizes.len = 0;
    layout->origins.len = 0;
    layout->contentSize = {};
    layout->gap = 0;
    if (scale > 0) {
        gap = SnapToDevice(gap, scale);
        uniformItemSize = SnapToDevice(uniformItemSize, scale);
    }
    layout->gap = gap;
    double origin = 0;
    for (int i = 0; i < count; i++) {
        float item = itemSizes ? itemSizes[i] : uniformItemSize;
        if (itemSizes && scale > 0) item = SnapToDevice(item, scale);
        float extent = item + (i + 1 < count ? gap : 0.f);
        VecAppend(layout->origins, (float)origin);
        VecAppend(layout->sizes, extent);
        origin += extent;
    }
    if (axis == Axis::Horizontal) {
        layout->contentSize.w = (float)origin;
        layout->contentSize.h = crossSize;
    } else {
        layout->contentSize.w = crossSize;
        layout->contentSize.h = (float)origin;
    }
}

struct VirtualListPaint {
    VirtualListOpts opts = {};
    // Which list this is, for LayoutRowCache: the view and the list's id.
    uint64_t layoutKey = 0;
    Arena* a = nullptr;
    App* app = nullptr;
    Window* win = nullptr;
};

static float VirtualListGeometryScale(const VirtualListOpts& o, Window* win) {
    // GPUI ListState's logical-scroll adapter keeps caller-owned extents and
    // offsets in the same unsnapped coordinate space.
    if (o.logicalScroll) return 0;
    return win && win->paint.dpi > 0 ? win->paint.dpi / 96.f : 1.f;
}

void VirtualListSetLogicalTop(void* paintUser, int item, float into) {
    auto* paint = (VirtualListPaint*)paintUser;
    if (!paint) return;
    paint->opts.topItem = item;
    paint->opts.topInto = into;
}

static float VirtualListAlignmentInset(const VirtualListOpts& o, float viewport,
                                       float content) {
    if (o.layoutAxis == Axis::Vertical && o.handle &&
        o.handle->alignment == ListAlignment::Bottom) {
        return std::max(viewport - content, 0.f);
    }
    return 0.f;
}

static void VirtualListAfterPaint(PaintCtx* ctx, El* e, void* user) {
    auto* paint = (VirtualListPaint*)user;
    const VirtualListOpts& o = paint->opts;
    if (!o.handle || o.logicalScroll || o.layoutAxis != Axis::Vertical) return;
    Bounds want;
    if (!WindowTakeAutoscroll(ctx->window, &want)) return;
    float top = e->y + o.pad;
    float height = std::max(e->h - o.pad * 2, 0.f);
    float inset = VirtualListAlignmentInset(o, height, o.handle->contentSize);
    float contentTop = top + inset - e->PaintedScrollY(ctx);
    float contentH = inset > 0 ? o.handle->contentSize : e->contentH;
    // A reveal dilates past the field, so the request may hang off the last
    // row. Overlap is enough; the clamp below stops the scroll at the end.
    // A request that misses this list entirely is the parent's.
    bool overlaps = want.x < e->x + e->w && want.Right() > e->x &&
                    want.y < contentTop + contentH &&
                    want.Bottom() > contentTop;
    if (!overlaps) {
        WindowRequestAutoscroll(ctx->window, want);
        return;
    }
    float delta = want.y < top || want.h > height
                      ? want.y - top
                      : std::max(want.y + want.h - (top + height), 0.f);
    float from = delta != 0 ? e->PaintedScrollY(ctx) : e->scrollY;
    float next = std::min(std::max(from + delta, 0.f),
                          std::max(e->contentH - e->h, 0.f));
    if (next != o.handle->offset) {
        o.handle->offset = next;
        WindowRequestAnimationFrame(ctx->window);
    }
}

static El* VirtualListTakeRow(const VirtualListOpts& o, El** rangeRows,
                              int first, int ix, Ctx* cx) {
    if (rangeRows) return rangeRows[ix - first];
    if (o.row) return o.row(o.user, cx, ix);
    return nullptr;
}

static void VirtualListPlace(PaintCtx* ctx, El* e, El* made, Axis axis,
                             float pad, float innerW, float innerH, float along,
                             float extent, uint64_t layoutKey, int ix) {
    float x = e->x + pad;
    float y = e->y + pad;
    float w = innerW;
    float h = innerH;
    if (axis == Axis::Horizontal) {
        x += along;
        w = extent;
    } else {
        y += along;
        h = extent;
    }
    // The rows are laid out under the list's own text style, the way GPUI
    // prepaints a list's items inside the text style the list was given.
    // Each row keeps its taffy nodes from one frame to the next, by index, so
    // a row still on screen is reconciled rather than laid out from nothing
    // — and a price ticking in one of its cells does not lay it out at all.
    Bounds savedMask = ctx ? ctx->hitMask : Bounds{};
    bool hadMask = ctx && ctx->hasHitMask;
    if (ctx) {
        ctx->hitMask =
            hadMask ? BoundsIntersect(savedMask, e->Bounds()) : e->Bounds();
        ctx->hasHitMask = true;
    }
    LayoutEl(ctx, made, x, y, w, h, e->laidFont, e->style.color,
             LayoutRowCache(ctx, layoutKey, ix));
    if (ctx) {
        ctx->hitMask = savedMask;
        ctx->hasHitMask = hadMask;
    }
    e->Child(made);
}

static float VirtualListMeasureItem(PaintCtx* ctx, El* e, El* made, Axis axis,
                                    float fallback) {
    Size got = MeasureEl(ctx, made, e->laidFont, e->style.color);
    float extent = axis == Axis::Horizontal ? got.w : got.h;
    if (extent <= 0) extent = fallback > 0 ? fallback : 1.f;
    return extent;
}

static void VirtualListBindRows(PaintCtx* ctx, El* e, VirtualListPaint* paint,
                                ItemSizeLayout* layout, float offset,
                                float viewport, float pad, float innerW,
                                float innerH) {
    const VirtualListOpts& o = paint->opts;
    Axis axis = o.layoutAxis;
    Ctx cx = {};
    cx.app = paint->app;
    cx.win = paint->win;
    cx.a = paint->a;
    cx.self = o.view;
    e->first = nullptr;
    e->last = nullptr;
    if (o.logicalScroll) {
        int ix = o.topItem;
        if (ix < 0) ix = 0;
        if (ix > o.count) ix = o.count;
        float along = -o.topInto;
        float origin = offset + along;
        // GPUI's list overdraw is on both sides of the viewport. The band
        // above is what a later wheel can scroll into: a page spliced in
        // above the reader has no height until it is measured, and a scroll
        // stops at the last measured row.
        if (o.overdraw > 0 && o.sizes && ix > 0) {
            float back = along;
            int above = ix;
            while (above > 0 && back > -o.overdraw) {
                int prev = above - 1;
                float extent =
                    prev < len(layout->sizes) ? layout->sizes[prev] : 0;
                if (extent <= 0) {
                    El* made = nullptr;
                    if (o.row) {
                        made = o.row(o.user, &cx, prev);
                    } else if (o.range) {
                        El* one = nullptr;
                        o.range(o.user, &cx, prev, prev + 1, &one);
                        made = one;
                    }
                    if (made) {
                        extent =
                            VirtualListMeasureItem(ctx, e, made, axis, o.rowH);
                        const_cast<float*>(o.sizes)[prev] = extent;
                        if (prev < len(layout->sizes))
                            layout->sizes[prev] = extent;
                    }
                }
                if (extent <= 0) break;
                back -= extent;
                above = prev;
            }
        }
        while (ix < o.count && along < viewport + o.overdraw) {
            El* made = nullptr;
            if (o.row) {
                made = o.row(o.user, &cx, ix);
            } else if (o.range) {
                El* one = nullptr;
                o.range(o.user, &cx, ix, ix + 1, &one);
                made = one;
            }
            if (!made) {
                if (!cx.a) break;
                made = Div(cx.a);
            }
            float extent = ix < len(layout->sizes) ? layout->sizes[ix] : o.rowH;
            if (extent <= 0) {
                extent = VirtualListMeasureItem(ctx, e, made, axis, o.rowH);
                if (o.sizes && ix < o.count) {
                    const_cast<float*>(o.sizes)[ix] = extent;
                }
                if (ix < len(layout->sizes)) layout->sizes[ix] = extent;
            }
            VirtualListPlace(ctx, e, made, axis, pad, innerW, innerH,
                             origin - offset, extent, paint->layoutKey, ix);
            along += extent;
            origin += extent;
            ix++;
        }
        return;
    }
    // Element::prepaint_at rounds where a row goes; the sizes are whole device
    // pixels already, so rounding the offset does the same for all of them.
    offset = axis == Axis::Horizontal ? e->PaintedScrollX(ctx)
                                      : e->PaintedScrollY(ctx);
    // Uniform rows divide in double and place from that, rather than from
    // an f32 origin table. uniform_list does the same so a row past 2^27 px
    // stays a stride apart from the next one.
    bool uniform = !o.sizes && o.rowH > 0;
    float stride = len(layout->sizes) ? layout->sizes[0] : 0;
    VirtualRange vis =
        uniform ? VirtualListVisibleRows(o.count, stride, offset, viewport)
                : VirtualListVisibleRangeFromLayout(
                      len(layout->origins) ? layout->origins.els : nullptr,
                      len(layout->sizes) ? layout->sizes.els : nullptr, o.count,
                      offset, viewport);
    int visibleCount = vis.end - vis.first;
    El** rangeRows = nullptr;
    if (o.range && visibleCount > 0 && cx.a) {
        rangeRows =
            (El**)Alloc(cx.a, (int)(sizeof(El*) * (size_t)visibleCount));
        if (rangeRows) {
            memset(static_cast<void*>(rangeRows), 0,
                   sizeof(El*) * (size_t)visibleCount);
            o.range(o.user, &cx, vis.first, vis.end, rangeRows);
        }
    }
    // Put spare viewport space before short content without making it part
    // of the scroll extent, so the scrollbar still sees the measured rows.
    float inset = VirtualListAlignmentInset(o, viewport, layout->contentSize.h);
    for (int ix = vis.first; ix < vis.end; ix++) {
        El* made = VirtualListTakeRow(o, rangeRows, vis.first, ix, &cx);
        if (!made) {
            if (!cx.a) continue;
            made = Div(cx.a);
        }
        float extent = ix < len(layout->sizes) ? layout->sizes[ix] : o.rowH;
        float along;
        if (uniform) {
            along = VirtualListUniformAlong(ix, stride, offset);
        } else {
            float origin = ix < len(layout->origins) ? layout->origins[ix]
                                                     : (float)ix * o.rowH;
            along = origin - offset;
        }
        VirtualListPlace(ctx, e, made, axis, pad, innerW, innerH, along + inset,
                         extent, paint->layoutKey, ix);
    }
}

static void VirtualListPrePaint(PaintCtx* ctx, El* e, void* user) {
    auto* paint = (VirtualListPaint*)user;
    if (!paint || !e || !paint->a) return;
    VirtualListOpts& o = paint->opts;
    float pad = o.pad;
    float innerW = e->w - pad * 2;
    float innerH = e->h - pad * 2;
    if (innerW < 0) innerW = 0;
    if (innerH < 0) innerH = 0;
    Axis axis = o.layoutAxis;
    float viewport = axis == Axis::Horizontal ? innerW : innerH;
    float cross = axis == Axis::Horizontal ? innerH : innerW;
    float scale = VirtualListGeometryScale(o, paint->win);

    ItemSizeLayout layout;
    ItemSizeLayoutBuild(&layout, axis, o.sizes, o.count, o.rowH, o.gap, cross,
                        scale);
    float offset = axis == Axis::Horizontal ? e->scrollX : e->scrollY;
    if (o.logicalScroll) {
        // Rows run on from the top item, so there is no offset to round.
        e->scrollExact = true;
        offset =
            VirtualListPixelFromLogical(o.sizes, o.count, o.topItem, o.topInto);
        if (axis == Axis::Horizontal)
            e->scrollX = offset;
        else
            e->scrollY = offset;
    }
    const float* sizes = len(layout.sizes) ? layout.sizes.els : nullptr;
    bool hadPending = o.handle && o.handle->pending;
    bool pendingBottom = hadPending && o.handle->pendingBottom;
    int pendingIx = hadPending ? o.handle->pendingIx : 0;
    int pendingOffset = hadPending ? o.handle->pendingOffset : 0;
    float pendingInItem = hadPending ? o.handle->pendingInItem : 0;
    ScrollStrategy pendingStrategy =
        hadPending ? o.handle->pendingStrategy : ScrollStrategy::Top;
    if (o.handle) {
        o.handle->axis = axis;
        o.handle->crossViewport = cross;
        VirtualListHandleLayout(o.handle, sizes, o.count, 0, viewport,
                                layout.gap);
        offset = o.handle->offset;
        if (axis == Axis::Horizontal)
            e->scrollX = offset;
        else
            e->scrollY = offset;
    }
    if (o.needsMeasure && o.sizes && o.row && o.count > 0) {
        // GPUI's ListState measures a row as it enters the overdraw range.
        // Start with the provisional extents to find that range, then rebuild
        // origins and the pending scroll request from the actual row boxes.
        // The handle request was consumed above; a following-tail request
        // needs the newly measured content size before it resolves.
        Ctx rowCx = {};
        rowCx.app = paint->app;
        rowCx.win = paint->win;
        rowCx.a = paint->a;
        rowCx.self = o.view;
        bool measureAll = axis == Axis::Vertical && o.measureAllWidth;
        if (measureAll && *o.measureAllWidth != cross) {
            for (int ix = 0; ix < o.count; ix++) o.needsMeasure[ix] = 1;
            *o.measureAllWidth = cross;
        }
        // A newly measured group can shrink enough to expose more rows.
        // Continue until the entire visible range has measured extents.
        for (int pass = 0; pass < o.count; pass++) {
            VirtualRange range =
                measureAll ? VirtualRange{0, o.count}
                           : VirtualListVisibleRangeFromLayout(
                                 layout.origins.els, layout.sizes.els, o.count,
                                 offset > o.overdraw ? offset - o.overdraw : 0,
                                 viewport + o.overdraw * 2);
            int anchor =
                VirtualListVisibleRangeFromLayout(
                    layout.origins.els, layout.sizes.els, o.count, offset, 0)
                    .first;
            float anchorOrigin =
                anchor < len(layout.origins) ? layout.origins[anchor] : 0;
            bool changed = false;
            for (int ix = range.first; ix < range.end; ix++) {
                if (!o.needsMeasure[ix]) continue;
                El* row = o.row(o.user, &rowCx, ix);
                Size measured = MeasureElAtWidth(ctx, row, cross);
                if (!measureAll && measured.h <= 0) continue;
                const_cast<float*>(o.sizes)[ix] = measured.h;
                o.needsMeasure[ix] = 0;
                changed = true;
            }
            if (!changed) break;
            ItemSizeLayoutBuild(&layout, axis, o.sizes, o.count, o.rowH, o.gap,
                                cross, scale);
            if (o.handle) {
                if (!hadPending && anchor < len(layout.origins))
                    o.handle->offset += layout.origins[anchor] - anchorOrigin;
                if (hadPending) {
                    o.handle->pending = true;
                    o.handle->pendingBottom = pendingBottom;
                    o.handle->pendingIx = pendingIx;
                    o.handle->pendingOffset = pendingOffset;
                    o.handle->pendingInItem = pendingInItem;
                    o.handle->pendingStrategy = pendingStrategy;
                }
                VirtualListHandleLayout(o.handle, layout.sizes.els, o.count, 0,
                                        viewport, layout.gap);
                offset = o.handle->offset;
                if (axis == Axis::Horizontal)
                    e->scrollX = offset;
                else
                    e->scrollY = offset;
            }
            if (measureAll) break;
        }
    }
    float content =
        axis == Axis::Horizontal ? layout.contentSize.w : layout.contentSize.h;
    if (axis == Axis::Horizontal) {
        e->contentW = content > innerW ? content : innerW;
        e->contentH = innerH;
    } else {
        e->contentH = content > innerH ? content : innerH;
        e->contentW = innerW;
    }
    VirtualListBindRows(ctx, e, paint, &layout, offset, viewport, pad, innerW,
                        innerH);
    // The rows came after the frame folded its element ids.
    IdsCollectChildren(e);
    // List::prepaint's take_autoscroll: a row that asked, while it was being
    // bound, for a box to be shown -- a TextView revealing a line -- has it
    // scrolled in by the least that does, and the rows are bound again
    // there. The box is where the row was last painted, so it is read
    // against where the content was then.
    Bounds want = {};
    if (o.handle && !o.logicalScroll && axis == Axis::Vertical &&
        WindowTakeAutoscroll(paint->win, &want)) {
        float top = e->y + pad;
        float bottom = top + innerH;
        float extent = layout.contentSize.h;
        float contentTop = top + VirtualListAlignmentInset(o, innerH, extent) -
                           e->PaintedScrollY(ctx);
        // Same overlap rule as VirtualListAfterPaint: a dilated reveal of
        // the last row still belongs to this list.
        bool inside = want.x < e->x + e->w && want.Right() > e->x &&
                      want.y < contentTop + extent &&
                      want.Bottom() > contentTop;
        float delta = 0;
        if (!inside) {
            WindowRequestAutoscroll(paint->win, want);
        } else if (want.h <= innerH) {
            if (want.y < top) {
                delta = want.y - top;
            } else if (want.y + want.h > bottom) {
                delta = want.y + want.h - bottom;
            }
        } else {
            delta = want.y - top;
        }
        float most = extent > innerH ? extent - innerH : 0.f;
        float from = delta != 0 ? e->PaintedScrollY(ctx) : offset;
        float next = std::min(std::max(from + delta, 0.f), most);
        if (next != offset) {
            offset = next;
            o.handle->offset = next;
            e->scrollY = next;
            VirtualListBindRows(ctx, e, paint, &layout, offset, viewport, pad,
                                innerW, innerH);
            IdsCollectChildren(e);
        }
    }
    if (o.logicalScroll && o.sizes) {
        float measured = VirtualListContentSize(o.sizes, o.count);
        if (axis == Axis::Horizontal) {
            e->contentW = measured > innerW ? measured : innerW;
        } else {
            e->contentH = measured > innerH ? measured : innerH;
        }
    }
}

// Infer's measured layout. The cross axis is one item laid out at its own
// size (measure_item); the main axis is the retained item-size sum. A
// definite style size wins. An automatic axis takes that content size, which
// is what a min-content or max-content constraint resolves to. Fill stays
// fill: this tree's parent assigns that, the way a percentage does once the
// parent is definite.
static float VirtualListInferLength(float specified, float content,
                                    bool infer) {
    if (specified > 0) {
        return specified;
    }
    if (infer && specified == kAuto) {
        return content;
    }
    return kFill;
}

static void VirtualListInferContent(Ctx* cx, const VirtualListOpts& o,
                                    float* main, float* cross) {
    *main = 0;
    *cross = 0;
    if (!cx || o.count <= 0 || !o.row) {
        return;
    }
    int ix = o.itemToMeasure;
    if (ix < 0) {
        ix = 0;
    }
    if (ix >= o.count) {
        ix = o.count - 1;
    }
    El* sample = o.row(o.user, cx, ix);
    PaintCtx paint = {};
    paint.app = cx->app;
    paint.window = cx->win;
    Size got = MeasureEl(&paint, sample, 0);
    float crossSize = o.layoutAxis == Axis::Horizontal ? got.h : got.w;
    ItemSizeLayout layout;
    ItemSizeLayoutBuild(&layout, o.layoutAxis, o.sizes, o.count, o.rowH, o.gap,
                        crossSize, VirtualListGeometryScale(o, cx->win));
    if (o.layoutAxis == Axis::Horizontal) {
        *main = layout.contentSize.w;
        *cross = layout.contentSize.h;
    } else {
        *main = layout.contentSize.h;
        *cross = layout.contentSize.w;
    }
}

El* VirtualList::New(Ctx* cx, Str id, const VirtualListOpts& o) {
    Arena* a = cx->a;
    bool infer = o.sizingBehavior == ListSizingBehavior::Infer;
    float inferMain = 0;
    float inferCross = 0;
    if (infer) {
        VirtualListInferContent(cx, o, &inferMain, &inferCross);
    }
    float along = o.layoutAxis == Axis::Horizontal ? o.viewW : o.viewH;
    float crossSpec = o.layoutAxis == Axis::Horizontal ? o.viewH : o.viewW;
    float viewport = VirtualListInferLength(along, inferMain, infer);
    if (viewport == kFill) {
        viewport = 0;
    }
    float cross = VirtualListInferLength(crossSpec, inferCross, infer);
    if (cross == kFill) {
        cross = 0;
    }
    float offset = o.layoutAxis == Axis::Horizontal ? o.scrollX : o.scrollY;
    if (o.logicalScroll) {
        offset =
            VirtualListPixelFromLogical(o.sizes, o.count, o.topItem, o.topInto);
    }
    if (o.handle && viewport > 0 && !o.needsMeasure &&
        !o.handle->pendingBottom) {
        o.handle->axis = o.layoutAxis;
        ItemSizeLayout layout;
        ItemSizeLayoutBuild(&layout, o.layoutAxis, o.sizes, o.count, o.rowH,
                            o.gap, cross, VirtualListGeometryScale(o, cx->win));
        const float* sizes = len(layout.sizes) ? layout.sizes.els : nullptr;
        VirtualListHandleLayout(o.handle, sizes, o.count, 0, viewport,
                                layout.gap);
        offset = o.handle->offset;
    }
    auto* paint = ArenaNew<VirtualListPaint>(a);
    paint->opts = o;
    // Copy the view now. The caller's Ctx does not live until prepaint.
    if (cx) paint->opts.view = cx->self;
    paint->a = a;
    paint->app = cx->app;
    paint->win = cx->win;
    {
        uint64_t h = Fnv1a64(kFnv1aBasis64, id.s, (size_t)len(id));
        h = (h ^ (uint32_t)paint->opts.view.index) * 1099511628211ull;
        h = (h ^ paint->opts.view.gen) * 1099511628211ull;
        paint->layoutKey = h;
    }
    El* e = New(cx, id)->ClipY()->ClipX();
    // Only the visible rows exist, so taffy's overflow rect is not this box's
    // scroll extent: layout must not clamp its offset to it.
    if (cx->win) LayoutMarkOwnScrollExtent(&cx->win->paint, e);
    // A definite viewport keeps the padding the constructor always folded
    // into it. An inferred content size does not: padding is the element's
    // own inset, added below.
    if (o.layoutAxis == Axis::Horizontal) {
        e->ScrollX(offset)->ScrollY(o.scrollY);
        float w = VirtualListInferLength(o.viewW, inferMain, infer);
        float h = VirtualListInferLength(o.viewH, inferCross, infer);
        if (o.viewW > 0) {
            w += o.pad * 2;
        }
        e->W(w)->H(h);
    } else {
        e->ScrollY(offset)->ScrollX(o.scrollX);
        float h = VirtualListInferLength(o.viewH, inferMain, infer);
        float w = VirtualListInferLength(o.viewW, inferCross, infer);
        if (o.viewH > 0) {
            h += o.pad * 2;
        }
        e->H(h)->W(w);
    }
    if (o.pad > 0) {
        e->Pad(o.pad);
    }
    e->revealFocus = true;
    e->revealAxisSet = true;
    e->revealAxisX = o.layoutAxis == Axis::Horizontal ? 1 : 0;
    e->revealAxisY = o.layoutAxis == Axis::Horizontal ? 0 : 1;
    if (o.axis == ScrollAxis::Vertical) {
        e->HideScrollbarX();
    } else if (o.axis == ScrollAxis::Horizontal) {
        e->HideScrollbarY();
    }
    if (o.scrollId) {
        e->ScrollId(o.scrollId)->OnScroll(o.onScroll);
    }
    e->prePaint = &VirtualListPrePaint;
    e->customUser = paint;
    e->lifecycle = ArenaNew<ElLifecycle>(a);
    e->lifecycle->afterPaint = &VirtualListAfterPaint;
    e->lifecycle->user = paint;
    if (o.scrollId && o.onScroll.IsValid()) {
        e->lifecycle->virtualListWheelAxis = o.layoutAxis == Axis::Horizontal
                                                 ? ScrollWheelAxis::Horizontal
                                                 : ScrollWheelAxis::Vertical;
        e->lifecycle->virtualListScrollKey = o.handle;
    }
    return e;
}

El* VirtualList::New(Ctx* cx, Str id) {
    Arena* a = cx->a;
    return Div(a)->Id(id);
}

El* virtual_list(Ctx* cx, Str id, Axis axis, const VirtualListOpts& opts) {
    VirtualListOpts copy = opts;
    copy.layoutAxis = axis;
    return VirtualList::New(cx, id, copy);
}

El* v_virtual_list(Ctx* cx, Str id, const VirtualListOpts& opts) {
    return virtual_list(cx, id, Axis::Vertical, opts);
}

El* h_virtual_list(Ctx* cx, Str id, const VirtualListOpts& opts) {
    return virtual_list(cx, id, Axis::Horizontal, opts);
}
} // namespace gpui
