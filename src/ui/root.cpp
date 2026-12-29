#include "ui/root.h"
#include "base/tooltip.h"
#include "base/sheet.h"
#include "base/layout_direction.h"
#include "ui/dialog.h"
#include "ui/window_border.h"
#include "ui/global_state.h"
#include "ui/touch_selection.h"
#include "ui/native_menu.h"
#include "base/popup.h"

namespace gpui {

namespace component {

int RootDialogOverlayIndex(const bool* wantsOverlay, const bool* closing,
                           int n) {
    int openIx = -1;
    int anyIx = -1;
    for (int i = 0; i < n; i++) {
        if (!wantsOverlay || !wantsOverlay[i]) {
            continue;
        }
        anyIx = i;
        if (!closing || !closing[i]) {
            openIx = i;
        }
    }
    return openIx >= 0 ? openIx : anyIx;
}

int RootDialogOverlayIndex(const bool* wantsOverlay, int n) {
    return RootDialogOverlayIndex(wantsOverlay, nullptr, n);
}

Edges RootNotificationInsets(bool hasSheet, SheetPlacement placement,
                             float size) {
    Edges e = {};
    if (!hasSheet) {
        return e;
    }
    switch (placement) {
        case SheetPlacement::Top:
            e.top = size;
            break;
        case SheetPlacement::Right:
            e.right = size;
            break;
        case SheetPlacement::Bottom:
            e.bottom = size;
            break;
        case SheetPlacement::Left:
            e.left = size;
            break;
    }
    return e;
}

// When the first tab stop is in the footer, focus moves on to the default
// action, so Enter confirms instead of running whatever comes first there.
// A control before the footer keeps focus.
static void FocusFirstDialogControl(Root*, Ctx* cx, const ClickEvent*,
                                    int64_t layerId) {
    WindowLayers* layers = WindowLayersOf(cx->win);
    if (!layers) return;
    for (WindowLayer& layer : layers->dialogs) {
        if (layer.id != (uint32_t)layerId) continue;
        layer.initialFocusPending = false;
        if (layer.closing || !layer.trapFocus ||
            WindowFocusedId(cx->win) != layer.trapFocus)
            return;
        // Moving focus runs handlers that can change the dialog list.
        FocusHandle offered = layer.offeredAction;
        FocusHandle footerStart = layer.footerStart;
        int trap = layer.trapFocus;
        FocusNext(cx->win, trap, false);
        if (!offered.IsValid() || !footerStart.IsValid() ||
            WindowFocusedId(cx->win) == trap) {
            return;
        }
        FocusHandle first = WindowFocused(cx->win);
        FocusHandleFocus(cx->win, footerStart);
        FocusNext(cx->win, trap, false);
        if (FocusHandleIsFocused(cx->win, first)) {
            FocusHandleFocus(cx->win, offered);
        } else {
            FocusHandleFocus(cx->win, first);
        }
        return;
    }
}

static int SheetFocusId(const El* root, uint32_t context) {
    if (root->style.keyContext == context && root->style.focusId &&
        root->style.focusId == root->style.trapId) {
        return root->style.focusId;
    }
    for (const El* child = root->first; child; child = child->next) {
        int id = SheetFocusId(child, context);
        if (id) return id;
    }
    return 0;
}

El* WindowStateLayers(Ctx* cx) {
    gpui::WindowLayers* wl = WindowLayersOf(cx->win);
    if (!wl) {
        return nullptr;
    }
    Arena* a = cx->a;
    El* layers = nullptr;
    auto add = [&](El* e) {
        if (!e) {
            return;
        }
        if (!layers) {
            layers = Div(a)->Absolute()->Inset0();
        }
        layers->Child(e);
    };
    // The notification layer covers the window, less the room the sheet takes
    // on its own edge.
    if (wl->notifications.IsValid()) {
        El* list = NotificationList::New(cx, wl->notifications)->IntoEl();
        Edges in = RootNotificationInsets(
            wl->hasSheet, SheetPhysicalPlacement(wl->sheet.placement, cx->app),
            wl->sheet.size);
        // Keep toasts out from under the system bars and the keyboard.
        // The sheet still pushes them off its own edge, inside that area.
        Edges safe = WindowSafeInsets(cx->win);
        El* inner = Div(a)
                        ->Absolute()
                        ->Left(in.left)
                        ->Top(in.top)
                        ->Right(in.right)
                        ->Bottom(in.bottom)
                        ->Child(list);
        El* layer = Div(a)
                        ->Absolute()
                        ->Left(safe.left)
                        ->Top(safe.top)
                        ->Right(safe.right)
                        ->Bottom(safe.bottom)
                        ->Child(inner);
        // Above every dialog and the popups built inside one. Tooltips
        // paint on the layer above this.
        add(layer->Deferred()->DeferredLayer(kPaintLayerNotification));
    }
    if (wl->hasSheet) {
        El* sheet = EntityRender(cx->app, cx->win, a, wl->sheet.view);
        wl->sheet.trapFocus =
            sheet ? SheetFocusId(sheet, KeyContextOf(SheetContext())) : 0;
        if (sheet) {
            if (wl->pendingDialogFocus.IsValid() && wl->sheet.trapFocus &&
                cx->win->pendingTrap == wl->sheet.trapFocus) {
                // A closing dialog will give focus back after the exit.
                cx->win->pendingTrapEntry = FocusTrapEntry::Preserve;
            }
            add(sheet->Deferred());
        }
    }
    // A closing dialog keeps its layer only to finish leaving. Release any
    // focus that landed in it before rendering the exit.
    for (int i = 0; i < len(wl->dialogs); i++) {
        WindowLayer& dialog = wl->dialogs[i];
        if (!dialog.closing || !dialog.trapFocus) {
            continue;
        }
        if (!WindowFocusWithin(cx->win, dialog.trapFocus)) {
            continue;
        }
        if (!dialog.deferFocusRestore && dialog.previousFocus.IsValid()) {
            FocusHandleRestore(cx->win, dialog.previousFocus);
        } else {
            WindowSetFocusId(cx->win, 0);
        }
    }
    // The overlay belongs to the newest dialog still open. With none left,
    // the newest closing dialog keeps the dim so it fades instead of
    // switching off. A closing dialog under an open one paints no dim.
    Vec<bool> wantsOverlay;
    Vec<bool> closing;
    int topOpen = -1;
    for (int i = 0; i < len(wl->dialogs); i++) {
        VecAppend(wantsOverlay, wl->dialogs[i].overlay);
        VecAppend(closing, wl->dialogs[i].closing);
        if (!wl->dialogs[i].closing) {
            topOpen = i;
        }
    }
    int overlaySlot =
        RootDialogOverlayIndex(wantsOverlay.els, closing.els, len(wl->dialogs));
    Vec<uint32_t> dropIds;
    int stackDepth = 0;
    for (int i = 0; i < len(wl->dialogs); i++) {
        DialogMount mount;
        mount.bound = true;
        mount.id = wl->dialogs[i].id;
        mount.layerIx = i;
        mount.stackDepth = stackDepth;
        mount.closing = wl->dialogs[i].closing;
        if (!mount.closing) stackDepth++;
        mount.topmost = i == topOpen;
        mount.showOverlay = i == overlaySlot;
        mount.cancelFocus = wl->dialogs[i].cancelFocus;
        mount.okFocus = wl->dialogs[i].okFocus;
        mount.footerStart = wl->dialogs[i].footerStart;
        mount.defaultAction = wl->dialogs[i].defaultAction;
        DialogBindMount(&mount);
        El* dialog = EntityRender(cx->app, cx->win, a, wl->dialogs[i].view);
        DialogBindMount(nullptr);
        wl->dialogs[i].exitEnabled = mount.exitEnabled;
        wl->dialogs[i].visibility = mount.visibility;
        wl->dialogs[i].surfaceY = mount.surfaceY;
        wl->dialogs[i].trapFocus = mount.trapFocus;
        wl->dialogs[i].okIsDefault = mount.okIsDefault;
        wl->dialogs[i].offeredAction = mount.offeredAction;
        // A closing dialog whose render did not sample the exit clock (its
        // view is gone, or no longer builds an open Dialog) would otherwise
        // stay mounted forever and keep counting in WindowDialogCount.
        if (mount.unmount || (mount.closing && !mount.sampled)) {
            VecAppend(dropIds, wl->dialogs[i].id);
            continue;
        }
        if (dialog) {
            WindowLayer& layer = wl->dialogs[i];
            if (!mount.closing && mount.trapFocus &&
                !layer.initialFocusScheduled) {
                layer.initialFocusScheduled = true;
                // The trap will collect this frame's focus order. If the
                // application chose focus since opening, leave it there.
                if (cx->win->pendingTrap == mount.trapFocus) {
                    cx->win->pendingTrapEntry =
                        WindowFocused(cx->win) == layer.focusOnOpen
                            ? FocusTrapEntry::Initial
                            : FocusTrapEntry::Preserve;
                }
                WindowPost(cx->win,
                           Listen(cx, &FocusFirstDialogControl, layer.id));
            } else if (!mount.closing && mount.trapFocus &&
                       cx->win->pendingTrap == mount.trapFocus &&
                       wl->pendingDialogFocus.IsValid()) {
                // A previously opened dialog under the closing one can
                // resume tab trapping once it regains focus.
                cx->win->pendingTrapEntry = FocusTrapEntry::Preserve;
            }
            add(dialog->Deferred());
        }
    }
    // Unmount after the view has returned. Dropping it mid-render would free
    // the entity whose Render is still on the stack.
    for (int d = 0; d < len(dropIds); d++) {
        for (int i = len(wl->dialogs) - 1; i >= 0; i--) {
            if (wl->dialogs[i].id != dropIds[d] || !wl->dialogs[i].closing) {
                continue;
            }
            EntityId view = wl->dialogs[i].view;
            VecRemoveAt(wl->dialogs, i);
            EntityDrop(cx->app, view);
            Notify(cx);
            break;
        }
    }
    return layers;
}

// WindowState::new: the window's layers, owned by its Root.
static void* WindowStateBuild(Window* window, App* app) {
    WindowLayers* layers = new WindowLayers();
    static uint32_t gLastWindowId = 0;
    layers->app = app;
    layers->win = window;
    layers->windowId = ++gLastWindowId;
    return layers;
}

static void WindowStateDrop(void* state) {
    delete (WindowLayers*)state;
}

static void RestoreLostModalFocus(Root*, Ctx* cx, const FocusLostEvent* ev) {
    const WindowLayers* layers = WindowLayersOf(cx->win);
    if (!layers || layers->pendingDialogFocus.IsValid() ||
        WindowFocused(cx->win).IsValid()) {
        return;
    }
    FocusHandle container = WindowModalFocusContainer(layers);
    if (!container.IsValid()) return;
    FocusHandle target =
        FocusHandleContains(cx->win, container, ev->restoreTarget)
            ? ev->restoreTarget
            : container;
    if (FocusHandleRestore(cx->win, target)) {
        // The recovered control's rendering depends on the new focus.
        cx->win->redrawAfterFrame = true;
    }
}

// prepare: the window's rem size from the theme, and the active
// text-selection scope.
static void WindowStatePrepare(void* state, Ctx* cx) {
    auto* layers = (WindowLayers*)state;
    if (cx->win) {
        bool hasModal = layers && (layers->hasSheet || len(layers->dialogs));
        cx->win->onFocusLost =
            hasModal ? Listen(cx, &RestoreLostModalFocus) : Listener{};
    }
    WindowSetRemSize(cx->win, ThemeNow(cx->app).fontSize);
    UiSelectionFrameBegin(cx->app);
}

static void WindowStateStyle(void*, El* surface, Ctx* cx) {
    const Theme& th = ThemeNow(cx->app);
    Corners corners = WindowCornerRadii(cx->win, cx->app);
    surface->Bg(th.tokens.background)
        ->Fg(th.foreground)
        ->Corners(corners.tl, corners.tr, corners.br, corners.bl);
    if (LayoutIsRtl(cx->app)) {
        surface->TextStart(cx->app);
    }
}

static El* WindowStateDecorate(void*, El* surface, const Root*, Ctx* cx) {
    return WindowBorder::New(cx)->Child(surface)->IntoEl();
}

static El* WindowStateRender(void*, Ctx* cx) {
    El* layers = WindowStateLayers(cx);
    // After the layers, so the edit menu floats above whatever was selected.
    // Handles are painted by the owning text. The tooltip overlay Rust
    // mounts here is the window's own (win->tooltip); the native menu's drawn
    // fallback is mounted here, as Rust's is.
    El* touch = WindowTouchSelectionOverlay(cx);
    El* menu = NativeMenuFallbackOverlay(cx);
    if (!touch && !menu) {
        return layers;
    }
    if (!layers) {
        layers = Div(cx->a)->Absolute()->Inset0();
    }
    if (touch) {
        layers->Child(touch);
    }
    if (menu) {
        layers->Child(menu);
    }
    return layers;
}

static bool WindowStateHasOpenLayers(void* state, Ctx* cx) {
    const auto* layers = (const WindowLayers*)state;
    const auto* notices = layers->notifications.Get(cx);
    if (layers->hasSheet || len(layers->dialogs) ||
        (notices && len(notices->items))) {
        return true;
    }
    // Root also mounts the C++ touch selection and native menu fallback.
    const auto* menu = NativeMenuFallbackOf(cx->win);
    TouchSelectionSnapshot selection;
    return (menu && menu->open) ||
           WindowSelectionTouchSnapshot(cx->win, &selection);
}

const RootPlugin kWindowStatePlugin = {
    &WindowStateBuild,         &WindowStateDrop,     &WindowStatePrepare,
    &WindowStateStyle,         &WindowStateDecorate, &WindowStateRender,
    &WindowStateHasOpenLayers,
};

void RootInit(App* app) {
    Root::RegisterPlugin(app, &kWindowStatePlugin);
    TooltipInstallRenderer(app, &TooltipRenderAnimated);
}

} // namespace component
} // namespace gpui
