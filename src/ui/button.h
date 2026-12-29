#ifndef GPUI_UI_BUTTON_H_
#define GPUI_UI_BUTTON_H_
/* Themed button — crates/ui/src/button/button.rs */

#include "ui/sizing.h"

namespace gpui {

namespace component {

// button.rs FOCUS_LINE_OPACITY: a filled button's focus line is its normal
// foreground at this much (FocusLine::Inside), which the theme keeps legible
// on the fill.
const float kFocusLineOpacity = 0.6f;

enum class ButtonRounded : uint8_t {
    None,
    Small,
    Medium,
    Large,
    Size
};

struct ButtonCustomVariant {
    Rgba color = {};
    Rgba foreground = {};
    bool shadow = false;
    Rgba hover = {};
    Rgba active = {};
    Rgba hoverForeground = {};
    bool hasHoverForeground = false;

    static ButtonCustomVariant New(const App* app);
    // The resting background uses this tint at 20% opacity. Outlined
    // buttons derive their border from it. Hover and Active are used as given.
    ButtonCustomVariant Color(Rgba value) const;
    ButtonCustomVariant Foreground(Rgba value) const;
    // Defaults to Foreground when no hover colour is supplied.
    ButtonCustomVariant HoverForeground(Rgba value) const;
    ButtonCustomVariant Hover(Rgba value) const;
    ButtonCustomVariant Active(Rgba value) const;
    ButtonCustomVariant Shadow(bool value = true) const;
};

enum class ButtonVariant : uint8_t {
    Default,
    Primary,
    Secondary,
    Danger,
    Info,
    Success,
    Warning,
    Ghost,
    Link,
    Text,
    // Rust stores ButtonCustomVariant in this enum case. The POD port keeps
    // that payload beside the discriminator in Button::customVariant.
    Custom
};

inline bool ButtonVariantIsLink(ButtonVariant value) {
    return value == ButtonVariant::Link;
}
inline bool ButtonVariantIsText(ButtonVariant value) {
    return value == ButtonVariant::Text;
}
inline bool ButtonVariantIsGhost(ButtonVariant value) {
    return value == ButtonVariant::Ghost;
}

enum class ButtonIconVariant : uint8_t {
    Icon,
    Spinner,
    Progress
};

struct Icon;
struct Spinner;
struct ProgressCircle;

// button_icon.rs. The three source enum payloads stay as typed pointers; all
// are frame-owned builders and ButtonIcon applies the button's size last.
struct ButtonIcon {
    Ctx* cx = nullptr;
    ButtonIconVariant variant = ButtonIconVariant::Icon;
    IconName iconName = IconName::None;
    component::Icon* icon = nullptr;
    component::Spinner* spinner = nullptr;
    component::ProgressCircle* progress = nullptr;
    IconName loadingIconName = IconName::None;
    component::Icon* loadingIcon = nullptr;
    bool loading = false;
    UiSize size = UiSize::Medium;
    float sizePx = 0;

