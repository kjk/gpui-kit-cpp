/* Ported from crates/base/src/scrollbar.rs.
 *
 * Rust's own cases there drive a window and a drag; the arithmetic underneath
 * is the thumb's length and the two ways a pointer sets the offset - a Shift
 * track press, which centres the thumb where it landed, and a drag, which
 * keeps the grab point. Offsets here run positive-down, the way El::ScrollY
 * takes them; Rust's run negative because it offsets the content rather than
 * the view.
 *
 * The second half is the visibility animation that arrived with gpui-kit
 * 2a1335d5: the animation lives beside the element tree here rather than in a
 * keyed state, so a test drives it by scroll id and steps the clock itself. */

#include "Test.h"

static void TheThumbShrinksWithWhatIsVisible() {
    // Half the content visible: half the track.
    utassertnear(ScrollbarThumbSize(400, 200, 400), 200.f);
    utassertnear(ScrollbarThumbSize(400, 100, 400), 100.f);
    // A very long document stops at the floor rather than vanishing.
    utassertnear(ScrollbarThumbSize(400, 100, 100000), 48.f);
    // And never exceeds the track it runs in.
    utassertnear(ScrollbarThumbSize(30, 100, 200), 30.f);
    utassertnear(ScrollbarThumbSize(400, 100, 100000, 72), 72.f);
}

static void TheThumbSitsWhereTheOffsetSaysAndStopsAtTheEnds() {
    // Track 400, thumb 100, so 300 of travel over 600 of scroll.
    utassertnear(ScrollbarThumbPos(400, 100, 0, 200, 800), 0.f);
    utassertnear(ScrollbarThumbPos(400, 100, 600, 200, 800), 300.f);
    utassertnear(ScrollbarThumbPos(400, 100, 300, 200, 800), 150.f);
    // Past the end it stays put rather than running off the track.
    utassertnear(ScrollbarThumbPos(400, 100, 5000, 200, 800), 300.f);
    // Nothing to scroll, nothing to move.
    utassertnear(ScrollbarThumbPos(400, 400, 0, 800, 800), 0.f);
    // A horizontal bar leaves the vertical track clear at its far end.
    utassertnear(ScrollbarThumbPos(400, 100, 600, 200, 800, 16), 284.f);
}

static void AShiftTrackPressCentresTheThumbOnIt() {
    // Press halfway down a 400 track whose origin is 0: the thumb's centre
    // goes there, so its top lands at 150 of the 300 available -> half.
    utassertnear(ScrollbarOffsetForTrackPress(200, 0, 400, 100, 200, 800),
                 300.f);
    // At the very top the clamp holds it at zero.
    utassertnear(ScrollbarOffsetForTrackPress(0, 0, 400, 100, 200, 800), 0.f);
    // At the bottom, the full distance.
    utassertnear(ScrollbarOffsetForTrackPress(400, 0, 400, 100, 200, 800),
                 600.f);
    // The track's origin is subtracted, so an inset bar answers the same.
    utassertnear(ScrollbarOffsetForTrackPress(250, 50, 400, 100, 200, 800),
                 300.f);
}

static void ADragKeepsTheGrabPoint() {
    // Grabbed 100 into a 100-tall thumb... which is its bottom edge: dragging
    // to 250 puts the thumb's top at 150, half of the travel.
    utassertnear(ScrollbarOffsetForDrag(250, 100, 0, 400, 100, 200, 800),
                 300.f);
    // Grabbed at the top edge instead, the same thumb position needs the
    // pointer 100 higher.
    utassertnear(ScrollbarOffsetForDrag(150, 0, 0, 400, 100, 200, 800), 300.f);
    // Dragging past either end clamps rather than overshooting.
    utassertnear(ScrollbarOffsetForDrag(-500, 0, 0, 400, 100, 200, 800), 0.f);
    utassertnear(ScrollbarOffsetForDrag(5000, 0, 0, 400, 100, 200, 800), 600.f);
}

static void NothingToScrollMeansNoOffset() {
    utassertnear(ScrollbarOffsetForDrag(200, 0, 0, 400, 400, 800, 800), 0.f);
    utassertnear(ScrollbarOffsetForTrackPress(200, 0, 400, 400, 800, 800), 0.f);
}

static void SharedGeometryKeepsThePaintedGrabPoint() {
    ScrollbarThumbGeometry normal =
        ScrollbarGeometry(30, 240, 240, 500, 16, 6, 64);
    ScrollbarThumbGeometry active =
        ScrollbarGeometry(30, 240, 240, 500, 16, 3, 72);
    float offset = 100;
    float pointer = normal.Start(offset) + normal.length * .5f;
    float grab = pointer - normal.Start(offset);
    offset = active.DragOffset(pointer, grab, offset);
    utassertnear(active.Start(offset) + grab, pointer);

    float deltas[] = {24.f, -8.f, 32.f, -10.f, 8.f, 0.f};
    for (float delta : deltas) {
        float moved = pointer + delta;
        offset = active.DragOffset(moved, grab, offset);
        utassertnear(active.Start(offset) + grab, moved);
    }

    // A minimum thumb which fills the track has nowhere to travel and must
    // leave the existing offset alone.
    ScrollbarThumbGeometry full = ScrollbarGeometry(20, 40, 40, 500, 0, 4, 64);
    utassertnear(full.DragOffset(50, 8, 100), 100.f);
}

static void PreciseGesturesKeepTheirAxisUntilAStrongTurn() {
    OngoingScroll scroll;
    Point first = {-40, -10};
    scroll.Filter(&first, TouchPhase::Started);
    utassertnear(first.x, -40);
    utassertnear(first.y, 0);

    // A little mid-gesture wobble remains horizontal.
    Point wobble = {-10, -15};
    scroll.Filter(&wobble, TouchPhase::Moved);
    utassertnear(wobble.x, -10);
    utassertnear(wobble.y, 0);

    // Twice as much motion on the other axis releases the lock.
    Point turn = {-10, -25};
    scroll.Filter(&turn, TouchPhase::Moved);
    utassertnear(turn.x, 0);
    utassertnear(turn.y, -25);
    scroll.Filter(&turn, TouchPhase::Ended);
    utassert(!scroll.active);
}

static void ScrollableElementPreservesTheSourceElementAndMask() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.app = &app;
    cx.a = a;

    El* source = Div(a)->W(123)->Child(Div(a));
    El* result = component::ScrollableElement::OverflowYScrollbar(&cx, source)
                     ->Id(StrL("source-scroll"))
                     ->ScrollY(17)
                     ->OnScroll({})
                     ->IntoEl();
    utassert(result == source);
    utassert(result->style.overflowY == Overflow::Scroll);
    utassert(result->style.overflowX == Overflow::Hidden);
    utassertnear(result->scrollY, 17);
    utassertnear(result->style.width, 123);
    utassert(result->first != nullptr);

    El* direct = component::ScrollableElement::HorizontalScrollbar(
        &cx, Div(a), StrL("direct-horizontal"), 9, {});
    utassert(direct->style.overflowX == Overflow::Scroll);
    utassert(direct->style.overflowY == Overflow::Hidden);
    utassertnear(direct->scrollX, 9);

    // horizontal_scrollable_scrolls_with_a_vertical_mouse_wheel: the themed
    // horizontal Scrollable wears the vertical-wheel mask.
    El* wheeled = component::Scrollable::New(&cx, Div(a)->W(300)->H(40),
                                             ScrollAxis::Horizontal)
                      ->IntoEl();
    utassert((wheeled->scrollMaskAxes & 4) != 0);
    utassert((wheeled->scrollMaskAxes & 1) == 0);

    El* masked = component::ScrollableMask::New(&cx, Axis::Horizontal, result)
                     ->Id(StrL("horizontal-mask"))
                     ->IntoEl();
    utassert(masked == result);
    utassert((masked->scrollMaskAxes & 1) != 0);
    utassert(masked->scrollFromPath);

    AppGlobalClear(&app);
    ArenaDelete(a);
}

namespace {
struct ScrollRecorder {
    float innerX = 0;
    float innerY = 0;
    float outerY = 0;
    int innerCalls = 0;
    int outerCalls = 0;

    static void Inner(ScrollRecorder* self, Ctx*, const ScrollEvent* ev) {
        self->innerX = ev->offsetX;
        self->innerY = ev->offsetY;
        self->innerCalls++;
    }
    static void Outer(ScrollRecorder* self, Ctx*, const ScrollEvent* ev) {
        self->outerY = ev->offsetY;
        self->outerCalls++;
    }
};
} // namespace

static ScrollRect TestScrollRect(int id, Bounds bounds, float contentW,
                                 float contentH, uint8_t masks, int maskHit,
                                 Listener listener) {
    ScrollRect s = {};
    s.id = id;
    s.bounds = bounds;
    s.contentW = contentW;
    s.contentH = contentH;
    s.maskAxes = masks;
    s.maskHit = maskHit;
    s.onScroll = listener;
    return s;
}

static void DispatchWheel(Window* win, float dx, float dy, bool precise = false,
                          TouchPhase phase = TouchPhase::Moved) {
    PlatformInput input = InputScrollWheel(10, 10, dx, dy, precise, {}, phase);
    WindowDispatchInput(win, &input);
}

// scrollable_mask.rs corner_notch_paths_stay_inside_their_corner_squares.
// The notch is the radius square at the frame corner, and the arc is the
// short quarter that cuts the disc out of it.
static void corner_notch_paths_stay_inside_their_corner_squares() {
    float width = 200.f;
    float height = 100.f;
    float radius = 8.f;
    struct Case {
        float x;
        float y;
        float xDir;
        float yDir;
    };
    Case cases[] = {
        {0, 0, 1.f, 1.f},
        {width, 0, -1.f, 1.f},
        {width, height, -1.f, -1.f},
        {0, height, 1.f, -1.f},
    };
    for (const Case& c : cases) {
        CornerNotch n = CornerNotchGeometry(c.x, c.y, c.xDir, c.yDir, radius);
        utassertnear(n.w, radius);
        utassertnear(n.h, radius);
        float originX = c.xDir > 0 ? c.x : c.x - radius;
        float originY = c.yDir > 0 ? c.y : c.y - radius;
        utassertnear(n.x, originX);
        utassertnear(n.y, originY);
        utassertnear(n.cx, c.x + radius * c.xDir);
        utassertnear(n.cy, c.y + radius * c.yDir);
        float sweep = n.a1 - n.a0;
        if (sweep < 0) {
            sweep = -sweep;
        }
        utassertnear(sweep, 3.14159265f * 0.5f);
        utassert(n.clockwise == (c.xDir * c.yDir < 0));
    }
}

static void ScrollableMasksChainAndTrapLikeTheSource() {
    App app = {};
    Window* win = new Window();
    win->app = &app;
    Entity<ScrollRecorder> entity = EntityNewState<ScrollRecorder>(&app);
    ScrollRecorder* state = entity.Get(&app);

    // The inner hit is below the outer hit in the same chain, just as nested
    // transparent ScrollableMask elements are in GPUI.
    HitRect outerHit = {};
    outerHit.bounds = {0, 0, 100, 100};
    VecAppend(win->paint.hits, outerHit);
    HitRect innerHit = {};
    innerHit.bounds = {0, 0, 100, 60};
    innerHit.parent = 0;
    VecAppend(win->paint.hits, innerHit);

    ScrollRect outer = TestScrollRect(1, {0, 0, 100, 100}, 100, 500, 2, 0,
                                      ListenTo(entity, &ScrollRecorder::Outer));
    ScrollRect inner = TestScrollRect(2, {0, 0, 100, 60}, 100, 300, 2, 1,
                                      ListenTo(entity, &ScrollRecorder::Inner));
    VecAppend(win->paint.scrolls, outer);
    VecAppend(win->paint.scrolls, inner);

    DispatchWheel(win, 0, -40);
    utassertnear(state->innerY, 40);
    utassertnear(state->outerY, 0);

    // At the inner bottom the vertical mask hands off. Updating the retained
    // ScrollRect on emit makes two events accumulate even before a repaint.
    win->paint.scrolls[0].scrollY = 0;
    win->paint.scrolls[1].scrollY = 240;
    state->outerY = 0;
    state->outerCalls = 0;
    DispatchWheel(win, 0, -40);
    DispatchWheel(win, 0, -40);
    utassertnear(state->outerY, 80);
    utassert(state->outerCalls == 2);

    // A horizontal-dominant gesture is trapped by the horizontal mask,
    // including at its edge; vertical-dominant input reaches the parent.
    win->paint.scrolls[0].scrollY = 0;
    win->paint
        .scrolls[1] = TestScrollRect(3, {0, 0, 100, 60}, 300, 60, 1, 1,
                                     ListenTo(entity, &ScrollRecorder::Inner));
    state->innerX = 0;
    state->outerY = 0;
    state->outerCalls = 0;
    DispatchWheel(win, -40, -10);
    utassertnear(state->innerX, 40);
    utassertnear(state->outerY, 0);
    win->paint.scrolls[1].scrollX = 200;
    DispatchWheel(win, -40, -10);
    utassertnear(state->outerY, 0);
    DispatchWheel(win, -10, -40);
    utassertnear(state->outerY, 40);

    // Precise deltas retain the horizontal axis across a wobble.
    win->paint.scrolls[0].scrollY = 0;
    win->paint.scrolls[1].id = 4;
    win->paint.scrolls[1].scrollX = 0;
    state->innerX = 0;
    DispatchWheel(win, -40, -10, true, TouchPhase::Started);
    DispatchWheel(win, -10, -15, true, TouchPhase::Moved);
#if GPUI_OS_WASM
    // gpui-base's OngoingScrollExt deliberately does not lock on wasm: GPUI's
    // clock-backed filter is unimplemented there. This event is vertical-
    // dominant on its own, so the horizontal viewport remains at 40.
    utassertnear(state->innerX, 40);
#else
    utassertnear(state->innerX, 50);
#endif
    DispatchWheel(win, -10, -25, true, TouchPhase::Moved);
#if GPUI_OS_WASM
    utassertnear(state->innerX, 40);
#else
    utassertnear(state->innerX, 50);
#endif

    // A later sibling hit is an overlay, so neither masked viewport under it
    // receives the wheel.
    HitRect overlay = {};
    overlay.bounds = {0, 0, 100, 100};
    VecAppend(win->paint.hits, overlay);
    int calls = state->innerCalls + state->outerCalls;
    DispatchWheel(win, -40, 0);
    utassert(state->innerCalls + state->outerCalls == calls);

    VecReset(win->paint.hits);
    VecReset(win->paint.scrolls);
    delete win;
    EntityDropAll(&app);
}

