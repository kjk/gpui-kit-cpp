#include "ui/message_scroller.h"
#include "ui/button.h"
#include "ui/virtual_list.h"
#include "base/scroll_bounce.h"
#include "base/virtual_list.h"

#include <math.h>

namespace gpui {

namespace component {

MessageScrollerState::~MessageScrollerState() {
    VecReset(heights);
    VecReset(needsMeasure);
}

void MessageScrollerState::Init(MessageScrollerState* self, int itemCount) {
    if (!self) {
        return;
    }
    self->uniformItemHeight = 0;
    self->handle.alignment = ListAlignment::Top;
    self->Reset(nullptr, itemCount);
}

MessageScrollerState* MessageScrollerState::WithUniformItemHeight(
    float height) {
    uniformItemHeight = isfinite(height) && height > 0 ? height : 0;
    float estimate = uniformItemHeight > 0 ? uniformItemHeight
                                           : kMessageScrollerEstimatedRowHeight;
    // VirtualList starts layout from these extents and replaces only the rows
    // it measures. Its first layout preserves the other estimates.
    for (int i = 0; i < len(heights); i++) {
        if (needsMeasure[i]) {
            heights[i] = estimate;
        }
    }
    handle.contentSize = VirtualListContentSize(heights.els, len(heights));
    return this;
}

MessageScrollerState* MessageScrollerState::WithAlignment(
    ListAlignment alignment) {
    // The C++ handle can switch placement without rebuilding row estimates.
    handle.alignment = alignment;
    ScrollToEnd(nullptr);
    return this;
}

int MessageScrollerState::ItemCount() const {
    return len(heights);
}

bool MessageScrollerState::IsFollowingTail() const {
    return followTail;
}

ListOffset MessageScrollerState::LogicalScrollTop() const {
    ListOffset top;
    // A deferred tail scroll has not been applied yet: GPUI reports
    // item_count until layout replaces that anchor with a real row.
    // ScrollToOffset reports the requested row and its inner offset before
    // layout.
    if (handle.pending) {
        if (followTail) {
            top.itemIx = len(heights);
            return top;
        }
        int ix = handle.pendingIx + handle.pendingOffset;
        if (ix < 0) {
            ix = 0;
        }
        if (ix > len(heights)) {
            ix = len(heights);
        }
        top.itemIx = ix;
        top.offsetInItem = handle.pendingInItem;
        return top;
    }
    if (handle.alignment == ListAlignment::Bottom && !IsScrolledUp()) {
        return {ItemCount(), 0};
    }
    VirtualListLogicalFromPixel(heights.els, len(heights), 0, handle.offset,
                                &top.itemIx, &top.offsetInItem);
    return top;
}

bool MessageScrollerState::IsScrolledUp() const {
    float maxOffset = handle.contentSize - handle.viewport;
    if (maxOffset <= 0) {
        return false;
    }
    if (followTail) {
        return false;
    }
    // is_scrolled_to_end, with the half-pixel a laid-out offset can carry.
    return handle.offset < maxOffset - 0.5f;
}

bool MessageScrollerState::ValidRange(int start, int end) const {
    return start >= 0 && start <= end && end <= len(heights);
}

void MessageScrollerState::Reset(Ctx* cx, int itemCount) {
    bool hinted = uniformItemHeight > 0;
    float estimate =
        hinted ? uniformItemHeight : kMessageScrollerEstimatedRowHeight;
    // A hinted reset has a known content extent at the last viewport size,
    // before layout measures any of the new rows.
    float viewport = hinted ? handle.viewport : 0;
    ListAlignment alignment = handle.alignment;
    VecClear(heights);
    VecClear(needsMeasure);
    for (int i = 0; i < itemCount; i++) {
        VecAppend(heights, estimate);
        VecAppend(needsMeasure, (uint8_t)1);
    }
    handle = VirtualListScrollHandle{};
    handle.alignment = alignment;
    handle.itemsCount = itemCount;
    handle.viewport = viewport;
    if (hinted) {
        handle.contentSize = (float)len(heights) * estimate;
    }
    followTail = true;
    VirtualListScrollToBottomDeferred(&handle);
    static uint64_t nextGeneration = 1;
    generation = nextGeneration++;
    unsettled = true;
    if (cx) {
        Notify(cx);
    }
}

static float MessageScrollerSpliceEstimate(const MessageScrollerState& state,
                                           ListOffset top, int start, int end,
                                           int count) {
    float hint = state.uniformItemHeight;
    int added = count - (end - start);
    if (hint > 0 && added > 0) {
        // C++ installs the initial hint directly on the retained list, even
        // before its first layout. Rows inserted then join the same estimate.
        if (state.handle.viewport <= 0) return hint;
        int itemCount = state.ItemCount();
        bool followedAppend = state.followTail && start == itemCount;
        if (followedAppend || top.itemIx >= itemCount) {
            // The tail stays at the bottom. Estimate the inserted rows and
            // the surviving suffix at the hint to see whether they fit.
            int rowsThroughEnd = count + (itemCount - end);
            if (hint * rowsThroughEnd > state.handle.viewport) return hint;
        } else {
            // As in GPUI, a preceding row without a measurement counts as
            // below the view. A splice ending above the top stays there.
            int before = start - 1;
            if (end <= top.itemIx ||
                (before >= 0 &&
                 (state.needsMeasure[before] ||
                  VirtualListItemOrigin(state.heights.els, itemCount, before) >=
                      state.handle.offset + state.handle.viewport))) {
                return hint;
            }
        }
    }
    return kMessageScrollerEstimatedRowHeight;
}

bool MessageScrollerState::Splice(Ctx* cx, int start, int end, int count) {
    if (!ValidRange(start, end) || count < 0) {
        return false;
    }
    int survivors = len(heights) - (end - start);
    if (count > INT32_MAX - survivors) return false;
    int size = survivors + count;
    if (size > len(heights) &&
        (!VecReserve(heights, size) || !VecReserve(needsMeasure, size))) {
        return false;
    }
    ListOffset top;
    if (!followTail || (uniformItemHeight > 0 && start != len(heights) &&
                        size > len(heights))) {
        top = LogicalScrollTop();
    }
    float estimate =
        MessageScrollerSpliceEstimate(*this, top, start, end, count);
    // The public bottom sentinel is not a row anchor for a splice after an
    // explicit scroll that clamped at the end without enabling tail following.
    if (!followTail && handle.alignment == ListAlignment::Bottom &&
        !handle.pending && top.itemIx == ItemCount()) {
        VirtualListLogicalFromPixel(heights.els, ItemCount(), 0, handle.offset,
                                    &top.itemIx, &top.offsetInItem);
    }
    if (end > start) {
        VecRemoveAtN(heights, start, end - start);
        VecRemoveAtN(needsMeasure, start, end - start);
    }
    if (count > 0) {
        float* rows = VecInsertSpace(heights, start, count);
        uint8_t* flags = VecInsertSpace(needsMeasure, start, count);
        for (int i = 0; i < count; i++) {
            rows[i] = estimate;
            flags[i] = 1;
        }
    }
    handle.itemsCount = len(heights);

    // Keep measuring the last row, the survivor next to the splice and the
    // first row when its inset can change. New rows keep their estimate up to
    // measurement; only their extents received the uniform hint.
    auto remeasure = [&](int row) {
        if (row < 0 || row >= len(heights)) return;
        if (row < start || row >= start + count) {
            heights[row] = kMessageScrollerEstimatedRowHeight;
        }
        needsMeasure[row] = 1;
    };
    int last = len(heights) - 1;
    remeasure(last);
    remeasure(start - 1);
    if (start == 0) {
        remeasure(0);
        remeasure(count);
    }

    // Work in row coordinates so the anchor survives both the splice and
    // layout's replacement of estimated heights with measurements.
    if (!followTail && start - 1 <= top.itemIx) {
        if (top.itemIx >= end) {
            top.itemIx += count - (end - start);
        } else if (top.itemIx >= start) {
            top = {start, 0};
        }
        if (last >= 0) {
            int ix = std::min(top.itemIx, last);
            VirtualListScrollToItemDeferred(&handle, ix, ScrollStrategy::Start);
            handle.pendingInItem = top.offsetInItem;
            handle
                .offset = VirtualListItemOrigin(heights.els, len(heights), ix) +
                          fminf(top.offsetInItem, heights[ix]);
        } else {
            handle.pending = false;
            handle.offset = 0;
        }
    }
    if (cx) {
        Notify(cx);
    }
    return true;
}

bool MessageScrollerState::Append(Ctx* cx, int count) {
    int itemCount = len(heights);
    return Splice(cx, itemCount, itemCount, count);
}

bool MessageScrollerState::Prepend(Ctx* cx, int count) {
    return Splice(cx, 0, 0, count);
}

void MessageScrollerState::Remeasure(Ctx* cx) {
    for (int i = 0; i < len(heights); i++) {
        heights[i] = kMessageScrollerEstimatedRowHeight;
        needsMeasure[i] = 1;
    }
    if (cx) {
        Notify(cx);
    }
}

bool MessageScrollerState::RemeasureItems(Ctx* cx, int start, int end) {
    if (!ValidRange(start, end)) {
        return false;
    }
    for (int i = start; i < end; i++) {
        heights[i] = kMessageScrollerEstimatedRowHeight;
        needsMeasure[i] = 1;
    }
    if (cx) {
        Notify(cx);
    }
    return true;
}

bool MessageScrollerState::ScrollToItem(Ctx* cx, int index) {
    return ScrollToOffset(cx, {index, 0});
}

bool MessageScrollerState::ScrollToOffset(Ctx* cx, ListOffset offset) {
    if (offset.itemIx < 0 || offset.itemIx >= len(heights)) {
        return false;
    }
    float inItem = isfinite(offset.offsetInItem) && offset.offsetInItem > 0
                       ? offset.offsetInItem
                       : 0.f;
    followTail = false;
    VirtualListScrollToItemDeferred(&handle, offset.itemIx,
                                    ScrollStrategy::Start);
    handle.pendingInItem = inItem;
    float origin =
        VirtualListItemOrigin(heights.els, len(heights), offset.itemIx) +
        fminf(inItem, heights[offset.itemIx]);
    float most = handle.contentSize - handle.viewport;
    if (handle.contentSize > 0 && handle.viewport > 0 && origin > most) {
        origin = most > 0.f ? most : 0.f;
    }
    if (origin < 0) {
        origin = 0;
    }
    handle.offset = origin;
    if (cx) {
        Notify(cx);
    }
    return true;
}

void MessageScrollerState::ScrollToEnd(Ctx* cx) {
    followTail = true;
    VirtualListScrollToBottomDeferred(&handle);
    if (cx) {
        Notify(cx);
    }
}

void MessageScrollerState::OnScroll(MessageScrollerState* self, Ctx* cx,
                                    const ScrollEvent* ev) {
    if (!self || !ev) {
        return;
    }
    // A wheel or scrollbar move replaces a scroll that layout has not
    // applied yet, the way ListState::scroll_by replaces logical_scroll_top.
    self->handle.pending = false;
    self->handle.offset = ev->offsetY;
    // Scrolling away from the live edge releases tail following; arriving
    // back at it resumes, which is what FollowMode::Tail does.
    float maxOffset = self->handle.contentSize - self->handle.viewport;
    self->followTail = maxOffset <= 0 || ev->offsetY >= maxOffset - 0.5f;
    // The list redraws its holder on every scroll. Observers are told only
    // when scrolled-up or tail-following changes, so a scroll frame does not
    // rebuild every row.
    bool up = self->IsScrolledUp();
    bool tail = self->IsFollowingTail();
    bool changed = !self->reportedScroll || up != self->reportedScrolledUp ||
                   tail != self->reportedFollowingTail;
    self->reportedScroll = true;
    self->reportedScrolledUp = up;
    self->reportedFollowingTail = tail;
    if (changed) {
        Notify(cx);
    }
}

void MessageScrollerState::OnJumpToLatest(MessageScrollerState* self, Ctx* cx,
                                          const ClickEvent*) {
    if (self) {
        self->ScrollToEnd(cx);
    }
}

MessageScroller* MessageScroller::New(Ctx* cx, Str id,
                                      Entity<MessageScrollerState> state,
                                      MessageScrollerRowFn renderer,
                                      void* user) {
    Arena* a = cx->a;
    MessageScroller* s = ArenaNew<MessageScroller>(a);
    s->a = a;
    s->cx = cx;
    s->id = id;
    s->state = state;
    s->renderer = renderer;
    s->user = user;
    return s;
}

MessageScroller* MessageScroller::H(float px) {
    h = px;
    return this;
}
MessageScroller* MessageScroller::Scrollbar(bool value) {
    scrollbar = value;
    return this;
}
MessageScroller* MessageScroller::JumpButton(bool value) {
    jumpButton = value;
    return this;
}
MessageScroller* MessageScroller::WithJumpButtonLabel(Str label) {
    jumpButtonLabel = label;
    return this;
}
MessageScroller* MessageScroller::WithContentStyle(const Style& s,
                                                   uint32_t fields) {
    StyleApplyFields(&contentStyle, s, fields);
    contentStyleSet |= fields;
    return this;
}
MessageScroller* MessageScroller::WithListStyle(const Style& s,
                                                uint32_t fields) {
    StyleApplyFields(&listStyle, s, fields);
    listStyleSet |= fields;
    return this;
}
MessageScroller* MessageScroller::WithRowStyle(const Style& s,
                                               uint32_t fields) {
    StyleApplyFields(&rowStyle, s, fields);
    rowStyleSet |= fields;
    return this;
}
MessageScroller* MessageScroller::WithJumpButtonStyle(const Style& s,
                                                      uint32_t fields) {
    StyleApplyFields(&jumpButtonStyle, s, fields);
    jumpButtonStyleSet |= fields;
    return this;
}
MessageScroller* MessageScroller::WithJumpButtonRenderer(
    MessageScrollerButtonFn fn) {
    jumpButtonRenderer = fn;
    return this;
}
MessageScroller* MessageScroller::WithJumpButtonTransition(float ms) {
    jumpButtonTransitionMs = ms;
    return this;
}
MessageScroller* MessageScroller::WithBottomFade(Rgba color) {
    bottomFade = color;
    hasBottomFade = true;
    return this;
}
MessageScroller* MessageScroller::Refine(const Style& s, uint32_t fields) {
    StyleApplyFields(&style, s, fields);
    styleSet |= fields;
    return this;
}

// What one row wrapper needs, carried through the virtual list's user
// pointer the way every other row builder here carries its environment.
struct MessageScrollerRowCtx {
    MessageScroller* scroller = nullptr;
    int count = 0;
    float insetL = 0;
    float insetR = 0;
    float listTop = 0;
    float listBottom = 0;
    // StyleFieldPad was set, so the vertical insets replace pt_2 / pb_2
    // even when a side is zero. Horizontal insets override px_3 the same way.
    bool hasListPad = false;
};

static El* MessageScrollerRow(void* user, Ctx* cx, int index) {
    MessageScrollerRowCtx* rc = (MessageScrollerRowCtx*)user;
    Arena* a = cx->a;
    // The inner wrapper is the row. List padding stays on the outer box so
    // with_row_style cannot replace it, and so it is part of the measured
    // item rather than padding on the list, which the scrollbar range omits.
    El* inner = Div(a)->W(kFill)->MinW(0)->PadX(Rems(cx, 0.75f));
    if (rc->hasListPad) {
        // Rust's .pl(left) overrides .px_3 rather than adding to it.
        inner->PadL(rc->insetL);
        inner->PadR(rc->insetR);
    }
    // Spacing between rows only, like a CSS gap.
    if (index + 1 < rc->count) {
        inner->PadB(Rems(cx, 2.f));
    }
    if (rc->scroller->rowStyleSet) {
        inner->Refine(rc->scroller->rowStyle, rc->scroller->rowStyleSet);
    }
    if (rc->scroller->renderer) {
        inner->Child(rc->scroller->renderer(rc->scroller->user, cx, index));
    }
    El* row = Div(a)->W(kFill)->Child(inner);
    bool first = index == 0;
    bool last = index + 1 == rc->count;
    if (first) {
        float top = rc->hasListPad ? rc->listTop : Rems(cx, 0.5f);
        row->PadT(top);
    }
    if (last) {
        float bottom = rc->hasListPad ? rc->listBottom : Rems(cx, 0.5f);
        row->PadB(bottom);
    }
    return row;
}

struct BottomFadeSettle {
    EntityId state;
};

// After the list has laid out: the fade is fully on only if the transcript
// is scrolled up, and the state is settled so the next render transitions
// from that value.
static void SettleBottomFade(PaintCtx* ctx, El* fade, void* user) {
    auto* note = (BottomFadeSettle*)user;
    if (!ctx || !ctx->window || !fade || !note) {
        return;
    }
    auto* st = (MessageScrollerState*)EntityGet(ctx->app, note->state);
    if (!st) {
        return;
    }
    bool up = st->IsScrolledUp();
    st->unsettled = false;
    st->bottomFadeOpacity = up ? 1.f : 0.f;
    fade->Opacity(st->bottomFadeOpacity);
}

El* MessageScroller::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    MessageScrollerState* st = state.Get(cx->app);
    if (!st) {
        return Div(a);
    }

