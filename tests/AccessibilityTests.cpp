/* Accessibility semantics ported from the role/state/action assertions in
 * crates/base and crates/ui. Most tests pin the portable tree independently
 * of an OS; Windows also probes the actual UI Automation COM projection. */

#include "Test.h"

#include <math.h>

#if GPUI_OS_WINDOWS
namespace gpui {
// Internal conformance probe implemented beside the UIA provider, not part of
// the published header surface.
bool AccessibilityWinSmokeTest(Window* win, uint32_t nodeId);
bool AccessibilityWinPartsSmokeTest(Window* win, uint32_t nodeId);
bool AccessibilityWinAriaSmokeTest();
bool AccessibilityWinPropertyChangesSmokeTest();
bool AccessibilityWinFocusChangesSmokeTest();
bool AccessibilityWinTextChangesSmokeTest();
bool AccessibilityWinSelectionEventsSmokeTest();
bool AccessibilityWinSelectionItemActionsSmokeTest();
bool AccessibilityWinSelectionContainerSmokeTest();
bool AccessibilityWinDialogEventsSmokeTest();
} // namespace gpui
#endif
#if GPUI_OS_LINUX
namespace gpui {
// Drives the AT-SPI handlers over a socketpair; beside the adapter too.
bool AccessibilityLinuxPartsSmokeTest(Window* win, uint32_t nodeId);
bool AccessibilityLinuxEventSmokeTest();
} // namespace gpui
#endif
#if GPUI_OS_MAC
namespace gpui {
bool AccessibilityMacPartsSmokeTest(Window* win, uint32_t nodeId);
bool AccessibilityMacSelectionSmokeTest();
} // namespace gpui
#endif

struct AccessibilityFrame {
    App app;
    Window* win = nullptr;
    Arena* arena = nullptr;
    Ctx cx = {};
};

static AccessibilityFrame NewAccessibilityFrame() {
    AccessibilityFrame f;
    f.win = new Window();
    f.arena = ArenaNew();
    f.win->app = &f.app;
    f.cx.app = &f.app;
    f.cx.win = f.win;
    f.cx.a = f.arena;
    return f;
}

static void FreeAccessibilityFrame(AccessibilityFrame* f) {
    VecReset(f->win->accessibility);
    WindowKeyedFree(f->win);
    delete f->win;
    f->win = nullptr;
    ArenaDelete(f->arena);
    f->arena = nullptr;
    EntityDropAll(&f->app);
}

static const AccessibilityNode* RoleNode(const Vec<AccessibilityNode>& nodes,
                                         AccessibilityRole role,
                                         int occurrence = 0) {
    for (int i = 0; i < len(nodes); i++) {
        if (nodes[i].info.role == role && occurrence-- == 0) {
            return &nodes[i];
        }
    }
    return nullptr;
}

static void Increment(int* value) {
    (*value)++;
}

static void TheTreeSkipsVisualBoxesButKeepsSemanticParents() {
    AccessibilityFrame f = NewAccessibilityFrame();
    int clicks = 0;
    El* dialog = Div(f.arena)->Role(AccessibilityRole::Dialog);
    El* visual = Div(f.arena)->Pad(8);
    El* button = Button::New(&f.cx, StrL("save"))
                     ->OnClick(MkFunc0(Increment, &clicks))
                     ->Child(TextEl(f.arena, StrL("Save")))
                     ->Child(TextEl(f.arena, StrL("changes")));
    visual->Child(button);
    dialog->Child(visual);

    IdsCollect(dialog);
    AccessibilityCollect(dialog, &f.win->accessibility);
    utassert(len(f.win->accessibility) == 2);
    const AccessibilityNode* dialogNode =
        RoleNode(f.win->accessibility, AccessibilityRole::Dialog);
    const AccessibilityNode* buttonNode =
        RoleNode(f.win->accessibility, AccessibilityRole::Button);
    utassert(dialogNode && buttonNode);
    if (dialogNode && buttonNode) {
        utassert(dialogNode->parent == -1);
        utassert(buttonNode->parent == 0);
        utassert(base::StrEq(buttonNode->info.label, StrL("Save changes")));
        utassert(buttonNode->actions & AccessibilityActionDefault);
        utassert(buttonNode->actions & AccessibilityActionFocus);
        utassert(WindowAccessibilityNode(f.win, buttonNode->id) == buttonNode);
        utassert(WindowAccessibilityPerform(f.win, buttonNode->id,
                                            AccessibilityAction::Default));
        utassert(clicks == 1);
        utassert(WindowAccessibilityPerform(f.win, buttonNode->id,
                                            AccessibilityAction::Focus));
        utassert(f.win->focusId == buttonNode->focusId);
#if GPUI_OS_WINDOWS
        utassert(AccessibilityWinSmokeTest(f.win, dialogNode->id));
#endif
    }
    FreeAccessibilityFrame(&f);
}

// crates/kit/tests/integration/painted_text.rs:
// labels_expose_their_text_to_assistive_technology.
static void LabelsExposeTheirTextToAssistiveTechnology() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    using component::Label;
    El* labels = Div(f.arena)->Id(StrL("labels"));
    auto add = [&](Label* label) {
        El* el = label->IntoEl();
        labels->Child(el);
        return el;
    };
    El* automatic = add(Label::New(&f.cx, StrL("Account details")));
    El* cpu = add(Label::New(&f.cx, StrL("CPU"))
                      ->Secondary(StrL("12%"))
                      ->Id(StrL("cpu")));
    El* secret = add(
        Label::New(&f.cx, StrL("hunter2"))->Masked(true)->Id(StrL("password")));
    El* empty = add(Label::New(&f.cx, StrL(""))->Id(StrL("empty")));
    Str rowNames[] = {StrL("Row 0"), StrL("Row 1")};
    for (int i = 0; i < 2; i++) {
        add(Label::New(&f.cx, rowNames[i])
                ->Id(ElementIdNamed(f.arena, StrL("row"), i)));
    }
    IdsCollect(labels);
    AccessibilityCollect(labels, &f.win->accessibility);
    const auto& nodes = f.win->accessibility;
    utassert(len(nodes) == 4);
    utassert(len(automatic->id) > 0 && StrEq(cpu->id, StrL("cpu")));
    if (len(nodes) == 4) {
        utassert(nodes[0].info.role == AccessibilityRole::Label);
        utassert(StrEq(nodes[0].info.value, StrL("Account details")));
        utassert(nodes[1].info.role == AccessibilityRole::Label);
        utassert(StrEq(nodes[1].info.value, StrL("CPU 12%")));
        utassert(StrEq(nodes[1].info.PlatformName(), StrL("CPU 12%")));
        utassert(nodes[2].id != nodes[3].id);
        utassert(StrEq(nodes[2].info.value, rowNames[0]));
        utassert(StrEq(nodes[3].info.value, rowNames[1]));
#if GPUI_OS_WINDOWS
        utassert(AccessibilityWinSmokeTest(f.win, nodes[1].id));
#endif
    }
    utassert(secret->accessibility.role == AccessibilityRole::None);
    utassert(empty->accessibility.role == AccessibilityRole::None);
    FreeAccessibilityFrame(&f);
}

// crates/story/src/stories/input_story.rs:
// content_type_labels_are_accessible.
static void ContentTypeLabelsAreAccessible() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    using component::Label;
    const char* labels[] = {
        "Name",
        "Username",
        "Password",
        "New password",
        "One-time code",
        "Email",
        "Telephone",
        "URL",
        "Credit card number",
        "Credit card expiration",
        "Credit card security code",
        "Postal code",
    };
    El* page = Div(f.arena)->Id(StrL("content-types"));
    for (int i = 0; i < 12; i++) {
        page->Child(Label::New(&f.cx, Str(labels[i]))
                        ->Id(fmt("content-type-label-%d", i))
                        ->IntoEl());
    }
    IdsCollect(page);
    AccessibilityCollect(page, &f.win->accessibility);
    const auto& nodes = f.win->accessibility;
    for (int i = 0; i < 12; i++) {
        bool found = false;
        for (int n = 0; n < len(nodes); n++) {
            if (nodes[n].info.role == AccessibilityRole::Label &&
                StrEq(nodes[n].info.value, Str(labels[i]))) {
                found = true;
                break;
            }
        }
        utassert(found);
    }
    FreeAccessibilityFrame(&f);
}

// crates/story/src/stories/shell_story.rs:
// shell_labels_are_accessible.
static void ShellLabelsAreAccessible() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    using component::Label;
    const char* symbols[] = {"AAPL.US", "NVDA.US",  "MSFT.US", "TSLA.US",
                             "AMZN.US", "GOOGL.US", "META.US", "700.HK",
                             "9988.HK", "0005.HK"};
    const char* names[] = {"Apple",   "NVIDIA",   "Microsoft", "Tesla",
                           "Amazon",  "Alphabet", "Meta",      "Tencent",
                           "Alibaba", "HSBC"};
    El* page = Div(f.arena)->Id(StrL("shell-labels"));
    page->Child(Label::New(&f.cx, StrL("Live quotes"))->IntoEl());
    page->Child(Label::New(&f.cx, StrL("Drawn by shell_story.rs"))->IntoEl());
    page->Child(Label::New(&f.cx, StrL("0 / 10 watched"))->IntoEl());
    page->Child(Label::New(&f.cx, StrL("tick 0"))->IntoEl());
    const char* headers[] = {"Symbol", "Last", "Change", "Volume"};
    for (int i = 0; i < 4; i++) {
        page->Child(
            Label::New(&f.cx, Str(headers[i]))->Id(Str(headers[i]))->IntoEl());
    }
    for (int i = 0; i < 10; i++) {
        El* row = Div(f.arena)->Id(fmt("shell-quote-%d", i));
        row->Child(Label::New(&f.cx, Str(symbols[i]))->IntoEl());
        row->Child(Label::New(&f.cx, Str(names[i]))->IntoEl());
        row->Child(
            Label::New(&f.cx, StrL("0.00"))->Id(fmt("last-%d", i))->IntoEl());
        row->Child(Label::New(&f.cx, StrL("+0.00%"))
                       ->Id(fmt("change-%d", i))
                       ->IntoEl());
        row->Child(
            Label::New(&f.cx, StrL("0"))->Id(fmt("volume-%d", i))->IntoEl());
        page->Child(row);
    }
    page->Child(Label::New(&f.cx, StrL("Nothing on the watchlist"))->IntoEl());
    const char* captions[] = {"Script renders", "Frames drawn", "Feed"};
    for (int i = 0; i < 3; i++) {
        El* reading = Div(f.arena)->Id(Str(captions[i]));
        reading->Child(Label::New(&f.cx, Str(captions[i]))->IntoEl());
        reading->Child(Label::New(&f.cx, StrL("0/s"))
                           ->Id(fmt("reading-value-%d", i))
                           ->IntoEl());
        reading->Child(Label::New(&f.cx, StrL("detail"))
                           ->Id(fmt("reading-detail-%d", i))
                           ->IntoEl());
        page->Child(reading);
    }
    page->Child(Label::New(&f.cx, StrL("Slowest single script render"))
                    ->IntoEl());
    page->Child(Label::New(&f.cx, StrL("Shape repeated"))->IntoEl());
    page->Child(Label::New(&f.cx, StrL("The script reads prices"))->IntoEl());
    const char* calls[] = {"native(\"market\")", "cx.theme()",
                           "Editing main.js"};
    const char* details[] = {"quotes", "theme", "reload"};
    for (int i = 0; i < 3; i++) {
        El* line = Div(f.arena)->Id(Str(calls[i]));
        line->Child(Label::New(&f.cx, Str(calls[i]))->IntoEl());
        line->Child(Label::New(&f.cx, Str(details[i]))->IntoEl());
        page->Child(line);
    }
    IdsCollect(page);
    AccessibilityCollect(page, &f.win->accessibility);
    const auto& nodes = f.win->accessibility;
    int labels = 0;
    for (int n = 0; n < len(nodes); n++) {
        if (nodes[n].info.role == AccessibilityRole::Label) {
            labels++;
        }
    }
    utassert(labels == 77);
    for (int i = 0; i < 10; i++) {
        bool symbol = false;
        bool name = false;
        for (int n = 0; n < len(nodes); n++) {
            if (nodes[n].info.role != AccessibilityRole::Label) {
                continue;
            }
            if (StrEq(nodes[n].info.value, Str(symbols[i]))) {
                symbol = true;
            }
            if (StrEq(nodes[n].info.value, Str(names[i]))) {
                name = true;
            }
        }
        utassert(symbol);
        utassert(name);
    }
    FreeAccessibilityFrame(&f);
}

static void StyledButtonsCanReplaceTheirVisibleAccessibleName() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    El* button = component::Button::New(&f.cx, StrL("row-action"))
                     ->Label(StrL("Save"))
                     ->AccessibilityLabel(StrL("Save the current document"))
                     ->IntoEl();
    AccessibilityCollect(button, &f.win->accessibility);
    const AccessibilityNode* node =
        RoleNode(f.win->accessibility, AccessibilityRole::Button);
    utassert(node &&
             base::StrEq(node->info.label, StrL("Save the current document")));
    FreeAccessibilityFrame(&f);
}

// crates/kit/tests/components.rs
// clipboard_reports_default_and_explicit_accessibility_names: an icon-only
// Clipboard needs a name without a caller-provided label.
static void ClipboardReportsDefaultAndExplicitAccessibilityNames() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);

    AccessibilityCollect(component::Clipboard::New(&f.cx, StrL("copy-key"))
                             ->Value(StrL("sk-1234"))
                             ->Tooltip(StrL("Copy"))
                             ->AccessibilityLabel(StrL("Copy API key"))
                             ->IntoEl(),
                         &f.win->accessibility);
    const AccessibilityNode* named =
        RoleNode(f.win->accessibility, AccessibilityRole::Button);
    utassert(named && base::StrEq(named->info.label, StrL("Copy API key")));

    AccessibilityCollect(component::Clipboard::New(&f.cx, StrL("copy-plain"))
                             ->Value(StrL("sk-1234"))
                             ->Tooltip(StrL("Copy"))
                             ->IntoEl(),
                         &f.win->accessibility);
    const AccessibilityNode* plain =
        RoleNode(f.win->accessibility, AccessibilityRole::Button);
    utassert(plain && base::StrEq(plain->info.label, StrL("Copy")));
    FreeAccessibilityFrame(&f);
}

// checkbox.rs / color_picker.rs / radio.rs / switch.rs, mod tests:
// an_explicit_accessibility_label_replaces_the_visible_one. The explicit name
// wins over the visible label, and what is drawn does not change with it.
// clipboard.rs test_clipboard_builder: Button derives the name from its
// visible label until an explicit accessible name is supplied.
static void ClipboardUsesItsVisibleLabelAsTheAccessibleName() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    Str label = StrL("Copy value"), name = StrL("Copy current value");
    auto* clipboard = component::Clipboard::New(&f.cx, StrL("copy"))
                          ->Value(StrL("Example"))
                          ->Label(label);
    utassert(StrEq(clipboard->label, label));
    utassert(!clipboard->accessibilityLabel.s);
    utassert(!clipboard->outline);
    utassert(clipboard->Outline()->outline);
    AccessibilityCollect(clipboard->IntoEl(), &f.win->accessibility);
    auto* button = RoleNode(f.win->accessibility, AccessibilityRole::Button);
    utassert(button && StrEq(button->info.label, label));
    clipboard->AccessibilityLabel(name);
    utassert(StrEq(clipboard->label, label));
    VecClear(f.win->accessibility);
    AccessibilityCollect(clipboard->IntoEl(), &f.win->accessibility);
    button = RoleNode(f.win->accessibility, AccessibilityRole::Button);
    utassert(button && StrEq(button->info.label, name));
    FreeAccessibilityFrame(&f);
}

static void AnExplicitAccessibilityLabelReplacesTheVisibleOne() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);

    component::Checkbox* plainBox =
        component::Checkbox::New(&f.cx, StrL("remember"))
            ->Label(StrL("Remember me"));
    utassert(!plainBox->accessibilityLabel.s);
    component::Checkbox* namedBox =
        component::Checkbox::New(&f.cx, StrL("remember"))
            ->Label(StrL("Remember me"))
            ->AccessibilityLabel(StrL("Remember this account"));
    // ...and must not change what is drawn.
    utassert(base::StrEq(namedBox->label, StrL("Remember me")));
    AccessibilityCollect(namedBox->IntoEl(), &f.win->accessibility);
    const AccessibilityNode* box =
        RoleNode(f.win->accessibility, AccessibilityRole::CheckBox);
    utassert(box &&
             base::StrEq(box->info.label, StrL("Remember this account")));

    component::Radio* namedRadio =
        component::Radio::New(&f.cx, StrL("auto"))
            ->Label(StrL("Automatic"))
            ->AccessibilityLabel(StrL("Choose automatic mode"));
    utassert(base::StrEq(namedRadio->label, StrL("Automatic")));
    AccessibilityCollect(namedRadio->IntoEl(), &f.win->accessibility);
    const AccessibilityNode* radio =
        RoleNode(f.win->accessibility, AccessibilityRole::RadioButton);
    utassert(radio &&
             base::StrEq(radio->info.label, StrL("Choose automatic mode")));

    component::Switch* namedSwitch =
        component::Switch::New(&f.cx, StrL("wifi"))
            ->Label(StrL("Wi-Fi"))
            ->AccessibilityLabel(StrL("Toggle Wi-Fi"));
    utassert(base::StrEq(namedSwitch->label, StrL("Wi-Fi")));
    AccessibilityCollect(namedSwitch->IntoEl(), &f.win->accessibility);
    const AccessibilityNode* sw =
        RoleNode(f.win->accessibility, AccessibilityRole::Switch);
    utassert(sw && base::StrEq(sw->info.label, StrL("Toggle Wi-Fi")));

    component::ColorPicker* namedPicker =
        component::ColorPicker::New(&f.cx, StrL("picker"))
            ->Label(StrL("Color"))
            ->AccessibilityLabel(StrL("Text color"));
    utassert(base::StrEq(namedPicker->label, StrL("Color")));
    El* pickerEl = namedPicker->IntoEl();
    IdsCollect(pickerEl);
    AccessibilityCollect(pickerEl, &f.win->accessibility);
    const AccessibilityNode* picker =
        RoleNode(f.win->accessibility, AccessibilityRole::Button);
    utassert(picker && base::StrEq(picker->info.label, StrL("Text color")));

    FreeAccessibilityFrame(&f);
}

// progress.rs / progress_circle.rs / table.rs, mod tests:
// stores_an_explicit_accessibility_label. These four name explicitly only —
// a progress value, a caption, a placeholder or a selected value describes
// the current value rather than the control, so none is inferred as a name.
static void ExplicitOnlyNamesReachTheAnnouncedControl() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);

    utassert(!component::Progress::New(&f.cx)->accessibilityLabel.s);
    El* bar = component::Progress::New(&f.cx)
                  ->Id(StrL("upload"))
                  ->Value(40)
                  ->AccessibilityLabel(StrL("Upload progress"))
                  ->IntoEl();
    AccessibilityCollect(bar, &f.win->accessibility);
    const AccessibilityNode* barNode =
        RoleNode(f.win->accessibility, AccessibilityRole::ProgressIndicator);
    utassert(barNode &&
             base::StrEq(barNode->info.label, StrL("Upload progress")));

    utassert(!component::ProgressCircle::New(&f.cx)->accessibilityLabel.s);
    El* circle = component::ProgressCircle::New(&f.cx)
                     ->Id(StrL("upload-circle"))
                     ->Value(40)
                     ->AccessibilityLabel(StrL("Upload progress"))
                     ->IntoEl();
    AccessibilityCollect(circle, &f.win->accessibility);
    // Each collection replaces what the last one gathered, so this is the
    // circle's own node rather than the bar's.
    const AccessibilityNode* circleNode =
        RoleNode(f.win->accessibility, AccessibilityRole::ProgressIndicator);
    utassert(circleNode &&
             base::StrEq(circleNode->info.label, StrL("Upload progress")));

    utassert(!component::Table::New(&f.cx, StrL("t"))->accessibilityLabel.s);
    El* table = component::Table::New(&f.cx, StrL("invoices"))
                    ->AccessibilityLabel(StrL("Recent invoices"))
                    ->IntoEl();
    AccessibilityCollect(table, &f.win->accessibility);
    const AccessibilityNode* tableNode =
        RoleNode(f.win->accessibility, AccessibilityRole::Table);
    utassert(tableNode &&
             base::StrEq(tableNode->info.label, StrL("Recent invoices")));

    FreeAccessibilityFrame(&f);
}