// scrollable_mask.rs
// page_wheel_uses_the_strip_width_before_chaining_to_the_parent.
static void page_wheel_uses_the_strip_width_before_chaining_to_the_parent() {
    App app = {};
    Window* win = new Window();
    win->app = &app;
    Entity<ScrollRecorder> entity = EntityNewState<ScrollRecorder>(&app);
    ScrollRecorder* state = entity.Get(&app);
    VecAppend(win->paint.scrolls,
              TestScrollRect(1, {0, 0, 100, 60}, 100, 260, 0, -1,
                             ListenTo(entity, &ScrollRecorder::Outer)));
    VecAppend(win->paint.scrolls,
              TestScrollRect(2, {0, 0, 100, 40}, 300, 40, 4, -1,
                             ListenTo(entity, &ScrollRecorder::Inner)));
    auto wheel = [&]() {
        PlatformInput input = InputScrollWheelPages(&app, 10, 10, 0, -1, {});
        WindowDispatchInput(win, &input);
    };
    wheel();
    utassertnear(state->innerX, 100);
    utassertnear(state->outerY, 0);
    wheel();
    utassertnear(state->innerX, 200);
    utassertnear(state->outerY, 0);
    wheel();
    utassertnear(state->innerX, 200);
    utassertnear(state->outerY, 60);

    VecReset(win->paint.scrolls);
    delete win;
    EntityDropAll(&app);
}

// scrollable_mask.rs vertical_wheel_scrolls_the_strip_and_then_the_parent
// and vertical_wheel_leaves_trackpads_and_horizontal_wheels_to_the_scroller.
// A 100px strip of 300px content inside a vertical page. Deltas are already
// pixels: the platform turns a line notch into DIPs before dispatch.
static void vertical_wheel_scrolls_the_strip_and_then_the_parent() {
    App app = {};
    Window* win = new Window();
    win->app = &app;
    Entity<ScrollRecorder> entity = EntityNewState<ScrollRecorder>(&app);
    ScrollRecorder* state = entity.Get(&app);
    const float line = 16.f;

    ScrollRect page = TestScrollRect(1, {0, 0, 100, 60}, 100, 260, 0, -1,
                                     ListenTo(entity, &ScrollRecorder::Outer));
    ScrollRect strip = TestScrollRect(2, {0, 0, 100, 40}, 300, 40, 4, -1,
                                      ListenTo(entity, &ScrollRecorder::Inner));
    VecAppend(win->paint.scrolls, page);
    VecAppend(win->paint.scrolls, strip);

    DispatchWheel(win, 0, -line);
    utassertnear(state->innerX, line);
    utassertnear(state->outerY, 0);

    // Past the strip's end, that event still stops on the strip. The next
    // one scrolls the page.
    DispatchWheel(win, 0, -100.f * line);
    utassertnear(state->innerX, 200);
    utassertnear(state->outerY, 0);
    DispatchWheel(win, 0, -line);
    utassertnear(state->innerX, 200);
    utassert(state->outerY > 0);

    uint32_t nanBits = 0x7fc00000u;
    float nan = 0;
    memcpy(&nan, &nanBits, sizeof(nan));
    float held = state->innerX;
    DispatchWheel(win, 0, nan);
    utassertnear(state->innerX, held);

    VecReset(win->paint.scrolls);
    delete win;
    EntityDropAll(&app);
}

static void
vertical_wheel_leaves_trackpads_and_horizontal_wheels_to_the_scroller() {
    App app = {};
    Window* win = new Window();
    win->app = &app;
    Entity<ScrollRecorder> entity = EntityNewState<ScrollRecorder>(&app);
    ScrollRecorder* state = entity.Get(&app);
    const float line = 16.f;

    ScrollRect page = TestScrollRect(1, {0, 0, 100, 60}, 100, 260, 0, -1,
                                     ListenTo(entity, &ScrollRecorder::Outer));
    ScrollRect strip = TestScrollRect(2, {0, 0, 100, 40}, 300, 40, 4, -1,
                                      ListenTo(entity, &ScrollRecorder::Inner));
    VecAppend(win->paint.scrolls, page);
    VecAppend(win->paint.scrolls, strip);

    // A vertical trackpad swipe keeps the strip's axis lock.
    DispatchWheel(win, 0, -20, true);
    utassertnear(state->innerX, 0);
    utassertnear(state->outerY, 20);

    // A horizontal wheel reaches the strip's own listener.
    state->outerY = 0;
    DispatchWheel(win, -line, 0);
    utassertnear(state->innerX, line);
    utassertnear(state->outerY, 0);

    // An overlay hit keeps the wheel off the strip and off the page.
    HitRect stripHit = {};
    stripHit.bounds = {0, 0, 100, 40};
    VecAppend(win->paint.hits, stripHit);
    win->paint.scrolls[1].maskHit = 0;
    HitRect overlay = {};
    overlay.bounds = {0, 0, 100, 40};
    VecAppend(win->paint.hits, overlay);
    float heldX = state->innerX;
    float heldY = state->outerY;
    DispatchWheel(win, 0, -line);
    utassertnear(state->innerX, heldX);
    utassertnear(state->outerY, heldY);

    VecReset(win->paint.hits);
    VecReset(win->paint.scrolls);
    delete win;
    EntityDropAll(&app);
}

static void ATrackPressPagesAndShiftPressJumps() {
    App app = {};
    Window* win = new Window();
    win->app = &app;
    Entity<ScrollRecorder> entity = EntityNewState<ScrollRecorder>(&app);
    ScrollRecorder* state = entity.Get(&app);
    ScrollRect scroll =
        TestScrollRect(51, {0, 0, 100, 100}, 100, 400, 0, -1,
                       ListenTo(entity, &ScrollRecorder::Inner));
    scroll.trackWidth = 20;
    VecAppend(win->paint.scrolls, scroll);

    PlatformInput track =
        InputMouseDown(MouseButton::Left, 85, 90, {}, 1, false);
    WindowDispatchInput(win, &track);
    utassert(state->innerCalls == 1 && state->innerY == 100);
    utassert(win->scrollDragId == 0);

    win->paint.scrolls[0].scrollY = 0;
    Modifiers shift;
    shift.shift = true;
    PlatformInput jump =
        InputMouseDown(MouseButton::Left, 85, 90, shift, 1, false);
    WindowDispatchInput(win, &jump);
    utassert(state->innerCalls == 2 && state->innerY == 300);
    utassert(win->scrollDragId == 0);

    win->paint.scrolls[0].scrollY = 0;
    PlatformInput thumb =
        InputMouseDown(MouseButton::Left, 85, 10, {}, 1, false);
    WindowDispatchInput(win, &thumb);
    utassert(win->scrollDragId == 51);
    utassert(!win->scrollDragHorizontal);

    VecReset(win->paint.scrolls);
    delete win;
    EntityDropAll(&app);
}

static void AThumbPressOnAnInputScrollerDragsEvenWithoutAScrollId() {
    // The code editor's highlighter box binds the InputState. Until it also
    // named a scrollId, a thumb grab stored 0 and the move handler skipped
    // the drag. The field is enough to find the box next move.
    App app = {};
    Window* win = new Window();
    win->app = &app;
    InputState field;
    ScrollRect scroll =
        TestScrollRect(0, {0, 0, 100, 100}, 100, 400, 0, -1, Listener{});
    scroll.trackWidth = 20;
    scroll.input = &field;
    VecAppend(win->paint.scrolls, scroll);

    PlatformInput thumb =
        InputMouseDown(MouseButton::Left, 85, 10, {}, 1, false);
    WindowDispatchInput(win, &thumb);
    utassert(win->scrollDragInput == &field);
    utassert(win->scrollDragId == 0);

    PlatformInput move = InputMouseMove(85, 50, true, MouseButton::Left, {});
    WindowDispatchInput(win, &move);
    utassert(field.scrollY > 0);

    VecReset(win->paint.scrolls);
    delete win;
}

static void ATouchThumbDragMovesDownAndCancelReleasesIt() {
    App app = {};
    Window* win = new Window();
    win->app = &app;
    Entity<ScrollRecorder> entity = EntityNewState<ScrollRecorder>(&app);
    ScrollRecorder* state = entity.Get(&app);
    ScrollRect scroll =
        TestScrollRect(52, {0, 0, 100, 100}, 100, 500, 0, -1,
                       ListenTo(entity, &ScrollRecorder::Inner));
    scroll.trackWidth = 20;
    VecAppend(win->paint.scrolls, scroll);

    Point start = {95, 20};
    PlatformInput began = InputTouchDrag(TouchPhase::Started, start, start);
    WindowDispatchInput(win, &began);
    utassert(win->touchScrollbarDrag && win->scrollDragId == 52);
    PlatformInput moved =
        InputTouchDrag(TouchPhase::Moved, start, Point{95, 55});
    WindowDispatchInput(win, &moved);
    utassert(state->innerCalls == 1 && win->paint.scrolls[0].scrollY > 0);
    PlatformInput cancelled =
        InputTouchDrag(TouchPhase::Cancelled, start, Point{95, 55});
    WindowDispatchInput(win, &cancelled);
    utassert(!win->touchScrollbarDrag && win->scrollDragId == 0);
    utassert(state->innerCalls == 2 && state->innerY > 0);

    VecReset(win->paint.scrolls);
    delete win;
    EntityDropAll(&app);
}

static void ATouchReleaseKeepsItsFinalDisplacement() {
    App app = {};
    Window* win = new Window();
    win->app = &app;
    InputState field;
    ScrollRect scroll =
        TestScrollRect(0, {0, 0, 100, 100}, 100, 500, 0, -1, Listener{});
    scroll.trackWidth = 20;
    scroll.input = &field;
    VecAppend(win->paint.scrolls, scroll);

    Point start = {95, 20};
    PlatformInput began = InputTouchDrag(TouchPhase::Started, start, start);
    WindowDispatchInput(win, &began);
    PlatformInput ended =
        InputTouchDrag(TouchPhase::Ended, start, Point{95, 55});
    WindowDispatchInput(win, &ended);
    utassert(field.scrollY > 0);
    utassert(!win->touchScrollbarDrag);

    VecReset(win->paint.scrolls);
    delete win;
}

static void TheHighlighterScrollerHasAStableScrollId() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.app = &app;
    cx.a = a;
    InputState state;
    state.kind = InputKind::Editor;
    state.softWrap = false;
    El* el = component::Highlighter::New(&cx, StrL("editor"), &state)
                 ->Searchable(false)
                 ->H(400)
                 ->IntoEl();
    utassert(el->style.overflowY == Overflow::Scroll);
    utassert(el->scrollFromPath);
    utassert(el->style.overflowX == Overflow::Scroll);

    AppGlobalClear(&app);
    ArenaDelete(a);
}

