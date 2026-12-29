/* Ported from crates/base/src/dialog.rs.
 *
 * Rust's own cases there build a window; the two rules worth pinning are the
 * key bindings — which live in the "Dialog" key context, so they exist only
 * while `keyboard` is on and the dialog declares it — and the four conditions
 * a backdrop press has to satisfy before it dismisses. */

#include "Test.h"

#if GPUI_OS_WINDOWS
namespace gpui {
bool AccessibilityWinSmokeTest(Window* win, uint32_t nodeId);
} // namespace gpui
#endif

static DialogAction ForChord(const char* spec) {
    KeyChord c = {};
    utassert(KeyChordParse(Str(spec), &c));
    uint32_t ctx = KeyContextOf(DialogContext());
    return DialogActionOf(KeymapMatch(c, &ctx, 1).action);
}

static void EscapeCancelsAndEnterConfirms() {
    DialogInitKeys();
    utassert(ForChord("escape") == DialogAction::Cancel);
    utassert(ForChord("enter") == DialogAction::Confirm);
    utassert(ForChord("tab") == DialogAction::None);
    utassert(ForChord("space") == DialogAction::None);

    // The content context is inside the host. Its Enter is NoAction, so the
    // host's Confirm does not run while a control in the surface is focused.
    KeyChord enter = {};
    utassert(KeyChordParse(StrL("enter"), &enter));
    uint32_t content = KeyContextOf(StrL("DialogContent"));
    uint32_t host = KeyContextOf(DialogContext());
    uint32_t stack[2] = {content, host};
    KeyMatchList matched = KeymapMatchAll(enter, stack, 2);
    utassert(matched.n >= 2);
    utassert(matched.action[0] == action::NoAction());
    utassert(matched.action[1] == action::Confirm());
}

static void KeyboardOffRemovesTheBindings() {
    // Rust hangs the whole key context off `keyboard`, and so does this: a
    // dialog with it off never declares the context, so the chords resolve
    // against whatever is outside the dialog instead — which, with nothing
    // bound out there, is nothing at all.
    DialogInitKeys();
    KeyChord escape = {};
    utassert(KeyChordParse(StrL("escape"), &escape));
    utassert(KeymapMatch(escape, nullptr, 0).action == 0);
    uint32_t other = KeyContextOf(StrL("SomethingElse"));
    utassert(KeymapMatch(escape, &other, 1).action == 0);
}

// The two handlers a dialog keeps for its actions: on_cancel falls back to
// what the x and the backdrop do, since Rust's default on_cancel closes.
static int gRan = 0;
struct DialogRecorder {
    static El* Render(DialogRecorder*, Ctx* cx) { return Div(cx->a); }
    static void Cancel(DialogRecorder*, Ctx*, const ClickEvent*) { gRan = 1; }
    static void Ok(DialogRecorder*, Ctx*, const ClickEvent*) { gRan = 2; }
    static void Close(DialogRecorder*, Ctx*, const ClickEvent*) { gRan = 3; }
};

static void TheActionsRunTheSameHandlersTheButtonsDo() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Entity<DialogRecorder> rec = EntityNew<DialogRecorder>(&app);
    Entity<DialogKeys> keys = EntityNewState<DialogKeys>(&app);
    DialogKeys* k = keys.Get(&app);
    k->onCancel = ListenTo(rec, &DialogRecorder::Cancel);
    k->onOk = ListenTo(rec, &DialogRecorder::Ok);
    k->onClose = ListenTo(rec, &DialogRecorder::Close);

    ActionEvent ev;
    ev.action = ActionOf(StrL("ui::Cancel"));
    gRan = 0;
    ListenerCall(&app, win, ListenTo(keys, &DialogKeys::OnAction), &ev);
    utassert(gRan == 1);

    ev.action = ActionOf(StrL("ui::Confirm"));
    gRan = 0;
    ListenerCall(&app, win, ListenTo(keys, &DialogKeys::OnAction), &ev);
    utassert(gRan == 2);

    // With no cancel of its own, escape closes.
    k->onCancel = {};
    ev.action = ActionOf(StrL("ui::Cancel"));
    gRan = 0;
    ListenerCall(&app, win, ListenTo(keys, &DialogKeys::OnAction), &ev);
    utassert(gRan == 3);

    delete win;
}

static void DialogControlsRouteFromTheirOwnDialogWhenFocusWasStolen() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Entity<DialogRecorder> rec = EntityNew<DialogRecorder>(&app);
    Ctx cx = {&app, win, arena, rec.id};

    Str trap = StrL("stolen-focus-dialog");
    El* cancel = Div(arena)->OnClickAction(action::Cancel());
    El* popup = Div(arena)->Child(cancel);
    DialogBindKeys(&cx, popup, trap, ListenTo(rec, &DialogRecorder::Cancel), {},
                   {});
    El* host = Dialog::New(&cx)->Trap(trap)->Popup(popup)->IntoEl();
    El* outside = Div(arena)->FocusId(77);
    El* root = Div(arena)->Child(outside)->Child(host);
    FocusCollect(win, root);
    WindowSetFocusId(win, 77);

    int dialogFocus = FocusTrapId(trap);
    utassert(WindowFocusedId(win) == 77);
    utassert(cancel->clickActionFocusId == dialogFocus);
    gRan = 0;
    utassert(WindowDispatchActionAtFocus(
        win, FocusHandle{cancel->clickActionFocusId}, action::Cancel()));
    utassert(gRan == 1 && WindowFocusedId(win) == 77);

    WindowKeyedFree(win);
    EntityDropAll(&app);
    ArenaDelete(arena);
    delete win;
}

static void ABackdropPressDismissesOnlyWhenAllFourHold() {
    // The ordinary case: left button, closable, topmost, below the band.
    utassert(DialogBackdropCloses(true, true, MouseButton::Left, 100, 34));
    // Above the reserved band, where a title bar still is.
    utassert(!DialogBackdropCloses(true, true, MouseButton::Left, 10, 34));
    // A secondary press is not a dismissal.
    utassert(!DialogBackdropCloses(true, true, MouseButton::Right, 100, 34));
    // overlay_closable off.
    utassert(!DialogBackdropCloses(false, true, MouseButton::Left, 100, 34));
    // Under another dialog, so the press belongs to the one on top.
    utassert(!DialogBackdropCloses(true, false, MouseButton::Left, 100, 34));
    // Exactly on the boundary counts as below it, as Rust's `<` says.
    utassert(DialogBackdropCloses(true, true, MouseButton::Left, 34, 34));
}

namespace {
struct DialogHandleRecorder {
    int changes = 0;
    int triggerCalls = 0;
    DialogOpenChangeEvent last = {};

    static void OnChange(DialogHandleRecorder* self, Ctx*,
                         const DialogOpenChangeEvent* ev) {
        self->changes++;
        self->last = *ev;
    }
    static void OnTrigger(DialogHandleRecorder* self, Ctx*,
                          const MouseDownEvent*) {
        self->triggerCalls++;
    }
};
} // namespace

// DialogHandle's Entity projection preserves Rust's shared-clone behavior:
// imperative and trigger changes reach every copy and carry their reason.
static void ASharedHandleControlsTriggersAndHosts() {
    App app = {};
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    Entity<DialogHandleRecorder> recorder =
        EntityNewState<DialogHandleRecorder>(&app);
    DialogHandle handle = DialogHandle::New(&cx, false);
    DialogHandle copy = handle;
    handle.OnOpenChange(&app,
                        ListenTo(recorder, &DialogHandleRecorder::OnChange));

    utassert(!handle.IsOpen(&app) && !copy.IsOpen(&app));
    utassert(copy.Open(&cx));
    DialogHandleRecorder* seen = recorder.Get(&app);
    utassert(seen && seen->changes == 1 && seen->last.open);
    utassert(seen->last.reason == DialogChangeReason::Imperative);
    utassert(handle.IsOpen(&app));
    // Replacing true with true is the source's no-op.
    utassert(!handle.Open(&cx) && seen->changes == 1);

    utassert(handle.Close(&cx));
    El* closed = Dialog::New(&cx)->Handle(copy)->IntoEl();
    utassert(closed->accessibility.role == AccessibilityRole::None);
    El* closedAlert = AlertDialog::New(&cx)->Handle(copy)->IntoEl();
    utassert(closedAlert->accessibility.role == AccessibilityRole::None);

    El* trigger = DialogTrigger::New(
        &cx, ListenTo(recorder, &DialogHandleRecorder::OnTrigger), copy);
    utassert(trigger->onMouseDown.IsValid());
    MouseDownEvent right = {};
    right.button = MouseButton::Right;
    ListenerCall(&app, win, trigger->onMouseDown, &right);
    utassert(!handle.IsOpen(&app) && seen->triggerCalls == 0);
    MouseDownEvent down = {};
    ListenerCall(&app, win, trigger->onMouseDown, &down);
    utassert(handle.IsOpen(&app));
    utassert(seen->changes == 3 && seen->last.open);
    utassert(seen->last.reason == DialogChangeReason::TriggerPress);
    utassert(seen->triggerCalls == 1);

    El* open = Dialog::New(&cx)->Handle(handle)->IntoEl();
    utassert(open->accessibility.role == AccessibilityRole::Dialog);
    El* openAlert = AlertDialog::New(&cx)->Handle(handle)->IntoEl();
    utassert(openAlert->accessibility.role == AccessibilityRole::AlertDialog);

    EntityDropAll(&app);
    ArenaDelete(arena);
    delete win;
}

// crates/ui/src/dialog is seven public parts plus an AlertDialog façade. Keep
// those contracts visible even though all parts ultimately build the same POD
// element tree in C++.
static void ThemedPartsAndAlertDefaultsMatchTheSource() {
    App app = {};
    ThemeSet(&app, ThemeMode::Light);
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};

    float animationDuration = component::ANIMATION_DURATION;
    utassert(animationDuration == 250.f);
    component::DialogButtonProps props;
    utassert(props.okVariant == component::ButtonVariant::Primary);
    utassert(props.cancelVariant == component::ButtonVariant::Default);
    utassert(!props.showCancel);
    props.OkText(StrL("Proceed"))
        ->CancelText(StrL("Wait"))
        ->OkVariant(component::ButtonVariant::Danger)
        ->CancelVariant(component::ButtonVariant::Ghost)
        ->ShowCancel();
    utassert(StrEq(props.okText, StrL("Proceed")));
    utassert(StrEq(props.cancelText, StrL("Wait")));
    utassert(props.okVariant == component::ButtonVariant::Danger);
    utassert(props.cancelVariant == component::ButtonVariant::Ghost);
    utassert(props.showCancel);
    utassert(props.RenderOk(&cx, StrL("ok"))->clickAction == action::Confirm());
    utassert(props.RenderCancel(&cx, StrL("cancel"))
                 ->clickAction == action::Cancel());

    El* content = component::DialogContent::New(&cx)
                      ->Child(TextEl(arena, StrL("body")))
                      ->IntoEl();
    utassert(content->style.dir == FlexDir::Col && content->style
                                                           .flexGrow == 1);
    El* header = component::DialogHeader::New(&cx)->IntoEl();
    utassert(header->style.dir == FlexDir::Col && header->style.gapY == 8);
    El* title = component::DialogTitle::New(&cx)->IntoEl();
    utassert(title->style.fontSize == 16 && title->style.fontSemibold);
    El* description = component::DialogDescription::New(&cx)->IntoEl();
    utassert(description->style.fontSize == 14 && description->style.hasColor);
    El* footer = component::DialogFooter::New(&cx)->IntoEl();
    utassert(footer->style.dir == FlexDir::Row &&
             footer->style.justify == Justify::FlexEnd);
    component::DialogClose* close = component::DialogClose::New(&cx);
    utassert(close->semantic.IsCancel() && !close->semantic.IsAction());
    utassert(close->slot->clickAction == action::Cancel());
    component::DialogAction* actionPart = component::DialogAction::New(&cx);
    utassert(!actionPart->semantic.IsCancel() && actionPart->semantic
                                                     .IsAction());
    utassert(actionPart->root->clickAction == action::Confirm());

    component::AlertDialog* alert = component::AlertDialog::New(&cx);
    utassert(alert->base && !alert->base->overlayClosable);
    utassert(!alert->base->closeButton);
    utassert(alert->base->alertHost);
    alert->Confirm()->ButtonProps(props)->CloseButton();
    utassert(alert->base->buttonProps.showCancel);
    utassert(alert->base->buttonProps
                 .cancelVariant == component::ButtonVariant::Ghost);
    utassert(alert->base->closeButton);

    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(arena);
    delete win;
}

// the_backdrop_fills_the_host.
//
// The backdrop is the dimming surface every caller hands over as an
// absolutely placed element, so it has to have the host's box to resolve
// against — a collapsed wrapper leaves it zero-sized and invisible, which is
// what took the overlay away and the click-outside dismissal with it. Rust
// grew a wrapper for `on_any_mouse_down` and had to give it `absolute()
// .inset_0()`; the port hangs the backdrop straight off the full-window host,
// so there is no wrapper to collapse. This pins that.
static void TheBackdropFillsTheHost() {
    App app = {};
    ThemeSet(&app, ThemeMode::Light);
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};

    const float viewW = 1920;
    const float viewH = 1080;
    // `div().absolute().size_full()`, as the Rust test hands it over: the
    // host now lays its flow children out centered, and a backdrop is not one.
    El* backdrop = Div(arena)->Absolute()->W(kFill)->H(kFill);
    El* host = gpui::Dialog::New(&cx)
                   ->Open(true)
                   ->Backdrop(backdrop)
                   ->Popup(Div(arena)->W(100)->H(100))
                   ->IntoEl();
    // The host is `fixed`, the way Rust hangs the dialog off the window Root
    // rather than off whatever page element contains it, so it is laid out
    // inside a page of the viewport's size exactly as Root does it.
    El* page = Div(arena)->FlexCol()->W(viewW)->H(viewH)->Child(host);
    const RuntimeStyle& th = RuntimeStyleNow(&app);
    LayoutEl(&win->paint, page, 0, 0, viewW, viewH, th.fontSize, th.foreground);

    // The host covers the window, so a caller's backdrop has a box to fill:
    // a zero-sized one paints no overlay behind the dialog.
    utassertnear(host->w, viewW);
    utassertnear(host->h, viewH);
    utassertnear(backdrop->w, viewW);
    utassertnear(backdrop->h, viewH);

    WindowKeyedFree(win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(arena);
    delete win;
}

// Lays `host` out the way Root does, inside a page of the viewport's size.
static void LayoutDialogHost(App* app, Window* win, Arena* arena, El* host,
                             float viewW, float viewH) {
    El* page = Div(arena)->FlexCol()->W(viewW)->H(viewH)->Child(host);
    const RuntimeStyle& th = RuntimeStyleNow(app);
    LayoutEl(&win->paint, page, 0, 0, viewW, viewH, th.fontSize, th.foreground);
}

