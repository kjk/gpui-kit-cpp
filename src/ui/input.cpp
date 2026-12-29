#include "ui/i18n.h"
#include "ui/input.h"
#include "base/layout_direction.h"
#include "ui/button.h"
#include "ui/highlighter.h"
#include "ui/list.h"
#include "ui/popover.h"
#include "base/global_state.h"
#include "ui/native_menu.h"
#include "ui/touch_selection.h"
#include "base/input.h"
#include "base/input_keys.h"
#include "base/motion.h"
#include "ui/styled.h"
#include <math.h>

namespace gpui {

namespace component {

// input/clear_button.rs: the X a cleanable field, a select or a date picker
// shows. `.tab_stop(false)`: the X belongs to the field, and Tab should move
// to the next field rather than stop at it. Icon-only, so the label is what
// a screen reader announces.
Button* ClearButton(Ctx* cx) {
    return Button::New(cx, StrL("clean"))
        ->Text()
        ->WithSize(UiSize::XSmall)
        ->Icon(IconName::X)
        ->TabStop(false)
        ->AccessibilityLabel(Tr("Input.Clear"));
}

static const SyntaxContext kLanguageNotIn[] = {SyntaxContext::String,
                                               SyntaxContext::Comment};
static const BracketPair kJsonBrackets[] = {
    {StrL("{"), StrL("}")},
    {StrL("["), StrL("]")},
};
static const AutoClosingPair kJsonPairs[] = {
    {StrL("{"), StrL("}"), kLanguageNotIn, 2},
    {StrL("["), StrL("]"), kLanguageNotIn, 2},
    {StrL("\""), StrL("\""), kLanguageNotIn, 2},
};

void InputLanguageInit(App* app) {
    LanguageConfig text = LanguageConfig::Default();
    text.brackets = nullptr;
    text.nBrackets = 0;
    text.autoClosingPairs = nullptr;
    text.nAutoClosingPairs = 0;
    text.hasAutoClosingPairs = true;
    InputSetLanguageConfig(app, StrL("text"), text);

    LanguageConfig json = LanguageConfig::Default();
    json.brackets = kJsonBrackets;
    json.nBrackets = 2;
    json.autoClosingPairs = kJsonPairs;
    json.nAutoClosingPairs = 3;
    json.hasAutoClosingPairs = true;
    InputSetLanguageConfig(app, StrL("json"), json);

    LanguageConfig python = LanguageConfig::Default();
    python.indentation = IndentationRules::FromPatterns(
        StrL("[\\{\\(\\[:]\\s*$"), StrL("^\\s*[\\}\\)\\]]"));
    python.hasIndentationRules = true;
    InputSetLanguageConfig(app, StrL("python"), python);
}

InputToken* InputToken::New(Ctx* cx, const InlineTokenContext& context) {
    return Label(cx, context.Token().label)
        ->Selected(context.selected)
        ->Disabled(context.disabled)
        ->H(context.lineHeight > 0 ? context.lineHeight : Rems(cx, 1.25f))
        ->MaxW(context.availableWidth > 0 ? context.availableWidth : kFill);
}

InputToken* InputToken::Label(Ctx* cx, Str label) {
    InputToken* t = ArenaNew<InputToken>(cx->a);
    t->cx = cx;
    t->label = label;
    return t;
}

InputToken* InputToken::Icon(IconName name) {
    icon = name;
    return this;
}

InputToken* InputToken::Selected(bool value) {
    selected = value;
    return this;
}

InputToken* InputToken::Disabled(bool value) {
    disabled = value;
    return this;
}

InputToken* InputToken::H(float value) {
    height = value;
    hasHeight = true;
    return this;
}

InputToken* InputToken::MaxW(float value) {
    maxWidth = value;
    return this;
}

El* InputToken::IntoEl() {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    Rgba selectedBorder = th.selection;
    selectedBorder.a = 255;
    El* el = Div(a)
                 ->FlexRow()
                 ->ItemsCenter()
                 ->Gap(Rems(cx, 0.25f))
                 ->PadX(Rems(cx, 0.25f))
                 ->MaxW(maxWidth)
                 ->Radius(th.radius)
                 ->Border(1, selected ? selectedBorder : th.border)
                 ->Bg(selected ? th.selection : th.muted)
                 ->Fg(th.foreground);
    if (hasHeight) {
        el->H(height);
    } else {
        el->HTextLine();
    }
    if (disabled) {
        el->Opacity(0.5f);
    }
    if (icon != IconName::None) {
        el->Child(IconEl(a, icon, Rems(cx, 0.75f))->Shrink0()); // size_3
    }
    el->Child(TextEl(a, label)->MinW(0)->Truncate());
    return el;
}

AnyInputState AnyInputState::From(InputState* state) {
    if (!state) return {};
    switch (state->kind) {
        case InputKind::Textarea:
            return FromTextarea(state);
        case InputKind::Editor:
            return FromEditor(state);
        default:
            return FromInput(state);
    }
}

AnyInputState AnyInputState::FromInput(InputState* state) {
    AnyInputState out;
    out.kind = state ? AnyInputKind::Input : AnyInputKind::None;
    out.text = state;
    return out;
}

AnyInputState AnyInputState::FromTextarea(InputState* state) {
    AnyInputState out;
    out.kind = state ? AnyInputKind::Textarea : AnyInputKind::None;
    out.text = state;
    return out;
}

AnyInputState AnyInputState::FromEditor(InputState* state) {
    AnyInputState out;
    out.kind = state ? AnyInputKind::Editor : AnyInputKind::None;
    out.text = state;
    return out;
}

AnyInputState AnyInputState::FromOtp(Entity<OtpState> state) {
    AnyInputState out;
    out.kind = state.IsValid() ? AnyInputKind::Otp : AnyInputKind::None;
    out.otp = state;
    return out;
}

InputState* AnyInputState::AsInput() const {
    return kind == AnyInputKind::Input ? text : nullptr;
}

InputState* AnyInputState::AsTextarea() const {
    return kind == AnyInputKind::Textarea ? text : nullptr;
}

InputState* AnyInputState::AsEditor() const {
    return kind == AnyInputKind::Editor ? text : nullptr;
}

Entity<OtpState> AnyInputState::AsOtp() const {
    return kind == AnyInputKind::Otp ? otp : Entity<OtpState>{};
}

Str AnyInputState::Value(Arena* a, App* app) const {
    if (kind == AnyInputKind::Otp) {
        OtpState* state = otp.Get(app);
        if (!state) return {};
        Str value = OtpValue(state);
        return state->masked ? InputMaskedText(a, value) : StrDup(a, value);
    }
    if (!text) return {};
    Str value = InputValue(text);
    return text->masked ? InputMaskedText(a, value) : StrDup(a, value);
}

FocusHandle AnyInputState::FocusHandleOf(const Window* window, App* app) const {
    if (kind == AnyInputKind::Otp) {
        OtpState* state = otp.Get(app);
        return state ? state->focus : FocusHandle{};
    }
    if (!text) return {};
    if (text->focus.IsValid()) return text->focus;
    // A state first observed after an old frame can still recover the handle
    // that frame focused. The next BindInput stores it on the state.
    return text->focused && text->focusWin == window ? WindowFocused(window)
                                                     : FocusHandle{};
}

// input.rs: the frame tracks a handle of its own and reads as focused
// while either the editor or one of its addons has focus. Tab stops at the
// editor and at focusable addons.
static FocusHandle InputFrameFocus(Ctx* cx, InputState* state) {
    if (!state) return {};
    if (!state->frameFocus.IsValid()) state->frameFocus = FocusHandleNew(cx);
    return state->frameFocus;
}

static bool InputFrameFocused(Ctx* cx, InputState* state, bool disabled) {
    if (!state || disabled) return false;
    // The field, anything inside its frame, or the menu associated with
    // the selection. The caret still follows the field's own focus.
    return state->HasSelectionFocus(cx->win) ||
           FocusHandleContainsFocused(cx->win, InputFrameFocus(cx, state));
}

static void InputTrackFrameFocus(Ctx* cx, El* frame, InputState* state) {
    if (!state) return;
    frame->TrackFocus(InputFrameFocus(cx, state))
        ->TabStop(false)
        ->FocusOnPress(false);
}

bool AnyInputState::operator==(const AnyInputState& other) const {
    return kind == other.kind && text == other.text && otp.id == other.otp.id;
}

// The right-click menu every Input, Textarea and Editor has. input.rs hands
// the state an on_context_menu handler, and the state does the rest: its
// right press moves the caret unless it landed in the selection, and the
// release runs the handler deferred, unless the field is disabled or a
// deferred layer is open (InputHandleRightClickMenu). The menu is the
// caller's context_menu(..) if it set one, and input.rs's built-in one
// otherwise.

// The built-in menu's selection comes back through a listener, which names
// an entity: the field's element state, which knows the InputState. A
// selection after the field stopped rendering finds no entity and is
// dropped.
struct InputContextMenuState {
    InputState* state = nullptr;
    Vec<Str> spellingChoices;

    ~InputContextMenuState() { ClearSpellingChoices(); }

    void ClearSpellingChoices() {
        for (Str choice : spellingChoices) {
            StrFree(choice);
        }
        VecReset(spellingChoices);
    }

    static void OnSpelling(InputContextMenuState* self, Ctx* cx,
                           const ClickEvent*, int64_t id) {
        InputState* state = self->state;
        if (!state) return;
        if (id == 0) {
            InputLearnSpelling(state, cx->app, cx->win);
        } else if (id > 0 && id <= len(self->spellingChoices)) {
            CorrectSpelling action{self->spellingChoices[(int)id - 1]};
            InputCorrectSpelling(state, cx->app, cx->win, action);
        }
    }

    static void OnSelect(InputContextMenuState* self, Ctx* cx,
                         const ClickEvent*, int64_t id) {
        InputState* s = self->state;
        if (!s) {
            return;
        }
        gpui::NativeMenu rows;
        InputDefaultNativeMenu(s, &rows);
        if (id < 1 || id > len(rows.items)) {
            return;
        }
        InputPerformNativeMenuItem(s, cx->app, cx->win,
                                   rows.items[(int)id - 1]);
        Notify(cx);
    }
};

NativeMenu* DefaultContextMenu(NativeMenu* menu,
                               const InputContextMenuCapabilities& caps) {
    if (!menu || !menu->cx) return menu;
    gpui::NativeMenu rows;
    InputDefaultNativeMenu(caps, &rows);
    Ctx* cx = menu->cx;
    Listener select;
    if (EntityHasDrop(cx->app, cx->self, &EntityDropT<InputContextMenuState>)) {
        select = Listen(cx, &InputContextMenuState::OnSelect);
    }
    for (int i = 0; i < len(rows.items); i++) {
        const gpui::NativeMenuItem& item = rows.items[i];
        if (item.kind == gpui::NativeMenuItemKind::Separator) {
            menu->Separator();
        } else {
            Str label = Tr(fmt("Input.%s", item.label).s);
            menu->MenuWithDisabled(label, item.disabled, i + 1, select);
        }
    }
    return menu;
}

NativeMenu* SpellingContextMenu(NativeMenu* menu,
                                const Misspelling* misspelling) {
    if (!menu || !menu->cx || !misspelling) return menu;
    Ctx* cx = menu->cx;
    if (!EntityHasDrop(cx->app, cx->self, &EntityDropT<InputContextMenuState>))
        return menu;
    auto* selection = Entity<InputContextMenuState>{cx->self}.Get(cx);
    if (!selection || !selection->state) return menu;
    Listener select = Listen(cx, &InputContextMenuState::OnSpelling);
    if (len(misspelling->guesses) == 0) {
        menu->MenuWithDisabled(Tr("Input.No Guesses Found"), true, 0,
                               Listener{});
    }
    for (Str guess : misspelling->guesses) {
        VecAppend(selection->spellingChoices, StrDup(guess));
        menu->MenuWithDisabled(guess, false, len(selection->spellingChoices),
                               select);
    }
    return menu->Separator()
        ->MenuWithDisabled(Tr("Input.Learn Spelling"), false, 0, select)
        ->Separator();
}

// What the handler captures, owned by the state the way Rust's closure is:
// the state frees it when the handler is replaced or the state goes, and a
// field that renders again updates it in place.
struct InputContextMenu {
    InputState* state = nullptr;
    bool disabled = false;
    EditorContextMenuFn build = nullptr;
    void* data = nullptr;
    EntityId selection = {};

    static void Drop(void* user) { delete (InputContextMenu*)user; }

    // The handler: the menu, built and shown where the press was.
    static void Show(void* user, gpui::NativeMenu*,
                     const InputContextMenuCapabilities& caps, Point position,
                     App* app, Window* win) {
        auto* self = (InputContextMenu*)user;
        InputState* s = self ? self->state : nullptr;
        if (!s || self->disabled || !win) {
            return;
        }
        Ctx cx = {};
        cx.app = app;
        cx.win = win;
        cx.a = win->frameArena;
        cx.self = self->selection;
        if (auto* selection = Entity<InputContextMenuState>{cx.self}.Get(&cx)) {
            selection->ClearSpellingChoices();
        }
        NativeMenu* menu = NativeMenu::New(&cx);
        if (self->build) {
            menu = self->build(&cx, menu, self->data);
        } else {
            Misspelling misspelling;
            if (InputContextMenuMisspelling(s, app, cx.a, &misspelling)) {
                SpellingContextMenu(menu, &misspelling);
            }
            DefaultContextMenu(menu, caps);
        }
        if (menu && !menu->IsEmpty()) {
            menu->Show(position.x, position.y);
        }
    }
};

// Install the menu as the state's on_context_menu.
static void BindInputContextMenu(Ctx* cx, El* e, Str id, InputState* state,
                                 bool disabled, EditorContextMenuFn build,
                                 void* data) {
    (void)e;
    if (!state) {
        return;
    }
    Entity<InputContextMenuState> selection =
        ElementStateEntity<InputContextMenuState>(
            cx, id, StrL("component::InputContextMenu"));
    if (InputContextMenuState* st = selection.Get(cx)) {
        st->state = state;
    }
    auto* menu = state->contextMenuHandler == &InputContextMenu::Show
                     ? (InputContextMenu*)state->contextMenuData
                     : nullptr;
    if (!menu) {
        menu = new InputContextMenu();
        InputOnContextMenu(state, &InputContextMenu::Show, menu,
                           &InputContextMenu::Drop);
    }
    menu->state = state;
    menu->disabled = disabled;
    menu->build = build;
    menu->data = data;
    menu->selection = selection.id;
}

// input.rs NativeTouchSelection. Set while a host draws the platform's own
// selection UI over the window.
struct NativeTouchSelectionFlag {
    bool enabled = false;
};

void SetNativeTouchSelection(App* app, bool enabled) {
    NativeTouchSelectionFlag* flag =
        AppGlobalEnsure<NativeTouchSelectionFlag>(app);
    if (flag) {
        flag->enabled = enabled;
    }
    AppRefreshWindows(app);
}

static bool NativeTouchSelectionOn(const App* app) {
    NativeTouchSelectionFlag* flag =
        AppGlobalGet<NativeTouchSelectionFlag>(app);
    return flag && flag->enabled;
}

// input.rs render_touch_selection: the field's touch selection drawn -- its
// handles, floated above the field so its own clip does not cut the knobs,
// and its edit menu. Cut, Copy and Paste go through the field's actions, so
// an open completion menu sees them the same way a key binding would.
struct InputTouchSelectionState {
    InputState* state = nullptr;