static El* FindScrollId(El* root, const char* name) {
    if (!root) return nullptr;
    if (root->id.s && StrEq(root->id, name)) return root;
    for (El* c = root->first; c; c = c->next) {
        if (El* hit = FindScrollId(c, name)) return hit;
    }
    return nullptr;
}

// A second layout of the view, in the window's box. The frame draw does not
// keep its element tree, and the next draw frees the arena this one used.
static El* LayoutScrollView(Window* win) {
    El* root = EntityRender(win->app, win, win->frameArena, win->root);
    const RuntimeStyle& th = RuntimeStyleNow(win->app);
    float w = win->paint.viewW > 0 ? win->paint.viewW : 400.f;
    float h = win->paint.viewH > 0 ? win->paint.viewH : 300.f;
    LayoutEl(&win->paint, root, 0, 0, w, h, 14, th.foreground);
    return root;
}

// scrollable.rs max_height_scrollable_scrolls_to_its_last_row.
// Six rows of 50 in an area that may grow to 100, between two 20px blocks
// in a content-sized column, in a row.
struct MaxHeightScrollableTest {
    float scrollY = 0;

    static void OnScroll(MaxHeightScrollableTest* self, Ctx*,
                         const ScrollEvent* ev) {
        self->scrollY = ev->offsetY;
    }
    static El* Render(MaxHeightScrollableTest* self, Ctx* cx) {
        Arena* a = cx->a;
        El* area = VFlex(a)->W(kFill)->MaxH(100);
        area->Child(Div(a)->Id(StrL("max-size-first-row"))->H(50)->Shrink0());
        for (int i = 0; i < 4; i++) {
            area->Child(Div(a)->H(50)->Shrink0());
        }
        area->Child(Div(a)->Id(StrL("max-size-last-row"))->H(50)->Shrink0());
        El* scroller =
            component::ScrollableElement::OverflowYScrollbar(cx, area)
                ->ScrollY(self->scrollY)
                ->OnScroll(Listen(cx, &MaxHeightScrollableTest::OnScroll))
                ->IntoEl();
        El* column =
            VFlex(a)
                ->W(kFill)
                ->Child(Div(a)->H(20)->Shrink0())
                ->Child(scroller)
                ->Child(Div(a)->Id(StrL("max-size-below"))->H(20)->Shrink0());
        return HFlex(a)->W(100)->Child(column);
    }
};

static void max_height_scrollable_scrolls_to_its_last_row() {
    App* app = TestAppNew();
    component::Init(app);
    Entity<MaxHeightScrollableTest> view =
        EntityNew<MaxHeightScrollableTest>(app);
    Window* win = TestWindowOpen(app, view, 400, 300, 1);
    El* root = LayoutScrollView(win);
    El* first = FindScrollId(root, "max-size-first-row");
    El* below = FindScrollId(root, "max-size-below");
    utassert(first && below);
    float top = first ? first->y : 0;
    // The area stops at its maximum height.
    utassertnear(below && first ? below->y - top : 0, 100.f);
    Point at = {first ? first->x + first->w * 0.5f : 0,
                first ? first->y + first->h * 0.5f : 0};

    TestSimulateScrollWheel(win, at, Point{0, -40});
    root = LayoutScrollView(win);
    first = FindScrollId(root, "max-size-first-row");
    utassertnear(first ? first->y - top : 0, -40.f);

    TestSimulateScrollWheel(win, at, Point{0, -1000});
    root = LayoutScrollView(win);
    El* last = FindScrollId(root, "max-size-last-row");
    // The last row ends at the area's bottom edge.
    utassertnear(last ? last->y + last->h - top : 0, 100.f);
    TestAppFree(app);
}

// scrollbar.rs ScrollingContent: content over a scrolling-mode scrollbar. With
// movesOnWheel a wheel scroll moves it.
static const float kScrolled = 300;

struct ScrollingContentTest {
    float scrollY = 0;
    bool movesOnWheel = false;

    static void OnScroll(ScrollingContentTest* self, Ctx* cx,
                         const ScrollEvent*) {
        if (self->movesOnWheel) {
            self->scrollY = kScrolled;
            Notify(cx);
        }
    }
    static El* Render(ScrollingContentTest* self, Ctx* cx) {
        Arena* a = cx->a;
        return Div(a)
            ->W(100)
            ->H(100)
            ->ScrollId(9101)
            ->ScrollMode(ScrollbarMode::Scrolling)
            ->ScrollY(self->scrollY)
            ->OnScroll(Listen(cx, &ScrollingContentTest::OnScroll))
            ->Child(Div(a)->W(100)->H(500)->Shrink0());
    }
};

struct ScrollingContentFixture {
    App* app = nullptr;
    Window* win = nullptr;
    Entity<ScrollingContentTest> view = {};

    ScrollingContentFixture(float opensAt, bool movesOnWheel) {
        app = TestAppNew();
        component::Init(app);
        view = EntityNew<ScrollingContentTest>(app);
        view.Get(app)->scrollY = opensAt;
        view.Get(app)->movesOnWheel = movesOnWheel;
        win = TestWindowOpen(app, view, 200, 200, 1);
        TestDraw(win);
    }
    ~ScrollingContentFixture() { TestAppFree(app); }
    void Wheel() {
        TestSimulateScrollWheel(win, Point{50, 50}, Point{0, -kScrolled});
        TestDraw(win);
    }
    // The application scrolls the content itself and draws again.
    void ApplicationScrolls() {
        view.Get(app)->scrollY = kScrolled;
        TestDraw(win);
    }
    // Whether the bar is up once its entrance has had time to run.
    bool Revealed() {
        TestAdvanceClock(app, 500);
        TestDraw(win);
        utassert(len(win->paint.scrolls) == 1);
        return len(win->paint.scrolls) == 1 && win->paint.scrolls[0].barVisible;
    }
};

static void ContentThatOpensScrolledKeepsItsScrollbarHidden() {
    ScrollingContentFixture f(kScrolled, false);
    utassert(!f.Revealed());
}

static void AScrollTheApplicationMakesKeepsTheScrollbarHidden() {
    ScrollingContentFixture f(0, false);
    f.ApplicationScrolls();
    utassert(!f.Revealed());
}

static void AWheelScrollRevealsTheScrollbar() {
    ScrollingContentFixture f(0, true);
    f.Wheel();
    utassert(f.Revealed());
}

static void AWheelScrollThatMovesNothingLeavesTheNextScrollToTheApplication() {
    // At its end already, the content takes the wheel without moving.
    ScrollingContentFixture f(0, false);
    f.Wheel();
    f.ApplicationScrolls();
    utassert(!f.Revealed());
}

// scrollbar.rs
// only_a_scrollbar_that_hides_asks_for_a_redraw_after_the_idle_hold, on both
// axes of one area.
struct IdleHoldView {
    Point offset = {};
    ScrollbarMode mode = ScrollbarMode::Always;

    static void OnScroll(IdleHoldView* self, Ctx* cx, const ScrollEvent* ev) {
        self->offset = {ev->offsetX, ev->offsetY};
        Notify(cx);
    }
    static El* Render(IdleHoldView* self, Ctx* cx) {
        return Scrollbar::New(cx, StrL("idle"), self->offset.y, self->offset.x,
                              Listen(cx, &IdleHoldView::OnScroll),
                              ScrollAxis::Both, self->mode)
            ->W(100)
            ->H(100)
            ->Child(Div(cx->a)->W(500)->H(500)->Shrink0());
    }
};

static void OnlyAScrollbarThatHidesAsksForARedrawAfterTheIdleHold() {
    enum class Activity {
        Scroll,
        Hover,
        Drag
    };
    for (ScrollbarMode mode : {ScrollbarMode::Always, ScrollbarMode::Hover,
                               ScrollbarMode::Scrolling}) {
        for (bool vertical : {true, false}) {
            for (Activity activity :
                 {Activity::Scroll, Activity::Hover, Activity::Drag}) {
                // A hidden Scrolling bar ignores hover on purpose.
                if (mode == ScrollbarMode::Scrolling &&
                    activity == Activity::Hover) {
                    continue;
                }
                App* app = TestAppNew();
                component::Init(app);
                auto entity = EntityNew<IdleHoldView>(app);
                auto* view = entity.Get(app);
                view->mode = mode;
                Window* win = TestWindowOpen(app, entity, 200, 200, 1);
                TestDraw(win);
                Point middle = {50, 50};
                Point thumb = vertical ? Point{92, 20} : Point{20, 92};
                if (activity != Activity::Hover) {
                    Point delta = vertical ? Point{0, -40} : Point{-40, 0};
                    TestSimulateScrollWheel(win, middle, delta);
                    TestDraw(win);
                }
                if (activity != Activity::Scroll) {
                    TestSimulateMouseMove(win, thumb);
                    TestDraw(win);
                    if (activity == Activity::Drag) {
                        TestAdvanceClock(app, 200);
                        TestSimulateMouseDown(win, thumb);
                        utassert(win->scrollDragId != 0);
                        TestSimulateMouseUp(win, thumb);
                    }
                    TestSimulateMouseMove(win, middle);
                    TestDraw(win);
                }
                // The entrance and the thumb's width settle first.
                TestAdvanceClock(app, 500);
                bool always = mode == ScrollbarMode::Always;
                utassert(len(win->paint.scrolls) == 1 && win->paint.scrolls[0]
                                                             .barVisible);
                uint64_t before = win->frameSeq;
                TestAdvanceClock(app, 2100);
                utassert((win->frameSeq == before) == always);
                utassert(win->paint.scrolls[0].barVisible == always);
                TestAppFree(app);
            }
        }
    }
}

// scrollbar.rs a_thumb_drag_ends_when_its_axis_stops_overflowing and
// the_other_scrollbar_hides_after_an_axis_loses_its_overflow.
struct HeldThumbView {
    Point offset = {};
    Size content = {500, 500};
    ScrollbarMode mode = ScrollbarMode::Always;

    static void OnScroll(HeldThumbView* self, Ctx* cx, const ScrollEvent* ev) {
        self->offset = {ev->offsetX, ev->offsetY};
        Notify(cx);
    }
    static El* Render(HeldThumbView* self, Ctx* cx) {
        return Scrollbar::New(cx, StrL("held"), self->offset.y, self->offset.x,
                              Listen(cx, &HeldThumbView::OnScroll),
                              ScrollAxis::Both, self->mode)
            ->W(100)
            ->H(100)
            ->Child(
                Div(cx->a)->W(self->content.w)->H(self->content.h)->Shrink0());
    }
};

static void AThumbDragEndsWhenItsAxisStopsOverflowing() {
    for (ScrollbarMode mode : {ScrollbarMode::Always, ScrollbarMode::Hover,
                               ScrollbarMode::Scrolling}) {
        for (bool vertical : {true, false}) {
            App* app = TestAppNew();
            component::Init(app);
            auto entity = EntityNew<HeldThumbView>(app);
            auto* view = entity.Get(app);
            view->mode = mode;
            Window* win = TestWindowOpen(app, entity, 200, 200, 1);
            auto at = [&](float along) {
                return vertical ? Point{92, along} : Point{along, 92};
            };
            // Scroll and hover so the thumb is visible in every mode.
            TestSimulateScrollWheel(win, {50, 50},
                                    vertical ? Point{0, -40} : Point{-40, 0});
            TestSimulateMouseMove(win, at(20));
            TestAdvanceClock(app, 200);
            TestSimulateMouseDown(win, at(20));
            utassert(win->scrollDragId != 0);

            view->content = vertical ? Size{500, 100} : Size{100, 500};
            TestDraw(win);
            utassert(win->scrollDragId == 0);

            // The thumb that comes back is not held.
            view->content = {500, 500};
            TestDraw(win);
            Point offset = view->offset;
            TestSimulateMouseMove(win, at(40), true);
            utassert(view->offset.x == offset.x && view->offset.y == offset.y);
            TestSimulateMouseUp(win, at(40));
            utassert(view->offset.x == offset.x && view->offset.y == offset.y);

            if (mode == ScrollbarMode::Scrolling) {
                view->content = vertical ? Size{500, 100} : Size{100, 500};
                TestSimulateMouseMove(win, {50, 50});
                TestDraw(win);
                TestAdvanceClock(app, 3000);
                utassert(!win->paint.scrolls[0].barVisible);
            }
            TestAppFree(app);
        }
    }
}

// scrollbar.rs a_thumb_drag_whose_release_was_missed_ends_at_the_next_move.
static void AThumbDragWhoseReleaseWasMissedEndsAtTheNextMove() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<HeldThumbView>(app);
    auto* view = entity.Get(app);
    Window* win = TestWindowOpen(app, entity, 200, 200, 1);
    TestSimulateMouseDown(win, {92, 20});
    TestSimulateMouseMove(win, {92, 35}, true);
    TestAdvanceClock(app, 100);
    float dragged = view->offset.y;
    utassert(dragged > 0);
    // Another window took the release, so this one hears a plain move.
    TestSimulateMouseMove(win, {92, 38}, false);
    utassert(win->scrollDragId == 0);
    TestSimulateMouseMove(win, {92, 45}, true);
    TestSimulateMouseUp(win, {92, 45});
    utassert(view->offset.y == dragged);
    TestAppFree(app);
}

