#ifndef GPUI_UI_DIALOG_H_
#define GPUI_UI_DIALOG_H_
/* Themed dialog — crates/ui/src/dialog */

#include "ui/sizing.h"
#include "ui/button.h"

namespace gpui {

// Identifies a dialog in the window where it was opened, through its exit. No
// other window has an equal one.
struct DialogId {
    bool IsValid() const { return value != UINT32_MAX; }
    bool operator==(const DialogId&) const = default;

  private:
    uint32_t window = 0;
    uint32_t value = UINT32_MAX;
    friend DialogId DialogIdOf(const struct WindowLayers* layers, uint32_t id);
    friend void WindowCloseDialogById(Ctx* cx, DialogId id);
};

namespace component {

using gpui::DialogId;

// crates/ui/src/dialog/dialog.rs::ANIMATION_DURATION. The runtime motion seam
// uses milliseconds rather than std::time::Duration.
constexpr float ANIMATION_DURATION = 250.f;

// dialog/entrance.rs. Closing plays the entrance back out. Reduced motion,
// DialogEntrance::None and a zero theme duration open and close in one frame.
// SlideDown is the default.
enum class DialogEntrance : uint8_t {
    SlideDown,
    Fade,
    FadeSlide,
    None,
};

// One frame of the window dialog layer, filled in before the dialog's view
// renders and read back for the exit clock. A dialog built on its own leaves
// `bound` clear and keeps the entrance clock it already had.
struct DialogMount {
    bool bound = false;
    uint32_t id = 0;
    // Index in the window's dialog list, including dialogs that are leaving.
    // Identity for traps and element state is `id`, not this slot.
    int layerIx = 0;
    // Number of open dialogs beneath this layer.
    int stackDepth = 0;
    bool closing = false;
    bool topmost = true;
    bool showOverlay = true;
    bool exitEnabled = false;
    // Set when a Dialog read this mount and sampled its presence clock. A
    // closing layer whose render never did (the view is gone, or built no
    // open Dialog) has no exit to finish, and the layer unmounts it.
    bool sampled = false;
    bool unmount = false;
    float visibility = 1;
    float surfaceY = 0;
    int trapFocus = 0;
    // Focus handles of the default footer's buttons (DefaultButtonFocus), kept
    // by the layer so they outlive the rebuilt elements.
    FocusHandle cancelFocus = {};
    FocusHandle okFocus = {};
    // Set by an alert whose default footer should open with OK focused
    // instead of Cancel.
    bool okIsDefault = false;
    // Sits right before the footer in the tab order, and the handle a primary
    // footer button tracks when the caller gave it none.
    FocusHandle footerStart = {};
    FocusHandle defaultAction = {};
    // The primary button offered while this footer was built. Cleared when
    // the footer has none that can be activated.
    FocusHandle offeredAction = {};
};

// The layer sets this for the view it is about to render, then clears it.
void DialogBindMount(DialogMount* mount);
// A primary button that can be activated records itself while its dialog is
// rendering. The footer keeps the last one that is inside it.
void DialogNotePrimaryButton(El* button);

// EntranceSurface::prepaint. `top` is the resolved resting top. Travel
// shrinks to the space above `topLimit`, and the result is a y offset
// (negative while the surface is still above its rest).
float DialogFadeSlideOffset(float top, float topLimit, float travel,
                            float progress);

// The source keeps the standard action row in one value and lets Dialog and
// AlertDialog share it. Listener is this runtime's stale-safe projection of
// the three retained Rust callbacks.
//
// Every field is unset until a builder sets it, and an unset field falls back
// to its documented default when the dialog renders, so Merge — what
// Dialog::ButtonProps does — overrides only the fields a value sets. Rust's
// Option<T> is a `has*` flag beside the value here; a null Str and an invalid
// Listener already say "unset".
struct DialogButtonProps {
    Str okText = {};
    ButtonVariant okVariant = ButtonVariant::Primary;
    bool hasOkVariant = false;
    Str cancelText = {};
    ButtonVariant cancelVariant = ButtonVariant::Default;
    bool hasCancelVariant = false;
    bool showCancel = false;
    bool hasShowCancel = false;
    Listener onOk = {};
    Listener onCancel = {};
    Listener onClose = {};