    static void Act(InputTouchSelectionState* self, Ctx* cx,
                    InputAction action) {
        if (self->state) {
            InputPerform(self->state, cx->app, cx->win, action, false);
            Notify(cx);
        }
    }
    static void OnCut(InputTouchSelectionState* self, Ctx* cx,
                      const ClickEvent*) {
        Act(self, cx, InputAction::Cut);
    }
    static void OnCopy(InputTouchSelectionState* self, Ctx* cx,
                       const ClickEvent*) {
        Act(self, cx, InputAction::Copy);
        if (self->state) {
            InputCloseEditMenu(self->state, cx->app, cx->win);
        }
    }
    static void OnPaste(InputTouchSelectionState* self, Ctx* cx,
                        const ClickEvent*) {
        Act(self, cx, InputAction::Paste);
    }
    static void OnSelectAll(InputTouchSelectionState* self, Ctx* cx,
                            const ClickEvent*) {
        if (self->state) {
            InputSelectAllFromEditMenu(self->state, cx->app, cx->win);
            Notify(cx);
        }
    }

    // SelectionHandles::listen: the drag begins on the handle under the
    // pointer, which takes the press from the text underneath, and its moves
    // and its release follow it wherever it goes.
    static void Press(InputTouchSelectionState* self, Ctx* cx,
                      const MouseDownEvent* ev, SelectionEdge edge) {
        if (!self->state || !ev || ev->button != MouseButton::Left) {
            return;
        }
        WindowPreventDefault(cx);
        WindowStopPropagation(cx);
        InputBeginEdgeDrag(self->state, cx->app, cx->win, edge, {ev->x, ev->y});
        Notify(cx);
    }
    static void OnStartDown(InputTouchSelectionState* self, Ctx* cx,
                            const MouseDownEvent* ev) {
        Press(self, cx, ev, SelectionEdge::Start);
    }
    static void OnEndDown(InputTouchSelectionState* self, Ctx* cx,
                          const MouseDownEvent* ev) {
        Press(self, cx, ev, SelectionEdge::End);
    }
    static void OnDragMove(InputTouchSelectionState* self, Ctx* cx,
                           const DragMoveEvent* ev) {
        if (self->state && ev && self->state->touchDragging) {
            InputUpdateEdgeDrag(self->state, cx->app, cx->win,
                                {ev->event.x, ev->event.y});
            Notify(cx);
        }
    }
    static void OnUp(InputTouchSelectionState* self, Ctx* cx,
                     const MouseUpEvent*) {
        if (self->state && self->state->touchDragging) {
            InputEndEdgeDrag(self->state, cx->app, cx->win);
            Notify(cx);
        }
    }
};

// SelectionHandles::paint: each handle as the frame paints it, read from
// the selection then, so it sits on the text as it is now.
struct InputTouchHandlesPaint {
    InputState* state = nullptr;
    Rgba color = {};
};

static void PaintInputTouchHandles(PaintCtx* ctx, El*, void* user) {
    auto* p = (InputTouchHandlesPaint*)user;
    TouchSelectionSnapshot snap = {};
    if (!p || !ctx->window ||
        !InputTouchSelection(p->state, ctx->window, &snap) || snap.IsEmpty()) {
        return;
    }
    PaintTouchHandles(ctx, snap, p->color);
}

static void InputTouchSelectionLayer(Ctx* cx, El* e, Str id,
                                     InputState* state) {
    // The platform draws the handles and the menu. The selection itself,
    // including the one a long press made, stays.
    if (NativeTouchSelectionOn(cx->app)) {
        return;
    }
    TouchSelectionSnapshot snap = {};
    if (!state || !cx->win || !InputTouchSelection(state, cx->win, &snap)) {
        return;
    }
    Entity<InputTouchSelectionState> ent =
        ElementStateEntity<InputTouchSelectionState>(
            cx, id, StrL("component::InputTouchSelection"));
    InputTouchSelectionState* st = ent.Get(cx);
    if (!st) {
        return;
    }
    st->state = state;
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);

    if (!snap.IsEmpty()) {
        auto* paint = ArenaNew<InputTouchHandlesPaint>(a);
        paint->state = state;
        paint->color = th.selection;
        paint->color.a = 255;
        WinSize size = WindowSize(cx->win);
        Bounds window = {0, 0, size.dipW, size.dipH};
        El* handles =
            Div(a)->Fixed()->Left(0)->Top(0)->W(window.w)->H(window.h);
        handles->customPaint = &PaintInputTouchHandles;
        handles->customUser = paint;
        for (SelectionEdge edge : {SelectionEdge::Start, SelectionEdge::End}) {
            Bounds caret = snap.Edge(edge);
            if (!snap.IsEdgeVisible(edge) ||
                !window.Contains({caret.x, caret.y})) {
                continue;
            }
            Bounds hit = TouchHandle::HitBounds(edge, caret);
            bool start = edge == SelectionEdge::Start;
            El* knob = Div(a)
                           ->Fixed()
                           ->Left(hit.x)
                           ->Top(hit.y)
                           ->W(hit.w)
                           ->H(hit.h)
                           ->PathClick(start ? StrL("touch-handle-start")
                                             : StrL("touch-handle-end"))
                           ->SuppressTextSelection()
                           ->StopMouseDown();
            knob->OnMouseDown(
                start ? ListenTo(ent, &InputTouchSelectionState::OnStartDown)
                      : ListenTo(ent, &InputTouchSelectionState::OnEndDown));
            knob->OnDragMove(
                ListenTo(ent, &InputTouchSelectionState::OnDragMove));
            knob->OnMouseUp(ListenTo(ent, &InputTouchSelectionState::OnUp));
            knob->OnMouseUpOut(ListenTo(ent, &InputTouchSelectionState::OnUp));
            handles->Child(knob);
        }
        e->Child(handles->DeferredLayer(kPaintLayerPopup));
    }

