#include "base/dialog.h"
#include "base/element_ext.h"
#include "base/focus_trap.h"
#include "base/actions.h"
#include "base/input_keys.h"
#include "gpui/keymap.h"

namespace gpui {

DialogHandle DialogHandle::New(Ctx* cx, bool open) {
    DialogHandle handle;
    handle.state = EntityNewState<DialogHandleState>(cx->app);
    if (DialogHandleState* state = handle.state.Get(cx)) {
        state->self = handle.state.id;
        state->open = open;
    }
    return handle;
}

bool DialogHandle::IsOpen(App* app, bool fallback) const {
    DialogHandleState* value = state.Get(app);
    return value ? value->open : fallback;
}

void DialogHandle::OnOpenChange(App* app, Listener listener) const {
    if (DialogHandleState* value = state.Get(app)) {
        value->onOpenChange = listener;
    }
}

bool DialogHandle::SetOpen(Ctx* cx, bool open,
                           DialogChangeReason reason) const {
    DialogHandleState* value = state.Get(cx);
    if (!value || value->open == open) {
        return false;
    }
    value->open = open;
    if (value->onOpenChange.IsValid()) {
        DialogOpenChangeEvent event = {open, reason};
        ListenerCall(cx->app, cx->win, value->onOpenChange, &event);
    }
    NotifyEntity(cx->app, value->self, cx->win);
    return true;
}

bool DialogHandle::Open(Ctx* cx) const {
    return SetOpen(cx, true, DialogChangeReason::Imperative);
}

bool DialogHandle::Close(Ctx* cx) const {
    return SetOpen(cx, false, DialogChangeReason::Imperative);
}

Str DialogContext() {
    return StrL("Dialog");
}

void DialogInitKeys() {
    static uint32_t bound = 0;
    if (bound == KeymapGeneration()) {
        return;
    }
    bound = KeymapGeneration();
    const char* ctx = "Dialog";
    KeyBinding bindings[] = {
        {"escape", action::Cancel(), ctx},
        {"enter", action::Confirm(), ctx},
        // Deeper than the host, so a focused element gets Enter first. An
        // Enter it does not act on still reaches the host, which confirms.
        {"enter", action::NoAction(), "DialogContent"},
    };
    KeymapBind(bindings, (int)(sizeof(bindings) / sizeof(bindings[0])));
}

DialogAction DialogActionOf(uint32_t id) {
    if (id == action::Cancel()) {
        return DialogAction::Cancel;
    }
    if (id == action::Confirm()) {
        return DialogAction::Confirm;
    }
    return DialogAction::None;
}

void DialogKeys::OnAction(DialogKeys* self, Ctx* cx, const ActionEvent* ev) {
    if (!self || !ev) {
        return;
    }
    // A focused single-line input propagates Enter. Turn that into the
    // host's Confirm, unless Shift or the secondary modifier asked for the
    // input's own variant.
    if (ev->action == input::Enter()) {
        if (InputEnterSecondary(ev->arg) || InputEnterShift(ev->arg)) {
            const_cast<ActionEvent*>(ev)->propagate = true;
            return;
        }
        if (cx && cx->win) {
            WindowDispatchAction(cx->win, action::Confirm(), 0);
        }
        return;
    }
    Listener l = {};
    switch (DialogActionOf(ev->action)) {
        case DialogAction::Cancel:
            l = self->onCancel.IsValid() ? self->onCancel : self->onClose;
            break;
        case DialogAction::Confirm:
            l = self->onOk;
            break;
        default:
            break;
    }
    if (!l.IsValid()) {
        // Nothing to run. Rust's handler still consumes the keystroke — the
        // dialog is modal — so this does too, rather than propagating into
        // whatever is behind the backdrop.
        return;
    }
    // `let event = ClickEvent::default(); confirm(&event, window, cx)`: the
    // keyboard runs the same handler the button does.
    ClickEvent click = {};
    ListenerCall(cx->app, cx->win, l, &click);
}

void DialogKeys::OnKeyDown(DialogKeys* self, Ctx* cx, const KeyEvent* ev) {
    if (!self || !ev || !cx || !cx->win || !self->hostFocus) {
        return;
    }
    // A control that acts on Enter, or a popover around the focus, has
    // already prevented the default. A binding of the focused element's own
    // still runs: this does not stop the key, and the keymap follows.
    if (ev->vk != KeyReturn || ev->shift || ev->ctrl || ev->alt ||
        ev->platform || ev->function || ev->preferCharacterInput ||
        ev->imeInProgress || WindowDefaultPrevented(cx->win)) {
        return;
    }
    cx->win->unclaimedEnterHost = self->hostFocus;
}

void DialogBindKeys(Ctx* cx, El* popup, Str name, Listener onCancel,
                    Listener onOk, Listener onClose) {
    if (!cx || !popup) {
        return;
    }
    DialogInitKeys();
    Entity<DialogKeys> keys =
        ElementStateEntity<DialogKeys>(cx, name, StrL("gpui::DialogKeys"));
    int hostFocus = HashClickId(name);
    if (DialogKeys* k = keys.Get(cx)) {
        k->onCancel = onCancel;
        k->onOk = onOk;
        k->onClose = onClose;
        k->hostFocus = hostFocus;
    }
    // track_focus(&self.focus): the host is focusable so that a dialog with
    // nothing focusable inside it still has somewhere for focus to be — and
    // not a tab stop, so Tab still visits the controls rather than the box
    // around them.
    Listener onAction = ListenTo(keys, &DialogKeys::OnAction);
    popup->KeyContext(DialogContext())
        ->FocusId(hostFocus)
        ->TabStop(false)
        ->OnAction(action::Cancel(), onAction)
        ->OnAction(action::Confirm(), onAction)
        ->OnAction(input::Enter(), onAction)
        ->OnKeyDown(ListenTo(keys, &DialogKeys::OnKeyDown));
}

bool DialogBackdropCloses(bool overlayClosable, bool topmost,
                          MouseButton button, float pressY,
                          float dismissBelowY) {
    // Above the reserved band the press is not the backdrop's — that is where
    // a title bar a dialog was opened over still is.
    if (pressY < dismissBelowY) {
        return false;
    }
    // Rust computes `overlay_closable && topmost` once, so a dialog under
    // another one never answers a backdrop press.
    return button == MouseButton::Left && overlayClosable && topmost;
}

struct DialogTriggerState {
    DialogHandle handle = {};
    Listener onOpen = {};
    // The key that went down on the trigger, Enter or Space, until it comes
    // up. The trigger can redraw between the two.
    int pendingKey = 0;
    Subscription blur = {};