// scrollable.rs max_width_scrollable_scrolls_what_overflows_it.
struct MaxWidthScrollableTest {
    float scrollX = 0;

    static void OnScroll(MaxWidthScrollableTest* self, Ctx*,
                         const ScrollEvent* ev) {
        self->scrollX = ev->offsetX;
    }
    static El* Render(MaxWidthScrollableTest* self, Ctx* cx) {
        Arena* a = cx->a;
        El* strip = HFlex(a)->MaxW(100)->H(20);
        strip->Child(
            Div(a)->Id(StrL("max-size-first-item"))->W(50)->H(20)->Shrink0());
        for (int i = 0; i < 5; i++) {
            strip->Child(Div(a)->W(50)->H(20)->Shrink0());
        }
        El* scroller =
            component::ScrollableElement::OverflowXScrollbar(cx, strip)
                ->ScrollX(self->scrollX)
                ->OnScroll(Listen(cx, &MaxWidthScrollableTest::OnScroll))
                ->IntoEl();
        return HFlex(a)->H(20)->Child(scroller);
    }
};

static void max_width_scrollable_scrolls_what_overflows_it() {
    App* app = TestAppNew();
    component::Init(app);
    Entity<MaxWidthScrollableTest> view =
        EntityNew<MaxWidthScrollableTest>(app);
    Window* win = TestWindowOpen(app, view, 400, 200, 1);
    El* root = LayoutScrollView(win);
    El* first = FindScrollId(root, "max-size-first-item");
    utassert(first);
    float left = first ? first->x : 0;
    Point at = {first ? first->x + first->w * 0.5f : 0,
                first ? first->y + first->h * 0.5f : 0};
    TestSimulateScrollWheel(win, at, Point{-40, 0});
    root = LayoutScrollView(win);
    first = FindScrollId(root, "max-size-first-item");
    utassertnear(first ? first->x - left : 0, -40.f);
    TestAppFree(app);
}

// scrollable.rs overflow_scrollbar_scrolls_both_axes.
struct OverflowScrollbarBothAxesTest {
    Point offset = {};

    static void OnScroll(OverflowScrollbarBothAxesTest* self, Ctx*,
                         const ScrollEvent* ev) {
        self->offset = {ev->offsetX, ev->offsetY};
    }

    static El* Render(OverflowScrollbarBothAxesTest* self, Ctx* cx) {
        Arena* a = cx->a;
        El* area = Div(a)->SizeFull()->Child(
            Div(a)->Id(StrL("both-axes-content"))->W(300)->H(300));
        return Div(a)->W(100)->H(80)->Child(
            component::ScrollableElement::OverflowScrollbar(cx, area)
                ->ScrollX(self->offset.x)
                ->ScrollY(self->offset.y)
                ->OnScroll(Listen(cx, &OverflowScrollbarBothAxesTest::OnScroll))
                ->IntoEl());
    }
};

static void overflow_scrollbar_scrolls_both_axes() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<OverflowScrollbarBothAxesTest>(app);
    Window* win = TestWindowOpen(app, entity, 400, 200, 1);
    auto expectOrigin = [&](Point origin) {
        El* content = FindScrollId(LayoutScrollView(win), "both-axes-content");
        utassert(content);
        if (content) {
            utassertnear(content->x, origin.x);
            utassertnear(content->y, origin.y);
        }
    };

    expectOrigin({0, 0});
    TestSimulateScrollWheel(win, Point{10, 10}, Point{0, -50});
    expectOrigin({0, -50});
    TestSimulateScrollWheel(win, Point{10, 10}, Point{-40, 0});
    expectOrigin({-40, -50});
    TestSimulateScrollWheel(win, Point{10, 10}, Point{0, -20});
    expectOrigin({-40, -70});
    TestAppFree(app);
}

// shell scroll.rs scrollable_flex_item_shrinks_below_its_content. The layout
// half is AScrollableFlexItemShrinksBelowItsContent; this one also scrolls
// the last row to the footer.
struct FlexItemScrollView {
    float scrollY = 0;

    static void OnScroll(FlexItemScrollView* self, Ctx*,
                         const ScrollEvent* ev) {
        self->scrollY = ev->offsetY;
    }
    static El* Render(FlexItemScrollView* self, Ctx* cx) {
        Arena* a = cx->a;
        El* area = VFlex(a)->Flex1()->W(kFill);
        for (int i = 0; i < 5; i++) {
            area->Child(Div(a)->W(kFill)->H(50)->Shrink0());
        }
        area->Child(
            Div(a)->Id(StrL("flex-scroll-last"))->W(kFill)->H(50)->Shrink0());
        El* scroller =
            component::ScrollableElement::OverflowYScrollbar(cx, area)
                ->ScrollY(self->scrollY)
                ->OnScroll(Listen(cx, &FlexItemScrollView::OnScroll))
                ->IntoEl();
        return VFlex(a)
            ->W(100)
            ->H(100)
            ->Child(Div(a)
                        ->Id(StrL("flex-scroll-header"))
                        ->W(kFill)
                        ->H(20)
                        ->Shrink0())
            ->Child(scroller)
            ->Child(Div(a)
                        ->Id(StrL("flex-scroll-footer"))
                        ->W(kFill)
                        ->H(20)
                        ->Shrink0());
    }
};

static void scrollable_flex_item_scrolls_to_its_last_row() {
    App* app = TestAppNew();
    component::Init(app);
    Entity<FlexItemScrollView> view = EntityNew<FlexItemScrollView>(app);
    Window* win = TestWindowOpen(app, view, 200, 200, 1);
    El* root = LayoutScrollView(win);
    El* header = FindScrollId(root, "flex-scroll-header");
    El* footer = FindScrollId(root, "flex-scroll-footer");
    utassertnear(header ? header->y : -1, 0.f);
    utassertnear(footer ? footer->y : -1, 80.f);
    TestSimulateScrollWheel(win, Point{50, 50}, Point{0, -1000});
    root = LayoutScrollView(win);
    El* last = FindScrollId(root, "flex-scroll-last");
    utassertnear(last ? last->y + last->h : 0, 80.f);
    TestAppFree(app);
}

// scrollable_flex_item_shrinks_below_its_content, and its horizontal twin.
//
// A flex item only drops its content-based automatic minimum size when its
// own overflow is not Visible; otherwise the item refuses to shrink around
// its content. Rust's Scrollable wraps the caller's element, so the wrapper
// had to declare the scrolled axis clipped itself; here the caller's element
// *is* the scroll container — Scrollbar::Apply puts the overflow on it — so
// the axis is already non-visible and CSS puts its automatic minimum at zero.
// Without that a scroll region used as a flex item pushes its siblings out of
// the container instead of scrolling, and every call site has to remember a
// zero minimum.
static void AScrollableFlexItemShrinksBelowItsContent() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.app = &app;
    cx.a = a;

    // A fixed-height column of header, flexible scroll area, footer. The
    // content is far taller than the room left for the area, so the area must
    // shrink into the remaining 60px and scroll.
    El* header = Div(a)->W(kFill)->H(20)->Shrink0();
    El* footer = Div(a)->W(kFill)->H(20)->Shrink0();
    El* area = Div(a)->FlexCol()->Flex1()->W(kFill);
    for (int i = 0; i < 6; i++) {
        area->Child(Div(a)->W(kFill)->H(50)->Shrink0());
    }
    El* scroller = component::ScrollableElement::OverflowYScrollbar(&cx, area)
                       ->Id(StrL("flex-item"))
                       ->IntoEl();
    El* column =
        VFlex(a)->W(100)->H(100)->Child(header)->Child(scroller)->Child(footer);
    LayoutEl(nullptr, column, 0, 0, 100, 100, 14, Rgba{});

    // Header and footer stay inside the 100px column, so the area took the
    // 60px left over instead of its content height.
    utassertnear(header->y, 0.f);
    utassertnear(footer->y, 80.f);
    utassertnear(scroller->h, 60.f);

    // The same on the other axis.
    El* leading = Div(a)->W(20)->H(kFill)->Shrink0();
    El* trailing = Div(a)->W(20)->H(kFill)->Shrink0();
    El* strip = Div(a)->FlexRow()->Flex1()->H(kFill);
    for (int i = 0; i < 6; i++) {
        strip->Child(Div(a)->W(50)->H(20)->Shrink0());
    }
    El* across = component::ScrollableElement::OverflowXScrollbar(&cx, strip)
                     ->Id(StrL("flex-item-across"))
                     ->IntoEl();
    El* rowBox =
        HFlex(a)->W(100)->H(40)->Child(leading)->Child(across)->Child(trailing);
    LayoutEl(nullptr, rowBox, 0, 0, 100, 40, 14, Rgba{});
    utassertnear(leading->x, 0.f);
    utassertnear(trailing->x, 80.f);

    // An explicit minimum is the caller's decision and must survive: the area
    // cannot shrink past the requested 70px, so the footer is pushed to
    // 20 + 70 instead of being clamped into the column.
    El* minHeader = Div(a)->W(kFill)->H(20)->Shrink0();
    El* minFooter = Div(a)->W(kFill)->H(20)->Shrink0();
    El* minArea = Div(a)->FlexCol()->Flex1()->W(kFill)->MinH(70);
    for (int i = 0; i < 6; i++) {
        minArea->Child(Div(a)->W(kFill)->H(50)->Shrink0());
    }
    El* minScroller =
        component::ScrollableElement::OverflowYScrollbar(&cx, minArea)
            ->Id(StrL("explicit-min"))
            ->IntoEl();
    El* minColumn = VFlex(a)
                        ->W(100)
                        ->H(100)
                        ->Child(minHeader)
                        ->Child(minScroller)
                        ->Child(minFooter);
    LayoutEl(nullptr, minColumn, 0, 0, 100, 100, 14, Rgba{});
    utassertnear(minHeader->y, 0.f);
    utassertnear(minFooter->y, 90.f);

    AppGlobalClear(&app);
    ArenaDelete(a);
    EntityDropAll(&app);
}

// scrollbar.rs: a press or a hover on an element that occludes the bar
// belongs to that element. The uncovered track still jumps.
struct CoveredBar {
    float y = 0;
    ScrollbarMode mode = ScrollbarMode::Always;
    float coverTop = 60;
    float coverH = 40;

    static void OnScroll(CoveredBar* self, Ctx*, const ScrollEvent* ev) {
        self->y = ev->offsetY;
    }
    static El* Render(CoveredBar* self, Ctx* cx) {
        Arena* a = cx->a;
        El* scroller = Div(a)
                           ->W(100)
                           ->H(100)
                           ->ScrollY(self->y)
                           ->ScrollId(7)
                           ->ScrollMode(self->mode)
                           ->OnScroll(Listen(cx, &CoveredBar::OnScroll))
                           ->Child(Div(a)->W(80)->H(500));
        El* cover = Div(a)
                        ->Absolute()
                        ->Left(50)
                        ->Top(self->coverTop)
                        ->W(50)
                        ->H(self->coverH)
                        ->StopMouseDown();
        return Div(a)->W(100)->H(100)->Child(scroller)->Child(cover);
    }
};

// scrollbar.rs thumb_geometry_maps_content_viewport_to_padded_track.
// Offsets here are positive-down, so Rust's px(-80) is 80.
static void ThumbGeometryMapsContentViewportToPaddedTrack() {
    ScrollbarThumbGeometry geometry =
        ScrollbarGeometry(20, 96, 80, 160, 0, 0, 0);
    utassertnear(geometry.length, 48.f);
    utassertnear(geometry.travel, 48.f);
    utassertnear(geometry.extent, 80.f);
    utassertnear(geometry.DragOffset(68, 0, 0), 80.f);

    ScrollbarThumbGeometry barely = ScrollbarGeometry(20, 96, 80, 85, 0, 0, 0);
    utassertnear(barely.extent, 5.f);
    utassert(barely.travel > 0.f);
    utassertnear(barely.DragOffset(20.f + barely.travel, 0, 0), 5.f);
}

// scrollbar.rs thumb_drag_reaches_content_end_when_track_includes_padding.
// The editor has no separate scrollbar element: the field's document and
// unpadded viewport are what the bar scrolls, and the track is the element.
struct PaddedTrackDrag {
    InputState field;
    float y = 0;

