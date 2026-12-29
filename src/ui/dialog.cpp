#include "ui/i18n.h"
#include "base/layout_direction.h"
#include "ui/dialog.h"
#include "base/motion.h"
#include "base/focus_trap.h"
#include "ui/button.h"
#include "ui/window_ext.h"
#include "base/popup.h"

namespace gpui {

namespace component {

static float DialogEase(float t) {
    // x1 = 1/3, x2 = 2/3 make the bezier's time mapping the identity, which
    // keeps the trajectory this dialog was tuned with before `cubic_bezier`
    // solved for x; vaul's (0.32, 0.72, 0, 1) is far more front-loaded under
    // the CSS-correct solver.
    return CubicBezier(1.f / 3.f, 0.72f, 2.f / 3.f, 1.f, t);
}

// Fade and FadeSlide sample the theme's enter easing. MotionAppear asks for
// a function pointer, and it samples that pointer before it returns, so the
// easing copied just before the call is the one this frame uses.
static Easing gDialogEnterEase = Easing::EaseOut();

static float DialogEnterEase(float t) {
    // The delta drives opacity and shadow alpha, so an overshooting theme
    // curve stays in range.
    return ClampF01(gDialogEnterEase.Sample(t));
}

static DialogMount* gDialogMount = nullptr;
// Primary buttons noted while a mounted dialog renders. Rust offers the
// button while the footer lays out; here Button::IntoEl runs first, so the
// footer keeps the last recorded button that is inside it. A button in the
// body is not the default action.
static Vec<El*> gPrimaryButtons;
// DialogFooter rows built while a dialog renders. A footer passed to
// footer() is scoped by the action row. One placed in the content is
// scoped when the dialog attaches that content.
static Vec<El*> gDialogFooters;

void DialogBindMount(DialogMount* mount) {
    if (gDialogMount) PopDialogLayer();
    gDialogMount = mount;
    if (mount) PushDialogLayer(mount->stackDepth);
    if (!mount) {
        VecClear(gPrimaryButtons);
        VecClear(gDialogFooters);
    }
}

void DialogNotePrimaryButton(El* button) {
    if (!button || !gDialogMount || !gDialogMount->bound) {
        return;
    }
    VecAppend(gPrimaryButtons, button);
}

static bool ElContains(const El* root, const El* node) {
    if (!root || !node) {
        return false;
    }
    if (root == node) {
        return true;
    }
    for (const El* child = root->first; child; child = child->next) {
        if (ElContains(child, node)) {
            return true;
        }
    }
    return false;
}

static El* LastPrimaryIn(El* root) {
    El* found = nullptr;
    for (int i = 0; i < len(gPrimaryButtons); i++) {
        El* button = gPrimaryButtons[i];
        if (ElContains(root, button)) {
            found = button;
        }
    }
    return found;
}

// The last disabled button in this footer. A primary that disables itself
// while it holds the layer default-action handle has to keep that handle,
// or the handle leaves the tree and Enter falls through to the dialog.
static El* LastDisabledButtonIn(El* e) {
    if (!e) {
        return nullptr;
    }
    El* found = e->buttonDisabled ? e : nullptr;
    for (El* child = e->first; child; child = child->next) {
        if (El* inner = LastDisabledButtonIn(child)) {
            found = inner;
        }
    }
    return found;
}

struct DialogFooterKeys {
    uint32_t layerId = 0;

    // The key press that opened the dialog may still be held when it appears.
    // Its repeats must not arm the focused default action, or releasing the
    // key would activate it.
    static void OnCapture(DialogFooterKeys* self, Ctx* cx, const KeyEvent* ev) {
        if (!self || !ev || !cx || !cx->win) {
            return;
        }
        if (!ev->held || (ev->vk != KeyReturn && ev->vk != KeySpace)) {
            return;
        }
        WindowLayers* layers = WindowLayersOf(cx->win);
        if (!layers) {
            return;
        }
        for (const WindowLayer& layer : layers->dialogs) {
            if (layer.id == self->layerId && layer.offeredAction.IsValid() &&
                FocusHandleIsFocused(cx->win, layer.offeredAction)) {
                WindowPreventDefault(cx);
                return;
            }
        }
    }
};

// Places the footer and, when this dialog is mounted, records its default
// action: the last primary button in the footer that can be activated.
static El* DialogFooterScope(Ctx* cx, El* row) {
    if (!cx || !row || !gDialogMount || !gDialogMount->bound) {
        VecClear(gPrimaryButtons);
        return row;
    }
    El* button = LastPrimaryIn(row);
    VecClear(gPrimaryButtons);
    FocusHandle offered = {};
    if (button) {
        // Keep a handle the button already tracks, including a default
        // OK/Cancel handle. A path id is still unresolved here, so a
        // custom footer button takes the layer handle instead.
        if (button->style.focusId) {
            offered.id = button->style.focusId;
        } else if (gDialogMount->defaultAction.IsValid()) {
            button->TrackFocus(gDialogMount->defaultAction);
            offered = gDialogMount->defaultAction;
        }
    } else if (cx->win && gDialogMount->defaultAction.IsValid() &&
               FocusHandleIsFocused(cx->win, gDialogMount->defaultAction)) {
        // The offered button disabled itself and is no longer a default
        // action. Put the handle it still holds back on that control so
        // it stays in the focus list and can swallow Enter and Space.
        if (El* disabled = LastDisabledButtonIn(row)) {
            disabled->TrackFocus(gDialogMount->defaultAction);
        }
    }
    gDialogMount->offeredAction = offered;

    Arena* a = cx->a;
    El* start = Div(a)
                    ->Absolute()
                    ->W(0)
                    ->H(0)
                    ->TrackFocus(gDialogMount->footerStart)
                    ->TabStop(false);
    auto keys = ElementStateEntity<DialogFooterKeys>(
        cx, StrDup(a, fmt("dialog-footer-%d", (int)gDialogMount->id)),
        StrL("gpui::component::DialogFooterKeys"));
    if (DialogFooterKeys* state = keys.Get(cx)) {
        state->layerId = gDialogMount->id;
    }
    return Div(a)->W(kFill)->Child(start)->Child(row)->CaptureKeyDown(
        ListenTo(keys, &DialogFooterKeys::OnCapture));
}

static bool IsRecordedFooter(const El* e) {
    for (int i = 0; i < len(gDialogFooters); i++) {
        if (gDialogFooters[i] == e) {
            return true;
        }
    }
    return false;
}

// A nested DialogFooter is part of the outer one. Only the outer row is
// the footer of the content.
static bool IsOutermostRecordedFooter(const El* e) {
    if (!IsRecordedFooter(e)) {
        return false;
    }
    for (int i = 0; i < len(gDialogFooters); i++) {
        El* other = gDialogFooters[i];
        if (other != e && ElContains(other, e)) {
            return false;
        }
    }
    return true;
}

static void ScopeContentFooters(Ctx* cx, El* node) {
    if (!node) {
        return;
    }
    El* prev = nullptr;
    for (El* child = node->first; child;) {
        El* next = child->next;
        if (IsOutermostRecordedFooter(child)) {
            El* scoped = DialogFooterScope(cx, child);
            scoped->next = next;
            if (prev) {
                prev->next = scoped;
            } else {
                node->first = scoped;
            }
            if (node->last == child) {
                node->last = scoped;
            }
            prev = scoped;
        } else {
            ScopeContentFooters(cx, child);
            prev = child;
        }
        child = next;
    }
}

struct DialogWrapperKeys {
    bool pressed = false;
    bool confirm = false;
    int pressedVk = 0;
    Window* win = nullptr;
    Subscription blur = {};
    Entity<DialogWrapperKeys> self = {};