// progress.rs non_finite_values_clamp_to_the_range, for the bar, the
// circle and the base indicator. NaN is 0; the infinities take the ends.
static void NonFiniteProgressValuesClampToTheRange() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    const float values[] = {NAN, INFINITY, -INFINITY};
    const float expect[] = {0.f, 100.f, 0.f};
    for (int i = 0; i < 3; i++) {
        El* bar = component::Progress::New(&f.cx)->Value(values[i])->IntoEl();
        AccessibilityCollect(bar, &f.win->accessibility);
        const AccessibilityNode* barNode = RoleNode(
            f.win->accessibility, AccessibilityRole::ProgressIndicator);
        utassert(barNode && barNode->info.hasNumericValue);
        utassertnear(barNode->info.numericValue, expect[i]);

        El* circle =
            component::ProgressCircle::New(&f.cx)->Value(values[i])->IntoEl();
        AccessibilityCollect(circle, &f.win->accessibility);
        const AccessibilityNode* circleNode = RoleNode(
            f.win->accessibility, AccessibilityRole::ProgressIndicator);
        utassert(circleNode && circleNode->info.hasNumericValue);
        utassertnear(circleNode->info.numericValue, expect[i]);

        El* base =
            gpui::Progress::New(&f.cx, StrL("progress"), values[i], false, {});
        AccessibilityCollect(base, &f.win->accessibility);
        const AccessibilityNode* baseNode = RoleNode(
            f.win->accessibility, AccessibilityRole::ProgressIndicator);
        utassert(baseNode && baseNode->info.hasNumericValue);
        utassertnear(baseNode->info.numericValue, expect[i]);
    }
    FreeAccessibilityFrame(&f);
}

static void ExplicitAriaFieldsSurviveCollection() {
    AccessibilityFrame f = NewAccessibilityFrame();
    El* node = Div(f.arena)
                   ->Role(AccessibilityRole::Heading)
                   ->AccessibilityId(StrL("heading.main"))
                   ->AriaLabel(StrL("Explicit"))
                   ->AriaDescription(StrL("described"))
                   ->AriaValue(StrL("value"))
                   ->AriaPlaceholder(StrL("placeholder"))
                   ->AriaToggled(AccessibilityToggled::Mixed)
                   ->AriaSelected(true)
                   ->AriaExpanded(false)
                   ->AriaNumericValue(4)
                   ->AriaMinNumericValue(1)
                   ->AriaMaxNumericValue(9)
                   ->AriaNumericValueStep(2)
                   ->AriaOrientation(AccessibilityOrientation::Vertical)
                   ->AriaPositionInSet(3)
                   ->AriaSizeOfSet(7)
                   ->AriaRowCount(11)
                   ->AriaColumnCount(5)
                   ->AriaRowIndex(6)
                   ->AriaColumnIndex(4)
                   ->AriaLevel(2)
                   ->AriaDisabled(true)
                   ->Child(TextEl(f.arena, StrL("Derived")));
    AccessibilityCollect(node, &f.win->accessibility);
    utassert(len(f.win->accessibility) == 1);
    if (len(f.win->accessibility) == 1) {
        const AccessibilityInfo& a = f.win->accessibility[0].info;
        utassert(base::StrEq(a.authorId, StrL("heading.main")));
        utassert(base::StrEq(a.label, StrL("Explicit")));
        utassert(base::StrEq(a.description, StrL("described")));
        utassert(base::StrEq(a.value, StrL("value")));
        utassert(base::StrEq(a.placeholder, StrL("placeholder")));
        utassert(a.toggled == AccessibilityToggled::Mixed);
        utassert(a.hasSelected && a.selected);
        utassert(a.hasExpanded && !a.expanded);
        utassert(a.hasNumericValue && TestNear(a.numericValue, 4));
        utassert(a.hasMinNumericValue && TestNear(a.minNumericValue, 1));
        utassert(a.hasMaxNumericValue && TestNear(a.maxNumericValue, 9));
        utassert(a.hasNumericValueStep && TestNear(a.numericValueStep, 2));
        utassert(a.orientation == AccessibilityOrientation::Vertical);
        utassert(a.positionInSet == 3 && a.sizeOfSet == 7);
        utassert(a.hasPositionInSet && a.hasSizeOfSet);
        utassert(a.rowCount == 11 && a.columnCount == 5);
        utassert(a.hasRowCount && a.hasColumnCount);
        utassert(a.rowIndex == 6 && a.columnIndex == 4);
        utassert(a.hasRowIndex && a.hasColumnIndex);
        utassert(a.level == 2 && a.hasLevel && a.disabled);
        utassert(f.win->accessibility[0].actions == AccessibilityActionNone);
#if GPUI_OS_WINDOWS
        // UIA reads it as FullDescription, the way accesskit_windows maps a
        // node's description.
        utassert(AccessibilityWinSmokeTest(f.win, f.win->accessibility[0].id));
#endif
    }
    FreeAccessibilityFrame(&f);
}

struct SemanticActionView {
    int increments = 0;
    int decrements = 0;
    int defaults = 0;

    static El* Render(SemanticActionView*, Ctx* cx) { return Div(cx->a); }

    static void Increment(SemanticActionView* self, Ctx*, const ClickEvent*) {
        self->increments++;
    }
    static void Decrement(SemanticActionView* self, Ctx*, const ClickEvent*) {
        self->decrements++;
    }
    static void Default(SemanticActionView* self, Ctx*, const ClickEvent*) {
        self->defaults++;
    }
};

static void ExplicitSemanticListenersAreInvoked() {
    AccessibilityFrame f = NewAccessibilityFrame();
    Entity<SemanticActionView> view = EntityNew<SemanticActionView>(&f.app);
    f.cx.self = view.id;
    El* node = Div(f.arena)
                   ->Role(AccessibilityRole::SpinButton)
                   ->OnAccessibilityDefault(
                       Listen(&f.cx, &SemanticActionView::Default))
                   ->OnAccessibilityIncrement(
                       Listen(&f.cx, &SemanticActionView::Increment))
                   ->OnAccessibilityDecrement(
                       Listen(&f.cx, &SemanticActionView::Decrement));
    AccessibilityCollect(node, &f.win->accessibility);
    const AccessibilityNode* semantic =
        RoleNode(f.win->accessibility, AccessibilityRole::SpinButton);
    utassert(semantic && (semantic->actions & AccessibilityActionDefault) &&
             (semantic->actions & AccessibilityActionIncrement) &&
             (semantic->actions & AccessibilityActionDecrement));
    if (semantic) {
        uint32_t id = semantic->id;
        utassert(WindowAccessibilityPerform(f.win, id,
                                            AccessibilityAction::Default));
        utassert(WindowAccessibilityPerform(f.win, id,
                                            AccessibilityAction::Increment));
        utassert(WindowAccessibilityPerform(f.win, id,
                                            AccessibilityAction::Decrement));
    }
    SemanticActionView* state = view.Get(&f.app);
    utassert(state && state->defaults == 1 && state->increments == 1 &&
             state->decrements == 1);
    FreeAccessibilityFrame(&f);
}

struct DisabledAccordionTriggerView {
    static El* Render(DisabledAccordionTriggerView*, Ctx* cx) {
        return Accordion::New(cx, StrL("accordion"))
            ->FlexCol()
            ->Child(AccordionTrigger::New(cx, StrL("enabled"), false, false)
                        ->Child(TextEl(cx->a, StrL("Enabled"))))
            ->Child(AccordionTrigger::New(cx, StrL("disabled"), false, true)
                        ->Child(TextEl(cx->a, StrL("Disabled"))));
    }
};

// accordion.rs a_disabled_trigger_marks_its_node_disabled.
static void ADisabledAccordionTriggerMarksItsNodeDisabled() {
    App* app = TestAppNew();
    auto view = EntityNew<DisabledAccordionTriggerView>(app);
    Window* win = TestWindowOpen(app, view, 400, 300, 1);
    const auto& nodes = win->accessibility;
    const auto* enabled = RoleNode(nodes, AccessibilityRole::Button, 0);
    const auto* disabled = RoleNode(nodes, AccessibilityRole::Button, 1);
    utassert(enabled && StrEq(enabled->info.label, StrL("Enabled")) &&
             !enabled->info.disabled);
    utassert(disabled && StrEq(disabled->info.label, StrL("Disabled")) &&
             disabled->info.disabled);
    utassert(!RoleNode(nodes, AccessibilityRole::Button, 2));
    TestAppFree(app);
}

static void ConditionalAndCompositeRolesMatchUpstream() {
    AccessibilityFrame f = NewAccessibilityFrame();
    El* colorPicker =
        ColorPicker::New(&f.cx, StrL("picker"), true, false, StrL("Color"))
            ->Child(Div(f.arena)->PathId(StrL("trigger")));
    El* unnamedHeader =
        AccordionHeader::New(&f.cx, AccordionTrigger::New(&f.cx, StrL("u")));
    El* namedHeader = AccordionHeader::New(
        &f.cx, AccordionTrigger::New(&f.cx, StrL("n")), StrL("heading"), 4);
    El* root = Div(f.arena)
                   ->Child(unnamedHeader)
                   ->Child(namedHeader)
                   ->Child(AccordionPanel::New(&f.cx))
                   ->Child(AccordionPanel::New(&f.cx, StrL("region")))
                   ->Child(colorPicker)
                   ->Child(ColorSwatch::New(&f.cx, StrL("swatch"), {}, {},
                                            0x12ab34, true))
                   ->Child(DatePicker::New(&f.cx, StrL("date"), false, true));
    IdsCollect(root);
    AccessibilityCollect(root, &f.win->accessibility);
    utassert(RoleNode(f.win->accessibility, AccessibilityRole::Heading) &&
             RoleNode(f.win->accessibility, AccessibilityRole::Heading)
                     ->info.level == 4);
    utassert(RoleNode(f.win->accessibility, AccessibilityRole::Region));
    const AccessibilityNode* picker =
        RoleNode(f.win->accessibility, AccessibilityRole::Button, 2);
    utassert(picker && picker->info.hasExpanded && picker->info.expanded &&
             base::StrEq(picker->info.label, StrL("Color")) &&
             (picker->actions & AccessibilityActionFocus));
    const AccessibilityNode* swatch =
        RoleNode(f.win->accessibility, AccessibilityRole::RadioButton);
    utassert(swatch && swatch->info.hasSelected && swatch->info.selected &&
             base::StrEq(swatch->info.label,
                         ColorPickerHexString(f.arena, 0x12ab34)));
    const AccessibilityNode* date =
        RoleNode(f.win->accessibility, AccessibilityRole::ComboBox);
    utassert(date && date->info.hasExpanded && date->info.expanded);
    // The unnamed header and panel add neither role.
    utassert(len(f.win->accessibility) == 7);
    FreeAccessibilityFrame(&f);
}

// kit tests/integration/input.rs
// mask_toggle_is_named_for_the_action_it_takes. The eye button is named for
// what the next click does.
static void MaskToggleIsNamedForTheActionItTakes() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    InputState state;
    El* masked = component::Input::New(&f.cx, StrL("secret"), &state)
                     ->Masked(true)
                     ->MaskToggle()
                     ->IntoEl();
    IdsCollect(masked);
    AccessibilityCollect(masked, &f.win->accessibility);
    const AccessibilityNode* show = nullptr;
    for (int i = 0; i < len(f.win->accessibility); i++) {
        const AccessibilityNode* node = &f.win->accessibility[i];
        if (node->info.role == AccessibilityRole::Button &&
            base::StrEq(node->info.label, StrL("Show password"))) {
            show = node;
        }
    }
    utassert(show != nullptr);
    VecClear(f.win->accessibility);
    El* revealed = component::Input::New(&f.cx, StrL("secret"), &state)
                       ->Masked(false)
                       ->MaskToggle()
                       ->IntoEl();
    IdsCollect(revealed);
    AccessibilityCollect(revealed, &f.win->accessibility);
    const AccessibilityNode* hide = nullptr;
    for (int i = 0; i < len(f.win->accessibility); i++) {
        const AccessibilityNode* node = &f.win->accessibility[i];
        if (node->info.role == AccessibilityRole::Button &&
            base::StrEq(node->info.label, StrL("Hide password"))) {
            hide = node;
        }
    }
    utassert(hide != nullptr);
    FreeAccessibilityFrame(&f);
}

// kit tests/integration/input.rs masked_input_is_a_password_field. A mask
// with no content type is a password field. A plain field stays a text field.
static void MaskedInputIsAPasswordField() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    InputState secret;
    InputState plain;
    El* root = Div(f.arena)
                   ->Child(component::Input::New(&f.cx, StrL("secret"), &secret)
                               ->Masked(true)
                               ->IntoEl())
                   ->Child(component::Input::New(&f.cx, StrL("first"), &plain)
                               ->IntoEl());
    IdsCollect(root);
    AccessibilityCollect(root, &f.win->accessibility);
    utassert(RoleNode(f.win->accessibility, AccessibilityRole::PasswordInput));
    utassert(RoleNode(f.win->accessibility, AccessibilityRole::TextInput));
    FreeAccessibilityFrame(&f);
}

// kit tests/integration/input.rs clear_button_is_named. The clear button is
// icon-only, so its accessible name is the localized Input.Clear string.
static void ClearButtonIsNamed() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    InputState state;
    InputSetValue(&state, StrL("query"));
    El* field = component::Input::New(&f.cx, StrL("query"), &state)
                    ->Cleanable()
                    ->W(240)
                    ->IntoEl();
    IdsCollect(field);
    AccessibilityCollect(field, &f.win->accessibility);
    const AccessibilityNode* button = nullptr;
    for (int i = 0; i < len(f.win->accessibility); i++) {
        const AccessibilityNode* node = &f.win->accessibility[i];
        if (node->info.role == AccessibilityRole::Button &&
            base::StrEq(node->info.label, StrL("Clear"))) {
            button = node;
        }
    }
    utassert(button != nullptr);
    FreeAccessibilityFrame(&f);
}

static void InputContentTypesAndSecretsProjectSafely() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    InputState emailState;
    InputSetValue(&emailState, StrL("ada@example.test"));
    El* email = component::Input::New(&f.cx, StrL("email"), &emailState)
                    ->ContentType(component::InputContentType::EmailAddress)
                    ->AccessibilityId(StrL("account.email"))
                    ->AriaLabel(StrL("Email address"))
                    ->IntoEl();
    AccessibilityCollect(email, &f.win->accessibility);
    const AccessibilityNode* node =
        RoleNode(f.win->accessibility, AccessibilityRole::EmailInput);
    utassert(node && base::StrEq(node->info.authorId, StrL("account.email")) &&
             base::StrEq(node->info.label, StrL("Email address")) &&
             base::StrEq(node->info.value, StrL("ada@example.test")) &&
             (node->actions & AccessibilityActionSetValue));
    utassert(node &&
             StrEq(WindowAccessibilityTextValue(*node), "ada@example.test"));

    InputState passwordState;
    InputSetValue(&passwordState, StrL("never expose this"));
    El* password =
        component::Input::New(&f.cx, StrL("password"), &passwordState)
            ->ContentType(component::InputContentType::Password)
            ->Readonly()
            ->IntoEl();
    AccessibilityCollect(password, &f.win->accessibility);
    node = RoleNode(f.win->accessibility, AccessibilityRole::PasswordInput);
    utassert(node && !node->info.value.s &&
             !(node->actions & AccessibilityActionSetValue));
    utassert(node && !WindowAccessibilityTextValue(*node).s);
    FreeAccessibilityFrame(&f);
}

struct AccessibleSingleLine {
    InputState input;
    bool masked = false;

    static El* Render(AccessibleSingleLine* self, Ctx* cx) {
        return component::Input::New(cx, StrL("single-line"), &self->input)
            ->Role(AccessibilityRole::TextInput)
            ->Masked(self->masked)
            ->W(360)
            ->IntoEl();
    }
};

static void SingleLineRangesUseTheCurrentFrameGeometry() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<AccessibleSingleLine>(app);
    auto* state = view.Get(app);
    Window* win = TestWindowOpen(app, view, 400, 80);
    TestDraw(win);
    const AccessibilityNode* node =
        RoleNode(win->accessibility, AccessibilityRole::TextInput);
    utassert(node && WindowAccessibilityTextValue(*node).s &&
             len(WindowAccessibilityTextValue(*node)) == 0);

    InputSetValue(&state->input, StrL("Áé CD"));
    TestDraw(win);
    node = RoleNode(win->accessibility, AccessibilityRole::TextInput);
    utassert(node != nullptr);
    if (node) {
        Bounds first = {}, last = {};
        utassert(
            WindowAccessibilityTextRangeBounds(win, *node, {0, 3}, &first));
        utassert(WindowAccessibilityTextRangeBounds(win, *node, {6, 8}, &last));
        utassert(first.w > 0 && first.h > 0 && last.x > first.Right());
#if GPUI_OS_WINDOWS
        utassert(AccessibilityWinSmokeTest(win, node->id));
#endif
        InputSetValue(&state->input, StrL("Éé AB"));
        utassert(StrEq(WindowAccessibilityTextValue(*node), "Éé AB"));
        utassert(StrEq(node->info.value, "Áé CD"));
        utassert(
            !WindowAccessibilityTextRangeBounds(win, *node, {0, 1}, &first));
    }

    state->masked = true;
    TestDraw(win);
    node = RoleNode(win->accessibility, AccessibilityRole::TextInput);
    utassert(node && !WindowAccessibilityTextValue(*node).s);
    TestAppFree(app);
}

// input/base/a11y_text.rs: logical lines include their break, a final break
// leaves a caret line, and the native range owns the original document text.
static void MultilineAccessibilityKeepsLineBreaksAndSelection() {
    Str text = StrL("ab\ncd\r\né\n");
    const Selection lines[] = {{0, 3}, {3, 7}, {7, 10}, {10, 10}};
    for (int i = 0; i < 4; ++i) {
        Selection range = {};
        utassert(AccessibilityTextLineRange(text, i, &range));
        utassert(range.start == lines[i].start && range.end == lines[i].end);
        Selection at = AccessibilityTextLineAt(text, lines[i].start);
        utassert(at.start == range.start && at.end == range.end);
    }
    Selection missing;
    utassert(!AccessibilityTextLineRange(text, 4, &missing));
    Selection empty = AccessibilityTextLineAt(StrL(""), 0);
    utassert(empty.start == 0 && empty.end == 0);
    Selection newline = AccessibilityTextLineAt(text, 6);
    utassert(newline.start == 3 && newline.end == 7);

    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    InputState input;
    input.kind = InputKind::Textarea;
    InputSetValue(&input, StrL("one\ntwó\n"));
    InputSetSelectedRangeWithDirection(&input, &f.app, f.win, 1, 6, true);
    El* field = component::Textarea::New(&f.cx, StrL("multiline"), &input)
                    ->Rows(3)
                    ->IntoEl();
    AccessibilityCollect(field, &f.win->accessibility);
    const AccessibilityNode* node =
        RoleNode(f.win->accessibility, AccessibilityRole::MultilineTextInput);
    utassert(node != nullptr);
    if (node) {
        utassert(StrEq(WindowAccessibilityTextValue(*node), "one\ntwó\n"));
        utassert(InputCursor(node->input) == 1);
        utassert(node->input->selectedRange.end == 6);
#if GPUI_OS_WINDOWS
        utassert(AccessibilityWinSmokeTest(f.win, node->id));
#endif
    }
    FreeAccessibilityFrame(&f);
}

// input/base/a11y_text.rs a_large_document_is_navigable_from_start_to_end.
static void ALargeDocumentIsNavigableFromStartToEnd() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    InputState input;
    input.kind = InputKind::Textarea;
    StrBuilder text(f.cx.a);
    int middle = 0;
    int last = 0;
    for (int row = 0; row < 20000; row++) {
        if (row == 10000) {
            middle = len(text);
        }
        if (row == 19999) {
            last = len(text);
        }
        text.Append(fmt("line %d\n", row));
    }
    Str source = text.TakeStr();
    InputSetValue(&input, source);
    InputSetSelectedRangeWithDirection(&input, &f.app, f.win, middle, middle,
                                       false);
    El* field = component::Textarea::New(&f.cx, StrL("multiline"), &input)
                    ->Rows(3)
                    ->IntoEl();
    AccessibilityCollect(field, &f.win->accessibility);
    const AccessibilityNode* node =
        RoleNode(f.win->accessibility, AccessibilityRole::MultilineTextInput);
    utassert(node != nullptr);
    if (node) {
        Str value = WindowAccessibilityTextValue(*node);
        utassert(StrEq(value, source));
        utassert(WindowAccessibilityTextCaret(*node) == middle);
        Selection first = AccessibilityTextLineAt(value, 0);
        Selection focus = AccessibilityTextLineAt(value, middle);
        Selection end = AccessibilityTextLineAt(value, last);
        Selection tail = AccessibilityTextLineAt(value, len(value));
        utassert(first.start == 0 && first.end == 7);
        utassert(focus.start == middle && focus.end == middle + 11);
        utassert(end.start == last && end.end == len(value));
        utassert(tail.start == len(value) && tail.end == len(value));
        InputSetValue(&input, StrL("replacement"));
        utassert(StrEq(node->info.value, source));
    }
    FreeAccessibilityFrame(&f);
}

