/* Entity store, contexts and listeners — GPUI's App/Context in C++. */

#include "gpui/gpui.h"
#include "gpui/platform.h"
#include "gpui/keymap.h"
#include "sys/executor.h"

#include <math.h>

namespace gpui {

// The index of key's slot in app->globals, or -1.
static int AppGlobalIndex(const App* app, const void* key) {
    for (int i = 0; i < len(app->globals); i++) {
        if (app->globals[i].key == key) {
            return i;
        }
    }
    return -1;
}

static void AppGlobalFreeValue(AppGlobalSlot& slot) {
    if (slot.value && slot.freeValue) {
        slot.freeValue(slot.value);
    }
}

void* AppGlobalGetRaw(const App* app, const void* key) {
    if (!app || !key) {
        return nullptr;
    }
    int i = AppGlobalIndex(app, key);
    return i < 0 ? nullptr : app->globals[i].value;
}

void AppGlobalSetRaw(App* app, const void* key, void* value,
                     AppGlobalFreeFn freeValue) {
    if (!app || !key) {
        if (value && freeValue) {
            freeValue(value);
        }
        return;
    }
    int i = AppGlobalIndex(app, key);
    if (i >= 0) {
        AppGlobalSlot& slot = app->globals[i];
        AppGlobalFreeValue(slot);
        slot.value = value;
        slot.freeValue = freeValue;
        return;
    }
    VecAppend(app->globals, AppGlobalSlot{key, value, freeValue});
}

bool AppGlobalRemoveRaw(App* app, const void* key) {
    if (!app || !key) {
        return false;
    }
    int i = AppGlobalIndex(app, key);
    if (i < 0) {
        return false;
    }
    AppGlobalFreeValue(app->globals[i]);
    for (int j = i; j < len(app->globals) - 1; j++) {
        app->globals[j] = app->globals[j + 1];
    }
    app->globals.len--;
    if (app->globals.els) {
        app->globals[len(app->globals)] = {};
    }
    return true;
}

// Defined with WindowPost below.
static void PostedDisown(App* app);

void AppGlobalClear(App* app) {
    if (!app) {
        return;
    }
    // The last thing every App runs, AppRelease included, so a post still
    // queued against it is disowned here rather than run against freed
    // memory.
    PostedDisown(app);
    for (int i = len(app->globals) - 1; i >= 0; i--) {
        AppGlobalFreeValue(app->globals[i]);
    }
    VecReset(app->globals);
}

// Slot 0 is never handed out so a zeroed EntityId reads as null.
EntityId EntityNewRaw(App* app, void* ptr, RenderFn render, DropFn drop) {
    EntityId id;
    if (!app || !ptr) {
        return id;
    }
    int32_t ix;
    if (len(app->freeSlots) > 0) {
        ix = app->freeSlots[len(app->freeSlots) - 1];
        app->freeSlots.len--;
    } else {
        EntitySlot fresh = {};
        VecAppend(app->entities, fresh);
        ix = (int32_t)(len(app->entities) - 1);
    }
    EntitySlot& s = app->entities[ix];
    s.ptr = ptr;
    s.render = render;
    s.drop = drop;
    if (s.gen == 0) {
        s.gen = 1;
    }
    id.index = ix;
    id.gen = s.gen;
    return id;
}

void* EntityGet(App* app, EntityId id) {
    if (!app || !id.IsValid() || id.index >= len(app->entities)) {
        return nullptr;
    }
    EntitySlot& s = app->entities[id.index];
    if (s.gen != id.gen || !s.ptr) {
        return nullptr;
    }
    return s.ptr;
}

bool EntityHasDrop(App* app, EntityId id, DropFn drop) {
    if (!app || !drop || !id.IsValid() || id.index >= len(app->entities)) {
        return false;
    }
    EntitySlot& s = app->entities[id.index];
    return s.gen == id.gen && s.ptr && s.drop == drop;
}

static void DropListenersOf(App* app, EntityId id);

void EntityDrop(App* app, EntityId id) {
    if (!app || !id.IsValid() || id.index >= len(app->entities)) {
        return;
    }
    EntitySlot& s = app->entities[id.index];
    if (s.gen != id.gen || !s.ptr) {
        return;
    }
    // Retire the slot before the destructor runs, as Rust's EntityMap takes
    // the entity out before dropping it: the destructor may create entities,
    // which can move app->entities, and handles to this one must already be
    // stale while it runs.
    void* ptr = s.ptr;
    DropFn drop = s.drop;
    s.ptr = nullptr;
    s.render = nullptr;
    s.drop = nullptr;
    // Bump the generation so every outstanding handle goes stale.
    s.gen++;
    if (s.gen == 0) {
        s.gen = 1;
    }
    VecAppend(app->freeSlots, id.index);
    DropListenersOf(app, id);
    if (drop) {
        drop(ptr);
    }
}

void EntityDropAll(App* app) {
    if (!app) {
        return;
    }
    // len(app->entities) is re-read each pass: a destructor may create an
    // entity, which is then dropped too. The slot is cleared before its
    // destructor runs, since that can also move the array.
    for (int i = 0; i < len(app->entities); i++) {
        EntitySlot& s = app->entities[i];
        void* ptr = s.ptr;
        DropFn drop = s.drop;
        s.ptr = nullptr;
        s.render = nullptr;
        s.drop = nullptr;
        if (ptr && drop) {
            drop(ptr);
        }
    }
    VecReset(app->entities);
    VecReset(app->freeSlots);
}

El* EntityRender(App* app, Window* win, Arena* a, EntityId id) {
    if (!app || !id.IsValid() || id.index >= len(app->entities)) {
        return nullptr;
    }
    EntitySlot& s = app->entities[id.index];
    if (s.gen != id.gen || !s.ptr || !s.render) {
        return nullptr;
    }
    Ctx cx;
    cx.app = app;
    cx.win = win;
    cx.a = a;
    cx.self = id;
    // What the window has on it, for Notify to aim at. GPUI records the same
    // set while it renders, as `Window::dirty_views`.
    if (win) {
        VecAppend(win->rendered, id);
    }
    El* e = s.render(s.ptr, &cx);
#ifndef NDEBUG
    // ViewElement::id: the view's element carries ElementId::View, which a
    // debug element's label spells out.
    if (win && e) {
        Window::DebugViewRoot root;
        root.el = e;
        root.view = id;
        VecAppend(win->debugViewRoots, root);
    }
#endif
    return e;
}

static void InvalidateForNotify(Window* win) {
    if (win && !win->active && win->animFrame) {
        // GPUI's inactive-frame throttle applies when a next-frame callback
        // is pending. Keep the notification for that already-scheduled frame
        // instead of turning an async update into a second frame between
        // animation deadlines. Direct input still uses AppInvalidate, so an
        // inactive window under the pointer continues to scroll immediately.
        win->invalidations++;
        return;
    }
    AppInvalidate(win);
}

void NotifyApp(App* app) {
    if (!app) {
        return;
    }
    for (int i = 0; i < len(app->windows); i++) {
        InvalidateForNotify(app->windows[i]);
    }
}

// Every observer of `observed`, oldest first, over a copy of the handles:
// a handler may observe or unobserve, and the list moving under the walk
// would otherwise skip or repeat one. The same shape as EntityEmit's.
static void RunObservers(App* app, Window* win, EntityId observed) {
    if (!app || len(app->observers) <= 0) {
        return;
    }
    Subscription ids[64];
    int nIds = 0;
    for (int i = 0; i < len(app->observers) && nIds < 64; i++) {
        if (app->observers[i].emitter == observed) {
            ids[nIds++].id = app->observers[i].id;
        }
    }
    for (int k = 0; k < nIds; k++) {
        for (int i = 0; i < len(app->observers); i++) {
            if (app->observers[i].id != ids[k].id) {
                continue;
            }
            Listener l = app->observers[i].handler;
            ListenerCall(app, win, l, &observed);
            break;
        }
    }
}

void NotifyEntity(App* app, EntityId id, Window* from) {
    if (!app) {
        return;
    }
    RunObservers(app, from, id);
    // The windows that have this entity on them. GPUI marks a window dirty
    // only when the entity that notified is one of the views it rendered.
    bool any = false;
    if (id.IsValid()) {
        for (int i = 0; i < len(app->windows); i++) {
            Window* w = app->windows[i];
            for (int j = 0; j < len(w->rendered); j++) {
                if (w->rendered[j] == id) {
                    InvalidateForNotify(w);
                    any = true;
                    break;
                }
            }
        }
    }
    if (any) {
        return;
    }
    // Nothing has rendered it: a state entity that is not a view, or a view
    // whose first frame has not been built yet. Both still have to reach the
    // screen, so this is where the old shotgun stays.
    if (from) {
        InvalidateForNotify(from);
        return;
    }
    NotifyApp(app);
}

void Notify(Ctx* cx) {
    if (!cx) {
        return;
    }
    NotifyEntity(cx->app, cx->self, cx->win);
}

void ListenerCall(App* app, Window* win, const Listener& l, const void* ev) {
    if (!l.IsValid()) {
        return;
    }
    void* self = EntityGet(app, l.view);
    if (!self) {
        // The view went away between paint and dispatch; GPUI drops it too.
        return;
    }
    Ctx cx;
    cx.app = app;
    cx.win = win;
    cx.a = win ? win->frameArena : nullptr;
    cx.self = l.view;
    if (l.HasArg()) {
        ((ListenerArgFn)l.Fn())(self, &cx, ev, l.arg);
    } else {
        ((ListenerFn)l.Fn())(self, &cx, ev);
    }
}

void WindowOnKey(Window* win, Listener l) {
    if (win) {
        win->onKey = l;
    }
}

void AppObserveKeystrokes(App* app,
                          void (*fn)(Window* win, KeystrokeEvent* ev)) {
    if (app) {
        app->onKeystroke = fn;
    }
}

void AppInterceptKeystrokes(App* app, Listener l) {
    if (!app || !l.IsValid()) {
        return;
    }
    VecAppend(app->keystrokeInterceptors, l);
}

void AppRemoveKeystrokeInterceptor(App* app, Listener l) {
    if (!app) {
        return;
    }
    for (int i = 0; i < len(app->keystrokeInterceptors); i++) {
        const Listener& have = app->keystrokeInterceptors[i];
        if (have.Fn() == l.Fn() && have.view == l.view && have.arg == l.arg) {
            VecRemoveAt(app->keystrokeInterceptors, i);
            return;
        }
    }
}

void WindowOnScrollWheel(Window* win, Listener l) {
    if (win) {
        win->onScrollWheel = l;
    }
}

WinSize WindowSize(Window* win) {
    WinSize ws = {};
    if (!win) {
        return ws;
    }
    ws.dipW = win->paint.viewW;
    ws.dipH = win->paint.viewH;
    ws.pxW = DipToPx(&win->paint, ws.dipW);
    ws.pxH = DipToPx(&win->paint, ws.dipH);
    return ws;
}

static float ClampAxis(float v, float hi) {
    if (v < 0) {
        v = 0;
    }
    if (v > hi) {
        v = hi;
    }
    return v;
}

// window.fully_visible_bounds. Safe-area and keyboard insets shrink the
// layout viewport; the visual viewport then clips that rectangle.
Bounds WindowFullyVisibleBounds(const Window* win) {
    if (!win) {
        return {};
    }
    float vw = win->paint.viewW;
    float vh = win->paint.viewH;
    float insetTop = win->safeAreaInsets.top > win->imeInsets.top
                         ? win->safeAreaInsets.top
                         : win->imeInsets.top;
    float insetRight = win->safeAreaInsets.right > win->imeInsets.right
                           ? win->safeAreaInsets.right
                           : win->imeInsets.right;
    float insetBottom = win->safeAreaInsets.bottom > win->imeInsets.bottom
                            ? win->safeAreaInsets.bottom
                            : win->imeInsets.bottom;
    float insetLeft = win->safeAreaInsets.left > win->imeInsets.left
                          ? win->safeAreaInsets.left
                          : win->imeInsets.left;
    float left = ClampAxis(insetLeft, vw);
    float top = ClampAxis(insetTop, vh);
    float right = vw - (insetRight > 0 ? insetRight : 0);
    float bottom = vh - (insetBottom > 0 ? insetBottom : 0);
    if (right < left) {
        right = left;
    }
    if (bottom < top) {
        bottom = top;
    }
    Bounds safe = {left, top, right - left, bottom - top};
    Bounds visual =
        win->hasVisualViewport ? win->visualViewport : Bounds{0, 0, vw, vh};
    float x0 = safe.x > visual.x ? safe.x : visual.x;
    float y0 = safe.y > visual.y ? safe.y : visual.y;
    float x1 = safe.Right() < visual.Right() ? safe.Right() : visual.Right();
    float y1 =
        safe.Bottom() < visual.Bottom() ? safe.Bottom() : visual.Bottom();
    if (x1 < x0) {
        x1 = x0;
    }
    if (y1 < y0) {
        y1 = y0;
    }
    return {x0, y0, x1 - x0, y1 - y0};
}

void WindowSetVisualViewport(Window* win, Bounds bounds) {
    if (!win) {
        return;
    }
    win->hasVisualViewport = true;
    win->visualViewport = bounds;
    AppInvalidate(win);
}

void WindowClearVisualViewport(Window* win) {
    if (!win) {
        return;
    }
    win->hasVisualViewport = false;
    win->visualViewport = {};
    AppInvalidate(win);
}

void WindowSetInsets(Window* win, Edges safeArea, Edges ime) {
    if (!win) {
        return;
    }
    win->safeAreaInsets = safeArea;
    win->imeInsets = ime;
    AppInvalidate(win);
}

const DragPayload* WindowActiveDrag(Ctx* cx) {
    if (!cx || !cx->win || !cx->win->activeDrag.IsValid()) {
        return nullptr;
    }
    return &cx->win->activeDrag;
}

bool WindowIsActive(Ctx* cx) {
    return (cx && cx->win) ? cx->win->active : true;
}

bool WindowIsTouchPress(Ctx* cx) {
    return cx && cx->win && cx->win->touchPress;
}

void WindowSetActive(Window* win, bool active) {
    if (!win) {
        return;
    }
    // Every notification, even one that changes nothing here: `active` starts
    // out true, so a window's first activation would otherwise go unheard.
    if (win->onActivation) {
        win->onActivation(win->onActivationData, win, active);
    }
    if (win->active == active) {
        return;
    }
    win->active = active;
    if (win->modifiers.alt) {
        win->altUsed = true;
    }
    if (!active) {
        WindowCancelPointerGesture(win);
        // Window::deactivate. Everything the keyboard was part-way through is
        // dropped, because its other half is going somewhere else: the rest
        // of a multi-stroke binding will be typed into whatever took the
        // focus, the character a taken keystroke was going to arrive as never
        // will, and the key held down over a focused element gets no release
        // here — so none of the three may be waiting when the window comes
        // back.
        KeymapClearPending();
        win->eatChar = false;
        win->eatReturn = false;
        win->eatSysChar = false;
        win->keyPressPending = false;
    }
    win->lastDrawTime = 0;
    AppInvalidate(win);
}

int WindowDragOverId(Ctx* cx) {
    return (cx && cx->win) ? cx->win->dragOverId : 0;
}

Point WindowDragOffset(Ctx* cx) {
    if (!cx || !cx->win) {
        return {};
    }
    return {cx->win->dragOffX, cx->win->dragOffY};
}

void WindowToggleInspector(Window* win) {
    if (!win) {
        return;
    }
    win->inspector.on = !win->inspector.on;
    // Toggling it on starts in picking mode, which is what the magnifier is
    // already pressed for in Rust.
    win->inspector.picking = win->inspector.on;
    if (!win->inspector.on) {
        win->inspector.hasPick = false;
        // A press that was still waiting for its frame to pick against
        // would otherwise settle into hasPick with the inspector off.
        win->inspector.pending = false;
    }
    AppInvalidate(win);
}

void WindowInspectorPick(Window* win, bool picking) {
    if (!win) {
        return;
    }
    win->inspector.picking = picking;
    AppInvalidate(win);
}

const InspectorState* WindowInspector(Ctx* cx) {
    return (cx && cx->win) ? &cx->win->inspector : nullptr;
}

void WindowOnUnhandledClick(Window* win, Listener l) {
    if (win) {
        win->onClick = l;
    }
}

void WindowOnMouseDown(Window* win, Listener l) {
    if (win) {
        win->onMouseDown = l;
    }
}

void WindowOnMouseUp(Window* win, Listener l) {
    if (win) {
        win->onMouseUp = l;
    }
}

void WindowOnMouseMove(Window* win, Listener l) {
    if (win) {
        win->onMouseMove = l;
    }
}

void WindowOnMouseExit(Window* win, Listener l) {
    if (win) {
        win->onMouseExit = l;
    }
}

// What WindowPost hands the main-thread queue. One allocation per post,
// freed by the run below whether the listener got to fire or not.
struct PostedTask {
    App* app = nullptr;
    Window* win = nullptr;
    Listener l = {};
    const void* ev = nullptr;
};

// Every post not yet run. A post sits in the main queue until the loop gets
// to it, and the App it was made against can be freed first — a test that
// tears its App down, or a worker whose `done` lands after AppFree — so
// finding the window in `t->app` would read freed memory. An App leaving
// disowns its posts here instead, and a disowned post is dropped unread.
static Mutex gPostedLock;
static Vec<PostedTask*> gPosted;

static void PostedForget(PostedTask* t) {
    gPostedLock.Lock();
    for (int i = 0; i < len(gPosted); i++) {
        if (gPosted[i] == t) {
            gPosted[i] = gPosted[len(gPosted) - 1];
            gPosted.len--;
            break;
        }
    }
    gPostedLock.Unlock();
}

static void PostedDisown(App* app) {
    gPostedLock.Lock();
    for (int i = 0; i < len(gPosted); i++) {
        if (gPosted[i]->app == app) {
            gPosted[i]->app = nullptr;
        }
    }
    gPostedLock.Unlock();
}

// The window is looked up by pointer rather than trusted: a post made from a
// worker can outlive the window it was made against, and there is no
// generation on a Window the way there is on an entity.
static bool WindowIsLive(App* app, Window* win) {
    if (!app || !win) {
        return false;
    }
    for (int i = 0; i < len(app->windows); i++) {
        if (app->windows[i] == win) {
            // A closed window stays in the list but takes no more work, as a
            // Rust WindowHandle::update on a closed window fails.
            return !win->closed;
        }
    }
    return false;
}

static void RunPostedTask(PostedTask* t) {
    PostedForget(t);
    if (WindowIsLive(t->app, t->win)) {
        // ListenerCall drops it again if the entity itself is gone.
        ListenerCall(t->app, t->win, t->l, t->ev);
    }
    Free(nullptr, t);
}

void WindowPost(Window* win, Listener l, const void* ev) {
    if (!win || !win->app || !l.IsValid()) {
        return;
    }
    auto* t = AllocArray<PostedTask>(1);
    if (!t) {
        return;
    }
    t->app = win->app;
    t->win = win;
    t->l = l;
    t->ev = ev;
    gPostedLock.Lock();
    VecAppend(gPosted, t);
    gPostedLock.Unlock();
    ExecPost(MkFunc0(RunPostedTask, t));
}

static int WindowArmTimer(Window* win, int ms, Listener l, bool repeat) {
    if (!win || ms <= 0 || !l.IsValid()) {
        return 0;
    }
    TimerSub t;
    t.id = win->nextTimerId++;
    t.ms = ms;
    t.dueAt = TimerNextDue(TimeNow(), ms, repeat);
    t.repeat = repeat;
    t.l = l;
    VecAppend(win->timers, t);
    PlatSetTimer(win, WindowTimerMs(win));
    return t.id;
}

int WindowSetInterval(Window* win, int ms, Listener l) {
    return WindowArmTimer(win, ms, l, true);
}

int WindowSetTimeout(Window* win, int ms, Listener l) {
    return WindowArmTimer(win, ms, l, false);
}

void WindowCancelTimer(Window* win, int id) {
    if (!win || id <= 0) {
        return;
    }
    for (int i = 0; i < len(win->timers); i++) {
        if (win->timers[i].id != id) {
            continue;
        }
        if (win->timersTicking) {
            // WindowTimerTick is walking the array; its sweep removes this.
            win->timers[i].id = 0;
            win->timers[i].dueAt = 0;
            win->timers[i].repeat = false;
            break;
        }
        for (int j = i + 1; j < len(win->timers); j++) {
            win->timers[j - 1] = win->timers[j];
        }
        win->timers.len--;
        break;
    }
    PlatSetTimer(win, WindowTimerMs(win));
}

void* WindowKeyedState(Window* win, uint32_t key, void* fresh, DropFn drop) {
    if (!win || !fresh || !drop) {
        if (fresh && drop) {
            drop(fresh);
        }
        return nullptr;
    }
    for (int i = 0; i < len(win->keyed); i++) {
        if (win->keyed[i].key == key) {
            drop(fresh);
            return win->keyed[i].ptr;
        }
    }
    KeyedSlot s = {};
    s.key = key;
    s.ptr = fresh;
    s.drop = drop;
    if (!VecAppend(win->keyed, s)) {
        drop(fresh);
        return nullptr;
    }
    return fresh;
}

void* WindowFrameKeyedState(Window* win, uint32_t key, void* fresh,
                            DropFn drop) {
    void* p = WindowKeyedState(win, key, fresh, drop);
    if (!p) {
        return nullptr;
    }
    for (int i = len(win->keyed) - 1; i >= 0; i--) {
        if (win->keyed[i].key == key) {
            win->keyed[i].frameScoped = true;
            win->keyed[i].frame = win->frameSeq;
            break;
        }
    }
    return p;
}

LaidOutHeight* UseLaidOutHeight(Ctx* cx, Str name, float fallback) {
    static const uint32_t kKind = HashClickId(StrL("laid-out-height"));
    LaidOutHeight* slot = cx && cx->win
                              ? FrameKeyedState<LaidOutHeight>(
                                    cx, KeyedKey(KeyedName(cx, name), kKind))
                              : nullptr;
    if (!slot) {
        return nullptr;
    }
    slot->built = slot->measured >= 0 ? slot->measured : fallback;
    slot->inset = 0;
    slot->contentBox = false;
    return slot;
}

bool LaidOutHeightObserve(LaidOutHeight* slot, float boxHeight) {
    if (!slot) {
        return false;
    }
    float h = boxHeight - slot->inset;
    if (h < 0) {
        h = 0;
    }
    slot->measured = h;
    // Half a DIP either way is the same height: a fractional box is not a
    // reason for another frame.
    if (fabsf(h - slot->built) <= 0.5f) {
        slot->chase = 0;
        return false;
    }
    // One more frame per change. A box whose height follows the number it
    // was built with would otherwise ask forever; it settles one frame late.
    if (slot->chase >= 1) {
        return false;
    }
    slot->chase++;
    return true;
}

static void LaidOutHeightPrePaint(PaintCtx* ctx, El* e, void* user) {
    auto* slot = (LaidOutHeight*)user;
    float boxH = e->h;
    if (slot && slot->contentBox) {
        float bt = e->style.border > e->style.borderT ? e->style.border
                                                      : e->style.borderT;
        float bb = e->style.border > e->style.borderB ? e->style.border
                                                      : e->style.borderB;
        boxH -= e->style.pad.top + e->style.pad.bottom + bt + bb;
    }
    // uniform_list binds its rows from the bounds it has just been given:
    // a box laid out at another height than it was built with is built again
    // here, inside the box it already has, rather than on the frame after.
    // Not inside a measure, which uses the scratch cache this lays out in.
    if (slot && slot->rebuild && !LayoutInScratchPass()) {
        float h = boxH - slot->inset;
        if (h < 0) {
            h = 0;
        }
        slot->measured = h;
        if (fabsf(h - slot->built) > 0.5f) {
            slot->built = h;
            slot->chase = 0;
            Ctx cx = slot->cx;
            if (slot->rebuild(slot->rebuildUser, &cx, e, h)) {
                IdsCollectChildren(e);
                LayoutEl(ctx, e, e->x, e->y, e->w, e->h, e->laidFont,
                         e->style.color);
            }
        }
        return;
    }
    if (LaidOutHeightObserve(slot, boxH) && ctx && ctx->window) {
        WindowRequestAnimationFrame(ctx->window);
    }
}

bool TrackLaidOutHeight(Ctx* cx, El* e, LaidOutHeight* slot) {
    return TrackLaidOutHeight(cx, e, slot, nullptr, nullptr);
}

bool TrackLaidOutHeight(Ctx* cx, El* e, LaidOutHeight* slot,
                        bool (*rebuild)(void* user, Ctx* cx, El* box,
                                        float height),
                        void* user) {
    if (!e || !slot || e->prePaint || e->customPaint) {
        return false;
    }
    slot->rebuild = rebuild;
    slot->rebuildUser = user;
    slot->cx = cx ? *cx : Ctx{};
    e->prePaint = &LaidOutHeightPrePaint;
    e->customUser = slot;
    return true;
}

void WindowKeyedSweep(Window* win) {
    if (!win) {
        return;
    }
    int keep = 0;
    for (int i = 0; i < len(win->keyed); i++) {
        KeyedSlot slot = win->keyed[i];
        if (!slot.frameScoped || slot.frame == win->frameSeq) {
            win->keyed[keep++] = slot;
            continue;
        }
        // Frame-scoped slots are always pointer slots with a drop function.
        if (slot.ptr && slot.drop) {
            slot.drop(slot.ptr);
        }
    }
    win->keyed.len = keep;
}

// window.use_keyed_state, when the state has to be an entity so timers and
// listeners can be bound to it. `fresh` is a new T the caller allocated; it is
// adopted on the first call for this key and deleted on every later one, which
// is how a C++ caller says Rust's `|_, cx| HoverCardState::new(..)` without a
// closure to defer it.
EntityId WindowKeyedEntity(Window* win, App* app, uint32_t key, void* fresh,
                           DropFn drop) {
    if (!win || !app) {
        if (fresh && drop) {
            drop(fresh);
        }
        return {};
    }
    for (int i = 0; i < len(win->keyed); i++) {
        if (win->keyed[i].key != key) {
            continue;
        }
        // Still ours only while the entity is alive; a recycled slot starts
        // over, the way a dropped keyed state does.
        if (EntityGet(app, win->keyed[i].entity)) {
            if (fresh && drop) {
                drop(fresh);
            }
            return win->keyed[i].entity;
        }
        win->keyed[i].entity = EntityNewRaw(app, fresh, nullptr, drop);
        return win->keyed[i].entity;
    }
    KeyedSlot s = {};
    s.key = key;
    s.entity = EntityNewRaw(app, fresh, nullptr, drop);
    VecAppend(win->keyed, s);
    return s.entity;
}

void* WindowMotionState(Window* win, uint32_t key, int size) {
    if (!win || size <= 0) {
        return nullptr;
    }
    for (int i = 0; i < len(win->motionSlots); i++) {
        if (win->motionSlots[i].key == key) {
            win->motionSlots[i].frame = win->frameSeq;
            return win->motionSlots[i].ptr;
        }
    }
    MotionSlotRec s = {};
    s.key = key;
    s.frame = win->frameSeq;
    s.ptr = AllocZero(1, size);
    VecAppend(win->motionSlots, s);
    return s.ptr;
}

uint32_t* WindowPlotAppearScopeToken(Window* win, uint32_t key) {
    return (uint32_t*)WindowMotionState(win, key, (int)sizeof(uint32_t));
}

uint32_t WindowPlotAppearScope(const Window* win) {
    if (!win || len(win->plotAppearScopes) == 0) {
        return 0;
    }
    return win->plotAppearScopes[len(win->plotAppearScopes) - 1];
}

void WindowMotionSweep(Window* win) {
    if (!win) {
        return;
    }
    int keep = 0;
    for (int i = 0; i < len(win->motionSlots); i++) {
        if (win->motionSlots[i].frame == win->frameSeq) {
            win->motionSlots[keep++] = win->motionSlots[i];
            continue;
        }
        Free(nullptr, win->motionSlots[i].ptr);
    }
    win->motionSlots.len = keep;
}

void WindowMotionFree(Window* win) {
    if (!win) {
        return;
    }
    for (int i = 0; i < len(win->motionSlots); i++) {
        Free(nullptr, win->motionSlots[i].ptr);
    }
    VecReset(win->motionSlots);
}

void WindowKeyedFree(Window* win) {
    if (!win) {
        return;
    }
    for (int i = 0; i < len(win->keyed); i++) {
        if (win->keyed[i].ptr) {
            if (win->keyed[i].drop) {
                win->keyed[i].drop(win->keyed[i].ptr);
            } else {
                // Entity-valued slots only carry their handle in `entity`;
                // pointer slots always have a drop function.
                Free(nullptr, win->keyed[i].ptr);
            }
        }
    }
    VecReset(win->keyed);
}

// ─── EventEmitter ─────────────────────────────────────────────────────────

// Vec is POD storage with no removal of its own; a subscription list is
// short and ordered, so the tail slides down.
static void SubRemoveAt(App* app, int ix) {
    for (int k = ix; k + 1 < len(app->subs); k++) {
        app->subs[k] = app->subs[k + 1];
    }
    app->subs.len--;
}

static void ObserverRemoveAt(App* app, int ix) {
    for (int k = ix; k + 1 < len(app->observers); k++) {
        app->observers[k] = app->observers[k + 1];
    }
    app->observers.len--;
}

// Rust drops an entity's observers and subscriptions with it, at either
// end. Without this the lists only grow, and every notify walks all of it.
// Walks over the lists find entries by id each time, so compacting here
// while a handler runs is safe.
static void DropFrom(Vec<EntitySub>& list, EntityId id) {
    int keep = 0;
    for (int i = 0; i < len(list); i++) {
        const EntitySub& s = list[i];
        if (s.emitter == id || s.handler.view == id) {
            continue;
        }
        list[keep++] = list[i];
    }
    list.len = keep;
}

static void DropListenersOf(App* app, EntityId id) {
    DropFrom(app->observers, id);
    DropFrom(app->subs, id);
}

Subscription EntityObserveRaw(App* app, EntityId observed, Listener handler) {
    Subscription sub;
    if (!app || !observed.IsValid() || !handler.IsValid()) {
        return sub;
    }
    EntitySub s;
    s.id = app->nextSubId++;
    s.emitter = observed;
    s.handler = handler;
    VecAppend(app->observers, s);
    sub.id = s.id;
    return sub;
}

void EntityUnobserve(App* app, Subscription sub) {
    if (!app || !sub.IsValid()) {
        return;
    }
    for (int i = 0; i < len(app->observers); i++) {
        if (app->observers[i].id == sub.id) {
            ObserverRemoveAt(app, i);
            return;
        }
    }
}

// Stale ones swept first: an observer whose entity has gone is not one.
int EntityObserverCount(App* app, EntityId observed) {
    if (!app) {
        return 0;
    }
    int n = 0;
    for (int i = len(app->observers) - 1; i >= 0; i--) {
        if (!EntityGet(app, app->observers[i].handler.view)) {
            ObserverRemoveAt(app, i);
            continue;
        }
        if (app->observers[i].emitter == observed) {
            n++;
        }
    }
    return n;
}

Subscription EntitySubscribeRaw(App* app, EntityId emitter,
                                const void* eventType, Listener handler) {
    Subscription sub;
    if (!app || !emitter.IsValid() || !eventType || !handler.IsValid()) {
        return sub;
    }
    EntitySub s;
    s.id = app->nextSubId++;
    s.emitter = emitter;
    s.eventType = eventType;
    s.handler = handler;
    VecAppend(app->subs, s);
    sub.id = s.id;
    return sub;
}

void EntityUnsubscribe(App* app, Subscription sub) {
    if (!app || !sub.IsValid()) {
        return;
    }
    for (int i = 0; i < len(app->subs); i++) {
        if (app->subs[i].id == sub.id) {
            SubRemoveAt(app, i);
            return;
        }
    }
}

// A subscription is dead once either end of it is: Rust drops the whole list
// with the emitter, and a Subscription with the subscriber.
static void SweepSubs(App* app) {
    for (int i = len(app->subs) - 1; i >= 0; i--) {
        const EntitySub& s = app->subs[i];
        if (!EntityGet(app, s.emitter) || !EntityGet(app, s.handler.view)) {
            SubRemoveAt(app, i);
        }
    }
}

void EntityEmitRaw(App* app, Window* win, EntityId emitter,
                   const void* eventType, const void* ev) {
    if (!app || !emitter.IsValid() || !eventType) {
        return;
    }
    SweepSubs(app);
    // Oldest first, and over a copy of the handles: a handler is allowed to
    // subscribe or unsubscribe, and the list moving under the walk would
    // otherwise skip or repeat one.
    int n = len(app->subs);
    if (n <= 0) {
        return;
    }
    Subscription ids[64];
    int nIds = 0;
    for (int i = 0; i < n && nIds < 64; i++) {
        if (app->subs[i].emitter == emitter &&
            app->subs[i].eventType == eventType) {
            ids[nIds++].id = app->subs[i].id;
        }
    }
    for (int k = 0; k < nIds; k++) {
        for (int i = 0; i < len(app->subs); i++) {
            if (app->subs[i].id != ids[k].id) {
                continue;
            }
            Listener l = app->subs[i].handler;
            ListenerCall(app, win, l, ev);
            break;
        }
    }
}

int EntitySubscriberCount(App* app, EntityId emitter) {
    if (!app || !emitter.IsValid()) {
        return 0;
    }
    SweepSubs(app);
    int n = 0;
    for (int i = 0; i < len(app->subs); i++) {
        if (app->subs[i].emitter == emitter) {
            n++;
        }
    }
    return n;
}

} // namespace gpui
