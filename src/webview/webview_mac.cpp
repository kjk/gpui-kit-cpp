#include "webview/webview.h"

#include "base/input_keys.h"
#include "gpui/platform.h"

#import <AppKit/AppKit.h>
#import <objc/message.h>

namespace gpui {

bool WebViewReleaseKeyboard(wry::WebView* raw) {
    NSView* page = (__bridge NSView*)wry::WebViewNativeRaw(raw);
    NSResponder* responder = page.window.firstResponder;
    if ([responder isKindOfClass:[NSView class]] &&
        [(NSView*)responder isDescendantOf:page]) {
        return wry::WebViewFocusParent(raw);
    }
    return true;
}

void WebView::InstallPageMonitor(wry::WebView* raw) {
    NSView* page = (__bridge NSView*)wry::WebViewNativeRaw(raw);
    if (!page) return;

    __block uint64_t pressed = 0;
    NSEventMask mask = NSEventMaskLeftMouseDown | NSEventMaskRightMouseDown |
                       NSEventMaskOtherMouseDown | NSEventMaskLeftMouseUp |
                       NSEventMaskRightMouseUp | NSEventMaskOtherMouseUp;
    // AppKit sends these events directly to the page. The GPUI overlay
    // composites snapshots without dispatching input to the live NSView.
    id monitor = [NSEvent
        addLocalMonitorForEventsMatchingMask:mask
                                     handler:^NSEvent*(NSEvent* event) {
                                       NSWindow* host = page.window;
                                       if (!host || event.window != host)
                                           return event;
                                       NSView* content = host.contentView;
                                       if (!content) return event;

                                       NSInteger number = event.buttonNumber;
                                       if (number < 0 || number >= 64)
                                           return event;
                                       uint64_t bit = uint64_t{1} << number;
                                       NSEventType type = event.type;
                                       bool down =
                                           type == NSEventTypeLeftMouseDown ||
                                           type == NSEventTypeRightMouseDown ||
                                           type == NSEventTypeOtherMouseDown;
                                       NSPoint at = event.locationInWindow;
                                       if (down) {
                                           NSView* frame = content.superview;
                                           NSPoint inFrame =
                                               frame ? [frame convertPoint:at
                                                                  fromView:nil]
                                                     : at;
                                           if (![[content hitTest:inFrame]
                                                   isDescendantOf:page])
                                               return event;
                                           pressed |= bit;
                                       } else {
                                           if (!(pressed & bit)) return event;
                                           pressed &= ~bit;
                                       }

                                       NSPoint local =
                                           [content convertPoint:at
                                                        fromView:nil];
                                       float x = (float)local.x;
                                       float y =
                                           (float)(content.isFlipped
                                                       ? local.y
                                                       : content.bounds.size
                                                                 .height -
                                                             local.y);
                                       MouseButton button =
                                           number == 0   ? MouseButton::Left
                                           : number == 1 ? MouseButton::Right
                                                         : MouseButton::Middle;
                                       Modifiers mods = MacEventModifiers(
                                           (__bridge void*)event);
                                       int clicks = (int)std::max<NSInteger>(
                                           event.clickCount, 1);
                                       PostPageInput(
                                           down ? InputMouseDown(button, x, y,
                                                                 mods, clicks,
                                                                 false)
                                                : InputMouseUp(button, x, y,
                                                               mods, clicks));
                                       return event;
                                     }];
    pageMonitor = (__bridge_retained void*)monitor;
}

void WebView::RemovePageMonitor() {
    if (!pageMonitor) return;
    [NSEvent removeMonitor:(__bridge_transfer id)pageMonitor];
    pageMonitor = nullptr;
}

void WebView::OnEditAction(WebView* self, Ctx*, const ActionEvent* ev) {
    SEL command = nullptr;
    switch (InputActionOf(ev->action, ev->arg)) {
        case InputAction::Cut:
            command = @selector(cut:);
            break;
        case InputAction::Copy:
            command = @selector(copy:);
            break;
        case InputAction::Paste:
            command = @selector(paste:);
            break;
        case InputAction::SelectAll:
            command = @selector(selectAll:);
            break;
        default:
            return;
    }
    NSView* page = (__bridge NSView*)wry::WebViewNativeRaw(self->owned.Raw());
    if ([page respondsToSelector:command]) {
        using EditCommand = void (*)(id, SEL, id);
        ((EditCommand)objc_msgSend)(page, command, nil);
    }
}

void WebView::InstallEditActions(El* el) {
    Listener listener =
        ListenTo(Entity<WebView>{selfId}, &WebView::OnEditAction);
    el->OnAction(input::Cut(), listener)
        ->OnAction(input::Copy(), listener)
        ->OnAction(input::Paste(), listener)
        ->OnAction(input::SelectAll(), listener);
}

} // namespace gpui
