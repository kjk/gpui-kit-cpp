#ifndef GPUI_SRC_UI_TOOLTIP_H_
#define GPUI_SRC_UI_TOOLTIP_H_
/* Themed tooltip — crates/ui/src/tooltip.rs */

#include "base/tooltip.h"
#include "ui/sizing.h"

namespace gpui {

struct Text;
struct TextView;

namespace component {

using TooltipDefaults = ::gpui::TooltipDefaults;

struct Tooltip {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Str text = {};
    TextView* textView = nullptr;
    float maxWidth = kAuto;

    static Tooltip* New(Ctx* cx, Str text);
    static Tooltip* New(Ctx* cx, Text text);
    Tooltip* MaxW(float value);
    El* IntoEl();
};

} // namespace component
} // namespace gpui
#endif // GPUI_SRC_UI_TOOLTIP_H_