// a11y_text.rs bounded_excerpt_preserves_unicode_and_clips_reversed_selection
// and state.rs accessibility_set_value_cannot_replace_a_bounded_document.
static void ALongDocumentExposesOnlyTheCaretExcerpt() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    InputState input;
    input.kind = InputKind::Textarea;
    auto collect = [&]() {
        El* field = component::Textarea::New(&f.cx, StrL("bounded"), &input)
                        ->Rows(3)
                        ->IntoEl();
        AccessibilityCollect(field, &f.win->accessibility);
        return RoleNode(f.win->accessibility,
                        AccessibilityRole::MultilineTextInput);
    };

    InputSetValue(&input, StrL("before"));
    const AccessibilityNode* old = collect();
    utassert(old && (old->actions & AccessibilityActionSetValue));
    StrBuilder document(f.cx.a);
    for (int i = 0; i < 3000; i++) document.Append(StrL("?"));
    document.Append(StrL("here"));
    Str cat = StrL("\xe7\x8c\xab");
    while (len(document) <= kFullAccessibilityTextLimit) {
        document.Append(cat);
    }
    Str source = document.TakeStr();
    InputSetValue(&input, source);
    if (old) {
        utassert(!WindowAccessibilityPerform(f.win, old->id,
                                             AccessibilityAction::SetValue,
                                             StrL("replacement")));
        utassert(StrEq(InputValue(&input), source));
    }
    InputSetSelectedRangeWithDirection(&input, &f.app, f.win, 3000, len(source),
                                       true);
    const AccessibilityNode* node = collect();
    utassert(node && !node->info.value.s &&
             !(node->actions & AccessibilityActionSetValue));
    if (node) {
        Str excerpt = WindowAccessibilityTextValue(*node);
        utassert(len(excerpt) <= 4096 && StrEndsWith(excerpt, cat));
        Selection selection = {};
        utassert(WindowAccessibilityTextSelection(*node, &selection));
        int caret = WindowAccessibilityTextCaret(*node);
        utassert(selection.start == caret && selection.end == len(excerpt));
        utassert(caret >= 0 && caret + 4 <= len(excerpt) &&
                 StrEq(Str(excerpt.s + caret, 4), StrL("here")));
        utassert(WindowAccessibilitySetTextSelection(
            f.win, *node, {caret + 1, caret + 3}, true));
        utassert(input.selectedRange.start == 3001 && input.selectedRange
                                                              .end == 3003);
        utassert(InputCursor(&input) == 3001);
    }
    FreeAccessibilityFrame(&f);
}

static void FillRepeated(StrBuilder* text, Str piece, int least) {
    while (len(*text) <= least) {
        text->Append(piece);
    }
}

// a11y_text.rs an_excerpt_starts_on_a_step.
static void AnExcerptStartsOnAStep() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    InputState input;
    input.kind = InputKind::Textarea;
    StrBuilder document(f.cx.a);
    FillRepeated(&document, StrL("\xe7\x95\x8c"), kFullAccessibilityTextLimit);
    InputSetValue(&input, document.TakeStr());
    const int focuses[] = {0, 3, 2046, 2049, 3072, 3075, 12000};
    const int starts[] = {0, 0, 0, 1026, 1026, 2049, 10242};
    for (int i = 0; i < 7; i++) {
        InputSetSelectedRange(&input, &f.app, f.win, focuses[i], focuses[i]);
        El* field = component::Textarea::New(&f.cx, StrL("step"), &input)
                        ->Rows(3)
                        ->IntoEl();
        AccessibilityCollect(field, &f.win->accessibility);
        const AccessibilityNode* node = RoleNode(
            f.win->accessibility, AccessibilityRole::MultilineTextInput);
        utassert(node && node->textExcerpt.s);
        if (node) {
            utassert(node->textExcerptStart == starts[i]);
            utassert(WindowAccessibilityTextCaret(*node) ==
                     focuses[i] - starts[i]);
        }
    }
    FreeAccessibilityFrame(&f);
}

struct AccessibleTextarea {
    InputState input;

    static El* Render(AccessibleTextarea* self, Ctx* cx) {
        self->input.kind = InputKind::Textarea;
        return component::Textarea::New(cx, StrL("multiline"), &self->input)
            ->Rows(3)
            ->H(80)
            ->IntoEl();
    }
};

// a11y_text.rs an_assistive_client_sets_the_caret_and_the_selection.
static void AnAssistiveClientSetsTheCaretAndTheSelection() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<AccessibleTextarea>(app);
    auto* state = view.Get(app);
    Window* win = TestWindowOpen(app, view, 240, 80);
    StrBuilder text(GetTempArena());
    text.Append(StrL("one\na"));
    text
        .Append(StrL("\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9\xe2\x80\x8d"
                     "\xf0\x9f\x91\xa7"));
    text.Append(StrL("b"));
    for (int i = 0; i < 200; i++) {
        text.Append(StrL("\n"));
    }
    text.Append(StrL("end"));
    InputSetValue(&state->input, text.TakeStr());
    TestDraw(win);
    int family = 18;
    int end = len(InputValue(&state->input));
    auto check = [&](int anchor, int focus, int start, int stop, bool reversed,
                     bool scrolled) {
        InputAddSelection(&state->input, app, win, 2, 2);
        const AccessibilityNode* node =
            RoleNode(win->accessibility, AccessibilityRole::MultilineTextInput);
        utassert(node != nullptr);
        if (node) {
            int lo = std::min(anchor, focus);
            int hi = std::max(anchor, focus);
            utassert(WindowAccessibilitySetTextSelection(win, *node, {lo, hi},
                                                         reversed));
            utassert(state->input.selectedRange.start == start &&
                     state->input.selectedRange.end == stop);
            utassert(InputIsSelectionReversed(&state->input) == reversed);
            utassert(len(InputSelections(&state->input)) == 1);
        }
        TestDraw(win);
        utassert(!FocusHandleIsFocused(win, state->input.focus));
        utassert((InputScrollYF64(&state->input) > 0) == scrolled);
    };
    check(5 + family, 5 + family, 5 + family, 5 + family, false, false);
    check(1, 5 + family, 1, 5 + family, false, false);
    check(5 + family, 1, 1, 5 + family, true, false);
    check(0, end, 0, end, false, true);
    check(end, 0, 0, end, true, false);
    TestAppFree(app);
}

// a11y_text.rs each_character_of_a_single_line_is_where_it_is_laid_out.
static void EachCharacterOfASingleLineIsWhereItIsLaidOut() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<AccessibleSingleLine>(app);
    auto* state = view.Get(app);
    Window* win = TestWindowOpen(app, view, 400, 80);
    InputSetValue(&state->input,
                  StrL("one \xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9\xe2"
                       "\x80\x8d\xf0\x9f\x91\xa7 \xd9\x85\xd9\x8e\xd8\xb1\xd8"
                       "\xad\xd8\xa8\xd8\xa7"));
    TestDraw(win);
    const AccessibilityNode* node =
        RoleNode(win->accessibility, AccessibilityRole::TextInput);
    utassert(node != nullptr);
    if (node) {
        Str text = WindowAccessibilityTextValue(*node);
        int at = 0;
        while (at < len(text)) {
            int next = at + 1;
            while (next < len(text) && ((uint8_t)text.s[next] & 0xC0) == 0x80) {
                next++;
            }
            Bounds bounds = {};
            utassert(WindowAccessibilityTextRangeBounds(win, *node, {at, next},
                                                        &bounds));
            utassert(bounds.h > 0 && bounds.w >= 0);
            at = next;
        }
    }
    TestAppFree(app);
}

// a11y_text.rs a_selection_request_is_checked_against_the_live_state.
static void ASelectionRequestIsCheckedAgainstTheLiveState() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    InputState input;
    InputSetValue(&input, StrL("one two"));
    auto collect = [&]() {
        El* field = component::Input::New(&f.cx, StrL("live"), &input)
                        ->Role(AccessibilityRole::TextInput)
                        ->IntoEl();
        AccessibilityCollect(field, &f.win->accessibility);
        return RoleNode(f.win->accessibility, AccessibilityRole::TextInput);
    };
    const AccessibilityNode* node = collect();
    utassert(node != nullptr);
    if (!node) {
        FreeAccessibilityFrame(&f);
        return;
    }
    AccessibilityNode given = *node;
    input.readonly = true;
    utassert(WindowAccessibilitySetTextSelection(f.win, given, {0, 3}));
    utassert(input.selectedRange.start == 0 && input.selectedRange.end == 3);
    input.disabled = true;
    utassert(WindowAccessibilitySetTextSelection(f.win, given, {4, 7}));
    utassert(input.selectedRange.start == 4 && input.selectedRange.end == 7);
    utassert(!WindowAccessibilitySetTextSelection(f.win, given, {0, 8}));
    utassert(input.selectedRange.start == 4 && input.selectedRange.end == 7);

    input.masked = true;
    Selection before = input.selectedRange;
    utassert(!WindowAccessibilitySetTextSelection(f.win, given, {1, 6}));
    utassert(input.selectedRange.start == before.start &&
             input.selectedRange.end == before.end);
    input.masked = false;

    InputSetValue(&input, StrL("two one"));
    before = input.selectedRange;
    utassert(!WindowAccessibilitySetTextSelection(f.win, given, {1, 6}));
    utassert(input.selectedRange.start == before.start &&
             input.selectedRange.end == before.end);
    FreeAccessibilityFrame(&f);
}

// a11y_text.rs a_composition_keeps_its_caret.
static void ACompositionKeepsItsCaret() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    InputState input;
    InputSetValue(&input, StrL("one "));
    InputSetSelectedRange(&input, &f.app, f.win, 4, 4);
    El* field = component::Input::New(&f.cx, StrL("compose"), &input)
                    ->Role(AccessibilityRole::TextInput)
                    ->IntoEl();
    AccessibilityCollect(field, &f.win->accessibility);
    const AccessibilityNode* node =
        RoleNode(f.win->accessibility, AccessibilityRole::TextInput);
    utassert(node != nullptr);
    if (node) {
        InputReplaceAndMarkText(&input, &f.app, f.win, nullptr, StrL("ni"),
                                nullptr);
        field = component::Input::New(&f.cx, StrL("compose"), &input)
                    ->Role(AccessibilityRole::TextInput)
                    ->IntoEl();
        AccessibilityCollect(field, &f.win->accessibility);
        node = RoleNode(f.win->accessibility, AccessibilityRole::TextInput);
        utassert(node &&
                 !WindowAccessibilitySetTextSelection(f.win, *node, {0, 3}));
        utassert(input.selectedRange.start == 6 && input.selectedRange
                                                           .end == 6);
        InputReplaceTextInRange(&input, &f.app, f.win, nullptr,
                                StrL("\xe4\xbd\xa0"));
        utassert(StrEq(InputValue(&input), "one \xe4\xbd\xa0"));
        field = component::Input::New(&f.cx, StrL("compose"), &input)
                    ->Role(AccessibilityRole::TextInput)
                    ->IntoEl();
        AccessibilityCollect(field, &f.win->accessibility);
        node = RoleNode(f.win->accessibility, AccessibilityRole::TextInput);
        utassert(node &&
                 WindowAccessibilitySetTextSelection(f.win, *node, {0, 3}));
        utassert(input.selectedRange.start == 0 && input.selectedRange
                                                           .end == 3);
    }
    FreeAccessibilityFrame(&f);
}

// a11y_text.rs a_selection_in_an_excerpt_counts_from_its_start.
static void ASelectionInAnExcerptCountsFromItsStart() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    InputState input;
    input.kind = InputKind::Textarea;
    Str line = StrL(
        "\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9\xe2\x80\x8d"
        "\xf0\x9f\x91\xa7\n");
    int lineLen = len(line);
    int middle = kFullAccessibilityTextLimit / lineLen * lineLen;
    StrBuilder document(f.cx.a);
    int copies = kFullAccessibilityTextLimit / lineLen * 2;
    for (int i = 0; i < copies; i++) {
        document.Append(line);
    }
    InputSetValue(&input, document.TakeStr());
    InputSetSelectedRange(&input, &f.app, f.win, middle, middle);
    El* field = component::Textarea::New(&f.cx, StrL("excerpt"), &input)
                    ->Rows(3)
                    ->IntoEl();
    AccessibilityCollect(field, &f.win->accessibility);
    const AccessibilityNode* node =
        RoleNode(f.win->accessibility, AccessibilityRole::MultilineTextInput);
    utassert(node && node->textExcerpt.s);
    if (node) {
        int excerptStart = node->textExcerptStart;
        utassert(WindowAccessibilitySetTextSelection(
            f.win, *node,
            {middle + lineLen - 1 - excerptStart,
             middle + lineLen * 2 - 1 - excerptStart}));
        utassert(input.selectedRange.start == middle + lineLen - 1 &&
                 input.selectedRange.end == middle + lineLen * 2 - 1);

        InputSetSelectedRange(&input, &f.app, f.win, middle, middle);
        field = component::Textarea::New(&f.cx, StrL("excerpt"), &input)
                    ->Rows(3)
                    ->IntoEl();
        AccessibilityCollect(field, &f.win->accessibility);
        node = RoleNode(f.win->accessibility,
                        AccessibilityRole::MultilineTextInput);
        utassert(node && node->textExcerptStart % lineLen != 0);
        if (node) {
            int start = node->textExcerptStart;
            utassert(WindowAccessibilitySetTextSelection(f.win, *node, {0, 0}));
            int before = start / lineLen * lineLen;
            utassert(input.selectedRange.start == before &&
                     input.selectedRange.end == before);
        }
    }
    FreeAccessibilityFrame(&f);
}

// a11y_text.rs a_position_counts_in_the_excerpt_it_was_given_for.
static void APositionCountsInTheExcerptItWasGivenFor() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    InputState input;
    input.kind = InputKind::Textarea;
    StrBuilder document(f.cx.a);
    for (int i = 0; i < 2047; i++) {
        document.Append(StrL("a"));
    }
    document.Append(StrL("e\xcc\x81"));
    FillRepeated(&document, StrL("b"), kFullAccessibilityTextLimit);
    InputSetValue(&input, document.TakeStr());
    InputSetSelectedRange(&input, &f.app, f.win, 0, 0);
    El* field = component::Textarea::New(&f.cx, StrL("given"), &input)
                    ->Rows(3)
                    ->IntoEl();
    AccessibilityCollect(field, &f.win->accessibility);
    const AccessibilityNode* node =
        RoleNode(f.win->accessibility, AccessibilityRole::MultilineTextInput);
    utassert(node && node->textExcerpt.s && node->textExcerptStart == 0 &&
             len(node->textExcerpt) == 2048);
    if (node) {
        AccessibilityNode given = *node;
        const int carets[] = {0, 2, 100000, 2};
        const int offsets[] = {2048, 2048, 2048, 2049};
        const int expected[] = {2047, 2047, 2047, 2};
        for (int i = 0; i < 4; i++) {
            InputSetSelectedRange(&input, &f.app, f.win, carets[i], carets[i]);
            bool ok = WindowAccessibilitySetTextSelection(
                f.win, given, {offsets[i], offsets[i]});
            if (offsets[i] > len(given.textExcerpt)) {
                utassert(!ok);
            } else {
                utassert(ok);
            }
            utassert(input.selectedRange.start == expected[i] &&
                     input.selectedRange.end == expected[i]);
        }
    }
    FreeAccessibilityFrame(&f);
}

// a11y_text.rs each_view_of_an_input_selects_by_the_runs_it_gave.
static void EachViewOfAnInputSelectsByTheRunsItGave() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    InputState input;
    InputSetValue(&input, StrL("one two"));
    El* root = Div(f.arena)
                   ->Child(component::Input::New(&f.cx, StrL("first"), &input)
                               ->Role(AccessibilityRole::TextInput)
                               ->IntoEl())
                   ->Child(component::Input::New(&f.cx, StrL("second"), &input)
                               ->Role(AccessibilityRole::TextInput)
                               ->IntoEl());
    AccessibilityCollect(root, &f.win->accessibility);
    utassert(RoleNode(f.win->accessibility, AccessibilityRole::TextInput, 0) &&
             RoleNode(f.win->accessibility, AccessibilityRole::TextInput, 1));
    for (int i = 0; i < 2; i++) {
        const AccessibilityNode* node =
            RoleNode(f.win->accessibility, AccessibilityRole::TextInput, i);
        InputSetSelectedRange(&input, &f.app, f.win, 0, 0);
        utassert(node &&
                 WindowAccessibilitySetTextSelection(f.win, *node, {2, 2}));
        utassert(input.selectedRange.start == 2 && input.selectedRange
                                                           .end == 2);
    }
    FreeAccessibilityFrame(&f);
}

static void PrepareFoldEditor(InputState* state, Str text) {
    state->kind = InputKind::Editor;
    state->mode.kind = LayoutModeKind::CodeEditor;
    state->mode.folding = true;
    AccessibilityRole role = AccessibilityRole::MultilineTextInput;
    InputSetAccessibility(state, InputAccessibility::New(&role));
    InputSetValue(state, text);
}

static const AccessibilityNode* CollectFoldEditor(AccessibilityFrame* f,
                                                  InputState* state) {
    El* field = Editor::New(&f->cx, state);
    AccessibilityCollect(field, &f->win->accessibility);
    return RoleNode(f->win->accessibility,
                    AccessibilityRole::MultilineTextInput);
}

static bool TextHas(Str text, const char* piece) {
    return text.s && StrFind(text, piece) >= 0;
}

// a11y_text.rs initial_folds_keep_their_shared_line.
static void InitialFoldsKeepTheirSharedLine() {
    AccessibilityFrame f = NewAccessibilityFrame();
    InputState state;
    Str text = StrL("a\nhidden\nb\nhidden\nc\nd\nhidden\ne");
    PrepareFoldEditor(&state, text);
    const FoldRange folds[] = {{0, 2}, {2, 4}, {5, 7}};
    InputSetFoldCandidates(&state, folds, 3);
    const int lines[] = {0, 2, 5};
    InputSetInitialFoldedLines(&state, &f.app, f.win, lines, 3);
    const AccessibilityNode* node = CollectFoldEditor(&f, &state);
    utassert(node &&
             StrEq(WindowAccessibilityTextValue(*node), "a\nb\nc\nd\ne"));
    int caret = StrFind(text, StrL("b\n")) + 2;
    InputSetSelectedRange(&state, &f.app, f.win, caret, caret);
    node = CollectFoldEditor(&f, &state);
    utassert(node && WindowAccessibilityTextCaret(*node) ==
                         InputAccessibilityVisibleOffset(&state, caret));
    if (node) {
        utassert(
            WindowAccessibilitySetTextSelection(f.win, *node, {1, 9}, true));
        utassert(state.selectedRange.start == 1 && state.selectedRange
                                                           .end == len(text));
        utassert(InputIsSelectionReversed(&state));
        node = CollectFoldEditor(&f, &state);
        Selection selection = {};
        utassert(node && WindowAccessibilityTextSelection(*node, &selection));
        utassert(selection.start == 1 && selection.end == 9);
    }
    FreeAccessibilityFrame(&f);
}

// a11y_text.rs folded_text_follows_the_editor_role.
// This tree has no a11y_folds cache; a role is what puts the folded value
// on the collected node.
static void FoldedTextFollowsTheEditorRole() {
    AccessibilityFrame f = NewAccessibilityFrame();
    InputState state;
    PrepareFoldEditor(&state, StrL("first\nhidden\nlast"));
    const FoldRange fold = {0, 2};
    InputSetFoldCandidates(&state, &fold, 1);
    InputFoldAll(&state, &f.app, f.win);
    AccessibilityRole role = AccessibilityRole::MultilineTextInput;
    const AccessibilityRole* roles[] = {&role, nullptr, &role};
    for (int i = 0; i < 3; i++) {
        InputSetAccessibility(&state, InputAccessibility::New(roles[i]));
        El* field = Editor::New(&f.cx, &state);
        AccessibilityCollect(field, &f.win->accessibility);
        const AccessibilityNode* node = RoleNode(
            f.win->accessibility, AccessibilityRole::MultilineTextInput);
        if (roles[i]) {
            utassert(node &&
                     StrEq(WindowAccessibilityTextValue(*node), "first\nlast"));
            utassert(node &&
                     WindowAccessibilitySetTextSelection(f.win, *node, {0, 0}));
            utassert(node && !(node->actions & AccessibilityActionSetValue));
        } else {
            utassert(!node || !WindowAccessibilityHasText(*node));
        }
    }
    FreeAccessibilityFrame(&f);
}

