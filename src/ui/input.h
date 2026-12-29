#ifndef GPUI_UI_INPUT_H_
#define GPUI_UI_INPUT_H_
/* Themed input — crates/ui/src/input */

#include "ui/sizing.h"
#include "ui/button.h"
#include "ui/icon.h"
#include "base/input_tokens.h"
#include "base/input_editor.h"
#include "base/input_lsp.h"
#include "base/input_core.h"

namespace gpui {

struct ListState;

namespace component {

// input/mod.rs's no-tree-sitter projection. Tree-sitter is a standing
// dependency exclusion, and upstream publishes this zero-sized placeholder
// under the same cfg so callers can still name the type.
namespace input_syntax {
struct Tree {};
} // namespace input_syntax

// input/mod.rs re-exports Base's caret policy.
using CursorBlink = ::gpui::CursorBlink;
using gpui::CorrectSpelling;
using gpui::GutterColumn;
using gpui::InlayHintProvider;
using gpui::InputHit;
using gpui::InputHitArea;
using gpui::LineDecoration;
using gpui::LineDecorationCollection;
using gpui::LineDecorationProvider;
using gpui::Misspelling;
using gpui::Spacer;
using gpui::SpacerProvider;
using gpui::SpellChecker;

// Append the editor's built-in items to a custom context menu.
struct NativeMenu;
NativeMenu* DefaultContextMenu(
    NativeMenu* menu, const InputContextMenuCapabilities& capabilities);
// Append correction and learning actions to the menu passed into a field's
// ContextMenu builder. Use InputContextMenuMisspelling to obtain the word.
NativeMenu* SpellingContextMenu(NativeMenu* menu,
                                const Misspelling* misspelling);

// crates/ui/src/input/language_config.rs::init: text/json/python editing
// defaults. Unknown languages keep LanguageConfig::Default().
void InputLanguageInit(App* app);

// input/mod.rs re-exports InputEditsEvent with the other base input types,
// and GutterDecoration, GutterDecorationCollection,
// OverviewRulerDecoration, OverviewRulerDecorationCollection and
// OverviewRulerLane. create_gutter_decorations_collection,
// create_overview_ruler_decorations_collection, gutter_decorations_width,
// set_gutter_decorations_width, gutter_decorations,
// overview_ruler_decorations and overview_ruler_revision are the base
// editor methods those types call.

// input.rs set_native_touch_selection. The platform draws the handles and
// the edit menu of a focused input. A long press still selects a word.
void SetNativeTouchSelection(App* app, bool enabled);

enum class AnyInputKind : uint8_t {
    None,
    Input,
    Textarea,
    Editor,
    Otp
};

// state.rs AnyInputState. Rust's four Entity variants become a tag plus the
// port's retained state handles: the three text modes intentionally share
// InputState, while OTP keeps its own generational entity.
struct AnyInputState {
    AnyInputKind kind = AnyInputKind::None;
    InputState* text = nullptr;
    Entity<OtpState> otp = {};