    static ButtonIcon* New(Ctx* cx, IconName icon);
    static ButtonIcon* New(Ctx* cx, component::Icon* icon);
    static ButtonIcon* New(Ctx* cx, component::Spinner* spinner);
    static ButtonIcon* New(Ctx* cx, component::ProgressCircle* progress);
    ButtonIcon* LoadingIcon(IconName value);
    ButtonIcon* LoadingIcon(component::Icon* value);
    ButtonIcon* Loading(bool value);
    ButtonIcon* WithSize(UiSize value);
    ButtonIcon* Size(float value);
    bool IsSpinner() const { return variant == ButtonIconVariant::Spinner; }
    bool IsProgress() const { return variant == ButtonIconVariant::Progress; }
    El* IntoEl();
};

struct Button;
// The source trait becomes stateless operations over the concrete builders,
// as other Rust extension traits do in this port.
struct ButtonVariants {
    static Button* WithVariant(Button* button, ButtonVariant variant);
    static Button* Primary(Button* button);
    static Button* Secondary(Button* button);
    static Button* Danger(Button* button);
    static Button* Warning(Button* button);
    static Button* Success(Button* button);
    static Button* Info(Button* button);
    static Button* Ghost(Button* button);
    static Button* Link(Button* button);
    static Button* Text(Button* button);
    static Button* Custom(Button* button, const ButtonCustomVariant& variant);
};

struct Button {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Str id = {};
    Str label = {};
    IconName icon = IconName::None;
    // ButtonIcon carries an `Icon`, and an Icon may name its own colour:
    // `.icon(Icon::new(x).text_color(c))`. Its size is not the caller's —
    // `with_size(icon_size)` overwrites that with the button's own.
    bool hasIconColor = false;
    Rgba iconColor = {};
    // An icon after the label rather than before it, which is what a row
    // laid out `flex_row_reverse` comes to — Pagination's Next button.
    IconName iconRight = IconName::None;
    ButtonIcon* buttonIcon = nullptr;
    ButtonVariant variant = ButtonVariant::Default;
    ButtonCustomVariant customVariant = {};
    ButtonRounded rounded = ButtonRounded::Medium;
    float roundedPx = 0;
    UiSize size = UiSize::Medium;
    bool outline = false;
    bool disabled = false;
    bool loading = false;
    bool compact = false;
    bool justifyStart = false;
    bool selected = false;
    // Held by the popover, menu or dropdown this button triggers, for as long
    // as it is open. Kept apart from selected because the two states mean
    // different things, even though they paint the same today. popupTrigger
    // is set once Open() has named this button as such a trigger, including
    // while the popup is closed.
    bool open = false;
    bool popupTrigger = false;
    bool dropdown = false;
    // hover_group: while any member of the group is hovered, an idle member
    // shows its hover surface at half strength, so a composite such as a
    // split button reads as one control with the hovered part emphasized.
    // Rust names its groups; the group here is the nearest ancestor that
    // asked to be one, which is the DropdownButton's own row.
    bool hoverGroup = false;
    // hover_group_held: keep that idle surface up without a pointer, for as
    // long as the group is held engaged — while a sibling's menu is open.
    bool hoverGroupHeld = false;
    bool focusRing = true;
    int tabIndex = 0;
    bool tabStop = true;
    // track_focus: a caller-owned handle, used instead of the path focus
    // the button keeps for itself. It drives the ring, Enter/Space, and
    // the node's focus id. Unset leaves the path focus.
    FocusHandle focus = {};
    bool hasFocus = false;
    bool hasCustom = false;
    Rgba custom = {};
    Background callerBg = {};
    bool hasCallerBg = false;
    Str tooltip = {};
    uint32_t tooltipAction = 0;
    const char* tooltipActionContext = nullptr;
    // tooltip_placement: Rust's `Option<Placement>`, -1 for None.
    int8_t tooltipPlacement = -1;
    // tooltip_show_delay: -1 uses TooltipDefaults.
    int tooltipShowDelayMs = -1;
    Str accessibilityLabel = {};
    Str accessibilityId = {};
    AccessibilityRole accessibilityRole = AccessibilityRole::None;
    bool hasAccessibilityRole = false;
    bool accessibilityToggled = false;
    bool hasAccessibilityToggled = false;
    bool accessibilityExpanded = false;
    bool hasAccessibilityExpanded = false;
    // aria_selected: the selected item of a set, separate from Selected,
    // which is the visual selected style. Unset exposes no selected state.
    bool accessibilitySelected = false;
    bool hasAccessibilitySelected = false;
    bool accessibilityActiveDescendant = false;
    El* extra = nullptr;
    ArenaVec<El*> children;
    // Size::Size(px), when the caller gave one instead of a Size.
    float sizePx = 0;
    // content_style(style, icon_size): what a compound control — an
    // InputGroupButton — asks of the content row over the size-derived one:
    // the label's text size and line height, the gap, and the icon's size,
    // all in DIPs. Zero leaves each to the button's size. Crate-private in
    // Rust, set directly here.
    float contentTextPx = 0;
    float contentLineH = 0;
    float contentGap = 0;
    float contentIconPx = 0;
    IconName loadingIcon = IconName::None;
    // ButtonGroup joins its children: the edges each one draws and whether it
    // keeps the group's rounding. Nothing else sets these.
    bool joined = false;
    bool edgeT = true, edgeB = true, edgeL = true, edgeR = true;
    bool cornerTL = true, cornerTR = true, cornerBL = true, cornerBR = true;
    Listener onClick;
    Listener onHover;
    uint32_t clickAction = 0;
    int64_t clickActionArg = 0;
    // ButtonStyles: what the caller wants a selected or a disabled button to
    // look like, over what the variant computed. resolve_style's order is
    // fixed — the value state first, disabled last.
    StateStyle selectedStyle = {};
    StateStyle disabledStyle = {};
    // button.rs active(): extra style while pressed. Selected and open
    // buttons keep their selected colors unless this refinement names them.
    // Disabled and loading never take it.
    StateStyle activeStyle = {};
    bool hasActiveStyle = false;