// a11y_text.rs overlapping_folds_have_one_visible_header.
static void OverlappingFoldsHaveOneVisibleHeader() {
    AccessibilityFrame f = NewAccessibilityFrame();
    InputState state;
    PrepareFoldEditor(&state, StrL(""));
    const FoldRange folds[] = {{0, 3}, {2, 5}};
    struct Case {
        const char* text;
        int caret;
    };
    const Case cases[] = {{"\na\n\r\nb\nc\nd\n", 5},
                          {"a\r\nb\nc\nd\ne\nf\n", 7},
                          {"\xe7\x95\x8c\nb\nc\nd\ne\nf", 8}};
    for (const Case& one : cases) {
        InputSetValue(&state, Str(one.text));
        InputSetFoldCandidates(&state, folds, 2);
        InputFoldAll(&state, &f.app, f.win);
        InputSetSelectedRange(&state, &f.app, f.win, one.caret, one.caret);
        const AccessibilityNode* node = CollectFoldEditor(&f, &state);
        utassert(node &&
                 WindowAccessibilityTextCaret(*node) ==
                     InputAccessibilityVisibleOffset(&state, one.caret));
        if (node) {
            int next = InputAccessibilityVisibleOffset(
                &state, InputLineStartOffset(&state, 5));
            utassert(WindowAccessibilitySetTextSelection(f.win, *node,
                                                         {next, next}));
            utassert(InputCursor(&state) == InputLineStartOffset(&state, 5));
        }
    }
    FreeAccessibilityFrame(&f);
}

// a11y_text.rs a_selection_crosses_a_fold_in_both_directions.
static void ASelectionCrossesAFoldInBothDirections() {
    AccessibilityFrame f = NewAccessibilityFrame();
    InputState state;
    Str text = StrL(
        "a\r\nhidden\nnested\nmore\nend\n\xe7\x95\x8c"
        "b\n");
    PrepareFoldEditor(&state, text);
    InputSetSelectedRange(&state, &f.app, f.win, 0, 0);
    const AccessibilityNode* before = CollectFoldEditor(&f, &state);
    utassert(before != nullptr);
    AccessibilityNode given = before ? *before : AccessibilityNode{};
    const FoldRange folds[] = {{0, 5}, {2, 4}};
    InputSetFoldCandidates(&state, folds, 2);
    InputFoldAll(&state, &f.app, f.win);
    utassert(!WindowAccessibilitySetTextSelection(f.win, given, {1, 1}));
    utassert(state.selectedRange.start == 0 && state.selectedRange.end == 0);
    const AccessibilityNode* node = CollectFoldEditor(&f, &state);
    utassert(node && !TextHas(WindowAccessibilityTextValue(*node), "hidden"));
    InputSetSelectedRange(&state, &f.app, f.win, 4, 4);
    node = CollectFoldEditor(&f, &state);
    utassert(node && StrEq(WindowAccessibilityTextValue(*node),
                           "a\r\n\xe7\x95\x8c"
                           "b\n"));
    utassert(node && WindowAccessibilityTextCaret(*node) ==
                         InputAccessibilityVisibleOffset(&state, 4));
    int after = StrFind(text, StrL("b"));
    int jie = StrFind(text, StrL("\xe7\x95\x8c"));
    for (int reversed = 0; reversed < 2; reversed++) {
        node = CollectFoldEditor(&f, &state);
        utassert(node && WindowAccessibilitySetTextSelection(
                             f.win, *node, {1, 6}, reversed != 0));
        utassert(state.selectedRange.start == 1 && state.selectedRange
                                                           .end == after);
        utassert(InputIsSelectionReversed(&state) == (reversed != 0));
        node = CollectFoldEditor(&f, &state);
        utassert(node && StrEq(WindowAccessibilityTextValue(*node),
                               "a\r\n\xe7\x95\x8c"
                               "b\n"));
        Selection selection = {};
        utassert(node && WindowAccessibilityTextSelection(*node, &selection));
        utassert(selection.start == 1 && selection.end == 6);
    }
    node = CollectFoldEditor(&f, &state);
    utassert(node && WindowAccessibilitySetTextSelection(f.win, *node, {3, 3}));
    utassert(InputCursor(&state) == jie);
    utassert(state.selectedRange.start == state.selectedRange.end);
    node = CollectFoldEditor(&f, &state);
    utassert(node && WindowAccessibilitySetTextSelection(
                         f.win, *node,
                         {len(WindowAccessibilityTextValue(*node)),
                          len(WindowAccessibilityTextValue(*node))}));
    utassert(InputCursor(&state) == len(text));
    utassert(FoldMapIsFolded(&state.folds, 0));
    InputUnfoldAll(&state, &f.app, f.win);
    node = CollectFoldEditor(&f, &state);
    utassert(node && WindowAccessibilitySetTextSelection(f.win, *node, {4, 4}));
    utassert(InputCursor(&state) == 4);
    FreeAccessibilityFrame(&f);
}

// a11y_text.rs an_excerpt_skips_folded_lines.
static void AnExcerptSkipsFoldedLines() {
    AccessibilityFrame f = NewAccessibilityFrame();
    InputState state;
    StrBuilder document(f.cx.a);
    document.Append(StrL("a\n"));
    for (int i = 0; i < 1000; i++) {
        document.Append(StrL("hidden\n"));
    }
    document.Append(StrL("b\n"));
    for (int i = 0; i < kFullAccessibilityTextLimit; i++) {
        document.AppendChar('x');
    }
    document.Append(StrL("\nhidden\nc"));
    Str text = document.TakeStr();
    PrepareFoldEditor(&state, text);
    const FoldRange folds[] = {{0, 1001}, {1002, 1004}};
    InputSetFoldCandidates(&state, folds, 2);
    InputFoldAll(&state, &f.app, f.win);
    InputSetSelectedRange(&state, &f.app, f.win, 0, 0);
    const AccessibilityNode* node = CollectFoldEditor(&f, &state);
    utassert(node && node->textExcerpt.s &&
             !TextHas(WindowAccessibilityTextValue(*node), "hidden"));
    int after = StrFind(text, StrL("b")) + 1;
    if (node) {
        utassert(WindowAccessibilitySetTextSelection(f.win, *node, {1, 3}));
        utassert(state.selectedRange.start == 1 && state.selectedRange
                                                           .end == after);
        node = CollectFoldEditor(&f, &state);
        utassert(node &&
                 !TextHas(WindowAccessibilityTextValue(*node), "hidden"));
        Selection selection = {};
        utassert(node && WindowAccessibilityTextSelection(*node, &selection));
        utassert(selection.start == 1 && selection.end == 3);
    }
    InputSetSelectedRange(&state, &f.app, f.win, 20000, 20000);
    node = CollectFoldEditor(&f, &state);
    utassert(node && node->textExcerpt.s && node->textExcerptStart > 0);
    if (node) {
        Str excerpt = WindowAccessibilityTextValue(*node);
        bool onlyX = len(excerpt) > 0;
        for (int i = 0; i < len(excerpt); i++) {
            onlyX = onlyX && excerpt.s[i] == 'x';
        }
        utassert(onlyX);
        int start = node->textExcerptStart + 1000 * 7;
        utassert(WindowAccessibilitySetTextSelection(f.win, *node, {1, 255}));
        utassert(state.selectedRange.start == start + 1 &&
                 state.selectedRange.end == start + 255);
    }
    FreeAccessibilityFrame(&f);
}

// a11y_text.rs only_a_field_with_runs_offers_text_selection.
static void OnlyAFieldWithRunsOffersTextSelection() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    InputState input;
    InputSetValue(&input, StrL("secret"));
    for (int pass = 0; pass < 2; pass++) {
        input.masked = pass == 1;
        El* field = component::Input::New(&f.cx, StrL("secret"), &input)
                        ->Role(AccessibilityRole::TextInput)
                        ->Masked(input.masked)
                        ->IntoEl();
        AccessibilityCollect(field, &f.win->accessibility);
        const AccessibilityNode* node =
            RoleNode(f.win->accessibility, AccessibilityRole::TextInput);
        if (!node) {
            node = RoleNode(f.win->accessibility,
                            AccessibilityRole::PasswordInput);
        }
        utassert(node != nullptr);
        if (node) {
            utassert(WindowAccessibilitySetTextSelection(
                         f.win, *node, {1, 1}) == !input.masked);
        }
    }
    FreeAccessibilityFrame(&f);
}

// crates/base/src/a11y_disabled.rs
// a_disabled_control_marks_its_node_disabled. The wrapper there only sets
// the flag GPUI's element had no setter for. El::AriaDisabled is that
// setter, and a disabled slider already drops Increment with it.
static void ADisabledControlMarksItsNodeDisabled() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    SliderState slider = SliderStateNew(0, 10, SliderSingle(4), 1);
    Entity<TimeFieldState> time =
        TimeFieldStateNew(&f.cx, TimePrecision::Minute, HourCycle::H23);

    struct Case {
        AccessibilityRole role;
        bool slider;
        El* el;
    };
    for (int pass = 0; pass < 2; pass++) {
        bool disabled = pass == 1;
        Case cases[] = {
            {AccessibilityRole::Button, false,
             Button::New(&f.cx, StrL("button"), disabled)},
            {AccessibilityRole::Link, false,
             Link::New(&f.cx, StrL("link"), disabled)},
            {AccessibilityRole::Switch, false,
             Switch::New(&f.cx, StrL("switch"), false, disabled)},
            {AccessibilityRole::RadioButton, false,
             Radio::New(&f.cx, StrL("radio"), false, disabled)},
            {AccessibilityRole::Button, false,
             Toggle::New(&f.cx, StrL("toggle"), false, disabled)},
            {AccessibilityRole::CheckBox, false,
             Checkbox::New(&f.cx, StrL("checkbox"), CheckboxState::Unchecked,
                           disabled)},
            {AccessibilityRole::ComboBox, false,
             Select::New(&f.cx, StrL("select"), false, disabled)},
            {AccessibilityRole::Tab, false,
             Tab::New(&f.cx, StrL("tab"), disabled)},
            {AccessibilityRole::ComboBox, false,
             DatePicker::New(&f.cx, StrL("date-picker"), disabled)},
            {AccessibilityRole::TimeInput, false,
             TimeField::New(&f.cx, StrL("time-field"), time)
                 ->Disabled(disabled)
                 ->IntoEl()},
            {AccessibilityRole::TextInput, false,
             InputBase::New(&f.cx, StrL("input"), !disabled)},
            {AccessibilityRole::Slider, true,
             component::Slider::New(&f.cx, StrL("slider"), &slider)
                 ->Disabled(disabled)
                 ->IntoEl()},
        };
        for (int i = 0; i < (int)(sizeof(cases) / sizeof(cases[0])); i++) {
            AccessibilityCollect(cases[i].el, &f.win->accessibility);
            const AccessibilityNode* node =
                RoleNode(f.win->accessibility, cases[i].role);
            utassert(node);
            if (!node) {
                continue;
            }
            utassert((node->info.disabled != 0) == disabled);
            if (cases[i].slider) {
                utassert(((node->actions & AccessibilityActionIncrement) !=
                          0) != disabled);
            }
        }
    }
    FreeAccessibilityFrame(&f);
}

// breadcrumb.rs a_breadcrumb_is_a_navigation_landmark.
static void ABreadcrumbIsANavigationLandmark() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    El* trail = component::Breadcrumb::New(&f.cx)
                    ->Child(StrL("Home"))
                    ->Child(StrL("Documents"))
                    ->IntoEl();
    utassert(trail->accessibility.role == AccessibilityRole::Navigation);
    FreeAccessibilityFrame(&f);
}

struct DisabledBreadcrumbView {
    bool clickable = false;
    int clicks = 0;
    Rgba colors[2] = {};

    static void OnClick(DisabledBreadcrumbView* self, Ctx*, const ClickEvent*) {
        self->clicks++;
    }

    static El* Render(DisabledBreadcrumbView* self, Ctx* cx) {
        El* root = Div(cx->a)->FlexCol();
        for (bool disabled : {false, true}) {
            auto* item = component::BreadcrumbItem::New(cx, StrL("Crumb"))
                             ->Disabled(disabled);
            if (self->clickable) item->OnClick(Listen(cx, &OnClick));
            El* trail = component::Breadcrumb::New(cx)->Child(item)->IntoEl();
            self->colors[disabled] = trail->first->first->style.color;
            root->Child(trail);
        }
        return root;
    }
};

struct SiblingBreadcrumbs {
    El* first = nullptr;
    El* second = nullptr;

    static El* Render(SiblingBreadcrumbs* self, Ctx* cx) {
        self->first = component::Breadcrumb::New(cx)
                          ->Child(StrL("Home"))
                          ->Child(StrL("Documents"))
                          ->IntoEl();
        self->second = component::Breadcrumb::New(cx)
                           ->Child(StrL("Home"))
                           ->Child(StrL("Downloads"))
                           ->IntoEl();
        return Div(cx->a)->FlexRow()->Child(self->first)->Child(self->second);
    }
};

// breadcrumb.rs sibling_breadcrumbs_keep_their_accessibility_nodes.
static void SiblingBreadcrumbsKeepTheirAccessibilityNodes() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<SiblingBreadcrumbs>(app);
    Window* win = TestWindowOpen(app, view, 640, 200);
    TestDraw(win);
    SiblingBreadcrumbs* self = view.Get(app);
    utassert(self->first && self->second &&
             self->first->pathId != self->second->pathId);
    int landmarks = 0;
    for (int i = 0; i < len(win->accessibility); i++) {
        if (win->accessibility[i].info.role == AccessibilityRole::Navigation) {
            landmarks++;
        }
    }
    utassert(landmarks == 2);
    TestAppFree(app);
}

// breadcrumb.rs a_disabled_breadcrumb_item_marks_its_node_disabled.
static void ADisabledBreadcrumbItemMarksItsNodeDisabled() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<DisabledBreadcrumbView>(app);
    auto* self = view.Get(app);
    Window* win = TestWindowOpen(app, view, 400, 300, 1);
    const auto& nodes = win->accessibility;
    const auto* enabled = RoleNode(nodes, AccessibilityRole::ListItem, 0);
    const auto* disabled = RoleNode(nodes, AccessibilityRole::ListItem, 1);
    utassert(enabled && StrEq(enabled->info.label, StrL("Crumb")) &&
             !enabled->info.disabled);
    utassert(disabled && StrEq(disabled->info.label, StrL("Crumb")) &&
             disabled->info.disabled);
    utassert(!RoleNode(nodes, AccessibilityRole::ListItem, 2));
    utassert(RgbaEq(self->colors[0], ThemeNow(app).foreground));
    // The last crumb stays the foreground; a disabled one fades as a whole.
    utassert(RgbaEq(self->colors[1], ThemeNow(app).foreground));

    self->clickable = true;
    TestDraw(win);
    enabled = RoleNode(nodes, AccessibilityRole::Link);
    disabled = RoleNode(nodes, AccessibilityRole::ListItem);
    utassert(enabled && !enabled->info.disabled &&
             (enabled->actions & AccessibilityActionDefault));
    utassert(disabled && disabled->info.disabled &&
             !(disabled->actions & AccessibilityActionDefault));
    if (enabled && disabled) {
        Bounds enabledBounds = enabled->bounds;
        Bounds disabledBounds = disabled->bounds;
        TestSimulateClick(win,
                          {disabledBounds.CenterX(), disabledBounds.CenterY()});
        utassert(self->clicks == 0);
        TestSimulateClick(win,
                          {enabledBounds.CenterX(), enabledBounds.CenterY()});
        utassert(self->clicks == 1);
    }
    TestAppFree(app);
}

// breadcrumb.rs: a_breadcrumb_item_exposes_its_label.
static void ABreadcrumbItemExposesItsLabel() {
    AccessibilityFrame frame = NewAccessibilityFrame();
    const El* item =
        component::BreadcrumbItem::New(&frame.cx, StrL("Documents"))->IntoEl();
    utassert(StrEq(item->accessibility.label, StrL("Documents")));
    FreeAccessibilityFrame(&frame);
}

static void BaseControlsProjectTheirControlledState() {
    AccessibilityFrame f = NewAccessibilityFrame();
    El* root = Div(f.arena)
                   ->Child(Checkbox::New(
                       &f.cx, StrL("check"), CheckboxState::Indeterminate,
                       false, {}, nullptr, nullptr, StrL("Remember choice")))
                   ->Child(Radio::New(&f.cx, StrL("radio"), true))
                   ->Child(Switch::New(&f.cx, StrL("switch"), true, false, {},
                                       nullptr, nullptr, StrL("Airplane mode"),
                                       3, false, FocusHandle{-88}))
                   ->Child(Toggle::New(&f.cx, StrL("toggle"), true))
                   ->Child(Progress::New(&f.cx, StrL("done"), 120, false,
                                         StrL("Downloading release")))
                   ->Child(Progress::New(&f.cx, StrL("busy"), 40, true))
                   ->Child(Tab::New(&f.cx, StrL("account"), false, {}, true,
                                    StrL("Account"), 2, 5));
    AccessibilityCollect(root, &f.win->accessibility);

    const AccessibilityNode* check =
        RoleNode(f.win->accessibility, AccessibilityRole::CheckBox);
    const AccessibilityNode* radio =
        RoleNode(f.win->accessibility, AccessibilityRole::RadioButton);
    const AccessibilityNode* sw =
        RoleNode(f.win->accessibility, AccessibilityRole::Switch);
    const AccessibilityNode* toggle =
        RoleNode(f.win->accessibility, AccessibilityRole::Button);
    const AccessibilityNode* done =
        RoleNode(f.win->accessibility, AccessibilityRole::ProgressIndicator);
    const AccessibilityNode* busy =
        RoleNode(f.win->accessibility, AccessibilityRole::ProgressIndicator, 1);
    const AccessibilityNode* tab =
        RoleNode(f.win->accessibility, AccessibilityRole::Tab);
    utassert(check && check->info.toggled == AccessibilityToggled::Mixed);
    utassert(check && base::StrEq(check->info.label, StrL("Remember choice")));
    utassert(radio && radio->info.hasSelected && radio->info.selected);
    utassert(sw && sw->info.toggled == AccessibilityToggled::True);
    utassert(sw && base::StrEq(sw->info.label, StrL("Airplane mode")));
    utassert(sw && sw->focusId == -88);
    utassert(toggle && toggle->info.toggled == AccessibilityToggled::True);
    utassert(done && done->info.hasNumericValue &&
             TestNear(done->info.numericValue, 100));
    utassert(done &&
             base::StrEq(done->info.label, StrL("Downloading release")));
    utassert(busy && !busy->info.hasNumericValue);
    utassert(tab && tab->info.hasSelected && tab->info.selected);
    if (tab) {
        utassert(base::StrEq(tab->info.label, StrL("Account")));
        utassert(tab->info.positionInSet == 2 && tab->info.sizeOfSet == 5);
    }
    FreeAccessibilityFrame(&f);
}

static void TablesKeepCountsAndOneBasedIndices() {
    AccessibilityFrame f = NewAccessibilityFrame();
    El* table = Table::New(&f.cx, StrL("table"), 12, 4, StrL("Open positions"));
    El* body = TableBody::New(&f.cx, StrL("body"));
    El* row = TableRow::New(&f.cx, StrL("row"), 3);
    El* cell = TableCell::New(&f.cx, StrL("cell"), 2)
                   ->Child(TextEl(f.arena, StrL("Ada")));
    row->Child(cell);
    body->Child(row);
    table->Child(body);
    El* headerRow = TableRow::New(&f.cx, StrL("header-row"), 1)
                        ->Child(TableHead::New(&f.cx, StrL("name"), 2)
                                    ->AriaLabel(StrL("Name")));
    table->Child(TableHeader::New(&f.cx, StrL("header"))->Child(headerRow));
    AccessibilityCollect(table, &f.win->accessibility);

    const AccessibilityNode* tableNode =
        RoleNode(f.win->accessibility, AccessibilityRole::Table);
    const AccessibilityNode* bodyNode =
        RoleNode(f.win->accessibility, AccessibilityRole::RowGroup);
    const AccessibilityNode* rowNode =
        RoleNode(f.win->accessibility, AccessibilityRole::Row);
    const AccessibilityNode* cellNode =
        RoleNode(f.win->accessibility, AccessibilityRole::Cell);
    const AccessibilityNode* headerNode =
        RoleNode(f.win->accessibility, AccessibilityRole::ColumnHeader);
    utassert(tableNode && tableNode->info.rowCount == 12 &&
             tableNode->info.columnCount == 4);
    utassert(tableNode &&
             base::StrEq(tableNode->info.label, StrL("Open positions")));
    utassert(bodyNode && bodyNode->parent == 0);
    utassert(rowNode && rowNode->parent == 1 && rowNode->info.rowIndex == 3);
    utassert(cellNode && cellNode->parent == 2 &&
             cellNode->info.columnIndex == 2);
    utassert(cellNode && base::StrEq(cellNode->info.label, StrL("Ada")));
    utassert(headerNode && headerNode->info.columnIndex == 2 &&
             headerNode->parent >= 0 &&
             f.win->accessibility[headerNode->parent].info.rowIndex == 1);
#if GPUI_OS_WINDOWS
    if (tableNode && cellNode && headerNode) {
        utassert(AccessibilityWinSmokeTest(f.win, tableNode->id));
        utassert(AccessibilityWinSmokeTest(f.win, cellNode->id));
        utassert(AccessibilityWinSmokeTest(f.win, headerNode->id));
    }
    table->Role(AccessibilityRole::Grid);
    table->accessibility.zeroBasedGridIndices = true;
    headerRow->AriaRowIndex(0);
    cell->Role(AccessibilityRole::GridCell)->AriaSelected(true);
    AccessibilityCollect(table, &f.win->accessibility);
    const auto* gridNode =
        RoleNode(f.win->accessibility, AccessibilityRole::Grid);
    const auto* itemNode =
        RoleNode(f.win->accessibility, AccessibilityRole::GridCell);
    if (gridNode && itemNode) {
        utassert(AccessibilityWinSmokeTest(f.win, gridNode->id));
        utassert(AccessibilityWinSmokeTest(f.win, itemNode->id));
    } else {
        utassert(false);
    }
#endif
    FreeAccessibilityFrame(&f);
}