    int count = len(st->heights);
    // GPUI's `list` lays rows out at the full list width and offsets them
    // only by vertical padding, so the horizontal component of the list
    // style is carried by every row wrapper instead.
    //
    // The vertical padding rides on the rows as well. A list measures its
    // scroll extent from its items alone, so a list that carries padding of
    // its own reports a scroll range that stops short of its end.
    float insetL = 0, insetR = 0, listTop = 0, listBottom = 0;
    bool hasListPad = (listStyleSet & StyleFieldPad) != 0;
    if (hasListPad) {
        insetL = listStyle.pad.left;
        insetR = listStyle.pad.right;
        listTop = listStyle.pad.top;
        listBottom = listStyle.pad.bottom;
    }

    // Following the tail is a standing request to sit at the newest row, so
    // it is re-armed every frame the content may have grown under it.
    if (st->followTail) {
        VirtualListScrollToBottomDeferred(&st->handle);
    }

    MessageScrollerRowCtx* rc = ArenaNew<MessageScrollerRowCtx>(a);
    rc->scroller = this;
    rc->count = count;
    rc->insetL = insetL;
    rc->insetR = insetR;
    rc->listTop = listTop;
    rc->listBottom = listBottom;
    rc->hasListPad = hasListPad;

    El* list = VirtualList::New(cx, count)
                   ->Id(id)
                   ->Sizes(st->heights.els)
                   ->MeasureRows(st->needsMeasure.els)
                   ->Handle(&st->handle)
                   ->Axis(ScrollAxis::Vertical)
                   ->Scroll(HashClickId(id),
                            ListenTo(state, &MessageScrollerState::OnScroll))
                   ->Row(&MessageScrollerRow, rc)
                   ->IntoEl();
    // The bounce owns the vertical wheel, including at the ends, so the
    // mask that used to chain there is gone. The scrollbar stays on the list.
    if (!scrollbar) {
        list->HideScrollbarY();
    }
    StrBuilder bounceName;
    bounceName.Append(id);
    bounceName.Append(StrL("-bounce"));
    list =
        ScrollBounce::New(cx, StrDup(a, Str(bounceName.els, len(bounceName))),
                          VirtualListScrollbar(&st->handle), list)
            ->OnScroll(ListenTo(state, &MessageScrollerState::OnScroll))
            ->IntoEl();
    // The list used to be the viewport's only child and filled it. The
    // bounce is that child now, so it has to take the same box.
    list->W(kFill)->H(kFill)->MinH(0)->MinW(0);
    if (listStyleSet) {
        list->Refine(listStyle, listStyleSet & ~(uint32_t)StyleFieldPad);
    }