    static Button* New(Ctx* cx, Str id);
    Button* Label(Str s);
    Button* Icon(IconName n);
    Button* Icon(ButtonIcon* value);
    Button* WithVariant(ButtonVariant value);
    Button* IconColor(Rgba c);
    Button* IconRight(IconName n);
    Button* Primary();
    Button* Secondary();
    Button* Danger();
    Button* Warning();
    Button* Success();
    Button* Info();
    Button* Ghost();
    Button* Link();
    Button* Text();
    Button* Outline();
    Button* Rounded(ButtonRounded value);
    Button* Rounded(float px);
    Button* Compact();
    // `.justify_start()`: a full-width button whose content sits at its
    // leading edge rather than in the middle.
    Button* JustifyStart(bool v = true);
    Button* Selected(bool v);
    // Selectable::open: the trigger's open state, stored apart from selected.
    Button* Open(bool v);
    bool ShowsSelectedStyle() const;
    Button* SelectedStyle(const StateStyle& s);
    Button* DisabledStyle(const StateStyle& s);
    // button.rs active(): applied while the button is pressed, on top of the
    // variant's pressed colors. A selected or open button keeps those colors
    // unless the refinement replaces them.
    Button* ActiveStyle(const StateStyle& s);
    Button* DropdownCaret(bool v = true);
    // Crate-private in Rust: only DropdownButton joins its halves this way.
    Button* HoverGroup(bool v = true);
    Button* HoverGroupHeld(bool v);
    Button* Custom(Rgba c);
    Button* Custom(const ButtonCustomVariant& value);
    Button* Extra(El* e);
    Button* Child(El* e);
    Button* Children(El** values, int count);
    Button* Loading(bool v);
    Button* Disabled(bool v);
    // Styled::bg. The caller's fill stays when the button is disabled, so
    // the text has to show the state.
    Button* Bg(Background c);
    Button* Bg(Rgba c);
    Button* WithSize(UiSize s);
    // Sizable's Size::Size(px): a square button of exactly this many pixels,
    // which is what the Custom size section asks for.
    Button* Size(float px);
    // ButtonIcon::loading_icon: what spins in place of `icon` while loading.
    Button* LoadingIcon(IconName n);
    // FocusableExt::focus_ring: no focus appearance on this control.
    // FocusHandle::tab_index / tab_stop: where this control sits in the
    // Tab order, and whether Tab stops on it at all.
    Button* TabIndex(int v);
    Button* TabStop(bool v);
    Button* FocusRing(bool v);
    Button* TrackFocus(FocusHandle handle);
    Button* Tooltip(Str s);
    Button* TooltipWithAction(Str text, uint32_t action,
                              const char* context = nullptr);
    // tooltip_placement: prefer a side for the tooltip, falling back when it
    // does not fit. Applies to `Tooltip`; omitting it keeps automatic
    // positioning, and setting it without tooltip content does nothing.
    Button* TooltipPlacement(gpui::Placement placement);
    // tooltip_show_delay: how long the pointer rests before the tooltip
    // shows. Zero shows at once. Applies to `Tooltip`.
    Button* TooltipShowDelay(int ms);
    Button* AccessibilityLabel(Str s);
    Button* AccessibilityId(Str s);
    Button* Role(AccessibilityRole role);
    // Accessibility state only; Selected controls the visual state.
    Button* Toggled(bool v = true);
    // Optional expanded state for the disclosure this button controls.
    Button* AriaExpanded(bool expanded);
    // Whether this button is the selected item of a set, such as the
    // current page of a pagination control. Separate from Selected.
    Button* AriaSelected(bool value);
    // Mark the button as its focused container's highlighted child, so a
    // screen reader reads it.
    Button* ActiveDescendant(bool active = true);
    Button* OnClick(Listener l);
    Button* OnHover(Listener l);
    Button* OnClickAction(uint32_t action, int64_t arg = 0);
    El* IntoEl();
};

// input/clear_button.rs: the "clean" X button a cleanable input, a select
// and a date picker show — xsmall, text style, out of the Tab order. The
// caller adds OnClick. Defined in input.cpp.
Button* ClearButton(Ctx* cx);

enum class ToggleVariant : uint8_t {
    Ghost,
    Outline
};

struct Toggle;
struct ToggleGroup;

struct ToggleVariants {
    static Toggle* WithVariant(Toggle* toggle, ToggleVariant variant);
    static Toggle* Ghost(Toggle* toggle);
    static Toggle* Outline(Toggle* toggle);
    static ToggleGroup* WithVariant(ToggleGroup* group, ToggleVariant variant);
    static ToggleGroup* Ghost(ToggleGroup* group);
    static ToggleGroup* Outline(ToggleGroup* group);
};

struct Toggle {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Str id = {};
    Str label = {};
    Str tooltip = {};
    int tooltipShowDelayMs = -1;
    IconName icon = IconName::None;
    ArenaVec<El*> children;
    ArenaVec<El*> labelChildren;
    bool checked = false;
    // Styled::w. kAuto leaves the size ladder's min width.
    float width = kAuto;
    UiSize size = UiSize::Medium;
    ToggleVariant variant = ToggleVariant::Ghost;
    bool disabled = false;
    bool cornerTL = true, cornerTR = true, cornerBL = true, cornerBR = true;
    bool edgeT = true, edgeB = true, edgeL = true, edgeR = true;
    Listener onClick = {};

