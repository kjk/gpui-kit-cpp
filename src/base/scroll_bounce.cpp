#include "base/scroll_bounce.h"
#include "base/virtual_list.h"
#include "gpui/platform.h"

#include <math.h>

namespace gpui {

// A pause without packets that ends a phaseless gesture. Momentum arrives
// once a frame, so the same gap ScrollBounce already uses for suppression.
const double kOverscrollGestureGap = 0.25;
// Fraction of the text's speed the edge carries. Measured on NSScrollView,
// and WebKit's rubber-band amplitude.
const float kOverscrollCarry = 0.31f;
// A finger that sends nothing for this long before lifting has stopped.
const double kOverscrollStill = 0.05;
// The interval assumed for the first packet of a stream.
const float kOverscrollFrame = 1.f / 60.f;
// How far back the stream's speed is read. Packets carry no timestamp, so a
// frame that takes long hands over several at once.
const double kOverscrollSpeedSpan = 0.05;
// The most a packet's unused part can be and still be rounding. Far from
// its start an f32 offset cannot hold every fraction, so text that used a
// whole packet can report a hair more or less, which is not an edge.
const float kOverscrollRounding = 0.01f;

static const float kBounceTau = 6.2831853071795864769f;

static float BounceOmega(const ScrollBounceMotion& motion) {
    if (motion.responseMs <= 0) return 0;
    return kBounceTau / (motion.responseMs / 1000.f);
}

// The largest outward speed, at most `speed`, whose peak stays within `max`.
// The edge follows (position + speed * t) * e^(-wt).
static float LimitThrow(float position, float speed, float omega, float max) {
    auto peak = [&](float v) {
        if (v <= omega * position) return position;
        return v / omega * expf(omega * position / v - 1.f);
    };
    if (peak(speed) <= max) return speed;
    float low = 0;
    float high = speed;
    for (int i = 0; i < 24; i++) {
        float mid = (low + high) * .5f;
        if (peak(mid) <= max) {
            low = mid;
        } else {
            high = mid;
        }
    }
    return low;
}

ScrollBounceMotion ScrollBounceMotion::Default() {
    ScrollBounceMotion out;
    if (base::PlatScrollBounceTouch()) {
        // UIScrollView feel. These are not UIKit constants.
        out.tracking = 0.55f;
        out.responseMs = 524.f;
        out.maxStretch = 0;
        out.hasMaxStretch = false;
    }
    return out;
}

float ScrollBouncePhysics::Offset() const {
    if (!dragging) return position;
    float d = extent > 1.f ? extent : 1.f;
    float tracked = motion.tracking;
    float stretch = position * tracked / (1.f + tracked * fabsf(position) / d);
    if (!motion.hasMaxStretch) return stretch;
    float max = motion.maxStretch;
    if (!(max > 0)) return stretch;
    return max * tanhf(stretch / max);
}

void ScrollBouncePhysics::Begin(float viewportExtent) {
    float offset = Offset();
    // A displaced edge keeps the extent it was stretched under. Re-reading a
    // viewport that shrank mid-return could not place the finger on it.
    if (offset == 0 || extent <= 0) {
        extent = viewportExtent > 1.f ? viewportExtent : 1.f;
    }
    float stretch = offset;
    if (motion.hasMaxStretch && motion.maxStretch > 0) {
        float max = motion.maxStretch;
        float t = offset / max;
        if (t > 0.999f) t = 0.999f;
        if (t < -0.999f) t = -0.999f;
        stretch = max * atanhf(t);
    }
    float denom =
        motion.tracking * std::max(0.01f, 1.f - fabsf(stretch) / extent);
    position = stretch / denom;
    velocity = 0;
    dragging = true;
    suppressMomentum = false;
}

float ScrollBouncePhysics::Pull(float delta) {
    float previous = position;
    float next = previous + delta;
    if (previous != 0 && ((previous < 0) != (next < 0))) {
        position = 0;
        return next;
    }
    position = next;
    return 0;
}

void ScrollBouncePhysics::Release() {
    position = Offset();
    dragging = false;
    if (position != 0) suppressMomentum = true;
}

void ScrollBouncePhysics::LetGo(float vel) {
    position = Offset();
    dragging = false;
    float omega = BounceOmega(motion);
    if (omega <= 0) {
        position = 0;
        velocity = 0;
        return;
    }
    // Velocity back toward the content is dropped. The path never crosses
    // the boundary.
    float outward = position * vel >= 0 ? vel : 0;
    if (motion.hasMaxStretch && motion.maxStretch > 0) {
        float sign = outward < 0 ? -1.f : 1.f;
        outward = sign * LimitThrow(fabsf(position), fabsf(outward), omega,
                                    motion.maxStretch);
    }
    velocity = outward - omega * position;
}

void ScrollBouncePhysics::Reset() {
    ScrollBounceMotion keep = motion;
    position = 0;
    velocity = 0;
    dragging = false;
    suppressMomentum = false;
    extent = 0;
    motion = keep;
}

bool ScrollBouncePhysics::Step(float seconds) {
    if (dragging || (position == 0 && velocity == 0)) return false;
    float omega = BounceOmega(motion);
    if (omega <= 0) {
        position = 0;
        velocity = 0;
        return false;
    }
    float decay = expf(-omega * std::max(0.f, seconds));
    float c = velocity + omega * position;
    position = (position + c * seconds) * decay;
    velocity = (velocity - omega * c * seconds) * decay;
    if (fabsf(position) < .1f && fabsf(velocity) < 1.f) {
        position = 0;
        velocity = 0;
        return false;
    }
    return true;
}

void ScrollOverscroll::SetMotion(ScrollBounceMotion value) {
    physics.motion = value;
}

struct ScrollWheelGesture {
    ScrollOverscroll* owner = nullptr;
    Window* window = nullptr;
    bool pendingStart = false;

