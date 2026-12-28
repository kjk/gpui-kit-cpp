#include "ui/i18n.h"
#include "base/layout_direction.h"
#include "ui/tab.h"
#include "ui/styled.h"
#include "base/dock.h"
#include "base/motion.h"
#include "base/scrollable_mask.h"
#include "gpui/paint.h"
#include "ui/menu.h"

namespace gpui {

namespace component {

// tab_bar.rs names no spring of its own now: the indicator slides under the
// theme's `spring_move`. Rust keeps the box it is coming from in an
// epoch-stamped state; a spring here remembers where it had got to and how
// fast it was going, so what the bar has to keep is only the box it is going
// to.

float TabHeight(TabVariant v, UiSize size) {
    bool under = v == TabVariant::Underline;
    switch (size) {
        case UiSize::XSmall:
            return under ? 26.f : 20.f;
        case UiSize::Small:
            return under ? 30.f : 24.f;
        case UiSize::Large:
            return under ? 44.f : 36.f;
        default:
            return under ? 36.f : 32.f;
    }
}

float TabInnerHeight(TabVariant v, UiSize size) {
    bool boxed = v == TabVariant::Tab || v == TabVariant::Outline ||
                 v == TabVariant::Pill;
    bool shortBox = v == TabVariant::Segmented || v == TabVariant::Folder;
    switch (size) {
        case UiSize::XSmall:
            return boxed ? 18.f : shortBox ? 16.f : 20.f;
        case UiSize::Small:
            return boxed ? 22.f : shortBox ? 18.f : 22.f;
        case UiSize::Large:
            return boxed ? 36.f : shortBox ? 28.f : 32.f;
        default:
            switch (v) {
                case TabVariant::Tab:
                    return 30.f;
                case TabVariant::Outline:
                case TabVariant::Pill:
                    return 26.f;
                case TabVariant::Segmented:
                case TabVariant::Folder:
                    return 24.f;
                default:
                    return 26.f;
            }
    }
}

float TabPadX(TabVariant v, UiSize size) {
    // Underline has no padding of its own; the bar's gap does that job.
    // A folder tab pads its content from FolderTabMetrics instead.
    if (v == TabVariant::Underline || v == TabVariant::Folder) {
        return 0;
    }
    switch (size) {
        case UiSize::XSmall:
            return 8.f;
        case UiSize::Small:
            return 10.f;
        case UiSize::Large:
            return 16.f;
        default:
            return 12.f;
    }
}

float TabMarginTop(TabVariant v, UiSize size) {
    if (v != TabVariant::Underline) {
        return 0;
    }
    switch (size) {
        case UiSize::XSmall:
            return 1.f;
        case UiSize::Small:
            return 2.f;
        case UiSize::Large:
            return 5.f;
        default:
            return 3.f;
    }
}

float TabMarginBottom(TabVariant v, UiSize size) {
    if (v != TabVariant::Underline) {
        return 0;
    }
    return TabMarginTop(v, size) + 1.f;
}

float TabBarGap(TabVariant v, UiSize size) {
    switch (v) {
        case TabVariant::Tab:
            return 0;
        case TabVariant::Pill:
            return 4.f;
        case TabVariant::Segmented:
            return 2.f;
        case TabVariant::Underline:
            // The same as the tab's own padding would have been, which is
            // what Rust says where it writes this out.
            switch (size) {
                case UiSize::XSmall:
                    return 10.f;
                case UiSize::Small:
                    return 12.f;
                case UiSize::Large:
                    return 20.f;
                default:
                    return 16.f;
            }
        case TabVariant::Folder:
            // Room for the separator that sits between two folder tabs.
            return 4.f;
        default:
            // Outline takes the default gap.
            switch (size) {
                case UiSize::XSmall:
                case UiSize::Small:
                    return 8.f;
                case UiSize::Large:
                    return 16.f;
                default:
                    return 12.f;
            }
    }
}

float TabBarPadX(TabVariant v, UiSize size) {
    if (v != TabVariant::Segmented) {
        return 0;
    }
    switch (size) {
        case UiSize::XSmall:
            return 2.f;
        case UiSize::Small:
            return 3.f;
        default:
            return 4.f;
    }
}

float TabBarRadius(TabVariant v, UiSize size, float radius, float radiusLg) {
    if (v != TabVariant::Segmented) {
        return 0;
    }
    return (size == UiSize::XSmall || size == UiSize::Small) ? radius
                                                             : radiusLg;
}

float TabRadius(TabVariant v, UiSize size, float radius, float radiusLg) {
    if (v == TabVariant::Outline || v == TabVariant::Pill) {
        // Fully round: Rust asks for 99px and lets the height cap it.
        return 99.f;
    }
    return TabBarRadius(v, size, radius, radiusLg);
}

static FolderTabMetrics FolderTabMetricsFor(UiSize size, float radius,
                                            float radiusLg, float remScale) {
    FolderTabMetrics m;
    float themeR = radiusLg;
    switch (size) {
        case UiSize::XSmall:
            m.topPadding = 2.f;
            m.paddingX = 8.f;
            m.separatorHeight = 12.f;
            themeR = radius;
            break;
        case UiSize::Small:
            m.topPadding = 4.f;
            m.paddingX = 8.f;
            m.separatorHeight = 12.f;
            themeR = radius;
            break;
        case UiSize::Large:
            m.topPadding = 8.f;
            m.paddingX = 16.f;
            m.separatorHeight = 16.f;
            themeR = radiusLg;
            break;
        default:
            m.topPadding = 4.f;
            m.paddingX = 12.f;
            m.separatorHeight = 16.f;
            themeR = radiusLg;
            break;
    }
    // Past a third of the height a curve reaches under its neighbor's
    // hover fill.
    float cap = TabHeight(TabVariant::Folder, size) * remScale / 3.f;
    m.radius = themeR < cap ? themeR : cap;
    m.topPadding *= remScale;
    m.paddingX *= remScale;
    m.separatorHeight *= remScale;
    return m;
}

FolderTabMetrics FolderTabMetricsFor(UiSize size, float radius,
                                     float radiusLg) {
    return FolderTabMetricsFor(size, radius, radiusLg, 1.f);
}

float TabOverhang(TabVariant v, UiSize size, float radius, float radiusLg) {
    if (v != TabVariant::Folder) {
        return 0;
    }
    return FolderTabMetricsFor(size, radius, radiusLg).radius;
}

float TabInnerRadius(TabVariant v, UiSize size, float radius, float radiusLg) {
    if (v != TabVariant::Segmented) {
        return 0;
    }
    float outer = TabBarRadius(v, size, radius, radiusLg);
    float inset = size == UiSize::Large ? 3.f : 2.f;
    float r = outer - inset;
    return r > 0 ? r : 0;
}

Tab* Tab::New(Ctx* cx) {
    return New(cx, {});
}
Tab* Tab::New(Ctx* cx, Str label) {
    Tab* tab = ArenaNew<Tab>(cx->a);
    tab->a = cx->a;
    tab->cx = cx;
    tab->label = label;
    return tab;
}
Tab* Tab::Label(Str value) {
    label = value;
    return this;
}
Tab* Tab::AriaLabel(Str value) {
    ariaLabel = value;
    return this;
}
Tab* Tab::AccessibilityId(Str value) {
    accessibilityId = value;
    return this;
}
Tab* Tab::Icon(IconName value) {
    icon = value;
    return this;
}
Tab* Tab::Prefix(El* value) {
    prefix = value;
    return this;
}
Tab* Tab::Suffix(El* value) {
    suffix = value;
    return this;
}
Tab* Tab::Child(El* value) {
    if (value) {
        children.Append(a, value);
    }
    return this;
}
Tab* Tab::MenuTitle(El* (*fn)(Ctx* cx, void* user), void* user) {
    menuTitle = fn;
    menuTitleUser = user;
    return this;
}
Tab* Tab::Disabled(bool value) {
    disabled = value;
    return this;
}
Tab* Tab::Selected(bool value) {
    selected = value;
    return this;
}
Tab* Tab::OnClick(Listener value) {
    onClick = value;
    return this;
}
Tab* Tab::WithVariant(TabVariant value) {
    variant = value;
    return this;
}
Tab* Tab::Outline() {
    return WithVariant(TabVariant::Outline);
}
Tab* Tab::Pill() {
    return WithVariant(TabVariant::Pill);
}
Tab* Tab::Segmented() {
    return WithVariant(TabVariant::Segmented);
}
Tab* Tab::Underline() {
    return WithVariant(TabVariant::Underline);
}
Tab* Tab::Folder() {
    return WithVariant(TabVariant::Folder);
}
Tab* Tab::WithSize(UiSize value) {
    size = value;
    return this;
}
Tab* Tab::Flex1() {
    flex1 = true;
    return this;
}
Tab* Tab::MaxWidth(float value) {
    maxWidth = value;
    return this;
}
Tab* Tab::TabBarPrefix(bool value) {
    tabBarPrefix = value;
    return this;
}
Tab* Tab::Refine(const Style& value, uint32_t fields) {
    StyleApplyFields(&style, value, fields);
    styleSet |= fields;
    return this;
}

static El* FindTabById(El* root, Str id) {
    if (!root) {
        return nullptr;
    }
    if (base::StrEq(root->id, id)) {
        return root;
    }
    for (El* child = root->first; child; child = child->next) {
        if (El* found = FindTabById(child, id)) {
            return found;
        }
    }
    return nullptr;
}

El* Tab::IntoEl() {
    // Use the same rendering path as a TabBar so the state tables cannot
    // drift. The returned node is the tab itself; the two temporary layout
    // wrappers remain harmless frame-arena allocations.
    TabBar* bar = TabBar::New(cx, StrL("standalone-tab"));
    bar->items.Append(a, *this);
    bar->variant = variant;
    bar->size = size;
    bar->maxWidth = maxWidth;
    El* root = bar->IntoEl();
    return FindTabById(root, StrL("0"));
}

TabBar* TabBar::New(Ctx* cx) {
    return New(cx, StrL("tabs"));
}
TabBar* TabBar::New(Ctx* cx, Str id) {
    Arena* a = cx->a;
    TabBar* t = ArenaNew<TabBar>(a);
    t->a = a;
    t->cx = cx;
    t->id = id;
    t->lastEmptySpace = Div(a)->W(Rems(cx, 0.75f))->Shrink0(); // w_3
    return t;
}
TabBar* TabBar::Child(component::Tab* child) {
    if (child) {
        items.Append(a, *child);
    }
    return this;
}
TabBar* TabBar::Child(Str label) {
    return Tab(label);
}
TabBar* TabBar::Tab(Str label) {
    return Tab(label, IconName::None, false);
}
TabBar* TabBar::Tab(Str label, IconName icon, bool disabled) {
    component::Tab it;
    it.a = a;
    it.cx = cx;
    it.label = label;
    it.icon = icon;
    it.disabled = disabled;
    items.Append(a, it);
    return this;
}
TabBar* TabBar::W(float v) {
    width = v;
    return this;
}
TabBar* TabBar::WFill() {
    width = kFill;
    return this;
}
TabBar* TabBar::Flex1() {
    if (len(items) > 0) {
        items[len(items) - 1].flex1 = true;
    }
    return this;
}
TabBar* TabBar::AriaLabel(Str label) {
    if (len(items) > 0) {
        items[len(items) - 1].ariaLabel = label;
    }
    return this;
}
TabBar* TabBar::Disabled(int ix, bool v) {
    if (ix >= 0 && ix < len(items)) {
        items[ix].disabled = v;
    }
    return this;
}
TabBar* TabBar::Selected(int i) {
    selected = i;
    return this;
}
TabBar* TabBar::OnChange(Listener fn) {
    onChange = fn;
    return this;
}
TabBar* TabBar::OnClick(Listener fn) {
    return OnChange(fn);
}
TabBar* TabBar::OnReorder(Listener fn) {
    onReorder = fn;
    return this;
}
TabBar* TabBar::ContextMenu(TabContextMenuFn fn, void* user) {
    contextMenu = fn;
    contextMenuUser = user;
    return this;
}
TabBar* TabBar::Variant(TabVariant v) {
    variant = v;
    return this;
}
TabBar* TabBar::WithVariant(TabVariant v) {
    return Variant(v);
}
TabBar* TabBar::Outline() {
    return Variant(TabVariant::Outline);
}
TabBar* TabBar::Pill() {
    return Variant(TabVariant::Pill);
}
TabBar* TabBar::Segmented() {
    return Variant(TabVariant::Segmented);
}
TabBar* TabBar::Underline() {
    return Variant(TabVariant::Underline);
}
TabBar* TabBar::Folder() {
    return Variant(TabVariant::Folder);
}
TabBar* TabBar::Size(UiSize v) {
    size = v;
    return this;
}
TabBar* TabBar::WithSize(UiSize v) {
    return Size(v);
}
TabBar* TabBar::MaxWidth(float v) {
    maxWidth = v;
    return this;
}
TabBar* TabBar::Prefix(El* e) {
    prefix = e;
    return this;
}
TabBar* TabBar::Suffix(El* e) {
    suffix = e;
    return this;
}
TabBar* TabBar::LastEmptySpace(El* e) {
    lastEmptySpace = e;
    return this;
}
TabBar* TabBar::Menu(bool v) {
    menu = v;
    return this;
}
TabBar* TabBar::MenuWhenOverflowing() {
    menuWhenOverflowing = true;
    return this;
}
TabBar* TabBar::TrackScroll(int scrollKey, float offset, Listener fn) {
    trackScroll = true;
    scrollId = scrollKey;
    scrollX = offset;
    onScroll = fn;
    return this;
}
TabBar* TabBar::Refine(const Style& value, uint32_t fields) {
    StyleApplyFields(&style, value, fields);
    styleSet |= fields;
    return this;
}

// Nothing painted: `a == 0` is what says a style leaves this part alone,
// which is Rust's `theme.transparent`.
const Rgba kTabNone = {0, 0, 0, 0};

// TabStyle: the four states of a variant, as Rust's normal / hovered /
// selected / disabled return them. `bg` is the tab's own box, `innerBg` the
// box around the label — Segmented paints the selected tab there so the strip
// underneath keeps its own background.
struct TabStyle {
    Rgba fg = {};
    Background bg = kTabNone;
    Background innerBg = kTabNone;
    Rgba borderColor = kTabNone;
    float borderT = 0;
    float borderL = 0;
    float borderR = 0;
    float borderB = 0;
    bool shadow = false;
};

static bool TabHasFill(Background b) {
    return b.gradient || b.color.a != 0;
}

static TabStyle TabNormal(TabVariant v, const Theme& th) {
    TabStyle s;
    switch (v) {
        case TabVariant::Tab:
            s.fg = th.tabFg;
            s.borderL = s.borderR = 1;
            break;
        case TabVariant::Outline:
            s.fg = th.tabFg;
            // Edges::all(px(1.)): an outline tab is ringed, not underlined.
            s.borderT = s.borderL = s.borderR = s.borderB = 1;
            s.borderColor = th.border;
            break;
        case TabVariant::Pill:
            s.fg = th.foreground;
            break;
        case TabVariant::Segmented:
            s.fg = th.tabFg;
            break;
        case TabVariant::Underline:
            s.fg = th.tabFg;
            s.borderB = 2;
            break;
        case TabVariant::Folder:
            // The selected shape and the hover fill are painted as children.
            s.fg = th.tabFg;
            break;
    }
    return s;
}

static TabStyle TabSelected(TabVariant v, const Theme& th) {
    TabStyle s = TabNormal(v, th);
    switch (v) {
        case TabVariant::Tab:
            s.fg = th.tabActiveFg;
            s.bg = th.tabActiveBg;
            s.borderColor = th.border;
            break;
        case TabVariant::Outline:
            s.fg = th.primary;
            s.borderColor = th.primary;
            break;
        case TabVariant::Pill:
            s.fg = th.primaryFg;
            s.bg = th.tokens.primary;
            break;
        case TabVariant::Segmented:
            s.fg = th.tabActiveFg;
            s.innerBg = th.tokens.background;
            s.shadow = true;
            break;
        case TabVariant::Underline:
            s.fg = th.tabActiveFg;
            s.borderColor = th.primary;
            break;
        case TabVariant::Folder:
            s.fg = th.tabActiveFg;
            break;
    }
    return s;
}

Rgba TabForeground(TabVariant v, bool selected, const Theme& th) {
    return (selected ? TabSelected(v, th) : TabNormal(v, th)).fg;
}

static TabStyle TabHovered(TabVariant v, bool selected, const Theme& th) {
    TabStyle s = TabNormal(v, th);
    switch (v) {
        case TabVariant::Tab:
            s.fg = th.tabActiveFg;
            break;
        case TabVariant::Outline:
            s.fg = th.secondaryFg;
            s.bg = th.secondaryHover;
            break;
        case TabVariant::Pill:
            s.fg = th.secondaryFg;
            s.bg = th.tokens.secondary;
            break;
        case TabVariant::Segmented:
            s.fg = th.tabActiveFg;
            s.innerBg = selected ? th.tokens.background : Background(kTabNone);
            break;
        case TabVariant::Underline:
            s.fg = th.tabActiveFg;
            break;
        case TabVariant::Folder:
            s.fg = th.tabActiveFg;
            break;
    }
    return s;
}

static TabStyle TabDisabled(TabVariant v, bool selected, const Theme& th) {
    TabStyle s = selected ? TabSelected(v, th) : TabNormal(v, th);
    // The enabled look at DISABLED_OPACITY. A selected pill's text sits on
    // the fill, so it is composited onto the theme background.
    s.fg = selected && v == TabVariant::Pill
               ? DisabledOnFill(s.fg, th)
               : RgbaOpacity(s.fg, kDisabledOpacity);
    s.bg = BackgroundOpacity(s.bg, kDisabledOpacity);
    s.innerBg = BackgroundOpacity(s.innerBg, kDisabledOpacity);
    s.borderColor = RgbaOpacity(s.borderColor, kDisabledOpacity);
    s.shadow = false;
    return s;
}

// Control-point distance that makes a cubic Bezier a quarter circle.
static constexpr float kQuarterCircle = 0.5522848f;

// Tab::folder_fill: what marks a folder tab as selected or hovered. The bar
// paints it behind the tab, since a tab paints its children over its focus
// ring. It reads the box of the tab, which its item can be larger than.
struct FolderShapePaint {
    const El* tab = nullptr;
    float curve = 0;
    float topPadding = 0;
    bool selected = false;
    Rgba bg = {};
};

struct FolderHover {
    int ix = -1;

