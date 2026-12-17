#include "base/alert_dialog.h"
#include "base/focus_trap.h"
#include "base/element_ext.h"

namespace gpui {

El* AlertDialogBackdrop::New(Ctx* cx) {
    Arena* a = cx->a;
    return UiRoot(a, StrL("alert-dialog-backdrop"), 0);
}
El* AlertDialogPopup::New(Ctx* cx) {
    Arena* a = cx->a;
    // Presses on the popup stay off the backdrop behind it (occlude()).
    return UiRoot(a, StrL("alert-dialog-popup"), 0)->StopMouseDown();
}
El* AlertDialogTitle::New(Ctx* cx) {
    Arena* a = cx->a;
    return UiRoot(a, StrL("alert-dialog-title"), 0);
}
El* AlertDialogDescription::New(Ctx* cx) {
    Arena* a = cx->a;
    return UiRoot(a, StrL("alert-dialog-description"), 0);
}
// Dispatch from a node inside the alert dialog, not from whatever holds
// focus. A web view or another window can take focus back; the click still
// has to reach this dialog's Confirm or Cancel. The anchor is not a tab
// stop. If it was never collected, dispatch falls back to the focused node.
static El* AlertDispatchPart(Ctx* cx, Str id, uint32_t action) {
    Arena* a = cx->a;
    FocusHandle anchor = FocusHandleNew(cx);
    El* mark =
        Div(a)->Absolute()->W(0)->H(0)->TrackFocus(anchor)->TabStop(false);
    return Div(a)->PathClick(id)->Child(mark)->OnClickActionAt(action, anchor);
}
// A click that already named its own anchor keeps it. One that did not —
// a component OK or Cancel button — dispatches from the popup, which is
// the dialog's focus node.
static void AnchorUnsetDialogActions(El* el, int focusId) {
    if (!el || !focusId) {
        return;
    }
    if ((el->clickAction == action::Cancel() ||
         el->clickAction == action::Confirm()) &&
        !el->clickActionFocusId) {
        el->clickActionFocusId = focusId;
    }
    for (El* child = el->first; child; child = child->next) {
        AnchorUnsetDialogActions(child, focusId);
    }
}
El* AlertDialogCancel::New(Ctx* cx) {
    // Rust's close parts carry no focus handle of their own, so the dialog's
    // is what a keystroke reaches and neither button shows a focus ring.
    return AlertDispatchPart(cx, StrL("alert-dialog-cancel"), action::Cancel());
}
El* AlertDialogAction::New(Ctx* cx) {
    // `Confirm { secondary: false }`, which is the plain payload.
    return AlertDispatchPart(cx, StrL("alert-dialog-action"),
                             action::Confirm());
}
// The trigger takes the press, not the click, as its Rust counterpart does.
El* AlertDialogTrigger::New(Ctx* cx, Listener onOpen, DialogHandle handle) {
    return DialogTrigger::New(cx, onOpen, handle, StrL("alert-dialog-trigger"));
}

AlertDialog* AlertDialog::New(Ctx* cx) {
    // Rust's AlertDialog is a Dialog, so its host centers the popup the same
    // way, and styling `root` replaces that.
    return NewHost(cx, AccessibilityRole::AlertDialog, StrL("alert-dialog"));
}

AlertDialog* AlertDialog::Popup(El* popup) {
    if (popup) {
        int id = FocusTrapId(trap);
        popup->TrapId(id);
        if (!popup->style.focusId) {
            popup->FocusId(id)->TabStop(false);
        }
        AnchorUnsetDialogActions(popup, popup->style.focusId);
        FocusTrapArm(cx->win, id);
        root->Child(popup);
    }
    return this;
}

} // namespace gpui