    bool scrolledUp = st->IsScrolledUp();
    bool showJumpButton = jumpButton && scrolledUp;
    float jumpVisibility = 0;
    if (jumpButton) {
        jumpVisibility = MotionValue(
            cx, MotionName(cx, StrL("jump-button-visibility")),
            showJumpButton ? 1.f : 0.f, MotionNew(jumpButtonTransitionMs));
    }
    // At the live edge nothing is clipped below, so a visible fade would
    // suggest more content than there is. A new transcript has not laid out
    // yet, so the fade waits for the rows and its transition starts on the
    // next render, at its final state, keyed to this transcript.
    bool fadeUnsettled = hasBottomFade && st->unsettled;
    float fadeVisibility = 0;
    if (hasBottomFade && !st->unsettled) {
        TempStr fadeName = fmt("bottom-fade-visibility-%llu",
                               (unsigned long long)st->generation);
        fadeVisibility =
            MotionValue(cx, MotionName(cx, fadeName), scrolledUp ? 1.f : 0.f,
                        MotionNew(kMessageScrollerBottomFadeTransitionMs));
    }

    // Announce appended rows as a log region, like shadcn's `role="log"`
    // transcript content.
    El* viewport = Div(a)
                       ->Role(AccessibilityRole::Log)
                       ->W(kFill)
                       ->H(kFill)
                       ->MinH(0)
                       ->MinW(0)
                       ->Child(list);
    // The fade sits above the rows but below the scrollbar and the jump
    // button, so neither control is washed out by it.
    if (hasBottomFade && (fadeUnsettled || fadeVisibility > 0)) {
        El* fade =
            Div(a)
                ->Id(StrL("message-scroller-bottom-fade"))
                ->Absolute()
                ->Left(0)
                ->Right(0)
                ->Bottom(0)
                ->H(Rems(cx, 3.f))
                ->Opacity(fadeUnsettled ? 0.f : fadeVisibility)
                ->Bg(BackgroundLinear(
                    180.f, ColorStopAt(RgbaOpacity(bottomFade, 0.f), 0.f),
                    ColorStopAt(bottomFade, 1.f)));
        if (fadeUnsettled) {
            auto* note = ArenaNew<BottomFadeSettle>(a);
            note->state = state.id;
            if (!fade->lifecycle) {
                fade->lifecycle = ArenaNew<ElLifecycle>(a);
            }
            fade->lifecycle->afterLayout = &SettleBottomFade;
            fade->lifecycle->user = note;
        } else {
            st->bottomFadeOpacity = fadeVisibility;
        }
        viewport->Child(fade);
    } else if (hasBottomFade) {
        st->bottomFadeOpacity = 0;
    }
    if (contentStyleSet) {
        viewport->Refine(contentStyle, contentStyleSet);
    }