static void SliderActionsUseTheSlidersOwnStep() {
    AccessibilityFrame f = NewAccessibilityFrame();
    SliderState state = SliderStateNew(0, 10, SliderSingle(5), 2);
    El* slider = Slider::New(&f.cx, &state, Axis::Vertical);
    AccessibilityCollect(slider, &f.win->accessibility);
    const AccessibilityNode* node =
        RoleNode(f.win->accessibility, AccessibilityRole::Slider);
    utassert(node &&
             node->info.orientation == AccessibilityOrientation::Vertical);
    utassert(node && node->info.hasNumericValue &&
             TestNear(node->info.numericValue, 5));
    utassert(node && (node->actions & AccessibilityActionIncrement));
    utassert(node && (node->actions & AccessibilityActionDecrement));
    if (node) {
        uint32_t id = node->id;
#if GPUI_OS_WINDOWS
        utassert(AccessibilityWinSmokeTest(f.win, id));
#endif
        utassert(WindowAccessibilityPerform(f.win, id,
                                            AccessibilityAction::Increment));
        utassertnear(state.value.End(), 8);
        utassert(WindowAccessibilityPerform(f.win, id,
                                            AccessibilityAction::Decrement));
        utassertnear(state.value.End(), 6);
        float applied = 0;
        utassert(WindowAccessibilitySetNumericValue(f.win, id, 8.6f, &applied));
        utassertnear(applied, 8);
        utassertnear(state.value.End(), 8);
        utassert(WindowAccessibilitySetNumericValue(f.win, id, 8.4f, &applied));
        utassertnear(applied, 8);
        utassert(WindowAccessibilitySetNumericValue(f.win, id, 100, &applied));
        utassertnear(applied, 10);
        utassertnear(state.value.End(), 10);
    }
    FreeAccessibilityFrame(&f);
}

// crates/kit/tests/integration/slider_steps.rs
// slider_accessibility_labels_follow_the_existing_nodes. The kit query is
// window.find(("slider", entity_id)); here the two nodes are the base
// slider and the component slider, in that order, on one collected tree.
static int SliderRoleCount(const Vec<AccessibilityNode>& nodes) {
    int n = 0;
    for (int i = 0; i < len(nodes); i++) {
        if (nodes[i].info.role == AccessibilityRole::Slider) {
            n++;
        }
    }
    return n;
}

static void ExpectSliderLabel(const AccessibilityNode* node, Str label) {
    utassert(node && node->info.role == AccessibilityRole::Slider);
    if (!node) {
        return;
    }
    if (label) {
        utassert(base::StrEq(node->info.label, label));
    } else {
        utassert(!node->info.label);
    }
}

static void SliderAccessibilityLabelsFollowTheExistingNodes() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    SliderState base = SliderStateNew(0, 100, SliderSingle(20), 1);
    SliderState themed = SliderStateNew(0, 100, SliderSingle(40), 1);
    struct LabelPair {
        Str base;
        Str themed;
    };
    LabelPair cases[4] = {
        {},
        {StrL("Corner radius"), StrL("Padding scale")},
        {StrL("圆角"), StrL("内边距")},
        {},
    };
    for (int i = 0; i < 4; i++) {
        El* column = Div(f.arena)->FlexCol()->Pad(8)->W(264);
        column->Child(
            Slider::New(&f.cx, &base, Axis::Horizontal, 0, cases[i].base)
                ->W(kFill)
                ->H(24));
        component::Slider* widget =
            component::Slider::New(&f.cx, StrL("padding-scale"), &themed);
        if (cases[i].themed) {
            widget->AccessibilityLabel(cases[i].themed);
        }
        column->Child(widget->IntoEl());
        AccessibilityCollect(column, &f.win->accessibility);
        utassert(SliderRoleCount(f.win->accessibility) == 2);
        ExpectSliderLabel(
            RoleNode(f.win->accessibility, AccessibilityRole::Slider, 0),
            cases[i].base);
        ExpectSliderLabel(
            RoleNode(f.win->accessibility, AccessibilityRole::Slider, 1),
            cases[i].themed);
    }
    FreeAccessibilityFrame(&f);
}

// The accessibility_id assertions of the Rust a11y tests: the id lands on the
// node that has the role and the name.
static void AccessibilityIdsLandOnTheLabelledNode() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    Ctx* cx = &f.cx;
    Str name = StrL("Name");
    Str id = StrL("app.id");
    SliderState slider = SliderStateNew(0, 100, SliderSingle(20), 1);
    InputState number;
    InputState editor;
    InputState text;
    Entity<TableState> table = EntityNewState<TableState>(&f.app);
    Entity<component::SelectState> select = component::SelectState::New(&f.app);
    Entity<component::DatePickerState> date = component::DatePickerStateNew(cx);
    component::TableColumn column =
        component::TableColumn::New(StrL("a"), StrL("A"));
    component::PopupMenu* menu = component::PopupMenu::New(cx, StrL("menu"));
    menu->Menu(StrL("Open"));

    struct Case {
        AccessibilityRole role;
        El* el;
    };
    Case cases[] = {
        {AccessibilityRole::Switch, component::Switch::New(cx, StrL("switch"))
                                        ->AccessibilityLabel(name)
                                        ->AccessibilityId(id)
                                        ->IntoEl()},
        {AccessibilityRole::CheckBox,
         component::Checkbox::New(cx, StrL("checkbox"))
             ->AccessibilityLabel(name)
             ->AccessibilityId(id)
             ->IntoEl()},
        {AccessibilityRole::RadioButton,
         component::Radio::New(cx, StrL("radio"))
             ->AccessibilityLabel(name)
             ->AccessibilityId(id)
             ->IntoEl()},
        {AccessibilityRole::ProgressIndicator, component::Progress::New(cx)
                                                   ->AccessibilityLabel(name)
                                                   ->AccessibilityId(id)
                                                   ->IntoEl()},
        {AccessibilityRole::ProgressIndicator,
         component::ProgressCircle::New(cx)
             ->AccessibilityLabel(name)
             ->AccessibilityId(id)
             ->IntoEl()},
        {AccessibilityRole::Slider,
         component::Slider::New(cx, StrL("slider"), &slider)
             ->AccessibilityLabel(name)
             ->AccessibilityId(id)
             ->IntoEl()},
        {AccessibilityRole::Table, component::Table::New(cx, StrL("table"))
                                       ->AccessibilityLabel(name)
                                       ->AccessibilityId(id)
                                       ->IntoEl()},
        {AccessibilityRole::Grid,
         component::DataTable::New(cx, StrL("grid"), table)
             ->Columns(&column, 1)
             ->AccessibilityLabel(name)
             ->AccessibilityId(id)
             ->IntoEl()},
        {AccessibilityRole::SpinButton,
         component::NumberInput::New(cx, StrL("number"), &number)
             ->AccessibilityLabel(name)
             ->AccessibilityId(id)
             ->IntoEl()},
        {AccessibilityRole::Group, component::InputGroup::New(cx, StrL("group"))
                                       ->AriaLabel(name)
                                       ->AccessibilityId(id)
                                       ->IntoEl()},
        {AccessibilityRole::ComboBox,
         component::Select::New(cx, StrL("select"), select)
             ->AccessibilityLabel(name)
             ->AccessibilityId(id)
             ->IntoEl()},
        {AccessibilityRole::ComboBox, component::DatePicker::New(cx, date)
                                          ->AccessibilityLabel(name)
                                          ->AccessibilityId(id)
                                          ->IntoEl()},
        {AccessibilityRole::Button,
         component::ColorPicker::New(cx, StrL("color"))
             ->AccessibilityLabel(name)
             ->AccessibilityId(id)
             ->IntoEl()},
        {AccessibilityRole::Button,
         component::Clipboard::New(cx, StrL("clipboard"))
             ->AccessibilityLabel(name)
             ->AccessibilityId(id)
             ->IntoEl()},
        {AccessibilityRole::Button, component::SidebarToggleButton::New(cx)
                                        ->AccessibilityLabel(name)
                                        ->AccessibilityId(id)
                                        ->IntoEl()},
        {AccessibilityRole::TreeItem, component::SidebarMenuItem::New(cx, name)
                                          ->AccessibilityId(id)
                                          ->IntoEl(StrL("row"))},
        {AccessibilityRole::Tab,
         component::TabBar::New(cx, StrL("tabs"))
             ->Child(component::Tab::New(cx, name)->AccessibilityId(id))
             ->IntoEl()},
        {AccessibilityRole::Menu,
         menu->AccessibilityLabel(name)->AccessibilityId(id)->IntoEl()},
    };
    for (const Case& c : cases) {
        AccessibilityCollect(c.el, &f.win->accessibility);
        const AccessibilityNode* node = RoleNode(f.win->accessibility, c.role);
        utassert(node && base::StrEq(node->info.authorId, id));
        utassert(node && base::StrEq(node->info.label, name));
    }

    component::ToggleGroup* toggles =
        component::ToggleGroup::New(cx, StrL("toggles"))
            ->AccessibilityLabel(name)
            ->AccessibilityId(id);
    El* root = toggles->IntoEl();
    utassert(base::StrEq(root->accessibility.authorId, id));

    // The editor's id is on the text node its label is on.
    component::Editor::New(cx, StrL("editor"), &editor)
        ->AriaLabel(name)
        ->AccessibilityId(id)
        ->IntoEl();
    utassert(base::StrEq(editor.accessibilityAuthorId, id));

    // No id, no attribute.
    AccessibilityCollect(
        component::Checkbox::New(cx, StrL("plain"))->Label(name)->IntoEl(),
        &f.win->accessibility);
    const AccessibilityNode* plain =
        RoleNode(f.win->accessibility, AccessibilityRole::CheckBox);
    utassert(plain && !plain->info.authorId);
    FreeAccessibilityFrame(&f);
}

static void EditableTextOffersSetValueAndReadOnlyTextDoesNot() {
    AccessibilityFrame f = NewAccessibilityFrame();
    InputState editable;
    InputSetValue(&editable, StrL("old"));
    El* input = InputBase::New(&f.cx, StrL("input"), true)
                    ->BindInput(&editable)
                    ->AriaValue(InputValue(&editable));
    AccessibilityCollect(input, &f.win->accessibility);
    const AccessibilityNode* node =
        RoleNode(f.win->accessibility, AccessibilityRole::TextInput);
    utassert(node && (node->actions & AccessibilityActionSetValue));
    utassert(node && base::StrEq(node->info.value, StrL("old")));
    if (node) {
#if GPUI_OS_WINDOWS
        utassert(AccessibilityWinSmokeTest(f.win, node->id));
#endif
        utassert(WindowAccessibilityPerform(
            f.win, node->id, AccessibilityAction::SetValue, StrL("new value")));
        utassert(base::StrEq(InputValue(&editable), StrL("new value")));
    }

    // input.rs editable_input_offers_accessibility_write_action (#3246,
    // restored by #3254): the action rechecks the field when it runs, so one
    // made read-only or disabled after its node was collected is neither
    // written nor focused. SetValue keeps a non-ASCII value whole, is one undo
    // step, and writes a masked field too.
    IdsCollect(input);
    AccessibilityCollect(input, &f.win->accessibility);
    node = RoleNode(f.win->accessibility, AccessibilityRole::TextInput);
    utassert(node && (node->actions & AccessibilityActionFocus));
    if (node) {
        uint32_t id = node->id;
        int focusId = node->focusId;
        utassert(
            WindowAccessibilityPerform(f.win, id, AccessibilityAction::Focus));
        utassert(focusId != 0 && f.win->focusId == focusId);
        f.win->focusId = 0;
        utassert(WindowAccessibilityPerform(
            f.win, id, AccessibilityAction::SetValue, StrL("updated🦀")));
        utassert(base::StrEq(InputValue(&editable), StrL("updated🦀")));
        for (bool disabled : {false, true}) {
            editable.disabled = disabled;
            editable.readonly = !disabled;
            utassert(WindowAccessibilityPerform(
                         f.win, id, AccessibilityAction::Focus) == !disabled);
            utassert((f.win->focusId == focusId) == !disabled);
            f.win->focusId = 0;
            utassert(!WindowAccessibilityPerform(
                f.win, id, AccessibilityAction::SetValue, StrL("rejected")));
            utassert(base::StrEq(InputValue(&editable), StrL("updated🦀")));
        }
        editable.disabled = false;
        editable.readonly = false;
        InputPerform(&editable, nullptr, nullptr, InputAction::Undo, false);
        utassert(base::StrEq(InputValue(&editable), StrL("new value")));
        editable.masked = true;
        utassert(WindowAccessibilityPerform(
            f.win, id, AccessibilityAction::SetValue, StrL("updated🦀")));
        utassert(base::StrEq(InputValue(&editable), StrL("updated🦀")));
        editable.masked = false;
    }

    InputState readOnly;
    readOnly.readonly = true;
    El* locked = InputBase::New(&f.cx, StrL("locked"), true)
                     ->BindInput(&readOnly);
    AccessibilityCollect(locked, &f.win->accessibility);
    node = RoleNode(f.win->accessibility, AccessibilityRole::TextInput);
    utassert(node && !(node->actions & AccessibilityActionSetValue));
    FreeAccessibilityFrame(&f);
}

static const AccessibilityNode* SetValueNode(
    const Vec<AccessibilityNode>& nodes) {
    for (int i = 0; i < len(nodes); i++) {
        if (nodes[i].actions & AccessibilityActionSetValue) return &nodes[i];
    }
    return nullptr;
}

// input.rs accessibility_set_value_preserves_exact_editor_text: SetValue is
// the programmatic replace, not typing, so a Rust editor given "(" keeps
// exactly "(" rather than auto-closing it.
static void SetValuePreservesExactEditorText() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    InputState state;
    El* editor = component::Editor::New(&f.cx, StrL("editor"), &state)
                     ->Language(StrL("rust"))
                     ->IntoEl();
    IdsCollect(editor);
    AccessibilityCollect(editor, &f.win->accessibility);
    const AccessibilityNode* node = SetValueNode(f.win->accessibility);
    utassert(node != nullptr);
    if (node) {
        utassert(WindowAccessibilityPerform(
            f.win, node->id, AccessibilityAction::SetValue, StrL("(")));
        utassert(base::StrEq(InputValue(&state), StrL("(")));
    }
    FreeAccessibilityFrame(&f);
    AppGlobalClear(&f.app);
}

static void SelectionContainersExposeTheirSelectedItems() {
    AccessibilityFrame f = NewAccessibilityFrame();
    El* list = Div(f.arena)
                   ->Role(AccessibilityRole::ListBox)
                   ->Child(Div(f.arena)
                               ->Role(AccessibilityRole::ListBoxOption)
                               ->AriaLabel(StrL("One"))
                               ->AriaSelected(false))
                   ->Child(Div(f.arena)
                               ->Role(AccessibilityRole::ListBoxOption)
                               ->AriaLabel(StrL("Two"))
                               ->AriaSelected(true));
    AccessibilityCollect(list, &f.win->accessibility);
    const AccessibilityNode* node =
        RoleNode(f.win->accessibility, AccessibilityRole::ListBox);
    utassert(node);
#if GPUI_OS_WINDOWS
    if (node) {
        utassert(AccessibilityWinSmokeTest(f.win, node->id));
    }
#endif
    FreeAccessibilityFrame(&f);
}

// crates/kit/tests/disclosure.rs:
// accordion_preserves_disabled_items_when_the_group_is_enabled. An item's own
// disabled flag holds inside an enabled group, and re-enabling the group after
// disabling it leaves that item disabled. The Rust clicks the triggers; here
// the trigger's projected disabled state and its missing click are the seam.
struct AccordionToggleView {
    bool disabled = false;
    bool open = false;
    int calls = 0;
    int64_t item = -1;

    static El* Render(AccordionToggleView* self, Ctx* cx) {
        return component::Accordion::New(cx, StrL("accordion-keyboard"))
            ->OnToggle(Listen(cx, &Toggle))
            ->Item(component::AccordionItem::New(cx)
                       ->Title(StrL("Section"))
                       ->Open(self->open)
                       ->Disabled(self->disabled)
                       ->Child(Div(cx->a)->H(40)))
            ->IntoEl();
    }

    static void Toggle(AccordionToggleView* self, Ctx* cx, const ClickEvent*,
                       int64_t item) {
        self->open = !self->open;
        self->item = item;
        self->calls++;
        Notify(cx);
    }
};

// accordion.rs a_keyboard_focused_header_paints_its_whole_focus_ring.
// The ring is a stroke centred on its box; the painted outer edge is half
// a ring-width outside that box, and the card's clip has to cover it.
struct AccordionRingCoverage {
    Rgba ink;
    bool any = false;
    float left = 0, top = 0, right = 0, bottom = 0;
    float clipL = 0, clipT = 0, clipR = 0, clipB = 0;

    static void Visit(AccordionRingCoverage* self,
                      const scene::PaintedShape& shape) {
        if (!RgbaEq(shape.color, self->ink)) {
            return;
        }
        float half = kFocusRingWidth * 0.5f;
        float l = shape.bounds.x - half;
        float t = shape.bounds.y - half;
        float r = shape.bounds.x + shape.bounds.w + half;
        float b = shape.bounds.y + shape.bounds.h + half;
        float vl = shape.visible.x;
        float vt = shape.visible.y;
        float vr = shape.visible.x + shape.visible.w;
        float vb = shape.visible.y + shape.visible.h;
        if (!self->any) {
            self->left = l;
            self->top = t;
            self->right = r;
            self->bottom = b;
            self->clipL = vl;
            self->clipT = vt;
            self->clipR = vr;
            self->clipB = vb;
            self->any = true;
            return;
        }
        if (l < self->left) self->left = l;
        if (t < self->top) self->top = t;
        if (r > self->right) self->right = r;
        if (b > self->bottom) self->bottom = b;
        if (vl < self->clipL) self->clipL = vl;
        if (vt < self->clipT) self->clipT = vt;
        if (vr > self->clipR) self->clipR = vr;
        if (vb > self->clipB) self->clipB = vb;
    }
};

static void AKeyboardFocusedHeaderPaintsItsWholeFocusRing() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<AccordionToggleView>(app);
    Window* win = TestWindowOpen(app, entity, 300, 240);
    utassert(FocusNext(win, 0, false) != 0);
    utassert(!WindowLastInputWasKeyboard(win));
    utassert(TestPaintFocusRings(win) == 0);

    TestSimulateKeystrokes(win, "down");
    scene::FrameBegin(&win->paint);
    TestDraw(win);
    scene::FrameEnd(&win->paint, nullptr);
    AccordionRingCoverage ring = {};
    ring.ink = RgbaOpacity(RuntimeStyleNow(app).ring, 0.5f);
    scene::VisitPaintedShapes(
        &win->paint, MkFunc1(&AccordionRingCoverage::Visit, &ring), true);
    utassert(ring.any);
    utassert(ring.clipL <= ring.left + 0.5f && ring.clipT <= ring.top + 0.5f &&
             ring.clipR >= ring.right - 0.5f &&
             ring.clipB >= ring.bottom - 0.5f);
    TestAppFree(app);
}

// accordion.rs a_header_is_a_keyboard_focus_stop_and_toggles and
// a_disabled_header_is_not_a_keyboard_focus_stop.
static void AccordionHeadersUseKeyboardFocusStops() {
    for (bool disabled : {false, true}) {
        App* app = TestAppNew();
        component::Init(app);
        auto entity = EntityNew<AccordionToggleView>(app);
        auto* view = entity.Get(app);
        view->disabled = disabled;
        Window* win = TestWindowOpen(app, entity, 300, 240);
        TestSimulateKeystrokes(win, "tab");
        utassert(WindowFocused(win).IsValid() == !disabled);
        TestSimulateKeystrokes(win, "enter");
        WindowKeyUp(win, KeyReturn, false, false, false, false, false);
        utassert(view->calls == (disabled ? 0 : 1));
        if (!disabled) {
            utassert(view->open && view->item == 0);
            TestSimulateKeystrokes(win, "space");
            WindowKeyUp(win, KeySpace, false, false, false, false, false);
            utassert(!view->open && view->calls == 2);
        }
        TestAppFree(app);
    }
}