    DialogButtonProps* OkText(Str value);
    DialogButtonProps* OkVariant(ButtonVariant value);
    DialogButtonProps* CancelText(Str value);
    DialogButtonProps* CancelVariant(ButtonVariant value);
    DialogButtonProps* ShowCancel(bool value = true);
    DialogButtonProps* OnOk(Listener value);
    DialogButtonProps* OnCancel(Listener value);
    DialogButtonProps* OnClose(Listener value);
    // Takes over every field `other` sets and keeps the rest.
    void Merge(const DialogButtonProps& other);
    // Whether the default footer renders a Cancel button. Default is false.
    bool IsCancelShown() const;
    // Whether OK is the default action, the one Enter runs on opening. Only
    // the primary variant claims that role; a destructive one never does.
    bool IsOkDefault() const;
    El* RenderOk(Ctx* cx, Str id, bool outline = false,
                 FocusHandle focus = {}) const;
    El* RenderCancel(Ctx* cx, Str id, FocusHandle focus = {}) const;
};

// Declarative dialog parts retain their own element, matching the seven Rust
// files in ui/dialog instead of making every caller rebuild their defaults.
struct DialogContent {
    El* root = nullptr;
    static DialogContent* New(Ctx* cx);
    DialogContent* Child(El* child);
    El* IntoEl();
};

struct DialogHeader {
    El* root = nullptr;
    static DialogHeader* New(Ctx* cx);
    DialogHeader* Child(El* child);
    El* IntoEl();
};

struct DialogTitle {
    El* root = nullptr;
    static DialogTitle* New(Ctx* cx);
    DialogTitle* Child(El* child);
    El* IntoEl();
};

struct DialogDescription {
    El* root = nullptr;
    static DialogDescription* New(Ctx* cx);
    DialogDescription* Child(El* child);
    El* IntoEl();
};

// Rust exposes this as a marker trait. POD elements use an explicit marker
// value because they do not have a component inheritance graph.
struct DialogFooterButton {
    bool cancel = false;
    bool action = false;
    bool IsCancel() const { return cancel; }
    bool IsAction() const { return action; }
};

struct DialogFooter {
    El* root = nullptr;
    static DialogFooter* New(Ctx* cx);
    DialogFooter* Child(El* child);
    El* IntoEl();
};

struct DialogClose {
    Ctx* cx = nullptr;
    El* root = nullptr;
    El* slot = nullptr;
    // The button of a trigger already closes the dialog itself.
    bool hasTrigger = false;
    DialogFooterButton semantic = {true, false};
    static DialogClose* New(Ctx* cx);
    DialogClose* Child(El* child);
    // trigger(build): the supplied button gets the accessible name "Close"
    // and cancel activation, and the wrapper stops handling clicks itself.
    // The caller supplies only presentation — `Small()->Ghost()->Icon(..)`.
    DialogClose* Trigger(Button* button);
    El* IntoEl();
};

struct DialogAction {
    Ctx* cx = nullptr;
    El* root = nullptr;
    DialogFooterButton semantic = {false, true};
    static DialogAction* New(Ctx* cx);
    DialogAction* Child(El* child);
    El* IntoEl();
};

struct Dialog {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Str title = {};
    Str description = {};
    bool open = false;
    El* body = nullptr;
    // content() in Rust can replace the title/body/footer composition with a
    // complete DialogContent tree. Surface is that tree; the Dialog still
    // owns the modal host, panel, overlay, and close button.
    El* surface = nullptr;
    DialogButtonProps buttonProps = {};

    // AlertDialog::w.
    float width = 448;
    // DialogProps::max_width. Caps the painted surface below `width`.
    bool hasMaxWidth = false;
    float maxWidth = 0;
    float height = 0;
    // DialogProps::margin_top. Unset keeps a tenth of the viewport height.
    bool hasMarginTop = false;
    float marginTop = 0;
    // DialogProps::centered. The surface's left-center sits at the vertical
    // middle of the viewport, in place of the margin_top offset.
    bool centered = false;
    // DialogProps::entrance. SlideDown keeps the legacy quarter-second drop.
    DialogEntrance entrance = DialogEntrance::SlideDown;
    // DialogProps::overlay. The alert story's dialogs never tint the page.
    bool overlay = true;
    bool overlayClosable = true;
    // close_on_escape. Rust hangs the key context off it, so turning it off
    // takes Enter with it: the two bindings live in the one context, and a
    // dialog that does not declare it has neither.
    bool keyboard = true;
    // BaseDialogRoot::AlertDialog: the themed surface is shared, while the
    // modal host keeps its alert-dialog accessibility role and dismissal
    // semantics.
    bool alertHost = false;
    // The stable host id once a window layer has bound this dialog, and the
    // caller's layer index before that. Buttons and the focus trap use it.
    // The stacked offset comes from DialogMount::stackDepth.
    int layerIx = 0;
    float radius = 0;
    Background background = {};
    Rgba foreground = {};
    bool hasBackground = false;
    bool hasForeground = false;
    // AlertDialog::icon sits inline before the title. A story that builds its
    // own DialogHeader can center the group instead and put a large glyph
    // above it.
    IconName icon = IconName::None;
    Rgba iconColor = {};
    bool hasIconColor = false;
    float iconSize = 16;
    bool headerCentered = false;

    // Compatibility extension used by the story's destructive outline case;
    // the source's DialogButtonProps otherwise owns the action configuration.
    bool okOutline = false;
    // AlertDialog::close_button, the x in the corner.
    bool closeButton = false;

    // DialogFooter. `footer` replaces the action row outright; the flags
    // restyle the row the way the stories refine DialogFooter.
    El* footer = nullptr;
    bool footerVertical = false;
    // The buttons share the row (flex_1) rather than sitting at its end.
    bool footerStretch = false;
    bool footerMuted = false;
    bool footerDivider = false;
    // Dialog::shadow. Set means the caller named the layers, including none.
    bool hasShadows = false;
    const BoxShadow* shadows = nullptr;
    int shadowCount = 0;