    // `size_full` unless the caller fixed the height; the viewport and the
    // list fill it, and the list virtualizes against what layout gave it.
    El* root = Div(a)
                   ->PathId(id)
                   ->W(kFill)
                   ->H(h > 0 ? h : kFill)
                   ->MinH(0)
                   ->ClipX()
                   ->ClipY()
                   ->Child(viewport);
    if (jumpButton && jumpVisibility > 0) {
        // No explicit width or height: Button sizes an icon-only button as a
        // square on its own, and a renderer that adds a label or another
        // semantic size must be able to change the layout.
        Button* button = Button::New(cx, StrL("jump-to-latest"))
                             ->Secondary()
                             ->Icon(IconName::ArrowDown)
                             ->Tooltip(jumpButtonLabel)
                             ->Rounded(th.radiusFull)
                             ->OnClick(ListenTo(
                                 state, &MessageScrollerState::OnJumpToLatest));
        if (jumpButtonRenderer) {
            jumpButtonRenderer(button);
        }
        if (!showJumpButton) {
            button->Disabled(true);
        }
        El* el = button->IntoEl()
                     ->Border(1, th.border)
                     ->Bg(th.tokens.background)
                     ->Fg(th.foreground);
        if (jumpButtonStyleSet) {
            el->Refine(jumpButtonStyle, jumpButtonStyleSet);
        }
        root->Child(Div(a)
                        ->Absolute()
                        ->Left(0)
                        ->Right(0)
                        // bottom(rems(0.5 + visibility * 0.5))
                        ->Bottom(Rems(cx, 0.5f + jumpVisibility * 0.5f))
                        ->Flex()
                        ->JustifyCenter()
                        ->Opacity(jumpVisibility)
                        ->Child(el));
    }
    if (styleSet) {
        root->Refine(style, styleSet);
    }
    return root;
}

} // namespace component
} // namespace gpui
