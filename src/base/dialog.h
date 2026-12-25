#ifndef GPUI_BASE_DIALOG_H_
#define GPUI_BASE_DIALOG_H_
/* Unstyled dialog — crates/base/src/dialog.rs */

#include "gpui/gpui.h"

namespace gpui {

// Why a dialog's open state changed. Rust reports it alongside the new value
// so a caller can tell a confirm from a dismissal — the same close, but not
// the same outcome.
enum class DialogChangeReason : uint8_t {
    TriggerPress,
    BackdropPress,
    Cancel,
    Confirm,
    Imperative
};

struct DialogOpenChangeEvent {
    bool open = false;
    DialogChangeReason reason = DialogChangeReason::Imperative;
};

struct DialogHandleState {
    EntityId self = {};
    bool open = false;
    Listener onOpenChange = {};
};

// Rust clones an Rc<Cell<bool>>. This tree's shared, stale-safe ownership
// projection is an Entity handle: copies name the same open cell and become
// inert when the application drops it.
struct DialogHandle {
    Entity<DialogHandleState> state = {};

    static DialogHandle New(Ctx* cx, bool open = false);
    bool IsValid() const { return state.IsValid(); }
    bool IsOpen(App* app, bool fallback = false) const;
    void OnOpenChange(App* app, Listener listener) const;
    bool SetOpen(Ctx* cx, bool open, DialogChangeReason reason) const;
    bool Open(Ctx* cx) const;
    bool Close(Ctx* cx) const;
};

// What an action asks a dialog to do. Rust binds escape to Cancel and enter
// to Confirm in the "Dialog" key context.
enum class DialogAction : uint8_t {
    None,
    Cancel,
    Confirm
};

// dialog.rs::init, and the context its two bindings live in.
void DialogInitKeys();
Str DialogContext();
DialogAction DialogActionOf(uint32_t id);

// Where a dialog's two handlers wait between frames. Rust's Dialog is a view
// and owns them; the port's is a builder that is gone by the time a keystroke
// arrives, so they live in a keyed entity beside it — which is what an action
// can still find.
struct DialogKeys {
    // on_cancel and on_ok, as the caller gave them: ClickEvent handlers, the
    // same ones the Cancel and OK buttons carry. Rust calls them with a
    // ClickEvent::default() from the action, and so does this.
    Listener onCancel = {};
    Listener onOk = {};
    // What escape falls back to when the dialog has no Cancel of its own —
    // Rust's on_cancel defaults to "yes, close", and closing is what the x
    // and the backdrop do.
    Listener onClose = {};
    // The host's focus id, so an unclaimed Enter confirms there rather than
    // at whatever sits between the focused element and the host.
    int hostFocus = 0;