    static void DropBlur(DialogWrapperKeys* self) {
        if (self->win && self->blur.IsValid()) {
            WindowUnsubscribeBlur(self->win, self->blur);
        }
        self->blur = {};
        self->win = nullptr;
    }

    // Cancel the press if focus leaves the control, even if it later returns.
    static void OnBlur(DialogWrapperKeys* self, Ctx*, const FocusHandle*) {
        if (!self) {
            return;
        }
        self->pressed = false;
        self->pressedVk = 0;
    }

    static void OnDown(DialogWrapperKeys* self, Ctx* cx, const KeyEvent* ev) {
        if (!self || !ev || !cx) {
            return;
        }
        // Both halves of a keystroke arrive at OnKeyDown. The character
        // half has no virtual key; Space types a space, and treating that
        // as a non-activation would clear the press before the release.
        if (!ev->vk) {
            return;
        }
        bool activation = (ev->vk == KeyReturn || ev->vk == KeySpace) &&
                          !ev->shift && !ev->ctrl && !ev->alt &&
                          !ev->platform && !ev->function &&
                          !ev->preferCharacterInput;
        if (activation) {
            WindowPreventDefault(cx);
        }
        // A repeat continues a press made here, or belongs to one made
        // before the dialog opened.
        if (ev->held) {
            return;
        }
        DropBlur(self);
        self->pressed = false;
        self->pressedVk = 0;
        // The press belongs to the focused control. Losing that focus
        // cancels it, even if the same control is focused again later.
        if (activation && cx->win) {
            FocusHandle focus = WindowFocused(cx->win);
            if (focus.IsValid()) {
                self->pressed = true;
                self->pressedVk = ev->vk;
                if (self->self.IsValid()) {
                    self->win = cx->win;
                    self->blur = WindowOnBlur(
                        cx->win, focus,
                        ListenTo(self->self, &DialogWrapperKeys::OnBlur));
                }
            }
        }
    }