    static void OnScroll(PaddedTrackDrag* self, Ctx*, const ScrollEvent* ev) {
        self->y = ev->offsetY;
    }
    static El* Render(PaddedTrackDrag* self, Ctx* cx) {
        self->field.contentH = 160;
        // PadY 10 leaves an 80-tall content viewport inside the 100-tall
        // track. Paint writes that viewport onto the field.
        return Div(cx->a)
            ->W(100)
            ->H(100)
            ->PadY(10)
            ->BindInput(&self->field)
            ->ScrollY(self->y)
            ->ScrollId(11)
            ->ScrollMode(ScrollbarMode::Always)
            ->OnScroll(Listen(cx, &PaddedTrackDrag::OnScroll))
            ->Child(Div(cx->a)->W(80)->H(160));
    }
};

static void ThumbDragReachesContentEndWhenTrackIncludesPadding() {
    App* app = TestAppNew();
    component::Init(app);
    Entity<PaddedTrackDrag> view = EntityNew<PaddedTrackDrag>(app);
    Window* win = TestWindowOpen(app, view, 200, 200, 1);
    TestSimulateMouseDown(win, Point{95, 20});
    TestSimulateMouseMove(win, Point{95, 99}, true);
    TestSimulateMouseUp(win, Point{95, 99});
    // content 160 minus the unpadded viewport 80. The track is the 100-tall
    // element, which used to stop the drag short of this.
    utassert(fabs(view.Get(app)->field.scrollY - 80.) < 0.001);
    TestAppFree(app);
}

static void APressOnAnElementOverTheTrackIsLeftToIt() {
    App* app = TestAppNew();
    component::Init(app);
    Entity<CoveredBar> view = EntityNew<CoveredBar>(app);
    Window* win = TestWindowOpen(app, view, 200, 200, 1);
    TestSimulateClick(win, Point{98, 80});
    utassert(view.Get(app)->y == 0);
    TestSimulateClick(win, Point{98, 50});
    utassert(view.Get(app)->y > 0);
    TestAppFree(app);
}

static void HoveringAnElementOverAHoverScrollbarDoesNotRevealIt() {
    App* app = TestAppNew();
    component::Init(app);
    Entity<CoveredBar> view = EntityNew<CoveredBar>(app);
    CoveredBar* self = view.Get(app);
    self->mode = ScrollbarMode::Hover;
    self->coverTop = 0;
    self->coverH = 50;
    Window* win = TestWindowOpen(app, view, 200, 200, 1);
    TestSimulateMouseMove(win, Point{98, 20});
    TestSimulateClick(win, Point{98, 80});
    utassert(self->y == 0);
    TestAppFree(app);
}

// scrollable_mask.rs horizontal_scroll_area_claims_only_steps_that_move.
// A 100px strip of 300px content. Deltas are Rust's sign. The stored
// offset is clamped on the wheel, so the upstream overscroll seed (raw
// +40, then -10, still past the edge) is the comparison below rather than
// a second event.
static void horizontal_scroll_area_claims_only_steps_that_move() {
    const float axisMax = 200.f;
    utassertnear(HorizontalScrollMoved(0, 40, axisMax), 0);
    utassertnear(HorizontalScrollMoved(40, -10, axisMax), 0);
    utassertnear(HorizontalScrollMoved(30, -40, axisMax), -10);
    utassertnear(HorizontalScrollMoved(-10, -0.25f, axisMax), -0.25f);

    ClearHorizontalScrollClaim();
    App app = {};
    Window* win = new Window();
    win->app = &app;
    Entity<ScrollRecorder> entity = EntityNewState<ScrollRecorder>(&app);
    ScrollRecorder* state = entity.Get(&app);
    ScrollRect strip = TestScrollRect(1, {0, 0, 100, 40}, 300, 40, 1, -1,
                                      ListenTo(entity, &ScrollRecorder::Inner));
    VecAppend(win->paint.scrolls, strip);

    // At the left edge, a swipe toward the start has no room.
    DispatchWheel(win, 40, 0);
    utassert(!LastHorizontalScrollClaim(nullptr));
    utassertnear(state->innerX, 0);

    // A step inside the range is recorded with Rust's delta.
    DispatchWheel(win, -40, 0);
    HorizontalScrollClaim claim = {};
    utassert(LastHorizontalScrollClaim(&claim));
    utassertnear(claim.deltaX, -40);
    utassertnear(state->innerX, 40);

    // Only the part that stays inside the range counts.
    win->paint.scrolls[0].scrollX = 190;
    DispatchWheel(win, -40, 0);
    utassert(LastHorizontalScrollClaim(&claim));
    utassertnear(claim.deltaX, -10);
    utassertnear(state->innerX, 200);

    // An edge, a vertical wheel, and a sub-pixel residue keep that claim.
    double at = claim.at;
    DispatchWheel(win, -40, 0);
    win->paint.scrolls[0].scrollX = 10;
    DispatchWheel(win, 0, -40);
    DispatchWheel(win, -0.25f, 0);
    HorizontalScrollClaim held = {};
    utassert(LastHorizontalScrollClaim(&held));
    utassertnear(held.deltaX, -10);
    utassert(held.at == at);
    utassertnear(state->innerX, 10.25f);

    // Half a pixel is enough to replace the claim.
    DispatchWheel(win, -0.5f, 0);
    utassert(LastHorizontalScrollClaim(&claim));
    utassertnear(claim.deltaX, -0.5f);
    utassertnear(state->innerX, 10.75f);

    VecReset(win->paint.scrolls);
    delete win;
    EntityDropAll(&app);
    ClearHorizontalScrollClaim();
}

// scrollable_mask.rs
// horizontal_scroll_area_that_fits_bubbles_horizontal_dominant_wheel.
// A 50px strip in a 100px row. A diagonal swipe belongs to the parent.
static void
horizontal_scroll_area_that_fits_bubbles_horizontal_dominant_wheel() {
    App app = {};
    Window* win = new Window();
    win->app = &app;
    Entity<ScrollRecorder> entity = EntityNewState<ScrollRecorder>(&app);
    ScrollRecorder* state = entity.Get(&app);
    ScrollRect parent =
        TestScrollRect(1, {0, 0, 100, 100}, 100, 500, 0, -1,
                       ListenTo(entity, &ScrollRecorder::Outer));
    ScrollRect strip = TestScrollRect(2, {0, 0, 100, 40}, 50, 40, 1, -1,
                                      ListenTo(entity, &ScrollRecorder::Inner));
    VecAppend(win->paint.scrolls, parent);
    VecAppend(win->paint.scrolls, strip);

    DispatchWheel(win, -40, -10, true);
    utassert(state->innerCalls == 0);
    utassertnear(state->outerY, 10);

    // A purely horizontal delta is still consumed, and there is nowhere
    // for it to move.
    state->outerY = 0;
    state->outerCalls = 0;
    DispatchWheel(win, -40, 0, true);
    utassert(state->outerCalls == 0);
    utassertnear(state->innerX, 0);

    VecReset(win->paint.scrolls);
    delete win;
    EntityDropAll(&app);
}

// scrollbar.rs only_the_primary_button_drags_or_jumps.
static void OnlyThePrimaryButtonDragsOrJumps() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<CoveredBar>(app);
    CoveredBar* self = view.Get(app);
    self->coverH = 0;
    Window* win = TestWindowOpen(app, view, 200, 200, 1);
    const MouseButton otherButtons[] = {MouseButton::Right,
                                        MouseButton::Middle};
    const Point thumb = {94, 10};
    const Point track = {98, 70};
    for (MouseButton button : otherButtons) {
        TestSimulateMouseDown(win, thumb, button);
        utassert(win->scrollDragId == 0);
        TestSimulateMouseUp(win, thumb, button);
        TestSimulateMouseDown(win, track, button);
        TestSimulateMouseUp(win, track, button);
        utassert(self->y == 0);
    }
    TestSimulateMouseDown(win, thumb);
    utassert(win->scrollDragId == 7);
    float before = self->y;
    TestSimulateMouseUp(win, track, MouseButton::Right);
    utassert(win->scrollDragId == 7 && self->y == before);
    TestSimulateMouseUp(win, track);
    utassert(win->scrollDragId == 0 && self->y > 0);
    TestAppFree(app);
}

struct PlacedScrollbarView {
    ScrollbarPlacement placement = ScrollbarPlacement::BottomRight;
    Point offset = {};

    static void Scroll(PlacedScrollbarView* self, Ctx* cx,
                       const ScrollEvent* ev) {
        self->offset = {ev->offsetX, ev->offsetY};
        Notify(cx);
    }

    static El* Render(PlacedScrollbarView* self, Ctx* cx) {
        return Scrollbar::New(cx, StrL("placed"), self->offset.y,
                              self->offset.x, Listen(cx, &Scroll),
                              ScrollAxis::Both, ScrollbarMode::Always)
            ->ScrollPlacement(self->placement)
            ->W(100)
            ->H(100)
            ->Child(Div(cx->a)->W(500)->H(500)->Shrink0());
    }
};

struct HorizontalOnlyOverflow {
    Point offset = {400, 0};

    static void Scroll(HorizontalOnlyOverflow* self, Ctx* cx,
                       const ScrollEvent* ev) {
        self->offset = {ev->offsetX, ev->offsetY};
        Notify(cx);
    }

    static El* Render(HorizontalOnlyOverflow* self, Ctx* cx) {
        return Scrollbar::New(cx, StrL("h-only"), self->offset.y,
                              self->offset.x, Listen(cx, &Scroll),
                              ScrollAxis::Both, ScrollbarMode::Always)
            ->W(100)
            ->H(100)
            ->Child(Div(cx->a)->W(500)->H(100)->Shrink0());
    }
};

// scrollbar.rs horizontal_only_overflow_uses_the_full_track. Both axes are
// enabled, but only the width overflows, so the horizontal thumb reaches
// the track end instead of stopping a vertical bar short of it.
static void HorizontalOnlyOverflowUsesTheFullTrack() {
    App* app = TestAppNew();
    auto view = EntityNew<HorizontalOnlyOverflow>(app);
    Window* win = TestWindowOpen(app, view, 200, 200, 1);
    // The full track's thumb ends at 96. 90 sits on it, and past the thumb
    // that would end at 80 if the missing vertical bar still reserved 16.
    TestSimulateMouseDown(win, {90.f, 92.f});
    utassert(win->scrollDragId != 0 && win->scrollDragHorizontal);
    TestAppFree(app);
}

// scrollbar.rs
// left_placement_puts_the_vertical_track_and_thumb_on_the_left_edge,
// top_placement_puts_the_horizontal_track_and_thumb_on_the_top_edge, and
// the three tests that reserve the vertical track's corner.
static void PlacedTracksAndThumbsFollowTheirEdges() {
    const ScrollbarPlacement placements[] = {
        ScrollbarPlacement::BottomLeft,
        ScrollbarPlacement::TopLeft,
        ScrollbarPlacement::TopRight,
    };
    for (auto placement : placements) {
        App* app = TestAppNew();
        auto view = EntityNew<PlacedScrollbarView>(app);
        auto* state = view.Get(app);
        state->placement = placement;
        Window* win = TestWindowOpen(app, view, 200, 200, 1);
        bool left = ScrollbarIsLeft(placement);
        bool top = ScrollbarIsTop(placement);
        float vertical = left ? 14.f : 86.f;
        float horizontal = top ? 14.f : 86.f;
        TestSimulateClick(win, {100.f - vertical, 80});
        utassert(state->offset.y == 0);
        TestSimulateMouseDown(win, {vertical, 20});
        utassert(win->scrollDragId != 0 && !win->scrollDragHorizontal);
        TestSimulateMouseMove(win, {vertical, 46}, true);
        TestSimulateMouseUp(win, {vertical, 46});
        utassertnear(state->offset.y, 200.f);

        TestSimulateClick(win, {70, 100.f - horizontal});
        utassert(state->offset.x == 0);
        float thumbX = left ? 34.f : 18.f;
        TestSimulateMouseDown(win, {thumbX, horizontal});
        utassert(win->scrollDragId != 0 && win->scrollDragHorizontal);
        TestSimulateMouseMove(win, {thumbX + 18.f, horizontal}, true);
        TestSimulateMouseUp(win, {thumbX + 18.f, horizontal});
        utassertnear(state->offset.x, 200.f);
        TestSimulateClick(win, {left ? 99.f : 0.f, horizontal});
        utassert(state->offset.x != 200.f);
        TestAppFree(app);
    }
}

