#include "ui/window_ext.h"
#include "ui/dialog.h"
#include "ui/root.h"

namespace gpui {

WindowLayers::~WindowLayers() {
    if (app) {
        for (int i = 0; i < len(dialogs); i++) {
            EntityDrop(app, dialogs[i].view);
        }
        if (hasSheet) {
            EntityDrop(app, sheet.view);
        }
        if (notifications.IsValid()) {
            EntityDrop(app, notifications.id);
        }
    }
    if (win) {
        component::NotificationSystemDismissAll(win);
    }
    VecReset(dialogs);
}

WindowLayers* WindowLayersOf(Window* win) {
    // `window.root::<Root>()??.read(cx).plugin::<WindowState>()`.
    Root* root = Root::Read(win);
    if (!root) {
        return nullptr;
    }
    return (WindowLayers*)root->Plugin(&component::kWindowStatePlugin);
}

// WindowState::update / read: `Self::entity(window, cx).expect(ROOT_MISSING)`.
static WindowLayers* LayersOf(Ctx* cx) {
    WindowLayers* layers = cx ? WindowLayersOf(cx->win) : nullptr;
    if (!layers) {
        Panic(
            "component window state is missing; call component::Init "
            "before KitOpenWindow");
    }
    return layers;
}

// ─── dialogs ─────────────────────────────────────────────────────────────

static FocusHandle TakePendingDialogFocus(WindowLayers* layers, Window* win) {
    FocusHandle pending = layers->pendingDialogFocus;
    if (layers->dialogFocusTimer) {
        WindowCancelTimer(win, layers->dialogFocusTimer);
        layers->dialogFocusTimer = 0;
    }
    layers->pendingDialogFocus = {};
    return pending;
}

static void RecordDialogFocus(WindowLayers* layers, WindowLayer* layer,
                              Window* win) {
    layer->focusOnOpen = WindowFocused(win);
    FocusHandle pending = TakePendingDialogFocus(layers, win);
    layer->previousFocus = pending.IsValid() ? pending : layer->focusOnOpen;
}

DialogId DialogIdOf(const WindowLayers* layers, uint32_t id) {
    DialogId out;
    out.window = layers->windowId;
    out.value = id;
    return out;
}

DialogId WindowOpenDialog(Ctx* cx, EntityId view, bool overlay) {
    WindowLayers* l = LayersOf(cx);
    if (!l || !EntityGet(cx->app, view)) {
        return {};
    }
    // Opening the same dialog twice raises the one already up rather than
    // stacking a second copy of it. One still playing its exit is reopened:
    // the presence clock keyed by its id plays the entrance again from
    // wherever the exit had reached.
    for (int i = 0; i < len(l->dialogs); i++) {
        if (l->dialogs[i].view != view) {
            continue;
        }
        DialogId id = DialogIdOf(l, l->dialogs[i].id);
        if (l->dialogs[i].closing) {
            l->dialogs[i].closing = false;
            l->dialogs[i].deferFocusRestore = false;
            l->dialogs[i].initialFocusPending = true;
            RecordDialogFocus(l, &l->dialogs[i], cx->win);
            Notify(cx);
        }
        return id;
    }
    if (l->nextDialogId == UINT32_MAX || len(l->dialogs) == INT32_MAX ||
        !VecReserve(l->dialogs, len(l->dialogs) + 1)) {
        return {};
    }
    WindowLayer layer;
    layer.view = view;
    layer.overlay = overlay;
    layer.id = l->nextDialogId++;
    layer.cancelFocus = FocusHandleNew(cx);
    layer.okFocus = FocusHandleNew(cx);
    layer.footerStart = FocusHandleNew(cx);
    layer.defaultAction = FocusHandleNew(cx);
    RecordDialogFocus(l, &layer, cx->win);
    VecAppend(l->dialogs, layer);
    Notify(cx);
    return DialogIdOf(l, layer.id);
}

static int NewestOpenDialog(const WindowLayers* l) {
    if (!l) {
        return -1;
    }
    for (int i = len(l->dialogs) - 1; i >= 0; i--) {
        if (!l->dialogs[i].closing) {
            return i;
        }
    }
    return -1;
}

FocusHandle WindowModalFocusContainer(const WindowLayers* layers) {
    int top = NewestOpenDialog(layers);
    if (top >= 0) return FocusHandle{layers->dialogs[top].trapFocus};
    return layers && layers->hasSheet ? FocusHandle{layers->sheet.trapFocus}
                                      : FocusHandle{};
}

static void RestoreDialogFocus(Ctx* cx, FocusHandle previous) {
    if (previous.IsValid()) {
        FocusHandleRestore(cx->win, previous);
    }
}

DialogId WindowActiveDialog(Ctx* cx) {
    WindowLayers* l = LayersOf(cx);
    int ix = NewestOpenDialog(l);
    return ix >= 0 ? DialogIdOf(l, l->dialogs[ix].id) : DialogId{};
}

bool WindowHasActiveDialog(Ctx* cx) {
    WindowLayers* l = LayersOf(cx);
    return NewestOpenDialog(l) >= 0;
}

int WindowDialogCount(Ctx* cx) {
    WindowLayers* l = LayersOf(cx);
    return l ? len(l->dialogs) : 0;
}

static int CountOpenDialogs(const WindowLayers* layers) {
    int count = 0;
    for (const WindowLayer& layer : layers->dialogs) {
        if (!layer.closing) count++;
    }
    return count;
}

static void FinishDeferredDialogFocus(Root*, Ctx* cx, const ClickEvent*) {
    WindowLayers* layers = WindowLayersOf(cx->win);
    if (!layers) return;
    layers->dialogFocusTimer = 0;
    FocusHandle previous = TakePendingDialogFocus(layers, cx->win);
    if (!WindowFocused(cx->win).IsValid() &&
        CountOpenDialogs(layers) == layers->pendingDialogCount) {
        // A confirmation can remove the control that opened it.
        if (!FocusHandleRestore(cx->win, previous)) {
            FocusHandleRestore(cx->win, WindowModalFocusContainer(layers));
        }
    }
}

static void StartClosingDialog(Ctx* cx, WindowLayers* l, int ix,
                               bool deferFocus) {
    WindowLayer& layer = l->dialogs[ix];
    if (layer.exitEnabled) {
        // The dialog stays mounted. The next frames sample the exit, and the
        // layer drops it once the presence clock says it is gone.
        layer.closing = true;
        layer.deferFocusRestore = deferFocus;
    } else {
        EntityId view = layer.view;
        VecRemoveAt(l->dialogs, ix);
        EntityDrop(cx->app, view);
    }
}

static void CloseTopDialog(Ctx* cx, WindowLayers* l, int ix, bool deferFocus) {
    const WindowLayer& layer = l->dialogs[ix];
    deferFocus = deferFocus || l->confirmingDialog == layer.id;
    FocusHandle previous = layer.previousFocus;
    int trapFocus = layer.trapFocus;
    StartClosingDialog(cx, l, ix, deferFocus);
    if (deferFocus) {
        // A blur callback can move focus or open another dialog, so publish
        // the restoration request before releasing the closing dialog's focus.
        if (previous.IsValid()) {
            TakePendingDialogFocus(l, cx->win);
            l->pendingDialogFocus = previous;
            l->pendingDialogCount = CountOpenDialogs(l);
            l->dialogFocusTimer =
                WindowSetTimeout(cx->win, (int)component::ANIMATION_DURATION,
                                 ListenTo(Entity<Root>{cx->win->root},
                                          &FinishDeferredDialogFocus));
        }
        if (WindowFocusWithin(cx->win, trapFocus)) WindowSetFocusId(cx->win, 0);
    } else {
        RestoreDialogFocus(cx, previous);
    }
    Notify(cx);
}

static void CloseNewestDialog(Ctx* cx, bool deferFocus) {
    WindowLayers* l = LayersOf(cx);
    int ix = NewestOpenDialog(l);
    if (ix >= 0) CloseTopDialog(cx, l, ix, deferFocus);
}

void WindowCloseDialog(Ctx* cx) {
    CloseNewestDialog(cx, false);
}

void WindowCloseDialogById(Ctx* cx, DialogId id) {
    if (!id.IsValid()) return;
    WindowLayers* l = LayersOf(cx);
    if (!l || id.window != l->windowId) return;
    int above = -1;
    for (int ix = len(l->dialogs) - 1; ix >= 0; ix--) {
        const WindowLayer& layer = l->dialogs[ix];
        if (layer.closing) continue;
        if (layer.id == id.value) {
            if (above < 0) {
                CloseTopDialog(cx, l, ix, false);
            } else {
                l->dialogs[above].previousFocus = layer.previousFocus;
                StartClosingDialog(cx, l, ix, false);
                Notify(cx);
            }
            return;
        }
        above = ix;
    }
}

void WindowDeferCloseDialog(Ctx* cx) {
    CloseNewestDialog(cx, true);
}

void WindowCloseAllDialogs(Ctx* cx) {
    WindowLayers* l = LayersOf(cx);
    if (!l || len(l->dialogs) == 0) {
        return;
    }
    FocusHandle previous = l->dialogs[0].previousFocus;
    for (int i = len(l->dialogs) - 1; i >= 0; i--) {
        if (l->dialogs[i].closing || l->dialogs[i].exitEnabled) {
            l->dialogs[i].closing = true;
            continue;
        }
        EntityId view = l->dialogs[i].view;
        VecRemoveAt(l->dialogs, i);
        EntityDrop(cx->app, view);
    }
    RestoreDialogFocus(cx, previous);
    Notify(cx);
}

// ─── the sheet ───────────────────────────────────────────────────────────

void WindowOpenSheetAt(Ctx* cx, EntityId view,
                       component::SheetPlacement placement, float size) {
    WindowLayers* l = LayersOf(cx);
    if (!l || !EntityGet(cx->app, view)) {
        return;
    }
    // Replacing a sheet keeps the focus from before the first one. A fresh
    // sheet remembers whatever is focused now, which close gives back.
    FocusHandle previous = WindowFocused(cx->win);
    if (l->hasSheet && l->sheet.previousFocus.IsValid()) {
        previous = l->sheet.previousFocus;
    }
    if (l->hasSheet && l->sheet.view != view) {
        EntityDrop(cx->app, l->sheet.view);
    }
    l->sheet.view = view;
    l->sheet.placement = placement;
    l->sheet.size = size;
    l->sheet.previousFocus = previous;
    l->hasSheet = true;
    Notify(cx);
}

bool WindowHasActiveSheet(Ctx* cx) {
    WindowLayers* l = LayersOf(cx);
    return l && l->hasSheet;
}

void WindowCloseSheet(Ctx* cx) {
    WindowLayers* l = LayersOf(cx);
    if (!l || !l->hasSheet) {
        return;
    }
    // The trigger may have left the tree while the sheet was open. Focusing
    // it anyway would leave a handle that is no longer rendered, and every
    // key event dispatched from it is dropped. Fall back to the overlay
    // that is still open, or to nothing.
    FocusHandle previous = l->sheet.previousFocus;
    l->hasSheet = false;
    EntityDrop(cx->app, l->sheet.view);
    l->sheet = {};
    if (!FocusHandleRestore(cx->win, previous) &&
        !FocusHandleRestore(cx->win, WindowModalFocusContainer(l))) {
        WindowSetFocusId(cx->win, 0);
    }
    Notify(cx);
}

// ─── notifications ───────────────────────────────────────────────────────

Entity<component::NotificationListState> WindowNotifications(Ctx* cx) {
    WindowLayers* l = LayersOf(cx);
    if (!l) {
        return {};
    }
    if (!l->notifications.IsValid()) {
        l->notifications =
            EntityNewState<component::NotificationListState>(cx->app);
        if (component::NotificationListState* st = l->notifications.Get(cx)) {
            st->useThemeSettings = true;
            // What a system notification's response is dispatched back to,
            // stamped here as well as at render because a push can come
            // before the list has ever drawn.
            st->self = l->notifications.id;
        }
        // The clock is not armed here. Rust used to spawn its 50 ms task from
        // `NotificationList::new`, so every window paid twenty wakeups a
        // second for the whole process whether or not a notification was ever
        // shown; it now starts the loop from `push` and ends it once the last
        // toast is unmounted. NotificationPush arms and the tick cancels, so
        // an idle window arms no timer.
    }
    return l->notifications;
}

int WindowPushNotification(Ctx* cx, component::Notification item,
                           int timeoutMs) {
    component::NotificationListState* st = WindowNotifications(cx).Get(cx);
    if (!st) {
        return 0;
    }
    int id = component::NotificationPush(st, cx, item, timeoutMs);
    Notify(cx);
    return id;
}

int WindowPushNotification(Ctx* cx, Str message) {
    component::Notification item = component::Notification::New();
    item.Message(message);
    return WindowPushNotification(cx, item, 5000);
}

int WindowPushNotification(Ctx* cx, component::NotificationType kind,
                           Str message) {
    component::Notification item = component::Notification::New();
    item.Message(message).WithType(kind);
    // Notification::timeout, Duration::from_secs(5).
    return WindowPushNotification(cx, item, 5000);
}

void WindowClearNotifications(Ctx* cx) {
    WindowLayers* l = LayersOf(cx);
    if (!l || !l->notifications.IsValid()) {
        return;
    }
    if (component::NotificationListState* st = l->notifications.Get(cx)) {
        component::NotificationClear(st, cx);
        Notify(cx);
    }
}

int WindowNotificationCount(Ctx* cx) {
    WindowLayers* l = LayersOf(cx);
    if (!l || !l->notifications.IsValid()) {
        return 0;
    }
    component::NotificationListState* st = l->notifications.Get(cx);
    return st ? len(st->items) : 0;
}

void WindowRemoveNotifications(Ctx* cx, component::NotificationTypeId type) {
    WindowLayers* l = LayersOf(cx);
    if (!l || !l->notifications.IsValid()) {
        return;
    }
    if (component::NotificationListState* st = l->notifications.Get(cx)) {
        component::NotificationDismissByType(st, cx, type);
        Notify(cx);
    }
}

void WindowRemoveNotification1(Ctx* cx, component::NotificationTypeId type,
                               uint32_t key) {
    WindowLayers* l = LayersOf(cx);
    if (!l || !l->notifications.IsValid()) {
        return;
    }
    if (component::NotificationListState* st = l->notifications.Get(cx)) {
        component::NotificationDismissByTypeKey(st, cx, type, key);
        Notify(cx);
    }
}

// ─── the focused input ───────────────────────────────────────────────────

InputState* WindowFocusedInput(Ctx* cx) {
    if (!cx || !cx->win || !cx->win->input) {
        return nullptr;
    }
    Window* win = cx->win;
    InputState* input = win->input;
    bool registered = input->focused && input->focusWin == win;
    for (int i = 0; registered && i < len(win->paint.hits); i++) {
        if (win->paint.hits[i].input == input) {
            return input;
        }
    }
    // component::Input binds the state on its text element, which has no
    // hitbox of its own (the frame around it takes the clicks), so the
    // element that tracks the state's focus handle registers it too.
    for (int i = 0; registered && i < len(win->focusEls); i++) {
        if (win->focusEls[i].input == input) {
            return input;
        }
    }
    // Rust drops a focused_input registration lazily when its focus handle
    // is no longer present. The frame's input hit and focus records are that
    // live registration here; a focused state removed from the tree is
    // blurred on the first WindowExt query.
    InputBlur(input, cx->app, win);
    return nullptr;
}

bool WindowHasFocusedInput(Ctx* cx) {
    return WindowFocusedInput(cx) != nullptr;
}

} // namespace gpui