    void Open(Ctx* cx, const MouseDownEvent* ev) {
        if (handle.IsValid()) {
            handle.SetOpen(cx, true, DialogChangeReason::TriggerPress);
        }
        if (onOpen.IsValid()) {
            ListenerCall(cx->app, cx->win, onOpen, ev);
        }
    }

    int TakePending(Window* win) {
        int key = pendingKey;
        pendingKey = 0;
        WindowUnsubscribeBlur(win, blur);
        blur = {};
        return key;
    }

    static void OnMouseDown(DialogTriggerState* self, Ctx* cx,
                            const MouseDownEvent* ev) {
        if (!ev || ev->button != MouseButton::Left) {
            return;
        }
        self->Open(cx, ev);
        WindowStopPropagation(cx);
    }

    // Cancel the press if focus leaves the control, even if it later returns.
    static void OnBlur(DialogTriggerState* self, Ctx*, const FocusHandle*) {
        self->pendingKey = 0;
    }

    // Open on key-up, as a button does. Opening on key-down sends a held
    // Enter's repeats to the new dialog, where Enter confirms it.
    static void OnKeyDown(DialogTriggerState* self, Ctx* cx,
                          const KeyEvent* ev) {
        if (ev->held) {
            return;
        }
        self->TakePending(cx->win);
        if (KeyModified(ev) || ev->preferCharacterInput ||
            (ev->vk != KeyReturn && ev->vk != KeySpace)) {
            return;
        }
        FocusHandle focus = WindowFocused(cx->win);
        if (focus.IsValid()) {
            self->pendingKey = ev->vk;
            self->blur = WindowOnBlur(cx->win, focus,
                                      Listen(cx, &DialogTriggerState::OnBlur));
        }
    }