    static AnyInputState From(InputState* state);
    static AnyInputState FromInput(InputState* state);
    static AnyInputState FromTextarea(InputState* state);
    static AnyInputState FromEditor(InputState* state);
    static AnyInputState FromOtp(Entity<OtpState> state);
    InputState* AsInput() const;
    InputState* AsTextarea() const;
    InputState* AsEditor() const;
    Entity<OtpState> AsOtp() const;
    Str Value(Arena* a, App* app) const;
    FocusHandle FocusHandleOf(const Window* window, App* app) const;
    bool operator==(const AnyInputState& other) const;
    bool operator!=(const AnyInputState& other) const {
        return !(*this == other);
    }
};

enum class InputAlign : uint8_t {
    Left,
    Center,
    Right,
    Start
};

// crates/ui/src/input/content_type.rs. The role projection below uses the
// semantic variants on every platform; a future native autofill adapter can
// consume the same value without changing the component surface.
enum class InputContentType : uint8_t {
    Name,
    NamePrefix,
    GivenName,
    MiddleName,
    FamilyName,
    NameSuffix,
    Nickname,
    JobTitle,
    OrganizationName,
    Location,
    FullStreetAddress,
    StreetAddressLine1,
    StreetAddressLine2,
    AddressCity,
    AddressState,
    AddressCityAndState,
    Sublocality,
    CountryName,
    PostalCode,
    TelephoneNumber,
    EmailAddress,
    Url,
    CreditCardNumber,
    CreditCardName,
    CreditCardGivenName,
    CreditCardMiddleName,
    CreditCardFamilyName,
    CreditCardSecurityCode,
    CreditCardExpiration,
    CreditCardExpirationMonth,
    CreditCardExpirationYear,
    CreditCardType,
    Username,
    Password,
    NewPassword,
    OneTimeCode,
    ShipmentTrackingNumber,
    FlightNumber,
    DateTime,
    Birthdate,
    BirthdateDay,
    BirthdateMonth,
    BirthdateYear,
    CellularEid,
    CellularImei
};

struct NativeMenu;
// context_menu(..): replace the built-in right-click menu with this one. It
// is handed an empty menu and answers the one to show; rows choose through
// the menu's own OnSelect.
using EditorContextMenuFn = NativeMenu* (*)(Ctx * cx, NativeMenu* empty,
                                            void* data);

// The paste hook and the right-click menu an Input, a Textarea and an Editor
// all take and set the same way. `Self` is the builder each setter returns.
template <typename Self>
struct EditorHooks {
    InputPasteFn onPaste = nullptr;
    void* onPasteData = nullptr;
    EditorContextMenuFn contextMenu = nullptr;
    void* contextMenuData = nullptr;

    // context_menu(..): overrides the built-in right-click menu.
    Self* ContextMenu(EditorContextMenuFn fn, void* data = nullptr) {
        contextMenu = fn;
        contextMenuData = data;
        return static_cast<Self*>(this);
    }
    Self* OnPaste(InputPasteFn fn, void* data = nullptr) {
        onPaste = fn;
        onPasteData = data;
        return static_cast<Self*>(this);
    }
};

// ...and, for an Input and a Textarea, how inline tokens render, click and
// hover.
template <typename Self>
struct InputFieldHooks : EditorHooks<Self> {
    InlineTokenRenderer tokenRenderer = nullptr;
    void* tokenRendererUser = nullptr;
    InlineTokenClickListener tokenClick = nullptr;
    void* tokenClickUser = nullptr;
    InlineTokenHoverListener tokenHover = nullptr;
    void* tokenHoverUser = nullptr;

    // The element each atomic token renders as; the input keeps editing
    // and history. Default is InputToken.
    Self* Token(InlineTokenRenderer fn, void* user = nullptr) {
        tokenRenderer = fn;
        tokenRendererUser = user;
        return static_cast<Self*>(this);
    }
    Self* OnTokenClick(InlineTokenClickListener fn, void* user = nullptr) {
        tokenClick = fn;
        tokenClickUser = user;
        return static_cast<Self*>(this);
    }
    // Report pointer presence over a token so the application can show a
    // tooltip or run custom logic. Hover never selects or edits.
    Self* OnTokenHover(InlineTokenHoverListener fn, void* user = nullptr) {
        tokenHover = fn;
        tokenHoverUser = user;
        return static_cast<Self*>(this);
    }
};

struct List;
struct ListDelegate;

struct Input : InputFieldHooks<Input> {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Str id = {};
    InputState* state = nullptr;
    Str label = {};
    float width = kFill;
    El* prefix = nullptr;
    El* suffix = nullptr;
    // Input::tab_index. Zero leaves the field in drawing order. A nonzero
    // index is a tab group on the frame, so a focusable suffix stays with
    // the field.
    int tabIndex = 0;
    UiSize size = UiSize::Medium;
    InputAlign align = InputAlign::Start;
    bool disabled = false;
    bool cleanable = false;
    // A masked input draws bullets; mask_toggle adds the eye that flips it.
    bool masked = false;
    bool maskToggle = false;
    bool appearance = true;
    bool focusRing = true;
    bool readonly = false;
    InputContentType contentType = InputContentType::Name;
    bool hasContentType = false;
    AccessibilityRole accessibilityRole = AccessibilityRole::None;
    bool hasAccessibilityRole = false;
    Str accessibilityId = {};
    Str ariaLabel = {};
    Rgba textColor = {};
    bool hasTextColor = false;
    // Styled::font_family, for the text of the field.
    Str fontFamily = {};
    Listener onChange;
    Listener onFocus;
    component::List* suggestionList = nullptr;
    Listener onClear;
    Listener onToggleMask;
    // Styled::style: the caller's refinement, applied to the root last.
    ElRefiner refiner = {};