    ~ScrollWheelGesture() {
        if (owner) owner->wheelGesture = nullptr;
    }
};

ScrollOverscroll::~ScrollOverscroll() {
    DetachWheel();
    VecReset(moveDy);
    VecReset(moveAt);
}

void ScrollOverscroll::DetachWheel() {
    if (wheelGesture && wheelGesture->owner == this) {
        wheelGesture->owner = nullptr;
    }
    wheelGesture = nullptr;
}

void ScrollOverscroll::InterruptWheel(double now) {
    DetachWheel();
    wheelHeldAt = -1;
    if (!physics.IsDragging()) return;
    resting = false;
    physics.LetGo(0);
    spent = Offset() != 0;
    sampledAt = now;
    hasSampled = physics.IsMoving();
}

void ScrollOverscroll::TrackWheel(Window* win) {
    if (!win || wheelHeldAt < 0) {
        DetachWheel();
        return;
    }
    auto* gesture = AppGlobalEnsure<ScrollWheelGesture>(win->app);
    if (!gesture) return;
    if (physics.IsDragging()) gesture->pendingStart = false;
    if (gesture->owner == this) return;
    if (gesture->owner) {
        gesture->owner->InterruptWheel(TimeNow());
        AppRefreshWindows(win->app);
    }
    DetachWheel();
    wheelGesture = gesture;
    gesture->owner = this;
    gesture->window = win;
}

static bool WheelTerminal(TouchPhase phase) {
    return phase == TouchPhase::Ended || phase == TouchPhase::Cancelled;
}

ScrollWheelScope::ScrollWheelScope(Window* window,
                                   const ScrollWheelEvent& packet)
    : win(window), event(packet) {
    auto* gesture = AppGlobalEnsure<ScrollWheelGesture>(win->app);
    if (!gesture) return;
    if (gesture->window != win || !event.precise ||
        event.phase == TouchPhase::Started) {
        if (gesture->owner) {
            gesture->owner->InterruptWheel(TimeNow());
            AppRefreshWindows(win->app);
        }
        gesture->window = win;
        gesture->pendingStart =
            event.precise && event.phase == TouchPhase::Started;
    } else if (event.phase == TouchPhase::Moved && event.deltaX == 0 &&
               event.deltaY == 0) {
        gesture->pendingStart = false;
    }
}

ScrollWheelScope::~ScrollWheelScope() {
    auto* gesture = AppGlobalGet<ScrollWheelGesture>(win->app);
    if (!gesture || gesture->window != win) return;
    bool terminal = WheelTerminal(event.phase);
    if (terminal) gesture->pendingStart = false;
    ScrollOverscroll* owner = gesture->owner;
    if (!owner || !owner->physics.IsDragging()) return;
    bool zeroRest = event.phase == TouchPhase::Moved && event.deltaX == 0 &&
                    event.deltaY == 0 && owner->resting;
    if (terminal || zeroRest) {
        double now = TimeNow();
        // The listener that consumed the packet already applied its movement.
        // A skipped owner receives only the phase.
        if (owner->Packet(0, event.phase, owner->physics.extent, now, nullptr,
                          nullptr)) {
            AppInvalidate(win);
        }
        owner->wheelHeldAt = now;
    }
}

void ScrollWheelScope::TookPacket() {
    if (event.deltaX == 0 && event.deltaY == 0) return;
    ScrollWheelTakeStart(win, event.phase);
}

bool ScrollWheelTakeStart(Window* win, TouchPhase phase) {
    auto* gesture = win ? AppGlobalGet<ScrollWheelGesture>(win->app) : nullptr;
    if (!gesture || gesture->window != win || !gesture->pendingStart)
        return false;
    gesture->pendingStart = false;
    return phase != TouchPhase::Started;
}

static void OverscrollStartGesture(ScrollOverscroll* self) {
    self->spent = false;
    self->touched = false;
    self->velocity = 0;
    VecClear(self->moveDy);
    VecClear(self->moveAt);
}

// A pause starts a new gesture, unless a finger still holds the edge.
static void OverscrollFollow(ScrollOverscroll* self, double now) {
    bool inGesture =
        self->hasLastPacket && now - self->lastPacketAt < kOverscrollGestureGap;
    self->lastPacketAt = now;
    self->hasLastPacket = true;
    // A finger resting on the trackpad sends nothing, however long it
    // holds the edge; only its own Ended lets go. A pause ends the
    // other streams.
    if (!inGesture && !self->physics.IsDragging()) {
        OverscrollStartGesture(self);
        self->hasMoved = false;
    }
}

static void OverscrollSample(ScrollOverscroll* self, float dy, double now) {
    if (dy == 0) return;
    int n = len(self->moveDy);
    if (n > 0 && self->moveDy[n - 1] * dy < 0) {
        VecClear(self->moveDy);
        VecClear(self->moveAt);
    }
    VecAppend(self->moveDy, dy);
    VecAppend(self->moveAt, now);
    int start = 0;
    for (int i = len(self->moveAt) - 1; i >= 0; i--) {
        if (now - self->moveAt[i] > kOverscrollSpeedSpan) {
            start = i;
            break;
        }
    }
    while (start > 0 && len(self->moveAt) > 0) {
        VecRemoveAt(self->moveAt, 0);
        VecRemoveAt(self->moveDy, 0);
        start--;
    }
    if (len(self->moveAt) <= 0) return;
    float seconds = (float)(now - self->moveAt[0]);
    float sum = 0;
    if (seconds > 0 && len(self->moveDy) > 1) {
        for (int i = 1; i < len(self->moveDy); i++) sum += self->moveDy[i];
        self->velocity = sum / seconds;
    } else {
        for (int i = 0; i < len(self->moveDy); i++) sum += self->moveDy[i];
        self->velocity = sum / kOverscrollFrame;
    }
    self->movedAt = now;
    self->hasMoved = true;
}

bool ScrollOverscroll::Packet(float dy, gpui::TouchPhase phase, float extent,
                              double now, float (*scroll)(void*, float),
                              void* user) {
    float before = Offset();
    bool thrown = false;
    OverscrollFollow(this, now);
    OverscrollSample(this, dy, now);
    // The method TouchPhase hides the enum of the same name.
    if (phase != gpui::TouchPhase::Moved) touched = true;
    if (phase == gpui::TouchPhase::Started) {
        physics.Begin(extent);
        spent = false;
        resting = dy == 0;
    } else if (dy != 0) {
        resting = false;
    } else if (resting && physics.IsDragging()) {
        // A touch that lifts without moving: GPUI reports the cancel as a
        // move of nothing. Let go of the edge where it was held.
        resting = false;
        physics.LetGo(0);
        spent = Offset() != 0;
        if (spent) {
            sampledAt = now;
            hasSampled = true;
        }
        return physics.IsMoving();
    }
    if (physics.IsDragging()) {
        float rest = Offset() != 0 ? physics.Pull(dy) : dy;
        if (rest != 0 && scroll) {
            float unused = rest - scroll(user, rest);
            if (fabsf(unused) > kOverscrollRounding) physics.Pull(unused);
        }
        if (phase == gpui::TouchPhase::Ended ||
            phase == gpui::TouchPhase::Cancelled) {
            bool moving = hasMoved && now - movedAt < kOverscrollStill;
            // Only an edge held past its end carries the finger's speed.
            // Let go within the text, the momentum that follows scrolls
            // it, and throws the edge only if it runs into it.
            float speed = moving && Offset() != 0 ? velocity : 0;
            physics.LetGo(speed * kOverscrollCarry);
            thrown = true;
            spent = Offset() != 0;
        }
    } else if (spent || (base::PlatOverscrollPhaselessStops() && !touched)) {
        // Momentum after the edge answered scrolls the text back and does
        // not throw the edge again. A smooth-scrolling mouse stops at the
        // edge, as NSScrollView does.
        if (scroll) scroll(user, dy);
    } else if (scroll) {
        float unused = dy - scroll(user, dy);
        if (fabsf(unused) > kOverscrollRounding) {
            physics.LetGo(velocity * kOverscrollCarry);
            thrown = true;
            spent = true;
        }
    }
    bool changed = (thrown && physics.IsMoving()) || Offset() != before;
    if (thrown || (changed && !hasSampled)) {
        sampledAt = now;
        hasSampled = true;
    }
    return changed;
}

void ScrollOverscroll::TouchPhase(gpui::TouchPhase phase, double now) {
    OverscrollFollow(this, now);
    if (phase != gpui::TouchPhase::Moved) {
        touched = true;
    }
}

bool ScrollOverscroll::Step(double now) {
    float elapsed = 0;
    if (hasSampled) elapsed = (float)(now - sampledAt);
    sampledAt = now;
    hasSampled = true;
    bool moving = physics.Step(elapsed);
    if (!moving) hasSampled = false;
    return moving;
}

void ScrollOverscroll::Reset() {
    DetachWheel();
    ScrollBounceMotion keep = physics.motion;
    physics.Reset();
    physics.motion = keep;
    sampledAt = 0;
    lastPacketAt = 0;
    movedAt = 0;
    wheelHeldAt = -1;
    velocity = 0;
    VecClear(moveDy);
    VecClear(moveAt);
    hasSampled = false;
    hasLastPacket = false;
    hasMoved = false;
    resting = false;
    spent = false;
    touched = false;
}

bool ScrollOverscroll::HoldsWheel(gpui::TouchPhase phase, double now) const {
    return phase != gpui::TouchPhase::Started && wheelHeldAt >= 0 &&
           (physics.IsDragging() || now - wheelHeldAt < kOverscrollGestureGap);
}

void ScrollOverscroll::HoldWheel(bool moved, gpui::TouchPhase phase,
                                 double now) {
    wheelHeldAt = (moved || HoldsWheel(phase, now)) ? now : -1;
}

static Bounds PositiveViewport(void* user) {
    PositiveScroll* s = (PositiveScroll*)user;
    float h = s && s->viewport ? *s->viewport : 0;
    return Bounds{0, 0, 0, h};
}

static Point PositiveOffset(void* user) {
    PositiveScroll* s = (PositiveScroll*)user;
    float x = s && s->offsetX ? *s->offsetX : 0;
    float y = s && s->offset ? *s->offset : 0;
    return Point{-x, -y};
}

static void PositiveSetOffset(void* user, Point value) {
    PositiveScroll* s = (PositiveScroll*)user;
    if (!s || !s->offset) return;
    float max = 0;
    if (s->content && s->viewport) {
        max = *s->content - *s->viewport;
        if (max < 0) max = 0;
    }
    float y = -value.y;
    if (y < 0) y = 0;
    if (y > max) y = max;
    *s->offset = y;
}

static Size PositiveContent(void* user) {
    PositiveScroll* s = (PositiveScroll*)user;
    float h = s && s->content ? *s->content : 0;
    return Size{0, h};
}

ScrollbarHandle PositiveScrollHandle(PositiveScroll* slot) {
    ScrollbarHandle out;
    if (!slot) return out;
    out.user = slot;
    out.viewportBounds = PositiveViewport;
    out.offset = PositiveOffset;
    out.setOffset = PositiveSetOffset;
    out.contentSize = PositiveContent;
    return out;
}

static Bounds VirtualViewport(void* user) {
    auto* h = (VirtualListScrollHandle*)user;
    return Bounds{0, 0, 0, h ? h->viewport : 0};
}

static Point VirtualOffset(void* user) {
    auto* h = (VirtualListScrollHandle*)user;
    return Point{0, h ? -h->offset : 0};
}

static void VirtualSetOffset(void* user, Point value) {
    auto* h = (VirtualListScrollHandle*)user;
    if (!h) return;
    float max = h->contentSize - h->viewport;
    if (max < 0) max = 0;
    float y = -value.y;
    if (y < 0) y = 0;
    if (y > max) y = max;
    h->offset = y;
    h->pending = false;
}

static Size VirtualContent(void* user) {
    auto* h = (VirtualListScrollHandle*)user;
    return Size{0, h ? h->contentSize : 0};
}

ScrollbarHandle VirtualListScrollbar(VirtualListScrollHandle* handle) {
    ScrollbarHandle out;
    if (!handle) return out;
    out.user = handle;
    out.viewportBounds = VirtualViewport;
    out.offset = VirtualOffset;
    out.setOffset = VirtualSetOffset;
    out.contentSize = VirtualContent;
    return out;
}

bool ScrollBounce::EnabledByDefault() {
    return base::PlatScrollBounce();
}

ScrollBounce* ScrollBounce::New(Ctx* cx, Str id, El* child) {
    ScrollBounce* out = ArenaNew<ScrollBounce>(cx->a);
    out->cx = cx;
    out->id = id;
    out->child = child;
    out->enabled = base::PlatScrollBounce();
    return out;
}

ScrollBounce* ScrollBounce::New(Ctx* cx, Str id, ScrollbarHandle handle,
                                El* child) {
    ScrollBounce* out = New(cx, id, child);
    out->handle = handle;
    out->scrollWheel = true;
    return out;
}

ScrollBounce* ScrollBounce::Enabled(bool value) {
    enabled = value;
    return this;
}

ScrollBounce* ScrollBounce::ScrollWheel(bool value) {
    scrollWheel = value;
    return this;
}

ScrollBounce* ScrollBounce::Motion(ScrollBounceMotion value) {
    motion = value;
    return this;
}

ScrollBounce* ScrollBounce::OnScroll(Listener listener) {
    onScroll = listener;
    return this;
}

ScrollBounce* ScrollBounce::Measure(PositiveScroll* slot) {
    laidOut = slot;
    return this;
}

void ScrollBounceSuppression::Release(ScrollBouncePhysics* physics,
                                      bool fromRest) {
    physics->Release();
    float offset = physics->Offset();
    direction = fromRest && physics->suppressMomentum
                    ? (offset > 0 ? 1.f : (offset < 0 ? -1.f : 0.f))
                    : 0.f;
}

bool ScrollBounceSuppression::Lifts(double now, float deltaY) {
    bool paused = lastWheelAt >= 0 && now - lastWheelAt >= kMomentumGapSeconds;
    lastWheelAt = now;
    bool reversed =
        direction != 0 && deltaY != 0 && (deltaY > 0 ? 1.f : -1.f) != direction;
    return paused || reversed;
}

bool ScrollBounceCatch::Observe(TouchPhase phase, float deltaY) {
    if (phase == TouchPhase::Started) {
        tracking = deltaY == 0;
        distance = 0;
    } else if (tracking) {
        distance += fabsf(deltaY);
        if (distance > kCatchDragSlop) {
            tracking = false;
        }
    }
    if (phase != TouchPhase::Ended && phase != TouchPhase::Cancelled) {
        return false;
    }
    bool shortCatch = tracking;
    tracking = false;
    return shortCatch && phase == TouchPhase::Ended;
}

static float HandleMax(const ScrollbarHandle& handle) {
    if (!handle.IsValid()) return 0;
    float max = handle.ContentSize().h - handle.ViewportBounds().h;
    return max > 0 ? max : 0;
}

struct OwnedScroll {
    ScrollbarHandle handle;
    float max = 0;
};

static float OwnedScrollBy(void* user, float dy) {
    OwnedScroll* a = (OwnedScroll*)user;
    Point before = a->handle.Offset();
    // Only a clamp leaves unused input. At a large offset, subtracting the
    // stored positions drops a fraction even when the request is in range,
    // and Overscroll then reads that residue as an edge.
    float requested = before.y + dy;
    float y = requested;
    if (y < -a->max) y = -a->max;
    if (y > 0) y = 0;
    Point next = before;
    next.y = y;
    a->handle.SetOffset(next);
    if (y == requested) return dy;
    return next.y - before.y;
}

struct ScrollBounceState {
    ScrollBouncePhysics physics;
    ScrollOverscroll overscroll;
    ScrollBounceCatch shortDrag;
    ScrollBounceSuppression suppression;
    OngoingScroll wheelLock;
    double sampledAt = 0;
    float paintOffset = 0;
    Listener onScroll = {};
    ScrollbarHandle handle = {};
    PositiveScroll* laidOut = nullptr;
    Window* win = nullptr;
    bool scrollWheel = true;
    bool enabled = false;
    // The wrapped scroll box, once layout has named it. A wheel over a
    // deeper scroller belongs to that scroller.
    int scrollId = 0;