    static void OnHover(FolderHover* self, Ctx* cx, const HoverEvent* ev,
                        int64_t arg) {
        int ix = (int)arg;
        int next = self->ix;
        if (ev && ev->hovered) {
            next = ix;
        } else if (self->ix == ix) {
            next = -1;
        }
        if (next != self->ix) {
            self->ix = next;
            Notify(cx);
        }
    }
};

static void QuarterCircleTo(Path* path, float x0, float y0, float cx, float cy,
                            float x1, float y1) {
    PathCubicTo(path, x0 + (cx - x0) * kQuarterCircle,
                y0 + (cy - y0) * kQuarterCircle,
                x1 + (cx - x1) * kQuarterCircle,
                y1 + (cy - y1) * kQuarterCircle, x1, y1);
}

// The selected folder tab: rounded on top and curving out at the bottom,
// traced after Chrome's tab path. It is wider than the tab by the curve on
// each side.
static void PaintFolderTab(PaintCtx* ctx, El*, void* user) {
    FolderShapePaint* shape = (FolderShapePaint*)user;
    if (!ctx || !shape || !shape->tab) {
        return;
    }
    const El* e = shape->tab;
    if (!shape->selected) {
        FillRound(ctx, e->x, e->y, e->w, e->h - shape->topPadding, shape->curve,
                  shape->bg);
        return;
    }
    float curve = shape->curve;
    if (curve <= 0) {
        return;
    }
    float tabLeft = e->x;
    float tabRight = e->x + e->w;
    float top = e->y;
    float bottom = e->y + e->h;
    float left = tabLeft - curve;
    float right = tabRight + curve;
    // Like Chrome, keep at least a third of the top flat on narrow tabs.
    float radius = e->w / 3.f;
    if (radius < 0) {
        radius = 0;
    }
    if (radius > curve) {
        radius = curve;
    }
    if (Path* path = PathNew(ctx, true)) {
        PathMoveTo(path, left, bottom);
        QuarterCircleTo(path, left, bottom, tabLeft, bottom, tabLeft,
                        bottom - curve);
        PathLineTo(path, tabLeft, top + radius);
        QuarterCircleTo(path, tabLeft, top + radius, tabLeft, top,
                        tabLeft + radius, top);
        PathLineTo(path, tabRight - radius, top);
        QuarterCircleTo(path, tabRight - radius, top, tabRight, top, tabRight,
                        top + radius);
        PathLineTo(path, tabRight, bottom - curve);
        QuarterCircleTo(path, tabRight, bottom - curve, tabRight, bottom, right,
                        bottom);
        PathClose(path);
        PathFill(ctx, path, shape->bg);
        PathFree(path);
    }
}

static void RecordTabBound(PaintCtx*, El* e, void* user) {
    if (user) {
        *(Bounds*)user = e->Bounds();
    }
}

// tab_bar.rs TabIndicatorBounds: where the last frame laid out the tabs, and
// where render placed the indicator.
//
// The indicator's place is its left edge from the start edge of the first
// tab, which stays put when tabs are added or removed at the end, and its
// width. It is painted behind every tab. The first tab's layout is known by
// the time the bar is prepainted, so the two never disagree for a frame: that
// is what Rust's RtlIndicatorPart is for, and it serves both directions here.
struct TabIndicatorState {
    // One for each tab, empty before it is measured.
    Vec<Bounds> tabs;
    // Whether the bar had a width when they were.
    bool hasWidth = false;
    // The direction the tabs were laid out in.
    bool rtl = false;
    // Whether the last render drew it. The springs start over after a break.
    bool shown = false;
    // The place it is heading for. No width before the tabs were measured.
    float toLeft = 0;
    float toWidth = 0;