    static Input* New(Ctx* cx, Str id, InputState* state);
    Input* Label(Str s);
    // Offer a normal List without taking focus or restricting the input value.
    Input* List(component::List* suggestions);
    Input* List(Entity<ListState> list, const ListDelegate& delegate);
    Input* WithSize(UiSize s);
    Input* Align(InputAlign v);
    Input* Disabled(bool v);
    Input* Readonly(bool v = true);
    Input* ContentType(InputContentType value);
    // AccessibilityRole::None is the presentational override.
    Input* Role(AccessibilityRole role);
    Input* AccessibilityId(Str value);
    Input* AriaLabel(Str label);
    Input* Cleanable(bool v = true);
    Input* Masked(bool v);
    Input* MaskToggle(bool v = true);
    Input* Appearance(bool v);
    // FocusableExt::focus_ring: no focus appearance on this control.
    Input* FocusRing(bool v);
    Input* TextColor(Rgba c);
    Input* FontFamily(Str family);
    Input* OnClear(Listener fn);
    Input* OnToggleMask(Listener fn);
    // Rust's Input::prefix / Input::suffix: content inside the border box, on
    // either side of the editor, inside the field's own padding.
    Input* Prefix(El* el);
    Input* Suffix(El* el);
    Input* TabIndex(int value);
    // Rust's Input fills its parent (`size_full`); a caller that puts one in a
    // row next to other content sizes it with `.w(px(..))` instead.
    Input* W(float v);
    Input* OnChange(Listener fn);
    Input* OnFocus(Listener fn);
    El* IntoEl();
};

// The element an InlineToken renders as by default. Outside an input, its
// host owns focus, activation, the tooltip and the accessible name. Give
// each repeated occurrence a wrapper with a unique element ID.
struct InputToken {
    Ctx* cx = nullptr;
    Str label = {};
    IconName icon = IconName::None;
    float height = kAuto;
    float maxWidth = kAuto;
    bool hasHeight = false;
    bool selected = false;
    bool disabled = false;

    static InputToken* New(Ctx* cx, const InlineTokenContext& context);
    // Uses the surrounding line height unless H overrides it. MaxW truncates
    // the label to the available width.
    static InputToken* Label(Ctx* cx, Str label);
    InputToken* Icon(IconName name);
    InputToken* Selected(bool selected);
    bool IsSelected() const { return selected; }
    InputToken* Disabled(bool disabled);
    InputToken* H(float height);
    InputToken* MaxW(float width);
    El* IntoEl();
};

// search.rs init: the key that toggles the regular expression option while the
// panel has the focus.
void SearchPanelInitKeys();

// SearchPanel, crates/ui/src/input/search.rs: the find bar over a searchable
// field. Rust hangs it off the input's overlay; here the caller puts it above
// the field it searches, which is where it renders. It owns the two fields it
// holds — the query and the replacement — so the caller names only the field
// being searched, and it answers nothing at all while the session is closed.
struct SearchPanel {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Str id = {};
    InputState* target = nullptr;

    static SearchPanel* New(Ctx* cx, Str id, InputState* target);
    El* IntoEl(El* actionRoot = nullptr);
};

// editor.rs Editor. Highlighter remains the compatibility spelling for the
// earlier façade; Editor is the source-shaped styled control over the same
// retained InputState engine.
// gutter_style.rs. Each set flag preserves explicit zero and transparent
// values. Lengths are DIPs unless their corresponding rem flag is set.
struct GutterStyle {
    float gap = 0;
    float fontSize = 0;
    Str fontFamily = {};
    Rgba lineNumberColor = {};
    Rgba activeLineNumberColor = {};
    bool hasGap = false;
    bool gapInRems = false;
    bool hasFontSize = false;
    bool fontSizeInRems = false;
    bool hasFontFamily = false;
    bool hasLineNumberColor = false;
    bool hasActiveLineNumberColor = false;