    InputContextMenuCapabilities caps = InputContextMenuCapabilities::Of(state);
    bool editable = caps.IsEditable();
    bool copyable = caps.IsCopyable();
    // Offered whenever the text can change, without peeking at the
    // clipboard: an empty clipboard pastes nothing.
    bool pasteable = editable;
    Str text = InputValue(state);
    Selection sel = state->selectedRange;
    bool allSelected =
        sel.start == 0 && sel.end == len(text) && len(state->extraCursors) == 0;
    bool selectable = len(text) > 0 && !allSelected;
    TouchSelectionOverlay* overlay =
        TouchSelectionOverlay::New(cx, StrL("input-touch-selection"))
            ->Snapshot(snap);
    if (editable && copyable) {
        overlay->Item(Tr("Input.Cut"),
                      ListenTo(ent, &InputTouchSelectionState::OnCut));
    }
    if (copyable) {
        overlay->Item(Tr("Input.Copy"),
                      ListenTo(ent, &InputTouchSelectionState::OnCopy));
    }
    if (pasteable) {
        overlay->Item(Tr("Input.Paste"),
                      ListenTo(ent, &InputTouchSelectionState::OnPaste));
    }
    if (selectable) {
        overlay->Item(Tr("Input.Select All"),
                      ListenTo(ent, &InputTouchSelectionState::OnSelectAll));
    }
    if (El* menu = overlay->IntoEl()) {
        e->Child(menu);
    }
}

Editor* Editor::New(Ctx* cx, InputState* state) {
    return New(cx, StrL("editor"), state);
}

Editor* Editor::New(Ctx* cx, Str id, InputState* state) {
    Editor* editor = ArenaNew<Editor>(cx->a);
    editor->a = cx->a;
    editor->cx = cx;
    editor->id = id;
    editor->state = state;
    return editor;
}

Editor* Editor::H(float value) {
    height = value;
    return this;
}

Editor* Editor::Font(float value) {
    fontSize = value;
    return this;
}
Editor* Editor::FontFamily(Str family) {
    fontFamily = family;
    return this;
}

Editor* Editor::Appearance(bool value) {
    appearance = value;
    return this;
}

Editor* Editor::Bordered(bool value) {
    bordered = value;
    return this;
}

Editor* Editor::Disabled(bool value) {
    disabled = value;
    return this;
}

Editor* Editor::Readonly(bool value) {
    readonly = value;
    return this;
}

Editor* Editor::TabIndex(int value) {
    tabIndex = value;
    return this;
}

Editor* Editor::Role(AccessibilityRole value) {
    accessibilityRole = value;
    return this;
}

Editor* Editor::AriaLabel(Str value) {
    ariaLabel = value;
    return this;
}
Editor* Editor::AccessibilityId(Str value) {
    accessibilityId = value;
    return this;
}

Editor* Editor::Language(Str value) {
    language = value;
    return this;
}

Editor* Editor::Decorations(const TextSpan* runs, int n) {
    decorations = runs;
    nDecorations = n;
    return this;
}

Editor* Editor::ActiveLine(bool value) {
    activeLine = value;
    return this;
}

Editor* Editor::IndentGuides(bool value) {
    indentGuides = value;
    return this;
}

Editor* Editor::Searchable(bool value) {
    searchable = value;
    return this;
}

Editor* Editor::Diagnostics(const Diagnostic* items, int n) {
    diagnostics = items;
    nDiagnostics = n;
    return this;
}

Editor* Editor::Folding(bool value) {
    folding = value;
    return this;
}

Editor* Editor::WithSize(UiSize value) {
    size = value;
    return this;
}

Editor* Editor::Refine(const gpui::Style& value, uint32_t fields) {
    StyleApplyFields(&style, value, fields);
    styleFields |= fields;
    return this;
}

static void InputSizeMetrics(const Ctx* cx, UiSize size, float* h, float* padX,
                             float* padY, float* font);

GutterStyle GutterStyle::WithGap(float value, bool rems) const {
    GutterStyle out = *this;
    out.hasGap = true;
    out.gap = value;
    out.gapInRems = rems;
    return out;
}

GutterStyle GutterStyle::WithLineNumberColor(Rgba value) const {
    GutterStyle out = *this;
    out.hasLineNumberColor = true;
    out.lineNumberColor = value;
    return out;
}

GutterStyle GutterStyle::WithActiveLineNumberColor(Rgba value) const {
    GutterStyle out = *this;
    out.hasActiveLineNumberColor = true;
    out.activeLineNumberColor = value;
    return out;
}

GutterStyle GutterStyle::WithLineNumberFontFamily(Str value) const {
    GutterStyle out = *this;
    out.hasFontFamily = true;
    out.fontFamily = value;
    return out;
}

GutterStyle GutterStyle::WithLineNumberFontSize(float value, bool rems) const {
    GutterStyle out = *this;
    out.hasFontSize = true;
    out.fontSize = value;
    out.fontSizeInRems = rems;
    return out;
}

void GutterStyle::ApplyOverrides(const GutterStyle& value) {
    if (value.hasGap) *this = WithGap(value.gap, value.gapInRems);
    if (value.hasLineNumberColor) {
        *this = WithLineNumberColor(value.lineNumberColor);
    }
    if (value.hasActiveLineNumberColor) {
        *this = WithActiveLineNumberColor(value.activeLineNumberColor);
    }
    if (value.hasFontFamily) *this = WithLineNumberFontFamily(value.fontFamily);
    if (value.hasFontSize) {
        *this = WithLineNumberFontSize(value.fontSize, value.fontSizeInRems);
    }
}

Editor* Editor::GutterStyle(const component::GutterStyle& value) {
    gutterStyle.ApplyOverrides(value);
    return this;
}

El* Editor::IntoEl() {
    if (!state) return Div(a);
    state->kind = InputKind::Editor;
    state->mode.kind = LayoutModeKind::CodeEditor;
    InputSetEditability(state, disabled, readonly);
    state->pasteHandler = !disabled && !readonly ? onPaste : nullptr;
    state->pasteHandlerData = state->pasteHandler ? onPasteData : nullptr;

    Highlighter* highlighter = Highlighter::New(cx, id, state);
    highlighter->Searchable(searchable)
        ->ActiveLine(activeLine)
        ->IndentGuides(indentGuides)
        ->Folding(folding)
        ->Decorations(decorations, nDecorations)
        ->Diagnostics(diagnostics, nDiagnostics);
    if (language.s) highlighter->Language(language);
    if (height > 0 || height == kFill) highlighter->H(height);
    if (fontSize > 0) highlighter->Font(fontSize);
    highlighter->FontFamily(fontFamily);
    highlighter->gutterStyle = &gutterStyle;
    // set_editor_paddings: input_py above and below, input_px on the right,
    // and input_px held to 6 at the gutter. The size
    // changes those insets. It does not change the code font or the line
    // height, which the highlighter keeps as the mono face at 1.5.
    if (state->editorPaddingsSet) {
        highlighter->editorPad = state->editorPaddings;
    } else {
        float unusedH = 0, padX = 0, padY = 0, unusedFont = 0;
        InputSizeMetrics(cx, size, &unusedH, &padX, &padY, &unusedFont);
        float narrow = std::min(padX, 6.f);
        bool left = state->gutterSide == Side::Left;
        highlighter->editorPad =
            Edges::New(left ? narrow : padX, left ? padX : narrow, padY, padY);
    }
    InputAccessibility access = InputAccessibility::New(&accessibilityRole)
                                    .WithValueExposed(true);
    if (ariaLabel.s) {
        access = access.WithLabel(ariaLabel);
    }
    if (accessibilityId.s) {
        access = access.WithAccessibilityId(accessibilityId);
    }
    InputSetAccessibility(state, access);
    El* element = highlighter->IntoEl();

    const Theme& theme = ThemeNow(cx->app);
    // input.rs: a nonzero index is a tab group on the frame, so the field
    // and anything focusable inside it move together. Zero keeps drawing
    // order. The index is not put on the text handle alone.
    if (tabIndex != 0) {
        element->TabGroup()->TabIndex(tabIndex);
    }
    // The base fades its own text, so the frame fades part by part.
    if (appearance) {
        element->Bg(disabled ? BackgroundOpacity(Background(theme.inputBg),
                                                 kDisabledOpacity)
                             : Background(theme.inputBg));
    }
    if (bordered) {
        element
            ->Border(1, disabled
                            ? RgbaOpacity(theme.inputBorder, kDisabledOpacity)
                            : theme.inputBorder)
            ->Radius(theme.radius);
    }
    if (styleFields) element->Refine(style, styleFields);

    InputTouchSelectionLayer(cx, element, id, state);
    BindInputContextMenu(cx, element, id, state, disabled, contextMenu,
                         contextMenuData);
    return element;
}

Input* Input::New(Ctx* cx, Str id, InputState* state) {
    Arena* a = cx->a;
    Input* i = ArenaNew<Input>(a);
    i->a = a;
    i->cx = cx;
    i->id = id;
    i->state = state;
    return i;
}
Input* Input::Label(Str s) {
    label = s;
    return this;
}
Input* Input::Prefix(El* el) {
    prefix = el;
    return this;
}
Input* Input::Suffix(El* el) {
    suffix = el;
    return this;
}
Input* Input::TabIndex(int value) {
    tabIndex = value;
    return this;
}
Input* Input::W(float v) {
    width = v;
    return this;
}
Input* Input::OnChange(Listener fn) {
    onChange = fn;
    return this;
}

Input* Input::OnFocus(Listener fn) {
    onFocus = fn;
    return this;
}
static El* DefaultInputTokenRender(Ctx* cx, const InlineTokenContext* ctx,
                                   void*) {
    return InputToken::New(cx, *ctx)->IntoEl();
}
Input* Input::WithSize(UiSize s) {
    size = s;
    return this;
}
Input* Input::Align(InputAlign v) {
    align = v;
    return this;
}
Input* Input::Disabled(bool v) {
    disabled = v;
    if (state) InputSetEditability(state, v, state->readonly);
    return this;
}
Input* Input::Readonly(bool v) {
    readonly = v;
    if (state) {
        InputSetEditability(state, state->disabled, v);
    }
    return this;
}
Input* Input::ContentType(InputContentType value) {
    contentType = value;
    hasContentType = true;
    return this;
}
Input* Input::Role(AccessibilityRole value) {
    accessibilityRole = value;
    hasAccessibilityRole = true;
    return this;
}
Input* Input::AccessibilityId(Str value) {
    accessibilityId = value;
    return this;
}
Input* Input::AriaLabel(Str value) {
    ariaLabel = value;
    return this;
}
Input* Input::Cleanable(bool v) {
    cleanable = v;
    return this;
}
Input* Input::Masked(bool v) {
    masked = v;
    return this;
}
Input* Input::MaskToggle(bool v) {
    maskToggle = v;
    return this;
}
Input* Input::Appearance(bool v) {
    appearance = v;
    return this;
}
Input* Input::FocusRing(bool v) {
    focusRing = v;
    return this;
}
Input* Input::TextColor(Rgba c) {
    textColor = c;
    hasTextColor = true;
    return this;
}
Input* Input::FontFamily(Str family) {
    fontFamily = family;
    return this;
}
Input* Input::OnClear(Listener fn) {
    onClear = fn;
    return this;
}

// input.rs cleanable: the X calls state.clean and puts the focus back on
// the field. A caller that set OnClear owns the click instead.
static void ClearInput(void*, Ctx* cx, const ClickEvent*, int64_t arg) {
    InputState* state = (InputState*)(intptr_t)arg;
    if (!state || !cx) {
        return;
    }
    InputClean(state, cx->app, cx->win);
    InputFocus(state, cx->app, cx->win);
}
Input* Input::OnToggleMask(Listener fn) {
    onToggleMask = fn;
    return this;
}

// input_h / input_px / input_py / input_text_size, by size. A custom text
// size is in pixels, so undo the rem scaling performed during layout.
static void InputSizeMetrics(const Ctx* cx, UiSize size, float* h, float* padX,
                             float* padY, float* font) {
    *h = UiInputHeight(cx, size);
    *padX = UiInputPadX(size);
    *padY = UiInputPadY(size);
    *font = UiInputFontPx(size);
    if (size == UiSize::Size) *font = FontPx(cx, *font);
}

static AccessibilityRole InputAccessibilityRole(bool hasContentType,
                                                InputContentType contentType) {
    if (!hasContentType) {
        return AccessibilityRole::TextInput;
    }
    switch (contentType) {
        case InputContentType::TelephoneNumber:
            return AccessibilityRole::PhoneNumberInput;
        case InputContentType::EmailAddress:
            return AccessibilityRole::EmailInput;
        case InputContentType::Url:
            return AccessibilityRole::UrlInput;
        case InputContentType::Password:
        case InputContentType::NewPassword:
            return AccessibilityRole::PasswordInput;
        case InputContentType::DateTime:
            return AccessibilityRole::DateTimeInput;
        case InputContentType::Birthdate:
            return AccessibilityRole::DateInput;
        default:
            return AccessibilityRole::TextInput;
    }
}

static bool InputContentIsSecret(bool hasContentType,
                                 InputContentType contentType) {
    return hasContentType && (contentType == InputContentType::Password ||
                              contentType == InputContentType::NewPassword);
}

// content_type.rs::ns_text_content_type. These are WHATWG autocomplete names,
// which are also the values GPUI's NSTextContent adapter publishes on macOS.
// What an Input or a Textarea hands its state each frame: the paste hook
// (only while the field is editable) and how inline tokens render, click and
// hover. `F` is the builder; both carry the same hook fields.
template <typename F>
static void ApplyFieldHooks(InputState* state, const F& f, bool editable,
                            bool secret) {
    state->pasteHandler = editable ? f.onPaste : nullptr;
    state->pasteHandlerData = state->pasteHandler ? f.onPasteData : nullptr;
    InputSetTokenPresentation(
        state, f.tokenRenderer ? f.tokenRenderer : &DefaultInputTokenRender,
        f.tokenRendererUser, f.tokenClick, f.tokenClickUser, secret);
    InputSetTokenHoverPresentation(state, f.tokenHover, f.tokenHoverUser);
}

// The field's accessibility record: its role, the name (the placeholder when
// nothing names it), the placeholder, an automation id, and whether the value
// is exposed.
static void SetFieldAccessibility(InputState* state, AccessibilityRole role,
                                  Str name, Str accessibilityId,
                                  bool valueExposed, bool hasExpanded,
                                  bool expanded) {
    InputAccessibility access = InputAccessibility::New(&role);
    if (!name.s && state->placeholder.s) {
        name = state->placeholder;
    }
    if (name.s) {
        access = access.WithLabel(name);
    }
    if (state->placeholder.s) {
        access = access.WithPlaceholder(state->placeholder);
    }
    if (accessibilityId.s) {
        access = access.WithAccessibilityId(accessibilityId);
    }
    access = access.WithValueExposed(valueExposed);
    if (hasExpanded) access = access.WithExpanded(expanded);
    InputSetAccessibility(state, access);
}

static Str InputNativeContentType(bool present, InputContentType value) {
    if (!present) return {};
    switch (value) {
        case InputContentType::Name:
            return StrL("name");
        case InputContentType::NamePrefix:
            return StrL("honorific-prefix");
        case InputContentType::GivenName:
            return StrL("given-name");
        case InputContentType::MiddleName:
            return StrL("additional-name");
        case InputContentType::FamilyName:
            return StrL("family-name");
        case InputContentType::NameSuffix:
            return StrL("honorific-suffix");
        case InputContentType::Nickname:
            return StrL("nickname");
        case InputContentType::JobTitle:
            return StrL("organization-title");
        case InputContentType::OrganizationName:
            return StrL("organization");
        case InputContentType::Location:
            return StrL("location");
        case InputContentType::FullStreetAddress:
            return StrL("street-address");
        case InputContentType::StreetAddressLine1:
            return StrL("address-line1");
        case InputContentType::StreetAddressLine2:
            return StrL("address-line2");
        case InputContentType::AddressCity:
            return StrL("address-level2");
        case InputContentType::AddressState:
            return StrL("address-level1");
        case InputContentType::AddressCityAndState:
            return StrL("address-level1+2");
        case InputContentType::Sublocality:
            return StrL("address-level3");
        case InputContentType::CountryName:
            return StrL("country-name");
        case InputContentType::PostalCode:
            return StrL("postal-code");
        case InputContentType::TelephoneNumber:
            return StrL("tel");
        case InputContentType::EmailAddress:
            return StrL("email");
        case InputContentType::Url:
            return StrL("url");
        case InputContentType::CreditCardNumber:
            return StrL("cc-number");
        case InputContentType::CreditCardName:
            return StrL("cc-name");
        case InputContentType::CreditCardGivenName:
            return StrL("cc-given-name");
        case InputContentType::CreditCardMiddleName:
            return StrL("cc-additional-name");
        case InputContentType::CreditCardFamilyName:
            return StrL("cc-family-name");
        case InputContentType::CreditCardSecurityCode:
            return StrL("cc-csc");
        case InputContentType::CreditCardExpiration:
            return StrL("cc-exp");
        case InputContentType::CreditCardExpirationMonth:
            return StrL("cc-exp-month");
        case InputContentType::CreditCardExpirationYear:
            return StrL("cc-exp-year");
        case InputContentType::CreditCardType:
            return StrL("cc-type");
        case InputContentType::Username:
            return StrL("username");
        case InputContentType::Password:
            return StrL("password");
        case InputContentType::NewPassword:
            return StrL("new-password");
        case InputContentType::OneTimeCode:
            return StrL("one-time-code");
        case InputContentType::ShipmentTrackingNumber:
            return StrL("shipment-tracking-number");
        case InputContentType::FlightNumber:
            return StrL("flight-number");
        case InputContentType::DateTime:
            return StrL("date-time");
        case InputContentType::Birthdate:
            return StrL("bday");
        case InputContentType::BirthdateDay:
            return StrL("bday-day");
        case InputContentType::BirthdateMonth:
            return StrL("bday-month");
        case InputContentType::BirthdateYear:
            return StrL("bday-year");
        case InputContentType::CellularEid:
        case InputContentType::CellularImei:
            return {};
    }
    return {};
}

Input* Input::List(component::List* suggestions) {
    suggestionList = suggestions;
    return this;
}

Input* Input::List(Entity<ListState> list, const ListDelegate& delegate) {
    return List(component::List::New(cx, StrL("suggestions"), list)
                    ->WithDelegate(delegate));
}

// input/list_popup.rs: queued typing and acceptance share a generation so
// closing or accepting can invalidate a query that has not started.
struct InputListPopup {
    App* app = nullptr;
    Entity<InputListPopup> self = {};
    Entity<ListState> list = {};
    ListDelegate delegate = {};
    bool delegateSet = false;
    InputState* input = nullptr;
    Bounds field = {};
    int8_t menuPlacement = -1;
    float maxItemsHeight = -1;
    Str text = {};
    Str searched = {};
    int64_t generation = 0;
    bool hasText = false;
    bool hasSearched = false;
    bool open = false;
    bool accepting = false;

    ~InputListPopup() {
        BaseDeferredPopoverSet(app, self.id, false);
        StrFree(text);
        StrFree(searched);
    }

    bool Showing(Ctx* cx) const {
        ListState* s = list.Get(cx);
        return open && input->focused && s && (s->loading || s->count > 0);
    }

    void Sync(Ctx* cx) {
        bool showing = Showing(cx);
        BaseDeferredPopoverSet(cx->app, self.id, showing);
        if (!showing) {
            menuPlacement = -1;
            maxItemsHeight = -1;
        }
    }

    void Close(Ctx* cx) {
        generation++;
        open = false;
        Sync(cx);
        Notify(cx);
    }

    void Search(Ctx* cx, Str query) {
        ListState* s = list.Get(cx);
        if (!s) return;
        Str next = StrDup(query);
        StrFree(searched);
        searched = next;
        hasSearched = true;
        ListSearchFromInput(s, cx, searched);
        ListSyncDelegate(cx, s, delegate, delegateSet);
        Sync(cx);
        Notify(cx);
    }

    static void AfterTyping(InputListPopup* m, Ctx* cx, const void*,
                            int64_t generation) {
        if (m->generation != generation || !m->input->focused) return;
        m->open = true;
        m->Search(cx, m->text);
    }

    static void OnInputEvent(InputListPopup* m, Ctx* cx, const InputEvent* ev) {
        if (ev->kind == InputEventKind::Blur) {
            m->Close(cx);
        } else if (ev->kind == InputEventKind::Change && m->input->focused) {
            Str query = StrTrim(InputValue(m->input));
            if (m->hasText && StrEq(m->text, query)) return;
            Str next = StrDup(query);
            StrFree(m->text);
            m->text = next;
            m->hasText = true;
            if (!m->accepting && cx->win) {
                WindowPost(cx->win,
                           ListenTo(m->self, &AfterTyping, ++m->generation));
            }
        }
    }

    static void EndAccepting(InputListPopup* m, Ctx*, const void*) {
        m->accepting = false;
    }

    static void OnListEvent(InputListPopup* m, Ctx* cx, const ListEvent* ev) {
        if (ev->kind == ListEventKind::Confirm && m->open) {
            if (ListState* s = m->list.Get(cx)) ListCancelSearch(s, cx);
            m->hasSearched = false;
            m->accepting = cx->win != nullptr;
            if (m->accepting) {
                WindowPost(cx->win, ListenTo(m->self, &EndAccepting));
            }
            m->Close(cx);
        } else if (ev->kind == ListEventKind::Cancel && m->open) {
            m->Close(cx);
        }
    }

    static void OnListChanged(InputListPopup* m, Ctx* cx, const EntityId*) {
        m->Sync(cx);
        Notify(cx);
    }

    static void OnPopupPress(InputListPopup*, Ctx* cx, const MouseDownEvent*) {
        WindowPreventDefault(cx);
    }

    static void OnOutsidePress(InputListPopup* m, Ctx* cx,
                               const MouseDownEvent* ev) {
        if (!m->field.Contains({ev->x, ev->y})) m->Close(cx);
    }

    static void OnAction(InputListPopup* m, Ctx* cx,
                         const InputActionCapture* capture) {
        ListState* s = m->list.Get(cx);
        if (!s || !m->input->focused) return;
        bool showing = m->Showing(cx);
        Ctx listCx = *cx;
        listCx.self = m->list.id;
        switch (capture->action) {
            case InputAction::MoveDown:
                if (showing) {
                    ListPerform(s, &listCx, ListAction::SelectNext, false);
                } else {
                    Str query = StrTrim(InputValue(m->input));
                    m->open = true;
                    m->generation++;
                    if (m->hasSearched && StrEq(m->searched, query)) {
                        if (s->count > 0) {
                            ListPerform(s, &listCx, ListAction::SelectNext,
                                        false);
                        }
                        m->Sync(cx);
                        Notify(cx);
                    } else {
                        m->Search(cx, query);
                    }
                }
                capture->consumed = m->Showing(cx);
                break;
            case InputAction::MoveUp:
                if (!showing) break;
                if (s->selected == 0) {
                    ListSetSelectedIndex(s, &listCx, -1);
                    Notify(&listCx);
                } else if (s->selected > 0) {
                    ListPerform(s, &listCx, ListAction::SelectPrev, false);
                }
                capture->consumed = true;
                break;
            case InputAction::Escape:
                if (showing) {
                    ListPerform(s, &listCx, ListAction::Cancel, false);
                    capture->consumed = true;
                }
                break;
            case InputAction::Enter:
                if (showing && s->selected >= 0 && s->selected < s->count) {
                    ListPerform(s, &listCx, ListAction::Confirm, false);
                    capture->consumed = true;
                } else {
                    m->Close(cx);
                }
                break;
            default:
                break;
        }
    }
};

struct InputListPopupSlot {
    App* app = nullptr;
    Entity<InputListPopup> menu = {};