// gpui clamps a scroll offset in `clamp_scroll_position` while the box is laid
// out: the bounds may have grown past the content since the offset was set,
// and a stale offset would leave the first rows out of view with no bar left
// to scroll them back. This is the story page scroller with a window that was
// made taller, without the window.
static void AnOffsetTheBoxGrewPastIsDropped() {
    LayoutCache* lc = LayoutCacheNew();
    Arena* a = ArenaNew();

    // 600 of rows in a 200-tall box: 400 is the most it can scroll, so a
    // 300 offset stands as it is.
    El* shortBox = Div(a)->FlexCol()->W(300)->H(200)->ScrollY(300);
    shortBox->Child(Div(a)->W(kFill)->H(600)->Shrink0());
    LayoutEl(nullptr, shortBox, 0, 0, 300, 200, 14, Rgba{}, lc);
    utassertnear(shortBox->contentH, 600.f);
    utassertnear(shortBox->scrollY, 300.f);

    // The same box in a window tall enough for the rows: nothing is left to
    // scroll, so layout drops the offset rather than painting the middle.
    a->Reset();
    El* tallBox = Div(a)->FlexCol()->W(300)->H(800)->ScrollY(300);
    tallBox->Child(Div(a)->W(kFill)->H(600)->Shrink0());
    LayoutEl(nullptr, tallBox, 0, 0, 300, 800, 14, Rgba{}, lc);
    utassertnear(tallBox->contentH, 600.f);
    utassertnear(tallBox->scrollY, 0.f);

    ArenaDelete(a);
    LayoutCacheFree(lc);
}

struct AnonymousScrollBoxes {
    float offsets[2] = {250.f, 300.f};
    int notifications[2] = {};

    static void OnScroll(AnonymousScrollBoxes* self, Ctx* cx,
                         const ScrollEvent* ev, int64_t box) {
        self->offsets[box] = ev->offsetY;
        self->notifications[box]++;
        Notify(cx);
    }

    static El* Render(AnonymousScrollBoxes* self, Ctx* cx) {
        El* root = Div(cx->a)->FlexRow()->SizeFull();
        for (int i = 0; i < 2; i++) {
            El* box = Div(cx->a)
                          ->FlexCol()
                          ->W(120)
                          ->H(kFill)
                          ->ScrollY(self->offsets[i])
                          ->OnScroll(Listen(cx, &OnScroll, i));
            box->Child(Div(cx->a)->W(kFill)->H(600)->Shrink0());
            root->Child(box);
        }
        return root;
    }
};

static void BothAnonymousScrollBoxesReportTheirClamp() {
    App* app = TestAppNew();
    auto entity = EntityNew<AnonymousScrollBoxes>(app);
    Window* win = TestWindowOpen(app, entity, 300, 200, 1);
    auto* view = entity.Get(app);
    utassert(view);
    if (view) {
        utassertnear(view->offsets[0], 250.f);
        utassertnear(view->offsets[1], 300.f);
        utassert(view->notifications[0] == 0 && view->notifications[1] == 0);

        TestSimulateResize(win, 300, 800);
        utassertnear(view->offsets[0], 0.f);
        utassertnear(view->offsets[1], 0.f);
        utassert(view->notifications[0] == 1 && view->notifications[1] == 1);
    }
    TestAppFree(app);
}

static void AWheelScrollTheContentCapturesRevealsTheScrollbar();
static void AWheelScrollTakenBeforeTheScrollbarRevealsOnlyWhatMoved();
static void AViewportUnderAnotherElementKeepsItsScrollbarHidden();
static void AScrollTheApplicationMakesAfterATakenWheelStaysHidden();
static void WheelScrollsTwoAreasTakeInOneFrameRevealBothScrollbars();
static void AWheelScrollInOneWindowKeepsTheScrollbarOfAnotherHidden();
static void ASidewaysScrollAMaskTakesRevealsTheScrollbar();
static void AWheelScrollsAnOccluderAndWhatIsInside();
static void WheelPixelsAt(Window* win, Point at, Point delta, bool draw,
                          bool precise = true);

void TestScrollbar() {
    OnlyThePrimaryButtonDragsOrJumps();
    TestSuite("scrollbar");
    AScrollableFlexItemShrinksBelowItsContent();
    AnOffsetTheBoxGrewPastIsDropped();
    BothAnonymousScrollBoxesReportTheirClamp();
    max_height_scrollable_scrolls_to_its_last_row();
    ContentThatOpensScrolledKeepsItsScrollbarHidden();
    AScrollTheApplicationMakesKeepsTheScrollbarHidden();
    AWheelScrollRevealsTheScrollbar();
    AWheelScrollThatMovesNothingLeavesTheNextScrollToTheApplication();
    OnlyAScrollbarThatHidesAsksForARedrawAfterTheIdleHold();
    AThumbDragEndsWhenItsAxisStopsOverflowing();
    AThumbDragWhoseReleaseWasMissedEndsAtTheNextMove();
    max_width_scrollable_scrolls_what_overflows_it();
    overflow_scrollbar_scrolls_both_axes();
    scrollable_flex_item_scrolls_to_its_last_row();
    TheThumbShrinksWithWhatIsVisible();
    TheThumbSitsWhereTheOffsetSaysAndStopsAtTheEnds();
    AShiftTrackPressCentresTheThumbOnIt();
    ADragKeepsTheGrabPoint();
    NothingToScrollMeansNoOffset();
    SharedGeometryKeepsThePaintedGrabPoint();
    PreciseGesturesKeepTheirAxisUntilAStrongTurn();
    ScrollableElementPreservesTheSourceElementAndMask();
    corner_notch_paths_stay_inside_their_corner_squares();
    ScrollableMasksChainAndTrapLikeTheSource();
    vertical_wheel_scrolls_the_strip_and_then_the_parent();
    page_wheel_uses_the_strip_width_before_chaining_to_the_parent();
    vertical_wheel_leaves_trackpads_and_horizontal_wheels_to_the_scroller();
    horizontal_scroll_area_claims_only_steps_that_move();
    horizontal_scroll_area_that_fits_bubbles_horizontal_dominant_wheel();
    ATrackPressPagesAndShiftPressJumps();
    AThumbPressOnAnInputScrollerDragsEvenWithoutAScrollId();
    ATouchThumbDragMovesDownAndCancelReleasesIt();
    ATouchReleaseKeepsItsFinalDisplacement();
    TheHighlighterScrollerHasAStableScrollId();
    ThumbGeometryMapsContentViewportToPaddedTrack();
    ThumbDragReachesContentEndWhenTrackIncludesPadding();
    APressOnAnElementOverTheTrackIsLeftToIt();
    HoveringAnElementOverAHoverScrollbarDoesNotRevealIt();
    PlacedTracksAndThumbsFollowTheirEdges();
    HorizontalOnlyOverflowUsesTheFullTrack();
    AWheelScrollTheContentCapturesRevealsTheScrollbar();
    AWheelScrollTakenBeforeTheScrollbarRevealsOnlyWhatMoved();
    AViewportUnderAnotherElementKeepsItsScrollbarHidden();
    AScrollTheApplicationMakesAfterATakenWheelStaysHidden();
    WheelScrollsTwoAreasTakeInOneFrameRevealBothScrollbars();
    AWheelScrollInOneWindowKeepsTheScrollbarOfAnotherHidden();
    ASidewaysScrollAMaskTakesRevealsTheScrollbar();
    AWheelScrollsAnOccluderAndWhatIsInside();
}

// A panel over a scrolled page that keeps the mouse to itself. The scroller
// is the panel, or a plain box inside it that records no hit of its own.
struct OccludingPanel {
    float pageY = 0;
    float panelY = 0;
    bool inside = false;

    static void OnPage(OccludingPanel* self, Ctx* cx, const ScrollEvent* ev) {
        self->pageY = ev->offsetY;
        Notify(cx);
    }
    static void OnPanel(OccludingPanel* self, Ctx* cx, const ScrollEvent* ev) {
        self->panelY = ev->offsetY;
        Notify(cx);
    }
    static El* Render(OccludingPanel* self, Ctx* cx) {
        Arena* a = cx->a;
        El* page = Div(a)
                       ->W(200)
                       ->H(200)
                       ->ScrollId(9305)
                       ->ScrollY(self->pageY)
                       ->OnScroll(Listen(cx, &OccludingPanel::OnPage))
                       ->Child(Div(a)->W(200)->H(600)->Shrink0());
        El* scroller = Div(a)
                           ->W(100)
                           ->H(100)
                           ->ScrollId(9306)
                           ->ScrollY(self->panelY)
                           ->OnScroll(Listen(cx, &OccludingPanel::OnPanel))
                           ->Child(Div(a)->W(100)->H(400)->Shrink0());
        El* panel =
            self->inside ? Div(a)->W(100)->H(100)->Child(scroller) : scroller;
        return Div(a)->W(200)->H(200)->Child(page)->Child(
            panel->Absolute()->Left(0)->Top(0)->StopMouseDown());
    }
};

// Not a port: an occluder keeps the wheel from what is under it, not from
// itself or its content.
static void AWheelScrollsAnOccluderAndWhatIsInside() {
    for (bool inside : {false, true}) {
        App* app = TestAppNew();
        component::Init(app);
        auto view = EntityNew<OccludingPanel>(app);
        view.Get(app)->inside = inside;
        Window* win = TestWindowOpen(app, view, 200, 200, 1);
        TestDraw(win);
        WheelPixelsAt(win, Point{50, 50}, Point{0, -40}, true);
        utassert(view.Get(app)->panelY == 40);
        // At its end the panel still does not pass the wheel to the page.
        WheelPixelsAt(win, Point{50, 50}, Point{0, -4000}, true);
        WheelPixelsAt(win, Point{50, 50}, Point{0, -40}, true);
        utassert(view.Get(app)->panelY == 300);
        utassert(view.Get(app)->pageY == 0);
        WheelPixelsAt(win, Point{150, 150}, Point{0, -40}, true);
        utassert(view.Get(app)->pageY == 40);
        TestAppFree(app);
    }
}

// scrollbar.rs: a line wheel is already pixels by the time a test window
// sees it. Negative y scrolls down, and the offset here grows that way.
static void WheelPixelsAt(Window* win, Point at, Point delta, bool draw,
                          bool precise) {
    PlatformInput in = InputScrollWheel(at.x, at.y, delta.x, delta.y, precise,
                                        {}, TouchPhase::Moved);
    if (draw) {
        WindowDispatchInput(win, &in);
        TestFlushEffects(win->app);
        TestRunUntilParked(win->app);
    } else {
        TestDispatchInputRaw(win, in);
    }
}

static const ScrollRect* ScrollRectById(Window* win, int id) {
    if (!win) {
        return nullptr;
    }
    for (int i = 0; i < len(win->paint.scrolls); i++) {
        if (win->paint.scrolls[i].id == id) {
            return &win->paint.scrolls[i];
        }
    }
    return nullptr;
}

static bool BarShown(App* app, Window* win, int id) {
    TestAdvanceClock(app, 500);
    TestDraw(win);
    const ScrollRect* s = ScrollRectById(win, id);
    return s && s->barVisible;
}

static void NotifyScrollView(App* app, Window* win, EntityId id) {
    Ctx cx = {app, win, win->frameArena, id};
    Notify(&cx);
    TestFlushEffects(app);
}

// Content that takes the wheel before the bar sees it. The bar belongs to
// the scrolled box here, so `strip` only moves the pointer off the track.
struct CapturedContent {
    float scrollY = 0;
    float viewport = 100;
    float content = 500;
    bool masked = false;
    bool strip = false;
    PositiveScroll slot = {};

    static void OnScroll(CapturedContent* self, Ctx* cx,
                         const ScrollEvent* ev) {
        self->scrollY = ev->offsetY;
        Notify(cx);
    }

    static El* Render(CapturedContent* self, Ctx* cx) {
        Arena* a = cx->a;
        self->slot = {&self->scrollY, &self->viewport, &self->content, false};
        float w = self->strip ? 84.f : 100.f;
        El* content = Div(a)
                          ->W(w)
                          ->H(100)
                          ->ScrollId(9301)
                          ->ScrollMode(ScrollbarMode::Scrolling)
                          ->ScrollY(self->scrollY)
                          ->OnScroll(Listen(cx, &CapturedContent::OnScroll))
                          ->Child(Div(a)->W(w)->H(500)->Shrink0());
        El* root = Div(a)->W(100)->H(100);
        if (self->masked) {
            ScrollableMask::Apply(content, Axis::Vertical);
            root->Child(content);
        } else {
            root->Child(ScrollBounce::New(cx, StrL("captured-bounce"),
                                          PositiveScrollHandle(&self->slot),
                                          content)
                            ->Enabled(true)
                            ->IntoEl());
        }
        return root;
    }
};

struct CapturedContentFixture {
    App* app = nullptr;
    Window* win = nullptr;
    Entity<CapturedContent> view = {};