    GutterStyle WithGap(float value, bool rems = false) const;
    GutterStyle WithLineNumberColor(Rgba value) const;
    GutterStyle WithActiveLineNumberColor(Rgba value) const;
    GutterStyle WithLineNumberFontFamily(Str value) const;
    GutterStyle WithLineNumberFontSize(float value, bool rems = false) const;
    void ApplyOverrides(const GutterStyle& value);
};

struct Editor : EditorHooks<Editor> {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Str id = {};
    InputState* state = nullptr;
    float height = 0;
    float fontSize = 0;
    Str fontFamily = {};
    // Sizable, forwarded as the padding around the code. The code font and
    // the 1.5 line height stay the editor's own. Medium is the size an
    // editor with none set has always had.
    UiSize size = UiSize::Medium;
    bool appearance = true;
    bool bordered = true;
    bool disabled = false;
    bool readonly = false;
    int tabIndex = 0;
    AccessibilityRole accessibilityRole = AccessibilityRole::MultilineTextInput;
    Str ariaLabel = {};
    Str accessibilityId = {};
    component::GutterStyle gutterStyle = {};
    // The port keeps EditorState's source-language/decorations settings on
    // the frame value which binds that state. These are forwarded to the
    // compatibility Highlighter implementation; callers can stay on the
    // source-shaped Editor surface.
    Str language = {};
    const TextSpan* decorations = nullptr;
    int nDecorations = 0;
    // LayoutMode::code_editor: indent guides and folding on, and the line
    // the cursor is on highlighted, unless the caller says otherwise.
    bool activeLine = true;
    bool indentGuides = true;
    bool searchable = true;
    bool folding = true;
    const Diagnostic* diagnostics = nullptr;
    int nDiagnostics = 0;
    gpui::Style style = {};
    uint32_t styleFields = 0;

    static Editor* New(Ctx* cx, InputState* state);
    static Editor* New(Ctx* cx, Str id, InputState* state);
    Editor* H(float value);
    Editor* WithSize(UiSize value);
    Editor* Font(float value);
    // Styled::font_family. Empty keeps theme.mono_font_family.
    Editor* FontFamily(Str family);
    Editor* GutterStyle(const component::GutterStyle& value);
    Editor* Appearance(bool value);
    Editor* Bordered(bool value);
    Editor* Disabled(bool value);
    Editor* Readonly(bool value = true);
    Editor* TabIndex(int value);
    Editor* Role(AccessibilityRole value);
    Editor* AriaLabel(Str value);
    // The author id platform accessibility clients read.
    Editor* AccessibilityId(Str value);
    Editor* Language(Str value);
    Editor* Decorations(const TextSpan* runs, int n);
    Editor* ActiveLine(bool value = true);
    Editor* IndentGuides(bool value = true);
    Editor* Searchable(bool value);
    Editor* Diagnostics(const Diagnostic* items, int n);
    Editor* Folding(bool value = true);
    Editor* Refine(const gpui::Style& value, uint32_t fields);
    El* IntoEl();
};

// The four retained editor overlays in input/popovers. Their durable state is
// already part of InputState; these source-named values are the themed view
// and operation façade over it.
struct CompletionMenu {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    InputState* editor = nullptr;
    Str query = {};

    static CompletionMenu* New(Ctx* cx, InputState* editor);
    CompletionMenu* UpdateQuery(int startOffset, Str query);
    CompletionMenu* Show(int offset, const CompletionItem* items, int n);
    void Hide();
    bool HandleAction(InputAction action);
    El* IntoEl();
};

struct CodeActionMenu {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    InputState* state = nullptr;

    static CodeActionMenu* New(Ctx* cx, InputState* state);
    CodeActionMenu* Show(int offset, const CodeActionItem* items, int n);
    void Hide();
    bool HandleAction(InputAction action);
    El* IntoEl();
};

struct DiagnosticPopover {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    InputState* state = nullptr;
    int diagnostic = -1;