    static void OnUp(DialogWrapperKeys* self, Ctx* cx, const KeyEvent* ev) {
        if (!self || !cx || !cx->win) {
            return;
        }
        bool run = self->pressed && ev && ev->vk == self->pressedVk &&
                   !ev->shift && !ev->ctrl && !ev->alt && !ev->platform &&
                   !ev->function;
        self->pressed = false;
        self->pressedVk = 0;
        DropBlur(self);
        if (!run) {
            return;
        }
        WindowDispatchAction(
            cx->win, self->confirm ? action::Confirm() : action::Cancel(), 0);
    }
};

static El* DialogKeyboardClick(Ctx* cx, El* wrapper, Str key, bool confirm) {
    auto keys = ElementStateEntity<DialogWrapperKeys>(
        cx, key, StrL("gpui::component::DialogWrapperKeys"));
    if (DialogWrapperKeys* state = keys.Get(cx)) {
        state->confirm = confirm;
        state->self = keys;
    }
    return wrapper->OnKeyDown(ListenTo(keys, &DialogWrapperKeys::OnDown))
        ->OnKeyUp(ListenTo(keys, &DialogWrapperKeys::OnUp));
}

static Str DialogLayerName(Ctx* cx, const char* base) {
    if (gDialogMount && gDialogMount->bound) {
        return StrDup(cx->a, fmt("%s-%d", Str(base), (int)gDialogMount->id));
    }
    return Str(base);
}

float DialogFadeSlideOffset(float top, float topLimit, float travel,
                            float progress) {
    float available = top - topLimit;
    if (available < 0) {
        available = 0;
    }
    if (travel < 0) {
        travel = 0;
    }
    if (travel > available) {
        travel = available;
    }
    if (progress < 0) {
        progress = 0;
    }
    if (progress > 1) {
        progress = 1;
    }
    return -travel * (1.f - progress);
}

// dialog.rs dialog_shadow: shadow_xl's two layers, with the ink scaled by
// the entrance delta. A dialog that is not animating paints them at rest.
static void DialogShadow(El* panel, float delta) {
    if (!panel) {
        return;
    }
    float alpha = 0.1f * delta;
    BoxShadow shadows[2] = {
        {0, 20, 25, -5, RgbaHsla(0, 0, 0, alpha), false},
        {0, 8, 10, -6, RgbaHsla(0, 0, 0, alpha), false},
    };
    panel->Shadows(shadows, 2);
}

struct DialogFadeSlideHook {
    AnchoredPlacedHook placed;
    El* surface = nullptr;
    float travel = 0;
    float topLimit = 0;
    float progress = 0;
};

static void ShiftDialogTree(El* e, float dy) {
    if (!e || dy == 0) {
        return;
    }
    e->y += dy;
    for (El* c = e->first; c; c = c->next) {
        ShiftDialogTree(c, dy);
    }
}

// Runs from the positioner's on_placed, after the corner clamp has written
// the resting bounds. Shifting here is before accessibility collection, so
// the accessible box, the paint, and the hit rects all follow the travel.
static void DialogFadeSlidePlaced(void* user, AnchoredPosition position,
                                  Bounds) {
    DialogFadeSlideHook* hook = (DialogFadeSlideHook*)user;
    if (!hook || !hook->surface) {
        return;
    }
    float dy = DialogFadeSlideOffset(position.bounds.y, hook->topLimit,
                                     hook->travel, hook->progress);
    ShiftDialogTree(hook->surface->first, dy);
}

static void ApplyDialogButtonVariant(Button* button, ButtonVariant variant) {
    switch (variant) {
        case ButtonVariant::Primary:
            button->Primary();
            break;
        case ButtonVariant::Secondary:
            button->Secondary();
            break;
        case ButtonVariant::Danger:
            button->Danger();
            break;
        case ButtonVariant::Info:
            button->Info();
            break;
        case ButtonVariant::Success:
            button->Success();
            break;
        case ButtonVariant::Warning:
            button->Warning();
            break;
        case ButtonVariant::Ghost:
            button->Ghost();
            break;
        case ButtonVariant::Link:
            button->Link();
            break;
        case ButtonVariant::Text:
            button->Text();
            break;
        case ButtonVariant::Custom:
            // The Rust enum carries ButtonCustomVariant in this case. The
            // dialog's compatibility setter accepts only the discriminator,
            // so a payload-free Custom is the default button rather than a
            // fabricated custom palette.
        case ButtonVariant::Default:
            break;
    }
}

DialogButtonProps* DialogButtonProps::OkText(Str value) {
    okText = value;
    return this;
}
DialogButtonProps* DialogButtonProps::OkVariant(ButtonVariant value) {
    okVariant = value;
    hasOkVariant = true;
    return this;
}
DialogButtonProps* DialogButtonProps::CancelText(Str value) {
    cancelText = value;
    return this;
}
DialogButtonProps* DialogButtonProps::CancelVariant(ButtonVariant value) {
    cancelVariant = value;
    hasCancelVariant = true;
    return this;
}
DialogButtonProps* DialogButtonProps::ShowCancel(bool value) {
    showCancel = value;
    hasShowCancel = true;
    return this;
}
DialogButtonProps* DialogButtonProps::OnOk(Listener value) {
    onOk = value;
    return this;
}
DialogButtonProps* DialogButtonProps::OnCancel(Listener value) {
    onCancel = value;
    return this;
}
DialogButtonProps* DialogButtonProps::OnClose(Listener value) {
    onClose = value;
    return this;
}
void DialogButtonProps::Merge(const DialogButtonProps& other) {
    if (other.okText.s) {
        okText = other.okText;
    }
    if (other.hasOkVariant) {
        OkVariant(other.okVariant);
    }
    if (other.cancelText.s) {
        cancelText = other.cancelText;
    }
    if (other.hasCancelVariant) {
        CancelVariant(other.cancelVariant);
    }
    if (other.hasShowCancel) {
        ShowCancel(other.showCancel);
    }
    if (other.onOk.IsValid()) {
        onOk = other.onOk;
    }
    if (other.onCancel.IsValid()) {
        onCancel = other.onCancel;
    }
    if (other.onClose.IsValid()) {
        onClose = other.onClose;
    }
}
bool DialogButtonProps::IsCancelShown() const {
    return hasShowCancel && showCancel;
}
bool DialogButtonProps::IsOkDefault() const {
    return okVariant == ButtonVariant::Primary;
}

struct DialogButtonKeys {
    // The key press that opened the dialog may still be held when it appears.
    // Its repeats must not arm the button, or releasing the key would
    // activate it.
    static void OnCapture(DialogButtonKeys*, Ctx* cx, const KeyEvent* ev) {
        if (ev->held && (ev->vk == KeyReturn || ev->vk == KeySpace)) {
            WindowPreventDefault(cx);
        }
    }
};

static El* DialogButtonEl(Ctx* cx, Button* button, Str id, FocusHandle focus) {
    if (focus.IsValid()) {
        button->TrackFocus(focus);
    }
    auto keys = ElementStateEntity<DialogButtonKeys>(
        cx, id, StrL("gpui::component::DialogButtonKeys"));
    return button->IntoEl()
        ->CaptureKeyDown(ListenTo(keys, &DialogButtonKeys::OnCapture));
}

El* DialogButtonProps::RenderOk(Ctx* cx, Str id, bool outline,
                                FocusHandle focus) const {
    Button* button = Button::New(cx, id)
                         ->Label(okText.s ? okText : Tr("Dialog.ok"))
                         ->OnClickAction(action::Confirm());
    ApplyDialogButtonVariant(button, okVariant);
    if (outline) {
        button->Outline();
    }
    return DialogButtonEl(cx, button, id, focus);
}
El* DialogButtonProps::RenderCancel(Ctx* cx, Str id, FocusHandle focus) const {
    Button* button =
        Button::New(cx, id)
            ->Label(cancelText.s ? cancelText : Tr("Dialog.cancel"))
            ->OnClickAction(action::Cancel());
    ApplyDialogButtonVariant(button, cancelVariant);
    return DialogButtonEl(cx, button, id, focus);
}

DialogContent* DialogContent::New(Ctx* cx) {
    DialogContent* part = ArenaNew<DialogContent>(cx->a);
    part->root = Div(cx->a)->FlexCol()->W(kFill)->Flex1()->Radius(
        ThemeNow(cx->app).radiusLg);
    return part;
}
DialogContent* DialogContent::Child(El* child) {
    root->Child(child);
    return this;
}
El* DialogContent::IntoEl() {
    return root;
}

DialogHeader* DialogHeader::New(Ctx* cx) {
    DialogHeader* part = ArenaNew<DialogHeader>(cx->a);
    part->root = Div(cx->a)->FlexCol()->Gap(Rems(cx, 0.5f));
    return part;
}
DialogHeader* DialogHeader::Child(El* child) {
    root->Child(child);
    return this;
}
El* DialogHeader::IntoEl() {
    return root;
}

DialogTitle* DialogTitle::New(Ctx* cx) {
    DialogTitle* part = ArenaNew<DialogTitle>(cx->a);
    part->root =
        gpui::DialogTitle::New(cx)->Font(16)->Semibold()->LineHeight(1.25f);
    return part;
}
DialogTitle* DialogTitle::Child(El* child) {
    root->Child(child);
    return this;
}
El* DialogTitle::IntoEl() {
    return root;
}

DialogDescription* DialogDescription::New(Ctx* cx) {
    DialogDescription* part = ArenaNew<DialogDescription>(cx->a);
    part->root = gpui::DialogDescription::New(cx)
                     ->Font(14)
                     ->Fg(ThemeNow(cx->app).mutedFg);
    return part;
}
DialogDescription* DialogDescription::Child(El* child) {
    root->Child(child);
    return this;
}
El* DialogDescription::IntoEl() {
    return root;
}

DialogFooter* DialogFooter::New(Ctx* cx) {
    DialogFooter* part = ArenaNew<DialogFooter>(cx->a);
    float radius = ThemeNow(cx->app).radiusLg;
    part->root = Div(cx->a)
                     ->FlexRowDir(cx->app)
                     ->Gap(Rems(cx, 0.5f))
                     ->JustifyFlexEnd()
                     ->LineHeight(1.25f)
                     ->Corners(0, 0, radius, radius);
    return part;
}
DialogFooter* DialogFooter::Child(El* child) {
    root->Child(child);
    return this;
}
El* DialogFooter::IntoEl() {
    // Remember the row. The action row scopes a footer passed to footer();
    // content scopes one placed there, once the dialog attaches it.
    if (gDialogMount && gDialogMount->bound) {
        VecAppend(gDialogFooters, root);
    }
    return root;
}

DialogClose* DialogClose::New(Ctx* cx) {
    DialogClose* part = ArenaNew<DialogClose>(cx->a);
    part->cx = cx;
    part->slot = gpui::DialogClose::New(cx);
    part->root = Div(cx->a)->W(kFill)->H(kFill)->Child(part->slot);
    return part;
}
DialogClose* DialogClose::Child(El* child) {
    slot->Child(child);
    return this;
}
DialogClose* DialogClose::Trigger(Button* button) {
    if (!button) {
        return this;
    }
    // Rust hands the builder a base button that already carries the name
    // and the Cancel dispatch and styles what comes back; here the styled
    // button is what the caller made, and the activation goes on it before
    // it renders, so a loading one still withholds the click.
    button->AccessibilityLabel(StrL("Close"))->OnClickAction(action::Cancel());
    hasTrigger = true;
    El* trigger = button->IntoEl();
    El* was = slot;
    slot = gpui::DialogClose::WithTrigger(cx, trigger);
    // Whatever children were added before the trigger stay, after it, the
    // way `.children(self.trigger).children(self.children)` orders them.
    for (El* child = was ? was->first : nullptr; child;) {
        El* next = child->next;
        child->next = nullptr;
        slot->Child(child);
        child = next;
    }
    root = Div(cx->a)->W(kFill)->H(kFill)->Child(slot);
    return this;
}
El* DialogClose::IntoEl() {
    // A click on the child bubbles here. GPUI sends a keyboard click only to
    // the focused element, so Enter and Space run the wrapper from the keys.
    if (!hasTrigger) {
        DialogKeyboardClick(cx, root, DialogLayerName(cx, "dialog-close"),
                            false);
    }
    return root;
}

DialogAction* DialogAction::New(Ctx* cx) {
    DialogAction* part = ArenaNew<DialogAction>(cx->a);
    part->cx = cx;
    part->root = Div(cx->a)
                     ->W(kFill)
                     ->H(kFill)
                     ->PathClick(StrL("dialog-action"))
                     ->OnClickAction(action::Confirm());
    return part;
}
DialogAction* DialogAction::Child(El* child) {
    root->Child(child);
    return this;
}
El* DialogAction::IntoEl() {
    // Enter on a plain button inside this wrapper would otherwise be left to
    // the dialog, which confirms whichever button is focused. The keys run
    // the wrapper on release, as a click does.
    DialogKeyboardClick(cx, root, DialogLayerName(cx, "dialog-action"), true);
    return root;
}

Dialog* Dialog::New(Ctx* cx) {
    Arena* a = cx->a;
    Dialog* d = ArenaNew<Dialog>(a);
    d->a = a;
    d->cx = cx;
    return d;
}
Dialog* Dialog::Title(Str s) {
    title = s;
    return this;
}
Dialog* Dialog::Description(Str s) {
    description = s;
    return this;
}
Dialog* Dialog::Open(bool v) {
    open = v;
    return this;
}
Dialog* Dialog::Body(El* e) {
    body = e;
    return this;
}
Dialog* Dialog::Surface(El* e) {
    surface = e;
    return this;
}
Dialog* Dialog::W(float px) {
    width = px;
    return this;
}
Dialog* Dialog::MaxW(float px) {
    hasMaxWidth = true;
    maxWidth = px;
    return this;
}
Dialog* Dialog::H(float px) {
    height = px;
    return this;
}
Dialog* Dialog::MarginTop(float px) {
    hasMarginTop = true;
    marginTop = px;
    return this;
}
Dialog* Dialog::Centered() {
    centered = true;
    return this;
}
Dialog* Dialog::Entrance(DialogEntrance value) {
    entrance = value;
    return this;
}
Dialog* Dialog::Overlay(bool v) {
    overlay = v;
    return this;
}
Dialog* Dialog::OverlayClosable(bool v) {
    overlayClosable = v;
    return this;
}
Dialog* Dialog::Keyboard(bool v) {
    keyboard = v;
    return this;
}
Dialog* Dialog::Layer(int ix) {
    layerIx = ix;
    return this;
}
Dialog* Dialog::Radius(float px) {
    radius = px;
    return this;
}
Dialog* Dialog::Bg(Background color) {
    background = color;
    hasBackground = true;
    return this;
}
Dialog* Dialog::Fg(Rgba color) {
    foreground = color;
    hasForeground = true;
    return this;
}
Dialog* Dialog::Icon(IconName n, Rgba color, float size) {
    icon = n;
    iconColor = color;
    hasIconColor = true;
    iconSize = size;
    return this;
}
Dialog* Dialog::HeaderCentered(bool v) {
    headerCentered = v;
    return this;
}
Dialog* Dialog::OkText(Str s) {
    buttonProps.okText = s;
    return this;
}
Dialog* Dialog::CancelText(Str s) {
    buttonProps.cancelText = s;
    return this;
}
Dialog* Dialog::CancelVariant(ButtonVariant v) {
    buttonProps.CancelVariant(v);
    return this;
}
Dialog* Dialog::OkVariant(ButtonVariant v, bool outline) {
    buttonProps.OkVariant(v);
    okOutline = outline;
    return this;
}
Dialog* Dialog::ShowCancel(bool v) {
    buttonProps.ShowCancel(v);
    return this;
}
Dialog* Dialog::ButtonProps(const DialogButtonProps& value) {
    buttonProps.Merge(value);
    return this;
}
Dialog* Dialog::Confirm() {
    buttonProps.ShowCancel(true);
    return this;
}
Dialog* Dialog::CloseButton(bool v) {
    closeButton = v;
    return this;
}
Dialog* Dialog::Footer(El* e) {
    footer = e;
    return this;
}
Dialog* Dialog::FooterVertical(bool v) {
    footerVertical = v;
    return this;
}
Dialog* Dialog::FooterStretch(bool v) {
    footerStretch = v;
    return this;
}
Dialog* Dialog::FooterMuted(bool v) {
    footerMuted = v;
    return this;
}
Dialog* Dialog::FooterDivider(bool v) {
    footerDivider = v;
    return this;
}
Dialog* Dialog::Shadow(const BoxShadow* values, int count) {
    hasShadows = true;
    shadows = values;
    shadowCount = count > 0 ? count : 0;
    return this;
}
Dialog* Dialog::OnClose(Listener fn) {
    buttonProps.onClose = fn;
    return this;
}
Dialog* Dialog::OnCancel(Listener fn) {
    buttonProps.onCancel = fn;
    return this;
}
Dialog* Dialog::OnOk(Listener fn) {
    buttonProps.onOk = fn;
    return this;
}

// DialogHeader: the icon, title and description, centered as a group once
// there is an icon above them.
El* Dialog::Header() {
    const Theme& th = ThemeNow(cx->app);
    El* head = Div(a)->FlexCol()->W(kFill)->Pad(16)->Gap(Rems(cx, 0.5f));
    El* ic = nullptr;
    if (icon != IconName::None) {
        ic = IconEl(a, icon, iconSize)->Shrink0();
        if (hasIconColor) {
            ic->Fg(iconColor);
        }
    }
    if (headerCentered) {
        head->ItemsCenter();
        if (ic) {
            head->Child(ic);
        }
        ic = nullptr;
    }
    if (title.s && len(title) > 0) {
        El* text = TextEl(a, title)->Font(16)->Semibold()->Fg(th.foreground);
        El* line = text;
        if (ic) {
            line = Div(a)
                       ->FlexRowDir(cx->app)
                       ->Gap(Rems(cx, 0.5f))
                       ->ItemsCenter()
                       ->Child(ic)
                       ->Child(text);
        }
        head->Child(DialogTitle::New(cx)->Child(line)->IntoEl());
    } else if (ic) {
        head->Child(ic);
    }
    if (description.s && len(description) > 0) {
        head->Child(DialogDescription::New(cx)
                        ->Child(TextEl(a, description)
                                    ->Font(14)
                                    ->Fg(th.mutedFg)
                                    ->Wrap()
                                    ->W(kFill))
                        ->IntoEl());
    }
    if (body) {
        // A body clips its content. Give the focus ring room at its edges
        // while keeping the body itself in the same place.
        El* bodyClip = Div(a)
                           ->FlexCol()
                           ->W(kFill)
                           ->PadY(kFocusRingWidth)
                           ->MarginY(-kFocusRingWidth)
                           ->ClipY()
                           ->Child(body);
        if (headerCentered) bodyClip->ItemsCenter();
        head->Child(bodyClip);
    }
    return head;
}

// An id with the dialog's stable id on it, which is what makes two open
// dialogs two sets of controls rather than one shared set.
Str Dialog::LayerId(Str base) const {
    return StrDup(a, fmt("%s-%d", base, layerIx));
}

// DialogFooter: the action row, or whatever the caller put in its place.
El* Dialog::Actions() {
    const Theme& th = ThemeNow(cx->app);
    El* row = Div(a)->W(kFill)->Pad(16)->Gap(Rems(cx, 0.5f));
    if (footerVertical) {
        row->FlexCol();
    } else {
        row->FlexRowDir(cx->app)->JustifyFlexEnd();
    }
    if (footerMuted) {
        row->Bg(th.tokens.muted);
    }
    if (footerDivider) {
        row->BorderT(1, th.border);
    }
    if (footer) {
        row->Child(footer);
        return DialogFooterScope(cx, row);
    }

    // Every id here carries the layer: GPUI scopes an ElementId by its
    // ancestors' and the panel is `.id(layer_ix)`, so two open dialogs give
    // their buttons and their close x distinct identities. Flat hashes here
    // do not, and two dialogs at once shared one hover state — pointing at
    // the top one's close x lit up the one behind it too.
    El* cancel = nullptr;
    // The buttons keep their handles whatever the variant, so changing it
    // while the alert is open does not drop focus.
    FocusHandle cancelFocus = {};
    FocusHandle okFocus = {};
    if (alertHost && gDialogMount && gDialogMount->bound) {
        cancelFocus = gDialogMount->cancelFocus;
        okFocus = gDialogMount->okFocus;
        gDialogMount->okIsDefault = buttonProps.IsOkDefault();
    }
    if (buttonProps.IsCancelShown()) {
        cancel = buttonProps.RenderCancel(cx, LayerId(StrL("dialog-cancel")),
                                          cancelFocus);
    }
    El* ok = buttonProps
                 .RenderOk(cx, LayerId(StrL("dialog-ok")), okOutline, okFocus);

    // Stacked, the primary action leads; in a row it sits at the end.
    if (footerVertical) {
        row->Child(ok->W(kFill));
        if (cancel) {
            row->Child(cancel->W(kFill));
        }
        return DialogFooterScope(cx, row);
    }
    if (cancel) {
        row->Child(footerStretch ? cancel->Flex1() : cancel);
    }
    row->Child(footerStretch ? ok->Flex1() : ok);
    return DialogFooterScope(cx, row);
}

struct MountedDialogConfirm {
    Listener onOk;
    uint32_t layerId = 0;