    ~TabIndicatorState() { VecReset(tabs); }

    void Resize(int n, bool isRtl) {
        // The other direction places every tab elsewhere, so the indicator
        // starts anew once they are measured, as on the bar's first frame.
        if (rtl != isRtl) {
            rtl = isRtl;
            VecClear(tabs);
        }
        int old = len(tabs);
        VecResize(tabs, n);
        for (int i = old; i < n; i++) {
            tabs[i] = {};
        }
    }

    float Start() const { return rtl ? tabs[0].Right() : tabs[0].x; }

    bool Place(int ix, float* left, float* width) const {
        if (ix < 0 || ix >= len(tabs)) {
            return false;
        }
        *left = tabs[ix].x - Start();
        *width = tabs[ix].w;
        return true;
    }
};

struct TabIndicatorFrame {
    TabIndicatorState* state = nullptr;
    Window* win = nullptr;
    El* strip = nullptr;
    El** tabs = nullptr;
    int count = 0;
    int selected = -1;
    // Null when render had no place for it.
    El* indicator = nullptr;
    float left = 0;
};

// Measures the tabs and puts the indicator beside the first one. When the
// selected tab is measured elsewhere than its indicator, on the bar's first
// frame above all, the view renders again on the next frame. Not while the
// bar has no width: render leaves the indicator where it was then.
static void TabIndicatorPrePaint(PaintCtx*, El*, void* user) {
    auto* frame = (TabIndicatorFrame*)user;
    TabIndicatorState* state = frame->state;
    for (int i = 0; i < frame->count; i++) {
        state->tabs[i] = frame->tabs[i]->Bounds();
    }
    state->hasWidth = frame->strip->w > 0;
    if (frame->indicator) {
        frame->indicator->x = state->Start() + frame->left;
    }
    float left = 0;
    float width = 0;
    if (state->hasWidth && state->Place(frame->selected, &left, &width) &&
        (left != state->toLeft || width != state->toWidth)) {
        WindowRequestAnimationFrame(frame->win);
    }
}

// How much of the neighbouring tab a click leaves showing.
static float TabRevealPeek(UiSize size) {
    switch (size) {
        case UiSize::XSmall:
        case UiSize::Small:
            return 24.f;
        case UiSize::Large:
            return 40.f;
        default:
            return 32.f;
    }
}

enum class RtlStart : uint8_t {
    Pending,
    Asked,
    Started
};

struct TabBarScrollState {
    float offset = 0;
    TabRevealRun run = {};
    float peek = 32.f;
    uint32_t motionKey = 0;
    Vec<Listener> clicks;
    Vec<Bounds> tabs;
    Bounds viewport = {};
    float contentW = 0;
    float geomScroll = 0;
    bool hasStrip = false;
    bool rtl = false;
    RtlStart rtlStart = RtlStart::Pending;
    TabOverflowMenu overflowMenu = {};
    // Set by a render that wants overflowMenu measured in its own frame.
    Window* measureMenu = nullptr;

