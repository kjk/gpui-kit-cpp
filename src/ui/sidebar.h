#ifndef GPUI_SRC_UI_SIDEBAR_H_
#define GPUI_SRC_UI_SIDEBAR_H_
/* Themed sidebar — crates/ui/src/sidebar */

#include "ui/sizing.h"
#include "ui/menu.h"

namespace gpui {

namespace component {

// SidebarCollapsible, the shadcn modes: collapse to icon width, slide out of
// the layout entirely, or refuse to collapse at all.
enum class SidebarCollapsible : uint8_t {
    Icon,
    Offcanvas,
    None
};

// SidebarWrapperLayout: what the box around the sidebar does with its width.
// The width named here is the one it is heading for; the wrapper transitions
// to it over SIDEBAR_TRANSITION_DURATION, as Rust's does.
enum class SidebarWrapperKind : uint8_t {
    // The sidebar sizes itself and the wrapper stays out of the way.
    None,
    // A fixed width, which is what an offcanvas sidebar with no width of its
    // own collapses to.
    Static,
    // The width the wrapper is heading for, which it transitions to.
    Animated
};

// SidebarLayout::new, whole: what a collapsible mode and a collapsed flag come
// to. `expandedWidth` of 0 is Rust's `None` — a sidebar whose width is not in
// pixels, which leaves the wrapper alone.
struct SidebarLayout {
    bool iconCollapsed = false;
    bool offcanvasCollapsed = false;
    // Which end of the wrapper the sidebar sits at, so a sidebar sliding out
    // on one side does not drag its content across.
    bool alignChildToEnd = false;
    SidebarWrapperKind wrapper = SidebarWrapperKind::None;
    float wrapperWidth = 0;
};

SidebarLayout SidebarLayoutFor(SidebarCollapsible collapsible, bool collapsed,
                               float expandedWidth, Side side);

struct SidebarNavigationBuild;
struct SidebarMenuItem;
struct SidebarMenu;
struct SidebarGroup;

// SidebarItem. Rust uses a Clone + Collapsible trait so Sidebar and
// SidebarGroup can contain any one item type. Frame builders here own their
// values in the arena, so the same contract is a POD function table: the
// container supplies the collapsed state and stable path id at render time.
using SidebarItemRender = El* (*)(void* value, Ctx* cx, Str id, bool collapsed);

struct SidebarItem {
    void* value = nullptr;
    SidebarItemRender render = nullptr;

    static SidebarItem New(void* value, SidebarItemRender render);
    static SidebarItem From(SidebarMenuItem* item);
    static SidebarItem From(SidebarMenu* menu);
    static SidebarItem From(SidebarGroup* group);
    bool IsValid() const { return value && render; }
    El* Render(Ctx* cx, Str id, bool collapsed) const;
};

// COLLAPSED_WIDTH: the width an icon-collapsed sidebar keeps.
const float kSidebarCollapsedWidth = 48;

// The keyed state behind one menu item that has children: whether its submenu
// is open. Rust hangs it off `window.use_keyed_state(id)`, and the item's
// click closure captures it along with the caller's handler — which is why
// the handler and the two click rules live here too.
struct SidebarMenuState {
    bool open = false;
    // default_open is what the first render says and nothing after it.
    bool seeded = false;
    bool clickToOpen = false;
    bool clickToToggle = false;
    Listener onClick = {};

    static void OnItemClick(SidebarMenuState* self, Ctx* cx,
                            const ClickEvent* ev);
    static void OnCaretClick(SidebarMenuState* self, Ctx* cx,
                             const ClickEvent* ev);
};

struct SidebarMenuItem {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    IconName icon = IconName::None;
    Str label = {};
    // accessibility_label: the row's accessible name; the label when unset.
    Str accessibilityLabel = {};
    Str accessibilityId = {};
    Listener onClick;
    bool active = false;
    bool disabled = false;
    bool defaultOpen = false;
    bool clickToOpen = false;
    bool clickToToggle = false;
    El* suffix = nullptr;
    ArenaVec<SidebarMenuItem*> children;
    PopupMenu* contextMenu = nullptr;
    // `impl Styled`: the caller's refinement of the row, applied after the
    // item's own styling and before its hover and active states.
    Style style = {};
    uint32_t styleSet = 0;
    // label_style: the refinement of the label's box, independent of the row.
    Style labelStyle = {};
    uint32_t labelStyleSet = 0;
    // Filled in by whatever holds it.
    bool collapsed = false;

    static SidebarMenuItem* New(Ctx* cx, Str label);
    // An ID unique within its menu or parent item keeps focus and expansion
    // on this row when positions change. Unnamed rows use their positions.
    SidebarMenuItem* Id(Str value);
    SidebarMenuItem* Id(uint64_t value);
    SidebarMenuItem* Icon(IconName v);
    SidebarMenuItem* Refine(const Style& v, uint32_t fields);
    SidebarMenuItem* LabelStyle(const Style& v, uint32_t fields);
    SidebarMenuItem* AccessibilityLabel(Str v);
    // The author id platform accessibility clients read.
    SidebarMenuItem* AccessibilityId(Str value);
    SidebarMenuItem* Active(bool v);
    SidebarMenuItem* Disabled(bool v);
    SidebarMenuItem* DefaultOpen(bool v);
    SidebarMenuItem* ClickToOpen(bool v);
    SidebarMenuItem* ClickToToggle(bool v);
    SidebarMenuItem* Suffix(El* e);
    SidebarMenuItem* Child(SidebarMenuItem* item);
    SidebarMenuItem* Children(SidebarMenuItem* const* additions, int count);
    SidebarMenuItem* OnClick(Listener fn);
    // context_menu(..): the menu a right press on this row opens.
    SidebarMenuItem* ContextMenu(PopupMenu* menu);
    // The caller supplies the fallback ID used for an unnamed item.
    El* IntoEl(Str id);