    static DiagnosticPopover* New(Ctx* cx, InputState* state, int diagnostic);
    El* IntoEl();
};

struct HoverPopover {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    InputState* editor = nullptr;
    Selection symbolRange = {};
    Str hover = {};

    static HoverPopover* New(Ctx* cx, InputState* editor, Selection symbolRange,
                             Str hover);
    El* IntoEl();
};

// Signature help: the active signature of the call being typed, above the
// caret, with its active parameter highlighted.
struct SignatureHelpPopover {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    InputState* editor = nullptr;

    static SignatureHelpPopover* New(Ctx* cx, InputState* editor);
    El* IntoEl();
};

// The field with the new name of a symbol, under the symbol, or why the symbol
// cannot be renamed.
struct RenamePopover {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    InputState* editor = nullptr;

    static RenamePopover* New(Ctx* cx, InputState* editor);
    El* IntoEl();
};

// active_signature: the answer's active one, or its first when the index is
// missing or out of range, as the protocol says. Null without signatures.
const SignatureInformation* ActiveSignature(const SignatureHelp& help);
// active_parameter: the index of the parameter being typed, or -1. The
// signature's own index comes before the answer's, and a missing one means
// the first parameter, as the protocol says. An index past the last
// parameter, which servers send for an extra argument, highlights nothing, as
// in VS Code and Zed.
int ActiveParameter(const SignatureHelp& help,
                    const SignatureInformation& signature);
// parameter_label_range: the bytes of parameter `ix` in the signature's
// label. Offsets are UTF-16, as the protocol defines them. A simple label is
// looked for as a whole word, inside the parentheses and after the parameters
// before it, so a parameter that shares a name with the function or with an
// earlier parameter's type is still found in its own place.
bool ParameterLabelRange(const SignatureInformation& signature, int ix,
                         ByteRange* out);

struct Textarea : InputFieldHooks<Textarea> {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Str id = {};
    // Rust's is `Textarea::new(&state)` where the state is a TextareaState —
    // the same engine as an Input's, with InputKind::Textarea.
    InputState* state = nullptr;
    int rows = 0;
    // Sizable: the Input it wraps takes it -- input_px / input_py around the
    // rows and input_text_size for them.
    UiSize size = UiSize::Medium;
    // The editor box height in pixels, or kFill for Rust's h(relative(1.)).
    float height = 0;
    bool softWrap = true;
    AccessibilityRole accessibilityRole = AccessibilityRole::MultilineTextInput;
    Str ariaLabel = {};
    Str accessibilityId = {};
    bool appearance = true;
    // bordered(): the 1px input border under the appearance, and the focus
    // ring that follows it.
    bool bordered = true;
    bool disabled = false;
    bool readonly = false;
    bool focusRing = true;
    // Textarea::tab_index, forwarded onto the frame the way Input does.
    int tabIndex = 0;
    Listener onFocus;
    // Styled::style: the caller's refinement, applied to the root last.
    ElRefiner refiner = {};

    static Textarea* New(Ctx* cx, Str id, InputState* state);
    // Rust sizes a textarea by rows (`auto_grow(min, max)`); without one it
    // keeps the two-row default. An explicit height wins, as `.h(px(..))`
    // does there.
    Textarea* Rows(int n);
    Textarea* WithSize(UiSize s);
    Textarea* H(float px);
    Textarea* SoftWrap(bool v);
    Textarea* Role(AccessibilityRole role);
    Textarea* AccessibilityId(Str value);
    Textarea* AriaLabel(Str label);
    Textarea* Disabled(bool v);
    Textarea* Readonly(bool v = true);
    Textarea* Appearance(bool v);
    Textarea* Bordered(bool v);
    Textarea* FocusRing(bool v);
    Textarea* TabIndex(int value);
    Textarea* OnFocus(Listener fn);
    El* IntoEl();
};

// The logical side of an addon relative to the text control.
enum class InputGroupAddonAlignment : uint8_t {
    InlineStart,
    InlineEnd,
    BlockStart,
    BlockEnd
};

// GroupAppearance: border, fill and optional ring for the shared frame.
struct InputGroupAppearance {
    Rgba background = {};
    Rgba border = {};
    Rgba ring = {};
    bool hasRing = false;