    CapturedContentFixture(bool masked, bool strip) {
        app = TestAppNew();
        component::Init(app);
        MotionSetReduced(false, app);
        view = EntityNew<CapturedContent>(app);
        view.Get(app)->masked = masked;
        view.Get(app)->strip = strip;
        win = TestWindowOpen(app, view, 200, 200, 1);
        TestDraw(win);
        TestDraw(win);
    }
    ~CapturedContentFixture() { TestAppFree(app); }
};

static bool CapturedTrackTakesAPress(CapturedContentFixture* f) {
    TestAdvanceClock(f->app, 500);
    TestDraw(f->win);
    float before = f->view.Get(f->app)->scrollY;
    bool strip = f->view.Get(f->app)->strip;
    TestSimulateClick(f->win, Point{strip ? 80.f : 95.f, 90});
    return f->view.Get(f->app)->scrollY != before;
}

// scrollbar.rs a_wheel_scroll_the_content_captures_reveals_the_scrollbar.
static void AWheelScrollTheContentCapturesRevealsTheScrollbar() {
    for (bool masked : {false, true}) {
        for (bool strip : {false, true}) {
            CapturedContentFixture f(masked, strip);
            auto* view = f.view.Get(f.app);
            view->scrollY = 20;
            NotifyScrollView(f.app, f.win, f.view.id);
            TestDraw(f.win);
            utassert(!CapturedTrackTakesAPress(&f));

            WheelPixelsAt(f.win, Point{40, 50}, Point{0, -40}, true);
            utassert(view->scrollY > 20);
            utassert(CapturedTrackTakesAPress(&f));
        }
    }
}

enum class InnerBarPlace : uint8_t {
    AfterBounce,
    BeforeBounce,
    InBounce
};

// A page and a viewport inside it. The bar belongs to each scrolled box, so
// the three Rust placements are the same tree here.
struct NestedViewports {
    float pageY = 0;
    float innerY = 0;
    float pageViewport = 200;
    float pageContent = 700;
    float innerViewport = 100;
    float innerContent = 400;
    InnerBarPlace bar = InnerBarPlace::AfterBounce;
    bool covered = false;
    PositiveScroll pageSlot = {};
    PositiveScroll innerSlot = {};

    static void OnPage(NestedViewports* self, Ctx* cx, const ScrollEvent* ev) {
        self->pageY = ev->offsetY;
        Notify(cx);
    }
    static void OnInner(NestedViewports* self, Ctx* cx, const ScrollEvent* ev) {
        self->innerY = ev->offsetY;
        Notify(cx);
    }

    static El* Render(NestedViewports* self, Ctx* cx) {
        Arena* a = cx->a;
        self->pageSlot = {&self->pageY, &self->pageViewport, &self->pageContent,
                          false};
        self->innerSlot = {&self->innerY, &self->innerViewport,
                           &self->innerContent, false};
        El* viewport = Div(a)
                           ->W(100)
                           ->H(100)
                           ->ScrollId(9303)
                           ->ScrollMode(ScrollbarMode::Scrolling)
                           ->ScrollY(self->innerY)
                           ->OnScroll(Listen(cx, &NestedViewports::OnInner))
                           ->Child(Div(a)->W(100)->H(400)->Shrink0());
        El* bounced =
            ScrollBounce::New(cx, StrL("inner-bounce"),
                              PositiveScrollHandle(&self->innerSlot), viewport)
                ->Enabled(true)
                ->IntoEl();
        El* page = Div(a)
                       ->W(200)
                       ->H(200)
                       ->ScrollId(9302)
                       ->ScrollMode(ScrollbarMode::Scrolling)
                       ->ScrollY(self->pageY)
                       ->OnScroll(Listen(cx, &NestedViewports::OnPage))
                       ->Child(bounced)
                       ->Child(Div(a)->W(200)->H(600)->Shrink0());
        El* root = Div(a)->W(200)->H(200)->Child(
            ScrollBounce::New(cx, StrL("page-bounce"),
                              PositiveScrollHandle(&self->pageSlot), page)
                ->Enabled(true)
                ->IntoEl());
        if (self->covered) {
            root->Child(Div(a)
                            ->Absolute()
                            ->Left(0)
                            ->Top(0)
                            ->W(200)
                            ->H(200)
                            ->StopMouseDown());
        }
        return root;
    }
};

struct NestedFixture {
    App* app = nullptr;
    Window* win = nullptr;
    Entity<NestedViewports> view = {};

    explicit NestedFixture(InnerBarPlace bar) {
        app = TestAppNew();
        component::Init(app);
        MotionSetReduced(false, app);
        view = EntityNew<NestedViewports>(app);
        view.Get(app)->bar = bar;
        win = TestWindowOpen(app, view, 240, 240, 1);
        TestDraw(win);
    }
    ~NestedFixture() { TestAppFree(app); }
};

// scrollbar.rs
// a_wheel_scroll_taken_before_the_scrollbar_reveals_only_what_moved.
static void AWheelScrollTakenBeforeTheScrollbarRevealsOnlyWhatMoved() {
    for (InnerBarPlace bar :
         {InnerBarPlace::AfterBounce, InnerBarPlace::BeforeBounce,
          InnerBarPlace::InBounce}) {
        NestedFixture f(bar);
        auto* view = f.view.Get(f.app);
        view->pageY = 5;
        NotifyScrollView(f.app, f.win, f.view.id);
        utassert(!BarShown(f.app, f.win, 9302));

        view->pageY = 8;
        WheelPixelsAt(f.win, Point{50, 50}, Point{0, -40}, true);
        utassert(view->innerY > 0);
        utassert(BarShown(f.app, f.win, 9303));
        utassert(!BarShown(f.app, f.win, 9302));

        WheelPixelsAt(f.win, Point{50, 50}, Point{0, -400}, true, false);
        utassert(!BarShown(f.app, f.win, 9302));
        WheelPixelsAt(f.win, Point{50, 50}, Point{0, -40}, true, false);
        utassert(view->pageY > 8);
        utassert(BarShown(f.app, f.win, 9302));
    }
}

// scrollbar.rs a_viewport_under_another_element_keeps_its_scrollbar_hidden.
static void AViewportUnderAnotherElementKeepsItsScrollbarHidden() {
    NestedFixture f(InnerBarPlace::AfterBounce);
    f.view.Get(f.app)->covered = true;
    NotifyScrollView(f.app, f.win, f.view.id);
    TestDraw(f.win);
    WheelPixelsAt(f.win, Point{50, 50}, Point{0, -40}, true);
    utassert(!BarShown(f.app, f.win, 9303));
    utassert(!BarShown(f.app, f.win, 9302));
}

// scrollbar.rs a_scroll_the_application_makes_after_a_taken_wheel_stays_hidden.
static void AScrollTheApplicationMakesAfterATakenWheelStaysHidden() {
    NestedFixture f(InnerBarPlace::AfterBounce);
    auto* view = f.view.Get(f.app);
    const ScrollRect* page = ScrollRectById(f.win, 9302);
    const ScrollRect* inner = ScrollRectById(f.win, 9303);
    utassert(page && inner);
    if (!page || !inner) {
        return;
    }
    view->pageY = page->contentH - page->bounds.h;
    view->innerY = inner->contentH - inner->bounds.h;
    NotifyScrollView(f.app, f.win, f.view.id);
    TestDraw(f.win);

    WheelPixelsAt(f.win, Point{50, 50}, Point{0, -50}, false);
    view->pageY = 40;
    view->innerY = 40;
    NotifyScrollView(f.app, f.win, f.view.id);
    TestDraw(f.win);
    utassert(!BarShown(f.app, f.win, 9303));
    utassert(!BarShown(f.app, f.win, 9302));
}

// scrollbar.rs
// wheel_scrolls_two_areas_take_in_one_frame_reveal_both_scrollbars.
static void WheelScrollsTwoAreasTakeInOneFrameRevealBothScrollbars() {
    NestedFixture f(InnerBarPlace::AfterBounce);
    auto* view = f.view.Get(f.app);
    WheelPixelsAt(f.win, Point{50, 50}, Point{0, -400}, false, false);
    WheelPixelsAt(f.win, Point{50, 50}, Point{0, -40}, false, false);
    TestDraw(f.win);
    const ScrollRect* inner = ScrollRectById(f.win, 9303);
    utassert(inner && view->innerY == inner->contentH - inner->bounds.h);
    utassert(view->pageY > 0);
    utassert(BarShown(f.app, f.win, 9303));
    utassert(BarShown(f.app, f.win, 9302));
}

// scrollbar.rs
// a_wheel_scroll_in_one_window_keeps_the_scrollbar_of_another_hidden.
static void AWheelScrollInOneWindowKeepsTheScrollbarOfAnotherHidden() {
    App* app = TestAppNew();
    component::Init(app);
    MotionSetReduced(false, app);
    auto firstView = EntityNew<NestedViewports>(app);
    auto secondView = EntityNew<NestedViewports>(app);
    Window* first = TestWindowOpen(app, firstView, 240, 240, 1);
    Window* second = TestWindowOpen(app, secondView, 240, 240, 1);
    TestDraw(first);
    TestDraw(second);

    WheelPixelsAt(second, Point{50, 50}, Point{0, -40}, true);
    firstView.Get(app)->innerY = 40;
    NotifyScrollView(app, first, firstView.id);
    TestDraw(first);
    utassert(BarShown(app, second, 9303));
    utassert(!BarShown(app, first, 9303));
    TestAppFree(app);
}

struct SidewaysStrip {
    float scrollX = 0;

    static void OnScroll(SidewaysStrip* self, Ctx* cx, const ScrollEvent* ev) {
        self->scrollX = ev->offsetX;
        Notify(cx);
    }
    static El* Render(SidewaysStrip* self, Ctx* cx) {
        Arena* a = cx->a;
        El* strip = Div(a)
                        ->W(100)
                        ->H(100)
                        ->ScrollId(9304)
                        ->ScrollMode(ScrollbarMode::Scrolling)
                        ->ScrollX(self->scrollX)
                        ->OnScroll(Listen(cx, &SidewaysStrip::OnScroll))
                        ->Child(Div(a)->W(400)->H(20)->Shrink0());
        ScrollableMask::Apply(strip, Axis::Horizontal);
        return Div(a)->W(100)->H(100)->Child(strip);
    }
};

// scrollbar.rs a_sideways_scroll_a_mask_takes_reveals_the_scrollbar.
static void ASidewaysScrollAMaskTakesRevealsTheScrollbar() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<SidewaysStrip>(app);
    Window* win = TestWindowOpen(app, view, 200, 200, 1);
    TestDraw(win);
    utassert(!BarShown(app, win, 9304));
    WheelPixelsAt(win, Point{50, 50}, Point{-30, 0}, true);
    utassert(view.Get(app)->scrollX > 0);
    utassert(BarShown(app, win, 9304));
    TestAppFree(app);
}

// The window the fade state lives in; a bare one, nothing renders into it.
static Window* gFadeWin = nullptr;

// The timing a styled layer projects, which is what these assert against.
static const float kEnter = 0.3f;
static const float kExit = 0.5f;

static void VisibilityUsesDirectionSpecificCurvesAndDurations() {
    const int id = 9001;
    double start = 1000.0;
    ScrollbarVisibilitySet(gFadeWin, id, false, ScrollbarEntrance::Fade, 0, 0,
                           start);

    ScrollbarVisibilitySet(gFadeWin, id, true, ScrollbarEntrance::SlideAndFade,
                           kEnter, kExit, start);
    utassert(ScrollbarVisibilityAt(gFadeWin, id, start).opacity == 0.f);
    // ease-out must advance quickly
    utassert(ScrollbarVisibilityAt(gFadeWin, id, start + kEnter / 2)
                 .position > 0.5f);

    ScrollbarVisibility entered =
        ScrollbarVisibilityAt(gFadeWin, id, start + kEnter);
    utassert(entered.opacity == 1.f);
    utassert(entered.position == 1.f);

    ScrollbarVisibilitySet(gFadeWin, id, false, ScrollbarEntrance::SlideAndFade,
                           kEnter, kExit, start + kEnter);
    // ease-in must remain visible early in the exit
    float exiting =
        ScrollbarVisibilityAt(gFadeWin, id, start + kEnter + kExit / 2).opacity;
    utassert(exiting > 0.5f);
    utassert(ScrollbarVisibilityAt(gFadeWin, id, start + kEnter + kExit)
                 .opacity == 0.f);
}

static void EntranceFadesLinearlyWhilePositionEasesOut() {
    const int id = 9002;
    double start = 2000.0;
    ScrollbarVisibilitySet(gFadeWin, id, false, ScrollbarEntrance::Fade, 0, 0,
                           start);
    ScrollbarVisibilitySet(gFadeWin, id, true, ScrollbarEntrance::SlideAndFade,
                           kEnter, kExit, start);

    ScrollbarVisibility halfway =
        ScrollbarVisibilityAt(gFadeWin, id, start + kEnter / 2);
    utassert(TestNear(halfway.opacity, 0.5f));
    utassert(halfway.position > halfway.opacity);
}

