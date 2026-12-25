#include "ui/inspector.h"
#include "base/json.h"
#include "gpui/accessibility_roles.h"
#include "ui/alert.h"
#include "ui/button.h"
#include "ui/description_list.h"
#include "ui/i18n.h"
#include "ui/input.h"
#include "ui/scroll.h"
#include "ui/tab.h"
#include "ui/tag.h"
#include "ui/title_bar.h"

namespace gpui {

namespace component {

Inspector* Inspector::New(Ctx* cx) {
    Arena* a = cx->a;
    Inspector* i = ArenaNew<Inspector>(a);
    i->a = a;
    i->cx = cx;
    return i;
}
Inspector* Inspector::W(float v) {
    width = v;
    return this;
}

static void InspectorPickClick(void*, Ctx* cx, const ClickEvent*) {
    const InspectorState* st = WindowInspector(cx);
    WindowInspectorPick(cx->win, !(st && st->picking));
}

static void InspectorCloseClick(void*, Ctx* cx, const ClickEvent*) {
    WindowToggleInspector(cx->win);
}

static Str KindName(int kind) {
    switch ((ElKind)kind) {
        case ElKind::Text:
            return StrL("Text");
        case ElKind::Canvas:
            return StrL("Canvas");
        case ElKind::Progress:
            return StrL("Progress");
        case ElKind::Icon:
            return StrL("Icon");
        default:
            return StrL("Div");
    }
}

// ─── the style editor ────────────────────────────────────────────────────

// #rrggbb, or #rrggbbaa when the colour is not opaque — which is how a theme
// json spells one, so what comes out reads back in.
static void JsonColor(StrBuilder& sb, const char* key, Rgba c) {
    if (c.a == 255) {
        sb.Append(
            fmt("  \"%s\": \"#%02x%02x%02x\",\n", Str(key), c.r, c.g, c.b));
    } else {
        sb.Append(fmt("  \"%s\": \"#%02x%02x%02x%02x\",\n", Str(key), c.r, c.g,
                      c.b, c.a));
    }
}

static void JsonNum(StrBuilder& sb, const char* key, float v) {
    sb.Append(fmt("  \"%s\": %g,\n", Str(key), (double)v));
}

Str StyleToJson(Arena* a, const Style& style) {
    StrBuilder sb;
    sb.Append(StrL("{\n"));
    if (style.hasBg) {
        JsonColor(sb, "background", style.bg.color);
    }
    if (style.hasColor) {
        JsonColor(sb, "color", style.color);
    }
    JsonColor(sb, "border_color", style.borderColor);
    // padding is four numbers in GPUI too; the editor writes the object so an
    // element with uneven padding round-trips.
    sb
        .Append(fmt("  \"padding\": { \"top\": %g, \"right\": %g, "
                    "\"bottom\": %g, \"left\": %g },\n",
                    (double)style.pad.top, (double)style.pad.right,
                    (double)style.pad.bottom, (double)style.pad.left));
    // One number, the way GPUI's `gap_N` writes it. A style whose two axes
    // differ — `gap_x_2` on its own — reports the row gap here.
    JsonNum(sb, "gap", style.gapX);
    JsonNum(sb, "radius", style.radius);
    JsonNum(sb, "border", style.border);
    JsonNum(sb, "font_size", style.fontSize);
    JsonNum(sb, "opacity", style.opacity);
    // kAuto is "not set", which JSON says as null rather than as a number
    // that would pin the box to some width it never asked for.
    if (style.width != kAuto) {
        JsonNum(sb, "width", style.width);
    }
    if (style.height != kAuto) {
        JsonNum(sb, "height", style.height);
    }
    Str out = sb.TakeStr();
    // Drop the comma the last member left behind, then close the object.
    while (len(out) > 0 &&
           (out.s[len(out) - 1] == '\n' || out.s[len(out) - 1] == ' ')) {
        out.len--;
    }
    if (len(out) > 0 && out.s[len(out) - 1] == ',') {
        out.len--;
    }
    Str body = StrDup(a, out);
    StrFree(out);
    return StrDup(a, fmt("%s\n}", body));
}

// "#rgb" / "#rrggbb" / "#rrggbbaa", the three a theme json uses.
static bool ParseHexColor(Str s, Rgba* out) {
    if (len(s) != 4 && len(s) != 7 && len(s) != 9) {
        return false;
    }
    return RgbaParseHex(s, out);
}

// One colour member: absent leaves the style alone, and a bad one is an error
// the editor shows rather than a value silently dropped.
static bool ReadColor(const JsonValue* root, const char* key, Rgba* out,
                      uint32_t bit, uint32_t* fields, Str* error) {
    const JsonValue* v = JsonGet(root, key);
    if (!v || v->kind == JsonKind::Null) {
        return true;
    }
    if (v->kind != JsonKind::String || !ParseHexColor(v->str, out)) {
        *error = StrDup(fmt("%s: expected \"#rrggbb\"", Str(key)));
        return false;
    }
    *fields |= bit;
    return true;
}

static bool ReadNum(const JsonValue* root, const char* key, float* out,
                    uint32_t bit, uint32_t* fields, Str* error) {
    const JsonValue* v = JsonGet(root, key);
    if (!v || v->kind == JsonKind::Null) {
        return true;
    }
    if (v->kind != JsonKind::Number) {
        *error = StrDup(fmt("%s: expected a number", Str(key)));
        return false;
    }
    *out = (float)v->num;
    *fields |= bit;
    return true;
}

bool StyleFromJson(Arena* a, Str text, Style* style, uint32_t* fields,
                   Str* error) {
    *fields = 0;
    *error = {};
    JsonValue* root = JsonParse(a, text);
    if (!root || root->kind != JsonKind::Object) {
        *error = StrDup(StrL("expected a JSON object"));
        return false;
    }
    Rgba bg = style->bg.color;
    if (!ReadColor(root, "background", &bg, StyleFieldBg, fields, error) ||
        !ReadColor(root, "color", &style->color, StyleFieldColor, fields,
                   error) ||
        !ReadColor(root, "border_color", &style->borderColor,
                   StyleFieldBorderColor, fields, error) ||
        !ReadNum(root, "gap", &style->gapX, StyleFieldGap, fields, error) ||
        !ReadNum(root, "radius", &style->radius, StyleFieldRadius, fields,
                 error) ||
        !ReadNum(root, "border", &style->border, StyleFieldBorder, fields,
                 error) ||
        !ReadNum(root, "font_size", &style->fontSize, StyleFieldFontSize,
                 fields, error) ||
        !ReadNum(root, "opacity", &style->opacity, StyleFieldOpacity, fields,
                 error) ||
        !ReadNum(root, "width", &style->width, StyleFieldWidth, fields,
                 error) ||
        !ReadNum(root, "height", &style->height, StyleFieldHeight, fields,
                 error)) {
        return false;
    }
    style->bg = bg;
    // The JSON says one gap; both axes take it, the way `gap_N` does.
    style->gapY = style->gapX;
    const JsonValue* pad = JsonGet(root, "padding");
    if (pad && pad->kind == JsonKind::Number) {
        float v = (float)pad->num;
        style->pad = Edges{v, v, v, v};
        *fields |= StyleFieldPad;
    } else if (pad && pad->kind == JsonKind::Object) {
        style->pad.top = (float)JsonNumber(JsonGet(pad, "top"), style->pad.top);
        style->pad
            .right = (float)JsonNumber(JsonGet(pad, "right"), style->pad.right);
        style->pad.bottom =
            (float)JsonNumber(JsonGet(pad, "bottom"), style->pad.bottom);
        style->pad
            .left = (float)JsonNumber(JsonGet(pad, "left"), style->pad.left);
        *fields |= StyleFieldPad;
    } else if (pad && pad->kind != JsonKind::Null) {
        *error = StrDup(StrL("padding: expected a number or an object"));
        return false;
    }
    return true;
}

// The editor's own state, which has to outlive the frame the panel is built
// on. Rust's is the `DivInspector` view beside the inspector; this is the
// window-keyed entity that stands in for one.
DivInspector::~DivInspector() {
    StrFree(applied);
    StrFree(error);
}

static void EditorLoad(DivInspector* e, Ctx* cx, const Style& style) {
    Str json = StyleToJson(cx->a, style);
    InputSetValue(&e->jsonInput, json);
    StrFree(e->applied);
    e->applied = StrDup(json);
    StrFree(e->error);
    e->error = {};
}

void DivInspector::UpdateInspectedElement(const InspectorPick& pick, Ctx* cx) {
    if (inspectorId == pick.id) {
        return;
    }
    inspectorId = pick.id;
    initialStyle = pick.style;
    jsonInput.kind = InputKind::Textarea;
    EditorLoad(this, cx, initialStyle);
}

bool DivInspector::EditJson(Str code, Ctx* cx) {
    StrFree(applied);
    applied = StrDup(code);
    Style style = initialStyle;
    uint32_t fields = 0;
    Str parseError = {};
    if (!StyleFromJson(cx->a, code, &style, &fields, &parseError)) {
        StrFree(error);
        error = parseError;
        Notify(cx);
        return false;
    }
    StyleOverrideSet(inspectorId, fields, style);
    StrFree(error);
    error = {};
    Notify(cx);
    return true;
}

void DivInspector::Reset(Ctx* cx) {
    StyleOverrideClear(inspectorId);
    EditorLoad(this, cx, initialStyle);
    Notify(cx);
}

void DivInspector::OnReset(DivInspector* self, Ctx* cx, const ClickEvent*) {
    self->Reset(cx);
}

void DivInspector::OnFocus(DivInspector* self, Ctx* cx, const ClickEvent*) {
    self->jsonInput.focused = true;
    Notify(cx);
}

static Str InspectorNonEmpty(Arena* a, Str text) {
    return len(StrTrim(text)) ? StrDup(a, text) : Str{};
}

static Str InspectorActionNames(Arena* a, uint8_t actions) {
    static const struct {
        uint8_t action;
        const char* name;
    } kNames[] = {{AccessibilityActionDefault, "Click"},
                  {AccessibilityActionFocus, "Focus"},
                  {AccessibilityActionIncrement, "Increment"},
                  {AccessibilityActionDecrement, "Decrement"},
                  {AccessibilityActionSetValue, "SetValue"},
                  {AccessibilityActionExpand, "Expand"},
                  {AccessibilityActionCollapse, "Collapse"}};
    StrBuilder sb(a);
    for (const auto& it : kNames) {
        if (!(actions & it.action)) {
            continue;
        }
        if (len(sb)) {
            sb.Append(StrL(", "));
        }
        sb.Append(Str(it.name));
    }
    return len(sb) ? sb.TakeStr() : Str{};
}

static void InspectorNodeDetails(Arena* a, const AccessibilityNode& node,
                                 ArenaVec<AccessibilityDetail>* out) {
    const AccessibilityInfo& info = node.info;
    auto text = [&](AccessibilityDetailKind kind, Str value) {
        if (len(value)) {
            out->Append(a, AccessibilityDetail{kind, false, value});
        }
    };
    text(AccessibilityDetailKind::Description,
         InspectorNonEmpty(a, info.description));
    Str value = InspectorNonEmpty(a, info.value);
    if (!len(value) && info.hasNumericValue) {
        if (info.hasMinNumericValue && info.hasMaxNumericValue) {
            value = StrDup(a, fmt("%g (%g–%g)", (double)info.numericValue,
                                  (double)info.minNumericValue,
                                  (double)info.maxNumericValue));
        } else {
            value = StrDup(a, fmt("%g", (double)info.numericValue));
        }
    }
    text(AccessibilityDetailKind::Value, value);
    text(AccessibilityDetailKind::Placeholder,
         InspectorNonEmpty(a, info.placeholder));
    if (info.hasExpanded) {
        out->Append(a, AccessibilityDetail{AccessibilityDetailKind::Expanded,
                                           (bool)info.expanded, Str{}});
    }
    if (info.hasSelected) {
        out->Append(a, AccessibilityDetail{AccessibilityDetailKind::Selected,
                                           (bool)info.selected, Str{}});
    }
    if (info.toggled != AccessibilityToggled::Unset) {
        text(AccessibilityDetailKind::Toggled,
             info.toggled == AccessibilityToggled::True    ? StrL("True")
             : info.toggled == AccessibilityToggled::False ? StrL("False")
                                                           : StrL("Mixed"));
    }
    text(AccessibilityDetailKind::Actions,
         InspectorActionNames(a, node.actions));
}

bool InspectorAccessibilityNode::IsUnlabeledControl() const {
    if (label.s) {
        return false;
    }
    if (focusable && role != AccessibilityRole::Window) {
        return true;
    }
    switch (role) {
        case AccessibilityRole::Button:
        case AccessibilityRole::CheckBox:
        case AccessibilityRole::Switch:
        case AccessibilityRole::RadioButton:
        case AccessibilityRole::Tab:
        case AccessibilityRole::Link:
        case AccessibilityRole::MenuItem:
        case AccessibilityRole::MenuItemCheckBox:
        case AccessibilityRole::MenuItemRadio:
        case AccessibilityRole::TextInput:
        case AccessibilityRole::MultilineTextInput:
        case AccessibilityRole::SearchInput:
        case AccessibilityRole::PasswordInput:
        case AccessibilityRole::ComboBox:
        case AccessibilityRole::Slider:
        case AccessibilityRole::SpinButton:
            return true;
        default:
            return false;
    }
}

AccessibilitySnapshot AccessibilitySnapshot::Read(
    Arena* a, const Vec<AccessibilityNode>& nodes, int focusId,
    uint32_t pickedPath) {
    AccessibilitySnapshot out;
    // The first node of the focused handle, as WindowAccessibilityFocusIndex
    // reads it; only a node below it can be the active descendant, and the
    // last one that says so is.
    int focused = -1;
    int active = -1;
    for (int i = 0; focusId && i < len(nodes); i++) {
        if (focused < 0 && nodes[i].focusId == focusId) {
            focused = i;
            continue;
        }
        if (focused < 0 || !nodes[i].info.activeDescendant) {
            continue;
        }
        int above = nodes[i].parent;
        for (int step = 0; above >= 0 && above != focused && step < len(nodes);
             step++) {
            above = nodes[above].parent;
        }
        if (above == focused) {
            active = i;
        }
    }
    for (int i = 0; i < len(nodes); i++) {
        const AccessibilityNode& node = nodes[i];
        if (node.inspectorChrome) {
            continue;
        }
        InspectorAccessibilityNode item;
        item.accesskitId = node.id;
        for (int above = node.parent; above >= 0 && item.depth < len(nodes);
             above = nodes[above].parent) {
            item.depth++;
        }
        item.role = node.info.role;
        item.label = InspectorNonEmpty(a, node.info.label);
        item.focusable = (node.actions & AccessibilityActionFocus) != 0;
        item.focused = i == focused;
        item.activeDescendant = i == active;
        if (item.focusable) {
            item.focusOrder = ++out.focusableCount;
        }
        // The nodes are in preorder, so a named element comes before the
        // anonymous children that share its path.
        item.picked = pickedPath && node.elementPath == pickedPath &&
                      !out.pickedAccesskitId;
        InspectorNodeDetails(a, node, &item.details);
        item.elementId = InspectorNonEmpty(a, node.elementName);
        if (item.IsUnlabeledControl()) {
            out.unlabeledCount++;
        }
        if (item.picked) {
            out.pickedAccesskitId = item.accesskitId;
        }
        if (item.activeDescendant || (item.focused && active < 0)) {
            out.focusedAccesskitId = item.accesskitId;
        }
        out.nodes.Append(a, item);
    }
    return out;
}

bool AccessibilitySnapshot::Equals(const AccessibilitySnapshot& other) const {
    if (pickedAccesskitId != other.pickedAccesskitId ||
        focusedAccesskitId != other.focusedAccesskitId ||
        focusableCount != other.focusableCount ||
        unlabeledCount != other.unlabeledCount ||
        len(nodes) != len(other.nodes)) {
        return false;
    }
    for (int i = 0; i < len(nodes); i++) {
        const InspectorAccessibilityNode& x = nodes[i];
        const InspectorAccessibilityNode& y = other.nodes[i];
        if (x.accesskitId != y.accesskitId || x.depth != y.depth ||
            x.role != y.role || !StrEq(x.label, y.label) ||
            x.focusable != y.focusable || x.focused != y.focused ||
            x.activeDescendant != y.activeDescendant || x.picked != y.picked ||
            x.focusOrder != y.focusOrder || !StrEq(x.elementId, y.elementId) ||
            len(x.details) != len(y.details)) {
            return false;
        }
        for (int k = 0; k < len(x.details); k++) {
            const AccessibilityDetail& p = x.details[k];
            const AccessibilityDetail& q = y.details[k];
            if (p.kind != q.kind || p.on != q.on || !StrEq(p.text, q.text)) {
                return false;
            }
        }
    }
    return true;
}

const InspectorAccessibilityNode* AccessibilitySnapshot::NodeByAccesskitId(
    uint32_t id) const {
    for (int i = 0; id && i < len(nodes); i++) {
        if (nodes[i].accesskitId == id) {
            return &nodes[i];
        }
    }
    return nullptr;
}

const InspectorAccessibilityNode* AccessibilitySnapshot::PickedNode() const {
    return NodeByAccesskitId(pickedAccesskitId);
}

const InspectorAccessibilityNode* AccessibilitySnapshot::FocusedNode() const {
    return NodeByAccesskitId(focusedAccesskitId);
}

static Str InspectorYesNo(bool value) {
    return Tr(value ? "Inspector.yes" : "Inspector.no");
}

El* InspectorAccessibilityNode::DetailsList(Ctx* cx) const {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    DescriptionList* list = DescriptionList::New(cx)
                                ->Columns(1)
                                ->Bordered(false)
                                ->WithSize(UiSize::Small);
    list->Item(Tr("Inspector.role"), AccessibilityRoleVariantName(role));
    if (label.s) {
        list->Item(Tr("Inspector.name"), StrDup(a, label));
    } else {
        list->ItemEl(Tr("Inspector.name"),
                     TextEl(a, Tr("Inspector.unlabeled"))
                         ->Fg(IsUnlabeledControl() ? th.warning : th.mutedFg));
    }
    list->Item(Tr("Inspector.focusable"),
               focusOrder
                   ? StrDup(a, fmt("%s (#%d)", Tr("Inspector.yes"), focusOrder))
                   : InspectorYesNo(focusable));
    list->Item(Tr("Inspector.focused"), !focused && activeDescendant
                                            ? Tr("Inspector.active_descendant")
                                            : InspectorYesNo(focused));
    if (elementId.s) {
        list->ItemEl(Tr("Inspector.element_id"),
                     TextEl(a, StrDup(a, elementId))
                         ->FontFamily(th.monoFontFamily)
                         ->Font(Rems(cx, 0.75f)));
    }
    for (const AccessibilityDetail& detail : details) {
        const char* key = "";
        Str value = StrDup(a, detail.text);
        switch (detail.kind) {
            case AccessibilityDetailKind::Description:
                key = "Inspector.description";
                break;
            case AccessibilityDetailKind::Value:
                key = "Inspector.value";
                break;
            case AccessibilityDetailKind::Placeholder:
                key = "Inspector.placeholder";
                break;
            case AccessibilityDetailKind::Expanded:
                key = "Inspector.expanded";
                value = InspectorYesNo(detail.on);
                break;
            case AccessibilityDetailKind::Selected:
                key = "Inspector.selected";
                value = InspectorYesNo(detail.on);
                break;
            case AccessibilityDetailKind::Toggled:
                key = "Inspector.toggled";
                break;
            case AccessibilityDetailKind::Actions:
                key = "Inspector.actions";
                break;
        }
        list->Item(Tr(key), value);
    }
    return list->IntoEl();
}

AccessibilityInspector::~AccessibilityInspector() {
    for (Arena* arena : arenas) {
        if (arena) {
            ArenaDelete(arena);
        }
    }
}

static bool InspectorSameBounds(const Bounds& x, const Bounds& y) {
    return x.x == y.x && x.y == y.y && x.w == y.w && x.h == y.h;
}

void AccessibilityInspector::SyncPicked(const InspectorState* st) {
    bool has = st && st->hasPick;
    InspectorPick none;
    const InspectorPick& pick = has ? st->pick : none;
    if (has == hasPick && pick.id == pickId &&
        pick.accessibilityPath == pickPath &&
        InspectorSameBounds(pick.bounds, pickBounds)) {
        return;
    }
    hasPick = has;
    pickId = pick.id;
    pickPath = pick.accessibilityPath;
    pickBounds = pick.bounds;
    selectedAccesskitId = 0;
    hasSnapshot = false;
}

bool AccessibilityInspector::ReadSnapshot(const Window* win) {
    if (!arenas[1]) {
        arenas[1] = ArenaNew();
    }
    arenas[1]->Reset();
    AccessibilitySnapshot next = AccessibilitySnapshot::Read(
        arenas[1], win->accessibility, win->focusId, pickPath);
    if (hasSnapshot && snapshot.Equals(next)) {
        return false;
    }
    Arena* spare = arenas[0];
    arenas[0] = arenas[1];
    arenas[1] = spare;
    snapshot = next;
    hasSnapshot = true;
    return true;
}

const InspectorAccessibilityNode* AccessibilityInspector::InspectedNode(
    const AccessibilitySnapshot& from) const {
    if (const InspectorAccessibilityNode* node =
            from.NodeByAccesskitId(selectedAccesskitId)) {
        return node;
    }
    if (const InspectorAccessibilityNode* picked = from.PickedNode()) {
        return picked;
    }
    return hasPick ? nullptr : from.FocusedNode();
}

void AccessibilityInspector::OnTab(AccessibilityInspector* self, Ctx* cx,
                                   const ClickEvent*, int64_t ix) {
    self->showAccessibility = ix == 1;
    self->hasSnapshot = false;
    Notify(cx);
}

void AccessibilityInspector::OnMode(AccessibilityInspector* self, Ctx* cx,
                                    const ClickEvent*, int64_t ix) {
    self->showFocusableOnly = ix == 1;
    Notify(cx);
}

void AccessibilityInspector::OnNode(AccessibilityInspector* self, Ctx* cx,
                                    const ClickEvent*, int64_t id) {
    self->selectedAccesskitId = (uint32_t)id;
    Notify(cx);
}

void AccessibilityInspector::OnDetailsScroll(AccessibilityInspector* self,
                                             Ctx* cx, const ScrollEvent* ev) {
    self->detailsScrollY = ev->offsetY;
    Notify(cx);
}

void AccessibilityInspector::OnTreeScroll(AccessibilityInspector* self, Ctx* cx,
                                          const ScrollEvent* ev) {
    self->treeScrollY = ev->offsetY;
    Notify(cx);
}

void AccessibilityInspector::OnNextFrame(AccessibilityInspector* self, Ctx* cx,
                                         const void*) {
    if (!self->showAccessibility || !WindowAccessibilityActive(cx->win)) {
        return;
    }
    if (self->ReadSnapshot(cx->win)) {
        Notify(cx);
    }
}

El* AccessibilityInspector::RenderNodeRow(
    const InspectorAccessibilityNode& node, bool isSelected, Ctx* cx) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    bool isFocused = node.IsFocusedOrActive();
    float textXs = Rems(cx, 0.75f);
    El* row = Div(a)
                  ->Id(StrDup(a, fmt("inspector-a11y-node-%u",
                                     (unsigned)node.accesskitId)))
                  ->FlexRow()
                  ->W(kFill)
                  ->ItemsCenter()
                  ->Gap(Rems(cx, 0.5f))
                  ->PadX(Rems(cx, 0.5f))
                  ->PadY(Rems(cx, 0.25f))
                  ->Radius(th.radius);
    if (!showFocusableOnly && node.depth > 0) {
        int indent = node.depth < 12 ? node.depth : 12;
        row->PadL(Rems(cx, 0.5f + (float)indent * 0.75f));
    }
    if (isSelected) {
        row->Bg(th.tokens.listActive);
    } else if (isFocused) {
        row->Bg(RgbaOpacity(th.primary, 0.08f));
    }
    row->HoverBg(th.tokens.listHover)
        ->OnClick(Listen(cx, &AccessibilityInspector::OnNode,
                         (intptr_t)node.accesskitId));
    auto mono = [&](Str text, Rgba color) {
        return TextEl(a, text)
            ->FontFamily(th.monoFontFamily)
            ->Font(textXs)
            ->Fg(color);
    };
    if (showFocusableOnly && node.focusOrder) {
        row->Child(Div(a)
                       ->W(Rems(cx, 1.5f))
                       ->Shrink0()
                       ->FlexRow()
                       ->JustifyEnd()
                       ->Child(mono(StrDup(a, fmt("%d", node.focusOrder)),
                                    th.mutedFg)));
    }
    row->Child(mono(AccessibilityRoleVariantName(node.role),
                    isSelected || isFocused ? th.foreground : th.mutedFg)
                   ->Shrink0());
    El* name = Div(a)->Flex1()->MinW(0);
    if (node.label.s) {
        name->Child(TextEl(a, StrDup(a, node.label))
                        ->Font(textXs)
                        ->Fg(th.foreground)
                        ->Truncate());
    } else if (node.IsUnlabeledControl()) {
        name->Child(TextEl(a, Tr("Inspector.unlabeled"))
                        ->Font(textXs)
                        ->Fg(th.warning)
                        ->Truncate());
    }
    row->Child(name);
    if (!showFocusableOnly && node.focusOrder && !isFocused) {
        row->Child(mono(StrDup(a, fmt("#%d", node.focusOrder)), th.mutedFg)
                       ->Shrink0());
    }
    if (node.picked) {
        row->Child(Tag::New(cx, Tr("Inspector.picked"))
                       ->Secondary()
                       ->WithSize(UiSize::XSmall)
                       ->IntoEl());
    }
    if (node.focused) {
        row->Child(Tag::New(cx, Tr("Inspector.focused"))
                       ->Primary()
                       ->WithSize(UiSize::XSmall)
                       ->IntoEl());
    } else if (node.activeDescendant) {
        row->Child(Tag::New(cx, Tr("Inspector.active"))
                       ->Primary()
                       ->Outline()
                       ->WithSize(UiSize::XSmall)
                       ->IntoEl());
    }
    return row;
}

El* AccessibilityInspector::RenderAccessibility(Ctx* cx) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    auto message = [&](const char* key) {
        return TextEl(a, Tr(key))
            ->Font(Rems(cx, 0.875f))
            ->Fg(th.mutedFg)
            ->Wrap();
    };
    if (!WindowAccessibilityActive(cx->win)) {
        return Div(a)->FlexCol()->Flex1()->MinH(0)->Child(
            message("Inspector.inactive"));
    }
    // The inspector renders before the frame's accessibility tree is
    // collected. Refresh only when the snapshot changes, including focus.
    // The last frame's tree is gone by now, so unlike Rust the first frame
    // of the tab, and of a new pick, has nothing to list yet.
    WindowOnNextFrame(cx->win,
                      Listen(cx, &AccessibilityInspector::OnNextFrame));
    if (!hasSnapshot) {
        return Div(a)->FlexCol()->Flex1()->MinH(0)->Child(
            message("Inspector.empty_selection"));
    }

