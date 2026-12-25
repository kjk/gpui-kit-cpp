#include "base/tooltip.h"
#include "base/animation.h"
#include "base/element_ext.h"

#include <math.h>

namespace gpui {

El* Tooltip::New(Ctx* cx, Str id) {
    return UiRoot(cx->a, id, 0)->Role(AccessibilityRole::Tooltip);
}

TooltipTransition TooltipTransition::Enter(uint64_t value) {
    TooltipTransition out;
    out.epoch = value;
    return out;
}

TooltipTransition TooltipTransition::Switch(uint64_t value, Bounds from,
                                            Bounds to) {
    TooltipTransition out;
    out.kind = TooltipTransitionKind::Switch;
    out.epoch = value;
    out.previous = from;
    out.current = to;
    return out;
}

TooltipRequest TooltipRequest::New(Bounds bounds, TooltipBuilder fn,
                                   void* data) {
    TooltipRequest out;
    out.triggerBounds = bounds;
    out.build = fn;
    out.buildData = data;
    return out;
}

TooltipRequest TooltipRequest::Text(Bounds bounds, Str value) {
    TooltipRequest out;
    out.triggerBounds = bounds;
    out.text = value;
    return out;
}

TooltipDefaults& TooltipDefaults::WithShowDelay(int ms) {
    showDelayMs = ms;
    return *this;
}

TooltipDefaults& TooltipDefaults::WithGracePeriod(int ms) {
    gracePeriodMs = ms;
    return *this;
}

TooltipDefaults& TooltipDefaults::WithMoveTransition(bool enabled) {
    moveTransition = enabled;
    return *this;
}

void TooltipDefaults::Install(App* app) const {
    if (TooltipDefaults* slot = AppGlobalEnsure<TooltipDefaults>(app)) {
        *slot = *this;
    }
}

TooltipDefaults TooltipDefaults::Global(const App* app) {
    const TooltipDefaults* installed = AppGlobalGet<TooltipDefaults>(app);
    return installed ? *installed : TooltipDefaults{};
}

TooltipRequest& TooltipRequest::WithPlacement(gpui::Placement value) {
    preferredPlacement = value;
    hasPreferredPlacement = true;
    return *this;
}

TooltipRequest& TooltipRequest::Placement(gpui::Placement value) {
    return WithPlacement(value);
}

TooltipRequest& TooltipRequest::WithOffset(float value) {
    offset = value;
    return *this;
}

TooltipRequest& TooltipRequest::WithShowDelay(int ms) {
    hasShowDelay = true;
    showDelayMs = ms;
    return *this;
}

static void TooltipRequestClear(TooltipRequest* request) {
    if (!request) {
        return;
    }
    StrFree(request->text);
    StrFree(request->shortcut);
    *request = {};
}

static void TooltipRequestCopy(TooltipRequest* into,
                               const TooltipRequest& request) {
    TooltipRequestClear(into);
    *into = request;
    into->text = StrDup(request.text);
    into->shortcut = StrDup(request.shortcut);
}

static void TooltipRequestMove(TooltipRequest* into, TooltipRequest* from) {
    TooltipRequestClear(into);
    *into = *from;
    *from = {};
}

struct TooltipRendererDefault {
    TooltipRenderer renderer = nullptr;
};

void TooltipInstallRenderer(App* app, TooltipRenderer renderer) {
    if (auto* slot = AppGlobalEnsure<TooltipRendererDefault>(app)) {
        slot->renderer = renderer;
    }
}

TooltipOverlay::~TooltipOverlay() {
    TooltipRequestClear(&content);
    TooltipRequestClear(&pending);
}

TooltipOverlay* TooltipOverlay::RenderWith(TooltipRenderer value, void* data) {
    renderer = value;
    rendererData = data;
    return this;
}

uint64_t TooltipOverlay::NextEpoch() {
    return ++epoch;
}

template <typename T, typename E>
static Listener TooltipTimerListener(Ctx* cx, void (*fn)(T*, Ctx*, const E*)) {
    Listener out;
    out.SetFn(fn);
    out.view = cx->self;
    return out;
}

static void TooltipCancelShow(Window* window, TooltipOverlay* overlay) {
    if (overlay->showTask) {
        WindowCancelTimer(window, overlay->showTask);
        overlay->showTask = 0;
    }
}

static void TooltipCancelHide(Window* window, TooltipOverlay* overlay) {
    if (overlay->hideTask) {
        WindowCancelTimer(window, overlay->hideTask);
        overlay->hideTask = 0;
    }
}

void TooltipOverlay::RequestShow(const TooltipRequest& request, Window* window,
                                 Ctx* cx) {
    if (!enabled) {
        return;
    }
    TooltipCancelHide(window, this);
    int showDelay =
        request.hasShowDelay
            ? request.showDelayMs
            : TooltipDefaults::Global(window ? window->app : nullptr)
                  .showDelayMs;
    bool wasVisible = hasContent;
    if (wasVisible || hadRecentTooltip || showDelay <= 0) {
        TooltipCancelShow(window, this);
        hasPreviousBounds = wasVisible;
        if (wasVisible) {
            previousBounds = content.triggerBounds;
        }
        TooltipRequestCopy(&content, request);
        TooltipRequestClear(&pending);
        hasContent = true;
        hasPending = false;
        isSwitching = wasVisible;
        animationEpoch++;
        Notify(cx);
        return;
    }

    TooltipCancelShow(window, this);
    TooltipRequestCopy(&pending, request);
    hasPending = true;
    hasPreviousBounds = false;
    isSwitching = false;
    NextEpoch();
    showTask = WindowSetTimeout(
        window, showDelay, TooltipTimerListener(cx, &TooltipOverlay::OnShow));
}

void TooltipOverlay::RequestHide(Window* window, Ctx* cx) {
    TooltipCancelShow(window, this);
    if (hasPending) {
        TooltipRequestClear(&pending);
        hasPending = false;
    }
    if (!hasContent || hideTask) {
        return;
    }
    NextEpoch();
    hadRecentTooltip = true;
    int grace = TooltipDefaults::Global(window ? window->app : nullptr)
                    .gracePeriodMs;
    if (grace <= 0) {
        TooltipRequestClear(&content);
        hasContent = false;
        hasPreviousBounds = false;
        hadRecentTooltip = false;
        isSwitching = false;
        Notify(cx);
        return;
    }
    hideTask = WindowSetTimeout(
        window, grace, TooltipTimerListener(cx, &TooltipOverlay::OnHide));
}

void TooltipOverlay::Hide(Ctx* cx) {
    bool changed = hasContent || hasPending || hasPreviousBounds ||
                   hadRecentTooltip || showTask || hideTask;
    TooltipCancelShow(cx->win, this);
    TooltipCancelHide(cx->win, this);
    TooltipRequestClear(&content);
    TooltipRequestClear(&pending);
    hasContent = false;
    hasPending = false;
    hasPreviousBounds = false;
    hadRecentTooltip = false;
    isSwitching = false;
    if (changed) {
        Notify(cx);
    }
}

void TooltipOverlay::OnShow(TooltipOverlay* self, Ctx* cx, const TickEvent*) {
    self->showTask = 0;
    if (!self->hasPending) {
        return;
    }
    TooltipRequestMove(&self->content, &self->pending);
    self->hasContent = true;
    self->hasPending = false;
    self->hasPreviousBounds = false;
    self->isSwitching = false;
    self->animationEpoch++;
    Notify(cx);
}

void TooltipOverlay::OnHide(TooltipOverlay* self, Ctx* cx, const TickEvent*) {
    self->hideTask = 0;
    TooltipRequestClear(&self->content);
    self->hasContent = false;
    self->hasPreviousBounds = false;
    self->hadRecentTooltip = false;
    self->isSwitching = false;
    Notify(cx);
}

// shadow_md, which tooltip.rs puts on the popup.
static const BoxShadow kTooltipShadowMd[2] = {
    {0, 4.f, 6.f, -1.f, {0, 0, 0, 26}, false},
    {0, 2.f, 4.f, -2.f, {0, 0, 0, 26}, false},
};

static El* TooltipTextView(Ctx* cx, Str text, Str shortcut) {
    const RuntimeStyle& theme = RuntimeStyleNow(cx->app);
    El* tooltip = Tooltip::New(cx, StrL("tooltip-popup"))
                      ->FlexRow()
                      ->ItemsCenter()
                      ->Margin(Rems(cx, 0.75f))
                      ->Bg(theme.popover)
                      ->Fg(theme.popoverForeground)
                      ->Border(1, theme.border)
                      ->Shadows(kTooltipShadowMd, 2)
                      ->Radius(theme.radius)
                      ->PadX(Rems(cx, 0.5f))
                      ->PadY(Rems(cx, 0.125f))
                      ->Font(14)
                      ->Gap(Rems(cx, 0.75f))
                      ->Child(TextEl(cx->a, text));
    if (len(shortcut)) {
        tooltip->Child(TextEl(cx->a, shortcut)
                           ->Font(12)
                           ->Fg(theme.mutedForeground)
                           ->Shrink(0));
    }
    return tooltip;
}

static El* TooltipRenderLink(const TooltipRequest& request, Ctx* cx) {
    Ctx owner = *cx;
    owner.self = request.linkOwner;
    if (owner.self.IsValid() && !EntityGet(owner.app, owner.self)) {
        return nullptr;
    }
    // Rust retains a tooltip view entity. The C++ builder supplies the
    // frame-local elements and can keep its application state in the owner.
    El* view = request.buildLink(&owner, request.text, request.buildData);
    if (!view) {
        return nullptr;
    }
    // GPUI's native tooltip starts one DIP below and to the right of the
    // pointer. Each axis can flip independently to stay in the viewport.
    Size size = MeasureEl(&cx->win->paint, view);
    WinSize viewport = WindowSize(cx->win);
    float x = request.triggerBounds.x + 1;
    float y = request.triggerBounds.y + 1;
    if (x + size.w > viewport.dipW) {
        x = std::max(0.f, x - size.w - 2);
    }
    if (y + size.h > viewport.dipH) {
        y = std::max(0.f, y - size.h - 2);
    }
    return Div(cx->a)
        ->Fixed()
        ->Left(x)
        ->Top(y)
        ->W(size.w)
        ->H(size.h)
        ->DeferredLayer(kPaintLayerTooltip)
        ->Child(view);
}

struct TooltipSizeMotion {
    uint64_t switchEpoch = 0;
    Bounds drawn = {};
    Size start = {};
};

static constexpr float kTooltipEnterMs = 150.f;
static constexpr float kTooltipSlideMs = 200.f;
static constexpr float kTooltipSameRow = 10.f;

El* TooltipRenderAnimated(Ctx* cx, El* view,
                          const TooltipTransition& transition, void*) {
    TempStr scope = fmt("tooltip-motion-%d-%u", cx->self.index, cx->self.gen);
    auto* motion =
        KeyedState<TooltipSizeMotion>(cx, (uint32_t)HashClickId(scope));
    El* element = Div(cx->a)->Child(view)->BoundsOut(&motion->drawn);
    if (transition.kind != TooltipTransitionKind::Switch) {
        EffectTransition::New(cx, kTooltipEnterMs)
            ->Ease(&EaseOutCubic)
            ->SlideY(4.f, 0.f)
            ->Fade(0.f, 1.f)
            ->Apply(element, fmt("%s-enter-%llu", scope,
                                 (unsigned long long)transition.epoch));
        return element->PaintOffset(0.f, element->style.absTop);
    }
    if (fabsf(transition.current.y - transition.previous.y) >=
            kTooltipSameRow ||
        !TooltipDefaults::Global(cx->app).MoveTransition()) {
        return element;
    }
    if (motion->switchEpoch != transition.epoch) {
        motion->switchEpoch = transition.epoch;
        motion->start = {motion->drawn.w, motion->drawn.h};
    }
    float dx = transition.current.CenterX() - transition.previous.CenterX();
    auto* effect = EffectTransition::New(cx, kTooltipSlideMs)
                       ->Ease(&EaseInOutCubic)
                       ->SlideX(-dx, 0.f);
    if (motion->start.w > 0.f && motion->start.h > 0.f) {
        Size to = MeasureEl(&cx->win->paint, element);
        if (motion->start.w != to.w || motion->start.h != to.h) {
            element->ClipX()->ClipY();
            if (motion->start.h == to.h) {
                // Keep the content's natural line breaks as its width clips.
                view->MinW(to.w)->Shrink(0);
            }
            effect->Width(motion->start.w, to.w)->Height(motion->start.h, to.h);
        }
    }
    effect->Apply(element, fmt("%s-slide-%llu", scope,
                               (unsigned long long)transition.epoch));
    return element->PaintOffset(element->style.absLeft, 0.f);
}

El* TooltipOverlay::Render(TooltipOverlay* self, Ctx* cx) {
    if (!self->hasContent) {
        return nullptr;
    }
    if (self->content.buildLink) {
        return TooltipRenderLink(self->content, cx);
    }
    El* view =
        self->content.build
            ? self->content.build(cx, self->content.buildData)
            : TooltipTextView(cx, self->content.text, self->content.shortcut);
    if (!view) {
        return nullptr;
    }
    TooltipTransition transition =
        self->isSwitching && self->hasPreviousBounds
            ? TooltipTransition::Switch(self->animationEpoch,
                                        self->previousBounds,
                                        self->content.triggerBounds)
            : TooltipTransition::Enter(self->animationEpoch);
    TooltipRenderer renderer = self->renderer;
    if (!renderer) {
        auto* installed = AppGlobalGet<TooltipRendererDefault>(cx->app);
        if (installed) renderer = installed->renderer;
    }
    El* rendered = renderer ? renderer(cx, view, transition, self->rendererData)
                            : Div(cx->a)->Child(view);
    TooltipPositioner* positioner =
        TooltipPositioner::New(cx, self->content.triggerBounds)
            ->Offset(self->content.offset);
    if (self->content.hasPreferredPlacement) {
        positioner->Placement(self->content.preferredPlacement);
    }
    return positioner->Child(rendered)
        ->IntoEl()
        ->DeferredLayer(kPaintLayerTooltip);
}

TooltipPositioner* TooltipPositioner::New(Ctx* cx, Bounds triggerBounds) {
    TooltipPositioner* out = ArenaNew<TooltipPositioner>(cx->a);
    out->positioner = Positioner::Side(cx, triggerBounds)
                          ->Margin(kTooltipWindowMargin);
    return out;
}

TooltipPositioner* TooltipPositioner::Placement(gpui::Placement value) {
    positioner->Placement(value);
    return this;
}

TooltipPositioner* TooltipPositioner::Offset(float value) {
    positioner->Offset(value);
    return this;
}

TooltipPositioner* TooltipPositioner::Child(El* child) {
    positioner->Child(child);
    return this;
}

El* TooltipPositioner::IntoEl() {
    return positioner->IntoEl();
}

static TooltipOverlay* TooltipGet(Window* win) {
    if (!win || !win->app) {
        return nullptr;
    }
    if (!win->tooltip.IsValid()) {
        Entity<TooltipOverlay> overlay = EntityNew<TooltipOverlay>(win->app);
        win->tooltip = overlay.id;
    }
    return (TooltipOverlay*)EntityGet(win->app, win->tooltip);
}

static Ctx TooltipContext(Window* win, EntityId self) {
    Ctx cx;
    cx.app = win->app;
    cx.win = win;
    cx.a = win->frameArena;
    cx.self = self;
    return cx;
}

// The overlay the window's root view owns (ShellRoot::tooltip_overlay), while
// it has one and it is alive.
static TooltipOverlay* TooltipRootOverlay(Window* win) {
    if (!win || !win->app || !win->rootTooltip.IsValid()) {
        return nullptr;
    }
    return (TooltipOverlay*)EntityGet(win->app, win->rootTooltip);
}

static TooltipOverlay* TooltipWindowOverlay(Window* win) {
    if (!win || !win->app || !win->tooltip.IsValid()) {
        return nullptr;
    }
    return (TooltipOverlay*)EntityGet(win->app, win->tooltip);
}

void TooltipUpdateLinkAtPointer(Window* win) {
    TooltipOverlay* overlay = TooltipWindowOverlay(win);
    const HitRect* hit = nullptr;
    if (win->pointerInWindow && !win->lastInputKeyboard &&
        win->paint.hasLinkTooltipHits) {
        hit = HitTestRect(&win->paint, win->mouseX, win->mouseY);
    }
    const LinkTooltipTarget* target = hit ? hit->linkTooltip : nullptr;
    if (!target) {
        if (overlay && overlay->hasContent && overlay->content.buildLink) {
            Ctx cx = TooltipContext(win, win->tooltip);
            overlay->Hide(&cx);
            WindowRequestAnimationFrame(win);
        }
        return;
    }
    if (!overlay) {
        overlay = TooltipGet(win);
    }
    if (!overlay || !overlay->enabled) {
        return;
    }
    if (TooltipOverlay* root = TooltipRootOverlay(win)) {
        Ctx cx = TooltipContext(win, win->rootTooltip);
        root->Hide(&cx);
    }
    Ctx cx = TooltipContext(win, win->tooltip);
    Bounds anchor = {win->mouseX, win->mouseY, 0, 0};
    Bounds rendering =
        target->rendering ? target->rendering->Bounds() : hit->bounds;
    TooltipRequest& current = overlay->content;
    const Bounds& old = current.linkRendering;
    if (overlay->hasContent && current.buildLink == target->build &&
        current.linkOwner == target->owner &&
        current.buildData == target->data && StrEq(current.text, target->url) &&
        old.x == rendering.x && old.y == rendering.y && old.w == rendering.w &&
        old.h == rendering.h) {
        TooltipCancelHide(win, overlay);
        if (current.triggerBounds.x != anchor.x || current.triggerBounds
                                                           .y != anchor.y) {
            current.triggerBounds = anchor;
            Notify(&cx);
        }
        return;
    }
    TooltipRequest request = TooltipRequest::Text(anchor, target->url);
    request.buildLink = target->build;
    request.linkOwner = target->owner;
    request.linkRendering = rendering;
    request.buildData = target->data;
    overlay->RequestShow(request.WithShowDelay(0), win, &cx);
    WindowRequestAnimationFrame(win);
}

void TooltipRequestShow(Window* win, Str text, Bounds triggerBounds,
                        int placement, bool rootLayer, int showDelayMs,
                        Str shortcut, uint32_t triggerPath) {
    // Hover tooltips are a mouse's: a finger's tap leaves the pointer
    // resting where it was, and one would pop up there unasked.
    if (win && win->pointerFromTouch && !win->lastInputKeyboard) {
        TooltipRequestHide(win);
        return;
    }
    // A trigger the root view drew asks the root's overlay; any other, or one
    // in a window whose root has none, the window's.
    TooltipOverlay* overlay = rootLayer ? TooltipRootOverlay(win) : nullptr;
    EntityId id = overlay ? win->rootTooltip : EntityId{};
    if (!overlay) {
        overlay = TooltipGet(win);
        id = win ? win->tooltip : EntityId{};
    }
    if (!overlay) {
        return;
    }
    // One tooltip at a time: the other layer lets go of whatever it held.
    TooltipOverlay* other = overlay == TooltipRootOverlay(win)
                                ? TooltipWindowOverlay(win)
                                : TooltipRootOverlay(win);
    if (other && (other->hasContent || other->hasPending)) {
        EntityId otherId =
            other == TooltipRootOverlay(win) ? win->rootTooltip : win->tooltip;
        Ctx otherCx = TooltipContext(win, otherId);
        other->Hide(&otherCx);
    }
    // Re-entering the same visible trigger only cancels its pending hide.
    if (overlay->hasContent && overlay->content.text.s &&
        overlay->content.triggerPath == triggerPath &&
        base::StrEq(overlay->content.text, text) &&
        base::StrEq(overlay->content.shortcut, shortcut) &&
        overlay->content.triggerBounds.x == triggerBounds.x &&
        overlay->content.triggerBounds.y == triggerBounds.y &&
        overlay->content.triggerBounds.w == triggerBounds.w &&
        overlay->content.triggerBounds.h == triggerBounds.h) {
        TooltipCancelHide(win, overlay);
        return;
    }
    Ctx cx = TooltipContext(win, id);
    TooltipRequest request = TooltipRequest::Text(triggerBounds, text);
    request.shortcut = shortcut;
    request.triggerPath = triggerPath;
    // managed_tooltip_with_placement: `Some(placement)` is the trigger's
    // preferred side, `None` leaves the overlay's own placement.
    if (placement >= (int)gpui::Placement::Top &&
        placement <= (int)gpui::Placement::Right) {
        request.WithPlacement((gpui::Placement)placement);
    }
    if (showDelayMs >= 0) {
        request.WithShowDelay(showDelayMs);
    }
    overlay->RequestShow(request, win, &cx);
}

void TooltipRequestHide(Window* win) {
    if (TooltipOverlay* overlay = TooltipWindowOverlay(win)) {
        Ctx cx = TooltipContext(win, win->tooltip);
        overlay->RequestHide(win, &cx);
    }
    if (TooltipOverlay* overlay = TooltipRootOverlay(win)) {
        Ctx cx = TooltipContext(win, win->rootTooltip);
        overlay->RequestHide(win, &cx);
    }
}

static const HitRect* TooltipHitUnderTrigger(const Vec<HitRect>& hits,
                                             uint32_t path,
                                             const Listener& opener) {
    if (!path) {
        return nullptr;
    }
    for (int i = 0; i < len(hits); i++) {
        const HitRect& hit = hits[i];
        if (hit.pathId != path || !hit.tooltip.s) {
            continue;
        }
        for (int parent = i; parent >= 0; parent = hits[parent].parent) {
            const Listener& listener = hits[parent].onMouseDown;
            if (listener.view == opener.view && listener.Fn() == opener.Fn()) {
                return &hit;
            }
        }
    }
    return nullptr;
}

void TooltipDismissForTrigger(Window* win, const Listener& opener) {
    if (!win || !win->app || !opener.view.IsValid() || !opener.IsValid()) {
        return;
    }
    const EntityId ids[] = {win->tooltip, win->rootTooltip};
    for (EntityId id : ids) {
        auto* overlay = Entity<TooltipOverlay>{id}.Get(win->app);
        if (!overlay || (!overlay->hasContent && !overlay->hasPending)) {
            continue;
        }
        const TooltipRequest& request =
            overlay->hasContent ? overlay->content : overlay->pending;
        const HitRect* owner = TooltipHitUnderTrigger(
            win->paint.hits, request.triggerPath, opener);
        if (!owner) {
            continue;
        }
        win->tooltipPressedTrigger = owner->bounds;
        if (win->tooltipOwnerPath == owner->pathId) {
            win->tooltipOwner = false;
        }
        Ctx cx = TooltipContext(win, id);
        overlay->Hide(&cx);
    }
}

void TooltipDismissRemoved(Window* win) {
    if (!win || !win->tooltipOwner) return;
    const TooltipOverlay* showing = TooltipShowing(win);
    if (!showing || (!showing->hasContent && !showing->hasPending)) {
        win->tooltipOwner = false;
        return;
    }
    for (int i = 0; i < len(win->paint.hits); i++) {
        const HitRect& hr = win->paint.hits[i];
        if (hr.pathId != win->tooltipOwnerPath || !hr.tooltip.s) continue;
        const TooltipRequest& request =
            showing->hasPending && showing->pending.triggerPath == hr.pathId
                ? showing->pending
                : showing->content;
        const Bounds& old = request.triggerBounds;
        const Bounds& now = hr.bounds;
        // The tooltip is anchored to the bounds the pointer entered, so a
        // trigger that moved away from under it contains the pointer before
        // the move, not after. The pointer is read only when the bounds
        // changed: a frame whose trigger did not move already knows it
        // stayed under the pointer.
        bool moved = old.x != now.x || old.y != now.y || old.w != now.w ||
                     old.h != now.h;
        if (!moved) {
            return;
        }
        Point pointer = {win->mouseX, win->mouseY};
        if (!old.Contains(pointer) && !now.Contains(pointer)) {
            return;
        }
        break;
    }
    TooltipHide(win);
    win->tooltipOwner = false;
    win->redrawAfterFrame = true;
}

void TooltipDismissFromKeyboard(Window* win) {
    if (win->tooltipOwner) {
        for (int i = 0; i < len(win->paint.hits); i++) {
            const HitRect& hr = win->paint.hits[i];
            if (hr.pathId == win->tooltipOwnerPath && hr.tooltip.s) {
                win->tooltipPressedTrigger = hr.bounds;
                break;
            }
        }
        win->tooltipOwner = false;
    }
    TooltipHide(win);
}

void TooltipHide(Window* win) {
    if (TooltipOverlay* overlay = TooltipWindowOverlay(win)) {
        Ctx cx = TooltipContext(win, win->tooltip);
        overlay->Hide(&cx);
    }
    if (TooltipOverlay* overlay = TooltipRootOverlay(win)) {
        Ctx cx = TooltipContext(win, win->rootTooltip);
        overlay->Hide(&cx);
    }
}

const TooltipOverlay* TooltipShowing(Window* win) {
    // The root's overlay when it holds a tooltip, the window's otherwise.
    const TooltipOverlay* root = TooltipRootOverlay(win);
    if (root && (root->hasContent || root->hasPending)) {
        return root;
    }
    return TooltipWindowOverlay(win);
}

} // namespace gpui
