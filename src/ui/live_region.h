#ifndef GPUI_UI_LIVE_REGION_H_
#define GPUI_UI_LIVE_REGION_H_

#include "ui/sizing.h"

namespace gpui::component {

// crates/component/src/live_region.rs. Keep the ID stable to announce only
// a change of text. The region leaves keyboard focus where it is.
struct LiveRegion : StyledBuilder<LiveRegion> {
    Str id = {};
    Str text = {};
    AccessibilityLive live = AccessibilityLive::Polite;
    // for_content's element, which already draws the text.
    El* base = nullptr;

    static LiveRegion* New(Ctx* cx, Str id, Str text);
    // Announce text already drawn by the supplied content.
    static LiveRegion* ForContent(Ctx* cx, Str id, Str text, El* base);
    LiveRegion* Assertive();
    El* IntoEl();
};

} // namespace gpui::component

#endif // GPUI_UI_LIVE_REGION_H_