    static Toggle* New(Ctx* cx, Str id);
    Toggle* Tooltip(Str value);
    Toggle* TooltipShowDelay(int ms);
    Toggle* Label(Str value);
    Toggle* Icon(IconName value);
    Toggle* Child(El* value);
    Toggle* Checked(bool value);
    Toggle* W(float value);
    Toggle* OnClick(Listener value);
    Toggle* BorderCorners(bool tl, bool tr, bool br, bool bl);
    Toggle* BorderEdges(bool top, bool right, bool bottom, bool left);
    Toggle* WithVariant(ToggleVariant value);
    Toggle* Ghost();
    Toggle* Outline();
    Toggle* Disabled(bool value);
    Toggle* WithSize(UiSize value);
    // Styled::border_color. Applied last, so a caller outranks the disabled
    // look.
    Toggle* BorderColor(Rgba value);
    El* IntoEl();
    Rgba callerBorder = {};
    bool hasCallerBorder = false;
};

struct ToggleGroupEvent {
    const bool* checked = nullptr;
    int count = 0;
};

struct ToggleGroup {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Str id = {};
    ArenaVec<Toggle*> items;
    UiSize size = UiSize::Medium;
    ToggleVariant variant = ToggleVariant::Ghost;
    bool disabled = false;
    bool segmented = false;
    // At most one item checked. A click clears the others, and a click on
    // the checked item clears it too. The caller keeps that invariant; the
    // group does not reconcile a state in which several are already checked.
    bool single = false;
    // Names the toolbar for assistive technology. Nothing is drawn.
    Str accessibilityLabel = {};
    Str accessibilityId = {};
    Listener onClick = {};

    static ToggleGroup* New(Ctx* cx, Str id);
    ToggleGroup* Child(Toggle* value);
    ToggleGroup* Children(Toggle** values, int count);
    ToggleGroup* OnClick(Listener value);
    ToggleGroup* Segmented(bool value = true);
    ToggleGroup* Single(bool value = true);
    ToggleGroup* WithSize(UiSize value);
    ToggleGroup* WithVariant(ToggleVariant value);
    ToggleGroup* Ghost();
    ToggleGroup* Outline();
    ToggleGroup* Disabled(bool value);
    ToggleGroup* AccessibilityLabel(Str value);
    // The author id platform accessibility clients read.
    ToggleGroup* AccessibilityId(Str value);
    El* IntoEl();
};

// crates/ui/src/button/dropdown_button.rs: a split button — an action button
// joined to a caret-only button that opens a menu. Two buttons, not one with a
// caret. The halves stay joined except for a ghost split that is not selected,
// which reads better in a toolbar as two separate buttons.
// The variant and size a DropdownButton and a ButtonGroup take for the
// buttons they hold, set the way a Button's own are (ButtonVariants). Unset
// means each inner Button keeps whatever it was given.
template <typename Self>
struct ButtonVariantProps {
    bool outline = false;
    bool hasVariant = false;
    ButtonVariant variant = ButtonVariant::Default;
    ButtonCustomVariant customVariant = {};
    bool hasSize = false;
    UiSize size = UiSize::Medium;

