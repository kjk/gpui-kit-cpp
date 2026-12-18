#include "base/nav_stack.h"

namespace gpui {

// ─── state ────────────────────────────────────────────────────────────────

Entity<NavStackState> NavStackStateNew(App* app) {
    Entity<NavStackState> e = EntityNewState<NavStackState>(app);
    NavStackState* s = e.Get(app);
    if (s) {
        s->self = e;
    }
    return e;
}

// The top view with its position, before an operation moves it.
static bool NavTop(const NavStackState* s, EntityId* view, int* index) {
    int depth = s->Depth();
    if (depth <= 0) {
        return false;
    }
    *view = s->Current();
    *index = depth - 1;
    return true;
}

// Keep the popped page while navigation moves to its predecessor.
static bool NavBackOne(NavStackState* s, EntityId* view) {
    *view = s->Current();
    return s->history.Back();
}

// cx.emit(event) + cx.notify() inside `stack.update(..)`: what notifies is the
// stack, so its observers run, not whichever view called in.
static void NavEmit(NavStackState* s, Ctx* cx, NavStackEvent event) {
    EntityEmit(cx->app, cx->win, s->self, &event);
    if (s->self.IsValid()) {
        NotifyEntity(cx->app, s->self.id, cx->win);
    } else {
        Notify(cx);
    }
}

// Records the change: `outgoing` stays mounted until its exit transition
// finishes, or not at all for an immediate change. A change already in transit
// is superseded, so at most one outgoing view is ever mounted; the element
// reverses its presence from wherever it is.
static void NavFinish(NavStackState* s, Ctx* cx, bool hasOutgoing,
                      EntityId outgoing, int index, int position,
                      NavOperation operation, NavMotion motion,
                      NavStackEvent event) {
    s->hasTransit = hasOutgoing;
    if (hasOutgoing) {
        s->transit = {outgoing, index, position, operation, motion};
    } else {
        s->transit = {};
    }
    NavEmit(s, cx, event);
}

static NavEntry NavEntryNew(EntityId view) {
    NavEntry entry;
    entry.view = view;
    return entry;
}

void NavStackPush(NavStackState* s, Ctx* cx, EntityId view, NavMotion motion) {
    EntityId outgoing = {};
    int index = 0;
    bool hasOutgoing = NavTop(s, &outgoing, &index);
    int position = hasOutgoing ? index + s->evicted : 0;
    int before = s->Depth();
    s->history.Push(NavEntryNew(view));
    // At its cap History drops the oldest entry instead of growing, which
    // is the only push that leaves the depth unchanged.
    if (s->Depth() == before) {
        s->evicted++;
    }
    NavFinish(s, cx, hasOutgoing, outgoing, index, position, NavOperation::Push,
              motion, NavStackEvent::Pushed);
}

EntityId NavStackPop(NavStackState* s, Ctx* cx, NavMotion motion) {
    if (s->Depth() <= 1) {
        return {};
    }
    EntityId popped = {};
    int index = 0;
    bool hasPopped = NavTop(s, &popped, &index);
    EntityId undone = {};
    if (!NavBackOne(s, &undone)) {
        return {};
    }
    NavFinish(s, cx, hasPopped, popped, index, index + s->evicted,
              NavOperation::Pop, motion, NavStackEvent::Popped);
    return popped;
}

Vec<EntityId> NavStackPopToRoot(NavStackState* s, Ctx* cx, NavMotion motion) {
    EntityId outgoing = {};
    int index = 0;
    bool hasOutgoing = NavTop(s, &outgoing, &index);
    Vec<EntityId> popped;
    while (s->Depth() > 1) {
        EntityId view = {};
        if (!NavBackOne(s, &view)) {
            break;
        }
        VecAppend(popped, view);
    }
    if (len(popped) <= 0) {
        return popped;
    }
    NavFinish(s, cx, hasOutgoing, outgoing, index, index + s->evicted,
              NavOperation::Pop, motion, NavStackEvent::Popped);
    // Rust reverses the vector before returning it: root-side first.
    for (int i = 0, j = len(popped) - 1; i < j; i++, j--) {
        EntityId tmp = popped[i];
        popped[i] = popped[j];
        popped[j] = tmp;
    }
    return popped;
}

EntityId NavStackForward(NavStackState* s, Ctx* cx, NavMotion motion) {
    EntityId outgoing = {};
    int index = 0;
    bool hasOutgoing = NavTop(s, &outgoing, &index);
    int position = hasOutgoing ? index + s->evicted : 0;
    int before = s->Depth();
    NavEntry redone;
    if (!s->history.Forward(&redone)) {
        return {};
    }
    if (s->Depth() == before) {
        s->evicted++;
    }
    EntityId view = redone.view;
    NavFinish(s, cx, hasOutgoing, outgoing, index, position, NavOperation::Push,
              motion, NavStackEvent::Forwarded);
    return view;
}

EntityId NavStackReplace(NavStackState* s, Ctx* cx, EntityId view,
                         NavMotion motion) {
    EntityId replaced = {};
    int index = 0;
    if (!NavTop(s, &replaced, &index)) {
        NavStackPush(s, cx, view, motion);
        return {};
    }
    s->history.ReplaceCurrent(NavEntryNew(view));
    if (replaced == view) {
        // The current page remains mounted in the same position.
        NavEmit(s, cx, NavStackEvent::Replaced);
        return replaced;
    }
    NavFinish(s, cx, true, replaced, index, index + s->evicted,
              NavOperation::Replace, motion, NavStackEvent::Replaced);
    return replaced;
}

void NavStackClear(NavStackState* s, Ctx* cx) {
    s->history.Clear();
    s->hasTransit = false;
    s->transit = {};
    NavEmit(s, cx, NavStackEvent::Cleared);
}

// ─── presence ─────────────────────────────────────────────────────────────

// motion/presence.rs is the sampler: NavStack asks the motion core for a
// mount/unmount transition per page, exactly as Rust's
// `Presence::new(id, present).transition(t).sample(window, cx)` does.
static PresenceSample NavSamplePresence(Ctx* cx, uint32_t key, bool present,
                                        const motion::Transition& t) {
    return Presence::New(key, present).Transition(t).Sample(cx);
}

// Position distinguishes separate stack entries that mount the same view.
// The outgoing page keeps the position its presence previously used.
static uint32_t NavPageKey(EntityId view, int index) {
    uint32_t id = (uint32_t)HashClickId(StrL("nav-stack")) * 31u +
                  ((uint32_t)view.index * 2654435761u ^ view.gen);
    id = id * 31u + (uint32_t)index;
    return id * 31u + (uint32_t)HashClickId(StrL("__presence"));
}

// ─── element ──────────────────────────────────────────────────────────────

NavStack* NavStack::New(Ctx* cx, Entity<NavStackState> state) {
    NavStack* n = ArenaNew<NavStack>(cx->a);
    n->cx = cx;
    n->state = state;
    return n;
}

NavStack* NavStack::Transition(const motion::Transition& value) {
    transition = value;
    hasTransition = true;
    return this;
}

NavStack* NavStack::Item(NavItemFn fn, void* userData) {
    item = fn;
    user = userData;
    return this;
}

// NavPage's own render: absolute, inset 0, with the view as its child. The
// item renderer refines what comes back.
static El* NavBuildPage(NavStack* stack, EntityId view, int index,
                        PresencePhase phase, bool hasOperation,
                        NavOperation operation, float progress) {
    Ctx* cx = stack->cx;
    El* box = Div(cx->a)->SizeFull()->Absolute()->Top(0)->Left(0)->Child(
        EntityRender(cx->app, cx->win, cx->a, view));
    NavPage page;
    page.view = view;
    page.index = index;
    page.phase = phase;
    page.operation = operation;
    page.hasOperation = hasOperation;
    page.progress = progress;
    page.el = box;
    if (!stack->item) {
        return box;
    }
    El* refined = stack->item(stack->user, cx, page);
    return refined ? refined : box;
}

El* NavStack::IntoEl() {
    Arena* a = cx->a;
    // Rust's `.relative()`: an El here is relative unless it says Absolute, so
    // the two views of a transition already overlap inside this box.
    El* root = Div(a);
    NavStackState* s = state.Get(cx);
    if (!s) {
        return root;
    }
    s->self = state;

    EntityId current = s->Current();
    int index = s->Depth() - 1;
    NavTransit transit = s->transit;
    bool hasTransit = s->hasTransit;

    bool immediate = MotionReduced(cx->app) || !hasTransition ||
                     (hasTransit && transit.motion == NavMotion::Immediate);
    motion::Transition timing =
        immediate ? motion::Transition::New(0) : transition;

    // Each mounted page keeps its own presence, so an interrupted change
    // reverses every page from where it is. The current view is sampled
    // every frame too: a view brought back by Forward or revealed by Pop
    // starts its next exit from wherever it is, and with nothing changing
    // it settles on the spot (the root does not animate in).
    PresenceSample enteringSample = {};
    bool hasEntering = false;
    if (current.IsValid()) {
        motion::Transition enter =
            hasTransit ? timing : motion::Transition::New(0);
        enteringSample = NavSamplePresence(
            cx, NavPageKey(current, index + s->evicted), true, enter);
        hasEntering = true;
    }

    // The change lasts until both pages have finished. After an interruption
    // the outgoing exit and the incoming entrance can have different lengths,
    // and the page that was brought in must not snap to its end while it is
    // still moving.
    bool changing = false;
    float exitingProgress = 1.f;
    float enteringProgress = 1.f;
    if (hasTransit) {
        PresenceSample sample = NavSamplePresence(
            cx, NavPageKey(transit.outgoing, transit.position), false, timing);
        bool enteringRunning =
            hasEntering && enteringSample.status != MotionStatus::Finished;
        if (sample.ShouldRender() || enteringRunning) {
            changing = true;
            exitingProgress = 1.f - sample.progress;
            enteringProgress = hasEntering ? enteringSample.progress : 1.f;
        } else {
            s->hasTransit = false;
            hasTransit = false;
        }
    }

    if (!current.IsValid()) {
        return root;
    }

    if (!changing) {
        root->Child(NavBuildPage(this, current, index, PresencePhase::Present,
                                 false, NavOperation::Push, 1.f));
        return root;
    }

    // A pushed or replacing view paints over what it covers; a popped view
    // paints over what it reveals. The item renderer is called in that order,
    // which is the order Rust fills its `items` vector in.
    if (transit.operation == NavOperation::Pop) {
        root->Child(NavBuildPage(this, current, index, PresencePhase::Entering,
                                 true, transit.operation, enteringProgress));
        root->Child(NavBuildPage(this, transit.outgoing, transit.index,
                                 PresencePhase::Exiting, true,
                                 transit.operation, exitingProgress));
    } else {
        root->Child(NavBuildPage(this, transit.outgoing, transit.index,
                                 PresencePhase::Exiting, true,
                                 transit.operation, exitingProgress));
        root->Child(NavBuildPage(this, current, index, PresencePhase::Entering,
                                 true, transit.operation, enteringProgress));
    }
    // Neither page takes pointer input while the change runs: the outgoing one
    // is on its way out, and the incoming one is not yet where it will be.
    // gpui's occlude() is StopMouseDown here.
    root->Child(
        Div(a)->SizeFull()->Absolute()->Top(0)->Left(0)->StopMouseDown());
    return root;
}

} // namespace gpui