    const InspectorAccessibilityNode* inspected = InspectedNode(snapshot);
    El* details = nullptr;
    if (inspected) {
        details =
            Scrollable::New(cx,
                            Div(a)
                                ->Shrink0()
                                ->W(kFill)
                                ->MaxH(Rems(cx, 14))
                                ->Child(inspected->DetailsList(cx)),
                            ScrollAxis::Vertical)
                ->Id(StrL("inspector-a11y-details"))
                ->ScrollY(detailsScrollY)
                ->OnScroll(Listen(cx, &AccessibilityInspector::OnDetailsScroll))
                ->IntoEl();
    } else {
        details = Div(a)->Shrink0()->Child(message(
            hasPick ? "Inspector.unmatched" : "Inspector.empty_selection"));
    }

    El* rows = Div(a)->FlexCol()->W(kFill)->Gap(Rems(cx, 0.125f));
    int shown = 0;
    for (const InspectorAccessibilityNode& node : snapshot.nodes) {
        if (showFocusableOnly && !node.focusable) {
            continue;
        }
        rows->Child(RenderNodeRow(
            node, inspected && inspected->accesskitId == node.accesskitId, cx));
        shown++;
    }
    if (!shown) {
        rows = Div(a)
                   ->PadY(Rems(cx, 0.5f))
                   ->Child(TextEl(a, Tr(showFocusableOnly
                                            ? "Inspector.no_focusable_nodes"
                                            : "Inspector.no_nodes"))
                               ->Font(Rems(cx, 0.75f))
                               ->Fg(th.mutedFg));
    }