    ~InputListPopupSlot() {
        if (menu.IsValid()) EntityDrop(app, menu.id);
    }
};

static El* AttachInputList(Ctx* cx, Str fieldId, El* field, InputState* input,
                           component::List* list, UiSize size, bool editable,
                           bool* expanded) {
    if (expanded) *expanded = false;
    if (!input) return field;
    input->onSuggestionEvent = {};
    input->captureSuggestionAction = {};
    if (!editable || !cx->win || !list || !list->state.Get(cx)) return field;

    Entity<ListState> state = list->state;
    uint32_t key =
        KeyedKey(KeyedName(cx, fieldId), HashClickId(StrL("InputListPopup")));
    key = KeyedKey(key, (uint32_t)state.id.index);
    key = KeyedKey(key, state.id.gen);
    auto* slot = FrameKeyedState<InputListPopupSlot>(cx, key);
    if (!slot->menu.IsValid()) {
        slot->app = cx->app;
        slot->menu = EntityNewState<InputListPopup>(cx->app);
        ObserveTo(cx->app, state, slot->menu, &InputListPopup::OnListChanged);
        SubscribeTo(cx->app, state, slot->menu, &InputListPopup::OnListEvent);
    }
    InputListPopup* menu = slot->menu.Get(cx);
    if (!menu) return field;
    menu->app = cx->app;
    menu->self = slot->menu;
    menu->input = input;
    menu->list = state;
    menu->delegate = list->delegate;
    menu->delegateSet = list->delegateSet;
    ListState* listState = state.Get(cx);
    listState->self = state;
    ListSyncDelegate(cx, listState, list->delegate, list->delegateSet);
    field->BoundsOut(&menu->field);
    input->onSuggestionEvent =
        ListenTo(slot->menu, &InputListPopup::OnInputEvent);
    input->captureSuggestionAction =
        ListenTo(slot->menu, &InputListPopup::OnAction);

    menu->Sync(cx);
    if (expanded) *expanded = menu->Showing(cx);
    auto* popup = Popup::New(cx, StrDup(cx->a, fmt("%s-list", fieldId)), field);
    if (menu->Showing(cx) && menu->field.w > 0) {
        list->search = nullptr;
        list->keepInputFocus = true;
        list->WithSize(size)->Padding(kDropdownListPadding);
        float maxItemsHeight = Rems(cx, 20);
        if (menu->maxItemsHeight >= 0)
            maxItemsHeight = fminf(maxItemsHeight, menu->maxItemsHeight);
        list->H(list->ContentHeight(maxItemsHeight));
        El* surface = PopoverSurface(cx, list->IntoEl()->W(menu->field.w))
                          ->StopMouseDown()
                          ->OnMouseDown(ListenTo(slot->menu,
                                                 &InputListPopup::OnPopupPress),
                                        DispatchPhase::Capture)
                          ->OnMouseDownOut(ListenTo(
                              slot->menu, &InputListPopup::OnOutsidePress));
        surface = DropdownOpen(
            cx, surface,
            MotionName(cx, StrDup(cx->a, fmt("%s-list-open", fieldId))));
        popup->Content(DropdownPlaceList(
            cx, surface, surface, &menu->menuPlacement, &menu->maxItemsHeight));
    }
    return popup->IntoEl()->W(field->style.width);
}

struct InputPaddingPress {
    InputState* state = nullptr;

    static void OnDown(InputPaddingPress* self, Ctx* cx,
                       const MouseDownEvent* ev) {
        InputState* input = self->state;
        Window* win = cx->win;
        if (!win || ev->button != MouseButton::Left || !input ||
            input->disabled ||
            InputAtPosition(&win->paint, ev->x, ev->y) == input) {
            return;
        }
        // The text box uses the editor's ordinary pointer handling. For a
        // press in the frame, honor a control's consumed press or focus.
        // Focus offered by an ancestor before bubbling is outside the frame.
        if (win->defaultPrevented ||
            (win->pressTookFocus &&
             FocusHandleContainsFocused(win, input->frameFocus))) {
            return;
        }
        if (!FocusHandleIsFocused(win, input->focus)) {
            InputFocus(input, cx->app, win);
        }
        WindowPreventDefault(cx);
    }
};

El* Input::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    // Rust's Input is the field and nothing else — `.flex().size_full()` — and
    // a label above it is the caller's own div. `Input::Label` is this tree's
    // addition, so the column only exists when one was asked for, and it is
    // the column that then carries the width. A field wrapped in a box that
    // does not carry it shrinks to its text the moment it is laid out in a
    // row rather than a column.
    El* col = label.s ? Div(a)->FlexCol()->Gap(4)->W(width) : nullptr;
    if (col) {
        col->Child(TextEl(a, label)->Font(12)->Fg(th.foreground));
    }
    bool inputFocused = state && state->focused && !disabled;
    bool focused = InputFrameFocused(cx, state, disabled);
    if (state) {
        bool editable = !disabled && !readonly && !state->readonly;
        bool secret =
            hasContentType && InputContentIsSecret(hasContentType, contentType);
        ApplyFieldHooks(state, *this, editable, secret);
    }
    if (inputFocused && !readonly && !(state && state->readonly)) {
        WindowSetTextContentType(
            cx->win, InputNativeContentType(hasContentType, contentType));
    }
    float h = 0, padX = 0, padY = 0, font = 0;
    InputSizeMetrics(cx, size, &h, &padX, &padY, &font);
    float gap = size == UiSize::Small ? 4.f : size == UiSize::Large ? 8.f : 6.f;
    InputEditorStyle editor;
    editor.foreground = hasTextColor ? textColor : th.foreground;
    editor.mutedForeground = th.mutedFg;
    editor.caret = th.caret;
    editor.selection = RgbaOpacity(th.selection, 0.4f);
    editor.fontSize = font;
    if (len(fontFamily) > 0) editor.fontFamily = FontFamilyIntern(fontFamily);
    editor.mask = masked;
    bool alignRight = align == InputAlign::Right ||
                      (align == InputAlign::Start && LayoutIsRtl(cx->app));
    editor.align = align == InputAlign::Center ? 1 : alignRight ? 2 : 0;
    // Without a content type, a masked input is a password field to screen
    // readers. An explicit content type, or a role override, still wins, and
    // a revealed field keeps the plain text role.
    bool maskedNow = masked || (state && state->masked);
    bool roleHasType = hasContentType || maskedNow;
    InputContentType roleType =
        hasContentType ? contentType : InputContentType::Password;
    AccessibilityRole role =
        hasAccessibilityRole ? accessibilityRole
                             : InputAccessibilityRole(roleHasType, roleType);
    // An input with a list is a combo box unless the caller set a role.
    // The editor copies the role when it is built, so this has to be set
    // first. Expanded is filled in once the popup knows if it is showing.
    // The editor is the control for an editable field with a list, so
    // assistive technology reaches its text and popup on one node.
    if (suggestionList && !hasAccessibilityRole) {
        bool editable = !disabled && !readonly && !(state && state->readonly);
        role = editable ? AccessibilityRole::EditableComboBox
                        : AccessibilityRole::ComboBox;
    }
    // Password content types stay private after the mask is revealed. A
    // mask that is only on right now is omitted by the editor itself.
    bool valueExposed = !InputContentIsSecret(hasContentType, contentType);
    if (state) {
        SetFieldAccessibility(state, role, ariaLabel.s ? ariaLabel : label,
                              accessibilityId, valueExposed, false, false);
    }
    // The editor owns the text role and the one focus registration.
    El* frame =
        state ? InputBase::WithSemanticOwner(cx, id, !disabled, state)
              : InputBase::New(cx, id, !disabled, AccessibilityRole::None);
    El* field = frame->FlexRowDir(cx->app)
                    ->W(col ? kFill : width)
                    ->H(h)
                    ->PadX(padX)
                    ->PadY(padY)
                    ->Gap(gap)
                    // Like input_text_size, also size content that inherits
                    // the field's font, such as a prefix icon.
                    ->Font(font)
                    ->ItemsCenter()
                    // The text element paints in the color it inherits, and
                    // a host other than Root may hand down none: the prefix
                    // and suffix take the theme foreground (or the caller's
                    // text_color) from the frame. The refinement below
                    // still wins.
                    ->Fg(hasTextColor ? textColor : th.foreground)
                    // The editor paints its own line into the field's box;
                    // a value wider than the field scrolls under it rather
                    // than spilling out past whatever is next to it.
                    ->ClipX();
    if (!disabled && state) {
        InputTrackFrameFocus(cx, field, state);
        auto press = ElementStateEntity<InputPaddingPress>(
            cx, id, StrL("component::InputPaddingPress"));
        if (InputPaddingPress* handler = press.Get(cx)) {
            handler->state = state;
            field->OnMouseDown(ListenTo(press, &InputPaddingPress::OnDown));
        }
    }
    if (tabIndex != 0) {
        field->TabGroup()->TabIndex(tabIndex);
    }
    // input.rs gates the whole focus appearance on `appearance`: a field with
    // none of its own is one somebody else has framed — a NumberInput's
    // editor, sitting inside a frame that shows the focus for it — and a ring
    // around the editor as well would say it twice.
    field->FocusRing(appearance && focusRing);
    if (appearance) {
        field->Radius(th.radius)
            ->Bg(disabled ? BackgroundOpacity(Background(th.inputBg),
                                              kDisabledOpacity)
                          : Background(th.inputBg))
            // The other half of focus_ring_style: the border takes the ring
            // colour, and the ring itself is painted outside it.
            ->Border(1, focused ? th.ring
                        : disabled
                            ? RgbaOpacity(th.inputBorder, kDisabledOpacity)
                            : th.inputBorder);
    }
    // input.rs: the prefix is one more child of the padded row, so the
    // field's own input_px is the space to its left.
    if (prefix) {
        field->Child(disabled ? Faded(prefix) : prefix);
    }
    bool hasValue = state && len(InputValue(state)) > 0;
    bool trailing = suffix || (cleanable && hasValue) || maskToggle;
    El* text = gpui::Input::New(cx, state, editor);
    if (disabled) {
        text->BindInputText(nullptr)
            ->FocusId(0)
            ->FocusOnPress(false)
            ->AriaDisabled(true);
    }
    field->Child(prefix || trailing ? Div(a)->Flex1()->Child(text) : text);
    if (maskToggle) {
        // Icon-only. The name is the action: show while the value is masked,
        // hide once it is revealed.
        field->Child(
            Button::New(cx, StrL("mask"))
                ->Text()
                ->WithSize(UiSize::XSmall)
                ->Icon(IconName::Eye)
                ->TabStop(false)
                ->AccessibilityLabel(Tr(maskedNow ? "Input.Show Password"
                                                  : "Input.Hide Password"))
                ->OnClick(onToggleMask)
                ->IntoEl()
                ->StopClick());
        if (disabled) {
            field->last->Opacity(kDisabledOpacity);
        }
    }
    if (cleanable && hasValue && !disabled) {
        Listener clear = onClear;
        if (!clear.IsValid() && state && cx->self.IsValid()) {
            clear.SetFn(&ClearInput);
            clear.view = cx->self;
            clear.arg = (int64_t)(intptr_t)state;
            clear.SetArgBound();
        }
        field->Child(ClearButton(cx)->OnClick(clear)->IntoEl()->StopClick());
    }
    if (suffix) {
        field->Child(disabled ? Faded(suffix) : suffix);
    }
    if (!disabled) {
        if (onFocus.IsValid()) {
            field->OnClick(onFocus);
        } else if (onChange.IsValid()) {
            field->OnClick(onChange);
        }
    }
    InputTouchSelectionLayer(cx, field, id, state);
    BindInputContextMenu(cx, field, id, state, disabled, contextMenu,
                         contextMenuData);
    if (suggestionList) {
        // Keep the caller's refinement on the visible field. Its wrapper
        // only gives the deferred list an anchor alongside it.
        if (!col) refiner.Apply(field);
        bool expanded = false;
        El* host = AttachInputList(
            cx, id, field, state, suggestionList, size,
            !disabled && !readonly && state && !state->readonly, &expanded);
        // Expanded reports whether the popup is showing this frame. The
        // editor element already copied the role; the expanded bit is new.
        if (state) {
            SetFieldAccessibility(state, role, ariaLabel.s ? ariaLabel : label,
                                  accessibilityId, valueExposed, true,
                                  expanded);
            text->AriaExpanded(expanded);
        }
        if (!col) return host;
        col->Child(host);
        refiner.Apply(col);
        return col;
    }
    if (state) {
        state->onSuggestionEvent = {};
        state->captureSuggestionAction = {};
    }
    if (!col) {
        refiner.Apply(field);
        return field;
    }
    col->Child(field);
    refiner.Apply(col);
    return col;
}

Textarea* Textarea::New(Ctx* cx, Str id, InputState* state) {
    Arena* a = cx->a;
    Textarea* t = ArenaNew<Textarea>(a);
    t->a = a;
    t->cx = cx;
    t->id = id;
    t->state = state;
    return t;
}
Textarea* Textarea::Rows(int n) {
    rows = n;
    return this;
}
Textarea* Textarea::WithSize(UiSize s) {
    size = s;
    return this;
}
Textarea* Textarea::H(float px) {
    height = px;
    return this;
}
Textarea* Textarea::SoftWrap(bool v) {
    softWrap = v;
    return this;
}
Textarea* Textarea::Role(AccessibilityRole value) {
    accessibilityRole = value;
    return this;
}
Textarea* Textarea::AriaLabel(Str value) {
    ariaLabel = value;
    return this;
}
Textarea* Textarea::AccessibilityId(Str value) {
    accessibilityId = value;
    return this;
}
Textarea* Textarea::Disabled(bool v) {
    disabled = v;
    if (state) InputSetEditability(state, v, state->readonly);
    return this;
}
Textarea* Textarea::Readonly(bool v) {
    readonly = v;
    if (state) InputSetEditability(state, state->disabled, v);
    return this;
}
Textarea* Textarea::Appearance(bool v) {
    appearance = v;
    return this;
}
Textarea* Textarea::Bordered(bool v) {
    bordered = v;
    return this;
}
Textarea* Textarea::FocusRing(bool v) {
    focusRing = v;
    return this;
}
Textarea* Textarea::TabIndex(int value) {
    tabIndex = value;
    return this;
}
Textarea* Textarea::OnFocus(Listener fn) {
    onFocus = fn;
    return this;
}