    static void OnKeyUp(DialogTriggerState* self, Ctx* cx, const KeyEvent* ev) {
        int key = self->TakePending(cx->win);
        if (!key || key != ev->vk || KeyModified(ev) ||
            WindowDefaultPrevented(cx->win)) {
            return;
        }
        // The open listener hears the press it would get from the pointer.
        MouseDownEvent press = {};
        self->Open(cx, &press);
        const_cast<KeyEvent*>(ev)->propagate = false;
    }

    static bool KeyModified(const KeyEvent* ev) {
        return ev->shift || ev->ctrl || ev->alt || ev->platform || ev->function;
    }
};

El* DialogTrigger::New(Ctx* cx, Listener onOpen, DialogHandle handle, Str id) {
    Arena* a = cx->a;
    El* e = Div(a);
    Entity<DialogTriggerState> trigger = ElementStateEntity<DialogTriggerState>(
        cx, id, StrL("gpui::DialogTriggerState"));
    if (DialogTriggerState* state = trigger.Get(cx)) {
        state->handle = handle;
        state->onOpen = onOpen;
    }
    e->OnMouseDown(ListenTo(trigger, &DialogTriggerState::OnMouseDown))
        ->OnKeyDown(ListenTo(trigger, &DialogTriggerState::OnKeyDown))
        ->OnKeyUp(ListenTo(trigger, &DialogTriggerState::OnKeyUp));
    return e;
}

El* DialogBackdrop::New(Ctx* cx) {
    Arena* a = cx->a;
    return UiRoot(a, StrL("dialog-backdrop"), 0);
}
El* DialogPopup::New(Ctx* cx) {
    Arena* a = cx->a;
    // The popup sits over the backdrop, whose press dismisses the dialog, so
    // it keeps presses on itself from falling through: gpui's occlude(), which
    // is StopMouseDown here.
    return UiRoot(a, StrL("dialog-popup"), 0)->StopMouseDown();
}
El* DialogTitle::New(Ctx* cx) {
    Arena* a = cx->a;
    return UiRoot(a, StrL("dialog-title"), 0);
}
El* DialogDescription::New(Ctx* cx) {
    Arena* a = cx->a;
    return UiRoot(a, StrL("dialog-description"), 0);
}
El* DialogClose::New(Ctx* cx, int clickId) {
    Arena* a = cx->a;
    // footer.rs wraps this part specifically to raise Cancel. A numeric id
    // remains a compatibility identity, but dispatch is semantic just like
    // AlertDialogCancel and the Escape binding.
    return UiRoot(a, StrL("dialog-close"), clickId)
        ->OnClickAction(action::Cancel());
}
El* DialogCloseActivation(El* button) {
    if (!button) {
        return nullptr;
    }
    return button->AriaLabel(StrL("Close"))->OnClickAction(action::Cancel());
}
El* DialogClose::WithTrigger(Ctx* cx, El* trigger, int clickId) {
    Arena* a = cx->a;
    // `when(self.trigger.is_none(), on_click)`: the button handles the click,
    // so the wrapper does not.
    El* root = UiRoot(a, StrL("dialog-close"), clickId);
    if (trigger) {
        root->Child(trigger);
    }
    return root;
}

Dialog* Dialog::New(Ctx* cx) {
    return NewHost(cx, AccessibilityRole::Dialog, StrL("dialog"));
}

static void DialogAnchorControlActions(El* el, FocusHandle anchor) {
    if (!el) {
        return;
    }
    if (el->clickAction == action::Cancel() ||
        el->clickAction == action::Confirm()) {
        el->clickActionFocusId = anchor.id;
    }
    for (El* child = el->first; child; child = child->next) {
        DialogAnchorControlActions(child, anchor);
    }
}

Dialog* Dialog::Popup(El* popup) {
    if (popup) {
        // The popup is the trap container, not the backdrop: a Tab inside a
        // dialog reaches its own controls and nothing behind it.
        int id = FocusTrapId(trap);
        popup->TrapId(id);
        // Confirm/Cancel controls dispatch from this dialog's own node, not
        // from whatever happens to hold focus when they are clicked. This is
        // what keeps native surfaces that reclaim focus from making a dialog
        // inert, and it selects the right handler in a stack of dialogs.
        DialogAnchorControlActions(popup, FocusHandle{id});
        // The popup is also the host DialogBindKeys made focusable, under the
        // same name, so a dialog with no control in it still takes the focus.
        FocusTrapArm(cx->win, id, id);
        root->Child(popup);
    }
    return this;
}

} // namespace gpui
