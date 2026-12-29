#include "shell/view.h"
#include "shell/action.h"
#include "shell/capability.h"
#include "shell/component_registry.h"
#include "shell/root.h"
#include "shell/theme_tokens.h"
#include "base/resizable.h"
#include "base/select.h"
#include "base/text.h"

namespace gpui {

ScriptView::~ScriptView() {
    if (runtime && self.IsValid()) {
        runtime->UnregisterScriptView(self, &dirty);
        // observe_release on the root view: its app effects' cleanups.
        runtime->CleanupComponentAppEffects(self);
        runtime->ReleaseOwnedEntities(self);
    }
    for (auto* batch : frameSnapshots) batch->Release();
    for (auto* batch : frameDescriptions) delete batch;
    if (snapshot) snapshot->Release();
    ViewObjectRelease(object);
    ViewTypeRelease(type);
    PolicyRelease(policy);
    ShellErrorClear(&error);
    ShellErrorClear(&reloadError);
    if (runtime) runtime->Release();
}

// Views whose elements are being built, outermost first. Rust keeps this
// through layout, prepaint and paint. Those phases mount a child view by
// rendering it; here EntityRender does that inside the parent's Render, so
// the stack lives for the rest of that call.
struct NestingEntry {
    EntityId entity = {};
    uint32_t levels = 0;
};

static NestingEntry gNesting[72];
static int gNestingLen = 0;
static uint32_t gNestingDepth = 0;

bool ShellNestingContains(EntityId entity) {
    for (int i = 0; i < gNestingLen; i++) {
        if (gNesting[i].entity == entity) return true;
    }
    return false;
}

uint32_t ShellNestingDepth() {
    return gNestingDepth;
}

bool ShellNestingEnter(EntityId entity, uint32_t levels) {
    if (gNestingLen >= (int)(sizeof(gNesting) / sizeof(gNesting[0])))
        return false;
    gNesting[gNestingLen].entity = entity;
    gNesting[gNestingLen].levels = levels;
    gNestingLen++;
    gNestingDepth += levels;
    return true;
}

void ShellNestingLeave() {
    if (gNestingLen <= 0) return;
    gNestingLen--;
    gNestingDepth -= gNesting[gNestingLen].levels;
}

static void NoteNestingRefusal(ScriptView* self, NestingRefusal refusal) {
    if (!self || self->refused == refusal) return;
    self->refused = refusal;
    if (refusal == NestingRefusal::Reentered) {
        logf(
            "script view %d is mounted inside itself; the inner mount "
            "draws nothing\n",
            self->self.index);
    } else if (refusal == NestingRefusal::TooDeep) {
        logf(
            "script view %d would nest views more than %u levels deep; it "
            "draws nothing at this mount\n",
            self->self.index, kMaxNestedViewDepth);
    }
}

Entity<ScriptView> ScriptView::New(App* app, ShellRuntime* runtime,
                                   ViewType* type, Policy* policy) {
    Entity<ScriptView> entity = EntityNew<ScriptView>(app);
    ScriptView* view = entity.Get(app);
    if (!view) return {};
    view->runtime = runtime ? runtime->Retain() : nullptr;
    view->type = ViewTypeRetain(type);
    view->policy = policy ? PolicyRetain(policy) : PolicyDefault();
    view->self = entity.id;
    if (view->runtime)
        view->runtime->RegisterScriptView(entity.id, &view->dirty);
    return entity;
}

El* ScriptView::Render(ScriptView* self, Ctx* cx) {
    if (!self || !self->runtime || !self->type) {
        return Div(cx->a)
            ->Child(TextEl(cx->a, StrL("Shell view is not initialized")));
    }
    // Before the snapshot is rebuilt, so a view mounted inside itself runs
    // no script at the inner mount.
    if (ShellNestingContains(self->self)) {
        NoteNestingRefusal(self, NestingRefusal::Reentered);
        return Div(cx->a);
    }
    for (auto* batch : self->frameSnapshots) batch->Release();
    VecClear(self->frameSnapshots);
    for (auto* batch : self->frameDescriptions) delete batch;
    VecClear(self->frameDescriptions);
    uint32_t revision = shell::ThemeTokensSync(cx->app);
    if (revision != self->themeRevision) {
        self->themeRevision = revision;
        self->dirty = true;
    }
    if (!self->object) {
        self->object = self->runtime->Instantiate(
            self->type, cx->win, cx->app, self->policy, &self->error, cx->self);
    }
    if (self->object && (self->dirty || !self->snapshot)) {
        RenderSnapshot* next =
            self->runtime->BuildSnapshot(self->object, cx->win, cx->app,
                                         cx->self, self->policy, &self->error);
        if (next) {
            // Measured here rather than anywhere else because this is the only
            // place two consecutive descriptions of one view exist at the same
            // time. Nothing acts on the answer: it counts how often a rebuild
            // produced the shape it replaced, which is what a template cache
            // would have to be able to fill instead of rebuild. A first build
            // has no predecessor and is not a data point either way.
            if (self->snapshot) {
                self->runtime->RecordStructure(self->snapshot->Structure() ==
                                               next->Structure());
            }
            if (self->snapshot) self->snapshot->Release();
            self->snapshot = next;
            self->dirty = false;
            self->renderBroken = false;
            self->refused = NestingRefusal::None;
            ShellErrorClear(&self->error);
        } else {
            self->renderBroken = true;
        }
    }
    bool reloadFailed = self->reloadError.IsSet();
    bool renderFailed =
        self->renderBroken || (!self->snapshot && self->error.IsSet());
    ViewFailure failure =
        reloadFailed ? ViewFailure::Reload : ViewFailure::Render;
    Str message = reloadFailed ? self->reloadError.message
                  : self->error.IsSet()
                      ? self->error.message
                      : StrL("The shell view did not publish a snapshot");
    // The view itself is one level, plus the description it published.
    uint32_t described =
        self->snapshot ? (uint32_t)self->snapshot->Height() : 1;
    uint32_t height = 1 + described;
    if (ShellNestingDepth() + height > kMaxNestedViewDepth) {
        NoteNestingRefusal(self, NestingRefusal::TooDeep);
        return Div(cx->a);
    }
    NestingGuard nesting(self->self, height);
    if (self->snapshot && !reloadFailed && !renderFailed) {
        ShellRoot* root = ShellRootOf(cx->win, cx->app);
        return ShellMaterialize(cx, self->runtime, self->snapshot, &self->error,
                                root && root->content == cx->self);
    }
    // Keep the script's message: materialize writes its own into the
    // error it is given, and a banner must not lose the throw.
    ShellError scratch = {};
    ShellError* into = reloadFailed || renderFailed ? &scratch : &self->error;
    if (self->snapshot) {
        El* kept = ShellMaterialize(cx, self->runtime, self->snapshot, into);
        ShellErrorClear(&scratch);
        // An element is relative unless it says Absolute, which is Rust's
        // `.relative()`: the banner's absolute box is placed against the
        // view that is still on screen.
        return Div(cx->a)->SizeFull()->Child(kept)->Child(
            ShellErrorBanner(cx, failure, message));
    }
    ShellErrorClear(&scratch);
    return ShellErrorOverlay(cx, failure, message);
}

void ScriptView::SetReloadError(ScriptView* self, Ctx* cx, Str message) {
    if (!self) return;
    bool clear = !message;
    bool same = clear ? !self->reloadError.IsSet()
                      : self->reloadError.IsSet() &&
                            StrEq(self->reloadError.message, message);
    if (same) return;
    ShellErrorClear(&self->reloadError);
    if (!clear) ShellErrorSet(&self->reloadError, message);
    if (cx) Notify(cx);
}

void ScriptView::Refresh(ScriptView* self, Ctx* cx) {
    if (!self) return;
    self->dirty = true;
    Notify(cx);
}

bool ScriptView::Reload(ScriptView* self, Ctx* cx, Str directory, Str entry,
                        ShellError* error) {
    ShellErrorClear(error);
    if (!self || !self->runtime || !cx || cx->self != self->self) {
        ShellErrorSet(error, StrL("reload needs the live ScriptView context"));
        return false;
    }
    // The replacement inherits the dependencies the running application
    // materialized. Re-fetching them here put a `git fetch` per dependency on
    // the UI thread every time a source file was saved.
    const shell::MaterializedDependencies* reuse =
        ViewTypeDependencies(self->type);
    ViewType* nextType =
        self->runtime->ReloadApp(directory, entry, self->policy, reuse, error);
    if (!nextType) return false;
    ViewObject* nextObject = self->runtime->Instantiate(
        nextType, cx->win, cx->app, self->policy, error, cx->self);
    if (!nextObject) {
        ViewTypeRelease(nextType);
        return false;
    }

    ViewObject* oldObject = self->object;
    ViewType* oldType = self->type;
    RenderSnapshot* oldSnapshot = self->snapshot;
    self->object = nextObject;
    self->type = nextType;
    self->snapshot = nullptr;
    self->dirty = true;
    self->renderBroken = false;
    ShellErrorClear(&self->error);
    ShellErrorClear(&self->reloadError);
    if (oldObject) self->runtime->ReleaseApplicationState(oldObject);
    if (oldSnapshot) oldSnapshot->Release();
    ViewObjectRelease(oldObject);
    ViewTypeRelease(oldType);
    Notify(cx);
    return true;
}

void ScriptView::OnClick(ScriptView* self, Ctx* cx, const ClickEvent* event,
                         int64_t callback) {
    if (!self || !self->runtime || !event) return;
    self->runtime
        ->DispatchClick((shell::CallbackId)callback, *event, cx->win, cx->app);
}

void ScriptView::OnTextLink(ScriptView* self, Ctx* cx, const ClickEvent*,
                            int64_t value) {
    TextViewLinkBinding* binding = (TextViewLinkBinding*)value;
    if (!self || !self->runtime || !binding || !binding->href) {
        return;
    }
    Str href(binding->href);
    if (binding->context) {
        self->runtime->DispatchString((shell::CallbackId)binding->context, href,
                                      cx->win, cx->app);
    } else if (IsOpenableUrl(href)) {
        OpenUrl(href);
    }
}

void ScriptView::OnChange(ScriptView* self, Ctx* cx, const ClickEvent* event,
                          int64_t value) {
    if (!self || !self->runtime || !event || event->id <= 0) return;
    self->runtime->DispatchChange((shell::CallbackId)(uint32_t)event->id,
                                  value != 0, cx->win, cx->app);
}

void ScriptView::OnHover(ScriptView* self, Ctx* cx, const HoverEvent* event,
                         int64_t callback) {
    if (!self || !self->runtime || !event) return;
    self->runtime->DispatchChange((shell::CallbackId)callback, event->hovered,
                                  cx->win, cx->app);
}

void ScriptView::OnTrackedVirtualScroll(ScriptView* self, Ctx* cx,
                                        const ScrollEvent* event,
                                        int64_t handle) {
    if (!self || !self->runtime || !event) return;
    auto* entry = self->runtime->Retained((shell::EntityHandle)handle);
    if (!entry || entry->kind != shell::RetainedKind::VirtualScroll) return;
    entry->scroll.offset = entry->scroll.axis == Axis::Horizontal
                               ? event->offsetX
                               : event->offsetY;
    Notify(cx);
}

void ScriptView::OnScrollPosition(ScriptView*, Ctx* cx,
                                  const ScrollEvent* event, int64_t position) {
    auto* at = (ShellScrollPosition*)position;
    if (!at || !event) return;
    at->x = event->offsetX;
    at->y = event->offsetY;
    // A repaint, not a new snapshot: the script's description has not
    // changed, only where the box is scrolled to.
    Notify(cx);
}

void ScriptView::OnMouseMove(ScriptView* self, Ctx* cx,
                             const MouseMoveEvent* event, int64_t callback) {
    if (!self || !self->runtime || !event) return;
    self->runtime->DispatchMouseMove((shell::CallbackId)callback, *event,
                                     cx->win, cx->app);
}

void ScriptView::OnOpenChange(ScriptView* self, Ctx* cx,
                              const PopoverOpenChangeEvent* event,
                              int64_t callback) {
    if (!self || !self->runtime || !event) return;
    self->runtime->DispatchChange((shell::CallbackId)callback, event->open,
                                  cx->win, cx->app);
}

void ScriptView::OnImageDeadline(ScriptView* self, Ctx* cx, const TickEvent*) {
    if (self) Notify(cx);
}

void ScriptView::OnResize(ScriptView* self, Ctx* cx,
                          const ResizablePanelEvent* event, int64_t callback) {
    if (!self || !self->runtime || !event) return;
    self->runtime->DispatchNumbers((shell::CallbackId)callback, event->sizes,
                                   event->count, cx->win, cx->app);
}

void ScriptView::OnBoundBool(ScriptView* self, Ctx* cx, const void*,
                             int64_t binding) {
    ShellBoolBinding* value = (ShellBoolBinding*)binding;
    if (!self || !self->runtime || !value || !value->callback) return;
    self->runtime
        ->DispatchChange(value->callback, value->value, cx->win, cx->app);
}

void ScriptView::OnComponentEvent(ScriptView* self, Ctx* cx, const void* event,
                                  int64_t binding) {
    const shell::ComponentEventBinding* bound =
        (const shell::ComponentEventBinding*)binding;
    if (!self || !self->runtime || !bound || !bound->run) return;
    bound->run(bound, self, cx, event);
}

void ScriptView::OnComponentAppEffect(ScriptView* self, Ctx* cx, const void*,
                                      int64_t token) {
    if (!self || !self->runtime) return;
    self->runtime->ApplyComponentAppEffect((uint64_t)token, cx->app);
}

void ScriptView::OnDispatchAction(ScriptView* self, Ctx* cx, const ClickEvent*,
                                  int64_t action) {
    if (!self || !action) return;
    WindowDispatchAction(cx->win, (uint32_t)action);
}

void ScriptView::OnBoundString(ScriptView* self, Ctx* cx, const ClickEvent*,
                               int64_t binding) {
    ShellStringBinding* value = (ShellStringBinding*)binding;
    if (!self || !self->runtime || !value || !value->callback) return;
    self->runtime
        ->DispatchString(value->callback, value->value, cx->win, cx->app);
}

// Only the secondary button: the row already reports its click through
// on_item_click, and a left press here would report the same interaction twice.
void ScriptView::OnItemSecondaryPress(ScriptView* self, Ctx* cx,
                                      const MouseDownEvent* event,
                                      int64_t binding) {
    ShellStringBinding* value = (ShellStringBinding*)binding;
    if (!self || !self->runtime || !event || !value || !value->callback) return;
    if (event->button != MouseButton::Right) return;
    self->runtime->DispatchItemSecondaryClick(value->callback, value->value,
                                              *event, cx->win, cx->app);
}

// Every way of closing a select runs the same steps: on_dismiss, then the
// open state asked to close, then focus back on the trigger. A script that
// tracks dismissal has to see one however the popup was closed, and the
// accessible activation closes exactly what Escape closes.
static void ShellSelectClose(ScriptView* self, Ctx* cx,
                             ShellSelectBinding* value) {
    if (value->onDismiss)
        self->runtime->DispatchSignal(value->onDismiss, cx->win, cx->app);
    if (value->onOpenChange)
        self->runtime
            ->DispatchChange(value->onOpenChange, false, cx->win, cx->app);
    if (value->triggerFocus.IsValid())
        FocusHandleFocus(cx->win, value->triggerFocus);
}

static void ShellSelectOpen(ScriptView* self, Ctx* cx,
                            ShellSelectBinding* value) {
    if (value->onOpenChange)
        self->runtime
            ->DispatchChange(value->onOpenChange, true, cx->win, cx->app);
    if (value->contentFocus.IsValid())
        FocusHandleFocus(cx->win, value->contentFocus);
}

void ScriptView::OnSelectAction(ScriptView* self, Ctx* cx,
                                const ActionEvent* event, int64_t binding) {
    ShellSelectBinding* value = (ShellSelectBinding*)binding;
    if (!self || !self->runtime || !event || !value) return;
    switch (SelectActionOf(event->action, value->open, value->disabled)) {
        case SelectAction::Open:
            ShellSelectOpen(self, cx, value);
            break;
        case SelectAction::Confirm:
            if (value->onConfirm)
                self->runtime
                    ->DispatchSignal(value->onConfirm, cx->win, cx->app);
            break;
        case SelectAction::Dismiss:
            ShellSelectClose(self, cx, value);
            break;
        case SelectAction::None:
            const_cast<ActionEvent*>(event)->propagate = true;
            break;
    }
}

void ScriptView::OnSelectActivate(ScriptView* self, Ctx* cx, const ClickEvent*,
                                  int64_t binding) {
    ShellSelectBinding* value = (ShellSelectBinding*)binding;
    if (!self || !self->runtime || !value || value->disabled) return;
    if (value->open) {
        ShellSelectClose(self, cx, value);
        return;
    }
    ShellSelectOpen(self, cx, value);
}

void ScriptView::OnNumberStep(ScriptView* self, Ctx* cx,
                              const NumberInputEvent* event, int64_t callback) {
    if (!self || !self->runtime || !event || !callback) return;
    self->runtime->DispatchString((shell::CallbackId)callback,
                                  event->action == StepAction::Increment
                                      ? StrL("increment")
                                      : StrL("decrement"),
                                  cx->win, cx->app);
}

void ScriptView::OnNumberKey(ScriptView* self, Ctx* cx, const KeyEvent* event,
                             int64_t binding) {
    ShellNumberBinding* value = (ShellNumberBinding*)binding;
    if (!self || !event || !value) return;
    if (event->shift || event->ctrl || event->alt || event->platform ||
        event->function) {
        return;
    }
    StepAction action;
    int steps = 1;
    if (!NumberStepForKey(event->vk, &action, &steps)) return;
    Listener onStep = value->onStep ? Listen(cx, &ScriptView::OnNumberStep,
                                             (int64_t)value->onStep)
                                    : Listener{};
    if (NumberInputApplyStep(value->target, cx->app, cx->win, action, onStep,
                             steps)) {
        const_cast<KeyEvent*>(event)->propagate = false;
        Notify(cx);
    } else if (!value->target.disabled) {
        // A page or arrow at the bound is still the field's key.
        const_cast<KeyEvent*>(event)->propagate = false;
    }
}

void ScriptView::OnInputEvent(ScriptView* self, Ctx* cx,
                              const InputEvent* event, int64_t handle) {
    if (!self || !self->runtime || !event) return;
    self->runtime->DispatchInputEvent((shell::EntityHandle)handle, *event,
                                      cx->win, cx->app);
}

void ScriptView::OnSliderEvent(ScriptView* self, Ctx* cx,
                               const SliderEvent* event, int64_t handle) {
    if (!self || !self->runtime || !event) return;
    self->runtime->DispatchSliderEvent((shell::EntityHandle)handle, *event,
                                       cx->win, cx->app);
}

void ScriptView::OnOtpEvent(ScriptView* self, Ctx* cx, const OtpEvent* event,
                            int64_t handle) {
    if (!self || !self->runtime || !event) return;
    self->runtime->DispatchOtpEvent((shell::EntityHandle)handle, *event,
                                    cx->win, cx->app);
}

void ScriptView::OnCalendarEvent(ScriptView* self, Ctx* cx,
                                 const CalendarEvent* event, int64_t handle) {
    if (!self || !self->runtime || !event) return;
    self->runtime->DispatchCalendarEvent((shell::EntityHandle)handle, *event,
                                         cx->win, cx->app);
}

void ScriptView::OnDockEvent(ScriptView* self, Ctx* cx, const DockEvent* event,
                             int64_t callback) {
    if (!self || !self->runtime || !event ||
        event->kind != DockEventKind::LayoutChanged) {
        return;
    }
    // The event carries nothing: what changed is the whole layout, and dump()
    // is how a subscriber reads it.
    self->runtime
        ->DispatchSignal((shell::CallbackId)callback, cx->win, cx->app);
}

void ScriptView::OnScriptKey(ScriptView* self, Ctx* cx, const KeyEvent* event,
                             int64_t callback) {
    if (!self || !self->runtime || !event) return;
    // A handler that leaves `propagate` set passes the keystroke on outwards,
    // which is cx.propagate(); clearing it is cx.stop_propagation().
    bool propagate = true;
    self->runtime->DispatchKey((shell::CallbackId)callback, *event, &propagate,
                               cx->win, cx->app);
    const_cast<KeyEvent*>(event)->propagate = propagate;
}

static shell::CallbackId MouseButtonCallback(
    const ShellMouseButtonBinding* binding, MouseButton button) {
    if (!binding) return 0;
    if (button == MouseButton::Right) return binding->right;
    if (button == MouseButton::Middle) return binding->middle;
    if (button == MouseButton::NavigateBack) return binding->back;
    if (button == MouseButton::NavigateForward) return binding->forward;
    return binding->left;
}

void ScriptView::OnScriptPathDrop(ScriptView* self, Ctx* cx,
                                  const DropEvent* event, int64_t callback) {
    if (!self || !self->runtime || !event) return;
    self->runtime->DispatchPathDrop((shell::CallbackId)callback, *event,
                                    cx->win, cx->app);
}

void ScriptView::OnScriptMouseDown(ScriptView* self, Ctx* cx,
                                   const MouseDownEvent* event,
                                   int64_t binding) {
    auto* buttons = (const ShellMouseButtonBinding*)binding;
    shell::CallbackId callback =
        event ? MouseButtonCallback(buttons, event->button) : 0;
    if (!self || !self->runtime || !callback) return;
    self->runtime->DispatchMouseButton(
        callback, event->button, event->x, event->y, event->clickCount,
        event->modifiers, event->el, true, cx->win, cx->app);
}

void ScriptView::OnScriptMouseUp(ScriptView* self, Ctx* cx,
                                 const MouseUpEvent* event, int64_t binding) {
    auto* buttons = (const ShellMouseButtonBinding*)binding;
    shell::CallbackId callback =
        event ? MouseButtonCallback(buttons, event->button) : 0;
    if (!self || !self->runtime || !callback) return;
    self->runtime->DispatchMouseButton(callback, event->button, event->x,
                                       event->y, 1, event->modifiers, event->el,
                                       true, cx->win, cx->app);
}

void ScriptView::OnScriptMouseDownOut(ScriptView* self, Ctx* cx,
                                      const MouseDownEvent* event,
                                      int64_t callback) {
    if (!self || !self->runtime || !event) return;
    self->runtime->DispatchMouseButton(
        (shell::CallbackId)callback, event->button, event->x, event->y,
        event->clickCount, event->modifiers, event->el, true, cx->win, cx->app);
}

void ScriptView::OnScriptScrollWheel(ScriptView* self, Ctx* cx,
                                     const ScrollWheelEvent* event,
                                     int64_t callback) {
    if (!self || !self->runtime || !event) return;
    bool propagate = true;
    self->runtime
        ->DispatchScrollWheel((shell::CallbackId)callback, *event, Bounds{},
                              false, &propagate, cx->win, cx->app);
    const_cast<ScrollWheelEvent*>(event)->propagate = propagate;
}

void ScriptView::OnScriptPinch(ScriptView* self, Ctx* cx,
                               const PinchEvent* event, int64_t binding) {
    if (!self || !self->runtime || !event || !binding) return;
    const auto* pinch = (const ShellPinchBinding*)binding;
    bool propagate = event->propagate;
    self->runtime
        ->DispatchPinch(pinch->callback, *event, pinch->target->Bounds(),
                        &propagate, cx->win, cx->app);
    const_cast<PinchEvent*>(event)->propagate = propagate;
}

void ScriptView::OnScriptAction(ScriptView* self, Ctx* cx,
                                const ActionEvent* event, int64_t binding) {
    auto* bound = (const ShellActionBinding*)binding;
    if (!self || !self->runtime || !event || !bound) return;
    Str id = shell::ShellActionScriptId(event->action);
    // An action this element does not handle re-opens propagation, which is
    // what lets it carry on to an element further out.
    bool propagate = false;
    self->runtime
        ->DispatchAction(bound->callback, id, &propagate, cx->win, cx->app);
    const_cast<ActionEvent*>(event)->propagate = propagate;
}

} // namespace gpui