El* Textarea::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    bool focused = InputFrameFocused(cx, state, disabled);
    // The Input a Textarea wraps: a multi-line field takes input_py above and
    // below the rows and input_px beside them, and input_text_size for them.
    float inputH = 0, padX = 0, padY = 0, font = 0;
    InputSizeMetrics(cx, size, &inputH, &padX, &padY, &font);
    InputEditorStyle editor;
    editor.foreground = th.foreground;
    editor.mutedForeground = th.mutedFg;
    editor.background = th.inputBg;
    editor.caret = th.caret;
    editor.selection = RgbaOpacity(th.selection, 0.4f);
    editor.fontSize = font;
    if (state) {
        bool editable =
            !disabled && !readonly && !state->disabled && !state->readonly;
        ApplyFieldHooks(state, *this, editable, false);
        state->softWrap = softWrap;
        editor.measureAutoGrow = height <= 0 && height != kFill && softWrap &&
                                 state->mode.kind == LayoutModeKind::AutoGrow &&
                                 len(InputValue(state)) > 0;
        if (rows > 0 && state->mode.kind != LayoutModeKind::AutoGrow) {
            LayoutModeSetRows(&state->mode, rows);
        }
        if (cx->win && !LayoutInScratchPass()) {
            InputAutoGrowPrepare(cx, state, editor);
        }
    }
    // A row is one 1.25rem line box, like the single-line input; the border
    // sits outside the padded content, as in GPUI.
    //
    // Without a Rows() here, the state's mode decides as element.rs
    // request_layout does: every multi-line field is at least `rows` tall —
    // the configured rows, or for auto grow the content's rows capped at
    // max_rows.
    int shownRows = rows;
    if (shownRows <= 0) {
        shownRows = 1;
        if (state) {
            int modeRows = LayoutModeRows(state->mode);
            int maxRows = state->mode.maxRows;
            shownRows = maxRows > 0 && maxRows < modeRows ? maxRows : modeRows;
        }
    }
    // `.h(px(..))` or `.h(relative(1.))`: a caller that gives the editor a
    // height means it, and kFill is the relative one — the inspector's pane
    // is what asks for it. Everything else is `rows` line boxes.
    float h = height;
    if (editor.measureAutoGrow) {
        h = kAuto;
    } else if (height <= 0 && height != kFill) {
        float dpi = cx->win ? cx->win->paint.dpi : 0.f;
        float textHeight =
            InputCeilToDevicePixel((float)shownRows * Rems(cx, 1.25f), dpi);
        h = textHeight + 2 * padY + 2;
    }
    // The rows are virtualized against this, and paint only learns it after
    // the frame it measured — so the first frame of a long document would
    // build every row of it. The builder knows the box it is about to make,
    // so it says so here and paint refreshes it.
    if (state && h > 0) {
        // The rows read scrollY while they are built. Reveal before that,
        // so a resize this frame moves the caret's row with the first paint.
        float vh = h - 2 * padY;
        if (state->limitedViewH > 0) vh = std::min(vh, state->limitedViewH);
        InputRevealCaretOnResize(state, state->viewW, vh, state->lastLineH);
        state->viewH = vh;
    }
    bool interactive = state && !state->disabled && !disabled;
    if (state) {
        SetFieldAccessibility(state, accessibilityRole, ariaLabel,
                              accessibilityId, true, false, false);
    }
    // Presentational frame. The rows carry the text role.
    El* box = InputBase::New(cx, id, interactive, AccessibilityRole::None)
                  ->BindInput(interactive ? state : nullptr)
                  ->BindInputText(state)
                  ->W(kFill)
                  ->H(h)
                  ->PadX(padX)
                  ->PadY(padY)
                  ->ClipY()
                  // The bar drag finds the box again by this id in the
                  // frame that is on screen; the box is already named, so
                  // its place in the tree is what it is found by.
                  ->ScrollFromPath();
    if (state && state->scrollbarRenderer) {
        box->prePaint = &EditorScrollbarPrePaint;
    }
    if (editor.measureAutoGrow) {
        if (!box->lifecycle) box->lifecycle = ArenaNew<ElLifecycle>(a);
        box->lifecycle->layoutIntrinsicHeight = true;
    }
    El* text = gpui::Textarea::New(cx, state, editor);
    // The rows clamp the document offset and establish the layout origin.
    box->ScrollY(InputLayoutScrollY(state));
    // The stretch moves the text inside the frame. The bar stays put.
    float stretch = InputBouncePaint(state, cx->win);
    if (stretch != 0) text->PaintOffset(0, stretch);
    box->Child(text);
    if (interactive) InputTrackFrameFocus(cx, box, state);
    if (tabIndex != 0) {
        box->TabGroup()->TabIndex(tabIndex);
    }
    if (appearance) {
        box->Radius(th.radius)
            ->Bg(disabled ? BackgroundOpacity(Background(th.inputBg),
                                              kDisabledOpacity)
                          : Background(th.inputBg));
        if (bordered) {
            box->Border(1, focused ? th.ring
                           : disabled
                               ? RgbaOpacity(th.inputBorder, kDisabledOpacity)
                               : th.inputBorder)
                ->FocusRing(focusRing);
        }
    }
    InputTouchSelectionLayer(cx, box, id, state);
    BindInputContextMenu(cx, box, id, state, disabled, contextMenu,
                         contextMenuData);
    // `Scrollbar::new(..)` against `Scrollbar::vertical(..)`: a field that
    // wraps has nothing to reach sideways, and one that does not is as wide
    // as its longest row and scrolls to the end of it.
    if (!softWrap) {
        box->ScrollX(state ? state->scrollX : 0);
    }
    if (onFocus.IsValid()) {
        box->OnClick(onFocus);
    }
    refiner.Apply(box);
    return box;
}

struct NumberInputKeyBinding {
    NumberStepTarget target;
    Listener onStep;
    Listener onInc;
    Listener onDec;
};

static void CallNumberClick(Ctx* cx, Listener fn, int steps) {
    ClickEvent ev = {};
    ev.keyboard = true;
    for (int i = 0; i < steps; i++) {
        ListenerCall(cx->app, cx->win, fn, &ev);
    }
}

// Page Up and Page Down take ten steps. Up and Down are the spinbutton's
// accessibility increment, handled before this listener.
static void OnNumberInputKey(void*, Ctx* cx, const KeyEvent* ev, int64_t arg) {
    if (!ev->down || ev->shift || ev->ctrl || ev->alt || ev->platform ||
        ev->function) {
        return;
    }
    StepAction action = StepAction::Increment;
    int steps = 1;
    if (!NumberStepForKey(ev->vk, &action, &steps) ||
        steps != kNumberPageSteps) {
        return;
    }
    NumberInputKeyBinding* keys = (NumberInputKeyBinding*)(intptr_t)arg;
    if (!keys) {
        return;
    }
    Listener click =
        action == StepAction::Increment ? keys->onInc : keys->onDec;
    if (click.IsValid()) {
        CallNumberClick(cx, click, steps);
    } else {
        NumberInputApplyStep(keys->target, cx->app, cx->win, action,
                             keys->onStep, steps);
    }
    const_cast<KeyEvent*>(ev)->propagate = false;
}

NumberInput* NumberInput::New(Ctx* cx, InputState* state) {
    Arena* a = cx->a;
    NumberInput* n = ArenaNew<NumberInput>(a);
    n->a = a;
    n->cx = cx;
    n->state = state;
    return n;
}
NumberInput* NumberInput::New(Ctx* cx, Str id, InputState* state) {
    NumberInput* n = New(cx, state);
    n->id = id;
    return n;
}
NumberInput* NumberInput::WithSize(UiSize s) {
    size = s;
    return this;
}
NumberInput* NumberInput::Disabled(bool v) {
    disabled = v;
    return this;
}
NumberInput* NumberInput::Appearance(bool v) {
    appearance = v;
    return this;
}
NumberInput* NumberInput::FocusRing(bool v) {
    focusRing = v;
    return this;
}
NumberInput* NumberInput::AccessibilityLabel(Str label) {
    accessibilityLabel = label;
    return this;
}
NumberInput* NumberInput::AccessibilityId(Str value) {
    accessibilityId = value;
    return this;
}
NumberInput* NumberInput::Placeholder(Str text) {
    placeholder = StrDup(a, text);
    return this;
}
NumberInput* NumberInput::Stepper(bool v) {
    showStepper = v;
    return this;
}
NumberInput* NumberInput::Suffix(El* el) {
    suffix = el;
    return this;
}
NumberInput* NumberInput::Bg(Background c) {
    bg = c;
    hasBg = true;
    return this;
}
NumberInput* NumberInput::TextColor(Rgba c) {
    textColor = c;
    hasTextColor = true;
    return this;
}
NumberInput* NumberInput::Step(double value) {
    numberStep = NumberStep::Fixed(value);
    hasNumberStep = true;
    return this;
}
NumberInput* NumberInput::StepBy(NumberStepByValueFn fn, int64_t arg) {
    numberStep = NumberStep::ByValue(fn, arg);
    hasNumberStep = true;
    return this;
}
NumberInput* NumberInput::NoStep() {
    hasNumberStep = false;
    return this;
}
NumberInput* NumberInput::Min(double value) {
    min = value;
    hasMin = true;
    return this;
}
NumberInput* NumberInput::Max(double value) {
    max = value;
    hasMax = true;
    return this;
}
NumberInput* NumberInput::OnStep(Listener fn) {
    onStep = fn;
    return this;
}
NumberInput* NumberInput::OnFocus(Listener fn) {
    onFocus = fn;
    return this;
}
NumberInput* NumberInput::W(float v) {
    width = v;
    return this;
}
NumberInput* NumberInput::OnInc(Listener fn) {
    onInc = fn;
    return this;
}
NumberInput* NumberInput::OnDec(Listener fn) {
    onDec = fn;
    return this;
}
El* NumberInput::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    if (state && len(placeholder) > 0 &&
        !StrEq(state->placeholder, placeholder)) {
        InputSetPlaceholder(state, placeholder);
    }
    // input_h for the frame, min_w_8 / min_w_6 for the step buttons: rems.
    float h = Rems(cx, 2.f), btn = Rems(cx, 2.f), font = 14;
    if (size == UiSize::Large) {
        h = Rems(cx, 2.75f);
        btn = Rems(cx, 2.f);
        font = 16;
    } else if (size == UiSize::Small) {
        h = Rems(cx, 1.5f);
        btn = Rems(cx, 1.5f);
    } else if (size == UiSize::XSmall) {
        h = Rems(cx, 1.25f);
        btn = Rems(cx, 1.5f);
        font = 12;
    }
    Rgba border = disabled ? RgbaOpacity(th.inputBorder, kDisabledOpacity)
                           : th.inputBorder;
    // number_input.rs tints the frame on focus, the same as an Input's own
    // border: the editor inside wears no appearance of its own, so the frame
    // is the only thing that can say the editor has the keyboard.
    bool focused = state && state->focused && !disabled;
    Str base = id.s ? id : StrL("number");
    NumberStepTarget target = {};
    static_cast<NumberRange&>(target) = *this;
    if (state && !state->numberMinSet) {
        state->numberHasMin = hasMin;
        state->numberMin = min;
    }
    if (state && !state->numberMaxSet) {
        state->numberHasMax = hasMax;
        state->numberMax = max;
    }
    target.state = state;
    // A step set on the state after construction replaces the builder's.
    NumberStep step = numberStep;
    bool hasStep = hasNumberStep;
    if (state && state->numberStepSet) {
        hasStep = state->numberHasFixedStep;
        if (hasStep) step = NumberStep::Fixed(state->numberFixedStep);
    }
    target.step = step;
    target.hasStep = hasStep;
    target.disabled = disabled;
    Func0 decDirect =
        NumberInputStepCallback(cx, target, StepAction::Decrement, onStep);
    Func0 incDirect =
        NumberInputStepCallback(cx, target, StepAction::Increment, onStep);
    NumberInputKeyBinding* keys = ArenaNew<NumberInputKeyBinding>(cx->a);
    keys->target = target;
    keys->onStep = onStep;
    keys->onInc = onInc;
    keys->onDec = onDec;
    // The visual frame is the UI layer; BaseNumberInput below owns the
    // spinbutton semantics and fixed three-part structure.
    El* frame = Div(a)->FlexRow()->W(width)->H(h);
    if (appearance) {
        Background fill = hasBg ? bg : Background(th.inputBg);
        if (disabled && !hasBg) {
            fill = BackgroundOpacity(fill, kDisabledOpacity);
        }
        frame->Radius(th.radius)
            ->Bg(fill)
            ->Border(1, focused && focusRing ? th.ring : border);
    } else if (hasBg) {
        frame->Radius(th.radius)->Bg(bg);
    }
    El* dec = nullptr;
    El* inc = nullptr;
    El* minus = nullptr;
    El* plus = nullptr;
    if (showStepper) {
        // The step buttons are transparent until hovered, and fill the frame.
        // `rounded_tl`/`rounded_bl` on the one and `rounded_tr`/`rounded_br` on
        // the other: only the outer corners are rounded, to follow the frame.
        // The border is a hairline inside the frame's own, so the button's
        // radius is the frame's less that.
        float stepR = appearance ? th.radius - 1.f : th.radius;
        if (stepR < 0) {
            stepR = 0;
        }
        // Both are gpui_base::Buttons that decline focus: pressing one must
        // leave the editor focused, or the frame's ring flickers on every
        // click. That is what number_input.rs pins with
        // `pressing_a_step_button_never_takes_focus_off_the_editor`.
        minus = IconEl(a, IconName::Minus, font);
        plus = IconEl(a, IconName::Plus, font);
        dec = gpui::Button::New(cx, StrL("decrement"), disabled, onDec, false)
                  ->AriaLabel(Tr("Input.Decrement"))
                  ->W(btn)
                  ->H(kFill)
                  ->Corners(stepR, 0, 0, stepR)
                  ->ItemsCenter()
                  ->JustifyCenter()
                  ->Child(minus);
        inc = gpui::Button::New(cx, StrL("increment"), disabled, onInc, false)
                  ->AriaLabel(Tr("Input.Increment"))
                  ->W(btn)
                  ->H(kFill)
                  ->Corners(0, stepR, stepR, 0)
                  ->ItemsCenter()
                  ->JustifyCenter()
                  ->Child(plus);
        if (!disabled && !onDec.IsValid()) {
            dec->OnClick(decDirect);
        }
        if (!disabled && !onInc.IsValid()) {
            inc->OnClick(incDirect);
        }
        if (!disabled) {
            Background hover = RgbaOpacity(th.inputBorder, 0.4f);
            Background pressed = RgbaOpacity(th.inputBorder, 0.6f);
            dec->HoverBg(hover)->ActiveBg(pressed);
            inc->HoverBg(hover)->ActiveBg(pressed);
        }
    }
    // The editor sits between them, centered and without its own frame.
    Input* editor = Input::New(cx, StrL("input"), state)
                        ->WithSize(size)
                        ->Align(InputAlign::Center)
                        ->Appearance(false)
                        ->Disabled(disabled)
                        ->OnFocus(onFocus);
    if (hasTextColor) {
        editor->TextColor(textColor);
    }
    if (suffix) {
        editor->Suffix(suffix);
    }
    El* content =
        gpui::NumberInput::Compose(cx, base, state, disabled, dec,
                                   Div(a)->H(kFill)->Child(editor->IntoEl()),
                                   inc, false, nullptr, showStepper);
    if (showStepper) {
        Rgba boundFg = RgbaOpacity(th.secondaryFg, kDisabledOpacity);
        minus->Fg(gpui::Button::IsDisabled(dec) ? boundFg : th.secondaryFg);
        plus->Fg(gpui::Button::IsDisabled(inc) ? boundFg : th.secondaryFg);
    }
    // Base NumberInput::accessibility_label, on the spin button. The
    // element Compose returns is that button.
    if (accessibilityLabel.s) {
        content->AriaLabel(accessibilityLabel);
    }
    if (accessibilityId.s) {
        content->AccessibilityId(accessibilityId);
    }
    // Without the listeners the keys of a disabled input go on to the page.
    if (!disabled) {
        if (onInc.IsValid()) {
            content->OnAccessibilityIncrement(onInc);
        } else {
            content->OnAccessibilityIncrement(incDirect);
        }
        if (onDec.IsValid()) {
            content->OnAccessibilityDecrement(onDec);
        } else {
            content->OnAccessibilityDecrement(decDirect);
        }
        content
            ->OnKeyDown(Listen(cx, &OnNumberInputKey, (int64_t)(intptr_t)keys));
    }
    if (state) {
        Str inputValue = InputValue(state);
        content->AriaValue(inputValue);
        double numeric = 0;
        // Read past a thousands-separator mask, as stepping does.
        if (NumberParseValue(InputUnmaskValue(a, state), &numeric)) {
            content->AriaNumericValue((float)numeric);
        }
        if (state->numberHasMin) {
            content->AriaMinNumericValue((float)state->numberMin);
        }
        if (state->numberHasMax) {
            content->AriaMaxNumericValue((float)state->numberMax);
        }
        // A step computed from the value has no single size to report, and
        // a step that cannot move the value is not reported either.
        if (hasStep && step.kind == NumberStepKind::Fixed &&
            isfinite(step.fixed) && step.fixed > 0) {
            content->AriaNumericValueStep((float)step.fixed);
        }
    }
    frame->Child(content);
    return frame;
}

