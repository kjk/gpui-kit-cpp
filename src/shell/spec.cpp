#include "shell/spec.h"
#include "shell/policy.h"
#include "shell/component_registry.h"

namespace gpui::shell {

uint64_t StructureMix(uint64_t state, uint64_t value) {
    uint64_t rotated = (state << 23) | (state >> 41);
    uint64_t hashed = rotated ^ (value * 0x9E3779B97F4A7C15ull);
    hashed ^= hashed >> 30;
    hashed *= 0xBF58476D1CE4E5B9ull;
    return hashed ^ (hashed >> 27);
}

// A method name is identified by what it says rather than by where it is.
// Rust hashes the `&'static str`'s pointer, because upstream's reflection
// table hands the same pointer to every call of one builder method; here a
// name arrives copied into a per-call arena, so there is no pointer to lean
// on and the bytes are what separate two names.
static uint64_t StructureName(Str name) {
    uint64_t hashed = 0;
    for (int i = 0; i < len(name); i++) {
        hashed = StructureMix(hashed, (uint64_t)(uint8_t)name.s[i]);
    }
    return StructureMix(hashed, (uint64_t)len(name));
}

// What this node contributes to a fingerprint: which constructor produced it,
// and nothing it carries. A Text's string, a Button's id, a VirtualList's item
// count and a ChildView's handle are all *values* as far as a template is
// concerned.
static uint64_t ComponentShape(const Component& component) {
    // A registered component's shape is which descriptor it is: every one of
    // them shares the kind.
    if (component.kind == ComponentKind::Registered)
        return StructureMix(59, (uint64_t)component.index);
    return StructureMix(0, (uint64_t)component.kind);
}

// What this operation contributes: which call it was, and not what was passed
// to it. Arguments are left out because a colour, a length or a label changing
// is precisely the case a template exists to serve, and a CallbackId is left
// out because it is minted per render and retired with the snapshot
// generation, so keeping it would make every description containing a single
// handler look like a new shape.
static uint64_t OpShape(const SpecOp& op) {
    switch (op.kind) {
        case SpecOpKind::NullaryStyle:
            return StructureMix(1, StructureName(op.name));
        case SpecOpKind::ParamStyle:
            return StructureMix(2, StructureName(op.name));
        case SpecOpKind::Method:
            return StructureMix(3, StructureName(op.name));
        case SpecOpKind::Callback:
            return StructureMix(4, StructureName(op.name));
        // Shaped like a Callback and distinct from one: the action's name is
        // what the handler is bound to, so two different actions are two
        // different structures. Without this the switch fell through to 0 and
        // every action in a description hashed alike.
        case SpecOpKind::ActionCallback:
            return StructureMix(5, StructureName(op.name));
        // The detached node these point at is part of the shape: a hover style
        // and the declarations inside it are one structure.
        case SpecOpKind::StateStyle:
            return StructureMix(StructureMix(6, StructureName(op.name)),
                                op.node);
        // The group name is left out for the reason arguments are: a row
        // whose group is keyed by its data is still the same shape.
        case SpecOpKind::GroupHover:
            return StructureMix(10, op.node);
        case SpecOpKind::Slot:
            return StructureMix(StructureMix(7, StructureName(op.name)),
                                op.node);
        case SpecOpKind::RegisteredMethod:
            return StructureMix(3, StructureName(op.name));
    }
    return 0;
}

Template::~Template() {
    delete arena;
    VecReset(slots);
}

const char* ComponentName(const Component& component) {
    switch (component.kind) {
        case ComponentKind::Div:
            return "div";
        case ComponentKind::HFlex:
            return "h_flex";
        case ComponentKind::VFlex:
            return "v_flex";
        case ComponentKind::ChildView:
            return "child_view";
        case ComponentKind::Text:
            return "text";
        case ComponentKind::TextView:
            return "TextView";
        case ComponentKind::Button:
            return "Button";
        case ComponentKind::Link:
            return "Link";
        case ComponentKind::Checkbox:
            return "Checkbox";
        case ComponentKind::Switch:
            return "Switch";
        case ComponentKind::Scrollbar:
            return "Scrollbar";
        case ComponentKind::Input:
            return "Input";
        case ComponentKind::Textarea:
            return "Textarea";
        case ComponentKind::NumberInput:
            return "NumberInput";
        case ComponentKind::OtpInput:
            return "OtpInput";
        case ComponentKind::Svg:
            return "svg";
        case ComponentKind::Accordion:
            return "Accordion";
        case ComponentKind::AccordionItem:
            return "AccordionItem";
        case ComponentKind::AccordionHeader:
            return "AccordionHeader";
        case ComponentKind::AccordionPanel:
            return "AccordionPanel";
        case ComponentKind::AccordionTrigger:
            return "AccordionTrigger";
        case ComponentKind::Pagination:
            return "Pagination";
        case ComponentKind::Avatar:
            return "Avatar";
        case ComponentKind::AvatarImage:
            return "AvatarImage";
        case ComponentKind::AvatarFallback:
            return "AvatarFallback";
        case ComponentKind::Image:
            return "image";
        case ComponentKind::PathFill:
            return "path fill";
        case ComponentKind::PathStroke:
            return "path stroke";
        case ComponentKind::Tabs:
            return "Tabs";
        case ComponentKind::Tab:
            return "Tab";
        case ComponentKind::Progress:
            return "Progress";
        case ComponentKind::ProgressTrack:
            return "ProgressTrack";
        case ComponentKind::ProgressIndicator:
            return "ProgressIndicator";
        case ComponentKind::FpsMonitor:
            return "FpsMonitor";
        case ComponentKind::Slider:
            return "Slider";
        case ComponentKind::SliderTrack:
            return "SliderTrack";
        case ComponentKind::SliderIndicator:
            return "SliderIndicator";
        case ComponentKind::SliderThumb:
            return "SliderThumb";
        case ComponentKind::Radio:
            return "Radio";
        case ComponentKind::Toggle:
            return "Toggle";
        case ComponentKind::RadioGroup:
            return "RadioGroup";
        case ComponentKind::ToggleGroup:
            return "ToggleGroup";
        case ComponentKind::Table:
            return "Table";
        case ComponentKind::TableHeader:
            return "TableHeader";
        case ComponentKind::TableBody:
            return "TableBody";
        case ComponentKind::TableRow:
            return "TableRow";
        case ComponentKind::TableHead:
            return "TableHead";
        case ComponentKind::TableCell:
            return "TableCell";
        case ComponentKind::TableCaption:
            return "TableCaption";
        case ComponentKind::HResizable:
            return "h_resizable";
        case ComponentKind::VResizable:
            return "v_resizable";
        case ComponentKind::ResizablePanel:
            return "resizable_panel";
        case ComponentKind::Collapsible:
            return "Collapsible";
        case ComponentKind::Popover:
            return "Popover";
        case ComponentKind::HoverCard:
            return "HoverCard";
        case ComponentKind::Popup:
            return "Popup";
        case ComponentKind::Select:
            return "Select";
        case ComponentKind::Combobox:
            return "Combobox";
        case ComponentKind::DatePicker:
            return "DatePicker";
        case ComponentKind::DockArea:
            return "dock_area";
        case ComponentKind::DockContent:
            return "dock_content";
        case ComponentKind::VVirtualList:
            return "v_virtual_list";
        case ComponentKind::HVirtualList:
            return "h_virtual_list";
        case ComponentKind::List:
            return "list";
        case ComponentKind::UniformList:
            return "uniform_list";
        case ComponentKind::Registered:
            return component.text.s ? component.text.s : "element";
    }
    return "element";
}

static void SetSpecError(SpecError* error, SpecErrorKind kind,
                         Str component = {}) {
    if (!error) return;
    error->kind = kind;
    error->component = component;
}

Str SpecErrorMessage(Arena* arena, const SpecError& error) {
    switch (error.kind) {
        case SpecErrorKind::None:
            return {};
        case SpecErrorKind::Claimed:
            return StrDup(
                arena,
                StrL("this element was given to a method that takes one — a "
                     "state style's declarations, or a named slot such as "
                     "content — and cannot also be added to the tree"));
        case SpecErrorKind::Expired:
            return StrDup(arena,
                          StrL("this element belongs to a previous render "
                               "pass; elements are single-use values and must "
                               "be rebuilt each time render runs"));
        case SpecErrorKind::AlreadyParented:
            return StrDup(arena, fmt("element `%s` was already added to a "
                                     "parent; elements are single-use values",
                                     error.component));
        case SpecErrorKind::SelfParent:
            return StrDup(arena, StrL("an element cannot be added to itself"));
        case SpecErrorKind::DuplicateChildView:
            return StrDup(
                arena,
                StrL("a child view handle can be mounted only once in one "
                     "snapshot; create a second Entity for a second position"));
        case SpecErrorKind::TooDeep:
            return StrDup(
                arena,
                fmt("this element would nest the description more than %d "
                    "levels deep; elements, filled slots and component "
                    "element arguments may nest at most %d levels",
                    SpecArena::kMaxDescriptionDepth,
                    SpecArena::kMaxDescriptionDepth));
        case SpecErrorKind::Cycle:
            return StrDup(
                arena,
                StrL("an element cannot be placed inside itself or inside an "
                     "element it contains"));
    }
    return {};
}

SpecArena::SpecArena() {
    arena = ArenaNew();
    ownsArena = true;
}

SpecArena::SpecArena(Arena* borrowed) {
    arena = borrowed;
    ownsArena = false;
}

SpecArena::~SpecArena() {
    ReleasePolicies();
    if (ownsArena) ArenaDelete(arena);
}

void SpecArena::ReleasePolicies() {
    for (int i = 0; i < len(policies); i++) PolicyRelease(policies[i]);
    VecClear(policies);
}

void SpecArena::Reset() {
    ReleasePolicies();
    VecClear(nodes);
    VecClear(parented);
    VecClear(claimed);
    VecClear(holders);
    VecClear(heights);
    VecClear(mountedViews);
    virtualItems = 0;
    structure = 0;
    if (ownsArena) arena->Reset();
}

Component SpecArena::CopyComponent(const Component& source) {
    Component out = source;
    if (source.policy) {
        if (VecAppend(policies, source.policy)) {
            PolicyRetain(source.policy);
        } else {
            out.policy = nullptr;
        }
    }
    out.text = StrDup(arena, source.text);
    out.value = StrDup(arena, source.value);
    out.background.color = StrDup(arena, source.background.color);
    out.background.fromColor = StrDup(arena, source.background.fromColor);
    out.background.toColor = StrDup(arena, source.background.toColor);
    out.background.colorSpace = StrDup(arena, source.background.colorSpace);
    if (source.virtualList) {
        out.virtualList = ArenaNew<VirtualListSpec>(arena);
        *out.virtualList = *source.virtualList;
        out.virtualList->id = StrDup(arena, source.virtualList->id);
        if (source.virtualList->sizeCount > 0) {
            out.virtualList->sizes = (Size*)Alloc(
                arena,
                (int)(sizeof(Size) * (size_t)source.virtualList->sizeCount));
            memcpy(out.virtualList->sizes, source.virtualList->sizes,
                   sizeof(Size) * (size_t)source.virtualList->sizeCount);
        }
    }
    if (source.list) {
        out.list = ArenaNew<ListSpec>(arena);
        *out.list = *source.list;
        out.list->id = StrDup(arena, source.list->id);
    }
    return out;
}

static Bridged DupBridged(Arena* arena, const Bridged& source) {
    Bridged out = source;
    if (out.kind == BridgedKind::String) {
        out.string = StrDup(arena, source.string);
    } else if (out.kind == BridgedKind::Background && source.background) {
        BackgroundSpec* spec = ArenaNew<BackgroundSpec>(arena);
        *spec = *source.background;
        spec->color = StrDup(arena, source.background->color);
        spec->fromColor = StrDup(arena, source.background->fromColor);
        spec->toColor = StrDup(arena, source.background->toColor);
        spec->colorSpace = StrDup(arena, source.background->colorSpace);
        out.background = spec;
    } else if (out.kind == BridgedKind::Shadows && source.shadowCount > 0 &&
               source.shadows) {
        ShadowSpec* specs = (ShadowSpec*)Alloc(
            arena, source.shadowCount * (int)sizeof(ShadowSpec));
        for (int i = 0; i < source.shadowCount; i++) {
            specs[i] = source.shadows[i];
            specs[i].color = StrDup(arena, source.shadows[i].color);
        }
        out.shadows = specs;
    }
    return out;
}

SpecOp SpecArena::CopyOp(const SpecOp& source) {
    SpecOp out = source;
    out.name = StrDup(arena, source.name);
    if (source.argCount > 0) {
        out.args = (Bridged*)Alloc(
            arena, (int)(sizeof(Bridged) * (size_t)source.argCount));
        for (int i = 0; i < source.argCount; i++) {
            out.args[i] = DupBridged(arena, source.args[i]);
        }
    }
    return out;
}

SpecId SpecArena::Push(const Component& component) {
    structure = StructureMix(structure, ComponentShape(component));
    SpecNode* node = ArenaNew<SpecNode>(arena);
    node->component = CopyComponent(component);
    VecAppend(nodes, node);
    VecAppend(parented, 0);
    VecAppend(claimed, 0);
    VecAppend(holders, kNoHolder);
    VecAppend(heights, (uint8_t)1);
    return (SpecId)(len(nodes) - 1);
}

bool SpecArena::PushChildView(const Component& component, SpecId* out,
                              SpecError* error) {
    if (component.kind != ComponentKind::ChildView) {
        SetSpecError(error, SpecErrorKind::Expired);
        return false;
    }
    for (int i = 0; i < len(mountedViews); i++) {
        if (mountedViews[i] == component.handle) {
            SetSpecError(error, SpecErrorKind::DuplicateChildView);
            return false;
        }
    }
    VecAppend(mountedViews, component.handle);
    SpecId id = Push(component);
    if (out) *out = id;
    return true;
}

bool SpecArena::PushDockArea(uint64_t handle, SpecId* out, SpecError* error) {
    for (int i = 0; i < len(mountedViews); i++) {
        if (mountedViews[i] == handle) {
            SetSpecError(error, SpecErrorKind::DuplicateChildView);
            return false;
        }
    }
    VecAppend(mountedViews, handle);
    Component component;
    component.kind = ComponentKind::DockArea;
    component.handle = handle;
    SpecId id = Push(component);
    if (out) *out = id;
    return true;
}

const SpecNode* SpecArena::Node(SpecId id) const {
    return id < (SpecId)len(nodes) ? nodes[(int)id] : nullptr;
}

bool SpecArena::CheckLive(SpecId id, SpecError* error) const {
    if (id >= (SpecId)len(nodes) || !nodes[(int)id]) {
        SetSpecError(error, SpecErrorKind::Expired);
        return false;
    }
    if (parented[(int)id]) {
        SetSpecError(error, SpecErrorKind::AlreadyParented,
                     Str(ComponentName(nodes[(int)id]->component)));
        return false;
    }
    return true;
}

bool SpecArena::CheckHold(bool hasHolder, SpecId holder, const SpecId* elements,
                          int count, SpecError* error) const {
    uint32_t height = 0;
    for (int i = 0; i < count; i++) {
        SpecId element = elements ? elements[i] : 0;
        if (element >= (SpecId)len(heights)) {
            SetSpecError(error, SpecErrorKind::Expired);
            return false;
        }
        uint32_t next = (uint32_t)heights[(int)element] + 1;
        if (next > height) height = next;
    }
    if (height > (uint32_t)kMaxDescriptionDepth) {
        SetSpecError(error, SpecErrorKind::TooDeep);
        return false;
    }
    if (!hasHolder) return true;
    if (holder >= (SpecId)len(heights)) {
        SetSpecError(error, SpecErrorKind::Expired);
        return false;
    }
    SpecId node = holder;
    for (;;) {
        if (height <= heights[(int)node]) return true;
        if (height > (uint32_t)kMaxDescriptionDepth) {
            SetSpecError(error, SpecErrorKind::TooDeep);
            return false;
        }
        SpecId next = holders[(int)node];
        if (next == kNoHolder) break;
        node = next;
        height += 1;
    }
    for (int i = 0; i < count; i++) {
        if (elements && elements[i] == node) {
            SetSpecError(error, SpecErrorKind::Cycle);
            return false;
        }
    }
    return true;
}

void SpecArena::Hold(SpecId holder, const SpecId* elements, int count) {
    uint32_t height = 0;
    for (int i = 0; i < count; i++) {
        if (!elements || elements[i] >= (SpecId)len(holders)) continue;
        holders[(int)elements[i]] = holder;
        uint32_t next = (uint32_t)heights[(int)elements[i]] + 1;
        if (next > height) height = next;
    }
    SpecId node = holder;
    while (node < (SpecId)len(heights) && height > heights[(int)node]) {
        heights[(int)node] = (uint8_t)height;
        SpecId next = holders[(int)node];
        if (next == kNoHolder) break;
        node = next;
        height += 1;
    }
}

bool SpecArena::PushOp(SpecId id, const SpecOp& op, SpecError* error) {
    if (!CheckLive(id, error)) return false;
    bool slot = op.kind == SpecOpKind::Slot;
    if (slot) {
        if (!CheckLive(op.node, error)) return false;
        if (holders[(int)op.node] != kNoHolder) {
            SetSpecError(error, SpecErrorKind::Claimed);
            return false;
        }
        if (!CheckHold(true, id, &op.node, 1, error)) return false;
    }
    // After the checks, not before: a rejected call records nothing, so it
    // must not move the shape either.
    structure = StructureMix(structure, OpShape(op));
    if (!nodes[(int)id]->ops.Append(arena, CopyOp(op))) return false;
    if (slot) Hold(id, &op.node, 1);
    return true;
}

bool SpecArena::FillSlot(SpecId holder, Str name, SpecId element,
                         SpecError* error) {
    if (!CanClaim(element, error)) return false;
    SpecOp op = {};
    op.kind = SpecOpKind::Slot;
    op.name = name;
    op.node = element;
    if (!PushOp(holder, op, error)) return false;
    return Claim(element, error);
}

bool SpecArena::Claim(SpecId id, SpecError* error) {
    if (!CheckLive(id, error)) return false;
    if (claimed[(int)id]) {
        SetSpecError(error, SpecErrorKind::Claimed);
        return false;
    }
    structure = StructureMix(structure, StructureMix(8, id));
    claimed[(int)id] = 1;
    return true;
}

bool SpecArena::CanClaim(SpecId id, SpecError* error) const {
    if (!CheckLive(id, error)) return false;
    if (claimed[(int)id]) {
        SetSpecError(error, SpecErrorKind::Claimed);
        return false;
    }
    return true;
}

bool SpecArena::Attach(SpecId parent, SpecId child, SpecError* error) {
    if (!CheckLive(parent, error) || !CheckLive(child, error)) return false;
    if (claimed[(int)child]) {
        SetSpecError(error, SpecErrorKind::Claimed);
        return false;
    }
    if (parent == child) {
        SetSpecError(error, SpecErrorKind::SelfParent);
        return false;
    }
    if (!CheckHold(true, parent, &child, 1, error)) return false;
    // The tree is the half of the shape the nodes themselves do not carry: the
    // same components in a different arrangement are a different structure,
    // and a template could not fill one from the other.
    structure = StructureMix(StructureMix(structure, parent),
                             (uint64_t)child ^ (1ull << 32));
    parented[(int)child] = 1;
    if (!nodes[(int)parent]->children.Append(arena, child)) return false;
    Hold(parent, &child, 1);
    return true;
}

// Re-run the recorder over copied arguments: adapter payloads may contain
// strings, nested arrays and element ids, so memcpy cannot relocate them.
static ComponentArgument CopyArgument(Arena* arena,
                                      const ComponentArgument& from,
                                      SpecId base) {
    ComponentArgument out = from;
    out.string = StrDup(arena, from.string);
    if (from.kind == ComponentArgumentKind::Element) out.element += base;
    if (from.count) {
        auto* items = (ComponentArgument*)Alloc(
            arena, sizeof(ComponentArgument) * from.count);
        for (int i = 0; i < from.count; i++)
            items[i] = CopyArgument(arena, from.items[i], base);
        out.items = items;
    }
    return out;
}

static ComponentPayload CopyPayload(Arena* arena, const ComponentPayload& from,
                                    SpecId base) {
    if (!from.factory) return from;
    auto* args = (ComponentArgument*)Alloc(
        arena, sizeof(ComponentArgument) * from.argumentCount);
    for (int i = 0; i < from.argumentCount; i++)
        args[i] = CopyArgument(arena, from.arguments[i], base);
    PayloadBuild build;
    build.a = arena;
    if (!from.factory(&build, args, from.argumentCount)) return {};
    build.out.factory = from.factory;
    build.out.arguments = args;
    build.out.argumentCount = from.argumentCount;
    return build.out;
}

SpecId SpecArena::Graft(const Template& tmpl) {
    SpecId base = (SpecId)len(nodes);
    const SpecArena* source = tmpl.arena;
    if (!source) return base;
    for (int i = 0; i < len(source->nodes); i++) {
        const SpecNode* from = source->nodes[i];
        SpecNode* node = ArenaNew<SpecNode>(arena);
        node->component = CopyComponent(from->component);
        node->component
            .payload = CopyPayload(arena, from->component.payload, base);
        for (const SpecOp& op : from->ops) {
            SpecOp copied = CopyOp(op);
            copied.payload = CopyPayload(arena, op.payload, base);
            if (copied.kind == SpecOpKind::StateStyle ||
                copied.kind == SpecOpKind::GroupHover ||
                copied.kind == SpecOpKind::Slot) {
                copied.node += base;
            }
            node->ops.Append(arena, copied);
        }
        for (SpecId child : from->children) {
            node->children.Append(arena, child + base);
        }
        VecAppend(nodes, node);
        VecAppend(parented, source->parented[i]);
        VecAppend(claimed, source->claimed[i]);
        SpecId held = kNoHolder;
        if (i < len(source->holders) && source->holders[i] != kNoHolder) {
            held = source->holders[i] + base;
        }
        VecAppend(holders, held);
        VecAppend(heights,
                  i < len(source->heights) ? source->heights[i] : (uint8_t)1);
    }
    // The root arrives with no parent so the caller can attach it, whatever it
    // was in the template.
    parented[(int)(tmpl.root + base)] = 0;
    if ((int)(tmpl.root + base) < len(holders)) {
        holders[(int)(tmpl.root + base)] = kNoHolder;
    }

    // One mix for the whole graft rather than one per node: the template's own
    // fingerprint already summarizes everything inside it, and a description
    // that instantiates the same template twice must not look like one that
    // instantiated two different ones.
    structure = StructureMix(structure, StructureMix(9, source->structure));
    return tmpl.root + base;
}

bool SpecArena::WriteSlot(SpecId base, const Slot& slot, const SlotValue& value,
                          SpecError* error) {
    SpecId target = slot.node + base;
    if (target >= (SpecId)len(nodes) || !nodes[(int)target]) {
        SetSpecError(error, SpecErrorKind::Expired);
        return false;
    }
    SpecNode* node = nodes[(int)target];
    if (slot.site.kind == SlotSiteKind::Text &&
        value.kind == SlotValueKind::Text) {
        node->component.kind = ComponentKind::Text;
        node->component.text = StrDup(arena, value.text);
        return true;
    }
    if (slot.site.kind == SlotSiteKind::Argument &&
        value.kind == SlotValueKind::Value) {
        if ((int)slot.site.op >= len(node->ops)) {
            SetSpecError(error, SpecErrorKind::Expired);
            return false;
        }
        SpecOp& op = node->ops[slot.site.op];
        if (op.kind != SpecOpKind::ParamStyle &&
            op.kind != SpecOpKind::Method) {
            SetSpecError(error, SpecErrorKind::Expired);
            return false;
        }
        if ((int)slot.site.argument >= op.argCount) {
            SetSpecError(error, SpecErrorKind::Expired);
            return false;
        }
        op.args[slot.site.argument] = DupBridged(arena, value.value);
        return true;
    }
    if (slot.site.kind == SlotSiteKind::Handler &&
        value.kind == SlotValueKind::Handler) {
        if ((int)slot.site.op >= len(node->ops) ||
            node->ops[slot.site.op].kind != SpecOpKind::Callback) {
            SetSpecError(error, SpecErrorKind::Expired);
            return false;
        }
        node->ops[slot.site.op].callback = value.handler;
        return true;
    }
    // Every pairing is decided when the slot is recorded, so a mismatch is the
    // runtime disagreeing with itself rather than a script mistake.
    SetSpecError(error, SpecErrorKind::Expired);
    return false;
}

bool SpecArena::ClaimVirtualItems(uint64_t count, uint64_t limit) {
    if (UINT64_MAX - virtualItems < count) return false;
    uint64_t total = virtualItems + count;
    if (total > limit) return false;
    virtualItems = total;
    return true;
}

static void Indent(StrBuilder* out, int depth) {
    for (int i = 0; i < depth; i++) out->Append(StrL("  "));
}

static void AppendBridged(StrBuilder* out, const Bridged& value) {
    switch (value.kind) {
        case BridgedKind::Nil:
            out->Append(StrL("nil"));
            break;
        case BridgedKind::Bool:
            out->Append(value.boolean ? StrL("true") : StrL("false"));
            break;
        case BridgedKind::Number:
            out->Append(fmt("%g", value.number));
            break;
        case BridgedKind::String:
            out->AppendChar('"');
            out->Append(value.string);
            out->AppendChar('"');
            break;
        case BridgedKind::Background:
            out->Append(StrL("Background("));
            if (value.background) {
                const BackgroundSpec& spec = *value.background;
                if (spec.kind == BackgroundKind::LinearGradient) {
                    out->Append(fmt("linear-gradient %g %s@%g %s@%g",
                                    (double)spec.angle, spec.fromColor,
                                    (double)spec.fromPosition, spec.toColor,
                                    (double)spec.toPosition));
                } else {
                    out->Append(spec.color);
                }
            }
            out->AppendChar(')');
            break;
        case BridgedKind::Shadows:
            out->Append(fmt("Shadows([%d])", value.shadowCount));
            break;
    }
}

static void AppendArgs(StrBuilder* out, const SpecOp& op);

static void AppendStateOps(StrBuilder* out, const SpecNode* state) {
    if (!state) {
        out->AppendChar('?');
        return;
    }
    for (const SpecOp& stateOp : state->ops) {
        if (stateOp.kind == SpecOpKind::NullaryStyle ||
            stateOp.kind == SpecOpKind::ParamStyle) {
            out->Append(StrL("."));
            out->Append(stateOp.name);
            if (stateOp.kind == SpecOpKind::ParamStyle)
                AppendArgs(out, stateOp);
        }
    }
}

static void AppendArgs(StrBuilder* out, const SpecOp& op) {
    out->AppendChar('(');
    for (int i = 0; i < op.argCount; i++) {
        if (i) out->Append(StrL(", "));
        AppendBridged(out, op.args[i]);
    }
    out->AppendChar(')');
}

void SpecArena::WriteTree(StrBuilder* out, SpecId id, int depth) const {
    const SpecNode* node = Node(id);
    if (!node) return;
    const Component& component = node->component;
    Indent(out, depth);
    out->Append(Str(ComponentName(component)));
    switch (component.kind) {
        case ComponentKind::TextView:
            out->Append(component.textViewFormat == TextViewFormat::Html
                            ? StrL(" html \"")
                            : StrL(" markdown \""));
            out->Append(component.text);
            out->Append(StrL("\" \""));
            out->Append(component.value);
            out->AppendChar('"');
            break;
        case ComponentKind::Text:
        case ComponentKind::Button:
        case ComponentKind::Link:
        case ComponentKind::Checkbox:
        case ComponentKind::Switch:
        case ComponentKind::Scrollbar:
        case ComponentKind::Svg:
        case ComponentKind::Image:
        case ComponentKind::Accordion:
        case ComponentKind::AccordionTrigger:
        case ComponentKind::Pagination:
        // The path is what an avatar image *is*; without it the dump says an
        // image is there but not which one.
        case ComponentKind::AvatarImage:
        case ComponentKind::Tabs:
        case ComponentKind::Tab:
        case ComponentKind::Progress:
        case ComponentKind::Radio:
        case ComponentKind::Toggle:
        case ComponentKind::RadioGroup:
        case ComponentKind::ToggleGroup:
        case ComponentKind::Table:
        case ComponentKind::TableHeader:
        case ComponentKind::TableBody:
        case ComponentKind::TableCaption:
        case ComponentKind::Popover:
        case ComponentKind::HoverCard:
        case ComponentKind::Popup:
        case ComponentKind::Select:
        case ComponentKind::Combobox:
        case ComponentKind::HResizable:
        case ComponentKind::VResizable:
            out->Append(StrL(" \""));
            out->Append(component.text);
            out->AppendChar('"');
            break;
        case ComponentKind::TableRow:
        case ComponentKind::TableHead:
        case ComponentKind::TableCell:
            out->Append(fmt(" \"%s\" #%u", component.text, component.index));
            break;
        case ComponentKind::DatePicker:
            out->Append(fmt(" \"%s\" #%llu", component.text,
                            (unsigned long long)component.handle));
            break;
        case ComponentKind::ChildView:
        case ComponentKind::Input:
        case ComponentKind::Textarea:
        case ComponentKind::NumberInput:
        case ComponentKind::OtpInput:
        case ComponentKind::Slider:
        case ComponentKind::SliderTrack:
        case ComponentKind::SliderIndicator:
        case ComponentKind::SliderThumb:
            out->Append(fmt(" #%llu", (unsigned long long)component.handle));
            break;
        case ComponentKind::VVirtualList:
        case ComponentKind::HVirtualList:
            if (component.virtualList) {
                out->Append(fmt(" \"%s\" ×%d", component.virtualList->id,
                                component.virtualList->sizeCount));
            }
            break;
        case ComponentKind::List:
        case ComponentKind::UniformList:
            if (component.list) {
                out->Append(fmt(" \"%s\" ×%d", component.list->id,
                                component.list->itemCount));
            }
            break;
        default:
            break;
    }

    for (const SpecOp& op : node->ops) {
        if (op.kind == SpecOpKind::NullaryStyle) {
            out->Append(StrL(" ."));
            out->Append(op.name);
        } else if (op.kind == SpecOpKind::ParamStyle) {
            out->Append(StrL(" ."));
            out->Append(op.name);
            AppendArgs(out, op);
        } else if (op.kind == SpecOpKind::Method) {
            out->Append(StrL(" :"));
            out->Append(op.name);
            if (StrEq(op.name, StrL("loop")) && op.argCount == 5 &&
                op.args[0].kind == BridgedKind::String &&
                op.args[1].kind == BridgedKind::Number &&
                op.args[2].kind == BridgedKind::Number &&
                op.args[3].kind == BridgedKind::Number &&
                op.args[4].kind == BridgedKind::String) {
                out->Append(fmt("(%s, %g..%g, %gms, %s)", op.args[0].string,
                                op.args[1].number, op.args[2].number,
                                op.args[3].number, op.args[4].string));
            } else if (StrEq(op.name, StrL("frames"))) {
                if (op.argCount && op.args[0].kind == BridgedKind::Number) {
                    out->Append(fmt("(%gms, ", op.args[0].number));
                    for (int i = 1; i < op.argCount; i++) {
                        if (i > 1) out->AppendChar('|');
                        out->Append(op.args[i].kind == BridgedKind::String
                                        ? op.args[i].string
                                        : StrL("?"));
                    }
                    out->AppendChar(')');
                } else {
                    out->Append(StrL("(?)"));
                }
            } else if (StrEq(op.name, StrL("spin"))) {
                if (op.argCount == 1 && op.args[0].kind == BridgedKind::Number)
                    out->Append(fmt("(%gms)", op.args[0].number));
                else
                    out->Append(StrL("(?)"));
            } else {
                AppendArgs(out, op);
            }
        } else if (op.kind == SpecOpKind::RegisteredMethod) {
            out->Append(StrL(" :"));
            out->Append(op.name);
            out->Append(StrL("(registered)"));
        } else if (op.kind == SpecOpKind::Callback) {
            out->Append(StrL(" :"));
            out->Append(op.name);
            out->Append(StrL("(fn)"));
        } else if (op.kind == SpecOpKind::ActionCallback) {
            out->Append(StrL(" :on_action("));
            out->Append(op.name);
            out->Append(StrL(", fn)"));
        } else if (op.kind == SpecOpKind::StateStyle) {
            out->Append(StrL(" :"));
            out->Append(op.name);
            out->AppendChar('(');
            AppendStateOps(out, Node(op.node));
            out->AppendChar(')');
        } else if (op.kind == SpecOpKind::GroupHover) {
            // Rust's Debug of the group name is a quoted string:
            // `:group_hover["row"](.w(200))`.
            out->Append(StrL(" :group_hover[\""));
            out->Append(op.name);
            out->Append(StrL("\"]("));
            AppendStateOps(out, Node(op.node));
            out->AppendChar(')');
        }
    }
    out->AppendChar('\n');

    for (const SpecOp& op : node->ops) {
        if (op.kind != SpecOpKind::Slot) continue;
        Indent(out, depth + 1);
        out->AppendChar('@');
        out->Append(op.name);
        out->AppendChar('\n');
        WriteTree(out, op.node, depth + 2);
    }
    for (SpecId child : node->children) WriteTree(out, child, depth + 1);
}

Str SpecArena::DebugTree(Arena* into, SpecId root) const {
    StrBuilder out(into);
    WriteTree(&out, root, 0);
    return out.TakeStr();
}

} // namespace gpui::shell