    static void CaptureOwnedWheel(ScrollBounceState* self, Ctx* cx,
                                  const ScrollWheelEvent* ev);
    static void OnWheel(ScrollBounceState* self, Ctx* cx,
                        const ScrollWheelEvent* ev);
    static void OnOwnedWheel(ScrollBounceState* self, Ctx* cx,
                             const ScrollWheelEvent* ev);
};

static void ApplyContentShift(El* scrollBox, float offset) {
    if (!scrollBox || offset == 0) return;
    // Shift the rows, not the scroll box. The scrollbar is painted from the
    // box's own bounds, so it stays put while the content stretches.
    for (El* c = scrollBox->first; c; c = c->next) {
        c->PaintOffset(c->paintDx, c->paintDy + offset);
    }
}

static void BounceAfterChild(PaintCtx*, El* wrap, void* user) {
    ScrollBounceState* s = (ScrollBounceState*)user;
    if (!s) return;
    El* box = wrap ? wrap->first : nullptr;
    s->scrollId = box ? box->scrollId : 0;
    if (s->laidOut && box) {
        if (s->laidOut->viewport && box->h > 0) {
            *s->laidOut->viewport = box->h;
        }
        if (s->laidOut->measureContent && s->laidOut->content) {
            *s->laidOut->content = box->contentH;
        }
    }
    if (!s->scrollWheel) {
        ApplyContentShift(box, s->paintOffset);
        return;
    }
    if (HandleMax(s->handle) <= 0) {
        bool displaced = s->overscroll.Offset() != 0;
        s->overscroll.Reset();
        s->paintOffset = 0;
        if (displaced && s->win) AppRequestAnim(s->win, true);
    }
    ApplyContentShift(box, s->paintOffset);
}

bool ScrollWheelHasRoom(double offset, double max, float delta) {
    return max > 0 &&
           ((delta < 0 && offset < max) || (delta > 0 && offset > 0));
}

bool ScrollRectTakesVerticalWheel(const ScrollRect& s,
                                  const ScrollWheelEvent& event) {
    if ((!s.onScroll.IsValid() && !s.input) ||
        s.virtualListWheelAxis == ScrollWheelAxis::Horizontal ||
        (s.maskAxes != 0 && !(s.maskAxes & 2)) ||
        fabsf(event.deltaX) > fabsf(event.deltaY)) {
        return false;
    }
    float viewport = s.viewportH > 0 ? s.viewportH : s.bounds.h;
    if (s.input && s.input->overscroll && s.input->scrollBounce &&
        event.precise &&
        (s.input->overscroll->Offset() != 0 ||
         s.input->overscroll->HoldsWheel(event.phase, TimeNow()))) {
        return s.contentH > viewport;
    }
    return ScrollWheelHasRoom(s.scrollY, s.contentH - viewport, event.deltaY);
}

static bool BounceTakesWheel(const ScrollOverscroll& over, float offset,
                             float max, bool bounces, bool mayStretch,
                             const ScrollWheelEvent& event, double now) {
    if (max <= 0) return false;
    if (bounces && (over.Offset() != 0 || over.HoldsWheel(event.phase, now))) {
        return true;
    }
    return fabsf(event.deltaY) >= fabsf(event.deltaX) &&
           (ScrollWheelHasRoom(offset, max, event.deltaY) ||
            (bounces && mayStretch));
}

bool ScrollBounceOwnedWheel(ScrollOverscroll* over, OngoingScroll* lock,
                            ScrollbarHandle handle, bool enabled,
                            const ScrollWheelEvent* ev, Ctx* cx,
                            Listener onScroll, bool mayStretch) {
    if (!over || !ev || !cx) return false;
    float max = HandleMax(handle);
    if (max <= 0) {
        over->Reset();
        return false;
    }
    double now = TimeNow();
    float before = handle.Offset().y;
    bool bounces = enabled && ev->precise && !MotionReduced(cx->app);
    if (!BounceTakesWheel(*over, -before, max, bounces, mayStretch, *ev, now)) {
        over->TouchPhase(ev->phase, now);
        return false;
    }
    Bounds view = handle.ViewportBounds();
    Point delta = WheelPixels(*ev, view.w, view.h);
    bool start = (delta.x != 0 || delta.y != 0) &&
                 ScrollWheelTakeStart(cx->win, ev->phase);
    if (start && lock && ev->precise) lock->Filter(&delta, TouchPhase::Started);
    if (lock && ev->precise) lock->Filter(&delta, ev->phase);
    if (fabsf(delta.x) > fabsf(delta.y) && !WheelTerminal(ev->phase)) {
        // The caller keeps this packet. Its phase still marks the stream,
        // so a swipe that starts sideways and turns vertical can bounce.
        over->TouchPhase(ev->phase, now);
        return false;
    }
    bool changed = false;
    if (!bounces) {
        bool displaced = over->Offset() != 0;
        over->Reset();
        Point next = handle.Offset();
        float y = before + delta.y;
        if (y < -max) y = -max;
        if (y > 0) y = 0;
        next.y = y;
        handle.SetOffset(next);
        changed = displaced;
    } else if (ev->phase == TouchPhase::Started && delta.y == 0 &&
               over->Offset() == 0) {
        over->Reset();
    } else {
        float extent = handle.ViewportBounds().h;
        if (extent < 1.f) extent = 1.f;
        OwnedScroll apply;
        apply.handle = handle;
        apply.max = max;
        if (start) {
            over->Packet(0, TouchPhase::Started, extent, now, nullptr, nullptr);
        }
        changed = over->Packet(delta.y, ev->phase, extent, now, OwnedScrollBy,
                               &apply);
        over->HoldWheel(delta.y != 0 || over->physics.IsDragging(), ev->phase,
                        now);
        over->TrackWheel(cx->win);
    }
    bool scrolled = handle.Offset().y != before;
    const_cast<ScrollWheelEvent*>(ev)->propagate = false;
    if ((changed || scrolled) && cx->win) AppInvalidate(cx->win);
    if (scrolled && onScroll.IsValid()) {
        Point offset = handle.Offset();
        ScrollEvent se;
        se.offsetY = -offset.y;
        se.offsetX = -offset.x;
        ListenerCall(cx->app, cx->win, onScroll, &se);
    }
    return true;
}

float ScrollBounceOwnedOffset(ScrollOverscroll* over, Window* win, bool enabled,
                              float maxExtent) {
    if (!over) return 0;
    if (!enabled || MotionReduced(win ? win->app : nullptr) || maxExtent <= 0) {
        bool was = over->Offset() != 0;
        over->Reset();
        if (was && win) AppRequestAnim(win, true);
        return 0;
    }
    if (over->Step(TimeNow()) && win) AppRequestAnim(win, true);
    return over->Offset();
}

// Scroll rects are recorded parent first. The same handle can be registered
// inside its bounce, so that box is excluded when looking for another owner.
static bool NearbyVerticalScroll(Window* win, int selfId, const void* key,
                                 const ScrollWheelEvent& event, bool around) {
    if (!win || selfId == 0) return false;
    const auto& scrolls = win->paint.scrolls;
    int own = 0;
    while (own < len(scrolls) && scrolls[own].id != selfId) own++;
    if (own == len(scrolls)) return false;
    const Bounds& ownBounds = scrolls[own].bounds;
    int start = around ? 0 : own + 1;
    int end = around ? own : len(scrolls);
    for (int i = start; i < end; i++) {
        const ScrollRect& s = scrolls[i];
        if ((s.virtualListScrollKey && s.virtualListScrollKey == key) ||
            !s.bounds.Contains({event.x, event.y})) {
            continue;
        }
        Bounds inner = around ? ownBounds : s.bounds;
        Bounds outer = around ? s.bounds : ownBounds;
        bool inside = inner.x + 0.5f >= outer.x && inner.y + 0.5f >= outer.y &&
                      inner.Right() <= outer.Right() + 0.5f &&
                      inner.Bottom() <= outer.Bottom() + 0.5f;
        if (inside && ScrollRectTakesVerticalWheel(s, event)) return true;
    }
    return false;
}

void ScrollBounceState::CaptureOwnedWheel(ScrollBounceState* self, Ctx* cx,
                                          const ScrollWheelEvent* ev) {
    double now = TimeNow();
    if (ev->phase == TouchPhase::Started) self->overscroll.wheelHeldAt = -1;
    bool enabled = self->enabled && ev->precise && !MotionReduced(cx->app);
    bool held = enabled && self->overscroll.HoldsWheel(ev->phase, now);
    if (ev->bounceHeld && !held) return;
    bool mayStretch = !ev->bounceOwner.IsValid() &&
                      !NearbyVerticalScroll(cx->win, self->scrollId,
                                            self->handle.user, *ev, true);
    if (BounceTakesWheel(self->overscroll, -self->handle.Offset().y,
                         HandleMax(self->handle), enabled, mayStretch, *ev,
                         now)) {
        const_cast<ScrollWheelEvent*>(ev)->bounceOwner = cx->self;
        const_cast<ScrollWheelEvent*>(ev)->bounceHeld = held;
    }
}

void ScrollBounceState::OnOwnedWheel(ScrollBounceState* self, Ctx* cx,
                                     const ScrollWheelEvent* ev) {
    if (!self || !ev) return;
    if (ev->bounceOwner != cx->self ||
        (!ev->bounceHeld &&
         NearbyVerticalScroll(cx->win, self->scrollId, self->handle.user, *ev,
                              false))) {
        return;
    }
    float before = self->handle.Offset().y;
    ScrollBounceOwnedWheel(&self->overscroll, &self->wheelLock, self->handle,
                           self->enabled, ev, cx, self->onScroll);
    // The bounce stops the wheel, so the bar never sees the event. Note the
    // area that moved, and keep this frame's scroll rect in step so a later
    // wheel in the same frame can chain once this area is at its end.
    float after = self->handle.Offset().y;
    if (after != before && cx->win && self->scrollId != 0) {
        WindowScrollNoteUser(cx->win, self->scrollId);
        for (int i = 0; i < len(cx->win->paint.scrolls); i++) {
            ScrollRect& s = cx->win->paint.scrolls[i];
            if (s.id == self->scrollId) {
                s.scrollY = -after;
            }
        }
    }
}

void ScrollBounceState::OnWheel(ScrollBounceState* self, Ctx* cx,
                                const ScrollWheelEvent* ev) {
    if (!self || !ev || !cx || !cx->win) {
        return;
    }
    Point delta = {ev->deltaX, ev->deltaY};
    if (ev->precise) {
        self->wheelLock.Filter(&delta, ev->phase);
    }
    if (delta.x != 0 && delta.y != 0) {
        if (fabsf(delta.x) > fabsf(delta.y)) {
            return;
        }
        delta.x = 0;
    }
    if (fabsf(delta.x) > fabsf(delta.y)) {
        return;
    }
    bool ended =
        ev->phase == TouchPhase::Ended || ev->phase == TouchPhase::Cancelled;
    Window* win = cx->win;
    ScrollRect* box = nullptr;
    for (int i = len(win->paint.scrolls) - 1; i >= 0; i--) {
        ScrollRect& s = win->paint.scrolls[i];
        if (s.onScroll.IsValid() && s.bounds.Contains({ev->x, ev->y}) &&
            s.contentH > s.bounds.h + 1.f) {
            box = &s;
            break;
        }
    }
    float viewH = box ? box->bounds.h : 1.f;
    if (ev->phase == TouchPhase::Started) {
        self->physics.Begin(viewH);
    }
    // A short catch suppresses the momentum after it. The Ended packet
    // itself may still cross an edge, so the suppression is set once this
    // packet is handled; only momentum packets after it are dropped.
    bool suppressShortDragMomentum = self->shortDrag
                                         .Observe(ev->phase, delta.y);
    if (self->suppression.Lifts(TimeNow(), delta.y)) {
        self->physics.suppressMomentum = false;
    }
    if (self->physics.suppressMomentum) {
        const_cast<ScrollWheelEvent*>(ev)->propagate = false;
        return;
    }
    bool changed = false;
    bool scrolled = false;
    if (self->physics.Offset() != 0) {
        // Outside a gesture (a phaseless wheel once suppression lifts) a
        // packet grabs the returning edge and lets it go again, as it
        // would at rest.
        bool fromRest = !self->physics.dragging;
        if (fromRest) {
            self->physics.Begin(viewH);
        }
        float remainder = self->physics.Pull(delta.y);
        if (remainder != 0 &&
            WindowScrollApply(win, ev->x, ev->y, 0, remainder)) {
            scrolled = true;
        }
        if (ended || fromRest) {
            self->suppression.Release(&self->physics, fromRest);
        }
        changed = true;
        const_cast<ScrollWheelEvent*>(ev)->propagate = false;
    } else if (box && ev->precise) {
        float maxOff = box->contentH - box->bounds.h;
        if (maxOff < 0) {
            maxOff = 0;
        }
        bool atTop = box->scrollY <= 0 && delta.y > 0;
        bool atBot = box->scrollY >= maxOff && delta.y < 0;
        if (atTop || atBot) {
            bool dragging = self->physics.dragging;
            if (!dragging) {
                self->physics.Begin(viewH);
            }
            self->physics.Pull(delta.y);
            if (!dragging || ended) {
                self->suppression.Release(&self->physics, !dragging);
            }
            changed = true;
            const_cast<ScrollWheelEvent*>(ev)->propagate = false;
        }
    }
    if (ended && !changed) {
        self->physics.Release();
    }
    if (suppressShortDragMomentum) {
        self->physics.suppressMomentum = true;
        self->suppression.direction = 0;
    }
    self->sampledAt = TimeNow();
    if (changed && cx->win) {
        AppInvalidate(cx->win);
    }
    if (scrolled && self->onScroll.IsValid()) {
        ListenerCall(cx->app, cx->win, self->onScroll, ev);
    }
}

El* ScrollBounce::IntoEl() {
    if (!child) {
        return Div(cx->a)->PathClick(id);
    }
    // Child-owned mode with the bounce off is just the child. The owned
    // wheel still scrolls, and only skips the stretch.
    if (!scrollWheel && (!enabled || MotionReduced(cx->app))) {
        return Div(cx->a)->PathClick(id)->Child(child);
    }
    Entity<ScrollBounceState> st =
        ElementStateEntity<ScrollBounceState>(cx, id, StrL("ScrollBounce"));
    ScrollBounceState* s = st.Get(cx);
    float offset = 0;
    if (s) {
        s->physics.motion = motion;
        s->overscroll.SetMotion(motion);
        s->onScroll = onScroll;
        s->handle = handle;
        s->laidOut = laidOut;
        s->win = cx->win;
        s->scrollWheel = scrollWheel;
        s->enabled = enabled;
        if (!enabled || MotionReduced(cx->app)) {
            s->overscroll.Reset();
            s->physics.Reset();
            s->physics.motion = motion;
            s->overscroll.SetMotion(motion);
        }
        double now = TimeNow();
        if (scrollWheel) {
            if (HandleMax(handle) <= 0) s->overscroll.Reset();
            if (s->overscroll.Step(now) && cx->win) {
                AppRequestAnim(cx->win, true);
            }
            offset =
                enabled && !MotionReduced(cx->app) ? s->overscroll.Offset() : 0;
        } else {
            float dt = s->sampledAt > 0 ? (float)(now - s->sampledAt) : 0;
            s->sampledAt = now;
            if (s->physics.Step(dt) && cx->win) {
                AppRequestAnim(cx->win, true);
            }
            offset = s->physics.Offset();
        }
        s->paintOffset = offset;
    }
    if (child->style.overflowX == Overflow::Scroll ||
        child->style.overflowY == Overflow::Scroll) {
        child->revealFocus = true;
    }
    El* wrap = Div(cx->a)->PathClick(id)->ClipY();
    if (s) {
        wrap->prePaint = BounceAfterChild;
        wrap->customUser = s;
        wrap->OnScrollWheel(ListenTo(st, scrollWheel
                                             ? &ScrollBounceState::OnOwnedWheel
                                             : &ScrollBounceState::OnWheel));
        if (scrollWheel) {
            wrap->CaptureScrollWheel(
                ListenTo(st, &ScrollBounceState::CaptureOwnedWheel));
        }
    }
    return wrap->Child(child);
}

} // namespace gpui
