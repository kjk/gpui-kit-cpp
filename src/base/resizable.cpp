#include "base/resizable.h"
#include "base/theme.h"

#include <math.h>

namespace gpui {

Rgba ResizableHandleColor(const base_theme::Theme& theme, bool active) {
    if (active) {
        return theme.resizable.hasActiveHandle ? theme.resizable.activeHandle
                                               : theme.tokens.colors.ring;
    }
    return theme.resizable.hasHandle ? theme.resizable.handle
                                     : theme.tokens.colors.border;
}

template <typename T>
static void ResizableVecRemove(Vec<T>* values, int ix) {
    if (!values || ix < 0 || ix >= len(values)) return;
    if (ix + 1 < len(values)) {
        memmove(values->els + ix, values->els + ix + 1,
                (size_t)(len(values) - ix - 1) * sizeof(T));
    }
    values->len--;
    values->els[len(values)] = T{};
}

static float PanelMin(const float* mins, int ix) {
    return mins ? mins[ix] : kResizablePanelMinSize;
}

static float PanelMax(const float* maxs, int ix) {
    // Rust's range ends at Pixels::MAX when a panel names no ceiling.
    return maxs ? maxs[ix] : 1e9f;
}

static bool PanelHidden(const bool* shown, int ix) {
    return shown && !shown[ix];
}

// transfer_size: move up to `delta` into `receiver`, no further than its own
// maximum, from `count` donors starting at `first` and stepping by `step`.
// The first donor borders the dragged handle; a fixed panel gives only from
// there. Answers how much moved.
static float ResizableTransferSize(float* sizes, const float* mins,
                                   const float* maxs, const bool* fixed,
                                   const bool* shown, int receiver, int first,
                                   int step, int count, float delta) {
    float capacity = PanelMax(maxs, receiver) - sizes[receiver];
    if (capacity < 0) {
        capacity = 0;
    }
    float remaining = delta < capacity ? delta : capacity;
    float moved = 0;
    for (int index = 0; index < count; index++) {
        if (remaining == 0) {
            break;
        }
        int donor = first + index * step;
        // A fixed panel can shrink only if it borders the dragged handle.
        if (PanelHidden(shown, donor) ||
            (fixed && fixed[donor] && index != 0)) {
            continue;
        }
        float spare = sizes[donor] - PanelMin(mins, donor);
        if (spare < 0) {
            spare = 0;
        }
        float amount = remaining < spare ? remaining : spare;
        sizes[donor] -= amount;
        sizes[receiver] += amount;
        remaining -= amount;
        moved += amount;
    }
    return moved;
}

bool ResizablePanelResize(float* sizes, const float* mins, const float* maxs,
                          int n, int ix, float size, const bool* fixed,
                          const bool* shown) {
    if (ix < 0 || ix >= n || PanelHidden(shown, ix)) {
        return false;
    }
    int next = -1;
    for (int i = ix + 1; i < n && next < 0; i++) {
        if (!PanelHidden(shown, i)) {
            next = i;
        }
    }
    if (next < 0) {
        return false;
    }
    float delta = size - sizes[ix];
    if (delta == 0) {
        return false;
    }
    // The donors in Rust's order: `next..len` when growing, `(0..=ix).rev()`
    // when shrinking. Hidden ones stay in the walk so the first donor is
    // always the panel bordering the handle. Space only moves, so the sizes
    // changed exactly when some of it did.
    float moved;
    if (delta > 0) {
        moved = ResizableTransferSize(sizes, mins, maxs, fixed, shown, ix, next,
                                      1, n - next, delta);
    } else {
        moved = ResizableTransferSize(sizes, mins, maxs, fixed, shown, next, ix,
                                      -1, ix + 1, -delta);
    }
    return moved > 0;
}

static void FitResizableToContainer(float* sizes, int n, float containerSize,
                                    const bool* fixed, const bool* shown,
                                    bool shrinkOnly) {
    if (containerSize <= 0) {
        return;
    }
    // Fixed panels keep their size. The others share what is left in the
    // proportions they had. A container too small for the fixed panels, or a
    // group with no flexible panel, leaves every size alone so those
    // proportions are still there when it grows.
    float fixedSize = 0;
    float total = 0;
    for (int i = 0; i < n; i++) {
        if (PanelHidden(shown, i)) {
            continue;
        }
        if (fixed && fixed[i]) {
            fixedSize += sizes[i];
        } else {
            total += sizes[i];
        }
    }
    if (!(total > 0.f) || !isfinite(total)) {
        return;
    }
    float available = containerSize - fixedSize;
    if (available <= 0.f || (shrinkOnly && total <= available)) {
        return;
    }
    for (int i = 0; i < n; i++) {
        if (PanelHidden(shown, i) || (fixed && fixed[i])) {
            continue;
        }
        sizes[i] = available * (sizes[i] / total);
    }
}

void ResizableAdjustToContainer(float* sizes, int n, float containerSize,
                                const bool* fixed, const bool* shown) {
    FitResizableToContainer(sizes, n, containerSize, fixed, shown, false);
}

// The name a resize drag goes by, which is `DragPanel` in Rust.
static const Str kResizeDrag = StrL("resizable-handle");

float ResizablePanelSize(const ResizableState* s, int ix, float declared) {
    if (!s || ix < 0 || ix >= len(s->sizes) || s->sizes[ix] <= 0) {
        return declared;
    }
    return s->sizes[ix];
}

static void ForgetShownPanelPreferences(ResizableState* state) {
    // An explicit resizing operation replaces the current split. Still
    // hidden panels keep the size they had before they were hidden.
    for (int i = 0; i < len(state->preferred); i++) {
        if (i >= len(state->shown) || state->shown[i]) {
            state->preferred[i] = 0;
            if (i < len(state->measurement)) state->measurement[i] = {};
        }
    }
}

static float ResizeBasis(const ResizableState& state, int ix, bool hidden) {
    if (hidden && ix < len(state.measurement)) {
        float measured = state.measurement[ix].size;
        if (measured > 0) return measured;
    }
    return state.sizes[ix];
}

static bool ResizeAtHandle(ResizableState* state, int ix, float size,
                           bool hidden) {
    int count = len(state->sizes);
    const bool* fixed = len(state->fixed) == count ? state->fixed.els : nullptr;
    const bool* shown = len(state->shown) == count ? state->shown.els : nullptr;
    if (!hidden) {
        bool moved = ResizablePanelResize(state->sizes.els, state->mins.els,
                                          state->maxs.els, count, ix, size,
                                          fixed, shown);
        if (moved) ForgetShownPanelPreferences(state);
        return moved;
    }

    Vec<float> next;
    if (!VecResize(next, count)) return false;
    for (int i = 0; i < count; i++) {
        next[i] = PanelHidden(shown, i) ? 0 : ResizeBasis(*state, i, true);
    }
    ResizablePanelResize(next.els, state->mins.els, state->maxs.els, count, ix,
                         size, fixed, shown);
    if (memcmp(next.els, state->sizes.els, (size_t)count * sizeof(float)) == 0)
        return false;

    for (int i = 0; i < count; i++) {
        if (PanelHidden(shown, i)) continue;
        float preference = next[i];
        if (i < len(state->measurement)) {
            auto& measure = state->measurement[i];
            if (measure.preference > 0) {
                preference =
                    std::max(state->mins[i],
                             measure.preference + next[i] - measure.size);
            }
            measure.draggedSize = next[i];
            measure.draggedPreference = preference;
            measure.hasDrag = true;
        }
        state->preferred[i] = preference;
    }
    state->sizes = std::move(next);
    return true;
}

static bool HasHiddenResizablePanels(const ResizableState& state) {
    for (bool visible : state.shown) {
        if (!visible) return true;
    }
    return false;
}

static void RememberShownPanelPreferences(ResizableState* state) {
    for (int i = 0; i < len(state->sizes); i++) {
        if (state->shown[i] && state->preferred[i] == 0.f) {
            float current = state->sizes[i];
            state->preferred[i] = current > 0.f ? current : kAuto;
        }
    }
}

void ResizableState::LayoutSizes(Vec<float>* out) const {
    VecClear(*out);
    if (!VecResize(*out, len(sizes))) return;
    bool hidden = HasHiddenResizablePanels(*this);
    for (int i = 0; i < len(sizes); i++) {
        float saved = hidden && i < len(preferred) ? preferred[i] : 0.f;
        (*out)[i] = saved > 0.f ? saved : sizes[i];
    }
}

void ResizableState::OnHandleDown(ResizableState* self, Ctx* cx,
                                  const MouseDownEvent* ev, int64_t ix) {
    if (ev->button != MouseButton::Left) {
        return;
    }
    self->dragging = (int)ix;
    self->dragStarted = false;
    (void)cx;
}

void ResizableState::OnHandleDrag(ResizableState* self, Ctx* cx,
                                  const DragMoveEvent* ev) {
    int ix = self->dragging;
    if (ix < 0 || ix >= len(self->sizes) ||
        !StrEq(ev->drag.kind, kResizeDrag) || !cx->win ||
        !cx->win->activeDrag.IsValid() || !cx->win->pressedMoved) {
        return;
    }
    // The move that crosses the threshold also supplies the first size.
    self->dragStarted = true;
    // Where the boundary now is, in the group's own coordinates: the size the
    // visible panels before it take up plus what the pointer has moved to. A
    // hidden panel is not on the boundary and neither gives nor takes space.
    const bool* shown =
        len(self->shown) == len(self->sizes) ? self->shown.els : nullptr;
    bool hidden = HasHiddenResizablePanels(*self);
    float before = 0;
    for (int i = 0; i < ix; i++) {
        if (!shown || shown[i]) {
            before += ResizeBasis(*self, i, hidden);
        }
    }
    bool horiz = AxisIsHorizontal(self->axis);
    float pt =
        horiz ? ev->event.x - self->bounds.x : ev->event.y - self->bounds.y;
    float want = pt - before;
    if (!ResizeAtHandle(self, ix, want, hidden)) {
        return;
    }
    Notify(cx);
}

void ResizableState::OnHandleUp(ResizableState* self, Ctx* cx,
                                const MouseUpEvent*) {
    if (self->dragging < 0) {
        return;
    }
    bool resized = self->IsResizing();
    self->dragging = -1;
    self->dragStarted = false;
    // The complete panel-size slice, once the boundary has settled.
    if (resized && self->onResized.IsValid()) {
        ResizablePanelEvent ev = {self->sizes.els, len(self->sizes)};
        ListenerCall(cx->app, cx->win, self->onResized, &ev);
    }
    Notify(cx);
}

int ResizableState::PreviousVisiblePanel(int ix) const {
    for (int i = (ix < len(sizes) ? ix : len(sizes)) - 1; i >= 0; i--) {
        if (i >= len(shown) || shown[i]) return i;
    }
    return -1;
}

int ResizableState::NextVisiblePanel(int ix) const {
    for (int i = ix + 1; i < len(sizes); i++) {
        if (i >= len(shown) || shown[i]) return i;
    }
    return -1;
}

void ResizableState::AdoptInitialSizes(const bool* visible,
                                       const float* declared, int n) {
    while (len(everShown) < len(sizes)) VecAppend(everShown, false);
    while (len(held) < len(sizes)) VecAppend(held, false);
    while (len(preferred) < len(sizes)) VecAppend(preferred, 0.f);
    for (int i = 0; i < n && i < len(sizes); i++) {
        if (!visible[i] || everShown[i]) {
            continue;
        }
        everShown[i] = true;
        if (i < len(shown) && !shown[i] && declared[i] > 0) {
            preferred[i] = std::max(std::min(declared[i], maxs[i]), mins[i]);
            held[i] = true;
        }
    }
}

bool ResizableState::SyncPanelVisibility(const bool* visible, int n) {
    while (len(shown) < len(sizes)) VecAppend(shown, true);
    while (len(preferred) < len(sizes)) VecAppend(preferred, 0.f);
    bool changed = false;
    bool revealed = false;
    for (int i = 0; i < n && i < len(sizes); i++) {
        if (shown[i] == visible[i]) {
            continue;
        }
        shown[i] = visible[i];
        // Hidden panels keep their slot and preferred size but occupy no
        // space.
        if (visible[i]) {
            sizes[i] = PANEL_MIN_SIZE;
            revealed = true;
        } else {
            if (preferred[i] == 0.f) {
                preferred[i] = sizes[i] > 0.f ? sizes[i] : kAuto;
            }
            sizes[i] = 0;
        }
        changed = true;
    }
    if (revealed) {
        for (int i = 0; i < len(sizes); i++) {
            if (shown[i] && preferred[i] != 0.f) {
                sizes[i] = preferred[i] == kAuto ? 0.f : preferred[i];
                if (sizes[i] == 0.f) lastContainer = 0.f;
            }
        }
        bool hidden = HasHiddenResizablePanels(*this);
        if (hidden) RememberShownPanelPreferences(this);
        Vec<bool> keep;
        for (int i = 0; i < len(sizes); i++) {
            VecAppend(keep, (i < len(fixed) && fixed[i]) ||
                                (i < len(held) && held[i]));
        }
        // Old layouts can name more space than fits. Scale the shown flex
        // sizes down and preserve fixed sizes and any remaining hidden split.
        FitResizableToContainer(sizes.els, len(sizes), ContainerSize(),
                                keep.els, shown.els, true);
        if (!hidden) ForgetShownPanelPreferences(this);
    }
    if (changed) {
        dragging = -1;
        for (auto& layout : measurement) layout = {};
    }
    return changed;
}

bool ResizableState::ResizePanel(Ctx* cx, int ix, float size) {
    if (ix < 0 || ix >= len(sizes) || (ix < len(shown) && !shown[ix])) {
        return false;
    }
    bool hidden = HasHiddenResizablePanels(*this);
    bool changed = false;
    if (NextVisiblePanel(ix) >= 0) {
        changed = ResizeAtHandle(this, ix, size, hidden);
    } else if (int previous = PreviousVisiblePanel(ix); previous >= 0) {
        // Last panel: drive its size by resizing the previous sibling so the
        // freed space lands here.
        float delta = ResizeBasis(*this, ix, hidden) - size;
        changed = ResizeAtHandle(this, previous,
                                 ResizeBasis(*this, previous, hidden) + delta,
                                 hidden);
    }
    // done_resizing: a programmatic resize ends the gesture. Move and release
    // handlers read `dragging` when the event arrives, so a release still
    // queued from the frame that painted the drag must not reuse this index.
    dragging = -1;
    // Rust calls done_resizing for every valid panel, even when the requested
    // value was already current or the range clamps it back to that value.
    if (onResized.IsValid()) {
        ResizablePanelEvent ev = {sizes.els, len(sizes)};
        ListenerCall(cx->app, cx->win, onResized, &ev);
    }
    Notify(cx);
    return changed;
}

bool ResizableState::InsertPanel(Ctx* cx, float size, int ix) {
    int n = len(sizes);
    if (ix < 0) ix = n;
    if (ix > n) ix = n;
    if (ix < 0) return false;
    float container = ContainerSize();
    if (container < 1.f) container = 1.f;
    float left = container > size ? container - size : 1.f;
    ForgetShownPanelPreferences(this);
    for (int i = 0; i < n; i++) {
        if (i < len(shown) && !shown[i]) continue;
        sizes[i] = left * sizes[i] / container;
    }
    while (len(shown) < n) VecAppend(shown, true);
    while (len(preferred) < n) VecAppend(preferred, 0.f);
    while (len(measurement) < n) VecAppend(measurement, {});
    VecInsertAt(sizes, ix, size);
    VecInsertAt(mins, ix, PANEL_MIN_SIZE);
    VecInsertAt(maxs, ix, 1e9f);
    VecInsertAt(grows, ix, false);
    VecInsertAt(shown, ix, true);
    VecInsertAt(preferred, ix, 0.f);
    while (len(everShown) < n) VecAppend(everShown, true);
    while (len(held) < n) VecAppend(held, false);
    VecInsertAt(everShown, ix, true);
    VecInsertAt(held, ix, false);
    VecInsertAt(measurement, ix, ResizablePanelMeasurement{});
    if (len(fixed) == n) VecInsertAt(fixed, ix, false);
    VecInsertAt(laid, ix, Bounds{});
    Notify(cx);
    return true;
}

bool ResizableState::RemovePanel(Ctx* cx, int ix) {
    if (ix < 0 || ix >= len(sizes)) return false;
    int nBefore = len(sizes);
    bool hadFixed = len(fixed) == nBefore;
    ResizableVecRemove(&sizes, ix);
    ResizableVecRemove(&mins, ix);
    ResizableVecRemove(&maxs, ix);
    if (ix < len(grows)) ResizableVecRemove(&grows, ix);
    if (ix < len(shown)) ResizableVecRemove(&shown, ix);
    if (ix < len(preferred)) ResizableVecRemove(&preferred, ix);
    if (ix < len(everShown)) ResizableVecRemove(&everShown, ix);
    if (ix < len(held)) ResizableVecRemove(&held, ix);
    if (ix < len(measurement)) ResizableVecRemove(&measurement, ix);
    if (hadFixed) ResizableVecRemove(&fixed, ix);
    if (ix < len(laid)) ResizableVecRemove(&laid, ix);
    if (dragging == ix)
        dragging = -1;
    else if (dragging > ix)
        dragging--;
    const bool* fixedFlags = hadFixed ? fixed.els : nullptr;
    const bool* shownFlags = len(shown) == len(sizes) ? shown.els : nullptr;
    ResizableAdjustToContainer(sizes.els, len(sizes), ContainerSize(),
                               fixedFlags, shownFlags);
    ForgetShownPanelPreferences(this);
    Notify(cx);
    return true;
}

bool ResizableState::ResetPanel(Ctx* cx, int ix) {
    if (ix < 0 || ix >= len(sizes)) return false;
    mins[ix] = PANEL_MIN_SIZE;
    maxs[ix] = 1e9f;
    if (ix < len(grows)) grows[ix] = false;
    // A hidden panel stays hidden and keeps its preferred size; a visible one
    // keeps its current size, as before.
    if (len(fixed) == len(sizes)) fixed[ix] = false;
    if (ix < len(laid)) laid[ix] = {};
    const bool* fixedFlags = len(fixed) == len(sizes) ? fixed.els : nullptr;
    const bool* shownFlags = len(shown) == len(sizes) ? shown.els : nullptr;
    ResizableAdjustToContainer(sizes.els, len(sizes), ContainerSize(),
                               fixedFlags, shownFlags);
    ForgetShownPanelPreferences(this);
    Notify(cx);
    return true;
}

void ResizableState::Clear() {
    VecClear(sizes);
    VecClear(mins);
    VecClear(maxs);
    VecClear(grows);
    VecClear(shown);
    VecClear(preferred);
    VecClear(everShown);
    VecClear(held);
    VecClear(measurement);
    VecClear(fixed);
    VecClear(laid);
    dragging = -1;
    lastContainer = 0;
}

ResizablePanelGroup* ResizablePanelGroup::New(Ctx* cx, Str id,
                                              Entity<ResizableState> state,
                                              gpui::Axis axis) {
    Arena* a = cx->a;
    ResizablePanelGroup* r = ArenaNew<ResizablePanelGroup>(a);
    r->a = a;
    r->cx = cx;
    r->id = id;
    r->groupAxis = axis;
    const BaseTheme& theme = base_theme::Theme::Global(cx->app);
    r->handleColor = ResizableHandleColor(theme, false);
    r->handleDragColor = ResizableHandleColor(theme, true);
    // `self.state.unwrap_or(window.use_keyed_state(self.id, .., ResizableState
    // ::default()))`: a group only needs the caller to hold its state when the
    // caller means to drive it -- the programmatic story resizes panels from
    // buttons. Every other group is `h_resizable("id")` and nothing more, and
    // the sizes a drag leaves belong to the element that was dragged.
    r->state = state.IsValid() ? state
                               : ElementStateEntity<ResizableState>(
                                     cx, id, StrL("gpui::ResizableState"));
    if (ResizableState* s = r->state.Get(cx)) {
        s->axis = axis;
    }
    return r;
}

ResizablePanelGroup* ResizablePanelGroup::W(float v) {
    width = v;
    return this;
}
ResizablePanelGroup* ResizablePanelGroup::H(float v) {
    height = v;
    return this;
}
void SharedHandleState::OnDown(SharedHandleState* self, Ctx* cx,
                               const MouseDownEvent* ev) {
    if (!ev || ev->button != MouseButton::Left) return;
    // `if bounds.contains(&ev.position)`: the listener is the element's, so
    // being called is already the answer to that.
    bool changed = self->Set(ResizeHandleState::Pressed);
    if (self->nextDown.IsValid()) {
        ListenerCall(cx->app, cx->win, self->nextDown, ev);
    }
    // on_double_click: the second press, not the release.
    if (ev && ev->clickCount >= 2 && self->nextDouble.IsValid()) {
        ListenerCall(cx->app, cx->win, self->nextDouble, ev);
    }
    if (changed) {
        Notify(cx);
    }
}

void SharedHandleState::OnHover(SharedHandleState* self, Ctx* cx,
                                const HoverEvent* ev) {
    if (self->nextHover.IsValid()) {
        ListenerCall(cx->app, cx->win, self->nextHover, ev);
    }
    // A held handle stays held wherever the pointer is: by the second frame
    // of a drag it is outside this nine-pixel band.
    if (ResizeHandleStateIsActive(self->state)) {
        return;
    }
    if (self->Set(ev->hovered ? ResizeHandleState::Hovered
                              : ResizeHandleState::Idle)) {
        Notify(cx);
    }
}

void SharedHandleState::OnMove(SharedHandleState* self, Ctx* cx,
                               const MouseMoveEvent*) {
    // A press that moves is a drag, and stays one until the button is up.
    ResizeHandleState next = ResizeHandleStateIsActive(self->state)
                                 ? ResizeHandleState::Dragging
                                 : ResizeHandleState::Hovered;
    if (self->Set(next)) {
        Notify(cx);
    }
}

void SharedHandleState::OnDragMove(SharedHandleState* self, Ctx* cx,
                                   const DragMoveEvent* ev) {
    bool changed = self->Set(ResizeHandleState::Dragging);
    if (self->nextDrag.IsValid()) {
        ListenerCall(cx->app, cx->win, self->nextDrag, ev);
    }
    if (self->nextCallerDrag.IsValid()) {
        ListenerCall(cx->app, cx->win, self->nextCallerDrag, ev);
    }
    if (changed) {
        Notify(cx);
    }
}

void SharedHandleState::OnUp(SharedHandleState* self, Ctx* cx,
                             const MouseUpEvent* ev) {
    if (!ResizeHandleStateIsActive(self->state)) {
        return;
    }
    // Releasing over the handle leaves it hovered. Going straight to idle
    // there would drop the indicator for one frame and bring it back under a
    // pointer that never left.
    self->Set(ResizeHandleState::Hovered);
    if (self->nextUp.IsValid()) {
        ListenerCall(cx->app, cx->win, self->nextUp, ev);
    }
    Notify(cx);
}

void SharedHandleState::OnUpOut(SharedHandleState* self, Ctx* cx,
                                const MouseUpEvent* ev) {
    if (!ResizeHandleStateIsActive(self->state)) {
        return;
    }
    self->Set(ResizeHandleState::Idle);
    if (self->nextUp.IsValid()) {
        ListenerCall(cx->app, cx->win, self->nextUp, ev);
    }
    Notify(cx);
}

Entity<SharedHandleState> ResizeHandleStateFor(Ctx* cx, Str name) {
    return ElementStateEntity<SharedHandleState>(
        cx, name, StrL("gpui::ResizeHandleState"));
}

void ResizeHandleBindState(El* handle, Entity<SharedHandleState> state) {
    if (!handle->lifecycle) {
        handle->lifecycle = ArenaNew<ElLifecycle>(handle->arena);
    }
    handle->lifecycle->preventDefaultOnMouseDown = true;
    handle->OnMouseDown(ListenTo(state, &SharedHandleState::OnDown))
        ->OnHover(ListenTo(state, &SharedHandleState::OnHover))
        ->OnMouseMove(ListenTo(state, &SharedHandleState::OnMove))
        ->OnDragMove(ListenTo(state, &SharedHandleState::OnDragMove))
        ->OnMouseUp(ListenTo(state, &SharedHandleState::OnUp))
        ->OnMouseUpOut(ListenTo(state, &SharedHandleState::OnUpOut));
}

ResizeHandle* ResizeHandle::New(Ctx* cx, Str id, Axis axis) {
    ResizeHandle* out = ArenaNew<ResizeHandle>(cx->a);
    out->cx = cx;
    out->id = id;
    out->axis = axis;
    const BaseTheme& theme = base_theme::Theme::Global(cx->app);
    out->color = ResizableHandleColor(theme, false);
    out->activeColor = ResizableHandleColor(theme, true);
    return out;
}

ResizeHandle* ResizeHandle::Inside(HandleEdge value) {
    edge = value;
    hasEdge = true;
    return this;
}

ResizeHandle* ResizeHandle::OnDrag(Listener listener) {
    onDrag = listener;
    return this;
}

ResizeHandle* ResizeHandle::OnDrag(Str kind, int ix, Listener listener) {
    dragKind = kind;
    dragIx = ix;
    onDrag = listener;
    return this;
}

ResizeHandle* ResizeHandle::OnRelease(Listener listener) {
    onRelease = listener;
    return this;
}

ResizeHandle* ResizeHandle::OnHover(Listener listener) {
    onHover = listener;
    return this;
}

ResizeHandle* ResizeHandle::OnDoubleClick(Listener listener) {
    onDoubleClick = listener;
    return this;
}

ResizeHandle* ResizeHandle::OnDragMove(Listener listener) {
    onDragMove = listener;
    return this;
}

ResizeHandle* ResizeHandle::WithAppearance(void* user,
                                           ResizeHandleRenderer renderer) {
    appearanceUser = user;
    appearance = renderer;
    return this;
}

ResizeHandle* ResizeHandle::Colors(Rgba rest, Rgba active) {
    color = rest;
    activeColor = active;
    return this;
}

// The band's box and where its hairline sits in it. Sizes are border-box:
// the extent names the whole band, padding included, so the content box is
// the one-pixel line.
static void ResizeHandlePlace(El* handle, Axis axis, bool hasEdge,
                              HandleEdge edge) {
    const float hug = kResizeHandleSize + kResizeHandlePadding;
    const float straddle = kResizeHandleSize + kResizeHandlePadding * 2;
    bool horizontal = AxisIsHorizontal(axis);
    if (horizontal) {
        handle->FlexRow()->Cursor(CursorKind::ColResize)->Top(0)->H(kFill);
    } else {
        handle->FlexCol()->Cursor(CursorKind::RowResize)->Left(0)->W(kFill);
    }
    if (!hasEdge) {
        // Straddling the boundary: half the band on either side.
        if (horizontal) {
            handle->Left(-kResizeHandlePadding)
                ->W(straddle)
                ->PadX(kResizeHandlePadding);
        } else {
            handle->Top(-kResizeHandlePadding)
                ->H(straddle)
                ->PadY(kResizeHandlePadding);
        }
        return;
    }
    // Hugging an edge: the whole band is inside the container, padded on the
    // inner side only, so the hairline is the container's outermost pixel --
    // the seam itself.
    bool trailing = edge == HandleEdge::Trailing;
    if (horizontal) {
        handle->W(hug);
        if (trailing) {
            handle->Right(0)->PadL(kResizeHandlePadding);
        } else {
            handle->Left(0)->PadR(kResizeHandlePadding);
        }
    } else {
        handle->H(hug);
        if (trailing) {
            handle->Bottom(0)->PadT(kResizeHandlePadding);
        } else {
            handle->Top(0)->PadB(kResizeHandlePadding);
        }
    }
}

El* ResizeHandle::IntoEl() {
    Entity<SharedHandleState> state = ResizeHandleStateFor(cx, id);
    SharedHandleState* stored = state.Get(cx);
    ResizeHandleState now = stored ? stored->Get() : ResizeHandleState::Idle;
    if (stored) {
        stored->nextDrag = onDrag;
        stored->nextUp = onRelease;
        stored->nextHover = onHover;
        stored->nextDouble = onDoubleClick;
        stored->nextCallerDrag = onDragMove;
    }
    ResizeHandleContext context = {axis, now, edge, hasEdge};
    El* line = nullptr;
    if (appearance) {
        // The renderer's transitions are keyed under the handle's own name.
        // What it paints stays in tree order, under the container's own
        // mask: a divider is part of the panel it edges, and anything the
        // application floats over that panel has to cover it.
        IdScope scope(cx, id);
        line = appearance(appearanceUser, &context, cx);
    }
    if (!line) {
        line = Div(cx->a)
                   ->FlexNone()
                   ->Bg(ResizeHandleStateIsActive(now) ? activeColor : color);
        if (AxisIsHorizontal(axis))
            line->W(kResizeHandleSize)->H(kFill);
        else
            line->H(kResizeHandleSize)->W(kFill);
    }
    // The band occludes. A container behind it does not stay hovered.
    El* handle = Div(cx->a)->Absolute()->PathClick(id)->StopMouseDown();
    ResizeHandleBindState(handle, state);
    if (onDrag.IsValid()) {
        handle->OnDrag(dragKind.s ? dragKind : kResizeDrag, dragIx);
    }
    ResizeHandlePlace(handle, axis, hasEdge, edge);
    return handle->Child(line);
}

ResizeHandle* resize_handle(Ctx* cx, Str id, Axis axis) {
    return ResizeHandle::New(cx, id, axis);
}

ResizablePanelGroup* ResizablePanelGroup::Size(float v) {
    if (AxisIsHorizontal(groupAxis))
        height = v;
    else
        width = v;
    return this;
}

ResizablePanelGroup* ResizablePanelGroup::WithState(
    Entity<ResizableState> value) {
    state = value;
    return this;
}

ResizablePanelGroup* ResizablePanelGroup::Axis(gpui::Axis value) {
    groupAxis = value;
    return this;
}

ResizablePanelGroup* ResizablePanelGroup::HandleColors(Rgba rest,
                                                       Rgba dragging) {
    handleColor = rest;
    handleDragColor = dragging;
    return this;
}

ResizablePanelGroup* ResizablePanelGroup::WithHandleAppearance(
    void* user, ResizeHandleRenderer renderer) {
    handleAppearanceUser = user;
    handleAppearance = renderer;
    return this;
}

ResizablePanelGroup* ResizablePanelGroup::OnResize(Listener listener) {
    onResize = listener;
    return this;
}

ResizablePanelGroup* ResizablePanelGroup::Panel(El* content, float size,
                                                float min, float max) {
    panels.Append(a, content);
    sizes.Append(a, size);
    mins.Append(a, min);
    maxs.Append(a, max);
    grows.Append(a, false);
    shown.Append(a, true);
    fixed.Append(a, false);
    sources.Append(a, nullptr);
    return this;
}

ResizablePanelGroup* ResizablePanelGroup::Grow(El* content, float min) {
    Panel(content, 0, min, 0);
    return Flex();
}

ResizablePanelGroup* ResizablePanelGroup::Flex() {
    if (len(grows) > 0) {
        grows[len(grows) - 1] = true;
    }
    return this;
}

ResizablePanelGroup* ResizablePanelGroup::Visible(bool v) {
    if (len(shown) > 0) {
        shown[len(shown) - 1] = v;
    }
    return this;
}

ResizablePanelGroup* ResizablePanelGroup::Child(ResizablePanel* panel) {
    if (!panel) return this;
    Panel(panel->content, panel->size, panel->min, panel->max);
    grows[len(grows) - 1] = panel->grow;
    shown[len(shown) - 1] = panel->visible;
    // A fixed panel needs a size to keep. Without one it lays out as usual.
    fixed[len(fixed) - 1] = panel->fixed && panel->size > 0.f;
    sources[len(sources) - 1] = panel;
    return this;
}

ResizablePanelGroup* ResizablePanelGroup::Children(ResizablePanel** values,
                                                   int count) {
    for (int i = 0; values && i < count; i++) Child(values[i]);
    return this;
}

void ResizableState::OnSettled(ResizableState*, Ctx* cx, const void*) {
    Notify(cx);
}

void ResizableState::OnHandleCanceled(ResizableState* self, Ctx* cx,
                                      const void*) {
    if (cx->win && !cx->win->activeDrag.IsValid()) {
        OnHandleUp(self, cx, nullptr);
    }
}

static void MeasureResizableGroup(PaintCtx* paint, El* root, void* data) {
    Entity<ResizableState> entity = *(Entity<ResizableState>*)data;
    ResizableState* state = entity.Get(paint->app);
    if (!state) return;
    // Canceling an active drag can clear its payload without a mouse release.
    // Defer settlement until the frame finishes, and recheck before emitting.
    if (state->dragging >= 0 && paint->window &&
        !paint->window->activeDrag.IsValid()) {
        WindowPost(paint->window,
                   ListenTo(entity, &ResizableState::OnHandleCanceled));
    }
    bool horizontal = AxisIsHorizontal(state->axis);
    float container = horizontal ? root->w : root->h;
    state->bounds = {root->x, root->y, root->w, root->h};
    if (container <= 0) return;
    // What the siblings of a panel shown for the first time preferred was
    // measured without it, so they keep the size that makes room for it, also
    // while another panel is still hidden.
    bool firstShown = false;
    for (bool& held : state->held) {
        firstShown = firstShown || held;
        held = false;
    }
    if (HasHiddenResizablePanels(*state)) {
        bool changed = false;
        El* panel = root->first;
        for (int i = 0; i < len(state->sizes) && panel; i++) {
            if (!state->shown[i]) continue;
            float size = horizontal ? panel->w : panel->h;
            auto& measure = state->measurement[i];
            measure.size = size;
            if (firstShown) state->preferred[i] = size;
            measure.preference = state->preferred[i];
            changed |= state->sizes[i] != size;
            state->sizes[i] = size;
            panel = panel->next;
        }
        state->lastContainer = container;
        if (changed) {
            WindowPost(paint->window,
                       ListenTo(entity, &ResizableState::OnSettled));
        }
        return;
    }
    if (container == state->lastContainer) return;
    bool firstMeasure = state->lastContainer <= 0.f;
    if (firstMeasure) {
        El* panel = root->first;
        for (int i = 0; i < len(state->sizes) && panel; i++) {
            if (!state->shown[i]) continue;
            state->sizes[i] = horizontal ? panel->w : panel->h;
            panel = panel->next;
        }
    }
    if (!firstMeasure) {
        const bool* fixed =
            len(state->fixed) == len(state->sizes) ? state->fixed.els : nullptr;
        const bool* shown =
            len(state->shown) == len(state->sizes) ? state->shown.els : nullptr;
        ResizableAdjustToContainer(state->sizes.els, len(state->sizes),
                                   container, fixed, shown);
    }
    state->lastContainer = container;
    WindowPost(paint->window, ListenTo(entity, &ResizableState::OnSettled));
}

El* ResizablePanelGroup::IntoEl() {
    ResizableState* s = state.Get(cx);
    if (s) {
        s->axis = groupAxis;
        s->onResized = onResize;
    }
    bool horiz = !s || AxisIsHorizontal(s->axis);
    // The group's name, on the stack while its panels and handles are built.
    // Nesting one group inside another is the ordinary case here, and without
    // this both groups' `resizable-handle-0` would be one element state.
    IdScope scope(cx, id);
    El* root = Div(a)->Id(id)->W(width)->H(height);
    root->FlexRow();
    if (!horiz) {
        root->FlexCol();
    }
    if (!s) {
        for (El* panel : panels) {
            root->Child(panel);
        }
        return root;
    }

    // The declared sizes are the state's until a drag has moved one, and the
    // count is the caller's: a page that changes how many panels it has gets
    // what it declared rather than the old group's numbers.
    if (len(s->sizes) != len(panels)) {
        // The divider being dragged may have gone with its panel.
        if (s->dragging >= len(panels)) {
            s->dragging = -1;
            s->dragStarted = false;
        }
        VecClear(s->sizes);
        VecClear(s->mins);
        VecClear(s->maxs);
        for (int i = 0; i < len(panels); i++) {
            // A declared initial size holds until the first measurement;
            // only an unsized panel starts with a flex-resolved size.
            VecAppend(s->sizes, sizes[i]);
            VecAppend(s->mins, mins[i]);
            // A declared 0 is Rust's `Pixels::MAX` — no ceiling — and the
            // arithmetic takes a number, not a flag.
            VecAppend(s->maxs, maxs[i] > 0 ? maxs[i] : 1e9f);
        }
        // Rust's new panel states start visible; the sync below hides the
        // ones declared hidden, keeping their declared size as the
        // preference.
        VecClear(s->shown);
        VecClear(s->preferred);
        VecClear(s->everShown);
        VecClear(s->held);
        VecClear(s->measurement);
        s->lastContainer = 0;
    } else {
        for (int i = 0; i < len(panels); i++) {
            s->mins[i] = mins[i];
            s->maxs[i] = maxs[i] > 0 ? maxs[i] : 1e9f;
        }
    }
    VecClear(s->grows);
    VecClear(s->fixed);
    for (int i = 0; i < len(panels); i++) {
        VecAppend(s->grows, grows[i]);
        // Stored at build, before this frame's container adjustment, so a
        // panel made fixed while its bounds stay put is already fixed when
        // the container next changes size. Rust learns the same fact from
        // panel_size_changes, which treats a flipped `fixed` flag as a change
        // even when the bounds did not move.
        VecAppend(s->fixed, i < len(fixed) && fixed[i]);
    }
    bool* visible = (bool*)Alloc(a, (int)sizeof(bool) * (len(shown) + 1));
    for (int i = 0; i < len(shown); i++) visible[i] = shown[i];
    float* declared = (float*)Alloc(a, (int)sizeof(float) * (len(sizes) + 1));
    for (int i = 0; i < len(sizes); i++) declared[i] = sizes[i];
    s->AdoptInitialSizes(visible, declared, len(shown));
    s->SyncPanelVisibility(visible, len(shown));
    bool hidden = HasHiddenResizablePanels(*s);
    if (hidden) RememberShownPanelPreferences(s);
    while (len(s->measurement) < len(panels)) {
        VecAppend(s->measurement, {});
    }
    while (len(s->laid) < len(panels)) {
        VecAppend(s->laid, Bounds{});
    }

    // Layout is measured after the tree is built. Adopt its answer there and
    // post the settling notification after this draw, including caller state.
    auto* measuredState = ArenaNew<Entity<ResizableState>>(a);
    *measuredState = state;
    root->customUser = measuredState;
    root->customPaint = &MeasureResizableGroup;

    Listener down = ListenTo(state, &ResizableState::OnHandleDown, 0);
    Listener drag = ListenTo(state, &ResizableState::OnHandleDrag);
    Listener up = ListenTo(state, &ResizableState::OnHandleUp);
    for (int i = 0; i < len(panels); i++) {
        // `visible(false)` draws nothing at all — Rust's panel renders a bare
        // div, which takes no room and carries no handle.
        if (!shown[i]) {
            continue;
        }
        // No clip: the handle straddles the boundary, four DIPs either side,
        // which is where Rust puts it and what a clip would cut off.
        // `div().id(("resizable-panel", panel_ix))`: the panel names itself,
        // which is what the handle drawn inside it folds under.
        El* box =
            Div(a)
                ->Id(ElementIdNamed(a, StrL("resizable-panel"), (uint64_t)i))
                ->FlexCol()
                ->Shrink0();
        // What the handle is measured against: the panel's own size along
        // the axis. Across it the handle fills the panel — the group's
        // measured box would do as well, but not on the frame that measures
        // it, and a handle with no height on the first frame cannot be
        // grabbed until something else happens to redraw the page.
        float boxW = horiz ? s->sizes[i] : kFill;
        float boxH = horiz ? kFill : s->sizes[i];
        if (hidden) {
            // Taffy distributes the hidden panel's space from the saved
            // split. A drag supplies its own basis until a new split or
            // different visibility replaces that preference.
            const auto& measure = s->measurement[i];
            float preferred = s->preferred[i];
            float basis =
                measure.hasDrag && measure.draggedPreference == preferred
                    ? measure.draggedSize
                : preferred > 0 ? preferred
                                : sizes[i];
            box->SizeFull();
            if (grows[i]) {
                box->Grow(1)->Shrink(1);
            } else {
                box->FlexNone();
            }
            if (horiz) {
                box->MinW(s->mins[i])->MaxW(s->maxs[i]);
            } else {
                box->MinH(s->mins[i])->MaxH(s->maxs[i]);
            }
            if (basis > 0) box->Basis(ClampF(basis, s->mins[i], s->maxs[i]));
        } else if (s->sizes[i] <= 0) {
            // Rust's own declaration, for the frames before the layout has
            // answered: `flex().flex_grow_1().size_full()`, then `flex_none()`
            // where the caller cancelled the growth, then the size range, then
            // the declared size as the basis.
            box->SizeFull();
            if (grows[i]) {
                box->Grow(1)->Shrink(1);
            } else {
                box->FlexNone();
            }
            if (horiz) {
                box->MinW(mins[i])->MaxW(maxs[i] > 0 ? maxs[i] : 1e9f);
            } else {
                box->MinH(mins[i])->MaxH(maxs[i] > 0 ? maxs[i] : 1e9f);
            }
            if (sizes[i] > 0) {
                box->Basis(sizes[i]);
            }
            if (i < len(s->laid)) {
                box->BoundsOut(&s->laid[i]);
            }
        } else if (horiz) {
            box->W(s->sizes[i])->H(kFill);
        } else {
            box->H(s->sizes[i])->W(kFill);
        }
        if ((i < len(s->fixed) && s->fixed[i]) ||
            (i < len(s->held) && s->held[i])) {
            // flex_grow(0).flex_shrink(0). The first frame of a container
            // resize already has this panel's size. Not FlexNone(): that
            // also resets the basis set above.
            box->Grow(0)->Shrink(0);
        }
        const ResizablePanel* source = i < len(sources) ? sources[i] : nullptr;
        // The panel's own style refines its box after the flex defaults.
        if (source) source->refiner.Apply(box);
        if (panels[i]) {
            box->Child(panels[i]);
        }
        if (source) {
            for (El* more : source->more) box->Child(more);
        }
        // The handle sits over the boundary rather than taking room from it:
        // a hairline with four DIPs of grab either side, absolutely placed on
        // the panel's trailing edge. The last panel has no boundary after it,
        // and neither has the last one that is drawn — Rust draws the handle
        // from the panel *after* the boundary, so hiding a panel takes the
        // handle before it away.
        bool hasNext = false;
        for (int j = i + 1; j < len(panels); j++) {
            hasNext = hasNext || shown[j];
        }
        if (hasNext) {
            // Whether this handle is the one being dragged is the handle's
            // own state, kept where Rust keeps it: `with_element_state` under
            // the handle's name. The group's `dragging` is what the resize
            // arithmetic needs, which is a different question.
            Str hid = StrDup(a, fmt("resizable-handle-%d", i));
            Entity<SharedHandleState> hs = ResizeHandleStateFor(cx, hid);
            SharedHandleState* h = hs.Get(cx);
            // The two machines agree on one thing: a handle is held only
            // while the group has a drag. A programmatic ResizePanel ends the
            // group's drag (done_resizing) and a press the group refused —
            // the wrong button — never started one, so a handle still held
            // then is let go here rather than waiting for a release that
            // the group will not act on.
            if (h && s->dragging < 0 && ResizeHandleStateIsActive(h->Get())) {
                h->Set(ResizeHandleState::Idle);
            }
            ResizeHandleState now = h ? h->Get() : ResizeHandleState::Idle;
            bool active = ResizeHandleStateIsActive(now);
            if (h) {
                h->nextDown = ListenerArg(down, i);
                h->nextUp = up;
                h->nextDrag = drag;
            }
            ResizeHandleContext handleContext = {s->axis, now};
            El* line = nullptr;
            if (handleAppearance) {
                // The renderer's transitions are keyed under the handle's
                // own name, so two dividers of a group do not share one.
                IdScope handleScope(cx, hid);
                line =
                    handleAppearance(handleAppearanceUser, &handleContext, cx);
            }
            bool builtInLine = line == nullptr;
            if (!line) {
                // `flex_none()`: Rust's handle is HANDLE_SIZE wide but padded
                // by HANDLE_PADDING, so its content area is zero and a
                // shrinkable child collapses with it. The handle here centres
                // the line with `justify` rather than padding, so the crush
                // never happened; the line still says it cannot shrink, so
                // that stays true whatever the handle's box becomes.
                line = Div(a)
                           ->FlexNone()
                           ->Bg(active ? handleDragColor : handleColor);
            }
            El* handle = Div(a)
                             ->Absolute()
                             // `resize_handle(("resizable-handle", ix), axis)`,
                             // drawn from inside the panel it follows.
                             ->PathClick(hid)
                             ->OnDrag(kResizeDrag, i);
            ResizeHandleBindState(handle, hs);
            // Placed by its leading edge rather than its trailing one: the
            // panel's own size is what the boundary is, and an offset from
            // the near edge is the one an absolute box takes everywhere here.
            float span = horiz ? boxW : boxH;
            float at = span - kResizeHandlePadding;
            if (horiz) {
                handle->Cursor(CursorKind::ColResize)
                    ->Top(0)
                    ->W(kResizeHandleSize + kResizeHandlePadding * 2)
                    ->H(boxH)
                    ->JustifyCenter();
                if (hidden) {
                    handle->Right(-kResizeHandleSize - kResizeHandlePadding);
                } else {
                    handle->Left(at);
                }
                if (builtInLine) line->W(kResizeHandleSize)->H(kFill);
            } else {
                handle->Cursor(CursorKind::RowResize)
                    ->Left(0)
                    ->H(kResizeHandleSize + kResizeHandlePadding * 2)
                    ->W(boxW)
                    ->ItemsCenter();
                if (hidden) {
                    handle->Bottom(-kResizeHandleSize - kResizeHandlePadding);
                } else {
                    handle->Top(at);
                }
                if (builtInLine) line->H(kResizeHandleSize)->W(kFill);
            }
            handle->Child(line);
            box->Child(handle);
        }
        root->Child(box);
    }
    return root;
}

ResizablePanel* ResizablePanel::New(Ctx* cx) {
    ResizablePanel* out = ArenaNew<ResizablePanel>(cx->a);
    out->cx = cx;
    return out;
}

ResizablePanel* ResizablePanel::Child(El* value) {
    if (!value) return this;
    if (!content) {
        content = value;
    } else {
        more.Append(cx->a, value);
    }
    return this;
}

ResizablePanel* ResizablePanel::Size(float value) {
    size = value;
    return this;
}

ResizablePanel* ResizablePanel::SizeRange(float minValue, float maxValue) {
    min = minValue;
    max = maxValue;
    return this;
}

ResizablePanel* ResizablePanel::FlexNone() {
    grow = false;
    return this;
}

ResizablePanel* ResizablePanel::Fixed() {
    fixed = true;
    return this;
}

ResizablePanel* ResizablePanel::Visible(bool value) {
    visible = value;
    return this;
}

ResizablePanelGroup* h_resizable(Ctx* cx, Str id,
                                 Entity<ResizableState> state) {
    return ResizablePanelGroup::New(cx, id, state, Axis::Horizontal);
}

ResizablePanelGroup* v_resizable(Ctx* cx, Str id,
                                 Entity<ResizableState> state) {
    return ResizablePanelGroup::New(cx, id, state, Axis::Vertical);
}

ResizablePanel* resizable_panel(Ctx* cx) {
    return ResizablePanel::New(cx);
}
} // namespace gpui