  private:
    Str stableId = {};
    // Settings can open a submenu for the frame that selects its page.
    bool openRequest = false;
    friend struct Settings;
    friend struct SidebarMenu;
    El* IntoEl(Str id, SidebarNavigationBuild* navigation, int parent);
};

struct SidebarMenu : StyledBuilder<SidebarMenu> {
    ArenaVec<SidebarMenuItem*> items;
    bool collapsed = false;
    // A whole StyleRefinement (what the shell's style hands over), applied
    // after the field-masked one above, where Rust's render refines.
    ElRefiner refiner = {};

    SidebarMenu* Child(SidebarMenuItem* item);
    SidebarMenu* Children(SidebarMenuItem* const* additions, int count);
    // Take the keyboard with a handle the caller owns, so they can focus
    // the menu. Without one, the menu keeps its own. The remembered row
    // stays in keyed state.
    SidebarMenu* TrackFocus(FocusHandle handle);
    El* IntoEl(Str id);

  private:
    FocusHandle trackedFocus = {};
    bool hasTrackedFocus = false;
};

struct SidebarGroup {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Str label = {};
    // `menus` remains the compatibility view; `children` is SidebarItem's
    // source-shaped generic content and is what rendering consumes.
    ArenaVec<SidebarMenu*> menus;
    ArenaVec<SidebarItem> children;
    bool collapsed = false;

    El* suffix = nullptr;

    static SidebarGroup* New(Ctx* cx, Str label);
    SidebarGroup* Suffix(El* child);
    SidebarGroup* Child(SidebarMenu* menu);
    SidebarGroup* Child(SidebarMenuItem* item);
    SidebarGroup* Child(SidebarItem item);
    El* IntoEl(Str id);
};

// The header and the footer: a row of children with selected / collapsed
// state, a click and the caller's style, set the same way on both.
template <typename Self>
struct SidebarBandBuilder : SlotBuilder<Self> {
    bool selected = false;
    bool collapsed = false;
    Listener onClick = {};
    ElRefiner refiner = {};

    Self* Selected(bool v) {
        selected = v;
        return static_cast<Self*>(this);
    }
    Self* Collapsed(bool v) {
        collapsed = v;
        return static_cast<Self*>(this);
    }
    Self* OnClick(Listener fn) {
        onClick = fn;
        return static_cast<Self*>(this);
    }
};

struct SidebarHeader : SidebarBandBuilder<SidebarHeader> {
    El* IntoEl();
};

struct SidebarFooter : SidebarBandBuilder<SidebarFooter> {
    El* IntoEl();
};

// The button that collapses the sidebar. The icon says which way it will go
// and which edge it is on.
struct SidebarToggleButton {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    bool collapsed = false;
    Side side = Side::Left;
    Listener onClick;
    // accessibility_label: the default toggle is icon-only, so without one
    // it has no accessible name.
    Str accessibilityLabel = {};
    Str accessibilityId = {};

    static SidebarToggleButton* New(Ctx* cx);
    SidebarToggleButton* Collapsed(bool v);
    SidebarToggleButton* WithSide(Side v);
    SidebarToggleButton* OnClick(Listener fn);
    SidebarToggleButton* AccessibilityLabel(Str v);
    // The author id platform accessibility clients read.
    SidebarToggleButton* AccessibilityId(Str value);
    El* IntoEl();
};

struct Sidebar {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Str id = {};
    El* header = nullptr;
    El* footer = nullptr;
    // `groups` remains for source compatibility with the first C++ surface;
    // generic SidebarItem content is the structural port of Sidebar<E>.
    ArenaVec<SidebarGroup*> groups;
    ArenaVec<SidebarItem> content;
    Side side = Side::Left;
    SidebarCollapsible collapsible = SidebarCollapsible::Icon;
    bool collapsed = false;
    // DEFAULT_WIDTH; COLLAPSED_WIDTH is 48 and not the caller's to set.
    float width = 255;
    Style style = {};
    uint32_t styleSet = 0;
    // A whole StyleRefinement, applied to the sidebar after the field-masked
    // one; its padding is cleared the way Rust clears the style's. A pixel
    // width in it is the expanded width only when W() also says so.
    ElRefiner refiner = {};

    static Sidebar* New(Ctx* cx, Str id);
    Sidebar* WithSide(Side v);
    Sidebar* Collapsible(SidebarCollapsible v);
    Sidebar* Collapsible(bool v);
    Sidebar* Collapsed(bool v);
    Sidebar* Header(El* e);
    Sidebar* Header(SidebarHeader* e);
    Sidebar* Footer(El* e);
    Sidebar* Footer(SidebarFooter* e);
    Sidebar* Child(SidebarGroup* group);
    Sidebar* Child(SidebarMenu* menu);
    Sidebar* Child(SidebarMenuItem* item);
    Sidebar* Child(SidebarItem item);
    Sidebar* W(float px);
    Sidebar* Refine(const Style& v, uint32_t fields);
    El* IntoEl();
};

} // namespace component
} // namespace gpui
#endif // GPUI_SRC_UI_SIDEBAR_H_