    Self* Outline() {
        outline = true;
        return static_cast<Self*>(this);
    }
    Self* WithVariant(ButtonVariant v) {
        hasVariant = true;
        variant = v;
        if (v != ButtonVariant::Custom) customVariant = {};
        return static_cast<Self*>(this);
    }
    Self* Primary() { return WithVariant(ButtonVariant::Primary); }
    Self* Secondary() { return WithVariant(ButtonVariant::Secondary); }
    Self* Danger() { return WithVariant(ButtonVariant::Danger); }
    Self* Warning() { return WithVariant(ButtonVariant::Warning); }
    Self* Success() { return WithVariant(ButtonVariant::Success); }
    Self* Info() { return WithVariant(ButtonVariant::Info); }
    Self* Ghost() { return WithVariant(ButtonVariant::Ghost); }
    Self* Link() { return WithVariant(ButtonVariant::Link); }
    Self* Text() { return WithVariant(ButtonVariant::Text); }
    Self* Custom(const ButtonCustomVariant& value) {
        customVariant = value;
        return WithVariant(ButtonVariant::Custom);
    }
    Self* WithSize(UiSize s) {
        hasSize = true;
        size = s;
        return static_cast<Self*>(this);
    }
};

struct DropdownMenu;
struct PopupMenu;

struct DropdownButton : ButtonVariantProps<DropdownButton> {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Str id = {};
    Button* button = nullptr;
    PopupMenu* menu = nullptr;
    bool selected = false;
    bool disabled = false;
    // dropdown_menu_with_anchor: Anchor::TopRight by default, which hangs
    // the menu under the caret with the right edges lined up. A Bottom*
    // anchor sets anchorAbove, and the menu opens upward instead.
    bool anchorRight = true;
    bool anchorAbove = false;
    // menu_accessibility_label. Empty uses DropdownButton.more_options.
    Str menuAccessibilityLabel = {};

    static DropdownButton* New(Ctx* cx, Str id);
    DropdownButton* Button_(component::Button* b);
    DropdownButton* Menu(PopupMenu* m);
    DropdownButton* Selected(bool v);
    DropdownButton* Disabled(bool v);
    // The screen-reader name of the caret trigger. Empty keeps the
    // localized "More options".
    DropdownButton* MenuAccessibilityLabel(Str label);
    El* IntoEl();
};

// crates/ui/src/button/button_group.rs: buttons joined into one control,
// which is also a toggle group. The selection slice belongs to the dispatch
// and is valid for the duration of the listener call, like Rust's &Vec<usize>.
struct ButtonGroupEvent {
    const int* selected = nullptr;
    int count = 0;

    bool Contains(int index) const {
        for (int i = 0; i < count; i++) {
            if (selected[i] == index) {
                return true;
            }
        }
        return false;
    }
};

struct ButtonGroup : ButtonVariantProps<ButtonGroup> {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Str id = {};
    ArenaVec<Button*> children;
    bool multiple = false;
    bool disabled = false;
    bool vertical = false;
    bool compact = false;
    // Receives ButtonGroupEvent, the ordered indices selected after the click.
    Listener onClick;

    static ButtonGroup* New(Ctx* cx, Str id);
    ButtonGroup* Child(Button* b);
    ButtonGroup* Children(Button** values, int count);
    ButtonGroup* Multiple(bool v);
    ButtonGroup* Disabled(bool v);
    ButtonGroup* Vertical(bool v = true);
    ButtonGroup* Layout(Axis value);
    ButtonGroup* Compact();
    ButtonGroup* OnClick(Listener l);
    El* IntoEl();
};

} // namespace component
} // namespace gpui
#endif // GPUI_UI_BUTTON_H_
