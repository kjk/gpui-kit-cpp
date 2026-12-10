#include "base/beyond_window.h"

namespace gpui {

struct PopupsBeyondWindowSetting {
    bool enabled = true;
};

bool PopupsBeyondWindow(const App* app) {
    auto* setting = AppGlobalGet<PopupsBeyondWindowSetting>(app);
    return !setting || setting->enabled;
}

void SetPopupsBeyondWindow(bool enabled, App* app) {
    if (!app || PopupsBeyondWindow(app) == enabled) return;
    AppGlobalEnsure<PopupsBeyondWindowSetting>(app)->enabled = enabled;
    AppRefreshWindows(app);
}

} // namespace gpui