OtpInput* OtpInput::New(Ctx* cx, const char* value, int len) {
    Arena* a = cx->a;
    OtpInput* o = ArenaNew<OtpInput>(a);
    o->a = a;
    o->cx = cx;
    o->value = value;
    o->len = len;
    return o;
}
OtpInput* OtpInput::New(Ctx* cx, Str id, Entity<OtpState> state) {
    OtpInput* o = New(cx, nullptr, 0);
    o->id = id;
    o->state = state;
    if (OtpState* s = state.Get(cx)) {
        o->value = OtpValue(s).s;
        o->len = s->len;
        o->slots = s->length;
        o->masked = s->masked;
        o->disabled = s->disabled;
    }
    return o;
}

OtpInput* OtpInput::Id(Str s) {
    id = s;
    return this;
}
OtpInput* OtpInput::Slots(int n) {
    slots = n;
    return this;
}
OtpInput* OtpInput::Groups(int n) {
    groups = n;
    return this;
}
OtpInput* OtpInput::Masked(bool v) {
    masked = v;
    return this;
}
OtpInput* OtpInput::Disabled(bool v) {
    disabled = v;
    return this;
}
OtpInput* OtpInput::FocusRing(bool v) {
    focusRing = v;
    return this;
}
OtpInput* OtpInput::WithSize(UiSize s) {
    size = s;
    return this;
}
OtpInput* OtpInput::CellSize(float px) {
    cellPx = px;
    return this;
}
OtpInput* OtpInput::OnFocus(Listener fn) {
    onFocus = fn;
    return this;
}

El* OtpInput::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    // otp_input.rs: input_text_size, the Input/Select ladder, and half the
    // cell for a custom Size. The masked icon follows the same size.
    // The cell is w_8 h_8 / w_11 h_11 / w_6 h_6, in rems; a custom Size is
    // pixels, and so is its text_size(v * 0.5).
    float cell = Rems(cx, 2.f), text = UiInputFontPx(size);
    if (cellPx > 0) {
        cell = cellPx;
        text = cellPx * 0.5f;
    } else if (size == UiSize::Large) {
        cell = Rems(cx, 2.75f);
    } else if (size == UiSize::Small || size == UiSize::XSmall) {
        cell = Rems(cx, 1.5f);
    }
    int nSlots = std::max(0, slots);
    int nGroups = std::min(std::max(1, groups), std::max(1, nSlots));
    int groupSize = nSlots / nGroups;
    int extra = nSlots % nGroups;
    Rgba fg = th.secondaryFg;
    // gap_5 between the groups, gap_1 inside one.
    Str rowId = id.s ? id : StrL("otp");
    El* row = (state.IsValid() ? gpui::OtpInput::New(cx, rowId, state)
                               : gpui::OtpInput::New(cx, rowId))
                  ->FocusRing(focusRing)
                  ->FlexRow()
                  ->ItemsCenter()
                  ->Gap(Rems(cx, 1.25f));
    if (disabled) {
        row->TabStop(false);
    }
    if (onFocus.IsValid() && !disabled) {
        row->OnClick(onFocus);
    }
    int i = 0;
    for (int g = 0; g < nGroups; g++) {
        El* group = Div(a)->FlexRow()->ItemsCenter()->Gap(Rems(cx, 0.25f));
        row->Child(group);
        // The first groups get one extra slot when the division is uneven.
        int end = i + groupSize + (g < extra ? 1 : 0);
        for (; i < end; i++) {
            El* box = Div(a)
                          ->W(cell)
                          ->H(cell)
                          ->ItemsCenter()
                          ->JustifyCenter()
                          ->Radius(th.radius)
                          ->Bg(th.inputBg)
                          ->Border(1, th.inputBorder);
            if (disabled) {
                box->Opacity(kDisabledOpacity);
            }
            // The caret sits in the first empty cell of a focused field, which
            // is where the next digit lands.
            OtpState* st = state.Get(cx);
            if (st && st->focused && i == st->len && !disabled &&
                OtpCursorVisible(st, cx->app)) {
                box->Border(1, th.ring);
            }
            if (value && i < len) {
                if (masked) {
                    box->Child(IconEl(a, IconName::Asterisk, text)->Fg(fg));
                } else {
                    Str ch(value + i, 1);
                    box->Child(TextEl(a, StrDup(a, ch))
                                   ->Font(cellPx > 0 ? FontPx(cx, text) : text)
                                   ->LineHeight(1.f)
                                   ->Fg(fg));
                }
            }
            group->Child(box);
        }
    }
    return row;
}

// --- SearchPanel, crates/ui/src/input/search.rs ---------------------------

// The bar's own two fields, and what it needs to remember between frames.
// The session itself lives on the field being searched, so closing the bar
// and opening it again keeps the query.
struct SearchPanelState {
    InputState query;
    InputState replacement;
    // The field the bar is over, pointed at as the bar builds. It outlives
    // the frame — a caller's member, or an entity's — so the handlers reach
    // it between frames the way Rust's WeakEntity does.
    InputState* target = nullptr;
    // The box the query field was laid out in, which the replacement field
    // below it is given so the two line up. Rust reads it in on_prepaint,
    // and this is a frame behind for the same reason any laid-out box is.
    Bounds queryBounds = {};
    bool seeded = false;
    // Whether the session was open on the last build, so opening it puts the
    // caret in the query field exactly once.
    bool wasOpen = false;
    uint64_t activationRevision = 0;
    // given_query: the query the field was given, until the user edits it.
    // The field is one line and drops the line breaks and tabs. Owned.
    Str givenQuery = {};
    bool hasGivenQuery = false;

    ~SearchPanelState() { StrFree(givenQuery); }

    static void OnQueryEvent(SearchPanelState* self, Ctx* cx,
                             const InputEvent* ev);
    static void OnReplacementEvent(SearchPanelState* self, Ctx* cx,
                                   const InputEvent* ev);
    static void OnToggleCase(SearchPanelState* self, Ctx* cx,
                             const ClickEvent*);
    static void OnToggleWholeWord(SearchPanelState* self, Ctx* cx,
                                  const ClickEvent*);
    static void OnToggleRegex(SearchPanelState* self, Ctx* cx,
                              const ClickEvent*);
    static void OnToggleRegexAction(SearchPanelState* self, Ctx* cx,
                                    const ActionEvent* ev);
    static void OnToggleReplace(SearchPanelState* self, Ctx* cx,
                                const ClickEvent*);
    static void OnPrev(SearchPanelState* self, Ctx* cx, const ClickEvent*);
    static void OnNext(SearchPanelState* self, Ctx* cx, const ClickEvent*);
    static void OnClose(SearchPanelState* self, Ctx* cx, const ClickEvent*);
    static void OnReplaceOne(SearchPanelState* self, Ctx* cx,
                             const ClickEvent*);
    static void OnReplaceAll(SearchPanelState* self, Ctx* cx,
                             const ClickEvent*);
    static void OnReplaceAction(SearchPanelState* self, Ctx* cx,
                                const ActionEvent* ev);
    static void OnKey(SearchPanelState* self, Ctx* cx, const KeyEvent* ev);
};

static constexpr const char* kSearchPanelContext = "SearchPanel";

void SearchPanelInitKeys() {
    static uint32_t bound = 0;
    if (bound == KeymapGeneration()) return;
    bound = KeymapGeneration();
    KeyBinding binding = {PlatSecondaryIsCommand() ? "cmd-alt-r" : "alt-r",
                          input::ToggleSearchRegex(), kSearchPanelContext};
    KeymapBind(&binding, 1);
}

// The query the panel's search field stands for.
static Str PanelQuery(const SearchPanelState* self) {
    return self->hasGivenQuery ? self->givenQuery : InputValue(&self->query);
}

static void PanelDropGivenQuery(SearchPanelState* self) {
    StrFree(self->givenQuery);
    self->givenQuery = {};
    self->hasGivenQuery = false;
}

// show_with_focus: the query of the session in the field, picked out.
static void PanelShow(SearchPanelState* self, Ctx* cx) {
    SearchSession* ss = &self->target->search;
    Str query = StrDup(ss->query);
    InputSetValue(&self->query, query);
    InputFocus(&self->query, cx->app, cx->win);
    InputSelectAll(&self->query, cx->app, cx->win);
    PanelDropGivenQuery(self);
    // Of line breaks and tabs alone the field shows nothing, so nobody could
    // see or clear that query.
    if (len(InputValue(&self->query)) > 0) {
        self->givenQuery = query;
        self->hasGivenQuery = true;
    } else {
        StrFree(query);
    }
    // InputSetValue does not emit a Change, so the query is updated here to
    // match the field.
    if (!StrEq(PanelQuery(self), ss->query)) {
        InputSetSearchQuery(self->target, cx->app, cx->win, PanelQuery(self),
                            ss->caseInsensitive);
    }
}

// The bar closes and the field it was over takes the caret back, which is
// what makes escape put you where you were.
static void PanelClose(SearchPanelState* self, Ctx* cx) {
    if (!self->target) {
        return;
    }
    InputCloseSearch(self->target, cx->app, cx->win);
    InputFocus(self->target, cx->app, cx->win);
}

void SearchPanelState::OnQueryEvent(SearchPanelState* self, Ctx* cx,
                                    const InputEvent* ev) {
    if (!self->target) {
        return;
    }
    if (ev->kind == InputEventKind::Change) {
        PanelDropGivenQuery(self);
        InputSetSearchQuery(self->target, cx->app, cx->win,
                            InputValue(&self->query),
                            self->target->search.caseInsensitive);
        return;
    }
    if (ev->kind == InputEventKind::PressEnter) {
        // on_action_enter: enter walks forward, shift-enter back.
        if (ev->shift) {
            InputSearchPrev(self->target, cx->app, cx->win, nullptr);
        } else {
            InputSearchNext(self->target, cx->app, cx->win, nullptr);
        }
    }
}

void SearchPanelState::OnReplacementEvent(SearchPanelState* self, Ctx* cx,
                                          const InputEvent* ev) {
    if (!self->target) {
        return;
    }
    if (ev->kind == InputEventKind::Change) {
        SearchSessionSetReplacement(&self->target->search,
                                    InputValue(&self->replacement));
        Notify(cx);
        return;
    }
    if (ev->kind == InputEventKind::PressEnter) {
        InputSearchReplaceOne(self->target, cx->app, cx->win,
                              InputValue(&self->replacement));
    }
}

void SearchPanelState::OnToggleCase(SearchPanelState* self, Ctx* cx,
                                    const ClickEvent*) {
    if (!self->target) {
        return;
    }
    SearchSession* ss = &self->target->search;
    InputSetSearchQuery(self->target, cx->app, cx->win, PanelQuery(self),
                        !ss->caseInsensitive);
}

void SearchPanelState::OnToggleWholeWord(SearchPanelState* self, Ctx* cx,
                                         const ClickEvent*) {
    if (!self->target) {
        return;
    }
    InputSetSearchWholeWord(self->target, cx->app, cx->win,
                            !self->target->search.matcher.wholeWord);
}

void SearchPanelState::OnToggleRegex(SearchPanelState* self, Ctx* cx,
                                     const ClickEvent*) {
    if (self->target) {
        InputSetSearchRegex(self->target, cx->app, cx->win,
                            !SearchSessionIsRegex(&self->target->search));
    }
}

void SearchPanelState::OnToggleRegexAction(SearchPanelState* self, Ctx* cx,
                                           const ActionEvent*) {
    OnToggleRegex(self, cx, nullptr);
}

void SearchPanelState::OnToggleReplace(SearchPanelState* self, Ctx* cx,
                                       const ClickEvent*) {
    if (self->target) {
        InputSetSearchReplaceMode(self->target, cx->app, cx->win,
                                  !self->target->search.replaceMode);
    }
}