    ~TabBarScrollState() {
        VecReset(clicks);
        VecReset(tabs);
    }

    static void OnScroll(TabBarScrollState* self, Ctx* cx,
                         const ScrollEvent* ev) {
        self->offset = ev->offsetX;
        Notify(cx);
    }

    static void RecordStrip(PaintCtx*, El* e, void* user) {
        TabBarScrollState* self = (TabBarScrollState*)user;
        if (!self) {
            return;
        }
        self->viewport = e->Bounds();
        self->contentW = e->contentW;
        self->geomScroll = e->scrollX;
        self->hasStrip = e->w > 0;
        if (self->measureMenu) {
            self->overflowMenu
                .Measured(self->measureMenu, self->contentW, self->viewport.w);
        }
    }

    static TabRevealBox Unscrolled(Bounds screen, float scrollX) {
        TabRevealBox box;
        box.left = screen.x + scrollX;
        box.right = screen.x + screen.w + scrollX;
        return box;
    }

    static void Start(TabBarScrollState* self, Ctx* cx, int ix) {
        if (!self->hasStrip || ix < 0 || ix >= len(self->tabs)) {
            return;
        }
        float scrollX = self->geomScroll;
        float maxScroll = self->contentW - self->viewport.w;
        if (maxScroll < 0) {
            maxScroll = 0;
        }
        TabRevealBox view;
        view.left = self->viewport.x;
        view.right = self->viewport.x + self->viewport.w;
        int left = self->rtl ? ix + 1 : ix - 1;
        int right = self->rtl ? ix - 1 : ix + 1;
        bool hasPrev = left >= 0 && left < len(self->tabs);
        bool hasNext = right >= 0 && right < len(self->tabs);
        float to = TabRevealOffset(
            -scrollX, maxScroll, view, Unscrolled(self->tabs[ix], scrollX),
            hasPrev,
            hasPrev ? Unscrolled(self->tabs[left], scrollX) : TabRevealBox{},
            hasNext,
            hasNext ? Unscrolled(self->tabs[right], scrollX) : TabRevealBox{},
            self->peek, self->rtl);

        float current = -scrollX;
        if (!self->run.active && to == current) {
            return;
        }
        if (self->run.active) {
            self->run.to = to;
        } else {
            self->run.active = true;
            self->run.to = to;
            self->run.hasLast = false;
        }
        Notify(cx);
    }

    static void OnTabClick(TabBarScrollState* self, Ctx* cx,
                           const ClickEvent* ev, int64_t packed) {
        int ix = (int)packed;
        Start(self, cx, ix);
        if (ix >= 0 && ix < len(self->clicks) && self->clicks[ix].IsValid()) {
            ListenerCall(cx->app, cx->win, self->clicks[ix], ev);
        }
    }
};

// TabBar::menu's "more" button: an xsmall ghost with a caret, whose dropdown
// is the tab list itself. Each row runs the same handler as the visible
// tab: the bar's callback when one is set, otherwise the tab's own, and
// the reveal into view that both already go through.
static El* TabMenuButton(TabBar* tabs, const Theme&, float,
                         Entity<TabBarScrollState> scroll) {
    Ctx* cx = tabs->cx;
    // The button and its menu are built inside the bar, so the bar's name is
    // what tells one strip's overflow menu from another's.
    IdScope scope(cx, tabs->id);
    Str menuId = StrL("menu");
    Entity<PopupMenuState> st = PopupMenuStateFor(cx, menuId);
    if (PopupMenuState* s = st.Get(cx)) {
        // No window means no scroll entity to reveal through. The bar
        // callback is then the only one the menu can reach.
        if (!scroll.IsValid()) {
            s->onConfirm = tabs->onChange;
        }
    }
    PopupMenu* menu = PopupMenu::New(cx, menuId, st)->Scrollable();
    int i = -1;
    for (const component::Tab& it : tabs->items) {
        i++;
        // A tab with no label is an icon-only one; Rust puts the icon in the
        // row, and falls back to "Unnamed" when there is neither.
        if (it.label.s) {
            menu->MenuWithCheck(it.label, i == tabs->selected);
        } else if (it.icon != IconName::None) {
            menu->Element(IconEl(cx->a, it.icon, Rems(cx, 1.f)));
            menu->Checked(i == tabs->selected);
        } else if (it.menuTitle) {
            // Cut a long title as a label row does.
            El* title = it.menuTitle(cx, it.menuTitleUser);
            menu->Element(Div(cx->a)->Flex1()->MinW(0)->Truncate()->Child(
                title ? title : TextEl(cx->a, Tr("Dock.Unnamed"))));
            menu->Checked(i == tabs->selected);
        } else {
            menu->MenuWithCheck(Tr("Dock.Unnamed"), i == tabs->selected);
        }
        if (it.disabled) {
            menu->Disabled(true);
        } else if (scroll.IsValid()) {
            menu->OnClick(ListenTo(scroll, &TabBarScrollState::OnTabClick, i));
        }
    }
    return DropdownMenu::New(cx, StrL("more"))
        ->Trigger(Button::New(cx, StrL("more-btn"))
                      ->Ghost()
                      ->WithSize(UiSize::XSmall)
                      ->DropdownCaret()
                      ->IntoEl())
        ->Menu(menu)
        ->AnchorRight()
        ->IntoEl();
}

struct TabContextMenuData {
    TabContextMenuFn build;
    void* user;
    EntityId owner;
    uint32_t path;
    Str id;
    int index;
};

static bool TabContextMenuHasItems(Ctx* cx, void* data,
                                   Entity<PopupMenuState> state) {
    auto* context = static_cast<TabContextMenuData*>(data);
    if (!context) return false;
    Ctx buildCx = *cx;
    buildCx.self = context->owner;
    buildCx.path = context->path;
    PopupMenu* menu = PopupMenu::New(&buildCx, context->id, state);
    menu = context->build(context->user, &buildCx, context->index, menu);
    return menu && len(menu->items) > 0;
}

// The drag payload for reordering bar tabs. The index travels on the payload;
// this host is which bar it belongs to, and it keeps the caller's callback.
static const Str kTabBarDrag = StrL("TabBarDrag");

struct TabReorderHost {
    Listener onReorder;