// dialog.rs the_popup_is_centered_by_default, and alert_dialog.rs
// host_style_positions_the_popup: the host centers a popup in normal flow,
// and styling the host (Rust's refine_style, `root` here) replaces that.
// pressing_the_popup_does_not_dismiss: the popup occludes, so a press on it
// never reaches the backdrop under it — StopMouseDown is gpui's occlude().
static void ThePopupIsCenteredAndKeepsPressesOffTheBackdrop() {
    App app = {};
    ThemeSet(&app, ThemeMode::Light);
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    const float viewW = 1920;
    const float viewH = 1080;

    El* popup = Div(arena)->W(100)->H(100);
    El* host = gpui::Dialog::New(&cx)->Open(true)->Popup(popup)->IntoEl();
    LayoutDialogHost(&app, win, arena, host, viewW, viewH);
    utassertnear(popup->x + popup->w / 2, viewW / 2);
    utassertnear(popup->y + popup->h / 2, viewH / 2);

    El* topLeft = Div(arena)->W(100)->H(100);
    AlertDialog* alert = AlertDialog::New(&cx)->Open(true);
    alert->root->ItemsStart()->JustifyStart();
    El* alertHost = alert->Popup(topLeft)->IntoEl();
    LayoutDialogHost(&app, win, arena, alertHost, viewW, viewH);
    utassertnear(topLeft->x, 0.f);
    utassertnear(topLeft->y, 0.f);

    utassert(DialogPopup::New(&cx)->stopMouseDown);
    utassert(AlertDialogPopup::New(&cx)->stopMouseDown);
    // The backdrop itself does not occlude: its press is the dismissal.
    utassert(!DialogBackdrop::New(&cx)->stopMouseDown);

    WindowKeyedFree(win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(arena);
    delete win;
}

static void OversizedDialogsAreClampedToTheViewport() {
    App app;
    component::Init(&app);
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};

    El* host = component::Dialog::New(&cx)
                   ->Open(true)
                   ->W(800)
                   ->H(1000)
                   ->Layer(1)
                   ->IntoEl(WinSize{400, 300});
    El* popup = host ? host->last : nullptr;
    // The panel sits in the viewport-aware corner positioner.
    El* placed = popup ? popup->first : nullptr;
    El* panel = placed ? placed->first : nullptr;
    utassert(panel);
    // 16 DIP on both sides; the height keeps the 16 DIP margin top and
    // bottom plus layer one's 16 DIP step, not the tenth-of-the-viewport
    // offset, which an oversized dialog gives up.
    utassertnear(panel->style.width, 368.f);
    utassertnear(panel->style.maxH, 252.f);
    utassert(placed->style.positionerCorner);
    utassertnear(placed->style.anchorMargin, 16.f);

    // a_dialog_larger_than_the_window_stays_inside_it: laid out, the
    // oversized surface is moved up to the edge margin.
    win->paint.app = &app;
    win->paint.window = win;
    arena->Reset();
    El* top = component::Dialog::New(&cx)->Open(true)->W(800)->H(1000)->IntoEl(
        WinSize{400, 300});
    const RuntimeStyle& th = RuntimeStyleNow(&app);
    LayoutEl(&win->paint, top, 0, 0, 400, 300, th.fontSize, th.foreground);
    El* topPanel = top && top->last && top->last->first
                       ? top->last->first->first
                       : nullptr;
    utassert(topPanel);
    if (topPanel) {
        utassertnear(topPanel->y, 16.f);
        utassert(topPanel->y + topPanel->h <= 300.f - 16.f + 0.5f);
    }
    WindowKeyedFree(win);

    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(arena);
    delete win;
}

// dialog.rs a_dialog_capped_by_max_width_stays_centered. A 600px request
// with a 300px cap in a 1000px window paints 300px wide and stays centered.
static void ADialogCappedByMaxWidthStaysCentered() {
    App app;
    component::Init(&app);
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};

    El* host = component::Dialog::New(&cx)
                   ->Open(true)
                   ->W(600)
                   ->MaxW(300)
                   ->Title(StrL("Capped"))
                   ->Body(TextEl(arena, StrL("body")))
                   ->IntoEl(WinSize{1000, 800});
    const RuntimeStyle& th = RuntimeStyleNow(&app);
    // The corner positioner clamps against the window, not the layout box.
    win->paint.viewW = 1000;
    win->paint.viewH = 800;
    LayoutEl(&win->paint, host, 0, 0, 1000, 800, th.fontSize, th.foreground);
    El* panel = host && host->last && host->last->first
                    ? host->last->first->first
                    : nullptr;
    utassert(panel);
    if (panel) {
        utassertnear(panel->w, 300.f);
        utassertnear(panel->x + panel->w * 0.5f, 500.f);
    }
    WindowKeyedFree(win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(arena);
    delete win;
}

// close_trigger_supplies_accessible_button and
// close_trigger_activates_once_and_respects_cancel_veto. The trigger is a
// button with the accessible name "Close" and cancel activation; the wrapper
// around it no longer handles the click itself, so a press closes once and
// goes through Cancel, veto included. A loading button withholds the click
// and stops it reaching the wrapper (button.rs:
// base_activation_is_preserved_and_blocked_while_loading).
static void CloseTriggerSuppliesAnAccessibleButtonThatActivatesOnce() {
    App app;
    component::Init(&app);
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};

    component::DialogClose* close =
        component::DialogClose::New(&cx)
            ->Trigger(component::Button::New(&cx, StrL("close"))
                          ->WithSize(UiSize::Small)
                          ->Ghost()
                          ->Icon(IconName::Close));
    El* wrapper = close->slot;
    El* button = wrapper ? wrapper->first : nullptr;
    utassert(wrapper && wrapper->clickAction == 0);
    utassert(button && button->accessibility.role == AccessibilityRole::Button);
    utassert(button && StrEq(button->accessibility.label, StrL("Close")));
    utassert(button && button->clickAction == action::Cancel());
    utassert(close->IntoEl() && close->IntoEl()->first == wrapper);

    // Without a trigger the wrapper keeps the click, as before.
    component::DialogClose* plain = component::DialogClose::New(&cx);
    utassert(plain->slot->clickAction == action::Cancel());

    // Loading: no activation, and the click stops at the button.
    El* busy = component::Button::New(&cx, StrL("busy"))
                   ->OnClickAction(action::Cancel())
                   ->Loading(true)
                   ->IntoEl();
    utassert(busy->clickAction == 0 && busy->stopClick);

    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(arena);
    delete win;
}

static void OkListener(void*, Ctx*, const void*) {}

// alert_dialog.rs: button_props_after_confirm_keeps_the_cancel_button,
// confirm_after_button_props_keeps_the_ok_text,
// button_props_after_on_ok_keeps_the_callback,
// the_direct_builders_match_button_props; dialog.rs:
// dialog_button_props_merge_with_what_the_dialog_already_carries.
//
// `button_props` overrides only the fields its value sets, in any call order.
static void ButtonPropsMergeWithWhatTheDialogAlreadyCarries() {
    App app = {};
    ThemeSet(&app, ThemeMode::Light);
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};

    component::DialogButtonProps deleteText;
    deleteText.OkText(StrL("Delete"));

    component::AlertDialog* after =
        component::AlertDialog::New(&cx)->Confirm()->ButtonProps(deleteText);
    utassert(after->base->buttonProps.IsCancelShown());
    utassert(StrEq(after->base->buttonProps.okText, StrL("Delete")));

    component::AlertDialog* before =
        component::AlertDialog::New(&cx)->ButtonProps(deleteText)->Confirm();
    utassert(before->base->buttonProps.IsCancelShown());
    utassert(StrEq(before->base->buttonProps.okText, StrL("Delete")));

    Listener onOk = {};
    onOk.SetFn(&OkListener);
    component::AlertDialog* callback =
        component::AlertDialog::New(&cx)->OnOk(onOk)->ButtonProps(deleteText);
    utassert(callback->base->buttonProps.onOk.Fn() == onOk.Fn());

    component::AlertDialog* direct =
        component::AlertDialog::New(&cx)
            ->Confirm()
            ->OkText(StrL("Delete"))
            ->OkVariant(component::ButtonVariant::Danger)
            ->CancelText(StrL("Keep"))
            ->CancelVariant(component::ButtonVariant::Ghost);
    component::DialogButtonProps bundle;
    bundle.ShowCancel(true)
        ->OkText(StrL("Delete"))
        ->OkVariant(component::ButtonVariant::Danger)
        ->CancelText(StrL("Keep"))
        ->CancelVariant(component::ButtonVariant::Ghost);
    component::AlertDialog* bundled = component::AlertDialog::New(&cx)
                                          ->ButtonProps(bundle);
    const component::DialogButtonProps* both[] = {&direct->base->buttonProps,
                                                  &bundled->base->buttonProps};
    for (const component::DialogButtonProps* props : both) {
        utassert(props->IsCancelShown());
        utassert(StrEq(props->okText, StrL("Delete")));
        utassert(props->hasOkVariant &&
                 props->okVariant == component::ButtonVariant::Danger);
        utassert(StrEq(props->cancelText, StrL("Keep")));
        utassert(props->hasCancelVariant &&
                 props->cancelVariant == component::ButtonVariant::Ghost);
    }

    component::DialogButtonProps keep, ok, danger;
    keep.CancelText(StrL("Keep"));
    ok.OkText(StrL("Delete"));
    danger.OkVariant(component::ButtonVariant::Danger);
    component::Dialog* dialog = component::Dialog::New(&cx)
                                    ->ButtonProps(keep)
                                    ->ButtonProps(ok)
                                    ->ButtonProps(danger);
    utassert(StrEq(dialog->buttonProps.okText, StrL("Delete")));
    utassert(StrEq(dialog->buttonProps.cancelText, StrL("Keep")));
    utassert(dialog->buttonProps.okVariant == component::ButtonVariant::Danger);

    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(arena);
    delete win;
}