    static InputGroupAppearance New(const Theme& th, bool focused,
                                    bool disabled, bool invalid);
};

// InputGroupButton: a Button with compact input-group presentation.
struct InputGroupButton {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Button* button = nullptr;
    UiSize size = UiSize::XSmall;
    ElRefiner refiner = {};

    static InputGroupButton* New(Ctx* cx, Str id);
    InputGroupButton* Label(Str s);
    InputGroupButton* Icon(IconName n);
    InputGroupButton* Icon(Str path);
    InputGroupButton* Tooltip(Str s);
    InputGroupButton* TooltipShowDelay(int ms);
    InputGroupButton* AriaLabel(Str s);
    // The author id platform accessibility clients read.
    InputGroupButton* AccessibilityId(Str value);
    InputGroupButton* WithSize(UiSize s);
    InputGroupButton* WithVariant(ButtonVariant v);
    InputGroupButton* Disabled(bool v);
    InputGroupButton* Loading(bool v);
    InputGroupButton* Outline();
    InputGroupButton* OnClick(Listener fn);
    InputGroupButton* Child(El* el);
    // render_in_group: a group that is disabled disables its buttons too.
    El* RenderInGroup(bool disabled);
    El* IntoEl();
};

// InputGroupText: muted helper text inside an input group.
struct InputGroupText {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    ArenaVec<El*> children;
    ElRefiner refiner = {};

    static InputGroupText* New(Ctx* cx);
    InputGroupText* Child(El* el);
    El* IntoEl();
};

// One child of an addon: an element, or an InputGroupButton the addon renders
// itself so that the group's disabled state reaches it.
struct InputGroupAddonChild {
    El* el = nullptr;
    InputGroupButton* button = nullptr;
};

// InputGroupAddon: text, icons and buttons on one side of the frame. Direct
// InputGroupButton children inherit the group's disabled state.
struct InputGroupAddon {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Str id = {};
    InputGroupAddonAlignment alignment = InputGroupAddonAlignment::InlineStart;
    UiSize size = UiSize::Medium;
    ArenaVec<InputGroupAddonChild> children;
    ElRefiner refiner = {};

    static InputGroupAddon* New(Ctx* cx, Str id);
    InputGroupAddon* Align(InputGroupAddonAlignment v);
    InputGroupAddon* Child(El* el);
    InputGroupAddon* Child(InputGroupButton* button);
    // render_in_group, with the group's disabled state.
    El* RenderInGroup(bool disabled);
    El* IntoEl();
};

// InputGroup: a shared frame around one text control and its addons. The
// caller keeps the InputState; the group owns only composition.
using InputGroupInput = Input;
using InputGroupTextarea = Textarea;

// A single-line input or textarea accepted by InputGroup::Input.
struct InputGroupControl {
    Input* input = nullptr;
    Textarea* textarea = nullptr;
};

struct InputGroup {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Str id = {};
    // Qualify the type: this builder also declares Input(), which GCC
    // otherwise treats as changing the meaning of Input in the class.
    ::gpui::component::Input* input = nullptr;
    Textarea* textarea = nullptr;
    ArenaVec<InputGroupAddon*> addons;
    UiSize size = UiSize::Medium;
    bool disabled = false;
    bool readonly = false;
    bool invalid = false;
    bool focusRing = true;
    Str ariaLabel = {};
    Str accessibilityId = {};
    // Styled::style: the group's refinement, applied to the frame.
    ElRefiner refiner = {};
    // Filled by IntoEl so a host can apply the control's own style ops
    // after the group has stripped appearance and the focus ring.
    El* controlEl = nullptr;