    static void OnDrop(TabReorderHost* self, Ctx* cx, const DropEvent* ev,
                       int64_t ix) {
        if (!self || !self->onReorder.IsValid() || !ev) {
            return;
        }
        // The index counts in the tabs of the bar the drag started from, so
        // only that bar takes the drop.
        if (ev->drag.data != self) {
            return;
        }
        TabReorderEvent order;
        order.from = ev->drag.ix;
        order.to = TabBarReorderTo(
            ev->drag.ix, (int)ix,
            TabBarDropsAfter(ev->x, ev->el, LayoutIsRtl(cx->app)));
        ListenerCall(cx->app, cx->win, self->onReorder, &order);
    }
};

static El* TabReorderGhost(Ctx* cx, Str label, UiSize size) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    // GPUI draws the preview outside Root, which sets the font of everything
    // else in the window.
    El* ghost = Div(a)
                    ->Id(StrL("tab-bar-drag-preview"))
                    ->Cursor(CursorKind::OpenHand)
                    ->PadX(Rems(cx, 0.75f))
                    ->PadY(Rems(cx, 0.25f))
                    ->FontFamily(th.fontFamily)
                    ->Font(UiFontPx(size))
                    ->Border(1, th.border)
                    ->Radius(th.radius)
                    ->Bg(th.tokens.tabActiveBg)
                    ->Fg(th.tabFg)
                    ->Opacity(0.75f);
    if (label.s) {
        ghost->MaxW(Rems(cx, kDragPreviewMaxWidthRem))
            ->Truncate()
            ->Child(TextEl(a, label)->Font(UiFontPx(size))->Fg(th.tabFg));
    } else {
        // Nothing to fit, as for a tab with only an icon.
        ghost->W(Rems(cx, 6.f));
    }
    return ghost;
}

static El* AttachTabContextMenu(TabBar* bar, El* tab, int index) {
    Ctx* cx = bar->cx;
    IdScope scope(cx, bar->id);
    Str id = ElementIdNamed(cx->a, StrL("tab-context"), (uint64_t)index);
    PopupMenu* menu = PopupMenu::New(cx, id);
    // Test the builder on activation and rebuild the open menu's frame-owned
    // items while it is visible. Closed tabs never evaluate their builders.
    if (const auto* state = menu->state.Get(cx); state && state->open) {
        if (PopupMenu* built =
                bar->contextMenu(bar->contextMenuUser, cx, index, menu)) {
            built->state = menu->state;
            menu = built;
        }
    }
    // Attach to the tab itself so its flex item, bounds hooks and folder
    // hover host keep their geometry. The tab list resolves the same focus
    // path for its roving keyboard selection.
    auto* trigger = ContextMenuExt::Wrap(cx, id, tab->PathFocus(tab->id), menu);
    if (auto* state = trigger->state.Get(cx)) {
        state->canOpen = &TabContextMenuHasItems;
        state->openData = ArenaNew<TabContextMenuData>(
            cx->a, TabContextMenuData{bar->contextMenu, bar->contextMenuUser,
                                      cx->self, cx->path, id, index});
    }
    return trigger->IntoEl();
}

// No corner is negative, so this tells a radius the caller set from none.
static const float kUnsetRadius = -1.f;

// refine_style with only corner_radii set. A null source set none.
static void CopyCorners(El* to, const El* from) {
    if (!from) return;
    to->style.radius = from->style.radius;
    to->style.corners = from->style.corners;
    to->style.hasCorners = from->style.hasCorners;
}

El* TabBar::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    // The metric helpers return the equivalent lengths at a 16 px rem.
    float remScale = Rems(cx, 1.f) / 16.f;
    float h = TabHeight(variant, size) * remScale;
    float innerH = TabInnerHeight(variant, size) * remScale;
    float padX = TabPadX(variant, size) * remScale;
    float gap = TabBarGap(variant, size) * remScale;
    float barPadX = TabBarPadX(variant, size) * remScale;
    float barRadius = TabBarRadius(variant, size, th.radius, th.radius * 1.5f);
    float radius = TabRadius(variant, size, th.radius, th.radius * 1.5f);
    float innerRadius =
        TabInnerRadius(variant, size, th.radius, th.radius * 1.5f);
    float font = UiFontPx(size);
    bool folder = variant == TabVariant::Folder;
    bool rtl = LayoutIsRtl(cx->app);
    FolderTabMetrics folderM =
        folder ? FolderTabMetricsFor(size, th.radius, th.radiusLg, remScale)
               : FolderTabMetrics{};

    El* bar = gpui::Tabs::New(cx, id)
                  ->FlexRowDir(cx->app)
                  ->ItemsCenter()
                  ->W(width)
                  ->H(h)
                  ->Radius(barRadius);
    bar->reverseTabOrder = rtl;
    if (variant == TabVariant::Tab || folder) {
        bar->Bg(th.tokens.tabBar);
    } else if (variant == TabVariant::Segmented) {
        bar->Bg(th.tokens.tabBarSegmented);
    }
    if (folder) {
        // The strip's top padding sits above the tabs, so the bar grows by
        // it. Prefix and suffix stay centered on that full height.
        bar->H(h + folderM.topPadding);
    }
    if (barPadX > 0) {
        bar->PadX(barPadX);
    }
    // The strip's own bottom border, which the folder and underline looks
    // share; Rust draws it as an absolute child so the tabs sit over it.
    if (variant == TabVariant::Tab || variant == TabVariant::Underline) {
        bar->BorderB(1, th.border);
    }
    bar->Refine(style, styleSet);
    if (prefix) {
        bar->Child(prefix);
    }