// A fade entrance does not move: the position is already home, so only the
// opacity travels.
static void AFadeEntranceDoesNotSlide() {
    const int id = 9003;
    double start = 3000.0;
    ScrollbarVisibilitySet(gFadeWin, id, false, ScrollbarEntrance::Fade, 0, 0,
                           start);
    ScrollbarVisibilitySet(gFadeWin, id, true, ScrollbarEntrance::Fade, kEnter,
                           kExit, start);

    ScrollbarVisibility halfway =
        ScrollbarVisibilityAt(gFadeWin, id, start + kEnter / 2);
    utassert(halfway.position == 1.f);
    utassert(halfway.opacity < 1.f);
}

static void SlideMovesTowardTheNearestEdge() {
    utassert(ScrollbarSlideOffset(16.f, 0.f) == 16.f);
    utassert(ScrollbarSlideOffset(16.f, 1.f) == 0.f);
    utassert(TestNear(ScrollbarSlideOffset(16.f, 0.5f), 8.f));
    // Out of range is clamped, the way `progress.clamp(0.0, 1.0)` is.
    utassert(ScrollbarSlideOffset(16.f, 2.f) == 0.f);
    utassert(ScrollbarSlideOffset(16.f, -1.f) == 16.f);
}

// An interruption picks up from where it had got to rather than restarting,
// and the leg it runs is shortened by the distance left to cover.
static void AReversalStartsFromTheCurrentProgress() {
    const int id = 9004;
    double start = 4000.0;
    ScrollbarVisibilitySet(gFadeWin, id, false, ScrollbarEntrance::Fade, 0, 0,
                           start);
    ScrollbarVisibilitySet(gFadeWin, id, true, ScrollbarEntrance::SlideAndFade,
                           kEnter, kExit, start);

    double at = start + 0.06;
    ScrollbarVisibility before = ScrollbarVisibilityAt(gFadeWin, id, at);
    ScrollbarVisibilitySet(gFadeWin, id, false, ScrollbarEntrance::SlideAndFade,
                           kEnter, kExit, at);
    ScrollbarVisibility reversed = ScrollbarVisibilityAt(gFadeWin, id, at);
    utassert(TestNear(reversed.opacity, before.opacity));
    utassert(TestNear(reversed.position, before.position));

    ScrollbarVisibility after = ScrollbarVisibilityAt(gFadeWin, id, at + 0.01);
    utassert(after.opacity < before.opacity);
    utassert(after.position < before.position);
}

// A motionless policy — reduced motion, or a theme that projects none —
// adopts the target outright, even mid-flight.
static void MotionlessSnaps() {
    const int id = 9005;
    double start = 5000.0;
    ScrollbarVisibilitySet(gFadeWin, id, false, ScrollbarEntrance::Fade, 0, 0,
                           start);
    ScrollbarVisibilitySet(gFadeWin, id, true, ScrollbarEntrance::SlideAndFade,
                           kEnter, kExit, start);
    ScrollbarVisibilitySet(gFadeWin, id, true, ScrollbarEntrance::Fade, 0, 0,
                           start + 0.05);

    ScrollbarVisibility now = ScrollbarVisibilityAt(gFadeWin, id, start + 0.05);
    utassert(now.opacity == 1.f);
    utassert(now.position == 1.f);
    utassert(!now.running);
}

// The mode decides the choreography: hover mode slides its thumb in, the
// other two fade in place.
static void HoverModeIsTheOneThatSlides() {
    ScrollbarMotion bare;
    utassert(bare.idle == 2 && bare.enter == 0 && bare.exit == 0 &&
             bare.expand == 0);
    utassert(ScrollbarMotionFor(ScrollbarMode::Hover)
                 .thumbHoverEntrance == ScrollbarEntrance::SlideAndFade);
    utassert(ScrollbarMotionFor(ScrollbarMode::Scrolling)
                 .thumbHoverEntrance == ScrollbarEntrance::Fade);
    utassert(ScrollbarMotionFor(ScrollbarMode::Always)
                 .thumbHoverEntrance == ScrollbarEntrance::Fade);
    // The entrance every mode shares, and the hold before the exit.
    utassert(ScrollbarMotionFor(ScrollbarMode::Hover)
                 .entrance == ScrollbarEntrance::Fade);
    utassert(ScrollbarMotionFor(ScrollbarMode::Hover).idle == 2.f);
}

static void MotionBuildersAreImmutable() {
    ScrollbarMotion motion;
    ScrollbarMotion changed =
        motion.WithIdle(3)
            .WithEnter(.2f)
            .WithExit(.4f)
            .WithExpand(.6f)
            .WithEntrance(ScrollbarEntrance::SlideAndFade)
            .WithThumbHoverEntrance(ScrollbarEntrance::Fade);
    utassert(motion.idle == 2 && motion.enter == 0 && motion.exit == 0 &&
             motion.expand == 0);
    utassert(changed.idle == 3 && changed.enter == .2f && changed.exit == .4f &&
             changed.expand == .6f);
    utassert(changed.entrance == ScrollbarEntrance::SlideAndFade);
    utassert(changed.thumbHoverEntrance == ScrollbarEntrance::Fade);
}

struct TestScrollbarHandleState {
    Bounds viewport = {1, 2, 30, 40};
    Point offset = {5, 6};
    Size content = {300, 400};
    int starts = 0;
    int ends = 0;
};

static Bounds TestHandleViewport(void* user) {
    return ((TestScrollbarHandleState*)user)->viewport;
}

static Point TestHandleOffset(void* user) {
    return ((TestScrollbarHandleState*)user)->offset;
}

static void TestHandleSetOffset(void* user, Point value) {
    ((TestScrollbarHandleState*)user)->offset = value;
}

static Size TestHandleContent(void* user) {
    return ((TestScrollbarHandleState*)user)->content;
}

static void TestHandleStart(void* user) {
    ((TestScrollbarHandleState*)user)->starts++;
}

static void TestHandleEnd(void* user) {
    ((TestScrollbarHandleState*)user)->ends++;
}

static void HandlePreservesTheSourceOperations() {
    TestScrollbarHandleState state;
    ScrollbarHandle handle = {&state,
                              TestHandleViewport,
                              TestHandleOffset,
                              TestHandleSetOffset,
                              TestHandleContent,
                              TestHandleStart,
                              TestHandleEnd};
    utassert(handle.IsValid());
    utassert(handle.ViewportBounds().x == 1 && handle.ViewportBounds().h == 40);
    utassert(handle.Offset().x == 5 && handle.ContentSize().h == 400);
    handle.SetOffset({17, 19});
    handle.StartDrag();
    handle.EndDrag();
    utassert(state.offset.x == 17 && state.offset.y == 19);
    utassert(state.starts == 1 && state.ends == 1);
}

static void StyleBuildersAndPrepaintMatchTheSourceGeometry() {
    ScrollbarTrackStyle track;
    ScrollbarTrackStyle styledTrack =
        track.Bg(Rgba{1, 0, 0, 1}).BorderColor(Rgba{0, 1, 0, 1}).Width(18);
    utassert(!track.hasBackground && !track.hasBorder && !track.hasWidth);
    utassert(styledTrack.hasBackground && styledTrack.hasBorder &&
             styledTrack.hasWidth && styledTrack.width == 18);

    ScrollbarThumbStyle thumb;
    ScrollbarThumbStyle styledThumb =
        thumb.Bg(Rgba{0, 0, 1, 1}).Width(8).Inset(4).Radius(20).MinLength(60);
    utassert(!thumb.hasWidth && !thumb.hasInset && !thumb.hasRadius);
    utassert(styledThumb.hasBackground && styledThumb.hasWidth &&
             styledThumb.hasInset && styledThumb.hasRadius &&
             styledThumb.hasMinLength);

    ScrollbarStyles styles =
        ScrollbarStyles{}
            .Track(styledTrack)
            .TrackHover(ScrollbarTrackStyle{}.Width(99))
            .Thumb(styledThumb)
            .ThumbHover(ScrollbarThumbStyle{}.Width(12))
            .ThumbActive(ScrollbarThumbStyle{}.Inset(6).MinLength(80));
    utassert(!ScrollbarStyles{}.track.hasWidth);
    utassert(styles.track.width == 18 && styles.trackHover.width == 99);

    App app = {};
    Arena* arena = ArenaNew();
    Ctx cx = {};
    cx.app = &app;
    cx.a = arena;
    El* projected = Scrollbar::ApplyStyles(&cx, Div(arena), styles);
    // Only normal track width sets the geometry. State variants resolve each
    // thumb property through the normal local style before source defaults.
    utassert(projected->scrollThemeSet);
    utassertnear(projected->scrollTrackWidth, 18.f);
    utassertnear(projected->scrollThumbWidth, 8.f);
    utassertnear(projected->scrollThumbHoverWidth, 12.f);
    utassertnear(projected->scrollThumbHoverInset, 4.f);
    utassertnear(projected->scrollThumbHoverRadius, 20.f);
    utassertnear(projected->scrollThumbActiveWidth, 8.f);
    utassertnear(projected->scrollThumbActiveInset, 6.f);
    utassertnear(projected->scrollThumbActiveMinLength, 80.f);
    ArenaDelete(arena);

    AxisPrepaintState vertical = ScrollbarPrepaintAxis(
        Axis::Vertical, Bounds{10, 20, 16, 200}, 300, 200, 800, styledThumb);
    // 200 / 800 * 200 = 50, raised to the styled 60-pixel minimum;
    // the source stores the 52-pixel inset-adjusted clickable length.
    utassertnear(vertical.thumbSize, 52.f);
    utassertnear(vertical.thumbBounds.x, 6.f);
    utassertnear(vertical.thumbBounds.y, 94.f);
    utassertnear(vertical.thumbBounds.w, 16.f);
    utassertnear(vertical.thumbFillBounds.x, 14.f);
    utassertnear(vertical.thumbFillBounds.w, 8.f);
    utassertnear(vertical.radius, 4.f);
    utassert(vertical.visibilityRequested &&
             vertical.visibilityOpacity == 1.f &&
             vertical.visibilityPosition == 1.f);

    AxisPrepaintState horizontal = ScrollbarPrepaintAxis(
        Axis::Horizontal, Bounds{20, 30, 200, 16}, 600, 200, 800, styledThumb);
    utassertnear(horizontal.thumbBounds.x, 164.f);
    utassertnear(horizontal.thumbBounds.y, 26.f);
    utassertnear(horizontal.thumbBounds.h, 16.f);
    utassertnear(horizontal.thumbFillBounds.y, 34.f);
    utassertnear(horizontal.thumbFillBounds.h, 8.f);

    AxisPrepaintState hidden = ScrollbarPrepaintAxis(
        Axis::Vertical, Bounds{0, 0, 16, 200}, 0, 200, 200, styledThumb);
    utassert(!hidden.visibilityRequested && hidden.thumbSize == 0);

    ScrollbarAxis exact = ScrollbarAxis::Both;
    ScrollAxis compatibility = exact;
    utassert(compatibility == ScrollAxis::Both);
}

// Each window remembers its own bars, and forgets one no frame has asked
// about for a while.
static void FadeStateIsPerWindowAndSwept() {
    const int id = 9100;
    Window other;
    double start = 6000.0;
    ScrollbarVisibilitySet(gFadeWin, id, true, ScrollbarEntrance::Fade, 0, 0,
                           start);
    utassert(ScrollbarVisibilityAt(gFadeWin, id, start).opacity == 1.f);
    utassert(ScrollbarVisibilityAt(&other, id, start).opacity == 0.f);

    int before = len(gFadeWin->scrollFades);
    gFadeWin->frameSeq += 1000;
    WindowScrollFadeSweep(gFadeWin);
    utassert(len(gFadeWin->scrollFades) == 0 && before > 0);
    WindowScrollFadeFree(&other);
}

void TestScrollbarMotion() {
    TestSuite("scrollbar_motion");
    gFadeWin = new Window();
    VisibilityUsesDirectionSpecificCurvesAndDurations();
    EntranceFadesLinearlyWhilePositionEasesOut();
    AFadeEntranceDoesNotSlide();
    SlideMovesTowardTheNearestEdge();
    AReversalStartsFromTheCurrentProgress();
    MotionlessSnaps();
    FadeStateIsPerWindowAndSwept();
    WindowScrollFadeFree(gFadeWin);
    delete gFadeWin;
    gFadeWin = nullptr;
    HoverModeIsTheOneThatSlides();
    MotionBuildersAreImmutable();
    HandlePreservesTheSourceOperations();
    StyleBuildersAndPrepaintMatchTheSourceGeometry();
}