    static void Run(MountedDialogConfirm* self, Ctx* cx,
                    const ClickEvent* event) {
        WindowLayers* layers = WindowLayersOf(cx->win);
        // Until the initial focus settles, Enter reaches the host instead of
        // the button it will focus, and the user has not seen the dialog yet.
        if (layers) {
            for (const WindowLayer& layer : layers->dialogs) {
                if (layer.id == self->layerId && layer.initialFocusPending) {
                    return;
                }
            }
        }
        // The listener still decides whether to close. If it closes this
        // dialog, keep focus available to the app through the exit.
        int64_t previous = -1;
        if (layers) {
            previous = layers->confirmingDialog;
            layers->confirmingDialog = self->layerId;
        }
        ListenerCall(cx->app, cx->win, self->onOk, event);
        if (layers && WindowLayersOf(cx->win) == layers) {
            layers->confirmingDialog = previous;
        }
    }
};

El* Dialog::IntoEl(WinSize size) {
    if (!open) {
        return Div(a);
    }
    const Theme& th = ThemeNow(cx->app);
    DialogMount* mountEarly = gDialogMount;
    int stackDepth = layerIx;
    if (mountEarly && mountEarly->bound) {
        // The host, its buttons and its focus trap keep the dialog's own id.
        // The slot in the stack moves when a dialog under this one closes,
        // and that slot is only the paint order and the stacked offset.
        layerIx = (int)mountEarly->id;
        stackDepth = mountEarly->stackDepth;
    }
    Edges windowPadding = WindowPaddings(cx->win);
    float viewW = size.dipW - windowPadding.left - windowPadding.right;
    float viewH = size.dipH - windowPadding.top - windowPadding.bottom;
    // The dialog keeps this much of the viewport clear around its edges, so a
    // small window shrinks the surface instead of letting it run off. A
    // dialog that fits keeps its tenth-of-the-viewport top offset; one that
    // does not is moved up to this margin by the positioner, so the offset
    // does not waste height its content could use.
    const float viewportMargin = 16.f;
    float layerOffset = (float)stackDepth * 16.f;
    // centered() anchors the left-center of the surface at the vertical
    // middle. Otherwise the top-left sits at margin_top, or a tenth of
    // the viewport.
    Anchor anchor = Anchor::TopLeft;
    float y = hasMarginTop ? marginTop : viewH * 0.1f;
    if (centered) {
        anchor = Anchor::LeftCenter;
        y = viewH * 0.5f;
    }
    y += layerOffset;
    // max_w caps the surface below the requested width, so center the width
    // that actually paints instead of the one that was asked for.
    float capped = hasMaxWidth ? std::min(width, maxWidth) : width;
    float panelW = std::min(capped, std::max(0.f, viewW - viewportMargin * 2));
    float panelX = (viewW - panelW) * 0.5f;
    float panelMaxH = std::max(0.f, viewH - viewportMargin * 2 - layerOffset);
    // The parts carry the padding, so a footer that tints or rules itself
    // reaches the panel's edges (AlertDialog::p_0 in the Rust story).
    El* panel = Div(a)
                    ->W(panelW)
                    ->MaxH(panelMaxH)
                    ->FlexCol()
                    ->MinH(Rems(cx, 6))
                    ->Bg(hasBackground ? background : th.background)
                    ->Border(1, th.border)
                    ->Radius(radius > 0 ? radius : th.radiusLg)
                    ->ClipY();
    if (hasMaxWidth) {
        panel->MaxW(maxWidth);
    }
    if (height > 0) {
        panel->H(height);
    }
    if (hasForeground) {
        panel->Fg(foreground);
    }
    if (surface) {
        // A DialogFooter in the content follows the same default-action
        // rule as one passed to footer().
        if (gDialogMount && gDialogMount->bound) {
            if (IsOutermostRecordedFooter(surface)) {
                surface = DialogFooterScope(cx, surface);
            } else {
                ScopeContentFooters(cx, surface);
            }
        }
        panel->Child(surface);
    } else {
        panel->Child(Header());
        panel->Child(Actions());
    }
    // Enter belongs to a control inside the content. The host still confirms
    // when it holds focus itself, and a focused input that propagates Enter
    // is turned back into Confirm on the host.
    panel->Id(StrL("surface"))->KeyContext(StrL("DialogContent"));
    if (closeButton) {
        // `DialogClose::new().absolute().top(top).right(right).trigger(..)`:
        // a small ghost icon button with the accessible name "Close" and
        // cancel activation, which is what gives it a title and an AXPress.
        El* x = DialogClose::New(cx)
                    ->Trigger(Button::New(cx, LayerId(StrL("dialog-close-x")))
                                  ->WithSize(UiSize::Small)
                                  ->Ghost()
                                  ->Icon(IconName::Close))
                    ->IntoEl();
        x->Absolute()->Top(8)->InsetE(8, cx->app)->W(kAuto)->H(kAuto);
        panel->Child(x);
    }
    // Fixed, not absolute: Rust hangs the dialog off the window Root, so it
    // covers and centers on the window rather than on whatever page element
    // happens to contain it.
    //
    // The window layer samples one presence clock for the entrance and the
    // exit, keyed by the dialog's stable id, and keeps the dialog mounted
    // until that clock finishes. A dialog built on its own still eases in
    // with the entrance clock and closes by unmounting.
    // None, reduced motion, and a zero theme duration (for every entrance
    // except SlideDown) show the resting surface on the first frame and
    // close in that same frame.
    DialogMount* mount = gDialogMount;
    bool mounted = mount && mount->bound;
    bool closing = mounted && mount->closing;
    bool reduce = MotionReduced(cx->app);
    float exitMs = 0;
    if (!reduce) {
        if (entrance == DialogEntrance::SlideDown) {
            exitMs = ANIMATION_DURATION;
        } else if (entrance != DialogEntrance::None) {
            exitMs = th.motion.durationNormalMs;
        }
    }
    if (mounted) {
        mount->exitEnabled = exitMs > 0;
        mount->sampled = true;
    }
    bool animated = !mounted && entrance != DialogEntrance::None && !reduce &&
                    (entrance == DialogEntrance::SlideDown ||
                     th.motion.durationNormalMs != 0);
    float delta = 1.f;
    if (mounted) {
        motion::Transition transition = motion::Transition::New(exitMs);
        if (entrance == DialogEntrance::SlideDown) {
            transition = transition.Ease(DialogEase);
        } else {
            gDialogEnterEase = th.motion.easingEnter;
            transition = transition.Ease(DialogEnterEase);
        }
        uint32_t key =
            MotionId(StrL("dialog-presence"), fmt("%u", (unsigned)mount->id));
        PresenceSample sample =
            Presence::New(key, !closing).Transition(transition).Sample(cx);
        if (closing && !sample.ShouldRender()) {
            mount->unmount = true;
        }
        delta = sample.progress;
        if (delta < 0) {
            delta = 0;
        }
        if (delta > 1) {
            delta = 1;
        }
        mount->visibility = delta;
    } else if (animated) {
        uint32_t key = MotionId(StrL("dialog"), StrDup(a, fmt("%d", layerIx)));
        if (entrance == DialogEntrance::SlideDown) {
            delta = MotionAppear(cx, key, ANIMATION_DURATION, DialogEase);
        } else {
            gDialogEnterEase = th.motion.easingEnter;
            delta = MotionAppear(cx, key, th.motion.durationNormalMs,
                                 DialogEnterEase);
        }
    }
    float shade = mounted || animated ? delta : 1.f;
    if (hasShadows) {
        panel->Shadows(shadows, shadowCount);
    } else {
        DialogShadow(panel, shade);
    }
    if (mounted) {
        // The popup paints in a deferred pass, where an ancestor's opacity
        // no longer reaches it. The surface carries the fade itself.
        panel->Opacity(delta);
    }
    bool paintOverlay = overlay;
    bool closable = overlayClosable;
    if (mounted) {
        paintOverlay = overlay && mount->showOverlay;
        closable = overlayClosable && !closing && mount->topmost;
    }
    El* backdrop = DialogBackdrop::New(cx)
                       ->Fixed()
                       ->Top(windowPadding.top)
                       ->Left(windowPadding.left)
                       ->W(viewW)
                       ->H(viewH);
    if (paintOverlay) {
        backdrop->Bg(th.tokens.overlay)->Opacity(mounted ? delta : 1.f);
    }
    if (closable) {
        backdrop->PathClick(LayerId(StrL("dialog-backdrop")))
            ->OnClickAction(action::Cancel());
    }
    if (closing) {
        // Painted after the content, so a press on the leaving surface hits
        // the shield rather than a button or a field under it.
        panel->Child(Div(a)->Absolute()->Inset0()->StopMouseDown());
    }
    // The corner positioner keeps an oversized panel inside the window.
    // SlideDown is the only entrance that moves the requested point.
    // FadeSlide travels after the clamp, from the resolved top.
    Point resting = {windowPadding.left + panelX, windowPadding.top + y};
    float drawnY = resting.y;
    if ((mounted || animated) && entrance == DialogEntrance::SlideDown) {
        drawnY = windowPadding.top + y * delta;
    }
    if (mounted) {
        mount->surfaceY = drawnY;
    }
    Positioner* positioner = Positioner::Corner(cx, anchor, resting)
                                 ->Margin(viewportMargin);
    if ((mounted || animated) && entrance == DialogEntrance::SlideDown) {
        positioner->Position({resting.x, drawnY});
    }
    El* placed = positioner->Child(panel)->IntoEl();
    if ((mounted || animated) && entrance == DialogEntrance::FadeSlide) {
        DialogFadeSlideHook* hook = ArenaNew<DialogFadeSlideHook>(a);
        float rem = WindowRemSize(cx->win);
        hook->travel = th.motion.distanceShort * (rem > 0 ? rem / 16.f : 1.f);
        hook->topLimit = windowPadding.top + viewportMargin;
        hook->progress = delta;
        hook->surface = placed;
        hook->placed.fn = &DialogFadeSlidePlaced;
        hook->placed.user = hook;
        placed->onPlaced = &hook->placed;
    }
    El* popup = DialogPopup::New(cx)
                    ->Fixed()
                    ->Top(windowPadding.top)
                    ->Left(windowPadding.left)
                    ->W(viewW)
                    ->H(viewH)
                    ->Child(placed);
    // A closing dialog must not swallow a press aimed at the page. The
    // shield on the surface still covers the popup's own box.
    if (closing) {
        popup->stopMouseDown = false;
    }
    Str trap = StrDup(a, fmt("dialog-%d", layerIx));
    if (mounted) {
        mount->trapFocus = FocusTrapId(trap);
        if (!closing) popup->FocusId(mount->trapFocus)->TabStop(false);
    }
    // The escape and enter bindings, on the popup that traps the focus. They
    // run the same two handlers the Cancel and OK buttons carry, which is
    // what Rust's on_action pair does with a ClickEvent::default(). A dialog
    // that is already leaving ignores both.
    if (keyboard && !closing) {
        Listener onOk = buttonProps.onOk;
        if (mounted && onOk.IsValid()) {
            auto confirm = ElementStateEntity<MountedDialogConfirm>(
                cx, trap, StrL("gpui::component::MountedDialogConfirm"));
            if (MountedDialogConfirm* state = confirm.Get(cx)) {
                state->onOk = onOk;
                state->layerId = mount->id;
                onOk = ListenTo(confirm, &MountedDialogConfirm::Run);
            }
        }
        DialogBindKeys(cx, popup, trap, buttonProps.onCancel, onOk,
                       buttonProps.onClose);
    }
    El* host = nullptr;
    bool topmost = !mounted || mount->topmost;
    if (alertHost) {
        host = gpui::AlertDialog::New(cx)
                   ->Trap(trap)
                   ->AccessibilityLabel(title)
                   ->AccessibilityDescription(description)
                   ->Topmost(topmost)
                   ->Backdrop(backdrop)
                   ->Popup(popup)
                   ->IntoEl();
    } else {
        host = gpui::Dialog::New(cx)
                   ->Trap(trap)
                   ->AccessibilityLabel(title)
                   ->AccessibilityDescription(description)
                   ->Topmost(topmost)
                   ->Backdrop(backdrop)
                   ->Popup(popup)
                   ->IntoEl();
    }
    if (mounted && !closing)
        FocusTrapArm(cx->win, mount->trapFocus, mount->trapFocus);
    // The host shares the visible frame with its fixed backdrop and popup.
    // The area reserved for shadows stays outside the dialog layer.
    host->Top(windowPadding.top)->Left(windowPadding.left)->W(viewW)->H(viewH);
    if (mounted) {
        // Above window popups, below notifications. A popup built while
        // this mount is bound joins the same layer at kPopupPriority, so
        // it paints above this dialog and below one opened later.
        host->DeferredLayer(DialogHostLayer(stackDepth))->ZIndex(10);
    }
    // The mounted surface and its backdrop already carry the fade. Applying
    // it at the host too would multiply their opacity during deferred paint.
    return animated && !mounted ? host->Opacity(delta) : host;
}

AlertDialog* AlertDialog::New(Ctx* cx) {
    AlertDialog* alert = ArenaNew<AlertDialog>(cx->a);
    // alert_dialog.rs: alerts never close from the backdrop and do not show
    // the corner close button unless explicitly requested.
    alert->base = Dialog::New(cx)->OverlayClosable(false)->CloseButton(false);
    alert->base->alertHost = true;
    return alert;
}
AlertDialog* AlertDialog::Title(Str value) {
    base->Title(value);
    return this;
}
AlertDialog* AlertDialog::Description(Str value) {
    base->Description(value);
    return this;
}
AlertDialog* AlertDialog::Open(bool value) {
    base->Open(value);
    return this;
}
AlertDialog* AlertDialog::Body(El* value) {
    base->Body(value);
    return this;
}
AlertDialog* AlertDialog::Surface(El* value) {
    base->Surface(value);
    return this;
}
AlertDialog* AlertDialog::W(float value) {
    base->W(value);
    return this;
}
AlertDialog* AlertDialog::MarginTop(float value) {
    base->MarginTop(value);
    return this;
}
AlertDialog* AlertDialog::Centered() {
    base->Centered();
    return this;
}
AlertDialog* AlertDialog::Entrance(DialogEntrance value) {
    base->Entrance(value);
    return this;
}
AlertDialog* AlertDialog::H(float value) {
    base->H(value);
    return this;
}
AlertDialog* AlertDialog::Overlay(bool value) {
    base->Overlay(value);
    return this;
}
AlertDialog* AlertDialog::Keyboard(bool value) {
    base->Keyboard(value);
    return this;
}
AlertDialog* AlertDialog::Layer(int value) {
    base->Layer(value);
    return this;
}
AlertDialog* AlertDialog::Radius(float value) {
    base->Radius(value);
    return this;
}
AlertDialog* AlertDialog::Bg(Background value) {
    base->Bg(value);
    return this;
}
AlertDialog* AlertDialog::Fg(Rgba value) {
    base->Fg(value);
    return this;
}
AlertDialog* AlertDialog::Icon(IconName value, Rgba color, float size) {
    base->Icon(value, color, size);
    return this;
}
AlertDialog* AlertDialog::HeaderCentered(bool value) {
    base->HeaderCentered(value);
    return this;
}
AlertDialog* AlertDialog::ButtonProps(const DialogButtonProps& value) {
    base->ButtonProps(value);
    return this;
}
AlertDialog* AlertDialog::OkText(Str value) {
    base->OkText(value);
    return this;
}
AlertDialog* AlertDialog::CancelText(Str value) {
    base->CancelText(value);
    return this;
}
AlertDialog* AlertDialog::CancelVariant(ButtonVariant value) {
    base->CancelVariant(value);
    return this;
}
AlertDialog* AlertDialog::OkVariant(ButtonVariant value, bool outline) {
    base->OkVariant(value, outline);
    return this;
}
AlertDialog* AlertDialog::ShowCancel(bool value) {
    base->ShowCancel(value);
    return this;
}
AlertDialog* AlertDialog::Confirm() {
    base->Confirm();
    return this;
}
AlertDialog* AlertDialog::CloseButton(bool value) {
    base->CloseButton(value);
    return this;
}
AlertDialog* AlertDialog::Footer(El* value) {
    base->Footer(value);
    return this;
}
AlertDialog* AlertDialog::FooterVertical(bool value) {
    base->FooterVertical(value);
    return this;
}
AlertDialog* AlertDialog::FooterStretch(bool value) {
    base->FooterStretch(value);
    return this;
}
AlertDialog* AlertDialog::FooterMuted(bool value) {
    base->FooterMuted(value);
    return this;
}
AlertDialog* AlertDialog::FooterDivider(bool value) {
    base->FooterDivider(value);
    return this;
}
AlertDialog* AlertDialog::OnClose(Listener value) {
    base->OnClose(value);
    return this;
}
AlertDialog* AlertDialog::OnCancel(Listener value) {
    base->OnCancel(value);
    return this;
}
AlertDialog* AlertDialog::OnOk(Listener value) {
    base->OnOk(value);
    return this;
}
El* AlertDialog::IntoEl(WinSize size) {
    return base->IntoEl(size);
}

} // namespace component
} // namespace gpui