void SearchPanelState::OnPrev(SearchPanelState* self, Ctx* cx,
                              const ClickEvent*) {
    if (self->target) {
        InputSearchPrev(self->target, cx->app, cx->win, nullptr);
    }
}

void SearchPanelState::OnNext(SearchPanelState* self, Ctx* cx,
                              const ClickEvent*) {
    if (self->target) {
        InputSearchNext(self->target, cx->app, cx->win, nullptr);
    }
}

void SearchPanelState::OnClose(SearchPanelState* self, Ctx* cx,
                               const ClickEvent*) {
    PanelClose(self, cx);
}

void SearchPanelState::OnReplaceOne(SearchPanelState* self, Ctx* cx,
                                    const ClickEvent*) {
    if (self->target) {
        InputSearchReplaceOne(self->target, cx->app, cx->win,
                              InputValue(&self->replacement));
    }
}

void SearchPanelState::OnReplaceAll(SearchPanelState* self, Ctx* cx,
                                    const ClickEvent*) {
    if (self->target) {
        InputSearchReplaceAll(self->target, cx->app, cx->win,
                              InputValue(&self->replacement));
    }
}

void SearchPanelState::OnReplaceAction(SearchPanelState* self, Ctx* cx,
                                       const ActionEvent* ev) {
    if (!self->target || !self->target->search.open ||
        !self->target->search.replaceMode) {
        const_cast<ActionEvent*>(ev)->propagate = true;
        return;
    }
    if (ev->action == input::ReplaceNext())
        OnReplaceOne(self, cx, nullptr);
    else
        OnReplaceAll(self, cx, nullptr);
}

void SearchPanelState::OnKey(SearchPanelState* self, Ctx* cx,
                             const KeyEvent* ev) {
    if (!ev->down || !self->target) {
        return;
    }
    if (ev->vk == KeyEscape) {
        // on_action_escape.
        PanelClose(self, cx);
        const_cast<KeyEvent*>(ev)->propagate = false;
        return;
    }
    if (ev->vk == KeyTab && self->target->search.replaceMode) {
        // on_action_tab / on_action_tab_prev: the two fields, and nothing
        // outside them — the focus ring never sees this tab.
        InputState* to =
            self->query.focused ? &self->replacement : &self->query;
        InputFocus(to, cx->app, cx->win);
        InputSelectAll(to, cx->app, cx->win);
        const_cast<KeyEvent*>(ev)->propagate = false;
    }
}

SearchPanel* SearchPanel::New(Ctx* cx, Str id, InputState* target) {
    Arena* a = cx->a;
    SearchPanel* p = ArenaNew<SearchPanel>(a);
    p->a = a;
    p->cx = cx;
    p->id = id;
    p->target = target;
    return p;
}

El* SearchPanel::IntoEl(El* actionRoot) {
    const Theme& th = ThemeNow(cx->app);
    // The state is the window's, keyed by the bar's id, so two editors on one
    // page each get their own.
    Entity<SearchPanelState> ent =
        ElementStateEntity<SearchPanelState>(cx, id, StrL("search-panel"));
    SearchPanelState* st = ent.Get(cx);
    if (!st || !target) {
        return Div(a);
    }
    // The bar is over a different field now: its session is that field's,
    // so an open one is a fresh opening, not the last frame's continuing.
    if (st->target != target) {
        st->wasOpen = false;
    }
    st->target = target;
    if (!st->seeded) {
        st->seeded = true;
        st->query.onChange = ListenTo(ent, &SearchPanelState::OnQueryEvent);
        st->replacement
            .onChange = ListenTo(ent, &SearchPanelState::OnReplacementEvent);
    }
    SearchSession* ss = &target->search;
    if (!ss->open) {
        st->wasOpen = false;
        return Div(a);
    }
    // Opening it puts the query in the field and picks it out, which is what
    // makes typing over it the next search rather than an edit of the last.
    // anchorOffset stays out of this. A changed query records the viewport
    // there in the same write the panel just made, and treating that as a
    // new session selects the field, so the next character replaces the one
    // just typed. Find again still bumps searchActivationRevision, and a
    // query set from code is not the one the field stands for.
    if (!st->wasOpen ||
        st->activationRevision != target->searchActivationRevision ||
        !StrEq(PanelQuery(st), ss->query)) {
        st->wasOpen = true;
        st->activationRevision = target->searchActivationRevision;
        PanelShow(st, cx);
    }
    bool hasMatches = !SearchMatcherIsEmpty(&ss->matcher);
    bool invalid = SearchMatcherIsInvalid(&ss->matcher);
    Str status =
        invalid ? Tr("Input.Invalid") : SearchMatcherLabel(a, &ss->matcher);
    bool allowReplace = InputIsReplaceable(target);
    if (!allowReplace) {
        ss->replaceMode = false;
    }

    // `v_flex().id("search-panel")`: the bar names itself, so the buttons and
    // the two fields under it are named by their place in it rather than by
    // the bar's id spelled into each one. The id is the caller's, standing in
    // for the fold upstream gets from the tree the panel is rendered in.
    El* panel =
        Div(a)
            ->Id(id)
            ->KeyContext(StrL("SearchPanel"))
            ->OnAction(input::ToggleSearchRegex(),
                       ListenTo(ent, &SearchPanelState::OnToggleRegexAction))
            ->FlexCol()
            ->W(kFill)
            ->PadY(Rems(cx, 0.5f))
            ->PadX(Rems(cx, 0.75f))
            ->Gap(Rems(cx, 0.25f))
            ->Bg(th.tokens.popover)
            ->BorderB(1, th.border)
            ->Radius(th.radius * 0.5f)
            ->OnKeyDown(ListenTo(ent, &SearchPanelState::OnKey));

    El* row = Div(a)->FlexRow()->W(kFill)->Gap(Rems(cx, 0.5f))->ItemsCenter();
    El* caseBtn = Button::New(cx, StrL("case-insensitive"))
                      ->Text()
                      ->Compact()
                      ->WithSize(UiSize::XSmall)
                      ->Icon(IconName::CaseSensitive)
                      ->Selected(!ss->caseInsensitive)
                      ->OnClick(ListenTo(ent, &SearchPanelState::OnToggleCase))
                      ->IntoEl();
    El* wordBtn =
        Button::New(cx, StrL("whole-word"))
            ->Text()
            ->Compact()
            ->WithSize(UiSize::XSmall)
            ->Icon(IconName::WholeWord)
            ->Selected(ss->matcher.wholeWord)
            ->Tooltip(Tr("Input.Whole Word"))
            ->OnClick(ListenTo(ent, &SearchPanelState::OnToggleWholeWord))
            ->IntoEl();
    El* regexBtn =
        Button::New(cx, StrL("regex"))
            ->Text()
            ->Compact()
            ->WithSize(UiSize::XSmall)
            ->Icon(IconName::Regex)
            ->Selected(ss->matcher.regex)
            ->Toggled(ss->matcher.regex)
            ->TooltipWithAction(Tr("Input.Regular Expression"),
                                input::ToggleSearchRegex(), kSearchPanelContext)
            ->OnClick(ListenTo(ent, &SearchPanelState::OnToggleRegex))
            ->IntoEl();
    El* querySuffix =
        HFlex(a)->Gap(4)->Child(caseBtn)->Child(wordBtn)->Child(regexBtn);
    El* queryBox = Div(a)->FlexRow()->Flex1()->Gap(Rems(cx, 0.25f));
    El* queryField = Input::New(cx, StrL("q"), &st->query)
                         ->WithSize(UiSize::Small)
                         ->FocusRing(false)
                         ->Suffix(querySuffix)
                         ->IntoEl()
                         ->BoundsOut(&st->queryBounds);
    if (invalid) queryField->Border(1, th.danger);
    queryBox->Child(queryField);
    row->Child(queryBox);
    if (allowReplace) {
        row->Child(
            Button::New(cx, StrL("replace-mode"))
                ->Ghost()
                ->WithSize(UiSize::XSmall)
                ->Icon(IconName::Replace)
                ->Selected(ss->replaceMode)
                ->OnClick(ListenTo(ent, &SearchPanelState::OnToggleReplace))
                ->IntoEl());
    }
    row->Child(Button::New(cx, StrL("prev"))
                   ->Ghost()
                   ->WithSize(UiSize::XSmall)
                   ->Icon(IconName::ChevronLeft)
                   ->Disabled(!hasMatches)
                   ->OnClick(ListenTo(ent, &SearchPanelState::OnPrev))
                   ->IntoEl());
    row->Child(Button::New(cx, StrL("next"))
                   ->Ghost()
                   ->WithSize(UiSize::XSmall)
                   ->Icon(IconName::ChevronRight)
                   ->Disabled(!hasMatches)
                   ->OnClick(ListenTo(ent, &SearchPanelState::OnNext))
                   ->IntoEl());
    row->Child(TextEl(a, status)
                   ->Font(14)
                   ->MinW(Rems(cx, 4.f))
                   ->Fg(hasMatches ? th.foreground : th.mutedFg));
    // div().w_7(): the gap that keeps the close button off the counter.
    row->Child(Div(a)->W(Rems(cx, 1.75f)));
    row->Child(Button::New(cx, StrL("close"))
                   ->Ghost()
                   ->WithSize(UiSize::XSmall)
                   ->Icon(IconName::WindowClose)
                   ->OnClick(ListenTo(ent, &SearchPanelState::OnClose))
                   ->IntoEl());
    panel->Child(row);

    if (ss->replaceMode && allowReplace) {
        El* row2 =
            Div(a)->FlexRow()->W(kFill)->Gap(Rems(cx, 0.5f))->ItemsCenter();
        // The replacement field is as wide as the query field above it,
        // which is what Rust's `input_width` is for. Zero on the first frame,
        // before the query field has been laid out; growing stands in.
        float w = st->queryBounds.w > 1 ? st->queryBounds.w : kFill;
        El* rep = Input::New(cx, StrL("r"), &st->replacement)
                      ->WithSize(UiSize::Small)
                      ->FocusRing(false)
                      ->W(w)
                      ->IntoEl();
        row2->Child(rep);
        row2->Child(
            Button::New(cx, StrL("replace-one"))
                ->WithSize(UiSize::Small)
                ->Label(Tr("Input.Replace"))
                ->Disabled(!hasMatches)
                ->OnClick(ListenTo(ent, &SearchPanelState::OnReplaceOne))
                ->IntoEl());
        row2->Child(
            Button::New(cx, StrL("replace-all"))
                ->WithSize(UiSize::Small)
                ->Label(Tr("Input.Replace All"))
                ->Disabled(!hasMatches)
                ->OnClick(ListenTo(ent, &SearchPanelState::OnReplaceAll))
                ->IntoEl());
        panel->Child(row2);
    }
    (actionRoot ? actionRoot : panel)
        ->OnAction(input::ReplaceNext(),
                   ListenTo(ent, &SearchPanelState::OnReplaceAction))
        ->OnAction(input::ReplaceAll(),
                   ListenTo(ent, &SearchPanelState::OnReplaceAction));
    return panel;
}

// ─── InputGroup, crates/ui/src/input/group.rs ─────────────────────────────

InputGroupAppearance InputGroupAppearance::New(const Theme& th, bool focused,
                                               bool disabled, bool invalid) {
    InputGroupAppearance out;
    bool dark = th.mode == ThemeMode::Dark;
    // `theme.input` is the input's border colour, which is what the
    // surface is tinted with.
    if (dark) {
        out.background = RgbaOpacity(th.inputBorder, 0.3f);
    } else {
        out.background = th.transparent;
    }
    // Validation remains visible when editing is disabled. Focus alone never
    // reactivates a disabled control, and never replaces its validation color.
    if (invalid) {
        out.border = th.danger;
        out.ring = RgbaOpacity(th.danger, dark ? 0.4f : 0.2f);
        out.hasRing = true;
    } else if (focused && !disabled) {
        out.border = th.ring;
        out.ring = RgbaOpacity(th.ring, 0.5f);
        out.hasRing = true;
    } else {
        out.border = th.inputBorder;
    }
    // The control and the addons fade themselves.
    if (disabled) {
        out.background = RgbaOpacity(out.background, kDisabledOpacity);
        out.border = RgbaOpacity(out.border, kDisabledOpacity);
        if (out.hasRing) {
            out.ring = RgbaOpacity(out.ring, kDisabledOpacity);
        }
    }
    return out;
}

InputGroupButton* InputGroupButton::New(Ctx* cx, Str id) {
    Arena* a = cx->a;
    InputGroupButton* b = ArenaNew<InputGroupButton>(a);
    b->a = a;
    b->cx = cx;
    b->button = Button::New(cx, id)->Ghost();
    return b;
}

InputGroupButton* InputGroupButton::Label(Str s) {
    if (button) {
        button->Label(s);
    }
    return this;
}

InputGroupButton* InputGroupButton::Icon(IconName n) {
    if (button) {
        button->Icon(n);
    }
    return this;
}

InputGroupButton* InputGroupButton::Icon(Str path) {
    if (button && path) {
        button->Icon(ButtonIcon::New(cx, Icon::Empty(cx)->Path(path)));
    }
    return this;
}

InputGroupButton* InputGroupButton::Tooltip(Str s) {
    if (button) {
        button->Tooltip(s);
    }
    return this;
}

InputGroupButton* InputGroupButton::TooltipShowDelay(int ms) {
    if (button) {
        button->TooltipShowDelay(ms);
    }
    return this;
}

InputGroupButton* InputGroupButton::AriaLabel(Str s) {
    if (button) {
        button->AccessibilityLabel(s);
    }
    return this;
}

InputGroupButton* InputGroupButton::AccessibilityId(Str value) {
    if (button) {
        button->AccessibilityId(value);
    }
    return this;
}

InputGroupButton* InputGroupButton::WithSize(UiSize s) {
    size = s;
    return this;
}

InputGroupButton* InputGroupButton::WithVariant(ButtonVariant v) {
    if (button) {
        button->WithVariant(v);
    }
    return this;
}

InputGroupButton* InputGroupButton::Disabled(bool v) {
    if (button) {
        button->Disabled(v);
    }
    return this;
}

InputGroupButton* InputGroupButton::Loading(bool v) {
    if (button) {
        button->Loading(v);
    }
    return this;
}

InputGroupButton* InputGroupButton::Outline() {
    if (button) {
        button->Outline();
    }
    return this;
}

InputGroupButton* InputGroupButton::OnClick(Listener fn) {
    if (button) {
        button->OnClick(fn);
    }
    return this;
}

InputGroupButton* InputGroupButton::Child(El* el) {
    if (button && el) {
        button->Child(el);
    }
    return this;
}

El* InputGroupButton::IntoEl() {
    return RenderInGroup(false);
}