    static void OnAction(DialogKeys* self, Ctx* cx, const ActionEvent* ev);
    static void OnKeyDown(DialogKeys* self, Ctx* cx, const KeyEvent* ev);
};

// `.when(self.keyboard, |this| this.key_context(CONTEXT))` and the two
// on_action handlers under it. `name` is the dialog's trap name, which is one
// per layer, so a dialog stacked on another keeps its own handlers. Not
// called at all for a dialog with the keyboard turned off, which is how Rust
// spells `close_on_escape(false)`: no context, so neither binding exists.
void DialogBindKeys(Ctx* cx, El* popup, Str name, Listener onCancel,
                    Listener onOk, Listener onClose);

// Whether a press on the backdrop dismisses. Rust checks four things in
// on_any_mouse_down: the press is below the region reserved at the top — a
// drag on the title bar is not a dismissal — the button is the left one, the
// dialog is `overlay_closable`, and it is the topmost of a stack, so a press
// only ever closes the one on top. `overlayClosable` is what
// `close_on_backdrop_press` sets.
bool DialogBackdropCloses(bool overlayClosable, bool topmost,
                          MouseButton button, float pressY,
                          float dismissBelowY);

struct DialogBackdrop {
    static El* New(Ctx* cx);
};
struct DialogPopup {
    static El* New(Ctx* cx);
};
struct DialogTitle {
    static El* New(Ctx* cx);
};
struct DialogDescription {
    static El* New(Ctx* cx);
};
struct DialogClose {
    static El* New(Ctx* cx, int clickId = 0);
    // trigger(build): the wrapper around a button that already supports
    // pointer, keyboard and accessibility activation. Rust builds
    // `Button::new("close").accessibility_label("Close").on_click(activate)`
    // and hands it to the builder for presentation; here the builder makes
    // the button and `DialogCloseActivation` puts the name and the Cancel
    // dispatch on it. The wrapper does not also handle clicks when a trigger
    // is supplied, so the close activates once.
    static El* WithTrigger(Ctx* cx, El* trigger, int clickId = 0);
};
// The accessible name "Close" and cancel activation a close trigger carries.
El* DialogCloseActivation(El* button);

// Unstyled trigger that opens a dialog on a pointer press or keyboard
// activation. It takes the press, not the click, and stops it there; a key
// opens on its release.
struct DialogTrigger {
    static El* New(Ctx* cx, Listener onOpen = {}, DialogHandle handle = {},
                   Str id = StrL("dialog-trigger"));
};

// What a Dialog and an AlertDialog (which is one) hold and set alike: the
// viewport host, its focus trap, and whether it is open.
template <typename Self>
struct DialogBuilder {
    Ctx* cx = nullptr;
    El* root = nullptr;
    // focus_trap("dialog-{layer}"): the popup keeps Tab inside itself while
    // it is open. A stack of dialogs names one trap per layer, so the top one
    // traps on its own rather than sharing with the dialog underneath.
    Str trap = {};
    bool open = true;
    DialogHandle handle = {};

    // The viewport host, like Rust Dialog's deferred+anchored overlay. A
    // popup in normal flow lands centered; the caller lays the host out
    // differently by styling `root`, which is Rust's refine_style on the
    // host.
    static Self* NewHost(Ctx* cx, AccessibilityRole role, Str trapName) {
        Arena* a = cx->a;
        Self* d = ArenaNew<Self>(a);
        d->cx = cx;
        d->trap = trapName;
        d->root = Div(a)
                      ->Role(role)
                      ->AriaModal(true)
                      ->Fixed()
                      ->Top(0)
                      ->Left(0)
                      ->W(kFill)
                      ->H(kFill)
                      ->Flex()
                      ->ItemsCenter()
                      ->JustifyCenter();
        return d;
    }
    Self* Open(bool value) {
        open = value;
        return static_cast<Self*>(this);
    }
    Self* Handle(DialogHandle value) {
        handle = value;
        return static_cast<Self*>(this);
    }
    Self* Trap(Str name) {
        trap = name;
        return static_cast<Self*>(this);
    }
    Self* AccessibilityLabel(Str label) {
        if (root) root->AriaLabel(label);
        return static_cast<Self*>(this);
    }
    // The author id platform accessibility clients read.
    Self* AccessibilityId(Str value) {
        if (root) root->AccessibilityId(value);
        return static_cast<Self*>(this);
    }
    Self* AccessibilityDescription(Str description) {
        if (root) root->AriaDescription(description);
        return static_cast<Self*>(this);
    }
    // The topmost active dialog is the modal accessibility scope.
    Self* Topmost(bool topmost) {
        if (root) root->AriaModal(topmost);
        return static_cast<Self*>(this);
    }
    Self* Backdrop(El* backdrop) {
        if (backdrop) {
            root->Child(backdrop);
        }
        return static_cast<Self*>(this);
    }
    El* IntoEl() {
        bool visible = handle.IsValid() ? handle.IsOpen(cx->app, open) : open;
        return visible ? root : Div(cx->a);
    }
};

struct Dialog : DialogBuilder<Dialog> {
    static Dialog* New(Ctx* cx);
    Dialog* Popup(El* popup);
};
} // namespace gpui
#endif // GPUI_BASE_DIALOG_H_