static void AccordionPreservesDisabledItemsWhenTheGroupIsEnabled() {
    const bool groupDisabled[] = {false, true, false};
    for (bool group : groupDisabled) {
        AccessibilityFrame f = NewAccessibilityFrame();
        component::Init(&f.app);
        Entity<AccordionToggleView> view =
            EntityNew<AccordionToggleView>(&f.app);
        f.cx.self = view.id;
        El* root = component::Accordion::New(&f.cx, StrL("sections"))
                       ->Disabled(group)
                       ->OnToggle(Listen(&f.cx, &AccordionToggleView::Toggle))
                       ->Item(component::AccordionItem::New(&f.cx)
                                  ->Title(StrL("General")))
                       ->Item(component::AccordionItem::New(&f.cx)
                                  ->Title(StrL("Advanced"))
                                  ->Disabled(true))
                       ->IntoEl();
        AccessibilityCollect(root, &f.win->accessibility);
        const AccessibilityNode* general =
            RoleNode(f.win->accessibility, AccessibilityRole::Button, 0);
        const AccessibilityNode* advanced =
            RoleNode(f.win->accessibility, AccessibilityRole::Button, 1);
        utassert(general && advanced);
        if (general && advanced) {
            utassert(advanced->info.disabled);
            utassert((advanced->actions & AccessibilityActionDefault) == 0);
            utassert((general->info.disabled != 0) == group);
            utassert(((general->actions & AccessibilityActionDefault) != 0) ==
                     !group);
        }
        FreeAccessibilityFrame(&f);
    }
}

// accordion.rs accessibility_label_names_the_header_button.
struct NamedAccordion {
    static El* Render(NamedAccordion*, Ctx* cx) {
        return component::Accordion::New(cx, StrL("accordion-named"))
            ->Item(
                component::AccordionItem::New(cx)
                    ->Title(Div(cx->a)->Child(TextEl(cx->a, StrL("Security"))))
                    ->AccessibilityLabel(StrL("Security"))
                    ->AccessibilityId(StrL("settings.security")))
            ->Item(component::AccordionItem::New(cx)->Title(
                Div(cx->a)->Child(TextEl(cx->a, StrL("SSH tunnel")))))
            ->IntoEl();
    }
};

static void AccessibilityLabelNamesTheHeaderButton() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<NamedAccordion>(app);
    Window* win = TestWindowOpen(app, view, 300, 240);
    TestDraw(win);
    const AccessibilityNode* first =
        RoleNode(win->accessibility, AccessibilityRole::Button, 0);
    utassert(first && StrEq(first->info.label, StrL("Security")));
    utassert(first && StrEq(first->info.authorId, StrL("settings.security")));
    const AccessibilityNode* second =
        RoleNode(win->accessibility, AccessibilityRole::Button, 1);
    // The other header has no name of its own, so it reads its title.
    utassert(second && StrEq(second->info.label, StrL("SSH tunnel")) &&
             !len(second->info.authorId));
    utassert(!RoleNode(win->accessibility, AccessibilityRole::Button, 2));
    TestAppFree(app);
}

static bool TreeHolds(const El* root, const El* want) {
    for (const El* c = root ? root->first : nullptr; c; c = c->next) {
        if (c == want || TreeHolds(c, want)) {
            return true;
        }
    }
    return false;
}

// accordion.rs settled_closed_panel_unmounts_its_content: a closed panel
// whose reveal has settled leaves its content out of the tree, and a closing
// one keeps it until the spring settles. The Rust asks for the content's
// debug bounds; here the content element is looked for in the built tree,
// one 16 ms frame at a time.
static void ASettledClosedPanelUnmountsItsContent() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    MotionResetReduceForTest();
    double now = 1000.0;
    auto frame = [&](bool open) {
        f.win->frameNow = now;
        now += 0.016;
        El* content = Div(f.cx.a)->H(60);
        El* root = component::Accordion::New(&f.cx, StrL("accordion-toggle"))
                       ->Item(component::AccordionItem::New(&f.cx)
                                  ->Open(open)
                                  ->Title(StrL("Item"))
                                  ->Child(content))
                       ->Item(component::AccordionItem::New(&f.cx)
                                  ->Title(StrL("Next")))
                       ->IntoEl();
        return TreeHolds(root, content);
    };

    utassert(!frame(false));
    utassert(frame(true));
    for (int i = 0; i < 100; i++) {
        utassert(frame(true));
    }

    // The closing reveal keeps the content until the spring settles.
    int closingFrames = 0;
    while (frame(false)) {
        closingFrames++;
        if (closingFrames >= 100) {
            break;
        }
    }
    utassert(closingFrames < 100); // "closed content stayed mounted"
    utassert(closingFrames > 1);   // "content unmounted before the reveal ran"
    FreeAccessibilityFrame(&f);
}

// accordion.rs a_closed_panel_with_reduced_motion_is_not_in_tab_order.
struct ReducedMotionAccordion {
    bool open = false;
    FocusHandle inner;
    Bounds nextHeader = {};
    Bounds innerBox = {};

    static El* Render(ReducedMotionAccordion* self, Ctx* cx) {
        if (!self->inner.IsValid()) {
            self->inner = FocusHandleNew(cx);
        }
        El* inner = component::Button::New(cx, StrL("inner-button"))
                        ->Label(StrL("Inner"))
                        ->TrackFocus(self->inner)
                        ->IntoEl();
        inner->H(40)->BoundsOut(&self->innerBox);
        El* marker = Div(cx->a)->W(10)->H(10);
        marker->BoundsOut(&self->nextHeader);
        return component::Accordion::New(cx, StrL("accordion-reduced-motion"))
            ->Item(component::AccordionItem::New(cx)
                       ->Open(self->open)
                       ->Title(StrL("First"))
                       ->Child(inner))
            ->Item(component::AccordionItem::New(cx)->Title(marker))
            ->IntoEl();
    }
};

static bool FocusListHas(const Window* win, int id) {
    for (const FocusRect& stop : win->focusEls) {
        if (stop.id == id) {
            return true;
        }
    }
    return false;
}

static void AClosedPanelWithReducedMotionIsNotInTabOrder() {
    App* app = TestAppNew();
    component::Init(app);
    MotionSetReduced(true, app);
    auto entity = EntityNew<ReducedMotionAccordion>(app);
    Window* win = TestWindowOpen(app, entity, 300, 400);
    auto* view = entity.Get(app);
    utassert(view);
    if (!view) {
        TestAppFree(app);
        return;
    }
    utassert(!FocusListHas(win, view->inner.id));
    int first = FocusNext(win, 0, false);
    utassert(first != 0 && first != view->inner.id);
    int second = FocusNext(win, 0, false);
    utassert(second != 0 && second != first && second != view->inner.id);
    float closedY = view->nextHeader.y;

    view->open = true;
    TestDraw(win);
    utassert(view->nextHeader.y - closedY >= 40.f);
    utassertnear(view->innerBox.h, 40.f);
    FocusNext(win, 0, true);
    utassert(WindowFocusedId(win) == view->inner.id);
    TestAppFree(app);
}

struct MixedCheckboxView {
    IconName icon = IconName::None;
    int64_t requested = -1;

    static void OnChange(MixedCheckboxView* self, Ctx*, const ClickEvent*,
                         int64_t value) {
        self->requested = value;
    }

    static El* Render(MixedCheckboxView* self, Ctx* cx) {
        El* box = component::Checkbox::New(cx, StrL("mixed"))
                      ->Label(StrL("All files"))
                      ->Checked(true)
                      ->Indeterminate(true)
                      ->OnChange(Listen(cx, &OnChange))
                      ->IntoEl();
        self->icon = box->first && box->first->first ? box->first->first->icon
                                                     : IconName::None;
        return box;
    }
};

static void AMixedCheckboxUsesTheDashAndRequestsChecked() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<MixedCheckboxView>(app);
    Window* win = TestWindowOpen(app, view, 240, 120, 1);
    const auto* node =
        RoleNode(win->accessibility, AccessibilityRole::CheckBox);
    utassert(node && node->info.toggled == AccessibilityToggled::Mixed);
    utassert(view.Get(app)->icon == IconName::Minus);
    if (node) {
        Bounds b = node->bounds;
        TestSimulateClick(win, {b.CenterX(), b.CenterY()});
        utassert(view.Get(app)->requested == 1);
    }
    TestAppFree(app);
}

// checkbox.rs unchecked_control_border_uses_muted_foreground.
static void UncheckedControlsUseTheMutedForegroundBorder() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    ThemeUpdate(&f.app, [](Theme* theme) {
        theme->inputBorder = Rgb(255, 0, 0);
        theme->mutedFg = Rgb(0, 0, 255);
        theme->inputBg = Rgb(255, 255, 255);
    });
    const Theme& theme = ThemeNow(&f.app);
    for (bool disabled : {false, true}) {
        for (bool checked : {false, true}) {
            El* checkbox = component::Checkbox::New(&f.cx, StrL("check"))
                               ->Checked(checked)
                               ->Disabled(disabled)
                               ->IntoEl();
            El* radio = component::Radio::New(&f.cx, StrL("radio"))
                            ->Checked(checked)
                            ->Disabled(disabled)
                            ->IntoEl();
            Rgba border = checked ? theme.primary : theme.mutedFg;
            Background fill =
                checked ? theme.tokens.primary : Background(theme.inputBg);
            if (disabled) {
                // A filled mark drops its outline so the faded fill is not
                // outlined by a darker translucent stroke.
                border = checked ? theme.transparent
                                 : RgbaOpacity(theme.mutedFg, 0.5f);
                fill = BackgroundOpacity(fill, 0.5f);
            }
            utassert(RgbaEq(checkbox->first->style.borderColor, border));
            utassert(RgbaEq(radio->first->style.borderColor, border));
            utassert(RgbaEq(checkbox->first->style.bg.color, fill.color));
            utassert(RgbaEq(radio->first->style.bg.color, fill.color));
        }
    }
    FreeAccessibilityFrame(&f);
}

// stepper/item.rs a_disabled_stepper_item_marks_its_node_disabled.
static void StepperItemExposesItsDisabledState() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    for (bool disabled : {false, true}) {
        El* item =
            component::StepperItem::New(&f.cx)->Disabled(disabled)->IntoEl();
        AccessibilityCollect(item, &f.win->accessibility);
        const auto* node =
            RoleNode(f.win->accessibility, AccessibilityRole::ListItem);
        utassert(node && (node->info.disabled != 0) == disabled);
    }
    FreeAccessibilityFrame(&f);
}

// crates/component/src/stepper/trigger.rs:
// a_step_trigger_is_a_button_that_reports_its_disabled_state.
static void AStepTriggerIsAButtonThatReportsItsDisabledState() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    for (bool disabled : {false, true}) {
        auto* item = component::StepperItem::New(&f.cx)->Disabled(disabled);
        item->onClick = ListenTo(
            EntityNewState<int>(&f.app), +[](int*, Ctx*, const ClickEvent*) {});
        AccessibilityCollect(item->IntoEl(), &f.win->accessibility);
        const auto* node =
            RoleNode(f.win->accessibility, AccessibilityRole::Button);
        utassert(node && (node->info.disabled != 0) == disabled);
        utassert(node && ((node->actions & AccessibilityActionDefault) != 0) ==
                             !disabled);
    }
    FreeAccessibilityFrame(&f);
}

// crates/component/src/stepper: a_stepper_is_a_list and
// a_stepper_item_reports_its_position_and_set_size.
static void StepperReportsAListWithPositionAndSetSizeOnEachItem() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    auto* stepper = component::Stepper::New(&f.cx, StrL("steps"));
    for (int i = 0; i < 3; i++)
        stepper->Item(component::StepperItem::New(&f.cx));
    AccessibilityCollect(stepper->IntoEl(), &f.win->accessibility);
    const auto* list = RoleNode(f.win->accessibility, AccessibilityRole::List);
    utassert(list && !list->info.hasSizeOfSet);
    int position = 0;
    for (const AccessibilityNode& node : f.win->accessibility) {
        if (node.info.role != AccessibilityRole::ListItem) continue;
        ++position;
        utassert(node.info.hasPositionInSet &&
                 node.info.positionInSet == position);
        utassert(node.info.hasSizeOfSet && node.info.sizeOfSet == 3);
    }
    utassert(position == 3);
    FreeAccessibilityFrame(&f);
}

struct StepperKeyboardHarness {
    bool disabled = false;
    int clicks = 0;

    static void Click(StepperKeyboardHarness* self, Ctx*, const ClickEvent*) {
        self->clicks++;
    }
    static El* Render(StepperKeyboardHarness* self, Ctx* cx) {
        return component::Stepper::New(cx, StrL("stepper"))
            ->Disabled(self->disabled)
            ->Item(component::StepperItem::New(cx))
            ->Item(component::StepperItem::New(cx))
            ->OnClick(Listen(cx, &StepperKeyboardHarness::Click))
            ->IntoEl();
    }
};

// crates/component/src/stepper/tests.rs: keyboard activation, disabled focus
// and the distinction between pointer and keyboard focus rings.
static void StepperTriggersAreFocusableAndKeyboardAccessible() {
    for (bool disabled : {false, true}) {
        App* app = TestAppNew();
        component::Init(app);
        auto view = EntityNew<StepperKeyboardHarness>(app);
        auto* self = view.Get(app);
        self->disabled = disabled;
        Window* win = TestWindowOpen(app, view, 400, 200);
        utassert((FocusNext(win, 0, false) != 0) == !disabled);
        TestDraw(win);
        utassert(TestPaintFocusRings(win) == 0);
        TestSimulateKeystrokes(win, "enter");
        WindowKeyUp(win, KeyReturn, false, false, false, false, false);
        TestSimulateKeystrokes(win, "space");
        WindowKeyUp(win, KeySpace, false, false, false, false, false);
        utassert(self->clicks == (disabled ? 0 : 2));
        TestSimulateKeystrokes(win, "tab");
        utassert(TestPaintFocusRings(win) == (disabled ? 0 : 1));
        TestAppFree(app);
    }
}

static void ButtonExposesOptionalDisclosureState() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    for (int pass = 0; pass < 3; pass++) {
        auto* button = component::Button::New(&f.cx, StrL("details"))
                           ->Label(StrL("Details"))
                           ->Open(pass != 2);
        if (pass > 0) button->AriaExpanded(pass == 2);
        AccessibilityCollect(button->IntoEl(), &f.win->accessibility);
        const AccessibilityNode* node =
            RoleNode(f.win->accessibility, AccessibilityRole::Button);
        utassert(node && (node->info.hasExpanded != 0) == (pass > 0));
        if (node && pass > 0) {
            utassert((node->info.expanded != 0) == (pass == 2));
        }
    }
    FreeAccessibilityFrame(&f);
}

// text/state.rs accessibility_text_follows_the_rendered_text and the
// a11y_text integration test for the TextView document.
static void TextViewPublishesItsRenderedBodyToAccessibility() {
    struct View {
        Entity<TextViewState> text;
        static El* Render(View* self, Ctx* cx) {
            return Div(cx->a)
                ->FlexCol()
                ->W(300)
                ->Child(TextEl(cx->a, StrL("Outside label"))
                            ->Role(AccessibilityRole::Label))
                ->Child(TextView::New(cx, self->text)->Selectable()->IntoEl());
        }
    };
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<View>(app);
    View* self = view.Get(app);
    self->text = TextViewState::Markdown(app, StrL("Hello **world**"));
    TextViewState* state = self->text.Get(app);
    Window* win = TestWindowOpen(app, view, 420, 240, 1);
    auto document = [&]() {
        return RoleNode(win->accessibility, AccessibilityRole::Document);
    };
    auto checkText = [&](Str expected) {
        const AccessibilityNode* node = document();
        utassert(node &&
                 StrEq(StrTrim(WindowAccessibilityTextValue(*node)), expected));
    };
    checkText(StrL("Hello world"));
    const AccessibilityNode* run =
        RoleNode(win->accessibility, AccessibilityRole::TextRun);
    utassert(run && StrEq(run->info.value, StrL("Hello world")));
    utassert(run && run->parent >= 0 &&
             &win->accessibility[run->parent] == document());
    utassert(RoleNode(win->accessibility, AccessibilityRole::Label));
    Selection selected;
    const AccessibilityNode* first = document();
    utassert(first && !WindowAccessibilityTextSelection(*first, &selected));
    const Str* cached = state->AccessibilityText(win).lines;
    TestDraw(win);
    utassert(state->AccessibilityText(win).lines == cached);

    state->PushStr(StrL("\n\n- item"), app, win);
    TestRunUntilParked(app);
    TestDraw(win);
    checkText(StrL("Hello world\nitem"));
    state->SetText(StrL("Other"), app, win);
    TestRunUntilParked(app);
    TestDraw(win);
    checkText(StrL("Other"));

    state->SelectAll(win, app);
    TestDraw(win);
    const AccessibilityNode* last = document();
    utassert(last && WindowAccessibilityTextSelection(*last, &selected));
    utassert(last && selected.start == 0 &&
             selected.end == len(WindowAccessibilityTextValue(*last)));
    utassert(last && !(last->actions & AccessibilityActionSetValue));
    TestAppFree(app);
}

// Assistive technology reads the tree between frames, after the app may have
// replaced the strings an element borrowed from its state.
static void TheTreeOutlivesTheStringsItWasBuiltFrom() {
    AccessibilityFrame f = NewAccessibilityFrame();
    component::Init(&f.app);
    InputState state;
    InputSetPlaceholder(&state, StrL("Search"));
    El* field =
        component::Input::New(&f.cx, StrL("query"), &state)->W(240)->IntoEl();
    IdsCollect(field);
    AccessibilityCollect(field, &f.win->accessibility);
    const AccessibilityNode* node =
        RoleNode(f.win->accessibility, AccessibilityRole::TextInput);
    utassert(node != nullptr);
    const char* own = state.placeholder.s;
    utassert(node->info.placeholder.s != own);
    utassert(node->info.label.s != own);
    InputSetPlaceholder(&state, StrL("Find"));
    utassert(base::StrEq(node->info.placeholder, StrL("Search")));
    utassert(base::StrEq(node->info.label, StrL("Search")));
    InputSetPlaceholder(&state, {});
    FreeAccessibilityFrame(&f);
}

// Local, no Rust counterpart: a document source is read only when asked.
struct SourcedDocument {
    Str text;
    int reads = 0;
    int selectionStart = -1;
    int selectionEnd = -1;
};

static Str SourcedDocumentText(void* data) {
    auto* doc = (SourcedDocument*)data;
    doc->reads++;
    return doc->text;
}

static bool SourcedDocumentSelection(void* data, int* start, int* end) {
    auto* doc = (SourcedDocument*)data;
    *start = doc->selectionStart;
    *end = doc->selectionEnd;
    return doc->selectionStart >= 0;
}

static void ADocumentSourceIsReadOnDemand() {
    AccessibilityFrame f = NewAccessibilityFrame();
    SourcedDocument doc;
    doc.text = StrL("Hello world");
    AccessibilityDocumentSource source;
    source.text = &SourcedDocumentText;
    source.selection = &SourcedDocumentSelection;
    source.data = &doc;
    source.selectionRevision = 7;
    El* e = Div(f.arena)
                ->W(100)
                ->H(100)
                ->AriaLabel(StrL("doc.pdf"))
                ->AccessibilityDocument(source);
    AccessibilityCollect(e, &f.win->accessibility);
    const AccessibilityNode* node =
        RoleNode(f.win->accessibility, AccessibilityRole::Document);
    utassert(node && node->document.selectionRevision == 7);
    utassert(node && WindowAccessibilityHasText(*node) && doc.reads == 0);
    utassert(node && StrEq(node->info.label, StrL("doc.pdf")));
    utassert(node && StrEq(WindowAccessibilityTextValue(*node), doc.text));
    utassert(doc.reads == 1);
    Selection selected;
    utassert(node && !WindowAccessibilityTextSelection(*node, &selected));
    doc.selectionStart = 6;
    doc.selectionEnd = 11;
    utassert(node && WindowAccessibilityTextSelection(*node, &selected));
    utassert(selected.start == 6 && selected.end == 11);
    utassert(node && WindowAccessibilityTextCaret(*node) == 11);
    FreeAccessibilityFrame(&f);
}