El* InputGroupButton::RenderInGroup(bool disabled) {
    if (!button) {
        return Div(a);
    }
    const Theme& th = ThemeNow(cx->app);
    disabled = disabled || button->disabled;
    if (disabled) {
        button->Disabled(true);
    }
    bool selected = button->selected;
    bool iconOnly = !button->label.s && len(button->children) == 0 &&
                    (button->icon != IconName::None || button->buttonIcon);
    bool ghost = button->variant == ButtonVariant::Ghost && !button->outline;
    bool compact = size == UiSize::XSmall || size == UiSize::Small;
    if (compact) {
        // A compact group button is laid out as a Medium one with the content
        // row's style handed down: text_sm on a 1.25rem line, gap_1 or
        // gap_1p5, and the icon one size up from the group's.
        button->WithSize(UiSize::Medium);
        button->contentTextPx = 14.f;
        // A line height over the text size, so it follows the rem with it.
        button->contentLineH = 20.f;
        button->contentGap = Rems(cx, size == UiSize::XSmall ? 0.25f : 0.375f);
        // icon_size: XSmall -> Small, Small -> Medium.
        button->contentIconPx =
            UiIconPx(cx, size == UiSize::XSmall ? UiSize(UiSize::Small)
                                                : UiSize(UiSize::Medium));
    } else {
        button->WithSize(size);
    }
    if (ghost) {
        // The group's own ghost: no surface at rest, the muted wash under the
        // pointer — half of it in the dark — and the full muted when a
        // selected one is pressed.
        bool dark = th.mode == ThemeMode::Dark;
        Rgba hover = RgbaOpacity(th.muted, dark ? 0.5f : 1.f);
        button->Custom(ButtonCustomVariant::New(cx->app)
                           .Color(th.transparent)
                           .Foreground(th.foreground)
                           .Hover(hover)
                           .Active(selected ? th.muted : hover));
    }
    if (disabled) {
        button->FocusRing(false);
    }
    El* el = button->IntoEl();
    if (ghost && !disabled) {
        el->Fg(th.foreground);
    }
    // text_sm, font_medium, border_1, shadow_none, then the compact box: a
    // 24 or 32 square for an icon alone, otherwise that height with px_2 or
    // px_2p5, rounded to radius_tokens().sm or the radius.
    el->Font(14)->Medium()->Shadows(nullptr, 0);
    // A variant that drew no border still takes the 1px, transparent, as
    // the custom ghost's border is its transparent fill.
    if (el->style.border < 1) {
        el->Border(1, th.transparent);
    }
    if (compact) {
        // h_6 / h_8 (size_6 / size_8 alone) and px_2 / px_2p5: rems.
        float side = Rems(cx, size == UiSize::XSmall ? 1.5f : 2.f);
        float radius = size == UiSize::XSmall ? th.radius * 0.5f : th.radius;
        el->H(side)->Radius(radius);
        if (iconOnly) {
            el->W(side)->Pad(0);
        } else {
            el->PadX(Rems(cx, size == UiSize::XSmall ? 0.5f : 0.625f));
        }
    }
    refiner.Apply(el);
    return el;
}

InputGroupText* InputGroupText::New(Ctx* cx) {
    Arena* a = cx->a;
    InputGroupText* t = ArenaNew<InputGroupText>(a);
    t->a = a;
    t->cx = cx;
    return t;
}

InputGroupText* InputGroupText::Child(El* el) {
    if (el) {
        children.Append(a, el);
    }
    return this;
}

// An icon without an explicit size follows the addon's one-rem default;
// an explicit size stays with the icon (group.rs addon_child).
static El* InputGroupAddonChildEl(Arena* a, El* child) {
    if (child && child->kind == ElKind::Icon && child->style.width == kAuto &&
        child->style.height == kAuto) {
        return Div(a)->Shrink0()->Font(16)->Child(child);
    }
    return child;
}

El* InputGroupText::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    // h_flex().gap_2().text_sm() in the muted foreground.
    El* row = Div(a)
                  ->FlexRowDir(cx->app)
                  ->Gap(Rems(cx, 0.5f))
                  ->ItemsCenter()
                  ->Font(14)
                  ->Fg(th.mutedFg);
    refiner.Apply(row);
    for (El* c : children) {
        if (c) {
            row->Child(InputGroupAddonChildEl(a, c));
        }
    }
    return row;
}

InputGroupAddon* InputGroupAddon::New(Ctx* cx, Str id) {
    Arena* a = cx->a;
    InputGroupAddon* g = ArenaNew<InputGroupAddon>(a);
    g->a = a;
    g->cx = cx;
    g->id = id;
    return g;
}

InputGroupAddon* InputGroupAddon::Align(InputGroupAddonAlignment v) {
    alignment = v;
    return this;
}

InputGroupAddon* InputGroupAddon::Child(El* el) {
    if (el) {
        InputGroupAddonChild child;
        child.el = el;
        children.Append(a, child);
    }
    return this;
}

InputGroupAddon* InputGroupAddon::Child(InputGroupButton* button) {
    if (button) {
        InputGroupAddonChild child;
        child.button = button;
        children.Append(a, child);
    }
    return this;
}

El* InputGroupAddon::IntoEl() {
    return RenderInGroup(false);
}

El* InputGroupAddon::RenderInGroup(bool disabled) {
    const Theme& th = ThemeNow(cx->app);
    float inputH = 0, inputPx = 0, inputPy = 0, inputFont = 0;
    InputSizeMetrics(cx, size, &inputH, &inputPx, &inputPy, &inputFont);
    // flex_none, gap_2, py_1p5, justify_center, font_medium, the input's
    // text size, muted, and the text cursor.
    El* row = Div(a)
                  ->Id(id)
                  ->FlexRowDir(cx->app)
                  ->Gap(Rems(cx, 0.5f))
                  ->ItemsCenter()
                  ->Shrink0()
                  ->JustifyCenter()
                  ->Medium()
                  ->Font(inputFont)
                  ->Fg(th.mutedFg)
                  ->Cursor(CursorKind::IBeam);
    bool compact = size == UiSize::XSmall || size == UiSize::Small;
    row->PadY(compact ? 0.f : Rems(cx, 0.375f));
    switch (alignment) {
        case InputGroupAddonAlignment::InlineStart:
            row->PadS(Rems(cx, 0.375f), cx->app);
            break;
        case InputGroupAddonAlignment::InlineEnd:
            row->PadE(Rems(cx, 0.375f), cx->app);
            break;
        // Block addons share the control's horizontal inset.
        case InputGroupAddonAlignment::BlockStart:
            row->W(kFill)->JustifyFlexStart()->PadX(inputPx)->PadT(
                Rems(cx, 0.5f));
            break;
        case InputGroupAddonAlignment::BlockEnd:
            row->W(kFill)->JustifyFlexStart()->PadX(inputPx)->PadB(
                Rems(cx, 0.5f));
            break;
    }
    refiner.Apply(row);
    for (const InputGroupAddonChild& c : children) {
        El* child = c.button ? c.button->RenderInGroup(disabled)
                             : InputGroupAddonChildEl(a, c.el);
        // An InputGroupButton is told that it is disabled and fades itself.
        row->Child(disabled && !c.button ? Faded(child) : child);
    }
    return row;
}

InputGroup* InputGroup::New(Ctx* cx, Str id) {
    Arena* a = cx->a;
    InputGroup* g = ArenaNew<InputGroup>(a);
    g->a = a;
    g->cx = cx;
    g->id = id;
    return g;
}

InputGroup* InputGroup::Input(component::Input* control) {
    input = control;
    textarea = nullptr;
    return this;
}

InputGroup* InputGroup::Input(Textarea* control) {
    textarea = control;
    input = nullptr;
    return this;
}

InputGroup* InputGroup::Addon(InputGroupAddon* addon) {
    if (addon) {
        addons.Append(a, addon);
    }
    return this;
}

InputGroup* InputGroup::Disabled(bool v) {
    disabled = v;
    return this;
}

InputGroup* InputGroup::Readonly(bool v) {
    readonly = v;
    return this;
}

InputGroup* InputGroup::Invalid(bool v) {
    invalid = v;
    return this;
}

InputGroup* InputGroup::FocusRing(bool v) {
    focusRing = v;
    return this;
}

InputGroup* InputGroup::AriaLabel(Str label) {
    ariaLabel = label;
    return this;
}
InputGroup* InputGroup::AccessibilityId(Str value) {
    accessibilityId = value;
    return this;
}

InputGroup* InputGroup::WithSize(UiSize s) {
    size = s;
    return this;
}

struct InputGroupHost {
    InputState* target = nullptr;

    static void OnDown(InputGroupHost* self, Ctx* cx, const MouseDownEvent*) {
        if (self && self->target) {
            InputFocus(self->target, cx->app, cx->win);
        }
    }
};

// A colour cannot overshoot its target, so the theme curve is clamped.
// MotionValue samples the ease before it returns, so the copy just before
// the call is the one this frame uses.
static Easing gInputGroupEase = Easing::EaseOut();

static float InputGroupEase(float t) {
    return ClampF01(gInputGroupEase.Sample(t));
}

El* InputGroup::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    InputState* state = nullptr;
    bool controlDisabled = false;
    bool multiline = false;
    // The control's own style wins over the group's presets, so it is
    // applied after them rather than by the control.
    ElRefiner controlStyle = {};
    if (input) {
        controlStyle = input->refiner;
        input->refiner = {};
        state = input->state;
        controlDisabled = input->disabled;
        input->WithSize(size)
            ->Appearance(false)
            ->FocusRing(false)
            ->Disabled(disabled || input->disabled)
            ->Readonly(readonly || input->readonly);
    } else if (textarea) {
        controlStyle = textarea->refiner;
        textarea->refiner = {};
        state = textarea->state;
        controlDisabled = textarea->disabled;
        multiline = true;
        textarea->Appearance(false)
            ->FocusRing(false)
            ->Disabled(disabled || textarea->disabled)
            ->Readonly(readonly || textarea->readonly);
        if (textarea->id.s == nullptr || len(textarea->id) == 0) {
            textarea->id = id;
        }
    }
    bool groupDisabled = disabled || controlDisabled;
    bool focused = state && !groupDisabled && state->HasSelectionFocus(cx->win);
    InputGroupAppearance appearance =
        InputGroupAppearance::New(th, focused, groupDisabled, invalid);
    // The border and background colours transition, duration_fast along
    // easing_move, under the group's own id; the ring outside them changes
    // at once, like the standalone input's.
    gInputGroupEase = th.motion.easingMove;
    Motion fast = MotionNew(th.motion.durationFastMs).Ease(InputGroupEase);
    Rgba border = MotionValue(cx, MotionId(id, StrL("border-color")),
                              appearance.border, fast);
    Rgba background = MotionValue(cx, MotionId(id, StrL("background-color")),
                                  appearance.background, fast);
    bool inlineStart = false, inlineEnd = false, blockStart = false,
         blockEnd = false;
    for (InputGroupAddon* addon : addons) {
        switch (addon->alignment) {
            case InputGroupAddonAlignment::InlineStart:
                inlineStart = true;
                break;
            case InputGroupAddonAlignment::InlineEnd:
                inlineEnd = true;
                break;
            case InputGroupAddonAlignment::BlockStart:
                blockStart = true;
                break;
            case InputGroupAddonAlignment::BlockEnd:
                blockEnd = true;
                break;
        }
    }
    if (input) {
        input->W(kFill);
    }

    El* frame = Div(a)
                    ->Id(id)
                    ->Role(AccessibilityRole::Group)
                    ->FlexCol()
                    ->W(kFill)
                    ->Radius(th.radius)
                    ->Border(1, border)
                    ->Bg(background)
                    ->Fg(th.foreground);
    if (ariaLabel.s) {
        frame->AriaLabel(ariaLabel);
    }
    frame->AccessibilityId(accessibilityId);
    if (!multiline && !blockStart && !blockEnd) {
        // input_h, in rems.
        float h = size == UiSize::Large    ? 2.75f
                  : size == UiSize::Small  ? 1.5f
                  : size == UiSize::XSmall ? 1.25f
                                           : 2.f;
        frame->H(Rems(cx, h));
    }
    refiner.Apply(frame);
    if (appearance.hasRing && th.focusRing && focusRing) {
        frame->Child(Div(a)
                         ->Absolute()
                         ->Top(-3)
                         ->Left(-3)
                         ->Right(-3)
                         ->Bottom(-3)
                         ->Radius(th.radius + 3)
                         ->Border(3, appearance.ring));
    }
    if (state && !groupDisabled) {
        Entity<InputGroupHost> host = ElementStateEntity<InputGroupHost>(
            cx, id, StrL("gpui::InputGroupHost"));
        if (InputGroupHost* h = host.Get(cx)) {
            h->target = state;
        }
        frame->OnMouseDown(ListenTo(host, &InputGroupHost::OnDown));
    }

    El* row = Div(a)->FlexRowDir(cx->app)->W(kFill)->ItemsCenter();
    if (!multiline && !blockStart && !blockEnd) {
        row->H(kFill);
    }
    for (InputGroupAddon* addon : addons) {
        addon->size = size;
        if (addon->alignment == InputGroupAddonAlignment::BlockStart) {
            frame->Child(addon->RenderInGroup(groupDisabled));
        }
    }
    for (InputGroupAddon* addon : addons) {
        if (addon->alignment == InputGroupAddonAlignment::InlineStart) {
            row->Child(addon->RenderInGroup(groupDisabled));
        }
    }
    if (input) {
        controlEl = input->IntoEl()->Flex1();
        // render_control: an inline addon takes over part of the control's
        // horizontal inset — pl_2 / pr_2 in place of input_px on that side —
        // and the caller's own style still wins.
        if (inlineStart) {
            controlEl->PadS(Rems(cx, 0.5f), cx->app);
        }
        if (inlineEnd) {
            controlEl->PadE(Rems(cx, 0.5f), cx->app);
        }
        controlStyle.Apply(controlEl);
        row->Child(controlEl);
    } else if (textarea) {
        controlEl = textarea->IntoEl();
        controlEl->Flex1()->MinH(Rems(cx, 4.f)); // min_h_16
        controlStyle.Apply(controlEl);
        row->Child(controlEl);
    }
    for (InputGroupAddon* addon : addons) {
        if (addon->alignment == InputGroupAddonAlignment::InlineEnd) {
            row->Child(addon->RenderInGroup(groupDisabled));
        }
    }
    frame->Child(row);
    for (InputGroupAddon* addon : addons) {
        if (addon->alignment == InputGroupAddonAlignment::BlockEnd) {
            frame->Child(addon->RenderInGroup(groupDisabled));
        }
    }
    (void)inlineStart;
    (void)inlineEnd;
    return frame;
}

} // namespace component
} // namespace gpui
