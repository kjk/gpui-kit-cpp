#ifndef GPUI_SRC_UI_SWITCH_H_
#define GPUI_SRC_UI_SWITCH_H_
/* Themed switch — crates/ui/src/switch.rs */

#include "ui/sizing.h"

namespace gpui {

namespace component {

struct Switch {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Str id = {};
    Str label = {};
    Side labelSide = Side::Right;
    // The announced name, when the visible label is not it.
    Str accessibilityLabel = {};
    Str accessibilityId = {};
    bool checked = false;
    bool disabled = false;
    UiSize size = UiSize::Medium;
    Rgba color = {};
    // Tooltip text, shown over the track the way switch.rs applies its
    // ComponentTooltip there.
    Str tooltip = {};
    int tooltipShowDelayMs = -1;
    bool hasColor = false;
    bool focusRing = true;
    int tabIndex = 0;
    bool tabStop = true;
    Listener onClick;

    static Switch* New(Ctx* cx, Str id);
    Switch* Label(Str s);
    // Right (the default) places the label after the track, Left before it.
    // Both positions mirror in right-to-left layouts.
    Switch* LabelSide(Side side);
    // Set the name a screen reader announces, when the visible label is not
    // it. A switch's name comes from its Label by default; setting this
    // replaces the announced name without changing what is displayed. A
    // switch without a label has no accessible name, so set this whenever
    // the switch is drawn without visible text.
    Switch* AccessibilityLabel(Str s);
    // The author id platform accessibility clients read.
    Switch* AccessibilityId(Str value);
    Switch* Checked(bool v);
    Switch* Disabled(bool v);
    Switch* WithSize(UiSize s);
    Switch* Color(Rgba c);
    Switch* Tooltip(Str s);
    Switch* TooltipShowDelay(int ms);
    // FocusableExt::focus_ring: no focus appearance on this control.
    Switch* FocusRing(bool v);
    Switch* TabIndex(int v);
    Switch* TabStop(bool v);
    Switch* OnClick(Listener fn);
    // Semantic controlled-value spelling. OnClick is the compatibility
    // alias; both replace the same callback.
    Switch* OnChange(Listener fn);
    El* IntoEl();
};

} // namespace component
} // namespace gpui
#endif // GPUI_SRC_UI_SWITCH_H_