static void DocumentRevisionsTrackTextAndSelectionWithoutReadingTheSource() {
    struct View {
        SourcedDocument doc;
        uint64_t textRevision = 0;
        uint64_t selectionRevision = 0;
        bool hasSource = true;
        static El* Render(View* self, Ctx* cx) {
            AccessibilityDocumentSource source;
            source.text = self->hasSource ? &SourcedDocumentText : nullptr;
            source.selection = &SourcedDocumentSelection;
            source.data = &self->doc;
            source.textRevision = self->textRevision;
            source.selectionRevision = self->selectionRevision;
            return Div(cx->a)
                ->Role(AccessibilityRole::Document)
                ->AccessibilityDocument(source);
        }
    };
    App* app = TestAppNew();
    auto view = EntityNew<View>(app);
    View* self = view.Get(app);
    Window* win = TestWindowOpen(app, view, 240, 140);
    auto checkFlags = [&](bool text, bool selection) {
        const auto* node =
            RoleNode(win->accessibility, AccessibilityRole::Document);
        utassert(node && node->documentTextChanged == text &&
                 node->documentSelectionChanged == selection);
        utassert(self->doc.reads == 0);
    };
    checkFlags(false, false);
    self->textRevision++;
    TestDraw(win);
    checkFlags(true, false);
    self->selectionRevision++;
    TestDraw(win);
    checkFlags(false, true);
    TestDraw(win);
    checkFlags(false, false);
    self->textRevision++;
    self->selectionRevision++;
    TestDraw(win);
    checkFlags(true, true);
    self->hasSource = false;
    TestDraw(win);
    self->hasSource = true;
    self->textRevision++;
    TestDraw(win);
    checkFlags(false, false);
    TestAppFree(app);
}

// Local, no Rust counterpart: a document's pages are parts enumerated on
// demand, not elements collected each frame.
struct PagedDocument {
    Str pages[3] = {StrL("one"), StrL("two"), StrL("three")};
    Str text = StrL("one\ntwo\nthree");
    int starts[3] = {0, 4, 8};
    int partReads = 0;
};

static Str PagedDocumentText(void* data) {
    return ((PagedDocument*)data)->text;
}

static int PagedDocumentPartCount(void*) {
    return 3;
}

static Str PagedDocumentPartName(void*, int part) {
    static const Str kNames[3] = {StrL("Page 1"), StrL("Page 2"),
                                  StrL("Page 3")};
    return kNames[part];
}

static Str PagedDocumentPartText(void* data, int part) {
    auto* doc = (PagedDocument*)data;
    doc->partReads++;
    return doc->pages[part];
}

static bool PagedDocumentPartBounds(void*, int part, Bounds* out) {
    *out = {10, 10 + 100.f * (float)part, 80, 90};
    return true;
}

static bool PagedDocumentPartRange(void* data, int part, int* start, int* end) {
    auto* doc = (PagedDocument*)data;
    *start = doc->starts[part];
    *end = *start + len(doc->pages[part]);
    return true;
}

static void ADocumentSourceEnumeratesItsPartsOnDemand() {
    AccessibilityFrame f = NewAccessibilityFrame();
    PagedDocument doc;
    AccessibilityDocumentSource source;
    source.text = &PagedDocumentText;
    source.data = &doc;
    source.partCount = &PagedDocumentPartCount;
    source.partName = &PagedDocumentPartName;
    source.partText = &PagedDocumentPartText;
    source.partBounds = &PagedDocumentPartBounds;
    source.partRange = &PagedDocumentPartRange;
    El* overlay =
        Div(f.arena)->Role(AccessibilityRole::Button)->AriaLabel(StrL("x"));
    El* e = Div(f.arena)
                ->AriaLabel(StrL("doc.pdf"))
                ->AccessibilityDocument(source)
                ->Child(overlay);
    AccessibilityCollect(e, &f.win->accessibility);
    utassert(len(f.win->accessibility) == 2);
    AccessibilityNode* node = &f.win->accessibility[0];
    utassert(node->info.role == AccessibilityRole::Document);
    // the parts are not nodes and their text is not read until asked
    utassert(doc.partReads == 0);
    utassert(WindowAccessibilityPartCount(*node) == 3);
    utassert(StrEq(WindowAccessibilityPartName(*node, 1), StrL("Page 2")));
    utassert(!WindowAccessibilityPartName(*node, 3).s);
    utassert(StrEq(WindowAccessibilityPartText(*node, 2), StrL("three")));
    utassert(doc.partReads == 1);
    Bounds b;
    utassert(WindowAccessibilityPartBounds(*node, 1, &b) && b.y == 110);
    Selection range;
    utassert(WindowAccessibilityPartRange(*node, 1, &range));
    utassert(range.start == 4 && range.end == 7);
    // the document covers its pages; the overlay is off them
    node->bounds = {0, 0, 100, 400};
    f.win->accessibility[1].bounds = {90, 390, 5, 5};
#if GPUI_OS_WINDOWS
    utassert(AccessibilityWinPartsSmokeTest(f.win, node->id));
#endif
#if GPUI_OS_LINUX
    utassert(AccessibilityLinuxPartsSmokeTest(f.win, node->id));
#endif
#if GPUI_OS_MAC
    utassert(AccessibilityMacPartsSmokeTest(f.win, node->id));
#endif
    FreeAccessibilityFrame(&f);
}

// crates/kit/tests/integration/live_region.rs
static void LiveRegionAnnouncesChangesAndKeepsTheSameNodeIdentity() {
    struct Host {
        bool show = true;
        bool sibling = false;
        Str id = StrL("status");
        Str text = StrL("Saved 3 files");
        int announcements = 0;
        uint32_t announcedNode = 0;
        AccessibilityLive priority = AccessibilityLive::Off;
        char announcedText[64] = {};

        static void OnAnnouncement(Host* self, Ctx*,
                                   const AccessibilityAnnouncement* event) {
            self->announcements++;
            self->announcedNode = event->nodeId;
            self->priority = event->priority;
            StrCopyCapped(self->announcedText, dimofi(self->announcedText),
                          event->text);
        }

        static El* Render(Host* self, Ctx* cx) {
            El* root = Div(cx->a);
            if (self->sibling) {
                root->Child(Div(cx->a)->Role(AccessibilityRole::Heading));
            }
            if (self->show) {
                root->Child(component::LiveRegion::New(cx, self->id, self->text)
                                ->Assertive()
                                ->IntoEl());
            }
            return root;
        }
    };
    App* app = TestAppNew();
    auto view = EntityNew<Host>(app);
    Host* host = view.Get(app);
    Window* win = TestWindowOpen(app, view, 240, 140);
    utassert(len(win->accessibility) == 1);
    const auto status = [&]() -> const AccessibilityNode& {
        return win->accessibility[len(win->accessibility) - 1];
    };
    utassert(status().info.role == AccessibilityRole::Status);
    utassert(status().info.live == AccessibilityLive::Assertive);
    utassert(StrEq(status().info.label, host->text));
    utassert(StrEq(status().info.value, host->text));
    utassert(status().liveChanged && !win->focusId);
    uint32_t path = status().elementPath;
    uint32_t id = status().id;
    Listener announce = ListenTo(view, &Host::OnAnnouncement);
    WindowOnAccessibilityAnnouncement(win, announce);
    TestDraw(win);
    utassert(host->announcements == 1 && host->announcedNode == id);
    utassert(host->priority == AccessibilityLive::Assertive);
    utassert(StrEq(Str(host->announcedText), host->text));
    // Reinstalling the same listener and moving siblings are silent.
    WindowOnAccessibilityAnnouncement(win, announce);
    host->sibling = true;
    TestDraw(win);
    utassert(len(win->accessibility) == 2 && !status().liveChanged);
    utassert(status().elementPath == path && status().id == id);
    utassert(host->announcements == 1);
    host->text = StrL("Could not save");
    TestDraw(win);
    utassert(status().liveChanged);
    utassert(host->announcements == 2 &&
             StrEq(Str(host->announcedText), host->text));
    host->text = {};
    TestDraw(win);
    utassert(!status().liveChanged && len(status().info.label) == 0 &&
             len(status().info.value) == 0);
    utassert(host->announcements == 2);
    host->text = StrL("Could not save");
    TestDraw(win);
    utassert(status().liveChanged);
    utassert(host->announcements == 3);
    host->id = StrL("new-status");
    TestDraw(win);
    utassert(status().elementPath != path && status().id != id &&
             status().liveChanged);
    utassert(host->announcements == 4 && host->announcedNode == status().id);
    host->show = false;
    TestDraw(win);
    utassert(len(win->accessibility) == 1);
    host->show = true;
    TestDraw(win);
    utassert(status().liveChanged && !win->focusId);
    utassert(host->announcements == 5);
    WindowOnAccessibilityAnnouncement(win, {});
    host->text = StrL("Saved again");
    TestDraw(win);
    utassert(host->announcements == 5);
    TestAppFree(app);
}

static void RetainedAccessibilityActionsFollowNamedControls() {
    struct Host {
        bool showTarget = true;
        bool insertSibling = false;
        int activated = 0;

        static void Activate(Host* self, Ctx*, const ClickEvent*,
                             int64_t which) {
            self->activated = (int)which;
        }

        static El* Control(Ctx* cx, Str id, Str label, int which) {
            return Div(cx->a)
                ->PathClick(id)
                ->Role(AccessibilityRole::Button)
                ->OnAccessibilityDefault(Listen(cx, &Activate, which))
                ->Child(TextEl(cx->a, label)->Role(AccessibilityRole::Label));
        }

        static El* Render(Host* self, Ctx* cx) {
            El* root = Div(cx->a)->SizeFull();
            if (self->insertSibling) {
                root->Child(Control(cx, StrL("other"), StrL("Other"), 2));
            }
            if (self->showTarget) {
                root->Child(Control(cx, StrL("target"), StrL("Target"), 1));
            }
            return root;
        }
    };
    App* app = TestAppNew();
    auto entity = EntityNew<Host>(app);
    auto* host = entity.Get(app);
    Window* win = TestWindowOpen(app, entity, 240, 140);
    utassert(len(win->accessibility) == 2);
    uint32_t target = win->accessibility[0].id;
    uint32_t label = win->accessibility[1].id;

    host->insertSibling = true;
    TestDraw(win);
    int index = WindowAccessibilityNodeIndex(win, target);
    const auto* child = WindowAccessibilityNode(win, label);
    utassert(index == 2 && child && child->parent == index);
    utassert(
        WindowAccessibilityPerform(win, target, AccessibilityAction::Default));
    utassert(host->activated == 1);
#if GPUI_OS_WINDOWS
    utassert(AccessibilityWinSmokeTest(win, target));
#endif

    host->showTarget = false;
    TestDraw(win);
    utassert(!WindowAccessibilityNode(win, target));
    utassert(!WindowAccessibilityNode(win, label));
    utassert(
        !WindowAccessibilityPerform(win, target, AccessibilityAction::Default));
    utassert(host->activated == 1);

    host->showTarget = true;
    TestDraw(win);
    utassert(WindowAccessibilityNodeIndex(win, target) == -1);
    utassert(win->accessibility[2].id != target);
    TestAppFree(app);
}

#if GPUI_OS_LINUX
static void GeometryOnlyChangesRefreshLinuxAccessibility() {
    struct Host {
        float top = 12;
        static El* Render(Host* self, Ctx* cx) {
            return Div(cx->a)->SizeFull()->PadT(self->top)->Child(
                Div(cx->a)->W(70)->H(30)->Role(AccessibilityRole::Button));
        }
    };
    App* app = TestAppNew();
    auto view = EntityNew<Host>(app);
    Window* win = TestWindowOpen(app, view, 240, 140);
    uint64_t original = win->accessibilityHash;
    utassert(len(win->accessibility) == 1 && win->accessibility[0]
                                                     .bounds.y == 12);
    view.Get(app)->top = 30;
    TestDraw(win);
    utassert(len(win->accessibility) == 1 && win->accessibility[0]
                                                     .bounds.y == 30);
    uint64_t moved = win->accessibilityHash;
    utassert(original != moved);
    TestDraw(win);
    utassert(win->accessibilityHash == moved);
    TestAppFree(app);
}
#endif

// gpui-pre window/a11y.rs active-descendant focus tests.
static void ActiveDescendantFollowsItsFocusedAncestor() {
    struct Host {
        FocusHandle grid;
        FocusHandle outside;
        bool next = false;
        static El* Render(Host* self, Ctx* cx) {
            auto* row = Div(cx->a)
                            ->Role(AccessibilityRole::Row)
                            ->Child(Div(cx->a)
                                        ->Role(AccessibilityRole::GridCell)
                                        ->AriaActiveDescendant(!self->next))
                            ->Child(Div(cx->a)
                                        ->Role(AccessibilityRole::GridCell)
                                        ->AriaActiveDescendant(self->next));
            return Div(cx->a)
                ->Child(Div(cx->a)
                            ->Role(AccessibilityRole::Grid)
                            ->TrackFocus(self->grid)
                            ->Child(row))
                ->Child(Div(cx->a)
                            ->Role(AccessibilityRole::Button)
                            ->TrackFocus(self->outside));
        }
    };
    App* app = TestAppNew();
    auto view = EntityNew<Host>(app);
    Host* host = view.Get(app);
    host->grid = FocusHandleNew(app);
    host->outside = FocusHandleNew(app);
    Window* win = TestWindowOpen(app, view, 240, 140);
    utassert(WindowAccessibilityFocusIndex(win) == -1);
    WindowSetFocusId(win, host->grid.id);
    utassert(WindowAccessibilityFocusIndex(win) == 2);
    uint64_t original = win->accessibilityHash;
    host->next = true;
    TestDraw(win);
    utassert(win->accessibilityHash != original);
    utassert(WindowAccessibilityFocusIndex(win) == 3);
    utassert(win->focusId == host->grid.id);
    WindowSetFocusId(win, host->outside.id);
    utassert(WindowAccessibilityFocusIndex(win) == 4);
    TestAppFree(app);
}

struct SnapshotFrame {
    FocusHandle focus;
    static El* Render(SnapshotFrame* self, Ctx* cx) {
        El* frame = Div(cx->a)
                        ->W(80)
                        ->H(20)
                        ->Role(AccessibilityRole::Group)
                        ->AccessibilityId(StrL("frame"));
        return Div(cx->a)->FlexCol()->Child(frame)->Child(
            Div(cx->a)
                ->W(30)
                ->H(16)
                ->Role(AccessibilityRole::Button)
                ->TrackFocus(self->focus)
                ->AccessibilityId(StrL("late-focus")));
    }
};

// crates/base/src/test_support.rs:
// an_unpainted_semantic_owner_is_an_error_for_try_find_all.
static void AMissingSemanticOwnerIsReportedWithoutPanicking() {
    App* app = TestAppNew();
    BaseInit(app);
    auto view = EntityNew<SnapshotFrame>(app);
    view.Get(app)->focus = FocusHandleNew(app);
    Window* win = TestWindowOpen(app, view, 400, 200);
    Vec<TestElementSnapshot> matches;
    StrBuilder error;
    utassert(!TestTryFindAll(win, StrL("frame"), &matches, &error,
                             StrL("never-painted")));
    utassert(len(matches) == 0 &&
             StrContains(Str(error.els, len(error)), StrL("was not observed")));
    error.Reset();
    utassert(TestTryFindAll(win, StrL("frame"), &matches, &error,
                            StrL("late-focus")));
    utassert(len(matches) == 1);
    if (len(matches) == 1) {
        const TestElementSnapshot& frame = matches[0];
        bool observed, focused;
        utassert(frame.target->bounds.w == 80 && frame.semantic->bounds
                                                         .w == 30);
        utassert(frame.TryFocused(win, &observed, &focused, &error) &&
                 observed && !focused);
        FocusHandleFocus(win, view.Get(app)->focus);
        utassert(frame.TryFocused(win, &observed, &focused, &error) && focused);

        // The native projector only advertises Focus after reading the
        // complete element. Probe an inconsistent snapshot directly to
        // exercise the missed-binding diagnosis from kit integration/window.rs.
        AccessibilityNode missing = *frame.semantic;
        missing.focusId = 0;
        TestElementSnapshot bad = {frame.target, &missing};
        error.Reset();
        utassert(!bad.TryFocused(win, &observed, &focused, &error));
        utassert(StrContains(Str(error.els, len(error)),
                             StrL("focus binding was not observed")));
    }
    TestAppFree(app);
}

struct AlertCloseView {
    int calls = 0;

    static void Close(AlertCloseView* self, Ctx*, const ClickEvent*) {
        self->calls++;
    }

    static El* Render(AlertCloseView*, Ctx* cx) {
        return component::Alert::Info(
                   cx, StrL("alert"),
                   StrL("Maintenance starts Friday at 22:00 UTC."))
            ->Title(StrL("Scheduled maintenance"))
            ->OnClose(Listen(cx, &Close))
            ->IntoEl();
    }
};

struct AlertPlainView {
    static El* Render(AlertPlainView*, Ctx* cx) {
        return component::Alert::Info(
                   cx, StrL("alert"),
                   StrL("Maintenance starts Friday at 22:00 UTC."))
            ->Title(StrL("Scheduled maintenance"))
            ->IntoEl();
    }
};

// alert_a11y.rs alert_title_and_plain_message_reach_assistive_technology.
static void AlertTitleAndPlainMessageReachAssistiveTechnology() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<AlertPlainView>(app);
    Window* win = TestWindowOpen(app, entity, 400, 200);
    bool title = false;
    bool message = false;
    for (const AccessibilityNode& node : win->accessibility) {
        title = title || StrEq(node.info.value, StrL("Scheduled maintenance"));
        message =
            message || StrEq(node.info.value,
                             StrL("Maintenance starts Friday at 22:00 UTC."));
    }
    utassert(title && message);
    TestAppFree(app);
}

// alert.rs the_close_control_is_a_named_keyboard_button.
static void AlertCloseIsANamedKeyboardButton() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<AlertCloseView>(app);
    Window* win = TestWindowOpen(app, entity, 400, 200);
    const auto* close =
        RoleNode(win->accessibility, AccessibilityRole::Button, 0);
    utassert(close && StrEq(close->info.label, StrL("Close")));
    TestSimulateKeystrokes(win, "tab");
    utassert(WindowFocused(win).IsValid());
    TestSimulateKeystrokes(win, "enter");
    WindowKeyUp(win, KeyReturn, false, false, false, false, false);
    TestSimulateKeystrokes(win, "space");
    WindowKeyUp(win, KeySpace, false, false, false, false, false);
    utassert(entity.Get(app)->calls == 2);
    TestAppFree(app);
}

struct RatingKeyboardView {
    bool disabled = false;
    int calls = 0;
    int values[2] = {};
    El* firstStar = nullptr;

    static void Rate(RatingKeyboardView* self, Ctx*, const ClickEvent*,
                     int64_t value) {
        if (self->calls < 2) self->values[self->calls] = (int)value;
        self->calls++;
    }

    static El* Render(RatingKeyboardView* self, Ctx* cx) {
        El* rating = component::Rating::New(cx, StrL("rating"))
                         ->Max(3)
                         ->Value(0)
                         ->Disabled(self->disabled)
                         ->OnClick(Listen(cx, &Rate))
                         ->IntoEl();
        self->firstStar = rating->first;
        return rating;
    }
};

// rating.rs every_star_is_a_named_button,
// enter_and_space_select_the_focused_star and
// a_disabled_rating_is_not_keyboard_reachable.
static void RatingStarsAreNamedKeyboardButtons() {
    Str language = component::LocaleNow();
    component::LocaleSet(StrL("en"));
    for (bool disabled : {false, true}) {
        App* app = TestAppNew();
        component::Init(app);
        component::LocaleSet(StrL("en"));
        auto entity = EntityNew<RatingKeyboardView>(app);
        auto* view = entity.Get(app);
        view->disabled = disabled;
        Window* win = TestWindowOpen(app, entity, 400, 200);
        for (int i = 0; i < 3; i++) {
            const auto* star =
                RoleNode(win->accessibility, AccessibilityRole::Button, i);
            utassert(star &&
                     StrEq(star->info.label, fmt("Rate %d out of 3", i + 1)));
            utassert(star && !StrContains(star->info.label, StrL("{")));
            utassert(star && bool(star->info.disabled) == disabled);
        }
        Bounds firstBounds = view->firstStar->Bounds();
        utassert(view->firstStar->style.shadowCount == 0);
        TestSimulateKeystrokes(win, "tab");
        TestDraw(win);
        utassert(WindowFocused(win).IsValid() == !disabled);
        const Style& style = view->firstStar->style;
        utassert(style.shadowCount == (disabled ? 0 : 1));
        if (style.shadowCount == 1) {
            utassertnear(style.shadows[0].spread, 2);
            utassertnear(style.shadows[0].blur, 0);
        }
        Bounds focusedBounds = view->firstStar->Bounds();
        utassertnear(focusedBounds.w, firstBounds.w);
        utassertnear(focusedBounds.h, firstBounds.h);
        TestSimulateKeystrokes(win, "enter");
        WindowKeyUp(win, KeyReturn, false, false, false, false, false);
        TestDraw(win);
        TestSimulateKeystrokes(win, "space");
        WindowKeyUp(win, KeySpace, false, false, false, false, false);
        utassert(view->calls == (disabled ? 0 : 2));
        if (!disabled) utassert(view->values[0] == 1 && view->values[1] == 0);
        TestAppFree(app);
    }
    component::LocaleSet(language);
}

