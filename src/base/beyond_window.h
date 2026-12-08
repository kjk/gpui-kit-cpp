#ifndef GPUI_BASE_BEYOND_WINDOW_H_
#define GPUI_BASE_BEYOND_WINDOW_H_

#include "gpui/gpui.h"

namespace gpui {

// The app's preference defaults to allowing anchored popups past the window.
// The C++ renderer currently fits these popups inside the window.
bool PopupsBeyondWindow(const App* app);

// Applies the preference to the whole app and refreshes its windows.
void SetPopupsBeyondWindow(bool enabled, App* app);

} // namespace gpui

#endif // GPUI_BASE_BEYOND_WINDOW_H_
