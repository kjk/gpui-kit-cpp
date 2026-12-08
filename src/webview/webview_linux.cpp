#include "webview/webview.h"

namespace gpui {

void WebView::OnKeyboardBlur(WebView* self, Ctx*, const FocusHandle*) {
    if (wry::WebView* raw = self->owned.Raw()) {
        wry::WebViewFocusParent(raw);
    }
}

void WebView::InstallKeyboardBlur() {
    keyboardBlur = WindowOnBlur(
        window, focus,
        ListenTo(Entity<WebView>{selfId}, &WebView::OnKeyboardBlur));
}

} // namespace gpui