// alert_dialog.rs margin_top_moves_the_alert_surface_off_the_default_offset.
// A 600px window would seat the alert at y=60. margin_top(100) seats it
// at y=100 once the entrance animation is at rest.
static void margin_top_moves_the_alert_surface_off_the_default_offset() {
    App app;
    component::Init(&app);
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    auto build = [&]() {
        return component::AlertDialog::New(&cx)
            ->Title(StrL("Unsaved changes"))
            ->Description(StrL("Discard the draft?"))
            ->Confirm()
            ->MarginTop(100)
            ->Open(true)
            ->IntoEl(WinSize{800, 600});
    };
    // The first build starts the slide. A second later the surface is at rest.
    win->frameNow = 1;
    (void)build();
    win->frameNow = 2;
    arena->Reset();
    El* host = build();
    const RuntimeStyle& th = RuntimeStyleNow(&app);
    // The corner positioner clamps against the paint context's viewport.
    win->paint.viewW = 800;
    win->paint.viewH = 600;
    LayoutEl(&win->paint, host, 0, 0, 800, 600, th.fontSize, th.foreground);
    El* popup = host ? host->last : nullptr;
    El* placed = popup ? popup->first : nullptr;
    El* panel = placed ? placed->first : nullptr;
    utassert(panel);
    if (panel) {
        utassert(fabsf(panel->y - 100.f) <= 0.5f);
    }

    WindowKeyedFree(win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(arena);
    delete win;
}

// alert_dialog.rs centered_seats_the_alert_surface_in_the_middle.
// An 800x600 window seats the surface's center on y=300.
static void centered_seats_the_alert_surface_in_the_middle() {
    App app;
    component::Init(&app);
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    auto build = [&]() {
        return component::AlertDialog::New(&cx)
            ->Title(StrL("Unsaved changes"))
            ->Description(StrL("Discard the draft?"))
            ->Confirm()
            ->Centered()
            ->Open(true)
            ->IntoEl(WinSize{800, 600});
    };
    win->frameNow = 1;
    (void)build();
    win->frameNow = 2;
    arena->Reset();
    El* host = build();
    const RuntimeStyle& th = RuntimeStyleNow(&app);
    win->paint.viewW = 800;
    win->paint.viewH = 600;
    LayoutEl(&win->paint, host, 0, 0, 800, 600, th.fontSize, th.foreground);
    El* popup = host ? host->last : nullptr;
    El* placed = popup ? popup->first : nullptr;
    El* panel = placed ? placed->first : nullptr;
    utassert(panel);
    if (panel) {
        float center = panel->y + panel->h * 0.5f;
        if (fabsf(center - 300.f) > 0.5f) {
            logf("alert center %f (y %f h %f)\n", center, panel->y, panel->h);
        }
        utassert(fabsf(center - 300.f) <= 0.5f);
    }

    WindowKeyedFree(win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(arena);
    delete win;
}

static El* DialogPanel(El* host) {
    El* popup = host ? host->last : nullptr;
    El* placed = popup ? popup->first : nullptr;
    return placed ? placed->first : nullptr;
}

static float LaidOutPanelY(Window* win, El* host, float viewW, float viewH) {
    const RuntimeStyle& th = RuntimeStyleNow(win->app);
    win->paint.viewW = viewW;
    win->paint.viewH = viewH;
    LayoutEl(&win->paint, host, 0, 0, viewW, viewH, th.fontSize, th.foreground);
    El* panel = DialogPanel(host);
    return panel ? panel->y : -1.f;
}

// entrance.rs
// fade_slide_uses_resolved_bounds_and_keeps_the_surface_inside_the_window, plus
// dialog.rs's builder, reduced-motion, immediate, and zero-duration cases.
static void DialogEntrancesFollowTheResolvedSurface() {
    // The offset itself, at the three samples the window test walks.
    // requested 200 resolves to 84; 20 keeps 4px of room; 0 clamps to 16.
    utassert(fabsf(84.f +
                   component::DialogFadeSlideOffset(84.f, 16.f, 8.f, 0.f) -
                   76.f) < 0.01f);
    utassert(fabsf(84.f +
                   component::DialogFadeSlideOffset(84.f, 16.f, 8.f, 0.5f) -
                   80.f) < 0.01f);
    utassert(fabsf(84.f +
                   component::DialogFadeSlideOffset(84.f, 16.f, 8.f, 1.f) -
                   84.f) < 0.01f);
    utassert(fabsf(20.f +
                   component::DialogFadeSlideOffset(20.f, 16.f, 8.f, 0.f) -
                   16.f) < 0.01f);
    utassert(fabsf(20.f +
                   component::DialogFadeSlideOffset(20.f, 16.f, 8.f, 0.5f) -
                   18.f) < 0.01f);
    utassert(fabsf(20.f +
                   component::DialogFadeSlideOffset(20.f, 16.f, 8.f, 1.f) -
                   20.f) < 0.01f);
    utassert(fabsf(16.f +
                   component::DialogFadeSlideOffset(16.f, 16.f, 8.f, 0.f) -
                   16.f) < 0.01f);
    utassert(fabsf(16.f +
                   component::DialogFadeSlideOffset(16.f, 16.f, 8.f, 1.f) -
                   16.f) < 0.01f);

    App app;
    component::Init(&app);
    // Init follows the host's animation setting. These samples are the
    // moving entrance; the reduced-motion case below opts in on its own.
    MotionSetReduced(false);
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};

    component::Dialog* built = component::Dialog::New(&cx);
    utassert(built->entrance == component::DialogEntrance::SlideDown);
    component::DialogEntrance each[] = {
        component::DialogEntrance::SlideDown, component::DialogEntrance::Fade,
        component::DialogEntrance::FadeSlide, component::DialogEntrance::None};
    for (component::DialogEntrance entrance : each) {
        utassert(component::Dialog::New(&cx)->Entrance(entrance)->entrance ==
                 entrance);
        utassert(component::AlertDialog::New(&cx)
                     ->Entrance(entrance)
                     ->base->entrance == entrance);
    }

    // A 200×300 surface in a 400×400 window. The first frame of FadeSlide is
    // progress 0, so the tall panel sits 8px above the clamp at y=84.
    auto place = [&](component::DialogEntrance entrance, float marginTop,
                     double now) {
        arena->Reset();
        win->frameNow = now;
        // Click(), not a path id: this harness paints without IdsCollect,
        // and a path id stays at click id 0 until that pass.
        El* surface = Div(arena)->W(200)->H(300)->Click(7);
        return component::Dialog::New(&cx)
            ->Open(true)
            ->W(200)
            ->H(300)
            ->MarginTop(marginTop)
            ->Entrance(entrance)
            ->Surface(surface)
            ->IntoEl(WinSize{400, 400});
    };
    struct Sample {
        float requested;
        float atStart;
        float atRest;
    };
    // The dialog's travel is the theme's distanceShort, 4px at a 16px root.
    // entrance.rs drives the same clamp with a hardcoded 8px; that case is
    // the DialogFadeSlideOffset checks above.
    Sample samples[] = {{200, 80, 84}, {20, 16, 20}, {0, 16, 16}};
    for (Sample sample : samples) {
        WindowKeyedFree(win);
        win = new Window();
        win->app = &app;
        win->paint.app = &app;
        win->paint.window = win;
        cx.win = win;
        El* start =
            place(component::DialogEntrance::FadeSlide, sample.requested, 1);
        float y0 = LaidOutPanelY(win, start, 400, 400);
        utassert(fabsf(y0 - sample.atStart) <= 0.5f);
        El* panel = DialogPanel(start);
        utassert(panel && panel->y + panel->h <= 384.5f && panel->y >= 15.5f);
        win->paint.headless = true;
        VecClear(win->paint.hits);
        PaintEl(&win->paint, start);
        // Two pixels inside the travelling surface, which is above the
        // resting top when the entrance has just started.
        utassert(HitTest(&win->paint, panel->x + 10.f, panel->y + 2.f) != 0);
        utassert(HitTest(&win->paint, panel->x + 10.f, panel->y - 2.f) == 0);

        El* rest =
            place(component::DialogEntrance::FadeSlide, sample.requested, 2);
        float y1 = LaidOutPanelY(win, rest, 400, 400);
        utassert(fabsf(y1 - sample.atRest) <= 0.5f);
    }

    // Reduced motion shows every entrance at rest on the first frame.
    MotionSetReduced(true);
    for (component::DialogEntrance entrance : each) {
        WindowKeyedFree(win);
        win = new Window();
        win->app = &app;
        win->paint.app = &app;
        win->paint.window = win;
        cx.win = win;
        arena->Reset();
        win->frameNow = 1;
        El* wide = component::Dialog::New(&cx)
                       ->Open(true)
                       ->Title(StrL("Entrance"))
                       ->MarginTop(300)
                       ->Entrance(entrance)
                       ->IntoEl(WinSize{1000, 800});
        utassert(fabsf(LaidOutPanelY(win, wide, 1000, 800) - 300.f) <= 0.5f);
    }
    MotionSetReduced(false);

    WindowKeyedFree(win);
    win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    cx.win = win;
    El* immediate = component::Dialog::New(&cx)
                        ->Open(true)
                        ->Title(StrL("Immediate"))
                        ->MarginTop(300)
                        ->Entrance(component::DialogEntrance::None)
                        ->Keyboard(true)
                        ->IntoEl(WinSize{1000, 800});
    utassert(fabsf(LaidOutPanelY(win, immediate, 1000, 800) - 300.f) <= 0.5f);
    El* popup = immediate ? immediate->last : nullptr;
    utassert(popup && popup->style.keyContext != 0);

    ThemeUpdate(&app, [](Theme* theme) { theme->motion.durationNormalMs = 0; });
    component::DialogEntrance fades[] = {component::DialogEntrance::Fade,
                                         component::DialogEntrance::FadeSlide};
    for (component::DialogEntrance entrance : fades) {
        WindowKeyedFree(win);
        win = new Window();
        win->app = &app;
        win->paint.app = &app;
        win->paint.window = win;
        cx.win = win;
        El* host = component::Dialog::New(&cx)
                       ->Open(true)
                       ->Title(StrL("Immediate"))
                       ->MarginTop(300)
                       ->Entrance(entrance)
                       ->IntoEl(WinSize{1000, 800});
        utassert(fabsf(LaidOutPanelY(win, host, 1000, 800) - 300.f) <= 0.5f);
    }
    ThemeUpdate(&app,
                [](Theme* theme) { theme->motion.durationNormalMs = 180; });

    MotionResetReduceForTest();
    WindowKeyedFree(win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(arena);
    delete win;
}

namespace {

struct ExitPage {
    int clicks = 0;
    FocusHandle focus;
    FocusHandle otherFocus;
    static void OnClick(ExitPage* self, Ctx*, const ClickEvent*) {
        self->clicks++;
    }
    static El* Render(ExitPage* self, Ctx* cx) {
        El* page = Div(cx->a)->SizeFull()->Child(
            Div(cx->a)->Absolute()->Top(0)->Left(0)->W(kFill)->H(200)->OnClick(
                Listen(cx, &ExitPage::OnClick)));
        if (self->focus.IsValid()) page->TrackFocus(self->focus);
        if (self->otherFocus.IsValid()) {
            page->Child(Div(cx->a)->TrackFocus(self->otherFocus));
        }
        return page;
    }
};

static const Rgba kDialogFadeProbeColor = Rgb(255, 0, 153);

struct ExitDialog {
    component::DialogEntrance entrance = component::DialogEntrance::SlideDown;
    float marginTop = 300;
    bool hasMargin = true;
    bool overlayClosable = true;
    bool withButton = false;
    bool renderNothing = false;
    bool listenForConfirm = false;
    bool closeOnConfirm = false;
    bool tintSurface = false;
    int buttonClicks = 0;
    int confirms = 0;
    float bodyHeight = 0;
    Bounds surface = {};

    static void OnButton(ExitDialog* self, Ctx*, const ClickEvent*) {
        self->buttonClicks++;
    }
    static void OnConfirm(ExitDialog* self, Ctx* cx, const ClickEvent*) {
        self->confirms++;
        if (self->closeOnConfirm) WindowCloseDialog(cx);
    }
    static El* Render(ExitDialog* self, Ctx* cx) {
        if (self->renderNothing) {
            return Div(cx->a);
        }
        component::Dialog* dialog =
            component::Dialog::New(cx)
                ->Open(true)
                ->Title(StrL("Closing"))
                ->Entrance(self->entrance)
                ->OverlayClosable(self->overlayClosable);
        if (self->hasMargin) {
            dialog->MarginTop(self->marginTop);
        }
        if (self->tintSurface) {
            dialog->Bg(kDialogFadeProbeColor);
        }
        if (self->withButton) {
            dialog->Footer(Div(cx->a)->W(120)->H(32)->Click(4242)->OnClick(
                Listen(cx, &ExitDialog::OnButton)));
        }
        if (self->bodyHeight > 0) {
            dialog->Body(Div(cx->a)->H(self->bodyHeight));
        }
        if (self->listenForConfirm) {
            dialog->OnOk(Listen(cx, &ExitDialog::OnConfirm));
        }
        El* host = dialog->IntoEl(WindowSize(cx->win));
        if (self->bodyHeight > 0) {
            if (El* panel = DialogPanel(host)) panel->BoundsOut(&self->surface);
        }
        return host;
    }
};

static Window* OpenExitWindow(App* app, Entity<ExitPage> page) {
    // Root::New captures the window plugins, including the dialog stack, only
    // when the window already exists. Opening the page as the window root and
    // wrapping it afterwards leaves that stack unregistered.
    Window* win = WindowAlloc(app, WinOpts{});
    win->paint.dpi = 96;
    win->paint.viewW = 1000;
    win->paint.viewH = 800;
    Entity<gpui::Root> root = gpui::Root::New(app, win, page.id);
    win->root = root.id;
    TestDraw(win);
    return win;
}

struct InitialFocusDialog {
    InputState input;
    FocusHandle first = {};
    FocusHandle second = {};
    FocusHandle focusInRender = {};
    bool hasInput = false;
    bool plain = false;
    bool closeButton = false;
    bool watchKeys = false;
    FocusHandle plainFocus = {};
    int clicks = 0;
    int confirms = 0;
    Bounds fieldBounds = {};
    Bounds fieldMask = {};
    Bounds secondButton = {};

    static void CaptureFieldMask(PaintCtx* paint, El* body, void* data) {
        auto* self = (InitialFocusDialog*)data;
        self->fieldBounds = body->first->Bounds();
        self->fieldMask = paint->hasHitMask
                              ? paint->hitMask
                              : Bounds{0, 0, paint->viewW, paint->viewH};
    }

    static void OnClick(InitialFocusDialog* self, Ctx*, const ClickEvent*) {
        self->clicks++;
    }
    static void OnOk(InitialFocusDialog* self, Ctx*, const ClickEvent*) {
        self->confirms++;
    }

    static El* Render(InitialFocusDialog* self, Ctx* cx) {
        if (self->focusInRender.IsValid()) {
            FocusHandleFocus(cx->win, self->focusInRender);
            self->focusInRender = {};
        }
        El* footer = Div(cx->a)->FlexRow();
        if (self->first.IsValid()) {
            component::Button* button =
                component::Button::New(cx, StrL("first"))
                    ->Label(StrL("Cancel"))
                    ->TrackFocus(self->first);
            if (self->watchKeys) button->OnClick(Listen(cx, &OnClick));
            footer->Child(button->IntoEl());
        }
        if (self->second.IsValid()) {
            component::Button* button =
                component::Button::New(cx, StrL("second"))
                    ->Label(StrL("Save"))
                    ->TrackFocus(self->second);
            if (self->watchKeys) button->OnClick(Listen(cx, &OnClick));
            footer->Child(button->IntoEl()->BoundsOut(&self->secondButton));
        }
        auto* dialog = component::Dialog::New(cx)
                           ->Open(true)
                           ->Title(StrL("Rename"))
                           ->Entrance(component::DialogEntrance::None)
                           ->CloseButton(self->closeButton)
                           ->Footer(footer);
        if (self->plain && self->plainFocus.IsValid()) {
            dialog->Body(Div(cx->a)
                             ->Id(StrL("plain"))
                             ->TrackFocus(self->plainFocus)
                             ->Child(TextEl(cx->a, StrL("Focusable"))));
        } else if (self->hasInput) {
            El* field = component::Input::New(cx, StrL("rename"), &self->input)
                            ->IntoEl();
            // The ring is painted after the field has popped its own clip.
            // Measure the ancestor mask that still applies at that point.
            El* body = Div(cx->a)->FlexCol()->W(kFill)->Child(field);
            body->customPaint = &CaptureFieldMask;
            body->customUser = self;
            dialog->Body(body);
        } else {
            dialog->Body(TextEl(cx->a, StrL("Read only")));
        }
        if (self->watchKeys) dialog->OnOk(Listen(cx, &OnOk));
        return dialog->IntoEl(WindowSize(cx->win));
    }
};

struct DialogFocusFixture {
    App* app;
    Window* win;
    Entity<InitialFocusDialog> entity;
    InitialFocusDialog* dialog;
    FocusHandle background;
    Ctx cx;

    DialogFocusFixture() {
        app = TestAppNew();
        component::Init(app);
        auto page = EntityNew<ExitPage>(app);
        background = FocusHandleNew(app);
        page.Get(app)->focus = background;
        win = OpenExitWindow(app, page);
        entity = EntityNew<InitialFocusDialog>(app);
        dialog = entity.Get(app);
        cx = {app, win};
    }
    ~DialogFocusFixture() { TestAppFree(app); }

    void Open(FocusHandle chosen = {}) {
        WindowOpenDialog(&cx, entity);
        if (chosen.IsValid()) FocusHandleFocus(win, chosen);
        TestDraw(win);
        TestRunUntilParked(app);
        TestDraw(win);
    }
};

// crates/component/src/dialog/dialog.rs opening_focuses_the_first_input.
static void OpeningFocusesTheFirstInput() {
    DialogFocusFixture fixture;
    fixture.dialog->hasInput = true;
    fixture.dialog->second = FocusHandleNew(fixture.app);
    fixture.Open();
    utassert(FocusHandleIsFocused(fixture.win, fixture.dialog->input.focus));
    utassert(TestPaintFocusRings(fixture.win) == 1);
    TestSimulateInput(fixture.win, StrL("draft"));
    utassert(StrEq(InputValue(&fixture.dialog->input), "draft"));
}

// crates/component/src/dialog/dialog.rs focus_ring_is_not_clipped_by_the_body.
static void FocusRingIsNotClippedByTheBody() {
    DialogFocusFixture fixture;
    fixture.dialog->hasInput = true;
    fixture.dialog->second = FocusHandleNew(fixture.app);
    fixture.Open();
    utassert(FocusHandleIsFocused(fixture.win, fixture.dialog->input.focus));
    Bounds field = fixture.dialog->fieldBounds;
    Bounds mask = fixture.dialog->fieldMask;
    utassert(field.h > 0.f && mask.y <= field.y - kFocusRingWidth + 0.5f &&
             mask.Bottom() >= field.Bottom() + kFocusRingWidth - 0.5f);
}

// crates/component/src/dialog/dialog.rs opening_focuses_the_first_button.
// dialog.rs enter_activates_a_focused_control_instead_of_confirming.
static void EnterActivatesAFocusedButtonInsteadOfConfirming() {
    DialogFocusFixture fixture;
    fixture.dialog->first = FocusHandleNew(fixture.app);
    fixture.dialog->second = FocusHandleNew(fixture.app);
    fixture.dialog->watchKeys = true;
    fixture.Open();
    utassert(FocusHandleIsFocused(fixture.win, fixture.dialog->first));
    TestSimulateKeystrokes(fixture.win, "enter");
    WindowKeyUp(fixture.win, KeyReturn, false, false, false, false, false);
    TestFlushEffects(fixture.app);
    utassert(fixture.dialog->clicks == 1);
    utassert(fixture.dialog->confirms == 0);
}

// dialog.rs enter_on_a_focused_element_that_ignores_it_confirms.
static void EnterOnAFocusedElementThatIgnoresItConfirms() {
    DialogFocusFixture fixture;
    fixture.dialog->plain = true;
    fixture.dialog->plainFocus = FocusHandleNew(fixture.app);
    fixture.dialog->watchKeys = true;
    fixture.dialog->focusInRender = fixture.dialog->plainFocus;
    fixture.Open();
    utassert(FocusHandleIsFocused(fixture.win, fixture.dialog->plainFocus));
    TestSimulateKeystrokes(fixture.win, "enter");
    utassert(fixture.dialog->confirms == 1);
    utassert(fixture.dialog->clicks == 0);
}

// dialog.rs enter_confirms_the_dialog_when_the_host_holds_focus.
static void EnterConfirmsWhenTheHostHoldsFocus() {
    DialogFocusFixture fixture;
    fixture.dialog->watchKeys = true;
    fixture.Open();
    TestSimulateKeystrokes(fixture.win, "enter");
    utassert(fixture.dialog->confirms == 1);
}

// dialog.rs enter_in_a_focused_input_confirms_the_dialog.
static void EnterInAFocusedInputConfirmsTheDialog() {
    DialogFocusFixture fixture;
    fixture.dialog->hasInput = true;
    fixture.dialog->watchKeys = true;
    fixture.Open();
    utassert(FocusHandleIsFocused(fixture.win, fixture.dialog->input.focus));
    TestSimulateKeystrokes(fixture.win, "enter");
    utassert(fixture.dialog->confirms == 1);
}

static void OpeningFocusesTheFirstButton() {
    DialogFocusFixture fixture;
    fixture.dialog->first = FocusHandleNew(fixture.app);
    fixture.dialog->second = FocusHandleNew(fixture.app);
    fixture.dialog->closeButton = true;
    fixture.Open();
    utassert(FocusHandleIsFocused(fixture.win, fixture.dialog->first));
    utassert(!FocusHandleIsFocused(fixture.win, fixture.dialog->second));
}

// dialog.rs the_button_focused_on_opening_shows_its_ring_only_after_tab.
static void TheButtonFocusedOnOpeningShowsItsRingOnlyAfterTab() {
    DialogFocusFixture fixture;
    fixture.dialog->first = FocusHandleNew(fixture.app);
    fixture.dialog->second = FocusHandleNew(fixture.app);
    fixture.Open();
    utassert(FocusHandleIsFocused(fixture.win, fixture.dialog->first));
    utassert(TestPaintFocusRings(fixture.win) == 0);

    TestSimulateKeystrokes(fixture.win, "tab");
    utassert(FocusHandleIsFocused(fixture.win, fixture.dialog->second));
    Bounds ring;
    utassert(TestPaintFocusRings(fixture.win, &ring) == 1);
    Bounds button = fixture.dialog->secondButton;
    utassertnear(ring.x, button.x - kFocusRingWidth);
    utassertnear(ring.w, button.w + 2 * kFocusRingWidth);
}

// crates/component/src/dialog/dialog.rs
// opening_keeps_focus_the_application_chose.
static void OpeningKeepsFocusTheApplicationChose() {
    for (bool duringRender : {false, true}) {
        DialogFocusFixture fixture;
        fixture.dialog->first = FocusHandleNew(fixture.app);
        fixture.dialog->second = FocusHandleNew(fixture.app);
        FocusHandle chosen = fixture.dialog->second;
        if (duringRender) fixture.dialog->focusInRender = chosen;
        fixture.Open(duringRender ? FocusHandle{} : chosen);
        utassert(FocusHandleIsFocused(fixture.win, chosen));
        utassert(!FocusHandleIsFocused(fixture.win, fixture.dialog->first));
    }
    DialogFocusFixture fixture;
    fixture.dialog->first = FocusHandleNew(fixture.app);
    fixture.Open(fixture.background);
    utassert(FocusHandleIsFocused(fixture.win, fixture.background));
}

// crates/component/src/dialog/dialog.rs
// opening_without_controls_keeps_the_dialog_focused.
static void OpeningWithoutControlsKeepsTheDialogFocused() {
    DialogFocusFixture fixture;
    fixture.Open();
    const WindowLayers* layers = WindowLayersOf(fixture.win);
    utassert(layers && len(layers->dialogs) == 1 &&
             WindowFocusedId(fixture.win) == layers->dialogs[0].trapFocus);
}

// crates/component/src/dialog/dialog.rs
// closing_restores_focus_after_initial_focus.
static void ClosingRestoresFocusAfterInitialFocus() {
    DialogFocusFixture fixture;
    FocusHandleFocus(fixture.win, fixture.background);
    fixture.dialog->hasInput = true;
    fixture.Open();
    utassert(FocusHandleIsFocused(fixture.win, fixture.dialog->input.focus));
    WindowCloseDialog(&fixture.cx);
    TestRunUntilParked(fixture.app);
    TestDraw(fixture.win);
    utassert(FocusHandleIsFocused(fixture.win, fixture.background));
}

struct ConfirmAlert {
    component::ButtonVariant variant = component::ButtonVariant::Primary;
    bool details = false;
    int ok = 0;
    int cancel = 0;
    int clicked = 0;

    static void OnOk(ConfirmAlert* self, Ctx*, const ClickEvent*) {
        self->ok++;
    }
    static void OnCancel(ConfirmAlert* self, Ctx*, const ClickEvent*) {
        self->cancel++;
    }
    static void OnDetails(ConfirmAlert* self, Ctx*, const ClickEvent*) {
        self->clicked++;
    }
    static El* Render(ConfirmAlert* self, Ctx* cx) {
        auto* alert = component::AlertDialog::New(cx)
                          ->Open(true)
                          ->Entrance(component::DialogEntrance::None)
                          ->Title(StrL("Continue?"))
                          ->Confirm()
                          ->OkVariant(self->variant)
                          ->OnOk(Listen(cx, &OnOk))
                          ->OnCancel(Listen(cx, &OnCancel));
        if (self->details) {
            alert->Body(component::Button::New(cx, StrL("details"))
                            ->Label(StrL("Details"))
                            ->OnClick(Listen(cx, &OnDetails))
                            ->IntoEl());
        }
        return alert->IntoEl(WindowSize(cx->win));
    }
};

struct ConfirmAlertFixture {
    App* app;
    Window* win;
    Entity<ConfirmAlert> entity;
    ConfirmAlert* alert;
    Ctx cx;

    ConfirmAlertFixture() {
        app = TestAppNew();
        component::Init(app);
        win = OpenExitWindow(app, EntityNew<ExitPage>(app));
        entity = EntityNew<ConfirmAlert>(app);
        alert = entity.Get(app);
        cx = {app, win};
    }
    ~ConfirmAlertFixture() { TestAppFree(app); }

    void Settle() {
        TestDraw(win);
        TestRunUntilParked(app);
        TestDraw(win);
    }
    void Open() {
        WindowOpenAlertDialog(&cx, entity);
        Settle();
        // The button focused on opening draws no ring.
        utassert(TestPaintFocusRings(win) == 0);
    }
    void EnterDown(bool held) {
        KeyDownFlags flags;
        flags.held = held;
        WindowKeyDown(win, KeyReturn, false, false, false, false, false, flags);
        TestFlushEffects(app);
    }
    void EnterUp() {
        WindowKeyUp(win, KeyReturn, false, false, false, false, false);
        TestFlushEffects(app);
    }
    void Enter() {
        EnterDown(false);
        EnterUp();
        TestDraw(win);
    }
    bool Counts(int ok, int cancel) const {
        return alert->ok == ok && alert->cancel == cancel;
    }
};

// dialog.rs enter_confirms_an_alert_with_a_primary_ok_button.
static void EnterConfirmsAnAlertWithAPrimaryOkButton() {
    ConfirmAlertFixture fixture;
    fixture.Open();
    fixture.Enter();
    utassert(fixture.Counts(1, 0));
}

// dialog.rs enter_on_the_cancel_button_reached_with_tab_cancels.
static void EnterOnTheCancelButtonReachedWithTabCancels() {
    ConfirmAlertFixture fixture;
    fixture.Open();
    TestSimulateKeystrokes(fixture.win, "shift-tab");
    TestDraw(fixture.win);
    fixture.Enter();
    utassert(fixture.Counts(0, 1));
}

// dialog.rs enter_cancels_an_alert_with_a_danger_ok_button.
static void EnterCancelsAnAlertWithADangerOkButton() {
    ConfirmAlertFixture fixture;
    fixture.alert->variant = component::ButtonVariant::Danger;
    fixture.Open();
    fixture.Enter();
    utassert(fixture.Counts(0, 1));
}

// dialog.rs opening_a_confirm_alert_focuses_a_control_in_its_body_first.
static void OpeningAConfirmAlertFocusesAControlInItsBodyFirst() {
    ConfirmAlertFixture fixture;
    fixture.alert->details = true;
    fixture.Open();
    fixture.Enter();
    utassert(fixture.alert->clicked == 1 && fixture.Counts(0, 0));
}

// dialog.rs releasing_the_enter_that_opened_an_alert_does_not_confirm.
static void ReleasingTheEnterThatOpenedAnAlertDoesNotConfirm() {
    ConfirmAlertFixture fixture;
    fixture.Open();
    fixture.EnterUp();
    utassert(fixture.Counts(0, 0));
}

// dialog.rs holding_the_enter_that_opened_an_alert_does_not_confirm.
static void HoldingTheEnterThatOpenedAnAlertDoesNotConfirm() {
    ConfirmAlertFixture fixture;
    fixture.Open();
    fixture.EnterDown(true);
    fixture.EnterDown(true);
    fixture.EnterUp();
    utassert(fixture.Counts(0, 0));
    // A fresh press confirms once, even when it is held too.
    fixture.EnterDown(false);
    fixture.EnterDown(true);
    fixture.EnterUp();
    utassert(fixture.Counts(1, 0));
}

// dialog.rs enter_before_the_first_frame_does_not_confirm.
static void EnterBeforeTheFirstFrameDoesNotConfirm() {
    for (bool danger : {true, false}) {
        ConfirmAlertFixture fixture;
        if (danger) fixture.alert->variant = component::ButtonVariant::Danger;
        WindowOpenAlertDialog(&fixture.cx, fixture.entity);
        WindowKeyDown(fixture.win, KeyReturn, false, false, false);
        utassert(fixture.Counts(0, 0));
        // Drawn, with the initial focus still to settle: the host has the
        // keys, and does not confirm either.
        WindowLayers* layers = WindowLayersOf(fixture.win);
        TestDraw(fixture.win);
        layers->dialogs[0].initialFocusPending = true;
        FocusHandle host = WindowModalFocusContainer(layers);
        WindowDispatchActionAtFocus(fixture.win, host, action::Confirm(), 0);
        utassert(fixture.Counts(0, 0));
        layers->dialogs[0].initialFocusPending = false;
        utassert(WindowHasActiveDialog(&fixture.cx));
        fixture.Settle();
        fixture.Enter();
        utassert(danger ? fixture.Counts(0, 1) : fixture.Counts(1, 0));
    }
}

// dialog.rs changing_the_ok_variant_keeps_the_focused_button.
static void ChangingTheOkVariantKeepsTheFocusedButton() {
    using component::ButtonVariant;
    for (bool fromDanger : {true, false}) {
        ConfirmAlertFixture fixture;
        ButtonVariant from =
            fromDanger ? ButtonVariant::Danger : ButtonVariant::Primary;
        fixture.alert->variant = from;
        fixture.Open();
        fixture.alert->variant =
            fromDanger ? ButtonVariant::Primary : ButtonVariant::Danger;
        AppInvalidate(fixture.win);
        fixture.Settle();
        fixture.Enter();
        utassert(fromDanger ? fixture.Counts(0, 1) : fixture.Counts(1, 0));
    }
}

// dialog.rs footer_with_checkbox and the custom-footer cases that use it.
struct CustomFooterAlert {
    enum Kind : uint8_t {
        CheckboxPrimary,
        PlainPrimary,
        Wrapped,
        Unavailable,
        BodyThenFooter,
    };
    Kind kind = CheckboxPrimary;
    // Unavailable: 0 danger, 1 disabled, 2 not a tab stop.
    int unavailable = 0;
    bool withHandler = false;
    int ok = 0;
    int cancel = 0;
    int toggled = 0;
    int other = 0;
    int primary = 0;
    int clicked = 0;

    static void OnOk(CustomFooterAlert* self, Ctx*, const ClickEvent*) {
        self->ok++;
    }
    static void OnCancel(CustomFooterAlert* self, Ctx*, const ClickEvent*) {
        self->cancel++;
    }
    static void OnToggle(CustomFooterAlert* self, Ctx*, const ClickEvent*) {
        self->toggled++;
    }
    static void OnOther(CustomFooterAlert* self, Ctx*, const ClickEvent*) {
        self->other++;
    }
    static void OnPrimary(CustomFooterAlert* self, Ctx*, const ClickEvent*) {
        self->primary++;
    }
    static void OnWrapped(CustomFooterAlert* self, Ctx*, const ClickEvent*) {
        self->clicked++;
    }
    static void OnDetails(CustomFooterAlert* self, Ctx*, const ClickEvent*) {
        self->clicked++;
    }

    El* CheckboxFooter(Ctx* cx, component::Button* action) {
        return component::DialogFooter::New(cx)
            ->Child(component::Checkbox::New(cx, StrL("dont-ask-again"))
                        ->Label(StrL("Don't ask again"))
                        ->OnClick(Listen(cx, &OnToggle))
                        ->IntoEl())
            ->Child(component::DialogFooter::New(cx)
                        ->Child(component::DialogClose::New(cx)
                                    ->Trigger(component::Button::New(
                                                  cx, StrL("cancel"))
                                                  ->Label(StrL("Cancel")))
                                    ->IntoEl())
                        ->Child(component::DialogAction::New(cx)
                                    ->Child(action->IntoEl())
                                    ->IntoEl())
                        ->IntoEl())
            ->IntoEl();
    }

    static El* Render(CustomFooterAlert* self, Ctx* cx) {
        auto* alert = component::AlertDialog::New(cx)
                          ->Open(true)
                          ->Entrance(component::DialogEntrance::None)
                          ->Title(StrL("Continue?"))
                          ->Confirm()
                          ->OnOk(Listen(cx, &OnOk))
                          ->OnCancel(Listen(cx, &OnCancel));
        if (self->kind == BodyThenFooter) {
            alert->Body(component::Button::New(cx, StrL("details"))
                            ->Label(StrL("Details"))
                            ->OnClick(Listen(cx, &OnDetails))
                            ->IntoEl());
        }
        if (self->kind == PlainPrimary) {
            alert->Footer(
                Div(cx->a)
                    ->Child(component::Button::New(cx, StrL("other"))
                                ->Label(StrL("Other"))
                                ->OnClick(Listen(cx, &OnOther))
                                ->IntoEl())
                    ->Child(component::Button::New(cx, StrL("continue"))
                                ->Primary()
                                ->Label(StrL("Continue"))
                                ->OnClick(Listen(cx, &OnPrimary))
                                ->IntoEl()));
        } else if (self->kind == Wrapped) {
            auto* cancel = component::Button::New(cx, StrL("cancel"))
                               ->Label(StrL("cancel"));
            auto* submit = component::Button::New(cx, StrL("submit"))
                               ->Primary()
                               ->Label(StrL("submit"));
            if (self->withHandler) {
                cancel->OnClick(Listen(cx, &OnWrapped));
                submit->OnClick(Listen(cx, &OnWrapped));
            }
            alert->Footer(component::DialogFooter::New(cx)
                              ->Child(component::DialogClose::New(cx)
                                          ->Child(cancel->IntoEl())
                                          ->IntoEl())
                              ->Child(component::DialogAction::New(cx)
                                          ->Child(submit->IntoEl())
                                          ->IntoEl())
                              ->IntoEl());
        } else {
            auto* action = component::Button::New(cx, StrL("submit"))
                               ->Label(StrL("OK"));
            if (self->kind == Unavailable && self->unavailable == 0) {
                action->Danger();
            } else {
                action->Primary();
            }
            if (self->kind == Unavailable && self->unavailable == 1) {
                action->Disabled(true);
            }
            if (self->kind == Unavailable && self->unavailable == 2) {
                action->TabStop(false);
            }
            alert->Footer(self->CheckboxFooter(cx, action));
        }
        return alert->IntoEl(WindowSize(cx->win));
    }
};

struct CustomFooterFixture {
    App* app;
    Window* win;
    Entity<CustomFooterAlert> entity;
    CustomFooterAlert* alert;
    Ctx cx;

    CustomFooterFixture() {
        app = TestAppNew();
        component::Init(app);
        win = OpenExitWindow(app, EntityNew<ExitPage>(app));
        entity = EntityNew<CustomFooterAlert>(app);
        alert = entity.Get(app);
        cx = {app, win};
    }
    ~CustomFooterFixture() { TestAppFree(app); }

    void Open() {
        WindowOpenAlertDialog(&cx, entity);
        TestDraw(win);
        TestRunUntilParked(app);
        TestDraw(win);
        utassert(TestPaintFocusRings(win) == 0);
    }
    void Press(const char* keys) {
        const char* p = keys;
        while (*p) {
            while (*p == ' ') {
                p++;
            }
            const char* start = p;
            while (*p && *p != ' ') {
                p++;
            }
            if (p == start) {
                break;
            }
            char stroke[32];
            int n = (int)(p - start);
            if (n >= (int)sizeof(stroke)) {
                n = (int)sizeof(stroke) - 1;
            }
            memcpy(stroke, start, (size_t)n);
            stroke[n] = 0;
            TestSimulateKeystrokes(win, stroke);
            // TestSimulateKeystrokes presses the key. Activation is the
            // release, the same as a click.
            if (strcmp(stroke, "enter") == 0) {
                WindowKeyUp(win, KeyReturn, false, false, false, false, false);
            } else if (strcmp(stroke, "space") == 0) {
                WindowKeyUp(win, KeySpace, false, false, false, false, false);
            }
            TestFlushEffects(app);
            TestDraw(win);
        }
    }
};

// dialog.rs enter_confirms_an_alert_with_a_checkbox_in_its_footer.
static void EnterConfirmsAnAlertWithACheckboxInItsFooter() {
    struct Case {
        const char* keys;
        int toggled;
        int ok;
        int cancel;
    };
    Case cases[] = {
        {"enter", 0, 1, 0},
        {"shift-tab enter", 0, 0, 1},
        {"shift-tab shift-tab enter", 1, 0, 0},
    };
    for (const Case& c : cases) {
        CustomFooterFixture fixture;
        fixture.alert->kind = CustomFooterAlert::CheckboxPrimary;
        fixture.Open();
        fixture.Press(c.keys);
        utassert(fixture.alert->toggled == c.toggled &&
                 fixture.alert->ok == c.ok &&
                 fixture.alert->cancel == c.cancel);
    }
}

// dialog.rs enter_runs_the_plain_primary_button_of_a_footer.
static void EnterRunsThePlainPrimaryButtonOfAFooter() {
    CustomFooterFixture fixture;
    fixture.alert->kind = CustomFooterAlert::PlainPrimary;
    fixture.Open();
    fixture.Press("enter");
    utassert(fixture.alert->other == 0 && fixture.alert->primary == 1);
}

// dialog.rs keys_on_a_wrapped_footer_button_run_its_wrapper.
static void KeysOnAWrappedFooterButtonRunItsWrapper() {
    struct Case {
        const char* keys;
        int ok;
        int cancel;
    };
    Case cases[] = {
        {"enter", 1, 0},
        {"space", 1, 0},
        {"shift-tab enter", 0, 1},
        {"shift-tab space", 0, 1},
    };
    for (bool withHandler : {false, true}) {
        for (const Case& c : cases) {
            CustomFooterFixture fixture;
            fixture.alert->kind = CustomFooterAlert::Wrapped;
            fixture.alert->withHandler = withHandler;
            fixture.Open();
            fixture.Press(c.keys);
            utassert(fixture.alert->clicked == (withHandler ? 1 : 0) &&
                     fixture.alert->ok == c.ok &&
                     fixture.alert->cancel == c.cancel);
        }
    }
}

// dialog.rs
// a_footer_without_an_available_primary_action_focuses_its_first_control.
static void AFooterWithoutAnAvailablePrimaryActionFocusesItsFirstControl() {
    for (int unavailable = 0; unavailable < 3; unavailable++) {
        CustomFooterFixture fixture;
        fixture.alert->kind = CustomFooterAlert::Unavailable;
        fixture.alert->unavailable = unavailable;
        fixture.Open();
        fixture.Press("enter");
        utassert(fixture.alert->toggled == 1 && fixture.alert->ok == 0 &&
                 fixture.alert->cancel == 0);
    }
}

// dialog.rs a_control_in_the_body_takes_focus_before_a_custom_footer.
static void AControlInTheBodyTakesFocusBeforeACustomFooter() {
    CustomFooterFixture fixture;
    fixture.alert->kind = CustomFooterAlert::BodyThenFooter;
    fixture.Open();
    fixture.Press("enter");
    utassert(fixture.alert->clicked == 1 && fixture.alert->ok == 0 &&
             fixture.alert->cancel == 0);
}

// dialog.rs
// holding_the_enter_that_opened_an_alert_does_not_run_its_footer_action.
static void HoldingTheEnterThatOpenedAnAlertDoesNotRunItsFooterAction() {
    CustomFooterFixture fixture;
    fixture.alert->kind = CustomFooterAlert::CheckboxPrimary;
    fixture.Open();
    KeyDownFlags flags;
    flags.held = true;
    WindowKeyDown(fixture.win, KeyReturn, false, false, false, false, false,
                  flags);
    TestFlushEffects(fixture.app);
    WindowKeyDown(fixture.win, KeyReturn, false, false, false, false, false,
                  flags);
    TestFlushEffects(fixture.app);
    WindowKeyUp(fixture.win, KeyReturn, false, false, false, false, false);
    TestFlushEffects(fixture.app);
    TestDraw(fixture.win);
    utassert(fixture.alert->ok == 0);
    fixture.Press("enter");
    utassert(fixture.alert->ok == 1);
}

static void PressDialogKey(Window* win, App* app, const char* keys) {
    const char* p = keys;
    while (*p) {
        while (*p == ' ') {
            p++;
        }
        const char* start = p;
        while (*p && *p != ' ') {
            p++;
        }
        if (p == start) {
            break;
        }
        char stroke[32];
        int n = (int)(p - start);
        if (n >= (int)sizeof(stroke)) {
            n = (int)sizeof(stroke) - 1;
        }
        memcpy(stroke, start, (size_t)n);
        stroke[n] = 0;
        TestSimulateKeystrokes(win, stroke);
        if (strcmp(stroke, "enter") == 0) {
            WindowKeyUp(win, KeyReturn, false, false, false, false, false);
        } else if (strcmp(stroke, "space") == 0) {
            WindowKeyUp(win, KeySpace, false, false, false, false, false);
        } else if (strcmp(stroke, "tab") == 0) {
            WindowKeyUp(win, KeyTab, false, false, false, false, false);
        } else if (strcmp(stroke, "shift-tab") == 0) {
            WindowKeyUp(win, KeyTab, true, false, false, false, false);
        }
        TestFlushEffects(app);
        TestDraw(win);
    }
}

// dialog.rs open_with_footer_in_content.
struct ContentFooterDialog {
    bool danger = false;
    bool disabled = false;
    int ok = 0;
    int cancel = 0;

    static void OnOk(ContentFooterDialog* self, Ctx*, const ClickEvent*) {
        self->ok++;
    }
    static void OnCancel(ContentFooterDialog* self, Ctx*, const ClickEvent*) {
        self->cancel++;
    }
    static El* Render(ContentFooterDialog* self, Ctx* cx) {
        auto* action = component::Button::New(cx, StrL("submit"))
                           ->Label(self->danger ? StrL("Delete") : StrL("OK"));
        if (self->danger) {
            action->Danger();
        } else {
            action->Primary();
        }
        if (self->disabled) {
            action->Disabled(true);
        }
        El* footer =
            component::DialogFooter::New(cx)
                ->Child(component::DialogClose::New(cx)
                            ->Child(component::Button::New(cx, StrL("cancel"))
                                        ->Label(StrL("Cancel"))
                                        ->IntoEl())
                            ->IntoEl())
                ->Child(component::DialogAction::New(cx)
                            ->Child(action->IntoEl())
                            ->IntoEl())
                ->IntoEl();
        return component::Dialog::New(cx)
            ->Open(true)
            ->Entrance(component::DialogEntrance::None)
            ->Surface(
                component::DialogContent::New(cx)->Child(footer)->IntoEl())
            ->OnOk(Listen(cx, &OnOk))
            ->OnCancel(Listen(cx, &OnCancel))
            ->IntoEl(WindowSize(cx->win));
    }
};

struct ContentFooterFixture {
    App* app;
    Window* win;
    Entity<ContentFooterDialog> entity;
    ContentFooterDialog* dialog;
    Ctx cx;

    ContentFooterFixture() {
        app = TestAppNew();
        component::Init(app);
        win = OpenExitWindow(app, EntityNew<ExitPage>(app));
        entity = EntityNew<ContentFooterDialog>(app);
        dialog = entity.Get(app);
        cx = {app, win};
        cx.self = entity.id;
    }
    ~ContentFooterFixture() { TestAppFree(app); }

    void Open() {
        WindowOpenDialog(&cx, entity);
        TestDraw(win);
        TestRunUntilParked(app);
        TestDraw(win);
    }
    void Press(const char* keys) { PressDialogKey(win, app, keys); }
    bool Counts(int ok, int cancel) const {
        return dialog->ok == ok && dialog->cancel == cancel;
    }
};

// dialog.rs a_footer_in_the_content_focuses_its_primary_button.
static void AFooterInTheContentFocusesItsPrimaryButton() {
    struct Case {
        bool danger;
        const char* keys;
        int ok;
        int cancel;
    };
    Case cases[] = {
        {false, "enter", 1, 0},
        {false, "shift-tab enter", 0, 1},
        {true, "enter", 0, 1},
        {true, "tab enter", 1, 0},
    };
    for (const Case& c : cases) {
        ContentFooterFixture fixture;
        fixture.dialog->danger = c.danger;
        fixture.Open();
        fixture.Press(c.keys);
        utassert(fixture.Counts(c.ok, c.cancel));
    }
}

// dialog.rs moving_focus_during_a_press_cancels_it.
static void MovingFocusDuringAPressCancelsIt() {
    ContentFooterFixture fixture;
    fixture.Open();
    WindowKeyDown(fixture.win, KeyReturn, false, false, false, false, false);
    TestFlushEffects(fixture.app);
    TestDraw(fixture.win);
    WindowKeyDown(fixture.win, KeyTab, true, false, false, false, false);
    TestFlushEffects(fixture.app);
    TestDraw(fixture.win);
    WindowKeyUp(fixture.win, KeyReturn, false, false, false, false, false);
    TestFlushEffects(fixture.app);
    TestDraw(fixture.win);
    WindowKeyDown(fixture.win, KeyTab, false, false, false, false, false);
    TestFlushEffects(fixture.app);
    WindowKeyUp(fixture.win, KeyTab, false, false, false, false, false);
    TestFlushEffects(fixture.app);
    TestDraw(fixture.win);
    utassert(fixture.Counts(0, 0));

    WindowKeyDown(fixture.win, KeyReturn, false, false, false, false, false);
    TestFlushEffects(fixture.app);
    TestDraw(fixture.win);
    WindowKeyDown(fixture.win, KeyTab, true, false, false, false, false);
    TestFlushEffects(fixture.app);
    TestDraw(fixture.win);
    WindowKeyDown(fixture.win, KeyTab, false, false, false, false, false);
    TestFlushEffects(fixture.app);
    TestDraw(fixture.win);
    WindowKeyUp(fixture.win, KeyReturn, false, false, false, false, false);
    TestFlushEffects(fixture.app);
    TestDraw(fixture.win);
    utassert(fixture.Counts(0, 0));

    fixture.Press("enter");
    utassert(fixture.Counts(1, 0));
}

// dialog.rs a_disabled_footer_button_that_keeps_focus_does_not_confirm.
static void ADisabledFooterButtonThatKeepsFocusDoesNotConfirm() {
    ContentFooterFixture fixture;
    fixture.Open();
    fixture.Press("enter");
    utassert(fixture.Counts(1, 0));

    fixture.dialog->disabled = true;
    Notify(&fixture.cx);
    TestDraw(fixture.win);
    fixture.Press("enter");
    utassert(fixture.Counts(1, 0));
    fixture.Press("space");
    utassert(fixture.Counts(1, 0));
}

struct SplitFooterAlert {
    int saved = 0;
    int ok = 0;
    int cancel = 0;
    int popup = 0;

    static void OnSave(SplitFooterAlert* self, Ctx*, const ClickEvent*) {
        self->saved++;
    }
    static void OnOk(SplitFooterAlert* self, Ctx*, const ClickEvent*) {
        self->ok++;
    }
    static void OnCancel(SplitFooterAlert* self, Ctx*, const ClickEvent*) {
        self->cancel++;
    }
    static El* Render(SplitFooterAlert* self, Ctx* cx) {
        El* action = nullptr;
        if (self->popup == 0) {
            action =
                component::DropdownButton::New(cx, StrL("save"))
                    ->Primary()
                    ->Button_(component::Button::New(cx, StrL("save-now"))
                                  ->Label(StrL("Save"))
                                  ->OnClick(Listen(cx, &OnSave)))
                    ->Menu(component::PopupMenu::New(cx, StrL("save-menu")))
                    ->IntoEl();
        } else {
            auto* more = component::Button::New(cx, StrL("more"))
                             ->Primary()
                             ->Label(StrL("More"));
            if (self->popup == 1) {
                // dropdown_menu names the button as the trigger before it
                // renders. Trigger takes the built element, so Open() is
                // what records that here.
                more->Open(false);
                action = component::DropdownMenu::New(cx, StrL("more-menu"))
                             ->Trigger(more->IntoEl())
                             ->Menu(component::PopupMenu::New(
                                 cx, StrL("more-popup")))
                             ->IntoEl();
            } else {
                action = component::Popover::New(cx, StrL("more-popover"))
                             ->Trigger(more)
                             ->IntoEl();
            }
        }
        return component::AlertDialog::New(cx)
            ->Open(true)
            ->Entrance(component::DialogEntrance::None)
            ->Title(StrL("Continue?"))
            ->Confirm()
            ->Footer(component::DialogFooter::New(cx)
                         ->Child(component::DialogClose::New(cx)
                                     ->Trigger(component::Button::New(
                                                   cx, StrL("cancel"))
                                                   ->Label(StrL("Cancel")))
                                     ->IntoEl())
                         ->Child(action)
                         ->IntoEl())
            ->OnOk(Listen(cx, &OnOk))
            ->OnCancel(Listen(cx, &OnCancel))
            ->IntoEl(WindowSize(cx->win));
    }
};

struct SplitFooterFixture {
    App* app;
    Window* win;
    Entity<SplitFooterAlert> entity;
    SplitFooterAlert* alert;
    Ctx cx;

    SplitFooterFixture() {
        app = TestAppNew();
        component::Init(app);
        win = OpenExitWindow(app, EntityNew<ExitPage>(app));
        entity = EntityNew<SplitFooterAlert>(app);
        alert = entity.Get(app);
        cx = {app, win};
    }
    ~SplitFooterFixture() { TestAppFree(app); }

    void Open() {
        WindowOpenAlertDialog(&cx, entity);
        TestDraw(win);
        TestRunUntilParked(app);
        TestDraw(win);
        utassert(TestPaintFocusRings(win) == 0);
    }
};

// dialog.rs enter_runs_the_action_of_a_primary_split_button.
static void EnterRunsTheActionOfAPrimarySplitButton() {
    SplitFooterFixture fixture;
    fixture.Open();
    PressDialogKey(fixture.win, fixture.app, "enter");
    utassert(fixture.alert->saved == 1);
}

// dialog.rs a_primary_popup_trigger_is_not_the_default_action.
static void APrimaryPopupTriggerIsNotTheDefaultAction() {
    for (int popup = 1; popup <= 2; popup++) {
        SplitFooterFixture fixture;
        fixture.alert->popup = popup;
        fixture.Open();
        PressDialogKey(fixture.win, fixture.app, "enter");
        utassert(fixture.alert->ok == 0 && fixture.alert->cancel == 1);
    }
}

static bool HitCenter(Window* win, int id, Point* out) {
    for (int i = 0; i < len(win->paint.hits); i++) {
        if (win->paint.hits[i].id != id) {
            continue;
        }
        Bounds b = win->paint.hits[i].bounds;
        *out = {b.x + b.w * 0.5f, b.y + b.h * 0.5f};
        return b.w > 0 && b.h > 0;
    }
    return false;
}

} // namespace

// dialog.rs closing_plays_the_entrance_backwards_before_the_dialog_unmounts,
// reduced_motion_closes_in_a_single_frame,
// zero_theme_duration_closes_fade_entrances_immediately,
// reopening_during_the_exit_keeps_the_new_dialog,
// closing_the_top_dialog_leaves_the_one_below_mounted,
// closing_dialog_does_not_block_input_beneath_it,
// exiting_content_rejects_clicks_focus_and_text_input (the press half).
static void ClosingPlaysTheEntranceBackOut() {
    App* app = TestAppNew();
    component::Init(app);
    MotionSetReduced(false);
    Entity<ExitPage> page = EntityNew<ExitPage>(app);
    Window* win = OpenExitWindow(app, page);
    Ctx cx = {app, win, nullptr, {}};

    Entity<ExitDialog> first = EntityNew<ExitDialog>(app);
    first.Get(app)->marginTop = 300;
    WindowOpenDialog(&cx, first);
    TestDraw(win);
    TestAdvanceClock(app, 250);
    WindowCloseDialog(&cx);
    TestDraw(win);
    WindowLayers* layers = WindowLayersOf(win);
    utassert(layers && WindowDialogCount(&cx) == 1);
    utassert(!WindowHasActiveDialog(&cx));
    utassert(layers->dialogs[0].closing);
    utassert(fabsf(layers->dialogs[0].surfaceY - 300.f) <= 1.f);

    TestAdvanceClock(app, 125);
    layers = WindowLayersOf(win);
    utassert(layers && WindowDialogCount(&cx) == 1);
    float halfway = layers->dialogs[0].surfaceY;
    utassert(halfway > 0.f && halfway < 300.f);

    // The animation clock arms a frame every 16ms. Landing between two of
    // those ticks does not draw, so sample the finished exit explicitly.
    TestAdvanceClock(app, 130);
    TestDraw(win);
    utassert(WindowDialogCount(&cx) == 0);
    utassert(!WindowHasActiveDialog(&cx));
    utassert(!first.Get(app));

    MotionSetReduced(true);
    Entity<ExitDialog> reduced = EntityNew<ExitDialog>(app);
    WindowOpenDialog(&cx, reduced);
    TestDraw(win);
    WindowCloseDialog(&cx);
    utassert(WindowDialogCount(&cx) == 0);
    utassert(!reduced.Get(app));

    MotionSetReduced(false);
    ThemeUpdate(app, [](Theme* theme) { theme->motion.durationNormalMs = 0; });
    component::DialogEntrance fades[] = {component::DialogEntrance::Fade,
                                         component::DialogEntrance::FadeSlide};
    for (component::DialogEntrance entrance : fades) {
        Entity<ExitDialog> immediate = EntityNew<ExitDialog>(app);
        immediate.Get(app)->entrance = entrance;
        immediate.Get(app)->hasMargin = false;
        WindowOpenDialog(&cx, immediate);
        TestDraw(win);
        WindowCloseDialog(&cx);
        utassert(WindowDialogCount(&cx) == 0);
        utassert(!immediate.Get(app));
    }
    ThemeUpdate(app,
                [](Theme* theme) { theme->motion.durationNormalMs = 180; });

    MotionSetReduced(false);
    Entity<ExitDialog> leaving = EntityNew<ExitDialog>(app);
    WindowOpenDialog(&cx, leaving);
    TestDraw(win);
    TestAdvanceClock(app, 250);
    WindowCloseDialog(&cx);
    TestDraw(win);
    Entity<ExitDialog> again = EntityNew<ExitDialog>(app);
    again.Get(app)->hasMargin = false;
    WindowOpenDialog(&cx, again);
    TestDraw(win);
    layers = WindowLayersOf(win);
    utassert(layers && WindowDialogCount(&cx) == 2);
    utassert(layers->dialogs[0].closing);
    utassert(!layers->dialogs[1].closing);
    utassert(WindowHasActiveDialog(&cx));
    TestAdvanceClock(app, 260);
    TestDraw(win);
    layers = WindowLayersOf(win);
    utassert(layers && WindowDialogCount(&cx) == 1);
    utassert(!layers->dialogs[0].closing);
    utassert(WindowHasActiveDialog(&cx));
    utassert(!leaving.Get(app));
    utassert(again.Get(app));
    WindowCloseAllDialogs(&cx);
    TestAdvanceClock(app, 260);
    TestDraw(win);

    Entity<ExitDialog> lower = EntityNew<ExitDialog>(app);
    Entity<ExitDialog> upper = EntityNew<ExitDialog>(app);
    lower.Get(app)->hasMargin = false;
    upper.Get(app)->hasMargin = false;
    WindowOpenDialog(&cx, lower);
    WindowOpenDialog(&cx, upper);
    TestDraw(win);
    TestAdvanceClock(app, 250);
    WindowCloseDialog(&cx);
    TestDraw(win);
    layers = WindowLayersOf(win);
    utassert(layers && WindowDialogCount(&cx) == 2);
    utassert(WindowHasActiveDialog(&cx));
    utassert(!layers->dialogs[0].closing);
    utassert(layers->dialogs[1].closing);
    TestAdvanceClock(app, 260);
    TestDraw(win);
    layers = WindowLayersOf(win);
    utassert(layers && WindowDialogCount(&cx) == 1);
    utassert(WindowHasActiveDialog(&cx));
    utassert(lower.Get(app));
    utassert(!upper.Get(app));
    WindowCloseAllDialogs(&cx);
    TestAdvanceClock(app, 260);
    TestDraw(win);

    page.Get(app)->clicks = 0;
    Entity<ExitDialog> covered = EntityNew<ExitDialog>(app);
    covered.Get(app)->marginTop = 300;
    covered.Get(app)->overlayClosable = false;
    WindowOpenDialog(&cx, covered);
    TestDraw(win);
    TestAdvanceClock(app, 250);
    TestSimulateClick(win, {100, 60});
    utassert(page.Get(app)->clicks == 0);
    WindowCloseDialog(&cx);
    TestDraw(win);
    TestSimulateClick(win, {100, 60});
    utassert(page.Get(app)->clicks == 1);
    WindowCloseAllDialogs(&cx);
    TestAdvanceClock(app, 260);
    TestDraw(win);

    Entity<ExitDialog> form = EntityNew<ExitDialog>(app);
    form.Get(app)->hasMargin = false;
    form.Get(app)->withButton = true;
    WindowOpenDialog(&cx, form);
    TestDraw(win);
    TestAdvanceClock(app, 250);
    Point button = {};
    utassert(HitCenter(win, 4242, &button));
    TestSimulateClick(win, button);
    utassert(form.Get(app)->buttonClicks == 1);
    WindowCloseDialog(&cx);
    TestDraw(win);
    utassert(HitCenter(win, 4242, &button));
    TestSimulateClick(win, button);
    utassert(form.Get(app)->buttonClicks == 1);
    WindowCloseAllDialogs(&cx);
    TestAdvanceClock(app, 260);

    // Reopening the view that is still leaving restarts it instead of
    // silently doing nothing.
    Entity<ExitDialog> restarted = EntityNew<ExitDialog>(app);
    restarted.Get(app)->hasMargin = false;
    WindowOpenDialog(&cx, restarted);
    TestDraw(win);
    TestAdvanceClock(app, 250);
    WindowCloseDialog(&cx);
    TestDraw(win);
    utassert(!WindowHasActiveDialog(&cx));
    WindowOpenDialog(&cx, restarted);
    layers = WindowLayersOf(win);
    utassert(layers && WindowDialogCount(&cx) == 1);
    utassert(!layers->dialogs[0].closing);
    utassert(WindowHasActiveDialog(&cx));
    TestDraw(win);
    TestAdvanceClock(app, 260);
    TestDraw(win);
    utassert(WindowDialogCount(&cx) == 1);
    utassert(restarted.Get(app));
    WindowCloseAllDialogs(&cx);
    TestAdvanceClock(app, 260);
    TestDraw(win);
    utassert(WindowDialogCount(&cx) == 0);

    // A closing layer whose view no longer renders a Dialog has no exit to
    // play, so the layer drops it rather than keeping it mounted forever.
    Entity<ExitDialog> vanished = EntityNew<ExitDialog>(app);
    vanished.Get(app)->hasMargin = false;
    WindowOpenDialog(&cx, vanished);
    TestDraw(win);
    TestAdvanceClock(app, 250);
    WindowCloseDialog(&cx);
    utassert(WindowDialogCount(&cx) == 1);
    vanished.Get(app)->renderNothing = true;
    TestDraw(win);
    utassert(WindowDialogCount(&cx) == 0);
    utassert(!vanished.Get(app));

    MotionResetReduceForTest();
    TestAppFree(app);
}

namespace {

struct DeferredDialogFocusFixture {
    App* app = TestAppNew();
    Window* win;
    Ctx cx;
    FocusHandle before;
    FocusHandle after;
    Entity<ExitDialog> dialog;

    explicit DeferredDialogFocusFixture(bool keyboard = false) {
        component::Init(app);
        MotionSetReduced(false, app);
        auto page = EntityNew<ExitPage>(app);
        before = FocusHandleNew(app);
        after = FocusHandleNew(app);
        page.Get(app)->focus = before;
        page.Get(app)->otherFocus = after;
        win = OpenExitWindow(app, page);
        cx = {app, win};
        FocusHandleFocus(win, before);
        dialog = EntityNew<ExitDialog>(app);
        dialog.Get(app)->bodyHeight = 24;
        dialog.Get(app)->listenForConfirm = keyboard;
        WindowOpenDialog(&cx, dialog);
        TestDraw(win);
        TestAdvanceClock(app, 250);
        TestDraw(win);
    }

    void DeferClose() {
        WindowDeferCloseDialog(&cx);
        AssertLeaving();
    }

    void AssertLeaving() {
        TestDraw(win);
        utassert(WindowDialogCount(&cx) == 1 && !WindowHasActiveDialog(&cx));
        utassert(!WindowFocused(win).IsValid());
    }

    ~DeferredDialogFocusFixture() { TestAppFree(app); }

    void FinishExit() {
        TestAdvanceClock(app, 251);
        TestDraw(win);
        utassert(WindowDialogCount(&cx) == 0);
    }
};

// dialog.rs a_deferred_close_restores_the_focus_it_remembered.
static void ADeferredCloseRestoresTheFocusItRemembered() {
    DeferredDialogFocusFixture fixture;
    fixture.DeferClose();
    fixture.FinishExit();
    utassert(FocusHandleIsFocused(fixture.win, fixture.before));
}

// dialog.rs a_deferred_close_keeps_a_focus_moved_during_the_exit.
static void ADeferredCloseKeepsAFocusMovedDuringTheExit() {
    DeferredDialogFocusFixture fixture;
    fixture.DeferClose();
    FocusHandleFocus(fixture.win, fixture.after);
    TestDraw(fixture.win);
    fixture.FinishExit();
    utassert(FocusHandleIsFocused(fixture.win, fixture.after));
}

static void ConfirmDefersFocusOnlyWhenTheMountedDialogCloses() {
    DeferredDialogFocusFixture fixture(true);
    // The default action button lives in the content context, so Enter
    // there belongs to the button. This case is the host holding focus.
    const WindowLayers* layers = WindowLayersOf(fixture.win);
    utassert(layers && len(layers->dialogs) == 1);
    WindowSetFocusId(fixture.win, layers->dialogs[0].trapFocus);
    TestDraw(fixture.win);
    TestSimulateKeystrokes(fixture.win, "enter");
    utassert(fixture.dialog.Get(fixture.app)->confirms == 1);
    utassert(WindowHasActiveDialog(&fixture.cx));

    fixture.dialog.Get(fixture.app)->closeOnConfirm = true;
    TestSimulateKeystrokes(fixture.win, "enter");
    utassert(fixture.dialog.Get(fixture.app)->confirms == 2);
    fixture.AssertLeaving();
    FocusHandleFocus(fixture.win, fixture.after);
    fixture.FinishExit();
    utassert(FocusHandleIsFocused(fixture.win, fixture.after));
}

} // namespace

namespace {

struct RemovingModalControl {
    FocusHandle button;
    FocusHandle ancestor;
    bool show = true;
    bool sheet = false;
    bool drewFocusedAncestor = false;

    static void CloseSheet(RemovingModalControl*, Ctx* cx, const ClickEvent*) {
        WindowCloseSheet(cx);
    }

    static void CloseDialog(RemovingModalControl*, Ctx* cx, const ClickEvent*) {
        WindowCloseDialog(cx);
    }

    static El* Render(RemovingModalControl* self, Ctx* cx) {
        El* panel = Div(cx->a)->FlexCol();
        if (self->ancestor.IsValid()) {
            self->drewFocusedAncestor =
                FocusHandleIsFocused(cx->win, self->ancestor);
            panel->TrackFocus(self->ancestor)->TabStop(false);
        }
        if (self->show) {
            panel->Child(component::Button::New(cx, StrL("remove"))
                             ->Label(StrL("Delete"))
                             ->TrackFocus(self->button)
                             ->IntoEl());
        }
        if (self->sheet) {
            return component::Sheet::New(cx)
                ->Open(true)
                ->Title(StrL("Variables"))
                ->Body(panel)
                ->OnClose(Listen(cx, &RemovingModalControl::CloseSheet))
                ->IntoEl(WindowSize(cx->win));
        }
        return component::Dialog::New(cx)
            ->Open(true)
            ->Title(StrL("Editing"))
            ->OnClose(Listen(cx, &RemovingModalControl::CloseDialog))
            ->Body(panel)
            ->IntoEl(WindowSize(cx->win));
    }
};

struct LostModalFocusFixture {
    App* app = TestAppNew();
    Window* win;
    Ctx cx;
    Entity<RemovingModalControl> layer;
    RemovingModalControl* state;

    LostModalFocusFixture(bool sheet, bool animated, bool ancestor = false) {
        component::Init(app);
        MotionSetReduced(!animated, app);
        win = OpenExitWindow(app, EntityNew<ExitPage>(app));
        cx = {app, win};
        layer = EntityNew<RemovingModalControl>(app);
        state = layer.Get(app);
        state->sheet = sheet;
        state->button = FocusHandleNew(app);
        if (ancestor) state->ancestor = FocusHandleNew(app);
        if (sheet) {
            WindowOpenSheet(&cx, layer, 350);
        } else {
            WindowOpenDialog(&cx, layer);
        }
        TestDraw(win);
        FinishAnimation();
        if (sheet) {
            FocusHandleFocus(win, state->button);
            TestDraw(win);
        }
        utassert(FocusHandleIsFocused(win, state->button));
    }

    ~LostModalFocusFixture() {
        MotionResetReduceForTest();
        TestAppFree(app);
    }

    void FinishAnimation() {
        TestAdvanceClock(app, (int)component::ANIMATION_DURATION + 1);
        TestDraw(win);
    }

    void RemoveButton() {
        state->show = false;
        NotifyEntity(app, layer.id, win);
    }

    void ExpectHostFocus() {
        const WindowLayers* layers = WindowLayersOf(win);
        int hostId = state->sheet ? layers->sheet.trapFocus
                                  : layers->dialogs[0].trapFocus;
        utassert(hostId != 0 && FocusHandleIsFocused(win, FocusHandle{hostId}));
    }

    void ExpectEscapeClosesHost() {
        TestSimulateKeystrokes(win, "escape");
        if (state->sheet) {
            utassert(!WindowHasActiveSheet(&cx));
        } else {
            utassert(!WindowHasActiveDialog(&cx));
        }
    }

    void OpenConfirmation() {
        auto confirmation = EntityNew<ExitDialog>(app);
        WindowOpenDialog(&cx, confirmation);
        TestDraw(win);
        FinishAnimation();
        utassert(!FocusHandleIsFocused(win, state->button));
    }

    void CloseConfirmation() {
        WindowDeferCloseDialog(&cx);
        TestDraw(win);
        utassert(!WindowFocused(win).IsValid());
        FinishAnimation();
    }
};

// dialog.rs removing_the_focused_control_keeps_escape_working.
static void RemovingTheFocusedControlKeepsEscapeWorking() {
    LostModalFocusFixture fixture(false, false);
    fixture.RemoveButton();
    TestDraw(fixture.win);
    fixture.ExpectHostFocus();
    fixture.ExpectEscapeClosesHost();
}

// dialog.rs
// removing_the_focused_control_focuses_its_closest_remaining_ancestor.
static void RemovingTheFocusedControlFocusesItsClosestRemainingAncestor() {
    LostModalFocusFixture fixture(false, false, true);
    fixture.RemoveButton();
    TestDraw(fixture.win);
    utassert(FocusHandleIsFocused(fixture.win, fixture.state->ancestor));
    TestRunUntilParked(fixture.app);
    utassert(fixture.state->drewFocusedAncestor);
}

// dialog.rs removing_the_focused_control_in_a_sheet_keeps_escape_working.
static void RemovingTheFocusedControlInASheetKeepsEscapeWorking() {
    LostModalFocusFixture fixture(true, false);
    fixture.RemoveButton();
    TestDraw(fixture.win);
    fixture.ExpectHostFocus();
    fixture.ExpectEscapeClosesHost();
}

// dialog.rs a_deferred_close_above_a_dialog_returns_focus_to_its_trigger.
static void ADeferredCloseAboveADialogReturnsFocusToItsTrigger() {
    LostModalFocusFixture fixture(false, true);
    fixture.OpenConfirmation();
    fixture.CloseConfirmation();
    utassert(WindowHasActiveDialog(&fixture.cx));
    utassert(FocusHandleIsFocused(fixture.win, fixture.state->button));
}

// dialog.rs a_deferred_close_above_a_sheet_returns_focus_to_its_trigger.
static void ADeferredCloseAboveASheetReturnsFocusToItsTrigger() {
    LostModalFocusFixture fixture(true, true);
    fixture.OpenConfirmation();
    fixture.CloseConfirmation();
    utassert(WindowHasActiveSheet(&fixture.cx));
    utassert(FocusHandleIsFocused(fixture.win, fixture.state->button));
}

// dialog.rs a_deferred_close_that_removes_its_trigger_focuses_the_sheet.
static void ADeferredCloseThatRemovesItsTriggerFocusesTheSheet() {
    LostModalFocusFixture fixture(true, true);
    fixture.OpenConfirmation();
    fixture.RemoveButton();
    fixture.CloseConfirmation();
    fixture.ExpectHostFocus();
    fixture.ExpectEscapeClosesHost();
}

} // namespace

// dialog.rs closing_fades_the_dialog_surface. The base host paints the popup
// in a deferred pass, so the fade has to be on the surface itself.
static void AClosingDialogDoesNotDisplaceItsReplacement() {
    for (float bodyHeight : {40.f, 1000.f}) {
        App* app = TestAppNew();
        component::Init(app);
        MotionSetReduced(false, app);
        auto page = EntityNew<ExitPage>(app);
        FocusHandle background = FocusHandleNew(app);
        page.Get(app)->focus = background;
        Window* win = OpenExitWindow(app, page);
        FocusHandleFocus(win, background);
        Ctx cx = {app, win, nullptr, {}};
        auto first = EntityNew<ExitDialog>(app);
        WindowOpenDialog(&cx, first);
        TestDraw(win);
        TestAdvanceClock(app, 250);
        WindowDeferCloseDialog(&cx);
        TestDraw(win);

        auto next = EntityNew<ExitDialog>(app);
        auto* second = next.Get(app);
        second->bodyHeight = bodyHeight;
        second->hasMargin = false;
        second->entrance = component::DialogEntrance::None;
        WindowOpenDialog(&cx, next);
        TestDraw(win);
        TestRunUntilParked(app);
        utassert(WindowDialogCount(&cx) == 2);
        WindowLayers* layers = WindowLayersOf(win);
        utassert(WindowFocusWithin(win, layers->dialogs[1].trapFocus));
        Bounds duringExit = second->surface;
        utassert(duringExit.w > 0 && duringExit.h > 0);
        TestAdvanceClock(app, 260);
        TestDraw(win);
        TestDraw(win);
        utassert(WindowDialogCount(&cx) == 1);
        utassert(WindowFocusWithin(win, layers->dialogs[0].trapFocus));
        utassert(!first.Get(app));
        utassertnear(second->surface.x, duringExit.x);
        utassertnear(second->surface.y, duringExit.y);
        utassertnear(second->surface.w, duringExit.w);
        utassertnear(second->surface.h, duringExit.h);
        WindowCloseDialog(&cx);
        utassert(FocusHandleIsFocused(win, background));
        TestAppFree(app);
    }
}

static void ClosingFadesTheDialogSurface() {
    App app;
    component::Init(&app);
    MotionSetReduced(false);
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    component::DialogMount mount;
    mount.bound = true;
    mount.id = 7;
    mount.showOverlay = true;
    mount.topmost = true;
    win->frameNow = 1;
    component::DialogBindMount(&mount);
    El* entering = component::Dialog::New(&cx)
                       ->Open(true)
                       ->Title(StrL("Fading"))
                       ->MarginTop(300)
                       ->Entrance(component::DialogEntrance::Fade)
                       ->IntoEl(WinSize{1000, 800});
    component::DialogBindMount(nullptr);
    El* panel = DialogPanel(entering);
    utassert(panel && panel->style.opacity < 1.f);

    win->frameNow = 1.2;
    mount = {};
    mount.bound = true;
    mount.id = 7;
    mount.showOverlay = true;
    mount.topmost = true;
    component::DialogBindMount(&mount);
    El* open = component::Dialog::New(&cx)
                   ->Open(true)
                   ->Title(StrL("Fading"))
                   ->MarginTop(300)
                   ->Entrance(component::DialogEntrance::Fade)
                   ->IntoEl(WinSize{1000, 800});
    component::DialogBindMount(nullptr);
    panel = DialogPanel(open);
    utassert(panel && fabsf(panel->style.opacity - 1.f) <= 0.001f);

    mount.closing = true;
    mount.topmost = false;
    win->frameNow = 1.2;
    component::DialogBindMount(&mount);
    El* leaving = component::Dialog::New(&cx)
                      ->Open(true)
                      ->Title(StrL("Fading"))
                      ->MarginTop(300)
                      ->Entrance(component::DialogEntrance::Fade)
                      ->IntoEl(WinSize{1000, 800});
    component::DialogBindMount(nullptr);
    panel = DialogPanel(leaving);
    utassert(panel && fabsf(panel->style.opacity - 1.f) <= 0.001f);
    utassert(!mount.unmount);

    win->frameNow = 1.29;
    component::DialogBindMount(&mount);
    El* mid = component::Dialog::New(&cx)
                  ->Open(true)
                  ->Title(StrL("Fading"))
                  ->MarginTop(300)
                  ->Entrance(component::DialogEntrance::Fade)
                  ->IntoEl(WinSize{1000, 800});
    component::DialogBindMount(nullptr);
    panel = DialogPanel(mid);
    utassert(panel && panel->style.opacity > 0.f && panel->style.opacity < 1.f);

    MotionResetReduceForTest();
    WindowKeyedFree(win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(arena);
    delete win;
}

struct DialogFadePaint {
    int backdropAlpha = 0;
    int surfaceAlpha = 0;

    static void Visit(DialogFadePaint* self, const scene::PaintedShape& shape) {
        int alpha = shape.color.a;
        if (alpha < 255 && shape.visible.Contains({5, 5})) {
            self->backdropAlpha = std::max(self->backdropAlpha, alpha);
        }
        if (shape.color.r == kDialogFadeProbeColor.r &&
            shape.color.g == kDialogFadeProbeColor.g &&
            shape.color.b == kDialogFadeProbeColor.b) {
            self->surfaceAlpha = std::max(self->surfaceAlpha, alpha);
        }
    }
};

// dialog.rs: the_backdrop_fades_in_with_the_surface.
static void TheBackdropFadesInWithTheSurface() {
    const component::DialogEntrance entrances[] = {
        component::DialogEntrance::SlideDown, component::DialogEntrance::Fade,
        component::DialogEntrance::FadeSlide};
    for (component::DialogEntrance entrance : entrances) {
        App* app = TestAppNew();
        component::Init(app);
        MotionSetReduced(false, app);
        Window* win = OpenExitWindow(app, EntityNew<ExitPage>(app));
        auto dialog = EntityNew<ExitDialog>(app);
        dialog.Get(app)->entrance = entrance;
        dialog.Get(app)->tintSurface = true;
        Ctx cx = {app, win, nullptr, {}};
        WindowOpenDialog(&cx, dialog);
        TestDraw(win);
        TestAdvanceClock(app, 20);
        scene::FrameBegin(&win->paint);
        TestDraw(win);
        scene::FrameEnd(&win->paint, nullptr);
        DialogFadePaint paint;
        scene::VisitPaintedShapes(&win->paint,
                                  MkFunc1(&DialogFadePaint::Visit, &paint));
        const Theme& theme = ThemeNow(app);
        float expected =
            theme.tokens.overlay.color.a * (paint.surfaceAlpha / 255.f);
        utassert(paint.surfaceAlpha > 0 && paint.surfaceAlpha < 242);
        utassert(fabsf(paint.backdropAlpha - expected) < 1.5f);
        TestAppFree(app);
    }
}

static const AccessibilityNode* FindDialogNode(Window* win,
                                               AccessibilityRole role) {
    for (const AccessibilityNode& node : win->accessibility) {
        if (node.info.role == role) return &node;
    }
    return nullptr;
}

// dialog.rs a_dialog_takes_an_accessible_name.
static void ADialogTakesAnAccessibleName() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    El* host = Dialog::New(&cx)
                   ->AccessibilityLabel(StrL("Discard draft?"))
                   ->Popup(Div(a)->W(10)->H(10))
                   ->IntoEl();
    IdsCollect(host);
    AccessibilityCollect(host, &win->accessibility);
    const AccessibilityNode* dialog =
        FindDialogNode(win, AccessibilityRole::Dialog);
    utassert(dialog != nullptr);
    if (dialog) {
        utassert(StrEq(dialog->info.label, StrL("Discard draft?")));
    }
    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

struct NamedDialog {
    bool alert = false;

    static El* Render(NamedDialog* self, Ctx* cx) {
        WinSize size = WindowSize(cx->win);
        if (self->alert) {
            return component::AlertDialog::New(cx)
                ->Open(true)
                ->Entrance(component::DialogEntrance::None)
                ->Title(StrL("Replace existing file?"))
                ->Description(StrL("A file named report.csv already exists."))
                ->IntoEl(size);
        }
        return component::Dialog::New(cx)
            ->Open(true)
            ->Entrance(component::DialogEntrance::None)
            ->Title(StrL("Rename file"))
            ->Body(TextEl(cx->a, StrL("Enter a new name for report.csv.")))
            ->IntoEl(size);
    }
};

// crates/component/src/dialog/dialog.rs a_dialog_is_named_by_its_title.
static void ADialogIsNamedByItsTitle() {
    App* app = TestAppNew();
    component::Init(app);
    Window* win = OpenExitWindow(app, EntityNew<ExitPage>(app));
    Ctx cx{app, win};
    WindowOpenDialog(&cx, EntityNew<NamedDialog>(app));
    TestDraw(win);
    const auto* dialog = FindDialogNode(win, AccessibilityRole::Dialog);
    utassert(dialog && dialog->info.modal);
    auto alert = EntityNew<NamedDialog>(app);
    alert.Get(app)->alert = true;
    WindowOpenAlertDialog(&cx, alert);
    TestRunUntilParked(app);
    TestDraw(win);
    TestDraw(win);
    dialog = FindDialogNode(win, AccessibilityRole::Dialog);
    const auto* top = FindDialogNode(win, AccessibilityRole::AlertDialog);
    utassert(dialog && StrEq(dialog->info.label, "Rename file") &&
             !dialog->info.description.s && !dialog->info.modal);
    utassert(top && StrEq(top->info.label, "Replace existing file?") &&
             StrEq(top->info.description,
                   "A file named report.csv already exists.") &&
             top->info.modal);
#if GPUI_OS_WINDOWS
    utassert(dialog && AccessibilityWinSmokeTest(win, dialog->id));
    utassert(top && AccessibilityWinSmokeTest(win, top->id));
#endif
    WindowCloseDialog(&cx);
    TestDraw(win);
    dialog = FindDialogNode(win, AccessibilityRole::Dialog);
    utassert(dialog && dialog->info.modal);
    utassert(!FindDialogNode(win, AccessibilityRole::AlertDialog));
    TestAppFree(app);
}

// crates/component/src/dialog/dialog.rs only_plain_text_names_a_dialog.
static void OnlyPlainTextNamesADialog() {
    App* app = TestAppNew();
    component::Init(app);
    Window* win = OpenExitWindow(app, EntityNew<ExitPage>(app));
    Ctx cx{app, win, win->frameArena};
    El* composed = component::DialogTitle::New(&cx)
                       ->Child(TextEl(cx.a, StrL("Title")))
                       ->IntoEl();
    El* host = component::Dialog::New(&cx)
                   ->Open(true)
                   ->Surface(composed)
                   ->IntoEl(WindowSize(win));
    AccessibilityCollect(host, &win->accessibility);
    const auto* dialog = FindDialogNode(win, AccessibilityRole::Dialog);
    utassert(dialog && !dialog->info.label.s);
    host = component::Dialog::New(&cx)
               ->Open(true)
               ->Title(StrL("Title"))
               ->IntoEl(WindowSize(win));
    AccessibilityCollect(host, &win->accessibility);
    dialog = FindDialogNode(win, AccessibilityRole::Dialog);
    utassert(dialog && StrEq(dialog->info.label, "Title"));
    TestAppFree(app);
}

static void TheThemedDialogStaysInsideTheVisibleWindowFrame() {
    App app = {};
    ThemeSet(&app, ThemeMode::Light);
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    win->opts.clientTitleBar = true;
    win->clientInset = 20;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    Edges pad = component::WindowPaddings(win);
    const float width = 480;
    const float height = 360;
    El* roots[] = {
        component::Dialog::New(&cx)->Open(true)->IntoEl({width, height}),
        component::AlertDialog::New(&cx)->Open(true)->IntoEl({width, height}),
    };
    for (El* host : roots) {
        LayoutDialogHost(&app, win, arena, host, width, height);
        const El* backdrop = host->first;
        utassertnear(host->x, pad.left);
        utassertnear(host->y, pad.top);
        utassertnear(host->w, width - pad.left - pad.right);
        utassertnear(host->h, height - pad.top - pad.bottom);
        utassert(backdrop);
        if (backdrop) {
            utassertnear(backdrop->x, host->x);
            utassertnear(backdrop->y, host->y);
            utassertnear(backdrop->w, host->w);
            utassertnear(backdrop->h, host->h);
        }
    }
    WindowKeyedFree(win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(arena);
    delete win;
}

// alert_dialog.rs default_width_is_the_dialog_default. The surface is
// Dialog's 448 DIP width; only width() replaces it.
static void DefaultWidthIsTheDialogDefault() {
    App app;
    component::Init(&app);
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    El* host = component::AlertDialog::New(&cx)
                   ->Open(true)
                   ->Title(StrL("Unsaved changes"))
                   ->Description(StrL("Discard the draft?"))
                   ->Confirm()
                   ->IntoEl(WinSize{800, 600});
    El* popup = host ? host->last : nullptr;
    El* placed = popup ? popup->first : nullptr;
    El* panel = placed ? placed->first : nullptr;
    utassert(panel);
    if (panel) utassertnear(panel->style.width, 448.f);
    WindowKeyedFree(win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(arena);
    delete win;
}

struct AlertOutsideFocus {
    int ok = 0;
    int cancel = 0;
    FocusHandle outside = {};
    Bounds action = {};
    Bounds cancelBounds = {};

    static void OnOk(AlertOutsideFocus* self, Ctx*, const ClickEvent*) {
        self->ok++;
    }
    static void OnCancel(AlertOutsideFocus* self, Ctx*, const ClickEvent*) {
        self->cancel++;
    }
    static El* Render(AlertOutsideFocus* self, Ctx* cx) {
        if (!self->outside.IsValid()) {
            self->outside = FocusHandleNew(cx);
        }
        El* action = AlertDialogAction::New(cx)->W(80)->H(30);
        El* cancel = AlertDialogCancel::New(cx)->W(80)->H(30);
        action->BoundsOut(&self->action);
        cancel->BoundsOut(&self->cancelBounds);
        El* popup =
            Div(cx->a)->W(300)->H(200)->FlexRow()->Child(action)->Child(cancel);
        DialogBindKeys(cx, popup, StrL("alert-outside"), Listen(cx, &OnCancel),
                       Listen(cx, &OnOk), {});
        El* dialog = AlertDialog::New(cx)->Popup(popup)->IntoEl();
        El* outside =
            Div(cx->a)->Absolute()->Left(0)->Top(0)->W(10)->H(10)->TrackFocus(
                self->outside);
        return Div(cx->a)->SizeFull()->Child(outside)->Child(dialog);
    }
};

// alert_dialog.rs parts_reach_the_alert_dialog_when_focus_is_outside.
static void PartsReachTheAlertDialogWhenFocusIsOutside() {
    App* app = TestAppNew();
    auto entity = EntityNew<AlertOutsideFocus>(app);
    Window* win = TestWindowOpen(app, entity, 800, 600);
    TestDraw(win);
    TestDraw(win);
    auto* view = entity.Get(app);
    FocusHandleFocus(win, view->outside);
    utassert(WindowFocused(win).id == view->outside.id);
    TestSimulateClick(win, {view->action.x + 4, view->action.y + 4});
    utassert(view->ok == 1 && view->cancel == 0);
    TestSimulateClick(win,
                      {view->cancelBounds.x + 4, view->cancelBounds.y + 4});
    utassert(view->ok == 1 && view->cancel == 1);
    TestAppFree(app);
}

// crates/base/src/dialog.rs a_trigger_opens_from_the_keyboard.
struct TriggerHarness {
    FocusHandle focus = {};
    DialogHandle handle = {};
    bool alertTrigger = false;
    int clicks = 0;
    int opens = 0;

    static void OnClick(TriggerHarness* self, Ctx*, const ClickEvent*) {
        self->clicks++;
    }
    static void OnOpen(TriggerHarness* self, Ctx*, const MouseDownEvent*) {
        self->opens++;
    }
    static El* Render(TriggerHarness* self, Ctx* cx) {
        El* button = component::Button::New(cx, StrL("trigger"))
                         ->Label(StrL("Open"))
                         ->TrackFocus(self->focus)
                         ->OnClick(Listen(cx, &OnClick))
                         ->IntoEl();
        Listener open = Listen(cx, &OnOpen);
        El* trigger = self->alertTrigger
                          ? AlertDialogTrigger::New(cx, open, self->handle)
                          : DialogTrigger::New(cx, open, self->handle);
        return trigger->Child(button);
    }
};

static void PressKeyFor(Window* win, int key, bool held, bool ctrl = false) {
    KeyDownFlags flags;
    flags.held = held;
    WindowKeyDown(win, key, false, ctrl, false, false, false, flags);
}

static void ATriggerOpensFromTheKeyboard() {
    for (bool alertTrigger : {false, true}) {
        for (int key : {KeyReturn, KeySpace}) {
            App* app = TestAppNew();
            component::Init(app);
            auto entity = EntityNew<TriggerHarness>(app);
            auto* view = entity.Get(app);
            Ctx make = {app, nullptr};
            view->focus = FocusHandleNew(app);
            view->handle = DialogHandle::New(&make);
            view->alertTrigger = alertTrigger;
            Window* win = TestWindowOpen(app, entity, 400, 300);
            FocusHandleFocus(win, view->focus);
            TestDraw(win);
            auto isOpen = [&] { return view->handle.IsOpen(app); };
            TestSimulateKeystrokes(win, "a");
            utassert(!isOpen());
            // A release without a press.
            WindowKeyUp(win, key, false, false, false);
            utassert(!isOpen());
            // Leave shortcuts to the application.
            PressKeyFor(win, key, false, true);
            WindowKeyUp(win, key, false, true, false);
            utassert(!isOpen());
            // A blur cancels the press.
            PressKeyFor(win, key, false);
            WindowSetFocusId(win, 0);
            TestDraw(win);
            FocusHandleFocus(win, view->focus);
            TestDraw(win);
            WindowKeyUp(win, key, false, false, false);
            utassert(!isOpen());
            // Wait for the release.
            PressKeyFor(win, key, false);
            utassert(!isOpen());
            TestDraw(win);
            WindowKeyUp(win, key, false, false, false);
            utassert(isOpen());
            // The button also receives the click.
            utassert(view->clicks == 1 && view->opens == 1);
            TestAppFree(app);
        }
    }
}

// crates/base/src/dialog.rs
// holding_enter_on_a_trigger_does_not_confirm_the_alert.
struct TriggeredAlert {
    FocusHandle trigger = {};
    DialogHandle handle = {};
    int confirmed = 0;

    static void OnOk(TriggeredAlert* self, Ctx*, const ClickEvent*) {
        self->confirmed++;
    }
    static El* Render(TriggeredAlert* self, Ctx* cx) {
        El* button = component::Button::New(cx, StrL("delete"))
                         ->Label(StrL("Delete"))
                         ->TrackFocus(self->trigger)
                         ->IntoEl();
        El* page = Div(cx->a)->SizeFull()->Child(
            AlertDialogTrigger::New(cx, {}, self->handle)->Child(button));
        if (self->handle.IsOpen(cx->app)) {
            El* popup = Div(cx->a)->W(200)->H(100);
            DialogBindKeys(cx, popup, StrL("triggered-alert"), {},
                           Listen(cx, &OnOk), {});
            page->Child(AlertDialog::New(cx)
                            ->Handle(self->handle)
                            ->Popup(popup)
                            ->IntoEl());
        }
        return page;
    }
};

static void HoldingEnterOnATriggerDoesNotConfirmTheAlert() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<TriggeredAlert>(app);
    auto* view = entity.Get(app);
    Ctx make = {app, nullptr};
    view->trigger = FocusHandleNew(app);
    view->handle = DialogHandle::New(&make);
    Window* win = TestWindowOpen(app, entity, 400, 300);
    auto focusVisible = [&] {
        TestDraw(win);
        WindowSetFocusId(win, view->handle.IsOpen(app)
                                  ? HashClickId(StrL("triggered-alert"))
                                  : view->trigger.id);
        TestDraw(win);
    };
    focusVisible();
    PressKeyFor(win, KeyReturn, false);
    for (int i = 0; i < 3; i++) {
        focusVisible();
        PressKeyFor(win, KeyReturn, true);
    }
    utassert(view->confirmed == 0 && !view->handle.IsOpen(app));
    WindowKeyUp(win, KeyReturn, false, false, false);
    utassert(view->handle.IsOpen(app) && view->confirmed == 0);
    focusVisible();
    // A fresh Enter confirms the alert.
    PressKeyFor(win, KeyReturn, false);
    utassert(view->confirmed == 1);
    TestAppFree(app);
}

static const El* FindDialogSurface(const El* e) {
    if (!e) {
        return nullptr;
    }
    if (e->id.s && StrEq(e->id, StrL("surface"))) {
        return e;
    }
    for (const El* c = e->first; c; c = c->next) {
        if (const El* hit = FindDialogSurface(c)) {
            return hit;
        }
    }
    return nullptr;
}

// dialog_shadow_respects_the_callers_style: None keeps the two default
// layers, an empty list clears them, and a caller layer is stored as given.
static void DialogShadowRespectsTheCallersStyle() {
    App app = {};
    ThemeSet(&app, ThemeMode::Light);
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    WinSize size = {480, 360};

    El* plain = component::Dialog::New(&cx)->Open(true)->IntoEl(size);
    const El* surface = FindDialogSurface(plain);
    utassert(surface && surface->style.shadowCount == 2);
    if (surface && surface->style.shadowCount == 2) {
        utassertnear(surface->style.shadows[0].blur, 25.f);
        utassertnear(surface->style.shadows[1].blur, 10.f);
    }

    El* cleared = component::Dialog::New(&cx)
                      ->Open(true)
                      ->Shadow(nullptr, 0)
                      ->IntoEl(size);
    surface = FindDialogSurface(cleared);
    utassert(surface && surface->style.shadowCount == 0);

    BoxShadow custom = {};
    custom.blur = 7;
    El* styled = component::Dialog::New(&cx)
                     ->Open(true)
                     ->Shadow(&custom, 1)
                     ->IntoEl(size);
    surface = FindDialogSurface(styled);
    utassert(surface && surface->style.shadowCount == 1);
    if (surface && surface->style.shadowCount == 1) {
        utassertnear(surface->style.shadows[0].blur, 7.f);
    }

    ArenaDelete(arena);
    delete win;
}

struct IdentityDialog {
    int layer = -1;
    int z = -1;
    int paintLayer = -1;

    static El* Render(IdentityDialog* self, Ctx* cx) {
        component::Dialog* dialog =
            component::Dialog::New(cx)
                ->Open(true)
                ->Title(StrL("Layer"))
                ->Entrance(component::DialogEntrance::None);
        El* host = dialog->IntoEl(WindowSize(cx->win));
        self->layer = dialog->layerIx;
        self->z = host->style.zIndex;
        self->paintLayer = host->style.deferredLayer;
        return host;
    }
};

// root.rs: a dialog keeps its host id when one under it closes. Its paint
// layer stays above window popups and below notifications, however many
// are open. The z-index within a layer stays 10; the stack slot is the
// layer.
static void DialogIdentitySurvivesALowerCloseAndStaysUnderPopups() {
    App* app = TestAppNew();
    component::Init(app);
    MotionSetReduced(true);
    Entity<ExitPage> page = EntityNew<ExitPage>(app);
    Window* win = OpenExitWindow(app, page);
    Ctx cx = {app, win, nullptr, {}};

    for (int i = 0; i < 4; i++) {
        Entity<IdentityDialog> gone = EntityNew<IdentityDialog>(app);
        WindowOpenDialog(&cx, gone);
        TestDraw(win);
        WindowCloseDialog(&cx);
        utassert(WindowDialogCount(&cx) == 0);
    }
    Entity<IdentityDialog> fresh = EntityNew<IdentityDialog>(app);
    WindowOpenDialog(&cx, fresh);
    TestDraw(win);
    utassert(fresh.Get(app)->z == 10);
    utassert(fresh.Get(app)->paintLayer == kPaintLayerDialog);
    utassert(fresh.Get(app)->paintLayer > kPaintLayerPopup);
    utassert(fresh.Get(app)->paintLayer < kPaintLayerNotification);
    WindowCloseDialog(&cx);
    utassert(WindowDialogCount(&cx) == 0);

    Entity<IdentityDialog> lower = EntityNew<IdentityDialog>(app);
    Entity<IdentityDialog> upper = EntityNew<IdentityDialog>(app);
    DialogId lowerId = WindowOpenDialog(&cx, lower);
    WindowOpenDialog(&cx, upper);
    TestDraw(win);
    WindowLayers* layers = WindowLayersOf(win);
    utassert(layers && len(layers->dialogs) == 2);
    int upperLayer = upper.Get(app)->layer;
    int upperTrap = layers->dialogs[1].trapFocus;
    uint32_t upperStable = layers->dialogs[1].id;
    utassert(upperLayer == (int)upperStable);
    utassert(upper.Get(app)->z == 10);
    utassert(lower.Get(app)->z == 10);
    utassert(upper.Get(app)->paintLayer == kPaintLayerDialog + 1);
    utassert(lower.Get(app)->paintLayer == kPaintLayerDialog);
    WindowCloseDialogById(&cx, lowerId);
    TestDraw(win);
    layers = WindowLayersOf(win);
    utassert(layers && WindowDialogCount(&cx) == 1);
    utassert(layers->dialogs[0].id == upperStable);
    utassert(layers->dialogs[0].trapFocus == upperTrap);
    utassert(upper.Get(app)->layer == upperLayer);
    utassert(upper.Get(app)->z == 10);
    utassert(upper.Get(app)->paintLayer == kPaintLayerDialog);
    WindowCloseDialog(&cx);

    for (int i = 0; i < 90; i++) {
        WindowOpenDialog(&cx, EntityNew<IdentityDialog>(app));
    }
    TestDraw(win);
    layers = WindowLayersOf(win);
    utassert(layers && len(layers->dialogs) == 90);
    IdentityDialog* bottom = Entity<IdentityDialog>{layers->dialogs[0].view}
                                 .Get(app);
    IdentityDialog* top = Entity<IdentityDialog>{layers->dialogs[89].view}
                              .Get(app);
    utassert(bottom && top);
    utassert(bottom->z == 10);
    utassert(top->z == 10);
    utassert(bottom->paintLayer == kPaintLayerDialog);
    utassert(top->paintLayer == kPaintLayerDialog + 89);
    utassert(top->paintLayer < kPaintLayerNotification);

    WindowCloseAllDialogs(&cx);
    TestAppFree(app);
}

void TestDialog() {
    TheThemedDialogStaysInsideTheVisibleWindowFrame();
    TestSuite("dialog");
    DialogShadowRespectsTheCallersStyle();
    ADialogTakesAnAccessibleName();
    ADialogIsNamedByItsTitle();
    OnlyPlainTextNamesADialog();
    OpeningFocusesTheFirstInput();
    FocusRingIsNotClippedByTheBody();
    EnterActivatesAFocusedButtonInsteadOfConfirming();
    EnterOnAFocusedElementThatIgnoresItConfirms();
    EnterConfirmsWhenTheHostHoldsFocus();
    EnterInAFocusedInputConfirmsTheDialog();
    OpeningFocusesTheFirstButton();
    TheButtonFocusedOnOpeningShowsItsRingOnlyAfterTab();
    OpeningKeepsFocusTheApplicationChose();
    OpeningWithoutControlsKeepsTheDialogFocused();
    ClosingRestoresFocusAfterInitialFocus();
    EnterConfirmsAnAlertWithAPrimaryOkButton();
    EnterOnTheCancelButtonReachedWithTabCancels();
    EnterCancelsAnAlertWithADangerOkButton();
    OpeningAConfirmAlertFocusesAControlInItsBodyFirst();
    ReleasingTheEnterThatOpenedAnAlertDoesNotConfirm();
    HoldingTheEnterThatOpenedAnAlertDoesNotConfirm();
    EnterBeforeTheFirstFrameDoesNotConfirm();
    ChangingTheOkVariantKeepsTheFocusedButton();
    EnterConfirmsAnAlertWithACheckboxInItsFooter();
    EnterRunsThePlainPrimaryButtonOfAFooter();
    KeysOnAWrappedFooterButtonRunItsWrapper();
    AFooterWithoutAnAvailablePrimaryActionFocusesItsFirstControl();
    AControlInTheBodyTakesFocusBeforeACustomFooter();
    HoldingTheEnterThatOpenedAnAlertDoesNotRunItsFooterAction();
    AFooterInTheContentFocusesItsPrimaryButton();
    MovingFocusDuringAPressCancelsIt();
    ADisabledFooterButtonThatKeepsFocusDoesNotConfirm();
    EnterRunsTheActionOfAPrimarySplitButton();
    APrimaryPopupTriggerIsNotTheDefaultAction();
    ButtonPropsMergeWithWhatTheDialogAlreadyCarries();
    CloseTriggerSuppliesAnAccessibleButtonThatActivatesOnce();
    OversizedDialogsAreClampedToTheViewport();
    ADialogCappedByMaxWidthStaysCentered();
    DefaultWidthIsTheDialogDefault();
    TheBackdropFillsTheHost();
    ThePopupIsCenteredAndKeepsPressesOffTheBackdrop();
    EscapeCancelsAndEnterConfirms();
    TheActionsRunTheSameHandlersTheButtonsDo();
    DialogControlsRouteFromTheirOwnDialogWhenFocusWasStolen();
    KeyboardOffRemovesTheBindings();
    ABackdropPressDismissesOnlyWhenAllFourHold();
    ASharedHandleControlsTriggersAndHosts();
    ThemedPartsAndAlertDefaultsMatchTheSource();
    margin_top_moves_the_alert_surface_off_the_default_offset();
    centered_seats_the_alert_surface_in_the_middle();
    DialogEntrancesFollowTheResolvedSurface();
    ClosingPlaysTheEntranceBackOut();
    DialogIdentitySurvivesALowerCloseAndStaysUnderPopups();
    ADeferredCloseRestoresTheFocusItRemembered();
    ADeferredCloseKeepsAFocusMovedDuringTheExit();
    ConfirmDefersFocusOnlyWhenTheMountedDialogCloses();
    RemovingTheFocusedControlKeepsEscapeWorking();
    RemovingTheFocusedControlFocusesItsClosestRemainingAncestor();
    RemovingTheFocusedControlInASheetKeepsEscapeWorking();
    ADeferredCloseAboveADialogReturnsFocusToItsTrigger();
    ADeferredCloseAboveASheetReturnsFocusToItsTrigger();
    ADeferredCloseThatRemovesItsTriggerFocusesTheSheet();
    AClosingDialogDoesNotDisplaceItsReplacement();
    ClosingFadesTheDialogSurface();
    TheBackdropFadesInWithTheSurface();
    PartsReachTheAlertDialogWhenFocusIsOutside();
    ATriggerOpensFromTheKeyboard();
    HoldingEnterOnATriggerDoesNotConfirmTheAlert();
}