    static Dialog* New(Ctx* cx);
    // Plain text also supplies the accessible name and description.
    Dialog* Title(Str s);
    Dialog* Description(Str s);
    Dialog* Open(bool v);
    Dialog* Body(El* e);
    // Rust's content(). It does not scroll in a window shorter than the
    // dialog, as it may hold a header and a footer: give the part between
    // them a scroll area, and the content MinH(0).
    Dialog* Surface(El* e);
    Dialog* W(float px);
    Dialog* MaxW(float px);
    Dialog* H(float px);
    Dialog* MarginTop(float px);
    // Centers the dialog vertically, whatever its height, in place of
    // MarginTop.
    Dialog* Centered();
    Dialog* Entrance(DialogEntrance value);
    Dialog* Overlay(bool v);
    Dialog* OverlayClosable(bool v);
    Dialog* Keyboard(bool v);
    Dialog* Layer(int ix);
    Dialog* Radius(float px);
    Dialog* Bg(Background color);
    Dialog* Fg(Rgba color);
    Dialog* Icon(IconName n, Rgba color, float size = 16);
    Dialog* HeaderCentered(bool v = true);
    Dialog* OkText(Str s);
    Dialog* CancelText(Str s);
    Dialog* CancelVariant(ButtonVariant v);
    Dialog* OkVariant(ButtonVariant v, bool outline = false);
    Dialog* ShowCancel(bool v);
    // Overrides only the fields `value` sets; the call order does not matter.
    Dialog* ButtonProps(const DialogButtonProps& value);
    // AlertDialog::confirm(): the standard OK / Cancel pair.
    Dialog* Confirm();
    Dialog* CloseButton(bool v = true);
    Dialog* Footer(El* e);
    Dialog* FooterVertical(bool v = true);
    Dialog* FooterStretch(bool v = true);
    Dialog* FooterMuted(bool v = true);
    Dialog* FooterDivider(bool v = true);
    // Replaces dialog_shadow. An empty list clears the shadow. The caller's
    // layers are not scaled by the entrance; the default shadow is.
    Dialog* Shadow(const BoxShadow* values, int count);
    Dialog* OnClose(Listener fn);
    Dialog* OnCancel(Listener fn);
    Dialog* OnOk(Listener fn);
    El* IntoEl(WinSize size);

  private:
    // `base` with the layer index on it: two open dialogs must not share a
    // hover or a click id, which a flat string would give them.
    Str LayerId(Str base) const;
    El* Header();
    El* Actions();
};

// The source's AlertDialog is a distinct opinionated façade around Dialog,
// not a mode bit on it. Keep that public structure while forwarding the
// compatible rendering vocabulary to the shared surface implementation.
struct AlertDialog {
    Dialog* base = nullptr;

    static AlertDialog* New(Ctx* cx);
    AlertDialog* Title(Str value);
    AlertDialog* Description(Str value);
    AlertDialog* Open(bool value);
    AlertDialog* Body(El* value);
    AlertDialog* Surface(El* value);
    AlertDialog* W(float value);
    AlertDialog* H(float value);
    // Overrides the tenth-of-the-viewport top offset on the alert surface.
    AlertDialog* MarginTop(float value);
    // Centers the alert vertically, whatever its height, in place of
    // MarginTop.
    AlertDialog* Centered();
    // The same entrance policy as Dialog::Entrance.
    AlertDialog* Entrance(DialogEntrance value);
    AlertDialog* Overlay(bool value);
    AlertDialog* Keyboard(bool value);
    AlertDialog* Layer(int value);
    AlertDialog* Radius(float value);
    AlertDialog* Bg(Background value);
    AlertDialog* Fg(Rgba value);
    AlertDialog* Icon(IconName value, Rgba color, float size = 16);
    AlertDialog* HeaderCentered(bool value = true);
    // Overrides only the fields `value` sets, so the Cancel button Confirm()
    // asked for and callbacks set earlier survive, whatever the call order.
    AlertDialog* ButtonProps(const DialogButtonProps& value);
    AlertDialog* OkText(Str value);
    AlertDialog* CancelText(Str value);
    AlertDialog* CancelVariant(ButtonVariant value);
    AlertDialog* OkVariant(ButtonVariant value, bool outline = false);
    AlertDialog* ShowCancel(bool value);
    // OK and Cancel buttons. Opened with WindowOpenAlertDialog, the dialog
    // focuses OK while OkVariant is Primary, so Enter confirms. With any other
    // variant it focuses Cancel; use Danger for a destructive action.
    AlertDialog* Confirm();
    AlertDialog* CloseButton(bool value = true);
    AlertDialog* Footer(El* value);
    AlertDialog* FooterVertical(bool value = true);
    AlertDialog* FooterStretch(bool value = true);
    AlertDialog* FooterMuted(bool value = true);
    AlertDialog* FooterDivider(bool value = true);
    AlertDialog* OnClose(Listener value);
    AlertDialog* OnCancel(Listener value);
    AlertDialog* OnOk(Listener value);
    El* IntoEl(WinSize size);
};

} // namespace component
} // namespace gpui
#endif // GPUI_UI_DIALOG_H_
