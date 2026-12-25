#include "ui/lib.h"

namespace gpui {
namespace component {

void Init(App* app) {
    if (!app) {
        return;
    }
    ThemeRegistryInit(app);
    UiGlobalStateInit(app);
    BaseInit(app);
    ThemeSyncBase(app);
    ThemeSyncScrollbarAppearance(app);
    InputLanguageInit(app);
    RootInit(app);

    DatePickerInitKeys();
    CarouselInitKeys();
    ListInitKeys();
    CommandInitKeys();
    SearchPanelInitKeys();
    NotificationInitSystem(app);
    ContextMenuInitKeys();
    PopupMenuInitKeys();
    TableInitKeys();
    TextViewInitKeys();
    SelectInitKeys();
    DiffInitKeys();
}

} // namespace component
} // namespace gpui