    // h_flex().id("tabs").flex_1().overflow_x_hidden(): the strip gives way
    // before the bar does, so a suffix and the overflow menu keep their place
    // when there are more tabs than fit.
    El* viewport = Div(a)
                       ->Id(StrL("tabs"))
                       ->FlexRow()
                       ->ItemsCenter()
                       ->Flex1()
                       ->H(kFill)
                       ->ClipX();
    if (barPadX > 0) {
        // Expand the clipping box into the bar's padding, then put its
        // content origin back. This leaves every tab where it was while the
        // segmented indicator's horizontal shadow gets room to fall off.
        viewport->MarginX(-barPadX)->PadX(barPadX);
    }
    float activeScrollX = scrollX;
    int activeScrollId = scrollId;
    Listener activeOnScroll = onScroll;
    Entity<TabBarScrollState> scrollEntity = {};
    TabBarScrollState* scrollState = nullptr;
    if (cx->win) {
        scrollEntity = ElementStateEntity<TabBarScrollState>(
            cx, id, StrL("gpui::component::TabBarScrollState"));
        scrollState = scrollEntity.Get(cx);
    }
    if (scrollState) {
        scrollState->measureMenu = nullptr;
        if (menuWhenOverflowing && !menu) {
            menu = scrollState->overflowMenu
                       .Resolve(scrollState->hasStrip, scrollState->contentW,
                                scrollState->viewport.w, rtl);
            scrollState->measureMenu = cx->win;
        }
        if (!trackScroll) {
            activeScrollX = scrollState->offset;
            activeScrollId = HashClickId(id);
            activeOnScroll =
                ListenTo(scrollEntity, &TabBarScrollState::OnScroll);
        }
        float startX = activeScrollX;
        if (rtl && scrollState->rtlStart != RtlStart::Started) {
            if (scrollState->hasStrip) {
                if (startX == 0) {
                    startX = std::max(
                        0.f, scrollState->contentW - scrollState->viewport.w);
                }
                scrollState->rtlStart = RtlStart::Started;
            } else if (scrollState->rtlStart == RtlStart::Pending) {
                scrollState->rtlStart = RtlStart::Asked;
                WindowRequestAnimationFrame(cx->win);
            }
        }
        startX = scrollState->overflowMenu.Shifted(
            startX, scrollState->contentW, scrollState->viewport.w);
        // A click from the previous frame is still travelling. Only that
        // click moves the strip after its initial offset is resolved.
        float next =
            TabRevealStep(cx, MotionId(id, StrL("reveal")), &scrollState->run,
                          startX, th.motion.springMove);
        if (next != activeScrollX) {
            activeScrollX = next;
            if (trackScroll) {
                if (onScroll.IsValid()) {
                    ScrollEvent ev = {};
                    ev.id = scrollId;
                    ev.offsetX = next;
                    ListenerCall(cx->app, cx->win, onScroll, &ev);
                }
            } else {
                scrollState->offset = next;
            }
        }
        scrollState->peek = TabRevealPeek(size);
        scrollState->rtl = rtl;
        VecResize(scrollState->tabs, len(items));
        VecResize(scrollState->clicks, len(items));
        for (int c = 0; c < len(scrollState->clicks); c++) {
            scrollState->clicks[c] = {};
        }
    }
    bool hasEnd = suffix || menu;
    El* strip = Div(a)
                    ->Id(StrL("tabs-inner"))
                    ->FlexRow()
                    ->ItemsCenter()
                    ->W(kFill)
                    ->H(kFill)
                    ->ScrollX(activeScrollX)
                    ->ScrollId(activeScrollId)
                    ->OnScroll(activeOnScroll);
    // Outside the tracked tab children, so tab indices stay unchanged.
    // ScrollableMask::vertical_wheel: a plain wheel scrolls the strip, then
    // the page once the strip is at its end.
    ScrollableMask::ApplyVerticalWheel(strip);
    if (scrollState) {
        strip->customPaint = &TabBarScrollState::RecordStrip;
        strip->customUser = scrollState;
    }
    if (barPadX > 0) {
        strip->MarginX(-barPadX)->PadX(barPadX);
    }
    if (gap > 0) {
        strip->Gap(gap);
    }
    if (folder) {
        // Room for the end tabs' curves inside the clipped viewport, and
        // the bar space above the tabs.
        strip->PadX(folderM.radius)->PadT(folderM.topPadding);
    }
    // A folder tab paints its own selected shape. It does not share the
    // sliding indicator, so the shape is there on the first frame.
    // The indicator is drawn from the bounds the previous frame measured.
    // On the bar's first frame those are empty, so nothing is drawn and the
    // measurement asks for the frame that places it.
    // The other variants mark the selected tab itself.
    bool hasIndicator = variant == TabVariant::Segmented ||
                        variant == TabVariant::Pill ||
                        variant == TabVariant::Underline;
    TabIndicatorFrame* indicator = nullptr;
    if (hasIndicator && cx->win && len(items) > 0) {
        TabIndicatorState* state = ElementState<TabIndicatorState>(
            cx, id, StrL("gpui::component::TabIndicatorState"));
        indicator = ArenaNew<TabIndicatorFrame>(a);
        indicator->state = state;
        indicator->win = cx->win;
        indicator->strip = strip;
        indicator->count = len(items);
        indicator->tabs = (El**)Alloc(a, len(items) * (int)sizeof(El*));
        for (int i = 0; i < len(items) && indicator->selected < 0; i++) {
            if (selected >= 0 ? i == selected : items[i].selected) {
                indicator->selected = i;
            }
        }
        state->Resize(len(items), rtl);
        if (state->hasWidth) {
            state->Place(indicator->selected, &state->toLeft, &state->toWidth);
        }
        bool show = indicator->selected >= 0 && state->toWidth > 0;
        if (show) {
            // spring_move: the selection moves again while the indicator is
            // still travelling — a run down a row of tabs — so it is sprung,
            // and slightly under critical so it arrives with a little of the
            // overshoot the eye reads as weight.
            uint32_t leftKey = MotionId(StrL("tab-ind-x"), id);
            uint32_t widthKey = MotionId(StrL("tab-ind-w"), id);
            if (!state->shown) {
                SpringSeed(cx, leftKey, state->toLeft);
                SpringSeed(cx, widthKey, state->toWidth);
            }
            const Spring& spring = th.motion.springMove;
            indicator->left = SpringValue(cx, leftKey, state->toLeft, spring);
            float drawnW = SpringValue(cx, widthKey, state->toWidth, spring);
            // The strip's first child, so that every tab paints over it. It is
            // styled below, once the selected tab's corners are known.
            indicator->indicator =
                Div(a)->Absolute()->Left(indicator->left)->W(drawnW);
            strip->Child(indicator->indicator);
        }
        state->shown = show;
        // After the strip and the tabs in it are placed.
        viewport->prePaint = &TabIndicatorPrePaint;
        viewport->customUser = indicator;
    }
    bool showIndicator = indicator && indicator->indicator;
    Entity<TabReorderHost> reorder = {};
    TabReorderHost* reorderHost = nullptr;
    if (onReorder.IsValid() && cx->win) {
        reorder = ElementStateEntity<TabReorderHost>(
            cx, id, StrL("gpui::component::TabReorderHost"));
        reorderHost = reorder.Get(cx);
        if (reorderHost) {
            reorderHost->onReorder = onReorder;
        }
    }
    Entity<FolderHover> folderHover = {};
    int folderHovered = -1;
    if (folder && cx->win) {
        folderHover = ElementStateEntity<FolderHover>(
            cx, id, StrL("gpui::component::FolderHover"));
        if (FolderHover* hover = folderHover.Get(cx)) {
            folderHovered = hover->ix;
        }
    }
    StateStyle keyboardFocus;
    if (cx->win && cx->win->lastInputKeyboard) {
        // Keep the keyboard ring inside the tab and its clipped strip.
        BoxShadow* ring = ArenaNew<BoxShadow>(a);
        *ring = {0, 0, 0, 2, th.ring, true};
        keyboardFocus.Shadows(ring, 1);
    }
    // Keep the physical strip left-to-right so ScrollX uses the same origin.
    // The paint callbacks already record bounds by logical tab index.
    if (rtl && hasEnd && lastEmptySpace) {
        // The auto margin pushes the tabs to the right while keeping the
        // empty space at the height of the strip.
        El* space =
            Div(a)->FlexRow()->Shrink0()->MlAuto()->Child(lastEmptySpace);
        space->style.alignSelf = FlexAlign::Stretch;
        space->style.hasAlignSelf = true;
        strip->Child(space);
    }
    // The corners the caller set on the selected tab, for the indicator.
    const El* selectedCorners = nullptr;
    for (int order = 0; order < len(items); ++order) {
        int i = rtl ? len(items) - 1 - order : order;
        const component::Tab& item = items[i];
        bool pushEnd = rtl && !hasEnd && order == 0;
        bool on = selected >= 0 ? i == selected : item.selected;
        // While the indicator is drawn it alone carries the selected box,
        // including once the spring has arrived. The label keeps the colour
        // it is going to end up with.
        TabStyle st = item.disabled            ? TabDisabled(variant, on, th)
                      : (on && !showIndicator) ? TabSelected(variant, th)
                                               : TabNormal(variant, th);
        if (on && showIndicator) {
            st.fg = item.disabled ? TabDisabled(variant, true, th).fg
                                  : TabSelected(variant, th).fg;
            // The indicator alone represents the selected state, dimmed if
            // the tab is disabled. Suppress the tab's own fill or underline
            // so the two do not overlap during the switch animation.
            if (variant == TabVariant::Pill) {
                st.bg = kTabNone;
            } else if (variant == TabVariant::Underline) {
                st.borderColor = kTabNone;
            }
        }
        Str tabId = StrDup(a, fmt("%d", i));
        Listener click =
            onChange.IsValid() ? ListenerArg(onChange, i) : item.onClick;
        if (item.disabled) {
            click = {};
        }
        if (scrollState && click.IsValid() && i < len(scrollState->clicks)) {
            scrollState->clicks[i] = click;
            click = ListenTo(scrollEntity, &TabBarScrollState::OnTabClick, i);
        }
        El* tab = gpui::Tab::New(cx, tabId, item.disabled,
                                 item.disabled ? Listener{} : click, on,
                                 item.ariaLabel.s ? item.ariaLabel : item.label,
                                 i + 1, len(items))
                      ->FlexRowDir(cx->app)
                      ->ItemsCenter()
                      ->JustifyCenter()
                      ->Shrink0()
                      ->H(kFill)
                      ->Gap(Rems(cx, 0.25f)) // gap_1
                      ->Radius(kUnsetRadius)
                      ->Focus(keyboardFocus);
        // The instance refinement is applied before selected/disabled state,
        // the same order gpui-base::Tab resolves its StateStyle.
        StyleApplyFields(&tab->style, item.style, item.styleSet);
        item.refiner.Apply(tab);
        if (item.accessibilityId.s) {
            tab->AccessibilityId(item.accessibilityId);
        }
        // caller_corners: a radius the caller set takes the variant's place
        // on the tab, and on the highlight that marks it selected.
        const El* callerCorners = nullptr;
        if (tab->style.radius == kUnsetRadius) {
            tab->Radius(radius);
            if (folder) {
                // The focus ring follows the top of the folder shape.
                tab->Corners(folderM.radius, folderM.radius, 0, 0);
            }
        } else {
            callerCorners = tab;
            if (on) selectedCorners = tab;
        }
        if (TabHasFill(st.bg)) {
            tab->Bg(st.bg);
        }
        // A caller with no prefix can opt out of the first folder tab's left
        // edge, matching Rust's tab_bar_prefix(false) refinement.
        if (st.borderT > 0 && st.borderL > 0 && st.borderR > 0 &&
            st.borderB > 0) {
            // Edges::all: a ring rather than four rules, so the radius the
            // tab asked for is what the stroke follows.
            tab->Border(st.borderT, st.borderColor);
        } else {
            if (st.borderL > 0 &&
                !(i == 0 && variant == TabVariant::Tab && !item.tabBarPrefix)) {
                tab->BorderS(st.borderL, st.borderColor, cx->app);
            }
            if (st.borderR > 0) {
                tab->BorderE(st.borderR, st.borderColor, cx->app);
            }
            if (st.borderB > 0) {
                tab->BorderB(st.borderB, st.borderColor);
            }
        }
        if (!item.disabled) {
            TabStyle hov = TabHovered(variant, on, th);
            if (TabHasFill(hov.bg)) {
                tab->HoverBg(hov.bg);
            }
            tab->HoverFg(hov.fg);
        }
        if (folder) {
            tab->PadX(folderM.paddingX)->PadB(folderM.topPadding);
        }

        // The inner box is what carries the padding, the label and — for
        // Segmented — the background of the selected tab.
        El* inner = Div(a)
                        ->FlexRowDir(cx->app)
                        ->LineHeight(1.25f)
                        ->ItemsCenter()
                        ->JustifyCenter()
                        ->H(innerH)
                        ->Radius(innerRadius);
        if (variant == TabVariant::Segmented) {
            // Segmented marks the selected tab with its inner box, so a
            // caller's radius rounds that box too.
            CopyCorners(inner, callerCorners);
        }
        if (TabHasFill(st.innerBg)) {
            inner->Bg(st.innerBg);
        }
        if (st.shadow) {
            RaisedShadow(inner);
        }
        // inner_margins: the underline's inner box stands off the border
        // above and below it. There is no margin here, so the tab pads the
        // box away from its own edges, which comes to the same thing.
        float marginTop = TabMarginTop(variant, size) * remScale;
        if (marginTop > 0) {
            tab->PadT(marginTop)
                ->PadB(TabMarginBottom(variant, size) * remScale);
        }
        if (item.icon != IconName::None) {
            // An icon tab is square and exempt from max_width. flex_1 on
            // the inner box zeroes the basis, so w alone collapses it to
            // the icon; min_w holds the width it asks for.
            float iconW = innerH * 1.25f;
            inner->W(iconW)
                ->MinW(iconW)
                ->Child(IconEl(a, item.icon, UiIconPx(cx, size))->Fg(st.fg));
        } else {
            if (padX > 0) {
                inner->PadX(padX);
            }
            if (item.label.s) {
                El* label = TextEl(a, item.label)->Font(font)->Fg(st.fg);
                if (maxWidth > 0) {
                    // Text takes its natural width, so capping a tab means
                    // giving the label a box it is allowed to shrink inside.
                    float labelMax = maxWidth - padX * 2;
                    label->MaxW(labelMax > 0 ? labelMax : 0)->Truncate();
                }
                inner->Child(label);
            }
            for (El* child : item.children) {
                inner->Child(child);
            }
        }
        // Upstream now copies a tab's flex grow/basis onto its measurement
        // wrapper. C++ has no extra wrapper here, so applying Flex1 directly
        // gives every variant the same corrected behavior.
        if (item.flex1) {
            tab->Flex1();
            inner->W(kFill);
        }
        bool nextOn = false;
        if (folder && i + 1 < len(items)) {
            nextOn = selected >= 0 ? i + 1 == selected : items[i + 1].selected;
        }
        bool thisShaped = folder && (on || folderHovered == i);
        bool nextShaped = folder && (nextOn || folderHovered == i + 1);
        El* folderFill = nullptr;
        if (folder && (on || (folderHovered == i && !item.disabled))) {
            FolderShapePaint* paint = ArenaNew<FolderShapePaint>(a);
            paint->tab = tab;
            paint->curve = folderM.radius;
            paint->topPadding = folderM.topPadding;
            paint->selected = on;
            paint->bg = on ? th.tabActiveBg : th.secondary;
            if (item.disabled) {
                paint->bg = RgbaOpacity(paint->bg, kDisabledOpacity);
            }
            folderFill = Div(a)
                             ->Absolute()
                             ->Top(0)
                             ->Bottom(0)
                             ->Left(-folderM.radius)
                             ->Right(-folderM.radius);
            folderFill->customPaint = &PaintFolderTab;
            folderFill->customUser = paint;
            folderFill->style.opacity = tab->style.opacity;
            folderFill->style.invisible = tab->style.invisible;
        }
        if (folder && i + 1 < len(items) && !thisShaped && !nextShaped) {
            float sepTop =
                (h - folderM.topPadding - folderM.separatorHeight) / 2.f;
            tab->Child(Div(a)
                           ->Absolute()
                           ->W(1)
                           ->H(folderM.separatorHeight)
                           ->InsetE(-gap * 0.5f, cx->app)
                           ->Top(sepTop)
                           ->Bg(th.border));
        }
        if (folder && item.prefix && item.icon == IconName::None) {
            inner->PadS(Rems(cx, 0.25f), cx->app);
        }
        if (item.prefix) {
            El* prefixWrap = Div(a)->Child(item.prefix);
            if (maxWidth > 0) {
                prefixWrap->Shrink0();
            }
            tab->Child(prefixWrap);
        }
        tab->Child(inner);
        if (item.suffix) {
            El* suffixWrap = Div(a)->Child(item.suffix);
            if (maxWidth > 0) {
                suffixWrap->Shrink0();
            }
            tab->Child(suffixWrap);
        }
        if (maxWidth > 0 && item.icon == IconName::None) {
            tab->MaxW(maxWidth);
        }
        // Before a context menu wraps the tab.
        if (indicator) indicator->tabs[i] = tab;
        // Drag reorder rides on the tab itself: the base tab stops a
        // left-button press, so a wrapper would never see it. A disabled
        // tab neither starts a drag nor takes a drop.
        if (reorderHost && !item.disabled) {
            tab->OnDrag(kTabBarDrag, i, reorderHost);
            tab->OnDrop(kTabBarDrag,
                        ListenTo(reorder, &TabReorderHost::OnDrop, i));
            bool showLine = false;
            bool after = false;
            if (scrollState && i < len(scrollState->tabs) &&
                scrollState->tabs[i].w > 0) {
                Bounds box = scrollState->tabs[i];
                Point at = {cx->win->mouseX, cx->win->mouseY};
                const DragPayload* drag = WindowActiveDrag(cx);
                if (drag && StrEq(drag->kind, kTabBarDrag) &&
                    drag->data == reorderHost && box.Contains(at)) {
                    showLine = true;
                    after = TabBarDropsAfter(at.x, box, rtl);
                }
            }
            if (showLine) {
                // On an edge of the tab itself, outside of the prefix and the
                // suffix.
                El* line = Div(a)->Absolute()->Top(0)->Bottom(0)->W(2)->Bg(
                    th.dragBorder);
                if (after != rtl) {
                    line->Right(0);
                } else {
                    line->Left(0);
                }
                tab->Child(line);
            }
        }
        El* hoverTab = tab;
        if (contextMenu) {
            tab = AttachTabContextMenu(this, tab, i);
        }
        if (folder) {
            // The hover lives on the wrapper so one tab can hide the
            // separator that belongs to its neighbor.
            El* host = Div(a)->Shrink0()->H(kFill);
            if (item.flex1) {
                host->Flex1();
            }
            if (!item.disabled && folderHover.IsValid()) {
                Listener onHover =
                    ListenTo(folderHover, &FolderHover::OnHover, i);
                host->OnHover(onHover);
                // The tab takes the press, so its hitbox covers the wrapper.
                if (!hoverTab->onHover.IsValid()) hoverTab->OnHover(onHover);
            }
            // Behind the tab, so that its focus ring shows on top.
            if (folderFill) host->Child(folderFill);
            host->Child(tab);
            if (scrollState && i < len(scrollState->tabs)) {
                host->customPaint = &RecordTabBound;
                host->customUser = &scrollState->tabs[i];
            }
            if (pushEnd) host->MlAuto();
            strip->Child(host);
        } else {
            if (scrollState && i < len(scrollState->tabs)) {
                tab->customPaint = &RecordTabBound;
                tab->customUser = &scrollState->tabs[i];
            }
            if (pushEnd) tab->MlAuto();
            strip->Child(tab);
        }
    }
    if (!rtl && hasEnd && lastEmptySpace) {
        strip->Child(lastEmptySpace);
    }
    if (showIndicator) {
        // The indicator itself, which is whatever the selected tab would have
        // painted: the raised inner box for a segmented strip, the filled
        // pill, or the two-pixel rule under an underline tab.
        El* ind = indicator->indicator;
        bool selectedDisabled =
            indicator->selected >= 0 && items[indicator->selected].disabled;
        if (selectedDisabled && variant != TabVariant::Segmented) {
            ind->Opacity(kDisabledOpacity);
        }
        switch (variant) {
            case TabVariant::Underline:
                ind->Bottom(0)->H(2)->Bg(th.tokens.primary);
                break;
            case TabVariant::Pill:
                ind->Top(0)->H(kFill)->Radius(99)->Bg(th.tokens.primary);
                CopyCorners(ind, selectedCorners);
                break;
            case TabVariant::Segmented:
                ind->Top((h - innerH) * 0.5f)->H(innerH)->Radius(innerRadius);
                if (selectedDisabled) {
                    // Composited over the bar, as a translucent fill would
                    // let the shadow show through.
                    Background fill = BackgroundOpacity(th.tokens.background,
                                                        kDisabledOpacity);
                    ind->Bg(RgbaBlend(th.tabBarSegmented, fill.color));
                    RaisedShadow(ind);
                    if (ind->style.shadows && ind->style.shadowCount > 0) {
                        int n = ind->style.shadowCount;
                        auto* faded =
                            (BoxShadow*)Alloc(a, n * (int)sizeof(BoxShadow));
                        if (faded) {
                            memcpy(faded, ind->style.shadows,
                                   (size_t)n * sizeof(BoxShadow));
                            FadedShadow(faded, n, kDisabledOpacity);
                            ind->Shadows(faded, n);
                        }
                    }
                } else {
                    ind->Bg(th.tokens.background);
                    RaisedShadow(ind);
                }
                CopyCorners(ind, selectedCorners);
                break;
            default:
                break;
        }
    }
    viewport->Child(strip);
    bar->Child(viewport);
    if (menu) {
        bar->Child(TabMenuButton(this, th, font, scrollEntity));
    }
    if (suffix) {
        bar->Child(suffix);
    }
    const DragPayload* drag = WindowActiveDrag(cx);
    if (reorderHost && drag && drag->data == reorderHost && drag->ix >= 0 &&
        drag->ix < len(items)) {
        Point off = WindowDragOffset(cx);
        bar->Child(TabReorderGhost(cx, items[drag->ix].label, size)
                       ->Fixed()
                       ->Left(cx->win->mouseX - off.x)
                       ->Top(cx->win->mouseY - off.y)
                       ->Deferred());
    }
    return bar;
}

} // namespace component
} // namespace gpui
