#ifndef GPUI_SRC_UI_MESSAGE_SCROLLER_H_
#define GPUI_SRC_UI_MESSAGE_SCROLLER_H_
/* Themed message scroller — crates/ui/src/message_scroller.rs */

#include "ui/sizing.h"
#include "ui/scroll.h"
#include "base/virtual_list.h"
#include "base/motion.h"

namespace gpui {

namespace component {

struct Button;

// LIST_OVERDRAW / JUMP_BUTTON_TRANSITION / BOTTOM_FADE_TRANSITION.
const float kMessageScrollerOverdraw = 400.f;
const float kMessageScrollerJumpTransitionMs = 200.f;
const float kMessageScrollerBottomFadeTransitionMs = 200.f;
// Provisional extent used only to locate rows before the layout-time
// measurement of the visible range.
const float kMessageScrollerEstimatedRowHeight = 64.f;

// gpui::ListOffset: the row at the top of a list, and how far into that
// row the viewport has scrolled.
struct ListOffset {
    int itemIx = 0;
    float offsetInItem = 0;
};

// The entity-owned scrolling state for a MessageScroller.
//
// The state owns only the virtual-list bookkeeping; message data stays with
// the caller and is read by the row renderer passed to MessageScroller::New.
//
struct MessageScrollerState {
    VirtualListScrollHandle handle;
    // The measured height of each row, or a provisional extent until measured.
    Vec<float> heights;
    Vec<uint8_t> needsMeasure;
    // FollowMode::Tail: the list sticks to the newest row until the reader
    // scrolls away from it.
    bool followTail = true;
    // What the last scroll told observers. A later scroll notifies only when
    // scrolled-up or tail-following changes. message_scroller.rs
    // notify_if_scrolled_changed.
    bool reportedScroll = false;
    bool reportedScrolledUp = false;
    bool reportedFollowingTail = false;
    // A new number for each new state and each Reset, so a new transcript
    // does not carry the last one's fade transition.
    uint64_t generation = 0;
    // The list has not laid out since the state was made or reset, so
    // whether it is scrolled up is not known while it renders.
    bool unsettled = false;
    // The opacity the bottom fade was given on the last frame, after layout
    // when the transcript had not settled yet. 0 when the fade was not drawn.
    float bottomFadeOpacity = 0;

    ~MessageScrollerState();

    // ListState::new(item_count, Top, LIST_OVERDRAW) plus tail following.
    static void Init(MessageScrollerState* self, int itemCount);

    // Estimate rows until they are measured, including row spacing. Reset
    // and splices that grow the transcript out of view use this estimate.
    MessageScrollerState* WithUniformItemHeight(float height);

    // Place a short transcript at the top (default) or at the bottom of its
    // viewport. Longer transcripts follow the tail in either mode.
    MessageScrollerState* WithAlignment(ListAlignment alignment);

    // The current number of rows known by the virtual list.
    int ItemCount() const;
    // Whether the reader has scrolled away from the latest content.
    bool IsScrolledUp() const;
    // Whether the list is actively following its tail.
    bool IsFollowingTail() const;
    // The row at the top of the viewport and how far into it the list is
    // scrolled. A wheel, the scrollbar and ScrollToOffset set it at once.
    // ScrollToEnd and tail following settle it when the list next lays out;
    // until then itemIx is ItemCount(). A bottom-aligned list keeps that
    // position while it shows the end, and ScrollToOffset rejects it.
    ListOffset LogicalScrollTop() const;

    // Reset the list to `itemCount` rows.
    void Reset(Ctx* cx, int itemCount);
    // Replace [start, end) with `count` new rows. Answers false when the
    // range is outside the current list, leaving the state unchanged.
    bool Splice(Ctx* cx, int start, int end, int count);
    // Append `count` rows to the end of the list. Batch messages that arrive
    // together so a followed tail accounts for rows that cannot fit.
    bool Append(Ctx* cx, int count);
    // Prepend `count` rows while preserving the current scroll anchor.
    bool Prepend(Ctx* cx, int count);
    // Mark every row for remeasurement.
    void Remeasure(Ctx* cx);
    // Mark [start, end) for remeasurement. False when the range is outside.
    bool RemeasureItems(Ctx* cx, int start, int end);
    // Scroll to the row at `index`, if it exists.
    bool ScrollToItem(Ctx* cx, int index);
    // Restore a top row and its pixel offset, as returned by LogicalScrollTop.
    bool ScrollToOffset(Ctx* cx, ListOffset offset);
    // Resume tail following and scroll to the latest row.
    void ScrollToEnd(Ctx* cx);