// rating.rs value_and_max_apply_in_either_order.
static void RatingValueAndMaxApplyInEitherOrder() {
    struct Ratings {
        static El* Render(Ratings*, Ctx* cx) {
            using component::Rating;
            return Div(cx->a)
                ->Child(Rating::New(cx, StrL("value-first"))
                            ->Value(7)
                            ->Max(10)
                            ->IntoEl())
                ->Child(Rating::New(cx, StrL("max-first"))
                            ->Max(10)
                            ->Value(7)
                            ->IntoEl())
                ->Child(Rating::New(cx, StrL("above-max"))
                            ->Value(7)
                            ->Max(3)
                            ->IntoEl());
        }
    };
    Str language = component::LocaleNow();
    App* app = TestAppNew();
    component::Init(app);
    component::LocaleSet(StrL("en"));
    Window* win = TestWindowOpen(app, EntityNew<Ratings>(app), 800, 200);
    auto filled = [&](int max) {
        int count = 0;
        for (const AccessibilityNode& node : win->accessibility) {
            if (node.info.role != AccessibilityRole::Button ||
                node.info.toggled != AccessibilityToggled::True) {
                continue;
            }
            for (int ix = 1; ix <= max; ix++) {
                if (StrEq(node.info.label, fmt("Rate %d out of %d", ix, max)))
                    count++;
            }
        }
        return count;
    };
    utassert(filled(10) == 14); // 7 stars of 10 in each order
    utassert(filled(3) == 3);   // a value above max shows as max
    TestAppFree(app);
    component::LocaleSet(language);
}

struct RatingFormView {
    int value = 0;
    bool disabled = false;
    bool claimsKeys = false;
    int picks[16] = {};
    int pickCount = 0;
    int unhandled = 0;
    int lastUnhandledVk = 0;
    FocusHandle before = {};
    FocusHandle after = {};
    Window* win = nullptr;

    static void Pick(RatingFormView* self, Ctx*, const ClickEvent*,
                     int64_t value) {
        if (self->pickCount < 16) self->picks[self->pickCount++] = (int)value;
        self->value = (int)value;
    }

    static void Claim(RatingFormView* self, Ctx* cx, const KeyEvent*) {
        if (self->claimsKeys) WindowPreventDefault(cx);
    }

    static void Unhandled(RatingFormView* self, Ctx*, const KeyEvent* ev) {
        if (!ev) return;
        self->unhandled++;
        self->lastUnhandledVk = ev->vk;
    }

    static El* Render(RatingFormView* self, Ctx* cx) {
        return Div(cx->a)
            ->CaptureKeyDown(Listen(cx, &Claim))
            ->OnKeyDown(Listen(cx, &Unhandled))
            ->Child(component::Rating::New(cx, StrL("rating"))
                        ->Value(self->value)
                        ->Disabled(self->disabled)
                        ->OnClick(Listen(cx, &Pick))
                        ->IntoEl())
            ->Child(Div(cx->a)
                        ->W(10)
                        ->H(10)
                        ->TrackFocus(self->before)
                        ->TabIndex(-1)
                        ->TabStop(true))
            ->Child(Div(cx->a)
                        ->W(10)
                        ->H(10)
                        ->TrackFocus(self->after)
                        ->TabIndex(1)
                        ->TabStop(true));
    }
};

struct RatingForm {
    App* app = nullptr;
    Window* win = nullptr;
    RatingFormView* view = nullptr;

    void Open(int value) {
        app = TestAppNew();
        component::Init(app);
        auto entity = EntityNew<RatingFormView>(app);
        view = entity.Get(app);
        view->value = value;
        view->before = FocusHandleNew(app);
        view->after = FocusHandleNew(app);
        win = TestWindowOpen(app, entity, 400, 200);
        view->win = win;
        TestFocus(win, view->before);
        TestDraw(win);
    }

    void Draw() { TestDraw(win); }

    void Tab() {
        // Rust's fixture calls window.focus_next, so Tab is not a key the
        // parent hears.
        FocusNext(win, 0, false);
        Draw();
    }

    void ShiftTab() {
        FocusNext(win, 0, true);
        Draw();
    }

    void Press(const char* key) {
        TestSimulateKeystrokes(win, key);
        Draw();
    }

    void Click(int star) {
        const AccessibilityNode* node = nullptr;
        for (const AccessibilityNode& item : win->accessibility) {
            if (item.info.role == AccessibilityRole::Button &&
                StrEq(item.info.label, fmt("Rate %d out of 5", star))) {
                node = &item;
                break;
            }
        }
        utassert(node != nullptr);
        if (!node) return;
        TestSimulateClick(win, {node->bounds.x + node->bounds.w / 2,
                                node->bounds.y + node->bounds.h / 2});
        Draw();
    }

    int FocusedStar() const {
        for (int ix = 1; ix <= 5; ix++) {
            for (const AccessibilityNode& node : win->accessibility) {
                if (node.info.role == AccessibilityRole::Button &&
                    node.focusId && node.focusId == win->focusId &&
                    StrEq(node.info.label, fmt("Rate %d out of 5", ix))) {
                    return ix;
                }
            }
        }
        return 0;
    }

    void Close() { TestAppFree(app); }
};

// rating.rs the_rating_is_one_tab_stop_on_the_star_of_its_value.
static void TheRatingIsOneTabStopOnTheStarOfItsValue() {
    Str language = component::LocaleNow();
    component::LocaleSet(StrL("en"));
    RatingForm f;
    f.Open(3);
    f.Tab();
    utassert(f.FocusedStar() == 3);
    f.Tab();
    utassert(FocusHandleIsFocused(f.win, f.view->after));
    f.ShiftTab();
    utassert(f.FocusedStar() == 3);
    f.ShiftTab();
    utassert(FocusHandleIsFocused(f.win, f.view->before));

    f.view->value = 5;
    f.Draw();
    f.Tab();
    utassert(f.FocusedStar() == 5);
    f.ShiftTab();
    f.view->value = 0;
    f.Draw();
    f.Tab();
    utassert(f.FocusedStar() == 1);
    utassert(f.view->pickCount == 0);
    f.Close();
    component::LocaleSet(language);
}

// rating.rs arrows_change_the_value_by_one_and_stop_at_both_ends.
static void ArrowsChangeTheValueByOneAndStopAtBothEnds() {
    Str language = component::LocaleNow();
    component::LocaleSet(StrL("en"));
    RatingForm f;
    f.Open(3);
    f.Tab();
    const struct {
        const char* key;
        int value;
        int star;
    } up[] = {{"right", 4, 4}, {"up", 5, 5}, {"right", 5, 5}, {"up", 5, 5}};
    for (const auto& step : up) {
        f.Press(step.key);
        utassert(f.view->value == step.value && f.FocusedStar() == step.star);
    }
    utassert(f.view->pickCount == 2 && f.view->picks[0] == 4 &&
             f.view->picks[1] == 5);
    f.view->pickCount = 0;
    const struct {
        const char* key;
        int value;
        int star;
    } down[] = {{"left", 4, 4}, {"down", 3, 3}, {"left", 2, 2}, {"down", 1, 1},
                {"left", 0, 1}, {"left", 0, 1}, {"down", 0, 1}};
    for (const auto& step : down) {
        f.Press(step.key);
        utassert(f.view->value == step.value && f.FocusedStar() == step.star);
    }
    utassert(f.view->pickCount == 5 && f.view->picks[0] == 4 &&
             f.view->picks[4] == 0);
    f.Press("right");
    utassert(f.view->value == 1 && f.FocusedStar() == 1);
    f.Tab();
    utassert(FocusHandleIsFocused(f.win, f.view->after));
    f.Close();
    component::LocaleSet(language);
}

// rating.rs home_and_end_go_to_the_lowest_and_highest_value.
static void HomeAndEndGoToTheLowestAndHighestValue() {
    RatingForm f;
    f.Open(3);
    f.Tab();
    f.Press("end");
    utassert(f.view->value == 5 && f.FocusedStar() == 5);
    f.Press("end");
    f.Press("home");
    utassert(f.view->value == 0 && f.FocusedStar() == 1);
    f.Press("home");
    utassert(f.view->pickCount == 2 && f.view->picks[0] == 5 &&
             f.view->picks[1] == 0);
    f.Close();
}

// rating.rs left_and_right_swap_in_a_right_to_left_layout.
static void LeftAndRightSwapInARightToLeftLayout() {
    RatingForm f;
    f.Open(3);
    LayoutDirectionSetGlobal(f.app, LayoutDirection::Rtl);
    f.Draw();
    f.Tab();
    f.Press("left");
    utassert(f.view->value == 4 && f.FocusedStar() == 4);
    f.Press("right");
    utassert(f.view->value == 3 && f.FocusedStar() == 3);
    f.Press("up");
    utassert(f.view->value == 4 && f.FocusedStar() == 4);
    f.Press("down");
    utassert(f.view->value == 3 && f.FocusedStar() == 3);
    f.Close();
}

// rating.rs keys_with_modifiers_are_left_to_the_application.
static void KeysWithModifiersAreLeftToTheApplication() {
    RatingForm f;
    f.Open(3);
    f.Tab();
    f.Press("right");
    f.Press("home");
    utassert(f.view->pickCount == 2 && f.view->picks[0] == 4 &&
             f.view->picks[1] == 0);
    utassert(f.view->unhandled == 0);
    f.Press("ctrl-right");
    f.Press("alt-up");
    f.Press("shift-end");
    f.Press("cmd-right");
    utassert(f.view->value == 0 && f.FocusedStar() == 1);
    utassert(f.view->pickCount == 2);
    utassert(f.view->unhandled == 4);
    f.Close();
}

// rating.rs arrows_continue_from_a_click_and_from_enter.
static void ArrowsContinueFromAClickAndFromEnter() {
    Str language = component::LocaleNow();
    component::LocaleSet(StrL("en"));
    RatingForm f;
    f.Open(1);
    f.Click(4);
    utassert(f.view->value == 4 && f.FocusedStar() == 4);
    f.Press("right");
    utassert(f.view->value == 5 && f.FocusedStar() == 5);
    f.Click(3);
    utassert(f.view->value == 2 && f.FocusedStar() == 3);
    f.Press("right");
    utassert(f.view->value == 3 && f.FocusedStar() == 3);
    f.Press("enter");
    WindowKeyUp(f.win, KeyReturn, false, false, false, false, false);
    f.Draw();
    utassert(f.view->value == 2 && f.FocusedStar() == 3);
    f.Press("left");
    utassert(f.view->value == 1 && f.FocusedStar() == 1);
    f.Press("space");
    WindowKeyUp(f.win, KeySpace, false, false, false, false, false);
    f.Draw();
    utassert(f.view->value == 0 && f.FocusedStar() == 1);
    f.Click(5);
    f.Click(5);
    utassert(f.view->value == 4 && f.FocusedStar() == 5);
    f.ShiftTab();
    utassert(FocusHandleIsFocused(f.win, f.view->before));
    f.Close();
    component::LocaleSet(language);
}

// rating.rs a_key_a_parent_already_handled_does_not_change_the_value.
static void AKeyAParentAlreadyHandledDoesNotChangeTheValue() {
    RatingForm f;
    f.Open(3);
    f.Tab();
    f.view->claimsKeys = true;
    f.Draw();
    f.Press("left");
    utassert(f.view->value == 3 && f.FocusedStar() == 3);
    utassert(f.view->pickCount == 0);
    f.Close();
}

// rating.rs a_disabled_rating_is_no_tab_stop_until_it_is_enabled.
static void ADisabledRatingIsNoTabStopUntilItIsEnabled() {
    RatingForm f;
    f.Open(3);
    f.view->disabled = true;
    f.Draw();
    f.Tab();
    utassert(FocusHandleIsFocused(f.win, f.view->after));
    f.view->disabled = false;
    f.Draw();
    f.ShiftTab();
    utassert(f.FocusedStar() == 3);
    f.Close();
}

// rating.rs focus_returns_to_its_star_when_the_rating_is_enabled_again.
static void FocusReturnsToItsStarWhenTheRatingIsEnabledAgain() {
    Str language = component::LocaleNow();
    component::LocaleSet(StrL("en"));
    RatingForm f;
    f.Open(3);
    f.Click(3);
    utassert(f.view->value == 2 && f.FocusedStar() == 3);
    f.view->disabled = true;
    f.Draw();
    f.view->disabled = false;
    f.Draw();
    utassert(f.view->value == 2 && f.FocusedStar() == 3);
    f.Press("enter");
    WindowKeyUp(f.win, KeyReturn, false, false, false, false, false);
    f.Draw();
    utassert(f.view->value == 3 && f.FocusedStar() == 3);
    f.Close();
    component::LocaleSet(language);
}

struct RatingShrinkView {
    int max = 5;
    static El* Render(RatingShrinkView* self, Ctx* cx) {
        return component::Rating::New(cx, StrL("rating"))
            ->Max(self->max)
            ->IntoEl();
    }
};

// rating.rs a_rating_stays_reachable_when_max_drops_below_its_value.
static void ARatingStaysReachableWhenMaxDropsBelowItsValue() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<RatingShrinkView>(app);
    Window* win = TestWindowOpen(app, entity, 400, 200);
    TestSimulateKeystrokes(win, "tab");
    TestDraw(win);
    TestSimulateKeystrokes(win, "end");
    TestDraw(win);
    entity.Get(app)->max = 3;
    win->focusId = 0;
    TestDraw(win);
    TestSimulateKeystrokes(win, "tab");
    utassert(WindowFocused(win).IsValid());
    TestAppFree(app);
}

// rating.rs every_star_reports_whether_it_is_part_of_the_rating.
static void EveryStarReportsWhetherItIsPartOfTheRating() {
    Str language = component::LocaleNow();
    component::LocaleSet(StrL("en"));
    App* app = TestAppNew();
    component::Init(app);
    component::LocaleSet(StrL("en"));
    auto entity = EntityNew<RatingKeyboardView>(app);
    Window* win = TestWindowOpen(app, entity, 400, 200);
    for (int i = 0; i < 3; i++) {
        const auto* star =
            RoleNode(win->accessibility, AccessibilityRole::Button, i);
        utassert(star && star->info.toggled == AccessibilityToggled::False);
        utassert(star && star->info.hasSelected && star->info.selected == 0);
    }
    TestSimulateKeystrokes(win, "tab enter");
    WindowKeyUp(win, KeyReturn, false, false, false, false, false);
    TestDraw(win);
    for (int i = 0; i < 3; i++) {
        const auto* star =
            RoleNode(win->accessibility, AccessibilityRole::Button, i);
        bool on = i == 0;
        utassert(star &&
                 star->info.toggled == (on ? AccessibilityToggled::True
                                           : AccessibilityToggled::False));
        utassert(star && star->info.hasSelected &&
                 (star->info.selected != 0) == on);
    }
    TestAppFree(app);
    component::LocaleSet(language);
}

void TestAccessibility() {
    AMissingSemanticOwnerIsReportedWithoutPanicking();
    TextViewPublishesItsRenderedBodyToAccessibility();
    ButtonExposesOptionalDisclosureState();
    AMixedCheckboxUsesTheDashAndRequestsChecked();
    UncheckedControlsUseTheMutedForegroundBorder();
    StepperItemExposesItsDisabledState();
    AStepTriggerIsAButtonThatReportsItsDisabledState();
    StepperReportsAListWithPositionAndSetSizeOnEachItem();
    StepperTriggersAreFocusableAndKeyboardAccessible();
    TestSuite("accessibility");
#if GPUI_OS_WINDOWS
    utassert(AccessibilityWinAriaSmokeTest());
    utassert(AccessibilityWinPropertyChangesSmokeTest());
    utassert(AccessibilityWinFocusChangesSmokeTest());
    utassert(AccessibilityWinTextChangesSmokeTest());
    utassert(AccessibilityWinSelectionEventsSmokeTest());
    utassert(AccessibilityWinSelectionItemActionsSmokeTest());
    utassert(AccessibilityWinSelectionContainerSmokeTest());
    utassert(AccessibilityWinDialogEventsSmokeTest());
#endif
#if GPUI_OS_MAC
    utassert(AccessibilityMacSelectionSmokeTest());
#endif
    TheTreeSkipsVisualBoxesButKeepsSemanticParents();
    StyledButtonsCanReplaceTheirVisibleAccessibleName();
    LabelsExposeTheirTextToAssistiveTechnology();
    ContentTypeLabelsAreAccessible();
    ShellLabelsAreAccessible();
    AnExplicitAccessibilityLabelReplacesTheVisibleOne();
    ClipboardReportsDefaultAndExplicitAccessibilityNames();
    ClipboardUsesItsVisibleLabelAsTheAccessibleName();
    ExplicitOnlyNamesReachTheAnnouncedControl();
    NonFiniteProgressValuesClampToTheRange();
    ExplicitAriaFieldsSurviveCollection();
    ADisabledControlMarksItsNodeDisabled();
    ABreadcrumbIsANavigationLandmark();
    SiblingBreadcrumbsKeepTheirAccessibilityNodes();
    ADisabledBreadcrumbItemMarksItsNodeDisabled();
    ABreadcrumbItemExposesItsLabel();
    AlertTitleAndPlainMessageReachAssistiveTechnology();
    AlertCloseIsANamedKeyboardButton();
    RatingStarsAreNamedKeyboardButtons();
    EveryStarReportsWhetherItIsPartOfTheRating();
    RatingValueAndMaxApplyInEitherOrder();
    TheRatingIsOneTabStopOnTheStarOfItsValue();
    ArrowsChangeTheValueByOneAndStopAtBothEnds();
    HomeAndEndGoToTheLowestAndHighestValue();
    LeftAndRightSwapInARightToLeftLayout();
    KeysWithModifiersAreLeftToTheApplication();
    ArrowsContinueFromAClickAndFromEnter();
    AKeyAParentAlreadyHandledDoesNotChangeTheValue();
    ADisabledRatingIsNoTabStopUntilItIsEnabled();
    FocusReturnsToItsStarWhenTheRatingIsEnabledAgain();
    ARatingStaysReachableWhenMaxDropsBelowItsValue();
    BaseControlsProjectTheirControlledState();
    TablesKeepCountsAndOneBasedIndices();
    SliderActionsUseTheSlidersOwnStep();
    SliderAccessibilityLabelsFollowTheExistingNodes();
    AccessibilityIdsLandOnTheLabelledNode();
    EditableTextOffersSetValueAndReadOnlyTextDoesNot();
#if GPUI_OS_LINUX
    utassert(AccessibilityLinuxEventSmokeTest());
    GeometryOnlyChangesRefreshLinuxAccessibility();
#endif
    SetValuePreservesExactEditorText();
    SelectionContainersExposeTheirSelectedItems();
    ExplicitSemanticListenersAreInvoked();
    ConditionalAndCompositeRolesMatchUpstream();
    ADisabledAccordionTriggerMarksItsNodeDisabled();
    AccordionPreservesDisabledItemsWhenTheGroupIsEnabled();
    AccordionHeadersUseKeyboardFocusStops();
    AccessibilityLabelNamesTheHeaderButton();
    AKeyboardFocusedHeaderPaintsItsWholeFocusRing();
    ASettledClosedPanelUnmountsItsContent();
    AClosedPanelWithReducedMotionIsNotInTabOrder();
    MaskToggleIsNamedForTheActionItTakes();
    MaskedInputIsAPasswordField();
    ClearButtonIsNamed();
    TheTreeOutlivesTheStringsItWasBuiltFrom();
    InputContentTypesAndSecretsProjectSafely();
    SingleLineRangesUseTheCurrentFrameGeometry();
    MultilineAccessibilityKeepsLineBreaksAndSelection();
    ALargeDocumentIsNavigableFromStartToEnd();
    ALongDocumentExposesOnlyTheCaretExcerpt();
    AnExcerptStartsOnAStep();
    AnAssistiveClientSetsTheCaretAndTheSelection();
    EachCharacterOfASingleLineIsWhereItIsLaidOut();
    ASelectionRequestIsCheckedAgainstTheLiveState();
    ACompositionKeepsItsCaret();
    ASelectionInAnExcerptCountsFromItsStart();
    APositionCountsInTheExcerptItWasGivenFor();
    InitialFoldsKeepTheirSharedLine();
    FoldedTextFollowsTheEditorRole();
    OverlappingFoldsHaveOneVisibleHeader();
    ASelectionCrossesAFoldInBothDirections();
    AnExcerptSkipsFoldedLines();
    EachViewOfAnInputSelectsByTheRunsItGave();
    OnlyAFieldWithRunsOffersTextSelection();
    ADocumentSourceIsReadOnDemand();
    DocumentRevisionsTrackTextAndSelectionWithoutReadingTheSource();
    ADocumentSourceEnumeratesItsPartsOnDemand();
    LiveRegionAnnouncesChangesAndKeepsTheSameNodeIdentity();
    RetainedAccessibilityActionsFollowNamedControls();
    ActiveDescendantFollowsItsFocusedAncestor();
}