    static InputGroup* New(Ctx* cx, Str id);
    InputGroup* Input(::gpui::component::Input* control);
    InputGroup* Input(Textarea* control);
    InputGroup* Addon(InputGroupAddon* addon);
    InputGroup* Disabled(bool v);
    InputGroup* Readonly(bool v = true);
    InputGroup* Invalid(bool v);
    InputGroup* FocusRing(bool v);
    InputGroup* AriaLabel(Str label);
    // The author id platform accessibility clients read.
    InputGroup* AccessibilityId(Str value);
    InputGroup* WithSize(UiSize s);
    El* IntoEl();
};

struct NumberInput : NumberRange {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Str id = {};
    InputState* state = nullptr;
    float width = kFill;
    UiSize size = UiSize::Medium;
    bool disabled = false;
    bool appearance = true;
    bool focusRing = true;
    bool showStepper = true;
    // NumberInput::accessibility_label. A number input has no visible text
    // of its own, so the name is set by the caller.
    Str accessibilityLabel = {};
    Str accessibilityId = {};
    Str placeholder = {};
    El* suffix = nullptr;
    Background bg = {};
    bool hasBg = false;
    Rgba textColor = {};
    bool hasTextColor = false;
    NumberStep numberStep = {};
    bool hasNumberStep = true;
    Listener onStep;
    Listener onInc;
    Listener onDec;
    Listener onFocus;

    static NumberInput* New(Ctx* cx, InputState* state);
    static NumberInput* New(Ctx* cx, Str id, InputState* state);
    // Fills its parent unless the caller sizes it, as in Rust.
    NumberInput* W(float v);
    NumberInput* WithSize(UiSize s);
    NumberInput* Disabled(bool v);
    NumberInput* Appearance(bool v);
    // FocusableExt::focus_ring: no focus appearance on this control.
    NumberInput* FocusRing(bool v);
    // The name a screen reader announces. It does not change what is shown.
    NumberInput* AccessibilityLabel(Str label);
    // The author id platform accessibility clients read.
    NumberInput* AccessibilityId(Str value);
    // The placeholder text of the number input. Without one the field shows
    // the placeholder of its state.
    NumberInput* Placeholder(Str text);
    // Show the step buttons. Up, Down, Page Up and Page Down keep stepping
    // when they are hidden.
    NumberInput* Stepper(bool v);
    NumberInput* Suffix(El* el);
    NumberInput* Bg(Background c);
    NumberInput* TextColor(Rgba c);
    // InputState::step / step_by / set_step and its directional bounds.
    NumberInput* Step(double value);
    NumberInput* StepBy(NumberStepByValueFn fn, int64_t arg = 0);
    NumberInput* NoStep();
    NumberInput* Min(double value);
    NumberInput* Max(double value);
    // NumberInput::on_step, receiving NumberInputEvent.
    NumberInput* OnStep(Listener fn);
    NumberInput* OnFocus(Listener fn);
    NumberInput* OnInc(Listener fn);
    NumberInput* OnDec(Listener fn);
    El* IntoEl();
};

struct OtpInput {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Str id = {};
    const char* value = nullptr;
    int len = 0;
    int slots = 6;
    // The cells are split into this many groups, spaced further apart.
    int groups = 2;
    bool masked = false;
    bool disabled = false;
    bool focusRing = true;
    UiSize size = UiSize::Medium;
    float cellPx = 0; // with_size(px(..)): a custom cell edge
    Listener onFocus;
    // The field's own state, when it has one: the value, the focus and the
    // caret are its, and typing into it edits them. A caller with a fixed
    // value passes none and gets the cells with nothing behind them.
    Entity<OtpState> state = {};

    static OtpInput* New(Ctx* cx, const char* value, int len);
    static OtpInput* New(Ctx* cx, Str id, Entity<OtpState> state);
    OtpInput* Id(Str s);
    OtpInput* Slots(int n);
    OtpInput* Groups(int n);
    OtpInput* Masked(bool v);
    OtpInput* Disabled(bool v);
    // FocusableExt::focus_ring: no focus appearance on this control.
    OtpInput* FocusRing(bool v);
    OtpInput* WithSize(UiSize s);
    OtpInput* CellSize(float px);
    OtpInput* OnFocus(Listener fn);
    El* IntoEl();
};

} // namespace component
} // namespace gpui
#endif // GPUI_UI_INPUT_H_