    Str count = StrDup(a, fmt("%d", len(snapshot.nodes)));
    Str focusable = StrDup(a, fmt("%d", snapshot.focusableCount));
    TrArg summaryArgs[] = {{"count", count}, {"focusable", focusable}};
    El* counts =
        Div(a)
            ->FlexRow()
            ->ItemsCenter()
            ->Gap(Rems(cx, 0.5f))
            ->Child(TextEl(a, StrDup(a, TrFmtTemp("Inspector.nodes_summary",
                                                  summaryArgs, 2)))
                        ->Font(Rems(cx, 0.75f))
                        ->Fg(th.mutedFg));
    if (snapshot.unlabeledCount > 0) {
        TrArg args[] = {
            {"count", StrDup(a, fmt("%d", snapshot.unlabeledCount))}};
        counts->Child(TextEl(a, StrDup(a, TrFmtTemp("Inspector.unlabeled_count",
                                                    args, 1)))
                          ->Font(Rems(cx, 0.75f))
                          ->Fg(th.warning));
    }
    El* header =
        Div(a)
            ->FlexRow()
            ->FlexWrap()
            ->W(kFill)
            ->JustifyBetween()
            ->ItemsCenter()
            ->Gap(Rems(cx, 0.5f))
            // Rust's bar is as wide as its two tabs. A bar without a width
            // measures as empty here, so it takes the line; the counts wrap
            // below it, as they do there in a panel this narrow.
            ->Child(TabBar::New(cx, StrL("inspector-a11y-mode"))
                        ->WFill()
                        ->Segmented()
                        ->WithSize(UiSize::XSmall)
                        ->Selected(showFocusableOnly ? 1 : 0)
                        ->OnClick(Listen(cx, &AccessibilityInspector::OnMode))
                        ->Child(Tr("Inspector.tree"))
                        ->Child(Tr("Inspector.focus_order"))
                        ->IntoEl())
            ->Child(counts);
    El* tree =
        Scrollable::New(cx, Div(a)->Flex1()->MinH(0)->W(kFill)->Child(rows),
                        ScrollAxis::Vertical)
            ->Id(StrL("inspector-a11y-tree"))
            ->ScrollY(treeScrollY)
            ->OnScroll(Listen(cx, &AccessibilityInspector::OnTreeScroll))
            ->IntoEl();
    return Div(a)
        ->FlexCol()
        ->W(kFill)
        ->Flex1()
        ->MinH(0)
        ->GapY(Rems(cx, 0.75f))
        ->Child(details)
        ->Child(Div(a)
                    ->FlexCol()
                    ->W(kFill)
                    ->Flex1()
                    ->MinH(0)
                    ->GapY(Rems(cx, 0.5f))
                    ->PadT(Rems(cx, 0.75f))
                    ->BorderT(1, th.border)
                    ->Child(header)
                    ->Child(tree));
}