    // The two listeners the scroller binds to this entity: where the wheel
    // and the scrollbar leave the offset, and the jump button's press.
    static void OnScroll(MessageScrollerState* self, Ctx* cx,
                         const ScrollEvent* ev);
    static void OnJumpToLatest(MessageScrollerState* self, Ctx* cx,
                               const ClickEvent* ev);

    bool ValidRange(int start, int end) const;

    // The configured height for new rows, or zero to use the default estimate.
    float uniformItemHeight = 0;
};

// The row builder. Rust's is a boxed closure; the C++ seam is a function and
// the environment it reads, which is what every other row builder here takes.
using MessageScrollerRowFn = El* (*)(void* user, Ctx* cx, int index);
// with_jump_button_renderer: the fully configured Button, for a caller that
// wants to change its variant, size, icon or tooltip without replacing the
// scroll action.
using MessageScrollerButtonFn = void (*)(Button* button);

// A virtualized message list with an optional scrollbar and jump-to-latest UI.
struct MessageScroller {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Str id = {};
    Entity<MessageScrollerState> state = {};
    MessageScrollerRowFn renderer = nullptr;
    void* user = nullptr;
    // A fixed height for the scroller's box. 0, the default, fills the box
    // it is given, as GPUI's `list` does: the rows are bound at prepaint
    // from the bounds the viewport was laid out at, so the scroller needs no
    // number before layout either way.
    float h = 0;
    Style style = {};
    uint32_t styleSet = 0;
    Style contentStyle = {};
    uint32_t contentStyleSet = 0;
    Style listStyle = {};
    uint32_t listStyleSet = 0;
    Style rowStyle = {};
    uint32_t rowStyleSet = 0;
    Style jumpButtonStyle = {};
    uint32_t jumpButtonStyleSet = 0;
    MessageScrollerButtonFn jumpButtonRenderer = nullptr;
    float jumpButtonTransitionMs = kMessageScrollerJumpTransitionMs;
    Rgba bottomFade = {};
    bool hasBottomFade = false;
    bool scrollbar = true;
    bool jumpButton = true;
    Str jumpButtonLabel = StrL("Jump to latest");

    static MessageScroller* New(Ctx* cx, Str id,
                                Entity<MessageScrollerState> state,
                                MessageScrollerRowFn renderer, void* user);
    // A fixed height for the scroller, in DIPs; without one it fills.
    MessageScroller* H(float px);
    MessageScroller* Scrollbar(bool value);
    MessageScroller* JumpButton(bool value);
    MessageScroller* WithJumpButtonLabel(Str label);
    MessageScroller* WithContentStyle(const Style& s, uint32_t fields);
    MessageScroller* WithListStyle(const Style& s, uint32_t fields);
    MessageScroller* WithRowStyle(const Style& s, uint32_t fields);
    MessageScroller* WithJumpButtonStyle(const Style& s, uint32_t fields);
    MessageScroller* WithJumpButtonRenderer(MessageScrollerButtonFn fn);
    // How long the built-in jump button takes to enter or leave. A zero
    // duration disables its transition; reduced motion always adopts the
    // final state at once.
    MessageScroller* WithJumpButtonTransition(float ms);
    // Fade the transcript's bottom edge into `color`. The fade shows only
    // while the reader is away from the live edge — at the bottom nothing is
    // clipped — and sits under the jump button.
    MessageScroller* WithBottomFade(Rgba color);
    MessageScroller* Refine(const Style& s, uint32_t fields);
    El* IntoEl();
};

} // namespace component
} // namespace gpui
#endif // GPUI_SRC_UI_MESSAGE_SCROLLER_H_
