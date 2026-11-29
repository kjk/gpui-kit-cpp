#include "ui/lib.h"
#include "ui/chart.h"

namespace gpui {
namespace component {

void Init(App* app) {
    if (!app) {
        return;
    }
    ThemeRegistryInit(app);
    UiGlobalStateInit(app);
    BaseInit(app);
    // The runtime knows no charts; the themed hover overlay registers here.
    ChartHoverInit();
    ChartPaintInit();
    ThemeSyncBase(app);
    ThemeSyncScrollbarAppearance(app);
    InputLanguageInit(app);
    RootInit(app);

    DatePickerInitKeys();
    CarouselInitKeys();
    ListInitKeys();
    CommandInitKeys();
    NotificationInitSystem(app);
    PopupMenuInitKeys();
    TableInitKeys();
    TextViewInitKeys();
    SelectInitKeys();
    DiffInitKeys();
}

} // namespace component
} // namespace gpui