El* DivInspector::Render(const InspectorPick& p, Ctx* cx) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    // An element with no click id cannot be found again next frame, so there
    // is nothing an override could be keyed on.
    if (p.id == 0) {
        return Div(a)->W(kFill)->Child(
            TextEl(a, StrL("This element has no id, so its style cannot be "
                           "edited."))
                ->Font(14)
                ->Fg(th.mutedFg));
    }
    UpdateInspectedElement(p, cx);
    Str current = InputValue(&jsonInput);
    if (!base::StrEq(current, applied)) {
        EditJson(current, cx);
    }
    if (jsonInput.focused) {
        cx->win->input = &jsonInput;
    }

    // v_flex().flex_1().gap_y_3().h_2_5().flex_shrink_0(): the pane takes what
    // the panel has left rather than a height of its own, and the editor
    // inside it is h(relative(1.)).
    El* box = Div(a)->FlexCol()->W(kFill)->GapY(Rems(cx, 0.75f))->Flex1();
    // h_flex().gap_x_2() with the label as the flex_1 child, which is what
    // pushes the button to the end without a justification.
    El* head = Div(a)->FlexRow()->W(kFill)->ItemsCenter()->GapX(Rems(cx, 0.5f));
    head->Child(Div(a)->Flex1()->Child(
        TextEl(a, StrL("JSON Styles"))->Font(14)->Fg(th.foreground)));
    head->Child(Button::New(cx, StrL("style-reset"))
                    ->Label(StrL("Reset"))
                    ->WithSize(UiSize::Small)
                    ->OnClick(Listen(cx, &DivInspector::OnReset))
                    ->IntoEl());
    box->Child(head);
    El* body = Div(a)->FlexCol()->W(kFill)->GapY(Rems(cx, 0.25f))->Flex1();
    body->Child(Textarea::New(cx, StrL("style-json"), &jsonInput)
                    ->H(kFill)
                    ->OnFocus(Listen(cx, &DivInspector::OnFocus))
                    ->IntoEl());
    if (error.s) {
        body->Child(Alert::Error(cx, StrL("style-error"), error)
                        ->WithSize(UiSize::XSmall)
                        ->IntoEl());
    }
    box->Child(body);
    return box;
}

static El* StyleEditor(Ctx* cx, const InspectorPick& p) {
    Entity<DivInspector> editor = KeyedEntity<DivInspector>(
        cx, KeyedKey((uint32_t)HashClickId(StrL("inspector")),
                     (uint32_t)HashClickId(StrL("style"))));
    DivInspector* state = editor.Get(cx);
    if (!state) {
        return nullptr;
    }
    Ctx editorCx = *cx;
    editorCx.self = editor.id;
    return state->Render(p, &editorCx);
}

El* Inspector::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    const InspectorState* st = WindowInspector(cx);
    if (!st || !st->on) {
        return nullptr;
    }
    El* panel = Div(a)
                    ->FlexCol()
                    ->W(width)
                    ->H(kFill)
                    ->Bg(th.tokens.background)
                    ->BorderL(1, th.border);
    if (!panel->lifecycle) {
        panel->lifecycle = ArenaNew<ElLifecycle>(a);
    }
    panel->lifecycle->inspectorChrome = true;

    // The title bar: the magnifier that starts picking, the name, and the
    // close button — the three things Rust puts there.
    El* bar = Div(a)
                  ->FlexRow()
                  ->W(kFill)
                  ->H(kTitleBarHeight)
                  ->PadX(Rems(cx, 0.5f)) // px_2
                  ->Gap(Rems(cx, 0.5f))
                  ->ItemsCenter()
                  ->JustifyBetween()
                  ->Bg(th.tokens.titleBar)
                  ->BorderB(1, th.titleBarBorder);
    El* left = Div(a)->FlexRow()->Gap(Rems(cx, 0.5f))->ItemsCenter();
    left->Child(Button::New(cx, StrL("inspect"))
                    ->Icon(IconName::Search)
                    ->Ghost()
                    ->Selected(st->picking)
                    ->OnClick(Listen(cx, &InspectorPickClick))
                    ->IntoEl());
    left->Child(TextEl(a, StrL("Inspector"))->Font(14)->Fg(th.foreground));
    bar->Child(left);
    bar->Child(Button::New(cx, StrL("inspector-close"))
                   ->Icon(IconName::X)
                   ->Ghost()
                   ->OnClick(Listen(cx, &InspectorCloseClick))
                   ->IntoEl());
    panel->Child(bar);

    Entity<AccessibilityInspector> entity = KeyedEntity<AccessibilityInspector>(
        cx, KeyedKey((uint32_t)HashClickId(StrL("inspector")),
                     (uint32_t)HashClickId(StrL("accessibility"))));
    AccessibilityInspector* accessibility = entity.Get(cx);
    if (accessibility) {
        accessibility->SyncPicked(st);
        Style pad = {};
        pad.pad.left = pad.pad.right = Rems(cx, 0.75f); // px_3
        panel->Child(
            TabBar::New(cx, StrL("inspector-tabs"))
                ->Underline()
                ->Refine(pad, StyleFieldPad)
                ->Selected(accessibility->showAccessibility ? 1 : 0)
                ->OnClick(ListenTo(entity, &AccessibilityInspector::OnTab))
                ->Child(Tr("Inspector.styles"))
                ->Child(Tr("Inspector.accessibility"))
                ->IntoEl());
    }

    // p_3().gap_y_3()
    El* body = Div(a)
                   ->FlexCol()
                   ->Flex1()
                   ->MinH(0)
                   ->W(kFill)
                   ->Pad(Rems(cx, 0.75f))
                   ->Gap(Rems(cx, 0.75f));
    if (accessibility && accessibility->showAccessibility) {
        Ctx accessibilityCx = *cx;
        accessibilityCx.self = entity.id;
        body->Child(accessibility->RenderAccessibility(&accessibilityCx));
        panel->Child(body);
        return panel;
    }
    if (!st->hasPick) {
        body->Child(TextEl(a, StrL("Pick an element to inspect it."))
                        ->Font(14)
                        ->Fg(th.mutedFg));
        panel->Child(body);
        return panel;
    }

    const InspectorPick& p = st->pick;
    // Rust leads with the element's source location, as a Link beside a
    // Clipboard. GPUI stamps one on every element from `#[track_caller]`;
    // nothing here records where an El was built, so there is nothing to
    // show and the element leads with what it is and which id it answers to.
    // Its "Rust Styles" pane is out for a harder reason: it is a code editor
    // over the element's Rust source with an LSP completion provider behind
    // it, and an LSP client is a standing non-goal (AGENTS.md). The JSON
    // pane below is the half of DivInspector that can exist here.
    body->Child(TextEl(a, KindName(p.kind))->Font(14)->Fg(th.foreground));
    // DescriptionList::new().columns(1).label_width(px(110.)).bordered(false)
    DescriptionList* dl =
        DescriptionList::New(cx)->Columns(1)->LabelWidth(110)->Bordered(false);
    if (p.elId.s) {
        dl->Item(StrL("id"), p.elId);
    }
    if (p.id) {
        dl->Item(StrL("click id"), StrDup(a, fmt("%d", p.id)));
    }
    dl->Item(StrL("origin"),
             StrDup(a, fmt("%d, %d", (int)p.bounds.x, (int)p.bounds.y)));
    dl->Item(StrL("size"),
             StrDup(a, fmt("%d × %d", (int)p.bounds.w, (int)p.bounds.h)));
    dl->Item(StrL("depth"), StrDup(a, fmt("%d", p.depth)));
    dl->Item(StrL("direction"), p.row ? StrL("row") : StrL("column"));
    if (p.pad > 0) {
        dl->Item(StrL("padding"), StrDup(a, fmt("%d", (int)p.pad)));
    }
    if (p.gap > 0) {
        dl->Item(StrL("gap"), StrDup(a, fmt("%d", (int)p.gap)));
    }
    if (p.radius > 0) {
        dl->Item(StrL("radius"), StrDup(a, fmt("%d", (int)p.radius)));
    }
    if (p.border > 0) {
        dl->Item(StrL("border"), StrDup(a, fmt("%d", (int)p.border)));
    }
    if (p.font > 0) {
        dl->Item(StrL("font size"), StrDup(a, fmt("%d", (int)p.font)));
    }
    if (p.hasBg) {
        dl->Item(StrL("background"),
                 StrDup(a, fmt("#%02x%02x%02x", p.bg.r, p.bg.g, p.bg.b)));
    }
    if (p.text.s && len(p.text) > 0) {
        dl->Item(StrL("text"), p.text);
    }
    body->Child(dl->IntoEl());
    // The live edit, which is what Rust's DivInspector is for.
    if (El* editor = StyleEditor(cx, p)) {
        body->Child(editor);
    }
    panel->Child(body);
    return panel;
}

} // namespace component
} // namespace gpui
