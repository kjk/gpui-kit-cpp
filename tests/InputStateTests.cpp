/* Ported from crates/base/src/input/base/state.rs, mod tests, plus the two
 * cases in movement.rs's neighbourhood that are pure logic.
 *
 * Every Rust case there is a `#[gpui::test]` built on `TestAppContext` and a
 * `VisualTestContext`: it opens a window, paints it, and then asserts. The
 * Pure state assertions are kept here: text, selection, history, providers,
 * decorations and the dependency-free editor facades. Assertions that need
 * GPUI's VisualTestContext are represented by the runtime layout/input tests
 * around them rather than by a second test-only window framework.
 *
 * The engine takes `App*` and `Window*` because it pauses a caret and asks
 * for a repaint; both are optional, so a test drives it with nulls. */

#include "Test.h"

static bool ValueIs(const InputState& s, const char* want) {
    return base::StrEq(InputValue(&s), want);
}

static bool RangeIs(const InputState& s, int start, int end) {
    return s.selectedRange.start == start && s.selectedRange.end == end;
}

// The user typing, which is what goes through the same path a key press does.
static void Type(InputState* s, const char* text) {
    InputReplaceTextInRange(s, nullptr, nullptr, nullptr, Str(text));
}

static void Act(InputState* s, InputAction action) {
    InputPerform(s, nullptr, nullptr, action, false);
}

// The input method staging a candidate: replace_and_mark_text_in_range with
// no range, which is what each keystroke of a composition does.
static void Mark(InputState* s, const char* text) {
    InputReplaceAndMarkText(s, nullptr, nullptr, nullptr, Str(text), nullptr);
}

static bool MarkIs(const InputState& s, int start, int end) {
    Selection m = {};
    if (!InputMarkedRange(&s, &m)) {
        return start < 0;
    }
    return m.start == start && m.end == end;
}

// state.rs test_mask_pattern_accepts_non_ascii_text. A mask whose
// separators are not ASCII accepts the text that fills them.
static void MaskPatternAcceptsNonAsciiText() {
    InputState s;
    InputSetMaskPattern(&s, MaskPatternNew(StrL("9999年99月")));
    Type(&s, "2024年12月");
    utassert(ValueIs(s, "2024年12月"));
}

static void MaskedRedoRestoresActualCursor() {
    InputState s;
    InputSetMaskPattern(&s, MaskPatternNew(StrL("(999)999-9999")));
    Type(&s, "1234567890");
    utassert(ValueIs(s, "(123)456-7890"));

    Act(&s, InputAction::Undo);
    utassert(ValueIs(s, ""));
    Act(&s, InputAction::Redo);
    utassert(ValueIs(s, "(123)456-7890"));
    // The caret is at the end of the masked text, not of what was typed.
    utassert(InputCursor(&s) == 13);
}

// A masked field keeps what it holds to itself: the clipboard never sees it,
// and the word motions have no boundaries to work with, since every character
// shows as the same bullet.
static void AMaskedValueStaysInTheField() {
    InputState s;
    s.masked = true;
    InputSetValue(&s, StrL("hunter2 secret"));
    InputSelectAll(&s, nullptr, nullptr);
    utassert(!InputIsCopyable(&s));
    // A cut is a copy that also deletes, so it does neither.
    Act(&s, InputAction::Cut);
    utassert(ValueIs(s, "hunter2 secret"));

    // Word-wise motion is the whole field either way.
    InputMoveTo(&s, nullptr, nullptr, 10);
    utassert(InputPreviousStartOfWord(&s) == 0);
    utassert(InputNextEndOfWord(&s) == 14);
    // And word-wise delete goes back to the start rather than stepping
    // through boundaries the reader cannot see.
    Act(&s, InputAction::DeleteToPreviousWordStart);
    utassert(ValueIs(s, "cret"));

    // The same field unmasked copies and moves by words again.
    s.masked = false;
    InputSetValue(&s, StrL("hello brave world"));
    InputMoveTo(&s, nullptr, nullptr, 11);
    utassert(InputPreviousStartOfWord(&s) == 6);
    InputSelectAll(&s, nullptr, nullptr);
    utassert(InputIsCopyable(&s));
}

// state.rs test_masked_input_redacts_ime_text. The input method reads the
// text around the caret; a masked field answers one bullet per UTF-16 unit
// of the range it actually covers, and the real text once unmasked.
static void MaskedInputRedactsImeText() {
    InputState s;
    s.masked = true;
    InputSetValue(&s, StrL("a🦀b"));
    int start = -1;
    int end = -1;
    utassert(
        base::StrEq(InputTextForRangeUtf16Temp(&s, 1, 5, &start, &end), "•••"));
    utassert(start == 1 && end == 4);

    s.masked = false;
    utassert(
        base::StrEq(InputTextForRangeUtf16Temp(&s, 1, 5, &start, &end), "🦀b"));
    utassert(start == 1 && end == 4);
}

// state.rs test_text_length_utf16. "🙂" is 2 UTF-16 units and 4 bytes; "й"
// is 1 UTF-16 unit and 2 bytes.
static void TextLengthUtf16() {
    InputState s;
    InputDefaultValue(&s, StrL("🙂 й"));
    utassert(InputTextLengthUtf16(&s) == 4);
    InputReplaceTextInRange(&s, nullptr, nullptr, nullptr, StrL("ab"));
    utassert(InputTextLengthUtf16(&s) == 6);
}

static bool ConfigEq(const TextInputConfiguration& a,
                     const TextInputConfiguration& b) {
    return a.inputAction == b.inputAction && a.autocorrect == b.autocorrect &&
           a.autocapitalize == b.autocapitalize &&
           a.suggestions == b.suggestions;
}

static bool ConfigIs(const TextInputConfiguration& c, TextInputAction action,
                     bool autocorrect, Autocapitalize caps, bool suggestions) {
    TextInputConfiguration want;
    want.inputAction = action;
    want.autocorrect = autocorrect;
    want.autocapitalize = caps;
    want.suggestions = suggestions;
    return ConfigEq(c, want);
}

// state.rs revealing_a_password_keeps_text_assistance_disabled. Flipping the
// mask is the reveal button's transition, and the configuration ignores it.
static void RevealingAPasswordKeepsTextAssistanceDisabled() {
    InputState s;
    s.masked = true;
    TextInputConfiguration hidden = InputTextInputConfiguration(&s);
    utassert(!hidden.autocorrect && !hidden.suggestions);
    utassert(hidden.autocapitalize == Autocapitalize::None);

    s.masked = !s.masked;
    utassert(ConfigEq(InputTextInputConfiguration(&s), hidden));
    s.masked = !s.masked;
    utassert(ConfigEq(InputTextInputConfiguration(&s), hidden));
}

// state.rs text_input_configuration_follows_the_input.
static void TextInputConfigurationFollowsTheInput() {
    InputState plain;
    InputState masked;
    masked.masked = true;
    InputState textarea;
    textarea.kind = InputKind::Textarea;
    InputState search;
    InputSetInputAction(&search, TextInputAction::Search);
    InputSetAutocorrect(&search, true);
    InputSetAutocapitalize(&search, Autocapitalize::Words);

    utassert(ConfigIs(InputTextInputConfiguration(&plain),
                      TextInputAction::Done, false, Autocapitalize::None,
                      false));
    utassert(ConfigIs(InputTextInputConfiguration(&masked),
                      TextInputAction::Done, false, Autocapitalize::None,
                      false));
    utassert(ConfigIs(InputTextInputConfiguration(&textarea),
                      TextInputAction::Enter, false, Autocapitalize::None,
                      false));
    TextInputConfiguration got = InputTextInputConfiguration(&search);
    utassert(got.inputAction == TextInputAction::Search);
    utassert(got.autocapitalize == Autocapitalize::Words);
    utassert(got.autocorrect);
    utassert(got.suggestions);
}

// A field taken out of the tree while it had the keyboard takes its
// registration with it: the window points at nothing rather than at a state
// that has been freed.
static void AFocusedFieldGoingTakesItsRegistrationWithIt() {
    Window win = {};
    {
        InputState s;
        InputFocus(&s, nullptr, &win);
        utassert(win.input == &s);
        utassert(win.prevInput == &s);
    }
    utassert(win.input == nullptr);
    utassert(win.prevInput == nullptr);

    // A field that blurred first has nothing left to clear.
    InputState other;
    InputFocus(&other, nullptr, &win);
    InputBlur(&other, nullptr, &win);
    utassert(win.input == nullptr);
}

// A blur given a window the field is not focused in still releases the
// window that holds it: afterwards neither window points at the field, so
// nothing is left for its destructor to miss once focusWin is gone.
static void ABlurAgainstTheWrongWindowReleasesTheRightOne() {
    Window owner = {};
    Window other = {};
    {
        InputState s;
        InputFocus(&s, nullptr, &owner);
        utassert(owner.input == &s);
        InputBlur(&s, nullptr, &other);
        utassert(!s.focused);
        utassert(s.focusWin == nullptr);
        utassert(owner.input == nullptr);
        utassert(owner.prevInput == nullptr);
        utassert(other.input == nullptr);
    }
    utassert(owner.input == nullptr);

    // With no window named at all, the owner is released just the same.
    InputState t;
    InputFocus(&t, nullptr, &owner);
    InputBlur(&t, nullptr, nullptr);
    utassert(owner.input == nullptr);
    utassert(owner.prevInput == nullptr);
}

static void WordMovement() {
    InputState s;
    InputSetValue(&s, StrL("hello brave world"));

    Act(&s, InputAction::MoveToStart);
    Act(&s, InputAction::MoveToNextWord);
    utassert(InputCursor(&s) == 5);
    Act(&s, InputAction::MoveToNextWord);
    utassert(InputCursor(&s) == 11);

    Act(&s, InputAction::MoveToEnd);
    Act(&s, InputAction::MoveToPreviousWord);
    utassert(InputCursor(&s) == 12);
    Act(&s, InputAction::MoveToPreviousWord);
    utassert(InputCursor(&s) == 6);
}

// state.rs test_set_selected_text_range. "🙂" is 2 UTF-16 units and 4 bytes.
static void Utf16Sel(const InputState& s, int* a, int* b, bool* reversed) {
    Str text = InputValue(&s);
    *a = RopeOffsetToOffsetUtf16(text, s.selectedRange.start);
    *b = RopeOffsetToOffsetUtf16(text, s.selectedRange.end);
    *reversed = s.selectionReversed;
}

static void SetSelectedTextRangeFollowsTheHandleThatMoved() {
    InputState s;
    InputSetValue(&s, StrL("\xF0\x9F\x99\x82 hello world"));
    int a = 0;
    int b = 0;
    bool reversed = false;

    InputSetSelectedTextRangeUtf16(&s, nullptr, nullptr, 3, 8);
    utassert(s.selectedRange.start == 5 && s.selectedRange.end == 10);
    Utf16Sel(s, &a, &b, &reversed);
    utassert(a == 3 && b == 8 && !reversed);

    InputSetSelectedTextRangeUtf16(&s, nullptr, nullptr, 3, 14);
    Utf16Sel(s, &a, &b, &reversed);
    utassert(a == 3 && b == 14 && !reversed);
    utassert(InputCursor(&s) == 16);

    InputSetSelectedTextRangeUtf16(&s, nullptr, nullptr, 9, 14);
    Utf16Sel(s, &a, &b, &reversed);
    utassert(a == 9 && b == 14 && reversed);
    utassert(InputCursor(&s) == 11);

    InputSetSelectedTextRangeUtf16(&s, nullptr, nullptr, 9, 14);
    Utf16Sel(s, &a, &b, &reversed);
    utassert(a == 9 && b == 14 && reversed);

    InputSetSelectedTextRangeUtf16(&s, nullptr, nullptr, 100, 9);
    Utf16Sel(s, &a, &b, &reversed);
    utassert(a == 9 && b == 14 && reversed);

    InputSetSelectedTextRangeUtf16(&s, nullptr, nullptr, 3, 8);
    InputSetSelectedTextRangeUtf16(&s, nullptr, nullptr, 2, 3);
    Utf16Sel(s, &a, &b, &reversed);
    utassert(a == 2 && b == 3 && reversed);
    utassert(InputCursor(&s) == 4);

    InputSetSelectedTextRangeUtf16(&s, nullptr, nullptr, 3, 8);
    InputSetSelectedTextRangeUtf16(&s, nullptr, nullptr, 8, 9);
    Utf16Sel(s, &a, &b, &reversed);
    utassert(a == 8 && b == 9 && !reversed);
    utassert(InputCursor(&s) == 11);

    InputSetSelectedTextRangeUtf16(&s, nullptr, nullptr, 2, 2);
    Utf16Sel(s, &a, &b, &reversed);
    utassert(a == 2 && b == 2 && !reversed);
    utassert(ValueIs(s, "\xF0\x9F\x99\x82 hello world"));
}

static void DeleteToWordAndLineBoundaries() {
    InputState s;
    InputSetValue(&s, StrL("hello brave world"));
    Act(&s, InputAction::DeleteToPreviousWordStart);
    utassert(ValueIs(s, "hello brave "));

    InputSetValue(&s, StrL("hello brave world"));
    InputSetSelectedRange(&s, nullptr, nullptr, 6, 6);
    Act(&s, InputAction::DeleteToNextWordEnd);
    utassert(ValueIs(s, "hello  world"));

    InputSetValue(&s, StrL("hello world"));
    InputSetSelectedRange(&s, nullptr, nullptr, 5, 5);
    Act(&s, InputAction::DeleteToBeginningOfLine);
    utassert(ValueIs(s, " world"));

    InputSetValue(&s, StrL("hello world"));
    InputSetSelectedRange(&s, nullptr, nullptr, 5, 5);
    Act(&s, InputAction::DeleteToEndOfLine);
    utassert(ValueIs(s, "hello"));

    s.kind = InputKind::Textarea;
    InputSetValue(&s, StrL("one\r\ntwo"));
    InputSetSelectedRange(&s, nullptr, nullptr, 3, 3);
    Act(&s, InputAction::DeleteToEndOfLine);
    utassert(ValueIs(s, "onetwo"));

    InputSetValue(&s, StrL("one\r\ntwo"));
    InputSetSelectedRange(&s, nullptr, nullptr, 5, 5);
    Act(&s, InputAction::DeleteToBeginningOfLine);
    utassert(ValueIs(s, "onetwo"));

    InputSetValue(&s, StrL("one\r\ntwo"));
    InputSetSelectedRange(&s, nullptr, nullptr, 1, 1);
    Act(&s, InputAction::DeleteToEndOfLine);
    utassert(ValueIs(s, "o\r\ntwo"));
}

static void TypeChars(InputState* s, const char* text) {
    for (const char* p = text; *p; p++) {
        InputTypeChar(s, nullptr, nullptr, (uint32_t)(uint8_t)*p);
    }
}

static bool Menu(InputState* s, InputAction action) {
    return InputCompletionAction(s, nullptr, nullptr, action);
}

static bool Menu2(InputState* s, InputAction action) {
    return InputCodeActionAction(s, nullptr, nullptr, action);
}

// ─── more than one code action provider ──────────────────────────────────

static int OneAction(void* data, Arena* a, Str text, Selection sel,
                     CodeActionItem* out, int cap) {
    (void)a;
    (void)text;
    (void)sel;
    if (cap > 0 && out) {
        out[0].title = data ? StrL("second") : StrL("first");
        out[0].range = sel;
        out[0].newText = data ? StrL("B") : StrL("A");
    }
    return 1;
}

static int gPerformed = -1;

static bool PerformIt(void* data, InputState* s, App* app, Window* win,
                      const CodeActionItem* item) {
    (void)data;
    (void)s;
    (void)app;
    (void)win;
    (void)item;
    gPerformed = item->provider;
    return true;
}

// Rust asks every registered provider and puts the answers in one list, each
// item remembering which one it came from — and performing it goes back to
// that provider.
static void EveryProviderIsAsked() {
    InputState s;
    s.kind = InputKind::Editor;
    int second = 1;
    InputAddCodeActionProvider(&s, &OneAction, nullptr);
    InputAddCodeActionProvider(&s, &OneAction, &second, &PerformIt);
    InputSetValue(&s, StrL("hello"));
    InputSetSelectedRange(&s, nullptr, nullptr, 0, 5);
    Act(&s, InputAction::ToggleCodeActions);
    utassert(s.codeActions.open && len(s.codeActions.items) == 2);
    utassert(base::StrEq(s.codeActions.items[0].title, StrL("first")));
    utassert(base::StrEq(s.codeActions.items[1].title, StrL("second")));
    utassert(s.codeActions.items[0].provider == 0);
    utassert(s.codeActions.items[1].provider == 1);

    // The one that answered performs it, if it said it would.
    gPerformed = -1;
    utassert(Menu2(&s, InputAction::MoveDown));
    utassert(Menu2(&s, InputAction::Enter));
    utassert(gPerformed == 1);
    // It took the action, so the editor wrote nothing.
    utassert(ValueIs(s, "hello"));

    // The first provider named no perform, so its edits are the editor's to
    // apply.
    Act(&s, InputAction::ToggleCodeActions);
    utassert(Menu2(&s, InputAction::Enter));
    utassert(ValueIs(s, "A"));
}

static int ManyActions(void* data, Arena* a, Str text, Selection sel,
                       CodeActionItem* out, int cap) {
    (void)a;
    (void)text;
    int total = (int)(int64_t)data;
    for (int i = 0; i < total && i < cap; i++) {
        out[i].title = StrL("action");
        out[i].range = sel;
        out[i].newText = StrL("x");
    }
    return total;
}

// Rust stores providers and each provider's response in Vecs. Neither the
// number of providers nor the number of answers stops at the port's former
// four- and thirty-two-entry tables.
static void CodeActionCollectionsGrowToTheirAnswers() {
    InputState manyProviders;
    manyProviders.kind = InputKind::Editor;
    int tags[6] = {};
    for (int i = 0; i < 6; i++) {
        tags[i] = i + 1;
        InputAddCodeActionProvider(&manyProviders, &OneAction, &tags[i]);
    }
    InputSetValue(&manyProviders, StrL("hello"));
    InputSetSelectedRange(&manyProviders, nullptr, nullptr, 0, 5);
    Act(&manyProviders, InputAction::ToggleCodeActions);
    utassert(len(manyProviders.codeActions.items) == 6);
    utassert(manyProviders.codeActions.items[5].provider == 5);

    // Materializing the provider Vec after a caller used the legacy direct
    // field keeps that provider as the first entry.
    InputState mixed;
    mixed.kind = InputKind::Editor;
    mixed.codeActionProvider = &OneAction;
    InputAddCodeActionProvider(&mixed, &OneAction, &tags[0]);
    InputSetValue(&mixed, StrL("hello"));
    InputSetSelectedRange(&mixed, nullptr, nullptr, 0, 5);
    Act(&mixed, InputAction::ToggleCodeActions);
    utassert(len(mixed.codeActions.items) == 2);
    utassert(base::StrEq(mixed.codeActions.items[0].title, StrL("first")));
    utassert(base::StrEq(mixed.codeActions.items[1].title, StrL("second")));

    InputState manyAnswers;
    manyAnswers.kind = InputKind::Editor;
    manyAnswers.codeActionProvider = &ManyActions;
    manyAnswers.codeActionData = (void*)(int64_t)73;
    InputSetValue(&manyAnswers, StrL("hello"));
    InputSetSelectedRange(&manyAnswers, nullptr, nullptr, 0, 5);
    Act(&manyAnswers, InputAction::ToggleCodeActions);
    utassert(len(manyAnswers.codeActions.items) == 73);
}

// Lsp::reset drops everything the layer was holding.
static void ResetDropsWhatTheLayerHeld() {
    InputState s;
    s.kind = InputKind::Editor;
    CompletionItem item = {};
    item.label = StrL("unwrap");
    InputPresentCompletionItems(&s, 0, StrL(""), &item, 1);
    InputPresentHover(&s, Selection{0, 2}, StrL("about it"));
    utassert(InputIsContextMenuOpen(&s));
    InputLspReset(&s);
    utassert(!InputIsContextMenuOpen(&s));
    utassert(len(s.hoverText) == 0);
    utassert(len(s.semanticTokens) == 0);
    utassert(s.documentColorsDirty && s.semanticTokensDirty);
}

// ─── the overlay seam (lsp/overlay.rs) ───────────────────────────────────

// A host presenting its own items, without a provider in sight.
static void AHostCanPresentItsOwnItems() {
    InputState s;
    s.kind = InputKind::Editor;
    InputSetValue(&s, StrL("un"));
    InputSetSelectedRange(&s, nullptr, nullptr, 2, 2);

    CompletionItem items[2] = {};
    items[0].label = StrL("unwrap");
    items[1].label = StrL("unsafe");
    uint64_t was = s.completion.revision;
    InputPresentCompletionItems(&s, 0, StrL("un"), items, 2);
    utassert(s.completion.open && len(s.completion.items) == 2);
    utassert(InputIsContextMenuOpen(&s));
    // The revision is what a host renderer diffs against, so it moves
    // whenever the content does.
    utassert(s.completion.revision != was);

    // insert_completion writes the item the host picked over the range the
    // query occupied.
    InputInsertCompletion(&s, nullptr, nullptr, &items[1], Selection{0, 2});
    utassert(ValueIs(s, "unsafe"));

    // And an empty list closes the menu rather than showing nothing.
    InputPresentCompletionItems(&s, 0, StrL(""), items, 0);
    utassert(!s.completion.open);
    utassert(!InputIsContextMenuOpen(&s));
}

// component popovers/completion_menu.rs
// hiding_an_old_menu_does_not_dismiss_a_new_completion_response. Upstream's
// hide deferred a dismissal of the editor's overlay, which could land on the
// response that replaced it; the menu here dismisses when it is hidden, so
// there is nothing left to arrive late.
static void HidingAnOldMenuDoesNotDismissANewCompletionResponse() {
    Arena* a = ArenaNew();
    Ctx cx = {nullptr, nullptr, a, {}};
    InputState editor;
    editor.kind = InputKind::Editor;
    InputSetValue(&editor, StrL("co"));
    CompletionItem item = {};
    item.label = StrL("const");

    InputPresentCompletionItems(&editor, 0, StrL("c"), &item, 1);
    component::CompletionMenu* menu =
        component::CompletionMenu::New(&cx, &editor);
    menu->UpdateQuery(0, StrL("c"));
    menu->Show(1, &item, 1);
    // The overlay observes the old request being hidden while a replacement
    // request is pending. Its dismissal must not act on the replacement
    // response that arrives next.
    menu->Hide();
    InputPresentCompletionItems(&editor, 0, StrL("co"), &item, 1);

    CompletionMenuState completion = CompletionMenuState::Of(&editor);
    // "an old menu dismissed the new response"
    utassert(completion.open);
    utassert(base::StrEq(completion.query, "co"));
    utassert(completion.nItems == 1);
    utassert(completion.nItems == 1 &&
             base::StrEq(completion.items[0].label, "const"));
    ArenaDelete(a);
}

static int gOverlayKeys = 0;
static InputOverlayKind gOverlayKind = InputOverlayKind::CodeAction;

static bool TakeEverything(void* data, InputOverlayKind kind,
                           InputAction action) {
    (void)data;
    (void)action;
    gOverlayKeys++;
    gOverlayKind = kind;
    return true;
}

// set_overlay_action_handler: the host's popover takes the keys before the
// editor's own menu does.
static void AHostCanTakeTheKeys() {
    InputState s;
    s.kind = InputKind::Editor;
    CompletionItem item = {};
    item.label = StrL("unwrap");
    InputPresentCompletionItems(&s, 0, StrL(""), &item, 1);
    utassert(s.completion.open);

    gOverlayKeys = 0;
    s.overlayAction = &TakeEverything;
    // Down would have moved the selection; the host took it instead.
    utassert(InputPerform(&s, nullptr, nullptr, InputAction::MoveDown, false));
    utassert(gOverlayKeys == 1);
    utassert(gOverlayKind == InputOverlayKind::Completion);
    utassert(s.completion.selected == 0);

    // With no handler, the menu takes it as before.
    s.overlayAction = nullptr;
    utassert(InputPerform(&s, nullptr, nullptr, InputAction::MoveDown, false));
    utassert(s.completion.selected == 0 || len(s.completion.items) == 1);

    // dismiss_lsp_overlays takes down whatever is up.
    InputDismissLspOverlays(&s);
    utassert(!InputIsContextMenuOpen(&s));
}

// ─── apply_lsp_edits ─────────────────────────────────────────────────────

// A list of edits is one undo step, and each one is resolved against the
// document the ones before it left — which is why a server sends them
// last-first.
static void AnEditListIsOneStep() {
    InputState s;
    s.kind = InputKind::Editor;
    InputSetValue(&s, StrL("hello world"));
    TextEditItem edits[2] = {};
    edits[0].range = Selection{6, 11};
    edits[0].newText = StrL("there");
    edits[1].range = Selection{0, 5};
    edits[1].newText = StrL("goodbye");
    InputApplyEdits(&s, nullptr, nullptr, edits, 2);
    utassert(ValueIs(s, "goodbye there"));
    // Each edit is its own step, the way Rust's loop over
    // `replace_text_in_range_silent` records them; the Atomic intent is what
    // keeps them from coalescing with the typing around them.
    Act(&s, InputAction::Undo);
    utassert(ValueIs(s, "hello there"));
    Act(&s, InputAction::Undo);
    utassert(ValueIs(s, "hello world"));
}

// An action that is more than one edit: the pair is what the menu performs,
// and the single-edit shorthand is what it falls back to.
static int WrappingAction(void* data, Arena* a, Str text, Selection sel,
                          CodeActionItem* out, int cap) {
    (void)data;
    (void)text;
    if (sel.IsEmpty()) {
        return 0;
    }
    if (cap > 0 && out) {
        auto* edits = (TextEditItem*)Alloc(a, (int)sizeof(TextEditItem) * 2);
        edits[0].range = Selection{sel.end, sel.end};
        edits[0].newText = StrL(")");
        edits[1].range = Selection{sel.start, sel.start};
        edits[1].newText = StrL("(");
        out[0].title = StrL("Wrap in Parentheses");
        out[0].edits = edits;
        out[0].nEdits = 2;
    }
    return 1;
}

static void ACodeActionCanBeMoreThanOneEdit() {
    InputState s;
    s.kind = InputKind::Editor;
    s.codeActionProvider = &WrappingAction;
    InputSetValue(&s, StrL("hello world"));
    InputSetSelectedRange(&s, nullptr, nullptr, 6, 11);
    Act(&s, InputAction::ToggleCodeActions);
    utassert(s.codeActions.open && len(s.codeActions.items) == 1);
    utassert(Menu2(&s, InputAction::Enter));
    utassert(ValueIs(s, "hello (world)"));
    utassert(!s.codeActions.open);
    // Two edits, two steps.
    Act(&s, InputAction::Undo);
    Act(&s, InputAction::Undo);
    utassert(ValueIs(s, "hello world"));
}

// additionalTextEdits: accepting the item writes at the caret *and* wherever
// else the item said, as one step.
static const TextEditItem kTestImport = {{0, 0}, StrL("import\n")};

static int ImportingCompletions(void* data, Str text, int offset, Str query,
                                const CompletionContext*, CompletionItem* out,
                                int cap) {
    (void)data;
    (void)text;
    (void)offset;
    (void)query;
    if (cap > 0 && out) {
        out[0].label = StrL("unwrap");
        out[0].additionalEdits = &kTestImport;
        out[0].nAdditionalEdits = 1;
    }
    return 1;
}

static void AnAcceptedItemBringsItsImport() {
    InputState s;
    s.kind = InputKind::Editor;
    s.completionProvider = &ImportingCompletions;
    InputTypeChar(&s, nullptr, nullptr, 'u');
    utassert(s.completion.open);
    utassert(Menu(&s, InputAction::Enter));
    utassert(ValueIs(s, "import\nunwrap"));
    utassert(InputCursor(&s) == len(InputValue(&s)));
    utassert(InputCursorCount(&s) == 1);
    // The insert and the import are one step.
    Act(&s, InputAction::Undo);
    utassert(ValueIs(s, "u"));
    utassert(InputCursor(&s) == 1);
    utassert(InputCursorCount(&s) == 1);
}

// overlay.rs: the import and the completed word undo together, and the
// caret ends after the word.
static void CompletionAppliesAdditionalEditsAsOneUndoStep() {
    const char* text = "<?php\n\nuse A\\Z;\n\nnew Invo;\n";
    InputState s;
    s.kind = InputKind::Editor;
    InputSetValue(&s, Str(text, (int)strlen(text)));
    int cursor = 25;
    InputSetSelectedRange(&s, nullptr, nullptr, cursor, cursor);
    TextEditItem import = {{7, 7}, StrL("use A\\Invoice;\n")};
    CompletionItem item = {};
    item.label = StrL("Invoice");
    item.additionalEdits = &import;
    item.nAdditionalEdits = 1;
    InputInsertCompletion(&s, nullptr, nullptr, &item, Selection{21, 25});
    const char* accepted =
        "<?php\n\nuse A\\Invoice;\nuse A\\Z;\n\nnew Invoice;\n";
    utassert(ValueIs(s, accepted));
    int end = (int)strlen("<?php\n\nuse A\\Invoice;\nuse A\\Z;\n\nnew Invoice");
    utassert(InputCursor(&s) == end);
    utassert(InputCursorCount(&s) == 1);
    Act(&s, InputAction::Undo);
    utassert(ValueIs(s, text));
    utassert(InputCursor(&s) == cursor);
    utassert(InputCursorCount(&s) == 1);
}

// Insertions at the start of the word keep protocol order, including a
// multi-byte character before them.
static void AdditionalEditsKeepTheirOrderAroundTheCompletedWord() {
    InputState s;
    s.kind = InputKind::Editor;
    InputSetValue(&s, StrL("ç Invo z"));
    InputSetSelectedRange(&s, nullptr, nullptr, 7, 7);
    TextEditItem edits[3] = {};
    edits[0] = {{3, 3}, StrL("a")};
    edits[1] = {{3, 3}, StrL("b")};
    edits[2] = {{8, 9}, StrL("end")};
    CompletionItem item = {};
    item.label = StrL("Invoice");
    item.additionalEdits = edits;
    item.nAdditionalEdits = 3;
    InputInsertCompletion(&s, nullptr, nullptr, &item, Selection{3, 7});
    utassert(ValueIs(s, "ç abInvoice end"));
    utassert(InputCursor(&s) == (int)strlen("ç abInvoice"));
}

// An edit that overlaps the word drops every additional edit.
static void AdditionalEditsOverTheCompletedWordAreIgnored() {
    InputState s;
    s.kind = InputKind::Editor;
    InputSetValue(&s, StrL("new Invo;"));
    InputSetSelectedRange(&s, nullptr, nullptr, 8, 8);
    TextEditItem edits[2] = {};
    edits[0] = {{0, 5}, StrL("broken")};
    edits[1] = {{9, 9}, StrL(" // ok")};
    CompletionItem item = {};
    item.label = StrL("Invoice");
    item.additionalEdits = edits;
    item.nAdditionalEdits = 2;
    InputInsertCompletion(&s, nullptr, nullptr, &item, Selection{4, 8});
    utassert(ValueIs(s, "new Invoice;"));
    utassert(InputCursor(&s) == (int)strlen("new Invoice"));
}

static void CompletionAndActionEditListsGrowPastThirtyTwo() {
    Vec<TextEditItem> additions;
    VecReserve(additions, 40);
    for (int i = 0; i < 40; i++) {
        VecAppend(additions, {Selection{0, 0}, StrL("a")});
    }

    InputState completion;
    completion.kind = InputKind::Editor;
    CompletionItem item = {};
    item.label = StrL("z");
    item.additionalEdits = additions.els;
    item.nAdditionalEdits = len(additions);
    InputPresentCompletionItems(&completion, 0, {}, &item, 1);
    InputAcceptCompletion(&completion, nullptr, nullptr);
    utassert(len(InputValue(&completion)) == 41);
    utassert(InputValue(&completion).s[40] == 'z');

    InputState action;
    action.kind = InputKind::Editor;
    CodeActionItem codeAction = {};
    codeAction.title = StrL("many edits");
    codeAction.edits = additions.els;
    codeAction.nEdits = len(additions);
    InputPresentCodeActions(&action, &codeAction, 1);
    InputPerformCodeAction(&action, nullptr, nullptr);
    utassert(len(InputValue(&action)) == 40);
}

// ─── the rest of the completion surface (lsp/completions.rs) ─────────────

static int gCompleteCalls = 0;
static int gResolveCalls = 0;

static int TestCompletions(void* data, Str text, int offset, Str query,
                           const CompletionContext*, CompletionItem* out,
                           int cap) {
    (void)data;
    (void)text;
    (void)offset;
    (void)query;
    gCompleteCalls++;
    if (cap > 0 && out) {
        // The item goes out thin, the way a server sends a thousand of them.
        out[0].label = StrL("break");
        out[0].detail = StrL("keyword");
    }
    return 1;
}

static int ManyCompletions(void* data, Str text, int offset, Str query,
                           const CompletionContext*, CompletionItem* out,
                           int cap) {
    (void)text;
    (void)offset;
    (void)query;
    int total = (int)(int64_t)data;
    for (int i = 0; i < total && i < cap; i++) {
        out[i].label = StrL("candidate");
    }
    return total;
}

static void CompletionResponsesGrowPastTheOldBuffer() {
    InputState s;
    s.kind = InputKind::Editor;
    s.completionProvider = &ManyCompletions;
    s.completionData = (void*)(int64_t)257;
    InputSetValue(&s, StrL("c"));
    InputShowCompletions(&s, nullptr, nullptr);
    utassert(s.completion.open);
    utassert(len(s.completion.items) == 257);
    utassert(base::StrEq(s.completion.items[256].label, StrL("candidate")));
}

// crates/kit/tests/input/completions.rs: a manual request. The provider
// answers before the call returns, so there is no earlier request to cancel.
struct ManualSeen {
    int calls = 0;
    CompletionTriggerKind kind = CompletionTriggerKind::TriggerCharacter;
    bool hasCharacter = false;
    int offset = -1;
    int queryLen = -1;
};

static int SeeManual(void* data, Str, int offset, Str query,
                     const CompletionContext* ctx, CompletionItem* out,
                     int cap) {
    ManualSeen* seen = (ManualSeen*)data;
    seen->calls++;
    seen->offset = offset;
    seen->queryLen = len(query);
    if (ctx) {
        seen->kind = ctx->triggerKind;
        seen->hasCharacter =
            ctx->triggerCharacter.s && len(ctx->triggerCharacter) > 0;
    }
    if (out && cap > 0) {
        out[0].label = StrL("print");
    }
    return 1;
}

static int ReviseDuringCompletion(void* data, Str, int, Str,
                                  const CompletionContext*, CompletionItem* out,
                                  int cap) {
    ((InputState*)data)->docVersion++;
    if (out && cap > 0) {
        out[0].label = StrL("print");
    }
    return 1;
}

static int BlurDuringCompletion(void* data, Str, int, Str,
                                const CompletionContext*, CompletionItem* out,
                                int cap) {
    ((Window*)data)->focusId = 99;
    if (out && cap > 0) {
        out[0].label = StrL("print");
    }
    return 1;
}

static void ArmManual(InputState* s, ManualSeen* seen) {
    s->kind = InputKind::Editor;
    s->completionProvider = &SeeManual;
    s->completionData = seen;
}

static void ShowCompletionsAsksWithoutTyping() {
    ManualSeen seen;
    InputState s;
    ArmManual(&s, &seen);
    InputSetValue(&s, StrL("pri"));
    // A multi-line editor's set_value leaves the caret at 0..0. The manual
    // request asks at the caret, so move it to the end of the prefix first.
    InputMoveTo(&s, nullptr, nullptr, len(StrL("pri")));
    utassert(InputPerform(&s, nullptr, nullptr, InputAction::ShowCompletions,
                          false));
    utassert(seen.calls == 1);
    utassert(seen.offset == 3 && seen.queryLen == 3);
    utassert(seen.kind == CompletionTriggerKind::Invoked);
    utassert(!seen.hasCharacter);
    utassert(s.completion.open);
    utassert(base::StrEq(s.completion.query, StrL("pri")));
    utassert(s.completion.triggerStart == 0);

    ManualSeen empty;
    InputState bare;
    ArmManual(&bare, &empty);
    InputSetValue(&bare, StrL("print"));
    InputMoveTo(&bare, nullptr, nullptr, 0);
    InputShowCompletions(&bare, nullptr, nullptr);
    utassert(empty.calls == 1 && empty.queryLen == 0 && empty.offset == 0);
    utassert(empty.kind == CompletionTriggerKind::Invoked &&
             !empty.hasCharacter);
    utassert(bare.completion.open);

    InputState typed;
    ArmManual(&typed, &seen);
    seen = {};
    InputTypeChar(&typed, nullptr, nullptr, 'p');
    utassert(seen.calls == 1);
    utassert(seen.kind == CompletionTriggerKind::TriggerCharacter);
    utassert(seen.hasCharacter && seen.queryLen == 1);

    ManualSeen quiet;
    InputState readonly;
    ArmManual(&readonly, &quiet);
    readonly.readonly = true;
    InputShowCompletions(&readonly, nullptr, nullptr);
    InputState disabled;
    ArmManual(&disabled, &quiet);
    disabled.disabled = true;
    InputShowCompletions(&disabled, nullptr, nullptr);
    InputState composing;
    ArmManual(&composing, &quiet);
    composing.imeMarking = true;
    InputShowCompletions(&composing, nullptr, nullptr);
    InputState inserting;
    ArmManual(&inserting, &quiet);
    inserting.silentReplace = true;
    InputShowCompletions(&inserting, nullptr, nullptr);
    InputState missing;
    missing.kind = InputKind::Editor;
    InputShowCompletions(&missing, nullptr, nullptr);
    utassert(quiet.calls == 0);
    utassert(!readonly.completion.open && !disabled.completion.open &&
             !composing.completion.open && !missing.completion.open);

    InputState plain;
    ArmManual(&plain, &quiet);
    plain.kind = InputKind::Input;
    utassert(!InputPerform(&plain, nullptr, nullptr,
                           InputAction::ShowCompletions, false));
    utassert(quiet.calls == 0);

    ManualSeen kept;
    InputState open;
    ArmManual(&open, &kept);
    InputSetValue(&open, StrL("pri"));
    InputShowCompletions(&open, nullptr, nullptr);
    utassert(kept.calls == 1 && open.completion.open);
    open.completion.selected = 2;
    InputShowCompletions(&open, nullptr, nullptr);
    utassert(kept.calls == 1 && open.completion.selected == 2);

    ManualSeen replaced;
    InputState actions;
    ArmManual(&actions, &replaced);
    actions.codeActions.open = true;
    actions.inlineCompletion.text = StrL("ghost");
    actions.inlineCompletion.asked = false;
    actions.inlineCompletion.at = 0;
    InputShowCompletions(&actions, nullptr, nullptr);
    utassert(!actions.codeActions.open);
    utassert(!InputHasInlineCompletion(&actions));
    utassert(actions.inlineCompletion.asked);
    utassert(replaced.calls == 1 && actions.completion.open);

    InputState stale;
    stale.kind = InputKind::Editor;
    stale.completionProvider = &ReviseDuringCompletion;
    stale.completionData = &stale;
    InputShowCompletions(&stale, nullptr, nullptr);
    utassert(!stale.completion.open);

    Window* win = new Window();
    ManualSeen focused;
    InputState field;
    ArmManual(&field, &focused);
    field.focus.id = 7;
    win->focusId = 1;
    InputShowCompletions(&field, nullptr, win);
    utassert(win->focusId == 7 && field.completion.open);

    InputState blurred;
    blurred.kind = InputKind::Editor;
    blurred.focus.id = 7;
    blurred.completionProvider = &BlurDuringCompletion;
    blurred.completionData = win;
    win->focusId = 7;
    InputShowCompletions(&blurred, nullptr, win);
    utassert(!blurred.completion.open);
    WindowKeyedFree(win);
    delete win;

    Arena* arena = ArenaNew();
    InputState editor;
    ArmManual(&editor, &seen);
    El* editorEl = Div(arena)->BindInput(&editor);
    El* named = Div(arena)->KeyContext(StrL("Input mode=editor"));
    InputState single;
    El* singleEl = Div(arena)->BindInput(&single);
    utassert(editorEl->style.keyContext == named->style.keyContext);
    utassert(editorEl->style.keyContext != singleEl->style.keyContext);

    InputInitKeys();
    KeyChord unused;
    utassert(!KeymapAnyBindingForAction(input::ShowCompletions(), &unused));
    KeyChord space;
    utassert(KeyChordParse(StrL("ctrl-space"), &space));
    uint32_t editorCtx = KeyContextOf(StrL("Input mode=editor"));
    uint32_t inputCtx = KeyContextOf(StrL("Input"));
    KeyMatch spaceHit = KeymapMatch(space, &editorCtx, 1);
    utassert(spaceHit.action != input::ShowCompletions());
    KeyBinding host[] = {
        {"ctrl-alt-j", input::ShowCompletions(), "Input && mode == editor"},
    };
    KeymapBind(host, 1);
    KeyChord chord;
    utassert(KeyChordParse(StrL("ctrl-alt-j"), &chord));
    KeyMatch onEditor = KeymapMatch(chord, &editorCtx, 1);
    KeyMatch onInput = KeymapMatch(chord, &inputCtx, 1);
    utassert(onEditor.action == input::ShowCompletions());
    utassert(onInput.action != input::ShowCompletions());
    ArenaDelete(arena);
}

static Str TestResolve(void* data, Arena* a, const CompletionItem* item) {
    (void)data;
    (void)item;
    gResolveCalls++;
    return StrDup(a, StrL("Exit a loop immediately."));
}

// A provider with an opinion: `:` opens the menu, which the built-in rule
// would have closed it on.
static CompletionTrigger TestTrigger(void* data, Str text, int offset,
                                     Str typed) {
    (void)data;
    (void)text;
    (void)offset;
    if (len(typed) > 0 && typed.s[0] == ':') {
        return CompletionTrigger::Open;
    }
    if (len(typed) > 0 && typed.s[0] == '#') {
        return CompletionTrigger::Close;
    }
    return CompletionTrigger::Continue;
}

static void TheProviderSaysWhenTheMenuOpens() {
    InputState s;
    s.kind = InputKind::Editor;
    s.completionProvider = &TestCompletions;
    gCompleteCalls = 0;

    // The trigger is the *typed character* path — a paste is not a trigger,
    // which is what `InputTypeChar` being the one caller says.
    InputTypeChar(&s, nullptr, nullptr, 'b');
    utassert(s.completion.open);
    // The provider is asked once, to fill the menu that opened.
    utassert(gCompleteCalls == 1);
    // Without a trigger function, the built-in rule: a word character opens
    // one, and a colon is not one of the two it knows.
    InputTypeChar(&s, nullptr, nullptr, ':');
    utassert(!s.completion.open);
    // A keystroke that closes the menu does not query the provider: the
    // decision is the trigger's, and it is made before anyone is asked.
    utassert(gCompleteCalls == 1);

    // With one, the provider's answer is what counts.
    s.completionTrigger = &TestTrigger;
    InputTypeChar(&s, nullptr, nullptr, ':');
    utassert(s.completion.open);
    utassert(gCompleteCalls == 2);
    // And what it says to close on closes it, word character or not.
    InputTypeChar(&s, nullptr, nullptr, '#');
    utassert(!s.completion.open);
    utassert(gCompleteCalls == 2);
}

static void DocumentationIsResolvedOnce() {
    InputState s;
    s.kind = InputKind::Editor;
    s.completionProvider = &TestCompletions;
    gResolveCalls = 0;
    InputTypeChar(&s, nullptr, nullptr, 'b');
    utassert(s.completion.open);

    // With no resolver, an item that came thin stays thin.
    utassert(InputCompletionDocumentation(&s).len == 0);
    utassert(gResolveCalls == 0);

    s.completionResolve = &TestResolve;
    Str doc = InputCompletionDocumentation(&s);
    utassert(base::StrEq(doc, StrL("Exit a loop immediately.")));
    utassert(gResolveCalls == 1);
    // Asked once: the answer is written back into the item, and the frame
    // after this one reads it rather than asking again.
    utassert(base::StrEq(InputCompletionDocumentation(&s),
                         StrL("Exit a loop immediately.")));
    utassert(gResolveCalls == 1);
}

// ─── inline completion (lsp/completions.rs) ──────────────────────────────

static int gInlineCalls = 0;

static Str TestInlineCompletion(void* data, Arena* a, Str text, int offset) {
    (void)data;
    (void)text;
    (void)offset;
    gInlineCalls++;
    return StrDup(a, StrL(" world"));
}

static Str LongInlineCompletion(void* data, Arena* a, Str text, int offset) {
    (void)text;
    (void)offset;
    int n = (int)(int64_t)data;
    char* out = (char*)Alloc(a, n);
    if (!out) {
        return {};
    }
    memset(out, 'x', (size_t)n);
    return Str(out, n);
}

// The provider is asked once the typing has stopped, and not before.
// completion_inserting: the write the editor makes on the reader's behalf is
// not typing, so it asks for no suggestion.
static void AnInsertIsNotTyping() {
    InputState s;
    s.kind = InputKind::Editor;
    s.inlineCompletionProvider = &TestInlineCompletion;
    CompletionItem item = {};
    item.label = StrL("unwrap");
    InputPresentCompletionItems(&s, 0, StrL(""), &item, 1);
    InputClearInlineCompletion(&s);
    InputInsertCompletion(&s, nullptr, nullptr, &item, Selection{0, 0});
    utassert(ValueIs(s, "unwrap"));
    // Nothing was scheduled by it — `asked` is still where clearing left it.
    utassert(s.inlineCompletion.asked);
}

static void TheSuggestionWaitsForTheDebounce() {
    InputState s;
    s.kind = InputKind::Editor;
    s.inlineCompletionProvider = &TestInlineCompletion;
    gInlineCalls = 0;
    Type(&s, "hello");

    // The edit scheduled it; the debounce has not run, so nothing is asked
    // and the frame is told to come back.
    utassert(InputUpdateInlineCompletion(&s, false));
    utassert(gInlineCalls == 0);
    utassert(!InputHasInlineCompletion(&s));

    // Once it is up, the provider answers and the suggestion shows.
    s.inlineCompletion.dueAt = 0;
    utassert(!InputUpdateInlineCompletion(&s, false));
    utassert(gInlineCalls == 1);
    utassert(InputHasInlineCompletion(&s));
    // And it is asked once, not once a frame.
    utassert(!InputUpdateInlineCompletion(&s, false));
    utassert(gInlineCalls == 1);
}

// The two checks Rust makes on the far side of the timer.
static void ASuggestionThatMissedItsMomentIsDropped() {
    InputState s;
    s.kind = InputKind::Editor;
    s.inlineCompletionProvider = &TestInlineCompletion;
    gInlineCalls = 0;
    Type(&s, "hello");
    // The caret moved while the debounce ran.
    InputSetSelectedRange(&s, nullptr, nullptr, 2, 2);
    s.inlineCompletion.dueAt = 0;
    utassert(!InputUpdateInlineCompletion(&s, false));
    utassert(gInlineCalls == 0);
    utassert(!InputHasInlineCompletion(&s));

    // A completion menu open over the caret is the other one.
    Type(&s, "!");
    s.inlineCompletion.dueAt = 0;
    utassert(!InputUpdateInlineCompletion(&s, true));
    utassert(gInlineCalls == 0);
}

// movement.rs move_to_with_affinity and state.rs select_to_with_affinity
// clear the displayed suggestion before changing the caret or selection.
static void MovingOrExtendingTheCaretDismissesInlineCompletion() {
    InputState s;
    s.kind = InputKind::Editor;
    s.inlineCompletionProvider = &TestInlineCompletion;
    Type(&s, "hello");
    auto show = [&]() {
        InputScheduleInlineCompletion(&s);
        s.inlineCompletion.dueAt = 0.0;
        InputUpdateInlineCompletion(&s, false);
        utassert(InputHasInlineCompletion(&s));
    };
    show();
    utassert(InputPerform(&s, nullptr, nullptr, InputAction::MoveLeft, false));
    utassert(InputCursor(&s) == 4 && !InputHasInlineCompletion(&s));

    show();
    utassert(
        InputPerform(&s, nullptr, nullptr, InputAction::SelectLeft, false));
    utassert(s.selectedRange.start == 3 && s.selectedRange.end == 4);
    utassert(!InputHasInlineCompletion(&s));

    show();
    InputSetSelectedRange(&s, nullptr, nullptr, 2, 2);
    utassert(InputCursor(&s) == 2 && !InputHasInlineCompletion(&s));
}

// Tab writes it in, escape says no to it, and an edit asks again.
static void TabAcceptsAndEscapeDeclines() {
    InputState s;
    s.kind = InputKind::Editor;
    s.inlineCompletionProvider = &TestInlineCompletion;
    Type(&s, "hello");
    s.inlineCompletion.dueAt = 0;
    InputUpdateInlineCompletion(&s, false);
    utassert(InputHasInlineCompletion(&s));

    // Escape consumes the key and drops the suggestion.
    utassert(InputPerform(&s, nullptr, nullptr, InputAction::Escape, false));
    utassert(!InputHasInlineCompletion(&s));
    utassert(ValueIs(s, "hello"));

    // With one showing, Tab writes it at the caret instead of indenting.
    gInlineCalls = 0;
    Type(&s, "!");
    s.inlineCompletion.dueAt = 0;
    InputUpdateInlineCompletion(&s, false);
    utassert(InputHasInlineCompletion(&s));
    InputSetIndentWithTab(&s, false, nullptr);
    utassert(
        InputPerform(&s, nullptr, nullptr, InputAction::IndentInline, false));
    utassert(ValueIs(s, "hello! world"));
    utassert(!InputHasInlineCompletion(&s));
    // Accepting records an edit, without triggering another suggestion.
    s.inlineCompletion.dueAt = 0;
    utassert(!InputUpdateInlineCompletion(&s, false));
    utassert(gInlineCalls == 1);
    utassert(InputPerform(&s, nullptr, nullptr, InputAction::Undo, false));
    utassert(ValueIs(s, "hello!"));
}

// Accepting clears the suggestion arena before it edits the document. A long
// suggestion therefore needs an owning copy too; the former 512-byte stack
// special case left a dangling pointer for anything larger.
static void ALongInlineCompletionSurvivesAcceptance() {
    InputState s;
    s.kind = InputKind::Editor;
    s.inlineCompletionProvider = &LongInlineCompletion;
    s.inlineCompletionData = (void*)(int64_t)700;
    Type(&s, "a");
    s.inlineCompletion.dueAt = 0;
    InputUpdateInlineCompletion(&s, false);
    utassert(InputHasInlineCompletion(&s));
    utassert(InputAcceptInlineCompletion(&s, nullptr, nullptr));
    Str value = InputValue(&s);
    utassert(len(value) == 701);
    utassert(value.s[0] == 'a' && value.s[700] == 'x');
}

// ─── range semantic tokens (lsp/semantic_tokens.rs, its own tests) ────────

static const Str kSemanticLegend[] = {StrL("keyword"), StrL("comment")};

static void TheDeltaEncodingIsUnpacked() {
    // Two tokens: "keyword" at (0, 0..4) and "comment" at (1, 2..7).
    SemanticToken toks[2] = {};
    toks[0] = {0, 0, 4, 0, 0};
    toks[1] = {1, 2, 5, 1, 0};
    SemanticSpan out[4] = {};
    int n = SemanticTokensDecode(toks, 2, kSemanticLegend, 2, out, 4);
    utassert(n == 2);
    utassert(out[0].line == 0 && out[0].col == 0 && out[0].len == 4);
    utassert(base::StrEq(out[0].name, StrL("keyword")));
    // The second token's line is relative to the first, and its column
    // starts over because the line moved.
    utassert(out[1].line == 1 && out[1].col == 2 && out[1].len == 5);
    utassert(base::StrEq(out[1].name, StrL("comment")));
}

static void ATokenOutsideTheLegendIsSkipped() {
    SemanticToken tok = {0, 0, 3, 99, 0};
    SemanticSpan out[4] = {};
    utassert(SemanticTokensDecode(&tok, 1, kSemanticLegend, 2, out, 4) == 0);
}

static void OnlyTheVisibleTokensAreResolved() {
    Str text = StrL("SELECT * FROM users\n-- a comment line\n");
    SemanticSpan toks[2] = {};
    toks[0] = {0, 0, 6, StrL("keyword")};
    toks[1] = {1, 0, 17, StrL("comment")};
    SemanticRange out[4] = {};
    // A viewport over line 0 only (bytes 0..19).
    int n = SemanticTokensForRange(toks, 2, text, Selection{0, 19}, out, 4);
    utassert(n == 1);
    utassert(out[0].range.start == 0 && out[0].range.end == 6);
    utassert(base::StrEq(out[0].name, StrL("keyword")));
}

static void TheWindowIsBinarySearched() {
    // A hundred lines of "foo bar\n", one token over "foo" on each.
    TempStr buf = AllocStrTemp(800);
    for (int i = 0; i < 100; i++) {
        memcpy(buf.s + i * 8, "foo bar\n", 8);
    }
    Str text(buf.s, 800);
    SemanticSpan toks[100] = {};
    for (int i = 0; i < 100; i++) {
        toks[i] = {i, 0, 3, StrL("keyword")};
    }
    SemanticRange out[8] = {};
    const int lineBytes = 8;
    int start = 50 * lineBytes;
    int n = SemanticTokensForRange(toks, 100, text, Selection{start, start + 3},
                                   out, 8);
    utassert(n == 1);
    utassert(out[0].range.start == start && out[0].range.end == start + 3);
    // An empty viewport before every token windows nothing in.
    utassert(SemanticTokensForRange(toks, 100, text, Selection{0, 0}, out, 8) ==
             0);
}

static int ManySemanticTokens(void* data, Str text, Selection range,
                              SemanticToken* out, int cap) {
    (void)text;
    (void)range;
    int total = (int)(int64_t)data;
    for (int i = 0; i < total && i < cap; i++) {
        out[i] = {0, (uint32_t)(i == 0 ? 0 : 1), 1, 0, 0};
    }
    return total;
}

static void SemanticTokenResponsesGrowPastTheOldBuffer() {
    const int total = 5000;
    Vec<char> text;
    VecReserve(text, total);
    text.len = total;
    memset(text.els, 'x', (size_t)total);

    InputState s;
    s.kind = InputKind::Editor;
    InputSetValue(&s, Str(text.els, len(text)));
    s.semanticTokensProvider = &ManySemanticTokens;
    s.semanticTokensData = (void*)(int64_t)total;
    s.semanticLegend = kSemanticLegend;
    s.nSemanticLegend = 2;
    InputUpdateSemanticTokens(&s);
    utassert(len(s.semanticTokens) == total);
    utassert(s.semanticTokens[total - 1].col == total - 1);
}

// ─── go to definition (input/editor/lsp/definitions.rs) ───────────────────

// A provider that answers for one word: `Duration` is defined at the top of
// the document, and `Arc` is a page on the web.
static int gDefCalls = 0;

static int TestDefinitions(void* data, Arena* a, Str text, int offset,
                           DefinitionLink* out, int cap) {
    (void)data;
    (void)a;
    gDefCalls++;
    int wa = offset, wb = offset;
    if (!TextWordRangeAt(text, offset, &wa, &wb) || wa >= wb) {
        return 0;
    }
    Str word(text.s + wa, wb - wa);
    if (base::StrEq(word, StrL("Duration"))) {
        if (cap > 0 && out) {
            out[0].origin = {wa, wb};
            out[0].uri = Str{};
            out[0].target = {0, 8};
        }
        return 1;
    }
    if (base::StrEq(word, StrL("Arc"))) {
        if (cap > 0 && out) {
            out[0].origin = {wa, wb};
            out[0].uri =
                StrL("https://doc.rust-lang.org/std/sync/struct.Arc.html");
            out[0].target = {};
        }
        return 1;
    }
    return 0;
}

static int ManyDefinitions(void* data, Arena* a, Str text, int offset,
                           DefinitionLink* out, int cap) {
    (void)a;
    (void)text;
    (void)offset;
    int total = (int)(int64_t)data;
    for (int i = 0; i < total && i < cap; i++) {
        out[i].origin = {0, 4};
        out[i].target = {i, i + 1};
    }
    return total;
}

static void DefinitionResponsesGrowPastTheOldBuffer() {
    InputState s;
    s.kind = InputKind::Editor;
    InputSetValue(&s, StrL("word"));
    s.definitionProvider = &ManyDefinitions;
    s.definitionData = (void*)(int64_t)19;
    InputHoverDefinition(&s, 1);
    utassert(len(s.hoverDef.locations) == 19);
    utassert(s.hoverDef.locations[18].target.start == 18);
}

static bool gShown = false;
static bool gShownExternal = false;

static bool TestShowDocument(void* data, Str uri, bool external,
                             Selection selection) {
    (void)data;
    (void)selection;
    // A local target names no document at all, which is what an empty uri
    // means — the host still gets first refusal on it.
    gShown = true;
    gShownExternal = external && len(uri) > 0;
    return true;
}

static void AHoveredSymbolIsAskedAboutOnce() {
    InputState s;
    s.kind = InputKind::Editor;
    InputSetValue(&s, StrL("Duration and Arc and other"));
    s.definitionProvider = &TestDefinitions;
    gDefCalls = 0;

    // The word at 2 is `Duration`, which the provider defines.
    InputHoverDefinition(&s, 2);
    utassert(gDefCalls == 1);
    utassert(len(s.hoverDef.locations) == 1);
    utassert(s.hoverDef.symbolRange.start == 0 && s.hoverDef.symbolRange
                                                          .end == 8);

    // `is_same`: while the pointer stays inside the symbol it was asked
    // about, the provider is not asked again.
    InputHoverDefinition(&s, 5);
    utassert(gDefCalls == 1);

    // A word with no definition clears what was found, and asks.
    InputHoverDefinition(&s, 10);
    utassert(gDefCalls == 2);
    utassert(len(s.hoverDef.locations) == 0);
}

static void ASecondaryClickFollowsTheDefinition() {
    InputState s;
    s.kind = InputKind::Editor;
    InputSetValue(&s, StrL("Duration and more Duration here"));
    s.definitionProvider = &TestDefinitions;
    utassert(InputCanGoToDefinition(&s));

    // The second `Duration`, at 18.
    InputHoverDefinition(&s, 20);
    utassert(len(s.hoverDef.locations) == 1);

    // A plain click is not one: the caret placement below it stands.
    utassert(!InputClickDefinition(&s, nullptr, nullptr, 20, false));
    // Nor is a secondary click outside the symbol.
    utassert(!InputClickDefinition(&s, nullptr, nullptr, 2, true));
    // Inside it, the click is taken and the selection is the target.
    utassert(InputClickDefinition(&s, nullptr, nullptr, 20, true));
    utassert(RangeIs(s, 0, 8));
}

struct StationaryDefinitionView {
    InputState editor;
    int requests = 0;

    static int Definitions(void* data, Arena*, Str, int offset,
                           DefinitionLink* out, int cap) {
        auto* self = (StationaryDefinitionView*)data;
        self->requests++;
        if (offset < 0 || offset >= 6) return 0;
        if (cap > 0) {
            out[0].origin = {0, 6};
            out[0].target = {7, 13};
        }
        return 1;
    }

    static El* Render(StationaryDefinitionView* self, Ctx* cx) {
        return component::Editor::New(cx, StrL("definition"), &self->editor)
            ->H(200)
            ->IntoEl();
    }
};

// kit/tests/integration/input/completions.rs:
// secondary_click_follows_definition_when_modifier_is_pressed_after_the_pointer_rests.
static void SecondaryClickFollowsDefinitionAfterThePointerRests() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<StationaryDefinitionView>(app);
    auto* view = entity.Get(app);
    InputState* editor = &view->editor;
    editor->kind = InputKind::Editor;
    InputSetValue(editor, StrL("source target"));
    editor->definitionProvider = &StationaryDefinitionView::Definitions;
    editor->definitionData = view;
    Window* win = TestWindowOpen(app, entity, 400, 240, 1);
    TestFocus(win, editor->focus);

    Bounds symbol = {};
    utassert(InputRangeToBounds(editor, win, {2, 3}, &symbol));
    Point at = {symbol.CenterX(), symbol.CenterY()};
    TestSimulateMouseMove(win, at);
    utassert(view->requests == 0);

    Modifiers secondary;
    if (PlatSecondaryIsCommand()) {
        secondary.platform = true;
    } else {
        secondary.control = true;
    }
    Modifiers altSecondary = secondary;
    altSecondary.alt = true;
    TestSimulateModifiersChange(win, altSecondary);
    utassert(view->requests == 0);

    TestSimulateModifiersChange(win, secondary);
    utassert(view->requests == 1);
    utassert(len(editor->hoverDef.locations) == 1);
    TestSimulateModifiersChange(win, {});
    utassert(view->requests == 1);
    utassert(len(editor->hoverDef.locations) == 0);
    WindowModifiersChanged(win, secondary);
    utassert(view->requests == 2);
    TestSimulateClick(win, at, secondary);
    utassert(RangeIs(*editor, 7, 13));

    TestSimulateModifiersChange(win, {});
    TestSimulateMouseDown(win, at);
    utassert(editor->selecting);
    TestSimulateModifiersChange(win, secondary);
    utassert(view->requests == 2);
    utassert(len(editor->hoverDef.locations) == 0);
    TestSimulateModifiersChange(win, {});
    TestSimulateMouseUp(win, at);
    TestAppFree(app);
}

// kit/tests/integration/input/completions.rs:
// secondary_click_follows_definition_while_a_hover_popover_is_showing.
static void SecondaryClickFollowsDefinitionWithHoverPopover() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<StationaryDefinitionView>(app);
    auto* view = entity.Get(app);
    InputState* editor = &view->editor;
    editor->kind = InputKind::Editor;
    InputSetValue(editor, StrL("source target"));
    editor->definitionProvider = &StationaryDefinitionView::Definitions;
    editor->definitionData = view;
    Window* win = TestWindowOpen(app, entity, 400, 240, 1);
    TestFocus(win, editor->focus);

    Bounds symbol = {};
    utassert(InputRangeToBounds(editor, win, {2, 3}, &symbol));
    Point at = {symbol.CenterX(), symbol.CenterY()};
    TestSimulateMouseMove(win, at);
    InputPresentHover(editor, {0, 6}, StrL("Documentation for source."));
    AppInvalidate(win);
    TestDraw(win);
    utassert(editor->popoverBounds.w > 0);

    Modifiers secondary;
    if (PlatSecondaryIsCommand()) {
        secondary.platform = true;
    } else {
        secondary.control = true;
    }
    TestSimulateModifiersChange(win, secondary);
    utassert(view->requests == 1 && len(editor->hoverDef.locations) == 1);
    TestSimulateClick(win, at, secondary);
    utassert(len(editor->hoverText) == 0);
    utassert(RangeIs(*editor, 7, 13));
    TestAppFree(app);
}

static Modifiers HeldSecondaryModifier() {
    Modifiers result;
    result.platform = PlatSecondaryIsCommand();
    result.control = !result.platform;
    return result;
}

// crates/base/src/input/editor/lsp/pointer_modifiers.rs and base/state.rs:
// test_modifier_hover_and_click_while_the_window_is_inactive.
static void PointerModifiersUseThePlatformOnlyWhileInactive() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<StationaryDefinitionView>(app);
    auto* view = entity.Get(app);
    InputState* editor = &view->editor;
    editor->kind = InputKind::Editor;
    InputSetValue(editor, StrL("source target"));
    editor->definitionProvider = &StationaryDefinitionView::Definitions;
    editor->definitionData = view;
    Window* win = TestWindowOpen(app, entity, 400, 240, 1);
    TestFocus(win, editor->focus);

    Bounds symbol = {};
    utassert(InputRangeToBounds(editor, win, {2, 3}, &symbol));
    Point at = {symbol.CenterX(), symbol.CenterY()};

    win->readPointerModifiers = &HeldSecondaryModifier;
    TestSimulateMouseMove(win, at);
    utassert(view->requests == 0);

    InputPresentHover(editor, {0, 6}, StrL("Documentation for source."));
    AppInvalidate(win);
    TestDraw(win);
    utassert(editor->popoverBounds.w > 0);

    WindowSetActive(win, false);
    TestSimulateMouseMove(win, at);
    utassert(view->requests == 1 && len(editor->hoverDef.locations) == 1);
    TestSimulateClick(win, at);
    utassert(RangeIs(*editor, 7, 13));

    const Modifiers secondary = HeldSecondaryModifier();
    win->readPointerModifiers = []() -> Modifiers { return {}; };
    TestSimulateMouseMove(win, at, false, MouseButton::Left, secondary);
    utassert(len(editor->hoverDef.locations) == 0);
    win->readPointerModifiers = nullptr;
    TestSimulateMouseMove(win, at, false, MouseButton::Left, secondary);
    utassert(len(editor->hoverDef.locations) == 1);
    TestAppFree(app);
}

// definitions.rs on_action_go_to_definition (#3256): the keyboard action
// asks the provider about the caret, with no hover before it.
static void TheActionAsksAboutTheCaretWithoutAHover() {
    InputState s;
    s.kind = InputKind::Editor;
    InputSetValue(&s, StrL("Duration and more Duration here"));
    s.definitionProvider = &TestDefinitions;
    gDefCalls = 0;

    // A word the provider does not define: asked, and nothing moves.
    InputSetSelectedRange(&s, nullptr, nullptr, 14, 14);
    InputGoToDefinition(&s, nullptr, nullptr);
    utassert(gDefCalls == 1);
    utassert(RangeIs(s, 14, 14));

    // Inside one it does, it follows, never having been hovered.
    utassert(len(s.hoverDef.locations) == 0);
    InputSetSelectedRange(&s, nullptr, nullptr, 20, 20);
    InputGoToDefinition(&s, nullptr, nullptr);
    utassert(gDefCalls == 2);
    utassert(RangeIs(s, 0, 8));
}

// window/showDocument: the host is asked first and can take it, which is the
// only way an external uri is reachable without opening a browser.
static void TheHostSeesTheDocumentFirst() {
    InputState s;
    s.kind = InputKind::Editor;
    InputSetValue(&s, StrL("Arc and Duration"));
    s.definitionProvider = &TestDefinitions;
    s.showDocument = &TestShowDocument;
    gShown = false;
    gShownExternal = false;

    InputHoverDefinition(&s, 1);
    utassert(len(s.hoverDef.locations) == 1);
    utassert(InputClickDefinition(&s, nullptr, nullptr, 1, true));
    utassert(gShown);
    // An http(s) target is a page rather than a document, and the host is
    // told which it is.
    utassert(gShownExternal);
    // The host took it, so nothing moved in this document.
    utassert(RangeIs(s, 0, 0));

    // A local one is not external, and the host still gets first refusal.
    gShown = false;
    InputHoverDefinition(&s, 9);
    utassert(InputClickDefinition(&s, nullptr, nullptr, 9, true));
    utassert(gShown && !gShownExternal);
    utassert(RangeIs(s, 0, 0));
}

// A single-line field's line is the whole document; a textarea's is not.
static void LineBoundaries() {
    InputState one;
    InputSetValue(&one, StrL("hello world"));
    InputSetSelectedRange(&one, nullptr, nullptr, 4, 4);
    utassert(InputStartOfLine(&one) == 0);
    utassert(InputEndOfLine(&one) == 11);

    InputState many;
    many.kind = InputKind::Textarea;
    InputSetValue(&many, StrL("one\ntwo\nthree"));
    InputSetSelectedRange(&many, nullptr, nullptr, 5, 5);
    utassert(InputStartOfLine(&many) == 4);
    utassert(InputEndOfLine(&many) == 7);

    // A code editor answers its wrapped row's ends first, but the row is
    // measured against the window that laid it out: with none, the answer is
    // the logical line, which is what every field without a frame on screen
    // gets.
    InputState code;
    code.kind = InputKind::Editor;
    code.softWrap = true;
    InputSetValue(&code, StrL("one\ntwo\nthree"));
    InputSetSelectedRange(&code, nullptr, nullptr, 5, 5);
    utassert(InputStartOfLine(&code) == 4);
    utassert(InputEndOfLine(&code) == 7);

    // Down keeps the column, and coming back up returns to it even after
    // passing through a shorter line.
    InputSetSelectedRange(&many, nullptr, nullptr, 12, 12); // "three", col 4
    Act(&many, InputAction::MoveUp);
    utassert(InputCursor(&many) == 7); // "two" is shorter, so its end
    Act(&many, InputAction::MoveDown);
    utassert(InputCursor(&many) == 12);
}

// page_up / page_down: the viewport height in display rows, not
// LayoutModeRows. A code editor's rows stay 1, which used to make PageDown
// a one-line move.
static void PageMovesByTheViewport() {
    InputState s;
    s.kind = InputKind::Editor;
    s.mode.kind = LayoutModeKind::CodeEditor;
    InputSetValue(&s, StrL("0\n1\n2\n3\n4\n5\n6\n7\n8\n9\n"
                           "10\n11\n12\n13\n14\n15\n16\n17\n18\n19\n"
                           "20\n21\n22\n23\n24\n25\n26\n27\n28\n29"));
    s.lastLineH = 20;
    s.viewH = 200;
    s.inputBounds = {0, 0, 400, 200};
    InputSetSelectedRange(&s, nullptr, nullptr, 0, 0);
    Act(&s, InputAction::MovePageDown);
    utassert(InputOffsetToPoint(&s, InputCursor(&s)).row == 10);
    Act(&s, InputAction::MovePageUp);
    utassert(InputOffsetToPoint(&s, InputCursor(&s)).row == 0);
    // shift-pageup / shift-pagedown extend the selection by that same page
    // and leave the anchor where the caret was.
    Act(&s, InputAction::SelectPageDown);
    utassert(InputOffsetToPoint(&s, InputCursor(&s)).row == 10);
    utassert(RangeIs(s, 0, InputCursor(&s)));
    Act(&s, InputAction::SelectPageUp);
    utassert(InputCursor(&s) == 0);
    utassert(RangeIs(s, 0, 0));
    int row15 = InputLineStartOffset(&s, 15);
    InputSetSelectedRange(&s, nullptr, nullptr, row15, row15);
    Act(&s, InputAction::SelectPageUp);
    utassert(InputOffsetToPoint(&s, InputCursor(&s)).row == 5);
    utassert(RangeIs(s, InputLineStartOffset(&s, 5), row15));
    utassert(InputActionForKey(&s, KeyPageDown, true, false, false) ==
             InputAction::SelectPageDown);
    utassert(InputActionForKey(&s, KeyPageUp, true, false, false) ==
             InputAction::SelectPageUp);
    // A single-line field leaves the key for whatever is around it.
    InputState one;
    utassert(!InputPerform(&one, nullptr, nullptr, InputAction::MovePageDown,
                           false));
    utassert(!InputPerform(&one, nullptr, nullptr, InputAction::SelectPageDown,
                           false));
}

// Not in Rust: the rest of the Windows editor keyboard. ctrl-up / ctrl-down
// scroll a line and leave the caret, shift-delete cuts a selection and
// deletes forward from a caret, and the CUA clipboard chords are bound.
static void WindowsEditorChords() {
    InputState s;
    s.kind = InputKind::Editor;
    s.mode.kind = LayoutModeKind::CodeEditor;
    InputSetValue(&s, StrL("0\n1\n2\n3\n4\n5\n6\n7\n8\n9\n"
                           "10\n11\n12\n13\n14\n15\n16\n17\n18\n19"));
    s.lastLineH = 20;
    s.viewH = 200;
    s.contentH = 400;
    s.inputBounds = {0, 0, 400, 200};
    InputSetSelectedRange(&s, nullptr, nullptr, 2, 2);
    Act(&s, InputAction::ScrollLineDown);
    Act(&s, InputAction::ScrollLineDown);
    utassert(s.scrollY == 40);
    utassert(RangeIs(s, 2, 2));
    Act(&s, InputAction::ScrollLineUp);
    utassert(s.scrollY == 20);
    Act(&s, InputAction::ScrollLineUp);
    Act(&s, InputAction::ScrollLineUp);
    utassert(s.scrollY == 0);
    utassert(RangeIs(s, 2, 2));

    // shift-delete with only a caret is still a forward delete.
    InputSetValue(&s, StrL("abc"));
    InputSetSelectedRange(&s, nullptr, nullptr, 1, 1);
    Act(&s, InputAction::CutOrDelete);
    utassert(StrEq(InputValue(&s), StrL("ac")));
    // With a selection it is a cut, which takes the selection away.
    InputSetSelectedRange(&s, nullptr, nullptr, 0, 2);
    Act(&s, InputAction::CutOrDelete);
    utassert(len(InputValue(&s)) == 0);

    // A single-line field leaves ctrl-up / ctrl-down to what is around it.
    InputState one;
    utassert(!InputPerform(&one, nullptr, nullptr, InputAction::ScrollLineUp,
                           false));

#if !GPUI_OS_MAC
    auto key = [&](int vk, bool shift, bool ctrl, bool alt) {
        return InputActionForKey(&s, vk, shift, ctrl, alt);
    };
    utassert(key(KeyInsert, false, true, false) == InputAction::Copy);
    utassert(key(KeyInsert, true, false, false) == InputAction::Paste);
    utassert(key(KeyDelete, true, false, false) == InputAction::CutOrDelete);
    utassert(key(KeyUp, false, true, false) == InputAction::ScrollLineUp);
    utassert(key(KeyDown, false, true, false) == InputAction::ScrollLineDown);
    utassert(key(KeyBack, true, true, false) ==
             InputAction::DeleteToBeginningOfLine);
    utassert(key(KeyDelete, true, true, false) ==
             InputAction::DeleteToEndOfLine);
    utassert(key(KeyF1 + 9, true, false, false) ==
             InputAction::ShowContextMenu);
    utassert(key(KeyApps, false, false, false) == InputAction::ShowContextMenu);
#endif
#if GPUI_OS_WINDOWS
    utassert(key(KeyBack, false, false, true) == InputAction::Undo);
    utassert(key(KeyBack, true, false, true) == InputAction::Redo);
#endif
}

// Boundaries step whole characters, not bytes.
static void BoundariesStepCharacters() {
    InputState s;
    InputSetValue(&s, StrL("a中b"));
    utassert(InputNextBoundary(&s, 0) == 1);
    utassert(InputNextBoundary(&s, 1) == 4);
    utassert(InputPreviousBoundary(&s, 4) == 1);
    utassert(InputPreviousBoundary(&s, 1) == 0);

    Act(&s, InputAction::MoveToEnd);
    Act(&s, InputAction::Backspace);
    utassert(ValueIs(s, "a中"));
    Act(&s, InputAction::Backspace);
    utassert(ValueIs(s, "a"));
}

static void SelectionFollowsTheDragDirection() {
    InputState s;
    InputSetValue(&s, StrL("hello world"));
    InputMoveTo(&s, nullptr, nullptr, 5);

    Act(&s, InputAction::SelectRight);
    utassert(RangeIs(s, 5, 6));
    utassert(InputCursor(&s) == 6);

    // Back past the anchor: the live end flips to the other side.
    Act(&s, InputAction::SelectLeft);
    Act(&s, InputAction::SelectLeft);
    utassert(RangeIs(s, 4, 5));
    utassert(InputCursor(&s) == 4);
}

// select_word / select_line, which is what a double and a triple click take.
static void SelectWordAndLine() {
    InputState s;
    s.kind = InputKind::Textarea;
    InputSetValue(&s, StrL("hello brave\nnew world"));

    InputSelectWord(&s, nullptr, nullptr, 7);
    utassert(base::StrEq(InputSelectedValue(&s), StrL("brave")));

    InputSelectLine(&s, nullptr, nullptr, 14);
    utassert(base::StrEq(InputSelectedValue(&s), StrL("new world")));
}

void ForEachRtlWordCase(void (*check)(Str text, int offset, Str expected));

// input/base/selection.rs test_word_range_rtl.
static void SelectWordRtl() {
    ForEachRtlWordCase([](Str text, int offset, Str expected) {
        const InputKind kinds[] = {InputKind::Input, InputKind::Textarea};
        for (InputKind kind : kinds) {
            // Single-line inputs strip line breaks before selection.
            if (kind == InputKind::Input && StrContains(text, StrL("\n")))
                continue;
            InputState s;
            s.kind = kind;
            InputSetValue(&s, text);
            InputSelectWord(&s, nullptr, nullptr, offset);
            utassert(s.hasSelectedWordRange == (expected.s != nullptr));
            if (expected.s) {
                utassert(StrEq(InputSelectedValue(&s), expected));
            } else {
                utassert(s.selectedRange.IsEmpty());
            }
        }
    });
}

// The word a double click took stays whole while the drag goes on.
static void DraggingCannotEatIntoTheSelectedWord() {
    InputState s;
    InputSetValue(&s, StrL("hello brave world"));
    InputSelectWord(&s, nullptr, nullptr, 7);
    utassert(RangeIs(s, 6, 11));

    InputSelectTo(&s, nullptr, nullptr, 8);
    utassert(RangeIs(s, 6, 11));

    InputSelectTo(&s, nullptr, nullptr, 15);
    utassert(RangeIs(s, 6, 17));
}

// input/base/state.rs test_dragging_after_double_click_extends_by_words and
// test_dragging_after_a_single_click_extends_by_characters.
static void DraggingAfterDoubleClickExtendsByWords() {
    InputState s;
    s.kind = InputKind::Textarea;
    InputSetValue(&s, StrL("one two three\nfour five"));
    InputSelectWord(&s, nullptr, nullptr, 5);
    utassert(RangeIs(s, 4, 7));
    InputSelectTo(&s, nullptr, nullptr, 10);
    utassert(RangeIs(s, 4, 13));
    InputSelectTo(&s, nullptr, nullptr, 8);
    utassert(RangeIs(s, 4, 8));
    InputSelectTo(&s, nullptr, nullptr, 5);
    utassert(RangeIs(s, 4, 7));
    InputSelectTo(&s, nullptr, nullptr, 1);
    utassert(RangeIs(s, 0, 7));
    InputSelectTo(&s, nullptr, nullptr, 16);
    utassert(RangeIs(s, 4, 18));

    InputMoveTo(&s, nullptr, nullptr, 5);
    InputSelectTo(&s, nullptr, nullptr, 10);
    utassert(RangeIs(s, 5, 10));
}

// readonly and disabled reject what the user does, not what the program does.
static void ReadonlyRejectsUserEditsOnly() {
    InputState s;
    InputSetValue(&s, StrL("hello"));
    s.readonly = true;

    Type(&s, "X");
    utassert(ValueIs(s, "hello"));
    Act(&s, InputAction::Backspace);
    utassert(ValueIs(s, "hello"));
    // Typing and the input method go through the same handler, so a readonly
    // field refuses a composition as flatly as it refuses a keystroke.
    Mark(&s, "\xE3\x81\x82"); // U+3042 HIRAGANA A
    utassert(ValueIs(s, "hello"));
    utassert(MarkIs(s, -1, -1));

    InputSetValue(&s, StrL("set anyway"));
    utassert(ValueIs(s, "set anyway"));
    InputInsert(&s, nullptr, nullptr, StrL("!"));
    utassert(ValueIs(s, "set anyway!"));

    // replace() writes over the selection where insert() writes at the caret.
    InputSetSelectedRange(&s, nullptr, nullptr, 0, 3);
    InputReplace(&s, nullptr, nullptr, StrL("got"));
    utassert(ValueIs(s, "got anyway!"));
    utassert(InputCursor(&s) == 3);

    // cursor_position() counts characters, where the point counts bytes.
    InputState ta;
    ta.kind = InputKind::Textarea;
    InputSetValue(&ta, StrL("a\n\xE4\xBD\xA0\xE5\xA5\xBDx")); // "a\n你好x"
    InputMoveTo(&ta, nullptr, nullptr, len(InputValue(&ta)));
    RopePoint at = InputCursorPosition(&ta);
    utassert(at.row == 1 && at.column == 3);
    utassert(InputOffsetToPoint(&ta, InputCursor(&ta)).column == 7);
}

// Enter is a submit in a single-line field and a newline in a textarea,
// unless the textarea submits on Enter — then only Shift+Enter breaks a line.
static void EnterInsertsANewlineOnlyWhereItShould() {
    InputState one;
    utassert(!InputPerform(&one, nullptr, nullptr, InputAction::Enter, false));
    utassert(ValueIs(one, ""));

    InputState many;
    many.kind = InputKind::Textarea;
    utassert(InputPerform(&many, nullptr, nullptr, InputAction::Enter, false));
    utassert(ValueIs(many, "\n"));

    InputState chat;
    chat.kind = InputKind::Textarea;
    chat.submitOnEnter = true;
    utassert(!InputPerform(&chat, nullptr, nullptr, InputAction::Enter, false));
    utassert(ValueIs(chat, ""));
    utassert(InputPerform(&chat, nullptr, nullptr, InputAction::Enter, true));
    utassert(ValueIs(chat, "\n"));
}

// state.rs enter clears the current item and inserts its newline silently.
static void EnterDismissesInlineCompletion() {
    for (int mode = 0; mode < 3; mode++) {
        InputState s;
        s.kind = InputKind::Editor;
        s.inlineCompletionProvider = &TestInlineCompletion;
        s.submitOnEnter = mode == 0;
        gInlineCalls = 0;
        Type(&s, "hello");
        s.inlineCompletion.dueAt = 0.0;
        InputUpdateInlineCompletion(&s, false);
        utassert(InputHasInlineCompletion(&s));

        bool insertsNewline = mode == 2;
        bool handled = InputPerform(&s, nullptr, nullptr, InputAction::Enter,
                                    false, mode == 1);
        utassert(handled == insertsNewline);
        utassert(ValueIs(s, insertsNewline ? "hello\n" : "hello"));
        utassert(!InputHasInlineCompletion(&s));
        s.inlineCompletion.dueAt = 0.0;
        InputUpdateInlineCompletion(&s, false);
        utassert(gInlineCalls == 1);
    }
}

// indent.rs. Tab indents a multi-line field and shift-tab takes it back; a
// single-line one does not handle either, which is what lets the window walk
// the focus ring with the same key.
static void TabIndentsOnlyWhereThereIsSomethingToIndent() {
    InputState one;
    Type(&one, "ab");
    utassert(!InputPerform(&one, nullptr, nullptr, InputAction::IndentInline,
                           false));
    utassert(ValueIs(one, "ab"));

    InputState grow;
    grow.kind = InputKind::Textarea;
    grow.mode.kind = LayoutModeKind::AutoGrow;
    utassert(!InputPerform(&grow, nullptr, nullptr, InputAction::IndentInline,
                           false));
    InputSetIndentWithTab(&grow, false, nullptr);
    utassert(InputPerform(&grow, nullptr, nullptr, InputAction::IndentInline,
                          false));
    utassert(ValueIs(grow, "\t"));

    // No selection: one tab at the caret, which the caret then sits after.
    InputState s;
    s.kind = InputKind::Textarea;
    InputSetValue(&s, StrL("one\ntwo"));
    InputSetSelectedRange(&s, nullptr, nullptr, 4, 4);
    utassert(
        InputPerform(&s, nullptr, nullptr, InputAction::IndentInline, false));
    utassert(ValueIs(s, "one\n  two"));
    utassert(RangeIs(s, 6, 6));

    // And back, from anywhere on the line.
    utassert(
        InputPerform(&s, nullptr, nullptr, InputAction::OutdentInline, false));
    utassert(ValueIs(s, "one\ntwo"));
    utassert(RangeIs(s, 4, 4));
    // A line with no indent left is left alone.
    utassert(
        InputPerform(&s, nullptr, nullptr, InputAction::OutdentInline, false));
    utassert(ValueIs(s, "one\ntwo"));

    // Each of the two is one undo step, whole.
    Act(&s, InputAction::Undo);
    utassert(ValueIs(s, "one\n  two"));
    Act(&s, InputAction::Undo);
    utassert(ValueIs(s, "one\ntwo"));
}

// A selection pushes every line it touches over, and its ends ride along
// with the text they sit in (compute_block_indent maps both through the
// edits before them).
static void TabIndentsEveryLineOfASelection() {
    InputState s;
    s.kind = InputKind::Textarea;
    InputSetValue(&s, StrL("one\ntwo\nthree"));
    // From the middle of "one" into the middle of "two".
    InputSetSelectedRange(&s, nullptr, nullptr, 1, 6);
    utassert(
        InputPerform(&s, nullptr, nullptr, InputAction::IndentInline, false));
    utassert(ValueIs(s, "  one\n  two\nthree"));
    utassert(RangeIs(s, 3, 10));

    utassert(
        InputPerform(&s, nullptr, nullptr, InputAction::OutdentInline, false));
    utassert(ValueIs(s, "one\ntwo\nthree"));
    // And back: the outdent maps the ends the other way, to where they were.
    utassert(RangeIs(s, 1, 6));

    // One undo step per indent, whatever it touched.
    Act(&s, InputAction::Undo);
    utassert(ValueIs(s, "  one\n  two\nthree"));
    Act(&s, InputAction::Undo);
    utassert(ValueIs(s, "one\ntwo\nthree"));
}

// The block pair on ctrl-] / ctrl-[ moves whole lines: a caret halfway
// along one still indents the line, where tab would have put the tab where
// the caret is.
static void TheBlockPairMovesTheWholeLine() {
    InputState s;
    s.kind = InputKind::Textarea;
    InputSetValue(&s, StrL("one\ntwo"));
    InputSetSelectedRange(&s, nullptr, nullptr, 6, 6);
    utassert(InputPerform(&s, nullptr, nullptr, InputAction::Indent, false));
    utassert(ValueIs(s, "one\n  two"));
    // The caret rode along with the text it sits in.
    utassert(RangeIs(s, 8, 8));

    utassert(InputPerform(&s, nullptr, nullptr, InputAction::Outdent, false));
    utassert(ValueIs(s, "one\ntwo"));
    utassert(RangeIs(s, 6, 6));

    // A selection is the same for both pairs.
    InputSetSelectedRange(&s, nullptr, nullptr, 1, 6);
    utassert(InputPerform(&s, nullptr, nullptr, InputAction::Indent, false));
    utassert(ValueIs(s, "  one\n  two"));
    utassert(RangeIs(s, 3, 10));

    // And a single-line field has nothing to indent, whichever pair asks.
    InputState one;
    Type(&one, "ab");
    utassert(!InputPerform(&one, nullptr, nullptr, InputAction::Indent, false));
    utassert(
        !InputPerform(&one, nullptr, nullptr, InputAction::Outdent, false));
    utassert(ValueIs(one, "ab"));
}

// A mask rejects a character it has no room for and reformats as it fills.
static void MaskFormatsWhileTyping() {
    InputState s;
    InputSetMaskPattern(&s, MaskPatternNew(StrL("(999)999-9999")));
    // The cue comes from the pattern.
    utassert(base::StrEq(s.placeholder, StrL("(___)___-____")));

    Type(&s, "1");
    utassert(ValueIs(s, "(1"));
    // A separator only appears once something follows it, so the ")" is
    // not written until the fourth digit arrives.
    Type(&s, "23");
    utassert(ValueIs(s, "(123"));
    Type(&s, "4567890");
    utassert(ValueIs(s, "(123)456-7890"));

    // A letter has no token to land on, so the edit is rejected.
    Type(&s, "A");
    utassert(ValueIs(s, "(123)456-7890"));
}

// The keymap state.rs::init installs. Two chords in it are not the same key
// on every platform, so the test says which modifier it means rather than
// spelling one of them: `Sec` is the shortcut modifier — Command on macOS,
// Control elsewhere — and `Word` is the word-wise one, which is the other.
static InputAction Sec(const InputState* s, int vk, bool shift) {
#if GPUI_OS_MAC
    return InputActionForKey(s, vk, shift, false, false, true);
#else
    return InputActionForKey(s, vk, shift, true, false, false);
#endif
}

static InputAction Word(const InputState* s, int vk, bool shift) {
#if GPUI_OS_MAC
    return InputActionForKey(s, vk, shift, false, true, false);
#else
    return InputActionForKey(s, vk, shift, true, false, false);
#endif
}

static void ActionForKey() {
    InputState s;
    utassert(InputActionForKey(&s, KeyPageUp, false, false, false) ==
             InputAction::MovePageUp);
    utassert(InputActionForKey(&s, KeyPageDown, false, false, false) ==
             InputAction::MovePageDown);
    utassert(InputActionForKey(&s, KeyLeft, false, false, false) ==
             InputAction::MoveLeft);
    utassert(InputActionForKey(&s, KeyLeft, true, false, false) ==
             InputAction::SelectLeft);
    utassert(Word(&s, KeyLeft, false) == InputAction::MoveToPreviousWord);
    utassert(Word(&s, KeyRight, true) == InputAction::SelectToNextWordEnd);
    utassert(InputActionForKey(&s, KeyHome, false, false, false) ==
             InputAction::MoveHome);
    utassert(InputActionForKey(&s, KeyHome, true, false, false) ==
             InputAction::SelectToStartOfLine);
    // The document ends: cmd-up / cmd-down on macOS, ctrl-home / ctrl-end
    // elsewhere. state.rs binds the first pair and this tree adds the second,
    // which upstream leaves unbound off macOS.
#if GPUI_OS_MAC
    utassert(Sec(&s, KeyUp, false) == InputAction::MoveToStart);
    utassert(Sec(&s, KeyDown, false) == InputAction::MoveToEnd);
#else
    utassert(Sec(&s, KeyHome, false) == InputAction::MoveToStart);
    utassert(Sec(&s, KeyEnd, false) == InputAction::MoveToEnd);
#endif
    utassert(Word(&s, KeyBack, false) ==
             InputAction::DeleteToPreviousWordStart);
    utassert(InputActionForKey(&s, KeyDelete, false, false, false) ==
             InputAction::Delete);
    utassert(Sec(&s, KeyA, false) == InputAction::SelectAll);
    utassert(Sec(&s, KeyZ, false) == InputAction::Undo);
    utassert(Sec(&s, KeyZ, true) == InputAction::Redo);
#if GPUI_OS_MAC
    // cmd-shift-z, and cmd-y is not a chord at all.
    utassert(Sec(&s, KeyY, false) == InputAction::None);
#else
    utassert(Sec(&s, KeyY, false) == InputAction::Redo);
#endif
    utassert(Sec(&s, KeyC, false) == InputAction::Copy);
    utassert(Sec(&s, KeyV, false) == InputAction::Paste);
    utassert(Sec(&s, KeyX, false) == InputAction::Cut);

    // On a Mac, Control is not the shortcut key and none of those answer to
    // it: state.rs binds ctrl-backspace and cmd-backspace to different
    // actions in the same context, which only works if the two stay apart.
#if GPUI_OS_MAC
    // Control is not the shortcut key here; it carries the emacs bindings
    // state.rs adds in its macOS half, which is why the two have to stay
    // apart. ctrl-c is nothing at all.
    utassert(InputActionForKey(&s, KeyC, false, true, false) ==
             InputAction::None);
    utassert(InputActionForKey(&s, KeyA, false, true, false) ==
             InputAction::MoveHome);
    utassert(InputActionForKey(&s, KeyE, false, true, false) ==
             InputAction::MoveEnd);
    utassert(InputActionForKey(&s, KeyA, true, true, false) ==
             InputAction::SelectToStartOfLine);
    utassert(InputActionForKey(&s, KeyE, true, true, false) ==
             InputAction::SelectToEndOfLine);
    // ctrl-backspace and cmd-backspace are two chords with two actions —
    // the pair that could not be told apart before.
    utassert(InputActionForKey(&s, KeyBack, false, true, false) ==
             InputAction::Backspace);
    utassert(InputActionForKey(&s, KeyBack, false, false, false, true) ==
             InputAction::DeleteToBeginningOfLine);
    utassert(InputActionForKey(&s, KeyDelete, false, false, false, true) ==
             InputAction::DeleteToEndOfLine);
#endif
    // Without the modifier a letter is text, not an action.
    utassert(InputActionForKey(&s, KeyA, false, false, false) ==
             InputAction::None);
    utassert(InputActionForKey(&s, KeyTab, false, false, false) ==
             InputAction::IndentInline);
    utassert(InputActionForKey(&s, KeyTab, true, false, false) ==
             InputAction::OutdentInline);
    // A modified tab belongs to whatever is outside the field.
    utassert(InputActionForKey(&s, KeyTab, false, true, false) ==
             InputAction::None);
    utassert(InputActionForKey(&s, KeyTab, false, false, false, true) ==
             InputAction::None);
    // cmd-] / cmd-[ on macOS, ctrl-] / ctrl-[ elsewhere.
    utassert(Sec(&s, KeyRightBracket, false) == InputAction::Indent);
    utassert(Sec(&s, KeyLeftBracket, false) == InputAction::Outdent);
    // Without the shortcut modifier a bracket is text.
    utassert(InputActionForKey(&s, KeyLeftBracket, false, false, false) ==
             InputAction::None);
}

// mode.rs LayoutMode: rows, and the clamp an auto-growing one applies.
static void LayoutModeRowsClamp() {
    LayoutMode plain;
    plain.rows = 5;
    utassert(LayoutModeRows(plain) == 5);
    utassert(LayoutModeMinRows(plain) == 1);

    LayoutMode grow;
    grow.kind = LayoutModeKind::AutoGrow;
    grow.minRows = 2;
    grow.maxRows = 5;
    grow.rows = 2;
    utassert(LayoutModeRows(grow) == 2);
    utassert(LayoutModeMinRows(grow) == 2);

    LayoutModeSetRows(&grow, 4);
    utassert(LayoutModeRows(grow) == 4);
    LayoutModeSetRows(&grow, 1);
    utassert(LayoutModeRows(grow) == 2);
    LayoutModeSetRows(&grow, 10);
    utassert(LayoutModeRows(grow) == 5);
}

// mode.rs test_code_editor, the is_active_line_only_when_focused half: off by
// default, on when the code editor opts in, and never on for another kind.
static void CodeEditorActiveLineOnlyWhenFocused() {
    LayoutMode mode;
    mode.kind = LayoutModeKind::CodeEditor;
    utassert(!LayoutModeIsActiveLineOnlyWhenFocused(mode));
    mode.activeLineOnlyWhenFocused = true;
    utassert(LayoutModeIsActiveLineOnlyWhenFocused(mode));
    mode.kind = LayoutModeKind::PlainText;
    utassert(!LayoutModeIsActiveLineOnlyWhenFocused(mode));
}

// A field twenty lines tall inside a box that shows five of them.
static void SeedScroll(InputState* s) {
    s->lastLineH = 20;
    s->viewH = 100;
    s->viewW = 200;
    s->contentH = 400;
    s->contentW = 600;
}

static void ScrollToBringsTheCaretIntoView() {
    InputState s;
    SeedScroll(&s);
    // A caret inside the box moves nothing. Minimal padding reserves the
    // row and nothing above it.
    InputScrollToCaret(&s, 0, 40, InputMoveDir::None);
    utassert(fabs(s.scrollY - (0.f)) < 0.001);

    // Past the bottom: the row's top sits at viewH - rowH (120), flush.
    InputScrollToCaret(&s, 0, 200, InputMoveDir::None);
    utassert(fabs(s.scrollY - (120.f)) < 0.001);

    // Back above the top: the row's start aligns with the viewport.
    InputScrollToCaret(&s, 0, 100, InputMoveDir::None);
    utassert(fabs(s.scrollY - (100.f)) < 0.001);
}

static void AVerticalWalkDoesNotFightItself() {
    InputState s;
    SeedScroll(&s);
    s.scrollY = 140;
    // Rust clamps the answer by the direction the caret went: a move up is
    // never answered by scrolling down...
    InputScrollToCaret(&s, 0, 300, InputMoveDir::Up);
    utassert(fabs(s.scrollY - (140.f)) < 0.001);
    // ...and a move down is never answered by scrolling up.
    InputScrollToCaret(&s, 0, 40, InputMoveDir::Down);
    utassert(fabs(s.scrollY - (140.f)) < 0.001);
}

static void TheOffsetStaysInsideTheContent() {
    InputState s;
    SeedScroll(&s);
    // The last line cannot pull the view past the end of the text.
    InputScrollToCaret(&s, 0, 10000, InputMoveDir::None);
    utassert(fabs(s.scrollY - (300.f)) < 0.001);
    // Nor can the first pull it above the start.
    InputScrollToCaret(&s, 0, 0, InputMoveDir::None);
    utassert(fabs(s.scrollY - (0.f)) < 0.001);
}

static void EmptyBottomHeightMatchesRust() {
    // crates/base/src/input/base/element.rs empty_bottom_height.
    float lineH = 20;
    for (int rows : {-1, 0, 3, 99}) {
        utassertnear(InputEmptyBottomHeight(false, rows, 800, lineH), 0.f);
    }
    utassertnear(InputEmptyBottomHeight(true, -1, 800, lineH), 400.f);
    utassertnear(InputEmptyBottomHeight(true, -1, 40, lineH), 60.f);
    for (int rows : {0, 1, 3, 8, 64}) {
        float want = (float)rows * lineH;
        utassertnear(InputEmptyBottomHeight(true, rows, 800, lineH), want);
        utassertnear(InputEmptyBottomHeight(true, rows, 20, lineH), want);
    }
}

static void CursorSurroundingPaddingMatchesRust() {
    float lineH = 20;
    for (int lines : {-1, 0, 3, 99}) {
        for (int visible : {0, 1, 8, 64}) {
            utassertnear(
                InputCursorSurroundingPadding(true, lines, visible, lineH),
                lineH);
        }
    }
    int fewVisible = 3 * 8 - 1;
    utassertnear(InputCursorSurroundingPadding(false, -1, fewVisible, lineH),
                 lineH);
    utassertnear(InputCursorSurroundingPadding(false, -1, 24, lineH),
                 3.f * lineH);
    utassertnear(InputCursorSurroundingPadding(false, -1, 100, lineH),
                 3.f * lineH);

    utassertnear(InputCursorSurroundingPadding(false, 50, 10, lineH), 100.f);
    utassertnear(InputCursorSurroundingPadding(false, 3, 40, lineH), 60.f);
}

// element.rs row_reveal_contains_the_whole_row_and_has_a_stable_offset.
// Rust's offset is negative-down, so each previous sample is negated and
// the painted top is rowTop - scrollY.
static void RowRevealContainsTheWholeRowAndHasAStableOffset() {
    float lineH = 20;
    float rowTop = 1000;
    float views[] = {20, 30, 600};
    for (float viewH : views) {
        for (int autoGrow = 0; autoGrow < 2; autoGrow++) {
            int surroundings[] = {-1, 0, 50};
            for (int surrounding : surroundings) {
                int visible = (int)(viewH / lineH);
                float pad = InputCursorSurroundingPadding(
                    autoGrow != 0, surrounding, visible, lineH);
                float previous[] = {1500, 1000, 0};
                for (float scrollY : previous) {
                    float y =
                        InputRevealRow(scrollY, rowTop, lineH, viewH, pad);
                    utassert(rowTop - y >= -0.01f);
                    utassert(rowTop - y + lineH <= viewH + 0.01f);
                    utassertnear(InputRevealRow(y, rowTop, lineH, viewH, pad),
                                 y);
                }
            }
        }
    }
}

// element.rs undersized_row_reveal_aligns_the_start_without_oscillating.
static void UndersizedRowRevealAlignsTheStartWithoutOscillating() {
    float y = InputRevealRow(0, 80, 20, 10, 60);
    utassertnear(80.f - y, 0.f);
    utassertnear(InputRevealRow(y, 80, 20, 10, 60), y);
}

// A one-row viewport used to ask for a line of clearance and push the
// edited row partly past the bottom. reveal_row aligns its start instead.
static void OneRowViewportKeepsTheEditedRowInside() {
    InputState s;
    SeedScroll(&s);
    s.viewH = 20;
    s.contentH = 400;
    InputScrollToCaret(&s, -1, 80, InputMoveDir::None);
    utassert(fabs(s.scrollY - (80.f)) < 0.001);
    InputScrollToCaret(&s, -1, 80, InputMoveDir::None);
    utassert(fabs(s.scrollY - (80.f)) < 0.001);
}

// layout_cursors: shrinking keeps a visible caret, and does not touch x.
// A scroll between the two sizes cancels the pending reveal.
static void ResizeKeepsAVisibleCaretUntilTheScrollChanges() {
    InputState s;
    SeedScroll(&s);
    s.focused = true;
    s.kind = InputKind::Textarea;
    StrBuilder text;
    for (int i = 0; i < 20; i++) {
        if (i) {
            text.AppendChar('\n');
        }
        text.Append(fmt("line %d", i));
    }
    Str joined = text.TakeStr();
    InputSetValue(&s, joined);
    StrFree(joined);
    int offset = 0;
    Str value = InputValue(&s);
    for (int i = 0; i < len(value) - 6; i++) {
        if (value.s[i] == 'l' && value.s[i + 1] == 'i' &&
            value.s[i + 5] == '8') {
            offset = i;
            break;
        }
    }
    s.selectedRange = SelectionAt(offset);
    s.lastLineH = 20;
    s.viewW = 200;
    s.viewH = 80;
    s.contentH = 400;
    s.scrollY = 8.f * 20.f;
    s.scrollX = 12;
    s.caretX = 20;
    InputRememberCaretGeometry(&s);
    float x = s.scrollX;
    utassert(InputRevealCaretOnResize(&s, 200, 20, 20));
    utassertnear(s.scrollX, x);
    utassert(s.resizeRevealOwned);
    float row = 8.f * 20.f;
    utassert(row - s.scrollY >= -0.01f);
    utassert(row - s.scrollY + 20.f <= 20.f + 0.01f);
    // The next size still owns the reveal while the scroll is the one the
    // resize stored.
    double ownedY = s.scrollY;
    utassert(InputRevealCaretOnResize(&s, 200, 40, 20));
    utassertnear(s.scrollX, x);
    utassert(s.resizeRevealOwned);
    // A wheel (or any scroll) before the next paint drops ownership.
    s.scrollY = 0;
    s.scrollX = 0;
    utassert(!InputRevealCaretOnResize(&s, 200, 20, 20));
    utassert(fabs(s.scrollY - (0.f)) < 0.001);
    utassertnear(s.scrollX, 0.f);
    utassert(!s.resizeRevealOwned);
    (void)ownedY;
}

static void CodeEditorSurroundingUsesTheOverride() {
    InputState s;
    SeedScroll(&s);
    s.mode.kind = LayoutModeKind::CodeEditor;
    s.cursorSurroundingLines = 3;
    s.viewH = 200;
    s.contentH = 800;
    InputScrollToCaret(&s, 0, 180, InputMoveDir::Down);
    utassert(fabs(s.scrollY - (40.f)) < 0.001);
}

static void ASidewaysCaretPullsTheRunAcross() {
    InputState s;
    SeedScroll(&s);
    // Past the right edge, with the margin Rust keeps.
    InputScrollToCaret(&s, 400, 0, InputMoveDir::None);
    utassertnear(s.scrollX, 205.f);
    // And back to the left edge.
    InputScrollToCaret(&s, 100, 0, InputMoveDir::None);
    utassertnear(s.scrollX, 95.f);
    // Never past the end of the run.
    InputScrollToCaret(&s, 100000, 0, InputMoveDir::None);
    utassertnear(s.scrollX, 400.f);
}

static void TheNumberKeysStepTheField() {
    StepAction action = StepAction::Decrement;
    int steps = 0;
    utassert(NumberStepForKey(KeyUp, &action, &steps));
    utassert(action == StepAction::Increment && steps == 1);
    utassert(NumberStepForKey(KeyDown, &action, &steps));
    utassert(action == StepAction::Decrement && steps == 1);
    utassert(NumberStepForKey(KeyPageUp, &action, &steps));
    utassert(action == StepAction::Increment && steps == kNumberPageSteps);
    utassert(NumberStepForKey(KeyPageDown, &action, &steps));
    utassert(action == StepAction::Decrement && steps == kNumberPageSteps);
    // Anything else is the field's own.
    utassert(!NumberStepForKey(KeyLeft, &action));
    utassert(!NumberStepForKey(KeyReturn, &action));
}

// replace_and_mark_text_in_range: each candidate stands in for the last, and
// the range that is marked is what the next one replaces. The Rust case is
// `undo_with_ime_input`, typed the way a pinyin IME types 你.
static void ACompositionReplacesItselfUntilItCommits() {
    InputState s;
    Type(&s, "prefix ");
    Mark(&s, "n");
    utassert(ValueIs(s, "prefix n"));
    utassert(MarkIs(s, 7, 8));
    Mark(&s, "ni");
    utassert(ValueIs(s, "prefix ni"));
    utassert(MarkIs(s, 7, 9));
    Mark(&s, "\xE4\xBD\xA0"); // U+4F60, three bytes
    utassert(ValueIs(s, "prefix \xE4\xBD\xA0"));
    utassert(MarkIs(s, 7, 10));
    // The caret sits at the end of the marked run while it is being composed.
    utassert(RangeIs(s, 10, 10));

    InputUnmarkText(&s, nullptr, nullptr);
    utassert(MarkIs(s, -1, -1));
    Type(&s, " suffix");
    utassert(ValueIs(s, "prefix \xE4\xBD\xA0 suffix"));
}

// A commit that names no range of its own replaces the marked text rather
// than the selection — which is how the platform hands over a result string.
static void ACommitReplacesWhatWasMarked() {
    InputState s;
    Type(&s, "ab");
    Mark(&s, "ni");
    Type(&s, "\xE4\xBD\xA0");
    utassert(ValueIs(s, "ab\xE4\xBD\xA0"));
    utassert(MarkIs(s, -1, -1));
}

// ─── completion ───────────────────────────────────────────────────────────
//
// The menu an editor puts up while a word is being typed: what the provider
// is asked, what the keys do to it, and what accepting one writes. Rust's own
// are in `completion_menu.rs` behind a `VisualTestContext`; these drive the
// state the same way a keystroke does.

static const CompletionItem kItems[] = {
    {StrL("const"), StrL("const NAME: Type"), {}, StrL("A constant."), false},
    {StrL("continue"), {}, {}, {}, false},
    {StrL("core"), {}, StrL("core::"), {}, false},
    {StrL("fn"), {}, {}, {}, false},
};

// A provider that answers the labels starting with the query, and counts how
// often it was asked — which is what says a keystroke opened the menu rather
// than the test doing it by hand.
static int Complete(void* data, Str, int, Str query, const CompletionContext*,
                    CompletionItem* out, int cap) {
    if (data) {
        (*(int*)data)++;
    }
    int n = 0;
    for (const CompletionItem& item : kItems) {
        if (len(query) > len(item.label)) {
            continue;
        }
        if (len(query) > 0 && !StrEq(Str(item.label.s, len(query)), query)) {
            continue;
        }
        if (n < cap && out) {
            out[n] = item;
        }
        n++;
    }
    return n;
}

static void TypingAWordOpensTheMenu() {
    int asked = 0;
    InputState s;
    s.kind = InputKind::Editor;
    s.completionProvider = &Complete;
    s.completionData = &asked;

    TypeChars(&s, "co");
    utassert(asked == 2);
    utassert(s.completion.open);
    utassert(len(s.completion.items) == 3); // const, continue, core
    utassert(s.completion.triggerStart == 0);
    utassert(s.completion.selected == 0);

    int start = -1;
    Str query = InputCompletionQuery(&s, &start);
    utassert(start == 0 && base::StrEq(query, StrL("co")));

    // A word nothing answers to closes it rather than showing an empty menu.
    TypeChars(&s, "zz");
    utassert(!s.completion.open);

    // And a field with no provider never opens one at all.
    InputState plain;
    TypeChars(&plain, "co");
    utassert(!plain.completion.open);
    utassert(ValueIs(plain, "co"));
}

static void TheMenuKeysMoveTheSelectionAndAccept() {
    InputState s;
    s.kind = InputKind::Editor;
    s.completionProvider = &Complete;

    TypeChars(&s, "co");
    utassert(Menu(&s, InputAction::MoveDown));
    utassert(s.completion.selected == 1);
    // Down at the end stays there rather than wrapping.
    utassert(Menu(&s, InputAction::MoveDown));
    utassert(Menu(&s, InputAction::MoveDown));
    utassert(s.completion.selected == 2);
    utassert(Menu(&s, InputAction::MoveUp));
    utassert(s.completion.selected == 1);

    // Enter writes the item over the word it was completing.
    utassert(Menu(&s, InputAction::Enter));
    utassert(ValueIs(s, "continue"));
    utassert(!s.completion.open);
    utassert(InputCursor(&s) == 8);

    // Escape closes it, and the keys go back to the editor once it is closed.
    InputSetValue(&s, Str{});
    TypeChars(&s, "f");
    utassert(s.completion.open);
    utassert(Menu(&s, InputAction::Escape));
    utassert(!s.completion.open);
    utassert(!Menu(&s, InputAction::Enter));
    utassert(!Menu(&s, InputAction::MoveDown));
}

static void AnAcceptedItemWritesItsInsertText() {
    InputState s;
    s.kind = InputKind::Editor;
    s.completionProvider = &Complete;

    InputSetValue(&s, StrL("x = "));
    InputSetSelectedRange(&s, nullptr, nullptr, 4, 4);
    TypeChars(&s, "cor");
    utassert(s.completion.open && len(s.completion.items) == 1);
    utassert(s.completion.triggerStart == 4);
    utassert(Menu(&s, InputAction::Enter));
    utassert(ValueIs(s, "x = core::"));

    // completions.rs deleting_prefix_invalidates_pending_completion (#3256):
    // a deletion invalidates what the provider said, and triggers nothing,
    // so the menu goes; typing again asks about the word as it now stands.
    InputSetValue(&s, Str{});
    TypeChars(&s, "cor");
    utassert(len(s.completion.items) == 1);
    InputPerform(&s, nullptr, nullptr, InputAction::Backspace, false);
    utassert(ValueIs(s, "co"));
    utassert(!s.completion.open);
    TypeChars(&s, "n");
    utassert(s.completion.open);
}

// ─── code actions ─────────────────────────────────────────────────────────

// TextConvertor's two simplest, which is enough to say what the menu does
// with what a provider offers.
static int Actions(void* data, Arena* a, Str text, Selection sel,
                   CodeActionItem* out, int cap) {
    if (data) {
        (*(int*)data)++;
    }
    if (sel.IsEmpty()) {
        return 0;
    }
    if (cap > 0 && out) {
        char* up = (char*)Alloc(a, sel.end - sel.start);
        for (int i = sel.start; i < sel.end; i++) {
            char c = text.s[i];
            up[i - sel.start] =
                c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
        }
        out[0].title = StrL("Convert to Uppercase");
        out[0].range = sel;
        out[0].newText = Str(up, sel.end - sel.start);
    }
    if (cap > 1 && out) {
        out[1].title = StrL("Delete");
        out[1].range = sel;
        out[1].newText = Str{};
    }
    return 2;
}

static void TheCodeActionMenuRewritesWhatIsSelected() {
    int asked = 0;
    InputState s;
    s.kind = InputKind::Editor;
    s.codeActionProvider = &Actions;
    s.codeActionData = &asked;

    InputSetValue(&s, StrL("hello world"));
    InputSetSelectedRange(&s, nullptr, nullptr, 0, 5);
    Act(&s, InputAction::ToggleCodeActions);
    utassert(asked == 1);
    utassert(s.codeActions.open && len(s.codeActions.items) == 2);
    utassert(s.codeActions.selected == 0);

    // The chord again asks again and replaces the menu that is up
    // (handle_code_action_trigger), rather than putting it away.
    uint64_t revision = s.codeActions.revision;
    Act(&s, InputAction::ToggleCodeActions);
    utassert(asked == 2);
    utassert(s.codeActions.open && len(s.codeActions.items) == 2);
    utassert(s.codeActions.revision != revision);

    // Down walks it and enter performs the one it is on.
    utassert(Menu2(&s, InputAction::MoveDown));
    utassert(s.codeActions.selected == 1);
    utassert(Menu2(&s, InputAction::MoveUp));
    utassert(Menu2(&s, InputAction::Enter));
    utassert(ValueIs(s, "HELLO world"));
    utassert(!s.codeActions.open);
    // One undo step, so the whole rewrite comes back at once.
    Act(&s, InputAction::Undo);
    utassert(ValueIs(s, "hello world"));

    // Escape closes it, and an empty selection is nothing to offer, so the
    // menu does not come up at all.
    InputSetSelectedRange(&s, nullptr, nullptr, 0, 5);
    Act(&s, InputAction::ToggleCodeActions);
    utassert(s.codeActions.open);
    utassert(Menu2(&s, InputAction::Escape));
    utassert(!s.codeActions.open);
    InputSetSelectedRange(&s, nullptr, nullptr, 3, 3);
    Act(&s, InputAction::ToggleCodeActions);
    utassert(!s.codeActions.open);

    // A field with no provider leaves the chord alone.
    InputState plain;
    InputSetValue(&plain, StrL("hello"));
    InputSetSelectedRange(&plain, nullptr, nullptr, 0, 5);
    utassert(!InputPerform(&plain, nullptr, nullptr,
                           InputAction::ToggleCodeActions, false));
    utassert(!plain.codeActions.open);
}

// ─── document colours ─────────────────────────────────────────────────────

// A provider that answers one colour over the first four characters, and
// counts how often it was asked.
static int OneColor(void* data, Str text, DocumentColor* out, int cap) {
    if (data) {
        (*(int*)data)++;
    }
    if (len(text) < 4) {
        return 0;
    }
    if (cap > 0 && out) {
        out[0].range = Selection{0, 4};
        out[0].color = Rgba{1, 2, 3, 255};
    }
    return 1;
}

static void DocumentColorsAreAskedForAgainAfterAnEdit() {
    int asked = 0;
    InputState s;
    s.kind = InputKind::Editor;
    s.documentColorProvider = &OneColor;
    s.documentColorData = &asked;

    InputSetValue(&s, StrL("#f0a is a colour"));
    InputUpdateDocumentColors(&s);
    utassert(asked == 1);
    utassert(len(s.documentColors) == 1);
    utassert(s.documentColors[0].range.start == 0);

    // Asking again with nothing changed answers off what is already there.
    InputUpdateDocumentColors(&s);
    utassert(asked == 1);

    // An edit makes them stale, and the next ask goes back to the provider.
    Type(&s, "x");
    InputUpdateDocumentColors(&s);
    utassert(asked == 2);

    // A field with no provider keeps an empty set and never asks.
    InputState plain;
    InputSetValue(&plain, StrL("#f0a"));
    InputUpdateDocumentColors(&plain);
    utassert(len(plain.documentColors) == 0);
}

static int ManyDocumentColors(void* data, Str text, DocumentColor* out,
                              int cap) {
    (void)text;
    int total = *(int*)data;
    for (int i = 0; i < total && i < cap; i++) {
        int start = total - 1 - i;
        out[i].range = {start, start + 1};
        out[i].color = Rgba{1, 2, 3, 255};
    }
    return total;
}

static void DocumentColorResponsesUseTheRustLimit() {
    int total = 1500;
    InputState s;
    s.kind = InputKind::Editor;
    s.documentColorProvider = &ManyDocumentColors;
    s.documentColorData = &total;
    InputSetValue(&s, StrL("x"));
    InputUpdateDocumentColors(&s);
    utassert(len(s.documentColors) == 1500);
    utassert(s.documentColors[0].range.start == 0);
    utassert(s.documentColors[1499].range.start == 1499);

    // Upstream rejects the whole response beyond 10,000. Keep the previous
    // valid cache rather than displaying a misleading prefix.
    total = kMaxDocumentColors + 1;
    s.documentColorsDirty = true;
    InputUpdateDocumentColors(&s);
    utassert(len(s.documentColors) == 1500);
}

static El* FindNamedEl(El* root, const char* name) {
    if (!root) {
        return nullptr;
    }
    if (root->id.s && base::StrEqI(root->id, name)) {
        return root;
    }
    for (El* c = root->first; c; c = c->next) {
        if (El* hit = FindNamedEl(c, name)) {
            return hit;
        }
    }
    return nullptr;
}

// search.rs: `v_flex().id("search-panel")` over `Button::new("prev")`,
// `Button::new("next")`, `Button::new("close")` and the rest. The names only
// have to be unique among siblings because the bar above them is a stateful
// element, and two editors on one page are two bars. The port spelled the
// bar's id into every child instead.
static void ReopeningFindSelectsItsQueryWithoutChangingUntouchedFrames() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    InputState editor;
    editor.searchable = true;
    InputSetValue(&editor, StrL("foo bar foo"));
    InputSetSearchQuery(&editor, &app, win, StrL("foo"), false);
    InputOpenSearch(&editor, &app, win, false);
    component::SearchPanel::New(&cx, StrL("find"), &editor)->IntoEl();
    InputState* query = win->input;
    utassert(query && query != &editor);
    utassert(StrEq(InputSelectedValue(query), StrL("foo")));
    InputSetSelectedRange(query, &app, win, 1, 1);
    component::SearchPanel::New(&cx, StrL("find"), &editor)->IntoEl();
    utassert(len(InputSelectedValue(query)) == 0);
    uint64_t revision = InputSearchActivationRevision(&editor);
    InputFocus(&editor, &app, win);
    InputOpenSearch(&editor, &app, win, false);
    component::SearchPanel::New(&cx, StrL("find"), &editor)->IntoEl();
    utassert(InputSearchActivationRevision(&editor) == revision + 1);
    utassert(win->input == query);
    utassert(StrEq(InputSelectedValue(query), StrL("foo")));
    InputBlur(query, &app, win);
    win->input = nullptr;
    win->prevInput = nullptr;
    WindowKeyedFree(win);
    ArenaDelete(arena);
    delete win;
    EntityDropAll(&app);
}

// overlay.rs: reopening_search_panel_preserves_the_previous_match. Closing
// and reopening Find keeps the previous occurrence in browsers. Neither Base
// reopening the session nor the styled panel echoing its retained query may
// reset the current match to zero.
static void ReopeningSearchPanelPreservesThePreviousMatch() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    InputState editor;
    editor.kind = InputKind::Editor;
    editor.searchable = true;
    InputSetValue(&editor, StrL("foo bar foo baz foo"));
    InputOpenSearch(&editor, &app, win, false);
    InputSetSearchQuery(&editor, &app, win, StrL("foo"), true);
    Selection range = {};
    utassert(InputSearchNext(&editor, &app, win, &range));
    utassert(range.start == 8 && range.end == 11);
    utassert(SearchMatcherIndex(&editor.search.matcher) == 1);
    InputCloseSearch(&editor, &app, win);
    InputOpenSearch(&editor, &app, win, false);
    utassert(SearchMatcherIndex(&editor.search.matcher) == 1);

    // The styled panel, built over the reopened session, echoes the query it
    // was given back to the editor.
    component::SearchPanel::New(&cx, StrL("find"), &editor)->IntoEl();
    InputState* query = win->input;
    utassert(query && query != &editor);
    InputSetSearchQuery(&editor, &app, win, InputValue(query),
                        editor.search.caseInsensitive);
    utassert(SearchMatcherIndex(&editor.search.matcher) == 1);
    {
        Str label = SearchMatcherLabel(arena, &editor.search.matcher);
        utassert(StrEq(label, StrL("2/3")));
    }
    utassert(InputSearchNext(&editor, &app, win, &range));
    utassert(range.start == 16 && range.end == 19);

    if (query) InputBlur(query, &app, win);
    win->input = nullptr;
    win->prevInput = nullptr;
    WindowKeyedFree(win);
    ArenaDelete(arena);
    delete win;
    EntityDropAll(&app);
}

// overlay.rs: typing_a_search_query_keeps_the_first_character. Each letter is
// its own edit, then the panel builds again. One update that types the whole
// word hides the bug, because the anchor is set and cleared before the next
// build. The document is the one the Rust test opens search on.
static void TypingASearchQueryKeepsTheFirstCharacter() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    InputState editor;
    editor.kind = InputKind::Editor;
    editor.searchable = true;
    InputSetValue(&editor, StrL("{\"host\": \"a.test\"}"));
    InputOpenSearch(&editor, &app, win, false);
    component::SearchPanel::New(&cx, StrL("find"), &editor)->IntoEl();
    InputState* query = win->input;
    utassert(query && query != &editor);

    const char letters[] = {'h', 'o', 's', 't'};
    char expected[5] = {};
    for (int i = 0; i < 4; i++) {
        expected[i] = letters[i];
        InputTypeChar(query, &app, win, (uint32_t)letters[i]);
        component::SearchPanel::New(&cx, StrL("find"), &editor)->IntoEl();
        utassert(StrEq(InputValue(query), Str(expected, i + 1)));
    }
    utassert(StrEq(editor.search.query, StrL("host")));

    InputBlur(query, &app, win);
    win->input = nullptr;
    win->prevInput = nullptr;
    WindowKeyedFree(win);
    ArenaDelete(arena);
    delete win;
    EntityDropAll(&app);
}

// test_search_shortcut_reaches_the_host_when_not_searchable /
// test_search_shortcut_opens_the_panel_when_searchable
static void SearchShortcutPropagatesWhenTheEditorIsNotSearchable() {
    App app;
    Window* win = new Window();
    win->app = &app;
    InputState editor;
    editor.kind = InputKind::Editor;
    editor.searchable = false;
    utassert(Sec(&editor, KeyF, false) == InputAction::Search);
    utassert(!InputPerform(&editor, &app, win, InputAction::Search, false));
    utassert(!editor.search.open);
    utassert(!SearchSessionIsActive(&editor.search));

    editor.searchable = true;
    utassert(InputPerform(&editor, &app, win, InputAction::Search, false));
    utassert(editor.search.open);
    utassert(SearchSessionIsActive(&editor.search));
    delete win;
}

static void TwoFindBarsHaveTwoPrevButtons() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.app = &app;
    cx.win = win;
    cx.a = a;

    InputState one;
    InputState two;
    one.searchable = true;
    two.searchable = true;
    InputOpenSearch(&one, &app, win, false);
    InputOpenSearch(&two, &app, win, false);

    El* page = Div(a);
    El* left = component::SearchPanel::New(&cx, StrL("left"), &one)->IntoEl();
    El* right = component::SearchPanel::New(&cx, StrL("right"), &two)->IntoEl();
    page->Child(left)->Child(right);
    IdsCollect(page);

    El* prevL = FindNamedEl(left, "prev");
    El* prevR = FindNamedEl(right, "prev");
    utassert(prevL && prevR);
    utassert(prevL->clickId != 0 && prevR->clickId != 0);
    utassert(prevL->clickId != prevR->clickId);
    // And the bar's own children are not each other.
    El* nextL = FindNamedEl(left, "next");
    utassert(nextL && nextL->clickId != prevL->clickId);

    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

// crates/ui/src/input/state.rs, editor.rs and popovers/*.rs. The three text
// aliases share InputState in this runtime, but the tagged façade must retain
// their concrete identity and every source-named overlay must operate on the
// same sessions the editor renders.
static void TheUiInputFacadeKeepsTheSourceShapes() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};

    InputState state;
    InputSetValue(&state, StrL("alpha"));
    component::AnyInputState any = component::AnyInputState::From(&state);
    utassert(any.kind == component::AnyInputKind::Input);
    utassert(any.AsInput() == &state && !any.AsTextarea() && !any.AsEditor());
    utassert(StrEqI(any.Value(a, &app), "alpha"));

    state.masked = true;
    Str masked = any.Value(a, &app);
    utassert(len(masked) == 15); // five UTF-8 bullets
    state.masked = false;
    InputFocus(&state, &app, win);
    utassert(any.FocusHandleOf(win, &app).IsValid());
    utassert(FocusHandleIsFocused(win, any.FocusHandleOf(win, &app)));

    state.kind = InputKind::Textarea;
    any = component::AnyInputState::From(&state);
    utassert(any.AsTextarea() == &state && !any.AsInput());
    state.kind = InputKind::Editor;
    any = component::AnyInputState::From(&state);
    utassert(any.AsEditor() == &state && !any.AsTextarea());

    Entity<OtpState> otp = EntityNewState<OtpState>(&app);
    OtpState* otpState = otp.Get(&app);
    OtpSetValue(otpState, StrL("42"));
    component::AnyInputState anyOtp = component::AnyInputState::FromOtp(otp);
    utassert(anyOtp.AsOtp().id == otp.id && !anyOtp.AsEditor());
    utassert(StrEqI(anyOtp.Value(a, &app), "42"));
    otpState->masked = true;
    utassert(anyOtp.Value(a, &app).len == 6);
    utassert(anyOtp == component::AnyInputState::FromOtp(otp));

    gpui::Style refinement;
    refinement.width = 321;
    El* editor = component::Editor::New(&cx, StrL("source-editor"), &state)
                     ->H(180)
                     ->Readonly()
                     ->Disabled(true)
                     ->TabIndex(3)
                     ->AriaLabel(StrL("Source"))
                     ->Language(StrL("rust"))
                     ->ActiveLine()
                     ->IndentGuides()
                     ->Folding()
                     ->Refine(refinement, StyleFieldWidth)
                     ->IntoEl();
    utassert(editor);
    utassert(state.kind == InputKind::Editor);
    utassert(state.mode.kind == LayoutModeKind::CodeEditor);
    utassert(state.mode.folding);
    utassert(state.readonly && state.disabled);
    utassert(editor->style.tabIndex == 3);
    // The frame is presentational. The editor row owns the text role.
    utassert(editor->accessibility.role == AccessibilityRole::None);
    El* semantic = nullptr;
    {
        El* stack[64];
        int n = 0;
        stack[n++] = editor;
        while (n > 0) {
            El* here = stack[--n];
            if (here->accessibility
                    .role == AccessibilityRole::MultilineTextInput) {
                semantic = here;
                break;
            }
            for (El* child = here->first; child; child = child->next) {
                if (n < 64) {
                    stack[n++] = child;
                }
            }
        }
    }
    utassert(semantic);
    utassert(StrEq(semantic->accessibility.label, StrL("Source")));
    utassert((editor->StyleStates()->refineSet & StyleFieldWidth) != 0);
    utassert(state.focus.IsValid());
    // editor.rs: `.font_family(cx.theme().mono_font_family)` under the
    // caller's own, and the rows are measured in the family they draw in.
    uint16_t word = state.lastFontWord;
    utassert((word & kFontMono) != 0);
    utassert(FontFamilyOf(word) ==
             FontFamilyIntern(ThemeNow(&app).monoFontFamily));
    component::Editor::New(&cx, StrL("source-editor"), &state)
        ->FontFamily(StrL("Monaco"))
        ->IntoEl();
    utassert(FontFamilyOf(state.lastFontWord) ==
             FontFamilyIntern(StrL("Monaco")));
    utassert((state.lastFontWord & kFontMono) != 0);

    state.disabled = false;
    state.readonly = false;
    InputSetValue(&state, StrL("a"));
    CompletionItem completions[2] = {};
    completions[0].label = StrL("alpha");
    completions[1].label = StrL("atom");
    component::CompletionMenu* completion =
        component::CompletionMenu::New(&cx, &state)
            ->UpdateQuery(0, StrL("a"))
            ->Show(1, completions, 2);
    utassert(state.completion.open && len(state.completion.items) == 2);
    utassert(StrEqI(state.completion.query, "a"));
    El* completionEl = completion->IntoEl();
    utassert(completionEl && completionEl->onMouseDownOut.IsValid());
    utassert(completion->HandleAction(InputAction::MoveDown));
    utassert(state.completion.selected == 1);
    completion->Hide();
    utassert(!state.completion.open);

    CodeActionItem actions[2] = {};
    actions[0].title = StrL("First");
    actions[1].title = StrL("Second");
    component::CodeActionMenu* codeActions =
        component::CodeActionMenu::New(&cx, &state)->Show(1, actions, 2);
    El* codeActionEl = codeActions->IntoEl();
    utassert(codeActionEl && codeActionEl->onMouseDownOut.IsValid());
    utassert(codeActions->HandleAction(InputAction::MoveDown));
    utassert(state.codeActions.selected == 1);
    codeActions->Hide();
    utassert(!state.codeActions.open);

    Diagnostic diagnostic;
    diagnostic.range = {0, 1};
    diagnostic.severity = DiagnosticSeverity::Warning;
    diagnostic.message = StrL("**warning**");
    VecAppend(state.diagnostics, diagnostic);
    state.hoverDiagnosticX = 20;
    state.hoverDiagnosticY = 30;
    state.popoverTriggerBounds = {10, 20, 30, 16};
    El* diagnosticEl = component::DiagnosticPopover::New(&cx, &state, 0)
                           ->IntoEl();
    utassert(diagnosticEl && diagnosticEl->style.explicitPositioner);
    state.hoverX = 40;
    state.hoverY = 50;
    El* hoverEl =
        component::HoverPopover::New(&cx, &state, {0, 1}, StrL("`hover`"))
            ->IntoEl();
    utassert(hoverEl && hoverEl->style.explicitPositioner);

    InputBlur(&state, &app, win);
    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

static int DummyDefinitions(void*, Arena*, Str, int, DefinitionLink*, int) {
    return 0;
}

static void BaseInputCoreKeepsTheSourceModeAndPresentationSeams() {
    utassert(MultiLineMode::Includes(InputKind::Textarea));
    utassert(MultiLineMode::Includes(InputKind::Editor));
    utassert(!MultiLineMode::Includes(InputKind::Input));

    InputState state;
    state.kind = InputKind::Editor;
    state.readonly = true;
    state.masked = true;
    state.selectedRange = {0, 2};
    state.definitionProvider = DummyDefinitions;
    InputSetPlaceholder(&state, StrL("value"));
    InputModeKind mode = InputModeKind::Of(&state);
    utassert(mode.IsMultiLine() && mode.IsCodeEditor());
    EditorExtras extras = EditorExtras::Of(&state);
    utassert(extras.state == &state && extras.HasDefinition());

    InputContextMenuCapabilities capabilities =
        InputContextMenuCapabilities::Of(&state);
    utassert(capabilities.IsReadonly());
    utassert(!capabilities.IsEditable());
    utassert(capabilities.HasSelection());
    utassert(capabilities.IsMasked());
    utassert(!capabilities.IsCopyable());
    utassert(capabilities.HasDefinition());

    Arena* arena = ArenaNew();
    InputPresentation presentation = InputPresentation::Of(arena, &state);
    utassert(presentation.readonly && presentation.multiLine);
    utassert(presentation.codeEditor && presentation.masked);
    utassert(base::StrEq(presentation.placeholder, StrL("value")));

    Style normal;
    normal.color = Rgb(1, 2, 3);
    Style focus;
    focus.color = Rgb(4, 5, 6);
    Style disabled;
    disabled.opacity = 0.5f;
    InputStyles styles;
    styles.Focused(focus, StyleFieldColor)
        .Disabled(disabled, StyleFieldOpacity);
    styles.Apply(&normal, true, true);
    utassert(
        normal.color.r == focus.color.r && normal.color.g == focus.color.g &&
        normal.color.b == focus.color.b && normal.color.a == focus.color.a);
    utassertnear(normal.opacity, 0.5f);

    // input.rs's built-in menu. A read-only code editor can still go to a
    // definition; the items that change the text, and the copy items of a
    // masked value, are disabled; Select All always is not.
    NativeMenu menu;
    InputDefaultNativeMenu(&state, &menu);
    utassert(len(menu.items) == 8);
    utassert(menu.items[0].goToDefinition && !menu.items[0].disabled);
    utassert(menu.items[1].action == InputAction::ToggleCodeActions &&
             menu.items[1].disabled);
    utassert(menu.items[2].kind == NativeMenuItemKind::Separator);
    utassert(menu.items[3].action == InputAction::Cut && menu.items[3]
                                                             .disabled);
    utassert(menu.items[4].action == InputAction::Copy && menu.items[4]
                                                              .disabled);
    utassert(menu.items[5].action == InputAction::Paste && menu.items[5]
                                                               .disabled);
    utassert(menu.items[7].action == InputAction::SelectAll && !menu.items[7]
                                                                    .disabled);
    // A plain editable input with a selection: no code rows, and Cut, Copy
    // and Paste are live.
    InputState plain;
    InputSetValue(&plain, StrL("hello"));
    plain.selectedRange = {0, 2};
    NativeMenu plainMenu;
    InputDefaultNativeMenu(&plain, &plainMenu);
    utassert(len(plainMenu.items) == 5);
    utassert(!plainMenu.items[0].disabled && !plainMenu.items[1].disabled &&
             !plainMenu.items[2].disabled);
    ArenaDelete(arena);
}

static void DecorationsAreIndependentClippedAndTrackEdits() {
    InputState state;
    state.kind = InputKind::Editor;
    InputSetValue(&state, StrL("héllo"));
    DecorationCollections collections(&state);

    TextSpan firstStyle;
    firstStyle.color = Rgb(1, 2, 3);
    TextSpan secondStyle;
    secondStyle.bg = Rgb(4, 5, 6);
    TextDecoration firstValue = TextDecoration::New({2, 4}, firstStyle);
    TextDecoration secondValue = TextDecoration::New({5, 100}, secondStyle);
    TextDecorationCollection first = collections.Create(&firstValue, 1);
    TextDecorationCollection second = collections.Create(&secondValue, 1);

    Selection ranges[2] = {};
    utassert(first.GetRanges(ranges, 2) == 1);
    utassert(ranges[0].start == 1 && ranges[0].end == 4);
    utassert(second.GetRanges(ranges, 2) == 1);
    utassert(ranges[0].start == 5 && ranges[0].end == 6);

    TextSpan overlapStyle = secondStyle;
    overlapStyle.bg = Rgb(7, 8, 9);
    TextDecoration overlap = TextDecoration::New({3, 6}, overlapStyle);
    utassert(second.Append(&overlap, 1));
    TextSpan spans[4] = {};
    int n = collections.BuildSpans(spans, 4);
    utassert(n == 3);
    utassert(spans[0].lo == 1 && spans[0].hi == 3);
    utassert(spans[1].lo == 3 && spans[1].hi == 4);
    utassert(RgbaEq(spans[1].color, firstStyle.color) &&
             RgbaEq(spans[1].bg, overlapStyle.bg));
    utassert(spans[2].lo == 4 && spans[2].hi == 6);
    utassert(RgbaEq(spans[2].bg, overlapStyle.bg));

    collections.AdjustForEdit({0, 0}, 2);
    utassert(first.GetRanges(ranges, 2) == 1);
    utassert(ranges[0].start == 3 && ranges[0].end == 6);
    collections.AdjustForEdit({3, 6}, 1);
    utassert(first.GetRanges(ranges, 2) == 1);
    utassert(ranges[0].start == 3 && ranges[0].end == 4);
}

// decorations.rs
// geometric_collections_share_utf8_normalization_and_edit_affinity
static void GeometricCollectionsShareUtf8NormalizationAndEditAffinity() {
    RangeDecorationCollections collections;
    Str text = StrL("h\xC3\xA9llo world");
    RangeDecoration firstIn[3] = {RangeDecoration::New({2, 4}),
                                  RangeDecoration::New({2, 1}),
                                  RangeDecoration::New({100, 200})};
    Vec<RangeDecoration> normalized;
    RangeDecorationsNormalize(text, firstIn, 3, &normalized);
    uint64_t first = collections.Create(normalized.els, len(normalized));
    RangeDecoration secondIn = RangeDecoration::New({7, 12});
    VecClear(normalized);
    RangeDecorationsNormalize(text, &secondIn, 1, &normalized);
    uint64_t second = collections.Create(normalized.els, len(normalized));
    auto firstRange = [&]() { return collections.Get(first)->decorations[0]; };
    utassert(len(collections.Get(first)->decorations) == 1);
    utassert(firstRange().range.start == 1 && firstRange().range.end == 4);
    collections.AdjustForEdit({1, 1}, 2);
    utassert(firstRange().range.start == 3 && firstRange().range.end == 6);
    collections.AdjustForEdit({6, 6}, 1);
    utassert(firstRange().range.start == 3 && firstRange().range.end == 6);
    collections.AdjustForEdit({4, 4}, 2);
    utassert(firstRange().range.start == 3 && firstRange().range.end == 8);
    collections.AdjustForEdit({3, 8}, 0);
    utassert(len(collections.Get(first)->decorations) == 0);
    utassert(len(collections.Get(second)->decorations) > 0);
    utassert(collections.Remove(first));
    uint64_t third = collections.Create(nullptr, 0);
    utassert(third != first);
    RangeDecoration one = RangeDecoration::New({0, 1});
    utassert(!collections.Set(first, &one, 1));
    utassert(collections.Get(second) != nullptr);
}

static bool IntersectingIs(const RangeDecorationCollections& collections,
                           const Selection* query, int nQuery,
                           const Selection* want, int nWant) {
    const RangeDecoration* got[16] = {};
    int n = collections.Intersecting(query, nQuery, got, 16);
    if (n != nWant) {
        return false;
    }
    for (int i = 0; i < n; i++) {
        if (got[i]->range.start != want[i].start ||
            got[i]->range.end != want[i].end) {
            return false;
        }
    }
    return true;
}

// decorations.rs visible_query_preserves_layers_and_skips_folded_spans
static void VisibleQueryPreservesLayersAndSkipsFoldedSpans() {
    RangeDecorationCollections collections;
    RangeDecoration firstIn[4] = {
        RangeDecoration::New({90, 100}), RangeDecoration::New({0, 100}),
        RangeDecoration::New({40, 50}), // hidden in a fold
        RangeDecoration::New({0, 5})};
    uint64_t first = collections.Create(firstIn, 4);
    RangeDecoration secondIn = RangeDecoration::New({2, 4});
    collections.Create(&secondIn, 1);
    Selection query[2] = {{0, 5}, {90, 100}};
    Selection want1[4] = {{90, 100}, {0, 100}, {0, 5}, {2, 4}};
    utassert(IntersectingIs(collections, query, 2, want1, 4));
    collections.AdjustForEdit({0, 0}, 1);
    Selection want2[4] = {{91, 101}, {1, 101}, {1, 6}, {3, 5}};
    utassert(IntersectingIs(collections, query, 2, want2, 4));
    RangeDecoration replaced = RangeDecoration::New({50, 60});
    collections.Set(first, &replaced, 1);
    Selection want3[1] = {{3, 5}};
    utassert(IntersectingIs(collections, query, 2, want3, 1));
}

// decorations.rs
// interval_index_culls_large_collections_even_with_a_spanning_range
static void IntervalIndexCullsLargeCollectionsEvenWithASpanningRange() {
    Vec<RangeDecoration> decorations;
    for (int ix = 0; ix < 100000; ix++) {
        VecAppend(decorations, RangeDecoration::New({ix * 10, ix * 10 + 5}));
    }
    VecAppend(decorations, RangeDecoration::New({0, 1000000}));
    DecorationIndex index;
    index.Rebuild(decorations.els, len(decorations));
    Selection queries[4] = {
        {0, 1}, {500000, 500020}, {999990, 1000001}, {1000000, 1000010}};
    for (Selection query : queries) {
        Vec<int> matches;
        int visited =
            index.Query(decorations.els, 0, len(decorations), query, &matches);
        std::sort(matches.els, matches.els + len(matches));
        Vec<int> expected;
        for (int ix = 0; ix < len(decorations); ix++) {
            Selection r = decorations[ix].range;
            if (r.start < query.end && r.end > query.start) {
                VecAppend(expected, ix);
            }
        }
        bool same = len(matches) == len(expected);
        for (int i = 0; same && i < len(matches); i++) {
            same = matches[i] == expected[i];
        }
        utassert(same);
        utassert(visited < 100);
    }
}

// decorations.rs
// interval_index_matches_linear_reference_for_overlaps_and_mutations
static void IntervalIndexMatchesLinearReferenceForOverlapsAndMutations() {
    RangeDecorationCollections collections;
    Vec<RangeDecoration> initial;
    for (int ix = 0; ix < 512; ix++) {
        int start = (ix * 37) % 997;
        VecAppend(initial, RangeDecoration::New({start, start + ix % 61 + 1}));
    }
    uint64_t id = collections.Create(initial.els, len(initial));
    Selection edits[3] = {{0, 0}, {300, 450}, {900, 1100}};
    bool allSame = true;
    for (Selection edit : edits) {
        collections.AdjustForEdit(edit, 3);
        for (int start = 0; start < 1100; start += 13) {
            Selection query = {start, start + 17};
            const Vec<RangeDecoration>& all = collections.Get(id)->decorations;
            Vec<Selection> expected;
            for (int i = 0; i < len(all); i++) {
                if (all[i].range.start < query.end &&
                    all[i].range.end > query.start) {
                    VecAppend(expected, all[i].range);
                }
            }
            int n = collections.Intersecting(&query, 1, nullptr, 0);
            Vec<const RangeDecoration*> got;
            VecResize(got, n);
            collections.Intersecting(&query, 1, got.els, n);
            bool same = n == len(expected);
            for (int i = 0; same && i < n; i++) {
                same = got[i]->range.start == expected[i].start &&
                       got[i]->range.end == expected[i].end;
            }
            allSame = allSame && same;
        }
    }
    utassert(allSame);
}

static RangeCorners CornersAt(float l, float t, float r, float b) {
    RangeCorners c;
    c.topLeft = {l, t};
    c.topRight = {r, t};
    c.bottomLeft = {l, b};
    c.bottomRight = {r, b};
    return c;
}

static bool PointsAre(const Point* got, int n, const Point* want, int nWant) {
    if (n != nWant) {
        return false;
    }
    for (int i = 0; i < n; i++) {
        if (fabsf(got[i].x - want[i].x) > 1e-4f ||
            fabsf(got[i].y - want[i].y) > 1e-4f) {
            return false;
        }
    }
    return true;
}

// element.rs frame_outline_is_continuous_across_different_line_widths
static void FrameOutlineIsContinuousAcrossDifferentLineWidths() {
    RangeCorners corners[2] = {CornersAt(2, 0, 20, 10),
                               CornersAt(0, 10, 12, 20)};
    Vec<Point> points;
    FrameOutlinePoints(corners, 2, &points);
    Point want[9] = {{2, 0},  {20, 0}, {20, 10}, {12, 10}, {12, 20},
                     {0, 20}, {0, 10}, {2, 10},  {2, 0}};
    utassert(PointsAre(points.els, len(points), want, 9));
}

// element.rs frame_outline_keeps_horizontal_space_between_the_stroke_and_text
static void FrameOutlineKeepsHorizontalSpaceBetweenTheStrokeAndText() {
    RangeCorners corners[1] = {CornersAt(2, 0, 20, 10)};
    RangeCorners padded = corners[0];
    PadFrameCorners(&padded, 1, 1.f);
    utassertnear(padded.topLeft.x, 1.f);
    utassertnear(padded.topRight.x, 21.f);
    utassertnear(padded.bottomLeft.x, 1.f);
    utassertnear(padded.bottomRight.x, 21.f);
    utassertnear(padded.topLeft.y, 0.f);
    utassertnear(padded.bottomRight.y, 10.f);
    Vec<Point> points;
    FrameOutlinePoints(corners, 1, &points);
    utassert(len(points) > 0 && points[0] == points[len(points) - 1]);
}

// element.rs
// frame_outline_stroke_is_aligned_to_physical_pixels_at_each_scale_factor
static void FrameOutlineStrokeIsAlignedToPhysicalPixelsAtEachScaleFactor() {
    struct Case {
        float scale;
        float width;
        Point want[2];
    };
    Case cases[3] = {
        {1.f, 1.f, {{0.5f, 1.5f}, {10.5f, 20.5f}}},
        {1.5f, 2.f / 3.f, {{1.f / 3.f, 5.f / 3.f}, {11.f, 61.f / 3.f}}},
        {2.f, 1.f, {{0.f, 2.f}, {10.5f, 20.5f}}},
    };
    for (const Case& c : cases) {
        Point points[2] = {{0.2f, 1.8f}, {10.7f, 20.3f}};
        float width = SnapFrameOutline(points, 2, 1.f, c.scale);
        utassertnear(width, c.width);
        utassert(PointsAre(points, 2, c.want, 2));
    }
}

// element.rs frame_outline_keeps_its_vertical_edges_inside_the_content_mask
static void FrameOutlineKeepsItsVerticalEdgesInsideTheContentMask() {
    Point points[5] = {{9.5f, 2.5f},
                       {20.5f, 2.5f},
                       {20.5f, 10.5f},
                       {9.5f, 10.5f},
                       {9.5f, 2.5f}};
    ClampFrameToContentMask(points, 5, 1.f, Bounds{10, 0, 10, 20});
    Point want[5] = {{10.5f, 2.5f},
                     {19.5f, 2.5f},
                     {19.5f, 10.5f},
                     {10.5f, 10.5f},
                     {10.5f, 2.5f}};
    utassert(PointsAre(points, 5, want, 5));

    // Wholly beside the mask, both edges would meet in one line inside it.
    for (float offset : {-11.f, 11.f}) {
        Point beside[5] = {{9.5f + offset, 2.5f},
                           {20.5f + offset, 2.5f},
                           {20.5f + offset, 10.5f},
                           {9.5f + offset, 10.5f},
                           {9.5f + offset, 2.5f}};
        utassert(
            !ClampFrameToContentMask(beside, 5, 1.f, Bounds{10, 0, 10, 20}));
    }
}

static bool CollectionRangesAre(const RangeDecorationCollection& c,
                                const Selection* want, int nWant) {
    Selection got[8] = {};
    int n = c.GetRanges(got, 8);
    if (n != nWant) {
        return false;
    }
    for (int i = 0; i < n; i++) {
        if (got[i].start != want[i].start || got[i].end != want[i].end) {
            return false;
        }
    }
    return true;
}

// element.rs
// geometric_decorations_track_edits_history_replacement_and_owner_lifetime. The
// element.rs tests that lay the editor out and measure the corners (viewport
// clipping, shaped wrap boundaries and newline cells, CRLF, folds) need a
// window this suite does not draw; the story's Decorations tab shows them, and
// the paint path is RangeDecorationCorners in src/base/input.cpp.
static void GeometricDecorationsTrackEditsHistoryReplacementAndOwnerLifetime() {
    InputState* s = new InputState();
    s->kind = InputKind::Editor;
    InputSetValue(s, StrL("abc def"));
    RangeDecoration firstIn = RangeDecoration::New({4, 7});
    RangeDecoration secondIn = RangeDecoration::New({0, 3});
    RangeDecorationCollection first =
        InputCreateRangeDecorationsCollection(s, &firstIn, 1);
    RangeDecorationCollection second =
        InputCreateRangeDecorationsCollection(s, &secondIn, 1);

    InputSetSelectedRange(s, nullptr, nullptr, 0, 0);
    Type(s, "\n");
    Selection r58[1] = {{5, 8}};
    Selection r47[1] = {{4, 7}};
    utassert(CollectionRangesAre(first, r58, 1));
    Act(s, InputAction::Undo);
    utassert(CollectionRangesAre(first, r47, 1));
    Act(s, InputAction::Redo);
    utassert(CollectionRangesAre(first, r58, 1));
    first.Clear();
    Selection r14[1] = {{1, 4}};
    utassert(CollectionRangesAre(second, r14, 1));
    RangeDecoration again = RangeDecoration::New({5, 8});
    first.Append(&again, 1);
    InputReplaceAll(s, nullptr, nullptr, StrL("formatted"));
    Selection r09[1] = {{0, 9}};
    utassert(CollectionRangesAre(first, r09, 1));
    Act(s, InputAction::Undo);
    // Annotations are transformed, not snapshotted in undo history.
    Selection r08[1] = {{0, 8}};
    utassert(CollectionRangesAre(first, r08, 1));
    InputSetValue(s, StrL("new"));
    Selection r03[1] = {{0, 3}};
    utassert(CollectionRangesAre(first, r03, 1));
    RangeDecorationCollection clone = first;
    first.Dispose();
    RangeDecoration one = RangeDecoration::New({0, 1});
    clone.Append(&one, 1);
    utassert(clone.GetRanges(nullptr, 0) == 0);
    utassert(CollectionRangesAre(second, r03, 1));
    InputSetValue(s, StrL(""));
    utassert(second.GetRanges(nullptr, 0) == 0);

    // The editor dropped: every handle is a harmless no-op from then on.
    delete s;
    second.Append(&one, 1);
    utassert(!second.IsValid() && second.GetRanges(nullptr, 0) == 0);
}

// element.rs line_number_column_stays_at_three_digits_then_grows_up_to_seven
// and displayed_line_number_stays_within_seven_digits.
// editor_line_number_gutter_resizes_with_document_lines draws a window; the
// width it compares is 7px per InputLineNumberLen column here.
static void LineNumberColumnStaysAtThreeDigitsThenGrowsUpToSeven() {
    utassert(InputLineNumberLen(1) == 3);
    utassert(InputLineNumberLen(9) == 3);
    utassert(InputLineNumberLen(10) == 3);
    utassert(InputLineNumberLen(999) == 3);
    utassert(InputLineNumberLen(1000) == 4);
    utassert(InputLineNumberLen(999999) == 6);
    utassert(InputLineNumberLen(9999999) == 7);
    utassert(InputLineNumberLen(10000000) == 8);
    utassert(InputDisplayedLineNumber(42) == 42);
    utassert(InputDisplayedLineNumber(9999999) == 9999999);
    utassert(InputDisplayedLineNumber(10000000) == 10000000);
    utassert(InputLineNumberLen(1000000000) == 9);
    utassert(InputDisplayedLineNumber(1000000000) == 999999999);
}

static void DiagnosticSetOwnsMetadataAndAnswersRanges() {
    DiagnosticSet set(
        StrL("Hello, 你好warld!\nThis is a test.\nGoodbye, world!"));
    DiagnosticRelatedInformation related = {
        StrL("file:///other.cpp"), {1, 2}, StrL("first declared here")};
    DiagnosticTag tag = DiagnosticTag::Deprecated;
    Diagnostic spelling;
    spelling.range = {7, 19};
    spelling.severity = DiagnosticSeverity::Warning;
    spelling.message = StrL("Spelling mistake");
    spelling.source = StrL("spell");
    spelling.relatedInformation = &related;
    spelling.nRelatedInformation = 1;
    spelling.tags = &tag;
    spelling.nTags = 1;
    set.Push(spelling);

    Diagnostic syntax;
    syntax.range = {45, 50};
    syntax.severity = DiagnosticSeverity::Error;
    syntax.message = StrL("Syntax error");
    set.Push(syntax);
    utassert(set.Len() == 2);
    utassert(set.Summary().start == 7 && set.Summary().end == 50);

    const DiagnosticEntry* found = set.ForOffset(10);
    utassert(found &&
             base::StrEq(found->diagnostic.message, StrL("Spelling mistake")));
    utassert(found->diagnostic.nRelatedInformation == 1);
    utassert(base::StrEq(found->diagnostic.relatedInformation[0].message,
                         StrL("first declared here")));
    utassert(found->diagnostic.tags[0] == DiagnosticTag::Deprecated);
    utassert(set.ForOffset(30) == nullptr);

    const DiagnosticEntry* entries[3] = {};
    utassert(set.Range({6, 48}, entries, 2) == 2);

    // Pushed last, but found where it stands in the text.
    Diagnostic info;
    info.range = {25, 29};
    info.severity = DiagnosticSeverity::Info;
    info.message = StrL("Info message");
    set.Push(info);
    found = set.ForOffset(26);
    utassert(found && StrEq(found->diagnostic.message, info.message));
    utassert(set.Range({20, 44}, entries, 3) == 1);
    utassert(StrEq(entries[0]->diagnostic.message, info.message));
    utassert(set.Range({0, len(set.text)}, entries, 3) == 3);
    utassert(StrEq(entries[0]->diagnostic.message, spelling.message));
    utassert(StrEq(entries[1]->diagnostic.message, info.message));
    utassert(StrEq(entries[2]->diagnostic.message, syntax.message));
    set.Clear();
    utassert(set.IsEmpty());

    // Pushed backwards, and one that starts where another does.
    StrBuilder lines;
    for (int i = 0; i < 200; i++) lines.Append(StrL("abcdefgh\n"));
    set.Reset(Str(lines.els, len(lines)));
    InputState editor;
    for (int line = 199; line >= 0; line--) {
        Diagnostic item;
        item.range = {line * 9 + 2, line * 9 + 5};
        set.Push(item);
        InputPushDiagnostic(&editor, item);
    }
    Diagnostic second;
    second.range = {2, 4};
    InputPushDiagnostic(&editor, second);
    utassert(len(editor.diagnostics) == 201);
    utassert(editor.diagnostics[0].range.end == 5);
    utassert(editor.diagnostics[1].range.end == 4);
    for (int line = 0; line < 200; line++) {
        const DiagnosticEntry* item = set.ForOffset(line * 9 + 3);
        utassert(item && item->range.start == line * 9 + 2);
        utassert(!set.ForOffset(line * 9 + 7));
        utassert(editor.diagnostics[line ? line + 1 : 0]
                     .range.start == line * 9 + 2);
    }
}

static bool ResolveKeyword(void*, Str name, TextSpan* out) {
    if (!base::StrEq(name, StrL("keyword"))) {
        return false;
    }
    out->color = Rgb(10, 20, 30);
    return true;
}

static Str HighlighterLanguage(void*) {
    return StrL("cpp");
}

static int HighlighterStyles(void*, Selection range,
                             const HighlightStyleResolver* resolver, Arena* a,
                             TextSpan** out) {
    TextSpan style;
    if (!resolver || !resolver->Style(StrL("keyword"), &style)) {
        return 0;
    }
    style.lo = range.start;
    style.hi = range.end;
    auto* spans = (TextSpan*)a->Alloc((int)sizeof(TextSpan));
    spans[0] = style;
    *out = spans;
    return 1;
}

static void HighlighterContractsAreDependencyFreeAndFunctional() {
    HighlightStyleResolver resolver;
    resolver.style = ResolveKeyword;
    InputHighlighter highlighter;
    highlighter.language = HighlighterLanguage;
    highlighter.styles = HighlighterStyles;
    utassert(base::StrEq(highlighter.Language(), StrL("cpp")));
    Arena* a = ArenaNew();
    TextSpan* spans = nullptr;
    utassert(highlighter.Styles({2, 5}, &resolver, a, &spans) == 1);
    utassert(spans[0].lo == 2 && spans[0].hi == 5);
    utassert(spans[0].color.r == Rgb(10, 20, 30).r);
    ArenaDelete(a);
}

struct DiagnosticTagsView {
    static constexpr Rgba kSyntax = {0, 0, 255, 255};
    static constexpr Rgba kForeground = {40, 50, 60, 255};
    static constexpr DiagnosticColors kColors = {
        {255, 0, 0, 255},
        {255, 255, 0, 255},
        {0, 80, 255, 255},
        {0, 255, 0, 255},
    };
    InputState input;
    El* line = nullptr;

    static int Styles(void*, Selection range, const HighlightStyleResolver*,
                      Arena* a, TextSpan** out) {
        auto* span = ArenaNew<TextSpan>(a);
        span->lo = range.start;
        span->hi = range.end;
        span->color = kSyntax;
        span->fontWeight = FontWeight::Bold;
        span->fontStyle = HighlightFontStyle::Italic;
        *out = span;
        return 1;
    }

    void SetText(Str text) {
        input.kind = InputKind::Editor;
        input.mode.kind = LayoutModeKind::CodeEditor;
        // Inspect the single row the editor builds during render.
        input.softWrap = false;
        input.highlighter.styles = &Styles;
        InputSetValue(&input, text);
    }

    static El* FindLine(El* el, Str text) {
        if (el->kind == ElKind::Text && StrEq(el->text, text)) return el;
        for (El* child = el->first; child; child = child->next) {
            if (El* found = FindLine(child, text)) return found;
        }
        return nullptr;
    }

    static El* Render(DiagnosticTagsView* self, Ctx* cx) {
        InputEditorStyle style;
        style.foreground = kForeground;
        style.diagnostics = kColors;
        El* editor = gpui::Editor::New(cx, &self->input, style);
        self->line = FindLine(editor, InputValue(&self->input));
        return editor;
    }

    const TextHighlight* Highlights(int count) const {
        const ElLifecycle* lc = line ? line->lifecycle : nullptr;
        utassert(lc && lc->highlightCount == count);
        return lc && lc->highlightCount == count ? lc->highlights : nullptr;
    }
};

struct DiagnosticStrikePaint {
    Bounds range;
    Rgba ink;
    bool found = false;

    static void Visit(DiagnosticStrikePaint* self,
                      const scene::PaintedShape& shape) {
        const Bounds& b = shape.bounds;
        if (RgbaEq(shape.color, self->ink) && b.h == 1.f &&
            fabsf(b.x - self->range.x) < 0.01f &&
            fabsf(b.w - self->range.w) < 0.01f && b.y > self->range.y &&
            b.Bottom() < self->range.Bottom()) {
            self->found = true;
        }
    }
};

// input/base/diagnostic_tests.rs diagnostic_tags_preserve_syntax_and_severity.
static void DiagnosticTagsPreserveSyntaxAndSeverity() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<DiagnosticTagsView>(app);
    auto* view = entity.Get(app);
    Str text = StrL("let unused = 1;");
    view->SetText(text);
    Window* win = TestWindowOpen(app, entity, 240, 140);
    using Tag = DiagnosticTag;
    const Tag tags[] = {Tag::Unnecessary, Tag::Deprecated, Tag::Unnecessary,
                        Tag::Deprecated};
    const Tag unknown = (Tag)99;
    const struct {
        const Tag* tags;
        int nTags;
        bool unnecessary;
        bool deprecated;
    } cases[] = {{nullptr, 0, false, false},  {tags, 0, false, false},
                 {&unknown, 1, false, false}, {tags, 1, true, false},
                 {tags + 1, 1, false, true},  {tags, 2, true, true},
                 {tags, 4, true, true}};
    const struct {
        DiagnosticSeverity severity;
        Rgba ink;
    } severities[] = {
        {DiagnosticSeverity::Error, DiagnosticTagsView::kColors.error},
        {DiagnosticSeverity::Warning, DiagnosticTagsView::kColors.warning},
        {DiagnosticSeverity::Info, DiagnosticTagsView::kColors.info},
        {DiagnosticSeverity::Hint, DiagnosticTagsView::kColors.hint},
    };
    for (const auto& severity : severities) {
        for (const auto& test : cases) {
            Diagnostic diag;
            diag.range = {4, 10};
            diag.severity = severity.severity;
            diag.tags = test.tags;
            diag.nTags = test.nTags;
            VecClear(view->input.diagnostics);
            VecAppend(view->input.diagnostics, diag);
            scene::FrameBegin(&win->paint);
            TestDraw(win);
            scene::FrameEnd(&win->paint, nullptr);
            const TextHighlight* runs = view->Highlights(3);
            if (!runs) continue;

            utassert(runs[0].lo == 0 && runs[0].hi == 4);
            utassert(runs[1].lo == 4 && runs[1].hi == 10);
            utassert(runs[2].lo == 10 && runs[2].hi == len(text));
            const HighlightStyle& style = runs[1].style;
            const Rgba blue = DiagnosticTagsView::kSyntax;
            const Rgba ink = test.unnecessary ? TextFadeColor(blue, .5f) : blue;
            utassert(RgbaEq(runs[0].style.color, blue) &&
                     RgbaEq(runs[2].style.color, blue));
            utassert(style.hasColor && RgbaEq(style.color, ink));
            utassert(style.weight == FontWeight::Bold &&
                     style.fontStyle == HighlightFontStyle::Italic);
            bool underline = severity.severity != DiagnosticSeverity::Hint ||
                             !(test.unnecessary || test.deprecated);
            utassert(style.underline.thickness == (underline ? 1.f : 0.f));
            if (underline) {
                utassert(style.underline.hasColor && style.wavy);
                utassert(RgbaEq(style.underline.color, severity.ink));
            }
            utassert(style.strike.thickness == (test.deprecated ? 1.f : 0.f));
            utassert(!style.strike.hasColor);

            Bounds range = ElTextRangeBounds(&win->paint, view->line, 4, 10);
            DiagnosticStrikePaint strike{range, ink};
            scene::VisitPaintedShapes(
                &win->paint, MkFunc1(&DiagnosticStrikePaint::Visit, &strike));
            utassert(strike.found == test.deprecated);
        }
    }
    view->input.highlighter.styles = nullptr;
    TestDraw(win);
    if (const TextHighlight* run = view->Highlights(1)) {
        utassert(RgbaEq(run->style.color,
                        TextFadeColor(DiagnosticTagsView::kForeground, .5f)));
    }
    TestAppFree(app);
}

// input/base/diagnostic_tests.rs
// overlapping_diagnostic_tags_fade_once_and_keep_other_underlines.
static void OverlappingDiagnosticTagsFadeOnceAndKeepOtherUnderlines() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<DiagnosticTagsView>(app);
    auto* view = entity.Get(app);
    Str text = StrL(
        "let \xE6\x97\xA7"
        "unused = 1;");
    view->SetText(text);
    Window* win = TestWindowOpen(app, entity, 240, 140);

    const DiagnosticTag tag = DiagnosticTag::Unnecessary;
    for (int i = 0; i < 3; i++) {
        Diagnostic hint;
        hint.range = {i == 0 ? 5 : 4, 13};
        hint.severity = DiagnosticSeverity::Hint;
        hint.tags = &tag;
        hint.nTags = 1;
        VecAppend(view->input.diagnostics, hint);
    }
    Diagnostic invalid;
    invalid.range = {7, 13};
    invalid.severity = DiagnosticSeverity::Error;
    VecAppend(view->input.diagnostics, invalid);

    Rgba green = Rgb(0, 255, 0);
    TextSpan recolor;
    recolor.color = green;
    recolor.bg = Rgb(30, 20, 10);
    recolor.underline = true;
    recolor.underlineThickness = 2.f;
    recolor.underlineColor = green;
    TextSpan fade;
    fade.color.a = 0;
    fade.fadeOut = 0.2f;
    const TextDecoration decorations[] = {TextDecoration::New({4, 13}, recolor),
                                          TextDecoration::New({4, 7}, fade)};
    auto collection = InputCreateDecorationsCollection(
        &view->input, decorations, dimofi(decorations));
    TestDraw(win);
    if (const TextHighlight* runs = view->Highlights(4)) {
        utassert(runs[0].lo == 0 && runs[0].hi == 4);
        utassert(runs[1].lo == 4 && runs[1].hi == 7);
        utassert(runs[2].lo == 7 && runs[2].hi == 13);
        utassert(runs[3].lo == 13 && runs[3].hi == len(text));
        const HighlightStyle& first = runs[1].style;
        const HighlightStyle& second = runs[2].style;
        utassert(RgbaEq(first.color, TextFadeColor(green, .3f)));
        utassert(RgbaEq(second.color, TextFadeColor(green, .5f)));
        utassert(first.underline.thickness == 2.f && !first.wavy);
        utassert(RgbaEq(first.underline.color, green));
        utassert(second.underline.thickness == 1.f && second.wavy);
        utassert(
            RgbaEq(second.underline.color, DiagnosticTagsView::kColors.error));
        for (const TextHighlight* run : {runs + 1, runs + 2}) {
            utassert(run->style.weight == FontWeight::Bold &&
                     run->style.fontStyle == HighlightFontStyle::Italic);
            utassert(RgbaEq(run->style.background, recolor.bg));
        }
    }
    TestAppFree(app);
}

static void MakeCodeEditor(InputState* s);

// The editor's own row, with no highlighter for its text: the overlays bring
// all the styles.
struct NoHighlighterView {
    InputState input;
    // The error the host publishes with the rows.
    Diagnostic error;
    El* line = nullptr;

    static El* Render(NoHighlighterView* self, Ctx* cx) {
        El* editor =
            component::Editor::New(cx, StrL("editor"), &self->input)
                ->Diagnostics(&self->error, self->error.range.IsEmpty() ? 0 : 1)
                ->IntoEl();
        self->line =
            DiagnosticTagsView::FindLine(editor, InputValue(&self->input));
        return Div(cx->a)->SizeFull()->Child(editor);
    }
};

static NoHighlighterView* NoHighlighterOpen(App* app, Str text, Window** win) {
    component::Init(app);
    auto entity = EntityNew<NoHighlighterView>(app);
    NoHighlighterView* view = entity.Get(app);
    MakeCodeEditor(&view->input);
    view->input.softWrap = false;
    InputSetValue(&view->input, text);
    *win = TestWindowOpen(app, entity, 320, 180);
    TestDraw(*win);
    utassert(!view->input.highlighter.styles);
    utassert(view->line);
    return view;
}

// input/base/diagnostic_tests.rs diagnostics_without_highlighter_are_painted.
static void DiagnosticsWithoutHighlighterArePainted() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<DiagnosticTagsView>(app);
    auto* view = entity.Get(app);
    Str text = StrL("let 旧unused = 1; let dep = 2;");
    view->SetText(text);
    view->input.highlighter.styles = nullptr;
    const DiagnosticTag tags[] = {DiagnosticTag::Unnecessary,
                                  DiagnosticTag::Deprecated};
    Diagnostic error;
    error.range = {4, 13};
    error.severity = DiagnosticSeverity::Error;
    VecAppend(view->input.diagnostics, error);
    Diagnostic unnecessary;
    unnecessary.range = {16, 17};
    unnecessary.severity = DiagnosticSeverity::Hint;
    unnecessary.tags = tags;
    unnecessary.nTags = 1;
    VecAppend(view->input.diagnostics, unnecessary);
    Diagnostic deprecated;
    deprecated.range = {23, 26};
    deprecated.severity = DiagnosticSeverity::Warning;
    deprecated.tags = tags + 1;
    deprecated.nTags = 1;
    VecAppend(view->input.diagnostics, deprecated);
    Window* win = TestWindowOpen(app, entity, 320, 180);
    TestDraw(win);
    // The text between them stays in the default style, which has no run.
    if (const TextHighlight* runs = view->Highlights(3)) {
        utassert(runs[0].lo == 4 && runs[0].hi == 13);
        utassert(runs[0].style.underline.thickness == 1.f && runs[0]
                                                                 .style.wavy);
        utassert(RgbaEq(runs[0].style.underline.color,
                        DiagnosticTagsView::kColors.error));
        utassert(runs[1].lo == 16 && runs[1].hi == 17);
        utassert(runs[1].style.underline.thickness == 0.f);
        utassert(RgbaEq(runs[1].style.color,
                        TextFadeColor(DiagnosticTagsView::kForeground, .5f)));
        utassert(runs[2].lo == 23 && runs[2].hi == 26);
        utassert(RgbaEq(runs[2].style.underline.color,
                        DiagnosticTagsView::kColors.warning));
        utassert(runs[2].style.strike.thickness == 1.f);
    }
    TestAppFree(app);
}

// input/base/diagnostic_tests.rs
// semantic_tokens_without_highlighter_are_styled.
static void SemanticTokensWithoutHighlighterAreStyled() {
    App* app = TestAppNew();
    Window* win = nullptr;
    NoHighlighterView* view =
        NoHighlighterOpen(app, StrL("let value = 1;"), &win);
    VecAppend(view->input.semanticTokens,
              SemanticSpan{0, 0, 3, StrL("keyword")});
    VecAppend(view->input.semanticTokens,
              SemanticSpan{0, 4, 5, StrL("string")});
    view->error.range = {4, 9};
    view->error.severity = DiagnosticSeverity::Error;
    AppInvalidate(win);
    TestDraw(win);
    const ElLifecycle* lc = view->line ? view->line->lifecycle : nullptr;
    utassert(lc && lc->highlightCount == 2);
    if (lc && lc->highlightCount == 2) {
        const TextHighlight* runs = lc->highlights;
        Rgba foreground = ThemeNow(app).foreground;
        utassert(runs[0].lo == 0 && runs[0].hi == 3);
        utassert(runs[0].style.hasColor &&
                 !RgbaEq(runs[0].style.color, foreground));
        utassert(runs[0].style.underline.thickness == 0.f);
        // The diagnostic keeps the token's colour under its underline.
        utassert(runs[1].lo == 4 && runs[1].hi == 9);
        utassert(runs[1].style.hasColor &&
                 !RgbaEq(runs[1].style.color, foreground) &&
                 !RgbaEq(runs[1].style.color, runs[0].style.color));
        utassert(runs[1].style.underline.thickness == 1.f && runs[1]
                                                                 .style.wavy);
    }
    TestAppFree(app);
}

// input/base/diagnostic_tests.rs
// hover_definition_underline_without_highlighter_is_painted, and the text with
// nothing over it, which has no runs at all
// (editor_without_highlighter_or_overlays_uses_none_fast_path).
static void HoverDefinitionUnderlineWithoutHighlighterIsPainted() {
    App* app = TestAppNew();
    Window* win = nullptr;
    NoHighlighterView* view =
        NoHighlighterOpen(app, StrL("call target();"), &win);
    utassert(view->line->nUnderlines == 0);
    utassert(!view->line->lifecycle || view->line->lifecycle
                                               ->highlightCount == 0);
    HoverDefinition& def = view->input.hoverDef;
    def.symbolRange = {5, 11};
    DefinitionLink link;
    link.uri = StrL("file:///tmp/target.txt");
    VecAppend(def.locations, link);
    AppInvalidate(win);
    TestDraw(win);
    utassert(view->line->nUnderlines == 1);
    if (view->line->nUnderlines == 1) {
        const TextSpan& run = view->line->underlines[0];
        utassert(run.lo == 5 && run.hi == 11 && run.underline && !run.wavy);
        utassert(RgbaEq(run.color, ThemeNow(app).blue));
    }
    // Rust paints it as a highlight; here the painted range is also the hand
    // cursor's.
    utassert(def.bounds.w > 0);
    TestAppFree(app);
}

static int LspFacadeCompletions(void*, Str, int, Str, const CompletionContext*,
                                CompletionItem* out, int cap) {
    if (out && cap > 0) {
        out[0].label = StrL("value");
    }
    return 1;
}

static CompletionTrigger LspFacadeTrigger(void*, Str, int, Str) {
    return CompletionTrigger::Continue;
}

static int LspFacadeActions(void*, Arena*, Str, Selection, CodeActionItem* out,
                            int cap) {
    if (out && cap > 0) {
        out[0].title = StrL("Fix");
    }
    return 1;
}

static Str LspFacadeId(void*) {
    return StrL("test");
}

static int LspFacadeSemantic(void*, Str, Selection, SemanticToken*, int) {
    return 0;
}

static void LspFacadesInstallCapabilitiesAndExposeOverlayState() {
    InputState state;
    state.kind = InputKind::Editor;
    InputSetValue(&state, StrL("value"));
    int marker = 42;

    CompletionProvider completion;
    completion.data = &marker;
    completion.completions = LspFacadeCompletions;
    completion.isCompletionTrigger = LspFacadeTrigger;
    completion.inlineCompletionDebounceMs = 125.f;
    CodeActionProvider action;
    action.data = &marker;
    action.id = LspFacadeId;
    action.codeActions = LspFacadeActions;
    DefinitionProvider definition;
    definition.data = &marker;
    definition.definitions = DummyDefinitions;
    Str legend[] = {StrL("keyword")};
    DocumentRangeSemanticTokensProvider semantic;
    semantic.data = &marker;
    semantic.legend = legend;
    semantic.nLegend = 1;
    semantic.semanticTokens = LspFacadeSemantic;

    CompletionMenuOptions options;
    options.maxWidth = 480.f;
    Lsp lsp;
    lsp.Completion(completion)
        .AddCodeAction(action)
        .Definition(definition)
        .SemanticTokens(semantic)
        .CompletionMenu(options);
    lsp.Install(&state);
    utassert(state.completionProvider == LspFacadeCompletions);
    utassert(state.completionData == &marker);
    utassert(state.completionTrigger == LspFacadeTrigger);
    utassertnear(state.inlineCompletionDebounceMs, 125.f);
    utassertnear(state.completionMenuMaxW, 480.f);
    utassert(len(state.codeActionProviders) == 1);
    utassert(state.definitionProvider == DummyDefinitions);
    utassert(state.semanticTokensProvider == LspFacadeSemantic);
    utassert(state.semanticLegend == legend && state.nSemanticLegend == 1);

    CompletionItem item;
    item.label = StrL("value");
    InputPresentCompletionItems(&state, 1, StrL("val"), &item, 1);
    CompletionMenuState completionState = CompletionMenuState::Of(&state);
    utassert(completionState.open && completionState.nItems == 1);
    utassert(completionState.triggerStartOffset == 1);
    utassert(base::StrEq(completionState.query, StrL("val")));

    CodeActionItem actionItem;
    actionItem.title = StrL("Fix");
    InputPresentCodeActions(&state, &actionItem, 1);
    CodeActionMenuState actionState = CodeActionMenuState::Of(&state);
    utassert(actionState.open && actionState.nItems == 1);
    utassert(actionState.revision > 0);

    InputPresentHover(&state, {0, 5}, StrL("documentation"));
    HoverPopoverState hoverState = HoverPopoverState::Of(&state);
    utassert(hoverState.open && hoverState.symbolRange.end == 5);
    utassert(base::StrEq(hoverState.hover, StrL("documentation")));

    VecAppend(state.documentColors, {{0, 2}, Rgb(1, 2, 3)});
    DocumentColor colors[1] = {};
    utassert(lsp.DocumentColorsForRange({0, 1}, colors, 1) == 1);
    utassert(colors[0].range.start == 0 && colors[0].range.end == 2);

    VecAppend(state.semanticTokens, {0, 0, 2, StrL("keyword")});
    TextSpan spans[1] = {};
    HighlightStyleResolver resolver;
    resolver.style = ResolveKeyword;
    utassert(lsp.SemanticTokensForRange({0, 2}, resolver, spans, 1) == 1);
    utassert(spans[0].lo == 0 && spans[0].hi == 2);

    lsp.Reset();
    utassert(len(state.documentColors) == 0);
    utassert(len(state.semanticTokens) == 0);
    utassert(!CompletionMenuState::Of(&state).open);
    utassert(!CodeActionMenuState::Of(&state).open);
    utassert(!HoverPopoverState::Of(&state).open);
}

static void SoftWrapBoundariesKeepTheVisualRowAffinity() {
    InputState state;
    InputSetValue(&state, StrL("alpha beta gamma delta epsilon"));
    state.kind = InputKind::Editor;
    state.softWrap = true;
    InputMoveToWithAffinity(&state, nullptr, nullptr, 5, true);
    utassert(state.cursorLineEndAffinity);
    InputSelectTo(&state, nullptr, nullptr, 6);
    utassert(!state.cursorLineEndAffinity);

    PaintApp* paint = PaintAppNew();
    utassert(paint);
    if (!paint) {
        return;
    }
    PaintCtx ctx;
    ctx.pa = paint;
    const float font = 16.f;
    const float width = 72.f;
    const float lineH = 24.f;
    // The wrap map breaks the line where LineWrapper does, at this width.
    InputUpdateWrapMap(&state, &ctx, width, font, 0);
    const int* starts = nullptr;
    int rows = InputWrapRows(&state, 0, &starts, nullptr);
    utassert(rows > 1);
    if (rows > 1) {
        // The same byte offset closes one row and opens the next. The
        // affinity decides which caret position is intended.
        int boundary = starts[1];
        state.lastBounds = {0, 0, width, lineH};
        state.inputBounds = {0, 0, width, (float)rows * lineH + 20};
        state.lastFont = font;
        state.lastLineH = lineH;

        bool affinity = false;
        int at = InputIndexForPosition(&state, &ctx, width + 100, lineH * 0.5f,
                                       &affinity);
        utassert(at == boundary && affinity);
        at = InputIndexForPosition(&state, &ctx, 0, lineH * 1.5f, &affinity);
        utassert(at == boundary && !affinity);
    }
    TextMeasClear(&ctx);
    PaintAppFree(paint);
}

static int CountElTree(El* e) {
    int n = 0;
    for (; e; e = e->next) {
        n++;
        n += CountElTree(e->first);
    }
    return n;
}

// A long document with no viewport yet, or with viewH set to the content
// column's height, must not build every line. That was the editor's one-frame
// spike to thousands of taffy nodes on file open.
static void ALongDocumentBuildsOnlyTheVisibleBand() {
    App app;
    Window* win = new Window();
    win->app = &app;
    win->paint.viewH = 756;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};

    const int kLines = 2000;
    char* buf = (char*)Alloc(nullptr, kLines * 2);
    utassert(buf);
    for (int i = 0; i < kLines; i++) {
        buf[i * 2] = 'x';
        buf[i * 2 + 1] = '\n';
    }
    InputState state;
    state.kind = InputKind::Editor;
    InputSetValue(&state, Str(buf, kLines * 2));
    Free(nullptr, buf);

    state.viewH = 0;
    El* none = gpui::Editor::New(&cx, &state);
    utassert(none);
    int nNone = CountElTree(none);
    utassert(nNone > 0 && nNone < 800);

    a->Reset();
    state.viewH = (float)kLines * 20.f;
    El* full = gpui::Editor::New(&cx, &state);
    utassert(full);
    int nFull = CountElTree(full);
    utassert(nFull > 0 && nFull < 800);

    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

// element.rs paint: the active-line quad starts left of the gutter, so it
// covers the editor's left padding (set_editor_paddings' 6px) as well as the
// line numbers and the text. The column paints it under every row, read back
// here from the frame that painted it.
namespace {
struct ActiveLineRoot {
    InputState input;
    InputEditorStyle style;

    static El* Render(ActiveLineRoot* self, Ctx* cx) {
        return Div(cx->a)
            ->SizeFull()
            ->Child(gpui::Editor::New(cx, &self->input, self->style));
    }
};
} // namespace

static void TheActiveLineWashCoversTheLeftPadding() {
    App* app = TestAppNew();
    Entity<ActiveLineRoot> root = EntityNew<ActiveLineRoot>(app);
    ActiveLineRoot* r = root.Get(app);
    r->input.kind = InputKind::Editor;
    InputSetValue(&r->input, StrL("one\ntwo\nthree"));
    r->style.activeLine = Rgba8(10, 20, 30, 255);
    r->style.activeLineBleedL = 6;
    Window* win = TestWindowOpen(app, root, 400, 300);
    TestDraw(win);
    Bounds wash = {};
    utassert(InputLastActiveLine(&r->input, win, &wash));
    InputPaintedVisualRow rows[4];
    utassert(InputLastVisualRows(&r->input, win, rows, 4) == 3);
    // The caret's line, from 6px left of the gutter to the band's right
    // edge, one row tall.
    utassertnear(wash.x, r->input.gutterBox.x - 6.f);
    utassertnear(wash.y, rows[0].text.y);
    utassertnear(wash.h, r->input.lastLineH);
    // Without a padding to cover, the quad starts at the gutter.
    r->style.activeLineBleedL = 0;
    AppInvalidate(win);
    TestDraw(win);
    utassert(InputLastActiveLine(&r->input, win, &wash));
    utassertnear(wash.x, r->input.gutterBox.x);
    TestAppFree(app);
}

// element.rs active_line_follows_the_input_and_its_menu_focus. A recording
// EditorLineNumberRenderer collects the line numbers shaped as active.
namespace {
struct ActiveLineNumbers {
    int numbers[8] = {};
    int n = 0;
};

El* RecordActiveLineNumber(Ctx* cx, const void* user, int number, bool active,
                           const EditorLineNumberLayout& layout, float lineH) {
    ActiveLineNumbers* rec = (ActiveLineNumbers*)user;
    if (active && rec->n < 8) {
        rec->numbers[rec->n++] = number;
    }
    return InputRenderLineNumber(cx, number, Rgba8(0, 0, 0, 255), layout,
                                 lineH);
}

// Draws the editor afresh and answers the one active line, 0 for none and
// -1 for two different ones.
int ActiveLineDrawn(Window* win, ActiveLineNumbers* rec) {
    rec->n = 0;
    AppInvalidate(win);
    TestDraw(win);
    if (rec->n == 0) {
        return 0;
    }
    for (int i = 1; i < rec->n; i++) {
        if (rec->numbers[i] != rec->numbers[0]) {
            return -1;
        }
    }
    return rec->numbers[0];
}
} // namespace

static void ActiveLineFollowsTheInputAndItsMenuFocus() {
    for (int pass = 0; pass < 2; pass++) {
        bool onlyWhenFocused = pass == 1;
        App* app = TestAppNew();
        Entity<ActiveLineRoot> root = EntityNew<ActiveLineRoot>(app);
        ActiveLineRoot* r = root.Get(app);
        ActiveLineNumbers rec;
        r->input.kind = InputKind::Editor;
        r->input.mode.kind = LayoutModeKind::CodeEditor;
        InputSetActiveLineOnlyWhenFocused(&r->input, onlyWhenFocused, app);
        InputSetValue(&r->input, StrL("one\ntwo\nthree"));
        r->style.lineNumbers.user = &rec;
        r->style.lineNumbers.render = RecordActiveLineNumber;
        Window* win = TestWindowOpen(app, root, 240, 140);
        FocusHandle menuFocus = FocusHandleNew(app);
        FocusHandle otherFocus = FocusHandleNew(app);

        // set_cursor_position(Position::new(1, 0)), then focus.
        InputFocus(&r->input, app, win);
        InputMoveTo(&r->input, app, win, 4);
        utassert(ActiveLineDrawn(win, &rec) == 2);

        FocusHandleFocus(win, otherFocus);
        utassert(ActiveLineDrawn(win, &rec) == (onlyWhenFocused ? 0 : 2));

        // A popup the editor owns keeps its active line shown.
        r->input.SetSelectionFocus(menuFocus);
        FocusHandleFocus(win, menuFocus);
        utassert(ActiveLineDrawn(win, &rec) == 2);

        FocusHandleFocus(win, otherFocus);
        InputSetActiveLineOnlyWhenFocused(&r->input, false, app, win);
        utassert(ActiveLineDrawn(win, &rec) == 2);
        TestAppFree(app);
    }
}

// A click in a scrolled editor must use the clip box plus live scrollY.
// lastBounds is row 0's text (only painted at the top of the file);
// contentBox.y is the column's last painted origin, so it still has the
// scrollY of that frame. Scrolling from line 200 to 400 then clicking
// would otherwise map as if the top were still 200.
static void AClickInAScrolledEditorMapsThroughScrollY() {
    const int kLines = 400;
    char* buf = (char*)Alloc(nullptr, kLines * 2);
    utassert(buf);
    for (int i = 0; i < kLines; i++) {
        buf[i * 2] = 'x';
        buf[i * 2 + 1] = '\n';
    }
    InputState state;
    state.kind = InputKind::Editor;
    InputSetValue(&state, Str(buf, kLines * 2));
    Free(nullptr, buf);
    state.lastLineH = 20;
    state.lastFont = 14;
    state.lastBounds = {12, 80, 200, 20};
    state.inputBounds = {0, 80, 400, 400};
    // Stale column origin from when the viewport top was line 200. A click
    // after scrolling to line 400 must not use it.
    state.contentBox = {0, 80.f - 200.f * 20.f, 400, (float)kLines * 20.f};
    state.scrollY = 400.f * 20.f;
    PaintCtx ctx = {};
    int at = InputIndexForPosition(&state, &ctx, 12, 80.f + 100.f, nullptr);
    utassert(at == InputLineStartOffset(&state, 405));
}

// A wrapping editor finds the row under a press by walking the lines'
// heights in visual rows from the document top, never by a row's last
// painted window y: after a scroll the off-screen rows held the y they had
// when last painted, which still covered the viewport, so a click mapped to
// the old band and scroll_to jumped back there.
static void AClickInAWrappedScrolledEditorIgnoresStaleWindowY() {
    const int kLines = 40;
    char* buf = (char*)Alloc(nullptr, kLines * 2);
    utassert(buf);
    for (int i = 0; i < kLines; i++) {
        buf[i * 2] = 'x';
        buf[i * 2 + 1] = '\n';
    }
    InputState state;
    state.kind = InputKind::Editor;
    state.softWrap = true;
    InputSetValue(&state, Str(buf, kLines * 2));
    Free(nullptr, buf);
    state.lastLineH = 20;
    state.lastFont = 14;
    state.lastBounds = {12, 80, 200, 20};
    state.inputBounds = {0, 80, 400, 400};
    state.scrollY = 200;
    InputUpdateWrapMap(&state, nullptr, 200, 14, 0);
    PaintCtx ctx = {};
    int at = InputIndexForPosition(&state, &ctx, 12, 80.f + 30.f, nullptr);
    utassert(at == InputLineStartOffset(&state, 11));
}

static void ScrollToCursorUsesDocumentYNotStaleWindowY() {
    const int kLines = 40;
    char* buf = (char*)Alloc(nullptr, kLines * 2);
    utassert(buf);
    for (int i = 0; i < kLines; i++) {
        buf[i * 2] = 'x';
        buf[i * 2 + 1] = '\n';
    }
    InputState state;
    state.kind = InputKind::Editor;
    state.softWrap = true;
    InputSetValue(&state, Str(buf, kLines * 2));
    Free(nullptr, buf);
    state.lastLineH = 20;
    state.viewH = 400;
    state.contentH = (float)kLines * 20.f;
    state.scrollY = 400;
    InputUpdateWrapMap(&state, nullptr, 200, 14, 0);
    state.selectedRange = SelectionAt(InputLineStartOffset(&state, 20));
    InputScrollToCursor(&state, InputMoveDir::None);
    utassert(state.scrollY > 200);
}

// ─── multiple cursors ─────────────────────────────────────────────────────
//
// state.rs mod tests, the multi-cursor cases that are pure state: the alt
// click and alt+shift block come in through the offsets the window would
// have resolved from the pointer.

static bool ExtraIs(const InputState& s, int i, int start, int end) {
    return i < len(s.extraCursors) && s.extraCursors[i].range.start == start &&
           s.extraCursors[i].range.end == end;
}

static InputState* MakeEditor(InputState* s, const char* text) {
    s->kind = InputKind::Editor;
    InputSetValue(s, Str(text));
    return s;
}

// state.rs enter computes each replacement against its own line, then
// applies them in one undo transaction.
static void EnterIndentsEachCursorFromItsOwnLine() {
    InputState s;
    MakeEditor(&s, "alpha\n  beta");
    InputMoveTo(&s, nullptr, nullptr, 5);
    InputAddCursorAt(&s, nullptr, nullptr, 12);
    utassert(InputCursorCount(&s) == 2);
    utassert(InputPerform(&s, nullptr, nullptr, InputAction::Enter, false));
    utassert(ValueIs(s, "alpha\n  \n  beta\n  "));
    utassert(RangeIs(s, 8, 8) && ExtraIs(s, 0, 18, 18));

    utassert(InputPerform(&s, nullptr, nullptr, InputAction::Undo, false));
    utassert(ValueIs(s, "alpha\n  beta"));
    utassert(RangeIs(s, 5, 5) && ExtraIs(s, 0, 12, 12));
    utassert(InputPerform(&s, nullptr, nullptr, InputAction::Redo, false));
    utassert(ValueIs(s, "alpha\n  \n  beta\n  "));
    utassert(RangeIs(s, 8, 8) && ExtraIs(s, 0, 18, 18));
}

// add_cursor_at: a second caret, and a keystroke writes at both.
static void AnAltClickAddsACursorAndTypingWritesAtEach() {
    InputState s;
    MakeEditor(&s, "aa\nbb\ncc");
    InputMoveTo(&s, nullptr, nullptr, 0);
    InputAddCursorAt(&s, nullptr, nullptr, 3);
    utassert(InputCursorCount(&s) == 2);
    utassert(ExtraIs(s, 0, 3, 3));

    Type(&s, "x");
    utassert(ValueIs(s, "xaa\nxbb\ncc"));
    utassert(RangeIs(s, 1, 1));
    utassert(ExtraIs(s, 0, 5, 5));

    // Enter goes to every cursor too.
    Act(&s, InputAction::Enter);
    utassert(ValueIs(s, "x\naa\nx\nbb\ncc"));
    utassert(InputCursorCount(&s) == 2);

    // Rejected inside an existing selection, on top of an existing caret,
    // and in a single-line field.
    InputState one;
    InputSetValue(&one, StrL("hello"));
    InputAddCursorAt(&one, nullptr, nullptr, 3);
    utassert(InputCursorCount(&one) == 1);

    InputState sel;
    MakeEditor(&sel, "hello\nworld");
    InputSetSelectedRange(&sel, nullptr, nullptr, 0, 3);
    InputAddCursorAt(&sel, nullptr, nullptr, 1);
    utassert(InputCursorCount(&sel) == 1);
    InputAddCursorAt(&sel, nullptr, nullptr, 8);
    utassert(InputCursorCount(&sel) == 2);
    InputAddCursorAt(&sel, nullptr, nullptr, 8);
    utassert(InputCursorCount(&sel) == 2);
    // A click drops them all again.
    InputMoveTo(&sel, nullptr, nullptr, 2);
    utassert(InputCursorCount(&sel) == 1);
}

// Backspace and delete take one character at every caret as one step, and
// an undo puts every caret back where it was.
static void DeletesAtEveryCursorAreOneUndoStep() {
    InputState s;
    MakeEditor(&s, "aa\nbb");
    InputMoveTo(&s, nullptr, nullptr, 2);
    InputAddCursorAt(&s, nullptr, nullptr, 5);

    Act(&s, InputAction::Backspace);
    utassert(ValueIs(s, "a\nb"));
    utassert(RangeIs(s, 1, 1));
    utassert(ExtraIs(s, 0, 3, 3));

    Act(&s, InputAction::Undo);
    utassert(ValueIs(s, "aa\nbb"));
    utassert(InputCursorCount(&s) == 2);
    utassert(RangeIs(s, 2, 2));
    utassert(ExtraIs(s, 0, 5, 5));

    Act(&s, InputAction::Redo);
    utassert(ValueIs(s, "a\nb"));
    utassert(RangeIs(s, 1, 1));
    utassert(ExtraIs(s, 0, 3, 3));

    // Two backspaces coalesce the way one cursor's do.
    InputState run;
    MakeEditor(&run, "abc\ndef");
    InputMoveTo(&run, nullptr, nullptr, 3);
    InputAddCursorAt(&run, nullptr, nullptr, 7);
    Act(&run, InputAction::Backspace);
    Act(&run, InputAction::Backspace);
    utassert(ValueIs(run, "a\nd"));
    Act(&run, InputAction::Undo);
    utassert(ValueIs(run, "abc\ndef"));
    utassert(RangeIs(run, 3, 3));
    utassert(ExtraIs(run, 0, 7, 7));

    // Forward delete at the front of both lines.
    InputState fwd;
    MakeEditor(&fwd, "abc\ndef");
    InputMoveTo(&fwd, nullptr, nullptr, 0);
    InputAddCursorAt(&fwd, nullptr, nullptr, 4);
    Act(&fwd, InputAction::Delete);
    utassert(ValueIs(fwd, "bc\nef"));
    utassert(RangeIs(fwd, 0, 0));
    utassert(ExtraIs(fwd, 0, 3, 3));
}

// A run of typing at two carets is one undo, back to both carets.
static void TypingAtEveryCursorUndoesToEveryCursor() {
    InputState s;
    MakeEditor(&s, "ab\ncd");
    InputMoveTo(&s, nullptr, nullptr, 0);
    InputAddCursorAt(&s, nullptr, nullptr, 3);
    Type(&s, "x");
    Type(&s, "y");
    utassert(ValueIs(s, "xyab\nxycd"));
    utassert(RangeIs(s, 2, 2));
    utassert(ExtraIs(s, 0, 7, 7));

    Act(&s, InputAction::Undo);
    utassert(ValueIs(s, "ab\ncd"));
    utassert(InputCursorCount(&s) == 2);
    utassert(RangeIs(s, 0, 0));
    utassert(ExtraIs(s, 0, 3, 3));
}

// escape: the extras go first, and only then does the key mean anything else.
static void EscapeCollapsesTheExtraCursorsFirst() {
    InputState s;
    MakeEditor(&s, "ab\ncd");
    InputAddCursorAt(&s, nullptr, nullptr, 3);
    utassert(InputPerform(&s, nullptr, nullptr, InputAction::Escape, false));
    utassert(InputCursorCount(&s) == 1);
    utassert(ValueIs(s, "ab\ncd"));
    utassert(!InputPerform(&s, nullptr, nullptr, InputAction::Escape, false));
}

// clean_on_escape consumes Escape only while the field holds text. An empty
// field lets the key reach whatever encloses it, which is how a dialog
// closes on the second Escape.
static void EscapePropagatesWhenCleanOnEscapeHasNothingToClear() {
    if (!PlatCleanOnEscape()) return;
    InputState s;
    s.cleanOnEscape = true;
    InputSetValue(&s, StrL("hello"));
    utassert(InputPerform(&s, nullptr, nullptr, InputAction::Escape, false));
    utassert(ValueIs(s, ""));
    utassert(!InputPerform(&s, nullptr, nullptr, InputAction::Escape, false));
    utassert(ValueIs(s, ""));

    InputState empty;
    empty.cleanOnEscape = true;
    utassert(
        !InputPerform(&empty, nullptr, nullptr, InputAction::Escape, false));
}

// add_cursor_below / add_cursor_above keep the column, skip a cursor that
// has nowhere to go, and never double up.
static void AddCursorBelowKeepsTheColumn() {
    InputState s;
    MakeEditor(&s, "abc\nde\nfgh");
    InputMoveTo(&s, nullptr, nullptr, 1);
    Act(&s, InputAction::AddCursorBelow);
    utassert(InputCursorCount(&s) == 2);
    utassert(RangeIs(s, 1, 1));
    utassert(ExtraIs(s, 0, 5, 5));

    // Both cursors step down: the first lands on the second's row, where a
    // caret already is, so only the second adds one.
    Act(&s, InputAction::AddCursorBelow);
    utassert(InputCursorCount(&s) == 3);
    utassert(ExtraIs(s, 1, 8, 8));

    // Nothing below the last row.
    Act(&s, InputAction::AddCursorBelow);
    utassert(InputCursorCount(&s) == 3);

    InputState up;
    MakeEditor(&up, "abc\nde");
    InputMoveTo(&up, nullptr, nullptr, 6);
    Act(&up, InputAction::AddCursorAbove);
    utassert(InputCursorCount(&up) == 2);
    utassert(ExtraIs(up, 0, 2, 2));

    // A single-line field has no rows to add on.
    InputState one;
    InputSetValue(&one, StrL("abc"));
    utassert(!InputPerform(&one, nullptr, nullptr, InputAction::AddCursorBelow,
                           false));
}

// Every move and select goes to every cursor, and cursors that meet merge.
static void MovementFansOutOverEveryCursor() {
    InputState s;
    MakeEditor(&s, "abc\ndef");
    InputMoveTo(&s, nullptr, nullptr, 0);
    InputAddCursorAt(&s, nullptr, nullptr, 4);
    Act(&s, InputAction::MoveRight);
    utassert(RangeIs(s, 1, 1));
    utassert(ExtraIs(s, 0, 5, 5));

    Act(&s, InputAction::SelectRight);
    utassert(RangeIs(s, 1, 2));
    utassert(ExtraIs(s, 0, 5, 6));

    Act(&s, InputAction::MoveEnd);
    utassert(RangeIs(s, 3, 3));
    utassert(ExtraIs(s, 0, 7, 7));

    Act(&s, InputAction::MoveHome);
    utassert(RangeIs(s, 0, 0));
    utassert(ExtraIs(s, 0, 4, 4));

    Act(&s, InputAction::MoveDown);
    // The first caret walks onto the second's row and the two merge.
    utassert(InputCursorCount(&s) == 1);
    utassert(RangeIs(s, 4, 4));

    // Going to the document's end is a plain move_to: one cursor.
    InputAddCursorAt(&s, nullptr, nullptr, 0);
    Act(&s, InputAction::MoveToEnd);
    utassert(InputCursorCount(&s) == 1);
    utassert(RangeIs(s, 7, 7));

    // Selections that grow into one another merge into one, and the active
    // one stays active.
    InputState merge;
    MakeEditor(&merge, "abcdef\n");
    InputMoveTo(&merge, nullptr, nullptr, 2);
    InputAddCursorAt(&merge, nullptr, nullptr, 3);
    Act(&merge, InputAction::SelectRight);
    Act(&merge, InputAction::SelectRight);
    utassert(InputCursorCount(&merge) == 1);
    utassert(RangeIs(merge, 2, 5));
}

// build_columnar_selection: one selection per row over the same columns,
// clipped to a short row, and a keystroke replaces each.
static void AColumnarSelectionIsOneSelectionPerRow() {
    InputState s;
    MakeEditor(&s, "abcd\nef\nghij");
    InputBuildColumnarSelection(&s, nullptr, nullptr, 1, 11);
    utassert(InputCursorCount(&s) == 3);
    utassert(RangeIs(s, 1, 3));
    utassert(ExtraIs(s, 0, 6, 7));
    utassert(ExtraIs(s, 1, 9, 11));

    Type(&s, "X");
    utassert(ValueIs(s, "aXd\neX\ngXj"));
    utassert(RangeIs(s, 2, 2));
    utassert(ExtraIs(s, 0, 6, 6));
    utassert(ExtraIs(s, 1, 9, 9));

    // Dragging back up past the anchor is the same block.
    InputState back;
    MakeEditor(&back, "abcd\nef\nghij");
    InputBuildColumnarSelection(&back, nullptr, nullptr, 11, 1);
    utassert(InputCursorCount(&back) == 3);
    utassert(RangeIs(back, 1, 3));
}

static void AShortRowDoesNotNarrowAColumnarSelection() {
    InputState s;
    MakeEditor(&s, "abcdef\nab\nabcdef");
    InputBuildColumnarSelection(&s, nullptr, nullptr, {1, 0}, {9, 3});
    utassert(InputCursorCount(&s) == 2);
    utassert(RangeIs(s, 1, 5));
    utassert(ExtraIs(s, 0, 8, 9));
}

static void ACrLfIsOneCursorBoundary() {
    InputState s;
    MakeEditor(&s, "first\r\nlast");
    InputMoveTo(&s, nullptr, nullptr, 0);
    Act(&s, InputAction::MoveEnd);
    utassert(RangeIs(s, 5, 5));
    Act(&s, InputAction::MoveRight);
    utassert(RangeIs(s, 7, 7));
    Act(&s, InputAction::MoveLeft);
    utassert(RangeIs(s, 5, 5));
    Act(&s, InputAction::SelectToEndOfLine);
    utassert(RangeIs(s, 5, 5));

    InputMoveTo(&s, nullptr, nullptr, 6);
    utassert(RangeIs(s, 5, 5));
    utassert(ValueIs(s, "first\r\nlast"));

    InputState lone;
    MakeEditor(&lone, "a\rb");
    Act(&lone, InputAction::MoveRight);
    utassert(RangeIs(lone, 1, 1));
    Act(&lone, InputAction::MoveRight);
    utassert(RangeIs(lone, 2, 2));
}

// test_block_indent_tracks_all_preceding_edits /
// test_multi_cursor_indent_then_outdent_roundtrips: the block pair indents
// every cursor's line and the inline pair puts a tab at every caret, each as
// one undo step that puts every caret back.
static void IndentMovesEveryCursorsLine() {
    InputState s;
    MakeEditor(&s, "ab\ncd\nef");
    InputMoveTo(&s, nullptr, nullptr, 0);
    InputAddCursorAt(&s, nullptr, nullptr, 3);
    InputAddCursorAt(&s, nullptr, nullptr, 6);
    utassert(InputPerform(&s, nullptr, nullptr, InputAction::Indent, false));
    utassert(ValueIs(s, "  ab\n  cd\n  ef"));
    utassert(RangeIs(s, 2, 2));
    utassert(ExtraIs(s, 0, 7, 7));
    utassert(ExtraIs(s, 1, 12, 12));
    utassert(InputPerform(&s, nullptr, nullptr, InputAction::Outdent, false));
    utassert(ValueIs(s, "ab\ncd\nef"));
    utassert(RangeIs(s, 0, 0));
    utassert(ExtraIs(s, 0, 3, 3));
    utassert(ExtraIs(s, 1, 6, 6));

    // The inline pair, the same round trip, one undo step each way.
    utassert(
        InputPerform(&s, nullptr, nullptr, InputAction::IndentInline, false));
    utassert(ValueIs(s, "  ab\n  cd\n  ef"));
    utassert(ExtraIs(s, 1, 12, 12));
    utassert(
        InputPerform(&s, nullptr, nullptr, InputAction::OutdentInline, false));
    utassert(ValueIs(s, "ab\ncd\nef"));
    utassert(ExtraIs(s, 1, 6, 6));
    Act(&s, InputAction::Undo);
    utassert(ValueIs(s, "  ab\n  cd\n  ef"));
    utassert(InputCursorCount(&s) == 3);
    utassert(ExtraIs(s, 1, 12, 12));
    Act(&s, InputAction::Undo);
    utassert(ValueIs(s, "ab\ncd\nef"));
    utassert(InputCursorCount(&s) == 3);
    utassert(ExtraIs(s, 1, 6, 6));

    // test_inline_outdent_only_removes_line_indentation: a mid-line tab lands
    // at the caret and the inline outdent does not take it back.
    InputState mid;
    MakeEditor(&mid, "12\n12");
    InputMoveTo(&mid, nullptr, nullptr, 1);
    InputAddCursorAt(&mid, nullptr, nullptr, 4);
    Act(&mid, InputAction::IndentInline);
    utassert(ValueIs(mid, "1  2\n1  2"));
    utassert(RangeIs(mid, 3, 3));
    utassert(ExtraIs(mid, 0, 8, 8));
    Act(&mid, InputAction::OutdentInline);
    utassert(ValueIs(mid, "1  2\n1  2"));

    // test_block_outdent_clamps_cursor_inside_indent.
    InputState inside;
    MakeEditor(&inside, "ab\n  cd");
    InputMoveTo(&inside, nullptr, nullptr, 4);
    Act(&inside, InputAction::Outdent);
    utassert(ValueIs(inside, "ab\ncd"));
    utassert(RangeIs(inside, 3, 3));
}

// build_columnar_selection walks wrap display rows: a soft-wrapped line is
// one row per visual row to the block, at the byte column within each.
static void AColumnarSelectionFollowsTheWrappedRows() {
    PaintApp* paint = PaintAppNew();
    utassert(paint);
    if (!paint) {
        return;
    }
    App app;
    Window* win = new Window();
    win->app = &app;
    win->paint.pa = paint;
    InputState s;
    MakeEditor(&s, "alpha beta gamma delta epsilon\nzeta");
    s.softWrap = true;
    const float font = 16.f;
    const float width = 72.f;
    s.lastFont = font;
    s.lastLineH = font * 1.5f;
    s.lastBounds = {0, 0, width, 400};
    s.inputBounds = s.lastBounds;
    // Where the first line breaks: the wrap map's second row.
    InputUpdateWrapMap(&s, &win->paint, width, font, 0);
    const int* starts = nullptr;
    int boundary = InputWrapRows(&s, 0, &starts, nullptr) > 1 ? starts[1] : -1;
    utassert(boundary > 0);
    if (boundary > 0) {
        // From column 1 of the first visual row to column 3 of the second:
        // two selections on the one document line, one per visual row.
        InputBuildColumnarSelection(&s, &app, win, 1, boundary + 3);
        utassert(InputCursorCount(&s) == 2);
        utassert(RangeIs(s, 1, 3));
        utassert(ExtraIs(s, 0, boundary + 1, boundary + 3));
    }
    TextMeasClear(&win->paint);
    delete win;
    PaintAppFree(paint);
}

// replace_text_in_ranges: the paste that hands one line to each cursor, in
// document order, whichever is active.
static void RangesAreReplacedHighestFirst() {
    InputState s;
    MakeEditor(&s, "ab\ncd");
    InputMoveTo(&s, nullptr, nullptr, 4);
    InputAddCursorAt(&s, nullptr, nullptr, 0);
    Selection ranges[2] = {SelectionAt(4), SelectionAt(0)};
    Str texts[2] = {StrL("22"), StrL("1")};
    utassert(InputReplaceTextInRanges(&s, nullptr, nullptr, ranges, texts, 2));
    utassert(ValueIs(s, "1ab\nc22d"));
    // The active cursor is still the one that was: after its own edit.
    utassert(RangeIs(s, 7, 7));
    utassert(ExtraIs(s, 0, 1, 1));

    // One step back, to both cursors.
    Act(&s, InputAction::Undo);
    utassert(ValueIs(s, "ab\ncd"));
    utassert(RangeIs(s, 4, 4));
    utassert(ExtraIs(s, 0, 0, 0));
}

static void LanguagePairsAndSmartIndent() {
    InputState s;
    MakeEditor(&s, "");
    Type(&s, "(");
    utassert(ValueIs(s, "()"));
    utassert(RangeIs(s, 1, 1));

    // A closer already at the caret is traversed, not duplicated.
    Type(&s, ")");
    utassert(ValueIs(s, "()"));
    utassert(RangeIs(s, 2, 2));

    // Backspace between a configured pair takes the pair as one edit.
    InputMoveTo(&s, nullptr, nullptr, 1);
    Act(&s, InputAction::Backspace);
    utassert(ValueIs(s, ""));

    MakeEditor(&s, "{}");
    InputMoveTo(&s, nullptr, nullptr, 1);
    Act(&s, InputAction::Enter);
    utassert(ValueIs(s, "{\n  \n}"));
    utassert(RangeIs(s, 4, 4));

    InputSetSmartIndent(&s, false, nullptr);
    InputSetValue(&s, StrL("{"));
    InputMoveTo(&s, nullptr, nullptr, 1);
    Act(&s, InputAction::Enter);
    utassert(ValueIs(s, "{\n"));
}

static Str PythonLanguage(void*) {
    return StrL("python");
}

static void IndentationPatternsMatchPythonRules() {
    Str increase = StrL("[\\{\\(\\[:]\\s*$");
    Str decrease = StrL("^\\s*[\\}\\)\\]]");
    utassert(IndentPatternMatch(increase, StrL("if enabled:")));
    utassert(IndentPatternMatch(increase, StrL("if enabled:  ")));
    utassert(IndentPatternMatch(increase, StrL("items = [")));
    utassert(!IndentPatternMatch(increase, StrL("x = 1")));
    utassert(IndentPatternMatch(decrease, StrL("}")));
    utassert(IndentPatternMatch(decrease, StrL("  ]")));
    utassert(!IndentPatternMatch(decrease, StrL("x}")));

    App app;
    LanguageConfig python = LanguageConfig::Default();
    python.indentation = IndentationRules::FromPatterns(increase, decrease);
    python.hasIndentationRules = true;
    InputSetLanguageConfig(&app, StrL("python"), python);

    InputState s;
    MakeEditor(&s, "if enabled:");
    s.highlighter.language = PythonLanguage;
    InputMoveTo(&s, &app, nullptr, 11);
    InputPerform(&s, &app, nullptr, InputAction::Enter, false);
    utassert(ValueIs(s, "if enabled:\n  "));
}

static void GeneratedPairsAreTrackedThroughEditsAndHistory() {
    InputState s;
    MakeEditor(&s, "");
    Type(&s, "(");
    utassert(ValueIs(s, "()"));
    Type(&s, "a");
    utassert(ValueIs(s, "(a)"));
    Type(&s, ")");
    utassert(ValueIs(s, "(a)"));
    utassert(RangeIs(s, 3, 3));
    InputMoveTo(&s, nullptr, nullptr, 2);
    Act(&s, InputAction::Backspace);
    utassert(ValueIs(s, "()"));
    InputMoveTo(&s, nullptr, nullptr, 1);
    Act(&s, InputAction::Backspace);
    utassert(ValueIs(s, ""));

    Type(&s, "(");
    utassert(ValueIs(s, "()"));
    Act(&s, InputAction::Undo);
    utassert(ValueIs(s, ""));
    Act(&s, InputAction::Redo);
    utassert(ValueIs(s, "()"));
    InputMoveTo(&s, nullptr, nullptr, 1);
    Act(&s, InputAction::Backspace);
    utassert(ValueIs(s, ""));
}

static bool ConsumeImagePaste(void* data, const ClipboardItem& item, App*,
                              Window*) {
    int* calls = (int*)data;
    (*calls)++;
    return item.HasImage();
}

static void TheThreeInputBuildersInstallPasteInterception() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    int calls = 0;

    InputState input;
    component::Input::New(&cx, StrL("input"), &input)
        ->OnPaste(&ConsumeImagePaste, &calls)
        ->IntoEl();
    utassert(input.pasteHandler == &ConsumeImagePaste);
    utassert(input.pasteHandlerData == &calls);

    InputState textarea;
    component::Textarea::New(&cx, StrL("textarea"), &textarea)
        ->OnPaste(&ConsumeImagePaste, &calls)
        ->IntoEl();
    utassert(textarea.pasteHandler == &ConsumeImagePaste);

    InputState editor;
    component::Editor::New(&cx, StrL("editor"), &editor)
        ->OnPaste(&ConsumeImagePaste, &calls)
        ->IntoEl();
    utassert(editor.pasteHandler == &ConsumeImagePaste);

    ClipboardItem image;
    uint8_t byte = 0;
    image.imageBytes = &byte;
    image.imageBytesLen = 1;
    utassert(editor.pasteHandler(editor.pasteHandlerData, image, &app, win));
    utassert(calls == 1);

    component::Input::New(&cx, StrL("readonly"), &input)
        ->Readonly()
        ->OnPaste(&ConsumeImagePaste, &calls)
        ->IntoEl();
    utassert(!input.pasteHandler && !input.pasteHandlerData);

    ArenaDelete(arena);
    delete win;
}

static void InlineTokenContentValidatesRanges() {
    InputContent c = InputContent::New(StrL("Ask @alice"));
    InlineToken tok = InlineToken::New(StrL("person:alice"), StrL("@alice"))
                          .WithLabel(StrL("Alice"));
    utassert(c.WithToken(4, 10, tok) == InlineTokenError::Ok);
    utassert(len(c.tokens) == 1);
    utassert(c.tokens[0].start == 4 && c.tokens[0].end == 10);
    utassert(c.WithToken(4, 10, tok) == InlineTokenError::OverlappingTokens);
    utassert(c.WithToken(0, 0, tok) == InlineTokenError::InvalidRange);
    utassert(c.WithToken(4, 9, tok) == InlineTokenError::TextMismatch);
    InlineToken bad = InlineToken::New(StrL(""), StrL("@alice"));
    utassert(bad.Validate() == InlineTokenError::InvalidToken);
    VecReset(c.tokens);
}

static int TokenCount(const InputState& s) {
    const Vec<InlineTokenSpan>* spans = InputTokens(&s);
    return spans ? len(spans) : 0;
}

static void InlineTokensRespectModeAndContent() {
    InputState multi;
    multi.kind = InputKind::Textarea;
    InputContent content = InputContent::New(StrL("@a@b\n后面"));
    utassert(content.WithToken(0, 2, InlineToken::New(StrL("a"), StrL("@a"))) ==
             InlineTokenError::Ok);
    utassert(content.WithToken(2, 4, InlineToken::New(StrL("b"), StrL("@b"))) ==
             InlineTokenError::Ok);
    InputSetValue(&multi, content);
    utassert(TokenCount(multi) == 2);
    utassert(InputPreviousBoundary(&multi, 2) == 0);
    utassert(InputNextBoundary(&multi, 2) == 4);

    Mark(&multi, "中");
    utassert(InputReplaceWithToken(&multi, nullptr, nullptr,
                                   InlineToken::New(StrL("x"), StrL("x"))) ==
             InlineTokenError::CompositionActive);
    InputUnmarkText(&multi, nullptr, nullptr);

    InputState masked;
    InputSetValue(&masked, StrL("ab"));
    utassert(InputReplaceWithToken(&masked, nullptr, nullptr,
                                   InlineToken::New(StrL("a"), StrL("@a"))) ==
             InlineTokenError::Ok);
    masked.masked = true;
    utassert(!InputTokensVisible(&masked));
    utassert(InputReplaceWithToken(&masked, nullptr, nullptr,
                                   InlineToken::New(StrL("b"), StrL("b"))) ==
             InlineTokenError::UnsupportedMode);

    InputState editor;
    editor.kind = InputKind::Editor;
    InputSetValue(&editor, StrL("ab"));
    utassert(InputReplaceWithToken(&editor, nullptr, nullptr,
                                   InlineToken::New(StrL("a"), StrL("@a"))) ==
             InlineTokenError::UnsupportedMode);

    VecReset(content.tokens);
}

// blink_cursor.rs mod tests, on the test platform: the cursor's timers are
// the window's, and TestAdvanceClock is the executor's advance_clock. Rust
// observes the cursor entity's notifies; a notify here repaints the window it
// came from, so the frames drawn are what is counted.
namespace {
struct BlinkRoot {
    static El* Render(BlinkRoot*, Ctx* cx) { return Div(cx->a); }
};

struct BlinkFixture {
    App* app = nullptr;
    Window* win = nullptr;
    EntityId handle = {};
    EntityId other = {};

    BlinkFixture() {
        app = TestAppNew();
        win = TestWindowOpen(app, EntityNew<BlinkRoot>(app));
    }
    ~BlinkFixture() { TestAppFree(app); }
    bool Visible() const { return BlinkVisible(app, handle); }
    bool VisibleOther() const { return BlinkVisible(app, other); }
    BlinkCursor* Cursor() const {
        return handle.IsValid() ? (BlinkCursor*)EntityGet(app, handle)
                                : nullptr;
    }
    bool Armed() const {
        BlinkCursor* b = Cursor();
        return b && b->timer != 0;
    }
    void Start() {
        BlinkStart(app, win, &handle);
        TestRunUntilParked(app);
    }
    void StartOther() {
        BlinkStart(app, win, &other);
        TestRunUntilParked(app);
    }
    void Pause() {
        BlinkPause(app, win, &handle);
        TestRunUntilParked(app);
    }
    void PauseOther() {
        BlinkPause(app, win, &other);
        TestRunUntilParked(app);
    }
    void Stop() {
        BlinkStop(app, win, &handle);
        TestRunUntilParked(app);
    }
    void StopOther() {
        BlinkStop(app, win, &other);
        TestRunUntilParked(app);
    }
    void Advance(double ms) {
        TestAdvanceClock(app, ms);
        TestRunUntilParked(app);
    }
    void SetPolicy(CursorBlink policy) {
        BaseTheme theme = base_theme::Theme::Global(app);
        theme.cursorBlink = policy;
        BaseThemeSet(app, theme);
        TestRunUntilParked(app);
    }
    void SetAppearance(BaseThemeAppearance appearance) {
        BaseTheme theme = base_theme::Theme::Global(app);
        theme.appearance = appearance;
        BaseThemeSet(app, theme);
        TestRunUntilParked(app);
    }
    // assert_idle: three seconds produce no further blink and no repaint.
    void AssertIdle(bool visible) {
        uint64_t frames = win->frameSeq;
        Advance(3000);
        utassert(Visible() == visible);
        utassert(win->frameSeq == frames);
        utassert(!Armed());
    }
};

const double kIntervalMs = 500;
const double kPauseDelayMs = 300;
} // namespace

// blink_cursor.rs repeated_pauses_keep_cursor_visible_until_idle
static void RepeatedPausesKeepCursorVisibleUntilIdle() {
    BlinkFixture f;
    utassert(!f.Visible());
    // Only a focused input blinks, and only a blinking cursor pauses.
    f.Start();
    for (int i = 0; i < 5; i++) {
        f.Pause();
        f.Advance(200);
        utassert(f.Visible());
    }
    f.Advance(100);
    utassert(!f.Visible());
    f.Advance(kIntervalMs);
    utassert(f.Visible());
}

// blink_cursor.rs pausing_a_cursor_that_is_not_blinking_does_not_start_it
static void PausingACursorThatIsNotBlinkingDoesNotStartIt() {
    // Never focused, so `start` was never called.
    BlinkFixture f;
    // What a programmatic `set_value` on an unfocused input does.
    f.Pause();
    f.Advance(kPauseDelayMs);
    utassert(!f.Visible());

    uint64_t frames = f.win->frameSeq;
    f.Advance(kIntervalMs * 6);
    // "a cursor that was never started is blinking, and every blink repaints
    // the view"
    utassert(f.win->frameSeq == frames);
}

// blink_cursor.rs blurring_a_paused_cursor_leaves_the_next_focus_blinking
static void BlurringAPausedCursorLeavesTheNextFocusBlinking() {
    BlinkFixture f;
    f.Start();
    // Typing pauses the blink, then the input is blurred before the pause
    // elapses: tabbing away right after a keystroke does exactly this.
    f.Pause();
    f.Stop();
    utassert(!f.Visible());

    // Focusing again shows the cursor and blinks it, rather than leaving a
    // stale pause to swallow the start.
    f.Start();
    utassert(f.Visible());
    f.Advance(kIntervalMs);
    utassert(!f.Visible());
}

// blink_cursor.rs stopping_a_paused_cursor_ends_the_blink_loop
static void StoppingAPausedCursorEndsTheBlinkLoop() {
    BlinkFixture f;
    f.Start();
    f.Pause();
    f.Stop();

    uint64_t frames = f.win->frameSeq;
    f.Advance(3000);
    utassert(!f.Visible());
    // "a stopped cursor kept blinking"
    utassert(f.win->frameSeq == frames);

    f.Start();
    utassert(f.Visible());
}

// blink_cursor.rs stopping_a_blinking_cursor_ends_the_blink_loop
static void StoppingABlinkingCursorEndsTheBlinkLoop() {
    BlinkFixture f;
    f.Start();
    f.Stop();

    uint64_t frames = f.win->frameSeq;
    f.Advance(3000);
    utassert(!f.Visible());
    // "a stopped cursor kept blinking"
    utassert(f.win->frameSeq == frames);
}

// blink_cursor.rs starting_a_blinking_cursor_keeps_it_visible
static void StartingABlinkingCursorKeepsItVisible() {
    BlinkFixture f;
    // Clicking into an input starts the cursor from focus and again from
    // the focus observer; the second start must not hide the new cursor.
    f.Start();
    f.Start();
    utassert(f.Visible());
    // The restart drops the first cycle's timer, so the cursor stays
    // visible for a full interval before it blinks off.
    f.Advance(kIntervalMs - 1);
    utassert(f.Visible());
    f.Advance(1);
    utassert(!f.Visible());
}

// blink_cursor.rs test_cursor_blink_builder
static void CursorBlinkBuilder() {
    CursorBlink policy = CursorBlink::Blinking(500).WithIdleTimeout(5000);
    int interval = 0;
    int idle = 0;
    utassert(policy.Interval(&interval) && interval == 500);
    utassert(policy.IdleTimeout(&idle) && idle == 5000);
    utassert(!policy.IsSteady());
    CursorBlink fallback = {};
    utassert(fallback.Interval(&interval) && interval == 500);
    utassert(!fallback.IdleTimeout(&idle));
    utassert(fallback.intervalMs == CursorBlink::Blinking(500).intervalMs);

    CursorBlink steady = CursorBlink::Blinking(0).WithIdleTimeout(500);
    utassert(steady.IsSteady());
    utassert(!steady.Interval(&interval));
    utassert(!steady.IdleTimeout(&idle));
    CursorBlink collapsed = steady.Normalized();
    utassert(collapsed.IsSteady());
    utassert(collapsed.idleTimeoutMs < 0);
    utassert(collapsed.intervalMs == CursorBlink::Steady().intervalMs);
}

// blink_cursor.rs idle_timeout_stops_between_blinks_and_activity_restarts_it
static void IdleTimeoutStopsBetweenBlinksAndActivityRestartsIt() {
    BlinkFixture f;
    f.SetPolicy(CursorBlink::Blinking(500).WithIdleTimeout(750));
    f.Start();
    f.Advance(kIntervalMs);
    utassert(!f.Visible());
    f.Advance(249);
    utassert(!f.Visible());
    f.Advance(1);
    f.AssertIdle(true);

    f.Pause();
    f.Advance(kPauseDelayMs);
    utassert(!f.Visible());
    f.Advance(450);
    f.AssertIdle(true);

    f.Start();
    f.Advance(kIntervalMs);
    utassert(!f.Visible());
}

// blink_cursor.rs idle_timeout_includes_the_typing_pause
static void IdleTimeoutIncludesTheTypingPause() {
    BlinkFixture f;
    f.SetPolicy(CursorBlink::Blinking(500).WithIdleTimeout(200));
    f.Start();
    f.Advance(100);
    f.Pause();
    f.Advance(199);
    utassert(f.Visible());
    utassert(f.Armed());
    f.Advance(1);
    f.AssertIdle(true);
}

// blink_cursor.rs steady_and_zero_durations_never_schedule_blinks
static void SteadyAndZeroDurationsNeverScheduleBlinks() {
    CursorBlink policies[3] = {
        CursorBlink::Steady(),
        CursorBlink::Blinking(0),
        CursorBlink::Blinking((int)kIntervalMs).WithIdleTimeout(0),
    };
    for (int i = 0; i < 3; i++) {
        BlinkFixture f;
        f.SetPolicy(policies[i]);
        f.Start();
        f.AssertIdle(true);
        f.Pause();
        f.AssertIdle(true);
    }
}

// blink_cursor.rs policy_changes_resume_idle_cursors_without_resetting_activity
static void PolicyChangesResumeIdleCursorsWithoutResettingActivity() {
    BlinkFixture f;
    f.Start();
    f.Advance(kIntervalMs);
    utassert(!f.Visible());

    f.SetPolicy(CursorBlink::Steady());
    utassert(f.Visible());
    f.Advance(1000);

    f.SetPolicy(CursorBlink::Blinking(100).WithIdleTimeout(1000));
    utassert(!f.Armed());

    f.SetPolicy(CursorBlink::Blinking(100).WithIdleTimeout(2000));
    f.Advance(100);
    utassert(!f.Visible());
    f.Advance(400);
    utassert(f.Visible());
    utassert(!f.Armed());

    f.SetPolicy(CursorBlink::Blinking(100));
    f.Advance(100);
    utassert(!f.Visible());
}

// blink_cursor.rs
// changing_the_interval_restarts_the_visible_phase_and_cancels_old_blinks
static void ChangingTheIntervalRestartsTheVisiblePhaseAndCancelsOldBlinks() {
    BlinkFixture f;
    f.Start();
    f.Advance(250);

    f.SetPolicy(CursorBlink::Blinking(1000));
    f.Advance(250);
    utassert(f.Visible());
    f.Advance(749);
    utassert(f.Visible());
    f.Advance(1);
    utassert(!f.Visible());

    f.SetPolicy(CursorBlink::Steady());
    f.AssertIdle(true);
}

// blink_cursor.rs unchanged_policy_preserves_the_phase_and_idle_deadline
static void UnchangedPolicyPreservesThePhaseAndIdleDeadline() {
    BlinkFixture f;
    CursorBlink policy = CursorBlink::Blinking(500).WithIdleTimeout(750);
    f.SetPolicy(policy);
    f.Start();
    f.Advance(kIntervalMs);
    utassert(!f.Visible());

    f.SetPolicy(policy);
    utassert(!f.Visible());
    f.Advance(249);
    utassert(!f.Visible());
    f.Advance(1);
    f.AssertIdle(true);
}

// blink_cursor.rs
// unrelated_theme_changes_preserve_the_blink_phase_and_idle_deadline
static void UnrelatedThemeChangesPreserveTheBlinkPhaseAndIdleDeadline() {
    BlinkFixture f;
    f.SetPolicy(CursorBlink::Blinking(500).WithIdleTimeout(750));
    f.Start();
    f.Advance(kIntervalMs);
    utassert(!f.Visible());

    f.SetAppearance(BaseThemeAppearance::Dark);
    utassert(!f.Visible());
    f.Advance(249);
    utassert(!f.Visible());
    f.Advance(1);
    f.AssertIdle(true);
}

// blink_cursor.rs policy_changes_preserve_the_remaining_typing_pause
static void PolicyChangesPreserveTheRemainingTypingPause() {
    BlinkFixture f;
    f.Start();
    f.Pause();
    f.Advance(100);

    f.SetPolicy(CursorBlink::Blinking(200).WithIdleTimeout(400));
    f.Advance(199);
    utassert(f.Visible());
    f.Advance(1);
    utassert(!f.Visible());
    f.Advance(100);
    f.AssertIdle(true);
}

// blink_cursor.rs steady_policy_cancels_the_typing_pause
static void SteadyPolicyCancelsTheTypingPause() {
    BlinkFixture f;
    f.Start();
    f.Pause();
    f.Advance(100);
    f.SetPolicy(CursorBlink::Steady());
    f.AssertIdle(true);
}

// blink_cursor.rs unfocused_cursors_ignore_policy_changes
static void UnfocusedCursorsIgnorePolicyChanges() {
    BlinkFixture f;
    f.StartOther();
    f.PauseOther();
    f.StopOther();

    f.SetPolicy(CursorBlink::Steady());
    f.AssertIdle(false);
    uint64_t frames = f.win->frameSeq;
    f.Advance(3000);
    utassert(!f.VisibleOther());
    utassert(f.win->frameSeq == frames);

    f.SetPolicy(CursorBlink::Blinking(500));
    frames = f.win->frameSeq;
    f.Advance(3000);
    utassert(!f.Visible());
    utassert(!f.VisibleOther());
    utassert(f.win->frameSeq == frames);

    f.StartOther();
    f.Advance(kIntervalMs);
    utassert(!f.VisibleOther());
}

// blink_cursor.rs shortening_the_timeout_stops_a_hidden_cursor_immediately
static void ShorteningTheTimeoutStopsAHiddenCursorImmediately() {
    BlinkFixture f;
    f.Start();
    f.Advance(kIntervalMs);
    utassert(!f.Visible());

    f.SetPolicy(CursorBlink::Blinking(500).WithIdleTimeout(400));
    f.AssertIdle(true);
}

// blink_cursor.rs initialization_preserves_an_application_policy
static void InitializationPreservesAnApplicationPolicy() {
    BlinkFixture f;
    f.SetPolicy(CursorBlink::Steady());
    BaseInit(f.app);
    f.Start();
    f.AssertIdle(true);
}

// kit/tests/input_focus.rs (#3253): each input is one tab stop, so Tab and
// Shift-Tab walk the inputs in order and wrap, a passive prefix or suffix
// takes no stop of its own, and addon buttons take theirs in paint order.
// Upstream reverted #3246 because its frame and editor registered the same
// focus handle twice and Shift-Tab stuck on the focused editor. Here, as
// upstream, the frame tracks a handle of its own that is no stop, and the
// editor rows bound to the state all track the state's, so the traversal
// counts that handle once, at its last element. The Rust tests drive a
// window and type between moves; this checks the traversal on fields that
// hold text, which is when the most elements track one handle.
static int InputFocusIdOf(El*, InputState* state) {
    return state->focus.id;
}

static int ButtonFocusIdOf(El* e, Str id) {
    if (!e) return 0;
    if (StrEq(e->id, id) && e->style.focusId) return e->style.focusId;
    for (El* child = e->first; child; child = child->next) {
        if (int found = ButtonFocusIdOf(child, id)) return found;
    }
    return 0;
}

// input/base/mod.rs semantic_owner_downgrades_implicit_role_to_presentational.
static void InputSemanticOwnerMakesTheFramePresentational() {
    App app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, nullptr, arena, {}};
    InputState editor;
    utassert(InputBase::New(&cx, StrL("default"))
                 ->accessibility.role == AccessibilityRole::TextInput);
    utassert(InputBase::WithSemanticOwner(&cx, StrL("delegated"), true, &editor)
                 ->accessibility.role == AccessibilityRole::None);
    utassert(InputBase::WithSemanticOwner(
                 &cx, StrL("explicit"), true, &editor,
                 RoleOverride::Explicit(AccessibilityRole::Group))
                 ->accessibility.role == AccessibilityRole::Group);
    utassert(InputBase::WithSemanticOwner(&cx, StrL("presentational"), true,
                                          &editor,
                                          RoleOverride::Presentational())
                 ->accessibility.role == AccessibilityRole::None);
    ArenaDelete(arena);
}

static void InputFocusCyclesThroughInputsAndAddons() {
    for (int buttons = 0; buttons < 2; buttons++) {
        App app;
        component::Init(&app);
        Window* win = new Window();
        win->app = &app;
        Arena* arena = ArenaNew();
        Ctx cx = {&app, win, arena, {}};
        InputState states[3];
        const char* ids[3] = {"first", "second", "third"};
        El* root = Div(arena)->FlexCol()->Pad(16)->Gap(16);
        for (int i = 0; i < 3; i++) {
            InputSetValue(&states[i], StrL("xx"));
            component::Input* input =
                component::Input::New(&cx, Str(ids[i]), &states[i])->W(384);
            if (buttons && i == 1) {
                input
                    ->Prefix(component::Button::New(&cx, StrL("prefix-button"))
                                 ->Label(StrL("Prefix"))
                                 ->IntoEl())
                    ->Suffix(component::Button::New(&cx, StrL("suffix-button"))
                                 ->Label(StrL("Suffix"))
                                 ->IntoEl());
            } else {
                input->Prefix(TextEl(arena, StrL("Prefix")))
                    ->Suffix(TextEl(arena, StrL("Suffix")));
            }
            root->Child(input->IntoEl());
        }
        IdsCollect(root);
        FocusCollect(win, root);
        AccessibilityCollect(root, &win->accessibility);
        int textNodes = 0;
        for (const AccessibilityNode& node : win->accessibility) {
            if (node.info.role == AccessibilityRole::TextInput) {
                textNodes++;
            }
        }
        utassert(textNodes == 3);
        int first = InputFocusIdOf(root, &states[0]);
        int second = InputFocusIdOf(root, &states[1]);
        int third = InputFocusIdOf(root, &states[2]);
        utassert(first && second && third);
        utassert(first != second && second != third && first != third);
        // One element tracks each state's handle, as upstream's state is one
        // element: the editor's rows bind the state without tracking it.
        for (int i = 0; i < 3; i++) {
            int tracked = 0;
            for (int k = 0; k < len(win->focusEls); k++) {
                if (win->focusEls[k].id == states[i].focus.id) tracked++;
            }
            utassert(tracked == 1);
        }
        int order[5] = {first, second, third};
        int stops = 3;
        if (buttons) {
            // tab_cycles_keep_prefix_and_suffix_buttons_focused.
            int prefix = ButtonFocusIdOf(root, StrL("prefix-button"));
            int suffix = ButtonFocusIdOf(root, StrL("suffix-button"));
            utassert(prefix && suffix);
            // The frame's own handle contains the editor and both addons,
            // which is what keeps its ring on while either button has the
            // focus, and nothing of the field beside it.
            int frame = states[1].frameFocus.id;
            utassert(frame && frame != second);
            utassert(WindowFocusContains(win, frame, second));
            utassert(WindowFocusContains(win, frame, prefix));
            utassert(WindowFocusContains(win, frame, suffix));
            utassert(!WindowFocusContains(win, frame, first));
            utassert(!WindowFocusContains(win, second, suffix));
            int withButtons[5] = {first, prefix, second, suffix, third};
            memcpy(order, withButtons, sizeof(order));
            stops = 5;
        }
        // reverse_tab_cycles_three_inputs_with_passive_addons: start on the
        // last one and go backwards first, wrapping, twice over; then
        // forwards.
        win->focusId = third;
        for (int round = 0; round < 2; round++) {
            for (int k = 1; k <= stops; k++) {
                int want = order[(stops - 1 - k + stops) % stops];
                utassert(FocusNext(win, 0, true) == want);
            }
        }
        for (int round = 0; round < 2; round++) {
            for (int k = 0; k < stops; k++) {
                utassert(FocusNext(win, 0, false) == order[k]);
            }
        }
        delete win;
        ArenaDelete(arena);
        AppGlobalClear(&app);
    }
}

struct TwoInputsView {
    InputState first;
    InputState second;
    static El* Render(TwoInputsView* self, Ctx* cx) {
        return Div(cx->a)
            ->FlexCol()
            ->Pad(16)
            ->Gap(16)
            ->Child(component::Input::New(cx, StrL("first"), &self->first)
                        ->W(300)
                        ->IntoEl())
            ->Child(component::Input::New(cx, StrL("second"), &self->second)
                        ->W(300)
                        ->IntoEl());
    }
};

// Tab from a field the pointer focused moves the keyboard to the next one:
// the first lets go of its caret and the typing lands in the second.
static void TabLeavesTheFieldThePressFocused() {
    App* app = TestAppNew();
    component::Init(app);
    Entity<TwoInputsView> view = EntityNew<TwoInputsView>(app);
    Window* win = TestWindowOpen(app, view, 400, 200);
    TwoInputsView* v = view.Get(app);
    TestDraw(win);
    TestSimulateClick(win, {100, 32});
    TestDraw(win);
    utassert(v->first.focused && !v->second.focused);
    TestSimulateKeystrokes(win, "tab");
    TestDraw(win);
    utassert(!v->first.focused && v->second.focused);
    TestSimulateInput(win, StrL("x"));
    utassert(StrEq(InputValue(&v->second), StrL("x")));
    InputSetIndentWithTab(&v->first, false, app, win);
    TestSimulateKeystrokes(win, "shift-tab");
    utassert(v->first.focused && !v->second.focused);
    TestSimulateKeystrokes(win, "tab");
    utassert(!v->first.focused && v->second.focused);
    utassert(len(InputValue(&v->first)) == 0);
    TestAppFree(app);
}

// A face the field does not name: a view root's font_family and font_weight
// cascade onto the input's run, which paints in them. Georgia bold against
// the default regular face (or the default bold, where Georgia is not
// installed) moves every advance, so a press measured in the field's own
// face lands characters away from the glyph under it.
struct CascadedFaceView {
    InputState field;
    static El* Render(CascadedFaceView* self, Ctx* cx) {
        return Div(cx->a)
            ->FontFamily(StrL("Georgia"))
            ->Bold()
            ->Pad(16)
            ->Child(component::Input::New(cx, StrL("field"), &self->field)
                        ->W(460)
                        ->IntoEl());
    }
};

// Not a Rust case: GPUI's TextElement shapes and hit-tests one TextRun, so
// the two cannot disagree there. Here the run is shaped from the cascaded El
// style and the press from InputState::lastFontWord, which has to follow it.
static void APressIsMeasuredInTheFaceTheRunPaintsIn() {
    App* app = TestAppNew();
    component::Init(app);
    Entity<CascadedFaceView> view = EntityNew<CascadedFaceView>(app);
    Window* win = TestWindowOpen(app, view, 520, 120);
    CascadedFaceView* v = view.Get(app);
    InputSetValue(&v->field, StrL("mmmmmmmmmmiiiiiiiiiiwwwwwwwwww"));
    TestDraw(win);
    // The word the run paints with, built from what the root names rather
    // than read back from the state under test.
    uint16_t word =
        (uint16_t)(kFontWeightBold |
                   FontFamilyBits(FontFamilyIntern(StrL("Georgia"))));
    utassert(v->field.lastFontWord == word);
    // Render seeds the next frame from what PrepareEl found, so it measures
    // its tab stops and wrap rows in that face and asks for no other.
    TestRunUntilParked(app);
    TestDraw(win);
    utassert(v->field.lastFontWord == word);
    utassert(v->field.cascadeFontWord == word);

    // Press a quarter of the way into the 21st character, measured the way
    // the run was painted: the caret goes before it.
    Str text = InputValue(&v->field);
    float font = v->field.lastFont;
    float x20 = 0, x21 = 0, y = 0, h = 0;
    utassert(
        TextPointAt(&win->paint, text, font, 0, false, 20, &x20, &y, &h, word));
    utassert(
        TextPointAt(&win->paint, text, font, 0, false, 21, &x21, &y, &h, word));
    utassert(x21 > x20);
    Bounds b = v->field.lastBounds;
    TestSimulateClick(win, {b.x + x20 + (x21 - x20) * 0.25f, b.y + b.h / 2});
    TestDraw(win);
    utassert(InputCursor(&v->field) == 20);
    TestAppFree(app);
}

// ─── kit/tests/input (#3256) ─────────────────────────────────────────────

// textarea.rs
// vertical_selection_reaches_document_edges_from_inside_the_only_row: with no
// row further up or down, shift-up and shift-down still take the selection to
// the document's start or end, and pressing again keeps it.
static void VerticalSelectionReachesDocumentEdges() {
    InputState s;
    s.kind = InputKind::Textarea;
    InputSetValue(&s, StrL("abcdef"));
    // The field has been laid out, which is when Rust looks for the edge.
    s.lastBounds = Bounds{0, 0, 200, 80};
    InputSetSelectedRange(&s, nullptr, nullptr, 3, 3);
    Act(&s, InputAction::SelectUp);
    utassert(RangeIs(s, 0, 3) && InputCursor(&s) == 0);
    Act(&s, InputAction::SelectUp);
    utassert(RangeIs(s, 0, 3));
    InputSetSelectedRange(&s, nullptr, nullptr, 3, 3);
    Act(&s, InputAction::SelectDown);
    utassert(RangeIs(s, 3, 6) && InputCursor(&s) == 6);
    Act(&s, InputAction::SelectDown);
    utassert(RangeIs(s, 3, 6));

    // A row further on is where the selection goes, at the same column.
    InputSetValue(&s, StrL("abc\ndef"));
    InputSetSelectedRange(&s, nullptr, nullptr, 1, 1);
    Act(&s, InputAction::SelectDown);
    utassert(RangeIs(s, 1, 5));
    Act(&s, InputAction::SelectDown);
    utassert(RangeIs(s, 1, 7));
    utassert(ValueIs(s, "abc\ndef"));
}

// completions.rs
// escape_dismisses_inline_completion_and_tab_returns_to_indentation and
// typing_clears_inline_suggestion_before_next_debounce: every edit drops what
// the providers said about the old document, and escape drops a suggestion that
// is still waiting for its debounce.
static void EditsAndEscapeDropStaleProviderResponses() {
    InputState s;
    s.kind = InputKind::Editor;
    s.codeActionProvider = &WrappingAction;
    InputSetValue(&s, StrL("hello world"));
    InputSetSelectedRange(&s, nullptr, nullptr, 6, 11);
    Act(&s, InputAction::ToggleCodeActions);
    utassert(s.codeActions.open);
    // A deletion triggers no completion, and still closes the menu.
    Act(&s, InputAction::Backspace);
    utassert(!s.codeActions.open);
    utassert(ValueIs(s, "hello "));

    s.inlineCompletionProvider = &TestInlineCompletion;
    Type(&s, "x");
    utassert(!s.inlineCompletion.asked);
    Act(&s, InputAction::Escape);
    utassert(s.inlineCompletion.asked);
    s.inlineCompletion.dueAt = 0;
    utassert(!InputUpdateInlineCompletion(&s, false));
    utassert(!InputHasInlineCompletion(&s));
}

// handle_action_for_context_menu: a host that handles Enter or Escape for
// its popover closes both menus.
static void AHandledConfirmClosesTheMenus() {
    InputState s;
    s.kind = InputKind::Editor;
    CompletionItem item = {};
    item.label = StrL("unwrap");
    InputPresentCompletionItems(&s, 0, StrL(""), &item, 1);
    s.overlayAction = &TakeEverything;
    utassert(InputPerform(&s, nullptr, nullptr, InputAction::MoveDown, false));
    utassert(s.completion.open);
    utassert(InputPerform(&s, nullptr, nullptr, InputAction::Enter, false));
    utassert(!InputIsContextMenuOpen(&s));
    utassert(ValueIs(s, ""));
    s.overlayAction = nullptr;
}

// composition.rs
// cancelling_preedit_leaves_no_undo_entry_and_does_not_swallow_later_typing: a
// cancelled preedit still separates the typing on either side of it.
static void ACancelledPreeditSeparatesTyping() {
    InputState s;
    Type(&s, "A");
    Mark(&s, "ni");
    Mark(&s, "");
    utassert(ValueIs(s, "A"));
    utassert(MarkIs(s, -1, -1));
    Type(&s, "x");
    utassert(ValueIs(s, "Ax"));
    Act(&s, InputAction::Undo);
    utassert(ValueIs(s, "A"));
    Act(&s, InputAction::Undo);
    utassert(ValueIs(s, ""));
}

static Str NeedleRows() {
    StrBuilder text;
    for (int row = 0; row < 180; row++) {
        if (row) {
            text.AppendChar('\n');
        }
        if (row == 20 || row == 90) {
            text.Append(fmt("Needle on row %d", row));
        } else if (row == 140) {
            text.Append(fmt("needle on row %d", row));
        } else {
            text.Append(fmt("line %d", row));
        }
    }
    return text.TakeStr();
}

static int FindSpan(Str text, const char* needle) {
    int n = (int)strlen(needle);
    for (int i = 0; i + n <= len(text); i++) {
        if (memcmp(text.s + i, needle, (size_t)n) == 0) {
            return i;
        }
    }
    return -1;
}

// editor.rs custom_search_fresh_query_replaces_viewport_match_and_undoes,
// and custom_search_case_change_reanchors_replacement_to_viewport.
// set_search_query anchors a new query or a case change at the scrolled row.
static void CustomSearchAnchorsAChangedQueryToTheViewport() {
    InputState s;
    s.kind = InputKind::Editor;
    s.searchable = false;
    Str doc = NeedleRows();
    InputSetValue(&s, doc);
    s.lastLineH = 20;
    s.scrollY = 80.f * 20.f;
    int middle = FindSpan(doc, "Needle on row 90");
    int first = FindSpan(doc, "Needle on row 20");
    utassert(middle > first && first >= 0);

    InputSetSearchQuery(&s, nullptr, nullptr, StrL("needle"), true);
    utassert(s.search.active);
    utassert(!s.search.open);
    Selection cur = {};
    utassert(SearchMatcherCurrent(&s.search.matcher, &cur));
    utassert(cur.start == middle);
    utassert(InputSearchReplaceOne(&s, nullptr, nullptr, StrL("found")));
    Str after = InputValue(&s);
    utassert(memcmp(after.s + middle, "found", 5) == 0);
    utassert(memcmp(after.s + first, "Needle", 6) == 0);

    InputSetValue(&s, doc);
    s.scrollY = 0;
    InputSetSearchQuery(&s, nullptr, nullptr, StrL("Needle"), true);
    s.scrollY = 80.f * 20.f;
    InputSetSearchQuery(&s, nullptr, nullptr, StrL("Needle"), false);
    utassert(SearchMatcherLen(&s.search.matcher) == 2);
    utassert(!s.search.open);
    utassert(SearchMatcherCurrent(&s.search.matcher, &cur));
    utassert(cur.start == middle);
    utassert(InputSearchReplaceOne(&s, nullptr, nullptr, StrL("found")));
    after = InputValue(&s);
    utassert(memcmp(after.s + middle, "found", 5) == 0);
    utassert(memcmp(after.s + first, "Needle", 6) == 0);
    StrFree(doc);
}

// editor.rs
// custom_search_retained_query_resumes_navigation_after_manual_scroll.
static void CustomSearchKeepsTheOccurrenceWhenTheQueryDoesNotChange() {
    InputState s;
    s.kind = InputKind::Editor;
    s.searchable = false;
    Str doc = NeedleRows();
    InputSetValue(&s, doc);
    s.lastLineH = 20;
    int middle = FindSpan(doc, "Needle on row 90");
    int last = FindSpan(doc, "needle on row 140");
    InputSetSearchQuery(&s, nullptr, nullptr, StrL("needle"), true);
    Selection range = {};
    utassert(InputSearchNext(&s, nullptr, nullptr, &range));
    utassert(range.start == middle && range.end == middle + 6);
    utassert(InputSearchNext(&s, nullptr, nullptr, &range));
    utassert(range.start == last && range.end == last + 6);
    utassert(InputSearchPrev(&s, nullptr, nullptr, &range));
    utassert(range.start == middle && range.end == middle + 6);
    InputCloseSearch(&s, nullptr, nullptr);
    s.scrollY = 10000;
    InputSetSearchQuery(&s, nullptr, nullptr, StrL("needle"), true);
    utassert(SearchMatcherIndex(&s.search.matcher) == 1);
    utassert(!s.search.open);
    utassert(InputSearchReplaceOne(&s, nullptr, nullptr, StrL("found")));
    Str after = InputValue(&s);
    utassert(memcmp(after.s + middle, "found", 5) == 0);
    StrFree(doc);
}

// state.rs test_closed_search_resyncs_matches_after_edits (#3260): a closed
// search does not rescan on each edit, and navigating it rescans first.
static void ClosedSearchResyncsMatchesAfterEdits() {
    InputState s;
    s.kind = InputKind::Editor;
    InputSetValue(&s, StrL("foo bar foo"));
    InputSetSearchQuery(&s, nullptr, nullptr, StrL("foo"), true);
    InputCloseSearch(&s, nullptr, nullptr);

    InputReplaceAll(&s, nullptr, nullptr, StrL("bar foo"));
    // The edit left the closed search's matches alone.
    utassert(SearchMatcherLen(&s.search.matcher) == 2);
    Selection range = {};
    utassert(InputSearchNext(&s, nullptr, nullptr, &range));
    utassert(range.start == 4 && range.end == 7);

    InputReplaceAll(&s, nullptr, nullptr, StrL("foo foo foo"));
    InputSetSearchQuery(&s, nullptr, nullptr, StrL("foo"), true);
    utassert(SearchMatcherLen(&s.search.matcher) == 3);
}

// Offers one action named after the range it was asked about.
static int RangeActions(void* data, Arena* a, Str text, Selection sel,
                        CodeActionItem* out, int cap) {
    (void)data;
    (void)text;
    if (cap > 0 && out) {
        out[0].title = StrDup(a, fmt("%d..%d", sel.start, sel.end));
    }
    return 1;
}

static char gPerformedTitle[32] = {};

static bool PerformRange(void* data, InputState* s, App* app, Window* win,
                         const CodeActionItem* item) {
    (void)data;
    (void)s;
    (void)app;
    (void)win;
    int n = len(item->title) < 31 ? len(item->title) : 31;
    memcpy(gPerformedTitle, item->title.s, (size_t)n);
    gPerformedTitle[n] = 0;
    return true;
}

// completions.rs requesting_code_actions_again_replaces_the_open_menu
// (#3274): asking again with the menu up, after widening the selection,
// replaces the menu with the answer for the new range.
static void RequestingCodeActionsAgainReplacesTheOpenMenu() {
    InputState s;
    s.kind = InputKind::Editor;
    InputAddCodeActionProvider(&s, &RangeActions, nullptr, &PerformRange);
    Type(&s, "value");
    Act(&s, InputAction::SelectLeft);
    Act(&s, InputAction::ToggleCodeActions);
    utassert(s.codeActions.open && len(s.codeActions.items) == 1);
    utassert(StrEq(s.codeActions.items[0].title, StrL("4..5")));
    // Widen the selection with the menu still open and ask again.
    utassert(
        InputPerform(&s, nullptr, nullptr, InputAction::SelectLeft, false));
    utassert(s.codeActions.open);
    Act(&s, InputAction::ToggleCodeActions);
    gPerformedTitle[0] = 0;
    utassert(InputPerform(&s, nullptr, nullptr, InputAction::Enter, false));
    utassert(StrEq(Str(gPerformedTitle), StrL("3..5")));
    utassert(ValueIs(s, "value"));
}

// A shaped run with proportional advances, wrapped before byte 9: what
// TextLayoutRangeRects answers for it. A letter is 7 wide, a space 3.5, the
// three bytes of one CJK glyph 14 and the tab 28; each row is 20 tall.
static float FakeAdvance(Str s, int i) {
    unsigned char c = (unsigned char)s.s[i];
    if (c == ' ') {
        return 3.5f;
    }
    if (c == '\t') {
        return 28.f;
    }
    if (c >= 0x80) {
        return (c & 0xC0) == 0xC0 ? 14.f : 0.f;
    }
    return 7.f;
}

static int FakeWhitespaceRects(void* ud, int lo, int hi, Bounds* out, int max) {
    Str s = *(Str*)ud;
    const int kWrapAt = 9;
    if (max < 1 || lo >= len(s)) {
        return 0;
    }
    int rowStart = lo >= kWrapAt ? kWrapAt : 0;
    float x = 0;
    for (int i = rowStart; i < lo; i++) {
        x += FakeAdvance(s, i);
    }
    float w = 0;
    for (int i = lo; i < hi; i++) {
        w += FakeAdvance(s, i);
    }
    // DirectWrite's hit test answers the glyph run's top, a little below
    // the line box's.
    out[0] = Bounds{x, (rowStart ? 20.f : 0.f) + 2.4f, w, 20.f};
    return 1;
}

static void CollectWhitespaceMark(void* ud, const WhitespaceMark* m) {
    auto* v = (Vec<WhitespaceMark>*)((void**)ud)[1];
    VecAppend(*v, *m);
}

static int CollectWhitespaceRects(void* ud, int lo, int hi, Bounds* out,
                                  int max) {
    return FakeWhitespaceRects(((void**)ud)[0], lo, hi, out, max);
}

// show_whitespaces marks each space and tab where the shaped run put it
// (LineLayout::with_whitespaces): a space's dot centred in the space's own
// advance, a tab's arrow at the tab's start, a wrapped character on its own
// row. The editor used to lay the marks on a 0.6em column grid, which put
// them past the line end or under a glyph as soon as an advance differed.
static void WhitespaceMarksFollowTheShapedGlyphs() {
    Str text = StrL("ab \xE4\xB8\xAD x\ty z");
    Vec<WhitespaceMark> marks;
    void* ud[2] = {&text, &marks};
    int n = WhitespaceMarksVisit(text, 2.f, CollectWhitespaceRects,
                                 CollectWhitespaceMark, ud);
    utassert(n == 4);
    utassert(len(marks) == 4);
    if (len(marks) == 4) {
        utassert(marks[0].off == 2 && !marks[0].tab);
        utassertnear(marks[0].x, 14.f + 1.75f - 1.f);
        // The line box's top, not the glyph run's: the mark is centred in
        // the box, and from the run's top it sat on the baseline.
        utassertnear(marks[0].y, 0.f);
        // After the wide glyph, not one grid column after the one before.
        utassert(marks[1].off == 6 && !marks[1].tab);
        utassertnear(marks[1].x, 31.5f + 1.75f - 1.f);
        utassert(marks[2].off == 8 && marks[2].tab);
        utassertnear(marks[2].x, 42.f);
        // element.rs a_tab_indicator_is_clipped_to_its_tab: the mask ends
        // at the shaped advance, independent of the indicator glyph.
        utassertnear(marks[2].tabWidth, 28.f);
        utassertnear(marks[1].tabWidth, 0.f);
        // The wrapped line's space, on the second row from its own start.
        utassert(marks[3].off == 10 && !marks[3].tab);
        utassertnear(marks[3].x, 7.f + 1.75f - 1.f);
        utassertnear(marks[3].y, 20.f);
        utassertnear(marks[3].h, 20.f);
    }
}

// layout_indent_guides: a guide every tab_size columns from column 0, at
// indent_width * offset / tab_size, where indent_width is the shaped width
// of tab_size spaces. With a font whose space is 7.5 wide, not 0.6em.
static void IndentGuidesStandAtTheMeasuredIndentWidth() {
    float xs[8] = {};
    utassert(IndentGuideXs(30.f, 8, 4, xs, 8) == 2);
    utassertnear(xs[0], 0.f);
    utassertnear(xs[1], 30.f);
    // A partial stop still starts one: offsets 0 and 4 of six columns.
    utassert(IndentGuideXs(30.f, 6, 4, xs, 8) == 2);
    utassert(IndentGuideXs(30.f, 3, 4, xs, 8) == 1);
    utassert(IndentGuideXs(30.f, 0, 4, xs, 8) == 0);
}

// crates/base/src/input/editor/indent_guides.rs, row_guides tests.
static void EachRowCarriesItsIndentGuides() {
    Arena* arena = ArenaNew();
    InputState state;
    state.kind = InputKind::Textarea;
    InputSetValue(&state, StrL("{\n \t\r\n\tb\n        c\n   \t \r\n"
                               "        d\n\r\n    e\n}\n\n"));
    int expected[] = {0, 1, 1, 2, 2, 2, 2, 1, 0, 0, 0};
    auto check = [&](Selection band, int width, const int* expected) {
        const auto* guides = InputIndentGuideRows(arena, &state, band, width);
        utassert(guides);
        for (int i = 0; guides && i < band.end - band.start; i++) {
            utassert(guides[i].count == expected[i]);
            utassert(guides[i].active == -1);
        }
    };
    check({0, 11}, 4, expected);

    // At either viewport edge, blank rows consult the nearest nonblank
    // content that is out of view.
    int edge[] = {2, 2, 2};
    check({4, 7}, 4, edge);
    int narrower[] = {1, 1, 4};
    check({1, 4}, 2, narrower);
    utassert(!InputIndentGuideRows(arena, &state, {1, 4}, 0));

    StrBuilder distant;
    distant.Append(StrL("            a\n"));
    for (int i = 0; i < 201; i++) distant.Append(StrL("\n"));
    distant.Append(StrL("            b"));
    InputSetValue(&state, Str(distant.els, len(distant)));
    int beyondScan[] = {1};
    int withinScan[] = {3, 3};
    check({201, 202}, 4, beyondScan);
    check({200, 202}, 4, withinScan);
    ArenaDelete(arena);
}

// crates/base/src/input/editor/indent_guides.rs, active block tests.
static void TheActiveIndentGuideFollowsTheCursorBlock() {
    Arena* arena = ArenaNew();
    InputState state;
    state.kind = InputKind::Textarea;
    InputSetValue(&state, StrL("{\n    {\n\n        a\n\n    }\n}\noutside"));
    auto check = [&](Selection band, int cursor, const int* expected) {
        const auto* guides =
            InputIndentGuideRows(arena, &state, band, 4, cursor);
        utassert(guides);
        for (int i = 0; guides && i < band.end - band.start; i++) {
            utassert(guides[i].active == expected[i]);
        }
    };
    int inner[] = {-1, -1, 1, 1, 1, -1, -1, -1};
    check({0, 8}, 1, inner); // opener
    check({0, 8}, 2, inner); // blank
    check({0, 8}, 3, inner); // body
    check({0, 8}, 5, inner); // closer
    int outer[] = {-1, 0, 0, 0, 0, 0, -1, -1};
    check({0, 8}, 0, outer);
    check({0, 8}, 6, outer);
    int offscreen[] = {-1, -1, -1};
    check({2, 5}, 1, offscreen);
    int clipped[] = {1, 1, 1};
    check({2, 5}, 3, clipped);
    ArenaDelete(arena);
}

// ─── window-driven tests ─────────────────────────────────────────────────
//
// state.rs mod tests opens each state in a window — `InputView`, a TestRoot
// rendering the state — and drives it through `TestAppContext` /
// `VisualTestContext`. gpui/test_app.h is that test platform: a real App and
// Window with no OS window behind them, a frozen clock and an in-memory
// clipboard. Each Rust `window.update(cx, |_, window, cx| ..)` block is the
// calls below followed by Flush, which is the effect flush that ends it and
// the frame it draws.

// InputBaseState's Render: the frame — the whole height, a single line
// centred in it — around the TextElement, which is Input, Textarea or Editor
// here by mode. The editor's root is the element that tracks the state's
// handle and carries its key context, so the frame binds the state for its
// geometry only. A multi-line state
// scrolls under the frame: Rust's TextElement offsets its rows by the
// scroll handle, and in this tree the frame carries the offset, the way the
// themed Textarea's box does.
static El* InputStateFrame(Ctx* cx, InputState* s) {
    bool interactive = !s->disabled;
    El* frame = InputBase::New(cx, StrL("input-state"), interactive)
                    ->BindInputText(interactive ? s : nullptr)
                    ->Flex1()
                    ->W(kFill)
                    ->H(kFill);
    El* text = nullptr;
    if (s->kind == InputKind::Editor) {
        text = gpui::Editor::New(cx, s);
    } else if (s->kind == InputKind::Textarea) {
        text = gpui::Textarea::New(cx, s);
    } else {
        text = gpui::Input::New(cx, s);
    }
    if (InputIsMultiLine(s)) {
        frame->ClipY()->ScrollY(InputLayoutScrollY(s))->ScrollFromPath();
        if (!s->softWrap) {
            frame->ScrollX(s->scrollX);
        }
    } else {
        frame->FlexRow()->ItemsCenter()->ClipX();
    }
    return frame->Child(text);
}

// TestRoot<M>: `div().size_full().child(state)`.
struct InputTestRoot {
    InputState input;
    El* field = nullptr;

    static El* Render(InputTestRoot* self, Ctx* cx) {
        self->field = InputStateFrame(cx, &self->input);
        return Div(cx->a)->SizeFull()->Child(self->field);
    }
};

struct InputView {
    App* app = nullptr;
    Window* win = nullptr;
    Entity<InputTestRoot> root = {};
    InputState* input = nullptr;
};

// The builder closure: `|state| state.default_value(..)` and the like.
using InputBuild = void (*)(InputState* s, App* app);

static Str SqlLanguage(void*) {
    return StrL("sql");
}

// EditorState::new(window, cx).language("sql"): the code editor mode —
// line numbers, folding, search on — over a language this tree names
// through the highlighter seam and highlights nothing for.
static void MakeCodeEditor(InputState* s) {
    s->kind = InputKind::Editor;
    s->mode.kind = LayoutModeKind::CodeEditor;
    LayoutModeSetRows(&s->mode, 2);
    s->mode.lineNumber = true;
    s->mode.folding = true;
    s->searchable = true;
    s->highlighter.language = &SqlLanguage;
}

// InputView::build_with: open a window whose root renders the state. The
// window is TestDisplay's size unless the test says otherwise.
static InputView InputViewBuildWith(InputKind kind, InputBuild build,
                                    float w = 1920, float h = 1080) {
    InputView v;
    v.app = TestAppNew();
    if (!v.app) {
        return v;
    }
    v.root = EntityNew<InputTestRoot>(v.app);
    v.input = &v.root.Get(v.app)->input;
    if (kind == InputKind::Editor) {
        MakeCodeEditor(v.input);
    } else {
        v.input->kind = kind;
    }
    if (build) {
        build(v.input, v.app);
    }
    v.win = TestWindowOpen(v.app, v.root, w, h);
    return v;
}

// InputView::build: a single-line state.
static InputView InputViewBuild(InputBuild build = nullptr) {
    return InputViewBuildWith(InputKind::Input, build);
}

// state.rs test_inline_token_wrap_and_size_refresh: a chip is as wide as its
// renderer draws it, the wrap map breaks the line around it as one atomic
// fragment, and a chip that renders at another width re-wraps the line. Rust
// reads the rows back through display_map and last_layout; the rows here are
// the wrap map's and the visual rows the frame painted.
static float gTokenRenderWidth = 4000;

static El* WidthTokenRenderer(Ctx* cx, const InlineTokenContext*, void*) {
    return Div(cx->a)->W(gTokenRenderWidth);
}

static void InlineTokenWrapAndSizeRefresh() {
    gTokenRenderWidth = 4000;
    InputView v =
        InputViewBuildWith(InputKind::Textarea, [](InputState* s, App*) {
            LayoutModeSetRows(&s->mode, 4);
            InputSetValue(s, StrL("@a@b"));
        });
    utassert(
        InputReplaceRangeWithToken(v.input, v.app, v.win, 0, 2,
                                   InlineToken::New(StrL("a"), StrL("@a"))) ==
        InlineTokenError::Ok);
    utassert(
        InputReplaceRangeWithToken(v.input, v.app, v.win, 2, 4,
                                   InlineToken::New(StrL("b"), StrL("@b"))) ==
        InlineTokenError::Ok);
    InputSetTokenPresentation(v.input, &WidthTokenRenderer, nullptr, nullptr,
                              nullptr, false);
    AppInvalidate(v.win);
    TestDraw(v.win);
    const int* starts = nullptr;
    utassert(InputWrapRows(v.input, 0, &starts, nullptr) == 2);
    utassert(starts[1] == 2);
    InputPaintedVisualRow rows[4];
    utassert(InputLastVisualRows(v.input, v.win, rows, 4) == 2);
    utassert(rows[1].text.y > rows[0].text.y);
    utassert(rows[0].len == 2);

    gTokenRenderWidth = 100;
    AppInvalidate(v.win);
    TestDraw(v.win);
    utassert(InputWrapRows(v.input, 0, nullptr, nullptr) == 1);
    TestAppFree(v.app);
}
static InputView InputViewBuildTextarea(InputBuild build = nullptr) {
    return InputViewBuildWith(InputKind::Textarea, build);
}

static InputView InputViewBuildEditor(InputBuild build = nullptr) {
    return InputViewBuildWith(InputKind::Editor, build);
}

// InputView::new: the code editor, which most of these were written against.
static InputView InputViewNew() {
    return InputViewBuildEditor(nullptr);
}

static void InputViewFree(InputView* v) {
    TestAppFree(v->app);
    *v = InputView{};
}

// The end of a `window.update` / `input.update` block: the state notified,
// and the flush draws what it invalidated.
static void Flush(const InputView& v) {
    AppInvalidate(v.win);
    TestFlushEffects(v.app);
}

// `state.left(&MoveLeft, window, cx)` and the rest of the action handlers.
static bool ViewAct(const InputView& v, InputAction action,
                    bool shift = false) {
    return InputPerform(v.input, v.app, v.win, action, shift);
}

// `state.replace_text_in_range(None, text, window, cx)`: what the platform
// input handler calls for each typed character.
static void ViewTypeText(const InputView& v, const char* text) {
    InputReplaceTextInRange(v.input, v.app, v.win, nullptr, Str(text));
}

static bool ViewValueIs(const InputView& v, const char* want) {
    return base::StrEq(InputValue(v.input), want);
}

static bool ViewRangeIs(const InputView& v, int start, int end) {
    return v.input->selectedRange.start == start && v.input->selectedRange
                                                            .end == end;
}

// state.rs test_rtl_layout_keeps_arrows_logical_in_ltr_runs.
static int ViewCursor(const InputView& v) {
    return v.input->selectionReversed ? v.input->selectedRange.start
                                      : v.input->selectedRange.end;
}

static void PlaceCaret(const InputView& view, const char* text, int offset) {
    InputSetValue(view.input, Str(text));
    InputSetSelectedRange(view.input, view.app, view.win, offset, offset);
}

static void RtlLayoutKeepsArrowsLogicalInLtrRuns() {
    InputView view = InputViewBuildTextarea();
    LayoutDirectionSetGlobal(view.app, LayoutDirection::Rtl);

    PlaceCaret(view, "1234", 2);
    ViewAct(view, InputAction::MoveRight);
    utassert(ViewCursor(view) == 3);
    PlaceCaret(view, "1234", 4);
    ViewAct(view, InputAction::MoveLeft);
    utassert(ViewCursor(view) == 3);
    PlaceCaret(view, "1234", 2);
    ViewAct(view, InputAction::SelectRight);
    utassert(ViewRangeIs(view, 2, 3) && ViewCursor(view) == 3);
    PlaceCaret(view, "1234", 2);
    ViewAct(view, InputAction::SelectLeft);
    utassert(ViewRangeIs(view, 1, 2) && ViewCursor(view) == 1);

    PlaceCaret(view, "hello world", 0);
    ViewAct(view, InputAction::MoveToNextWord);
    utassert(ViewCursor(view) == 5);

    const char* latinFirst = "abc مرحبا";
    PlaceCaret(view, latinFirst, 0);
    for (int i = 0; i < 3; i++) ViewAct(view, InputAction::SelectRight);
    utassert(ViewRangeIs(view, 0, 3) && ViewCursor(view) == 3);
    PlaceCaret(view, latinFirst, 3);
    for (int i = 0; i < 3; i++) ViewAct(view, InputAction::MoveRight);
    utassert(ViewCursor(view) == 8);

    const char* arabicFirst = "مرحبا abc";
    Str arabic = Str(arabicFirst);
    int latin = -1;
    for (int i = 0; i < len(arabic); i++) {
        if (arabic.s[i] == 'a') {
            latin = i;
            break;
        }
    }
    utassert(latin > 0);
    PlaceCaret(view, arabicFirst, latin + 1);
    for (int i = 0; i < 3; i++) ViewAct(view, InputAction::MoveLeft);
    utassert(ViewCursor(view) == len(arabic));
    PlaceCaret(view, arabicFirst, latin);
    for (int i = 0; i < 3; i++) ViewAct(view, InputAction::MoveRight);
    utassert(ViewCursor(view) == latin - 5);

    LayoutDirectionSetGlobal(view.app, LayoutDirection::Ltr);
    InputViewFree(&view);
}

// state.rs test_rtl_caret_uses_visual_edges. The logical start of an RTL
// line sits on the visual right of its glyphs, and the logical end on the
// left. The platform shaper's hit test is what places them; a paint-order
// walk would put the start at the left edge and the end at the right.
static void RtlCaretUsesVisualEdges() {
    const char* text = "مرحبا";
    InputView view = InputViewBuildTextarea();
    LayoutDirectionSetGlobal(view.app, LayoutDirection::Rtl);
    InputSetValue(view.input, Str(text));
    InputFocus(view.input, view.app, view.win);
    TestDraw(view.win);

    Str arabic = Str(text);
    int n = len(arabic);
    Point start = {}, end = {};
    utassert(InputLastCaretPoint(view.input, view.win, 0, &start));
    utassert(InputLastCaretPoint(view.input, view.win, n, &end));
    utassert(start.x > end.x);
    utassert(start.x - end.x > 1.f);

    float midY = start.y + view.input->lastLineH * 0.5f;
    TestSimulateClick(view.win, {end.x + 2.f, midY});
    TestDraw(view.win);
    utassert(InputCursor(view.input) > n / 2);
    TestSimulateClick(view.win, {start.x - 2.f, midY});
    TestDraw(view.win);
    utassert(InputCursor(view.input) < n / 2);

    LayoutDirectionSetGlobal(view.app, LayoutDirection::Ltr);
    InputViewFree(&view);
}

// state.rs test_up_and_down_past_the_first_and_last_row.
static void UpAndDownPastTheFirstAndLastRow() {
    InputView view = InputViewBuildEditor([](InputState* state, App*) {
        InputSetValue(state, StrL("ab\nab\nab"));
    });
    InputSetSelectedRange(view.input, view.app, view.win, 4, 4);
    InputFocus(view.input, view.app, view.win);
    TestDraw(view.win);

    bool reachesEdge = PlatPlainVerticalMoveReachesEdge();
    TestSimulateKeystrokes(view.win, "up");
    utassert(InputCursor(view.input) == 1);
    TestSimulateKeystrokes(view.win, "up up");
    utassert(InputCursor(view.input) == (reachesEdge ? 0 : 1));
    TestSimulateKeystrokes(view.win, "down");
    utassert(InputCursor(view.input) == 4);
    TestSimulateKeystrokes(view.win, "down");
    utassert(InputCursor(view.input) == 7);
    TestSimulateKeystrokes(view.win, "down");
    utassert(InputCursor(view.input) == (reachesEdge ? 8 : 7));
    InputViewFree(&view);
}

// state.rs test_up_and_down_leave_a_selection_from_its_start_and_end: Up from
// a selection moves from its start, and Down from its end, to the same column
// of the row above or below, as text views do.
static void UpAndDownLeaveASelectionFromItsStartAndEnd() {
    InputView view = InputViewNew();
    InputSetValue(view.input, StrL("abcd\nabcd\nabcd"));
    InputFocus(view.input, view.app, view.win);
    TestDraw(view.win);
    auto press = [&](int start, int end, const char* key) {
        InputSetSelectedRange(view.input, view.app, view.win, start, end);
        TestSimulateKeystrokes(view.win, key);
        utassert(view.input->selectedRange.IsEmpty());
        return InputCursor(view.input);
    };
    // The selection starts at the start of the last line.
    utassert(press(10, 12, "up") == 5);
    utassert(press(12, 14, "up") == 7);
    utassert(press(1, 3, "down") == 8);
    InputViewFree(&view);
}

// state.rs test_up_and_down_past_the_first_and_last_wrapped_row.
static void UpAndDownPastTheFirstAndLastWrappedRow() {
    InputView view = InputViewBuildWith(
        InputKind::Textarea,
        [](InputState* state, App*) {
            state->softWrap = true;
            StrBuilder text;
            for (int i = 0; i < 30; i++) {
                text.Append(StrL("abcdef "));
            }
            InputSetValue(state, Str(text.els, len(text)));
        },
        120, 400);
    InputFocus(view.input, view.app, view.win);
    TestRunUntilParked(view.app);
    TestDraw(view.win);
    const int* starts = nullptr;
    int rows = InputWrapRows(view.input, 0, &starts, nullptr);
    utassert(rows > 2);
    if (rows > 2) {
        int next = starts[1] + 2;
        int last = starts[rows - 1] + 2;
        bool reachesEdge = PlatPlainVerticalMoveReachesEdge();
        InputSetSelectedRange(view.input, view.app, view.win, next, next);
        TestSimulateKeystrokes(view.win, "up");
        utassert(InputCursor(view.input) == 2);
        TestSimulateKeystrokes(view.win, "up");
        utassert(InputCursor(view.input) == (reachesEdge ? 0 : 2));

        InputSetSelectedRange(view.input, view.app, view.win, last, last);
        TestSimulateKeystrokes(view.win, "down");
        utassert(InputCursor(view.input) ==
                 (reachesEdge ? len(InputValue(view.input)) : last));
    }
    InputViewFree(&view);
}

// state.rs test_inline_token_click_selects_it: a click on a token selects it.
// The token is the chip the element draws for it, which is the one thing in
// the field that takes a click of its own; its box is what range_to_bounds
// answers in Rust.
static void InlineTokenClickSelectsIt() {
    InputView view = InputViewBuild([](InputState* s, App*) {
        InputSetValue(s, StrL("before @alice after"));
    });
    utassert(InputReplaceRangeWithToken(
                 view.input, view.app, view.win, 7, 13,
                 InlineToken::New(StrL("a"), StrL("@alice"))) ==
             InlineTokenError::Ok);
    InputSetSelectedRange(view.input, view.app, view.win, 0, 0);
    Flush(view);
    const HitRect* chip = nullptr;
    for (int i = 0; i < len(view.win->paint.hits); i++) {
        const HitRect& hit = view.win->paint.hits[i];
        if (hit.onClick.IsValid() && hit.bounds.w > 0) {
            chip = &hit;
        }
    }
    utassert(chip);
    if (chip) {
        Point center = {chip->bounds.CenterX(), chip->bounds.CenterY()};
        TestSimulateClick(view.win, center);
        TestRunUntilParked(view.app);
        // "a click selects the token"
        utassert(ViewRangeIs(view, 7, 13));
    }
    InputViewFree(&view);
}

// ─── inline token hover ───────────────────────────────────────────────────
//
// state.rs's test_inline_token_hover_* tests. Rust's `token_hover` and
// `reconcile_token_hover` answer the listener with the event; the listener
// here is a function pointer the store holds, so the two answer the event
// alone.

static El* HundredWideToken(Ctx* cx, const InlineTokenContext*, void*);

static void NoopTokenHover(const InlineTokenHoverEvent*, Ctx*, void*) {}

// What a hover listener heard: the token's id and whether it was entered.
struct TokenHoverLog {
    struct Entry {
        char id[8] = {};
        bool hovered = false;
    };
    Entry entries[16];
    int n = 0;

    static void OnHover(const InlineTokenHoverEvent* ev, Ctx*, void* user) {
        TokenHoverLog* log = (TokenHoverLog*)user;
        if (log->n >= 16) {
            return;
        }
        Entry& e = log->entries[log->n++];
        int len = gpui::len(ev->Token().id) < 7 ? gpui::len(ev->Token().id) : 7;
        memcpy(e.id, ev->Token().id.s, (size_t)len);
        e.hovered = ev->IsHovered();
    }

    // The events so far, as "a+" for an entry and "a-" for an exit.
    bool Is(const char* want) const {
        char got[64] = {};
        int at = 0;
        for (int i = 0; i < n && at < 60; i++) {
            if (i > 0) {
                got[at++] = ' ';
            }
            for (const char* p = entries[i].id; *p; p++) {
                got[at++] = *p;
            }
            got[at++] = entries[i].hovered ? '+' : '-';
        }
        return base::StrEq(Str(got), want);
    }
};

static bool TokenAt(const InputView& v, int start, int end, const char* id,
                    const char* text) {
    return InputReplaceRangeWithToken(v.input, v.app, v.win, start, end,
                                      InlineToken::New(Str(id), Str(text))) ==
           InlineTokenError::Ok;
}

static bool HoverEnter(const InputView& v, int start, Bounds bounds,
                       InlineTokenHoverEvent* out,
                       const InlineToken* expected = nullptr) {
    return InputTokenHover(v.input, start, bounds, true, expected, out);
}

static bool HoverExit(const InputView& v, int start, Bounds bounds,
                      InlineTokenHoverEvent* out,
                      const InlineToken* expected = nullptr) {
    return InputTokenHover(v.input, start, bounds, false, expected, out);
}

// test_inline_token_hover_reports_presence_without_selecting
static void InlineTokenHoverReportsPresenceWithoutSelecting() {
    InputView view = InputViewBuild([](InputState* s, App*) {
        InputSetValue(s, StrL("before @alice after"));
    });
    Bounds bounds = {10, 20, 100, 20};
    utassert(TokenAt(view, 7, 13, "a", "@alice"));
    InputSetTokenHoverPresentation(view.input, &NoopTokenHover, nullptr);
    InputSetSelectedRange(view.input, view.app, view.win, 0, 0);

    InlineTokenHoverEvent entered;
    // "hover enters an enabled token"
    utassert(HoverEnter(view, 7, bounds, &entered));
    utassert(entered.IsHovered());
    utassert(base::StrEq(entered.Token().id, "a"));
    utassert(entered.span.start == 7 && entered.span.end == 13);
    utassert(entered.bounds.x == bounds.x && entered.bounds.y == bounds.y &&
             entered.bounds.w == bounds.w && entered.bounds.h == bounds.h);
    InlineTokenHoverEvent left;
    // "hover leaves the same token"
    utassert(HoverExit(view, 7, bounds, &left));
    utassert(!left.IsHovered());
    // "hover never selects"
    utassert(ViewRangeIs(view, 0, 0));
    InlineTokenHoverEvent none;
    utassert(!HoverEnter(view, 99, bounds, &none));

    // Disabled tokens suppress hover, matching click; readonly allows it.
    view.input->disabled = true;
    utassert(!HoverEnter(view, 7, bounds, &none));
    view.input->disabled = false;
    view.input->readonly = true;
    utassert(HoverEnter(view, 7, bounds, &none));

    // Without a hover listener there is no hover activation.
    InputSetTokenHoverPresentation(view.input, nullptr, nullptr);
    utassert(!HoverEnter(view, 7, bounds, &none));
    InputViewFree(&view);
}

// test_inline_token_hover_exit_delivered_when_token_removed
static void InlineTokenHoverExitDeliveredWhenTokenRemoved() {
    InputView view = InputViewBuild([](InputState* s, App*) {
        InputSetValue(s, StrL("before @alice after"));
    });
    TokenHoverLog log;
    utassert(TokenAt(view, 7, 13, "a", "@alice"));
    InputSetTokenPresentation(view.input, &HundredWideToken, nullptr, nullptr,
                              nullptr, false);
    InputSetTokenHoverPresentation(view.input, &TokenHoverLog::OnHover, &log);
    AppInvalidate(view.win);
    TestDraw(view.win);
    Bounds known = {};
    // "placed token bounds"
    utassert(InputTokenBoundsGet(view.input, 7, &known) && known.w > 0);
    TestSimulateMouseMove(view.win, Point{known.CenterX(), known.CenterY()});
    TestRunUntilParked(view.app);
    TestDraw(view.win);
    utassert(log.Is("a+"));

    // Remove the token while the pointer is still over its stale row: the
    // exit must fire even though the token element that owns the hover is
    // gone.
    InputSetValue(view.input, StrL("no tokens"));
    AppInvalidate(view.win);
    TestRunUntilParked(view.app);
    TestDraw(view.win);
    utassert(log.Is("a+ a-"));
    InputViewFree(&view);
}

static El* SixtyWideToken(Ctx* cx, const InlineTokenContext*, void*) {
    return Div(cx->a)->W(60)->H(20);
}

// input/token.rs test_input_token_builder.
static void InputTokenBuilder() {
    App* app = TestAppNew();
    component::Init(app);
    Arena* a = ArenaNew();
    Ctx cx = {app, nullptr, a, {}};
    component::InputToken* token =
        component::InputToken::Label(&cx, StrL("gpui-kit"))
            ->Icon(IconName::File)
            ->Selected(true)
            ->Disabled(true);
    utassert(StrEq(token->label, StrL("gpui-kit")));
    utassert(token->IsSelected());
    utassert(token->disabled);
    utassert(token->icon == IconName::File);
    const Theme& theme = ThemeNow(app);
    El* chip = token->IntoEl();
    utassert(RgbaEq(chip->style.bg.color, theme.selection));
    Rgba selectedBorder = theme.selection;
    selectedBorder.a = 255;
    utassert(RgbaEq(chip->style.borderColor, selectedBorder));
    utassert(chip->style.opacity == 0.5f);
    utassert(chip->clickId == 0 && !chip->style.focusId);
    ArenaDelete(a);
    TestAppFree(app);
}

struct StandaloneInputTokens {
    Bounds line = {};
    Bounds styled = {};
    Bounds narrow = {};

    static El* Render(StandaloneInputTokens* self, Ctx* cx) {
        Arena* a = cx->a;
        return Div(a)
            ->FlexRow()
            ->ItemsStart()
            ->Gap(8)
            ->Font(14)
            ->LineHeight(24.f / 14.f)
            ->Child(Div(a)
                        ->Id(StrL("line"))
                        ->Child(component::InputToken::Label(cx, StrL("Line"))
                                    ->IntoEl()
                                    ->BoundsOut(&self->line)))
            ->Child(Div(a)
                        ->Id(StrL("styled"))
                        ->Child(component::InputToken::Label(cx, StrL("Styled"))
                                    ->H(20)
                                    ->IntoEl()
                                    ->BoundsOut(&self->styled)))
            ->Child(
                Div(a)
                    ->Id(StrL("narrow"))
                    ->Child(component::InputToken::Label(
                                cx, StrL("A long reference that is cut short"))
                                ->Selected(true)
                                ->MaxW(60)
                                ->IntoEl()
                                ->BoundsOut(&self->narrow)));
    }
};

// input/token.rs label_renders_outside_an_input.
static void InputTokenLabelRendersOutsideAnInput() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<StandaloneInputTokens>(app);
    Window* win = TestWindowOpen(app, entity, 400, 200);
    TestDraw(win);
    const StandaloneInputTokens* view = entity.Get(app);
    utassertnear(view->line.h, 24);
    utassertnear(view->styled.h, 20);
    utassertnear(view->narrow.w, 60);
    TestAppFree(app);
}

static El* InputTokenLabelRenderer(Ctx* cx, const InlineTokenContext* context,
                                   void*) {
    return component::InputToken::Label(cx, context->Token().label)
        ->Selected(context->selected)
        ->Disabled(context->disabled)
        ->H(context->lineHeight)
        ->MaxW(context->availableWidth)
        ->IntoEl();
}

struct ThemedInputTokenHost {
    InputState state;
    bool useLabel = false;

    static El* Render(ThemedInputTokenHost* self, Ctx* cx) {
        component::Input* input =
            component::Input::New(cx, StrL("host"), &self->state)->W(160);
        if (self->useLabel) {
            input->Token(&InputTokenLabelRenderer);
        }
        return input->IntoEl();
    }
};

// input/token.rs label_renders_like_the_default_token_of_an_input.
static void InputTokenLabelRendersLikeTheDefaultToken() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<ThemedInputTokenHost>(app);
    ThemedInputTokenHost* view = entity.Get(app);
    Window* win = TestWindowOpen(app, entity, 400, 200);
    Str text =
        StrL("see @a and a reference far wider than the input that holds it");
    Str longLabel = StrL("a reference far wider than the input that holds it");
    int start = len(text) - len(longLabel);
    InputSetValue(&view->state, text);
    utassert(
        InputReplaceRangeWithToken(&view->state, app, win, 4, 6,
                                   InlineToken::New(StrL("a"), StrL("@a"))) ==
        InlineTokenError::Ok);
    utassert(
        InputReplaceRangeWithToken(&view->state, app, win, start, len(text),
                                   InlineToken::New(StrL("b"), longLabel)) ==
        InlineTokenError::Ok);
    TestDraw(win);
    TestRunUntilParked(app);
    Bounds initial[2] = {};
    const int starts[] = {4, start};
    for (int i = 0; i < 2; i++) {
        utassert(InputTokenBoundsGet(&view->state, starts[i], &initial[i]));
    }
    utassert(initial[1].w > initial[0].w && initial[1].w < 160);
    view->useLabel = true;
    NotifyEntity(app, entity.id, win);
    TestRunUntilParked(app);
    for (int i = 0; i < 2; i++) {
        Bounds actual = {};
        utassert(InputTokenBoundsGet(&view->state, starts[i], &actual));
        utassertnear(actual.x, initial[i].x);
        utassertnear(actual.y, initial[i].y);
        utassertnear(actual.w, initial[i].w);
        utassertnear(actual.h, initial[i].h);
    }
    TestAppFree(app);
}

struct TestInlayAnswer {
    const InlayHint* hints = nullptr;
    int count = 0;
    int requests = 0;

    static int Fetch(void* data, Str text, Selection range, InlayHint* out,
                     int cap) {
        auto* answer = (TestInlayAnswer*)data;
        answer->requests++;
        utassert(range.start == 0 && range.end == len(text));
        for (int i = 0; i < cap && i < answer->count; i++)
            out[i] = answer->hints[i];
        return answer->count;
    }
};

static InlayHint TestHint(int offset, Str label,
                          InlayHintKind kind = InlayHintKind::Type) {
    InlayHint hint;
    hint.position.column = offset;
    hint.label = label;
    hint.kind = kind;
    return hint;
}

struct ThemedInlayEditor {
    InputState state;

    static El* Render(ThemedInlayEditor* self, Ctx* cx) {
        return Div(cx->a)->SizeFull()->Pad(16)->Child(
            component::Editor::New(cx, StrL("editor"), &self->state)->IntoEl());
    }
};

static InputView InlayView(Str text, TestInlayAnswer* answer = nullptr,
                           bool wrap = false) {
    InputView view;
    view.app = TestAppNew();
    component::Init(view.app);
    auto entity = EntityNew<ThemedInlayEditor>(view.app);
    view.input = &entity.Get(view.app)->state;
    MakeCodeEditor(view.input);
    view.input->softWrap = wrap;
    view.input->mode.tabSize = 4;
    InputSetValue(view.input, text);
    if (answer) {
        // Exercise the same Lsp facade which hosts install on an editor.
        Lsp lsp;
        lsp.InlayHints({answer, &TestInlayAnswer::Fetch}).Install(view.input);
    }
    view.win = TestWindowOpen(view.app, entity, 800, 480);
    InputFocus(view.input, view.app, view.win);
    TestDraw(view.win);
    if (answer) {
        int requests = answer->requests;
        TestAdvanceClock(view.app, 99);
        utassert(answer->requests == requests);
        TestAdvanceClock(view.app, 2);
        TestDraw(view.win);
        utassert(answer->requests == requests + 1);
    }
    return view;
}

static Point InlayCaret(const InputView& view, int offset) {
    Point point = {};
    utassert(InputLastCaretPoint(view.input, view.win, offset, &point));
    return point;
}

// inlay_hints.rs test_inlays_from_response, including scalar columns.
static void InlayResponseNormalizesLabels() {
    const Str parts[] = {StrL(": "), StrL("i32")};
    InlayHint hints[] = {
        TestHint(5, StrL("x:"), InlayHintKind::Parameter),
        TestHint(9, StrL("y:"), InlayHintKind::Parameter),
        TestHint(5, {}),
        TestHint(5, StrL("line\nbreak"), InlayHintKind::Other),
        TestHint(5, StrL("p:"), InlayHintKind::Parameter),
        TestHint(1, StrL("type")),
    };
    hints[0].position.row = 1;
    hints[0].paddingRight = true;
    hints[1].position.row = 1;
    hints[2].labelParts = parts;
    hints[2].nLabelParts = dimofi(parts);
    hints[5].position.row = 2;
    hints[5].paddingLeft = true;
    TestInlayAnswer answer = {hints, dimofi(hints)};
    InputView view =
        InlayView(StrL("let x = 1;\ndraw(10, 20)\n\xC3\xA9!"), &answer);
    const Vec<InputInlay>& items = view.input->inlayHints->items;
    const int offsets[] = {5, 5, 5, 16, 20, 26};
    const Str labels[] = {StrL("p:"),  StrL(": i32"), StrL("line break"),
                          StrL("x: "), StrL("y:"),    StrL(" type")};
    utassert(len(items) == dimofi(labels));
    for (int i = 0; i < len(items) && i < dimofi(labels); i++) {
        utassert(items[i].offset == offsets[i]);
        utassert(StrEq(items[i].label, labels[i]));
    }
    InputViewFree(&view);
}

// inlay_hints.rs test_adjust_moves_hints_with_their_side and
// test_adjust_keeps_hints_sorted.
static void InlayOffsetsTrackEdits() {
    InlayHint hints[] = {TestHint(5, StrL(": i32")),
                         TestHint(5, StrL("x:"), InlayHintKind::Parameter)};
    hints[1].position.row = 1;
    TestInlayAnswer answer = {hints, dimofi(hints)};
    InputView view = InlayView(StrL("let x = 1;\ndraw(10, 20)"), &answer);
    auto replace = [&](int start, int end, Str text) {
        Selection range = {start, end};
        utassert(InputReplaceTextInRange(view.input, view.app, view.win, &range,
                                         text));
    };
    const Vec<InputInlay>& items = view.input->inlayHints->items;
    replace(5, 5, StrL("a"));
    replace(17, 17, StrL("b"));
    utassert(len(items) == 2 && items[0].offset == 6 && items[1].offset == 17);
    replace(2, 6, StrL("xx"));
    replace(17, 19, {});
    utassert(len(items) == 2 && items[0].offset == 4 && items[1].offset == 15);
    replace(3, 5, {});
    utassert(len(items) == 1 && items[0].offset == 13);
    InputViewFree(&view);

    hints[0].position.column = 3;
    hints[1].position.row = 0;
    view = InlayView(StrL("let x = 1;"), &answer);
    replace(3, 5, {});
    const Vec<InputInlay>& joined = view.input->inlayHints->items;
    utassert(len(joined) == 2 && joined[0].offset == 3 &&
             joined[1].offset == 3);
    utassert(!joined[0].caretBefore && joined[1].caretBefore);
    InputViewFree(&view);
}

// Kit inlay_hints: shifts, arrow keys, selection/clipboard, click and typing.
static void InlayHintsStayOutOfEditableText() {
    constexpr int typeAt = 9;
    constexpr int parameterAt = 16;
    const Str text = StrL("let total = len(items);");
    float plain[24] = {};
    InputView view = InlayView(text);
    for (int i = 0; i <= len(text); i++) plain[i] = InlayCaret(view, i).x;
    InputViewFree(&view);

    InlayHint hints[] = {
        TestHint(typeAt, StrL(": usize")),
        TestHint(parameterAt, StrL("list:"), InlayHintKind::Parameter)};
    hints[1].paddingRight = true;
    TestInlayAnswer answer = {hints, dimofi(hints)};
    view = InlayView(text, &answer);
    float typeWidth = InlayCaret(view, typeAt + 1).x - plain[typeAt + 1];
    Point parameter = InlayCaret(view, parameterAt);
    float both = parameter.x - plain[parameterAt];
    float parameterWidth = both - typeWidth;
    utassert(typeWidth > 0 && parameterWidth > 0);
    for (int i = 0; i <= len(text); i++) {
        float shift = i <= typeAt ? 0 : (i < parameterAt ? typeWidth : both);
        utassert(fabsf(InlayCaret(view, i).x - plain[i] - shift) < 0.1f);
    }
    InputSetSelectedRange(view.input, view.app, view.win, 0, 0);
    for (int i = 1; i <= len(text); i++) {
        ViewAct(view, InputAction::MoveRight);
        utassert(InputCursor(view.input) == i);
    }
    for (int i = len(text) - 1; i >= 0; i--) {
        ViewAct(view, InputAction::MoveLeft);
        utassert(InputCursor(view.input) == i);
    }
    Point type = InlayCaret(view, typeAt);
    for (float fraction : {0.1f, 0.9f}) {
        TestSimulateClick(view.win,
                          {type.x + typeWidth * fraction, type.y + 8});
        utassert(InputCursor(view.input) == typeAt);
        TestSimulateClick(view.win, {parameter.x - parameterWidth * fraction,
                                     parameter.y + 8});
        utassert(InputCursor(view.input) == parameterAt);
    }
    InputSetSelectedRange(view.input, view.app, view.win, typeAt - 1,
                          typeAt - 1);
    for (int i = 0; i < 10; i++) ViewAct(view, InputAction::SelectRight);
    utassert(ViewRangeIs(view, typeAt - 1, parameterAt + 2));
    ViewAct(view, InputAction::Copy);
    utassert(StrEq(TestReadFromClipboard(GetTempArena()),
                   Str(text.s + typeAt - 1, 10)));
    ViewAct(view, InputAction::SelectAll);
    ViewAct(view, InputAction::Copy);
    utassert(StrEq(TestReadFromClipboard(GetTempArena()), text));
    InputSetSelectedRange(view.input, view.app, view.win, typeAt - 1,
                          parameterAt + 2);
    ViewAct(view, InputAction::Cut);
    utassert(ViewValueIs(view, "let totaems);"));
    InputViewFree(&view);

    view = InlayView(text, &answer);
    InputSetSelectedRange(view.input, view.app, view.win, typeAt, typeAt);
    TestSimulateInput(view.win, StrL("s"));
    utassert(ViewValueIs(view, "let totals = len(items);"));
    InputSetSelectedRange(view.input, view.app, view.win, parameterAt + 1,
                          parameterAt + 1);
    TestSimulateInput(view.win, StrL("&"));
    utassert(ViewValueIs(view, "let totals = len(&items);"));
    const Vec<InputInlay>& edited = view.input->inlayHints->items;
    utassert(len(edited) == 2 && edited[0].offset == typeAt + 1 &&
             edited[1].offset == parameterAt + 1);
    InputSetSelectedRange(view.input, view.app, view.win, typeAt, typeAt + 2);
    TestSimulateInput(view.win, StrL("S"));
    utassert(ViewValueIs(view, "let totalS= len(&items);"));
    utassert(len(edited) == 1 && edited[0].offset == parameterAt);
    InputViewFree(&view);
}

// Kit inlay_hints soft_wrap_makes_room_for_hints and wrapped_rows_line_up_...
static void InlayHintsUseTheWrappedRowGeometry() {
    char xs[600];
    memset(xs, 'x', sizeof(xs));
    InputView view = InlayView(Str(xs, dimofi(xs)), nullptr, true);
    const int* starts = nullptr;
    utassert(InputWrapRows(view.input, 0, &starts, nullptr) > 1);
    int width = starts[1];
    InputViewFree(&view);
    auto rowCount = [&](Str text, TestInlayAnswer* answer = nullptr,
                        float* indent = nullptr) {
        InputView sample = InlayView(text, answer, true);
        int rows = InputWrapRows(sample.input, 0, nullptr, indent);
        InputViewFree(&sample);
        return rows;
    };
    InlayHint type = TestHint(0, StrL("abc"));
    TestInlayAnswer answer = {&type, 1};
    Str full(xs, width);
    utassert(rowCount(full) == 1);
    utassert(rowCount(full, &answer) == 2);
    type.position.column = width;
    utassert(rowCount(full, &answer) == 2);

    // Measure the tab in a shaped piece, which has the expanded byte map.
    InlayHint empty = TestHint(2, {});
    TestInlayAnswer tabProbe = {&empty, 1};
    view = InlayView(StrL("\tx"), &tabProbe, true);
    float caret0 = InlayCaret(view, 0).x;
    float caret1 = InlayCaret(view, 1).x;
    float caret2 = InlayCaret(view, 2).x;
    int tab = (int)roundf((caret1 - caret0) / (caret2 - caret1));
    utassert(tab > 1);
    InputViewFree(&view);
    xs[0] = '\t';
    Str indented(xs, width - tab - 1);
    type.position.column = 1;
    utassert(rowCount(indented) == 1);
    utassert(rowCount(indented, &answer) == 2);
    xs[0] = 'x';
    xs[1] = '\t';
    utassert(rowCount(Str(xs, width - tab - 1), &answer) == 2);

    xs[0] = ' ';
    xs[1] = ' ';
    for (int i = 4; i < dimofi(xs); i += 3) xs[i] = ' ';
    float plainIndent = 0;
    float hintedIndent = 0;
    InlayHint parameter = TestHint(2, StrL("list:"), InlayHintKind::Parameter);
    parameter.paddingRight = true;
    TestInlayAnswer paramAnswer = {&parameter, 1};
    utassert(rowCount(Str(xs, dimofi(xs)), nullptr, &plainIndent) > 1);
    utassert(rowCount(Str(xs, dimofi(xs)), &paramAnswer, &hintedIndent) > 1);
    utassertnear(plainIndent, hintedIndent);
}

// test_inline_token_hover_bounds_stay_single_row_at_wrap_boundary
static void InlineTokenHoverBoundsStaySingleRowAtWrapBoundary() {
    InputView view =
        InputViewBuildWith(InputKind::Textarea, [](InputState* s, App*) {
            LayoutModeSetRows(&s->mode, 4);
            InputSetValue(s, StrL("aaaa bbbb cccc dddd @alice eeee ffff"));
        });
    utassert(TokenAt(view, 20, 26, "a", "@alice"));
    InputSetTokenPresentation(view.input, &SixtyWideToken, nullptr, nullptr,
                              nullptr, false);
    AppInvalidate(view.win);
    TestDraw(view.win);
    Bounds placed = {};
    // "placed token bounds"
    utassert(InputTokenBoundsGet(view.input, 20, &placed));
    float lineHeight = view.input->lastLineH;
    // The laid-out element always occupies exactly one row of height, even
    // when the range-extent path resolves the same end boundary onto the
    // next visual row at a soft-wrap edge.
    utassert(placed.h <= lineHeight + 1);
    utassert(placed.w <= 61 && placed.w > 0);
    Bounds ranged = {};
    if (InputRangeToBounds(view.input, view.win, {20, 26}, &ranged)) {
        utassert(ranged.h >= placed.h - 1);
    }
    InputViewFree(&view);
}

// test_inline_token_hover_same_offset_replacement_exits_predecessor
static void InlineTokenHoverSameOffsetReplacementExitsPredecessor() {
    InputView view = InputViewBuild(
        [](InputState* s, App*) { InputSetValue(s, StrL("@alice!")); });
    TokenHoverLog log;
    utassert(TokenAt(view, 0, 6, "a", "@alice"));
    InputSetTokenPresentation(view.input, &HundredWideToken, nullptr, nullptr,
                              nullptr, false);
    InputSetTokenHoverPresentation(view.input, &TokenHoverLog::OnHover, &log);
    AppInvalidate(view.win);
    TestDraw(view.win);
    Bounds bounds = {};
    utassert(InputTokenBoundsGet(view.input, 0, &bounds) && bounds.w > 0);
    Point center = {bounds.CenterX(), bounds.CenterY()};
    TestSimulateMouseMove(view.win, center);
    TestRunUntilParked(view.app);
    TestDraw(view.win);
    utassert(log.Is("a+"));

    utassert(TokenAt(view, 0, 6, "b", "@alice"));
    AppInvalidate(view.win);
    TestRunUntilParked(view.app);
    TestDraw(view.win);
    TestSimulateMouseMove(view.win, Point{center.x + 1, center.y});
    TestRunUntilParked(view.app);
    TestDraw(view.win);
    utassert(log.Is("a+ a- b+"));

    // Disabling keeps the token mounted; re-enabling must reset the retained
    // hover state even with a stationary pointer.
    view.input->disabled = true;
    AppInvalidate(view.win);
    TestDraw(view.win);
    TestRunUntilParked(view.app);
    utassert(log.Is("a+ a- b+ b-"));
    view.input->disabled = false;
    AppInvalidate(view.win);
    TestDraw(view.win);
    TestRunUntilParked(view.app);
    TestSimulateMouseMove(view.win, center);
    TestRunUntilParked(view.app);
    utassert(log.Is("a+ a- b+ b- b+"));

    TestSimulateMouseMove(
        view.win, Point{bounds.x + bounds.w + 10, bounds.y + bounds.h + 10});
    TestRunUntilParked(view.app);
    utassert(log.Is("a+ a- b+ b- b+ b-"));
    InputViewFree(&view);
}

// test_inline_token_hover_older_exit_keeps_newer_snapshot
static void InlineTokenHoverOlderExitKeepsNewerSnapshot() {
    InputView view = InputViewBuild(
        [](InputState* s, App*) { InputSetValue(s, StrL("@a @b")); });
    Bounds bounds = {10, 20, 100, 20};
    utassert(TokenAt(view, 0, 2, "a", "@a"));
    utassert(TokenAt(view, 3, 5, "b", "@b"));
    InputSetTokenHoverPresentation(view.input, &NoopTokenHover, nullptr);
    // The pointer moves A -> B; B's enter is dispatched before A's exit.
    InlineTokenHoverEvent ev;
    // "hover enters A"
    utassert(HoverEnter(view, 0, bounds, &ev));
    // "hover enters B"
    utassert(HoverEnter(view, 3, bounds, &ev));
    InlineTokenHoverEvent exitA;
    // "A exits"
    utassert(HoverExit(view, 0, bounds, &exitA));
    utassert(!exitA.IsHovered());
    // B's snapshot must survive A's late exit: "B still hovered".
    const InlineTokenStore* store = InputTokenStore(view.input);
    utassert(store && store->hasHovered &&
             base::StrEq(store->hovered.span.token.id, "b"));
    // Removing B afterwards still produces B's reconciled exit.
    InputSetValue(view.input, StrL("no tokens"));
    InputTokenBoundsClear(view.input);
    InlineTokenHoverEvent exitB;
    // "B must exit"
    utassert(InputReconcileTokenHover(view.input, &exitB));
    utassert(!exitB.IsHovered());
    utassert(base::StrEq(exitB.Token().id, "b"));
    InputViewFree(&view);
}

// test_inline_token_hover_late_exit_matches_replaced_token
static void InlineTokenHoverLateExitMatchesReplacedToken() {
    InputView view = InputViewBuild(
        [](InputState* s, App*) { InputSetValue(s, StrL("@a")); });
    InlineToken a = InlineToken::New(StrL("a"), StrL("@a"));
    InlineToken b = InlineToken::New(StrL("b"), StrL("@a"));
    utassert(InputReplaceRangeWithToken(view.input, view.app, view.win, 0, 2,
                                        a) == InlineTokenError::Ok);
    InputSetTokenHoverPresentation(view.input, &NoopTokenHover, nullptr);
    Bounds bounds = {};
    InlineTokenHoverEvent ev;
    utassert(HoverEnter(view, 0, bounds, &ev, &a));
    utassert(InputReplaceRangeWithToken(view.input, view.app, view.win, 0, 2,
                                        b) == InlineTokenError::Ok);
    utassert(HoverEnter(view, 0, bounds, &ev, &b));
    InlineTokenHoverEvent exitA;
    utassert(HoverExit(view, 0, bounds, &exitA, &a));
    utassert(base::StrEq(exitA.Token().id, "a"));
    const InlineTokenStore* store = InputTokenStore(view.input);
    utassert(store && store->hasHovered &&
             InlineTokenEq(store->hovered.span.token, b));
    InlineTokenHoverEvent exitB;
    utassert(HoverExit(view, 0, bounds, &exitB, &b));
    utassert(base::StrEq(exitB.Token().id, "b"));
    utassert(len(store->pendingHoverExits) == 0);
    InputViewFree(&view);
}

// test_inline_token_hover_exit_keeps_entry_utf16_after_edit: the text is
// U+1F642, a space and "@a".
static void InlineTokenHoverExitKeepsEntryUtf16AfterEdit() {
    InputView view = InputViewBuild([](InputState* s, App*) {
        InputSetValue(s, StrL("\xF0\x9F\x99\x82 @a"));
    });
    utassert(TokenAt(view, 5, 7, "a", "@a"));
    InputSetTokenHoverPresentation(view.input, &NoopTokenHover, nullptr);
    Bounds bounds = {};
    InlineTokenHoverEvent enter;
    utassert(HoverEnter(view, 5, bounds, &enter));
    utassert(enter.rangeUtf16Start == 3 && enter.rangeUtf16End == 5);
    // Rust replaces the UTF-16 range 0..2, the emoji; here that is its four
    // bytes, and the four ASCII bytes that replace it leave the token where
    // it was.
    Selection emoji = {0, 4};
    InputReplaceTextInRange(view.input, view.app, view.win, &emoji,
                            StrL("abcd"));
    const Vec<InlineTokenSpan>* spans = InputTokens(view.input);
    utassert(spans && len(spans) == 1 && (*spans)[0].start == 5 &&
             (*spans)[0].end == 7);
    InlineTokenHoverEvent exit;
    utassert(HoverExit(view, 5, bounds, &exit));
    utassert(exit.rangeUtf16Start == 3 && exit.rangeUtf16End == 5);
    InputViewFree(&view);
}

// test_inline_token_hover_callback_edit_preserves_both_exits
static void InlineTokenHoverCallbackEditPreservesBothExits() {
    InputView view = InputViewBuild(
        [](InputState* s, App*) { InputSetValue(s, StrL("@a @b")); });
    utassert(TokenAt(view, 0, 2, "a", "@a"));
    utassert(TokenAt(view, 3, 5, "b", "@b"));
    InputSetTokenHoverPresentation(view.input, &NoopTokenHover, nullptr);
    Bounds bounds = {};
    InlineTokenHoverEvent ev;
    utassert(HoverEnter(view, 0, bounds, &ev));
    utassert(HoverEnter(view, 3, bounds, &ev));
    // Model an edit in B's enter callback before A's queued exit.
    InputSetValue(view.input, StrL("gone"));
    InlineTokenHoverEvent exitA;
    utassert(HoverExit(view, 0, bounds, &exitA));
    utassert(base::StrEq(exitA.Token().id, "a"));
    InlineTokenHoverEvent exitB;
    utassert(InputReconcileTokenHover(view.input, &exitB));
    utassert(base::StrEq(exitB.Token().id, "b"));
    utassert(!HoverExit(view, 0, bounds, &ev));
    utassert(!InputReconcileTokenHover(view.input, &ev));
    InputViewFree(&view);
}

// component input.rs / textarea.rs test_on_token_hover_builder.
static void OnTokenHoverBuilder() {
    App* app = TestAppNew();
    component::Init(app);
    Arena* a = ArenaNew();
    Ctx cx = {app, nullptr, a, {}};
    InputState state;
    utassert(!component::Input::New(&cx, StrL("i"), &state)->tokenHover);
    utassert(component::Input::New(&cx, StrL("i"), &state)
                 ->OnTokenHover(&NoopTokenHover)
                 ->tokenHover == &NoopTokenHover);
    InputState area;
    area.kind = InputKind::Textarea;
    utassert(!component::Textarea::New(&cx, StrL("t"), &area)->tokenHover);
    utassert(component::Textarea::New(&cx, StrL("t"), &area)
                 ->OnTokenHover(&NoopTokenHover)
                 ->tokenHover == &NoopTokenHover);
    ArenaDelete(a);
    TestAppFree(app);
}

// state.rs test_inline_token_geometry_and_reentrant_activation: the chip is
// the token's box, a press on its left half lands before it and on its right
// half after it, and ActivateToken over the selected token runs the click
// listener, which may write the very field it is activated from.
static El* HundredWideToken(Ctx* cx, const InlineTokenContext*, void*) {
    return Div(cx->a)->W(100)->H(20);
}

static void ActivateSetsValue(const InlineTokenClickEvent*, Ctx* cx,
                              void* user) {
    InputSetValue((InputState*)user, StrL("activated"));
    AppInvalidate(cx->win);
}

static void InlineTokenGeometryAndReentrantActivation() {
    InputView view = InputViewBuild([](InputState* s, App*) {
        InputSetValue(s, StrL("before @alice after"));
    });
    utassert(InputReplaceRangeWithToken(
                 view.input, view.app, view.win, 7, 13,
                 InlineToken::New(StrL("a"), StrL("@alice"))) ==
             InlineTokenError::Ok);
    InputSetTokenPresentation(view.input, &HundredWideToken, nullptr,
                              &ActivateSetsValue, view.input, false);
    InputFocus(view.input, view.app, view.win);
    InputSetSelectedRange(view.input, view.app, view.win, 7, 13);
    Flush(view);
    TestDraw(view.win);
    Bounds bounds = {};
    utassert(InputRangeToBounds(view.input, view.win, {7, 13}, &bounds));
    utassert(fabsf(bounds.w - 100) < 1);
    // The box is where the chip was drawn, after the run "before " and its
    // trailing space.
    const HitRect* chip = nullptr;
    for (int i = 0; i < len(view.win->paint.hits); i++) {
        const HitRect& hit = view.win->paint.hits[i];
        if (hit.onClick.IsValid() && fabsf(hit.bounds.w - 100) < 1) {
            chip = &hit;
        }
    }
    utassert(chip && fabsf(chip->bounds.x - bounds.x) < 0.5f);
    int left = InputIndexForPosition(view.input, &view.win->paint,
                                     bounds.x + 10, bounds.y + 5);
    int right = InputIndexForPosition(view.input, &view.win->paint,
                                      bounds.x + 90, bounds.y + 5);
    utassert(left == 7 && right == 13);
    TestDispatchAction(view.win, input::ActivateToken());
    utassert(base::StrEq(InputValue(view.input), StrL("activated")));
    InputViewFree(&view);
}

// range_to_bounds in a textarea: a row with a chip in it is walked by its
// fragments, so the token's range is the chip there too, and a press on
// either half of it lands on that side.
static void TextareaTokenRangeIsItsChip() {
    InputView view = InputViewBuildTextarea([](InputState* s, App*) {
        LayoutModeSetRows(&s->mode, 4);
        InputSetValue(s, StrL("first line\nbefore @alice after"));
    });
    utassert(InputReplaceRangeWithToken(
                 view.input, view.app, view.win, 18, 24,
                 InlineToken::New(StrL("a"), StrL("@alice"))) ==
             InlineTokenError::Ok);
    InputSetTokenPresentation(view.input, &HundredWideToken, nullptr, nullptr,
                              nullptr, false);
    Flush(view);
    TestDraw(view.win);
    Bounds bounds = {};
    utassert(InputRangeToBounds(view.input, view.win, {18, 24}, &bounds));
    utassert(fabsf(bounds.w - 100) < 1);
    Point lineStart = {};
    utassert(InputLastCaretPoint(view.input, view.win, 11, &lineStart));
    utassert(bounds.y == lineStart.y && bounds.x > lineStart.x);
    utassert(InputIndexForPosition(view.input, &view.win->paint, bounds.x + 10,
                                   bounds.y + 5) == 18);
    utassert(InputIndexForPosition(view.input, &view.win->paint, bounds.x + 90,
                                   bounds.y + 5) == 24);
    InputViewFree(&view);
}

// element.rs layout_token_lines shapes the text on both sides of a chip
// using the document's clipped highlight runs.
static void DecorationsShapeTextBesideChips(InputKind kind) {
    InputView view = InputViewBuildWith(kind, [](InputState* s, App*) {
        LayoutModeSetRows(&s->mode, 4);
        InputSetValue(s, StrL("mmmmmm @alice mmmmmm"));
    });
    InputState* state = view.input;
    utassert(InputReplaceRangeWithToken(
                 state, view.app, view.win, 7, 13,
                 InlineToken::New(StrL("a"), StrL("@alice"))) ==
             InlineTokenError::Ok);
    InputSetTokenPresentation(state, &HundredWideToken, nullptr, nullptr,
                              nullptr, false);
    TextSpan style;
    style.color = Rgb(30, 40, 50);
    style.bg = Rgb(200, 210, 220);
    style.underline = true;
    style.fontWeight = FontWeight::Bold;
    TextDecoration decoration = TextDecoration::New({0, 20}, style);
    InputSetDecorations(state, &decoration, 1, nullptr);
    TestDraw(view.win);

    uint16_t bold = (state->lastFontWord & ~kFontWeightMask) | kFontWeightBold;
    auto measure = [&](Str text) {
        return MeasureText(&view.win->paint, text, state->lastFont, 0, false,
                           bold)
            .w;
    };
    Bounds left = {}, chip = {}, right = {};
    utassert(InputRangeToBounds(state, view.win, {0, 7}, &left));
    utassert(InputRangeToBounds(state, view.win, {7, 13}, &chip));
    utassert(InputRangeToBounds(state, view.win, {13, 20}, &right));
    utassertnear(left.w, measure(StrL("mmmmmm ")));
    utassertnear(chip.w, 100.f);
    utassertnear(right.w, measure(StrL(" mmmmmm")));

    Vec<RangeCorners> corners;
    utassert(InputLastRangeCorners(state, view.win, {7, 13}, &corners) == 1);
    if (len(corners) == 1) {
        utassertnear(corners[0].topLeft.x, chip.x);
        utassertnear(corners[0].topRight.x, chip.Right());
    }
    Point caret = {};
    utassert(InputLastCaretPoint(state, view.win, 16, &caret));
    utassert(InputIndexForPosition(state, &view.win->paint, caret.x,
                                   caret.y + state->lastLineH / 2) == 16);
    InputViewFree(&view);
}

// state.rs single_line_is_centered_in_a_taller_frame: the frame is laid out
// by the application, which should not have to center a single line in it.
struct CenteredFrame {
    InputState input;

    static El* Render(CenteredFrame* self, Ctx* cx) {
        return InputBase::New(cx, StrL("frame"), true)
            ->H(60)
            ->Child(gpui::Input::New(cx, &self->input));
    }
};

static void SingleLineIsCenteredInATallerFrame() {
    App* app = TestAppNew();
    Entity<CenteredFrame> frame = EntityNew<CenteredFrame>(app);
    InputState* input = &frame.Get(app)->input;
    InputSetValue(input, StrL("a"));
    Window* win = TestWindowOpen(app, frame, 400, 100);
    utassert(win);
    TestDraw(win);
    Bounds line = input->inputBounds;
    utassertnear(line.CenterY(), 30.f);
    TestAppFree(app);
}

struct EmptyRoot {
    static El* Render(EmptyRoot*, Ctx* cx) { return Div(cx->a); }
};

// state.rs test_set_value_on_unfocused_input_stays_quiet: seeding a form is
// a write, and that is all. The input is not focused and draws no caret, so
// nothing may repaint after that. Rust counts the input entity's notifies;
// an InputState is not an entity here, and what a notify does is draw a
// frame, so the frames are what is counted.
static void SetValueOnUnfocusedInputStaysQuiet() {
    App* app = TestAppNew();
    Entity<EmptyRoot> root = EntityNew<EmptyRoot>(app);
    Window* win = TestWindowOpen(app, root, 400, 100);
    {
        InputState input;
        TestRunUntilParked(app);
        InputSetValue(&input, StrL("seeded"));
        AppInvalidate(win);
        TestFlushEffects(app);
        TestRunUntilParked(app);
        uint64_t settled = win->frameSeq;

        TestAdvanceClock(app, 3000);
        TestRunUntilParked(app);
        // "an unfocused input is blinking, and every blink repaints the view
        // it is in"
        utassert(win->frameSeq == settled);
        utassert(len(win->timers) == 0);
    }
    TestAppFree(app);
}

// state.rs textarea_cursor_treats_crlf_as_one_newline.
static void TextareaCursorTreatsCrlfAsOneNewline() {
    InputView view = InputViewBuildTextarea();
    // U+FEFF and then "first": the hex escape stops at its literal's end.
    const char* bomFirst =
        "\xEF\xBB\xBF"
        "first\r\nlast\n";
    const char* originals[] = {"\r\nlast", bomFirst, "first\nlast\r\n"};
    for (const char* original : originals) {
        InputSetValue(view.input, Str(original));
        int n = (int)strlen(original);
        int newline = (int)(strchr(original, '\n') - original);
        int before = newline > 0 ? newline - 1 : 0;
        int end = original[before] == '\r' ? newline - 1 : newline;
        ViewAct(view, InputAction::MoveEnd);
        utassert(InputCursor(view.input) == end);
        ViewAct(view, InputAction::MoveRight);
        utassert(InputCursor(view.input) == newline + 1);
        ViewAct(view, InputAction::MoveLeft);
        utassert(InputCursor(view.input) == end);
        ViewAct(view, InputAction::SelectToEndOfLine);
        utassert(ViewRangeIs(view, end, end));
        ViewAct(view, InputAction::MoveToEnd);
        utassert(InputCursor(view.input) == n);
        ViewAct(view, InputAction::MoveToStart);
        utassert(InputCursor(view.input) == 0);
        utassert(ViewValueIs(view, original));
    }
    // A lone CR is an ordinary character; it must not skip its neighbour.
    InputSetValue(view.input, StrL("a\rb"));
    ViewAct(view, InputAction::MoveRight);
    utassert(InputCursor(view.input) == 1);
    ViewAct(view, InputAction::MoveRight);
    utassert(InputCursor(view.input) == 2);
    Flush(view);
    InputViewFree(&view);
}

// state.rs only_a_multi_line_input_paints_scrollbars: a single-line input
// keeps its caret in view by moving its own offset; it has no viewport to
// drag, so a scrollbar in a text field is a control that does not exist.
// Rust asks `shows_scrollbar`, which decides whether InputBaseState's frame
// adds an EditorScrollbar. This tree builds that frame in the field
// components, so they are what is opened, and the scroll box each one
// registers is what is asked.
struct ScrollbarFields {
    InputState single;
    InputState multi;

    static El* Render(ScrollbarFields* self, Ctx* cx) {
        self->multi.kind = InputKind::Textarea;
        return Div(cx->a)
            ->SizeFull()
            ->FlexCol()
            ->Child(component::Input::New(cx, StrL("single"), &self->single)
                        ->IntoEl())
            ->Child(component::Textarea::New(cx, StrL("multi"), &self->multi)
                        ->IntoEl());
    }
};

static void OnlyAMultiLineInputPaintsScrollbars() {
    App* app = TestAppNew();
    ThemeSet(app, ThemeMode::Light);
    Entity<ScrollbarFields> root = EntityNew<ScrollbarFields>(app);
    Window* win = TestWindowOpen(app, root);
    ScrollbarFields* f = root.Get(app);
    const ScrollRect* single = nullptr;
    const ScrollRect* multi = nullptr;
    for (int i = 0; i < len(win->paint.scrolls); i++) {
        const ScrollRect& sr = win->paint.scrolls[i];
        if (sr.input == &f->single) {
            single = &sr;
        } else if (sr.input == &f->multi) {
            multi = &sr;
        }
    }
    utassert(!single || !single->barY);
    utassert(multi && multi->barY);
    TestAppFree(app);
}

// state.rs test_readonly_rejects_user_edits_only.
static void ReadonlyRejectsUserEditsOnlyInAWindow() {
    InputView view = InputViewNew();
    InputSetValue(view.input, StrL("hello"));
    view.input->readonly = true;
    Flush(view);
    utassert(!InputIsEditable(view.input));
    utassert(!InputIsReplaceable(view.input));

    // Typing (and IME) goes through the input handler, it must be rejected.
    ViewTypeText(view, " world");
    InputReplaceAndMarkText(view.input, view.app, view.win, nullptr,
                            StrL("\xE3\x81\x82"), nullptr);
    Flush(view);
    utassert(ViewValueIs(view, "hello"));

    // The programmatic APIs are not limited by the readonly mode.
    InputInsert(view.input, view.app, view.win, StrL(" world"));
    InputSetValue(view.input, StrL("changed"));
    Flush(view);
    utassert(ViewValueIs(view, "changed"));

    // And the user can edit again after leaving the readonly mode. The caret
    // is at the start, because `set_value` has reset the selection.
    view.input->readonly = false;
    ViewTypeText(view, "!");
    Flush(view);
    utassert(InputIsEditable(view.input));
    utassert(ViewValueIs(view, "!changed"));
    InputViewFree(&view);
}

// state.rs press_search_shortcut: an editor inside a host that wants the
// search shortcut for its own search UI, focused, and the shortcut pressed
// once.
struct SearchHost {
    InputState editor;
    int searchRequests = 0;

    static void OnSearch(SearchHost* self, Ctx*, const ActionEvent*) {
        self->searchRequests++;
    }

    static El* Render(SearchHost* self, Ctx* cx) {
        return Div(cx->a)
            ->SizeFull()
            ->OnAction(input::Search(), Listen(cx, &SearchHost::OnSearch))
            ->Child(gpui::Editor::New(cx, &self->editor));
    }
};

#if GPUI_OS_MAC
// input/base/state.rs test_control_editing_keys_dispatch.
static void MacControlEditingKeysDispatch() {
    App* app = TestAppNew();
    auto entity = EntityNew<SearchHost>(app);
    auto* host = entity.Get(app);
    InputState* input = &host->editor;
    MakeCodeEditor(input);
    InputSetValue(input, StrL("abc\nde"));
    Window* win = TestWindowOpen(app, entity);
    InputFocus(input, app, win);
    InputSetSelectedRange(input, app, win, 1, 1);
    TestRunUntilParked(app);
    TestSimulateKeystrokes(win, "ctrl-f");
    utassert(InputCursor(input) == 2);
    TestSimulateKeystrokes(win, "ctrl-b");
    utassert(InputCursor(input) == 1);
    TestSimulateKeystrokes(win, "ctrl-n");
    utassert(ValueIs(*input, "abc\nde") && InputCursor(input) == 5);
    TestSimulateKeystrokes(win, "ctrl-p");
    utassert(ValueIs(*input, "abc\nde") && InputCursor(input) == 1);
    TestSimulateKeystrokes(win, "ctrl-h");
    utassert(ValueIs(*input, "bc\nde") && InputCursor(input) == 0);
    TestSimulateKeystrokes(win, "ctrl-f ctrl-k");
    utassert(ValueIs(*input, "b\nde") && InputCursor(input) == 1);
    TestSimulateKeystrokes(win, "ctrl-k");
    utassert(ValueIs(*input, "bde") && InputCursor(input) == 1);
    InputSetSelectedRange(input, app, win, 0, 2);
    TestSimulateKeystrokes(win, "ctrl-k");
    utassert(ValueIs(*input, "e") && InputCursor(input) == 0);
    TestSimulateKeystrokes(win, "ctrl-d");
    utassert(ValueIs(*input, "") && InputCursor(input) == 0);
    TestAppFree(app);
}
#endif

static void PressSearchShortcut(bool searchable,
                                void (*check)(SearchHost* host)) {
    App* app = TestAppNew();
    Entity<SearchHost> host = EntityNew<SearchHost>(app);
    SearchHost* h = host.Get(app);
    MakeCodeEditor(&h->editor);
    h->editor.searchable = searchable;
    Window* win = TestWindowOpen(app, host);
    InputFocus(&h->editor, app, win);
    TestFlushEffects(app);
    TestRunUntilParked(app);
#if GPUI_OS_MAC
    TestSimulateKeystrokes(win, "cmd-f");
#else
    TestSimulateKeystrokes(win, "ctrl-f");
#endif
    TestRunUntilParked(app);
    check(h);
    TestAppFree(app);
}

// state.rs test_search_shortcut_reaches_the_host_when_not_searchable.
static void SearchShortcutReachesTheHostWhenNotSearchable() {
    PressSearchShortcut(false, [](SearchHost* h) {
        utassert(h->searchRequests == 1);
        utassert(!h->editor.search.open);
        utassert(!SearchSessionIsActive(&h->editor.search));
    });
}

// state.rs test_search_shortcut_opens_the_panel_when_searchable.
static void SearchShortcutOpensThePanelWhenSearchable() {
    PressSearchShortcut(true, [](SearchHost* h) {
        utassert(h->searchRequests == 0);
        utassert(h->editor.search.open);
        utassert(SearchSessionIsActive(&h->editor.search));
    });
}

struct UndoParent {
    InputState input;
    int undos = 0;
    int redos = 0;

    static void OnUndo(UndoParent* self, Ctx*, const ActionEvent*) {
        self->undos++;
    }
    static void OnRedo(UndoParent* self, Ctx*, const ActionEvent*) {
        self->redos++;
    }
    static El* Render(UndoParent* self, Ctx* cx) {
        return Div(cx->a)
            ->SizeFull()
            ->OnAction(input::Undo(), Listen(cx, &UndoParent::OnUndo))
            ->OnAction(input::Redo(), Listen(cx, &UndoParent::OnRedo))
            ->Child(gpui::Input::New(cx, &self->input));
    }
};

// state.rs undo_and_redo_reach_the_parent_only_without_a_step_to_replay.
static void UndoAndRedoReachTheParentOnlyWithoutAStepToReplay() {
    App* app = TestAppNew();
    Entity<UndoParent> parent = EntityNew<UndoParent>(app);
    auto* self = parent.Get(app);
    Window* win = TestWindowOpen(app, parent);
    InputFocus(&self->input, app, win);
    TestDraw(win);

    utassert(WindowDispatchAction(win, input::Undo()));
    utassert(WindowDispatchAction(win, input::Redo()));
    utassert(self->undos == 1 && self->redos == 1);

    TestSimulateInput(win, StrL("a"));
    utassert(WindowDispatchAction(win, input::Undo()));
    utassert(StrEq(InputValue(&self->input), StrL("")));
    utassert(WindowDispatchAction(win, input::Redo()));
    utassert(StrEq(InputValue(&self->input), StrL("a")));
    utassert(self->undos == 1 && self->redos == 1);

    // Non-editable inputs leave their transactions available for later.
    self->input.readonly = true;
    utassert(WindowDispatchAction(win, input::Undo()));
    utassert(self->undos == 2 && StrEq(InputValue(&self->input), StrL("a")));
    self->input.readonly = false;

    bool ctrl = KeySecondary(true, false);
    const char* undoKey = ctrl ? "ctrl-z" : "cmd-z";
    const char* redoKey = ctrl ? "ctrl-shift-z" : "cmd-shift-z";
    TestSimulateKeystrokes(win, undoKey);
    utassert(StrEq(InputValue(&self->input), StrL("")));
    utassert(self->undos == 2);
    TestSimulateKeystrokes(win, undoKey);
    utassert(self->undos == 3);

    self->input.disabled = true;
    utassert(
        WindowDispatchActionAtFocus(win, self->input.focus, input::Redo()));
    utassert(self->redos == 2 && StrEq(InputValue(&self->input), StrL("")));
    self->input.disabled = false;
    TestSimulateKeystrokes(win, redoKey);
    utassert(StrEq(InputValue(&self->input), StrL("a")));
    utassert(self->redos == 2);
    TestSimulateKeystrokes(win, redoKey);
    utassert(self->redos == 3);
    TestAppFree(app);
}

// state.rs redo_answers_both_platform_shortcuts. Ctrl+Y and Ctrl+Shift+Z
// both redo off macOS; macOS keeps Command-Shift-Z.
static void RedoAnswersBothPlatformShortcuts() {
    InputView view = InputViewBuild();
    InputFocus(view.input, view.app, view.win);
    TestDraw(view.win);
    TestSimulateInput(view.win, StrL("a"));
#if GPUI_OS_MAC
    const char* undo = "cmd-z";
    const char* redos[] = {"cmd-shift-z"};
#else
    const char* undo = "ctrl-z";
    const char* redos[] = {"ctrl-y", "ctrl-shift-z"};
#endif
    for (const char* redo : redos) {
        TestSimulateKeystrokes(view.win, undo);
        utassert(StrEq(InputValue(view.input), StrL("")));
        TestSimulateKeystrokes(view.win, redo);
        utassert(StrEq(InputValue(view.input), StrL("a")));
    }
    TestAppFree(view.app);
}

struct ReplaceActionsHost {
    InputState editor;
    int propagated = 0;
    El* root = nullptr;

    static void OnReplace(ReplaceActionsHost* self, Ctx*, const ActionEvent*) {
        self->propagated++;
    }

    static El* Render(ReplaceActionsHost* self, Ctx* cx) {
        self->root =
            Div(cx->a)
                ->SizeFull()
                ->OnAction(input::ReplaceNext(), Listen(cx, &OnReplace))
                ->Child(
                    component::Editor::New(cx, StrL("editor"), &self->editor)
                        ->Searchable(true)
                        ->IntoEl());
        return self->root;
    }
};

// overlay.rs replace_actions_use_the_replace_field.
static void ReplaceActionsUseTheReplaceField() {
    App* app = TestAppNew();
    auto host = EntityNew<ReplaceActionsHost>(app);
    auto* view = host.Get(app);
    InputState* editor = &view->editor;
    MakeCodeEditor(editor);
    editor->searchable = true;
    Window* win = TestWindowOpen(app, host);
    auto run = [&](int mode, uint32_t action, Str expected) {
        InputCloseSearch(editor, app, win);
        InputSetValue(editor, StrL("foo bar foo"));
        InputSetSelectedRange(editor, app, win, 0, 3);
        InputFocus(editor, app, win);
        if (mode >= 0) InputOpenSearch(editor, app, win, mode == 1);
        TestDraw(win);
        if (mode == 1) {
            El* frame = FindNamedEl(view->root, "r");
            El* field = frame ? FindNamedEl(frame, "input-state") : nullptr;
            utassert(field && field->input);
            if (field && field->input) InputSetValue(field->input, StrL("baz"));
            SearchMatcherSetIndex(&editor->search.matcher, 0);
        }
        InputFocus(editor, app, win);
        TestDraw(win);
        TestDispatchAction(win, action);
        utassert(StrEq(InputValue(editor), expected));
    };
    run(0, input::ReplaceNext(), StrL("foo bar foo"));
    run(-1, input::ReplaceNext(), StrL("foo bar foo"));
    run(1, input::ReplaceNext(), StrL("baz bar foo"));
    run(1, input::ReplaceAll(), StrL("baz bar baz"));
    utassert(view->propagated == 2);
    TestAppFree(app);
}

// ─── state.rs window tests, part A ──────────────────────────────────────
//
// From test_inline_token_wrap_and_size_refresh
// up to test_undo_manager_coalesces_adjacent_typing_transactions, in the order
// mod tests has them. Each port keeps the Rust test's name in the comment above
// it.
//

// state.rs test_inline_token_wrap_and_size_refresh: not ported — a textarea's
// tokens are flex items between per-character runs here, not inline
// fragments in a display map, so there is no wrap_row_count or shaped
// wrapped line to read back (port-status.md "Textarea tokens still use flex
// wrapping instead of display-map inline metrics").

// InputContent's PartialEq: the same text and the same token spans.
static bool ContentEqA(const InputContent& a, const InputContent& b) {
    if (!base::StrEq(a.text, b.text) || len(a.tokens) != len(b.tokens)) {
        return false;
    }
    for (int i = 0; i < len(a.tokens); i++) {
        const InlineTokenSpan& x = a.tokens[i];
        const InlineTokenSpan& y = b.tokens[i];
        if (x.start != y.start || x.end != y.end ||
            !InlineTokenEq(x.token, y.token)) {
            return false;
        }
    }
    return true;
}

static bool ViewContentIsA(const InputView& v, const InputContent& want) {
    InputContent now = InputGetContent(v.input);
    bool eq = ContentEqA(now, want);
    InputContentFree(&now);
    return eq;
}

static int TokenCountA(const InputView& v) {
    const Vec<InlineTokenSpan>* spans = InputTokens(v.input);
    return spans ? len(spans) : 0;
}

static bool TokenIsA(const InputView& v, int i, const InlineToken& token) {
    const Vec<InlineTokenSpan>* spans = InputTokens(v.input);
    return spans && i < len(spans) && InlineTokenEq((*spans)[i].token, token);
}

static bool TokenRangeIsA(const InputView& v, int i, int start, int end) {
    const Vec<InlineTokenSpan>* spans = InputTokens(v.input);
    return spans && i < len(spans) && (*spans)[i].start == start &&
           (*spans)[i].end == end;
}

// state.rs test_inline_token_edit_history_and_validation.
static void InlineTokenEditHistoryAndValidation() {
    InputView view = InputViewBuild(
        [](InputState* s, App*) { InputSetValue(s, StrL("问 @alice!")); });
    InlineToken token = InlineToken::New(StrL("alice-1"), StrL("@alice"))
                            .WithLabel(StrL("Alice"));
    utassert(InputReplaceRangeWithToken(view.input, view.app, view.win, 4, 10,
                                        token) == InlineTokenError::Ok);
    utassert(ViewValueIs(view, "问 @alice!"));
    utassert(TokenRangeIsA(view, 0, 4, 10));
    utassert(InputNextEndOfWordAt(view.input, 4) == 10);
    utassert(InputPreviousStartOfWordAt(view.input, 10) == 4);
    ViewAct(view, InputAction::Undo);
    // "identity-only association is undoable"
    utassert(TokenCountA(view) == 0);
    utassert(ViewValueIs(view, "问 @alice!"));
    ViewAct(view, InputAction::Redo);
    utassert(TokenIsA(view, 0, token));
    InputSetSelectedRange(view.input, view.app, view.win, 6, 7);
    utassert(ViewRangeIs(view, 4, 10));
    InputReplace(view.input, view.app, view.win, StrL(""));
    utassert(ViewValueIs(view, "问 !"));
    utassert(TokenCountA(view) == 0);
    ViewAct(view, InputAction::Undo);
    utassert(TokenIsA(view, 0, token));
    InputSetSelectedRange(view.input, view.app, view.win, 0, 0);
    InputReplace(view.input, view.app, view.win, StrL("🙂"));
    utassert(TokenRangeIsA(view, 0, 8, 14));
    ViewAct(view, InputAction::Undo);
    utassert(TokenRangeIsA(view, 0, 4, 10));
    InputContent before = InputGetContent(view.input);
    // "the same reference may occur twice"
    utassert(InputReplaceRangeWithToken(view.input, view.app, view.win, 0, 0,
                                        token) == InlineTokenError::Ok);
    utassert(ViewValueIs(view, "@alice问 @alice!"));
    utassert(TokenCountA(view) == 2);
    utassert(TokenIsA(view, 1, token));
    ViewAct(view, InputAction::Undo);
    utassert(ViewContentIsA(view, before));
    InputSetValue(view.input, before.text);
    utassert(TokenCountA(view) == 0);
    utassert(len(view.input->undo.undos) == 0);
    InputContentFree(&before);
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_inline_token_textarea_ime_and_modes.
static void InlineTokenTextareaImeAndModes() {
    InputView view = InputViewBuildTextarea();
    InputContent content = InputContent::New(StrL("@a@b\n后面"));
    utassert(content.WithToken(0, 2, InlineToken::New(StrL("a"), StrL("@a"))) ==
             InlineTokenError::Ok);
    utassert(content.WithToken(2, 4, InlineToken::New(StrL("b"), StrL("@b"))) ==
             InlineTokenError::Ok);
    InputSetValue(view.input, content);
    InputSetSelectedRange(view.input, view.app, view.win, 2, 2);
    utassert(InputPreviousBoundary(view.input, 2) == 0);
    utassert(InputNextBoundary(view.input, 2) == 4);
    // Rust's Some(1..1) counts UTF-16 units into the new text: past its one
    // character, which is three bytes here.
    Selection range = {1, 2};
    Selection mark = {3, 3};
    InputReplaceAndMarkText(view.input, view.app, view.win, &range, StrL("中"),
                            &mark);
    utassert(ViewValueIs(view, "中@b\n后面"));
    utassert(TokenCountA(view) == 1);
    utassert(InputReplaceWithToken(view.input, view.app, view.win,
                                   InlineToken::New(StrL("x"), StrL("x"))) ==
             InlineTokenError::CompositionActive);
    ViewTypeText(view, "中文");
    ViewAct(view, InputAction::Undo);
    utassert(ViewContentIsA(view, content));
    ViewAct(view, InputAction::Redo);
    utassert(ViewValueIs(view, "中文@b\n后面"));
    ViewAct(view, InputAction::Undo);
    InputReplaceAll(view.input, view.app, view.win, StrL("plain"));
    utassert(TokenCountA(view) == 0);
    ViewAct(view, InputAction::Undo);
    utassert(ViewContentIsA(view, content));
    Flush(view);
    InputViewFree(&view);

    InputView single = InputViewBuild();
    InputContent combining = InputContent::New(StrL("a\xCC\x81"));
    utassert(combining
                 .WithToken(0, 1, InlineToken::New(StrL("bad"), StrL("a"))) ==
             InlineTokenError::InvalidBoundary);
    InputContent flag = InputContent::New(StrL("\U0001f1fa\U0001f1f8"));
    utassert(flag.WithToken(
                 0, 4, InlineToken::New(StrL("flag"), StrL("\U0001f1fa"))) ==
             InlineTokenError::InvalidBoundary);
    InputContent joiner = InputContent::New(StrL("a\u200db"));
    utassert(joiner.WithToken(4, 5, InlineToken::New(StrL("b"), StrL("b"))) ==
             InlineTokenError::Ok);
    InputContent twice = InputContent::New(StrL("@a@a"));
    utassert(twice.WithToken(0, 2, InlineToken::New(StrL("a"), StrL("@a"))) ==
             InlineTokenError::Ok);
    utassert(twice.WithToken(1, 3, InlineToken::New(StrL("x"), StrL("a@"))) ==
             InlineTokenError::OverlappingTokens);
    utassert(InputReplaceWithToken(single.input, single.app, single.win,
                                   InlineToken::New(StrL("a"), StrL("@a"))) ==
             InlineTokenError::Ok);
    InputContent before = InputGetContent(single.input);
    single.input->masked = true;
    utassert(!InputTokensVisible(single.input));
    utassert(InputReplaceWithToken(single.input, single.app, single.win,
                                   InlineToken::New(StrL("b"), StrL("b"))) ==
             InlineTokenError::UnsupportedMode);
    utassert(ViewContentIsA(single, before));
    ViewAct(single, InputAction::Undo);
    utassert(TokenCountA(single) == 0);
    ViewAct(single, InputAction::Redo);
    utassert(ViewContentIsA(single, before));
    utassert(!InputTokensVisible(single.input));
    InputContentFree(&before);
    Flush(single);
    InputViewFree(&single);
}

// state.rs test_set_tokens_keeps_text_selection_and_history, and the
// selection and history replay cases next to it.
static void SettingTokensPreservesTextSelectionAndHistory() {
    InputView view = InputViewBuildTextarea(
        [](InputState* s, App*) { InputSetValue(s, StrL("a **** c")); });
    InputState* s = view.input;
    InputSetSelectedRange(s, view.app, view.win, 4, 4);
    ViewTypeText(view, "b");
    InputSetSelectedRange(s, view.app, view.win, 9, 9);
    InputContent content = InputContent::New(StrL("a **b** c"));
    utassert(content.WithToken(2, 7,
                               InlineToken::New(StrL("bold"), StrL("**b**"))) ==
             InlineTokenError::Ok);
    utassert(
        InputSetTokens(s, view.app, view.win, InputContent::New(StrL("old"))) ==
        InlineTokenError::TextMismatch);
    CursorSelection extra;
    extra.range = {4, 4};
    VecAppend(s->extraCursors, extra);
    utassert(InputSetTokens(s, view.app, view.win, content) ==
             InlineTokenError::SplitsSelection);
    VecClear(s->extraCursors);
    utassert(InputSetTokens(s, view.app, view.win, content) ==
             InlineTokenError::Ok);
    utassert(ViewValueIs(view, "a **b** c"));
    utassert(ViewRangeIs(view, 9, 9) && TokenCountA(view) == 1);
    uint64_t version = s->docVersion;
    utassert(InputSetTokens(s, view.app, view.win, content) ==
             InlineTokenError::Ok);
    utassert(s->docVersion == version);

    ViewAct(view, InputAction::Undo);
    utassert(ViewValueIs(view, "a **** c"));
    utassert(TokenCountA(view) == 0);
    ViewAct(view, InputAction::Redo);
    utassert(ViewValueIs(view, "a **b** c"));
    utassert(TokenCountA(view) == 0);
    utassert(ViewRangeIs(view, 5, 5));

    InputSetSelectedRange(s, view.app, view.win, 0, 0);
    ViewTypeText(view, "z");
    InputSetSelectedRange(s, view.app, view.win, 10, 10);
    InputContent shifted = InputContent::New(StrL("za **b** c"));
    utassert(shifted.WithToken(3, 8, content.tokens[0].token) ==
             InlineTokenError::Ok);
    utassert(InputSetTokens(s, view.app, view.win, shifted) ==
             InlineTokenError::Ok);
    ViewAct(view, InputAction::Undo);
    utassert(ViewValueIs(view, "a **b** c"));
    const auto* spans = InputTokens(s);
    utassert(spans && len(spans) == 1 && (*spans)[0].start == 2 &&
             (*spans)[0].end == 7);
    ViewAct(view, InputAction::Redo);
    utassert(ViewValueIs(view, "za **b** c"));
    spans = InputTokens(s);
    utassert(spans && len(spans) == 1 && (*spans)[0].start == 3 &&
             (*spans)[0].end == 8);
    InputViewFree(&view);
}

// state.rs test_set_tokens_refreshes_the_token_layout.
static void SettingTokensRefreshesTheirLaidOutBounds() {
    InputView view = InputViewBuildTextarea(
        [](InputState* s, App*) { InputSetValue(s, StrL("@a x @a y")); });
    InputContent both = InputContent::New(StrL("@a x @a y"));
    InlineToken mention = InlineToken::New(StrL("a"), StrL("@a"));
    utassert(both.WithToken(0, 2, mention) == InlineTokenError::Ok);
    utassert(both.WithToken(5, 7, mention) == InlineTokenError::Ok);
    utassert(InputSetTokens(view.input, view.app, view.win, both) ==
             InlineTokenError::Ok);
    TestDraw(view.win);
    Bounds bounds = {};
    utassert(InputTokenBoundsGet(view.input, 0, &bounds) && bounds.w > 0);
    utassert(InputTokenBoundsGet(view.input, 5, &bounds) && bounds.w > 0);

    InputContent second = InputContent::New(both.text);
    utassert(second.WithToken(5, 7, mention) == InlineTokenError::Ok);
    utassert(InputSetTokens(view.input, view.app, view.win, second) ==
             InlineTokenError::Ok);
    TestDraw(view.win);
    utassert(!InputTokenBoundsGet(view.input, 0, &bounds));
    utassert(InputTokenBoundsGet(view.input, 5, &bounds) && bounds.w > 0);
    InputViewFree(&view);
}

// state.rs test_inline_token_geometry_and_reentrant_activation: not ported —
// the port has no ActivateToken action, and no range_to_bounds to measure a
// token's laid-out box or a press inside it against.

struct EmptyRootA {
    static El* Render(EmptyRootA*, Ctx* cx) { return Div(cx->a); }
};

// A window whose root is gpui::EmptyView: the input is created beside it and
// never rendered, as these tests open it.
struct UnrenderedInputA {
    App* app = nullptr;
    Window* win = nullptr;
    InputState input;
};

static void UnrenderedInputOpenA(UnrenderedInputA* u) {
    u->app = TestAppNew();
    u->win = TestWindowOpen(u->app, EntityNew<EmptyRootA>(u->app), 400, 100);
}

// cx.observe(&input, ..): a notify is what a state does to the windows it is
// on, which is the window's invalidation count moving.
static uint64_t NotificationsA(const UnrenderedInputA& u) {
    return u.win->invalidations;
}

// textarea.rs scrolling_page: a field partway down a page that scrolls.
struct ScrollingPage {
    InputState text;
    float pageY = 0;
    bool single = false;

    static void OnPageScroll(ScrollingPage* self, Ctx*, const ScrollEvent* ev) {
        if (ev) {
            self->pageY = ev->offsetY;
        }
    }

    static El* Render(ScrollingPage* self, Ctx* cx) {
        El* field = nullptr;
        if (self->single) {
            field = component::Input::New(cx, StrL("input"), &self->text)
                        ->W(160)
                        ->IntoEl();
        } else {
            self->text.kind = InputKind::Textarea;
            field = component::Textarea::New(cx, StrL("text"), &self->text)
                        ->H(160)
                        ->IntoEl();
        }
        field->Shrink0();
        return Div(cx->a)
            ->PathId(StrL("page"))
            ->SizeFull()
            ->FlexCol()
            ->ScrollY(self->pageY)
            ->OnScroll(Listen(cx, &ScrollingPage::OnPageScroll))
            ->Child(Div(cx->a)->H(120)->Shrink0())
            ->Child(field)
            ->Child(Div(cx->a)->H(1200)->Shrink0());
    }
};

static Window* OpenScrollingPage(App** appOut, ScrollingPage** pageOut,
                                 Str value, bool single) {
    App* app = TestAppNew();
    ThemeSet(app, ThemeMode::Light);
    Entity<ScrollingPage> root = EntityNew<ScrollingPage>(app);
    ScrollingPage* page = root.Get(app);
    page->single = single;
    if (!single) {
        page->text.kind = InputKind::Textarea;
        InputSetScrollBounce(&page->text, true);
    }
    InputSetValue(&page->text, value);
    Window* win = TestWindowOpen(app, root, 480, 480);
    *appOut = app;
    *pageOut = page;
    return win;
}

// One scroll packet over the field, after the pointer moves onto it.
static void ScrollOverField(Window* win, InputState* text, float dx, float dy,
                            TouchPhase phase = TouchPhase::Moved) {
    Bounds b = text->inputBounds;
    Point at = {b.x + b.w * 0.5f, b.y + b.h * 0.5f};
    TestSimulateMouseMove(win, at);
    PlatformInput packet =
        InputScrollWheel(at.x, at.y, dx, dy, true, {}, phase);
    WindowDispatchInput(win, &packet);
    TestDraw(win);
}

static Str FortyLines(StrBuilder* b) {
    b->Reset();
    for (int i = 0; i < 40; i++) {
        b->Append(fmt("line %d\n", i));
    }
    return Str(b->els, len(b));
}

// textarea.rs scrolling_past_the_end_of_a_textarea_does_not_scroll_the_page.
static void ScrollingPastTheEndOfATextareaDoesNotScrollThePage() {
    bool reduced = MotionReduced();
    MotionSetReduced(false);
    StrBuilder lines;
    App* app = nullptr;
    ScrollingPage* page = nullptr;
    Window* win = OpenScrollingPage(&app, &page, FortyLines(&lines), false);
    utassert(page->text.inputBounds.h > 0);
    utassert(page->text.contentH > page->text.viewH);
    // A swipe that runs far past the end of the text, then its momentum.
    ScrollOverField(win, &page->text, 0, -40, TouchPhase::Started);
    ScrollOverField(win, &page->text, 0, -2000);
    double end = page->text.scrollY;
    utassert(end > 0);
    ScrollOverField(win, &page->text, 0, 0, TouchPhase::Ended);
    ScrollOverField(win, &page->text, 0, -300);
    // A wheel flick, or a new swipe, that starts at the end.
    ScrollOverField(win, &page->text, 0, -40);
    ScrollOverField(win, &page->text, 0, -40, TouchPhase::Started);
    utassert(fabs(page->text.scrollY - (end)) < 0.001);
    utassertnear(page->pageY, 0);
    TestAppFree(app);
    MotionSetReduced(reduced);
}

// textarea.rs scrolling_over_a_textarea_whose_text_fits_scrolls_the_page.
static void ScrollingOverATextareaWhoseTextFitsScrollsThePage() {
    App* app = nullptr;
    ScrollingPage* page = nullptr;
    Window* win = OpenScrollingPage(&app, &page, StrL("one line"), false);
    utassert(page->text.contentH <= page->text.viewH);
    ScrollOverField(win, &page->text, 0, -40);
    utassert(page->pageY > 0);
    TestAppFree(app);
}

// textarea.rs scrolling_vertically_over_a_single_line_input_scrolls_the_page.
static void ScrollingVerticallyOverASingleLineInputScrollsThePage() {
    App* app = nullptr;
    ScrollingPage* page = nullptr;
    Window* win = OpenScrollingPage(
        &app, &page, StrL("a value much wider than the input it sits in"),
        true);
    // A trackpad swipe that is mostly vertical still drifts sideways, here
    // toward the start the text already sits at.
    ScrollOverField(win, &page->text, 2, -40);
    utassert(page->pageY > 0);
    TestAppFree(app);
}

// state.rs test_noop_scroll_notifies_diagnostic_dismissal. The scroll size
// and input bounds Rust seeds are the content and view extents the port
// clamps against.
static void NoopScrollNotifiesDiagnosticDismissal() {
    UnrenderedInputA u;
    UnrenderedInputOpenA(&u);
    {
        InputState* s = &u.input;
        MakeCodeEditor(s);
        s->inputBounds = {0, 0, 100, 20};
        s->viewW = 100;
        s->viewH = 20;
        s->contentW = 100;
        s->contentH = 20;
        VecAppend(s->diagnostics, Diagnostic{});
        InputPresentDiagnostic(s, 0);
        uint64_t before = NotificationsA(u);

        InputOnScrollWheel(s, u.app, u.win, 0, -40);
        utassertnear(s->scrollX, 0.f);
        utassert(fabs(s->scrollY - (0.f)) < 0.001);
        utassert(s->hoverDiagnostic < 0);
        // "clearing a diagnostic must notify even when scrolling is clamped"
        utassert(NotificationsA(u) - before == 1);
        InputOnScrollWheel(s, u.app, u.win, 0, -40);
        // "an unchanged input must stay quiet"
        utassert(NotificationsA(u) - before == 1);
    }
    TestAppFree(u.app);
}

// state.rs test_input_scroll_offset_notifies_only_on_change. Rust's offsets
// are negative-down; the port's are positive, so each point is negated.
static void InputScrollOffsetNotifiesOnlyOnChange() {
    UnrenderedInputA u;
    UnrenderedInputOpenA(&u);
    {
        InputState* s = &u.input;
        uint64_t before = NotificationsA(u);
        s->inputBounds = {0, 0, 100, 20};
        s->viewW = 100;
        s->viewH = 20;
        s->contentW = 300;
        s->contentH = 20;
        Point zero = {0, 0};
        Point down = {-20, -50};
        const Point* targets[] = {nullptr, &zero, &down};
        for (const Point* target : targets) {
            InputUpdateScrollOffset(s, u.app, u.win, target);
            // "an unchanged clamped offset must stay quiet"
            utassert(NotificationsA(u) - before == 0);
        }
        Point p = {40, 0};
        InputUpdateScrollOffset(s, u.app, u.win, &p);
        utassertnear(s->scrollX, 40.f);
        utassert(fabs(s->scrollY - (0.f)) < 0.001);
        // "a scroll must notify"
        utassert(NotificationsA(u) - before == 1);
        p = {400, -50};
        InputUpdateScrollOffset(s, u.app, u.win, &p);
        utassertnear(s->scrollX, 200.f);
        utassert(fabs(s->scrollY - (0.f)) < 0.001);
        utassert(NotificationsA(u) - before == 2);
        p = {500, 0};
        InputUpdateScrollOffset(s, u.app, u.win, &p);
        // "clamping to the current offset must stay quiet"
        utassert(NotificationsA(u) - before == 2);
        s->contentW = 110;
        InputUpdateScrollOffset(s, u.app, u.win, nullptr);
        utassertnear(s->scrollX, 10.f);
        utassert(fabs(s->scrollY - (0.f)) < 0.001);
        // "a smaller scroll range must clamp and notify"
        utassert(NotificationsA(u) - before == 3);
    }
    TestAppFree(u.app);
}

// state.rs test_set_line_number_notifies_only_on_change.
static void SetLineNumberNotifiesOnlyOnChange() {
    UnrenderedInputA u;
    UnrenderedInputOpenA(&u);
    MakeCodeEditor(&u.input);
    bool shown = u.input.mode.lineNumber;
    uint64_t before = NotificationsA(u);
    InputSetLineNumber(&u.input, shown, u.app, u.win);
    utassert(NotificationsA(u) - before == 0);
    InputSetLineNumber(&u.input, !shown, u.app, u.win);
    utassert(NotificationsA(u) - before == 1);
    utassert(u.input.mode.lineNumber == !shown);
    TestAppFree(u.app);
}

// element.rs test_vertical_scroll_offset_is_clamped_to_current_viewport.
// Rust's offset is negative-down, so each sample here is negated.
static void VerticalScrollOffsetIsClampedToCurrentViewport() {
    utassertnear(InputClampVerticalScrollOffset(260.f, 340.f, 160.f), 180.f);
    utassertnear(InputClampVerticalScrollOffset(40.f, 340.f, 160.f), 40.f);
    utassertnear(InputClampVerticalScrollOffset(-20.f, 340.f, 160.f), 0.f);
    // Content shorter than the viewport stays at the top.
    utassertnear(InputClampVerticalScrollOffset(40.f, 100.f, 160.f), 0.f);
}

struct ScrollClampRoot {
    InputState input;

    static El* Render(ScrollClampRoot* self, Ctx* cx) {
        return Div(cx->a)->SizeFull()->Child(InputStateFrame(cx, &self->input));
    }
};

static void FillNumberedLines(InputState* s, int n) {
    StrBuilder text;
    for (int ix = 1; ix <= n; ix++) {
        if (ix > 1) {
            text.AppendChar('\n');
        }
        text.Append(fmt("line %d", ix));
    }
    Str joined = text.TakeStr();
    InputSetValue(s, joined);
    StrFree(joined);
}

// element.rs set_scroll_offset_past_the_end_is_clamped. The target is stored
// as given; layout clamps it before the rows are chosen.
static void SetScrollOffsetPastTheEndIsClamped() {
    App* app = TestAppNew();
    Entity<ScrollClampRoot> root = EntityNew<ScrollClampRoot>(app);
    InputState* s = &root.Get(app)->input;
    s->kind = InputKind::Textarea;
    FillNumberedLines(s, 40);
    Window* win = TestWindowOpen(app, root, 240, 400);
    TestRunUntilParked(app);
    TestDraw(win);
    s->scrollY = 10000.f;
    TestDraw(win);
    utassert(s->viewH > 0);
    utassert(s->contentH > s->viewH);
    utassert(fabs(s->scrollY - (s->contentH - s->viewH)) < 0.001);
    TestAppFree(app);
}

// element.rs set_scroll_offset_past_the_end_is_clamped_in_a_code_editor.
// The furthest offset includes the room below the last line.
static void SetScrollOffsetPastTheEndIsClampedInACodeEditor() {
    App* app = TestAppNew();
    Entity<ScrollClampRoot> root = EntityNew<ScrollClampRoot>(app);
    InputState* s = &root.Get(app)->input;
    MakeCodeEditor(s);
    FillNumberedLines(s, 40);
    Window* win = TestWindowOpen(app, root, 240, 400);
    TestRunUntilParked(app);
    TestDraw(win);
    s->scrollY = 10000.f;
    TestDraw(win);
    utassert(s->viewH > 0);
    float furthest = (float)(s->contentH - s->viewH);
    utassert(furthest > s->viewH);
    utassert(fabs(s->scrollY - (furthest)) < 0.001);
    TestAppFree(app);
}

// cursor_layout(): where the active caret was last laid out.
struct CursorLayoutA {
    float x = 0;
    float y = 0;

    bool operator==(const CursorLayoutA& o) const {
        return x == o.x && y == o.y;
    }
    bool operator!=(const CursorLayoutA& o) const { return !(*this == o); }
};

static CursorLayoutA CursorLayoutOfA(const InputState* s) {
    return {s->caretWinX, s->caretWinY};
}

// The Panel reads the input's caret geometry while it renders, which is
// before the input paints in the same frame. Rust caches it under a Root;
// this tree rebuilds the whole tree on every frame, so the Panel is the root
// and renders on every invalidation, which the assertions do not depend on.
struct CursorPanelA {
    InputState input;
    CursorLayoutA observed;

    static El* Render(CursorPanelA* self, Ctx* cx) {
        self->observed = CursorLayoutOfA(&self->input);
        return Div(cx->a)->SizeFull()->Child(InputStateFrame(cx, &self->input));
    }
};

// state.rs test_cursor_layout_consumer_updates_after_selection.
static void CursorLayoutConsumerUpdatesAfterSelection() {
    App* app = TestAppNew();
    Entity<CursorPanelA> panel = EntityNew<CursorPanelA>(app);
    CursorPanelA* p = panel.Get(app);
    MakeCodeEditor(&p->input);
    Window* win = TestWindowOpen(app, panel, 400, 100);
    InputSetValue(&p->input, StrL("abcdefgh"));
    AppInvalidate(win);
    TestFlushEffects(app);
    TestRunUntilParked(app);
    CursorLayoutA before = CursorLayoutOfA(&p->input);
    // The caret geometry only exists once the input has painted, and a
    // notify sent from inside a draw marks the view dirty without asking
    // for another frame, so the consumer reads the geometry on the next
    // invalidation rather than during the paint that produced it.
    AppInvalidate(win);
    TestFlushEffects(app);
    TestRunUntilParked(app);
    utassert(p->observed == before);
    InputSelectToWithAffinity(&p->input, app, win, 3, false);
    TestFlushEffects(app);
    TestRunUntilParked(app);
    AppInvalidate(win);
    TestFlushEffects(app);
    CursorLayoutA after = CursorLayoutOfA(&p->input);
    // "the caret must actually move"
    utassert(after != before);
    // "render consumers must receive the newly painted caret geometry"
    utassert(p->observed == after);
    TestAppFree(app);
}

// state.rs test_input_does_not_invalidate_cached_parent_during_paint: not
// ported — it counts how often a `.cached()` parent view re-renders, and
// this tree has no cached views: every frame rebuilds the whole element tree
// (port-status.md "A repaint rebuilds the whole element tree").

// What an on_context_menu handler was handed, how often.
static int gContextMenuCalls = 0;
static int gContextMenuItems = -1;
static Point gContextMenuAt = {};
static bool gContextMenuHasSelection = false;

static void CountContextMenu(void*, NativeMenu* menu,
                             const InputContextMenuCapabilities& caps,
                             Point position, App*, Window*) {
    gContextMenuHasSelection = caps.selection;
    gContextMenuCalls++;
    gContextMenuItems = len(menu->items);
    gContextMenuAt = position;
}

// state.rs context_menu_handler_is_deferred_and_respects_disabled: the
// handler runs once the call that asked for it is over, with an empty menu,
// and a disabled field asks for nothing. Rust's cx.update flushes the
// deferred work at its end; TestRunUntilParked is that flush here.
static void ContextMenuHandlerIsDeferredAndRespectsDisabled() {
    gContextMenuCalls = 0;
    gContextMenuItems = -1;
    InputView view = InputViewNew();
    InputOnContextMenu(view.input, &CountContextMenu, nullptr);
    InputHandleRightClickMenu(view.input, view.app, view.win, {0, 0}, 0);
    utassert(gContextMenuCalls == 0);
    TestRunUntilParked(view.app);
    utassert(gContextMenuCalls == 1);
    utassert(gContextMenuItems == 0);

    view.input->disabled = true;
    InputHandleRightClickMenu(view.input, view.app, view.win, {0, 0}, 0);
    TestRunUntilParked(view.app);
    utassert(gContextMenuCalls == 1);

    // A right click in the window is the press that holds the menu and the
    // release that asks for it, at the press's position.
    view.input->disabled = false;
    InputSetValue(view.input, StrL("select 1"));
    Flush(view);
    TestDraw(view.win);
    Point at = {};
    utassert(InputLastCaretPoint(view.input, view.win, 3, &at));
    at.y += view.input->lastLineH * 0.5f;
    TestSimulateMouseDown(view.win, at, MouseButton::Right, {});
    utassert(gContextMenuCalls == 1);
    TestSimulateMouseUp(view.win, at, MouseButton::Right, {});
    TestRunUntilParked(view.app);
    utassert(gContextMenuCalls == 2);
    utassert(gContextMenuAt.x == at.x && gContextMenuAt.y == at.y);
    utassert(InputCursor(view.input) == 3);
    InputViewFree(&view);
}

// state.rs show_context_menu_opens_below_the_caret_and_keeps_the_selection.
static void ShowContextMenuOpensBelowTheCaretAndKeepsTheSelection() {
    InputView view = InputViewBuildTextarea();
    InputState* s = view.input;
    // Nothing to show yet: the key goes on to an enclosing menu.
    utassert(!InputShowContextMenu(s, view.app, view.win));
    gContextMenuCalls = 0;
    gContextMenuHasSelection = false;
    InputOnContextMenu(s, &CountContextMenu, nullptr);
    InputSetValue(s, StrL("one\ntwo three"));
    InputFocus(s, view.app, view.win);
    InputSetSelectedRange(s, view.app, view.win, 8, 13);
    TestDraw(view.win);

    Point caret = {};
    utassert(InputLastCaretPoint(s, view.win, 13, &caret));
    utassert(InputShowContextMenu(s, view.app, view.win));
    TestRunUntilParked(view.app);
    utassert(gContextMenuCalls == 1);
    utassert(gContextMenuAt.x == caret.x);
    utassert(gContextMenuAt.y == caret.y + s->lastLineH);
    // The menu must offer Cut and Copy.
    utassert(gContextMenuHasSelection);
    utassert(ViewRangeIs(view, 8, 13));
    utassert(InputContextMenuOffset(s) == 13);
    InputHit hit;
    utassert(!InputContextMenuHit(s, &hit));

    s->enableContextMenu = false;
    utassert(!InputShowContextMenu(s, view.app, view.win));
    s->enableContextMenu = true;
    s->disabled = true;
    utassert(!InputShowContextMenu(s, view.app, view.win));
    InputViewFree(&view);
}

// crates/component input/editor.rs OuterMenuHarness.
struct OuterMenuHarness {
    InputState editor;
    Entity<PopupMenuState> outer;
    int opened = 0;
    bool copy = false;

    static component::NativeMenu* Build(Ctx*, component::NativeMenu* menu,
                                        void* data) {
        auto* self = (OuterMenuHarness*)data;
        component::DefaultContextMenu(
            menu, InputContextMenuCapabilities::Of(&self->editor));
        self->opened++;
        for (int i = 0; i < len(menu->items); i++) {
            if (StrEq(menu->items[i].label, component::Tr("Input.Copy")))
                self->copy = true;
        }
        return nullptr;
    }

    static El* Render(OuterMenuHarness* self, Ctx* cx) {
        component::PopupMenu* menu =
            component::PopupMenu::New(cx, StrL("outer-popup"))
                ->Label(StrL("Outer"));
        self->outer = menu->state;
        return component::ContextMenu::New(cx, StrL("outer"))
            ->Child(Div(cx->a)->SizeFull()->Child(
                component::Editor::New(cx, StrL("editor"), &self->editor)
                    ->ContextMenu(&OuterMenuHarness::Build, self)
                    ->IntoEl()))
            ->Menu(menu)
            ->IntoEl();
    }
};

// input/editor.rs shift_f10_opens_the_context_menu_at_the_caret, and
// shift_f10_reaches_an_enclosing_menu_when_the_editor_has_none.
static void ShiftF10OpensTheInnermostContextMenu() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<OuterMenuHarness>(app);
    OuterMenuHarness* view = entity.Get(app);
    InputState* s = &view->editor;
    MakeCodeEditor(s);
    InputSetValue(s, StrL("one\ntwo\nthree"));
    Window* win = TestWindowOpen(app, entity, 400, 200);
    InputFocus(s, app, win);
    InputSetSelectedRange(s, app, win, 4, 7);
    TestDraw(win);
    TestSimulateKeystrokes(win, "shift-f10");
    TestRunUntilParked(app);
    // Shift+F10 opens the editor's own menu.
    utassert(view->opened == 1 && view->copy);
    utassert(!view->outer.Get(app)->open);
    // The selection stays for Cut and Copy.
    utassert(s->selectedRange.start == 4 && s->selectedRange.end == 7);
    utassert(InputContextMenuOffset(s) == 7);

    s->enableContextMenu = false;
    TestSimulateKeystrokes(win, "shift-f10");
    TestRunUntilParked(app);
    TestDraw(win);
    utassert(view->opened == 1);
    utassert(view->outer.Get(app)->open);
    TestAppFree(app);
}

// Not in Rust: the menu key opens the same menu at the caret, off macOS. A
// field without a handler leaves the chord to its ancestors.
static void TheKeyboardOpensTheContextMenuAtTheCaret() {
#if !GPUI_OS_MAC
    InputView view = InputViewNew();
    InputSetValue(view.input, StrL("hello world"));
    Flush(view);
    TestDraw(view.win);
    utassert(!InputPerform(view.input, view.app, view.win,
                           InputAction::ShowContextMenu, false));
    gContextMenuCalls = 0;
    InputOnContextMenu(view.input, &CountContextMenu, nullptr);
    InputFocus(view.input, view.app, view.win);
    InputSetSelectedRange(view.input, view.app, view.win, 6, 11);
    TestSimulateKeystrokes(view.win, "shift-f10");
    TestRunUntilParked(view.app);
    utassert(gContextMenuCalls == 1);
    Point caret = {};
    utassert(InputLastCaretPoint(view.input, view.win, 11, &caret));
    utassert(gContextMenuAt.x == caret.x && gContextMenuAt.y > caret.y);
    // The selection the menu acts on is still there.
    utassert(view.input->selectedRange.start == 6 && view.input->selectedRange
                                                             .end == 11);
    utassert(InputContextMenuOffset(view.input) == 11);
    TestSimulateKeystrokes(view.win, "menu");
    TestRunUntilParked(view.app);
    utassert(gContextMenuCalls == 2);
    InputViewFree(&view);
#endif
}

// state.rs defers the request through the live input entity.
static void DeferredContextMenusExpireWithTheirFieldOrOwnedHandler() {
    struct Handler {
        int calls = 0;
        int drops = 0;
        static void Run(void* data, NativeMenu*,
                        const InputContextMenuCapabilities&, Point, App*,
                        Window*) {
            ((Handler*)data)->calls++;
        }
        static void Drop(void* data) { ((Handler*)data)->drops++; }
    };
    App* app = TestAppNew();
    Handler first;
    Handler replacement;
    auto* input = new InputState();
    InputOnContextMenu(input, &Handler::Run, &first, &Handler::Drop);
    InputHandleRightClickMenu(input, app, nullptr, {}, 0);
    InputOnContextMenu(input, &Handler::Run, &replacement, &Handler::Drop);
    InputHandleRightClickMenu(input, app, nullptr, {}, 0);
    TestRunUntilParked(app);
    utassert(first.calls == 0 && first.drops == 1);
    utassert(replacement.calls == 1 && replacement.drops == 0);
    InputHandleRightClickMenu(input, app, nullptr, {}, 0);
    InputHandleRightClickMenu(input, app, nullptr, {}, 0);
    delete input;
    TestRunUntilParked(app);
    utassert(replacement.calls == 1 && replacement.drops == 1);
    TestAppFree(app);
}

// state.rs context_menu_handler_can_read_its_input: the builder reads the
// caret. Rust used to run it inside the input's update, which panicked on
// the entity lease. The handler here is already posted, so the read works.
// The flush is the end of that update.
struct InputContextMenuObservation {
    InputState* input = nullptr;
    int cursor = -1;
    int offset = -1;
};

static void ReadContextMenuCursor(void* data, NativeMenu*,
                                  const InputContextMenuCapabilities&, Point,
                                  App*, Window*) {
    auto* seen = (InputContextMenuObservation*)data;
    seen->cursor = InputCursor(seen->input);
    seen->offset = InputContextMenuOffset(seen->input);
}

static void ContextMenuHandlerCanReadItsInput() {
    InputView view = InputViewNew();
    InputSetValue(view.input, StrL("hello"));
    InputContextMenuObservation seen = {view.input};
    InputOnContextMenu(view.input, &ReadContextMenuCursor, &seen);
    InputHandleRightClickMenu(view.input, view.app, view.win, {0, 0}, 2);
    utassert(seen.cursor == -1);
    TestRunUntilParked(view.app);
    utassert(seen.cursor == 2);
    InputViewFree(&view);
}

// state.rs context_menu_handler_can_read_the_offset_under_the_pointer.
static void ContextMenuReadsThePointerOffsetInsideASelection() {
    InputView view = InputViewNew();
    InputSetValue(view.input, StrL("hello world"));
    utassert(InputContextMenuOffset(view.input) == -1);
    InputSelectAll(view.input, view.app, view.win);
    InputContextMenuObservation seen = {view.input};
    InputOnContextMenu(view.input, &ReadContextMenuCursor, &seen);
    InputHandleRightClickMenu(view.input, view.app, view.win, {0, 0}, 2);
    TestRunUntilParked(view.app);
    utassert(seen.cursor == 11 && seen.offset == 2);
    utassert(view.input->selectedRange.start == 0 && view.input->selectedRange
                                                             .end == 11);
    InputViewFree(&view);
}

static Point ContextMenuLineNumberPoint(InputState* state, Window* win,
                                        float y) {
    for (float x = state->gutterBox.x; x < state->gutterBox.Right(); x += 1) {
        InputHit hit;
        if (InputHitTest(state, win, {x, y}, &hit) &&
            hit.area == InputHitArea::Gutter && hit.hasColumn &&
            hit.column == GutterColumn::LineNumbers) {
            return {x, y};
        }
    }
    return {-1, y};
}

// element.rs a_right_click_on_the_gutter_tells_the_menu_its_row.
static void RightClickMenuRetainsTheInputHitFromPress() {
    InputView view = InputViewBuildEditor(
        [](InputState* s, App*) { InputSetValue(s, StrL("one\ntwo\nthree")); });
    struct Probe {
        InputState* state;
        InputHit hit = {};
        int offset = -1;
        bool hasHit = false;
        static void OnMenu(void* data, NativeMenu*,
                           const InputContextMenuCapabilities&, Point, App*,
                           Window*) {
            auto* self = static_cast<Probe*>(data);
            self->hasHit = InputContextMenuHit(self->state, &self->hit);
            self->offset = InputContextMenuOffset(self->state);
        }
    } probe = {view.input};
    InputOnContextMenu(view.input, &Probe::OnMenu, &probe);
    TestDraw(view.win);
    Bounds second, third;
    utassert(InputRangeToBounds(view.input, view.win, {4, 5}, &second));
    utassert(InputRangeToBounds(view.input, view.win, {8, 9}, &third));
    Point gutter =
        ContextMenuLineNumberPoint(view.input, view.win, second.CenterY());
    utassert(gutter.x >= 0);
    Point text = {third.CenterX(), third.CenterY()};
    TestSimulateMouseDown(view.win, gutter, MouseButton::Right);
    TestSimulateMouseUp(view.win, text, MouseButton::Right);
    TestRunUntilParked(view.app);
    utassert(probe.hasHit && probe.hit.area == InputHitArea::Gutter);
    utassert(probe.hit.hasColumn &&
             probe.hit.column == GutterColumn::LineNumbers);
    utassert(probe.hit.row == 1 && probe.offset == 4);
    utassert(InputCursor(view.input) == 4);

    TestSimulateMouseDown(view.win, text, MouseButton::Right);
    TestSimulateMouseUp(view.win, text, MouseButton::Right);
    TestRunUntilParked(view.app);
    utassert(probe.hasHit && probe.hit.area == InputHitArea::Text &&
             probe.hit.row == 2 && probe.offset == probe.hit.offset);
    utassert(InputCursor(view.input) == probe.offset);
    InputViewFree(&view);
}

struct CustomInputMenuProbe {
    InputState editor;
    bool appended = false;
    Listener selectAll;
    int64_t selectAllId = 0;

    static component::NativeMenu* Build(Ctx*, component::NativeMenu* menu,
                                        void* data) {
        auto* self = static_cast<CustomInputMenuProbe*>(data);
        InputHit hit;
        if (InputContextMenuHit(&self->editor, &hit) &&
            hit.area == InputHitArea::Gutter && hit.hasColumn &&
            hit.column == GutterColumn::LineNumbers) {
            menu->Menu(StrDup(menu->a, fmt("Line %d", hit.row)), 17)
                ->Separator();
        }
        component::DefaultContextMenu(
            menu, InputContextMenuCapabilities::Of(&self->editor));
        int count = len(menu->items);
        if (count >= 2) {
            self->appended = StrEq(menu->items[0].label, "Line 1") &&
                             menu->items[0].id == 17 &&
                             StrEq(menu->items[count - 1].label, "Select All");
            self->selectAll = menu->items[count - 1].onSelect;
            self->selectAllId = menu->items[count - 1].id;
        }
        return nullptr;
    }

    static El* Render(CustomInputMenuProbe* self, Ctx* cx) {
        return Div(cx->a)->SizeFull()->Child(
            component::Editor::New(cx, StrL("context-menu"), &self->editor)
                ->ContextMenu(&Build, self)
                ->IntoEl());
    }
};

// editor.rs a_custom_context_menu_knows_the_line_number_it_was_opened_on.
static void CustomContextMenuCanAppendTheDefaultItems() {
    App* app = TestAppNew();
    auto view = EntityNew<CustomInputMenuProbe>(app);
    auto* probe = view.Get(app);
    MakeCodeEditor(&probe->editor);
    InputSetValue(&probe->editor, StrL("one\ntwo\nthree"));
    Window* win = TestWindowOpen(app, view);
    TestDraw(win);
    Bounds row;
    utassert(InputRangeToBounds(&probe->editor, win, {4, 5}, &row));
    Point at = ContextMenuLineNumberPoint(&probe->editor, win, row.CenterY());
    utassert(at.x >= 0);
    TestSimulateMouseDown(win, at, MouseButton::Right);
    TestSimulateMouseUp(win, at, MouseButton::Right);
    TestRunUntilParked(app);
    utassert(probe->appended && probe->selectAll.IsValid());
    ClickEvent click;
    ListenerCall(app, win, ListenerFill(probe->selectAll, probe->selectAllId),
                 &click);
    utassert(StrEq(InputSelectedValue(&probe->editor), "one\ntwo\nthree"));
    TestAppFree(app);
}

struct CustomSpellingMenuProbe {
    InputState input;
    Listener guess;
    int64_t guessId = 0;
    bool masked = false;
    bool built = false;

    static component::NativeMenu* Build(Ctx* cx, component::NativeMenu* menu,
                                        void* data) {
        auto* self = (CustomSpellingMenuProbe*)data;
        Misspelling misspelling;
        self->built = true;
        self->guess = {};
        if (InputContextMenuMisspelling(&self->input, cx->app, cx->a,
                                        &misspelling)) {
            component::SpellingContextMenu(menu, &misspelling);
            if (len(menu->items) == 4 && StrEq(menu->items[0].label, "world") &&
                StrEq(menu->items[2].label, "Learn Spelling")) {
                self->guess = menu->items[0].onSelect;
                self->guessId = menu->items[0].id;
            }
        }
        return nullptr;
    }

    static El* Render(CustomSpellingMenuProbe* self, Ctx* cx) {
        return Div(cx->a)->SizeFull()->Child(
            component::Input::New(cx, StrL("spelling-menu"), &self->input)
                ->Masked(self->masked)
                ->ContextMenu(&Build, self)
                ->IntoEl());
    }
};

static void CustomContextMenuCanAppendSpellingActions() {
    App* app = TestAppNew();
    auto view = EntityNew<CustomSpellingMenuProbe>(app);
    auto* probe = view.Get(app);
    InputSetValue(&probe->input, StrL("wurld"));
    SpellChecker checker;
    checker.misspelledWords = [](void*, Str text, const App*,
                                 Vec<Selection>* found) {
        if (StrEq(text, "wurld")) VecAppend(*found, Selection{0, len(text)});
    };
    checker.guesses = [](void*, Str, const App*, Arena* arena,
                         ArenaVec<Str>* guesses) {
        guesses->Append(arena, StrL("world"));
    };
    InputSetSpellChecker(&probe->input, checker);
    Window* win = TestWindowOpen(app, view);
    TestDraw(win);
    Bounds range;
    utassert(InputRangeToBounds(&probe->input, win, {1, 2}, &range));
    Point at = {range.CenterX(), range.CenterY()};

    probe->masked = true;
    TestDraw(win);
    TestSimulateMouseDown(win, at, MouseButton::Right);
    TestSimulateMouseUp(win, at, MouseButton::Right);
    TestRunUntilParked(app);
    utassert(probe->built && !probe->guess.IsValid());
    utassert(!InputMisspelledWords(&probe->input, app));

    probe->masked = false;
    TestDraw(win);
    TestSimulateMouseDown(win, at, MouseButton::Right);
    TestSimulateMouseUp(win, at, MouseButton::Right);
    TestRunUntilParked(app);
    utassert(probe->guess.IsValid());
    ClickEvent click;
    ListenerCall(app, win, ListenerFill(probe->guess, probe->guessId), &click);
    utassert(StrEq(InputValue(&probe->input), "world"));
    TestAppFree(app);
}

// state.rs test_set_auto_grow_keeps_rows_fitted: changing the limits
// recounts the rows. A fresh auto_grow starts at min_rows, and the next
// edit used to be the only thing that fitted them.
static void SetAutoGrowKeepsRowsFitted() {
    InputView view = InputViewBuildWith(InputKind::Textarea, nullptr, 720, 400);
    TextareaSetAutoGrow(view.input, 1, 10);
    StrBuilder text;
    for (int i = 1; i <= 8; i++) {
        if (i > 1) {
            text.Append(StrL("\n"));
        }
        text.Append(fmt("line %d", i));
    }
    Str value = text.TakeStr();
    InputSetValue(view.input, value);
    StrFree(value);
    Flush(view);
    TestRunUntilParked(view.app);
    utassert(view.input->mode.rows == 8);

    TextareaSetAutoGrow(view.input, 1, 12);
    TestRunUntilParked(view.app);
    utassert(view.input->mode.rows == 8);

    TextareaSetAutoGrow(view.input, 1, 4);
    TestRunUntilParked(view.app);
    utassert(view.input->mode.rows == 4);
    InputViewFree(&view);
}

// mode.rs update_auto_grow counts the wrapped rows.
static void AutoGrowTextareaFollowsWrappedRowsOnResizeAndEdit() {
    struct Host {
        InputState input;
        float width = 160;
        static El* Render(Host* self, Ctx* cx) {
            return Div(cx->a)
                ->W(self->width)
                ->FlexCol()
                ->Child(
                    component::Textarea::New(cx, StrL("textarea"), &self->input)
                        ->IntoEl());
        }
    };
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<Host>(app);
    Host* host = view.Get(app);
    InputState* s = &host->input;
    s->kind = InputKind::Textarea;
    TextareaSetAutoGrow(s, 1, 6);
    InputDefaultValue(s, StrL("One logical line can grow to several rows."));
    Window* win = TestWindowOpen(app, view, 560, 360);
    auto draw = [&] {
        TestDraw(win);
        TestDraw(win);
    };
    draw();
    int wrapped = InputWrapRowCount(InputDisplayMap(s));
    utassert(wrapped > 1 && wrapped < 6);
    utassert(LayoutModeRows(s->mode) == wrapped);
    float narrow = s->viewH;

    TextareaSetAutoGrow(s, 1, 2);
    draw();
    utassert(LayoutModeRows(s->mode) == 2);
    utassert(s->viewH <= narrow);

    host->width = 500;
    draw();
    utassert(InputWrapRowCount(InputDisplayMap(s)) == 1);
    utassert(LayoutModeRows(s->mode) == 1);
    utassert(s->viewH < narrow);

    host->width = 160;
    draw();
    utassert(LayoutModeRows(s->mode) == 2);
    InputSetValue(s, StrL("Short"));
    draw();
    utassert(LayoutModeRows(s->mode) == 1);
    InputSetValue(s, Str{});
    draw();
    utassert(LayoutModeRows(s->mode) == 1);
    TestAppFree(app);
}

// element.rs auto_grow_textarea_shrinks_in_the_first_wider_frame.
static void AutoGrowTextareaShrinksInTheFirstWiderFrame() {
    struct Host {
        InputState input;
        float width = 96;
        static El* Render(Host* self, Ctx* cx) {
            return Div(cx->a)
                ->W(self->width)
                ->FlexCol()
                ->Child(
                    component::Textarea::New(cx, StrL("textarea"), &self->input)
                        ->IntoEl());
        }
    };
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<Host>(app);
    Host* host = view.Get(app);
    InputState* s = &host->input;
    s->kind = InputKind::Textarea;
    TextareaSetAutoGrow(s, 2, 5);
    InputDefaultValue(s, StrL("One two three four five six seven eight nine "
                              "ten eleven twelve."));
    Window* win = TestWindowOpen(app, view, 800, 360);
    TestDraw(win);
    TestDraw(win);
    utassert(InputWrapRowCount(InputDisplayMap(s)) >= 5);

    // Inspect the very first layout at the new width. A second draw would
    // already have the new row count and hide a stale minimum.
    host->width = 736;
    TestDraw(win);
    utassert(InputWrapRowCount(InputDisplayMap(s)) <= 2);
    // The field is its two minimum rows tall (and its border), and the next
    // frame has nothing to change.
    float first = s->viewH;
    utassert(first >= s->lastLineH * 2 && first < s->lastLineH * 3);
    TestDraw(win);
    utassert(s->viewH == first);
    TestAppFree(app);
}

// element.rs: a new field in an existing window starts at its wrapped height.
static void AutoGrowTextareaStartsAtItsWrappedHeight() {
    struct Host {
        InputState input;
        Bounds below{};
        bool attached = false;

        static El* Render(Host* self, Ctx* cx) {
            El* column = Div(cx->a)->W(240)->FlexCol();
            if (self->attached) {
                column->Child(component::Textarea::New(cx, StrL("new-textarea"),
                                                       &self->input)
                                  ->IntoEl());
            }
            return column->Child(Div(cx->a)->H(12)->BoundsOut(&self->below));
        }
    };

    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<Host>(app);
    Host* host = entity.Get(app);
    Window* win = TestWindowOpen(app, entity, 560, 360);
    TestDraw(win);
    InputState* input = &host->input;
    input->kind = InputKind::Textarea;
    TextareaSetAutoGrow(input, 1, 20);
    InputDefaultValue(input, StrL("5277e49f-ad10-4d1c-9ce1-0123456789ab-"
                                  "5277e49f-ad10-4d1c-9ce1-0123456789ab"));
    host->attached = true;
    AppInvalidate(win);
    TestDraw(win);
    float firstHeight = input->viewH;
    float firstBelow = host->below.y;
    int rows = InputWrapRowCount(InputDisplayMap(input));
    utassert(rows > 1);
    utassert(firstHeight >= rows * input->lastLineH - 0.01f);

    AppInvalidate(win);
    TestDraw(win);
    utassertnear(input->viewH, firstHeight);
    utassertnear(host->below.y, firstBelow);
    TestAppFree(app);
}

// input/base/element.rs auto_grow_textarea_follows_rewrap_at_unchanged_width.
static void AutoGrowTextareaFollowsRewrapAtUnchangedWidth() {
    struct Host {
        InputState input;
        UiSize size = UiSize::Custom(12.f / 0.875f);

        static El* Render(Host* self, Ctx* cx) {
            return Div(cx->a)->W(240)->FlexCol()->Child(
                component::Textarea::New(cx, StrL("textarea"), &self->input)
                    ->WithSize(self->size)
                    ->IntoEl());
        }
    };
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<Host>(app);
    Host* host = entity.Get(app);
    InputState* input = &host->input;
    input->kind = InputKind::Textarea;
    TextareaSetAutoGrow(input, 1, 20);
    InputDefaultValue(input, StrL("5277e49f-ad10-4d1c-9ce1-0123456789ab-"
                                  "5277e49f-ad10-4d1c-9ce1-0123456789ab"));
    Window* win = TestWindowOpen(app, entity, 560, 360);
    TestDraw(win);
    float width = input->wrap.width;
    int rowsBefore = InputWrapRowCount(InputDisplayMap(input));
    float heightBefore = input->viewH;

    host->size = UiSize::Custom(24.f / 0.875f);
    Ctx cx = {app, win, win->frameArena, entity.id};
    Notify(&cx);
    TestRunUntilParked(app);
    int wrapped = InputWrapRowCount(InputDisplayMap(input));
    utassertnear(input->wrap.width, width);
    utassert(wrapped > 4 && wrapped > rowsBefore);
    utassert(input->viewH > heightBefore);
    utassert(input->viewH >= input->lastLineH * wrapped - 0.01f);

    // The named size follows rem. A changed rem scales the actual font
    // without changing the configured size or the text column's width.
    host->size = UiSize::Medium;
    Notify(&cx);
    TestRunUntilParked(app);
    width = input->wrap.width;
    rowsBefore = InputWrapRowCount(InputDisplayMap(input));
    WindowSetRemSize(win, 32);
    TestRunUntilParked(app);
    wrapped = InputWrapRowCount(InputDisplayMap(input));
    utassertnear(input->wrap.width, width);
    utassert(wrapped > rowsBefore);
    utassert(input->viewH >= input->lastLineH * wrapped - 0.01f);
    TestAppFree(app);
}

// element.rs auto_grow_textarea_wraps_a_new_font_in_the_same_frame: an
// auto-growing field has the height for a new font in the frame that draws
// it: no line is left for a later one.
static void AutoGrowTextareaWrapsANewFontInTheSameFrame() {
    struct Host {
        InputState input;
        UiSize size = UiSize::Custom(12.f / 0.875f);

        static El* Render(Host* self, Ctx* cx) {
            return Div(cx->a)->W(240)->FlexCol()->Child(
                component::Textarea::New(cx, StrL("textarea"), &self->input)
                    ->WithSize(self->size)
                    ->IntoEl());
        }
    };
    InputSetWrapBudget(0);
    StrBuilder text;
    for (int i = 0; i < 20; i++) {
        text.Append(StrL("some words to wrap in a narrow field\n"));
    }
    Str value = text.TakeStr();
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<Host>(app);
    Host* host = entity.Get(app);
    InputState* input = &host->input;
    input->kind = InputKind::Textarea;
    TextareaSetAutoGrow(input, 1, 500);
    InputDefaultValue(input, value);
    StrFree(value);
    Window* win = TestWindowOpen(app, entity, 560, 360);
    int previous = 0;
    const float sizes[] = {12.f, 24.f, 16.f};
    for (float fontSize : sizes) {
        host->size = UiSize::Custom(fontSize / 0.875f);
        Ctx cx = {app, win, win->frameArena, entity.id};
        Notify(&cx);
        TestRunUntilParked(app);
        TestDraw(win);
        utassert(!InputHasStaleWrapLines(input));
        int rows = InputWrapRowCount(InputDisplayMap(input));
        utassert(rows != previous);
        previous = rows;
    }
    InputSetWrapBudget(0.004);
    TestAppFree(app);
}

// state.rs replace_text_in_range updates the TextWrapper, so the frame after a
// keystroke already has the wrapped rows; it never drops to the logical line
// count and grows back.
static void AutoGrowTextareaKeepsWrappedRowsInTheFrameAfterAnEdit() {
    struct Host {
        InputState input;
        bool track = false;
        int fewestRows = 0;
        static El* Render(Host* self, Ctx* cx) {
            El* textarea =
                component::Textarea::New(cx, StrL("textarea"), &self->input)
                    ->IntoEl();
            int laidOut = LayoutModeRows(self->input.mode);
            if (self->track && laidOut < self->fewestRows) {
                self->fewestRows = laidOut;
            }
            return Div(cx->a)->W(160)->FlexCol()->Child(textarea);
        }
    };
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<Host>(app);
    Host* host = view.Get(app);
    InputState* s = &host->input;
    s->kind = InputKind::Textarea;
    TextareaSetAutoGrow(s, 1, 6);
    InputDefaultValue(s, StrL("One logical line can grow to several rows."));
    Window* win = TestWindowOpen(app, view, 560, 360);
    TestDraw(win);
    TestDraw(win);
    int wrapped = LayoutModeRows(s->mode);
    utassert(wrapped > 1);
    InputFocus(s, app, win);
    InputSetSelectedRange(s, app, win, len(InputValue(s)), len(InputValue(s)));
    TestDraw(win);
    host->track = true;
    host->fewestRows = wrapped;
    TestSimulateInput(win, StrL("xy"));
    TestDraw(win);
    utassert(host->fewestRows == wrapped);
    utassert(LayoutModeRows(s->mode) >= wrapped);

    // One paste that wraps past max_rows grows to the cap and shows the caret.
    InputInsert(s, app, win,
                StrL(" A pasted sentence wraps over more rows "
                     "than the field is allowed to grow to."));
    TestDraw(win);
    TestDraw(win);
    utassert(LayoutModeRows(s->mode) == 6);
    utassert(host->fewestRows == wrapped);
    utassert(s->contentH > s->viewH);
    utassertnear((float)s->scrollY, (float)s->contentH - s->viewH);

    // At the cap the height stays, so only the edit itself can follow the
    // caret.
    double before = s->contentH;
    InputInsert(s, app, win, StrL(" And a second paste adds several more."));
    TestDraw(win);
    TestDraw(win);
    utassert(s->contentH > before);
    utassertnear((float)s->scrollY, (float)s->contentH - s->viewH);
    TestAppFree(app);
}

// element.rs ceil_to_device_pixel and fit_content_height.
static void TextareaDevicePixelHeights() {
    utassertnear(InputCeilToDevicePixel(20, 96), 20);
    float rounded = InputCeilToDevicePixel(20, 160);
    utassert(rounded >= 20);
    utassertnear(roundf(rounded * 160.f / 96.f), 34);
    utassertnear(InputFitContentHeight(20, 19.8f, 160), 19.8f);
    utassert(InputFitContentHeight(60, 59.999996f, 115.2f) == 59.999996f);
    utassertnear(InputFitContentHeight(21, 19.8f, 160), 21);
    utassertnear(InputFitContentHeight(80, 60, 115.2f), 80);
    utassertnear(InputFitContentHeight(10, 60, 96), 60);
}

static void AutoGrowTextareaScrollsOnlyPastItsCapAtFractionalScale() {
    struct Host {
        InputState input;
        static El* Render(Host* self, Ctx* cx) {
            return Div(cx->a)->W(240)->FlexCol()->Child(
                component::Textarea::New(cx, StrL("textarea"), &self->input)
                    ->IntoEl());
        }
    };
    struct Case {
        const char* text;
        int cap;
        int visibleRows;
        float scale;
        bool overflows;
    };
    const Case cases[] = {
        {"", 8, 1, 5.f / 3.f, false},
        {"a\nb\nc", 8, 3, 1.2f, false},
        {"1\n2\n3", 3, 3, 5.f / 3.f, false},
        {"1\n2\n3\n4", 3, 3, 5.f / 3.f, true},
    };
    for (const Case& test : cases) {
        App* app = TestAppNew();
        component::Init(app);
        auto view = EntityNew<Host>(app);
        InputState* input = &view.Get(app)->input;
        input->kind = InputKind::Textarea;
        TextareaSetAutoGrow(input, 1, test.cap);
        InputSetValue(input, Str(test.text));
        Window* win = TestWindowOpen(app, view, 320, 240, test.scale);
        TestDraw(win);
        float rowsHeight = input->lastLineH * (float)test.visibleRows;
        utassert(input->viewH >= rowsHeight - 0.01f);
        utassert(input->viewH < rowsHeight + input->lastLineH);
        utassert((input->contentH > input->viewH) == test.overflows);
        TestAppFree(app);
    }
}

// line_and_position_for_offset's y plus the scroll offset: where the visual
// row holding `offset` starts inside the field — the visual rows of the
// lines above it, then the row of its own line the wrap map puts it on.
static float VisibleRowTopA(const InputView& v, int offset) {
    const InputState* s = v.input;
    float lh = s->lastLineH;
    Str text = InputValue(s);
    int row = RopeOffsetToPoint(text, offset).row;
    float y = 0;
    for (int i = 0; i < row; i++) {
        y += (float)InputWrapRows(s, i, nullptr, nullptr) * lh;
    }
    const int* starts = nullptr;
    int rows = InputWrapRows(s, row, &starts, nullptr);
    int local = offset - RopeLineStartOffset(text, row);
    int k = rows - 1;
    while (k > 0 && starts[k] > local) {
        k--;
    }
    if (s->cursorLineEndAffinity && k > 0 && starts[k] == local) {
        k--;
    }
    y += (float)k * lh;
    return (float)(y - s->scrollY);
}

// state.rs test_edit_reveals_far_offscreen_caret: editing at a caret that sits
// far outside the viewport must reveal it in one frame.
static void EditRevealsFarOffscreenCaret() {
    InputView view = InputViewBuildWith(
        InputKind::Textarea,
        [](InputState* s, App*) {
            s->mode.kind = LayoutModeKind::AutoGrow;
            s->mode.rows = 1;
            s->mode.minRows = 1;
            s->mode.maxRows = 6;
        },
        720, 400);
    StrBuilder text;
    for (int i = 1; i <= 100; i++) {
        if (i > 1) {
            text.Append(StrL("\n"));
        }
        text.Append(fmt("line %d", i));
    }
    Str value = text.TakeStr();
    InputSetValue(view.input, value);
    StrFree(value);
    int end = len(InputValue(view.input));
    InputSetSelectedRange(view.input, view.app, view.win, end, end);
    Flush(view);
    TestRunUntilParked(view.app);

    // The user scrolled back to the top to read the pasted text.
    view.input->scrollY = 0;
    Flush(view);
    TestRunUntilParked(view.app);

    ViewTypeText(view, "X");
    Flush(view);
    TestRunUntilParked(view.app);

    utassert(StrEndsWith(InputValue(view.input), StrL("line 100X")));
    float top = VisibleRowTopA(view, InputCursor(view.input));
    float h = view.input->lastLineH;
    // "caret top outside viewport height"
    utassert(top >= 0 && top + h <= view.input->inputBounds.h);
    InputViewFree(&view);
}

// state.rs test_scroll_to_eob_does_not_overshoot_safe_range: scroll_to at
// end-of-buffer must stay within the safe scroll range, so the painted frame
// matches what is persisted. Rust inspects the deferred offset before the
// next paint consumes it; the port applies the offset at once, so the
// offset itself is what is checked.
static void ScrollToEobDoesNotOvershootSafeRange() {
    InputView view = InputViewNew();
    // JetBrains-style: 1 trailing empty row + 1-line cursor surrounding.
    view.input->scrollBeyondLastLine = 1;
    view.input->cursorSurroundingLines = 1;
    StrBuilder text;
    for (int i = 1; i <= 50; i++) {
        if (i > 1) {
            text.Append(StrL("\n"));
        }
        text.Append(fmt("line %d", i));
    }
    Str value = text.TakeStr();
    InputSetValue(view.input, value);
    StrFree(value);
    Flush(view);
    TestRunUntilParked(view.app);

    // "scroll_size not populated by initial paint"
    utassert(view.input->contentH > 0);
    // "input_bounds not populated by initial paint"
    utassert(view.input->inputBounds.h > 0);

    // The same code path as a Down keystroke at the end of the buffer.
    int end = len(InputValue(view.input));
    InputMoveTo(view.input, view.app, view.win, end);
    InputScrollToOffset(view.input, end, InputMoveDir::Down);
    float safeMax = (float)(view.input->contentH - view.input->inputBounds.h);
    if (safeMax < 0) {
        safeMax = 0;
    }
    // "paint would jitter (Bug C regression)"
    utassert(view.input->scrollY <= safeMax);
    Flush(view);
    InputViewFree(&view);
}

// visible_row_range(): the rows the viewport shows, end exclusive.
static void VisibleRowsA(const InputState* s, int* start, int* end) {
    float lh = s->lastLineH > 0 ? s->lastLineH : 1;
    *start = (int)(s->scrollY / lh);
    *end = (int)ceil((s->scrollY + s->inputBounds.h) / lh);
}

// state.rs assert_search_reveals_with_padding_after_manual_scroll.
static void AssertSearchRevealsWithPaddingAfterManualScrollA(bool previous) {
    InputView view = InputViewNew();
    StrBuilder text;
    for (int row = 0; row < 160; row++) {
        if (row > 0) {
            text.Append(StrL("\n"));
        }
        if (row == 20 || row == 60 || row == 100) {
            text.Append(fmt("match on row %d", row));
        } else {
            text.Append(fmt("line %d", row));
        }
    }
    Str value = text.TakeStr();
    // The second "match".
    int start = StrFind(value, StrL("match on row 60"));
    view.input->cursorSurroundingLines = 3;
    InputSetValue(view.input, value);
    StrFree(value);
    InputSetSearchQuery(view.input, view.app, view.win, StrL("match"), true);
    if (previous) {
        Selection skip = {};
        SearchMatcherNext(&view.input->search.matcher, &skip);
        SearchMatcherNext(&view.input->search.matcher, &skip);
    }
    Flush(view);
    TestRunUntilParked(view.app);

    float lh = view.input->lastLineH;
    view.input->scrollY = previous ? 0 : lh * 80;
    Flush(view);
    TestRunUntilParked(view.app);
    int first = 0;
    int last = 0;
    VisibleRowsA(view.input, &first, &last);
    if (previous) {
        // "target must be below the viewport"
        utassert(last <= 60);
    } else {
        // "target must be above the viewport"
        utassert(first > 60);
    }

    Selection range = {};
    bool found = previous
                     ? InputSearchPrev(view.input, view.app, view.win, &range)
                     : InputSearchNext(view.input, view.app, view.win, &range);
    utassert(found && range.start == start && range.end == start + 5);
    utassert(base::StrEq(
        SearchMatcherLabel(GetTempArena(), &view.input->search.matcher),
        "2/3"));
    Flush(view);
    TestRunUntilParked(view.app);

    VisibleRowsA(view.input, &first, &last);
    utassert(first <= 60 && 60 < last);
    lh = view.input->lastLineH;
    float targetY = (float)(lh * 60 - view.input->scrollY);
    // Three lines of edge clearance include the matched line itself.
    utassert(targetY >= lh * 2 - 0.1f);
    // "search must preserve the configured surrounding-line padding"
    utassert(targetY + lh * 3 <= view.input->inputBounds.h + 0.1f);
    InputViewFree(&view);
}

// state.rs test_next_search_match_reveals_with_padding_after_manual_scroll.
static void NextSearchMatchRevealsWithPaddingAfterManualScroll() {
    AssertSearchRevealsWithPaddingAfterManualScrollA(false);
}

// state.rs
// test_previous_search_match_reveals_with_padding_after_manual_scroll.
static void PreviousSearchMatchRevealsWithPaddingAfterManualScroll() {
    AssertSearchRevealsWithPaddingAfterManualScrollA(true);
}

// state.rs test_set_search_query_highlights_without_the_panel.
static void SetSearchQueryHighlightsWithoutThePanel() {
    InputView view = InputViewBuildEditor(
        [](InputState* s, App*) { s->searchable = false; });
    InputSetValue(view.input, StrL("foo bar foo"));
    InputSetSearchQuery(view.input, view.app, view.win, StrL("foo"), true);
    Flush(view);
    TestRunUntilParked(view.app);
    utassert(SearchSessionIsActive(&view.input->search));
    utassert(!view.input->search.open);
    utassert(SearchMatcherLen(&view.input->search.matcher) == 2);
    InputCloseSearch(view.input, view.app, view.win);
    Flush(view);
    utassert(!SearchSessionIsActive(&view.input->search));
    InputViewFree(&view);
}

// state.rs test_closed_search_resyncs_matches_after_edits: a closed search
// skips rescanning on edits, so every path that reads the matches again must
// see the edited text, not the text at close.
static void ClosedSearchResyncsMatchesAfterEditsInAWindow() {
    InputView view = InputViewBuildEditor(
        [](InputState* s, App*) { s->searchable = false; });
    InputSetValue(view.input, StrL("foo bar foo"));
    InputSetSearchQuery(view.input, view.app, view.win, StrL("foo"), true);
    InputCloseSearch(view.input, view.app, view.win);

    InputSetValue(view.input, StrL("bar foo"));
    Selection next = {};
    utassert(InputSearchNext(view.input, view.app, view.win, &next));
    utassert(next.start == 4 && next.end == 7);

    InputSetValue(view.input, StrL("foo foo foo"));
    InputSetSearchQuery(view.input, view.app, view.win, StrL("foo"), true);
    utassert(SearchMatcherLen(&view.input->search.matcher) == 3);
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_search_reveals_offscreen_wrapped_match.
static void SearchRevealsOffscreenWrappedMatch() {
    InputView view = InputViewNew();
    StrBuilder text;
    text.Append(StrL("match\n"));
    for (int i = 0; i < 80; i++) {
        text.Append(StrL("line\n"));
    }
    text.Append(StrL("\n"));
    for (int i = 0; i < 500; i++) {
        text.Append(StrL("wrapped text "));
    }
    text.Append(StrL("match\n"));
    for (int i = 0; i < 80; i++) {
        text.Append(StrL("line\n"));
    }
    Str value = text.TakeStr();
    view.input->cursorSurroundingLines = 3;
    InputSetValue(view.input, value);
    StrFree(value);
    InputSetSearchQuery(view.input, view.app, view.win, StrL("match"), true);
    Flush(view);
    TestRunUntilParked(view.app);
    Selection range = {};
    utassert(InputSearchNext(view.input, view.app, view.win, &range));
    Flush(view);
    TestRunUntilParked(view.app);
    const SearchMatcher& m = view.input->search.matcher;
    utassert(len(m.ranges) > 1 && range.end == m.ranges[1].end);
    float lh = view.input->lastLineH;
    float y = VisibleRowTopA(view, range.end);
    utassert(y >= lh * 2 - 0.1f);
    // "wrapped match must retain surrounding display rows"
    utassert(y + lh * 3 <= view.input->inputBounds.h + 0.1f);
    InputViewFree(&view);
}

static double BoundaryStepA(double value, StepAction action, App*, int64_t) {
    bool below = action == StepAction::Increment ? value < 1.0 : value <= 1.0;
    return below ? 0.1 : 0.5;
}

// state.rs test_number_step: the step can differ by direction at a boundary:
// at 1.0 it is 0.1 going down and 0.5 going up.
static void NumberStepInAWindow() {
    InputView view = InputViewBuild();
    utassert(NumberStep::Fixed(5.)
                 .Value(123., StepAction::Increment, view.app) == 5.);
    NumberStep step = NumberStep::ByValue(&BoundaryStepA);
    utassert(step.Value(0.5, StepAction::Increment, view.app) == 0.1);
    utassert(step.Value(1.0, StepAction::Increment, view.app) == 0.5);
    utassert(step.Value(1.0, StepAction::Decrement, view.app) == 0.1);
    utassert(step.Value(2.0, StepAction::Decrement, view.app) == 0.5);
    InputViewFree(&view);
}

// state.rs test_number_input_normalization: full-width digits and the
// ideographic full stop are normalized, and the cursor is at the end in
// normalized bytes, not the original 12.
static void NumberInputNormalization() {
    InputView view = InputViewBuild([](InputState* s, App*) {
        InputSetMaskPattern(s, MaskPatternNumber(0));
    });
    ViewTypeText(view, "12。5");
    Flush(view);
    TestRunUntilParked(view.app);
    utassert(ViewValueIs(view, "12.5"));
    utassert(ViewRangeIs(view, 4, 4));

    // Non-numeric input is rejected.
    ViewTypeText(view, "abc");
    Flush(view);
    TestRunUntilParked(view.app);
    utassert(ViewValueIs(view, "12.5"));

    // A bare leading dot is kept as-is (normalized from the ideographic full
    // stop), not completed to "0.", so it stays editable.
    Selection all = {0, len(InputValue(view.input))};
    InputReplaceTextInRange(view.input, view.app, view.win, &all, StrL("。"));
    Flush(view);
    TestRunUntilParked(view.app);
    utassert(ViewValueIs(view, "."));
    utassert(ViewRangeIs(view, 1, 1));
    InputViewFree(&view);
}

// state.rs test_number_input_normalization_with_separator.
static void NumberInputNormalizationWithSeparator() {
    InputView view = InputViewBuild([](InputState* s, App*) {
        MaskPattern p = MaskPatternNumber(',');
        p.fraction = 2;
        InputSetMaskPattern(s, p);
    });
    ViewTypeText(view, "1234");
    Flush(view);
    TestRunUntilParked(view.app);
    utassert(ViewValueIs(view, "1,234"));
    utassert(base::StrEq(InputUnmaskValue(GetTempArena(), view.input), "1234"));
    InputViewFree(&view);
}

// state.rs test_number_input_fraction_limit_without_separator.
static void NumberInputFractionLimitWithoutSeparator() {
    InputView view = InputViewBuild([](InputState* s, App*) {
        MaskPattern p = MaskPatternNumber(0);
        p.fraction = 2;
        InputSetMaskPattern(s, p);
    });
    ViewTypeText(view, "1234.5678");
    Flush(view);
    TestRunUntilParked(view.app);
    utassert(ViewValueIs(view, "1234.56"));
    InputViewFree(&view);
}

// state.rs test_number_input_clamp_on_blur: out-of-range values are allowed
// while typing and clamped on blur. Rust calls clamp_number_value, which is
// the half of on_blur that clamps; the port clamps inside InputBlur.
static void NumberInputClampOnBlur() {
    InputView view = InputViewBuild([](InputState* s, App*) {
        InputSetMaskPattern(s, MaskPatternNumber(0));
        s->numberHasMin = true;
        s->numberMin = 10;
        s->numberHasMax = true;
        s->numberMax = 100;
    });
    ViewTypeText(view, "1000");
    utassert(ViewValueIs(view, "1000"));
    InputBlur(view.input, view.app, view.win);
    utassert(ViewValueIs(view, "100"));

    Selection all = {0, len(InputValue(view.input))};
    InputReplaceTextInRange(view.input, view.app, view.win, &all, StrL("1"));
    utassert(ViewValueIs(view, "1"));
    InputBlur(view.input, view.app, view.win);
    utassert(ViewValueIs(view, "10"));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_number_input_cursor_counts_digits_across_separators.
static void NumberInputCursorCountsDigitsAcrossSeparators() {
    const struct {
        uint32_t separator;
        Str initial;
        Selection utf16;
        Str replacement;
        Str expected;
        int cursor;
    } cases[] = {
        {0x2019, StrL("1’234’567"), {2, 3}, {}, StrL("134’567"), 1},
        {0x2019, StrL("1’234’567"), {2, 4}, StrL("9"), StrL("194’567"), 2},
        {0x2019, StrL("1’234’567"), {3, 4}, {}, StrL("124’567"), 2},
        {0xA0, StrL("1 234 567"), {2, 4}, {}, StrL("14 567"), 1},
        {0xA0, StrL("1 234 567"), {3, 5}, StrL("9"), StrL("129 567"), 3},
        {',', StrL("1,234,567"), {2, 3}, {}, StrL("134,567"), 1},
        {',', StrL("234"), {0, 0}, StrL("9"), StrL("9,234"), 1},
    };
    InputView view = InputViewBuild();
    InputState* input = view.input;
    for (const auto& test : cases) {
        InputSetMaskPattern(input, MaskPatternNumber(test.separator));
        InputSetValue(input, test.initial);
        utassert(StrEq(InputValue(input), test.initial));
        InputSetSelectedTextRangeUtf16(input, view.app, view.win,
                                       test.utf16.start, test.utf16.end);
        utassert(InputReplaceTextInRange(input, view.app, view.win, nullptr,
                                         test.replacement));
        utassert(StrEq(InputValue(input), test.expected));
        utassert(ViewRangeIs(view, test.cursor, test.cursor));
        utassert(Utf8IsCharBoundary(InputValue(input), InputCursor(input)));
    }

    InputSetMaskPattern(input, MaskPatternNumber(','));
    InputSetValue(input, StrL("1,234"));
    InputSetSelectedRange(input, view.app, view.win, 2, 2);
    ViewAct(view, InputAction::Backspace);
    utassert(ViewValueIs(view, "1,234"));
    utassert(ViewRangeIs(view, 1, 1));
    ViewAct(view, InputAction::Backspace);
    utassert(ViewValueIs(view, "234"));
    utassert(ViewRangeIs(view, 0, 0));
    InputViewFree(&view);
}

// state.rs test_number_input_undo_with_mask: when the mask changes the text
// (regrouping separators), a whole-document change is recorded, so undo and
// redo restore it.
static void NumberInputUndoWithMask() {
    InputView view = InputViewBuild([](InputState* s, App*) {
        InputSetMaskPattern(s, MaskPatternNumber(','));
    });
    ViewTypeText(view, "1234");
    utassert(ViewValueIs(view, "1,234"));
    ViewTypeText(view, "5");
    utassert(ViewValueIs(view, "12,345"));

    // Each whole-document mask rewrite is an atomic undo step.
    ViewAct(view, InputAction::Undo);
    utassert(ViewValueIs(view, "1,234"));
    ViewAct(view, InputAction::Undo);
    utassert(ViewValueIs(view, ""));
    ViewAct(view, InputAction::Redo);
    utassert(ViewValueIs(view, "1,234"));
    ViewAct(view, InputAction::Redo);
    utassert(ViewValueIs(view, "12,345"));
    Flush(view);
    InputViewFree(&view);
}

// completions.rs: the menu's hit id is PathClick("completion-menu") with
// no named ancestor, which is IdFold of that name alone.
static int FoldClickId(const char* name) {
    uint32_t h = 2166136261u;
    h ^= (uint8_t)'/';
    h *= 16777619u;
    for (const char* p = name; *p; p++) {
        h ^= (uint8_t)*p;
        h *= 16777619u;
    }
    int id = (int)(h & 0x3fffffff);
    return id ? id : 1;
}

static Bounds MenuHitBounds(Window* win, const char* name) {
    if (!win) return {};
    int id = FoldClickId(name);
    for (int i = len(win->paint.hits) - 1; i >= 0; i--) {
        if (win->paint.hits[i].id == id) return win->paint.hits[i].bounds;
    }
    return {};
}

static bool NearPx(float a, float b) {
    float d = a - b;
    if (d < 0) d = -d;
    return d < 2.f;
}

// The styled editor, so the completion menu is in the tree. Render records
// the caret it can see, which is the previous frame's.
struct CompletionAnchorPanel {
    InputState input;
    float editorH = 280;
    float editorW = 0;
    bool dockedToBottom = false;
    bool dockedToRight = false;
    float renderCaretX = 0;
    float renderCaretY = 0;

    static El* Render(CompletionAnchorPanel* self, Ctx* cx) {
        self->renderCaretX = self->input.caretWinX;
        self->renderCaretY = self->input.caretWinY;
        El* root = Div(cx->a)->SizeFull();
        if (self->dockedToBottom || self->dockedToRight) root->FlexCol();
        if (self->dockedToBottom) root->JustifyEnd();
        if (self->dockedToRight) root->ItemsEnd();
        El* editor = component::Editor::New(cx, StrL("editor"), &self->input)
                         ->Searchable(false)
                         ->H(self->editorH)
                         ->IntoEl();
        if (self->editorW > 0) editor->W(self->editorW);
        return root->Child(editor);
    }
};

struct AnchorSession {
    App* app = nullptr;
    Window* win = nullptr;
    Entity<CompletionAnchorPanel> panel = {};
    CompletionAnchorPanel* p = nullptr;
};

static AnchorSession OpenAnchorEditor(float w, float h, float editorH,
                                      bool dockedToBottom = false,
                                      bool dockedToRight = false,
                                      float editorW = 0) {
    AnchorSession s;
    s.app = TestAppNew();
    if (!s.app) return s;
    s.panel = EntityNew<CompletionAnchorPanel>(s.app);
    s.p = s.panel.Get(s.app);
    MakeCodeEditor(&s.p->input);
    s.p->editorH = editorH;
    s.p->dockedToBottom = dockedToBottom;
    s.p->dockedToRight = dockedToRight;
    s.p->editorW = editorW;
    s.win = TestWindowOpen(s.app, s.panel, w, h);
    return s;
}

static void ShowOneCompletion(AnchorSession* s) {
    CompletionItem item;
    item.label = StrL("print");
    InputPresentCompletionItems(&s->p->input, 0, StrL(""), &item, 1);
}

// completions.rs completion_popup_follows_caret_on_first_frame.
static void CompletionPopupFollowsCaretOnFirstFrame() {
    AnchorSession s = OpenAnchorEditor(800, 360, 280);
    InputSetValue(&s.p->input, StrL("hello"));
    InputSetSelectedRange(&s.p->input, s.app, s.win, 0, 0);
    InputFocus(&s.p->input, s.app, s.win);
    ShowOneCompletion(&s);
    TestFlushEffects(s.app);
    TestRunUntilParked(s.app);
    utassert(s.p->input.caretWinX > 0);
    utassert(s.p->input.completion.open);

    InputPerform(&s.p->input, s.app, s.win, InputAction::MoveRight, false);
    TestDraw(s.win);

    Bounds menu = MenuHitBounds(s.win, "completion-menu");
    utassert(menu.w > 0);
    // The caret moved in this frame, and render still saw the old one.
    utassert(!NearPx(s.p->input.caretWinX, s.p->renderCaretX));
    utassert(NearPx(menu.x, s.p->input.caretWinX - 4.f));
    utassert(NearPx(menu.y, s.p->input.caretWinY + 4.f));
    // Not the anchor render would have used.
    utassert(!NearPx(menu.x, s.p->renderCaretX - 4.f));
    utassert(NearPx(menu.y, s.p->renderCaretY + 4.f));
    utassert(s.p->input.completion.open);
    TestAppFree(s.app);
}

// completions.rs ordinary_input_schedules_no_followup_frame.
static void OrdinaryInputSchedulesNoFollowupFrame() {
    InputView view = InputViewBuildWith(InputKind::Input, nullptr, 400, 80);
    InputFocus(view.input, view.app, view.win);
    ViewTypeText(view, "hello");
    TestRunUntilParked(view.app);
    // A moved caret is reported to the platform's IME on the next frame.
    // Run those reports, then draw a frame in which nothing moves.
    TestSimulateNextFrame(view.win);
    view.win->animFrame = false;
    TestDraw(view.win);
    utassert(TestSimulateNextFrame(view.win) == 0);
    utassert(!view.win->animFrame);
    InputViewFree(&view);
}

// completions.rs
// completion_popup_anchors_to_wrapped_and_scrolled_caret_on_first_frame.
static void CompletionPopupAnchorsToWrappedAndScrolledCaret() {
    struct Case {
        bool newlines;
    };
    Case cases[2] = {{false}, {true}};
    for (int c = 0; c < 2; c++) {
        AnchorSession s = OpenAnchorEditor(260, 220, 140);
        StrBuilder text;
        if (!cases[c].newlines) {
            for (int i = 0; i < 240; i++) text.Append(StrL("p"));
        } else {
            for (int i = 0; i < 40; i++) text.Append(StrL("p\n"));
            text.Append(StrL("p"));
        }
        Str value = Str(text.els, len(text));
        InputSetValue(&s.p->input, value);
        int n = len(value);
        InputFocus(&s.p->input, s.app, s.win);
        // The first frame is what fills viewH and contentH. set_selected_range
        // scrolls against those, and a call before they exist leaves scrollY
        // at 0 — the newline case never reached the caret's row.
        TestFlushEffects(s.app);
        TestRunUntilParked(s.app);
        InputSetSelectedRange(&s.p->input, s.app, s.win, n, n);
        ShowOneCompletion(&s);
        TestFlushEffects(s.app);
        TestRunUntilParked(s.app);
        utassert(s.p->input.caretWinY >
                 s.p->input.inputBounds.y + s.p->input.lastLineH);
        if (cases[c].newlines) {
            utassert(s.p->input.scrollY > 0);
        }

        InputPerform(&s.p->input, s.app, s.win, InputAction::MoveLeft, false);
        TestDraw(s.win);
        Bounds menu = MenuHitBounds(s.win, "completion-menu");
        utassert(menu.w > 0);
        utassert(NearPx(menu.x, s.p->input.caretWinX - 4.f));
        utassert(NearPx(menu.y, s.p->input.caretWinY + 4.f));
        utassert(!NearPx(s.p->input.caretWinX, s.p->renderCaretX) ||
                 !NearPx(s.p->input.caretWinY, s.p->renderCaretY));
        TestAppFree(s.app);
    }
}

// completions.rs: completion and code action menus flip above a low caret.
static void CaretMenusFlipWhenTheyDoNotFitBelow() {
    const bool menuKinds[] = {true, false};
    for (bool completion : menuKinds) {
        AnchorSession s = OpenAnchorEditor(640, 360, 60, true);
        InputSetValue(&s.p->input, StrL("hello"));
        InputFocus(&s.p->input, s.app, s.win);
        if (completion) {
            CompletionItem items[4];
            for (auto& item : items) item.label = StrL("Completion item");
            InputPresentCompletionItems(&s.p->input, 0, StrL(""), items,
                                        dimofi(items));
        } else {
            CodeActionItem items[4];
            for (auto& item : items) item.title = StrL("Code action");
            InputPresentCodeActions(&s.p->input, items, dimofi(items));
        }
        TestDraw(s.win);
        Bounds popup = MenuHitBounds(
            s.win, completion ? "completion-menu" : "code-action-menu");
        float caretBottom = s.p->input.caretWinY;
        float caretTop = caretBottom - s.p->input.lastLineH;
        utassert(popup.w > 0 && popup.h > 0);
        utassert(caretBottom + 4.f + popup.h > 360.f);
        utassert(popup.y >= 0 && NearPx(popup.Bottom(), caretTop - 4.f));
        utassert(NearPx(popup.x, s.p->input.caretWinX - 4.f));
        TestAppFree(s.app);
    }
}

// completions.rs completion_popup_shifts_left_when_it_does_not_fit_right.
static void CompletionPopupShiftsLeftWhenItDoesNotFitRight() {
    AnchorSession s = OpenAnchorEditor(800, 480, 280, false, true, 60);
    InputSetValue(&s.p->input, StrL("p"));
    InputSetSelectedRange(&s.p->input, s.app, s.win, 1, 1);
    InputFocus(&s.p->input, s.app, s.win);
    ShowOneCompletion(&s);
    TestFlushEffects(s.app);
    TestRunUntilParked(s.app);
    TestDraw(s.win);
    Bounds menu = MenuHitBounds(s.win, "completion-menu");
    utassert(menu.w > 0);
    utassert(menu.Right() <= 800.f);
    utassert(menu.x >= 0);
    utassert(menu.x < s.p->input.caretWinX - 4.f);
    // The unshifted anchor would have crossed the right edge.
    utassert(s.p->input.caretWinX - 4.f + menu.w > 800.f);
    TestAppFree(s.app);
}

// completions.rs clicking_beside_code_action_menu_dismisses_it.
static void ClickingBesideCodeActionMenuDismissesIt() {
    AnchorSession s = OpenAnchorEditor(640, 360, 280);
    InputSetValue(&s.p->input, StrL("hello"));
    InputFocus(&s.p->input, s.app, s.win);
    CodeActionItem item;
    item.title = StrL("First action");
    InputPresentCodeActions(&s.p->input, &item, 1);
    TestFlushEffects(s.app);
    TestRunUntilParked(s.app);
    Bounds popup = MenuHitBounds(s.win, "code-action-menu");
    utassert(popup.w > 0);
    Point outside = {popup.Right() + 24.f, popup.y + popup.h * 0.5f};
    utassert(outside.x < 640.f);
    TestSimulateClick(s.win, outside);
    utassert(!s.p->input.codeActions.open);
    utassert(MenuHitBounds(s.win, "code-action-menu").w == 0);
    TestAppFree(s.app);
}

static void RunWindowTestsA() {
    EditRevealsFarOffscreenCaret();
    ScrollToEobDoesNotOvershootSafeRange();
    NextSearchMatchRevealsWithPaddingAfterManualScroll();
    PreviousSearchMatchRevealsWithPaddingAfterManualScroll();
    SetSearchQueryHighlightsWithoutThePanel();
    ClosedSearchResyncsMatchesAfterEditsInAWindow();
    SearchRevealsOffscreenWrappedMatch();
    NumberStepInAWindow();
    NumberInputNormalization();
    NumberInputNormalizationWithSeparator();
    NumberInputFractionLimitWithoutSeparator();
    NumberInputClampOnBlur();
    NumberInputCursorCountsDigitsAcrossSeparators();
    NumberInputUndoWithMask();
    CursorLayoutConsumerUpdatesAfterSelection();
    CompletionPopupFollowsCaretOnFirstFrame();
    CaretMenusFlipWhenTheyDoNotFitBelow();
    CompletionPopupShiftsLeftWhenItDoesNotFitRight();
    OrdinaryInputSchedulesNoFollowupFrame();
    CompletionPopupAnchorsToWrappedAndScrolledCaret();
    ClickingBesideCodeActionMenuDismissesIt();
    InlineTokenEditHistoryAndValidation();
    InlineTokenTextareaImeAndModes();
    ScrollingPastTheEndOfATextareaDoesNotScrollThePage();
    ScrollingOverATextareaWhoseTextFitsScrollsThePage();
    ScrollingVerticallyOverASingleLineInputScrollsThePage();
    NoopScrollNotifiesDiagnosticDismissal();
    InputScrollOffsetNotifiesOnlyOnChange();
    SetLineNumberNotifiesOnlyOnChange();
    VerticalScrollOffsetIsClampedToCurrentViewport();
    SetScrollOffsetPastTheEndIsClamped();
    SetScrollOffsetPastTheEndIsClampedInACodeEditor();
}

// ─── state.rs window tests, part B ──────────────────────────────────────
//
// From test_undo_manager_coalesces_adjacent_typing_transactions
// up to test_unfold_at, in the order mod tests has them.
// Each port keeps the Rust test's name in the comment above it.
//

// `state.undo(&Undo, window, cx)` / `state.redo(&Redo, window, cx)`.
static void UndoB(const InputView& v) {
    ViewAct(v, InputAction::Undo);
}

static void RedoB(const InputView& v) {
    ViewAct(v, InputAction::Redo);
}

// `state.enter(&Enter { secondary: false, shift: false }, window, cx)`.
static void EnterB(const InputView& v) {
    ViewAct(v, InputAction::Enter, false);
}

static void SetSelectedRangeB(const InputView& v, int start, int end) {
    InputSetSelectedRange(v.input, v.app, v.win, start, end);
}

// state.rs test_undo_manager_coalesces_adjacent_typing_transactions.
static void UndoManagerCoalescesAdjacentTypingTransactions() {
    InputView view = InputViewBuild();
    ViewTypeText(view, "a");
    ViewTypeText(view, "b");
    utassert(ViewValueIs(view, "ab"));

    UndoB(view);
    utassert(ViewValueIs(view, ""));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_undo_manager_group_interval_splits_typing.
static void ZeroUndoGroupIntervalSplitsTyping() {
    InputView view = InputViewBuild();
    InputSetUndoGroupInterval(view.input, 0);
    ViewTypeText(view, "a");
    ViewTypeText(view, "b");
    utassert(ViewValueIs(view, "ab"));
    UndoB(view);
    utassert(ViewValueIs(view, "a"));
    UndoB(view);
    utassert(ViewValueIs(view, ""));
    InputViewFree(&view);
}

// state.rs test_undo_manager_cursor_movement_splits_typing.
static void UndoManagerCursorMovementSplitsTyping() {
    InputView view = InputViewBuild();
    ViewTypeText(view, "a");
    ViewTypeText(view, "b");
    ViewAct(view, InputAction::MoveLeft);
    ViewTypeText(view, "x");
    utassert(ViewValueIs(view, "axb"));

    UndoB(view);
    utassert(ViewValueIs(view, "ab"));
    UndoB(view);
    utassert(ViewValueIs(view, ""));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_undo_manager_splits_backward_and_forward_delete.
static void UndoManagerSplitsBackwardAndForwardDelete() {
    InputView view = InputViewBuild();
    InputSetValue(view.input, StrL("abcd"));
    SetSelectedRangeB(view, 2, 2);
    ViewAct(view, InputAction::Backspace);
    ViewAct(view, InputAction::Delete);
    utassert(ViewValueIs(view, "ad"));

    UndoB(view);
    utassert(ViewValueIs(view, "acd"));
    UndoB(view);
    utassert(ViewValueIs(view, "abcd"));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_undo_manager_coalesces_directional_character_deletes.
static void UndoManagerCoalescesDirectionalCharacterDeletes() {
    InputView view = InputViewBuild();
    InputSetValue(view.input, StrL("abcd"));
    ViewAct(view, InputAction::Backspace);
    ViewAct(view, InputAction::Backspace);
    utassert(ViewValueIs(view, "ab"));
    UndoB(view);
    utassert(ViewValueIs(view, "abcd"));
    utassert(ViewRangeIs(view, 4, 4));

    InputSetValue(view.input, StrL("abcd"));
    SetSelectedRangeB(view, 1, 1);
    ViewAct(view, InputAction::Delete);
    ViewAct(view, InputAction::Delete);
    utassert(ViewValueIs(view, "ad"));
    UndoB(view);
    utassert(ViewValueIs(view, "abcd"));
    utassert(ViewRangeIs(view, 1, 1));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_undo_manager_atomic_paste_isolated_from_typing.
static void UndoManagerAtomicPasteIsolatedFromTyping() {
    InputView view = InputViewBuild();
    TestWriteToClipboard(StrL("P"));
    ViewTypeText(view, "a");
    ViewAct(view, InputAction::Paste);
    ViewTypeText(view, "b");
    utassert(ViewValueIs(view, "aPb"));

    UndoB(view);
    utassert(ViewValueIs(view, "aP"));
    UndoB(view);
    utassert(ViewValueIs(view, "a"));
    UndoB(view);
    utassert(ViewValueIs(view, ""));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_undo_manager_programmatic_insert_is_atomic.
static void UndoManagerProgrammaticInsertIsAtomic() {
    InputView view = InputViewBuild();
    ViewTypeText(view, "a");
    InputInsert(view.input, view.app, view.win, StrL("P"));
    ViewTypeText(view, "b");
    utassert(ViewValueIs(view, "aPb"));

    UndoB(view);
    utassert(ViewValueIs(view, "aP"));
    UndoB(view);
    utassert(ViewValueIs(view, "a"));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_undo_manager_selection_round_trip_splits_typing.
static void UndoManagerSelectionRoundTripSplitsTyping() {
    InputView view = InputViewBuild();
    ViewTypeText(view, "a");
    ViewTypeText(view, "b");
    InputSelectAll(view.input, view.app, view.win);
    InputUnselect(view.input, view.app, view.win);
    ViewTypeText(view, "c");

    UndoB(view);
    utassert(ViewValueIs(view, "ab"));
    UndoB(view);
    utassert(ViewValueIs(view, ""));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_undo_manager_enter_is_atomic.
static void UndoManagerEnterIsAtomic() {
    InputView view = InputViewBuildTextarea();
    ViewTypeText(view, "a");
    EnterB(view);
    ViewTypeText(view, "b");

    UndoB(view);
    utassert(ViewValueIs(view, "a\n"));
    UndoB(view);
    utassert(ViewValueIs(view, "a"));
    UndoB(view);
    utassert(ViewValueIs(view, ""));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_undo_manager_single_line_return_commits_the_typing_session.
static void UndoManagerSingleLineReturnCommitsTheTypingSession() {
    InputView view = InputViewBuild();
    const char* first[] = {"a", "b", "c"};
    for (const char* part : first) {
        ViewTypeText(view, part);
    }
    EnterB(view);
    const char* second[] = {"d", "e", "f"};
    for (const char* part : second) {
        ViewTypeText(view, part);
    }
    utassert(ViewValueIs(view, "abcdef"));

    UndoB(view);
    utassert(ViewValueIs(view, "abc"));
    UndoB(view);
    utassert(ViewValueIs(view, ""));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_cursor_moves_and_deletes_whole_graphemes.
static void CursorMovesSelectsAndDeletesWholeGraphemes() {
    const Str clusters[] = {
        StrL("a"),
        StrL("\u267b\ufe0f"),
        StrL("\U0001f980"),
        StrL("\U0001f469\u200d\U0001f4bb"),
        StrL("\U0001f1fa\U0001f1f8"),
        StrL("e\u0301"),
        StrL("b"),
    };
    InputView view = InputViewBuild();
    StrBuilder text;
    Vec<int> offsets;
    VecAppend(offsets, 0);
    for (Str cluster : clusters) {
        text.Append(cluster);
        VecAppend(offsets, len(text));
    }
    InputSetValue(view.input, Str(text.els, len(text)));
    InputFocus(view.input, view.app, view.win);
    view.input->selectedRange = SelectionAt(0);
    TestDraw(view.win);
    for (int i = 1; i < len(offsets); i++) {
        TestSimulateKeystrokes(view.win, "right");
        utassert(InputCursor(view.input) == offsets[i]);
    }
    for (int i = len(offsets) - 2; i >= 0; i--) {
        TestSimulateKeystrokes(view.win, "left");
        utassert(InputCursor(view.input) == offsets[i]);
    }
    view.input->selectedRange = SelectionAt(offsets[4]);
    TestSimulateKeystrokes(view.win, "shift-left");
    utassert(StrEq(InputSelectedValue(view.input), clusters[3]));
    view.input->selectedRange = SelectionAt(offsets[4]);
    TestSimulateKeystrokes(view.win, "backspace delete");
    utassert(ViewValueIs(view, "a\u267b\ufe0f\U0001f980e\u0301b"));
    InputViewFree(&view);
}

// state.rs test_textarea_secondary_enter_does_not_insert_newline.
static void TextareaSecondaryEnterSubmitsWithoutInsertingNewline() {
    struct SecondaryEnterProbe {
        InputState input;
        InputEvent enter = {};
        int submits = 0;

        static void OnInput(SecondaryEnterProbe* self, Ctx*,
                            const InputEvent* ev) {
            if (ev->kind == InputEventKind::PressEnter) {
                self->enter = *ev;
                self->submits++;
            }
        }

        static El* Render(SecondaryEnterProbe* self, Ctx* cx) {
            self->input.onChange = Listen(cx, &SecondaryEnterProbe::OnInput);
            return InputStateFrame(cx, &self->input);
        }
    };
    App* app = TestAppNew();
    auto view = EntityNew<SecondaryEnterProbe>(app);
    auto* probe = view.Get(app);
    probe->input.kind = InputKind::Textarea;
    InputSetValue(&probe->input, StrL("hello"));
    Window* win = TestWindowOpen(app, view);
    InputFocus(&probe->input, app, win);
    probe->input.selectedRange = SelectionAt(0);
    TestDraw(win);

    TestSimulateKeystrokes(win, "secondary-enter");
    utassert(StrEq(InputValue(&probe->input), "hello"));
    utassert(probe->submits == 1 && probe->enter.secondary &&
             !probe->enter.shift);
    TestSimulateKeystrokes(win, "enter");
    utassert(StrEq(InputValue(&probe->input), "\nhello"));
    utassert(probe->submits == 2 && !probe->enter.secondary);
    TestAppFree(app);
}

// state.rs test_undo_manager_submit_on_enter_commits_the_textarea_session.
static void UndoManagerSubmitOnEnterCommitsTheTextareaSession() {
    InputView view = InputViewBuildTextarea(
        [](InputState* s, App*) { s->submitOnEnter = true; });
    ViewTypeText(view, "before submit");
    EnterB(view);
    ViewTypeText(view, " after submit");
    utassert(ViewValueIs(view, "before submit after submit"));

    UndoB(view);
    utassert(ViewValueIs(view, "before submit"));
    UndoB(view);
    utassert(ViewValueIs(view, ""));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_undo_manager_blur_commits_the_typing_session.
static void UndoManagerBlurCommitsTheTypingSession() {
    InputView view = InputViewBuild();
    ViewTypeText(view, "before blur");
    InputBlur(view.input, view.app, view.win);
    InputFocus(view.input, view.app, view.win);
    ViewTypeText(view, " after focus");
    utassert(ViewValueIs(view, "before blur after focus"));

    UndoB(view);
    utassert(ViewValueIs(view, "before blur"));
    UndoB(view);
    utassert(ViewValueIs(view, ""));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_undo_manager_keeps_rapid_lines_in_distinct_transactions.
static void UndoManagerKeepsRapidLinesInDistinctTransactions() {
    InputView view = InputViewBuildTextarea();
    ViewTypeText(view, "a");
    EnterB(view);
    ViewTypeText(view, "b");
    EnterB(view);
    ViewTypeText(view, "c");
    utassert(ViewValueIs(view, "a\nb\nc"));

    const char* steps[] = {"a\nb\n", "a\nb", "a\n", "a", ""};
    for (const char* expected : steps) {
        UndoB(view);
        utassert(ViewValueIs(view, expected));
    }
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_undo_manager_coalesces_long_unicode_typing_without_a_timer.
static void UndoManagerCoalescesLongUnicodeTypingWithoutATimer() {
    InputView view = InputViewBuildTextarea();
    // "你好，世界 ", kept in one place where the line runs out.
    const char* hello =
        "\xE4\xBD\xA0\xE5\xA5\xBD\xEF\xBC\x8C\xE4\xB8\x96"
        "\xE7\x95\x8C ";
    const char* parts[] = {"The ", "quick ", "brown fox, ", hello,
                           "\xF0\x9F\xA6\x80 jumps over 13 lazy dogs."};
    const char* expected =
        "The quick brown fox, "
        "\xE4\xBD\xA0\xE5\xA5\xBD\xEF\xBC\x8C\xE4\xB8\x96"
        "\xE7\x95\x8C "
        "\xF0\x9F\xA6\x80 jumps over 13 lazy dogs.";
    for (const char* part : parts) {
        ViewTypeText(view, part);
    }
    utassert(ViewValueIs(view, expected));

    UndoB(view);
    utassert(ViewValueIs(view, ""));
    RedoB(view);
    utassert(ViewValueIs(view, expected));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_undo_manager_long_multiline_sequence_has_structural_boundaries.
static void UndoManagerLongMultilineSequenceHasStructuralBoundaries() {
    InputView view = InputViewBuildTextarea();
    // "第二行包含 Unicode 🦀".
    const char* second =
        "\xE7\xAC\xAC\xE4\xBA\x8C\xE8\xA1\x8C\xE5\x8C\x85\xE5\x90\xAB Unicode "
        "\xF0\x9F\xA6\x80";
    const char* lines[] = {"first line with punctuation!", second,
                           "third line has several words"};
    for (int index = 0; index < 3; index++) {
        // line.split_inclusive(' '): each chunk keeps the space ending it.
        const char* line = lines[index];
        int start = 0;
        int n = (int)strlen(line);
        for (int i = 0; i < n; i++) {
            if (line[i] == ' ' || i == n - 1) {
                InputReplaceTextInRange(view.input, view.app, view.win, nullptr,
                                        Str(line + start, i + 1 - start));
                start = i + 1;
            }
        }
        if (index < 2) {
            EnterB(view);
        }
    }

    utassert(ViewValueIs(view,
                         "first line with punctuation!\n"
                         "\xE7\xAC\xAC\xE4\xBA\x8C\xE8\xA1\x8C\xE5\x8C\x85"
                         "\xE5\x90\xAB Unicode \xF0\x9F\xA6\x80\n"
                         "third line has several words"));
    UndoB(view);
    utassert(ViewValueIs(view,
                         "first line with punctuation!\n"
                         "\xE7\xAC\xAC\xE4\xBA\x8C\xE8\xA1\x8C\xE5\x8C\x85"
                         "\xE5\x90\xAB Unicode \xF0\x9F\xA6\x80\n"));
    UndoB(view);
    utassert(ViewValueIs(view,
                         "first line with punctuation!\n"
                         "\xE7\xAC\xAC\xE4\xBA\x8C\xE8\xA1\x8C\xE5\x8C\x85"
                         "\xE5\x90\xAB Unicode \xF0\x9F\xA6\x80"));
    UndoB(view);
    utassert(ViewValueIs(view, "first line with punctuation!\n"));
    Flush(view);
    InputViewFree(&view);
}

static bool ClipboardIsB(const char* want) {
    return base::StrEq(TestReadFromClipboard(GetTempArena()), want);
}

// state.rs test_masked_input_keeps_its_value_out_of_the_clipboard.
static void MaskedInputKeepsItsValueOutOfTheClipboard() {
    InputView view = InputViewBuild();
    InputSetValue(view.input, StrL("hunter2"));
    view.input->masked = true;
    InputSelectAll(view.input, view.app, view.win);
    TestWriteToClipboard(StrL("sentinel"));

    ViewAct(view, InputAction::Copy);
    utassert(ClipboardIsB("sentinel"));

    // Cut neither copies nor deletes.
    ViewAct(view, InputAction::Cut);
    utassert(ViewValueIs(view, "hunter2"));
    utassert(ClipboardIsB("sentinel"));

    // Revealing the value restores both.
    view.input->masked = false;
    ViewAct(view, InputAction::Copy);
    utassert(ClipboardIsB("hunter2"));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_masked_input_collapses_word_boundaries.
static void MaskedInputCollapsesWordBoundaries() {
    InputView view = InputViewBuild();
    InputSetValue(view.input, StrL("aaa bbb ccc"));
    view.input->masked = true;
    SetSelectedRangeB(view, 7, 7);

    // The mask hides word boundaries, so a word delete takes everything
    // before the caret and leaves the rest.
    ViewAct(view, InputAction::DeleteToPreviousWordStart);
    utassert(ViewValueIs(view, " ccc"));
    utassert(ViewRangeIs(view, 0, 0));

    ViewAct(view, InputAction::DeleteToNextWordEnd);
    utassert(ViewValueIs(view, ""));

    // A double click takes the whole value, not one word.
    InputSetValue(view.input, StrL("aaa bbb ccc"));
    InputSelectWord(view.input, view.app, view.win, 9);
    utassert(ViewRangeIs(view, 0, 11));

    // Unmasked, the same delete only takes one word.
    view.input->masked = false;
    InputSetValue(view.input, StrL("aaa bbb ccc"));
    SetSelectedRangeB(view, 11, 11);
    ViewAct(view, InputAction::DeleteToPreviousWordStart);
    utassert(ViewValueIs(view, "aaa bbb "));

    InputSetValue(view.input, StrL("aaa bbb ccc"));
    InputSelectWord(view.input, view.app, view.win, 9);
    utassert(ViewRangeIs(view, 8, 11));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_masked_input_disables_the_copy_context_menu_items.
static void MaskedInputDisablesTheCopyContextMenuItems() {
    InputView view = InputViewBuild();
    InputSetValue(view.input, StrL("hunter2"));
    InputSelectAll(view.input, view.app, view.win);
    utassert(InputContextMenuCapabilities::Of(view.input).IsCopyable());

    view.input->masked = true;
    InputContextMenuCapabilities capabilities =
        InputContextMenuCapabilities::Of(view.input);
    utassert(capabilities.IsMasked());
    utassert(capabilities.HasSelection());
    utassert(!capabilities.IsCopyable());
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_undo_manager_cut_and_repeated_pastes_are_distinct_transactions.
static void UndoManagerCutAndRepeatedPastesAreDistinctTransactions() {
    InputView view = InputViewBuild();
    ViewTypeText(view, "alpha beta gamma");
    SetSelectedRangeB(view, 6, 10);
    ViewAct(view, InputAction::Cut);
    utassert(ViewValueIs(view, "alpha  gamma"));

    ViewAct(view, InputAction::Paste);
    ViewAct(view, InputAction::Paste);
    utassert(ViewValueIs(view, "alpha betabeta gamma"));

    UndoB(view);
    utassert(ViewValueIs(view, "alpha beta gamma"));
    UndoB(view);
    utassert(ViewValueIs(view, "alpha  gamma"));
    UndoB(view);
    utassert(ViewValueIs(view, "alpha beta gamma"));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_undo_manager_word_and_line_deletes_do_not_coalesce.
static void UndoManagerWordAndLineDeletesDoNotCoalesce() {
    InputView view = InputViewBuildTextarea();
    InputSetValue(view.input, StrL("one two three\nfour five"));
    SetSelectedRangeB(view, 13, 13);
    ViewAct(view, InputAction::DeleteToPreviousWordStart);
    utassert(ViewValueIs(view, "one two \nfour five"));
    ViewAct(view, InputAction::DeleteToEndOfLine);
    utassert(ViewValueIs(view, "one two four five"));

    UndoB(view);
    utassert(ViewValueIs(view, "one two \nfour five"));
    UndoB(view);
    utassert(ViewValueIs(view, "one two three\nfour five"));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_undo_manager_multiline_replacement_is_one_atomic_transaction.
static void UndoManagerMultilineReplacementIsOneAtomicTransaction() {
    InputView view = InputViewBuildTextarea();
    ViewTypeText(view, "before");
    SetSelectedRangeB(view, 0, 6);
    ViewTypeText(view,
                 "line one\nline two\n\xE7\xAC\xAC\xE4\xB8\x89\xE8\xA1\x8C");
    utassert(ViewValueIs(
        view, "line one\nline two\n\xE7\xAC\xAC\xE4\xB8\x89\xE8\xA1\x8C"));

    UndoB(view);
    utassert(ViewValueIs(view, "before"));
    utassert(ViewRangeIs(view, 0, 6));
    RedoB(view);
    utassert(ViewValueIs(
        view, "line one\nline two\n\xE7\xAC\xAC\xE4\xB8\x89\xE8\xA1\x8C"));
    Flush(view);
    InputViewFree(&view);
}

// `state.replace_and_mark_text_in_range(None, text, None, window, cx)`.
static void MarkB(const InputView& v, const char* text,
                  const Selection* sel = nullptr) {
    InputReplaceAndMarkText(v.input, v.app, v.win, nullptr, Str(text), sel);
}

// editor/decorations.rs input_decorations_follow_edits_and_render.
static void InputDecorationsFollowEditsAndRender() {
    InputView view = InputViewBuild([](InputState* state, App*) {
        InputDefaultValue(state, StrL("h\xc3\xa9llo world"));
    });
    InputState* s = view.input;
    InputTestRoot* root = view.root.Get(view.app);
    TextSpan red;
    red.color = Rgb(255, 0, 0);
    TextSpan wavy = red;
    wavy.underline = true;
    wavy.wavy = true;
    TextDecoration marks[] = {TextDecoration::New({2, 4}, red),
                              TextDecoration::New({7, 12}, wavy),
                              TextDecoration::New({100, 200}, red)};
    Ctx cx = {view.app, view.win, view.win->frameArena, view.root.id};
    InputSetDecorations(s, marks, dimofi(marks), &cx);
    TestDraw(view.win);

    int count = 0;
    const TextDecoration* current = InputDecorations(s, &count);
    utassert(count == 2 && current[0].range.start == 1 &&
             current[0].range.end == 4 && current[1].range.start == 7 &&
             current[1].range.end == 12);
    const El* line = root->field->first->first;
    utassert(line && line->nSpans == 2 &&
             RgbaEq(line->spans[0].color, red.color) && line->spans[1].wavy);

    s->masked = true;
    TestDraw(view.win);
    line = root->field->first->first;
    utassert(line && line->nSpans == 0 && !StrEq(line->text, InputValue(s)));
    s->masked = false;

    InputSetSelectedRange(s, view.app, view.win, 0, 0);
    InputReplaceTextInRange(s, view.app, view.win, nullptr, StrL("ab"));
    InputSetSelectedRange(s, view.app, view.win, 5, 5);
    InputReplaceTextInRange(s, view.app, view.win, nullptr, StrL("x"));
    InputSetSelectedRange(s, view.app, view.win, 9, 14);
    InputReplaceTextInRange(s, view.app, view.win, nullptr, Str{});
    TestDraw(view.win);
    utassert(ViewValueIs(view, "abh\xc3\xa9xllod"));
    current = InputDecorations(s, &count);
    utassert(count == 2 && current[0].range.start == 3 &&
             current[0].range.end == 7 && current[1].range.start == 9 &&
             current[1].range.end == 10);
    line = root->field->first->first;
    utassert(line && line->nSpans == 2 && line->spans[0].lo == 3 &&
             line->spans[1].hi == 10);

    InputSetValue(s, StrL(""));
    TestDraw(view.win);
    InputDecorations(s, &count);
    utassert(count == 0 && InputDecorationSpans(s, nullptr, 0) == 0);
    InputViewFree(&view);
}

// base/spelling.rs misspelled_words_are_found_corrected_and_learned.
static void MisspelledWordsAreFoundCorrectedAndLearned() {
    struct Dictionary {
        int checks = 0;
        bool learnedZorp = false;
    } dictionary;
    SpellChecker checker;
    checker.data = &dictionary;
    checker.misspelledWords = [](void* data, Str text, const App*,
                                 Vec<Selection>* found) {
        auto* dict = (Dictionary*)data;
        dict->checks++;
        int start = 0;
        for (int i = 0; i <= len(text); i++) {
            if (i < len(text) && text.s[i] != ' ') continue;
            Str word(text.s + start, i - start);
            if (len(word) && !StrEq(word, "hello") && !StrEq(word, "world") &&
                !(dict->learnedZorp && StrEq(word, "zorp"))) {
                VecAppend(*found, Selection{start, i});
            }
            start = i + 1;
        }
    };
    checker.guesses = [](void*, Str, const App*, Arena* arena,
                         ArenaVec<Str>* guesses) {
        guesses->Append(arena, StrL("world"));
    };
    checker.learn = [](void* data, Str word, App*) {
        ((Dictionary*)data)->learnedZorp = StrEq(word, "zorp");
    };

    InputView view = InputViewBuildTextarea();
    InputState* s = view.input;
    InputSetValue(s, StrL("hello wurld zorp"));
    InputSetSpellChecker(s, checker);
    const auto* found = InputMisspelledWords(s, view.app);
    utassert(found && len(*found) == 2 && (*found)[0].start == 6 &&
             (*found)[0].end == 11 && (*found)[1].start == 12 &&
             (*found)[1].end == 16);
    InputSetSelectedRange(s, view.app, view.win, 16, 16);
    Vec<Selection> shown;
    InputMisspellingsShown(s, view.app, &shown);
    utassert(len(shown) == 1 && shown[0].start == 6 && shown[0].end == 11);
    utassert(dictionary.checks == 1);

    Misspelling misspelling;
    Arena* arena = GetTempArena();
    utassert(InputMisspellingAt(s, 8, view.app, arena, &misspelling));
    utassert(StrEq(misspelling.word, "wurld") &&
             len(misspelling.guesses) == 1 &&
             StrEq(misspelling.guesses[0], "world"));
    s->masked = true;
    utassert(!InputMisspelledWords(s, view.app) &&
             !InputMisspellingAt(s, 8, view.app, arena, &misspelling));
    utassert(dictionary.checks == 1);
    s->masked = false;

    InputFocus(s, view.app, view.win);
    InputSetSelectedRange(s, view.app, view.win, 8, 8);
    TestDraw(view.win);
    CorrectSpelling correction{StrL("world")};
    utassert(TestDispatchAction(view.win, input::CorrectSpelling(),
                                (intptr_t)&correction));
    utassert(ViewValueIs(view, "hello world zorp"));
    found = InputMisspelledWords(s, view.app);
    utassert(found && len(*found) == 1 && (*found)[0].start == 12 &&
             (*found)[0].end == 16);

    InputSetSelectedRange(s, view.app, view.win, 13, 13);
    utassert(TestDispatchAction(view.win, input::LearnSpelling()));
    found = InputMisspelledWords(s, view.app);
    utassert(dictionary.learnedZorp && found && len(*found) == 0);
    InputViewFree(&view);
}

static void InputDecorationWeightShapesCaretAndHitTesting() {
    InputView view = InputViewBuild();
    InputState* s = view.input;
    Str value = StrL("mmmmmmmmmm");
    InputSetValue(s, value);
    TextSpan bold;
    bold.color.a = 0;
    bold.fontWeight = FontWeight::Bold;
    TextDecoration mark = TextDecoration::New({0, len(value)}, bold);
    InputSetDecorations(s, &mark, 1, nullptr);
    TestDraw(view.win);

    Bounds range;
    utassert(InputRangeToBounds(s, view.win, {0, len(value)}, &range));
    uint16_t weight = (s->lastFontWord & ~kFontWeightMask) | kFontWeightBold;
    float width =
        MeasureText(&view.win->paint, value, s->lastFont, 0, false, weight).w;
    utassertnear(range.w, width);
    Point caret;
    utassert(InputLastCaretPoint(s, view.win, 6, &caret));
    utassert(InputIndexForPosition(s, &view.win->paint, caret.x,
                                   caret.y + s->lastLineH / 2) == 6);
    InputViewFree(&view);
}

// editor/decorations.rs textarea_decorations_follow_edits_and_render.
static void TextareaDecorationsFollowEditsAndRender() {
    InputView view = InputViewBuildTextarea();
    InputState* s = view.input;
    InputSetValue(s, StrL("héllo world"));
    TextSpan style;
    style.color = Rgb(0x10, 0x40, 0x80);
    style.fontWeight = FontWeight::Bold;
    TextDecoration marks[] = {TextDecoration::New({2, 4}, style),
                              TextDecoration::New({7, 12}, style),
                              TextDecoration::New({100, 200}, style)};
    InputTextareaSetDecorations(s, marks, 3, nullptr);
    int count = 0;
    const TextDecoration* current = InputTextareaDecorations(s, &count);
    utassert(count == 2);
    utassert(current && current[0].range.start == 1 &&
             current[0].range.end == 4);
    Selection at = {0, 0};
    InputReplaceTextInRange(s, view.app, view.win, &at, StrL("ab"));
    at = {5, 5};
    InputReplaceTextInRange(s, view.app, view.win, &at, StrL("x"));
    at = {9, 14};
    InputReplaceTextInRange(s, view.app, view.win, &at, Str{});
    utassert(ViewValueIs(view, "abhéxllod"));
    current = InputTextareaDecorations(s, &count);
    utassert(count == 2);
    utassert(current && current[0].range.start == 3 &&
             current[0].range.end == 7);
    utassert(current && current[1].range.start == 9 &&
             current[1].range.end == 10);
    TextSpan spans[2] = {};
    utassert(InputDecorationSpans(s, spans, 2) == 2);
    utassert(spans[0].lo == 3 && spans[1].hi == 10);
    utassert(spans[0].fontWeight == FontWeight::Bold);
    TestDraw(view.win);
    InputSetValue(s, StrL(""));
    InputTextareaDecorations(s, &count);
    utassert(count == 0);
    InputViewFree(&view);
}

static void TextareaDecorationWeightShapesCaretAndHitTesting() {
    InputView view = InputViewBuildTextarea();
    InputState* state = view.input;
    Str value = StrL("mmmmmmmmmm");
    InputSetValue(state, value);
    TextSpan bold;
    bold.color.a = 0;
    bold.fontWeight = FontWeight::Bold;
    TextSpan color;
    color.color = Rgb(240, 40, 20);
    TextDecoration decorations[] = {TextDecoration::New({0, len(value)}, bold),
                                    TextDecoration::New({2, 5}, color)};
    InputTextareaSetDecorations(state, decorations, 2, nullptr);
    TestDraw(view.win);

    TextSpan spans[3] = {};
    utassert(InputDecorationSpans(state, spans, dimofi(spans)) == 3);
    utassert(spans[1].lo == 2 && spans[1].hi == 5 &&
             spans[1].fontWeight == FontWeight::Bold &&
             RgbaEq(spans[1].color, color.color));

    Bounds range;
    utassert(InputRangeToBounds(state, view.win, {0, len(value)}, &range));
    uint16_t weight =
        (state->lastFontWord & ~kFontWeightMask) | kFontWeightBold;
    float expected =
        MeasureText(&view.win->paint, value, state->lastFont, 0, false, weight)
            .w;
    utassertnear(range.w, expected);
    Point caret;
    utassert(InputLastCaretPoint(state, view.win, 6, &caret));
    utassert(InputIndexForPosition(state, &view.win->paint, caret.x,
                                   caret.y + state->lastLineH / 2) == 6);

    // Changing only a decoration's weight must replace the stored span and
    // invalidate shaping, even when the range and the other styles match.
    decorations[0].style.fontWeight = FontWeight::Normal;
    Ctx cx = {view.app, view.win, view.win->frameArena, view.root.id};
    InputTextareaSetDecorations(state, decorations, 2, &cx);
    TestDraw(view.win);
    int count = 0;
    const auto* updated = InputTextareaDecorations(state, &count);
    utassert(count == 2 && updated &&
             updated[0].style.fontWeight == FontWeight::Normal);
    utassert(InputRangeToBounds(state, view.win, {0, len(value)}, &range));
    weight = (state->lastFontWord & ~kFontWeightMask) | kFontWeightNormal;
    expected =
        MeasureText(&view.win->paint, value, state->lastFont, 0, false, weight)
            .w;
    utassertnear(range.w, expected);
    InputViewFree(&view);
}

// input/base/element.rs test_decorations_override_syntax_highlights, plus
// the textarea's shaping and pointer geometry.
static void TextareaDecorationFontStyleShapesCaretAndHitTesting() {
    InputView view = InputViewBuildTextarea();
    InputState* state = view.input;
    Str value = StrL("mmmmmmmmmm");
    InputSetValue(state, value);
    TextSpan slant;
    slant.color.a = 0;
    slant.fontStyle = HighlightFontStyle::Italic;
    TextSpan color;
    color.color = Rgb(240, 40, 20);
    TextDecoration decorations[] = {TextDecoration::New({0, 6}, slant),
                                    TextDecoration::New({2, 8}, color)};
    Ctx cx = {view.app, view.win, view.win->frameArena, view.root.id};
    for (auto style :
         {HighlightFontStyle::Italic, HighlightFontStyle::Normal}) {
        decorations[0].style.fontStyle = style;
        InputTextareaSetDecorations(state, decorations, dimofi(decorations),
                                    &cx);
        TestDraw(view.win);

        TextSpan spans[3] = {};
        utassert(InputDecorationSpans(state, spans, dimofi(spans)) == 3);
        utassert(spans[1].lo == 2 && spans[1].hi == 6 &&
                 spans[1].fontStyle == style &&
                 RgbaEq(spans[1].color, color.color));
        utassert(spans[2].fontStyle == HighlightFontStyle::Inherit);

        PaintCtx* paint = &view.win->paint;
        TextFontRange fonts = {0, 6, 0, style};
        paint->textFontRanges = {&fonts, 1};
        TextLayout* layout =
            TextLayoutNew(paint, value, state->lastFont, 0, false,
                          state->lastFontWord, 0, nullptr);
        paint->textFontRanges = {};
        utassert(layout);
        if (layout) {
            Bounds range;
            utassert(
                InputRangeToBounds(state, view.win, {0, len(value)}, &range));
            utassertnear(range.w, TextLayoutSize(layout).w);
            TextLayoutRelease(layout);
        }
        Point caret;
        utassert(InputLastCaretPoint(state, view.win, 4, &caret));
        utassert(InputIndexForPosition(state, paint, caret.x,
                                       caret.y + state->lastLineH / 2) == 4);
    }
    InputViewFree(&view);
}

static void AssertDecoratedRowsFit(const InputView& v) {
    InputPaintedVisualRow rows[32];
    int count = InputLastVisualRows(v.input, v.win, rows, dimofi(rows));
    utassert(count == InputWrapRowCount(InputDisplayMap(v.input)));
    float right = v.input->inputBounds.Right();
    for (int i = 0; i < count && i < dimofi(rows); i++) {
        const InputPaintedVisualRow& row = rows[i];
        if (!row.len) continue;
        Point caret = {};
        utassert(InputLastCaretPoint(v.input, v.win, row.start + row.len - 1,
                                     &caret));
        utassert(caret.x <= right);
    }
}

// Use the native headless shaper. Choose the test window's width from the
// actual unwrapped advances so a font with a different scale hits the same
// wrapping threshold.
static float DecoratedLineWidth(const InputView& v, int line) {
    InputPaintedVisualRow rows[8];
    int count = InputLastVisualRows(v.input, v.win, rows, dimofi(rows));
    utassert(line < count);
    return line < count ? rows[line].width : 0;
}

// crates/kit/tests/integration/input/textarea.rs:
// bold_and_italic_decorations_wrap_at_the_width_they_are_drawn.
static void BoldAndItalicDecorationsWrapAtTheWidthTheyAreDrawn() {
    Str heading = StrL("# A short heading\n");
    Str lead = StrL("Plain words lead in, ");
    Str strong = StrL(
        "then bold words run on and on across the row "
        "then bold words run on and on across the row "
        "then bold words run on and on across the row ");
    Str middle = StrL("before plain words again, ");
    Str leaning = StrL(
        "and italic words lean over to the very end"
        "and italic words lean over to the very end");
    StrBuilder text;
    for (Str part : {heading, lead, strong, middle, leaning}) text.Append(part);
    Str value = text.TakeStr();
    int strongAt = len(heading) + len(lead);
    int leaningAt = strongAt + len(strong) + len(middle);
    TextSpan bold;
    bold.fontWeight = FontWeight::Bold;
    TextSpan italic;
    italic.fontStyle = HighlightFontStyle::Italic;
    TextDecoration decorations[] = {
        TextDecoration::New({0, len(heading) - 1}, bold),
        TextDecoration::New({strongAt, strongAt + len(strong)}, bold),
        TextDecoration::New({leaningAt, len(value)}, italic),
    };

    for (auto indent : {WrappingIndent::Same, WrappingIndent::None}) {
        InputView v =
            InputViewBuildWith(InputKind::Textarea, nullptr, 4500, 360);
        InputState* s = v.input;
        LayoutModeSetRows(&s->mode, 4);
        InputSetWrappingIndent(s, v.app, v.win, indent);
        InputDefaultValue(s, value);
        TestDraw(v.win);
        Ctx cx = {v.app, v.win, v.win->frameArena, v.root.id};
        int wordEnd = len(lead) + len(strong);
        Str prefix = Str(value.s + len(heading), wordEnd);
        TextFontRange font = {len(lead), wordEnd, kFontWeightBold};
        float plain = 0, styled = 0;
        utassert(TextMeasureAdvance(&v.win->paint, prefix, s->wrap.fontSize,
                                    s->wrap.fontWord, &plain));
        utassert(TextMeasureAdvance(&v.win->paint, prefix, s->wrap.fontSize,
                                    s->wrap.fontWord, &styled, {&font, 1}));
        float reservation = v.win->paint.viewW - s->wrap.width;
        TestSimulateResize(v.win, (styled + plain) * 0.5f + reservation, 360);
        const int* starts = nullptr;
        int plainRows = InputWrapRows(s, 1, &starts, nullptr);
        int plainBreak = plainRows > 1 ? starts[1] : len(value) - len(heading);

        InputTextareaSetDecorations(s, decorations, dimofi(decorations), &cx);
        TestDraw(v.win);
        int styledRows = InputWrapRows(s, 1, &starts, nullptr);
        bool hasWiderGlyphs = styled > plain + 0.1f;
        if (hasWiderGlyphs) {
            utassert(plainBreak >= wordEnd);
            utassert(styledRows > 1 && starts[1] < wordEnd);
        }
        AssertDecoratedRowsFit(v);

        // Removing the decoration returns to the plain breaks.
        InputTextareaSetDecorations(s, nullptr, 0, &cx);
        TestDraw(v.win);
        utassert(InputWrapRows(s, 1, &starts, nullptr) == plainRows);
        if (plainRows > 1) utassert(starts[1] == plainBreak);

        InputTextareaSetDecorations(s, decorations, dimofi(decorations), &cx);
        TestDraw(v.win);
        // Typing inside the bold run widens it and rewraps the edited line.
        int inside = strongAt + 4;
        Selection edit = {inside, inside};
        InputReplaceTextInRange(s, v.app, v.win, &edit,
                                StrL(" and more bold words"));
        TestDraw(v.win);
        int count = 0;
        const TextDecoration* updated = InputTextareaDecorations(s, &count);
        utassert(count == 3 && updated[1].range.start == strongAt &&
                 updated[1].range.end == strongAt + len(strong) + 20);
        AssertDecoratedRowsFit(v);

        int styledEditedRows = InputWrapRowCount(InputDisplayMap(s));
        // Removing the decoration returns to the plain width.
        InputTextareaSetDecorations(s, nullptr, 0, &cx);
        TestDraw(v.win);
        if (hasWiderGlyphs)
            utassert(InputWrapRowCount(InputDisplayMap(s)) <= styledEditedRows);
        InputViewFree(&v);
    }
    StrFree(value);
}

// crates/kit/tests/integration/input/textarea.rs:
// auto_grow_takes_the_rows_that_bold_text_wraps_to.
static void AutoGrowTakesTheRowsThatBoldTextWrapsTo() {
    struct Host {
        InputState state;

        static El* Render(Host* self, Ctx* cx) {
            return component::Textarea::New(cx, StrL("textarea"), &self->state)
                ->IntoEl();
        }
    };
    InputView v;
    v.app = TestAppNew();
    component::Init(v.app);
    auto host = EntityNew<Host>(v.app);
    InputState* s = &host.Get(v.app)->state;
    v.input = s;
    s->kind = InputKind::Textarea;
    TextareaSetAutoGrow(s, 1, 20);
    Str value = StrL(
        "Bold words fill this heading Bold words fill this heading "
        "Bold words fill this heading Bold words fill this heading "
        "Bold words fill this heading Bold words fill this heading");
    InputDefaultValue(s, value);
    v.win = TestWindowOpen(v.app, host, 4500, 360);
    float plainWidth = DecoratedLineWidth(v, 0);
    TextSpan bold;
    bold.fontWeight = FontWeight::Bold;
    TextDecoration decoration = TextDecoration::New({0, len(value)}, bold);
    Ctx cx = {v.app, v.win, v.win->frameArena, host.id};
    InputTextareaSetDecorations(s, &decoration, 1, &cx);
    TestDraw(v.win);
    float boldWidth = DecoratedLineWidth(v, 0);
    float reservation = v.win->paint.viewW - s->wrap.width;
    InputTextareaSetDecorations(s, nullptr, 0, &cx);
    TestSimulateResize(v.win, (plainWidth + boldWidth) * 0.5f + reservation,
                       360);
    TestDraw(v.win);
    float plainHeight = s->viewH;

    InputTextareaSetDecorations(s, &decoration, 1, &cx);
    TestDraw(v.win);
    TestDraw(v.win);
    if (boldWidth > plainWidth + 0.1f) utassert(s->viewH > plainHeight);
    utassert(LayoutModeRows(s->mode) == InputWrapRowCount(InputDisplayMap(s)));
    AssertDecoratedRowsFit(v);
    InputViewFree(&v);
}

struct KeptPreeditEvents {
    int changes = 0;
    int edits = 0;
    int notifications = 0;

    static void OnNotify(KeptPreeditEvents* self, Ctx*, const EntityId*) {
        self->notifications++;
    }
    static void OnChange(KeptPreeditEvents* self, Ctx*, const InputEvent* ev) {
        if (ev->kind == InputEventKind::Change) self->changes++;
    }
    static void OnEdits(KeptPreeditEvents* self, Ctx*,
                        const InputEditsEvent* ev) {
        self->edits += ev->count;
    }
};

// crates/kit/tests/integration/input/composition.rs:
// unmark_reports_the_kept_preedit_as_one_change.
static void UnmarkReportsTheKeptPreeditAsOneChange() {
    for (InputKind kind :
         {InputKind::Input, InputKind::Textarea, InputKind::Editor}) {
        InputView view = InputViewBuildWith(kind, nullptr);
        auto events = EntityNewState<KeptPreeditEvents>(view.app);
        auto* seen = events.Get(view.app);
        view.input->onChange = ListenTo(events, &KeptPreeditEvents::OnChange);
        view.input->onEdits = ListenTo(events, &KeptPreeditEvents::OnEdits);
        MarkB(view, "s");
        MarkB(view, "slider");
        utassert(seen->changes == 0 && seen->edits == 0);
        InputUnmarkText(view.input, view.app, view.win);
        utassert(seen->changes == 1 && seen->edits == 1);
        utassert(ViewValueIs(view, "slider"));
        InputUnmarkText(view.input, view.app, view.win);
        MarkB(view, "x");
        MarkB(view, "");
        InputUnmarkText(view.input, view.app, view.win);
        utassert(ViewValueIs(view, "slider"));
        utassert(seen->changes == 1 && seen->edits == 1);
        InputViewFree(&view);
    }
}

// state.rs test_unmark_text_notifies_when_clearing_marked_range.
static void UnmarkNotifiesWhenClearingMarkedRange() {
    InputView view = InputViewBuild([](InputState* input, App*) {
        InputDefaultValue(input, StrL("hello"));
    });
    auto observer = EntityNewState<KeptPreeditEvents>(view.app);
    auto* seen = observer.Get(view.app);
    ObserveTo(view.app, view.root, observer, &KeptPreeditEvents::OnNotify);
    view.input->onChange = ListenTo(observer, &KeptPreeditEvents::OnChange);

    Selection whole = {0, 5};
    InputReplaceAndMarkText(view.input, view.app, view.win, &whole,
                            StrL("hello"), nullptr);
    utassert(InputMarkedRange(view.input, nullptr));
    TestRunUntilParked(view.app);
    seen->notifications = 0;
    seen->changes = 0;

    InputUnmarkText(view.input, view.app, view.win);
    utassert(!InputMarkedRange(view.input, nullptr));
    TestRunUntilParked(view.app);
    utassert(seen->notifications == 1 && seen->changes == 0);

    InputUnmarkText(view.input, view.app, view.win);
    TestRunUntilParked(view.app);
    utassert(seen->notifications == 1 && seen->changes == 0);

    Selection caret = {1, 1};
    InputReplaceAndMarkText(view.input, view.app, view.win, nullptr, StrL("!"),
                            &caret);
    utassert(InputMarkedRange(view.input, nullptr));
    TestRunUntilParked(view.app);
    seen->notifications = 0;
    seen->changes = 0;

    InputUnmarkText(view.input, view.app, view.win);
    utassert(!InputMarkedRange(view.input, nullptr));
    TestRunUntilParked(view.app);
    utassert(seen->notifications == 1 && seen->changes == 1);
    utassert(ViewValueIs(view, "hello!"));
    InputViewFree(&view);
}

// state.rs test_blur_commits_ime_composition.
static void BlurCommitsImeComposition() {
    InputView view = InputViewBuildTextarea();
    auto observer = EntityNewState<KeptPreeditEvents>(view.app);
    auto* seen = observer.Get(view.app);
    view.input->onChange = ListenTo(observer, &KeptPreeditEvents::OnChange);

    InputFocus(view.input, view.app, view.win);
    Selection caret = {2, 2};
    MarkB(view, "ni", &caret);
    utassert(InputMarkedRange(view.input, nullptr));
    TestRunUntilParked(view.app);
    seen->changes = 0;

    InputBlur(view.input, view.app, view.win);
    utassert(!InputMarkedRange(view.input, nullptr));
    utassert(ViewValueIs(view, "ni"));
    utassert(seen->changes == 1);
    InputViewFree(&view);
}

// state.rs test_undo_manager_composition_isolated_from_long_typing.
static void UndoManagerCompositionIsolatedFromLongTyping() {
    InputView view = InputViewBuild();
    ViewTypeText(view, "prefix ");
    MarkB(view, "n");
    MarkB(view, "ni");
    MarkB(view, "\xE4\xBD\xA0");
    InputUnmarkText(view.input, view.app, view.win);
    ViewTypeText(view, " suffix");
    utassert(ViewValueIs(view, "prefix \xE4\xBD\xA0 suffix"));

    UndoB(view);
    utassert(ViewValueIs(view, "prefix \xE4\xBD\xA0"));
    UndoB(view);
    utassert(ViewValueIs(view, "prefix "));
    UndoB(view);
    utassert(ViewValueIs(view, ""));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_undo_manager_selected_replacement_is_atomic.
static void UndoManagerSelectedReplacementIsAtomic() {
    InputView view = InputViewBuild();
    ViewTypeText(view, "abc");
    SetSelectedRangeB(view, 1, 2);
    ViewTypeText(view, "X");
    ViewTypeText(view, "z");
    utassert(ViewValueIs(view, "aXzc"));

    UndoB(view);
    utassert(ViewValueIs(view, "aXc"));
    UndoB(view);
    utassert(ViewValueIs(view, "abc"));
    UndoB(view);
    utassert(ViewValueIs(view, ""));
    Flush(view);
    InputViewFree(&view);
}

// `state.replace_text_in_range(Some(range), text, window, cx)`. The ranges
// these tests name are ASCII, where UTF-16 and byte offsets agree.
static void ReplaceRangeB(const InputView& v, int start, int end,
                          const char* text) {
    Selection range = {start, end};
    InputReplaceTextInRange(v.input, v.app, v.win, &range, Str(text));
}

// state.rs test_number_input_leading_dot_editable.
static void NumberInputLeadingDotEditable() {
    InputView view = InputViewBuild([](InputState* s, App*) {
        InputSetMaskPattern(s, MaskPatternNumber(0));
    });
    ViewTypeText(view, "1.2");

    // Delete the integer part "1": the value keeps the leading dot (".2"),
    // not completed to "0.2", so the digits before the dot stay editable.
    ReplaceRangeB(view, 0, 1, "");
    utassert(ViewValueIs(view, ".2"));
    utassert(ViewRangeIs(view, 0, 0));

    // The user can type a new integer part.
    ReplaceRangeB(view, 0, 0, "3");
    utassert(ViewValueIs(view, "3.2"));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_number_input_escape_invalid_text: a pre-existing invalid
// text (a `default_value` that does not conform) must not trap the user;
// the edit is allowed to fix it.
static void NumberInputEscapeInvalidText() {
    InputView view = InputViewBuild([](InputState* s, App*) {
        InputSetMaskPattern(s, MaskPatternNumber(0));
        InputDefaultValue(s, StrL("1,234"));
    });
    // Delete the last char: the pending text "1,23" is still invalid, but
    // the edit is allowed since the old text was already invalid.
    ReplaceRangeB(view, 4, 5, "");
    utassert(ViewValueIs(view, "1,23"));

    // Once the text becomes valid, the validation works as usual.
    ReplaceRangeB(view, 1, 2, "");
    utassert(ViewValueIs(view, "123"));
    ViewTypeText(view, "a");
    utassert(ViewValueIs(view, "123"));
    Flush(view);
    InputViewFree(&view);
}

// "https://example.com/v1/users?" followed by "x=1&" 120 times: long enough
// to overflow any reasonable single-line input width.
static Str LongUrlB(Arena* a) {
    StrBuilder sb;
    sb.Append(StrL("https://example.com/v1/users?"));
    for (int i = 0; i < 120; i++) {
        sb.Append(StrL("x=1&"));
    }
    return StrDup(a, Str(sb.els, len(sb)));
}

// state.rs test_set_value_single_line_caret_at_end_view_at_start: after
// set_value on a single-line input the caret sits at the end (like an HTML
// <input>), yet the view is scrolled back to the start so a long value shows
// its beginning instead of its tail. Rust checks the deferred offset the
// next paint consumes; this tree has no deferred offset, the reset is the
// state's scroll itself, so that is what is read before the paint.
static void SetValueSingleLineCaretAtEndViewAtStart() {
    InputView view = InputViewBuild();
    Arena* a = ArenaNew();
    Str value = LongUrlB(a);
    int n = len(value);

    InputSetValue(view.input, value);
    // "single-line caret should be at the end after set_value"
    utassert(ViewRangeIs(view, n, n));
    // "the view should be forced back to the start"
    utassert(view.input->scrollX == 0);
    Flush(view);

    // After a paint, the steady-state view stays at the start even though
    // the caret is at the far end.
    TestRunUntilParked(view.app);
    // "value must overflow the input width or this test is vacuous"
    utassert(view.input->lastBounds.w > view.input->inputBounds.w);
    // "long value should display from its start, not its tail"
    utassert(view.input->scrollX == 0);
    ArenaDelete(a);
    InputViewFree(&view);
}

// crates/kit/tests/integration/input/history.rs:
// set_value_clears_undo_and_redo_so_old_edits_cannot_replay.
static void SetValueClearsUndoAndRedo() {
    InputView view = InputViewBuild();
    Bounds bounds = view.input->inputBounds;
    TestSimulateClick(view.win,
                      {bounds.x + bounds.w / 2, bounds.y + bounds.h / 2});

    TestSimulateInput(view.win, StrL("secret"));
    utassert(ViewValueIs(view, "secret"));
    InputSetValue(view.input, StrL("loaded"));
    Flush(view);
    TestSimulateKeystrokes(view.win, "secondary-z");
    utassert(ViewValueIs(view, "loaded"));

    TestSimulateInput(view.win, StrL("x"));
    utassert(ViewValueIs(view, "loadedx"));
    TestSimulateKeystrokes(view.win, "secondary-z");
    utassert(ViewValueIs(view, "loaded"));
    InputSetValue(view.input, StrL("other"));
    Flush(view);
    TestSimulateKeystrokes(view.win, "secondary-shift-z");
    utassert(ViewValueIs(view, "other"));

    TestSimulateInput(view.win, StrL("!"));
    utassert(ViewValueIs(view, "other!"));
    TestSimulateKeystrokes(view.win, "secondary-z");
    utassert(ViewValueIs(view, "other"));
    TestSimulateKeystrokes(view.win, "secondary-shift-z");
    utassert(ViewValueIs(view, "other!"));
    InputViewFree(&view);
}

// state.rs test_replace_all_single_line: replace_all on a single-line input
// replaces the text, puts the caret at the end, and — like set_value — snaps
// the view back to the start. The deferred offset Rust also checks has no
// counterpart; the scroll the state holds is the reset.
static void ReplaceAllSingleLine() {
    InputView view = InputViewBuild();
    Arena* a = ArenaNew();
    Str value = LongUrlB(a);
    int n = len(value);

    InputSetValue(view.input, StrL("hello"));
    InputReplaceAll(view.input, view.app, view.win, value);
    utassert(base::StrEq(InputValue(view.input), value));
    // "single-line caret should be at the end after replace_all"
    utassert(ViewRangeIs(view, n, n));
    // "the scroll offset should be reset to the start"
    utassert(view.input->scrollX == 0 && view.input->scrollY == 0);
    Flush(view);

    TestRunUntilParked(view.app);
    // "value must overflow the input width or this test is vacuous"
    utassert(view.input->lastBounds.w > view.input->inputBounds.w);
    // "long value should display from its start, not its tail"
    utassert(view.input->scrollX == 0);
    ArenaDelete(a);
    InputViewFree(&view);
}

// state.rs test_single_line_removes_tabs. Tab is bound to IndentInline,
// which a single-line input propagates; unhandled, the keystroke reaches the
// input as text, so the field drops the tab as it drops a newline.
static void SingleLineRemovesTabs() {
    InputView view = InputViewBuild();
    InputFocus(view.input, view.app, view.win);
    TestRunUntilParked(view.app);

    TestSimulateInput(view.win, StrL("a"));
    // Rust simulates the "tab" keystroke in a bare test window, where the
    // propagated IndentInline leaves it to arrive as text. This runtime
    // walks the focus ring with a tab nobody wanted (window_common.cpp, the
    // binding gpui-kit's Root adds), so the field would lose focus instead;
    // feed it the text the keystroke becomes.
    TestSimulateInput(view.win, StrL("\t"));
    TestSimulateInput(view.win, StrL("b"));
    utassert(ViewValueIs(view, "ab"));

    InputSetValue(view.input, StrL("c\td\ne"));
    utassert(ViewValueIs(view, "cde"));
    InputViewFree(&view);
}

// state.rs test_single_line_removes_newlines.
static void SingleLineRemovesNewlines() {
    InputView view = InputViewBuild([](InputState* s, App*) {
        InputDefaultValue(s, StrL("default\nvalue"));
    });
    utassert(ViewValueIs(view, "defaultvalue"));

    InputSetValue(view.input, StrL("first\nsecond\r\nthird\rfourth"));
    utassert(ViewValueIs(view, "firstsecondthirdfourth"));

    InputSetValue(view.input, StrL(""));
    InputInsert(view.input, view.app, view.win, StrL("a\nb"));
    utassert(ViewValueIs(view, "ab"));
    Flush(view);

    TestWriteToClipboard(StrL("a\r\nb\nc\rd"));
    InputSetValue(view.input, StrL(""));
    ViewAct(view, InputAction::Paste);
    utassert(ViewValueIs(view, "a b c d"));
    Flush(view);

    // Issue #4718: a pasted line break separates words; a tab is still
    // dropped by normalize.
    const char* clips[] = {"12\n34", "12\r\n34", "12\r34", "12\t34"};
    const char* want[] = {"12 34", "12 34", "12 34", "1234"};
    for (int i = 0; i < 4; i++) {
        TestWriteToClipboard(Str(clips[i]));
        InputSetValue(view.input, StrL(""));
        ViewAct(view, InputAction::Paste);
        utassert(ViewValueIs(view, want[i]));
        Flush(view);
    }

    TestRunUntilParked(view.app);
    InputViewFree(&view);
}

// state.rs test_single_line_number_paste_still_drops_line_breaks. A space
// is not a digit, so a number field still glues "12\n34" into "1234".
static void SingleLineNumberPasteStillDropsLineBreaks() {
    InputView view = InputViewBuild();
    InputSetMaskPattern(view.input, MaskPatternNumber(0));
    const char* clips[] = {"12\n34", "12\r\n34", "12\r34"};
    for (int i = 0; i < 3; i++) {
        TestWriteToClipboard(Str(clips[i]));
        InputSetValue(view.input, StrL(""));
        ViewAct(view, InputAction::Paste);
        utassert(ViewValueIs(view, "1234"));
        Flush(view);
    }
    InputViewFree(&view);
}

// state.rs test_replace_all_multi_line: replace_all on a multi-line (not a
// code editor) input clears the selection to 0..0 and resets the scroll
// offset. Rust also checks no deferred offset was set, which is single-line
// only there and does not exist here.
static void ReplaceAllMultiLine() {
    InputView view = InputViewBuildTextarea();
    InputSetValue(view.input, StrL("foo\nbar"));
    InputReplaceAll(view.input, view.app, view.win, StrL("baz\nqux"));
    utassert(ViewValueIs(view, "baz\nqux"));
    // "multi-line selection should be cleared after replace_all"
    utassert(ViewRangeIs(view, 0, 0));
    // "the scroll offset should be reset to the start"
    utassert(view.input->scrollX == 0 && view.input->scrollY == 0);
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_replace_all_preserves_undo_history: unlike set_value,
// replace_all records the change so it can be undone and redone.
static void ReplaceAllPreservesUndoHistory() {
    InputView view = InputViewBuild();
    // Seed with a value and clear history so the baseline is clean.
    InputSetValue(view.input, StrL("first"));
    // "history should be empty after set_value"
    utassert(len(view.input->undo.undos) == 0);

    // replace_all records a single undoable change.
    InputReplaceAll(view.input, view.app, view.win, StrL("second"));
    utassert(ViewValueIs(view, "second"));
    // "replace_all should record an undo step"
    utassert(len(view.input->undo.undos) > 0);

    // Undo restores the previous text.
    UndoB(view);
    utassert(ViewValueIs(view, "first"));

    // Redo reapplies the replacement.
    RedoB(view);
    utassert(ViewValueIs(view, "second"));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_replace_all_code_editor: replace_all on a code editor marks
// a pending update, so the highlighter and the language features refresh
// against the new text. Rust's `_pending_update` is the pending edit the
// highlighter is handed here.
static void ReplaceAllCodeEditor() {
    InputView view = InputViewNew();
    // Plant a cleared pending-update flag to verify it is set again.
    InputSetValue(view.input, StrL("select 1"));
    view.input->hasPendingEdit = false;

    InputReplaceAll(view.input, view.app, view.win, StrL("select 2"));
    utassert(ViewValueIs(view, "select 2"));
    // "replace_all on a code editor should request a pending update"
    utassert(view.input->hasPendingEdit);
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_set_selected_range.
static void SetSelectedRange() {
    InputView view = InputViewBuild(
        [](InputState* s, App*) { InputDefaultValue(s, StrL("hello world")); });
    SetSelectedRangeB(view, 0, 5);
    utassert(ViewRangeIs(view, 0, 5));
    utassert(base::StrEq(InputSelectedValue(view.input), "hello"));

    SetSelectedRangeB(view, 6, 11);
    utassert(base::StrEq(InputSelectedValue(view.input), "world"));

    // clamped + collapsed
    SetSelectedRangeB(view, 100, 100);
    utassert(ViewRangeIs(view, 11, 11));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_replace_text_in_ranges_single_edit: a single-edit batch
// round-trips through undo/redo.
static void ReplaceTextInRangesSingleEdit() {
    InputView view = InputViewBuildTextarea(
        [](InputState* s, App*) { InputDefaultValue(s, StrL("hello world")); });
    Selection range = {0, 5};
    Str text = StrL("HELLO");
    InputReplaceTextInRanges(view.input, view.app, view.win, &range, &text, 1);
    utassert(ViewValueIs(view, "HELLO world"));

    UndoB(view);
    utassert(ViewValueIs(view, "hello world"));

    RedoB(view);
    utassert(ViewValueIs(view, "HELLO world"));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_replace_text_in_ranges_multi_edit_transaction: one undo
// restores the exact original text and one redo re-applies every edit,
// which is the back-to-front application order at work.
static void ReplaceTextInRangesMultiEditTransaction() {
    InputView view = InputViewBuildTextarea(
        [](InputState* s, App*) { InputDefaultValue(s, StrL("aaa bbb ccc")); });
    // Two edits at different positions, given in pre-edit coordinates.
    Selection ranges[] = {{0, 3}, {8, 11}};
    Str texts[] = {StrL("X"), StrL("Y")};
    InputReplaceTextInRanges(view.input, view.app, view.win, ranges, texts, 2);
    utassert(ViewValueIs(view, "X bbb Y"));

    // One collapsed cursor per edit, at the end of each inserted text.
    utassert(InputCursorCount(view.input) == 2);
    utassert(ViewRangeIs(view, 1, 1));
    utassert(len(view.input->extraCursors) == 1 &&
             view.input->extraCursors[0].range.start == 7 &&
             view.input->extraCursors[0].range.end == 7);

    // The whole batch is a single undo transaction.
    utassert(len(view.input->undo.undos) == 1);

    // One undo restores the exact original text.
    UndoB(view);
    utassert(ViewValueIs(view, "aaa bbb ccc"));

    // One redo re-applies all edits.
    RedoB(view);
    utassert(ViewValueIs(view, "X bbb Y"));
    Flush(view);
    InputViewFree(&view);
}

// highlighting.rs's RecordingHighlighter: every update it is handed, as the
// texts it was given -- one call per entry of `sizes`, its texts in order in
// `texts`.
struct RecordingHighlighter {
    Vec<char*> texts;
    Vec<int> sizes;

    ~RecordingHighlighter() {
        for (int i = 0; i < len(texts); i++) {
            Free(nullptr, texts[i]);
        }
    }

    void Record(const InputEditWithText* edits, int n) {
        for (int i = 0; i < n; i++) {
            Str t = edits[i].text;
            char* copy = (char*)Alloc(nullptr, len(t) + 1);
            memcpy(copy, t.s, (size_t)len(t));
            copy[len(t)] = 0;
            VecAppend(texts, copy);
        }
        VecAppend(sizes, n);
    }

    bool CallIs(int call, std::initializer_list<const char*> want) const {
        if (call >= len(sizes) || sizes[call] != (int)want.size()) {
            return false;
        }
        int at = 0;
        for (int i = 0; i < call; i++) {
            at += sizes[i];
        }
        for (const char* w : want) {
            if (strcmp(texts[at++], w) != 0) {
                return false;
            }
        }
        return true;
    }

    static void Update(void* data, const InputEdit* edit, Str text, bool) {
        InputEditWithText one = {*edit, text};
        ((RecordingHighlighter*)data)->Record(&one, 1);
    }

    static void UpdateBatch(void* data, const InputEditWithText* edits, int n,
                            bool) {
        ((RecordingHighlighter*)data)->Record(edits, n);
    }

    void InstallOn(InputState* s) {
        s->highlighter.data = this;
        s->highlighter.update = &Update;
        s->highlighter.updateBatch = &UpdateBatch;
    }
};

// state.rs test_replace_text_in_ranges_drives_the_highlighter_once:
// replace_text_in_ranges hands its edits to the highlighter as one batch,
// each with the text right after it, in the order they were applied --
// back to front. The highlighter is driven once a frame here (the themed
// layer calls InputDriveHighlighter), so the test drives it where the frame
// would.
static void ReplaceTextInRangesDrivesTheHighlighterOnce() {
    InputView view = InputViewNew();
    InputSetValue(view.input, StrL("aaa bbb ccc"));
    RecordingHighlighter rec;
    rec.InstallOn(view.input);
    Selection ranges[] = {{0, 3}, {8, 11}};
    Str texts[] = {StrL("X"), StrL("Y")};
    InputReplaceTextInRanges(view.input, view.app, view.win, ranges, texts, 2);
    utassert(len(rec.sizes) == 1);
    utassert(rec.CallIs(0, {"aaa bbb Y", "X bbb Y"}));

    // A single edit is an ordinary update, and a keystroke at two cursors
    // is a batch of two.
    Selection one = {0, 1};
    Str z = StrL("Z");
    InputReplaceTextInRanges(view.input, view.app, view.win, &one, &z, 1);
    utassert(rec.CallIs(1, {"Z bbb Y"}));
    InputSetSelectedRange(view.input, view.app, view.win, 1, 1);
    InputAddCursorAt(view.input, view.app, view.win, 7);
    InputReplaceTextInRange(view.input, view.app, view.win, nullptr, StrL("x"));
    utassert(ValueIs(*view.input, "Zx bbb Yx"));
    utassert(len(rec.sizes) == 3 && rec.sizes[2] == 2);
    utassert(len(rec.texts) > 0 &&
             strcmp(rec.texts[len(rec.texts) - 1], "Zx bbb Yx") == 0);
    // Two changes before a frame are two provider updates.
    InputRemoveExtraCursors(view.input);
    Selection tail = {len(InputValue(view.input)), len(InputValue(view.input))};
    InputReplaceTextInRange(view.input, view.app, view.win, &tail, StrL("a"));
    tail.start++;
    tail.end++;
    InputReplaceTextInRange(view.input, view.app, view.win, &tail, StrL("b"));
    utassert(len(rec.sizes) == 5);
    utassert(rec.CallIs(3, {"Zx bbb Yxa"}));
    utassert(rec.CallIs(4, {"Zx bbb Yxab"}));
    view.input->highlighter = {};
    InputViewFree(&view);
}

// state.rs test_ime_composition_undoes_as_one_unit: marking, refining, then
// committing undoes as a single unit.
static void ImeCompositionUndoesAsOneUnit() {
    InputView view = InputViewBuildTextarea(
        [](InputState* s, App*) { InputDefaultValue(s, StrL("")); });
    Selection one = {1, 1};
    Selection two = {2, 2};
    MarkB(view, "n", &one);
    MarkB(view, "ni", &two);
    ViewTypeText(view, "\xE4\xBD\xA0");
    utassert(ViewValueIs(view, "\xE4\xBD\xA0"));

    // The entire composition is one undo transaction.
    utassert(len(view.input->undo.undos) == 1);

    UndoB(view);
    utassert(ViewValueIs(view, ""));

    RedoB(view);
    utassert(ViewValueIs(view, "\xE4\xBD\xA0"));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_edit_after_composition_is_separate_undo: a keystroke right
// after a committed composition is its own undo entry.
static void EditAfterCompositionIsSeparateUndo() {
    InputView view = InputViewBuildTextarea(
        [](InputState* s, App*) { InputDefaultValue(s, StrL("")); });
    Selection one = {1, 1};
    MarkB(view, "n", &one);
    ViewTypeText(view, "\xE4\xBD\xA0");
    utassert(ViewValueIs(view, "\xE4\xBD\xA0"));
    utassert(len(view.input->undo.undos) == 1);

    // Typing after the commit is a distinct transaction.
    ViewTypeText(view, "x");
    utassert(ViewValueIs(view, "\xE4\xBD\xA0x"));
    utassert(len(view.input->undo.undos) == 2);

    UndoB(view);
    utassert(ViewValueIs(view, "\xE4\xBD\xA0"));
    UndoB(view);
    utassert(ViewValueIs(view, ""));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_composition_cancel_via_unmark_does_not_leak: cancelling a
// composition with unmark_text closes its transaction, so it cannot
// swallow a later edit.
static void CompositionCancelViaUnmarkDoesNotLeak() {
    InputView view = InputViewBuildTextarea(
        [](InputState* s, App*) { InputDefaultValue(s, StrL("")); });
    Selection one = {1, 1};
    MarkB(view, "n", &one);
    InputUnmarkText(view.input, view.app, view.win);
    int afterCancel = len(view.input->undo.undos);

    // A later edit is recorded independently.
    ViewTypeText(view, "x");
    utassert(len(view.input->undo.undos) == afterCancel + 1);
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_set_selected_range_clips_to_utf8_boundaries.
static void SetSelectedRangeClipsToUtf8Boundaries() {
    InputView view = InputViewBuild(
        [](InputState* s, App*) { InputDefaultValue(s, StrL("\xC3\xA9x")); });
    SetSelectedRangeB(view, 0, 1);
    utassert(ViewRangeIs(view, 0, 2));
    ViewAct(view, InputAction::Copy);

    SetSelectedRangeB(view, 1, 1);
    utassert(ViewRangeIs(view, 0, 0));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_is_composing_lifecycle.
static void IsComposingLifecycle() {
    InputView view = InputViewBuild(
        [](InputState* s, App*) { InputDefaultValue(s, StrL("hello")); });
    InputState* s = view.input;
    utassert(!InputIsComposing(s));

    Selection two = {2, 2};
    MarkB(view, "ni", &two);
    utassert(InputIsComposing(s));
    utassert(InputMarkedRange(s, nullptr));
    InputReplaceTextInRange(s, view.app, view.win, nullptr,
                            StrL("\xE4\xBD\xA0"));
    utassert(!InputIsComposing(s));
    utassert(!InputMarkedRange(s, nullptr));

    Selection three = {3, 3};
    MarkB(view, "hao", &three);
    utassert(InputIsComposing(s));
    InputUnmarkText(s, view.app, view.win);
    utassert(!InputIsComposing(s));
    utassert(!InputMarkedRange(s, nullptr));

    Selection one = {1, 1};
    MarkB(view, "a", &one);
    utassert(InputIsComposing(s));
    MarkB(view, "");
    utassert(!InputIsComposing(s));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_ime_selection_is_relative_to_replacement_start.
static void ImeSelectionIsRelativeToReplacementStart() {
    InputView view = InputViewBuild([](InputState* s, App*) {
        InputDefaultValue(s, StrL("\xE4\xBD\xA0\xE5\xA5\xBD "));
    });
    SetSelectedRangeB(view, 7, 7);
    Selection one = {1, 1};
    Selection two = {2, 2};
    MarkB(view, "s", &one);
    MarkB(view, "sh", &two);

    utassert(ViewValueIs(view, "\xE4\xBD\xA0\xE5\xA5\xBD sh"));
    utassert(ViewRangeIs(view, 9, 9));
    Selection marked = {};
    utassert(InputMarkedRange(view.input, &marked));
    utassert(marked.start == 7 && marked.end == 9);
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_undo_manager_composition_is_one_undo_group.
static void UndoManagerCompositionIsOneUndoGroup() {
    InputView view = InputViewBuild();
    InputSetValue(view.input, StrL("a"));
    MarkB(view, "s");
    MarkB(view, "sh");
    ViewTypeText(view, "\xE6\x98\xAF");
    utassert(ViewValueIs(view, "a\xE6\x98\xAF"));

    UndoB(view);
    utassert(ViewValueIs(view, "a"));
    RedoB(view);
    utassert(ViewValueIs(view, "a\xE6\x98\xAF"));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_undo_manager_consecutive_compositions_are_separate_groups.
static void UndoManagerConsecutiveCompositionsAreSeparateGroups() {
    InputView view = InputViewBuild();
    // First composition: "jin" -> "今天".
    MarkB(view, "j");
    MarkB(view, "jin");
    ViewTypeText(view, "\xE4\xBB\x8A\xE5\xA4\xA9");
    // Second composition: "wo" -> "我们".
    MarkB(view, "w");
    MarkB(view, "wo");
    ViewTypeText(view, "\xE6\x88\x91\xE4\xBB\xAC");
    utassert(
        ViewValueIs(view, "\xE4\xBB\x8A\xE5\xA4\xA9\xE6\x88\x91\xE4\xBB\xAC"));
    utassert(ViewRangeIs(view, 12, 12));

    UndoB(view);
    utassert(ViewValueIs(view, "\xE4\xBB\x8A\xE5\xA4\xA9"));
    utassert(ViewRangeIs(view, 6, 6));

    UndoB(view);
    utassert(ViewValueIs(view, ""));
    utassert(ViewRangeIs(view, 0, 0));

    RedoB(view);
    utassert(ViewValueIs(view, "\xE4\xBB\x8A\xE5\xA4\xA9"));
    utassert(ViewRangeIs(view, 6, 6));

    RedoB(view);
    utassert(
        ViewValueIs(view, "\xE4\xBB\x8A\xE5\xA4\xA9\xE6\x88\x91\xE4\xBB\xAC"));
    utassert(ViewRangeIs(view, 12, 12));
    Flush(view);
    InputViewFree(&view);
}

// `state.undo_manager.set_pending_intent(intent)`.
static void SetPendingIntentB(const InputView& v, EditIntent intent) {
    v.input->undo.hasPendingIntent = true;
    v.input->undo.pendingIntent = intent;
}

// state.rs test_undo_manager_typing_after_composition_is_a_separate_group.
static void UndoManagerTypingAfterCompositionIsASeparateGroup() {
    InputView view = InputViewBuild();
    MarkB(view, "n");
    ViewTypeText(view, "\xE4\xBD\xA0");
    SetPendingIntentB(view, EditIntent::Typing);
    ViewTypeText(view, "a");
    SetPendingIntentB(view, EditIntent::Typing);
    ViewTypeText(view, "b");
    utassert(ViewValueIs(view,
                         "\xE4\xBD\xA0"
                         "ab"));

    UndoB(view);
    utassert(ViewValueIs(view, "\xE4\xBD\xA0"));

    UndoB(view);
    utassert(ViewValueIs(view, ""));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_undo_manager_composition_cancel_leaves_no_entry.
static void UndoManagerCompositionCancelLeavesNoEntry() {
    InputView view = InputViewBuild();
    InputSetValue(view.input, StrL("a"));
    MarkB(view, "s");
    MarkB(view, "");

    utassert(ViewValueIs(view, "a"));
    utassert(len(view.input->undo.undos) == 0);
    Flush(view);
    InputViewFree(&view);
}

// `state.replace_text_in_range(Some(start..end), text, ..)`. Rust's range is
// in the UTF-16 offsets its platform input handler speaks; the engine here
// takes bytes, so the callers below name the same characters in bytes.
static void ViewRewrite(const InputView& v, int start, int end,
                        const char* text) {
    Selection range = {start, end};
    InputReplaceTextInRange(v.input, v.app, v.win, &range, Str(text));
}

// state.rs test_undo_manager_ime_rewrites_of_typed_char_are_one_group: the
// macOS Korean IME rewrites the character it just inserted. The text is
// U+00E9 and a space, then the jamo and syllables of U+D55C U+AE00.
static void UndoManagerImeRewritesOfTypedCharAreOneGroup() {
    InputView view = InputViewBuild();
    InputSetValue(view.input, StrL("\xC3\xA9 "));
    SetSelectedRangeB(view, 3, 3);
    // g k s r m f: U+314E -> U+D558 -> U+D55C, then U+3131 -> U+ADF8 ->
    // U+AE00.
    ViewTypeText(view, "\xE3\x85\x8E");
    ViewRewrite(view, 3, 6, "\xED\x95\x98");
    ViewRewrite(view, 3, 6, "\xED\x95\x9C");
    ViewTypeText(view, "\xE3\x84\xB1");
    ViewRewrite(view, 6, 9, "\xEA\xB7\xB8");
    ViewRewrite(view, 6, 9, "\xEA\xB8\x80");
    utassert(ViewValueIs(view, "\xC3\xA9 \xED\x95\x9C\xEA\xB8\x80"));
    utassert(len(view.input->undo.undos) == 1);

    UndoB(view);
    utassert(ViewValueIs(view, "\xC3\xA9 "));
    utassert(ViewRangeIs(view, 3, 3));

    RedoB(view);
    utassert(ViewValueIs(view, "\xC3\xA9 \xED\x95\x9C\xEA\xB8\x80"));
    utassert(ViewRangeIs(view, 9, 9));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_undo_manager_rewrite_after_cursor_movement_is_separate.
static void UndoManagerRewriteAfterCursorMovementIsSeparate() {
    InputView view = InputViewBuild();
    ViewTypeText(view, "c");
    ViewTypeText(view, "e");
    ViewAct(view, InputAction::MoveLeft);
    ViewAct(view, InputAction::MoveRight);
    // U+00E9.
    ViewRewrite(view, 1, 2, "\xC3\xA9");
    utassert(ViewValueIs(view, "c\xC3\xA9"));

    UndoB(view);
    utassert(ViewValueIs(view, "ce"));
    UndoB(view);
    utassert(ViewValueIs(view, ""));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_undo_manager_selection_restored_by_undo_and_redo.
static void UndoManagerSelectionRestoredByUndoAndRedo() {
    InputView view = InputViewBuild();
    InputSetValue(view.input, StrL("abc"));
    SetSelectedRangeB(view, 1, 2);
    ViewTypeText(view, "X");

    UndoB(view);
    utassert(ViewValueIs(view, "abc"));
    utassert(ViewRangeIs(view, 1, 2));

    RedoB(view);
    utassert(ViewValueIs(view, "aXc"));
    utassert(ViewRangeIs(view, 2, 2));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_undo_manager_forward_delete_restores_cursor.
static void UndoManagerForwardDeleteRestoresCursor() {
    InputView view = InputViewBuild();
    InputSetValue(view.input, StrL("abc"));
    SetSelectedRangeB(view, 1, 1);
    ViewAct(view, InputAction::Delete);

    UndoB(view);
    utassert(ViewValueIs(view, "abc"));
    utassert(ViewRangeIs(view, 1, 1));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_undo_manager_selection_movement_preserves_redo.
static void UndoManagerSelectionMovementPreservesRedo() {
    InputView view = InputViewBuild();
    ViewTypeText(view, "ab");
    UndoB(view);
    SetSelectedRangeB(view, 0, 0);
    RedoB(view);
    utassert(ViewValueIs(view, "ab"));

    UndoB(view);
    ViewTypeText(view, "x");
    RedoB(view);
    utassert(ViewValueIs(view, "x"));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_undo_manager_noop_edit_preserves_redo.
static void UndoManagerNoopEditPreservesRedo() {
    InputView view = InputViewBuild();
    ViewTypeText(view, "a");
    InputMoveTo(view.input, view.app, view.win, 0);
    ViewTypeText(view, "");
    UndoB(view);
    utassert(ViewValueIs(view, ""));
    RedoB(view);
    utassert(ViewValueIs(view, "a"));
    utassert(InputCursor(view.input) == 1);
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_cursor_round_trip_stops_typing_coalescing.
static void CursorRoundTripStopsTypingCoalescing() {
    InputView view = InputViewBuild();
    ViewTypeText(view, "a");
    ViewAct(view, InputAction::MoveLeft);
    ViewAct(view, InputAction::MoveRight);
    ViewTypeText(view, "b");

    UndoB(view);
    utassert(ViewValueIs(view, "a"));
    UndoB(view);
    utassert(ViewValueIs(view, ""));
    Flush(view);
    InputViewFree(&view);
}

// state.rs
// test_undo_manager_noop_edit_breaks_coalescing_without_clearing_history.
static void UndoManagerNoopEditBreaksCoalescingWithoutClearingHistory() {
    InputView view = InputViewBuild();
    ViewTypeText(view, "alpha");
    ViewTypeText(view, "");
    ViewTypeText(view, "beta");
    utassert(ViewValueIs(view, "alphabeta"));

    UndoB(view);
    utassert(ViewValueIs(view, "alpha"));
    UndoB(view);
    utassert(ViewValueIs(view, ""));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_undo_manager_masked_redo_restores_actual_cursor.
static void UndoManagerMaskedRedoRestoresActualCursor() {
    InputView view = InputViewBuild([](InputState* s, App*) {
        InputSetMaskPattern(s, MaskPatternNumber(','));
    });
    InputSetValue(view.input, StrL("12345"));
    SetSelectedRangeB(view, 2, 2);
    ViewTypeText(view, "9");
    Selection afterEdit = view.input->selectedRange;
    utassert(afterEdit.end != len(InputValue(view.input)));

    UndoB(view);
    RedoB(view);
    utassert(ViewRangeIs(view, afterEdit.start, afterEdit.end));
    Flush(view);
    InputViewFree(&view);
}

static void RunWindowTestsB() {
    UndoManagerCoalescesAdjacentTypingTransactions();
    ZeroUndoGroupIntervalSplitsTyping();
    UndoManagerCursorMovementSplitsTyping();
    UndoManagerSplitsBackwardAndForwardDelete();
    UndoManagerCoalescesDirectionalCharacterDeletes();
    UndoManagerAtomicPasteIsolatedFromTyping();
    UndoManagerProgrammaticInsertIsAtomic();
    UndoManagerSelectionRoundTripSplitsTyping();
    UndoManagerEnterIsAtomic();
    UndoManagerSingleLineReturnCommitsTheTypingSession();
    UndoManagerSubmitOnEnterCommitsTheTextareaSession();
    TextareaSecondaryEnterSubmitsWithoutInsertingNewline();
    CursorMovesSelectsAndDeletesWholeGraphemes();
    UndoManagerBlurCommitsTheTypingSession();
    UndoManagerKeepsRapidLinesInDistinctTransactions();
    UndoManagerCoalescesLongUnicodeTypingWithoutATimer();
    UndoManagerLongMultilineSequenceHasStructuralBoundaries();
    MaskedInputKeepsItsValueOutOfTheClipboard();
    MaskedInputCollapsesWordBoundaries();
    MaskedInputDisablesTheCopyContextMenuItems();
    UndoManagerCutAndRepeatedPastesAreDistinctTransactions();
    UndoManagerWordAndLineDeletesDoNotCoalesce();
    UndoManagerMultilineReplacementIsOneAtomicTransaction();
    UndoManagerCompositionIsolatedFromLongTyping();
    UnmarkReportsTheKeptPreeditAsOneChange();
    UnmarkNotifiesWhenClearingMarkedRange();
    BlurCommitsImeComposition();
    InputDecorationsFollowEditsAndRender();
    MisspelledWordsAreFoundCorrectedAndLearned();
    InputDecorationWeightShapesCaretAndHitTesting();
    TextareaDecorationsFollowEditsAndRender();
    TextareaDecorationWeightShapesCaretAndHitTesting();
    BoldAndItalicDecorationsWrapAtTheWidthTheyAreDrawn();
    AutoGrowTakesTheRowsThatBoldTextWrapsTo();
    TextareaDecorationFontStyleShapesCaretAndHitTesting();
    SettingTokensPreservesTextSelectionAndHistory();
    SettingTokensRefreshesTheirLaidOutBounds();
    UndoManagerSelectedReplacementIsAtomic();
    NumberInputLeadingDotEditable();
    NumberInputEscapeInvalidText();
    SetValueSingleLineCaretAtEndViewAtStart();
    SetValueClearsUndoAndRedo();
    ReplaceAllSingleLine();
    SingleLineRemovesNewlines();
    SingleLineNumberPasteStillDropsLineBreaks();
    SingleLineRemovesTabs();
    ReplaceAllMultiLine();
    ReplaceAllPreservesUndoHistory();
    ReplaceAllCodeEditor();
    SetSelectedRange();
    ReplaceTextInRangesSingleEdit();
    ReplaceTextInRangesMultiEditTransaction();
    ReplaceTextInRangesDrivesTheHighlighterOnce();
    ImeCompositionUndoesAsOneUnit();
    EditAfterCompositionIsSeparateUndo();
    CompositionCancelViaUnmarkDoesNotLeak();
    SetSelectedRangeClipsToUtf8Boundaries();
    IsComposingLifecycle();
    ImeSelectionIsRelativeToReplacementStart();
    UndoManagerCompositionIsOneUndoGroup();
    UndoManagerConsecutiveCompositionsAreSeparateGroups();
    UndoManagerTypingAfterCompositionIsASeparateGroup();
    UndoManagerCompositionCancelLeavesNoEntry();
    UndoManagerImeRewritesOfTypedCharAreOneGroup();
    UndoManagerRewriteAfterCursorMovementIsSeparate();
    UndoManagerSelectionRestoredByUndoAndRedo();
    UndoManagerForwardDeleteRestoresCursor();
    UndoManagerSelectionMovementPreservesRedo();
    UndoManagerNoopEditPreservesRedo();
    CursorRoundTripStopsTypingCoalescing();
    UndoManagerNoopEditBreaksCoalescingWithoutClearingHistory();
    UndoManagerMaskedRedoRestoresActualCursor();
}

// ─── state.rs window tests, part C ──────────────────────────────────────
//
// From test_unfold_at
// up to test_enter_split_respects_smart_indent_off, in the order mod tests has
// them. Each port keeps the Rust test's name in the comment above it.
//

// state.rs test_unfold_at: unfolding at a position opens exactly the folds
// that hide it. A position on a fold's own first or last line is visible,
// so either of them opens nothing. Nested folds all open at once, sibling
// folds stay closed, and the opened ranges stay fold candidates.
static void UnfoldAt() {
    InputView view = InputViewNew();
    InputState* s = view.input;
    // An outer fold over lines 0..=5, a fold nested inside it, and a
    // sibling fold that must never be touched.
    InputSetValue(s, StrL("a\nb\nc\nd\ne\nf\ng\nh\ni\nj\nk\nl"));
    FoldRange ranges[3] = {};
    ranges[0].startLine = 0;
    ranges[0].endLine = 5;
    ranges[1].startLine = 2;
    ranges[1].endLine = 4;
    ranges[2].startLine = 7;
    ranges[2].endLine = 10;
    InputSetFoldCandidates(s, ranges, 3);
    FoldMapSetFolded(&s->folds, 0, true);
    FoldMapSetFolded(&s->folds, 2, true);
    FoldMapSetFolded(&s->folds, 7, true);
    FoldMapRebuild(&s->folds, InputLinesLen(s));
    Flush(view);

    // The outer fold's own first and last line stay visible, so neither
    // position opens anything.
    const int kOwnLines[] = {0, 5};
    for (int line : kOwnLines) {
        utassert(!FoldMapLineHidden(&s->folds, line));
        utassert(!InputUnfoldAt(s, view.app, view.win, {line, 0}));
        Flush(view);
        utassert(FoldMapIsFolded(&s->folds, 0));
        utassert(FoldMapIsFolded(&s->folds, 2));
        utassert(FoldMapIsFolded(&s->folds, 7));
    }

    // Line 3 is hidden by both the outer and the nested fold, so both open;
    // the sibling fold does not.
    utassert(InputUnfoldAt(s, view.app, view.win, {3, 0}));
    Flush(view);
    utassert(!FoldMapLineHidden(&s->folds, 3));
    utassert(!FoldMapIsFolded(&s->folds, 0));
    utassert(!FoldMapIsFolded(&s->folds, 2));
    utassert(FoldMapIsFolded(&s->folds, 7));
    // The opened ranges are still candidates for refolding.
    utassert(FoldMapIsCandidate(&s->folds, 0));
    utassert(FoldMapIsCandidate(&s->folds, 2));

    // Nothing is hidden there any more, so a second call is a no-op.
    utassert(!InputUnfoldAt(s, view.app, view.win, {3, 0}));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_blur_keeps_decorations: losing focus hides the hover popover
// but keeps the decorations. Both used to be dropped by one call, so
// clicking away threw away decorations the application had installed and
// never asked to remove.
static bool TreeHasSpanColor(El* e, Rgba color) {
    if (!e) {
        return false;
    }
    for (int i = 0; i < e->nSpans; i++) {
        if (e->spans && e->spans[i].color.r == color.r &&
            e->spans[i].color.g == color.g && e->spans[i].color.b == color.b &&
            e->spans[i].color.a == color.a) {
            return true;
        }
    }
    for (El* child = e->first; child; child = child->next) {
        if (TreeHasSpanColor(child, color)) {
            return true;
        }
    }
    return false;
}

// TextareaMode::Extras is (). A textarea does not own a decoration
// collection, and one is not painted over its plain text.
static void TextareaHasNoDecorationExtras() {
    InputView view = InputViewBuildTextarea();
    InputState* s = view.input;
    InputSetValue(s, StrL("hello textarea"));
    TextSpan marked;
    marked.color = Rgba{1, 2, 3, 255};
    TextDecoration decoration = TextDecoration::New({0, 5}, marked);
    TextDecorationCollection collection =
        InputCreateDecorationsCollection(s, &decoration, 1);
    utassert(!collection.IsValid());
    Arena* a = ArenaNew();
    Ctx cx = {view.app, view.win, a, {}};
    // Soft wrap defers the rows until prepaint. Building them here is the
    // same Textarea::New the prepaint calls once the column has a width.
    s->wrap.buildingRows = true;
    El* row = Textarea::New(&cx, s);
    s->wrap.buildingRows = false;
    utassert(!TreeHasSpanColor(row, marked.color));
    ArenaDelete(a);
    InputViewFree(&view);
}

static void BlurKeepsDecorations() {
    InputView view = InputViewNew();
    InputState* s = view.input;
    InputSetValue(s, StrL("select 1"));
    TextSpan bold;
    // HighlightStyle { font_weight: BOLD }. A TextSpan carries no weight (it
    // would reshape the run), so a colour stands in for the style.
    bold.color = Rgb(1, 2, 3);
    TextDecoration first = TextDecoration::New({0, 6}, bold);
    TextDecorationCollection collection =
        InputCreateDecorationsCollection(s, &first, 1);
    InputPresentHover(s, {0, 6}, StrL("docs"));
    utassert(len(s->hoverText) > 0);

    InputFocus(s, view.app, view.win);
    InputBlur(s, view.app, view.win);

    // "blur should hide the hover popover"
    utassert(len(s->hoverText) == 0);
    // "blur must not discard decorations"
    TextSpan spans[4] = {};
    utassert(InputDecorationSpans(s, spans, 4) > 0);
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_kind_does_not_follow_the_row_count: the mode marker is the
// only source of truth for the kind of input. An auto-growing textarea
// capped at one row used to report itself as single-line, because the
// answer was derived from the row counts.
static void KindDoesNotFollowTheRowCount() {
    InputView view = InputViewBuildTextarea([](InputState* s, App*) {
        s->mode.kind = LayoutModeKind::AutoGrow;
        s->mode.minRows = 1;
        s->mode.maxRows = 1;
        LayoutModeSetRows(&s->mode, 1);
    });
    utassert(InputIsMultiLine(view.input));
    utassert(!InputIsSingleLine(view.input));
    utassert(view.input->mode.kind != LayoutModeKind::CodeEditor);
    InputViewFree(&view);
}

// state.rs test_soft_wrap_is_enabled_by_default: soft wrap is on by
// default, for every mode that can wrap.
static void SoftWrapIsEnabledByDefault() {
    InputView textarea = InputViewBuildTextarea();
    utassert(textarea.input->softWrap);
    InputViewFree(&textarea);

    InputView editor = InputViewNew();
    utassert(editor.input->softWrap);
    InputViewFree(&editor);
}

// state.rs parse_cursor_spec: `(text, cursor_offsets)`. Non-empty lines are
// joined with `\n` plus a trailing `\n`. `|` marks a cursor. Leading
// whitespace is kept, so a spec can express indentation.
static Str ParseCursorSpecC(Arena* a, const char* spec, Vec<int>* offsets) {
    StrBuilder text(a);
    int lineIdx = 0;
    const char* p = spec;
    while (*p) {
        const char* end = p;
        while (*end && *end != '\n') {
            end++;
        }
        if (end > p) {
            if (lineIdx > 0) {
                text.AppendChar('\n');
            }
            int lineStart = len(text);
            int at = 0;
            for (const char* c = p; c < end; c++) {
                if (*c == '|') {
                    VecAppend(*offsets, lineStart + at);
                } else {
                    text.AppendChar(*c);
                    at++;
                }
            }
            lineIdx++;
        }
        p = *end ? end + 1 : end;
    }
    text.AppendChar('\n');
    return text.TakeStr();
}

// state.rs setup_cursors: the text and the cursors from a spec. The first is
// the active one, as Selections::replace_all leaves it.
static void SetupCursorsC(const InputView& v, const char* spec) {
    Arena* a = ArenaNew();
    Vec<int> offsets;
    Str text = ParseCursorSpecC(a, spec, &offsets);
    InputSetValue(v.input, text);
    InputState* s = v.input;
    VecClear(s->extraCursors);
    for (int i = 0; i < len(offsets); i++) {
        if (i == 0) {
            s->selectedRange = {offsets[i], offsets[i]};
            s->selectionReversed = false;
            continue;
        }
        CursorSelection c;
        c.range = {offsets[i], offsets[i]};
        VecAppend(s->extraCursors, c);
    }
    VecReset(offsets);
    ArenaDelete(a);
    Flush(v);
}

static void SortIntsC(Vec<int>* v) {
    for (int i = 1; i < len(v); i++) {
        for (int j = i; j > 0 && (*v)[j - 1] > (*v)[j]; j--) {
            int t = (*v)[j];
            (*v)[j] = (*v)[j - 1];
            (*v)[j - 1] = t;
        }
    }
}

// state.rs assert_cursors: the text and the cursor positions match a spec.
static bool CursorsAreC(const InputView& v, const char* spec) {
    Arena* a = ArenaNew();
    Vec<int> want;
    Str text = ParseCursorSpecC(a, spec, &want);
    SortIntsC(&want);
    Vec<int> have;
    VecAppend(have, InputCursor(v.input));
    for (int i = 0; i < len(v.input->extraCursors); i++) {
        VecAppend(have, v.input->extraCursors[i].Cursor());
    }
    SortIntsC(&have);
    bool ok = base::StrEq(InputValue(v.input), text) && len(have) == len(want);
    for (int i = 0; ok && i < len(have); i++) {
        ok = have[i] == want[i];
    }
    VecReset(want);
    VecReset(have);
    ArenaDelete(a);
    return ok;
}

// The selections in Selections::iter order: the active one first.
static bool SelectionsAreC(const InputView& v, const Selection* want, int n) {
    if (InputCursorCount(v.input) != n || n <= 0) {
        return false;
    }
    if (v.input->selectedRange.start != want[0].start ||
        v.input->selectedRange.end != want[0].end) {
        return false;
    }
    for (int i = 1; i < n; i++) {
        const Selection& r = v.input->extraCursors[i - 1].range;
        if (r.start != want[i].start || r.end != want[i].end) {
            return false;
        }
    }
    return true;
}

// Where row `row`, column `col` of the editor was painted, at the middle of
// its line: the run's origin, the x the first row's text reaches at that
// column, and `row + 0.5` lines down. Rust reads the same off last_layout
// (`line_number_width + position_for_index(..).x`).
static Point PositionC(const InputView& v, int row, int col) {
    const InputState* s = v.input;
    Str line0 = InputSliceLine(s, 0);
    if (col > len(line0)) {
        col = len(line0);
    }
    Size prefix = MeasureText(&v.win->paint, Str(line0.s, col), s->lastFont, 0,
                              false, s->lastFontWord);
    float x = s->lastBounds.x + (col > 0 ? prefix.w : 0.f);
    float y = s->lastBounds.y + s->lastLineH * ((float)row + 0.5f);
    return {x, y};
}

// state.rs test_alt_drag_selects_a_block_and_replaces_each_row.
static void AltDragSelectsABlockAndReplacesEachRow() {
    InputView view = InputViewNew();
    Modifiers mods[3] = {};
    int nMods = 0;
    mods[nMods].alt = true;
    nMods++;
    mods[nMods].alt = true;
    mods[nMods].shift = true;
    nMods++;
#if GPUI_OS_LINUX
    mods[nMods].alt = true;
    mods[nMods].control = true;
    nMods++;
#endif
    for (int m = 0; m < nMods; m++) {
        Modifiers modifiers = mods[m];
        SetupCursorsC(view, "|abcd\nabcd\nabcd");
        InputFocus(view.input, view.app, view.win);
        Flush(view);
        Point start = PositionC(view, 0, 1);
        Point end = PositionC(view, 2, 3);
        // Land inside the third column instead of exactly on its trailing
        // glyph boundary, where pixel rounding can select the next column.
        end.x -= 0.5f;
        // A cached Ctrl-hover definition must not steal a column gesture.
        HoverDefinition& def = view.input->hoverDef;
        def.symbolRange = {0, 4};
        VecClear(def.locations);
        DefinitionLink link;
        link.uri = StrL("file:///tmp/column-selection.rs");
        VecAppend(def.locations, link);
        Flush(view);
        TestSimulateMouseDown(view.win, start, MouseButton::Left, modifiers);
        TestSimulateMouseMove(view.win, end, true, MouseButton::Left,
                              modifiers);
        TestSimulateMouseUp(view.win, end, MouseButton::Left, modifiers);
        Selection want[3] = {{1, 3}, {6, 8}, {11, 13}};
        utassert(SelectionsAreC(view, want, 3));
        // Moving after release must leave the block intact.
        TestSimulateMouseMove(view.win, start, false, MouseButton::Left,
                              modifiers);
        TestSimulateKeystrokes(view.win, "x");
        utassert(CursorsAreC(view, "ax|d\nax|d\nax|d"));
        VecClear(view.input->hoverDef.locations);
    }
    InputViewFree(&view);
}

// state.rs test_alt_drag_extends_upward_from_an_existing_cursor.
static void AltDragExtendsUpwardFromAnExistingCursor() {
    InputView view = InputViewNew();
    SetupCursorsC(view, "abcd\nabcd\na|bcd");
    InputFocus(view.input, view.app, view.win);
    Flush(view);
    Point start = PositionC(view, 2, 1);
    Point end = PositionC(view, 0, 1);
    Modifiers modifiers = {};
    modifiers.alt = true;
    TestSimulateMouseDown(view.win, start, MouseButton::Left, modifiers);
    TestSimulateMouseMove(view.win, end, true, MouseButton::Left, modifiers);
    TestSimulateMouseUp(view.win, end, MouseButton::Left, modifiers);
    utassert(CursorsAreC(view, "a|bcd\na|bcd\na|bcd"));
    InputViewFree(&view);
}

// state.rs test_alt_drag_over_a_short_row_keeps_the_block_width: drag from
// row 0 column 1 down to row 1, at the x of row 0's column 5. Row 1 only has
// two characters, so the pointer ends past its end.
// The code editor in a monospace face. A column past a short row's end is
// counted in space widths (columns_past_line_end), so the block keeps its
// width only where every glyph is a space wide — which Rust's test text
// system answers for every face, and a real one only for a monospace one.
struct MonoEditorRootC {
    InputState input;

    static El* Render(MonoEditorRootC* self, Ctx* cx) {
        InputState* s = &self->input;
        InputEditorStyle style;
        style.mono = true;
        El* frame = InputBase::New(cx, StrL("input-state"), true)
                        ->BindInput(s)
                        ->Flex1()
                        ->W(kFill)
                        ->H(kFill)
                        ->ClipY()
                        ->ScrollY(InputLayoutScrollY(s))
                        ->ScrollFromPath();
        if (!s->softWrap) frame->ScrollX(s->scrollX);
        return Div(cx->a)
            ->SizeFull()
            ->Child(frame->Child(gpui::Editor::New(cx, s, style)));
    }
};

static InputView InputViewMonoEditorC(float w = 1920, float h = 1080) {
    InputView v;
    v.app = TestAppNew();
    Entity<MonoEditorRootC> root = EntityNew<MonoEditorRootC>(v.app);
    v.input = &root.Get(v.app)->input;
    MakeCodeEditor(v.input);
    v.win = TestWindowOpen(v.app, root, w, h);
    return v;
}

static void AltDragOverAShortRowKeepsTheBlockWidth() {
    InputView view = InputViewMonoEditorC();
    SetupCursorsC(view, "abcdef\nab\nabcdef");
    InputFocus(view.input, view.app, view.win);
    Flush(view);
    Point start = PositionC(view, 0, 1);
    Point end = PositionC(view, 1, 5);
    Modifiers modifiers = {};
    modifiers.alt = true;
    modifiers.shift = true;
    TestSimulateMouseDown(view.win, start, MouseButton::Left, modifiers);
    TestSimulateMouseMove(view.win, end, true, MouseButton::Left, modifiers);
    TestSimulateMouseUp(view.win, end, MouseButton::Left, modifiers);
    // The short row is clipped to its own end; the long row keeps the full
    // span.
    Selection want[2] = {{1, 5}, {8, 9}};
    utassert(SelectionsAreC(view, want, 2));
    InputViewFree(&view);
}

// state.rs test_lost_mouse_release_ends_selection_on_plain_motion.
static void LostMouseReleaseEndsEditorSelectionOnPlainMotion() {
    InputView view = InputViewNew();
    SetupCursorsC(view, "|alpha bravo charlie delta");
    Bounds a = {}, b = {}, c = {};
    utassert(InputRangeToBounds(view.input, view.win, {0, 1}, &a));
    utassert(InputRangeToBounds(view.input, view.win, {6, 7}, &b));
    utassert(InputRangeToBounds(view.input, view.win, {18, 19}, &c));
    TestSimulateMouseDown(view.win, {a.CenterX(), a.CenterY()});
    TestSimulateMouseMove(view.win, {b.CenterX(), b.CenterY()}, true);
    Selection held = view.input->selectedRange;
    utassert(!held.IsEmpty() && view.input->selecting);
    TestSimulateMouseMove(view.win, {c.CenterX(), c.CenterY()});
    utassert(!view.input->selecting && !view.win->mouseDown);
    utassert(ViewRangeIs(view, held.start, held.end));
    TestSimulateMouseMove(view.win, {a.CenterX(), a.CenterY()});
    utassert(ViewRangeIs(view, held.start, held.end));
    InputViewFree(&view);
}

// state.rs test_alt_mouse_release_outside_editor_ends_column_selection.
static void AltMouseReleaseOutsideEditorEndsColumnSelection() {
    InputView view = InputViewNew();
    SetupCursorsC(view, "|abcd\nabcd");
    Point position = {view.input->lastBounds.x + 2.f,
                      view.input->lastBounds.y + view.input->lastLineH * 0.5f};
    Modifiers modifiers = {};
    modifiers.alt = true;
    TestSimulateMouseDown(view.win, position, MouseButton::Left, modifiers);
    TestSimulateMouseUp(view.win, {-100.f, -100.f}, MouseButton::Left,
                        modifiers);
    utassert(!view.input->selecting);
    utassert(!view.input->columnSelectStart.IsValid());
    InputViewFree(&view);
}

// state.rs test_consumed_keystrokes_keep_cursor_visible: copy consumes its
// shortcut without editing text or moving selections, and still keeps the
// caret lit.
static void ConsumedKeystrokesKeepCursorVisible() {
    InputView view = InputViewNew();
    SetupCursorsC(view, "a|b");
    InputFocus(view.input, view.app, view.win);
    BlinkPause(view.app, view.win, &view.input->blink);
    Flush(view);
    TestRunUntilParked(view.app);
    TestAdvanceClock(view.app, 300);
    TestRunUntilParked(view.app);
    utassert(!BlinkVisible(view.app, view.input->blink));
    for (int i = 0; i < 5; i++) {
#if GPUI_OS_MAC
        TestSimulateKeystrokes(view.win, "cmd-c");
#else
        TestSimulateKeystrokes(view.win, "ctrl-c");
#endif
        TestRunUntilParked(view.app);
        TestAdvanceClock(view.app, 200);
        TestRunUntilParked(view.app);
        utassert(BlinkVisible(view.app, view.input->blink));
    }
    InputViewFree(&view);
}

// state.rs test_mouse_down_shows_cursor_like_a_cursor_move. The press
// itself shows the caret, and a later press during the hidden phase
// shows it again and holds it for the idle delay.
static Point MouseDownCaretAt(const InputView& v, float offset) {
    const InputState* s = v.input;
    float lineH = s->lastLineH > 0 ? s->lastLineH : 20.f;
    // lastBounds is the first row's text, which is Rust's origin plus
    // line_number_width. `offset` is how far into that text the press is.
    return {s->lastBounds.x + offset, s->lastBounds.y + lineH * 0.5f};
}

static void MouseDownShowsCursorLikeACursorMove() {
    InputView view = InputViewNew();
    SetupCursorsC(view, "abcd|efgh");
    Point first = MouseDownCaretAt(view, 2.f);
    TestSimulateMouseDown(view.win, first);
    utassert(BlinkVisible(view.app, view.input->blink));
    TestSimulateMouseUp(view.win, first);
    TestAdvanceClock(view.app, 400);
    utassert(!BlinkVisible(view.app, view.input->blink));
    Point second = MouseDownCaretAt(view, 30.f);
    TestSimulateMouseDown(view.win, second);
    utassert(BlinkVisible(view.app, view.input->blink));
    TestAdvanceClock(view.app, 250);
    utassert(BlinkVisible(view.app, view.input->blink));
    TestSimulateMouseUp(view.win, second);
    InputViewFree(&view);
}

// state.rs test_multi_cursor_actions_reveal_hidden_carets: start each action
// in the hidden phase without depending on a key-down listener: actions and
// text input also arrive directly.
static void MultiCursorActionsRevealHiddenCarets() {
    InputView view = InputViewNew();
    SetupCursorsC(view, "ab\na|b\nab");
    for (int action = 0; action < 6; action++) {
        BlinkStop(view.app, view.win, &view.input->blink);
        BlinkStart(view.app, view.win, &view.input->blink);
        Flush(view);
        TestRunUntilParked(view.app);
        TestAdvanceClock(view.app, 500);
        TestRunUntilParked(view.app);
        utassert(!BlinkVisible(view.app, view.input->blink));

        switch (action) {
            case 0:
                ViewAct(view, InputAction::AddCursorAbove);
                break;
            case 1:
                ViewAct(view, InputAction::AddCursorBelow);
                break;
            case 2:
                ViewAct(view, InputAction::SelectUp);
                break;
            case 3:
                ViewAct(view, InputAction::SelectDown);
                break;
            case 4:
                ViewTypeText(view, "x");
                break;
            default:
                ViewAct(view, InputAction::Backspace);
                break;
        }
        utassert(BlinkVisible(view.app, view.input->blink));
        Flush(view);
    }
    InputViewFree(&view);
}

// state.rs test_multi_cursor_keyboard_dispatch.
static void MultiCursorKeyboardDispatch() {
    InputView view = InputViewNew();
    SetupCursorsC(view, "ab\na|b\nab");
    InputFocus(view.input, view.app, view.win);
    Flush(view);
#if GPUI_OS_MAC
    TestSimulateKeystrokes(view.win, "cmd-alt-up");
#elif GPUI_OS_WINDOWS
    TestSimulateKeystrokes(view.win, "ctrl-alt-up");
#else
    TestSimulateKeystrokes(view.win, "alt-shift-up");
#endif
    utassert(InputCursorCount(view.input) == 2);
#if GPUI_OS_MAC
    TestSimulateKeystrokes(view.win, "cmd-alt-down");
#elif GPUI_OS_WINDOWS
    TestSimulateKeystrokes(view.win, "ctrl-alt-down");
#else
    TestSimulateKeystrokes(view.win, "alt-shift-down");
#endif
    utassert(InputCursorCount(view.input) == 3);
    TestSimulateKeystrokes(view.win, "x");
    utassert(CursorsAreC(view, "ax|b\nax|b\nax|b"));
    InputViewFree(&view);
}

// state.rs test_multi_cursor_platform_word_selection_dispatch.
static void MultiCursorPlatformWordSelectionDispatch() {
    InputView view = InputViewNew();
    SetupCursorsC(view, "one |two\none |two");
    InputFocus(view.input, view.app, view.win);
    Flush(view);
#if GPUI_OS_MAC || GPUI_OS_LINUX
    TestSimulateKeystrokes(view.win, "alt-shift-right");
#else
    TestSimulateKeystrokes(view.win, "ctrl-shift-right");
#endif
    TestSimulateKeystrokes(view.win, "x");
    utassert(CursorsAreC(view, "one x|\none x|"));
    SetupCursorsC(view, "one two|\none two|");
#if GPUI_OS_MAC || GPUI_OS_LINUX
    TestSimulateKeystrokes(view.win, "alt-shift-left");
#else
    TestSimulateKeystrokes(view.win, "ctrl-shift-left");
#endif
    TestSimulateKeystrokes(view.win, "x");
    utassert(CursorsAreC(view, "one x|\none x|"));
    InputViewFree(&view);
}

// state.rs test_multi_cursor_horizontal_selection_dispatch (not macOS).
static void MultiCursorHorizontalSelectionDispatch() {
#if !GPUI_OS_MAC
    InputView view = InputViewNew();
    SetupCursorsC(view, "ab\na|b");
    InputFocus(view.input, view.app, view.win);
    Flush(view);
#if GPUI_OS_WINDOWS
    TestSimulateKeystrokes(view.win, "ctrl-alt-up");
#else
    TestSimulateKeystrokes(view.win, "alt-shift-up");
#endif
#if GPUI_OS_LINUX
    TestSimulateKeystrokes(view.win, "shift-right");
#else
    TestSimulateKeystrokes(view.win, "alt-shift-right");
#endif
    Selection first[2] = {{4, 5}, {1, 2}};
    utassert(SelectionsAreC(view, first, 2));
#if GPUI_OS_LINUX
    TestSimulateKeystrokes(view.win, "shift-left shift-left");
#else
    TestSimulateKeystrokes(view.win, "alt-shift-left alt-shift-left");
#endif
    Selection second[2] = {{3, 4}, {0, 1}};
    utassert(SelectionsAreC(view, second, 2));
    TestSimulateKeystrokes(view.win, "x");
    utassert(CursorsAreC(view, "x|b\nx|b"));
    InputViewFree(&view);
#endif
}

// state.rs test_multi_cursor_alt_click_dispatch.
static void MultiCursorAltClickDispatch() {
    InputView view = InputViewNew();
    SetupCursorsC(view, "a|b\nab\nab");
    InputFocus(view.input, view.app, view.win);
    Flush(view);
    Point position = {view.input->lastBounds.x + 2.f,
                      view.input->lastBounds.y + view.input->lastLineH * 1.5f};
    Modifiers modifiers = {};
    modifiers.alt = true;
    TestSimulateClick(view.win, position, modifiers);
    utassert(InputCursorCount(view.input) == 2);
    InputViewFree(&view);
}

// state.rs test_word_delete_undo_restores_caret.
static void WordDeleteUndoRestoresCaret() {
    InputView view = InputViewBuildTextarea();
    SetupCursorsC(view, "hello|");
    ViewAct(view, InputAction::DeleteToPreviousWordStart);
    ViewAct(view, InputAction::Undo);
    utassert(ViewRangeIs(view, 5, 5));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_merged_delete_undo_restores_all_carets.
static void MergedDeleteUndoRestoresAllCarets() {
    InputView view = InputViewBuildTextarea();
    SetupCursorsC(view, "a|b|c");
    ViewAct(view, InputAction::Backspace);
    ViewAct(view, InputAction::Undo);
    Flush(view);
    utassert(CursorsAreC(view, "a|b|c"));
    InputViewFree(&view);
}

// state.rs test_shift_end_respects_soft_wrap_end: with the caret at the end
// of a soft-wrapped row, shift-end selects to the end of the line. Rust
// sets the wrap width to 60px on the display map; the rows here wrap by
// the width the editor is laid out at, so the window is narrowed until the
// text column is 60px wide, and the wrap boundary is where a press at the
// right end of the first row lands.
static void ShiftEndRespectsSoftWrapEnd() {
    InputView view = InputViewNew();
    InputState* s = view.input;
    StrBuilder text;
    for (int i = 0; i < 30; i++) {
        text.Append(StrL("abcdef "));
    }
    Str value = text.TakeStr();
    InputSetValue(s, value);
    StrFree(value);
    Flush(view);
    float textLeft = s->lastBounds.x;
    TestSimulateResize(view.win, textLeft + 60.f, 1080.f);
    TestDraw(view.win);
    bool affinity = false;
    int boundary =
        InputIndexForPosition(s, &view.win->paint, textLeft + 59.f,
                              s->lastBounds.y + s->lastLineH * 0.5f, &affinity);
    // assert!(line.wrapped_lines.len() > 1)
    utassert(boundary > 0 && boundary < len(InputValue(s)));
    InputMoveToWithAffinity(s, view.app, view.win, boundary, true);
    ViewAct(view, InputAction::SelectToEndOfLine);
    utassert(ViewRangeIs(view, boundary, len(InputValue(s))));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_outdent_unindented_unicode_is_unchanged: `outdent(false)` is
// the inline outdent (shift-tab), `outdent(true)` the block one (ctrl-[).
static void OutdentUnindentedUnicodeIsUnchanged() {
    InputView view = InputViewBuildTextarea();
    SetupCursorsC(view, "|\xE4\xBD\xA0\xE5\xA5\xBD\n|\xE4\xB8\x96\xE7\x95\x8C");
    ViewAct(view, InputAction::OutdentInline);
    ViewAct(view, InputAction::Outdent);
    Flush(view);
    utassert(CursorsAreC(
        view, "|\xE4\xBD\xA0\xE5\xA5\xBD\n|\xE4\xB8\x96\xE7\x95\x8C"));
    InputViewFree(&view);
}

static bool IsCharBoundaryC(Str text, int offset) {
    if (offset <= 0 || offset >= len(text)) {
        return offset == 0 || offset == len(text);
    }
    return ((uint8_t)text.s[offset] & 0xC0) != 0x80;
}

// state.rs test_column_selection_stays_on_unicode_boundaries.
static void ColumnSelectionStaysOnUnicodeBoundaries() {
    InputView view = InputViewBuildTextarea();
    SetupCursorsC(view, "ab\n\xE4\xBD\xA0\xE5\xA5\xBD\ncd");
    InputBuildColumnarSelection(view.input, view.app, view.win, {1, 0},
                                {11, 0});
    Str text = InputValue(view.input);
    utassert(IsCharBoundaryC(text, view.input->selectedRange.start));
    utassert(IsCharBoundaryC(text, view.input->selectedRange.end));
    for (int i = 0; i < len(view.input->extraCursors); i++) {
        const Selection& r = view.input->extraCursors[i].range;
        utassert(IsCharBoundaryC(text, r.start));
        utassert(IsCharBoundaryC(text, r.end));
    }
    ViewTypeText(view, "X");
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_editor_decorations_follow_typing: an editor's own text
// decorations move with an edit before them.
static void EditorDecorationsFollowTyping() {
    InputView view = InputViewNew();
    InputState* s = view.input;
    InputSetValue(s, StrL("abc def"));
    TextDecoration word = TextDecoration::New({4, 7}, TextSpan{});
    TextDecorationCollection collection =
        InputCreateDecorationsCollection(s, &word, 1);
    InputSetSelectedRange(s, view.app, view.win, 0, 0);
    InputReplaceTextInRange(s, view.app, view.win, nullptr, StrL("X"));
    TextSpan layers[4] = {};
    utassert(InputDecorationSpans(s, layers, 4) == 1);
    utassert(layers[0].lo == 5 && layers[0].hi == 8);
    Flush(view);
    InputViewFree(&view);
}

// state.rs set_test_syntax_provider, with the provider answering one
// context everywhere (StringAllProvider, CommentAllProvider) and counting
// how often it was asked.
struct SyntaxProbeC {
    SyntaxContext answer = SyntaxContext::Code;
    int queries = 0;
};

static SyntaxContext SyntaxProbeContextAtC(void* data, Str, int) {
    SyntaxProbeC* probe = (SyntaxProbeC*)data;
    probe->queries++;
    return probe->answer;
}

static bool SyntaxProbeProviderC(void* data, Str, SyntaxContextProvider* out) {
    out->data = data;
    out->contextAt = &SyntaxProbeContextAtC;
    return true;
}

static void SetTestSyntaxProviderC(App* app, SyntaxProbeC* probe) {
    LanguageProvider provider;
    provider.data = probe;
    provider.syntaxContextProvider = &SyntaxProbeProviderC;
    InputSetLanguageProvider(app, provider);
}

// state.rs test_backspace_preserves_escaped_quote_terminator.
static void BackspacePreservesEscapedQuoteTerminator() {
    InputView view = InputViewNew();
    SyntaxProbeC strings;
    strings.answer = SyntaxContext::String;
    SetupCursorsC(view, "{\"s\":\"\\\"|\"}");
    SetTestSyntaxProviderC(view.app, &strings);
    ViewAct(view, InputAction::Backspace);
    Flush(view);
    utassert(CursorsAreC(view, "{\"s\":\"\\|\"}"));
    InputViewFree(&view);
}

// state.rs test_ordinary_typing_does_not_query_syntax: Rust's provider
// panics when asked; this one counts, and the count must stay at zero.
static void OrdinaryTypingDoesNotQuerySyntax() {
    InputView view = InputViewNew();
    SyntaxProbeC unexpected;
    SetupCursorsC(view, "|");
    SetTestSyntaxProviderC(view.app, &unexpected);
    const char* typed[] = {"a", "b", "c"};
    for (const char* c : typed) {
        ViewTypeText(view, c);
    }
    Flush(view);
    // "ordinary typing must not query syntax"
    utassert(unexpected.queries == 0);
    utassert(CursorsAreC(view, "abc|"));
    InputViewFree(&view);
}

// state.rs test_auto_close_is_atomic_at_history_limit.
static void AutoCloseIsAtomicAtHistoryLimit() {
    InputView view = InputViewNew();
    SetupCursorsC(view, "|");
    for (int i = 0; i < 999; i++) {
        ViewTypeText(view, "a");
    }
    ViewTypeText(view, "(");
    ViewAct(view, InputAction::Undo);
    Str text = InputValue(view.input);
    bool open = false;
    bool close = false;
    for (int i = 0; i < len(text); i++) {
        open = open || text.s[i] == '(';
        close = close || text.s[i] == ')';
    }
    utassert(!open);
    utassert(!close);
    ViewAct(view, InputAction::Redo);
    Flush(view);
    StrBuilder want;
    for (int i = 0; i < 999; i++) {
        want.AppendChar('a');
    }
    want.Append(StrL("(|)"));
    Str spec = want.TakeStr();
    utassert(CursorsAreC(view, spec.s));
    StrFree(spec);
    InputViewFree(&view);
}

// state.rs test_comment_closer_is_inserted_literally.
static void CommentCloserIsInsertedLiterally() {
    InputView view = InputViewNew();
    SyntaxProbeC comments;
    comments.answer = SyntaxContext::Comment;
    SetupCursorsC(view, "// (|)");
    SetTestSyntaxProviderC(view.app, &comments);
    ViewTypeText(view, ")");
    Flush(view);
    utassert(CursorsAreC(view, "// ()|)"));
    InputViewFree(&view);
}

// state.rs test_explicit_range_skip_does_not_delete_existing_closer_on_undo.
static void ExplicitRangeSkipDoesNotDeleteExistingCloserOnUndo() {
    InputView view = InputViewNew();
    SetupCursorsC(view, "(a|)");
    Str before = StrDup(InputValue(view.input));
    Selection at = {2, 2};
    InputReplaceTextInRange(view.input, view.app, view.win, &at, StrL(")"));
    Flush(view);
    utassert(CursorsAreC(view, "(a)|"));
    ViewAct(view, InputAction::Undo);
    Flush(view);
    // "skip must not remove an existing closer on undo"
    utassert(base::StrEq(InputValue(view.input), before));
    StrFree(before);
    InputViewFree(&view);
}

// state.rs test_pair_redo_restores_interior_cursor.
static void PairRedoRestoresInteriorCursor() {
    InputView view = InputViewNew();
    SetupCursorsC(view, "|");
    ViewTypeText(view, "(");
    Flush(view);
    utassert(CursorsAreC(view, "(|)"));
    ViewAct(view, InputAction::Undo);
    ViewAct(view, InputAction::Redo);
    Flush(view);
    utassert(CursorsAreC(view, "(|)"));
    InputViewFree(&view);
}

// state.rs test_pair_enter_redo_restores_interior_cursor. Rust's code
// editor indents by TabSize::default(), two columns; this tree's
// LayoutMode defaults to four, so the editor is given Rust's two.
static void PairEnterRedoRestoresInteriorCursor() {
    InputView view = InputViewNew();
    view.input->mode.tabSize = 2;
    SetupCursorsC(view, "{|}");
    ViewAct(view, InputAction::Enter);
    Flush(view);
    utassert(CursorsAreC(view, "{\n  |\n}"));
    ViewAct(view, InputAction::Undo);
    Flush(view);
    utassert(CursorsAreC(view, "{|}"));
    ViewAct(view, InputAction::Redo);
    Flush(view);
    utassert(CursorsAreC(view, "{\n  |\n}"));
    InputViewFree(&view);
}

// state.rs test_auto_close_parens: selection must be collapsed, so typing
// next inserts rather than replaces.
static void AutoCloseParens() {
    InputView view = InputViewNew();
    SetupCursorsC(view, "|");
    ViewTypeText(view, "(");
    Flush(view);
    utassert(CursorsAreC(view, "(|)"));
    ViewTypeText(view, "x");
    Flush(view);
    utassert(CursorsAreC(view, "(x|)"));
    InputViewFree(&view);
}

// state.rs test_auto_close_skip_over_closer: no duplicate closer, the cursor
// moves past the existing one, and the selection is collapsed.
static void AutoCloseSkipOverCloser() {
    InputView view = InputViewNew();
    SetupCursorsC(view, "(|)");
    ViewTypeText(view, ")");
    Flush(view);
    utassert(CursorsAreC(view, "()|"));
    utassert(view.input->selectedRange.IsEmpty());
    InputViewFree(&view);
}

// state.rs test_auto_close_no_pair_inside_word: a contraction, so no
// auto-close.
static void AutoCloseNoPairInsideWord() {
    InputView view = InputViewNew();
    SetupCursorsC(view, "don|");
    ViewTypeText(view, "'");
    Flush(view);
    utassert(CursorsAreC(view, "don'|"));
    InputViewFree(&view);
}

// state.rs test_auto_close_quote_after_cjk: the previous-character lookup is
// Unicode-safe, and CJK counts as word-like, so no pairing.
static void AutoCloseQuoteAfterCjk() {
    InputView view = InputViewNew();
    SetupCursorsC(view, "\xE4\xB8\xAD|");
    ViewTypeText(view, "'");
    Flush(view);
    utassert(CursorsAreC(view, "\xE4\xB8\xAD'|"));
    InputViewFree(&view);
}

// state.rs test_auto_close_closer_skips_at_string_end: the cursor before an
// existing closing quote, so typing `"` skips past it.
static void AutoCloseCloserSkipsAtStringEnd() {
    InputView view = InputViewNew();
    SetupCursorsC(view, "\"hello|\"");
    ViewTypeText(view, "\"");
    Flush(view);
    utassert(CursorsAreC(view, "\"hello\"|"));
    utassert(view.input->selectedRange.IsEmpty());
    InputViewFree(&view);
}

// state.rs test_backspace_pair_with_cjk_prefix: deleting `()` after CJK must
// not touch the neighbours.
static void BackspacePairWithCjkPrefix() {
    InputView view = InputViewNew();
    SetupCursorsC(view, "\xE4\xB8\xAD(|)abc");
    ViewAct(view, InputAction::Backspace);
    Flush(view);
    utassert(CursorsAreC(view, "\xE4\xB8\xAD|abc"));
    InputViewFree(&view);
}

static void RunWindowTestsC() {
    UnfoldAt();
    BlurKeepsDecorations();
    TextareaHasNoDecorationExtras();
    ContextMenuHandlerIsDeferredAndRespectsDisabled();
    ShowContextMenuOpensBelowTheCaretAndKeepsTheSelection();
    ShiftF10OpensTheInnermostContextMenu();
    TheKeyboardOpensTheContextMenuAtTheCaret();
    DeferredContextMenusExpireWithTheirFieldOrOwnedHandler();
    ContextMenuHandlerCanReadItsInput();
    ContextMenuReadsThePointerOffsetInsideASelection();
    RightClickMenuRetainsTheInputHitFromPress();
    CustomContextMenuCanAppendTheDefaultItems();
    CustomContextMenuCanAppendSpellingActions();
    SetAutoGrowKeepsRowsFitted();
    AutoGrowTextareaFollowsWrappedRowsOnResizeAndEdit();
    AutoGrowTextareaShrinksInTheFirstWiderFrame();
    AutoGrowTextareaStartsAtItsWrappedHeight();
    AutoGrowTextareaFollowsRewrapAtUnchangedWidth();
    AutoGrowTextareaWrapsANewFontInTheSameFrame();
    AutoGrowTextareaKeepsWrappedRowsInTheFrameAfterAnEdit();
    TextareaDevicePixelHeights();
    AutoGrowTextareaScrollsOnlyPastItsCapAtFractionalScale();
    EditorDecorationsFollowTyping();
    KindDoesNotFollowTheRowCount();
    SoftWrapIsEnabledByDefault();
    AltDragSelectsABlockAndReplacesEachRow();
    AltDragExtendsUpwardFromAnExistingCursor();
    AltDragOverAShortRowKeepsTheBlockWidth();
    AltMouseReleaseOutsideEditorEndsColumnSelection();
    LostMouseReleaseEndsEditorSelectionOnPlainMotion();
    ConsumedKeystrokesKeepCursorVisible();
    MouseDownShowsCursorLikeACursorMove();
    MultiCursorActionsRevealHiddenCarets();
    MultiCursorKeyboardDispatch();
    MultiCursorPlatformWordSelectionDispatch();
    MultiCursorHorizontalSelectionDispatch();
    MultiCursorAltClickDispatch();
    WordDeleteUndoRestoresCaret();
    MergedDeleteUndoRestoresAllCarets();
    ShiftEndRespectsSoftWrapEnd();
    OutdentUnindentedUnicodeIsUnchanged();
    ColumnSelectionStaysOnUnicodeBoundaries();
    BackspacePreservesEscapedQuoteTerminator();
    OrdinaryTypingDoesNotQuerySyntax();
    AutoCloseIsAtomicAtHistoryLimit();
    CommentCloserIsInsertedLiterally();
    ExplicitRangeSkipDoesNotDeleteExistingCloserOnUndo();
    PairRedoRestoresInteriorCursor();
    PairEnterRedoRestoresInteriorCursor();
    AutoCloseParens();
    AutoCloseSkipOverCloser();
    AutoCloseNoPairInsideWord();
    AutoCloseQuoteAfterCjk();
    AutoCloseCloserSkipsAtStringEnd();
    BackspacePairWithCjkPrefix();
}

// ─── state.rs window tests, part D ──────────────────────────────────────
//
// From test_enter_split_respects_smart_indent_off
// up to the end of mod tests, in the order mod tests has them.
// Each port keeps the Rust test's name in the comment above it.
//

// state.rs parse_cursor_spec: `|` marks a caret, empty lines are dropped,
// the rest are joined by newlines and one more newline ends the text.
struct CursorSpecD {
    char text[1024] = {};
    int len = 0;
    int cursors[32] = {};
    int nCursors = 0;
};

static CursorSpecD ParseCursorSpecD(const char* spec) {
    CursorSpecD out;
    const char* p = spec;
    bool firstLine = true;
    while (*p) {
        const char* end = strchr(p, '\n');
        int n = end ? (int)(end - p) : (int)strlen(p);
        if (n > 0) {
            if (!firstLine) {
                out.text[out.len++] = '\n';
            }
            firstLine = false;
            for (int i = 0; i < n; i++) {
                if (p[i] == '|') {
                    out.cursors[out.nCursors++] = out.len;
                } else {
                    out.text[out.len++] = p[i];
                }
            }
        }
        p += n;
        if (*p == '\n') {
            p++;
        }
    }
    out.text[out.len++] = '\n';
    return out;
}

// state.rs setup_cursors: the text, and one caret per mark — the first is
// the active one, the way Selections keeps it at index 0.
static void SetupCursorsD(const InputView& v, const char* spec) {
    CursorSpecD c = ParseCursorSpecD(spec);
    InputSetValue(v.input, Str(c.text, c.len));
    if (c.nCursors > 0) {
        v.input->selectedRange = {c.cursors[0], c.cursors[0]};
        v.input->selectionReversed = false;
        VecClear(v.input->extraCursors);
        for (int i = 1; i < c.nCursors; i++) {
            CursorSelection extra;
            extra.range = {c.cursors[i], c.cursors[i]};
            VecAppend(v.input->extraCursors, extra);
        }
    }
    Flush(v);
}

// Every caret, active first: Selections::iter's order.
static int CursorOffsetsD(const InputState* s, int* out, int cap) {
    int n = 0;
    if (n < cap) {
        out[n++] = s->selectionReversed ? s->selectedRange.start
                                        : s->selectedRange.end;
    }
    for (int i = 0; i < len(s->extraCursors) && n < cap; i++) {
        out[n++] = s->extraCursors[i].Cursor();
    }
    return n;
}

static void SortIntsD(int* a, int n) {
    for (int i = 1; i < n; i++) {
        for (int j = i; j > 0 && a[j - 1] > a[j]; j--) {
            int t = a[j];
            a[j] = a[j - 1];
            a[j - 1] = t;
        }
    }
}

// state.rs assert_cursors: the text, and the carets as a sorted set.
static bool CursorsAreD(const InputView& v, const char* spec) {
    CursorSpecD want = ParseCursorSpecD(spec);
    if (!base::StrEq(InputValue(v.input), Str(want.text, want.len))) {
        return false;
    }
    int got[32];
    int n = CursorOffsetsD(v.input, got, 32);
    if (n != want.nCursors) {
        return false;
    }
    SortIntsD(got, n);
    SortIntsD(want.cursors, want.nCursors);
    for (int i = 0; i < n; i++) {
        if (got[i] != want.cursors[i]) {
            return false;
        }
    }
    return true;
}

// state.rs multi_line: a textarea.
static InputView MultiLineD() {
    return InputViewBuildTextarea();
}

static void EnterD(const InputView& v) {
    // Enter { secondary: false, shift: false }
    ViewAct(v, InputAction::Enter, false);
}

// set_test_syntax_provider: a LanguageProvider whose every language answers
// the one SyntaxContextProvider.
using SyntaxAtD = SyntaxContext (*)(void* data, Str text, int offset);

struct SyntaxProviderD {
    SyntaxAtD at = nullptr;
    int creations = 0;
};

static bool TestSyntaxProviderD(void* data, Str, SyntaxContextProvider* out) {
    SyntaxProviderD* p = (SyntaxProviderD*)data;
    p->creations++;
    out->data = nullptr;
    out->contextAt = p->at;
    return true;
}

static void SetTestSyntaxProviderD(App* app, SyntaxProviderD* p) {
    LanguageProvider provider;
    provider.data = p;
    provider.syntaxContextProvider = &TestSyntaxProviderD;
    InputSetLanguageProvider(app, provider);
}

// CommentAllProvider / StringAllProvider.
static SyntaxContext CommentAllD(void*, Str, int) {
    return SyntaxContext::Comment;
}

static SyntaxContext StringAllD(void*, Str, int) {
    return SyntaxContext::String;
}

// set_highlighter(name): the language the editor is in, which is what its
// highlighter names.
struct LanguageNameD {
    Str name = {};
};

static Str LanguageNameOfD(void* data) {
    return ((LanguageNameD*)data)->name;
}

static void SetHighlighterD(InputState* s, LanguageNameD* holder,
                            const char* name) {
    holder->name = Str(name);
    s->highlighter.data = holder;
    s->highlighter.language = &LanguageNameOfD;
}

// state.rs test_enter_split_respects_smart_indent_off: smart indent controls
// both structural splitting and extra indentation.
static void EnterSplitRespectsSmartIndentOff() {
    InputView view = InputViewNew();
    SetupCursorsD(view, "{|}");
    InputSetSmartIndent(view.input, false, view.app, view.win);
    EnterD(view);
    Flush(view);
    utassert(CursorsAreD(view, "{\n|}"));
    InputViewFree(&view);
}

// state.rs test_enter_split_is_independent_of_auto_close: disabling
// automatic insertion does not disable structural indentation.
static void EnterSplitIsIndependentOfAutoClose() {
    InputView view = InputViewNew();
    SetupCursorsD(view, "{|}");
    InputSetAutoClose(view.input, false, view.app, view.win);
    EnterD(view);
    Flush(view);
    utassert(CursorsAreD(view, "{\n  |\n}"));
    InputViewFree(&view);
}

// state.rs test_language_config_applies_before_render_and_on_language_change.
static void LanguageConfigAppliesBeforeRenderAndOnLanguageChange() {
    InputView view = InputViewNew();
    AutoClosingPair alphaPair = AutoClosingPair::New(StrL("«"), StrL("»"));
    LanguageConfig alpha = LanguageConfig::Default();
    alpha.autoClosingPairs = &alphaPair;
    alpha.nAutoClosingPairs = 1;
    alpha.hasAutoClosingPairs = true;
    InputSetLanguageConfig(view.app, StrL("alpha"), alpha);
    AutoClosingPair betaPair = AutoClosingPair::New(StrL("‹"), StrL("›"));
    LanguageConfig beta = LanguageConfig::Default();
    beta.autoClosingPairs = &betaPair;
    beta.nAutoClosingPairs = 1;
    beta.hasAutoClosingPairs = true;
    InputSetLanguageConfig(view.app, StrL("beta"), beta);
    {
        InputState first;
        LanguageNameD firstLanguage;
        MakeCodeEditor(&first);
        SetHighlighterD(&first, &firstLanguage, "ALPHA");
        InputState second;
        LanguageNameD secondLanguage;
        MakeCodeEditor(&second);
        SetHighlighterD(&second, &secondLanguage, "beta");

        InputReplaceTextInRange(&first, view.app, view.win, nullptr, StrL("«"));
        utassert(base::StrEq(InputValue(&first), "«»"));
        InputSetValue(&first, StrL(""));
        InputSetSmartIndent(&first, false, view.app, view.win);
        SetHighlighterD(&first, &firstLanguage, "beta");
        utassert(!first.smartIndent);
        InputReplaceTextInRange(&first, view.app, view.win, nullptr, StrL("‹"));
        utassert(base::StrEq(InputValue(&first), "‹›"));
        InputSetValue(&first, StrL(""));
        SetHighlighterD(&first, &firstLanguage, "unknown");
        InputReplaceTextInRange(&first, view.app, view.win, nullptr, StrL("("));
        utassert(base::StrEq(InputValue(&first), "()"));

        InputReplaceTextInRange(&second, view.app, view.win, nullptr,
                                StrL("‹"));
        utassert(base::StrEq(InputValue(&second), "‹›"));
    }
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_language_service_replacement_updates_syntax_without_render.
static void LanguageServiceReplacementUpdatesSyntaxWithoutRender() {
    InputView view = InputViewNew();
    SyntaxProviderD strings;
    strings.at = &StringAllD;
    SetTestSyntaxProviderD(view.app, &strings);
    ViewTypeText(view, "(");
    ViewTypeText(view, "[");
    utassert(ViewValueIs(view, "(["));
    // "retain the document provider between edits"
    utassert(strings.creations == 1);
    // CodeLanguages: a provider that names nothing.
    InputSetLanguageProvider(view.app, LanguageProvider{});
    ViewTypeText(view, "{");
    utassert(ViewValueIs(view, "([{}"));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_language_config_updates_existing_editors: batched
// registrations must update every affected language.
static void LanguageConfigUpdatesExistingEditors() {
    InputView view = InputViewNew();
    SetupCursorsD(view, "|");
    LanguageNameD language;
    SetHighlighterD(view.input, &language, "CUSTOM");
    InputSetAutoClose(view.input, false, view.app, view.win);
    InputSetSmartIndent(view.input, false, view.app, view.win);
    AutoClosingPair pair = AutoClosingPair::New(StrL("«"), StrL("»"));
    LanguageConfig custom = LanguageConfig::Default();
    custom.autoClosingPairs = &pair;
    custom.nAutoClosingPairs = 1;
    custom.hasAutoClosingPairs = true;
    InputSetLanguageConfig(view.app, StrL("custom"), custom);
    InputSetLanguageConfig(view.app, StrL("other"), LanguageConfig::Default());
    utassert(!view.input->autoClose);
    utassert(!view.input->smartIndent);
    InputSetAutoClose(view.input, true, view.app, view.win);
    ViewTypeText(view, "«");
    Flush(view);
    utassert(CursorsAreD(view, "«|»"));
    InputViewFree(&view);
}

// state.rs test_auto_close_before_is_language_configurable.
static void AutoCloseBeforeIsLanguageConfigurable() {
    InputView view = InputViewNew();
    SetupCursorsD(view, "|word");
    ViewTypeText(view, "(");
    Flush(view);
    utassert(CursorsAreD(view, "(|word"));
    SetupCursorsD(view, "|word");
    LanguageConfig config = LanguageConfig::Default();
    config.autoCloseBefore = StrL("w");
    InputSetLanguageConfig(view.app, view.input->highlighter.Language(),
                           config);
    ViewTypeText(view, "(");
    Flush(view);
    utassert(CursorsAreD(view, "(|)word"));
    InputViewFree(&view);
}

// state.rs test_pair_context_restrictions_are_per_pair.
static void PairContextRestrictionsArePerPair() {
    InputView view = InputViewNew();
    SetupCursorsD(view, "|");
    SyntaxProviderD comments;
    comments.at = &CommentAllD;
    SetTestSyntaxProviderD(view.app, &comments);
    SyntaxContext notString[] = {SyntaxContext::String};
    SyntaxContext notComment[] = {SyntaxContext::Comment};
    AutoClosingPair pairs[2] = {AutoClosingPair::New(StrL("("), StrL(")")),
                                AutoClosingPair::New(StrL("["), StrL("]"))};
    pairs[0].notIn = notString;
    pairs[0].nNotIn = 1;
    pairs[1].notIn = notComment;
    pairs[1].nNotIn = 1;
    LanguageConfig config = LanguageConfig::Default();
    config.autoClosingPairs = pairs;
    config.nAutoClosingPairs = 2;
    config.hasAutoClosingPairs = true;
    InputSetLanguageConfig(view.app, view.input->highlighter.Language(),
                           config);
    ViewTypeText(view, "(");
    ViewTypeText(view, "[");
    Flush(view);
    utassert(CursorsAreD(view, "([|)"));
    InputViewFree(&view);
}

// BlockComment: a comment once the text holds `/*`.
static SyntaxContext BlockCommentD(void*, Str text, int) {
    for (int i = 0; i + 1 < len(text); i++) {
        if (text.s[i] == '/' && text.s[i + 1] == '*') {
            return SyntaxContext::Comment;
        }
    }
    return SyntaxContext::Code;
}

// The `/*` `*/` pair, not opened inside the given contexts.
static LanguageConfig BlockPairConfigD(AutoClosingPair* pair,
                                       SyntaxContext* notIn, int nNotIn) {
    *pair = AutoClosingPair::New(StrL("/*"), StrL("*/"));
    pair->notIn = notIn;
    pair->nNotIn = nNotIn;
    LanguageConfig config = LanguageConfig::Default();
    config.autoClosingPairs = pair;
    config.nAutoClosingPairs = 1;
    config.hasAutoClosingPairs = true;
    return config;
}

// state.rs test_multichar_delimiters_insert_delete_and_skip.
static void MulticharDelimitersInsertDeleteAndSkip() {
    InputView view = InputViewNew();
    SetupCursorsD(view, "|");
    SyntaxProviderD block;
    block.at = &BlockCommentD;
    SetTestSyntaxProviderD(view.app, &block);
    AutoClosingPair pair;
    SyntaxContext notIn[] = {SyntaxContext::String, SyntaxContext::Comment};
    InputSetLanguageConfig(view.app, view.input->highlighter.Language(),
                           BlockPairConfigD(&pair, notIn, 2));
    ViewTypeText(view, "/");
    ViewTypeText(view, "*");
    Flush(view);
    utassert(CursorsAreD(view, "/*|*/"));
    ViewAct(view, InputAction::Backspace);
    Flush(view);
    utassert(CursorsAreD(view, "|"));
    ViewAct(view, InputAction::Undo);
    ViewTypeText(view, "*");
    ViewTypeText(view, "/");
    Flush(view);
    utassert(CursorsAreD(view, "/**/|"));
    InputViewFree(&view);
}

// state.rs test_auto_closed_pairs_fallback_and_explicit_disable: with no
// auto-closing pairs the brackets close; an explicit empty list closes none.
static void AutoClosedPairsFallbackAndExplicitDisable() {
    InputView view = InputViewNew();
    SetupCursorsD(view, "|");
    BracketPair bracket = BracketPair::New(StrL("«"), StrL("»"));
    LanguageConfig rules = LanguageConfig::Default();
    rules.brackets = &bracket;
    rules.nBrackets = 1;
    rules.autoClosingPairs = nullptr;
    rules.nAutoClosingPairs = 0;
    rules.hasAutoClosingPairs = false;
    Str language = view.input->highlighter.Language();
    InputSetLanguageConfig(view.app, language, rules);
    ViewTypeText(view, "«");
    rules.hasAutoClosingPairs = true;
    InputSetLanguageConfig(view.app, language, rules);
    ViewTypeText(view, "«");
    Flush(view);
    utassert(CursorsAreD(view, "««|»"));
    InputViewFree(&view);
}

// state.rs test_undo_open_composition_preserves_generated_pairs.
static void UndoOpenCompositionPreservesGeneratedPairs() {
    InputView view = InputViewNew();
    SetupCursorsD(view, "|");
    AutoClosingPair pair;
    SyntaxContext notIn[] = {SyntaxContext::Comment};
    InputSetLanguageConfig(view.app, view.input->highlighter.Language(),
                           BlockPairConfigD(&pair, notIn, 1));
    ViewTypeText(view, "/");
    ViewTypeText(view, "*");
    SyntaxProviderD comments;
    comments.at = &CommentAllD;
    SetTestSyntaxProviderD(view.app, &comments);
    Selection caret = {1, 1};
    InputReplaceAndMarkText(view.input, view.app, view.win, nullptr, StrL("x"),
                            &caret);
    ViewAct(view, InputAction::Undo);
    ViewTypeText(view, "*");
    ViewTypeText(view, "/");
    Flush(view);
    utassert(CursorsAreD(view, "/**/|"));
    InputViewFree(&view);
}

// state.rs test_undo_does_not_promote_literal_comment_delimiters.
static void UndoDoesNotPromoteLiteralCommentDelimiters() {
    InputView view = InputViewNew();
    SetupCursorsD(view, "/*|*/");
    SyntaxProviderD comments;
    comments.at = &CommentAllD;
    SetTestSyntaxProviderD(view.app, &comments);
    AutoClosingPair pair;
    SyntaxContext notIn[] = {SyntaxContext::Comment};
    InputSetLanguageConfig(view.app, view.input->highlighter.Language(),
                           BlockPairConfigD(&pair, notIn, 1));
    ViewAct(view, InputAction::DeleteToEndOfLine);
    ViewAct(view, InputAction::Undo);
    ViewAct(view, InputAction::Backspace);
    Flush(view);
    utassert(CursorsAreD(view, "/|*/"));
    InputViewFree(&view);
}

// CommentScope: a comment up to the end of the first `*/`.
static SyntaxContext CommentScopeD(void*, Str text, int offset) {
    for (int i = 0; i + 1 < len(text); i++) {
        if (text.s[i] == '*' && text.s[i + 1] == '/') {
            return offset < i + 2 ? SyntaxContext::Comment
                                  : SyntaxContext::Code;
        }
    }
    return SyntaxContext::Code;
}

// state.rs test_multiple_generated_pairs_retain_their_identity.
static void MultipleGeneratedPairsRetainTheirIdentity() {
    InputView view = InputViewNew();
    SetupCursorsD(view, "|");
    SyntaxProviderD scope;
    scope.at = &CommentScopeD;
    SetTestSyntaxProviderD(view.app, &scope);
    SyntaxContext notComment[] = {SyntaxContext::Comment};
    AutoClosingPair pairs[2] = {AutoClosingPair::New(StrL("/*"), StrL("*/")),
                                AutoClosingPair::New(StrL("("), StrL(")"))};
    for (AutoClosingPair& p : pairs) {
        p.notIn = notComment;
        p.nNotIn = 1;
    }
    LanguageConfig config = LanguageConfig::Default();
    config.autoClosingPairs = pairs;
    config.nAutoClosingPairs = 2;
    config.hasAutoClosingPairs = true;
    InputSetLanguageConfig(view.app, view.input->highlighter.Language(),
                           config);
    ViewTypeText(view, "/");
    ViewTypeText(view, "*");
    InputSetSelectedRange(view.input, view.app, view.win, 4, 4);
    ViewTypeText(view, "(");
    InputSetSelectedRange(view.input, view.app, view.win, 2, 2);
    ViewTypeText(view, "*");
    ViewTypeText(view, "/");
    Flush(view);
    utassert(CursorsAreD(view, "/**/|()"));
    InputSetSelectedRange(view.input, view.app, view.win, 2, 2);
    ViewAct(view, InputAction::Backspace);
    ViewAct(view, InputAction::Undo);
    ViewAct(view, InputAction::Redo);
    Flush(view);
    utassert(CursorsAreD(view, "|()"));
    InputViewFree(&view);
}

// state.rs test_replacing_generated_opener_invalidates_the_pair.
static void ReplacingGeneratedOpenerInvalidatesThePair() {
    InputView view = InputViewNew();
    SetupCursorsD(view, "|");
    AutoClosingPair pair;
    SyntaxContext notIn[] = {SyntaxContext::Comment};
    InputSetLanguageConfig(view.app, view.input->highlighter.Language(),
                           BlockPairConfigD(&pair, notIn, 1));
    ViewTypeText(view, "/");
    ViewTypeText(view, "*");
    Selection opener = {0, 2};
    InputReplaceTextInRange(view.input, view.app, view.win, &opener,
                            StrL("//"));
    SyntaxProviderD comments;
    comments.at = &CommentAllD;
    SetTestSyntaxProviderD(view.app, &comments);
    ViewTypeText(view, "*");
    Flush(view);
    utassert(CursorsAreD(view, "//*|*/"));
    InputViewFree(&view);
}

// `begin$` as RegexBuilder compiles it, case-insensitive or not, and `^end`.
static bool EndsWithBeginD(Str text, bool insensitive) {
    const char* word = "begin";
    int n = len(text);
    if (n < 5) {
        return false;
    }
    for (int i = 0; i < 5; i++) {
        char c = text.s[n - 5 + i];
        if (insensitive && c >= 'A' && c <= 'Z') {
            c = (char)(c - 'A' + 'a');
        }
        if (c != word[i]) {
            return false;
        }
    }
    return true;
}

static bool BeginSensitiveD(void*, Str text) {
    return EndsWithBeginD(text, false);
}

static bool BeginInsensitiveD(void*, Str text) {
    return EndsWithBeginD(text, true);
}

static bool StartsWithEndD(void*, Str text) {
    return len(text) >= 3 && memcmp(text.s, "end", 3) == 0;
}

// state.rs test_configuration_preserves_compiled_regex_options: the rules
// are compiled by the caller (Rust's Arc<Regex>, a matcher function here),
// and a later registration carries its compiled options with it.
static void ConfigurationPreservesCompiledRegexOptions() {
    InputView view = InputViewNew();
    SetupCursorsD(view, "BEGIN|");
    Str language = view.input->highlighter.Language();
    for (int insensitive = 0; insensitive < 2; insensitive++) {
        LanguageConfig rules = LanguageConfig::Default();
        rules.indentation.increaseIndent =
            insensitive ? &BeginInsensitiveD : &BeginSensitiveD;
        rules.indentation.decreaseIndent = &StartsWithEndD;
        rules.hasIndentationRules = true;
        InputSetLanguageConfig(view.app, language, rules);
    }
    EnterD(view);
    Flush(view);
    utassert(CursorsAreD(view, "BEGIN\n  |"));
    InputViewFree(&view);
}

static bool IsWordD(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}

// `\bbegin\s*$`
static bool BeginLineEndD(void*, Str text) {
    int n = len(text);
    while (n > 0 && (text.s[n - 1] == ' ' || text.s[n - 1] == '\t')) {
        n--;
    }
    if (n < 5 || memcmp(text.s + n - 5, "begin", 5) != 0) {
        return false;
    }
    return n == 5 || !IsWordD(text.s[n - 6]);
}

// `^\s*end\b`
static bool EndLineStartD(void*, Str text) {
    int i = 0;
    while (i < len(text) && (text.s[i] == ' ' || text.s[i] == '\t')) {
        i++;
    }
    if (len(text) - i < 3 || memcmp(text.s + i, "end", 3) != 0) {
        return false;
    }
    return i + 3 == len(text) || !IsWordD(text.s[i + 3]);
}

// state.rs test_indent_patterns_are_applied_on_enter.
static void IndentPatternsAreAppliedOnEnter() {
    InputView view = InputViewNew();
    LanguageConfig rules = LanguageConfig::Default();
    rules.indentation.increaseIndent = &BeginLineEndD;
    rules.indentation.decreaseIndent = &EndLineStartD;
    rules.hasIndentationRules = true;
    const char* cases[][2] = {{"begin|", "begin\n  |"}, {"  |end", "  \n|end"}};
    for (const auto& c : cases) {
        SetupCursorsD(view, c[0]);
        InputSetLanguageConfig(view.app, view.input->highlighter.Language(),
                               rules);
        EnterD(view);
        Flush(view);
        utassert(CursorsAreD(view, c[1]));
    }
    InputViewFree(&view);
}

// state.rs test_custom_language_config.
static void CustomLanguageConfig() {
    InputView view = InputViewNew();
    BracketPair bracket = BracketPair::New(StrL("«"), StrL("»"));
    AutoClosingPair pair = AutoClosingPair::New(StrL("«"), StrL("»"));
    LanguageConfig config = LanguageConfig::Default();
    config.brackets = &bracket;
    config.nBrackets = 1;
    config.autoClosingPairs = &pair;
    config.nAutoClosingPairs = 1;
    config.hasAutoClosingPairs = true;
    InputSetLanguageConfig(view.app, view.input->highlighter.Language(),
                           config);
    Flush(view);
    // Custom pair closes.
    SetupCursorsD(view, "|");
    ViewTypeText(view, "«");
    Flush(view);
    utassert(CursorsAreD(view, "«|»"));
    // Default `(` no longer pairs under custom rules.
    InputSetValue(view.input, StrL("\n"));
    InputSetSelectedRange(view.input, view.app, view.win, 0, 0);
    ViewTypeText(view, "(");
    Flush(view);
    utassert(CursorsAreD(view, "(|"));
    InputViewFree(&view);
}

// state.rs test_skip_records_no_history.
static void SkipRecordsNoHistory() {
    InputView view = InputViewNew();
    SetupCursorsD(view, "(a|)");
    // Type a normal char (recorded), then skip over `)`.
    ViewTypeText(view, "b");
    Flush(view);
    utassert(CursorsAreD(view, "(ab|)"));
    ViewTypeText(view, ")");
    Flush(view);
    // Skip is a pure cursor move: no history entry of its own.
    utassert(CursorsAreD(view, "(ab)|"));
    // Undo removes `b`, never exposing a transient `())`.
    ViewAct(view, InputAction::Undo);
    Flush(view);
    utassert(CursorsAreD(view, "(a|)"));
    InputViewFree(&view);
}

// state.rs test_pair_insert_undo_removes_both: one undo removes the whole
// pair (typing coalescing).
static void PairInsertUndoRemovesBoth() {
    InputView view = InputViewNew();
    SetupCursorsD(view, "|");
    ViewTypeText(view, "(");
    Flush(view);
    utassert(CursorsAreD(view, "(|)"));
    ViewAct(view, InputAction::Undo);
    Flush(view);
    utassert(CursorsAreD(view, "|"));
    InputViewFree(&view);
}

// state.rs test_escaped_quote_does_not_skip: odd backslashes, the typed
// quote is escaped and goes in literally.
static void EscapedQuoteDoesNotSkip() {
    InputView view = InputViewNew();
    SetupCursorsD(view, "\"hello\\|\"");
    ViewTypeText(view, "\"");
    Flush(view);
    utassert(CursorsAreD(view, "\"hello\\\"|\""));
    InputViewFree(&view);
}

// state.rs test_even_backslashes_still_skip: the quote is not escaped, so
// it skips over the terminator.
static void EvenBackslashesStillSkip() {
    InputView view = InputViewNew();
    SetupCursorsD(view, "\"hello\\\\|\"");
    ViewTypeText(view, "\"");
    Flush(view);
    utassert(CursorsAreD(view, "\"hello\\\\\"|"));
    InputViewFree(&view);
}

// state.rs test_editor_options_survive_configuration_replacement: language
// changes update rules without changing editor preferences.
static void EditorOptionsSurviveConfigurationReplacement() {
    InputView view = InputViewNew();
    InputSetSmartIndent(view.input, false, view.app, view.win);
    BracketPair bracket = BracketPair::New(StrL("«"), StrL("»"));
    LanguageConfig config = LanguageConfig::Default();
    config.brackets = &bracket;
    config.nBrackets = 1;
    Str language = view.input->highlighter.Language();
    InputSetLanguageConfig(view.app, language, config);
    Flush(view);
    // "editor option preserved"
    utassert(!view.input->smartIndent);
    utassert(view.input->autoClose);
    LanguageConfig now = InputLanguageConfig(view.app, language);
    // "pairs follow configuration"
    utassert(now.nBrackets == 1);
    utassert(now.nBrackets == 1 && base::StrEq(now.brackets[0].open, "«"));
    InputViewFree(&view);
}

// state.rs test_smart_indent_suppressed_in_strings: `{` inside a string
// gets no extra level, only the base indent.
static void SmartIndentSuppressedInStrings() {
    InputView view = InputViewNew();
    SyntaxProviderD strings;
    strings.at = &StringAllD;
    SetTestSyntaxProviderD(view.app, &strings);
    SetupCursorsD(view, "  x = {|");
    EnterD(view);
    Flush(view);
    utassert(CursorsAreD(view, "  x = {\n  |"));
    InputViewFree(&view);
}

// state.rs test_split_suppressed_in_strings: no three-way split inside
// strings, a plain newline instead.
static void SplitSuppressedInStrings() {
    InputView view = InputViewNew();
    SyntaxProviderD strings;
    strings.at = &StringAllD;
    SetTestSyntaxProviderD(view.app, &strings);
    SetupCursorsD(view, "{|}");
    EnterD(view);
    Flush(view);
    utassert(CursorsAreD(view, "{\n|}"));
    InputViewFree(&view);
}

// state.rs test_comment_context_disables_pairing: in comments every
// character is literal.
static void CommentContextDisablesPairing() {
    InputView view = InputViewNew();
    SyntaxProviderD comments;
    comments.at = &CommentAllD;
    SetTestSyntaxProviderD(view.app, &comments);
    SetupCursorsD(view, "|");
    ViewTypeText(view, "(");
    Flush(view);
    utassert(CursorsAreD(view, "(|"));
    InputViewFree(&view);
}

// state.rs test_backspace_deletes_empty_pair.
static void BackspaceDeletesEmptyPair() {
    InputView view = InputViewNew();
    SetupCursorsD(view, "{|}");
    ViewAct(view, InputAction::Backspace);
    Flush(view);
    utassert(CursorsAreD(view, "|"));
    InputViewFree(&view);
}

// state.rs test_backspace_keeps_closer_with_content: only `d` is deleted,
// the closing brace stays.
static void BackspaceKeepsCloserWithContent() {
    InputView view = InputViewNew();
    SetupCursorsD(view, "{d|}");
    ViewAct(view, InputAction::Backspace);
    Flush(view);
    utassert(CursorsAreD(view, "{|}"));
    InputViewFree(&view);
}

// state.rs test_enter_splits_brackets.
static void EnterSplitsBrackets() {
    InputView view = InputViewNew();
    SetupCursorsD(view, "{|}");
    EnterD(view);
    Flush(view);
    utassert(CursorsAreD(view, "{\n  |\n}"));
    // Selection must be collapsed: typing next must insert, not replace.
    utassert(view.input->selectedRange.IsEmpty());
    ViewTypeText(view, "x");
    Flush(view);
    utassert(CursorsAreD(view, "{\n  x|\n}"));
    InputViewFree(&view);
}

// state.rs test_enter_smart_indent_after_brace.
static void EnterSmartIndentAfterBrace() {
    InputView view = InputViewNew();
    SetupCursorsD(view, "fn main() {|");
    EnterD(view);
    Flush(view);
    utassert(CursorsAreD(view, "fn main() {\n  |"));
    InputViewFree(&view);
}

// state.rs: the next logical line can contribute a deeper indent.
static void EnterKeepsDeeperNextLineIndent() {
    InputView view = InputViewNew();
    SetupCursorsD(view, "  foo|\n      bar");
    EnterD(view);
    Flush(view);
    utassert(CursorsAreD(view, "  foo\n      |\n      bar"));

    view.input->mode.tabSize = 4;
    SetupCursorsD(view, "  foo|\n\tbar");
    EnterD(view);
    Flush(view);
    utassert(CursorsAreD(view, "  foo\n\t|\n\tbar"));
    InputViewFree(&view);
}

// state.rs test_block_indent_tracks_all_preceding_edits.
static void BlockIndentTracksAllPrecedingEdits() {
    InputView view = MultiLineD();
    SetupCursorsD(view, "|ab\n|cd\n|ef");
    ViewAct(view, InputAction::Indent);
    Flush(view);
    utassert(CursorsAreD(view, "  |ab\n  |cd\n  |ef"));
    ViewAct(view, InputAction::Outdent);
    Flush(view);
    utassert(CursorsAreD(view, "|ab\n|cd\n|ef"));
    InputViewFree(&view);
}

// state.rs test_block_outdent_clamps_cursor_inside_indent.
static void BlockOutdentClampsCursorInsideIndent() {
    InputView view = MultiLineD();
    SetupCursorsD(view, "ab\n | cd");
    ViewAct(view, InputAction::Outdent);
    Flush(view);
    utassert(CursorsAreD(view, "ab\n|cd"));
    InputViewFree(&view);
}

// state.rs test_ime_restores_original_selection.
static void ImeRestoresOriginalSelection() {
    InputView view = InputViewBuild();
    InputSetValue(view.input, StrL("abc"));
    InputSetSelectedRange(view.input, view.app, view.win, 1, 2);
    InputReplaceAndMarkText(view.input, view.app, view.win, nullptr, StrL("ni"),
                            nullptr);
    ViewTypeText(view, "你");
    ViewAct(view, InputAction::Undo);
    utassert(ViewValueIs(view, "abc"));
    utassert(ViewRangeIs(view, 1, 2));
    ViewAct(view, InputAction::Redo);
    utassert(ViewRangeIs(view, 4, 4));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_noop_does_not_change_redo_selection.
static void NoopDoesNotChangeRedoSelection() {
    InputView view = MultiLineD();
    InputSetValue(view.input, StrL("abc"));
    InputSetSelectedRange(view.input, view.app, view.win, 1, 1);
    ViewTypeText(view, "X");
    InputSetSelectedRange(view.input, view.app, view.win, 0, 0);
    ViewTypeText(view, "");
    ViewAct(view, InputAction::Undo);
    ViewAct(view, InputAction::Redo);
    utassert(ViewValueIs(view, "aXbc"));
    utassert(ViewRangeIs(view, 2, 2));
    Flush(view);
    InputViewFree(&view);
}

// Every selection as a range, active first: Selections::iter's order.
static int SelectionRangesD(const InputState* s, Selection* out, int cap) {
    int n = 0;
    if (n < cap) {
        out[n++] = s->selectedRange;
    }
    for (int i = 0; i < len(s->extraCursors) && n < cap; i++) {
        out[n++] = s->extraCursors[i].range;
    }
    return n;
}

static bool RangesAreD(const InputState* s, const Selection* want, int n) {
    Selection got[32];
    if (SelectionRangesD(s, got, 32) != n) {
        return false;
    }
    for (int i = 0; i < n; i++) {
        if (got[i].start != want[i].start || got[i].end != want[i].end) {
            return false;
        }
    }
    return true;
}

// The carets, in Selections order, are exactly `want`.
static bool CursorListIsD(const InputState* s, const int* want, int n) {
    int got[32];
    if (CursorOffsetsD(s, got, 32) != n) {
        return false;
    }
    for (int i = 0; i < n; i++) {
        if (got[i] != want[i]) {
            return false;
        }
    }
    return true;
}

// state.rs test_multi_cursor_insert_text.
static void MultiCursorInsertText() {
    InputView view = MultiLineD();
    SetupCursorsD(view, "|hello |world|");
    ViewTypeText(view, ">>>");
    Flush(view);
    utassert(CursorsAreD(view, ">>>|hello >>>|world>>>|"));
    InputViewFree(&view);
}

// state.rs test_multi_cursor_delete_backward: the first cursor has nothing
// to delete; the others delete an `s`.
static void MultiCursorDeleteBackward() {
    InputView view = MultiLineD();
    SetupCursorsD(view, "|islands| cars|");
    ViewAct(view, InputAction::Backspace);
    Flush(view);
    utassert(CursorsAreD(view, "|island| car|"));
    InputViewFree(&view);
}

// state.rs test_multi_cursor_delete_forward_merges: adjacent deletions
// merge into a single cursor.
static void MultiCursorDeleteForwardMerges() {
    InputView view = MultiLineD();
    SetupCursorsD(view, "hello| |world");
    ViewAct(view, InputAction::Delete);
    Flush(view);
    utassert(CursorsAreD(view, "hello|orld"));
    InputViewFree(&view);
}

// state.rs test_multi_cursor_multiline_insert_and_delete.
static void MultiCursorMultilineInsertAndDelete() {
    InputView view = MultiLineD();
    SetupCursorsD(view, "|1\n|2\n|3");
    ViewTypeText(view, "a");
    Flush(view);
    utassert(CursorsAreD(view, "a|1\na|2\na|3"));
    // The whole multi-edit insert is a single undo transaction.
    utassert(len(view.input->undo.undos) == 1);
    ViewAct(view, InputAction::Backspace);
    Flush(view);
    utassert(CursorsAreD(view, "|1\n|2\n|3"));
    InputViewFree(&view);
}

template <int Count>
static void ExpectInputSelections(const InputView& v,
                                  const InputSelection (&expected)[Count]) {
    Vec<InputSelection> actual = InputSelections(v.input);
    utassert(len(actual) == Count);
    for (int i = 0; i < len(actual) && i < Count; i++) {
        utassert(actual[i].range.start == expected[i].range.start &&
                 actual[i].range.end == expected[i].range.end &&
                 actual[i].reversed == expected[i].reversed);
    }
}

// state.rs test_selections_round_trip_with_directions.
static void SelectionsRoundTripWithDirections() {
    InputView view = InputViewBuildEditor([](InputState* state, App*) {
        InputDefaultValue(state, StrL("one two three four five"));
    });
    InputState* state = view.input;
    InputFocus(state, view.app, view.win);
    ExpectInputSelections(view, {{{0, 0}, false}});

    const InputSelection input[] = {
        {{8, 13}, true},
        {{19, 23}, true},
        {{5, 5}, true},
        {{0, 3}, false},
    };
    const InputSelection expected[] = {
        {{8, 13}, true},
        {{0, 3}, false},
        {{5, 5}, false},
        {{19, 23}, true},
    };
    InputSetSelections(state, view.app, view.win, input, dimofi(input));
    ExpectInputSelections(view, expected);
    utassert(InputIsSelectionReversed(state) && InputCursor(state) == 8);

    Vec<InputSelection> saved = InputSelections(state);
    InputSetSelections(state, view.app, view.win, saved);
    ExpectInputSelections(view, expected);

    TestSimulateKeystrokes(view.win, "x");
    utassert(ViewValueIs(view, "x txwo x four x"));
    ViewAct(view, InputAction::Undo);
    utassert(ViewValueIs(view, "one two three four five"));
    ExpectInputSelections(view, expected);

    ViewAct(view, InputAction::SelectRight);
    ExpectInputSelections(
        view,
        {{{9, 13}, true}, {{0, 4}, false}, {{5, 6}, false}, {{20, 23}, true}});
    InputViewFree(&view);
}

// state.rs test_set_selections_clips_and_merges.
static void SetSelectionsClipsAndMerges() {
    InputView view = InputViewBuildTextarea([](InputState* state, App*) {
        InputDefaultValue(state, StrL("abcdef\r\nxyz"));
    });
    InputState* state = view.input;
    InputFocus(state, view.app, view.win);
    auto restore = [&]<int N>(const InputSelection(&selections)[N]) {
        InputSetSelections(state, view.app, view.win, selections, N);
    };
    restore({{{2, 5}, true}, {{0, 3}, false}, {{4, 6}, false}});
    ExpectInputSelections(view, {{{0, 6}, true}});

    restore({{{0, 1}, false}, {{3, 3}, true}, {{3, 5}, false}});
    ExpectInputSelections(view, {{{0, 1}, false}, {{3, 5}, false}});

    restore({{{9, 9}, false}, {{7, 7}, false}, {{20, 30}, true}});
    const InputSelection clipped[] = {
        {{9, 9}, false},
        {{6, 6}, false},
        {{11, 11}, false},
    };
    ExpectInputSelections(view, clipped);
    InputSetSelections(state, view.app, view.win, nullptr, 0);
    ExpectInputSelections(view, clipped);

    InputSetSelectedRange(state, view.app, view.win, 1, 2);
    ExpectInputSelections(view, {{{1, 2}, false}});
    ViewAct(view, InputAction::SelectLeft);
    ViewAct(view, InputAction::SelectLeft);
    ViewAct(view, InputAction::SelectRight);
    ExpectInputSelections(view, {{{1, 1}, false}});

    // Nonempty ranges expand to whole UTF-8 characters while carets clamp.
    InputSetValue(state, StrL("\xc3\xa9 b\xf0\x9f\x99\x82 c"));
    restore({{{10, 10}, false}, {{5, 7}, true}, {{-4, -4}, true}});
    ExpectInputSelections(view,
                          {{{10, 10}, false}, {{0, 0}, false}, {{4, 8}, true}});
    InputViewFree(&view);
}

// state.rs test_set_selections_keeps_first_on_single_line.
static void SetSelectionsKeepsFirstOnSingleLine() {
    InputView view = InputViewBuild([](InputState* state, App*) {
        InputDefaultValue(state, StrL("one two"));
    });
    InputFocus(view.input, view.app, view.win);
    const InputSelection selections[] = {{{4, 7}, true}, {{0, 3}, false}};
    InputSetSelections(view.input, view.app, view.win, selections,
                       dimofi(selections));
    ExpectInputSelections(view, {{{4, 7}, true}});
    InputViewFree(&view);
}

// state.rs test_add_selection.
static void AddSelection() {
    InputView view = InputViewNew();
    InputSetValue(view.input, StrL("foo bar foo"));
    InputSetSelectedRange(view.input, view.app, view.win, 0, 3);
    InputAddSelection(view.input, view.app, view.win, 8, 11);
    // A range that is already selected adds nothing.
    InputAddSelection(view.input, view.app, view.win, 0, 3);
    utassert(ViewRangeIs(view, 0, 3));
    utassert(len(view.input->extraCursors) == 1);
    utassert(view.input->extraCursors[0].range.start == 8);
    utassert(view.input->extraCursors[0].range.end == 11);
    ViewTypeText(view, "x");
    Flush(view);
    utassert(ViewValueIs(view, "x bar x"));
    InputViewFree(&view);
}

// state.rs test_add_selection_preserves_crlf_boundaries.
static void AddSelectionPreservesCrlfBoundaries() {
    InputView view = InputViewBuildTextarea();
    InputSetValue(view.input, StrL("a\r\nb"));
    InputSetSelectedRange(view.input, view.app, view.win, 4, 4);
    InputAddSelection(view.input, view.app, view.win, 2, 2);
    utassert(ViewRangeIs(view, 4, 4));
    utassert(len(view.input->extraCursors) == 1);
    utassert(view.input->extraCursors[0].range.start == 1);
    utassert(view.input->extraCursors[0].range.end == 1);
    ViewTypeText(view, "x");
    Flush(view);
    utassert(ViewValueIs(view, "ax\r\nbx"));

    InputSetValue(view.input, StrL("a\r\nb"));
    InputSetSelectedRange(view.input, view.app, view.win, 4, 4);
    InputAddSelection(view.input, view.app, view.win, 2, 3);
    ViewAct(view, InputAction::Cut);
    Flush(view);
    utassert(ClipboardIsB("\r\n"));
    utassert(ViewValueIs(view, "ab"));
    InputViewFree(&view);
}

// state.rs test_add_selection_merges_overlaps_before_copy_and_cut.
static void AddSelectionMergesOverlapsBeforeCopyAndCut() {
    InputView view = InputViewNew();
    int ranges[3][4] = {
        {2, 5, 0, 0},
        {0, 5, 0, 0},
        {3, 5, 2, 4},
    };
    int counts[3] = {1, 1, 2};
    for (int s = 0; s < 3; s++) {
        InputSetValue(view.input, StrL("abcdef"));
        InputSetSelectedRange(view.input, view.app, view.win, 0, 3);
        for (int i = 0; i < counts[s]; i++) {
            InputAddSelection(view.input, view.app, view.win, ranges[s][i * 2],
                              ranges[s][i * 2 + 1]);
        }
        utassert(len(view.input->extraCursors) == 0);
        utassert(ViewRangeIs(view, 0, 5));
        ViewAct(view, InputAction::Copy);
        utassert(ClipboardIsB("abcde"));
        ViewAct(view, InputAction::Cut);
        Flush(view);
        utassert(ClipboardIsB("abcde"));
        utassert(ViewValueIs(view, "f"));
        ViewAct(view, InputAction::Undo);
        Flush(view);
        utassert(ViewValueIs(view, "abcdef"));
        utassert(ViewRangeIs(view, 0, 5));
    }
    InputViewFree(&view);
}

// state.rs test_add_selection_clears_inline_completion.
static void AddSelectionClearsInlineCompletion() {
    InputView view = InputViewNew();
    InputSetValue(view.input, StrL("aa\naa"));
    InputSetSelectedRange(view.input, view.app, view.win, 2, 2);
    view.input->inlineCompletion.text = StrL("suggestion");
    InputAddSelection(view.input, view.app, view.win, 5, 5);
    utassert(!InputHasInlineCompletion(view.input));
    ViewAct(view, InputAction::IndentInline);
    Flush(view);
    utassert(ViewValueIs(view, "aa  \naa  "));
    utassert(InputCursorCount(view.input) == 2);

    InputSetValue(view.input, StrL("aa\naa"));
    InputSetSelectedRange(view.input, view.app, view.win, 2, 2);
    view.input->inlineCompletionProvider = &TestInlineCompletion;
    gInlineCalls = 0;
    InputScheduleInlineCompletion(view.input);
    InputAddSelection(view.input, view.app, view.win, 5, 5);
    utassert(!InputUpdateInlineCompletion(view.input, false));
    utassert(gInlineCalls == 0);
    utassert(!InputHasInlineCompletion(view.input));
    utassert(InputCursorCount(view.input) == 2);
    utassert(ViewValueIs(view, "aa\naa"));
    InputViewFree(&view);
}

// state.rs test_add_cursor_below_preserves_column.
static void AddCursorBelowPreservesColumn() {
    InputView view = MultiLineD();
    SetupCursorsD(view, "ab|cd\nabcd");
    ViewAct(view, InputAction::AddCursorBelow);
    Flush(view);
    utassert(CursorsAreD(view, "ab|cd\nab|cd"));
    InputViewFree(&view);
}

// state.rs test_add_cursor_at_rejects_duplicates.
static void AddCursorAtRejectsDuplicates() {
    InputView view = MultiLineD();
    SetupCursorsD(view, "he|llo");
    // Duplicate of the existing cursor is rejected.
    InputAddCursorAt(view.input, view.app, view.win, 2);
    utassert(InputCursorCount(view.input) == 1);
    // A distinct offset adds a cursor.
    InputAddCursorAt(view.input, view.app, view.win, 4);
    utassert(InputCursorCount(view.input) == 2);
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_multi_cursor_undo_redo_restores_selections.
static void MultiCursorUndoRedoRestoresSelections() {
    InputView view = MultiLineD();
    SetupCursorsD(view, "|1\n|2\n|3");
    ViewTypeText(view, "a");
    Flush(view);
    utassert(CursorsAreD(view, "a|1\na|2\na|3"));
    ViewAct(view, InputAction::Undo);
    Flush(view);
    utassert(CursorsAreD(view, "|1\n|2\n|3"));
    ViewAct(view, InputAction::Redo);
    Flush(view);
    utassert(CursorsAreD(view, "a|1\na|2\na|3"));
    InputViewFree(&view);
}

// state.rs test_multi_cursor_undo_redo_different_line_lengths.
static void MultiCursorUndoRedoDifferentLineLengths() {
    InputView view = MultiLineD();
    SetupCursorsD(view, "abc123|\nabc12345|\nabc1234567|");
    ViewTypeText(view, "a");
    Flush(view);
    utassert(CursorsAreD(view, "abc123a|\nabc12345a|\nabc1234567a|"));
    ViewAct(view, InputAction::Undo);
    Flush(view);
    utassert(CursorsAreD(view, "abc123|\nabc12345|\nabc1234567|"));
    ViewAct(view, InputAction::Redo);
    Flush(view);
    utassert(CursorsAreD(view, "abc123a|\nabc12345a|\nabc1234567a|"));
    InputViewFree(&view);
}

// state.rs test_multi_cursor_undo_multiple_inserts: the repeated keystrokes
// form one typing gesture.
static void MultiCursorUndoMultipleInserts() {
    InputView view = MultiLineD();
    SetupCursorsD(view, "|1\n|2\n|3");
    const char* chars[] = {"a", "b", "c"};
    for (const char* ch : chars) {
        ViewTypeText(view, ch);
        Flush(view);
    }
    utassert(CursorsAreD(view, "abc|1\nabc|2\nabc|3"));
    utassert(len(view.input->undo.undos) == 1);
    ViewAct(view, InputAction::Undo);
    Flush(view);
    utassert(CursorsAreD(view, "|1\n|2\n|3"));
    ViewAct(view, InputAction::Redo);
    Flush(view);
    utassert(CursorsAreD(view, "abc|1\nabc|2\nabc|3"));
    InputViewFree(&view);
}

// state.rs test_multi_cursor_backspace_run_is_one_undo.
static void MultiCursorBackspaceRunIsOneUndo() {
    InputView view = MultiLineD();
    SetupCursorsD(view, "abc|1\nabc|2\nabc|3");
    for (int i = 0; i < 3; i++) {
        ViewAct(view, InputAction::Backspace);
        Flush(view);
    }
    utassert(CursorsAreD(view, "|1\n|2\n|3"));
    utassert(len(view.input->undo.undos) == 1);
    ViewAct(view, InputAction::Undo);
    Flush(view);
    utassert(CursorsAreD(view, "abc|1\nabc|2\nabc|3"));
    InputViewFree(&view);
}

// state.rs test_adding_a_cursor_splits_the_typing_gesture: the keystroke
// after the cursor was added is its own undo entry.
static void AddingACursorSplitsTheTypingGesture() {
    InputView view = MultiLineD();
    SetupCursorsD(view, "|1\n2\n3");
    ViewTypeText(view, "a");
    ViewAct(view, InputAction::AddCursorBelow);
    ViewTypeText(view, "b");
    Flush(view);
    utassert(CursorsAreD(view, "ab|1\n2b|\n3"));
    ViewAct(view, InputAction::Undo);
    Flush(view);
    utassert(CursorsAreD(view, "a|1\n2|\n3"));
    InputViewFree(&view);
}

// state.rs test_multi_cursor_indent_is_one_undo.
static void MultiCursorIndentIsOneUndo() {
    InputView view = MultiLineD();
    SetupCursorsD(view, "|1\n|2\n|3");
    ViewAct(view, InputAction::IndentInline);
    utassert(len(view.input->undo.undos) == 1);
    ViewAct(view, InputAction::Undo);
    Flush(view);
    utassert(CursorsAreD(view, "|1\n|2\n|3"));
    InputViewFree(&view);
}

// state.rs test_tab_inserts_literal_when_indent_with_tab_is_off.
static void TabInsertsLiteralWhenIndentWithTabIsOff() {
    InputView view = MultiLineD();
    SetupCursorsD(view, "|abc");
    InputSetIndentWithTab(view.input, false, view.app, view.win);
    ViewAct(view, InputAction::IndentInline);
    utassert(CursorsAreD(view, "\t|abc"));
    ViewAct(view, InputAction::Undo);
    utassert(CursorsAreD(view, "|abc"));

    SetupCursorsD(view, "  |abc");
    InputFocus(view.input, view.app, view.win);
    TestSimulateKeystrokes(view.win, "shift-tab");
    utassert(CursorsAreD(view, "|abc"));
    TestSimulateKeystrokes(view.win, "tab");
    utassert(CursorsAreD(view, "\t|abc"));

    SetupCursorsD(view, "|1\n|2");
    ViewAct(view, InputAction::IndentInline);
    utassert(CursorsAreD(view, "\t|1\n\t|2"));
    ViewAct(view, InputAction::Undo);
    utassert(CursorsAreD(view, "|1\n|2"));

    view.input->readonly = true;
    ViewAct(view, InputAction::IndentInline);
    utassert(CursorsAreD(view, "|1\n|2"));
    InputViewFree(&view);
}

// state.rs test_multi_cursor_indent_then_outdent_roundtrips: cursors at line
// starts.
static void MultiCursorIndentThenOutdentRoundtrips() {
    InputView view = MultiLineD();
    SetupCursorsD(view, "|1\n|2\n|3");
    ViewAct(view, InputAction::IndentInline);
    Flush(view);
    utassert(CursorsAreD(view, "  |1\n  |2\n  |3"));
    ViewAct(view, InputAction::OutdentInline);
    Flush(view);
    utassert(CursorsAreD(view, "|1\n|2\n|3"));
    InputViewFree(&view);
}

// state.rs test_inline_outdent_only_removes_line_indentation: a mid-line
// indent lands at the cursor, and the outdent does not take it back — it
// only ever removes leading line indentation.
static void InlineOutdentOnlyRemovesLineIndentation() {
    InputView view = MultiLineD();
    SetupCursorsD(view, "1|2\n1|2");
    ViewAct(view, InputAction::IndentInline);
    Flush(view);
    utassert(CursorsAreD(view, "1  |2\n1  |2"));
    ViewAct(view, InputAction::OutdentInline);
    Flush(view);
    utassert(CursorsAreD(view, "1  |2\n1  |2"));
    // A line with leading indentation loses that, wherever the cursor is.
    SetupCursorsD(view, "  1|2\n  1|2");
    ViewAct(view, InputAction::OutdentInline);
    Flush(view);
    utassert(CursorsAreD(view, "1|2\n1|2"));
    InputViewFree(&view);
}

// state.rs test_readonly_multi_cursor_commands_leave_state_unchanged.
static void ReadonlyMultiCursorCommandsLeaveStateUnchanged() {
    InputView view = MultiLineD();
    SetupCursorsD(view, "a|b\nc|d");
    Selection before[32];
    int n = SelectionRangesD(view.input, before, 32);
    view.input->readonly = true;
    ViewAct(view, InputAction::Backspace);
    ViewAct(view, InputAction::IndentInline);
    utassert(ViewValueIs(view, "ab\ncd\n"));
    utassert(RangesAreD(view.input, before, n));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_multi_cursor_edit_preserves_the_active_cursor: with the
// second caret made the active one, an edit at both keeps it active.
static void MultiCursorEditPreservesTheActiveCursor() {
    InputView view = MultiLineD();
    SetupCursorsD(view, "x|\n|y");
    // selections.swap(0, 1)
    Selection first = view.input->selectedRange;
    view.input->selectedRange = view.input->extraCursors[0].range;
    view.input->extraCursors[0].range = first;
    ViewTypeText(view, "!");
    // The active caret was the one before `y`; both carets typed one `!`.
    utassert(ViewValueIs(view, "x!\n!y\n"));
    utassert(ViewRangeIs(view, 4, 4));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_insert_shortcuts_copy_and_paste.
static void InsertShortcutsCopyAndPaste() {
#if !GPUI_OS_MAC
    InputView view = InputViewBuild();
    SetupCursorsD(view, "a|bc");
    InputFocus(view.input, view.app, view.win);

    // Shift+Insert pastes the clipboard content at the cursor.
    TestWriteToClipboard(StrL("P"));
    TestSimulateKeystrokes(view.win, "shift-insert");
    utassert(ViewValueIs(view, "aPbc"));

    // Ctrl+Insert copies the active selection to the clipboard.
    InputSetSelectedRange(view.input, view.app, view.win, 1, 3);
    TestSimulateKeystrokes(view.win, "ctrl-insert");
    utassert(base::StrEq(TestReadFromClipboard(GetTempArena()), StrL("Pb")));
    InputViewFree(&view);
#endif
}

// state.rs test_shift_delete_cuts_selection.
static void ShiftDeleteCutsSelection() {
#if !GPUI_OS_MAC
    InputView view = InputViewBuild();
    SetupCursorsD(view, "a|bc");
    InputFocus(view.input, view.app, view.win);

    // Shift+Delete moves the selected text to the clipboard instead of
    // silently deleting it.
    InputSetSelectedRange(view.input, view.app, view.win, 1, 3);
    TestSimulateKeystrokes(view.win, "shift-delete");
    utassert(ViewValueIs(view, "a"));
    utassert(base::StrEq(TestReadFromClipboard(GetTempArena()), StrL("bc")));
    InputViewFree(&view);
#endif
}

// The labels of the fold buttons in the last frame's accessibility tree: the
// only one of its buttons, or an empty string.
static Str OnlyButtonLabel(const Window* win) {
    Vec<TestElementSnapshot> matches;
    TestTryFindAll(win, {}, &matches, nullptr);
    Str label = {};
    int n = 0;
    for (const TestElementSnapshot& node : matches) {
        if (node.semantic->info.role == AccessibilityRole::Button) {
            label = node.semantic->info.label;
            n++;
        }
    }
    return n == 1 ? label : Str{};
}

// kit tests/integration/editor_a11y.rs
// gutter_fold_arrows_are_named_for_screen_readers. Each arrow is named after
// what pressing it does. The labels are compared with the catalogue's.
static void GutterFoldArrowsAreNamedForScreenReaders() {
    InputView view = InlayView(StrL("start\ninside\nend\ntail"));
    FoldRange fold = {0, 2};
    InputSetFoldCandidates(view.input, &fold, 1);
    TestDraw(view.win);
    utassert(
        base::StrEq(OnlyButtonLabel(view.win), component::Tr("Input.Fold")));
    utassert(len(view.input->foldIcons) == 1);
    if (len(view.input->foldIcons) == 1) {
        Bounds icon = view.input->foldIcons[0].bounds;
        TestSimulateClick(view.win, {icon.CenterX(), icon.CenterY()});
        TestDraw(view.win);
        utassert(base::StrEq(OnlyButtonLabel(view.win),
                             component::Tr("Input.Unfold")));
    }
    InputViewFree(&view);
}

// kit tests/integration/input/editor.rs
// block_indent_skips_the_line_a_selection_ends_at_the_start_of.
static void BlockIndentSkipsTheLineASelectionEndsAtTheStartOf() {
    InputView view = InputViewNew();
    InputSetValue(view.input, StrL("one\ntwo\nthree"));
    InputFocus(view.input, view.app, view.win);
    ViewAct(view, InputAction::MoveToStart);
    TestSimulateKeystrokes(view.win, "shift-down shift-down");
    utassert(ViewRangeIs(view, 0, 8));
    TestSimulateKeystrokes(view.win, "secondary-]");
    utassert(ViewValueIs(view, "  one\n  two\nthree"));
    utassert(ViewRangeIs(view, 2, 12));
    TestSimulateKeystrokes(view.win, "secondary-[");
    utassert(ViewValueIs(view, "one\ntwo\nthree"));
    utassert(ViewRangeIs(view, 0, 8));
    InputViewFree(&view);
}

// Replaces "hello" with nothing and types "XY" in its place, the way a modal
// editing layer does for a change command followed by an insert session.
static void ChangeWordAndType(const InputView& view) {
    ViewTypeText(view, "");
    ViewTypeText(view, "X");
    ViewTypeText(view, "Y");
}

static void SelectHello(const InputView& view) {
    InputSetValue(view.input, StrL("hello world"));
    SetSelectedRangeB(view, 0, 5);
}

// state.rs test_undo_without_a_group_keeps_a_replace_and_the_typing_apart.
static void UndoWithoutAGroupKeepsAReplaceAndTheTypingApart() {
    InputView view = InputViewBuild();
    SelectHello(view);
    ChangeWordAndType(view);
    utassert(ViewValueIs(view, "XY world"));
    UndoB(view);
    utassert(ViewValueIs(view, " world"));
    UndoB(view);
    utassert(ViewValueIs(view, "hello world"));
    InputViewFree(&view);
}

// state.rs test_undo_group_makes_a_replace_and_typing_one_step.
static void UndoGroupMakesAReplaceAndTypingOneStep() {
    InputView view = InputViewBuild();
    SelectHello(view);
    InputBeginUndoGroup(view.input);
    ChangeWordAndType(view);
    InputEndUndoGroup(view.input);
    utassert(ViewValueIs(view, "XY world"));
    UndoB(view);
    utassert(ViewValueIs(view, "hello world"));
    utassert(ViewRangeIs(view, 0, 5));
    RedoB(view);
    utassert(ViewValueIs(view, "XY world"));
    utassert(ViewRangeIs(view, 2, 2));
    InputViewFree(&view);
}

// state.rs test_undo_group_survives_cursor_moves.
static void UndoGroupSurvivesCursorMoves() {
    InputView view = InputViewBuild();
    InputSetValue(view.input, StrL("ab"));
    SetSelectedRangeB(view, 2, 2);
    InputBeginUndoGroup(view.input);
    ViewTypeText(view, "1");
    ViewAct(view, InputAction::MoveLeft);
    ViewTypeText(view, "2");
    InputEndUndoGroup(view.input);
    utassert(ViewValueIs(view, "ab21"));
    UndoB(view);
    utassert(ViewValueIs(view, "ab"));
    InputViewFree(&view);
}

// state.rs test_undo_group_holds_ime_composition.
static void UndoGroupHoldsImeComposition() {
    InputView view = InputViewBuild();
    InputBeginUndoGroup(view.input);
    ViewTypeText(view, "a ");
    MarkB(view, "n");
    MarkB(view, "ni");
    MarkB(view, "\xE4\xBD\xA0");
    InputUnmarkText(view.input, view.app, view.win);
    ViewTypeText(view, " b");
    InputEndUndoGroup(view.input);
    utassert(ViewValueIs(view, "a \xE4\xBD\xA0 b"));
    UndoB(view);
    utassert(ViewValueIs(view, ""));
    InputViewFree(&view);
}

// state.rs test_undo_group_survives_an_unmark_without_a_composition.
static void UndoGroupSurvivesAnUnmarkWithoutAComposition() {
    InputView view = InputViewBuild();
    InputBeginUndoGroup(view.input);
    ViewTypeText(view, "a");
    // Platforms send this on focus changes and input source switches.
    InputUnmarkText(view.input, view.app, view.win);
    ViewTypeText(view, "b");
    InputEndUndoGroup(view.input);
    utassert(ViewValueIs(view, "ab"));
    UndoB(view);
    utassert(ViewValueIs(view, ""));
    InputViewFree(&view);
}

// state.rs test_undo_groups_nest_and_only_the_outermost_makes_the_step.
static void UndoGroupsNestAndOnlyTheOutermostMakesTheStep() {
    InputView view = InputViewBuild();
    InputBeginUndoGroup(view.input);
    InputBeginUndoGroup(view.input);
    InputInsert(view.input, view.app, view.win, StrL("one"));
    InputEndUndoGroup(view.input);
    InputInsert(view.input, view.app, view.win, StrL(" two"));
    InputEndUndoGroup(view.input);
    utassert(ViewValueIs(view, "one two"));
    UndoB(view);
    utassert(ViewValueIs(view, ""));
    InputViewFree(&view);
}

// state.rs test_undo_closes_an_open_group_and_a_late_end_does_nothing.
static void UndoClosesAnOpenGroupAndALateEndDoesNothing() {
    InputView view = InputViewBuild();
    InputBeginUndoGroup(view.input);
    InputInsert(view.input, view.app, view.win, StrL("a"));
    UndoB(view);
    utassert(ViewValueIs(view, ""));

    InputEndUndoGroup(view.input);
    InputInsert(view.input, view.app, view.win, StrL("b"));
    UndoB(view);
    utassert(ViewValueIs(view, ""));
    utassert(view.input->undo.transactionDepth == 0);
    InputViewFree(&view);
}

// state.rs test_an_empty_undo_group_leaves_no_step.
static void AnEmptyUndoGroupLeavesNoStep() {
    InputView view = InputViewBuild();
    InputBeginUndoGroup(view.input);
    InputEndUndoGroup(view.input);
    utassert(len(view.input->undo.undos) == 0);
    InputViewFree(&view);
}

// kit input/editor.rs outdent_removes_a_partial_indent_or_a_tab.
static void OutdentRemovesAPartialIndentOrATab() {
    InputView view = InputViewNew();
    InputSetValue(view.input, StrL("one\n two\n\tthree\n   four"));
    InputFocus(view.input, view.app, view.win);
    ViewAct(view, InputAction::MoveToEnd);
    ViewAct(view, InputAction::SelectToStart);
    TestSimulateKeystrokes(view.win, "secondary-[");
    utassert(ViewValueIs(view, "one\ntwo\nthree\n four"));
    utassert(ViewRangeIs(view, 0, 19));
    TestSimulateKeystrokes(view.win, "right shift-tab");
    utassert(ViewValueIs(view, "one\ntwo\nthree\nfour"));
    utassert(ViewCursor(view) == 18);
    InputViewFree(&view);
}

// kit input/editor.rs block_indent_leaves_the_empty_lines_of_a_selection_empty.
static void BlockIndentLeavesTheEmptyLinesOfASelectionEmpty() {
    InputView view = InputViewNew();
    InputSetValue(view.input, StrL("one\n\ntwo\n\r\nthree"));
    InputFocus(view.input, view.app, view.win);
    ViewAct(view, InputAction::MoveToEnd);
    ViewAct(view, InputAction::SelectToStart);
    TestSimulateKeystrokes(view.win, "secondary-]");
    utassert(ViewValueIs(view, "  one\n\n  two\n\r\n  three"));
    utassert(ViewRangeIs(view, 2, 22));
    TestSimulateKeystrokes(view.win, "secondary-[");
    utassert(ViewValueIs(view, "one\n\ntwo\n\r\nthree"));
    // A caret on an empty line still indents it.
    ViewAct(view, InputAction::MoveToStart);
    TestSimulateKeystrokes(view.win, "down secondary-]");
    utassert(ViewValueIs(view, "one\n  \ntwo\n\r\nthree"));
    InputViewFree(&view);
}

// selection.rs test_line_range_leaves_the_crlf_out.
static void LineRangeLeavesTheCrlfOut() {
    const struct {
        Str text;
        int offset;
        Selection want;
    } cases[] = {
        {StrL("first\r\nsecond\r\nthird"), 2, {0, 5}},
        {StrL("first\r\nsecond\r\nthird"), 9, {7, 13}},
        {StrL("first\r\nsecond\r\nthird"), 16, {15, 20}},
        // A lone `\r` is not a line break, so it stays in the line.
        {StrL("a\rb\nc\r"), 0, {0, 3}},
        {StrL("a\rb\nc\r"), 5, {4, 6}},
    };
    InputState s;
    s.kind = InputKind::Textarea;
    for (const auto& test : cases) {
        InputSetValue(&s, test.text);
        InputSelectLine(&s, nullptr, nullptr, test.offset);
        utassert(s.selectedRange.start == test.want.start &&
                 s.selectedRange.end == test.want.end);
    }
}

// state.rs test_triple_click_on_a_crlf_line_keeps_its_newline.
static void TripleClickOnACrlfLineKeepsItsNewline() {
    InputView view = InputViewBuildTextarea();
    InputSetValue(view.input, StrL("first\r\nsecond"));
    InputSelectLine(view.input, view.app, view.win, 2);
    utassert(ViewRangeIs(view, 0, 5));

    // Typing over the line leaves its CRLF whole.
    ViewTypeText(view, "one");
    utassert(ViewValueIs(view, "one\r\nsecond"));

    // Dragging up from the last line still stops before the CRLF above.
    InputSelectLine(view.input, view.app, view.win, 7);
    utassert(ViewRangeIs(view, 5, 11));
    InputSelectTo(view.input, view.app, view.win, 1);
    utassert(ViewRangeIs(view, 0, 11));
    InputViewFree(&view);
}

// state.rs test_enter_inside_the_indentation_keeps_it: Enter with the caret
// inside a line's indentation keeps the line's indentation instead of adding
// its whole indent again.
static void EnterInsideTheIndentationKeepsIt() {
    InputView view = InputViewNew();
    // The caret, then the text and the caret Enter leaves.
    const struct {
        const char* text;
        int caret;
        const char* want;
        int wantCaret;
    } cases[] = {
        {"    foo", 0, "\n    foo", 1},
        {"    foo", 2, "  \n    foo", 5},
        {"\t\tfoo", 1, "\t\n\t\tfoo", 3},
        {"    foo\n      bar", 2, "  \n    foo\n      bar", 5},
        // At the end of the indentation it is copied as before.
        {"    foo", 4, "    \n    foo", 9},
    };
    for (const auto& test : cases) {
        InputSetValue(view.input, Str(test.text));
        InputMoveTo(view.input, view.app, view.win, test.caret);
        EnterB(view);
        utassert(ViewValueIs(view, test.want));
        utassert(InputCursor(view.input) == test.wantCaret);
    }
    InputViewFree(&view);
}

// ─── signature help (kit/tests/integration/input/signature_help.rs) ──────

// One request the editor made: the caret, why it asked, and what it said
// about the answer on screen. `active` is -1 without one.
struct SignatureRequest {
    int offset = 0;
    SignatureHelpTriggerKind kind = SignatureHelpTriggerKind::Invoked;
    char character = 0;
    int active = -1;

    bool operator==(const SignatureRequest& other) const {
        return offset == other.offset && kind == other.kind &&
               character == other.character && active == other.active;
    }
};

// Knows one function, `draw(x: i32, y: i32)`, and answers for the caret
// inside its parentheses.
struct SignatureEditor {
    InputState editor;
    InputState other;
    // Whether `(` and `,` open it; off is the provider's default.
    bool triggers = false;
    // Add a second signature to every answer, for overload navigation.
    bool overloads = false;
    El* previous = nullptr;
    El* next = nullptr;
    // Move the caret away while a request is being answered.
    bool moveDuringRequest = false;
    Vec<SignatureRequest> requests;
    bool popoverPainted = false;
    El* popover = nullptr;

    static bool Fetch(void* data, Arena* a, Str text, int offset,
                      const SignatureHelpContext* context, SignatureHelp* out) {
        auto* self = (SignatureEditor*)data;
        const SignatureHelp* active = context->activeSignatureHelp;
        utassert(context->isRetrigger == (active != nullptr));
        SignatureRequest request;
        request.offset = offset;
        request.kind = context->triggerKind;
        if (len(context->triggerCharacter) == 1) {
            request.character = context->triggerCharacter.s[0];
        }
        if (active) request.active = active->activeParameter;
        VecAppend(self->requests, request);
        if (self->moveDuringRequest) {
            self->moveDuringRequest = false;
            Window* win = self->editor.focusWin;
            InputMoveTo(&self->editor, win->app, win, offset - 1);
        }
        int depth = 0;
        int commas = 0;
        for (int ix = offset - 1; ix >= 0; ix--) {
            char ch = text.s[ix];
            if (ch == ')') {
                depth++;
            } else if (ch == '(' && depth > 0) {
                depth--;
            } else if (ch == '(') {
                if (!StrEndsWith(Str(text.s, ix), StrL("draw"))) return false;
                static const ParameterInformation parameters[] = {
                    {StrL("x: i32")}, {StrL("y: i32")}, {StrL("z: i32")}};
                // An answer lives in the arena it is given.
                auto* signatures = (SignatureInformation*)Alloc(
                    a, 2 * (int)sizeof(SignatureInformation));
                signatures[0] = {};
                signatures[0].label = StrL("draw(x: i32, y: i32)");
                signatures[0].parameters = parameters;
                signatures[0].nParameters = 2;
                signatures[1] = {};
                signatures[1].label = StrL("draw(x: i32, y: i32, z: i32)");
                signatures[1].parameters = parameters;
                signatures[1].nParameters = 3;
                out->signatures = signatures;
                out->nSignatures = self->overloads ? 2 : 1;
                out->activeParameter = commas;
                return true;
            } else if (ch == ',' && depth == 0) {
                commas++;
            }
        }
        return false;
    }

    static bool IsTrigger(void* data, int, Str text) {
        return ((SignatureEditor*)data)->triggers &&
               (StrEq(text, StrL("(")) || StrEq(text, StrL(",")));
    }

    // Suggests `width` for any letter typed, to put a menu over signature
    // help.
    static int Words(void*, Str, int, Str, const CompletionContext*,
                     CompletionItem* out, int cap) {
        if (cap > 0) out[0].label = StrL("width");
        return 1;
    }

    static El* Render(SignatureEditor* self, Ctx* cx) {
        El* root = Div(cx->a)->SizeFull()->FlexCol()->Pad(16);
        root->Child(component::Input::New(cx, StrL("other"), &self->other)
                        ->IntoEl());
        root->Child(component::Editor::New(cx, StrL("editor"), &self->editor)
                        ->H(300)
                        ->IntoEl());
        self->popover = FindNamedEl(root, "signature-help-popover");
        self->popoverPainted = self->popover != nullptr;
        self->previous = FindNamedEl(root, "signature-help-previous");
        self->next = FindNamedEl(root, "signature-help-next");
        return root;
    }
};

// The call is on the third line, so there is room above it.
static const char* kSignatureText = "one\ntwo\ndraw";
static const int kSignatureEnd = 12;

struct SignatureFixture {
    App* app = nullptr;
    Window* win = nullptr;
    SignatureEditor* view = nullptr;

    explicit SignatureFixture(bool triggers, bool completions = false) {
        app = TestAppNew();
        component::Init(app);
        auto entity = EntityNew<SignatureEditor>(app);
        view = entity.Get(app);
        view->triggers = triggers;
        InputState* s = &view->editor;
        s->kind = InputKind::Editor;
        s->mode.kind = LayoutModeKind::CodeEditor;
        InputSetValue(s, Str(kSignatureText));
        Lsp lsp;
        lsp.SignatureHelp(
            {view, &SignatureEditor::Fetch, &SignatureEditor::IsTrigger});
        if (completions) {
            CompletionProvider words;
            words.completions = &SignatureEditor::Words;
            lsp.Completion(words);
        }
        lsp.Install(s);
        const KeyBinding keys[] = {
            {"ctrl-alt-s", input::ShowSignatureHelp(),
             "Input && mode == editor"},
        };
        KeymapBind(keys, dimofi(keys));
        win = TestWindowOpen(app, entity, 800, 480, 1);
        TestFocus(win, s->focus);
        InputSetSelectedRange(s, app, win, kSignatureEnd, kSignatureEnd);
        TestDraw(win);
        VecClear(view->requests);
    }
    ~SignatureFixture() { TestAppFree(app); }

    void Press(const char* keys) {
        TestSimulateKeystrokes(win, keys);
        TestDraw(win);
    }
    void Input(const char* text) {
        TestSimulateInput(win, Str(text));
        TestDraw(win);
    }
    // The active parameter of the answer on screen, or -1 when closed.
    int Shown() const {
        const SignatureHelp* help = InputSignatureHelp(&view->editor);
        return help ? help->activeParameter : -1;
    }
    // The active signature of the answer on screen: -1 when the answer names
    // none, -2 when closed.
    int ShownSignature() const {
        const SignatureHelp* help = InputSignatureHelp(&view->editor);
        return help ? help->activeSignature : -2;
    }
    int Cursor() const { return InputCursor(&view->editor); }
    void Click(El* button) {
        utassert(button && button->w > 0);
        if (!button) return;
        TestSimulateClick(
            win, {button->x + button->w / 2, button->y + button->h / 2});
        TestDraw(win);
    }
    // Takes the requests made since the last call: exactly one, this one.
    bool Requested(SignatureRequest want) {
        bool same = len(view->requests) == 1 && view->requests[0] == want;
        VecClear(view->requests);
        return same;
    }
    bool NoRequests() const { return len(view->requests) == 0; }
    bool Focused() const {
        return FocusHandleIsFocused(win, view->editor.focus);
    }
};

using SignatureKind = SignatureHelpTriggerKind;

static void ATriggerOpensSignatureHelpAndEditsKeepItInStep() {
    SignatureFixture fixture(true);
    utassert(fixture.Shown() == -1);

    fixture.Input("(");
    const int end = kSignatureEnd;
    utassert(fixture
                 .Requested({end + 1, SignatureKind::TriggerCharacter, '('}));
    utassert(fixture.Shown() == 0);
    utassert(fixture.view->popoverPainted);

    // Typing inside the call asks again, as a retrigger with the answer
    // shown.
    fixture.Input("1");
    utassert(fixture.Requested({end + 2, SignatureKind::ContentChange, 0, 0}));
    utassert(fixture.Shown() == 0);

    // A retrigger character moves on to the next parameter.
    fixture.Input(",");
    utassert(
        fixture.Requested({end + 3, SignatureKind::TriggerCharacter, ',', 0}));
    utassert(fixture.Shown() == 1);

    // Deleting back over the comma follows the caret too.
    fixture.Press("backspace");
    utassert(fixture.Requested({end + 2, SignatureKind::ContentChange, 0, 1}));
    utassert(fixture.Shown() == 0);
    utassert(fixture.Focused());
}

static void TypingOpensNothingUntilTheProviderOptsIn() {
    SignatureFixture fixture(false);
    fixture.Input("(");
    utassert(fixture.NoRequests());
    utassert(fixture.Shown() == -1);
    utassert(!fixture.view->popoverPainted);

    // The command asks for the caret as it is.
    fixture.Press("ctrl-alt-s");
    utassert(fixture.Requested({kSignatureEnd + 1, SignatureKind::Invoked}));
    utassert(fixture.Shown() == 0);
    utassert(fixture.view->popoverPainted);
}

static void ShowSignatureHelpFromACommandFocusesTheEditor() {
    SignatureFixture fixture(false);
    fixture.Input("(");
    TestFocus(fixture.win, fixture.view->other.focus);
    utassert(!fixture.Focused());
    InputShowSignatureHelp(&fixture.view->editor, fixture.app, fixture.win);
    TestDraw(fixture.win);
    utassert(fixture.Shown() == 0);
    utassert(fixture.Focused());
}

static void MovingTheCaretOutOfTheCallClosesSignatureHelp() {
    SignatureFixture fixture(true);
    fixture.Input("(");
    utassert(fixture.Shown() == 0);
    VecClear(fixture.view->requests);

    // The provider has no signature before the parenthesis, which closes it.
    fixture.Press("left");
    utassert(
        fixture.Requested({kSignatureEnd, SignatureKind::ContentChange, 0, 0}));
    utassert(fixture.Shown() == -1);
    TestDraw(fixture.win);
    utassert(!fixture.view->popoverPainted);

    // Once closed, moving back into the call does not ask again.
    fixture.Press("right");
    utassert(fixture.NoRequests());
    utassert(fixture.Shown() == -1);
}

static void EscapeClosesSignatureHelpAndKeepsTextAndFocus() {
    SignatureFixture fixture(true);
    fixture.Input("(");
    Str typed = StrDup(InputValue(&fixture.view->editor));
    utassert(fixture.Shown() == 0);
    fixture.Press("escape");
    utassert(fixture.Shown() == -1);
    utassert(!fixture.view->popoverPainted);
    utassert(StrEq(InputValue(&fixture.view->editor), typed));
    StrFree(typed);
    utassert(fixture.Focused());

    // Closed by Escape, it stays closed while typing on in the call.
    VecClear(fixture.view->requests);
    fixture.Input("1");
    utassert(fixture.NoRequests());
    utassert(fixture.Shown() == -1);
}

static void EscapeClosesTheCompletionMenuBeforeSignatureHelp() {
    SignatureFixture fixture(true, true);
    fixture.Input("(");
    fixture.Input("w");
    utassert(fixture.view->editor.completion.open);
    utassert(fixture.Shown() == 0);

    fixture.Press("escape");
    utassert(!fixture.view->editor.completion.open);
    utassert(fixture.Shown() == 0);

    fixture.Press("escape");
    utassert(fixture.Shown() == -1);
    utassert(fixture.Focused());
}

static void LosingFocusClosesSignatureHelp() {
    SignatureFixture fixture(true);
    fixture.Input("(");
    utassert(fixture.Shown() == 0);
    TestFocus(fixture.win, fixture.view->other.focus);
    TestDraw(fixture.win);
    utassert(fixture.Shown() == -1);
    utassert(!fixture.view->popoverPainted);
}

// a_late_answer_for_an_old_caret_is_dropped. This provider answers
// synchronously, so the caret moves while it runs.
static void ALateSignatureAnswerForAnOldCaretIsDropped() {
    SignatureFixture fixture(false);
    fixture.Input("(1, 2");
    fixture.view->moveDuringRequest = true;
    InputShowSignatureHelp(&fixture.view->editor, fixture.app, fixture.win);
    utassert(len(fixture.view->requests) == 1);
    utassert(fixture.Shown() == -1);
    // Moving the caret asks again and cancels the first request.
    TestDraw(fixture.win);
    utassert(len(fixture.view->requests) == 2);
    utassert(fixture.Shown() == 1);
}

static void SignatureHelpOpensAboveTheCaret() {
    SignatureFixture fixture(true);
    fixture.Input("(");
    TestDraw(fixture.win);
    El* popover = fixture.view->popover;
    utassert(popover && popover->h > 0);
    Point caret = {};
    utassert(InputLastCaretPoint(&fixture.view->editor, fixture.win,
                                 InputCursor(&fixture.view->editor), &caret));
    if (popover) utassert(popover->y + popover->h <= caret.y);
}

static void ShowSignatureHelpWithoutAProviderDoesNothing() {
    SignatureFixture fixture(false);
    SignatureHelpProvider{}.Install(&fixture.view->editor);
    fixture.Input("(");
    fixture.Press("ctrl-alt-s");
    utassert(fixture.NoRequests());
    utassert(fixture.Shown() == -1);
}

static bool ParameterRangeIs(const char* label,
                             const ParameterInformation* parameters, int n,
                             int ix, int start, int end) {
    SignatureInformation signature;
    signature.label = Str(label);
    signature.parameters = parameters;
    signature.nParameters = n;
    ByteRange range = {-1, -1};
    component::ParameterLabelRange(signature, ix, &range);
    return range.start == start && range.end == end;
}

// signature_help_popover.rs simple_labels_are_found_in_their_own_place.
static void SimpleSignatureLabelsAreFoundInTheirOwnPlace() {
    const ParameterInformation draw[] = {{StrL("x: i32")}, {StrL("y: i32")}};
    const char* label = "draw(x: i32, y: i32)";
    utassert(ParameterRangeIs(label, draw, 2, 0, 5, 11));
    utassert(ParameterRangeIs(label, draw, 2, 1, 13, 19));
    utassert(ParameterRangeIs(label, draw, 2, 2, -1, -1));

    // `max` is the function's name and `a` is in `max`; both parameters are
    // found inside the parentheses, the second after the first.
    const ParameterInformation max[] = {
        {StrL("max")}, {StrL("a")}, {StrL("a")}};
    label = "max(max, a, a)";
    utassert(ParameterRangeIs(label, max, 3, 0, 4, 7));
    utassert(ParameterRangeIs(label, max, 3, 1, 9, 10));
    utassert(ParameterRangeIs(label, max, 3, 2, 12, 13));

    // A parameter named like part of another word is matched whole.
    const ParameterInformation fill[] = {{StrL("i")}};
    utassert(ParameterRangeIs("fill(id: Id, i: usize)", fill, 1, 0, 13, 14));

    const ParameterInformation missing[] = {{StrL("b")}};
    utassert(ParameterRangeIs("f(a)", missing, 1, 0, -1, -1));
}

// signature_help_popover.rs label_offsets_are_utf16.
static void SignatureLabelOffsetsAreUtf16() {
    // `é` is one UTF-16 unit and two bytes; `𝑥` is two units and four bytes.
    const char* label = "café(𝑥: f64, y: f64)";
    const ParameterInformation offsets[] = {{{}, 5, 12}, {{}, 14, 20}};
    utassert(ParameterRangeIs(label, offsets, 2, 0, 6, 15));
    utassert(ParameterRangeIs(label, offsets, 2, 1, 17, 23));

    // Offsets inside a surrogate pair or past the label highlight nothing.
    const ParameterInformation broken[] = {{{}, 6, 9}};
    utassert(ParameterRangeIs(label, broken, 1, 0, -1, -1));
    const ParameterInformation past[] = {{{}, 14, 99}};
    utassert(ParameterRangeIs(label, past, 1, 0, -1, -1));
}

// signature_help_popover.rs
// the_active_signature_and_parameter_follow_the_protocol.
static void TheActiveSignatureAndParameterFollowTheProtocol() {
    const ParameterInformation parameters[] = {{StrL("a")}, {StrL("b")}};
    SignatureInformation signatures[2];
    signatures[0].label = StrL("f(a)");
    signatures[0].parameters = parameters;
    signatures[0].nParameters = 1;
    signatures[1].label = StrL("f(a, b)");
    signatures[1].parameters = parameters;
    signatures[1].nParameters = 2;
    signatures[1].activeParameter = 1;
    SignatureHelp help;
    help.signatures = signatures;
    help.nSignatures = 2;

    // A missing index is the first signature and its first parameter.
    const SignatureInformation* shown = component::ActiveSignature(help);
    utassert(shown == &signatures[0]);
    utassert(component::ActiveParameter(help, *shown) == 0);

    // An index out of range falls back to the first signature.
    help.activeSignature = 7;
    utassert(component::ActiveSignature(help) == &signatures[0]);

    // The signature's own active parameter wins over the answer's.
    help.activeSignature = 1;
    help.activeParameter = 0;
    shown = component::ActiveSignature(help);
    utassert(component::ActiveParameter(help, *shown) == 1);

    // An extra argument past the last parameter highlights nothing.
    help.activeSignature = 0;
    help.activeParameter = 1;
    shown = component::ActiveSignature(help);
    utassert(component::ActiveParameter(help, *shown) == -1);
}

// state.rs replace_in_one_line_moves_past_only_the_text_inserted.
static void ReplaceInOneLineMovesPastOnlyTheTextInserted() {
    const struct {
        bool regex;
        const char* query;
        const char* replacement;
        const char* after;
    } cases[] = {
        {false, "a", "A\r\n", "A A A"},
        {true, "(a)", "$1\t\n", "a a a"},
    };
    for (const auto& it : cases) {
        InputState s;
        InputSetValue(&s, StrL("a a a"));
        InputSetSearchRegex(&s, nullptr, nullptr, it.regex);
        InputSetSearchQuery(&s, nullptr, nullptr, Str(it.query), true);
        const int next[] = {1, 2, 0};
        for (int i = 0; i < 3; i++) {
            utassert(InputSearchReplaceOne(&s, nullptr, nullptr,
                                           Str(it.replacement)));
            utassert(SearchMatcherIndex(&s.search.matcher) == next[i]);
        }
        utassert(ValueIs(s, it.after));
    }
}

static bool RejectTextWithX(Str text, int64_t) {
    return !base::StrContains(text, StrL("x"));
}

// state.rs replace_moves_on_when_the_field_refuses_an_edit.
static void ReplaceMovesOnWhenTheFieldRefusesAnEdit() {
    InputState s;
    s.validate = &RejectTextWithX;
    InputSetValue(&s, StrL("a a a"));
    InputSetSearchQuery(&s, nullptr, nullptr, StrL("a"), false);
    const int next[] = {1, 2, 0};
    for (int i = 0; i < 3; i++) {
        utassert(InputSearchReplaceOne(&s, nullptr, nullptr, StrL("x")));
        utassert(ValueIs(s, "a a a"));
        utassert(SearchMatcherIndex(&s.search.matcher) == next[i]);
    }
}

// state.rs test_replace_moves_past_a_replacement_that_matches.
static void ReplaceMovesPastAReplacementThatMatches() {
    const struct {
        const char* with;
        const char* steps[3];
    } cases[] = {
        {"Foo", {"Foo foo foo", "Foo Foo foo", "Foo Foo Foo"}},
        {"foobar",
         {"foobar foo foo", "foobar foobar foo", "foobar foobar foobar"}},
    };
    for (const auto& it : cases) {
        InputState s;
        s.kind = InputKind::Editor;
        InputSetValue(&s, StrL("foo foo foo"));
        InputSetSearchQuery(&s, nullptr, nullptr, StrL("foo"), true);
        for (int i = 0; i < 3; i++) {
            utassert(SearchMatcherIndex(&s.search.matcher) == i);
            utassert(InputSearchReplaceOne(&s, nullptr, nullptr, Str(it.with)));
            utassert(ValueIs(s, it.steps[i]));
        }
        // Past the last match, the search is back at the first.
        utassert(SearchMatcherIndex(&s.search.matcher) == 0);
    }
}

// state.rs test_enter_splits_brackets_on_a_wrapped_row.
static void EnterSplitsBracketsOnAWrappedRow() {
    InputView view = InputViewNew();
    StrBuilder line;
    line.Append(StrL("    let value = "));
    for (int i = 0; i < 10; i++) line.Append(StrL("word "));
    Str prefix(line.els, len(line));
    SetupCursorsD(view, fmt("%s{|}", prefix).s);
    view.input->softWrap = true;
    InputUpdateWrapMap(view.input, nullptr, 60, 14, 0);
    const InputWrapLine* wrapped = view.input->wrap.tree.Line(0);
    utassert(wrapped && wrapped->nRows > 1);
    EnterD(view);
    Flush(view);
    utassert(CursorsAreD(view, fmt("%s{\n      |\n    }", prefix).s));
    InputViewFree(&view);
}

static void OverloadSignaturesCanBeSwitchedWithoutAskingAgain() {
    SignatureFixture fixture(true);
    fixture.view->overloads = true;
    fixture.Input("(");
    VecClear(fixture.view->requests);
    utassert(fixture.ShownSignature() == -1);
    utassert(fixture.view->popoverPainted);
    const int cursor = fixture.Cursor();

    // Cycling wraps at both ends, locally, without moving the caret.
    const struct {
        const char* key;
        int shown;
    } steps[] = {{"up", 1},       {"down", 0},   {"down", 1},
                 {"up", 0},       {"alt-up", 1}, {"alt-down", 0},
                 {"alt-down", 1}, {"alt-up", 0}};
    for (const auto& step : steps) {
        fixture.Press(step.key);
        utassert(fixture.ShownSignature() == step.shown);
        utassert(fixture.Cursor() == cursor);
        utassert(fixture.NoRequests());
        utassert(fixture.view->popoverPainted);
    }

    // The popover chevrons dispatch those actions too, wrap around the
    // answers, and keep focus in the editor for the call being typed.
    TestDraw(fixture.win);
    fixture.Click(fixture.view->next);
    utassert(fixture.ShownSignature() == 1);
    utassert(fixture.NoRequests());
    utassert(fixture.Focused());
    fixture.Click(fixture.view->previous);
    utassert(fixture.ShownSignature() == 0);
    utassert(fixture.Focused());
    fixture.Click(fixture.view->previous);
    utassert(fixture.ShownSignature() == 1);
    utassert(fixture.Focused());
    utassert(fixture.Cursor() == cursor);

    // Once closed, Up and Down no longer switch signatures and move the
    // caret.
    fixture.Press("escape");
    utassert(fixture.ShownSignature() == -2);
    fixture.Press("alt-down");
    utassert(fixture.ShownSignature() == -2);
    fixture.Press("up");
    utassert(fixture.Cursor() != cursor);
    utassert(fixture.ShownSignature() == -2);
}

static void ASingleSignatureLeavesUpAndDownToCaretMovement() {
    SignatureFixture fixture(true);
    fixture.Input("(");
    utassert(fixture.ShownSignature() == -1);
    const int cursor = fixture.Cursor();
    fixture.Press("up");
    utassert(fixture.Cursor() != cursor);
    utassert(fixture.ShownSignature() == -2);
    utassert(!fixture.view->popoverPainted);
}

// state.rs test_block_indent_outdent_with_selection.
static void BlockIndentOutdentWithSelection() {
    InputView view = MultiLineD();
    InputSetValue(view.input, StrL("line1\nline2\nline3"));
    view.input->selectedRange = {0, 17};
    view.input->selectionReversed = false;
    Flush(view);
    ViewAct(view, InputAction::Indent);
    Flush(view);
    utassert(ViewValueIs(view, "  line1\n  line2\n  line3"));
    ViewAct(view, InputAction::Outdent);
    Flush(view);
    utassert(ViewValueIs(view, "line1\nline2\nline3"));
    InputViewFree(&view);
}

// state.rs test_multi_cursor_word_movement.
static void MultiCursorWordMovement() {
    InputView view = MultiLineD();
    SetupCursorsD(view, "on|e two three\none t|wo three\non|e two three");
    ViewAct(view, InputAction::MoveToNextWord);
    Flush(view);
    utassert(
        CursorsAreD(view, "one| two three\none two| three\none| two three"));
    ViewAct(view, InputAction::MoveToPreviousWord);
    Flush(view);
    utassert(
        CursorsAreD(view, "|one two three\none |two three\n|one two three"));
    // Move to end/start of document collapses to a single cursor.
    ViewAct(view, InputAction::MoveToEnd);
    Flush(view);
    int end[] = {len(InputValue(view.input))};
    utassert(CursorListIsD(view.input, end, 1));
    ViewAct(view, InputAction::MoveToStart);
    Flush(view);
    int start[] = {0};
    utassert(CursorListIsD(view.input, start, 1));
    InputViewFree(&view);
}

// state.rs test_multi_cursor_selection_commands.
static void MultiCursorSelectionCommands() {
    InputView view = MultiLineD();
    SetupCursorsD(view, "on|e two three\none t|wo three\non|e two three");
    ViewAct(view, InputAction::SelectToStartOfLine);
    Flush(view);
    utassert(
        CursorsAreD(view, "|one two three\n|one two three\n|one two three"));
    // Select to document start collapses to the active cursor only.
    SetupCursorsD(view, "on|e two three\none t|wo three\non|e two three");
    ViewAct(view, InputAction::SelectToStart);
    Flush(view);
    int start[] = {0};
    utassert(CursorListIsD(view.input, start, 1));
    InputViewFree(&view);
}

// state.rs test_multi_cursor_replace_selection.
static void MultiCursorReplaceSelection() {
    InputView view = MultiLineD();
    SetupCursorsD(view, "|a\n|b\n|c");
    ViewAct(view, InputAction::SelectRight);
    Flush(view);
    Selection want[] = {{0, 1}, {2, 3}, {4, 5}};
    utassert(RangesAreD(view.input, want, 3));
    ViewTypeText(view, "x");
    Flush(view);
    utassert(CursorsAreD(view, "x|\nx|\nx|"));
    InputViewFree(&view);
}

// state.rs test_multi_cursor_escape_collapses.
static void MultiCursorEscapeCollapses() {
    InputView view = MultiLineD();
    SetupCursorsD(view, "|a\n|b\n|c");
    ViewAct(view, InputAction::Escape);
    Flush(view);
    utassert(InputCursorCount(view.input) == 1);
    InputViewFree(&view);
}

// state.rs test_build_columnar_selection: from row 0 col 1 to row 2 col 3.
static void BuildColumnarSelection() {
    InputView view = MultiLineD();
    SetupCursorsD(view, "abcd\nabcd\nabcd");
    InputBuildColumnarSelection(view.input, view.app, view.win, {1, 0},
                                {13, 0});
    Selection want[] = {{1, 3}, {6, 8}, {11, 13}};
    utassert(RangesAreD(view.input, want, 3));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_columnar_selection_keeps_width_over_short_rows: ends on the
// short row, 3 columns past its end — the block still spans columns 1..5,
// and only that row is clipped to what it has.
static void ColumnarSelectionKeepsWidthOverShortRows() {
    InputView view = MultiLineD();
    SetupCursorsD(view, "abcdef\nab\nabcdef");
    InputBuildColumnarSelection(view.input, view.app, view.win, {1, 0}, {9, 3});
    Selection want[] = {{1, 5}, {8, 9}};
    utassert(RangesAreD(view.input, want, 2));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_multi_cursor_paste_distributes_lines: one clipboard line
// per cursor.
static void MultiCursorPasteDistributesLines() {
    InputView view = MultiLineD();
    SetupCursorsD(view, "|1\n|2\n|3");
    TestWriteToClipboard(StrL("x\ny\nz"));
    ViewAct(view, InputAction::Paste);
    Flush(view);
    utassert(CursorsAreD(view, "x|1\ny|2\nz|3"));

    SetupCursorsD(view, "|1\n|2");
    TestWriteToClipboard(StrL("x\r\ny"));
    ViewAct(view, InputAction::Paste);
    Flush(view);
    utassert(CursorsAreD(view, "x|1\ny|2"));

    // A trailing newline terminates the last line. It is not a third line.
    SetupCursorsD(view, "|1\n|2");
    TestWriteToClipboard(StrL("x\ny\n"));
    ViewAct(view, InputAction::Paste);
    Flush(view);
    utassert(CursorsAreD(view, "x|1\ny|2"));
    InputViewFree(&view);
}

// state.rs test_paste_reveals_caret_single_line.
static void LongPasteRevealsTheSingleLineCaret() {
    InputView view = InputViewBuild();
    char value[500];
    memset(value, 'x', sizeof(value));
    TestWriteToClipboard(Str(value, (int)sizeof(value)));
    ViewAct(view, InputAction::Paste);
    TestDraw(view.win);
    auto* s = view.input;
    utassert(InputCursor(s) == (int)sizeof(value));
    utassert(s->scrollX > 0.f);
    Bounds caret = {};
    int end = InputCursor(s);
    utassert(InputRangeToBounds(s, view.win, {end, end}, &caret));
    utassert(caret.x >= s->inputBounds.x);
    utassert(caret.x <= s->inputBounds.x + s->inputBounds.w);
    InputViewFree(&view);
}

// state.rs test_paste_without_text_leaves_the_selection_alone: an image-only
// clipboard must not replace the selection with nothing. The test platform's
// clipboard holds text, so the image arrives the way Paste hands a
// clipboard item over (InputInsertClipboard) — after a Paste with nothing
// on the clipboard, which must leave the selection alone as well.
static void PasteWithoutTextLeavesTheSelectionAlone() {
    InputView view = InputViewBuild();
    InputSetValue(view.input, StrL("hello world"));
    InputSelectAll(view.input, view.app, view.win);
    TestWriteToClipboard(Str{});
    ViewAct(view, InputAction::Paste);
    utassert(ViewValueIs(view, "hello world"));
    utassert(ViewRangeIs(view, 0, 11));
    ClipboardItem image;
    const uint8_t png[4] = {0x89, 'P', 'N', 'G'};
    image.imageBytes = png;
    image.imageBytesLen = 4;
    InputInsertClipboard(view.input, view.app, view.win, image);
    utassert(ViewValueIs(view, "hello world"));
    utassert(ViewRangeIs(view, 0, 11));
    Flush(view);
    InputViewFree(&view);
}

// state.rs test_paste_target_tracks_edits_and_selections.
static void PasteTargetTracksEditsAndSelections() {
    InputView view = MultiLineD();
    SetupCursorsD(view, "ab|c");
    InputPasteTarget target = InputPasteTargetOf(view.input);
    // Nothing happened: a paste asked for then still applies.
    utassert(InputPasteTargetOf(view.input) == target);
    // Moving the caret changes where the paste would go.
    InputRemoveExtraCursors(view.input);
    view.input->selectedRange = {1, 1};
    view.input->selectionReversed = false;
    Flush(view);
    InputPasteTarget moved = InputPasteTargetOf(view.input);
    utassert(moved != target);
    // Editing the text changes it too, even with the caret put back.
    view.input->silentReplace = true;
    ViewTypeText(view, "x");
    view.input->silentReplace = false;
    InputRemoveExtraCursors(view.input);
    view.input->selectedRange = {1, 1};
    Flush(view);
    utassert(InputPasteTargetOf(view.input) != moved);
    InputViewFree(&view);
}

static void RunWindowTestsD() {
    EnterSplitRespectsSmartIndentOff();
    EnterSplitIsIndependentOfAutoClose();
    LanguageConfigAppliesBeforeRenderAndOnLanguageChange();
    LanguageServiceReplacementUpdatesSyntaxWithoutRender();
    LanguageConfigUpdatesExistingEditors();
    AutoCloseBeforeIsLanguageConfigurable();
    PairContextRestrictionsArePerPair();
    MulticharDelimitersInsertDeleteAndSkip();
    AutoClosedPairsFallbackAndExplicitDisable();
    UndoOpenCompositionPreservesGeneratedPairs();
    UndoDoesNotPromoteLiteralCommentDelimiters();
    MultipleGeneratedPairsRetainTheirIdentity();
    ReplacingGeneratedOpenerInvalidatesThePair();
    ConfigurationPreservesCompiledRegexOptions();
    IndentPatternsAreAppliedOnEnter();
    CustomLanguageConfig();
    SkipRecordsNoHistory();
    PairInsertUndoRemovesBoth();
    EscapedQuoteDoesNotSkip();
    EvenBackslashesStillSkip();
    EditorOptionsSurviveConfigurationReplacement();
    SmartIndentSuppressedInStrings();
    SplitSuppressedInStrings();
    CommentContextDisablesPairing();
    BackspaceDeletesEmptyPair();
    BackspaceKeepsCloserWithContent();
    EnterSplitsBrackets();
    EnterSmartIndentAfterBrace();
    EnterKeepsDeeperNextLineIndent();
    BlockIndentTracksAllPrecedingEdits();
    BlockOutdentClampsCursorInsideIndent();
    ImeRestoresOriginalSelection();
    NoopDoesNotChangeRedoSelection();
    MultiCursorInsertText();
    MultiCursorDeleteBackward();
    MultiCursorDeleteForwardMerges();
    MultiCursorMultilineInsertAndDelete();
    AddCursorBelowPreservesColumn();
    AddCursorAtRejectsDuplicates();
    SelectionsRoundTripWithDirections();
    SetSelectionsClipsAndMerges();
    SetSelectionsKeepsFirstOnSingleLine();
    AddSelection();
    AddSelectionPreservesCrlfBoundaries();
    AddSelectionMergesOverlapsBeforeCopyAndCut();
    AddSelectionClearsInlineCompletion();
    MultiCursorUndoRedoRestoresSelections();
    MultiCursorUndoRedoDifferentLineLengths();
    MultiCursorUndoMultipleInserts();
    MultiCursorBackspaceRunIsOneUndo();
    AddingACursorSplitsTheTypingGesture();
    MultiCursorIndentIsOneUndo();
    TabInsertsLiteralWhenIndentWithTabIsOff();
    MultiCursorIndentThenOutdentRoundtrips();
    InlineOutdentOnlyRemovesLineIndentation();
    ReadonlyMultiCursorCommandsLeaveStateUnchanged();
    MultiCursorEditPreservesTheActiveCursor();
    BlockIndentOutdentWithSelection();
    OverloadSignaturesCanBeSwitchedWithoutAskingAgain();
    ASingleSignatureLeavesUpAndDownToCaretMovement();
    EnterSplitsBracketsOnAWrappedRow();
    ReplaceInOneLineMovesPastOnlyTheTextInserted();
    ReplaceMovesOnWhenTheFieldRefusesAnEdit();
    ReplaceMovesPastAReplacementThatMatches();
    ATriggerOpensSignatureHelpAndEditsKeepItInStep();
    TypingOpensNothingUntilTheProviderOptsIn();
    ShowSignatureHelpFromACommandFocusesTheEditor();
    MovingTheCaretOutOfTheCallClosesSignatureHelp();
    EscapeClosesSignatureHelpAndKeepsTextAndFocus();
    EscapeClosesTheCompletionMenuBeforeSignatureHelp();
    LosingFocusClosesSignatureHelp();
    ALateSignatureAnswerForAnOldCaretIsDropped();
    SignatureHelpOpensAboveTheCaret();
    ShowSignatureHelpWithoutAProviderDoesNothing();
    SimpleSignatureLabelsAreFoundInTheirOwnPlace();
    SignatureLabelOffsetsAreUtf16();
    TheActiveSignatureAndParameterFollowTheProtocol();
    EnterInsideTheIndentationKeepsIt();
    LineRangeLeavesTheCrlfOut();
    TripleClickOnACrlfLineKeepsItsNewline();
    BlockIndentLeavesTheEmptyLinesOfASelectionEmpty();
    OutdentRemovesAPartialIndentOrATab();
    UndoWithoutAGroupKeepsAReplaceAndTheTypingApart();
    UndoGroupMakesAReplaceAndTypingOneStep();
    UndoGroupSurvivesCursorMoves();
    UndoGroupHoldsImeComposition();
    UndoGroupSurvivesAnUnmarkWithoutAComposition();
    UndoGroupsNestAndOnlyTheOutermostMakesTheStep();
    UndoClosesAnOpenGroupAndALateEndDoesNothing();
    AnEmptyUndoGroupLeavesNoStep();
    BlockIndentSkipsTheLineASelectionEndsAtTheStartOf();
    InsertShortcutsCopyAndPaste();
    ShiftDeleteCutsSelection();
    GutterFoldArrowsAreNamedForScreenReaders();
    MultiCursorWordMovement();
    MultiCursorSelectionCommands();
    MultiCursorReplaceSelection();
    MultiCursorEscapeCollapses();
    BuildColumnarSelection();
    ColumnarSelectionKeepsWidthOverShortRows();
    MultiCursorPasteDistributesLines();
    LongPasteRevealsTheSingleLineCaret();
    PasteWithoutTextLeavesTheSelectionAlone();
    PasteTargetTracksEditsAndSelections();
}

static void RunWindowTests() {
    InlineTokenClickSelectsIt();
    InlineTokenHoverReportsPresenceWithoutSelecting();
    InlineTokenHoverExitDeliveredWhenTokenRemoved();
    InlineTokenHoverBoundsStaySingleRowAtWrapBoundary();
    InputTokenBuilder();
    InputTokenLabelRendersOutsideAnInput();
    InputTokenLabelRendersLikeTheDefaultToken();
    InlayResponseNormalizesLabels();
    InlayOffsetsTrackEdits();
    InlayHintsStayOutOfEditableText();
    InlayHintsUseTheWrappedRowGeometry();
    InlineTokenHoverSameOffsetReplacementExitsPredecessor();
    InlineTokenHoverOlderExitKeepsNewerSnapshot();
    InlineTokenHoverLateExitMatchesReplacedToken();
    InlineTokenHoverExitKeepsEntryUtf16AfterEdit();
    InlineTokenHoverCallbackEditPreservesBothExits();
    OnTokenHoverBuilder();
    InlineTokenGeometryAndReentrantActivation();
    TextareaTokenRangeIsItsChip();
    DecorationsShapeTextBesideChips(InputKind::Input);
    DecorationsShapeTextBesideChips(InputKind::Textarea);
    TextareaCursorTreatsCrlfAsOneNewline();
    OnlyAMultiLineInputPaintsScrollbars();
    ReadonlyRejectsUserEditsOnlyInAWindow();
    SearchShortcutReachesTheHostWhenNotSearchable();
    SearchShortcutOpensThePanelWhenSearchable();
#if GPUI_OS_MAC
    MacControlEditingKeysDispatch();
#endif
    UndoAndRedoReachTheParentOnlyWithoutAStepToReplay();
    RedoAnswersBothPlatformShortcuts();
    ReplaceActionsUseTheReplaceField();
    RunWindowTestsA();
    RunWindowTestsB();
    RunWindowTestsC();
    RunWindowTestsD();
}

// ─── element.rs window tests ──────────────────────────────────────────────
//
// element.rs mod tests open an EditorState in a 240×140 window
// (`decoration_editor`) and read the prepaint geometry back from
// `last_layout`. The rows here are elements laid out by the flex column,
// and what the last frame painted is read back through InputLastPaintedRows,
// InputLastRangeCorners and InputLastRangeDecorationPaths (base/input.h).

// element.rs decoration_editor: EditorState::new(..).soft_wrap(wrap)
// .folding(true).default_value(text), rendered by DecorationHarness.
struct DecorationEditor {
    App* app = nullptr;
    Window* win = nullptr;
    InputState* editor = nullptr;
};

static DecorationEditor DecorationEditorOpen(const char* text, bool wrap) {
    DecorationEditor d;
    d.app = TestAppNew();
    Entity<InputTestRoot> root = EntityNew<InputTestRoot>(d.app);
    d.editor = &root.Get(d.app)->input;
    MakeCodeEditor(d.editor);
    d.editor->softWrap = wrap;
    d.editor->mode.folding = true;
    InputSetValue(d.editor, Str(text));
    d.win = TestWindowOpen(d.app, root, 240, 140);
    return d;
}

static bool EditorCapturedAccessibilityText(Window* win, InputState* editor) {
    for (const AccessibilityNode& node : win->accessibility) {
        if (node.input == editor && WindowAccessibilityHasText(node)) {
            return true;
        }
    }
    return false;
}

// element.rs a_presentational_editor_captures_no_accessibility_runs.
// This tree has no a11y_text_cache; a captured run is a collected node that
// holds the editor's text.
static void APresentationalEditorCapturesNoAccessibilityRuns() {
    DecorationEditor d = DecorationEditorOpen("one\ntwo\n", false);
    const AccessibilityRole* roles[] = {nullptr, nullptr, nullptr};
    AccessibilityRole multiline = AccessibilityRole::MultilineTextInput;
    bool hasRuns[] = {false, true, false};
    roles[1] = &multiline;
    for (int i = 0; i < 3; i++) {
        InputSetAccessibility(d.editor, InputAccessibility::New(roles[i]));
        TestDraw(d.win);
        utassert(EditorCapturedAccessibilityText(d.win, d.editor) ==
                 hasRuns[i]);
    }
    TestAppFree(d.app);
}

static Str RepeatedText(Arena* a, const char* unit, int times) {
    StrBuilder sb(a);
    for (int i = 0; i < times; i++) {
        sb.Append(Str(unit));
    }
    return sb.TakeStr();
}

// state.rs long_monospace_lines_shape_only_their_visible_window.
static void LongMonospaceLinesShapeOnlyTheirVisibleWindow() {
    StrBuilder source;
    source.Append(StrL("short\n"));
    int asciiStart = len(source);
    for (int i = 0; i < 1000; ++i) source.Append(StrL("abcdefghij"));
    int asciiEnd = len(source);
    source.AppendChar('\n');
    int latinStart = len(source);
    for (int i = 0; i < 750; ++i) source.Append(StrL("é abc "));
    source.Append(StrL("\nshort"));
    Str text = source.TakeStr();
    InputView view = InputViewMonoEditorC(240, 140);
    InputSetValue(view.input, text);
    StrFree(text);
    InputState* s = view.input;
    s->softWrap = false;
    TestDraw(view.win);
    TestDraw(view.win);
    Selection window;
    utassert(!InputLastWindowedLine(s, view.win, 0, &window));
    bool ascii = InputLastWindowedLine(s, view.win, asciiStart, &window);
#if GPUI_OS_WINDOWS || GPUI_OS_MAC || GPUI_OS_LINUX
    utassert(ascii);
#endif
    if (ascii) {
        utassert(window.start == 0 && window.end < 2000);
        Bounds cell = {}, distant = {}, selected = {};
        utassert(InputRangeToBounds(s, view.win, {asciiStart, asciiStart + 1},
                                    &cell));
        utassert(InputRangeToBounds(
            s, view.win, {asciiStart + 3000, asciiStart + 3001}, &distant));
        utassert(fabsf(distant.x - cell.x - cell.w * 3000) < 0.1f);
        utassert(s->contentW >= cell.w * 10000);
        utassert(InputRangeToBounds(
            s, view.win, {asciiStart + 5, asciiStart + 2995}, &selected));
        utassert(fabsf(selected.w - cell.w * 2990) < 0.1f);

        TextSpan normal;
        normal.fontWeight = FontWeight::Normal;
        TextDecoration style =
            TextDecoration::New({asciiStart + 5, asciiStart + 12}, normal);
        InputTextareaSetDecorations(s, &style, 1, nullptr);
        TestDraw(view.win);
        utassert(InputLastWindowedLine(s, view.win, asciiStart, &window));

        bool latin = InputLastWindowedLine(s, view.win, latinStart, &window);
#if GPUI_OS_WINDOWS
        utassert(latin);
#endif
        if (latin) {
            Bounds first = {}, later = {};
            utassert(window.end < 2000);
            utassert(InputRangeToBounds(s, view.win,
                                        {latinStart, latinStart + 2}, &first));
            utassert(InputRangeToBounds(
                s, view.win, {latinStart + 3500, latinStart + 3502}, &later));
            utassert(fabsf(later.x - first.x - first.w * 3000) < 0.1f);
        }

        InputFocus(s, view.app, view.win);
        InputSetSelectedRange(s, view.app, view.win, asciiEnd, asciiEnd);
        TestDraw(view.win);
        utassert(InputLastWindowedLine(s, view.win, asciiStart, &window));
        utassert(window.start > 0 && window.end == asciiEnd - asciiStart);
        Bounds end = {};
        utassert(
            InputRangeToBounds(s, view.win, {asciiEnd - 1, asciiEnd}, &end));
        utassert(InputIndexForPosition(s, &view.win->paint, end.CenterX(),
                                       end.CenterY()) >= asciiEnd - 1);
        utassert(s->scrollX > 0);
    }
    InputViewFree(&view);
}

static void LongLinesWithIncompatibleGeometryShapeInFull() {
    Arena* a = ArenaNew();
    for (const char* unit : {"abcdefghij\t", "abc אב", "a\u0301x"}) {
        Str text = RepeatedText(a, unit, 450);
        InputView view = InputViewMonoEditorC(240, 140);
        view.input->softWrap = false;
        InputSetValue(view.input, text);
        TestDraw(view.win);
        Selection shaped;
        utassert(!InputLastWindowedLine(view.input, view.win, 0, &shaped));
        InputViewFree(&view);
    }
    Str text = RepeatedText(a, "abcdefg ", 450);
    InputView wrapped = InputViewMonoEditorC(240, 140);
    wrapped.input->softWrap = true;
    InputSetValue(wrapped.input, text);
    TestDraw(wrapped.win);
    Selection shaped;
    utassert(!InputLastWindowedLine(wrapped.input, wrapped.win, 0, &shaped));
    InputViewFree(&wrapped);
    InputView proportional =
        InputViewBuildWith(InputKind::Textarea, nullptr, 250, 140);
    proportional.input->softWrap = false;
    InputSetValue(proportional.input, text);
    TestDraw(proportional.win);
    utassert(!InputLastWindowedLine(proportional.input, proportional.win, 0,
                                    &shaped));
    TestAppFree(proportional.app);
    ArenaDelete(a);
}

struct TestLineDecorations {
    int every = 1;
    Rgba color = {};
    int calls = 0;
    Selection asked = {};

    static void Query(const InputState*, Selection rows, const App*, Arena* a,
                      ArenaVec<LineDecoration>* out, void* data) {
        auto* self = (TestLineDecorations*)data;
        self->calls++;
        self->asked = rows;
        for (int row = rows.start - 1; row <= rows.end; row++) {
            if (row % self->every == 0) {
                out->Append(a, LineDecoration::New(row)
                                   .WithBackground(self->color));
            }
        }
    }

    LineDecorationProvider Provider() { return {&Query, this}; }
};

// line_decorations.rs: the builder and the cloned collection lifetime.
static void LineDecorationCollectionsRoundTripInCreationOrder() {
    Rgba red = Rgb(255, 0, 0);
    Rgba green = Rgb(0, 255, 0);
    LineDecoration decoration = LineDecoration::New(7);
    utassert(decoration.row == 7 && !decoration.hasBackground);
    decoration = decoration.WithBackground(green);
    utassert(decoration.row == 7 && decoration.hasBackground &&
             decoration.background.g == 255);

    TestLineDecorations even = {2, red};
    TestLineDecorations thirds = {3, green};
    LineDecorationCollection first;
    LineDecorationCollection second;
    {
        InputState editor;
        MakeCodeEditor(&editor);
        first = InputCreateLineDecorationsCollection(&editor, even.Provider());
        second =
            InputCreateLineDecorationsCollection(&editor, thirds.Provider());
        utassert(first.HasProvider() && second.HasProvider());
        Arena* a = ArenaNew();
        Ctx cx = {nullptr, nullptr, a, {}};
        ArenaVec<LineDecoration> output;
        InputLineDecorationsForRows(&editor, {1, 7}, &cx, &output);
        const int expected[] = {2, 4, 6, 3, 6};
        utassert(len(output) == 5);
        for (int i = 0; i < len(output) && i < 5; i++) {
            utassert(output[i].row == expected[i]);
            utassert(i < 3 ? output[i].background.r == 255
                           : output[i].background.g == 255);
        }
        output.Truncate(0);
        InputLineDecorationsForRows(&editor, {3, 3}, &cx, &output);
        utassert(len(output) == 0 && even.calls == 1 && thirds.calls == 1);
        LineDecorationCollection copy = first;
        first.Clear();
        utassert(!copy.HasProvider() && second.HasProvider());
        copy.SetProvider(even.Provider());
        utassert(first.HasProvider());
        copy.Dispose();
        first.SetProvider(even.Provider());
        utassert(!first.HasProvider() && second.HasProvider());
        ArenaDelete(a);
    }
    second.Clear();
    second.SetProvider(thirds.Provider());
    second.Dispose();
    utassert(!second.HasProvider());
}

// element.rs line_decorations_are_asked_for_the_visible_rows_on_every_frame,
// line_backgrounds_cover_the_bounds_of_their_rows, and
// line_backgrounds_are_painted_across_their_rows.
static void EditorLineBackgroundsCoverTheVisibleRows() {
    Arena* a = ArenaNew();
    Str source =
        RepeatedText(a, "word word word word word word word word\n", 100);
    TestLineDecorations provider = {1, Rgb(255, 0, 0)};
    DecorationEditor d = DecorationEditorOpen(source.s, true);
    ArenaDelete(a);
    auto collection =
        InputCreateLineDecorationsCollection(d.editor, provider.Provider());
    TestDraw(d.win);
    utassert(collection.HasProvider());
    utassert(provider.calls > 0 && provider.asked.start == 0 &&
             provider.asked.end < 100);
    LineDecorationBackground backgrounds[16];
    int count =
        InputLastLineDecorationBackgrounds(d.editor, d.win, backgrounds, 16);
    utassert(count > 0);
    if (count > 0) {
        const auto& first = backgrounds[0];
        utassert(first.row == 0 && first.color.r == 255);
        utassert(first.bounds.h > d.editor->lastLineH);
        utassert(first.bounds.w >= d.editor->viewW);
    }
    int calls = provider.calls;
    d.editor->scrollY = d.editor->lastLineH * 80;
    TestDraw(d.win);
    TestDraw(d.win);
    utassert(provider.calls > calls && provider.asked.start > 0);
    TestAppFree(d.app);
}

// element.rs the_text_is_clipped_to_its_side_of_the_gutter.
static void EditorTextIsClippedToItsSideOfTheGutter() {
    Arena* a = ArenaNew();
    Str line = RepeatedText(a, "word ", 40);
    TempStr text = fmt("%s\n%s\n%s\n", line, line, line);
    DecorationEditor d = DecorationEditorOpen(text.s, false);
    ArenaDelete(a);
    d.editor->mode.folding = false;
    for (bool numbers : {true, false}) {
        InputSetLineNumber(d.editor, numbers, d.app, d.win);
        d.editor->scrollX = 100;
        TestDraw(d.win);
        TestDraw(d.win);
        Bounds textMask = {};
        Bounds firstWord = {};
        utassert(InputLastTextMask(d.editor, d.win, &textMask));
        utassert(InputRangeToBounds(d.editor, d.win, {0, 4}, &firstWord));
        utassert(firstWord.x < textMask.x);
        utassertnear(textMask.x, d.editor->contentBox.x + d.editor->scrollX +
                                     d.editor->gutterLaneW);
        utassert(textMask.w > 0);
    }
    TestAppFree(d.app);
}

// element.rs a_gutter_on_the_right_leaves_the_text_at_the_left_edge and
// the_text_is_clipped_to_its_side_of_the_gutter.
static void EditorRightGutterKeepsTheTextAndHitGeometryOnItsOwnSide() {
    DecorationEditor d = DecorationEditorOpen(
        "fn long_function_name() { this_line_is_long_enough_to_scroll(); }\n"
        "    second_line();\n"
        "}\n",
        false);
    InputState* s = d.editor;
    Bounds first = {};
    TestDraw(d.win);
    TestDraw(d.win);
    utassert(InputRangeToBounds(s, d.win, {0, 2}, &first));
    float leftGutter = s->gutterBox.x;
    InputSetGutterSide(s, Side::Right, d.app, d.win);
    TestDraw(d.win);
    TestDraw(d.win);
    Bounds moved = {};
    Bounds mask = {};
    utassert(InputRangeToBounds(s, d.win, {0, 2}, &moved));
    utassert(InputLastTextMask(s, d.win, &mask));
    utassert(moved.x < first.x && mask.Contains({moved.x, moved.y}));
    utassert(s->gutterBox.x > leftGutter);
    utassertnear(s->gutterBox.x, mask.Right());
    utassert(InputPresentation::Of(nullptr, s).gutterSide == Side::Right);
    float gutterX = s->gutterBox.x;
    s->scrollX = 80;
    TestDraw(d.win);
    TestDraw(d.win);
    utassertnear(s->gutterBox.x, gutterX);
    utassert(InputLastTextMask(s, d.win, &mask));
    utassertnear(mask.Right(), gutterX);
    TestAppFree(d.app);
}

// element.rs tests of the prepared display map and its version.
static void EditorDisplayMapVersionFollowsWrappingFoldingAndEdits() {
    InputState s;
    MakeCodeEditor(&s);
    s.softWrap = true;
    InputSetValue(&s,
                  StrL("long words wrap across many rows\ninside\n}\nlast"));
    InputDisplayMapRef map = InputDisplayMap(&s);
    utassert(InputDisplayRowCount(map) == 0);
    InputPrewrap(&s, nullptr, 14, 0, 72);
    Selection first = {};
    utassert(InputBufferLineDisplayRows(map, 0, &first));
    utassert(first.start == 0 && first.end > 1);
    uint64_t narrow = InputDisplayMapVersion(map);
    InputUpdateWrapMap(&s, nullptr, 500, 14, 0);
    utassert(InputDisplayMapVersion(map) != narrow);
    utassert(InputDisplayRowCount(map) == 4);

    FoldRange fold = {0, 2};
    InputSetFoldCandidates(&s, &fold, 1);
    uint64_t open = InputDisplayMapVersion(map);
    InputSetFolded(&s, nullptr, nullptr, 0, true);
    uint64_t closed = InputDisplayMapVersion(map);
    utassert(closed != open && InputDisplayRowCount(map) == 3);
    utassert(!InputBufferLineDisplayRows(map, 1, nullptr));
    utassert(InputBufferLineDisplayRow(map, 1) == 0);
    utassert(InputDisplayRowBufferLine(map, 1) == 2);
    s.scrollY = 75;
    utassert(InputDisplayMapVersion(map) == closed);
    InputSetValue(&s, StrL("edited\nlast"));
    utassert(InputDisplayMapVersion(map) != closed);
    utassert(InputDisplayRowCount(map) == 2);
}

// element.rs long_wrapped_editor: prose long enough that a frame with no wrap
// budget leaves lines to wrap.
static DecorationEditor LongWrappedEditor() {
    InputSetWrapBudget(0);
    StrBuilder text;
    for (int line = 0; line < 300; line++) {
        if (line > 0) text.AppendChar('\n');
        text.Append(fmt("%d ", line));
        for (int i = 0; i < 1 + line % 5; i++) {
            text.Append(StrL("some words to wrap "));
        }
    }
    Str value = text.TakeStr();
    DecorationEditor d = DecorationEditorOpen(value.s, true);
    StrFree(value);
    return d;
}

static void LongWrappedEditorClose(DecorationEditor* d) {
    TestAppFree(d->app);
    InputSetWrapBudget(0.004);
}

// Draw frames until no line waits to be wrapped; returns how many it took.
static int DrawUntilWrapped(const DecorationEditor& d) {
    int frames = 0;
    while (InputHasStaleWrapLines(d.editor) && frames < 2000) {
        frames++;
        TestDraw(d.win);
    }
    utassert(frames < 2000);
    return frames;
}

// The rows of the buffer lines from `first` to `end` are those a full wrap at
// the editor's current width gives.
static bool RowsAreFullyWrapped(const DecorationEditor& d, int first, int end) {
    const InputWrapMap& wrap = d.editor->wrap;
    InputState full;
    full.kind = InputKind::Editor;
    full.softWrap = true;
    full.mode.tabSize = d.editor->mode.tabSize;
    full.wrappingIndent = d.editor->wrappingIndent;
    InputSetValue(&full, InputValue(d.editor));
    InputUpdateWrapMap(&full, &d.win->paint, wrap.width, wrap.fontSize,
                       wrap.fontWord);
    bool same = wrap.tree.LineCount() == full.wrap.tree.LineCount();
    for (int line = first; same && line < end; line++) {
        same = wrap.tree.Line(line)->nRows == full.wrap.tree.Line(line)->nRows;
    }
    return same;
}

// The buffer lines the last frame painted.
static Selection PaintedLines(const DecorationEditor& d) {
    Selection rows[64];
    int n = std::min(InputLastPaintedRows(d.editor, d.win, rows, 64), 64);
    if (n == 0) return {};
    return {InputOffsetToPoint(d.editor, rows[0].start).row,
            InputOffsetToPoint(d.editor, rows[n - 1].start).row + 1};
}

// element.rs
// a_width_change_wraps_the_visible_lines_first_and_the_rest_over_frames.
static void AWidthChangeWrapsTheVisibleLinesFirst() {
    DecorationEditor d = LongWrappedEditor();
    TestDraw(d.win);
    // The first layout leaves lines to wrap.
    utassert(InputHasStaleWrapLines(d.editor));
    utassert(DrawUntilWrapped(d) > 1);
    utassert(RowsAreFullyWrapped(d, 0, 300));

    TestSimulateResize(d.win, 330, 140);
    TestDraw(d.win);
    // Lines off screen still wait.
    utassert(InputHasStaleWrapLines(d.editor));
    Selection visible = PaintedLines(d);
    utassert(visible.end > visible.start);
    utassert(RowsAreFullyWrapped(d, visible.start, visible.end));

    DrawUntilWrapped(d);
    utassert(RowsAreFullyWrapped(d, 0, 300));
    utassert(InputDisplayRowCount(InputDisplayMap(d.editor)) ==
             d.editor->wrap.tree.RowCount());
    LongWrappedEditorClose(&d);
}

// element.rs revealing_a_far_offset_while_lines_wait_to_wrap_lands_on_it: a
// reveal asked for while lines above the target still wait to be wrapped
// lands on the target once wrapping settles, not short of it (#5052).
static void RevealingAFarOffsetWhileLinesWaitToWrapLandsOnIt() {
    DecorationEditor d = LongWrappedEditor();
    TestDraw(d.win);
    DrawUntilWrapped(d);
    // Wider: every line wraps to fewer rows, so stale lines above the target
    // hold too many.
    TestSimulateResize(d.win, 480, 140);
    TestDraw(d.win);
    utassert(InputHasStaleWrapLinesIn(d.editor, {0, 290}));
    int target = InputLineStartOffset(d.editor, 290);
    InputSetSelectedRange(d.editor, d.app, d.win, target, target);
    DrawUntilWrapped(d);
    TestDraw(d.win);
    Selection visible = PaintedLines(d);
    utassert(visible.start <= 290 && 290 < visible.end);
    LongWrappedEditorClose(&d);
}

// element.rs the_text_at_the_top_stays_while_the_lines_above_are_wrapped.
static void TheTextAtTheTopStaysWhileTheLinesAboveAreWrapped() {
    DecorationEditor d = LongWrappedEditor();
    TestDraw(d.win);
    DrawUntilWrapped(d);
    InputDisplayMapRef map = InputDisplayMap(d.editor);
    float lineH = d.editor->lastLineH;
    InputSetScrollOffset(d.editor, d.app, d.win, {0, lineH * 150.5f});
    TestDraw(d.win);
    int before = InputDisplayRowColumnToOffset(map, 150, 0);
    // How far the viewport starts past the top of the row whose text was at
    // the top.
    auto top = [&]() {
        int row = InputOffsetToDisplayRow(map, before);
        return InputScrollYF64(d.editor) - (double)row * lineH;
    };
    double past = top();
    utassert(fabs(past - lineH * 0.5) < 0.01);

    TestSimulateResize(d.win, 330, 140);
    int frames = 0;
    do {
        TestDraw(d.win);
        utassert(fabs(top() - past) < 0.01);
        frames++;
    } while (InputHasStaleWrapLines(d.editor) && frames < 2000);
    utassert(frames < 2000);
    // The lines above take fewer rows at the wider width.
    utassert(InputOffsetToDisplayRow(map, before) < 150);
    LongWrappedEditorClose(&d);
}

// element.rs the_caret_moves_through_lines_not_wrapped_yet: through their
// estimated rows to the end of the text, and each frame shows the caret on
// lines wrapped for it.
static void TheCaretMovesThroughLinesNotWrappedYet() {
    DecorationEditor d = LongWrappedEditor();
    TestDraw(d.win);
    int lastLine = d.editor->wrap.tree.LineCount() - 1;
    int previous = 0;
    bool crossedWaitingLines = false;
    int step = 0;
    for (; step < 500; step++) {
        crossedWaitingLines |= InputHasStaleWrapLines(d.editor);
        InputPerform(
            d.editor, d.app, d.win,
            step % 2 == 0 ? InputAction::MovePageDown : InputAction::MoveDown,
            false);
        int line = InputOffsetToPoint(d.editor, InputCursor(d.editor)).row;
        utassert(line >= previous);
        previous = line;

        TestDraw(d.win);
        Selection visible = PaintedLines(d);
        utassert(line >= visible.start && line < visible.end);
        utassert(RowsAreFullyWrapped(d, visible.start, visible.end));
        if (line == lastLine) break;
    }
    utassert(step < 500);
    utassert(crossedWaitingLines);
    LongWrappedEditorClose(&d);
}

// element.rs
// a_font_size_change_wraps_the_visible_lines_first_and_the_rest_over_frames.
static void AFontSizeChangeWrapsTheVisibleLinesFirst() {
    DecorationEditor d = LongWrappedEditor();
    TestDraw(d.win);
    DrawUntilWrapped(d);

    // The second size comes while lines still wait for the first, as when
    // zooming on.
    const float sizes[] = {24.f, 20.f};
    for (float size : sizes) {
        float before = d.editor->wrap.fontSize;
        WindowSetRemSize(d.win, size);
        TestDraw(d.win);
        utassert(d.editor->wrap.fontSize != before);
        utassert(InputHasStaleWrapLines(d.editor));
        Selection visible = PaintedLines(d);
        utassert(visible.end > visible.start);
        utassert(RowsAreFullyWrapped(d, visible.start, visible.end));
    }

    utassert(DrawUntilWrapped(d) > 1);
    utassert(RowsAreFullyWrapped(d, 0, 300));
    LongWrappedEditorClose(&d);
}

// element.rs the_text_at_the_top_stays_when_the_font_size_changes.
static void TheTextAtTheTopStaysWhenTheFontSizeChanges() {
    DecorationEditor d = LongWrappedEditor();
    TestDraw(d.win);
    DrawUntilWrapped(d);
    float oldHeight = d.editor->lastLineH;
    InputSetScrollOffset(d.editor, d.app, d.win, {0, oldHeight * 150.75f});
    TestDraw(d.win);

    const float sizes[] = {24.f, 11.f};
    for (float rem : sizes) {
        float height = d.editor->lastLineH;
        InputDisplayMapRef map = InputDisplayMap(d.editor);
        double top = InputScrollYF64(d.editor);
        int row = (int)std::min(floor(top / height),
                                (double)(InputDisplayRowCount(map) - 1));
        BufferPoint point = InputDisplayToBufferPoint(map, {row, 0});
        int offset = InputLineStartOffset(d.editor, point.line) + point.col;
        double partOfRow = (top - (double)row * height) / height;

        WindowSetRemSize(d.win, rem);
        int frames = 0;
        do {
            TestDraw(d.win);
            float newHeight = d.editor->lastLineH;
            utassert(newHeight != height);
            int now = InputOffsetToDisplayRow(map, offset);
            double rowsPast =
                InputScrollYF64(d.editor) / newHeight - (double)now;
            utassert(fabs(rowsPast - partOfRow) < 0.01);
            frames++;
        } while (InputHasStaleWrapLines(d.editor) && frames < 2000);
        utassert(frames > 1 && frames < 2000);
    }
    LongWrappedEditorClose(&d);
}

// element.rs a_font_size_change_leaves_folded_lines_to_later_frames.
static void AFontSizeChangeLeavesFoldedLinesToLaterFrames() {
    DecorationEditor d = LongWrappedEditor();
    TestDraw(d.win);
    DrawUntilWrapped(d);
    FoldRange folds[] = {{0, 200}, {280, 299}};
    InputSetFoldCandidates(d.editor, folds, 2);
    utassert(InputSetFolded(d.editor, d.app, d.win, 0, true));
    utassert(InputSetFolded(d.editor, d.app, d.win, 280, true));
    TestDraw(d.win);
    InputDisplayMapRef map = InputDisplayMap(d.editor);
    int count = d.editor->wrap.tree.LineCount();
    for (int line = 0; line < count; line++) {
        int next = count;
        for (int at = line + 1; at < count; at++) {
            if (InputBufferLineDisplayRows(map, at, nullptr)) {
                next = at;
                break;
            }
        }
        utassert(InputNextVisibleLine(map, line) == next);
    }

    WindowSetRemSize(d.win, 24.f);
    TestDraw(d.win);
    Selection visible = PaintedLines(d);
    bool sawAfterFold = false;
    for (int line = visible.start; line < visible.end; line++) {
        if (!InputBufferLineDisplayRows(map, line, nullptr)) {
            continue;
        }
        if (line > 199) sawAfterFold = true;
        utassert(!InputHasStaleWrapLinesIn(d.editor, {line, line + 1}));
    }
    utassert(sawAfterFold);
    int waiting = 0;
    for (int line = 1; line < 199; line++) {
        if (InputHasStaleWrapLinesIn(d.editor, {line, line + 1})) waiting++;
    }
    utassert(waiting > 190);
    DrawUntilWrapped(d);
    LongWrappedEditorClose(&d);
}

// element.rs a_caret_on_screen_stays_there_when_the_font_grows.
static void ACaretOnScreenStaysThereWhenTheFontGrows() {
    DecorationEditor d = LongWrappedEditor();
    TestFocus(d.win, d.editor->focus);
    TestSimulateResize(d.win, 240, 600);
    TestDraw(d.win);
    DrawUntilWrapped(d);
    float lineH = d.editor->lastLineH;
    int row = (int)(d.editor->inputBounds.h / lineH) - 1;
    int caret =
        InputDisplayRowColumnToOffset(InputDisplayMap(d.editor), row, 0);
    InputSetSelectedRange(d.editor, d.app, d.win, caret, caret);
    TestDraw(d.win);

    WindowSetRemSize(d.win, 32.f);
    int frames = 0;
    do {
        TestDraw(d.win);
        lineH = d.editor->lastLineH;
        int caretRow = InputOffsetToDisplayRow(InputDisplayMap(d.editor),
                                               InputCursor(d.editor));
        double top = (double)caretRow * lineH - InputScrollYF64(d.editor);
        double viewport = d.editor->inputBounds.h;
        utassert(top >= -0.01 && top + lineH <= viewport + 0.01);
        frames++;
    } while (InputHasStaleWrapLines(d.editor) && frames < 2000);
    utassert(frames < 2000);
    LongWrappedEditorClose(&d);
}

// element.rs custom gutter column order.
static void GutterColumnOrderNormalizesAndMirrorsTheLanes() {
    DecorationEditor d = DecorationEditorOpen("fn f() {\n    x();\n}\n", false);
    InputState* s = d.editor;
    auto decorations = InputCreateGutterDecorationsCollection(s, nullptr, 0);
    FoldRange fold = {0, 2};
    InputSetFoldCandidates(s, &fold, 1);
    const GutterColumn chosen[] = {GutterColumn::Decorations,
                                   GutterColumn::LineNumbers,
                                   GutterColumn::Decorations};
    InputSetGutterOrder(s, chosen, 3, d.app, d.win);
    utassert(s->gutterOrder[0] == GutterColumn::Decorations);
    utassert(s->gutterOrder[1] == GutterColumn::LineNumbers);
    utassert(s->gutterOrder[2] == GutterColumn::FoldIcons);
    for (Side side : {Side::Left, Side::Right}) {
        InputSetGutterSide(s, side, d.app, d.win);
        TestDraw(d.win);
        TestDraw(d.win);
        utassert(len(s->foldIcons) == 1);
        if (len(s->foldIcons) == 1) {
            Bounds icon = s->foldIcons[0].bounds;
            InputHit hit;
            utassert(
                InputHitTest(s, d.win, {icon.CenterX(), icon.CenterY()}, &hit));
            utassert(hit.area == InputHitArea::Gutter && hit.hasColumn &&
                     hit.column == GutterColumn::FoldIcons && hit.row == 0);
            if (side == Side::Left) {
                utassertnear(icon.x, s->gutterBox.x);
            } else {
                utassertnear(icon.Right(), s->gutterBox.Right());
            }
        }
    }
    InputSetGutterOrder(s, nullptr, 0, d.app, d.win);
    utassert(s->gutterOrder[0] == GutterColumn::FoldIcons);
    utassert(s->gutterOrder[3] == GutterColumn::Decorations);
    decorations.Clear();
    TestAppFree(d.app);
}

// element.rs and spacer_map.rs. Spacers are laid out, mapped, and skipped by
// character hit testing, and a closed fold removes its hidden line's spacer.
static void EditorSpacersProjectAboveAndBelowTheText() {
    DecorationEditor d = DecorationEditorOpen("first\nsecond\nthird\n", true);
    InputState* s = d.editor;
    TestDraw(d.win);
    TestDraw(d.win);
    InputDisplayMapRef map = InputDisplayMap(s);
    int unspaced = InputDisplayRowCount(map);
    Bounds second = {};
    utassert(InputRangeToBounds(s, d.win, {6, 7}, &second));
    struct Provider {
        int calls = 0;
        Selection asked;
        static void Query(const InputState*, Selection lines, const App*,
                          Arena* a, ArenaVec<Spacer>* out, void* data) {
            auto* self = (Provider*)data;
            self->calls++;
            self->asked = lines;
            out->Append(a, Spacer::Above(1, 1));
            out->Append(a, Spacer::Below(0, 2).WithBackground(Rgb(1, 2, 3)));
            out->Append(a, Spacer::Above(0, 1));
            out->Append(a, Spacer::Below(90, 6));
        }
    } provider;
    InputSetSpacerProvider(s, {&Provider::Query, &provider}, d.app, d.win);
    TestDraw(d.win);
    TestDraw(d.win);
    utassert(provider.calls > 0 && provider.asked.start == 0 &&
             provider.asked.end == 4);
    utassert(InputDisplayRowCount(map) == unspaced + 4);
    Selection firstRows = {}, secondRows = {};
    utassert(InputBufferLineDisplayRows(map, 0, &firstRows));
    utassert(firstRows.start == 1 && firstRows.end == 2);
    utassert(InputBufferLineDisplayRows(map, 1, &secondRows));
    utassert(secondRows.start == 5 && secondRows.end == 6);
    utassert(InputIsSpacerRow(map, 0) && InputIsSpacerRow(map, 2));
    utassert(InputIsSpacerRow(map, 4) && !InputIsSpacerRow(map, 5));
    utassert(InputDisplayRowBufferLine(map, 2) == 0);
    utassert(InputDisplayRowBufferLine(map, 4) == 1);
    BufferPoint buffer = InputDisplayToBufferPoint(map, {4, 2});
    utassert(buffer.line == 1 && buffer.col == 2);
    DisplayPoint display = InputBufferToDisplayPoint(map, buffer);
    utassert(display.row == 5 && display.col == 2);
    utassert(InputOffsetToDisplayRow(map, 8) == 5);
    utassert(InputDisplayRowColumnToOffset(map, 4, 2) == 8);
    utassert(InputDisplayRowColumnToOffset(map, 4, 100) == 12);
    Bounds moved = {};
    utassert(InputRangeToBounds(s, d.win, {6, 7}, &moved));
    utassertnear(moved.y - second.y, s->lastLineH * 4);
    Point blank = {moved.x + 2, moved.y - s->lastLineH * 2.f};
    InputHit hit;
    utassert(InputHitTest(s, d.win, blank, &hit));
    utassert(hit.area == InputHitArea::Text && hit.spacer && hit.row == 0);
    utassert(hit.offset >= 0 && hit.offset < 5);
    utassert(InputHitTest(s, d.win, {s->gutterBox.CenterX(), blank.y}, &hit));
    utassert(hit.area == InputHitArea::Gutter && hit.spacer && hit.row == 0);
    utassert(InputCharacterIndexForPoint(s, d.win, blank) == -1);

    uint64_t stable = InputDisplayMapVersion(map);
    int calls = provider.calls;
    TestDraw(d.win);
    utassert(provider.calls == calls);
    InputRefreshSpacers(s, d.app, d.win);
    TestDraw(d.win);
    utassert(provider.calls == calls + 1);
    utassert(InputDisplayMapVersion(map) == stable);
    FoldRange fold = {0, 2};
    InputSetFoldCandidates(s, &fold, 1);
    InputSetFolded(s, d.app, d.win, 0, true);
    TestDraw(d.win);
    utassert(!InputBufferLineDisplayRows(map, 1, nullptr));
    utassert(InputDisplayRowCount(map) == unspaced + 2);
    utassert(InputDisplayMapVersion(map) != stable);
    InputSetSpacerProvider(s, {}, d.app, d.win);
    TestDraw(d.win);
    utassert(!InputIsSpacerRow(map, 0));
    utassert(InputDisplayRowCount(map) == unspaced - 1);
    TestAppFree(d.app);
}

// element.rs text_origin_offset_tracks_rendered_gutter_and_scrolling.
static void EditorTextOriginOffsetFollowsTheLaidOutGutter() {
    struct Host {
        InputState editor;

        static El* Render(Host* self, Ctx* cx) {
            return Div(cx->a)->SizeFull()->FlexCol()->PadL(11)->Child(
                InputStateFrame(cx, &self->editor));
        }
    };
    App* app = TestAppNew();
    auto view = EntityNew<Host>(app);
    InputState* editor = &view.Get(app)->editor;
    MakeCodeEditor(editor);
    editor->softWrap = false;
    InputSetScrollBounce(editor, false);
    Str line = StrL(
        "source text source text source text source text "
        "source text source text source text source text\n");
    Arena* a = ArenaNew();
    InputSetValue(editor, RepeatedText(a, line.s, 80));
    ArenaDelete(a);
    float offset = 0;
    utassert(!InputTextOriginOffset(editor, &offset));
    Window* win = TestWindowOpen(app, view, 240, 140);

    auto checkOrigin = [&](int offsetInSource, float expectedX) {
        Bounds range = {};
        utassert(InputRangeToBounds(
            editor, win, {offsetInSource, offsetInSource + 3}, &range));
        utassert(fabsf(range.x - expectedX) < 0.001f);
        utassert(range.w > 0);
    };
    for (float rem : {14.f, 18.f, 24.f}) {
        WindowSetRemSize(win, rem);
        float previous = 0;
        for (int gutter = 0; gutter < 3; gutter++) {
            InputSetLineNumber(editor, gutter > 0, app, win);
            editor->mode.folding = gutter == 2;
            editor->scrollX = 0;
            editor->scrollY = 0;
            TestDraw(win);
            TestDraw(win);
            utassert(InputTextOriginOffset(editor, &offset));
            utassert(gutter == 0 ? offset == 6.f : offset > previous);
            previous = offset;
            checkOrigin(0, 11 + offset);

            editor->scrollX = 25;
            editor->scrollY = editor->lastLineH * 10;
            TestDraw(win);
            TestDraw(win);
            utassert(editor->scrollX > 0 && editor->scrollY > 0);
            utassert(InputTextOriginOffset(editor, &offset));
            utassertnear(offset, previous);
            Selection visible = {};
            utassert(InputLastPaintedRows(editor, win, &visible, 1) > 0);
            utassert(visible.start > 0);
            checkOrigin(visible.start, 11 + offset - editor->scrollX);
        }
    }

    float withoutLane = offset;
    GutterDecorationCollection collection =
        InputCreateGutterDecorationsCollection(editor, nullptr, 0);
    TestDraw(win);
    utassert(InputTextOriginOffset(editor, &offset));
    utassert(offset > withoutLane);
    collection.Dispose();
    TestDraw(win);
    utassert(InputTextOriginOffset(editor, &offset));
    utassertnear(offset, withoutLane);
    TestAppFree(app);
}

static bool CornersEqual(const Vec<RangeCorners>& a,
                         const Vec<RangeCorners>& b) {
    if (len(a) != len(b)) {
        return false;
    }
    for (int i = 0; i < len(a); i++) {
        const RangeCorners& x = a[i];
        const RangeCorners& y = b[i];
        if (x.topLeft.x != y.topLeft.x || x.topLeft.y != y.topLeft.y ||
            x.topRight.x != y.topRight.x || x.topRight.y != y.topRight.y ||
            x.bottomLeft.x != y.bottomLeft.x ||
            x.bottomLeft.y != y.bottomLeft.y ||
            x.bottomRight.x != y.bottomRight.x ||
            x.bottomRight.y != y.bottomRight.y) {
            return false;
        }
    }
    return true;
}

// element.rs lays out the gutter and first row even for an empty document.
static void EmptyEditorShowsItsFirstLine() {
    for (bool wrap : {false, true}) {
        DecorationEditor d = DecorationEditorOpen("", wrap);
        InputState* s = d.editor;
        float width = s->gutterBox.w;
        utassert(width > 0);
        Selection row;
        utassert(InputLastPaintedRows(s, d.win, &row, 1) == 1);
        utassert(row.start == 0 && row.end == 0);

        InputSetValue(s, StrL("x"));
        TestDraw(d.win);
        utassertnear(s->gutterBox.w, width);
        InputSetValue(s, StrL(""));
        TestDraw(d.win);
        utassertnear(s->gutterBox.w, width);
        TestAppFree(d.app);
    }
}

// element.rs editor_line_number_gutter_resizes_with_document_lines.
static void EditorLineNumberGutterResizesWithDocumentLines() {
    InputState unlaid;
    utassertnear(InputLineNumberWidth(&unlaid), 0.f);
    Arena* a = ArenaNew();
    DecorationEditor d =
        DecorationEditorOpen(RepeatedText(a, "x\n", 8).s, false);
    TestDraw(d.win);
    float narrow = d.editor->gutterBox.w;
    // The paint box ends before the gap between line numbers and text.
    utassertnear(InputLineNumberWidth(d.editor), narrow + d.editor->gutterGap);

    InputSetValue(d.editor, RepeatedText(a, "x\n", 99));
    AppInvalidate(d.win);
    TestDraw(d.win);
    float middle = d.editor->gutterBox.w;
    // "one to three digits must share a width"
    utassert(middle == narrow);

    InputSetValue(d.editor, RepeatedText(a, "x\n", 999));
    AppInvalidate(d.win);
    TestDraw(d.win);
    float wide = d.editor->gutterBox.w;
    // "more line-number digits must widen the gutter"
    utassert(wide > narrow);
    utassertnear(InputLineNumberWidth(d.editor), wide + d.editor->gutterGap);
    TestAppFree(d.app);
    ArenaDelete(a);
}

// display_map.rs: the public offset mapping sees both sides of a wrap and
// clamps the inverse conversion to the row's final source byte.
static void DisplayRowOffsetsRespectWrapAffinity() {
    Arena* a = ArenaNew();
    Str text = RepeatedText(a, "abcdef ", 80);
    DecorationEditor d = DecorationEditorOpen(text.s, true);
    TestDraw(d.win);
    InputDisplayMapRef map = InputDisplayMap(d.editor);
    const int* starts = nullptr;
    int rows = InputWrapRows(d.editor, 0, &starts, nullptr);
    utassert(rows > 2);
    if (rows > 2) {
        int boundary = starts[1];
        utassert(InputOffsetToDisplayRow(map, boundary) == 1);
        utassert(InputOffsetToDisplayRow(map, boundary, true) == 0);
        utassert(InputDisplayRowColumnToOffset(map, 1, 0) == boundary);
        utassert(InputDisplayRowColumnToOffset(map, 0, len(text)) == boundary);
    }
    TestAppFree(d.app);
    ArenaDelete(a);
}

// element.rs: scrolling to the end of a folded document still displays its
// last row. Both wrapped and unwrapped C++ paths count the folded projection.
static void ScrollToFoldedDocumentEndKeepsLastLineVisible() {
    Arena* a = ArenaNew();
    StrBuilder source(a);
    for (int i = 0; i < 80; i++) {
        if (i > 0) source.AppendChar('\n');
        source.Append(fmt("line %d", i));
    }
    Str text = source.TakeStr();
    for (bool wrap : {false, true}) {
        DecorationEditor d = DecorationEditorOpen(text.s, wrap);
        InputState* s = d.editor;
        s->scrollBeyondLastLine = 0;
        TestDraw(d.win);
        FoldRange fold = {0, 61};
        InputSetFoldCandidates(s, &fold, 1);
        utassert(InputSetFolded(s, d.app, d.win, 0, true));
        InputSetScrollOffset(s, d.app, d.win, {0, 10000});
        TestDraw(d.win);
        utassertnear((float)s->contentH, s->lastLineH * 20);
        Bounds row{};
        int last = InputLineStartOffset(s, 79);
        utassert(InputRangeToBounds(s, d.win, {last, last + 1}, &row));
        utassert(s->inputBounds.Contains({row.CenterX(), row.CenterY()}));
        TestAppFree(d.app);
    }
    ArenaDelete(a);
}

// state.rs: opening a document can request folds before syntax results arrive.
static void InitialFoldsWaitForTheirCandidates() {
    DecorationEditor d =
        DecorationEditorOpen("a\nb\nc\nd\ne\nf\ng\nh\ni\nj", false);
    InputState* s = d.editor;
    const FoldRange candidates[] = {{0, 5}, {2, 4}, {6, 9}};
    InputSetFoldCandidates(s, candidates, 2);
    utassert(InputSetFolded(s, d.app, d.win, 0, true));

    const int starts[] = {2, 2, 6, -1, 10};
    InputSetInitialFoldedLines(s, d.app, d.win, starts, dimofi(starts));
    utassert(len(s->folds.folded) == 2);
    utassert(FoldMapIsFolded(&s->folds, 2));
    utassert(InputSetFolded(s, d.app, d.win, 2, false));
    InputSetFoldCandidates(s, candidates, dimofi(candidates));
    utassert(len(s->folds.folded) == 2);
    utassert(FoldMapIsFolded(&s->folds, 0));
    utassert(FoldMapIsFolded(&s->folds, 6));
    utassert(!FoldMapIsFolded(&s->folds, 2));
    TestDraw(d.win);
    utassert(FoldMapLineHidden(&s->folds, 7));

    InputSetFoldCandidates(s, nullptr, 0);
    InputSetInitialFoldedLines(s, d.app, d.win, &starts[0], 1);
    InputSetInitialFoldedLines(s, d.app, d.win, &starts[2], 1);
    InputSetFoldCandidates(s, candidates, dimofi(candidates));
    utassert(len(s->folds.folded) == 1);
    utassert(FoldMapIsFolded(&s->folds, 6));

    InputSetFoldCandidates(s, nullptr, 0);
    InputSetInitialFoldedLines(s, d.app, d.win, &starts[0], 1);
    InputUnfoldAll(s, d.app, d.win);
    InputSetFoldCandidates(s, candidates, dimofi(candidates));
    utassert(len(s->folds.folded) == 0);

    InputSetFoldCandidates(s, nullptr, 0);
    InputSetInitialFoldedLines(s, d.app, d.win, &starts[0], 1);
    InputSetValue(s, StrL("w\nx\ny\nz"));
    InputSetFoldCandidates(s, candidates, dimofi(candidates));
    utassert(len(s->folds.folded) == 0);

    InputSetFoldCandidates(s, nullptr, 0);
    InputSetInitialFoldedLines(s, d.app, d.win, &starts[0], 1);
    InputInsert(s, d.app, d.win, StrL("new\n"));
    InputSetFoldCandidates(s, candidates, dimofi(candidates));
    utassert(len(s->folds.folded) == 0);

    InputSetFoldCandidates(s, nullptr, 0);
    InputSetInitialFoldedLines(s, d.app, d.win, &starts[0], 1);
    InputSetFolding(s, d.app, d.win, false);
    InputSetInitialFoldedLines(s, d.app, d.win, &starts[0], 1);
    InputSetFolding(s, d.app, d.win, true);
    InputSetFoldCandidates(s, candidates, dimofi(candidates));
    utassert(len(s->folds.folded) == 0);
    TestAppFree(d.app);
}

// element.rs geometric_decorations_clip_scrolled_viewport_and_cull_offscreen_
// ranges.
static void GeometricDecorationsClipScrolledViewportAndCullOffscreenRanges() {
    Arena* a = ArenaNew();
    Str text = RepeatedText(a, "abcdefghij\n", 100);
    int n = len(text);
    DecorationEditor d = DecorationEditorOpen(text.s, false);
    RangeDecoration decorations[4] = {
        RangeDecoration::New({0, n}).WithStyle(RangeDecorationStyle::Fill),
        RangeDecoration::New({0, n}),
        RangeDecoration::New({0, 3}),
        RangeDecoration::New({n - 3, n}),
    };
    RangeDecorationCollection collection =
        InputCreateRangeDecorationsCollection(d.editor, decorations, 4);
    TestDraw(d.win);
    float height = d.editor->lastLineH;
    d.editor->scrollY = height * 40.f;
    // Deferred scroll is committed by prepaint and reflected next frame.
    TestDraw(d.win);
    TestDraw(d.win);

    Selection rows[64] = {};
    int nRows = InputLastPaintedRows(d.editor, d.win, rows, 64);
    utassert(nRows > 0 && nRows <= 64);
    if (nRows > 0 && nRows <= 64) {
        Selection visible = {rows[0].start, rows[nRows - 1].end + 1};
        utassert(visible.start > 0);
        utassert(visible.end < n);
        Vec<RangeCorners> all;
        Vec<RangeCorners> clipped;
        utassert(InputLastRangeCorners(d.editor, d.win, {0, n}, &all) > 0);
        utassert(InputLastRangeCorners(d.editor, d.win, visible, &clipped) > 0);
        utassert(CornersEqual(all, clipped));
        utassert(len(all) > 0);
    }
    Vec<RangeCorners> head;
    utassert(InputLastRangeCorners(d.editor, d.win, {0, 3}, &head) == 0);
    // Also the production path building seam, not just the corner helper.
    int fills = 0, frames = 0;
    utassert(InputLastRangeDecorationPaths(d.editor, d.win, &fills, &frames));
    utassert(fills == 1);
    utassert(frames == 1);
    TestAppFree(d.app);
    ArenaDelete(a);
}

// element.rs geometric_decorations_use_shaped_wrap_boundaries_and_newline_
// cells. Rust's corners are relative to the text origin and its rows' widths
// come off last_layout; here both are window coordinates read back through
// InputLastVisualRows, so a continuation row's wrap_indent is its run's x
// less the first row's.
static void GeometricDecorationsUseShapedWrapBoundariesAndNewlineCells() {
    const char* text =
        "    h\xC3\xA9llo world h\xC3\xA9llo world h\xC3\xA9llo world "
        "h\xC3\xA9llo world\n\nlast";
    int n = (int)strlen(text);
    DecorationEditor d = DecorationEditorOpen(text, true);
    InputPaintedVisualRow rows[16];
    int nRows = InputLastVisualRows(d.editor, d.win, rows, 16);
    utassert(nRows > 3 && nRows <= 16);
    if (nRows <= 3 || nRows > 16) {
        TestAppFree(d.app);
        return;
    }
    int firstRows = 0;
    while (firstRows < nRows && rows[firstRows].lineStart == 0) {
        firstRows++;
    }
    utassert(firstRows > 1);
    float lineH = d.editor->lastLineH;
    const InputPaintedVisualRow& first = rows[0];
    float wrapIndent = rows[1].text.x - first.text.x;
    utassert(wrapIndent > 0);
    int lineLen = first.lineLen;
    int boundary = first.len;

    Vec<RangeCorners> firstRow;
    // "a wrap end must not open the next visual row"
    utassert(InputLastRangeCorners(d.editor, d.win, {0, boundary}, &firstRow) ==
             1);
    if (len(firstRow) == 1) {
        utassertnear(firstRow[0].topRight.x, first.text.x + first.width);
    }
    Vec<RangeCorners> rest;
    utassert(InputLastRangeCorners(d.editor, d.win, {boundary, lineLen},
                                   &rest) == firstRows - 1);
    if (len(rest) == firstRows - 1) {
        utassertnear(rest[0].topLeft.y, first.text.y + lineH);
        for (int i = 0; i < len(rest); i++) {
            const InputPaintedVisualRow& row = rows[i + 1];
            utassertnear(row.text.x - first.text.x, wrapIndent);
            utassertnear(rest[i].topRight.x, row.text.x + row.width);
            utassertnear(rest[i].bottomLeft.y - rest[i].topLeft.y, lineH);
        }
    }
    int blankOffset = (int)(strstr(text, "\n\n") - text) + 1;
    Vec<RangeCorners> blank;
    utassert(InputLastRangeCorners(
                 d.editor, d.win, {blankOffset, blankOffset + 1}, &blank) == 1);
    if (len(blank) == 1) {
        float cell = blank[0].topRight.x - blank[0].topLeft.x;
        utassert(cell > 0);
        utassert(fabsf(cell - d.editor->wrap.spaceWidth) < 1.f);
    }
    // A later-line decoration cannot paint the first row.
    int lastOffset = n - 4;
    Vec<RangeCorners> last;
    utassert(InputLastRangeCorners(d.editor, d.win, {lastOffset, n}, &last) ==
             1);
    if (len(last) == 1 && len(rest) > 0) {
        utassert(last[0].topLeft.y > rest[len(rest) - 1].topLeft.y);
    }
    TestAppFree(d.app);
}

// The visual rows of the last frame, and whether every one of them ends
// inside the column the editor was laid out in.
static int VisualRowsInsideColumn(const DecorationEditor& d, bool* inside) {
    InputPaintedVisualRow rows[64];
    int n = InputLastVisualRows(d.editor, d.win, rows, 64);
    float right = d.editor->contentBox.x + d.editor->contentBox.w;
    *inside = n > 0 && n <= 64;
    for (int i = 0; i < n && i < 64; i++) {
        if (rows[i].text.x + rows[i].width > right + 0.5f) {
            *inside = false;
        }
    }
    return n;
}

// element.rs prepaint wraps to the bounds it has just been given, so neither
// a field's first frame nor the frame a resize brings shows the lines wrapped
// to some other width.
static void SoftWrapFollowsTheColumnInTheFrameItIsLaidOut() {
    const char* text =
        "alpha beta gamma delta epsilon zeta eta theta iota kappa lambda mu "
        "nu xi omicron pi rho sigma tau upsilon\nshort";
    DecorationEditor d = DecorationEditorOpen(text, true);
    // TestWindowOpen drew one frame, the field's first.
    bool inside = false;
    int narrow = VisualRowsInsideColumn(d, &inside);
    utassert(narrow > 2);
    utassert(inside);
    utassert(d.editor->wrap.measuredWidth == d.editor->contentBox.w);

    uint64_t before = d.editor->wrap.wrappedLines;
    Selection first = {0, 5};
    InputReplaceTextInRange(d.editor, d.app, d.win, &first, StrL("ALPHA"));
    d.win->paint.viewW = 720;
    TestDraw(d.win);
    utassert(d.editor->wrap.wrappedLines - before == 2);
    int wide = VisualRowsInsideColumn(d, &inside);
    utassert(wide >= 2 && wide < narrow);
    utassert(inside);
    utassert(d.editor->wrap.measuredWidth == d.editor->contentBox.w);

    d.win->paint.viewW = 240;
    TestDraw(d.win);
    utassert(VisualRowsInsideColumn(d, &inside) == narrow);
    utassert(inside);
    TestAppFree(d.app);
}

// element.rs geometric_decorations_include_crlf_boundaries.
static void GeometricDecorationsIncludeCrlfBoundaries() {
    const char* text = "one\r\ntwo\r\nthree";
    DecorationEditor d = DecorationEditorOpen(text, false);
    RangeDecoration decorations[5] = {
        RangeDecoration::New({0, 8}),  RangeDecoration::New({3, 5}),
        RangeDecoration::New({4, 5}),  RangeDecoration::New({5, 8}),
        RangeDecoration::New({9, 10}),
    };
    RangeDecorationCollection collection =
        InputCreateRangeDecorationsCollection(d.editor, decorations, 5);
    AppInvalidate(d.win);
    TestDraw(d.win);
    // Shaping retains '\r'; only '\n' needs an additional newline cell.
    Selection rows[8] = {};
    int nRows = InputLastPaintedRows(d.editor, d.win, rows, 8);
    utassert(nRows == 3);
    if (nRows == 3) {
        utassert(rows[0].end - rows[0].start == 4);
        utassert(rows[0].start == 0 && rows[1].start == 5 &&
                 rows[2].start == 10);
    }
    Vec<RangeCorners> spanning;
    utassert(InputLastRangeCorners(d.editor, d.win, {0, 8}, &spanning) == 2);
    Selection ranges[3] = {{3, 5}, {4, 5}, {9, 10}};
    for (Selection range : ranges) {
        Vec<RangeCorners> corners;
        utassert(InputLastRangeCorners(d.editor, d.win, range, &corners) == 1);
        if (len(corners) == 1) {
            utassert(corners[0].topRight.x > corners[0].topLeft.x);
        }
    }
    int fills = -1, frames = -1;
    utassert(InputLastRangeDecorationPaths(d.editor, d.win, &fills, &frames));
    utassert(fills == 0);
    utassert(frames == 5);
    TestAppFree(d.app);
}

// element.rs geometric_decorations_project_folds_without_changing_tracked_
// ranges.
static void GeometricDecorationsProjectFoldsWithoutChangingTrackedRanges() {
    const char* text = "top\nhidden one\nhidden two\nend\nlast";
    DecorationEditor d = DecorationEditorOpen(text, false);
    int n = (int)strlen(text);
    Selection hidden = {4, (int)(strstr(text, "end") - text)};
    FoldRange fold = {0, 3};
    InputSetFoldCandidates(d.editor, &fold, 1);
    FoldMapSetFolded(&d.editor->folds, 0, true);
    RangeDecoration decoration = RangeDecoration::New(hidden);
    RangeDecorationCollection collection =
        InputCreateRangeDecorationsCollection(d.editor, &decoration, 1);
    AppInvalidate(d.win);
    TestDraw(d.win);
    {
        Selection rows[8] = {};
        int nRows = InputLastPaintedRows(d.editor, d.win, rows, 8);
        utassert(nRows == 3);
        if (nRows == 3) {
            utassert(rows[0].start == InputLineStartOffset(d.editor, 0));
            utassert(rows[1].start == InputLineStartOffset(d.editor, 3));
            utassert(rows[2].start == InputLineStartOffset(d.editor, 4));
        }
        Vec<RangeCorners> none;
        utassert(InputLastRangeCorners(d.editor, d.win, hidden, &none) == 0);
        int fills = -1, frames = -1;
        utassert(
            InputLastRangeDecorationPaths(d.editor, d.win, &fills, &frames));
        utassert(frames == 0);
        Vec<RangeCorners> spanning;
        utassert(InputLastRangeCorners(d.editor, d.win, {0, n}, &spanning) ==
                 3);
        if (len(spanning) == 3) {
            utassert(spanning[1].topLeft.y == spanning[0].bottomLeft.y);
        }
    }
    utassert(CollectionRangesAre(collection, &hidden, 1));
    FoldMapSetFolded(&d.editor->folds, 0, false);
    AppInvalidate(d.win);
    TestDraw(d.win);
    Vec<RangeCorners> revealed;
    utassert(InputLastRangeCorners(d.editor, d.win, hidden, &revealed) == 2);
    utassert(CollectionRangesAre(collection, &hidden, 1));
    TestAppFree(d.app);
}

static void EditorDecorationChangesInvalidateTheRenderedOwner() {
    DecorationEditor d = DecorationEditorOpen("alpha\nbeta", false);
    TestRunUntilParked(d.app);
    RangeDecoration mark = RangeDecoration::New({0, 5});
    RangeDecorationCollection ranges =
        InputCreateRangeDecorationsCollection(d.editor, &mark, 1);
    TestRunUntilParked(d.app);
    int fills = 0, frames = 0;
    utassert(InputLastRangeDecorationPaths(d.editor, d.win, &fills, &frames));
    utassert(frames == 1);
    ranges.Clear();
    TestRunUntilParked(d.app);
    InputLastRangeDecorationPaths(d.editor, d.win, &fills, &frames);
    utassert(frames == 0);

    GutterDecorationCollection gutter =
        InputCreateGutterDecorationsCollection(d.editor, nullptr, 0);
    TestRunUntilParked(d.app);
    float withGutter = d.editor->lastBounds.x;
    gutter.Dispose();
    TestRunUntilParked(d.app);
    utassert(d.editor->lastBounds.x < withGutter);
    TestAppFree(d.app);
    ranges.Set(&mark, 1);
    utassert(!ranges.IsValid());
}

// gutter_icons_follow_editor_font_changes_without_changing_rem.
static void EditorGutterIconLaneFollowsTheLineHeight() {
    DecorationEditor d = DecorationEditorOpen("first\nsecond", true);
    InputSetLineNumber(d.editor, true, d.app, d.win);
    TestRunUntilParked(d.app);
    float plain = d.editor->lastBounds.x;
    auto icons = [](const InputState*, Selection rows, const App*, Arena* a,
                    ArenaVec<LineDecoration>* out, void*) {
        for (int row = rows.start; row < rows.end; row++) {
            out->Append(a, LineDecoration::New(row).WithGutterIcon(
                               StrL("icons/plus.svg"), Rgba8(0, 160, 0, 255)));
        }
    };
    auto collection =
        InputCreateLineDecorationsCollection(d.editor, {icons, nullptr, false});
    TestRunUntilParked(d.app);
    utassertnear(d.editor->lastBounds.x, plain);
    collection.SetProvider({icons, nullptr, true});
    TestRunUntilParked(d.app);
    utassertnear(d.editor->lastBounds.x - plain, 0.8f * d.editor->lastLineH);
    collection.Clear();
    TestRunUntilParked(d.app);
    utassertnear(d.editor->lastBounds.x, plain);
    TestAppFree(d.app);
}

// element.rs geometric_decorations_track_edits_history_replacement_and_owner_
// lifetime is GeometricDecorationsTrackEditsHistoryReplacementAndOwnerLifetime
// above: everything it asserts is the collection's, which needs no frame.

// editor.rs the_insets_follow_the_size. The top inset moves with the size
// tier by exactly that tier's input_py, and the row height does not. The
// inset is the padding set_editor_paddings writes around the rows; a laid
// out text top differs from it by the border, which is the same at every
// size, so the difference the Rust test checks is this padding.
static El* EditorPadEl(El* el) {
    if (!el) return nullptr;
    if (el->style.pad.left > 0 && el->style.pad.right > 0) return el;
    for (El* child = el->first; child; child = child->next) {
        if (El* found = EditorPadEl(child)) return found;
    }
    return nullptr;
}

static void MeasureEditorInsets(UiSize size, bool apply, float* inset,
                                float* lineH) {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    InputState state;
    InputSetValue(&state, StrL("fn main() {}"));
    component::Editor* editor =
        component::Editor::New(&cx, StrL("sized-editor"), &state);
    if (apply) editor->WithSize(size);
    El* pad = EditorPadEl(editor->IntoEl());
    utassert(pad != nullptr);
    *inset = pad ? pad->style.pad.top : -1.f;
    *lineH = state.lastLineH;
    WindowKeyedFree(win);
    delete win;
    ArenaDelete(arena);
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

static void TheInsetsFollowTheSize() {
    float medium = 0, rows = 0;
    MeasureEditorInsets(UiSize::Medium, true, &medium, &rows);
    float none = 0, noneRows = 0;
    MeasureEditorInsets(UiSize::Medium, false, &none, &noneRows);
    utassertnear(none, medium);
    utassertnear(noneRows, rows);
    UiSize sizes[3] = {UiSize::XSmall, UiSize::Small, UiSize::Large};
    // Size::input_py: medium 8, xsmall 0, small 2, large 10.
    float py[3] = {0, 2, 10};
    for (int i = 0; i < 3; i++) {
        float inset = 0, lineH = 0;
        MeasureEditorInsets(sizes[i], true, &inset, &lineH);
        utassertnear(medium - inset, 8.f - py[i]);
        utassertnear(lineH, rows);
    }
}

// element.rs horizontal_scroll_extent_excludes_placeholder and
// horizontal_scroll_extent_covers_the_widest_laid_out_line.
static Str RepeatChar(char ch, int n) {
    StrBuilder sb;
    for (int i = 0; i < n; i++) {
        sb.AppendChar(ch);
    }
    return sb.TakeStr();
}

static Str NarrowThenWide(int wides) {
    StrBuilder sb;
    sb.AppendChar('e');
    for (int i = 0; i < 200; i++) {
        sb.Append(StrL("\xCC\x81"));
    }
    sb.AppendChar('\n');
    for (int i = 0; i < wides; i++) {
        sb.AppendChar('W');
    }
    return sb.TakeStr();
}

static void ScrollCaretToEnd(InputState* editor, int end) {
    editor->selectedRange = {end, end};
    float most = editor->contentW - editor->viewW;
    if (most < 0) {
        most = 0;
    }
    editor->scrollX = most;
}

static void HorizontalScrollExtentExcludesPlaceholder() {
    DecorationEditor d = DecorationEditorOpen("", false);
    TestDraw(d.win);
    float empty = d.editor->contentW;
    Str longCue = RepeatChar('W', 300);
    InputSetPlaceholder(d.editor, longCue);
    TestDraw(d.win);
    utassertnear(d.editor->contentW, empty);
    StrFree(longCue);
    InputSetPlaceholder(d.editor, StrL("Short hint"));
    TestDraw(d.win);
    utassertnear(d.editor->contentW, empty);
    TestAppFree(d.app);
}

// element.rs horizontal_scroll_is_clamped_before_text_and_caret_layout.
static void HorizontalScrollClampsInTheFrameThatShortensTheLine() {
    DecorationEditor d = DecorationEditorOpen("short", false);
    TestDraw(d.win);
    float baseline = d.editor->caretWinX;
    Str wide = RepeatChar('W', 300);
    InputSetValue(d.editor, wide);
    StrFree(wide);
    TestDraw(d.win);
    Point end = {d.editor->contentW, 0};
    utassert(InputUpdateScrollOffset(d.editor, d.app, d.win, &end));
    TestDraw(d.win);
    utassert(d.editor->scrollX > 100.f);

    InputSetValue(d.editor, StrL("short"));
    TestDraw(d.win);
    utassertnear(d.editor->scrollX, 0.f);
    utassertnear(d.editor->caretWinX, baseline);
    TestAppFree(d.app);
}

static void HorizontalScrollExtentCoversTheWidestLaidOutLine() {
    Str text = NarrowThenWide(300);
    DecorationEditor d = DecorationEditorOpen("", false);
    InputSetValue(d.editor, text);
    TestDraw(d.win);
    ScrollCaretToEnd(d.editor, len(text));
    TestDraw(d.win);
    float right = d.editor->inputBounds.x + d.editor->inputBounds.w;
    utassert(d.editor->caretWinX <= right + 1.f);

    Str wider = NarrowThenWide(400);
    InputSetValue(d.editor, wider);
    TestDraw(d.win);
    ScrollCaretToEnd(d.editor, len(wider));
    TestDraw(d.win);
    right = d.editor->inputBounds.x + d.editor->inputBounds.w;
    utassert(d.editor->caretWinX <= right + 1.f);

    float before = d.editor->contentW;
    WindowSetRemSize(d.win, 24.f);
    TestDraw(d.win);
    utassert(d.editor->contentW > before);
    ScrollCaretToEnd(d.editor, len(wider));
    TestDraw(d.win);
    right = d.editor->inputBounds.x + d.editor->inputBounds.w;
    utassert(d.editor->caretWinX <= right + 1.f);

    StrFree(text);
    StrFree(wider);
    TestAppFree(d.app);
}

static InputState* DecorationDoc(const char* text) {
    InputState* s = new InputState();
    s->kind = InputKind::Editor;
    s->softWrap = false;
    InputSetValue(s, Str(text));
    return s;
}

static bool GutterRangesAre(const GutterDecorationCollection& c,
                            const Selection* want, int nWant) {
    Selection got[8] = {};
    int n = c.GetRanges(got, 8);
    if (n != nWant) {
        return false;
    }
    for (int i = 0; i < n; i++) {
        if (got[i].start != want[i].start || got[i].end != want[i].end) {
            return false;
        }
    }
    return true;
}

static bool QueriedGutterRangesAre(const InputState* s, Selection query,
                                   const Selection* want, int nWant) {
    const GutterDecoration* got[8] = {};
    int n = InputGutterDecorations(s, query, got, 8);
    if (n != nWant || InputGutterDecorations(s, query, nullptr, 0) != n) {
        return false;
    }
    for (int i = 0; i < n; i++) {
        if (!got[i] || got[i]->range.start != want[i].start ||
            got[i]->range.end != want[i].end) {
            return false;
        }
    }
    return true;
}

// decorations.rs gutter_collections_keep_empty_ranges_as_line_boundaries.
static void GutterCollectionsKeepEmptyRangesAsLineBoundaries() {
    InputState* s = DecorationDoc("one\ntwo\nthree");
    GutterDecoration in[6] = {
        GutterDecoration::New({4, 4}),     GutterDecoration::New({8, 13}),
        GutterDecoration::New({9, 8}),     GutterDecoration::New({100, 100}),
        GutterDecoration::New({100, 200}), GutterDecoration::New({13, 13}),
    };
    GutterDecorationCollection c =
        InputCreateGutterDecorationsCollection(s, in, 6);
    Selection kept[3] = {{4, 4}, {8, 13}, {13, 13}};
    utassert(GutterRangesAre(c, kept, 3));
    // Text typed at a boundary goes after it.
    InputDecorationsAdjustForEdit(s, {4, 4}, 2);
    Selection afterType[3] = {{4, 4}, {10, 15}, {15, 15}};
    utassert(GutterRangesAre(c, afterType, 3));
    // Deleting the lines a bar covers leaves a boundary where they were.
    InputDecorationsAdjustForEdit(s, {10, 15}, 0);
    Selection afterDelete[3] = {{4, 4}, {10, 10}, {10, 10}};
    utassert(GutterRangesAre(c, afterDelete, 3));
    // A replacement covering a boundary moves it to the replacement's start.
    InputDecorationsAdjustForEdit(s, {2, 6}, 1);
    Selection afterReplace[3] = {{2, 2}, {7, 7}, {7, 7}};
    utassert(GutterRangesAre(c, afterReplace, 3));
    delete s;
}

// decorations.rs gutter_queries_find_boundaries_inside_the_span.
static void GutterQueriesFindBoundariesInsideTheSpan() {
    InputState* s = DecorationDoc("one\ntwo\nthree\nfour\nx");
    GutterDecoration in[4] = {
        GutterDecoration::New({4, 4}),
        GutterDecoration::New({8, 13}),
        GutterDecoration::New({13, 13}),
        GutterDecoration::New({20, 20}),
    };
    GutterDecorationCollection c =
        InputCreateGutterDecorationsCollection(s, in, 4);
    Selection q1[2] = {{4, 4}, {8, 13}};
    utassert(QueriedGutterRangesAre(s, {4, 13}, q1, 2));
    Selection q2[2] = {{13, 13}, {20, 20}};
    utassert(QueriedGutterRangesAre(s, {13, 21}, q2, 2));
    utassert(QueriedGutterRangesAre(s, {5, 8}, nullptr, 0));
    delete s;
}

// decorations.rs
// gutter_query_keeps_index_order_after_inserting_at_mixed_ranges.
static void GutterQueryKeepsIndexOrderAfterInsertingAtMixedRanges() {
    InputState* s = DecorationDoc("one\ntwo\n");
    GutterDecoration in[3] = {
        GutterDecoration::New({4, 8}),
        GutterDecoration::New({4, 8}),
        GutterDecoration::New({4, 4}),
    };
    GutterDecorationCollection c =
        InputCreateGutterDecorationsCollection(s, in, 3);
    InputDecorationsAdjustForEdit(s, {4, 4}, 1);
    Selection only[1] = {{4, 4}};
    utassert(QueriedGutterRangesAre(s, {4, 5}, only, 1));
    delete s;
}

// element.rs default_decoration_collections_address_no_editor.
static void DefaultDecorationCollectionsAddressNoEditor() {
    GutterDecoration gutter;
    utassert(gutter.Range().start == 0 && gutter.Range().end == 0);
    OverviewRulerDecoration ruler;
    utassert(ruler.Lane() == OverviewRulerLane::Center);
    utassert(ruler.Range().start == 0 && ruler.Range().end == 0);

    GutterDecorationCollection detached;
    GutterDecoration extra = GutterDecoration::New({0, 1});
    detached.Set(&extra, 1);
    detached.Append(&extra, 1);
    utassert(detached.GetRanges(nullptr, 0) == 0);
    detached.Clear();
    detached.Dispose();

    OverviewRulerDecorationCollection detachedRuler;
    OverviewRulerDecoration one = OverviewRulerDecoration::New({0, 1});
    detachedRuler.Set(&one, 1);
    utassert(detachedRuler.GetRanges(nullptr, 0) == 0);
    detachedRuler.Dispose();
}

// element.rs gutter_decorations_reserve_a_strip_and_mark_lines_and_boundaries.
static void GutterDecorationsReserveAStripAndMarkLinesAndBoundaries() {
    const char* text = "one\ntwo\nthree\nfour";
    DecorationEditor d = DecorationEditorOpen(text, false);
    TestDraw(d.win);
    float textX = d.editor->lastBounds.x;
    utassert(InputGutterStripWidth(d.editor) == 0.f);
    GutterDecorationCollection collection =
        InputCreateGutterDecorationsCollection(d.editor, nullptr, 0);
    TestDraw(d.win);
    utassertnear(InputGutterStripWidth(d.editor), 7.f);
    utassertnear(d.editor->lastBounds.x, textX + 7.f);

    int two = (int)(strstr(text, "two") - text);
    int four = (int)(strstr(text, "four") - text);
    int n = (int)strlen(text);
    Rgba red = Rgba8(255, 0, 0, 255);
    GutterDecoration marksIn[3] = {
        GutterDecoration::New({two, four}).WithColor(red),
        GutterDecoration::New({four, four}),
        GutterDecoration::New({n, n}),
    };
    collection.Set(marksIn, 3);
    DecorationRows rows[3];
    const GutterDecoration* found[3] = {};
    utassert(InputGutterDecorations(d.editor, {0, n + 1}, found, 3) == 3);
    for (int i = 0; i < 3; i++) {
        rows[i] = InputDecorationRows(d.editor, found[i]->range);
    }
    utassert(!rows[0].boundary && !rows[0].foldedStart && rows[0].start == 1 &&
             rows[0].end == 3);
    utassert(rows[1].boundary && rows[1].start == 3);
    utassert(rows[2].boundary && rows[2].start == 4);

    float lineH = d.editor->lastLineH > 0.f ? d.editor->lastLineH : 20.f;
    GutterMark laid[3];
    utassert(InputLayoutGutterMarks(d.editor, 0, 0, lineH, 0, -1, laid, 3) ==
             3);
    utassertnear(laid[0].y, lineH);
    utassertnear(laid[0].h, lineH * 2.f);
    utassertnear(laid[0].w, 3.f);
    utassert(!laid[0].pill && RgbaEq(laid[0].color, red));
    utassert(laid[1].pill && laid[2].pill);
    utassertnear(laid[1].y + laid[1].h * 0.5f, lineH * 3.f);
    utassertnear(laid[2].y + laid[2].h * 0.5f, lineH * 4.f);

    collection.Dispose();
    TestDraw(d.win);
    utassert(InputGutterStripWidth(d.editor) == 0.f);
    utassertnear(d.editor->lastBounds.x, textX);
    TestAppFree(d.app);
}

struct InlineCompletionRoot {
    InputState input;
    El* rendered = nullptr;

    static El* Render(InlineCompletionRoot* self, Ctx* cx) {
        self->rendered = InputStateFrame(cx, &self->input);
        return self->rendered;
    }
};

static El* FindInlineCompletionSuffix(El* el, Str text) {
    for (El* child = el->first; child; child = child->next) {
        if (child->kind == ElKind::Text && StrEq(child->text, text)) return el;
        if (El* suffix = FindInlineCompletionSuffix(child, text)) return suffix;
    }
    return nullptr;
}

// element.rs paints the suffix at the current caret's right edge, with a
// background wide enough to cover the original text below it.
static void InlineCompletionSuffixFollowsTheCurrentWrappedCaret() {
    App* app = TestAppNew();
    auto root = EntityNew<InlineCompletionRoot>(app);
    auto* view = root.Get(app);
    InputState* s = &view->input;
    MakeCodeEditor(s);
    s->softWrap = true;
    Str text = StrL(
        "alpha beta gamma delta epsilon zeta eta theta iota kappa "
        "lambda mu nu xi omicron pi rho sigma tau upsilon");
    InputSetValue(s, text);
    Window* win = TestWindowOpen(app, root, 240, 140);
    InputFocus(s, app, win);
    TestDraw(win);

    InputPaintedVisualRow rows[8];
    int count = InputLastVisualRows(s, win, rows, dimofi(rows));
    utassert(count > 1 && rows[1].lineStart == 0);
    if (count > 1) {
        int boundary = rows[1].start;
        Str preview = StrL(" completion");
        for (bool endOfLine : {false, true}) {
            InputMoveToWithAffinity(s, app, win, boundary, endOfLine);
            s->inlineCompletion.text = preview;
            s->inlineCompletion.at = boundary;
            s->inlineCompletion.asked = true;
            s->caretWinX = -1000.f;
            TestDraw(win);

            El* suffix = FindInlineCompletionSuffix(view->rendered, preview);
            utassert(suffix && suffix->first);
            if (!suffix || !suffix->first) continue;
            Point caret = {};
            utassert(InputLastCaretPoint(s, win, boundary, &caret));
            utassertnear(suffix->x + suffix->paintDx,
                         caret.x + base::PlatCaretWidth());
            utassertnear(suffix->y + suffix->paintDy, rows[endOfLine ? 0 : 1]
                                                          .text.y);
            utassert(suffix->style.bg.color.a > 0);
            TextLayout* layout = ElTextLayout(&win->paint, suffix->first);
            utassert(layout);
            if (layout) {
                utassertnear(suffix->w, TextLayoutSize(layout).w + 4.f);
                TextLayoutRelease(layout);
            }
        }
    }
    TestAppFree(app);
}

// element.rs lays out completion rows before subsequent document decorations.
static void InlineCompletionMovesDocumentRowsAndGutterMarks() {
    DecorationEditor d = DecorationEditorOpen("alpha\nnext\nend", false);
    InputState* s = d.editor;
    GutterDecoration mark = GutterDecoration::New({6, 10});
    InputCreateGutterDecorationsCollection(s, &mark, 1);
    InputFocus(s, d.app, d.win);
    InputMoveTo(s, d.app, d.win, 5);
    TestDraw(d.win);

    Bounds before;
    utassert(InputRangeToBounds(s, d.win, {6, 7}, &before));
    float lineH = s->lastLineH;
    GutterMark gutterBefore;
    utassert(InputLayoutGutterMarks(s, 0, 0, lineH, 0, -1, &gutterBefore, 1) ==
             1);
    int rows = InputDisplayRowCount(InputDisplayMap(s));
    Bounds first, last;
    utassert(InputRangeToBounds(s, d.win, {0, 3}, &first));
    utassert(InputRangeToBounds(s, d.win, {11, 14}, &last));
    s->inlineCompletion.text = StrL(" preview\none\n");
    s->inlineCompletion.at = 5;
    s->inlineCompletion.asked = true;
    TestDraw(d.win);

    Bounds after;
    utassert(InputRangeToBounds(s, d.win, {6, 7}, &after));
    utassertnear(after.y, before.y + 2 * lineH);
    // Selections, search matches and range decorations are drawn on the same
    // rows as the text.
    Bounds below;
    utassert(InputRangeToBounds(s, d.win, {0, 3}, &below));
    utassertnear(below.y, first.y);
    utassert(InputRangeToBounds(s, d.win, {11, 14}, &below));
    utassertnear(below.y, last.y + 2 * lineH);
    utassert(InputDisplayRowCount(InputDisplayMap(s)) == rows);
    Point ghost = {before.x, before.y + lineH / 2};
    InputHit hit;
    utassert(InputHitTest(s, d.win, ghost, &hit));
    utassert(hit.area == InputHitArea::Text && !hit.spacer && hit.row == 0 &&
             hit.offset == 0);
    utassert(InputHitTest(s, d.win, {s->gutterBox.CenterX(), ghost.y}, &hit));
    utassert(hit.area == InputHitArea::Gutter && !hit.spacer && hit.row == -1);
    utassert(InputHitTest(s, d.win, {after.x, after.y + lineH / 2}, &hit));
    utassert(hit.area == InputHitArea::Text && hit.row == 1 && hit.offset == 6);
    utassert(!InputHitTest(s, d.win, {-1, -1}, &hit));
    GutterMark gutterAfter;
    utassert(InputLayoutGutterMarks(s, 0, 0, lineH, 0, -1, &gutterAfter, 1) ==
             1);
    utassertnear(gutterAfter.y, gutterBefore.y + 2 * lineH);

    InputClearInlineCompletion(s);
    TestDraw(d.win);
    utassert(InputRangeToBounds(s, d.win, {6, 7}, &after));
    utassertnear(after.y, before.y);
    TestAppFree(d.app);

    DecorationEditor empty = DecorationEditorOpen("", false);
    s = empty.editor;
    s->scrollBeyondLastLine = 0;
    InputFocus(s, empty.app, empty.win);
    TestDraw(empty.win);
    float emptyHeight = (float)s->contentH;
    s->inlineCompletion.text = StrL("\n\nnext");
    s->inlineCompletion.at = 0;
    s->inlineCompletion.asked = true;
    TestDraw(empty.win);
    utassert(s->inlineCompletion.layoutRows == 2);
    utassertnear((float)s->contentH, emptyHeight + 2 * s->lastLineH);
    InputClearInlineCompletion(s);
    TestDraw(empty.win);
    utassertnear((float)s->contentH, emptyHeight);
    TestAppFree(empty.app);
}

// element.rs gutter_decorations_starting_in_a_fold_mark_its_row_and_the_rest.
static void GutterDecorationsStartingInAFoldMarkItsRowAndTheRest() {
    const char* text = "top\nhidden one\nhidden two\nend\nlast";
    InputState* s = DecorationDoc(text);
    s->mode.kind = LayoutModeKind::CodeEditor;
    s->mode.folding = true;
    int hiddenStart = 4;
    int endAt = (int)(strstr(text, "end") - text);
    int lastAt = (int)(strstr(text, "last") - text);
    int boundary = (int)(strstr(text, "hidden two") - text);
    int n = (int)strlen(text);
    FoldRange fold = {0, 3};
    InputSetFoldCandidates(s, &fold, 1);
    FoldMapSetFolded(&s->folds, 0, true);
    Rgba red = Rgba8(255, 0, 0, 255);
    Rgba blue = Rgba8(0, 0, 255, 255);
    GutterDecoration in[4] = {
        GutterDecoration::New({hiddenStart, endAt})
            .WithColor(red)
            .WithFoldedColor(blue),
        GutterDecoration::New({hiddenStart, lastAt})
            .WithColor(red)
            .WithFoldedColor(blue),
        GutterDecoration::New({boundary, boundary}),
        GutterDecoration::New({0, n}),
    };
    GutterDecorationCollection c =
        InputCreateGutterDecorationsCollection(s, in, 4);
    const GutterDecoration* found[4] = {};
    utassert(InputGutterDecorations(s, {0, n + 1}, found, 4) == 4);
    DecorationRows rows[4];
    for (int i = 0; i < 4; i++) {
        rows[i] = InputDecorationRows(s, found[i]->range);
    }
    utassert(rows[0].foldedStart && rows[0].start == 0 && rows[0].end == 1);
    utassert(rows[1].foldedStart && rows[1].start == 0 && rows[1].end == 2);
    utassert(rows[2].foldedStart && rows[2].start == 0 && rows[2].end == 1);
    utassert(!rows[3].foldedStart && rows[3].start == 0 && rows[3].end == 3);

    float lineH = 18.f;
    float originY = 7.f;
    GutterMark marks[8];
    int nMarks =
        InputLayoutGutterMarks(s, 3.f, originY, lineH, 0, -1, marks, 8);
    utassert(nMarks >= 3);
    utassert(RgbaEq(marks[0].color, blue));
    utassert(RgbaEq(marks[1].color, blue));
    utassert(RgbaEq(marks[2].color, red));
    utassertnear(marks[0].h, lineH);
    utassertnear(marks[2].y, originY + lineH);
    utassertnear(marks[2].h, lineH);
    delete s;
}

// element.rs gutter_decorations_only_lay_out_the_visible_rows.
static void GutterDecorationsOnlyLayOutTheVisibleRows() {
    Arena* a = ArenaNew();
    Str text = RepeatedText(a, "x\n", 100);
    InputState* s = new InputState();
    s->kind = InputKind::Editor;
    s->softWrap = false;
    InputSetValue(s, text);
    GutterDecoration in[101];
    for (int n = 0; n < 100; n++) {
        in[n] = GutterDecoration::New({2 * n, 2 * (n + 1)});
    }
    in[100] = GutterDecoration::New({80, 80});
    GutterDecorationCollection c =
        InputCreateGutterDecorationsCollection(s, in, 101);
    Selection span = InputVisibleDecorationSpan(s, {40, 47});
    utassert(span.start == 80);
    const GutterDecoration* found[32] = {};
    Selection query = {span.start, span.end + 1};
    int nFound = InputGutterDecorations(s, query, found, 32);
    utassert(nFound < 20);
    utassert(nFound == InputGutterDecorations(s, query, nullptr, 0));
    bool sawBoundary = false;
    for (int i = 0; i < nFound; i++) {
        utassert(found[i]->range.start >= 78);
        if (found[i]->range.start == 80 && found[i]->range.end == 80) {
            sawBoundary = true;
        }
    }
    utassert(sawBoundary);
    float lineH = 20.f;
    float viewTop = lineH * 40.f;
    float viewBottom = viewTop + 140.f;
    GutterMark marks[32];
    int nMarks =
        InputLayoutGutterMarks(s, 0, 0, lineH, viewTop, viewBottom, marks, 32);
    utassert(nMarks > 0 && nMarks <= nFound);
    for (int i = 0; i < nMarks; i++) {
        utassert(marks[i].y + marks[i].h >= viewTop);
        utassert(marks[i].y <= viewBottom);
    }
    delete s;
    ArenaDelete(a);
}

// element.rs overview_ruler_marks_follow_the_content_height_and_merge.
static void OverviewRulerMarksFollowTheContentHeightAndMerge() {
    Arena* a = ArenaNew();
    StrBuilder sb(a);
    for (int i = 0; i < 99; i++) {
        sb.Append(StrL("x\n"));
    }
    sb.Append(StrL("x"));
    InputState* s = new InputState();
    s->kind = InputKind::Editor;
    s->softWrap = false;
    InputSetValue(s, sb.TakeStr());
    auto line = [](int n) { return n * 2; };
    Rgba green = Rgba8(0, 180, 0, 255);
    Rgba red = Rgba8(220, 0, 0, 255);
    Rgba blue = Rgba8(0, 0, 220, 255);
    OverviewRulerDecoration in[4] = {
        OverviewRulerDecoration::New({line(0), line(50)})
            .WithLane(OverviewRulerLane::Left)
            .WithColor(green),
        OverviewRulerDecoration::New({line(80), line(80)})
            .WithLane(OverviewRulerLane::Left)
            .WithColor(red),
        OverviewRulerDecoration::New({line(50), line(60)})
            .WithLane(OverviewRulerLane::Left)
            .WithColor(green),
        OverviewRulerDecoration::New({line(10), line(11)}).WithColor(blue),
    };
    OverviewRulerDecorationCollection c =
        InputCreateOverviewRulerDecorationsCollection(s, in, 4);
    float trackX = 400.f;
    float trackY = 10.f;
    float trackW = 16.f;
    float trackH = 100.f;
    float contentH = 2000.f;
    float pad = 8.f;
    float lineH = 20.f;
    auto yAt = [&](int row) {
        return trackY + (pad + lineH * (float)row) * (trackH / contentH);
    };
    OverviewRulerMark marks[4];
    int n = InputLayoutOverviewRuler(s, trackX, trackY, trackW, trackH,
                                     contentH, pad, lineH, marks, 4);
    utassert(n == 3);
    float third = trackW / 3.f;
    utassert(marks[0].lane == OverviewRulerLane::Left);
    utassert(RgbaEq(marks[0].color, green));
    utassertnear(marks[0].x, trackX);
    utassertnear(marks[0].w, third);
    utassertnear(marks[0].y, yAt(0));
    utassertnear(marks[0].h, yAt(60) - yAt(0));
    utassert(marks[1].lane == OverviewRulerLane::Left);
    utassert(RgbaEq(marks[1].color, red));
    utassertnear(marks[1].h, 6.f);
    utassertnear(marks[1].y + marks[1].h * 0.5f, yAt(80));
    utassert(marks[2].lane == OverviewRulerLane::Center);
    utassertnear(marks[2].x, trackX + third);
    utassertnear(marks[2].h, 6.f);

    float wide = 21.f;
    OverviewRulerMark wideMarks[4];
    utassert(InputLayoutOverviewRuler(s, trackX, trackY, wide, trackH, contentH,
                                      pad, lineH, wideMarks, 4) == 3);
    utassertnear(wideMarks[0].x, trackX);
    utassertnear(wideMarks[0].w, 7.f);
    delete s;
    ArenaDelete(a);
}

// element.rs overview_ruler_marks_follow_edits_folds_and_new_decorations.
static void OverviewRulerMarksFollowEditsFoldsAndNewDecorations() {
    Arena* a = ArenaNew();
    StrBuilder sb(a);
    for (int i = 0; i < 99; i++) {
        sb.Append(StrL("x\n"));
    }
    sb.Append(StrL("x"));
    InputState* s = new InputState();
    s->kind = InputKind::Editor;
    s->softWrap = false;
    s->mode.kind = LayoutModeKind::CodeEditor;
    s->mode.folding = true;
    InputSetValue(s, sb.TakeStr());
    OverviewRulerDecoration first = OverviewRulerDecoration::New({100, 102});
    OverviewRulerDecorationCollection ruler =
        InputCreateOverviewRulerDecorationsCollection(s, &first, 1);
    float trackH = 100.f;
    float contentH = 4000.f;
    float lineH = 20.f;
    OverviewRulerMark mark;
    auto top = [&]() {
        utassert(InputLayoutOverviewRuler(s, 0, 0, 16.f, trackH, contentH, 0,
                                          lineH, &mark, 1) == 1);
        return mark.y;
    };
    float start = top();
    utassertnear(top(), start);
    char inserted[21];
    for (int i = 0; i < 10; i++) {
        inserted[i * 2] = 'y';
        inserted[i * 2 + 1] = '\n';
    }
    inserted[20] = 0;
    Selection at = {0, 0};
    InputReplaceTextInRange(s, nullptr, nullptr, &at, Str(inserted));
    float edited = top();
    utassert(edited > start);
    FoldRange fold = {0, 30};
    InputSetFoldCandidates(s, &fold, 1);
    FoldMapSetFolded(&s->folds, 0, true);
    float folded = top();
    utassert(folded < edited);
    OverviewRulerDecoration moved = OverviewRulerDecoration::New({180, 182});
    ruler.Set(&moved, 1);
    utassert(top() > folded);
    delete s;
    ArenaDelete(a);
}

// element.rs a_folded_line_shows_its_placeholder_right_after_the_text_and_
// unfolds_on_click. The 20×10 placeholder is centered on the row; a press
// 6px above its middle is still the text, and a press 10px past the shaped
// text unfolds the line.
struct FoldPlaceholderDrawn {
    int lines[8] = {};
    int n = 0;
};

static El* RenderFoldPlaceholder(void* data, Ctx* cx, int line) {
    FoldPlaceholderDrawn* drawn = (FoldPlaceholderDrawn*)data;
    if (drawn && drawn->n < 8) {
        drawn->lines[drawn->n++] = line;
    }
    return Div(cx->a)->W(20)->H(10);
}

static void AFoldedLineShowsItsPlaceholderRightAfterTheTextAndUnfoldsOnClick() {
    DecorationEditor d = DecorationEditorOpen("top {\nhidden\n}\nlast", false);
    FoldPlaceholderDrawn drawn;
    FoldPlaceholderRenderer renderer = {};
    renderer.data = &drawn;
    renderer.render = &RenderFoldPlaceholder;
    InputSetFoldPlaceholderRenderer(d.editor, renderer);
    FoldRange fold = {0, 3};
    InputSetFoldCandidates(d.editor, &fold, 1);
    TestDraw(d.win);
    utassert(drawn.n == 0);

    FoldMapSetFolded(&d.editor->folds, 0, true);
    AppInvalidate(d.win);
    TestDraw(d.win);
    utassert(drawn.n == 1 && drawn.lines[0] == 0);

    InputPaintedVisualRow rows[8];
    int nRows = InputLastVisualRows(d.editor, d.win, rows, 8);
    utassert(nRows >= 1);
    float lineH = d.editor->lastLineH;
    Point at = {rows[0].text.x + rows[0].width + 10.f,
                rows[0].text.y + lineH * 0.5f};
    Point above = {at.x, at.y - 6.f};
    TestSimulateMouseDown(d.win, above);
    utassert(FoldMapIsFolded(&d.editor->folds, 0));
    TestSimulateMouseDown(d.win, at);
    utassert(!FoldMapIsFolded(&d.editor->folds, 0));
    TestAppFree(d.app);
}

// completions.rs checks both context menus when the debounce expires.
static void CodeActionMenuBlocksInlineCompletionAtTheDeadline() {
    InputView view = InputViewBuildEditor(nullptr);
    InputState* s = view.input;
    s->inlineCompletionProvider = &TestInlineCompletion;
    gInlineCalls = 0;
    InputFocus(s, view.app, view.win);

    CodeActionItem action;
    action.title = StrL("Fix issue");
    Type(s, "first");
    s->inlineCompletion.dueAt = TimeNow() + 60.0;
    InputPresentCodeActions(s, &action, 1);
    TestDraw(view.win);
    utassert(gInlineCalls == 0 && !s->inlineCompletion.asked);
    InputDismissCodeActions(s);
    s->inlineCompletion.dueAt = 0.0;
    TestDraw(view.win);
    utassert(gInlineCalls == 1 && InputHasInlineCompletion(s));

    Type(s, " second");
    InputPresentCodeActions(s, &action, 1);
    s->inlineCompletion.dueAt = 0.0;
    TestDraw(view.win);
    utassert(gInlineCalls == 1 && !InputHasInlineCompletion(s));
    TestAppFree(view.app);
}

static void RunElementWindowTests() {
    GutterCollectionsKeepEmptyRangesAsLineBoundaries();
    GutterQueriesFindBoundariesInsideTheSpan();
    GutterQueryKeepsIndexOrderAfterInsertingAtMixedRanges();
    DefaultDecorationCollectionsAddressNoEditor();
    GutterDecorationsReserveAStripAndMarkLinesAndBoundaries();
    InlineCompletionSuffixFollowsTheCurrentWrappedCaret();
    InlineCompletionMovesDocumentRowsAndGutterMarks();
    CodeActionMenuBlocksInlineCompletionAtTheDeadline();
    EditorTextOriginOffsetFollowsTheLaidOutGutter();
    LineDecorationCollectionsRoundTripInCreationOrder();
    EditorLineBackgroundsCoverTheVisibleRows();
    APresentationalEditorCapturesNoAccessibilityRuns();
    EditorTextIsClippedToItsSideOfTheGutter();
    EditorRightGutterKeepsTheTextAndHitGeometryOnItsOwnSide();
    EditorDisplayMapVersionFollowsWrappingFoldingAndEdits();
    GutterColumnOrderNormalizesAndMirrorsTheLanes();
    AWidthChangeWrapsTheVisibleLinesFirst();
    RevealingAFarOffsetWhileLinesWaitToWrapLandsOnIt();
    TheTextAtTheTopStaysWhileTheLinesAboveAreWrapped();
    TheCaretMovesThroughLinesNotWrappedYet();
    AFontSizeChangeWrapsTheVisibleLinesFirst();
    TheTextAtTheTopStaysWhenTheFontSizeChanges();
    AFontSizeChangeLeavesFoldedLinesToLaterFrames();
    ACaretOnScreenStaysThereWhenTheFontGrows();
    EditorSpacersProjectAboveAndBelowTheText();
    GutterDecorationsStartingInAFoldMarkItsRowAndTheRest();
    GutterDecorationsOnlyLayOutTheVisibleRows();
    OverviewRulerMarksFollowTheContentHeightAndMerge();
    OverviewRulerMarksFollowEditsFoldsAndNewDecorations();
    TheInsetsFollowTheSize();
    HorizontalScrollExtentExcludesPlaceholder();
    HorizontalScrollClampsInTheFrameThatShortensTheLine();
    HorizontalScrollExtentCoversTheWidestLaidOutLine();
    EmptyEditorShowsItsFirstLine();
    EditorLineNumberGutterResizesWithDocumentLines();
    DisplayRowOffsetsRespectWrapAffinity();
    ScrollToFoldedDocumentEndKeepsLastLineVisible();
    InitialFoldsWaitForTheirCandidates();
    AFoldedLineShowsItsPlaceholderRightAfterTheTextAndUnfoldsOnClick();
    GeometricDecorationsClipScrolledViewportAndCullOffscreenRanges();
    GeometricDecorationsUseShapedWrapBoundariesAndNewlineCells();
    SoftWrapFollowsTheColumnInTheFrameItIsLaidOut();
    GeometricDecorationsIncludeCrlfBoundaries();
    GeometricDecorationsProjectFoldsWithoutChangingTrackedRanges();
    EditorDecorationChangesInvalidateTheRenderedOwner();
    EditorGutterIconLaneFollowsTheLineHeight();
}

// ─── touch.rs window tests ────────────────────────────────────────────────
//
// input/base/touch.rs mod tests: a long press, a double tap and the handles,
// on an input opened in a window. The long press is the platform's
// LongPressEvent, dispatched the way a host's touch recognizer delivers it.

// The themed field, for what input.rs draws over a touch selection.
struct ThemedTouchRoot {
    InputState input;

    static El* Render(ThemedTouchRoot* self, Ctx* cx) {
        return Div(cx->a)
            ->Pad(20)
            ->Child(component::Input::New(cx, StrL("field"), &self->input)
                        ->W(300)
                        ->IntoEl());
    }
};

// Whether the last frame has an accessible element labelled `want` -- a
// button of the edit menu.
static bool PaintedTextIs(Window* win, const char* want) {
    for (int i = 0; i < len(win->accessibility); i++) {
        if (base::StrEq(win->accessibility[i].info.label, Str(want))) {
            return true;
        }
    }
    return false;
}

// input.rs render_touch_selection: a field's touch selection shows its
// handles and an edit menu of what the field can do, and a handle dragged
// moves its end of the selection.
static void ThemedInputDrawsTouchHandlesAndEditMenu() {
    App* app = TestAppNew();
    Entity<ThemedTouchRoot> root = EntityNew<ThemedTouchRoot>(app);
    InputState* input = &root.Get(app)->input;
    InputSetValue(input, StrL("alpha beta gamma"));
    Window* win = TestWindowOpen(app, root, 400, 200);
    TestDraw(win);
    Point beta = {};
    utassert(InputLastCaretPoint(input, win, 7, &beta));
    beta.y += input->lastLineH * 0.5f;
    for (TouchPhase phase : {TouchPhase::Started, TouchPhase::Ended}) {
        PlatformInput in = InputLongPress(phase, beta, beta);
        WindowDispatchInput(win, &in);
        TestFlushEffects(app);
        TestRunUntilParked(app);
        TestDraw(win);
    }
    utassert(base::StrEq(InputSelectedValue(input), "beta"));
    TouchSelectionSnapshot snap = {};
    utassert(InputTouchSelection(input, win, &snap) && snap.menuOpen);

    // The menu offers what an editable field with a selection can do.
    utassert(PaintedTextIs(win, "Cut"));
    utassert(PaintedTextIs(win, "Copy"));
    utassert(PaintedTextIs(win, "Paste"));
    utassert(PaintedTextIs(win, "Select All"));

    // Dragging the end handle to the end of the text takes the selection
    // with it.
    Bounds knob = TouchHandle::HitBounds(SelectionEdge::End,
                                         snap.Edge(SelectionEdge::End));
    Point grab = {knob.CenterX(), knob.CenterY()};
    Point end = {};
    utassert(InputLastCaretPoint(input, win, 16, &end));
    end.y += input->lastLineH * 0.5f;
    TestSimulateMouseDown(win, grab);
    TestSimulateMouseMove(win, {end.x + (grab.x - snap.end.x), grab.y}, true);
    TestSimulateMouseUp(win, {end.x + (grab.x - snap.end.x), grab.y});
    TestRunUntilParked(app);
    utassert(base::StrEq(InputSelectedValue(input), "beta gamma"));
    TestAppFree(app);
}

// input.rs native_touch_selection_leaves_the_handles_and_menu_to_the_platform.
static void NativeTouchSelectionLeavesTheHandlesAndMenuToThePlatform() {
    App* app = TestAppNew();
    Entity<ThemedTouchRoot> root = EntityNew<ThemedTouchRoot>(app);
    InputState* input = &root.Get(app)->input;
    InputSetValue(input, StrL("quick select value"));
    Window* win = TestWindowOpen(app, root, 400, 200);
    TestDraw(win);
    Point at = {};
    utassert(InputLastCaretPoint(input, win, 8, &at));
    at.y += input->lastLineH * 0.5f;
    for (TouchPhase phase : {TouchPhase::Started, TouchPhase::Ended}) {
        PlatformInput in = InputLongPress(phase, at, at);
        WindowDispatchInput(win, &in);
        TestFlushEffects(app);
        TestRunUntilParked(app);
        TestDraw(win);
    }
    utassert(InputTouchSelection(input, win, nullptr));
    utassert(PaintedTextIs(win, "Cut"));

    component::SetNativeTouchSelection(app, true);
    TestDraw(win);
    utassert(InputTouchSelection(input, win, nullptr));
    utassert(!PaintedTextIs(win, "Cut"));

    component::SetNativeTouchSelection(app, false);
    TestDraw(win);
    utassert(PaintedTextIs(win, "Cut"));
    TestAppFree(app);
}

// input.rs input_text_takes_the_theme_foreground_without_root. An input
// placed straight in a window, with no Root to set the text color, and a
// prefix that records the color the frame hands down to its addons.
struct BareInput {
    InputState state;
    Rgba color = {};
    bool saw = false;
    bool hasTextColor = false;
    Rgba textColor = {};

    static void OnPrepare(PaintCtx*, El*, Rgba inherited, void* user) {
        BareInput* self = (BareInput*)user;
        self->color = inherited;
        self->saw = true;
    }

    static El* Render(BareInput* self, Ctx* cx) {
        El* probe = Div(cx->a)->W(8)->H(8);
        ElLifecycle* life = ArenaNew<ElLifecycle>(cx->a);
        life->prepareStyle = &BareInput::OnPrepare;
        life->user = self;
        probe->lifecycle = life;
        component::Input* input =
            component::Input::New(cx, StrL("bare"), &self->state)
                ->Prefix(probe);
        if (self->hasTextColor) {
            input->TextColor(self->textColor);
        }
        return input->IntoEl();
    }
};

static void InputTextTakesTheThemeForegroundWithoutRoot() {
    App* app = TestAppNew();
    component::Init(app);
    Rgba foreground = {};
    {
        ThemeUpdateScope scope;
        Theme* theme = ThemeBeginUpdate(app, false, &scope);
        theme->foreground = Rgb(255, 255, 255);
        foreground = theme->foreground;
        ThemeEndUpdate(&scope);
    }
    Rgba red = Rgb(255, 0, 0);
    for (int pass = 0; pass < 2; pass++) {
        Entity<BareInput> view = EntityNew<BareInput>(app);
        BareInput* v = view.Get(app);
        v->hasTextColor = pass == 1;
        v->textColor = red;
        Window* win = TestWindowOpen(app, view, 400, 100);
        TestRunUntilParked(app);
        TestDraw(win);
        utassert(v->saw);
        utassert(RgbaEq(v->color, pass == 1 ? red : foreground));
    }
    TestAppFree(app);
}

struct PaddingClickInput {
    InputState input;
    FocusHandle prefixFocus;
    Bounds field = {};
    Bounds prefix = {};
    Bounds suffix = {};
    bool disabled = false;
    int suffixClicks = 0;

    static void OnSuffixClick(PaddingClickInput* self, Ctx*,
                              const ClickEvent*) {
        self->suffixClicks++;
    }

    static El* Render(PaddingClickInput* self, Ctx* cx) {
        El* prefix = Div(cx->a)
                         ->PathClick(StrL("prefix-addon"))
                         ->TrackFocus(self->prefixFocus)
                         ->FocusOnPress()
                         ->W(20)
                         ->H(20)
                         ->BoundsOut(&self->prefix);
        El* suffix =
            component::Button::New(cx, StrL("suffix-addon"))
                ->Label(StrL("Go"))
                ->Icon(IconName::Search)
                ->WithSize(UiSize::XSmall)
                ->OnClick(Listen(cx, &PaddingClickInput::OnSuffixClick))
                ->IntoEl()
                ->BoundsOut(&self->suffix);
        El* input =
            component::Input::New(cx, StrL("padded-input"), &self->input)
                ->Disabled(self->disabled)
                ->Prefix(prefix)
                ->Suffix(suffix)
                ->IntoEl()
                ->PadX(24)
                ->BoundsOut(&self->field);
        return Div(cx->a)->FlexCol()->W(320)->Pad(16)->Child(input);
    }
};

// crates/component/src/input/input.rs:
// clicking_input_padding_focuses_text_state_without_blocking_addons.
static void ClickingInputPaddingFocusesTextStateWithoutBlockingAddons() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<PaddingClickInput>(app);
    auto* view = entity.Get(app);
    view->prefixFocus = FocusHandleNew(app);
    InputSetValue(&view->input, StrL("abcd"));
    Window* win = TestWindowOpen(app, entity, 400, 100, 1);
    TestDraw(win);
    InputMoveTo(&view->input, app, win, 2);

    Point padding = {view->field.x + 4, view->field.CenterY()};
    utassert(padding.x < view->prefix.x);
    TestSimulateClick(win, padding);
    TestDraw(win);
    utassert(FocusHandleIsFocused(win, view->input.focus));
    utassert(InputCursor(&view->input) == 2);
    TestSimulateInput(win, StrL("X"));
    utassert(StrEq(InputValue(&view->input), StrL("abXcd")));

    TestSimulateClick(win, {view->prefix.CenterX(), view->prefix.CenterY()});
    TestDraw(win);
    utassert(FocusHandleIsFocused(win, view->prefixFocus));
    utassert(!FocusHandleIsFocused(win, view->input.focus));

    TestSimulateClick(win, {view->suffix.CenterX(), view->suffix.CenterY()});
    TestDraw(win);
    utassert(view->suffixClicks == 1);
    utassert(InputCursor(&view->input) == 3);

    Point text = {view->input.lastBounds.x + 1, view->field.CenterY()};
    TestSimulateClick(win, text);
    TestDraw(win);
    utassert(FocusHandleIsFocused(win, view->input.focus));
    utassert(InputCursor(&view->input) == 0);

    view->disabled = true;
    WindowSetFocusId(win, 0);
    TestDraw(win);
    TestSimulateClick(win, padding);
    utassert(!FocusHandleIsFocused(win, view->input.focus));
    TestSimulateClick(win, text);
    utassert(!FocusHandleIsFocused(win, view->input.focus));
    TestAppFree(app);
}

// touch.rs open_input: a single-line input holding `value`, painted.
static InputView OpenTouchInput(const char* value) {
    InputView view = InputViewBuild();
    InputSetValue(view.input, Str(value));
    AppInvalidate(view.win);
    TestFlushEffects(view.app);
    TestRunUntilParked(view.app);
    TestDraw(view.win);
    return view;
}

// touch.rs long_press: one phase of the gesture, and the frame after it.
static void TouchLongPress(const InputView& view, TouchPhase phase, Point start,
                           Point at) {
    PlatformInput in = InputLongPress(phase, start, at);
    WindowDispatchInput(view.win, &in);
    TestFlushEffects(view.app);
    TestRunUntilParked(view.app);
    TestDraw(view.win);
}

// touch.rs caret_at: the window position of the caret before `offset`, half
// a line down its row.
static Point TouchCaretAt(const InputView& view, int offset) {
    Point at = {};
    utassert(InputLastCaretPoint(view.input, view.win, offset, &at));
    at.y += view.input->lastLineH * 0.5f;
    return at;
}

static bool TouchSelectedIs(const InputView& view, const char* want) {
    return base::StrEq(InputSelectedValue(view.input), want);
}

static bool TouchSnapshot(const InputView& view, TouchSelectionSnapshot* out) {
    return InputTouchSelection(view.input, view.win, out);
}

// touch.rs long_press_selects_word_then_release_opens_menu
static void LongPressSelectsWordThenReleaseOpensMenu() {
    InputView view = OpenTouchInput("quick select value");
    Point start = TouchCaretAt(view, 8);
    TouchLongPress(view, TouchPhase::Started, start, start);
    TouchSelectionSnapshot snapshot;
    utassert(TouchSelectedIs(view, "select"));
    utassert(!InputIsEditMenuOpen(view.input));
    // "touch selection is live"
    utassert(TouchSnapshot(view, &snapshot));
    utassert(!snapshot.IsEmpty());
    utassert(!snapshot.menuOpen);

    Point end = TouchCaretAt(view, 18);
    TouchLongPress(view, TouchPhase::Moved, start, end);
    utassert(TouchSelectedIs(view, "select value"));

    TouchLongPress(view, TouchPhase::Ended, start, end);
    utassert(TouchSelectedIs(view, "select value"));
    utassert(InputIsEditMenuOpen(view.input));
    utassert(TouchSnapshot(view, &snapshot));
    utassert(snapshot.menuOpen);
    utassert(snapshot.start.x < snapshot.end.x);
    InputViewFree(&view);
}

// touch.rs double_tap_selects_word_with_handles_and_menu
static void DoubleTapSelectsWordWithHandlesAndMenu() {
    InputView view = OpenTouchInput("quick select value");
    Point at = TouchCaretAt(view, 8);
    // A tap arrives as mouse events; the touch that began it is what tells
    // the input they came from a finger.
    BaseNoteTouch(view.app);
    for (int clickCount = 1; clickCount <= 2; clickCount++) {
        PlatformInput down = InputMouseDown(MouseButton::Left, at.x, at.y, {},
                                            clickCount, false);
        WindowDispatchInput(view.win, &down);
        TestFlushEffects(view.app);
        PlatformInput up =
            InputMouseUp(MouseButton::Left, at.x, at.y, {}, clickCount);
        WindowDispatchInput(view.win, &up);
        TestFlushEffects(view.app);
    }
    TestDraw(view.win);
    utassert(TouchSelectedIs(view, "select"));
    TouchSelectionSnapshot snapshot;
    // "a double tap is a touch selection"
    utassert(TouchSnapshot(view, &snapshot));
    utassert(snapshot.menuOpen);
    InputViewFree(&view);
}

// touch.rs long_press_on_empty_input_places_caret_with_menu
static void LongPressOnEmptyInputPlacesCaretWithMenu() {
    InputView view = OpenTouchInput("");
    Point caret = TouchCaretAt(view, 0);
    TouchLongPress(view, TouchPhase::Started, caret, caret);
    TouchLongPress(view, TouchPhase::Ended, caret, caret);
    utassert(ViewRangeIs(view, 0, 0));
    TouchSelectionSnapshot snapshot;
    // "caret still gets a menu"
    utassert(TouchSnapshot(view, &snapshot));
    utassert(snapshot.IsEmpty());
    utassert(snapshot.menuOpen);
    InputViewFree(&view);
}

// touch.rs dragging_a_handle_moves_that_end_only
static void DraggingAHandleMovesThatEndOnly() {
    InputView view = OpenTouchInput("quick select value");
    Point start = TouchCaretAt(view, 8);
    TouchLongPress(view, TouchPhase::Started, start, start);
    TouchLongPress(view, TouchPhase::Ended, start, start);

    // The finger holds the end knob, which hangs below the line.
    Point endCaret = TouchCaretAt(view, 12);
    Point finger = {endCaret.x, endCaret.y + 20};
    InputBeginEdgeDrag(view.input, view.app, view.win, SelectionEdge::End,
                       finger);
    TouchSelectionSnapshot snapshot;
    utassert(TouchSnapshot(view, &snapshot));
    utassert(snapshot.hasDragging && snapshot.dragging == SelectionEdge::End);
    utassert(!snapshot.menuOpen);

    Point target = TouchCaretAt(view, 18);
    InputUpdateEdgeDrag(view.input, view.app, view.win,
                        {target.x, target.y + 20});
    utassert(TouchSelectedIs(view, "select value"));

    // Pull the start handle past the end: the ends swap, the finger keeps its
    // handle.
    InputEndEdgeDrag(view.input, view.app, view.win);
    utassert(InputIsEditMenuOpen(view.input));
    utassert(TouchSnapshot(view, &snapshot));
    Bounds startCaret = snapshot.start;
    InputBeginEdgeDrag(view.input, view.app, view.win, SelectionEdge::Start,
                       {startCaret.x, startCaret.y});
    target = TouchCaretAt(view, 0);
    InputUpdateEdgeDrag(view.input, view.app, view.win, target);
    utassert(TouchSelectedIs(view, "quick select value"));
    Selection range = {};
    utassert(InputTouchSelectionRange(view.input, &range));
    utassert(range.start == 0 && range.end == 18);
    InputViewFree(&view);
}

// touch.rs dragging_one_handle_past_the_other_swaps_them
static void DraggingOneHandlePastTheOtherSwapsThem() {
    InputView view = OpenTouchInput("quick select value");
    Point start = TouchCaretAt(view, 8);
    TouchLongPress(view, TouchPhase::Started, start, start);
    TouchLongPress(view, TouchPhase::Ended, start, start);
    utassert(TouchSelectedIs(view, "select"));

    // Take the start handle and pull it past the end of "select" to the end
    // of the text: the finger now holds the end handle, and the selection
    // runs from the old end forward.
    Point startCaret = TouchCaretAt(view, 6);
    InputBeginEdgeDrag(view.input, view.app, view.win, SelectionEdge::Start,
                       startCaret);
    Point target = TouchCaretAt(view, 18);
    InputUpdateEdgeDrag(view.input, view.app, view.win, target);
    utassert(TouchSelectedIs(view, " value"));
    TouchSelectionSnapshot snapshot;
    utassert(TouchSnapshot(view, &snapshot));
    utassert(snapshot.hasDragging && snapshot.dragging == SelectionEdge::End);

    // And back across again: it is the start handle once more.
    target = TouchCaretAt(view, 0);
    InputUpdateEdgeDrag(view.input, view.app, view.win, target);
    InputEndEdgeDrag(view.input, view.app, view.win);
    utassert(TouchSelectedIs(view, "quick select"));
    utassert(InputIsEditMenuOpen(view.input));
    InputViewFree(&view);
}

// touch.rs touch_selection_goes_away_when_something_else_moves_the_selection
static void TouchSelectionGoesAwayWhenSomethingElseMovesTheSelection() {
    InputView view = OpenTouchInput("quick select value");
    Point start = TouchCaretAt(view, 2);
    TouchLongPress(view, TouchPhase::Started, start, start);
    TouchLongPress(view, TouchPhase::Ended, start, start);
    utassert(TouchSnapshot(view, nullptr));

    // Select All from the menu keeps it, over the new range.
    InputSelectAllFromEditMenu(view.input, view.app, view.win);
    Flush(view);
    utassert(ViewRangeIs(view, 0, 18));
    utassert(TouchSnapshot(view, nullptr));
    utassert(InputIsEditMenuOpen(view.input));

    // Copy closes the menu but keeps the handles.
    InputCloseEditMenu(view.input, view.app, view.win);
    Flush(view);
    TouchSelectionSnapshot snapshot;
    utassert(TouchSnapshot(view, &snapshot));
    utassert(!snapshot.menuOpen);

    // Typing replaces the selection; nothing is left to hold a handle.
    view.input->silentReplace = true;
    ViewTypeText(view, "x");
    view.input->silentReplace = false;
    Flush(view);
    utassert(!TouchSnapshot(view, nullptr));

    // A press elsewhere drops it too.
    TouchLongPress(view, TouchPhase::Started, start, start);
    TouchLongPress(view, TouchPhase::Ended, start, start);
    utassert(TouchSnapshot(view, nullptr));
    Point elsewhere = TouchCaretAt(view, 0);
    TestSimulateMouseDown(view.win, elsewhere);
    utassert(!TouchSnapshot(view, nullptr));
    InputViewFree(&view);
}

// touch.rs TextareaRoot: short enough that forty lines scroll.
struct TouchTextareaRoot {
    InputState textarea;

    static El* Render(TouchTextareaRoot* self, Ctx* cx) {
        return Div(cx->a)->W(300)->H(80)->Child(
            InputStateFrame(cx, &self->textarea));
    }
};

// touch.rs scrolling_closes_the_menu_and_keeps_the_handles
static void ScrollingClosesTheMenuAndKeepsTheHandles() {
    InputView view;
    view.app = TestAppNew();
    Entity<TouchTextareaRoot> root = EntityNew<TouchTextareaRoot>(view.app);
    view.input = &root.Get(view.app)->textarea;
    view.input->kind = InputKind::Textarea;
    StrBuilder text;
    for (int ix = 0; ix < 40; ix++) {
        if (ix > 0) {
            text.AppendChar('\n');
        }
        text.Append(fmt("line %d", ix));
    }
    Str joined = text.TakeStr();
    InputSetValue(view.input, joined);
    StrFree(joined);
    view.win = TestWindowOpen(view.app, root);
    TestRunUntilParked(view.app);
    TestDraw(view.win);
    Point start = {};
    utassert(InputLastCaretPoint(view.input, view.win, 2, &start));
    start.y += 4;
    TouchLongPress(view, TouchPhase::Started, start, start);
    TouchLongPress(view, TouchPhase::Ended, start, start);
    TouchSelectionSnapshot snapshot;
    utassert(TouchSelectedIs(view, "line"));
    utassert(TouchSnapshot(view, &snapshot) && snapshot.menuOpen);

    Point offset = {0, 8};
    InputUpdateScrollOffset(view.input, view.app, view.win, &offset);
    InputCloseEditMenu(view.input, view.app, view.win);
    Flush(view);
    TestDraw(view.win);
    // "handles follow the text"
    utassert(TouchSnapshot(view, &snapshot));
    utassert(!snapshot.menuOpen);
    utassert(TouchSelectedIs(view, "line"));

    // Scrolled far enough, the selection leaves the viewport: no handle for
    // it, and no menu anchored to nothing.
    offset = {0, 600};
    InputUpdateScrollOffset(view.input, view.app, view.win, &offset);
    Flush(view);
    TestDraw(view.win);
    // "the selection is still the touch one"
    utassert(TouchSnapshot(view, &snapshot));
    utassert(!snapshot.IsEdgeVisible(SelectionEdge::Start));
    utassert(!snapshot.IsEdgeVisible(SelectionEdge::End));
    Bounds bounds = {};
    utassert(!snapshot.BoundsOfVisible(&bounds));
    InputViewFree(&view);
}

static void RunTouchWindowTests() {
    LongPressSelectsWordThenReleaseOpensMenu();
    ThemedInputDrawsTouchHandlesAndEditMenu();
    NativeTouchSelectionLeavesTheHandlesAndMenuToThePlatform();
    InputTextTakesTheThemeForegroundWithoutRoot();
    ClickingInputPaddingFocusesTextStateWithoutBlockingAddons();
    DoubleTapSelectsWordWithHandlesAndMenu();
    LongPressOnEmptyInputPlacesCaretWithMenu();
    DraggingAHandleMovesThatEndOnly();
    DraggingOneHandlePastTheOtherSwapsThem();
    TouchSelectionGoesAwayWhenSomethingElseMovesTheSelection();
    ScrollingClosesTheMenuAndKeepsTheHandles();
}

// state.rs test_set_value_waits_for_the_first_layout.
static void SetValueWaitsForTheFirstLayout() {
    InputView view = InputViewBuild([](InputState* state, App*) {
        InputSetValue(state, StrL("hello"));
        utassert(InputWrapRowCount(InputDisplayMap(state)) == 0);
    });
    utassert(ValueIs(*view.input, "hello"));
    utassert(InputWrapRowCount(InputDisplayMap(view.input)) == 1);
    InputViewFree(&view);
}

// state.rs test_textarea_prewrap_prepares_content_rows_before_layout.
static void TextareaPrewrapPreparesContentRowsBeforeLayout() {
    const char* values[] = {"", "one\ntwo"};
    int expected[] = {1, 2};
    for (int i = 0; i < 2; i++) {
        InputState s;
        s.kind = InputKind::Textarea;
        TextareaSetRows(&s, 12);
        if (values[i][0]) {
            InputSetValue(&s, Str(values[i]));
        }
        utassert(InputWrapRowCount(InputDisplayMap(&s)) == 0);
        InputPrewrap(&s, nullptr, 14, 0, 120);
        utassert(InputWrapRowCount(InputDisplayMap(&s)) == expected[i]);
        utassert(ValueIs(s, values[i]));
    }
}

// state.rs test_textarea_prewrap_respects_soft_wrap_before_layout.
static void TextareaPrewrapRespectsSoftWrapBeforeLayout() {
    const char* text =
        "select id, name, email, phone from users where active\nlimit 10";
    for (int i = 0; i < 2; i++) {
        bool soft = i == 0;
        InputState s;
        s.kind = InputKind::Textarea;
        s.softWrap = soft;
        TextareaSetRows(&s, 1);
        InputSetValue(&s, Str(text));
        InputPrewrap(&s, nullptr, 14, 0, 120);
        int rows = InputWrapRowCount(InputDisplayMap(&s));
        utassert((rows > 2) == soft);
        if (!soft) {
            utassert(rows == 2);
        }
        utassert(ValueIs(s, text));
    }
}

// state.rs test_prewrap_counts_wrapped_rows_before_the_first_paint.
static void PrewrapCountsWrappedRowsBeforeTheFirstPaint() {
    const char* text =
        "select id, name, email, phone from users where active\nlimit 10";
    for (int i = 0; i < 2; i++) {
        bool soft = i == 0;
        InputState s;
        s.kind = InputKind::Editor;
        s.softWrap = soft;
        InputSetValue(&s, Str(text));
        InputPrewrap(&s, nullptr, 14, 0, 120);
        int rows = InputWrapRowCount(InputDisplayMap(&s));
        utassert((rows > 2) == soft);
        if (!soft) {
            utassert(rows == 2);
        }
    }
}

static bool TabNear(float a, float b) {
    float d = a - b;
    if (d < 0) {
        d = -d;
    }
    return d < 0.001f;
}

struct TabAdv {
    float advance = 0;
    float tabAdvance = 0;
};

static float TabUniformMeasure(void* user, Str slice) {
    TabAdv* a = (TabAdv*)user;
    float w = 0;
    for (int i = 0; i < len(slice);) {
        uint32_t c = 0;
        int n = Utf8At(slice, i, &c);
        if (n <= 0) {
            break;
        }
        w += c == '\t' ? a->tabAdvance : a->advance;
        i += n;
    }
    return w;
}

// tab_stops.rs. Uniform advances stand in for a shaper: a tab's own width is
// replaced by the distance to the next stop.
static void TabStopsWidenToTheNextStop() {
    float xs[8];
    int n = 0;
    float width = 0;
    utassert(!TabExpandGlyphXs(StrL("abc"), 40, 10, 0, xs, 8, &n, &width));

    utassert(TabExpandGlyphXs(StrL("\t\tx"), 40, 10, 0, xs, 8, &n, &width));
    utassert(n == 3 && TabNear(xs[0], 0) && TabNear(xs[1], 40) &&
             TabNear(xs[2], 80) && TabNear(width, 90));

    utassert(TabExpandGlyphXs(StrL("ab\tc"), 40, 10, 0, xs, 8, &n, &width));
    utassert(n == 4 && TabNear(xs[0], 0) && TabNear(xs[1], 10) &&
             TabNear(xs[2], 20) && TabNear(xs[3], 40));

    utassert(TabExpandGlyphXs(StrL("abcd\te"), 40, 10, 0, xs, 8, &n, &width));
    utassert(TabNear(xs[5], 80));

    utassert(TabExpandGlyphXs(StrL("\tx"), 40, 10, 28, xs, 8, &n, &width));
    utassert(n == 2 && TabNear(xs[0], 0) && TabNear(xs[1], 40) &&
             TabNear(width, 50));

    utassert(TabExpandGlyphXs(StrL("a\t"), 40, 10, 0, xs, 8, &n, &width));
    utassert(TabNear(width, 40));

    // A stop that is not a whole pixel must keep consecutive tabs moving.
    const float stops[] = {14.4f, 16.8f, 28.8f, 33.6f};
    const float advances[] = {0.f, 28.f};
    char text[258];
    for (int i = 0; i < 256; i++) {
        text[i] = '\t';
    }
    text[256] = 'x';
    text[257] = 0;
    float wide[257];
    for (float stop : stops) {
        for (float tabAdvance : advances) {
            utassert(TabExpandGlyphXs(Str(text, 257), stop, 10, tabAdvance,
                                      wide, 257, &n, &width));
            utassert(n == 257);
            for (int g = 0; g < n; g++) {
                utassert(TabNear(wide[g], stop * (float)g));
            }
            TabAdv adv = {10.f, tabAdvance};
            utassert(TabNear(width, TabExpandedWidth(Str(text, 257), stop,
                                                     TabUniformMeasure, &adv)));
        }
    }

    // One glyph per scalar, including a multibyte scalar. A stop of 0 keeps
    // the shaped width. tab_stops.rs
    // tab_stops_cross_shaped_runs_and_multibyte_characters.
    {
        Str mb = StrL("é\t中\t\tz\t");
        float mbXs[8];
        utassert(TabExpandGlyphXs(mb, 40, 10, 28, mbXs, 8, &n, &width));
        utassert(n == 7);
        float expect[] = {0.f, 10.f, 40.f, 50.f, 80.f, 120.f, 130.f};
        for (int g = 0; g < 7; g++) {
            utassert(TabNear(mbXs[g], expect[g]));
        }
        utassert(TabNear(width, 160));
        TabAdv adv = {10.f, 28.f};
        utassert(
            TabNear(width, TabExpandedWidth(mb, 40, TabUniformMeasure, &adv)));
        float shaped = TabUniformMeasure(&adv, mb);
        utassert(
            TabNear(TabExpandedWidth(mb, 0, TabUniformMeasure, &adv), shaped));
        utassert(!TabExpandGlyphXs(mb, 0, 10, 28, mbXs, 8, &n, &width));
        utassert(TabNear(width, shaped));
    }

    // expands_long_tab_separated_lines: 16384 copies of "\tx".
    {
        const int count = 16384;
        char* buf = (char*)malloc((size_t)count * 2 + 1);
        utassert(buf != nullptr);
        for (int i = 0; i < count; i++) {
            buf[i * 2] = '\t';
            buf[i * 2 + 1] = 'x';
        }
        buf[count * 2] = 0;
        Str longText = Str(buf, count * 2);
        int glyphs = count * 2;
        float* longXs = (float*)malloc(sizeof(float) * (size_t)glyphs);
        utassert(longXs != nullptr);
        utassert(
            TabExpandGlyphXs(longText, 40, 10, 0, longXs, glyphs, &n, &width));
        utassert(n == glyphs);
        float expectedW = (float)count * 40.f + 10.f;
        utassert(TabNear(width, expectedW));
        TabAdv adv = {10.f, 0.f};
        utassert(
            TabNear(TabExpandedWidth(longText, 40, TabUniformMeasure, &adv),
                    expectedW));
        for (int ix = 0; ix < count; ix++) {
            float tabStart = ix == 0 ? 0.f : (float)ix * 40.f + 10.f;
            utassert(TabNear(longXs[ix * 2], tabStart));
            utassert(TabNear(longXs[ix * 2 + 1], (float)(ix + 1) * 40.f));
        }
        free(longXs);
        free(buf);
    }
}

// state.rs test_prewrap_uses_the_configured_tab_stops.
static void PrewrapUsesTheConfiguredTabStops() {
    int tabs[] = {4, 2, 8};
    int expected[] = {2, 1, 2};
    for (int i = 0; i < 3; i++) {
        InputState s;
        s.kind = InputKind::Editor;
        s.softWrap = true;
        s.mode.tabSize = tabs[i];
        s.mode.hardTabs = i % 2 != 0;
        TabSize indent = InputIndentTabSize(&s);
        utassert(indent.tabSize == tabs[i] && indent.hardTabs == s.mode
                                                                     .hardTabs);
        InputSetValue(&s, StrL("\t\t"));
        // Five spaces, plus the editor's right margin, is the rust width.
        // Without a paint context a space is 0.6 of the font.
        float space = 14.f * 0.6f;
        InputPrewrap(&s, nullptr, 14, 0, space * 5.f + 10.f);
        utassert(InputWrapRowCount(InputDisplayMap(&s)) == expected[i]);
    }
}

// state.rs test_prewrap_wraps_with_the_wrapping_indent.
static void PrewrapWrapsWithTheWrappingIndent() {
    const char* text =
        "            select id, name, email, phone from users where active";
    WrappingIndent indents[2] = {WrappingIndent::Same, WrappingIndent::None};
    int rows[2] = {};
    for (int i = 0; i < 2; i++) {
        InputState s;
        s.kind = InputKind::Editor;
        InputSetWrappingIndent(&s, nullptr, nullptr, indents[i]);
        InputSetValue(&s, Str(text));
        InputPrewrap(&s, nullptr, 14, 0, 200);
        rows[i] = InputWrapRowCount(InputDisplayMap(&s));
    }
    utassert(rows[0] > rows[1]);
}

// state.rs test_prewrap_does_nothing_once_laid_out.
static void PrewrapDoesNothingOnceLaidOut() {
    InputView v = InputViewBuildWith(
        InputKind::Editor,
        [](InputState* s, App*) {
            InputSetValue(s, Str("select id, name, email, phone from users "
                                 "where active\nlimit 10"));
        },
        400, 100);
    TestDraw(v.win);
    int laid = InputWrapRowCount(InputDisplayMap(v.input));
    utassert(laid >= 2);
    InputPrewrap(v.input, v.win ? &v.win->paint : nullptr, 14, 0, 60);
    utassert(InputWrapRowCount(InputDisplayMap(v.input)) == laid);
    InputViewFree(&v);
}

// completions.rs tests, plus lsp/mod.rs test_lsp_builder and
// completion_menu.rs highlight_ranges_are_ordered_and_do_not_overlap.
static CompletionItem HighlightItem(const char* label, const char* filter,
                                    bool hasFilter) {
    CompletionItem item = {};
    item.label = Str(label);
    item.hasFilterText = hasFilter;
    if (hasFilter) {
        item.filterText = Str(filter ? filter : "");
    }
    return item;
}

static void ExpectHighlight(CompletionHighlightFn fn, const char* query,
                            const char* label, const char* filter,
                            bool hasFilter, const int* pairs, int nPairs) {
    CompletionItem item = HighlightItem(label, filter, hasFilter);
    ByteRange got[8];
    int n = fn(nullptr, Str(query), &item, got, 8);
    utassert(n == nPairs);
    for (int i = 0; i < nPairs && i < n; i++) {
        utassert(got[i].start == pairs[i * 2]);
        utassert(got[i].end == pairs[i * 2 + 1]);
    }
}

static void ExpectRetained(const char* label, const ByteRange* in, int n,
                           const int* pairs, int nPairs) {
    ByteRange got[8];
    int kept = RetainHighlightRanges(Str(label), in, n, got, 8);
    utassert(kept == nPairs);
    for (int i = 0; i < nPairs && i < kept; i++) {
        utassert(got[i].start == pairs[i * 2]);
        utassert(got[i].end == pairs[i * 2 + 1]);
    }
}

static void PrefixUsesTheQueryLengthUnlessFilterTextIsSet() {
    const int fl[] = {0, 2};
    const int f[] = {0, 1};
    const int flag[] = {0, 4};
    ExpectHighlight(HighlightPrefix, "fl", "flag", nullptr, false, fl, 1);
    ExpectHighlight(HighlightPrefix, "fl", "flag", "f", true, f, 1);
    ExpectHighlight(HighlightPrefix, "flagpole", "flag", nullptr, false, flag,
                    1);
    ExpectHighlight(HighlightPrefix, "", "flag", nullptr, false, nullptr, 0);
}

static void PrefixDoesNotSplitACharacter() {
    // "你" is 3 bytes, "你好" is 6.
    const char* ni = "\xE4\xBD\xA0";
    const char* niHao = "\xE4\xBD\xA0\xE5\xA5\xBD";
    const int three[] = {0, 3};
    ExpectHighlight(HighlightPrefix, ni, niHao, nullptr, false, three, 1);
    ExpectHighlight(HighlightPrefix, "a", ni, nullptr, false, nullptr, 0);
}

static void ContainsHighlightsTheFirstContiguousMatch() {
    const int dialog[] = {3, 6};
    const int catalog[] = {4, 7};
    // "好世" inside "你好世界" is bytes [3, 9).
    const char* haoShi = "\xE5\xA5\xBD\xE4\xB8\x96";
    const char* niHaoShiJie =
        "\xE4\xBD\xA0\xE5\xA5\xBD\xE4\xB8\x96\xE7\x95\x8C";
    const int hao[] = {3, 9};
    ExpectHighlight(HighlightContains, "log", "dialog_log", nullptr, false,
                    dialog, 1);
    ExpectHighlight(HighlightContains, "LOG", "dialog_log", nullptr, false,
                    dialog, 1);
    ExpectHighlight(HighlightContains, "log", "catalog", nullptr, false,
                    catalog, 1);
    ExpectHighlight(HighlightContains, haoShi, niHaoShiJie, nullptr, false, hao,
                    1);
    ExpectHighlight(HighlightContains, "log", "flag", nullptr, false, nullptr,
                    0);
    ExpectHighlight(HighlightContains, "", "flag", nullptr, false, nullptr, 0);
}

static void CharactersHighlightGapsAndMergeAdjacentHits() {
    const int fl[] = {0, 2};
    const int file[] = {0, 1, 2, 3};
    const char* niShi = "\xE4\xBD\xA0\xE4\xB8\x96";
    const char* niHaoShiJie =
        "\xE4\xBD\xA0\xE5\xA5\xBD\xE4\xB8\x96\xE7\x95\x8C";
    const int niShiRanges[] = {0, 3, 6, 9};
    ExpectHighlight(HighlightCharacters, "fl", "flag", nullptr, false, fl, 1);
    ExpectHighlight(HighlightCharacters, "fl", "file_loader", nullptr, false,
                    file, 2);
    ExpectHighlight(HighlightCharacters, niShi, niHaoShiJie, nullptr, false,
                    niShiRanges, 2);
    ExpectHighlight(HighlightCharacters, "fx", "flag", nullptr, false, nullptr,
                    0);
    ExpectHighlight(HighlightCharacters, "", "flag", nullptr, false, nullptr,
                    0);
}

static void TestLspBuilder() {
    Lsp lsp;
    utassert(lsp.GetCompletionHighlighter().fn == HighlightPrefix);
    lsp.WithCompletionHighlighter({nullptr, HighlightContains});
    utassert(lsp.GetCompletionHighlighter().fn == HighlightContains);
    lsp.SetCompletionHighlighter({nullptr, HighlightCharacters});
    utassert(lsp.GetCompletionHighlighter().fn == HighlightCharacters);
}

static void HighlightRangesAreOrderedAndDoNotOverlap() {
    ByteRange swapped[] = {{2, 3}, {0, 1}};
    const int ordered[] = {0, 1, 2, 3};
    ExpectRetained("flag", swapped, 2, ordered, 2);
    ByteRange overlap[] = {{0, 3}, {2, 4}};
    const int merged[] = {0, 4};
    ExpectRetained("flag", overlap, 2, merged, 1);
    ByteRange past[] = {{0, 1}, {1, 2}, {5, 9}, {2, 3}};
    const int three[] = {0, 3};
    ExpectRetained("flag", past, 4, three, 1);
    ByteRange split[] = {{0, 1}, {0, 3}};
    const char* ni = "\xE4\xBD\xA0";
    const int whole[] = {0, 3};
    ExpectRetained(ni, split, 2, whole, 1);
}

// state.rs accessibility_actions_recheck_live_editability.
static void AccessibilityActionsRecheckLiveEditability() {
    InputView view = InputViewBuild(
        [](InputState* s, App*) { InputSetValue(s, StrL("initial")); });
    TestDraw(view.win);
    utassert(
        !InputAccessibilitySetValue(view.input, view.app, view.win, nullptr));
    InputAccessibilityFocus(view.input, view.win);
    utassert(FocusHandleIsFocused(view.win, view.input->focus));
    utassert(ViewValueIs(view, "initial"));
    Str updated = StrL("updated🦀");
    utassert(
        InputAccessibilitySetValue(view.input, view.app, view.win, &updated));
    utassert(ViewValueIs(view, "updated🦀"));
    for (int i = 0; i < 2; i++) {
        bool disabled = i == 1;
        InputSetEditability(view.input, disabled, !disabled);
        InputBlur(view.input, view.app, view.win);
        InputAccessibilityFocus(view.input, view.win);
        utassert(FocusHandleIsFocused(view.win, view.input->focus) ==
                 !disabled);
        Str rejected = StrL("rejected");
        utassert(!InputAccessibilitySetValue(view.input, view.app, view.win,
                                             &rejected));
        utassert(ViewValueIs(view, "updated🦀"));
    }
    InputSetEditability(view.input, false, false);
    InputAccessibilityFocus(view.input, view.win);
    TestDraw(view.win);
    // The edit from before the lock is still there to undo.
    utassert(ViewAct(view, InputAction::Undo));
    utassert(ViewValueIs(view, "initial"));
    view.input->masked = true;
    utassert(
        InputAccessibilitySetValue(view.input, view.app, view.win, &updated));
    utassert(ViewValueIs(view, "updated🦀"));
    InputViewFree(&view);
}

static void ReadonlyTextareaKeepsProgrammaticEditsWithoutHistory() {
    InputView view = InputViewBuildTextarea();
    InputState* s = view.input;
    InputSetEditability(s, false, true);
    InputSetValue(s, StrL("first\nold"));
    InputSetSelectedRange(s, view.app, view.win, 6, 9);
    InputReplace(s, view.app, view.win, StrL("new"));
    InputInsert(s, view.app, view.win, StrL("\nlast"));
    utassert(ViewValueIs(view, "first\nnew\nlast"));
    utassert(len(s->undo.undos) == 0);
    InputReplaceAll(s, view.app, view.win, StrL("replacement"));
    utassert(ViewValueIs(view, "replacement"));
    utassert(len(s->undo.undos) == 0);
    InputViewFree(&view);
}

// state.rs test_leaving_editable_mode_keeps_undo_and_redo.
static void LeavingEditableModeKeepsUndoAndRedo() {
    InputView view = InputViewBuildTextarea();
    InputState* s = view.input;
    InputSetValue(s, StrL("original"));
    InputSetSelectedRange(s, view.app, view.win, 8, 8);
    InputInsert(s, view.app, view.win, StrL(" one"));
    InputInsert(s, view.app, view.win, StrL(" two"));
    ViewAct(view, InputAction::Undo);
    utassert(ViewValueIs(view, "original one"));

    for (bool readonly : {false, true}) {
        InputSetEditability(s, !readonly, readonly);
        // Nothing replays while it is locked.
        ViewAct(view, InputAction::Undo);
        ViewAct(view, InputAction::Redo);
        utassert(ViewValueIs(view, "original one"));
        // Rewriting the text as it is leaves the steps valid.
        InputReplaceAll(s, view.app, view.win, StrL("original one"));
        InputSetEditability(s, false, false);

        ViewAct(view, InputAction::Redo);
        utassert(ViewValueIs(view, "original one two"));
        ViewAct(view, InputAction::Undo);
        ViewAct(view, InputAction::Undo);
        utassert(ViewValueIs(view, "original"));
        ViewAct(view, InputAction::Redo);
        utassert(ViewValueIs(view, "original one"));
    }
    InputViewFree(&view);
}

// state.rs test_typing_after_a_lock_is_its_own_undo_step.
static void TypingAfterALockIsItsOwnUndoStep() {
    InputView view = InputViewBuild();
    InputState* s = view.input;
    ViewTypeText(view, "a");
    InputBeginUndoGroup(s);
    ViewTypeText(view, "b");
    InputSetEditability(s, true, false);
    utassert(s->undo.transactionDepth == 0);
    InputSetEditability(s, false, false);
    InputEndUndoGroup(s);
    ViewTypeText(view, "c");
    utassert(ViewValueIs(view, "abc"));
    for (const char* expected : {"ab", "a", ""}) {
        ViewAct(view, InputAction::Undo);
        utassert(ViewValueIs(view, expected));
    }
    InputViewFree(&view);
}

// state.rs test_editing_a_locked_input_clears_undo_and_redo.
static void EditingALockedInputClearsUndoAndRedo() {
    InputView view = InputViewBuild();
    InputState* s = view.input;
    InputSetValue(s, StrL("original"));
    InputInsert(s, view.app, view.win, StrL(" one"));
    InputInsert(s, view.app, view.win, StrL(" two"));
    utassert(ViewAct(view, InputAction::Undo));
    utassert(ViewValueIs(view, "original one"));
    utassert(len(s->undo.undos) == 1 && len(s->undo.redos) == 1);
    InputSetEditability(s, false, true);
    InputSetEditability(s, true, false);
    utassert(len(s->undo.undos) == 1 && len(s->undo.redos) == 1);
    InputInsert(s, view.app, view.win, StrL(" disabled"));
    utassert(ViewValueIs(view, "original one disabled"));
    utassert(len(s->undo.undos) == 0 && len(s->undo.redos) == 0);
    InputSetEditability(s, false, false);
    utassert(!ViewAct(view, InputAction::Redo));
    InputInsert(s, view.app, view.win, StrL(" editable"));
    utassert(ViewAct(view, InputAction::Undo));
    utassert(ViewValueIs(view, "original one disabled"));
    utassert(ViewAct(view, InputAction::Redo));
    utassert(ViewValueIs(view, "original one disabled editable"));
    InputViewFree(&view);
}

static void CompositionResumesAfterReadonlyMode() {
    InputView view = InputViewBuild();
    InputState* s = view.input;
    InputSetValue(s, StrL("a"));
    InputReplaceAndMarkText(s, view.app, view.win, nullptr, StrL("s"), nullptr);
    InputSetEditability(s, false, true);
    InputSetEditability(s, false, false);
    InputReplaceAndMarkText(s, view.app, view.win, nullptr, StrL("sh"),
                            nullptr);
    InputReplaceTextInRange(s, view.app, view.win, nullptr, StrL("?"));
    utassert(ViewValueIs(view, "a?"));
    utassert(ViewAct(view, InputAction::Undo));
    utassert(ViewValueIs(view, "as"));
    utassert(ViewAct(view, InputAction::Undo));
    utassert(ViewValueIs(view, "a"));
    utassert(!ViewAct(view, InputAction::Undo));
    InputViewFree(&view);
}

static El* FindRole(El* root, AccessibilityRole role) {
    El* stack[64];
    int n = 0;
    if (root) {
        stack[n++] = root;
    }
    while (n > 0) {
        El* here = stack[--n];
        if (here->accessibility.role == role) {
            return here;
        }
        for (El* child = here->first; child; child = child->next) {
            if (n < 64) {
                stack[n++] = child;
            }
        }
    }
    return nullptr;
}

// input.rs password_content_types_keep_accessibility_values_private.
static void PasswordContentTypesKeepAccessibilityValuesPrivate() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    InputState secret;
    InputSetValue(&secret, StrL("secret"));
    El* password = component::Input::New(&cx, StrL("pw"), &secret)
                       ->ContentType(component::InputContentType::Password)
                       ->IntoEl();
    El* passwordNode = FindRole(password, AccessibilityRole::PasswordInput);
    utassert(passwordNode && !passwordNode->accessibility.value.s);
    InputState created;
    InputSetValue(&created, StrL("secret"));
    El* newer = component::Input::New(&cx, StrL("np"), &created)
                    ->ContentType(component::InputContentType::NewPassword)
                    ->IntoEl();
    El* newerNode = FindRole(newer, AccessibilityRole::PasswordInput);
    utassert(newerNode && !newerNode->accessibility.value.s);
    InputState plain;
    InputSetValue(&plain, StrL("hello"));
    El* field = component::Input::New(&cx, StrL("q"), &plain)->IntoEl();
    El* textNode = FindRole(field, AccessibilityRole::TextInput);
    utassert(textNode && StrEq(textNode->accessibility.value, StrL("hello")));
    ArenaDelete(a);
}

// state.rs accessibility_set_value_preserves_exact_editor_text.
static void AccessibilitySetValuePreservesExactEditorText() {
    InputView view = InputViewBuildEditor(nullptr);
    TestDraw(view.win);
    Str paren = StrL("(");
    utassert(
        InputAccessibilitySetValue(view.input, view.app, view.win, &paren));
    utassert(ViewValueIs(view, "("));
    InputViewFree(&view);
}

// state.rs accessibility_set_value_cannot_replace_folded_text.
static void AccessibilitySetValueCannotReplaceFoldedText() {
    InputView view = InputViewBuildEditor([](InputState* state, App*) {
        InputSetValue(state, StrL("start\nhidden\nend"));
    });
    AccessibilityRole role = AccessibilityRole::MultilineTextInput;
    InputSetAccessibility(view.input, InputAccessibility::New(&role));
    TestDraw(view.win);
    const FoldRange fold = {0, 2};
    InputSetFoldCandidates(view.input, &fold, 1);
    TestDraw(view.win);
    auto field = [&]() -> const AccessibilityNode* {
        for (int i = 0; i < len(view.win->accessibility); i++) {
            if (view.win->accessibility[i]
                    .info.role == AccessibilityRole::MultilineTextInput) {
                return &view.win->accessibility[i];
            }
        }
        return nullptr;
    };
    const AccessibilityNode* node = field();
    utassert(node && (node->actions & AccessibilityActionSetValue));
    Str updated = StrL("updated\nend");
    InputFoldAll(view.input, view.app, view.win);
    // An action queued against the previous tree can arrive before the next
    // draw.
    utassert(
        !InputAccessibilitySetValue(view.input, view.app, view.win, &updated));
    utassert(ViewValueIs(view, "start\nhidden\nend"));
    TestDraw(view.win);
    node = field();
    utassert(node && !(node->actions & AccessibilityActionSetValue));
    utassert(
        !InputAccessibilitySetValue(view.input, view.app, view.win, &updated));
    utassert(ViewValueIs(view, "start\nhidden\nend"));
    InputUnfoldAll(view.input, view.app, view.win);
    TestDraw(view.win);
    node = field();
    utassert(node && (node->actions & AccessibilityActionSetValue));
    utassert(
        InputAccessibilitySetValue(view.input, view.app, view.win, &updated));
    utassert(ViewValueIs(view, "updated\nend"));
    InputViewFree(&view);
}

// state.rs on_mouse_down: a touch press on an editable field asks for the
// virtual keyboard, including a tap that does not move focus. A mouse
// click, a press a second after the finger went down, the right button,
// a press off the field, and a readonly or disabled field do not.
static void TapAsksForTheVirtualKeyboard() {
    InputView view = InputViewBuild(
        [](InputState* s, App*) { InputSetValue(s, StrL("hello")); });
    Flush(view);
    TestDraw(view.win);
    Point at = {};
    utassert(InputLastCaretPoint(view.input, view.win, 1, &at));
    at.y += view.input->lastLineH * 0.5f;

    TestSimulateMouseDown(view.win, at);
    utassert(view.win->virtualKeyboardRequests == 0);
    utassert(view.input->focused);

    BaseNoteTouch(view.app);
    TestSimulateMouseDown(view.win, at);
    utassert(view.win->virtualKeyboardRequests == 1);

    BaseNoteTouch(view.app);
    TestSimulateMouseDown(view.win, at);
    utassert(view.win->virtualKeyboardRequests == 2);
    utassert(view.input->focused);

    TestAdvanceClock(view.app, 1100);
    TestSimulateMouseDown(view.win, at);
    utassert(view.win->virtualKeyboardRequests == 2);

    BaseNoteTouch(view.app);
    TestSimulateMouseDown(view.win, at, MouseButton::Right, {});
    utassert(view.win->virtualKeyboardRequests == 2);

    Point miss = {view.input->inputBounds.x + view.input->inputBounds.w + 4,
                  view.input->inputBounds.y};
    utassert(!view.input->inputBounds.Contains(miss));
    BaseNoteTouch(view.app);
    TestSimulateMouseDown(view.win, miss);
    utassert(view.win->virtualKeyboardRequests == 2);
    utassert(!view.input->focused);

    view.input->readonly = true;
    BaseNoteTouch(view.app);
    TestSimulateMouseDown(view.win, at);
    utassert(view.win->virtualKeyboardRequests == 2);

    view.input->readonly = false;
    view.input->disabled = true;
    BaseNoteTouch(view.app);
    TestSimulateMouseDown(view.win, at);
    utassert(view.win->virtualKeyboardRequests == 2);

    view.input->disabled = false;
    BaseNoteTouch(view.app);
    TestSimulateMouseDown(view.win, at);
    utassert(view.win->virtualKeyboardRequests == 3);
    InputViewFree(&view);
}

// element.rs focused_input_asks_its_scroll_container_to_reveal_it.
// A list as tall as the window, whose second item is an input that starts
// below the fold.
struct RevealList {
    InputState input;
    VirtualListScrollHandle handle;
    float sizes[2] = {190.f, 40.f};
    bool showInput = true;

    static El* Row(void* user, Ctx* cx, int ix) {
        RevealList* self = (RevealList*)user;
        if (ix == 0) {
            return Div(cx->a)->H(190.f)->W(kFill);
        }
        El* row = Div(cx->a)->H(40.f)->W(kFill);
        if (self->showInput) {
            row->Child(InputStateFrame(cx, &self->input));
        }
        return row;
    }

    static El* Render(RevealList* self, Ctx* cx) {
        return component::VirtualList::New(cx, 2)
            ->Handle(&self->handle)
            ->Sizes(self->sizes)
            ->Row(&RevealList::Row, self)
            ->IntoEl();
    }
};

static bool RevealShown(const RevealList* self, const Window* win) {
    const Bounds& b = self->input.inputBounds;
    return b.y >= -0.5f && b.Bottom() <= win->paint.viewH + 0.5f;
}

static void FocusedInputAsksItsScrollContainerToRevealIt() {
    App* app = TestAppNew();
    utassert(app != nullptr);
    if (!app) {
        return;
    }
    Entity<RevealList> root = EntityNew<RevealList>(app);
    Window* win = TestWindowOpen(app, root, 240, 200);
    RevealList* self = root.Get(app);
    utassert(self != nullptr && win != nullptr);
    if (!self || !win) {
        TestAppFree(app);
        return;
    }
    utassert(self->handle.offset == 0.f);
    utassert(!RevealShown(self, win));

    InputFocus(&self->input, app, win);
    TestDraw(win);
    TestDraw(win);
    utassert(self->handle.offset > 0.f);
    utassert(RevealShown(self, win));

    self->handle.offset = 0.f;
    TestDraw(win);
    TestDraw(win);
    utassert(self->handle.offset == 0.f);

    // Taken out of the tree and put back with the window's focus left on
    // it. The list stays where the caller scrolled it.
    self->showInput = false;
    TestDraw(win);
    utassert(win->focusId == self->input.focus.id);
    utassert(self->input.hasRevealedViewport);
    self->showInput = true;
    TestDraw(win);
    TestDraw(win);
    utassert(self->handle.offset == 0.f);

    self->showInput = false;
    WindowSetFocusId(win, 0);
    utassert(!self->input.hasRevealedViewport);
    TestDraw(win);
    self->showInput = true;
    InputFocus(&self->input, app, win);
    TestDraw(win);
    TestDraw(win);
    utassert(self->handle.offset > 0.f);
    utassert(RevealShown(self, win));

    self->handle.offset = 0.f;
    TestDraw(win);
    TestDraw(win);
    utassert(self->handle.offset == 0.f);

    TestSimulateResize(win, 240, 195);
    TestDraw(win);
    utassert(self->handle.offset > 0.f);
    utassert(RevealShown(self, win));
    TestAppFree(app);
}

struct ScrollRangeView {
    InputState editor;
    EditorScrollbarContext presented = {};
    bool has = false;
    EntityId self = {};

    static El* Record(void* user, EditorScrollbarContext* context, Ctx* cx) {
        ScrollRangeView* view = (ScrollRangeView*)user;
        view->presented = *context;
        view->has = true;
        El* thumb = Div(cx->a)->Click(0x5b01);
        const Bounds& track = context->viewport;
        thumb->x = track.Right() - 12.f;
        thumb->y = track.y;
        thumb->w = 12.f;
        thumb->h = track.h;
        Listener drag;
        drag.view = view->self;
        drag.SetFn(&ScrollRangeView::OnThumbDrag);
        thumb->OnDragMove(drag);
        return thumb;
    }

    static void OnThumbDrag(ScrollRangeView* self, Ctx*,
                            const DragMoveEvent* ev) {
        const EditorScrollbarContext& c = self->presented;
        float max = c.content.h - c.scrollViewport.h;
        if (max < 0) max = 0;
        float span = c.viewport.h;
        float pct = span > 0 ? (ev->event.y - c.viewport.y) / span : 1.f;
        if (ev->event.y >= c.viewport.Bottom() - 1.f) pct = 1.f;
        if (pct < 0) pct = 0;
        if (pct > 1.f) pct = 1.f;
        c.SetOffset({-self->editor.scrollX, -pct * max});
    }

    static El* Render(ScrollRangeView* self, Ctx* cx) {
        self->editor.softWrap = true;
        InputSetScrollBounce(&self->editor, false);
        InputSetEditorPaddings(&self->editor, Edges::New(0, 0, 10, 10));
        SetScrollbarRenderer(&self->editor, &ScrollRangeView::Record, self);
        return Div(cx->a)->W(kFill)->H(kFill)->Child(
            component::Editor::New(cx, StrL("editor"), &self->editor)
                ->H(140)
                ->Searchable(false)
                ->Appearance(false)
                ->Bordered(false)
                ->Folding(false)
                ->IntoEl());
    }
};

// element.rs scrollbar_renderer_receives_the_editors_scroll_range.
static void ScrollbarRendererReceivesTheEditorsScrollRange() {
    App* app = TestAppNew();
    component::Init(app);
    ThemeSet(app, ThemeMode::Light);
    Entity<ScrollRangeView> view = EntityNew<ScrollRangeView>(app);
    ScrollRangeView* v = view.Get(app);
    v->self = view.id;
    StrBuilder text;
    for (int i = 0; i < 60; i++) {
        if (i) text.Append(StrL("\n"));
        text.Append(fmt("line %d", i));
    }
    Str owned = text.TakeStr();
    InputSetValue(&v->editor, owned);
    StrFree(owned);
    Window* win = TestWindowOpen(app, view, 240, 140);
    TestDraw(win);
    utassert(v->has);
    Bounds track = v->presented.ViewportBounds();
    TestSimulateScrollWheel(win, {track.x + 20.f, track.y + 20.f}, {0, -10000});
    utassert(v->presented.Offset().y < 0);
    utassert(fabsf(track.h - v->presented.ScrollViewportSize().h - 20.f) <
             0.01f);
    Point wheelEnd = v->presented.Offset();
    utassert(fabsf(v->presented.ContentSize().h - track.h + wheelEnd.y) <
             0.01f);
    v->presented.SetOffset({});
    TestDraw(win);
    Point grab = {track.Right() - 5.f, track.y + 10.f};
    Point end = {grab.x, track.Bottom() - 1.f};
    TestSimulateMouseDown(win, grab);
    TestSimulateMouseMove(win, end, true);
    TestSimulateMouseUp(win, end);
    utassert(fabs(v->editor.scrollY + wheelEnd.y) < 0.01f);
    utassert(fabsf(v->editor.scrollX + wheelEnd.x) < 0.01f);
    // element.rs overview_ruler_marks_follow_a_left_scrollbar and
    // test_editor_scrollbar_layout_on_the_left_covers_the_gutter.
    InputSetScrollbarPlacement(&v->editor, ScrollbarPlacement::BottomLeft, app,
                               win);
    TestDraw(win);
    utassert(v->presented.Placement() == ScrollbarPlacement::BottomLeft);
    Bounds leftTrack = v->presented.ViewportBounds();
    utassert(leftTrack.x < track.x);
    utassertnear(leftTrack.Right(), track.Right());
    TestAppFree(app);
}

static bool EditIs(const InputState& s, int index, int start, int oldEnd,
                   int newEnd, const char* after) {
    const InputEditSnapshot* snap = InputLastEditAt(&s, index);
    if (!snap) {
        return false;
    }
    if (snap->edit.startByte != start || snap->edit.oldEndByte != oldEnd ||
        snap->edit.newEndByte != newEnd) {
        return false;
    }
    return StrEq(InputLastEditText(&s, index), after);
}

struct EditSeen {
    char text[8][64] = {};
    int n = 0;

    static void OnEdits(EditSeen* self, Ctx*, const InputEditsEvent* ev) {
        if (!self || !ev || self->n >= 8) {
            return;
        }
        int len = 0;
        if (ev->count > 0) {
            const InputEditSnapshot& snap = ev->edits[ev->count - 1];
            len = snap.textLen < 63 ? snap.textLen : 63;
            if (ev->bytes && len > 0) {
                memcpy(self->text[self->n], ev->bytes + snap.textOff,
                       (size_t)len);
            }
        }
        self->text[self->n][len] = 0;
        self->n++;
    }
};

// state.rs test_last_input_edits_single_insert,
// test_last_input_edits_delete_and_paste, test_last_input_edits_grouped_change,
// test_last_input_edits_without_a_highlighter,
// test_last_input_edits_cleared_by_set_value.
static void LastInputEditsFollowTheChange() {
    InputState s;
    s.kind = InputKind::Textarea;
    InputSetValue(&s, StrL("hello world"));
    Selection at = {5, 5};
    InputReplaceTextInRange(&s, nullptr, nullptr, &at, StrL(" big"));
    utassert(InputLastEditCount(&s) == 1);
    utassert(EditIs(s, 0, 5, 5, 9, "hello big world"));
    utassert(s.lastInputEdits[0].edit.startPosition.column == 5);
    utassert(s.lastInputEdits[0].edit.newEndPosition.column == 9);

    InputSetValue(&s, StrL("hello world"));
    Selection drop = {5, 11};
    InputReplaceTextInRange(&s, nullptr, nullptr, &drop, Str{});
    utassert(ValueIs(s, "hello"));
    utassert(EditIs(s, 0, 5, 11, 5, "hello"));

    Selection nl = {5, 5};
    InputReplaceTextInRange(&s, nullptr, nullptr, &nl, StrL("\nnext"));
    utassert(ValueIs(s, "hello\nnext"));
    utassert(EditIs(s, 0, 5, 5, 10, "hello\nnext"));
    utassert(s.lastInputEdits[0].edit.newEndPosition.row == 1);
    utassert(s.lastInputEdits[0].edit.newEndPosition.column == 4);

    InputSetValue(&s, StrL("aaa bbb ccc"));
    Selection ranges[2] = {{0, 3}, {8, 11}};
    Str texts[2] = {StrL("X"), StrL("Y")};
    utassert(InputReplaceTextInRanges(&s, nullptr, nullptr, ranges, texts, 2));
    utassert(ValueIs(s, "X bbb Y"));
    utassert(InputLastEditCount(&s) == 2);
    utassert(EditIs(s, 0, 8, 11, 9, "aaa bbb Y"));
    utassert(EditIs(s, 1, 0, 3, 1, "X bbb Y"));

    InputSetValue(&s, StrL("fn main() {}"));
    utassert(InputLastEditCount(&s) == 0);
    Selection br = {12, 12};
    InputReplaceTextInRange(&s, nullptr, nullptr, &br, StrL("\n"));
    utassert(EditIs(s, 0, 12, 12, 13, "fn main() {}\n"));
    utassert(s.lastInputEdits[0].edit.newEndPosition.row == 1);
    utassert(s.lastInputEdits[0].edit.newEndPosition.column == 0);

    InputSetValue(&s, StrL("hello"));
    Selection bang = {5, 5};
    InputReplaceTextInRange(&s, nullptr, nullptr, &bang, StrL("!"));
    utassert(InputLastEditCount(&s) == 1);
    InputSetValue(&s, StrL("replaced"));
    utassert(InputLastEditCount(&s) == 0);
    Selection q = {8, 8};
    InputReplaceTextInRange(&s, nullptr, nullptr, &q, StrL("?"));
    utassert(EditIs(s, 0, 8, 8, 9, "replaced?"));
}

// state.rs input_edits_events_preserve_queued_changes_and_undo,
// input_edits_event_replays_ime_commit,
// input_edits_event_replays_after_cancelled_composition,
// input_edits_event_replays_mask_rewrite.
static void InputEditsEventsReplayEachChange() {
    App app;
    Entity<EditSeen> seenEnt = EntityNewState<EditSeen>(&app);
    InputState s;
    s.kind = InputKind::Textarea;
    s.onEdits = ListenTo(seenEnt, &EditSeen::OnEdits);
    InputSetValue(&s, StrL("hello"));
    Selection a = {5, 5};
    InputReplaceTextInRange(&s, &app, nullptr, &a, StrL("!"));
    Selection b = {6, 6};
    InputReplaceTextInRange(&s, &app, nullptr, &b, StrL("?"));
    InputPerform(&s, &app, nullptr, InputAction::Undo, false);
    EditSeen* seen = seenEnt.Get(&app);
    utassert(seen->n >= 3);
    utassert(StrEq(Str(seen->text[0]), StrL("hello!")));
    utassert(StrEq(Str(seen->text[1]), StrL("hello!?")));
    utassert(ValueIs(s, seen->text[seen->n - 1]));

    Entity<EditSeen> imeEnt = EntityNewState<EditSeen>(&app);
    InputState ime;
    ime.kind = InputKind::Textarea;
    ime.onEdits = ListenTo(imeEnt, &EditSeen::OnEdits);
    InputSetValue(&ime, Str{});
    InputReplaceAndMarkText(&ime, &app, nullptr, nullptr, StrL("n"), nullptr);
    InputReplaceAndMarkText(&ime, &app, nullptr, nullptr, StrL("ni"), nullptr);
    InputReplaceTextInRange(&ime, &app, nullptr, nullptr, StrL("你"));
    EditSeen* imeSeen = imeEnt.Get(&app);
    utassert(imeSeen->n == 1);
    utassert(StrEq(Str(imeSeen->text[0]), StrL("你")));
    utassert(ValueIs(ime, "你"));

    Entity<EditSeen> cancelEnt = EntityNewState<EditSeen>(&app);
    InputState cancelled;
    cancelled.kind = InputKind::Textarea;
    cancelled.onEdits = ListenTo(cancelEnt, &EditSeen::OnEdits);
    InputSetValue(&cancelled, Str{});
    InputReplaceAndMarkText(&cancelled, &app, nullptr, nullptr, StrL("n"),
                            nullptr);
    InputReplaceAndMarkText(&cancelled, &app, nullptr, nullptr, Str{}, nullptr);
    InputReplaceTextInRange(&cancelled, &app, nullptr, nullptr, StrL("x"));
    EditSeen* cancelSeen = cancelEnt.Get(&app);
    utassert(cancelSeen->n == 1);
    utassert(StrEq(Str(cancelSeen->text[0]), StrL("x")));

    Entity<EditSeen> maskEnt = EntityNewState<EditSeen>(&app);
    InputState masked;
    InputSetMaskPattern(&masked, MaskPatternNumber(','));
    masked.onEdits = ListenTo(maskEnt, &EditSeen::OnEdits);
    InputSetValue(&masked, StrL("999"));
    InputReplaceTextInRange(&masked, &app, nullptr, nullptr, StrL("9"));
    EditSeen* maskSeen = maskEnt.Get(&app);
    utassert(maskSeen->n == 1);
    utassert(ValueIs(masked, "9,999"));
    utassert(StrEq(Str(maskSeen->text[0]), StrL("9,999")));
    const InputEditSnapshot* snap = InputLastEditAt(&masked, 0);
    utassert(snap && snap->edit.startByte == 0 && snap->edit.oldEndByte == 3);
    utassert(snap && snap->edit.newEndByte == 5);
    EntityDropAll(&app);
}

// state.rs
// selected_range_restores_unicode_direction_without_splitting_characters.
static void SelectedRangeRestoresUnicodeDirection() {
    InputState s;
    s.kind = InputKind::Editor;
    InputSetValue(&s, StrL("中😀a"));
    InputSetSelectedRangeWithDirection(&s, nullptr, nullptr, 3, 8, true);
    utassert(RangeIs(s, 3, 8));
    utassert(InputIsSelectionReversed(&s));
    utassert(s.selectionReversed);
    Str text = InputValue(&s);
    utassert(RopeOffsetToOffsetUtf16(text, s.selectedRange.start) == 1);
    utassert(RopeOffsetToOffsetUtf16(text, s.selectedRange.end) == 4);
    int a = s.selectedRange.start;
    int b = s.selectedRange.end;
    bool reversed = InputIsSelectionReversed(&s);
    InputSetSelectedRangeWithDirection(&s, nullptr, nullptr, a, b, reversed);
    utassert(InputIsSelectionReversed(&s));
    utassert(RangeIs(s, 3, 8));
    InputSetSelectedRange(&s, nullptr, nullptr, 3, 8);
    text = InputValue(&s);
    utassert(RopeOffsetToOffsetUtf16(text, s.selectedRange.start) == 1);
    utassert(RopeOffsetToOffsetUtf16(text, s.selectedRange.end) == 4);
    utassert(!s.selectionReversed);
    utassert(!InputIsSelectionReversed(&s));
    InputSetSelectedRange(&s, nullptr, nullptr, 8, 3);
    utassert(RangeIs(s, 8, 8));
    utassert(!InputIsSelectionReversed(&s));
    InputSetSelectedRangeWithDirection(&s, nullptr, nullptr, 4, 4, true);
    utassert(!InputIsSelectionReversed(&s));
    utassert(s.selectedRange.start == s.selectedRange.end);
    utassert(RopeOffsetToOffsetUtf16(InputValue(&s), s.selectedRange.start) ==
             1);
}

// element.rs later_highlight_layer_wins_over_earlier_one.
// TextSpan has no font weight: a run shares the line's shaped face, so the
// Rust assertion that bold survives a later colour has no field here. The
// colour split is what paint uses.
static TextSpan PaintSpan(int lo, int hi, Rgba color) {
    TextSpan span;
    span.lo = lo;
    span.hi = hi;
    span.color = color;
    return span;
}

static Rgba GpuiBlue() {
    return HslaToRgba(Hsla{0.6666666667f, 1.f, 0.5f, 1.f});
}

static Rgba GpuiRed() {
    return HslaToRgba(Hsla{0.f, 1.f, 0.5f, 1.f});
}

static Rgba GpuiGreen() {
    return HslaToRgba(Hsla{0.3333333333f, 1.f, 0.25f, 1.f});
}

static void LaterHighlightLayerWinsOverEarlierOne() {
    Rgba blue = GpuiBlue();
    Rgba red = GpuiRed();
    Rgba green = GpuiGreen();
    TextSpan spans[8];
    TextSpan tmp[8];
    spans[0] = PaintSpan(0, 8, blue);
    TextSpan decoration = PaintSpan(2, 6, red);
    int n = InputComposeSpans(spans, 1, &decoration, 1, 8, tmp);
    utassert(n == 3);
    utassert(spans[0].lo == 0 && spans[0].hi == 2 &&
             RgbaEq(spans[0].color, blue));
    utassert(spans[1].lo == 2 && spans[1].hi == 6 &&
             RgbaEq(spans[1].color, red));
    utassert(spans[2].lo == 6 && spans[2].hi == 8 &&
             RgbaEq(spans[2].color, blue));

    // Precedence follows the order layers are passed in, not where a layer
    // starts: the later, wider layer wins over the earlier one.
    TextSpan layers[2] = {PaintSpan(2, 6, red), PaintSpan(0, 8, green)};
    TextSpan base[4];
    n = InputComposeSpans(base, 0, layers, 2, 4, tmp);
    utassert(n >= 1);
    for (int i = 0; i < n; i++) {
        utassert(RgbaEq(base[i].color, green));
    }
}

// element.rs decoration_color_is_stable_across_compositions.
static void DecorationColorIsStableAcrossCompositions() {
    Rgba syntax = GpuiBlue();
    Rgba decoration = GpuiRed();
    TextSpan spans[1024];
    TextSpan tmp[1024];
    TextSpan over[1];
    for (int runCount = 1; runCount <= 512; runCount++) {
        for (int ix = 0; ix < runCount; ix++) {
            spans[ix] = PaintSpan(ix, ix + 1, syntax);
        }
        int decoratedAt = runCount - 1;
        over[0] = PaintSpan(decoratedAt, decoratedAt + 1, decoration);
        int n = InputComposeSpans(spans, runCount, over, 1, 1024, tmp);
        bool found = false;
        for (int i = 0; i < n; i++) {
            if (spans[i].lo <= decoratedAt && decoratedAt < spans[i].hi) {
                found = true;
                utassert(RgbaEq(spans[i].color, decoration));
            }
        }
        utassert(found);
    }
}

// element.rs a_focused_input_reports_a_moved_caret_to_the_platform.
// invalidate_character_coordinates asks for the caret on the next frame.
static int ImeFrame(Window* win) {
    TestDraw(win);
    return TestSimulateNextFrame(win);
}

static void AFocusedInputReportsAMovedCaretToThePlatform() {
    InputView view = InputViewBuild(
        [](InputState* s, App*) { InputSetValue(s, StrL("alpha beta")); });
    ImeFrame(view.win);
    utassert(ImeFrame(view.win) == 0);
    InputFocus(view.input, view.app, view.win);
    utassert(ImeFrame(view.win) == 1);
    utassert(ImeFrame(view.win) == 0);
    InputSetSelectedRange(view.input, view.app, view.win, 5, 5);
    utassert(ImeFrame(view.win) == 1);
    utassert(ImeFrame(view.win) == 0);
    InputBlur(view.input, view.app, view.win);
    utassert(ImeFrame(view.win) == 0);
    InputFocus(view.input, view.app, view.win);
    utassert(ImeFrame(view.win) == 1);
    InputViewFree(&view);
}

// input/base/state.rs: test_ime_candidate_bounds_multiline_line_end.
static void ImeCandidateBoundsStayOnTheMatchingRow() {
    InputView view = InputViewBuildTextarea([](InputState* s, App*) {
        InputSetValue(s, StrL("First line\nSecond line"));
    });
    InputFocus(view.input, view.app, view.win);
    InputSetSelectedRange(view.input, view.app, view.win, 10, 10);
    TestDraw(view.win);
    Point first, second;
    utassert(InputLastCaretPoint(view.input, view.win, 0, &first));
    utassert(InputLastCaretPoint(view.input, view.win, 11, &second));
    Bounds candidate;
    utassert(
        InputImeCandidateBounds(view.input, view.win, {10, 10}, &candidate));
    utassert(candidate.x > first.x);
    utassertnear(candidate.y, first.y);
    utassertnear(candidate.w, 1.f);
    utassert(
        InputImeCandidateBounds(view.input, view.win, {10, 14}, &candidate));
    utassertnear(candidate.y, first.y);
    utassert(
        InputImeCandidateBounds(view.input, view.win, {11, 14}, &candidate));
    utassertnear(candidate.y, second.y);
    utassertnear(candidate.x, second.x);
    utassert(candidate.w > 1.f);
    InputViewFree(&view);
}

// input/base/state.rs:
// character_index_for_point_finds_each_letter_where_it_is_drawn.
static void CharacterIndexForPointFindsEachDrawnLetter() {
    InputView view = InputViewBuildEditor([](InputState* s, App*) {
        InputSetValue(s, StrL("Teh quick\nbrown fox\njumps"));
    });
    int letters[] = {0, 5, 8, 10, 14, 18, 20, 24};
    for (bool gutter : {true, false}) {
        InputSetLineNumber(view.input, gutter, view.app, view.win);
        TestDraw(view.win);
        for (int i : letters) {
            Bounds bounds;
            utassert(InputImeCandidateBounds(view.input, view.win, {i, i + 1},
                                             &bounds));
            Point middle = {bounds.x + bounds.w * 0.5f,
                            bounds.y + bounds.h * 0.5f};
            utassert(
                InputCharacterIndexForPoint(view.input, view.win, middle) == i);
        }
    }
    InputSetValue(view.input, StrL("a\xf0\x9f\x98\x80"
                                   "b\nsecond"));
    TestDraw(view.win);
    Bounds bounds;
    utassert(InputImeCandidateBounds(view.input, view.win, {5, 6}, &bounds));
    Point middle = {bounds.x + bounds.w * 0.5f, bounds.y + bounds.h * 0.5f};
    utassert(InputCharacterIndexForPoint(view.input, view.win, middle) == 3);
    InputViewFree(&view);
}

// text_wrapper.rs: textarea paragraphs choose an edge independently and
// keep that edge for every visual row. Range geometry and pointer hit
// testing both use the shifted text.
static void TextareaStartsEachParagraphAtItsReadingEdge() {
    struct View {
        InputState input;
        static El* Render(View* self, Ctx* cx) {
            return Div(cx->a)->FlexCol()->W(240)->Child(
                component::Textarea::New(cx, StrL("bidi"), &self->input)
                    ->IntoEl());
        }
    };
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<View>(app);
    InputState* state = &view.Get(app)->input;
    state->kind = InputKind::Textarea;
    state->softWrap = true;
    TextareaSetAutoGrow(state, 1, 12);
    Str para = StrL(
        "left\n12 "
        "\xd7\x90\xd7\x91\xd7\x92\xd7\x93 "
        "\xd7\x90\xd7\x91\xd7\x92\xd7\x93 "
        "\xd7\x90\xd7\x91\xd7\x92\xd7\x93 "
        "\xd7\x90\xd7\x91\xd7\x92\xd7\x93 "
        "\xd7\x90\xd7\x91\xd7\x92\xd7\x93 "
        "\xd7\x90\xd7\x91\xd7\x92\xd7\x93 "
        "\xd7\x90\xd7\x91\xd7\x92\xd7\x93 "
        "\xd7\x90\xd7\x91\xd7\x92\xd7\x93\n12345");
    InputSetValue(state, para);
    Window* win = TestWindowOpen(app, view, 300, 300);
    TestDraw(win);
    const Vec<int>& starts = InputLineStarts(state);
    utassert(len(starts) == 3);
    InputPaintedVisualRow rows[12] = {};
    int count = InputLastVisualRows(state, win, rows, 12);
    int rightRows = 0;
    for (int r = 0; r < count; r++) {
        const auto& row = rows[r];
        bool right = row.lineStart == starts[1];
        if (right) {
            rightRows++;
            utassert(row.text.Right() > state->contentBox.Right() - 14);
        } else {
            utassert(row.text.x < state->contentBox.x + 12);
        }
    }
    utassert(rightRows >= 2);

    Vec<RangeCorners> one;
    int letter = starts[1] + 5;
    if (InputLastRangeCorners(state, win, {letter, letter + 2}, &one) == 1) {
        Point at = {(one[0].topLeft.x + one[0].topRight.x) * 0.5f,
                    (one[0].topLeft.y + one[0].bottomLeft.y) * 0.5f};
        int hit = InputIndexForPosition(state, &win->paint, at.x, at.y, nullptr,
                                        nullptr);
        utassert(hit >= letter && hit <= letter + 2);
    } else {
        utassert(false);
    }
    TestAppFree(app);
}

// element.rs deferred_horizontal_scroll_moves_every_caret.
static void DeferredScrollMovesBothAxesAndEveryCaret() {
    InputView view = InputViewBuildWith(InputKind::Editor, nullptr, 240, 140);
    InputState* s = view.input;
    s->softWrap = false;
    Str row = RepeatChar('W', 90);
    StrBuilder content;
    for (int i = 0; i < 20; ++i) {
        content.Append(row);
        content.AppendChar('\n');
    }
    StrFree(row);
    InputSetValue(s, Str(content.els, len(content)));
    TestDraw(view.win);
    InputFocus(s, view.app, view.win);
    const int offsets[] = {3, 6, 9};
    InputSetSelectedRange(s, view.app, view.win, offsets[0], offsets[0]);
    InputAddCursorAt(s, view.app, view.win, offsets[1]);
    InputAddCursorAt(s, view.app, view.win, offsets[2]);
    InputSetScrollOffset(s, view.app, view.win, {});
    TestDraw(view.win);
    Point original[dimofi(offsets)] = {};
    for (int i = 0; i < dimofi(offsets); ++i) {
        utassert(InputLastCaretPoint(s, view.win, offsets[i], &original[i]));
    }

    InputSetScrollOffset(s, view.app, view.win, {32.25f, 5.f});
    InputSetScrollYF64(s, view.app, view.win, 5.5);
    Point settled = InputScrollOffset(s);
    utassert(settled.x == 0.f && settled.y == 0.f);
    TestDraw(view.win);
    settled = InputScrollOffset(s);
    utassert(settled.x == 32.25f && settled.y == 5.5f);
    for (int i = 0; i < dimofi(offsets); ++i) {
        Point moved = {};
        utassert(InputLastCaretPoint(s, view.win, offsets[i], &moved));
        utassertnear(moved.x, original[i].x - settled.x);
        utassertnear(moved.y, original[i].y - settled.y);
    }
    s->softWrap = true;
    InputSetScrollOffset(s, view.app, view.win, {100.f, 10.f});
    TestDraw(view.win);
    settled = InputScrollOffset(s);
    utassert(settled.x == 0.f && settled.y == 10.f);
    InputViewFree(&view);
}

static void DeferredScrollClampsToTheNewSingleLineWidth() {
    InputView view = InputViewBuildWith(InputKind::Input, nullptr, 160, 50);
    InputState* s = view.input;
    InputFocus(s, view.app, view.win);
    InputSetValue(s, StrL("short"));
    TestDraw(view.win);
    Str wide = RepeatChar('W', 90);
    InputSetValue(s, wide);
    StrFree(wide);
    InputSetScrollOffset(s, view.app, view.win, {40.f, 30.f});
    InputSetSelectedRange(s, view.app, view.win, 0, 0);
    TestDraw(view.win);
    Point settled = InputScrollOffset(s);
    utassert(settled.x == 40.f && settled.y == 0.f);
    Point start = {};
    utassert(InputLastCaretPoint(s, view.win, 0, &start));
    utassertnear(start.x, s->inputBounds.x - settled.x);
    InputSetValue(s, StrL("short"));
    InputSetScrollOffset(s, view.app, view.win, {40.f, 30.f});
    TestDraw(view.win);
    settled = InputScrollOffset(s);
    utassert(settled.x == 0.f && settled.y == 0.f);
    InputViewFree(&view);
}

static void DeferredScrollUsesWidthFromTheRebuiltRowBand() {
    struct View {
        InputState input;
        float viewportH = 60;

        static El* Render(View* self, Ctx* cx) {
            return Div(cx->a)
                ->W(500)
                ->H(self->viewportH)
                ->Child(InputStateFrame(cx, &self->input));
        }
    };
    App* app = TestAppNew();
    auto entity = EntityNew<View>(app);
    View* view = entity.Get(app);
    view->input.kind = InputKind::Textarea;
    view->input.softWrap = false;
    view->input.mode.tabSize = 8;
    Window* win = TestWindowOpen(app, entity, 540, 320);
    TestDraw(win);
    StrBuilder content;
    // The first line wins by byte length. The offscreen line is wider
    // because of its tab stops, including with the headless measurer.
    for (int i = 0; i < 31; ++i) content.AppendChar('e');
    for (int i = 0; i < 7; ++i) content.Append(StrL("\nshort"));
    content.AppendChar('\n');
    int wideStart = len(content);
    content.AppendChar('W');
    for (int i = 0; i < 28; ++i) content.AppendChar('\t');
    content.AppendChar('W');
    InputSetValue(&view->input, Str(content.els, len(content)));
    TestDraw(win);
    utassert(view->input.contentW - view->input.viewW < 15.f);

    view->viewportH = 240;
    InputSetScrollOffset(&view->input, app, win, {60.f, 0.f});
    TestDraw(win);
    utassertnear(InputScrollOffset(&view->input).x, 60.f);
    Point start = {};
    utassert(InputLastCaretPoint(&view->input, win, wideStart, &start));
    utassertnear(start.x, view->input.inputBounds.x - 60.f);
    TestAppFree(app);
}

// element.rs resolves an explicit offset against the viewport and text
// measured in that prepaint, and the request takes priority over the caret.
static void DeferredScrollUsesTheResizedTextareaViewport() {
    struct View {
        InputState input;
        float viewportH = 260;

        static El* Render(View* self, Ctx* cx) {
            return Div(cx->a)
                ->W(240)
                ->H(self->viewportH)
                ->Child(InputStateFrame(cx, &self->input));
        }
    };
    for (bool wrap : {false, true}) {
        App* app = TestAppNew();
        auto view = EntityNew<View>(app);
        View* host = view.Get(app);
        InputState* s = &host->input;
        s->kind = InputKind::Textarea;
        s->softWrap = wrap;
        StrBuilder text;
        for (int i = 0; i < 40; ++i) text.Append(StrL("line\n"));
        int last = len(text);
        InputSetValue(s, Str(text.els, last));
        Window* win = TestWindowOpen(app, view, 280, 320);
        TestDraw(win);

        host->viewportH = 80;
        InputSetScrollYF64(s, app, win, 10000.);
        TestDraw(win);
        utassertnear(s->viewH, 80.f);
        double end = InputContentHeightF64(s) - s->viewH;
        utassert(InputScrollYF64(s) == end);
        Point bottom = {};
        utassert(InputLastCaretPoint(s, win, last, &bottom));
        utassertnear(bottom.y + s->lastLineH, s->inputBounds.Bottom());

        host->viewportH = 240;
        InputSetScrollYF64(s, app, win, 0.);
        InputFocus(s, app, win);
        InputSetSelectedRange(s, app, win, 35, 35);
        TestDraw(win);
        utassert(s->caretWinY <= s->inputBounds.Bottom());
        host->viewportH = 60;
        InputSetScrollYF64(s, app, win, 0.);
        TestDraw(win);
        utassert(InputScrollYF64(s) == 0.);
        utassert(!s->resizeRevealOwned);
        TestAppFree(app);
    }
}

// element.rs large_line_count_coordinates_stay_aligned_past_f32_cliff.
static void LargeEditorKeepsViewportLocalRowGeometry() {
    struct View {
        InputState input;
        static El* Render(View* self, Ctx* cx) {
            return component::Editor::New(cx, StrL("large"), &self->input)
                ->H(180)
                ->Font(15)
                ->Searchable(false)
                ->Folding(false)
                ->IndentGuides(false)
                ->IntoEl();
        }
    };
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<View>(app);
    InputState* s = &view.Get(app)->input;
    s->kind = InputKind::Editor;
    s->mode.kind = LayoutModeKind::CodeEditor;
    s->softWrap = false;
    InputSetLineNumber(s, true, app, nullptr);
    constexpr int lineCount = 850000;
    char* bytes = (char*)malloc(2 * lineCount);
    for (int i = 0; i < lineCount; i++) {
        bytes[2 * i] = 'x';
        bytes[2 * i + 1] = '\n';
    }
    InputSetValue(s, Str(bytes, 2 * lineCount - 1));
    free(bytes);
    Window* win = TestWindowOpen(app, view, 320, 220);
    TestDraw(win);
    const int target = 800000;
    float lineH = s->lastLineH;
    double top = (double)target * lineH + 0.25;
    utassert(top > 16777216.);
    utassert(InputContentHeightF64(s) > top + 180);
    InputSetScrollYF64(s, app, win, top);
    TestDraw(win);
    utassert(InputScrollYF64(s) == top);
    auto rowAt = [&](int line, Bounds* text) {
        InputPaintedVisualRow rows[24] = {};
        int count = InputLastVisualRows(s, win, rows, 24);
        for (int i = 0; i < std::min(count, 24); i++) {
            if (rows[i].lineStart == line * 2) {
                *text = rows[i].text;
                return true;
            }
        }
        return false;
    };
    Bounds first = {}, next = {};
    utassert(rowAt(target + 1, &first));
    utassert(rowAt(target + 2, &next));
    utassertnear(next.y - first.y, lineH);
    utassert(InputIndexForPosition(s, &win->paint, first.x + 1, first.y + 2) ==
             (target + 1) * 2);
    InputScrollByYF64(s, app, win, 0.5);
    TestDraw(win);
    utassert(InputScrollYF64(s) == top + 0.5);
    Bounds moved = {};
    utassert(rowAt(target + 1, &moved));
    utassertnear(first.y - moved.y, 0.5f);
    utassert(
        InputOnScrollWheel(s, app, win, 0, -0.25f, TouchPhase::Moved, false));
    utassert(InputScrollYF64(s) == top + 0.75);
    TestAppFree(app);
}

// state.rs accepts_text_input: losing focus commits the pending IME text
// and ends its undo group before the field takes another edit.
static void LosingFocusEndsImeComposition() {
    InputView view = InputViewBuild();
    InputSetValue(view.input, Str{});
    InputFocus(view.input, view.app, view.win);
    InputReplaceAndMarkText(view.input, view.app, view.win, nullptr, StrL("n"),
                            nullptr);
    InputReplaceAndMarkText(view.input, view.app, view.win, nullptr, StrL("ni"),
                            nullptr);
    Selection marked;
    utassert(InputMarkedRange(view.input, &marked));
    WindowSetFocusId(view.win, 0);
    utassert(!InputMarkedRange(view.input, &marked));
    utassert(view.win->input == nullptr && !view.input->focused);
    utassert(ViewValueIs(view, "ni"));

    InputFocus(view.input, view.app, view.win);
    ViewTypeText(view, "!");
    utassert(ViewValueIs(view, "ni!"));
    ViewAct(view, InputAction::Undo);
    utassert(ViewValueIs(view, "ni"));
    ViewAct(view, InputAction::Undo);
    utassert(ViewValueIs(view, ""));
    InputViewFree(&view);
}

// state.rs test_ctrl_delete_stops_at_whitespace.
static void ForwardWordDeletionStopsAtWhitespaceAndLineBreaks() {
    InputState s;
    s.kind = InputKind::Textarea;
    InputSetValue(&s, StrL("    four leading spaces"));
    utassert(InputNextWordDeleteEndAt(&s, 0, true) == 4);
    utassert(InputNextWordDeleteEndAt(&s, 4, true) == 8);
    utassert(InputNextWordDeleteEndAt(&s, 8, true) == 9);
    utassert(InputNextWordDeleteEndAt(&s, 0, false) == 8);

    InputSetValue(&s, StrL("one\n    two"));
    utassert(InputNextWordDeleteEndAt(&s, 3, true) == 4);
    InputSetValue(&s, StrL("one\r\n  two"));
    utassert(InputNextWordDeleteEndAt(&s, 3, true) == 5);
    InputSetValue(&s, StrL("one  \ntwo"));
    utassert(InputNextWordDeleteEndAt(&s, 3, true) == 5);
    InputSetValue(&s, StrL("\xc2\xa0\xe2\x80\x83"
                           "word"));
    utassert(InputNextWordDeleteEndAt(&s, 0, true) == 5);
    s.masked = true;
    utassert(InputNextWordDeleteEndAt(&s, 0, true) == len(InputValue(&s)));
    s.masked = false;

    InputSetValue(&s, StrL("    four leading spaces"));
    s.selectedRange = SelectionAt(0);
    utassert(InputPerform(&s, nullptr, nullptr,
                          InputAction::DeleteToNextWordEnd, false));
    Str want = PlatWordDeleteStopsAtWhitespace() ? StrL("four leading spaces")
                                                 : StrL(" leading spaces");
    utassert(StrEq(InputValue(&s), want));
}

// input/editor.rs gutter_overrides_and_removal_reach_the_rendered_editor.
static void EditorGutterOverridesApplyOnlyToTheNumberLane() {
    struct View {
        InputState input;
        bool customized = false;

        static El* Render(View* self, Ctx* cx) {
            auto* editor =
                component::Editor::New(cx, StrL("gutter"), &self->input)
                    ->H(180)
                    ->Font(15)
                    ->Searchable(false)
                    ->Folding(false);
            if (self->customized) {
                editor
                    ->GutterStyle(component::GutterStyle{}
                                      .WithGap(12)
                                      .WithLineNumberFontSize(24))
                    ->GutterStyle(component::GutterStyle{}.WithGap(0));
            }
            return editor->IntoEl();
        }
    };
    using component::GutterStyle;
    GutterStyle style = GutterStyle{}.WithGap(1, true).WithLineNumberColor({});
    style.ApplyOverrides(GutterStyle{}.WithGap(0).WithLineNumberFontSize(24));
    utassert(style.hasGap && style.gap == 0 && !style.gapInRems);
    utassert(style.hasLineNumberColor && style.hasFontSize &&
             style.fontSize == 24);

    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<View>(app);
    View* self = view.Get(app);
    InputState* s = &self->input;
    s->kind = InputKind::Editor;
    s->mode.kind = LayoutModeKind::CodeEditor;
    s->softWrap = true;
    InputSetLineNumber(s, true, app, nullptr);
    InputSetValue(s, StrL("first words fill a row and wrap into the next one\n"
                          "second\nthird"));
    Window* win = TestWindowOpen(app, view, 240, 220, 1);
    TestDraw(win);
    float defaultWidth = s->gutterBox.w;
    float defaultOrigin = s->textOriginOffset;
    float bodyHeight = s->lastLineH;
    utassert(defaultWidth > 0);
    utassertnear(defaultOrigin - defaultWidth, 6.f);
    self->customized = true;
    TestDraw(win);
    utassert(s->gutterBox.w > defaultWidth);
    utassertnear(s->textOriginOffset, s->gutterBox.w);
    utassertnear(s->lastLineH, bodyHeight);
    InputPaintedVisualRow rows[8] = {};
    utassert(InputLastVisualRows(s, win, rows, 8) > 0);
    utassert(InputIndexForPosition(s, &win->paint, rows[0].text.x + 0.1f,
                                   rows[0].text.y + 1) == 0);
    self->customized = false;
    TestDraw(win);
    utassertnear(s->gutterBox.w, defaultWidth);
    utassertnear(s->textOriginOffset, defaultOrigin);
    TestAppFree(app);
}

struct EditorCaretHoverView {
    InputState editor;
    InputState other;
    int requests = 0;
    int requestedOffset = -1;
    bool moveDuringRequest = false;
    bool popoverDrawn = false;

    static Str Hover(void* data, Str, int offset) {
        auto* self = (EditorCaretHoverView*)data;
        self->requests++;
        self->requestedOffset = offset;
        if (self->moveDuringRequest) {
            Window* win = self->editor.focusWin;
            InputMoveTo(&self->editor, win->app, win, offset - 1);
            InputMoveTo(&self->editor, win->app, win, offset);
        }
        return StrL("docs");
    }

    static El* Render(EditorCaretHoverView* self, Ctx* cx) {
        El* root = Div(cx->a)->SizeFull()->FlexCol();
        root->Child(component::Input::New(cx, StrL("other"), &self->other)
                        ->IntoEl());
        root->Child(component::Editor::New(cx, StrL("editor"), &self->editor)
                        ->H(300)
                        ->IntoEl());
        self->popoverDrawn =
            FindNamedEl(root, "hover-popover-content") != nullptr;
        return root;
    }
};

// kit/tests/integration/input/hover.rs: focused action dispatch, the caret
// anchor, dismissal and the provider response after a caret round trip.
static void TheEditorShowsHoverAtTheCaret() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<EditorCaretHoverView>(app);
    auto* self = view.Get(app);
    InputState* editor = &self->editor;
    editor->kind = InputKind::Editor;
    Str text = StrL("let value = 1");
    InputSetValue(editor, text);
    HoverProvider{self, &EditorCaretHoverView::Hover}.Install(editor);
    Window* win = TestWindowOpen(app, view, 800, 480, 1);
    KeyChord unused = {};
    utassert(!KeymapAnyBindingForAction(input::ShowHover(), &unused));
    const KeyBinding keys[] = {
        {"ctrl-alt-h", input::ShowHover(), "Input && mode == editor"},
    };
    KeymapBind(keys, dimofi(keys));
    TestFocus(win, editor->focus);
    InputSetSelectedRange(editor, app, win, 6, 6);
    auto assertOpen = [&] {
        utassert(StrEq(editor->hoverText, StrL("docs")));
        utassert(editor->hoverRange.start == 4 && editor->hoverRange.end == 9);
        utassert(self->popoverDrawn && editor->popoverBounds.w > 0 &&
                 editor->popoverBounds.h > 0);
        utassert(FocusHandleIsFocused(win, editor->focus));
    };
    auto assertClosed = [&] {
        utassert(len(editor->hoverText) == 0);
        utassert(!self->popoverDrawn);
    };

    InputAddCursorAt(editor, app, win, 0);
    TestSimulateKeystrokes(win, "ctrl-alt-h");
    utassert(self->requests == 1 && self->requestedOffset == 6);
    assertOpen();
    TestSimulateKeystrokes(win, "ctrl-alt-h");
    utassert(self->requests == 1);
    assertOpen();
    TestSimulateKeystrokes(win, "escape");
    assertClosed();
    utassert(InputCursorCount(editor) == 2);
    utassert(StrEq(InputValue(editor), text));
    utassert(FocusHandleIsFocused(win, editor->focus));
    TestSimulateKeystrokes(win, "escape");
    utassert(InputCursorCount(editor) == 1);

    // Direct action dispatch reaches the editor's registered action too.
    utassert(WindowDispatchAction(win, input::ShowHover()));
    TestDraw(win);
    assertOpen();
    TestFocus(win, self->other.focus);
    assertClosed();
    utassert(!WindowDispatchAction(win, input::ShowHover()));
    int requests = self->requests;
    TestSimulateKeystrokes(win, "ctrl-alt-h");
    utassert(self->requests == requests);
    InputShowHover(editor, app, win);
    TestDraw(win);
    assertOpen();

    TestSimulateInput(win, StrL("x"));
    assertClosed();
    utassert(StrEq(InputValue(editor), StrL("let vaxlue = 1")));
    InputSetValue(editor, text);
    InputSetSelectedRange(editor, app, win, 6, 6);
    TestDraw(win);
    TestSimulateKeystrokes(win, "ctrl-alt-h");
    assertOpen();
    TestSimulateKeystrokes(win, "left");
    assertClosed();
    utassert(StrEq(InputValue(editor), text));
    TestSimulateKeystrokes(win, "right");

    // A caret move dismisses the mouse popover as well. A stationary mouse
    // must not request it again while the editor redraws.
    Bounds word = {};
    bool hasWord = InputRangeToBounds(editor, win, {4, 9}, &word);
    utassert(hasWord && word.w > 0);
    if (hasWord && word.w > 0) {
        TestSimulateMouseMove(win, {word.CenterX(), word.CenterY()});
        TestAdvanceClock(app, 200);
        TestDraw(win);
        assertOpen();
        InputMoveTo(editor, app, win, 5);
        TestAdvanceClock(app, 200);
        TestDraw(win);
        assertClosed();
        InputMoveTo(editor, app, win, 6);
    }

    // This provider answers synchronously. A reentrant move away and back
    // models the cancellation that drops a pending answer in Rust.
    self->moveDuringRequest = true;
    requests = self->requests;
    TestSimulateKeystrokes(win, "ctrl-alt-h");
    utassert(self->requests == requests + 1 && self->requestedOffset == 6);
    utassert(InputCursor(editor) == 6);
    assertClosed();

    requests = self->requests;
    editor->disabled = true;
    InputShowHover(editor, app, win);
    editor->disabled = false;
    editor->imeMarking = true;
    InputShowHover(editor, app, win);
    editor->imeMarking = false;
    utassert(self->requests == requests);
    HoverProvider{}.Install(editor);
    TestSimulateKeystrokes(win, "ctrl-alt-h");
    utassert(self->requests == requests);
    assertClosed();
    utassert(FocusHandleIsFocused(win, editor->focus));
    utassert(StrEq(InputValue(editor), text));
    TestAppFree(app);
}

// input/hover.rs: an_open_hover_keeps_the_text_area_width. The popover
// lays out outside the editor row, so its gap does not narrow the text.
static void AnOpenHoverKeepsTheTextAreaWidth() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<EditorCaretHoverView>(app);
    auto* self = view.Get(app);
    InputState* editor = &self->editor;
    editor->kind = InputKind::Editor;
    InputSetValue(editor, StrL("let value = 1"));
    HoverProvider{self, &EditorCaretHoverView::Hover}.Install(editor);
    Window* win = TestWindowOpen(app, view, 800, 480, 1);
    const KeyBinding keys[] = {
        {"ctrl-alt-h", input::ShowHover(), "Input && mode == editor"},
    };
    KeymapBind(keys, dimofi(keys));
    TestFocus(win, editor->focus);
    InputSetSelectedRange(editor, app, win, 6, 6);
    TestDraw(win);
    float before = editor->inputBounds.w;
    utassert(before > 0);
    TestSimulateKeystrokes(win, "ctrl-alt-h");
    utassert(self->popoverDrawn);
    utassertnear(editor->inputBounds.w, before);
    TestAppFree(app);
}

struct EditorHoverWidthView {
    InputState editor;
    char hover[1008];
    bool drawn = false;

    static Str Hover(void* data, Str, int) {
        return Str(((EditorHoverWidthView*)data)->hover);
    }

    static El* Render(EditorHoverWidthView* self, Ctx* cx) {
        El* root = Div(cx->a)->SizeFull()->FlexCol();
        root->Child(component::Editor::New(cx, StrL("editor"), &self->editor)
                        ->H(300)
                        ->IntoEl());
        self->drawn = FindNamedEl(root, "hover-popover-content") != nullptr;
        return root;
    }
};

static float OpenEditorHoverWidth(const char* text) {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<EditorHoverWidthView>(app);
    auto* self = view.Get(app);
    int n = 0;
    while (text[n] && n < (int)sizeof(self->hover) - 1) {
        self->hover[n] = text[n];
        n++;
    }
    self->hover[n] = 0;
    InputState* editor = &self->editor;
    editor->kind = InputKind::Editor;
    InputSetValue(editor, StrL("let value = 1"));
    HoverProvider{self, &EditorHoverWidthView::Hover}.Install(editor);
    Window* win = TestWindowOpen(app, view, 800, 480, 1);
    const KeyBinding keys[] = {
        {"ctrl-alt-h", input::ShowHover(), "Input && mode == editor"},
    };
    KeymapBind(keys, dimofi(keys));
    TestFocus(win, editor->focus);
    InputSetSelectedRange(editor, app, win, 6, 6);
    TestSimulateKeystrokes(win, "ctrl-alt-h");
    utassert(self->drawn && editor->popoverBounds.w > 0);
    float rems = editor->popoverBounds.w / WindowRemSize(win);
    TestAppFree(app);
    return rems;
}

// input/hover.rs: a_short_hover_shrinks_to_its_text.
static void AShortHoverShrinksToItsText() {
    utassert(OpenEditorHoverWidth("docs") < 16.f);
}

// input/hover.rs: a_long_hover_wraps_at_the_readable_width.
static void ALongHoverWrapsAtTheReadableWidth() {
    char text[1001];
    for (int i = 0; i < 200; i++) {
        text[i * 5 + 0] = 'w';
        text[i * 5 + 1] = 'o';
        text[i * 5 + 2] = 'r';
        text[i * 5 + 3] = 'd';
        text[i * 5 + 4] = ' ';
    }
    text[1000] = 0;
    utassertnear(OpenEditorHoverWidth(text), 32.f);
}

struct EditorHoverDismissProbe {
    InputState editor;

    static El* Render(EditorHoverDismissProbe* self, Ctx* cx) {
        return Div(cx->a)
            ->SizeFull()
            ->Child(component::Editor::New(cx, StrL("editor"), &self->editor)
                        ->H(60)
                        ->IntoEl());
    }
};

static void DismissEditorHoverOnPointerInput(bool exited) {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<EditorHoverDismissProbe>(app);
    InputState* editor = &view.Get(app)->editor;
    InputSetValue(editor, StrL("symbol"));
    HoverProvider hover = {};
    hover.hover = [](void*, Str, int) { return StrL("Documentation."); };
    hover.Install(editor);
    Window* win = TestWindowOpen(app, view, 300, 180);
    InputShowHover(editor, app, win);
    TestDraw(win);
    TestDraw(win);
    Bounds popup = editor->popoverBounds;
    utassert(popup.h > 0 && editor->hoverText.s);
    if (exited) {
        // Windows reports its last in-window point on a direct leave.
        TestSimulateMouseMove(win, {popup.CenterX(), popup.CenterY()});
        utassert(editor->hoverText.s);
        TestDispatchInputRaw(
            win, InputMouseExited(popup.CenterX(), popup.CenterY(), false,
                                  MouseButton::Left, {}));
    } else {
        TestSimulateMouseDown(win, {150, 150}, MouseButton::Left);
    }
    TestDraw(win);
    utassert(!editor->hoverText.s && editor->popoverBounds.h == 0);
    TestAppFree(app);
}

// hover_popover.rs the_hover_popover_closes_on_a_press_outside_it.
static void TheHoverPopoverClosesOnAPressOutsideIt() {
    DismissEditorHoverOnPointerInput(false);
}

// hover_popover.rs the_hover_popover_closes_when_the_pointer_leaves_the_window.
static void TheHoverPopoverClosesWhenThePointerLeavesTheWindow() {
    DismissEditorHoverOnPointerInput(true);
}

struct EditorHoverScrollProbe {
    InputState input;
    El* surface = nullptr;

    static El* Render(EditorHoverScrollProbe* self, Ctx* cx) {
        self->input.popoverTriggerBounds = {262, 8, 16, 16};
        StrBuilder markdown(cx->a);
        markdown.Append(StrL("```rust\nfn demo() {}\n```\n\n"));
        for (int i = 0; i < 24; i++) {
            markdown.Append(StrL("Documentation for this editor symbol.\n\n"));
        }
        El* popup = component::HoverPopover::New(cx, &self->input, {0, 1},
                                                 markdown.TakeStr())
                        ->IntoEl();
        self->surface = FindNamedEl(popup, "hover-popover-content");
        return Div(cx->a)->SizeFull()->Child(popup);
    }
};

static void EditorHoverScrollsInsideTheWindow() {
    App* app = TestAppNew();
    auto view = EntityNew<EditorHoverScrollProbe>(app);
    Window* win = TestWindowOpen(app, view, 300, 180);
    TestDraw(win);
    El* surface = view.Get(app)->surface;
    utassert(surface && surface->first);
    if (surface && surface->first) {
        Bounds bounds = surface->Bounds();
        utassert(bounds.x >= 8 && bounds.Right() <= 292);
        utassert(bounds.y >= 24 && bounds.Bottom() <= 172);
        utassert(surface->first->contentH > surface->first->h);
        TestSimulateScrollWheel(win, {bounds.CenterX(), bounds.CenterY()},
                                {0, -64});
        TestDraw(win);
        surface = view.Get(app)->surface;
        utassert(surface && surface->first && surface->first->scrollY > 0);
    }
    TestAppFree(app);
}

// A field freed between frames: the mouse reads paint.inputs before the next
// frame rebuilds it, so the field must leave the list it was painted into.
namespace {
struct FreedFieldRoot {
    InputState* input = nullptr;

    static El* Render(FreedFieldRoot* self, Ctx* cx) {
        El* root = Div(cx->a)->SizeFull();
        if (self->input) {
            root->Child(component::Input::New(cx, StrL("field"), self->input)
                            ->IntoEl());
        }
        return root;
    }
};
} // namespace

static void AFreedFieldLeavesThePaintedInputs() {
    App* app = TestAppNew();
    Entity<FreedFieldRoot> root = EntityNew<FreedFieldRoot>(app);
    FreedFieldRoot* r = root.Get(app);
    r->input = new InputState();
    Window* win = TestWindowOpen(app, root, 200, 60);
    TestDraw(win);
    utassert(len(win->paint.inputs) == 1);
    delete r->input;
    r->input = nullptr;
    utassert(len(win->paint.inputs) == 0);
    TestAppFree(app);
}

// The same field painted in two windows is in both lists and leaves both.
static void AFieldPaintedInTwoWindowsLeavesBoth() {
    App* app = TestAppNew();
    Entity<FreedFieldRoot> first = EntityNew<FreedFieldRoot>(app);
    Entity<FreedFieldRoot> second = EntityNew<FreedFieldRoot>(app);
    InputState* input = new InputState();
    first.Get(app)->input = input;
    second.Get(app)->input = input;
    Window* a = TestWindowOpen(app, first, 200, 60);
    Window* b = TestWindowOpen(app, second, 200, 60);
    TestDraw(a);
    TestDraw(b);
    utassert(len(a->paint.inputs) == 1);
    utassert(len(b->paint.inputs) == 1);
    delete input;
    first.Get(app)->input = nullptr;
    second.Get(app)->input = nullptr;
    utassert(len(a->paint.inputs) == 0);
    utassert(len(b->paint.inputs) == 0);
    TestAppFree(app);
}

// state.rs test_dragging_after_triple_click_keeps_the_clicked_line.
static void DraggingAfterTripleClickKeepsTheClickedLine() {
    InputView view = InputViewBuildTextarea();
    InputSetValue(view.input, StrL("aaa\nbbb\nccc"));
    Flush(view);
    auto caretAt = [&](int offset) {
        Point at = {};
        utassert(InputLastCaretPoint(view.input, view.win, offset, &at));
        at.x += 0.1f;
        at.y += view.input->lastLineH * 0.5f;
        return at;
    };
    Point above = caretAt(0);
    Point clicked = caretAt(5);
    Point below = caretAt(9);
    TestSimulateMouseDown(view.win, clicked, MouseButton::Left, {}, 3);
    utassert(ViewRangeIs(view, 4, 7));

    TestSimulateMouseMove(view.win, above, true);
    utassert(ViewRangeIs(view, 0, 7));
    utassert(view.input->selectionReversed && InputCursor(view.input) == 0);

    TestSimulateMouseMove(view.win, clicked, true);
    utassert(ViewRangeIs(view, 4, 7));
    TestSimulateMouseMove(view.win, below, true);
    utassert(ViewRangeIs(view, 4, 11));
    utassert(!view.input->selectionReversed && InputCursor(view.input) == 11);
    TestSimulateMouseUp(view.win, below);

    TestSimulateMouseDown(view.win, clicked);
    TestSimulateMouseMove(view.win, above, true);
    utassert(ViewRangeIs(view, 0, 5));
    TestSimulateMouseUp(view.win, above);
    InputViewFree(&view);
}

// state.rs accessibility_projects_the_expanded_state.
static void AccessibilityProjectsTheExpandedState() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    InputState state;
    AccessibilityRole role = AccessibilityRole::ComboBox;
    bool values[] = {true, false};
    for (bool expanded : values) {
        InputSetAccessibility(&state, InputAccessibility::New(&role)
                                          .WithLabel(StrL("Fruit"))
                                          .WithExpanded(expanded));
        El* editor = Input::New(&cx, &state);
        utassert(editor);
        if (!editor) continue;
        utassert(editor->accessibility.role == AccessibilityRole::ComboBox);
        utassert(StrEq(editor->accessibility.label, "Fruit"));
        utassert(editor->accessibility.hasExpanded &&
                 (editor->accessibility.expanded != 0) == expanded);
    }
    InputSetAccessibility(&state, InputAccessibility::New(&role)
                                      .WithLabel(StrL("Fruit")));
    El* closed = Input::New(&cx, &state);
    utassert(closed && !closed->accessibility.hasExpanded);
    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

// state.rs aligned_input_paints_at_the_scrolled_text_origin.
struct AlignedInput {
    InputState input;
    int align = 0;

    static El* Render(AlignedInput* self, Ctx* cx) {
        InputEditorStyle style;
        style.fontSize = 14;
        style.align = self->align;
        return Div(cx->a)->W(120)->H(60)->FlexRow()->Child(
            gpui::Input::New(cx, &self->input, style));
    }
};

static void AlignedInputPaintsAtTheScrolledTextOrigin() {
    App* app = TestAppNew();
    LayoutDirectionSetGlobal(app, LayoutDirection::Rtl);
    auto view = EntityNew<AlignedInput>(app);
    AlignedInput* root = view.Get(app);
    InputState* s = &root->input;
    s->kind = InputKind::Input;
    Window* win = TestWindowOpen(app, view, 120, 60);
    const char* texts[] = {
        "folder/file.txt",
        "01234567890123456789",
        "/documents/quarterly/report.pdf",
        "هذا نص عربي طويل يتجاوز عرض الحقل",
    };
    int overflowing = 0;
    for (const char* text : texts) {
        for (int align = 0; align < 3; align++) {
            for (float target : {0.f, 1000.f}) {
                root->align = align;
                Selection all = {0, len(InputValue(s))};
                InputReplaceAndMarkText(s, app, win, &all, Str(text), nullptr);
                InputSetScrollOffset(s, app, win, {target, 0});
                TestDraw(win);
                float left = s->lastBounds.x;
                float space = std::max(0.f, s->inputBounds.w - s->lastBounds.w);
                if (target == 0) {
                    utassert(s->scrollX == 0);
                } else {
                    utassert(left + s->lastBounds.w <=
                             s->inputBounds.Right() + 1.f);
                }
                if (s->lastBounds.w > s->inputBounds.w) overflowing++;
                float inset = align == 1   ? space / 2.f
                              : align == 2 ? space
                                           : 0.f;
                utassert(fabsf(left -
                               (s->inputBounds.x - s->scrollX + inset)) <= 1.f);

                // Select up to a visible character and hit its edge in the
                // painted line.
                Point center = {s->inputBounds.CenterX(), s->inputBounds
                                                              .CenterY()};
                int index =
                    InputIndexForPosition(s, &win->paint, center.x, center.y);
                InputUnmarkText(s, app, win);
                Selection range = {InputPreviousBoundary(s, index), index};
                InputSetSelectedRange(s, app, win, range.start, range.end);
                InputSetScrollOffset(s, app, win, {target, 0});
                TestDraw(win);
                Point caret = {};
                Bounds selection = {}, ime = {};
                utassert(InputLastCaretPoint(s, win, index, &caret));
                utassert(InputRangeToBounds(s, win, range, &selection));
                utassert(InputImeCandidateBounds(s, win, {index, index}, &ime));
                utassertnear(selection.x + selection.w, caret.x);
                utassertnear(ime.x, caret.x);
                TestSimulateClick(win, {caret.x - 1.f, center.y});
                utassert(s->selectedRange.IsEmpty());
                utassert(InputCursor(s) == index);
            }
        }
    }
    utassert(overflowing > 0);
    TestAppFree(app);
}

static void ReplaceRangesD(const InputView& v, Selection first,
                           const char* firstText) {
    Str text = Str(firstText);
    InputReplaceRanges(v.input, v.app, v.win, &first, &text, 1);
}

static void ReplaceRangesD(const InputView& v, Selection first,
                           const char* firstText, Selection second,
                           const char* secondText) {
    Selection ranges[] = {first, second};
    Str texts[] = {Str(firstText), Str(secondText)};
    InputReplaceRanges(v.input, v.app, v.win, ranges, texts, 2);
}

static int UndoCount(const InputView& v) {
    return len(v.input->undo.undos);
}

// state.rs test_editor_replace_ranges_single_undo_step.
static void EditorReplaceRangesIsASingleUndoStep() {
    InputView view = InputViewNew();
    InputDefaultValue(view.input, StrL("ab cd"));
    auto events = EntityNewState<KeptPreeditEvents>(view.app);
    auto* seen = events.Get(view.app);
    view.input->onChange = ListenTo(events, &KeptPreeditEvents::OnChange);

    InputSelection selected[] = {{{0, 2}, false}, {{3, 5}, false}};
    InputSetSelections(view.input, view.app, view.win, selected, 2);
    ReplaceRangesD(view, {0, 2}, "xxxx", {3, 5}, "y");
    utassert(ViewValueIs(view, "xxxx y"));
    utassert(UndoCount(view) == 1);
    utassert(seen->changes == 1);

    // Callers can restore or override selections after the batch.
    InputSelection caret = {{4, 4}, false};
    InputSetSelections(view.input, view.app, view.win, &caret, 1);
    Vec<InputSelection> now = InputSelections(view.input);
    utassert(len(now) == 1 && now[0].range.start == 4 && now[0].range.end == 4);

    // One undo restores the full pre-batch text and selections.
    ViewAct(view, InputAction::Undo);
    utassert(ViewValueIs(view, "ab cd"));
    now = InputSelections(view.input);
    utassert(len(now) == 2);
    if (len(now) == 2) {
        utassert(now[0].range.start == 0 && now[0].range.end == 2);
        utassert(now[1].range.start == 3 && now[1].range.end == 5);
    }

    // One redo re-applies both edits together.
    ViewAct(view, InputAction::Redo);
    utassert(ViewValueIs(view, "xxxx y"));

    ReplaceRangesD(view, {0, 4}, "hi");
    utassert(ViewValueIs(view, "hi y"));
    ReplaceRangesD(view, {3, 4}, "there");
    utassert(ViewValueIs(view, "hi there"));
    InputViewFree(&view);
}

// state.rs test_editor_replace_ranges_ordering_and_adjacent_inserts.
static void EditorReplaceRangesOrdersAdjacentInserts() {
    InputView view = InputViewNew();
    InputDefaultValue(view.input, StrL("ab cd"));
    // Unsorted ranges apply in pre-edit coordinates.
    ReplaceRangesD(view, {3, 5}, "y", {0, 2}, "xxxx");
    utassert(ViewValueIs(view, "xxxx y"));
    ViewAct(view, InputAction::Undo);
    utassert(ViewValueIs(view, "ab cd"));

    // An empty insertion right before a non-empty edit at the same start.
    ReplaceRangesD(view, {2, 2}, "!", {2, 5}, "Z");
    utassert(ViewValueIs(view, "ab!Z"));
    ViewAct(view, InputAction::Undo);
    utassert(ViewValueIs(view, "ab cd"));
    ViewAct(view, InputAction::Redo);
    utassert(ViewValueIs(view, "ab!Z"));
    ViewAct(view, InputAction::Undo);

    // Multiple empty insertions at the same offset keep the input order.
    ReplaceRangesD(view, {2, 2}, "A", {2, 2}, "B");
    utassert(ViewValueIs(view, "abAB cd"));
    ViewAct(view, InputAction::Undo);
    utassert(ViewValueIs(view, "ab cd"));
    ViewAct(view, InputAction::Redo);
    utassert(ViewValueIs(view, "abAB cd"));
    InputViewFree(&view);
}

// state.rs test_editor_replace_ranges_edge_cases.
static void EditorReplaceRangesEdgeCases() {
    InputView view = InputViewNew();
    InputDefaultValue(view.input, StrL("ab cd"));
    auto events = EntityNewState<KeptPreeditEvents>(view.app);
    auto* seen = events.Get(view.app);
    view.input->onChange = ListenTo(events, &KeptPreeditEvents::OnChange);
    InputSetSelectedRange(view.input, view.app, view.win, 1, 2);

    auto unchanged = [&]() {
        utassert(ViewValueIs(view, "ab cd"));
        utassert(ViewRangeIs(view, 1, 2));
        utassert(UndoCount(view) == 0);
    };
    // An empty batch does nothing.
    InputReplaceRanges(view.input, view.app, view.win, nullptr, nullptr, 0);
    unchanged();
    // Overlapping ranges leave the document unchanged.
    ReplaceRangesD(view, {0, 3}, "X", {2, 5}, "Y");
    unchanged();
    ReplaceRangesD(view, {0, 2}, "X", {0, 2}, "Y");
    unchanged();
    ReplaceRangesD(view, {0, 5}, "X", {2, 2}, "Y");
    unchanged();
    utassert(seen->changes == 0);

    InputSetValue(view.input, StrL("a😀b"));
    // Two parts of the same emoji expand to 1..5 and overlap.
    ReplaceRangesD(view, {1, 2}, "X", {3, 4}, "Y");
    utassert(ViewValueIs(view, "a😀b"));
    utassert(UndoCount(view) == 0);

    // A range inside a character expands to 1..5; one past the end is 6..6.
    ReplaceRangesD(view, {2, 3}, "X", {100, 200}, "!");
    utassert(ViewValueIs(view, "aXb!"));
    utassert(UndoCount(view) == 1);
    ViewAct(view, InputAction::Undo);
    utassert(ViewValueIs(view, "a😀b"));

    // An insertion inside a character snaps left; an inverted range inserts
    // at its clipped start.
    ReplaceRangesD(view, {2, 2}, "[", {5, 1}, "]");
    utassert(ViewValueIs(view, "a[😀]b"));
    ViewAct(view, InputAction::Undo);
    utassert(ViewValueIs(view, "a😀b"));
    InputViewFree(&view);
}

// state.rs test_editor_replace_ranges_atomic_intent_and_disabled_readonly.
static void EditorReplaceRangesIsAtomicAndIgnoresDisabled() {
    InputView view = InputViewNew();
    // One edit is atomic and does not coalesce with typing or itself.
    ViewTypeText(view, "a");
    ReplaceRangesD(view, {1, 1}, "b");
    ReplaceRangesD(view, {2, 2}, "c");
    utassert(ViewValueIs(view, "abc"));
    utassert(UndoCount(view) == 3);
    ViewAct(view, InputAction::Undo);
    utassert(ViewValueIs(view, "ab"));
    ViewAct(view, InputAction::Undo);
    utassert(ViewValueIs(view, "a"));

    // Disabled and readonly still allow programmatic updates, which record
    // no undo.
    InputSetEditability(view.input, true, false);
    ReplaceRangesD(view, {0, 1}, "disabled", {1, 1}, "!");
    utassert(ViewValueIs(view, "disabled!"));
    utassert(UndoCount(view) == 0);

    InputSetEditability(view.input, false, true);
    ReplaceRangesD(view, {0, 8}, "readonly");
    utassert(ViewValueIs(view, "readonly!"));
    utassert(UndoCount(view) == 0);
    InputViewFree(&view);
}

// The caret is in the field, and what is anchored to its offset with it.
static void CheckMaskedCaret(const InputView& v) {
    TestDraw(v.win);
    const InputState* s = v.input;
    int offset = InputCursor(s);
    Point caret = {};
    Bounds bounds = {}, ime = {};
    utassert(s->contentW > s->inputBounds.w);
    utassert(InputLastCaretPoint(s, v.win, offset, &caret));
    utassert(caret.x >= s->inputBounds.x - 0.01f);
    utassert(caret.x + base::PlatCaretWidth() <=
             s->inputBounds.Right() + 0.01f);
    // Where the bullets were drawn, one for each character before the caret.
    utassertnear(caret.x - s->lastBounds.x,
                 MeasureText(&v.win->paint,
                             InputMaskedText(GetTempArena(),
                                             Str(InputValue(s).s, offset)),
                             s->lastFont, 0, false, s->lastFontWord)
                     .w);
    utassert(InputRangeToBounds(s, v.win, {offset, offset}, &bounds));
    utassertnear(bounds.x, caret.x);
    utassert(InputImeCandidateBounds(s, v.win, {offset, offset}, &ime));
    utassertnear(ime.x, caret.x);
    utassert(InputImeCandidateBounds(s, v.win, {0, offset}, &ime));
    utassert(fabsf(ime.x + ime.w - std::max(caret.x, s->lastBounds.x + 1.f)) <
             0.1f);
    utassert(InputIndexForPosition(s, &v.win->paint, caret.x + 0.5f,
                                   caret.y + 1.f) == offset);
}

// state.rs test_masked_input_scrolls_to_the_caret: a masked input lays out
// one bullet per character of the text, so the caret has to be looked up
// there, not at its offset in the text.
static void MaskedInputScrollsToTheCaret() {
    for (int which = 0; which < 2; which++) {
        InputView view = InputViewBuildWith(InputKind::Input, nullptr, 100, 60);
        // Owned: the draws below reuse the temp arena.
        Str text =
            StrDup(which == 0 ? RepeatedText(GetTempArena(), "0123456789", 5)
                              : RepeatedText(GetTempArena(), "aé🦀", 15));
        view.input->masked = true;
        InputSetValue(view.input, text);
        TestDraw(view.win);
        ViewAct(view, InputAction::MoveHome);
        CheckMaskedCaret(view);
        ViewAct(view, InputAction::MoveEnd);
        CheckMaskedCaret(view);
        for (const char* typed : {"x", "é", "🦀"}) {
            ViewTypeText(view, typed);
            CheckMaskedCaret(view);
        }
        TestWriteToClipboard(text);
        ViewAct(view, InputAction::Paste);
        CheckMaskedCaret(view);
        int chars = Utf8CharCount(InputValue(view.input));
        for (int i = 0; i < chars; i++) {
            ViewAct(view, InputAction::MoveLeft);
            CheckMaskedCaret(view);
        }
        utassert(InputCursor(view.input) == 0);
        utassert(view.input->scrollX == 0);
        StrFree(text);
        InputViewFree(&view);
    }
}

// touch.rs masked_touch_selection_puts_a_handle_at_each_end.
static void MaskedTouchSelectionPutsAHandleAtEachEnd() {
    for (const char* text : {"password", "éé🦀🦀🦀🦀"}) {
        InputView view = OpenTouchInput(text);
        view.input->masked = true;
        TestDraw(view.win);
        Point start = TouchCaretAt(view, 0);
        TouchLongPress(view, TouchPhase::Started, start, start);
        TouchLongPress(view, TouchPhase::Ended, start, start);
        utassert(ViewRangeIs(view, 0, len(Str(text))));
        TouchSelectionSnapshot snapshot;
        utassert(TouchSnapshot(view, &snapshot));
        utassert(snapshot.IsEdgeVisible(SelectionEdge::Start));
        utassert(snapshot.IsEdgeVisible(SelectionEdge::End));
        const Bounds& run = view.input->lastBounds;
        utassertnear(snapshot.start.x, run.x);
        utassert(fabsf(snapshot.end.x - run.Right()) < 0.1f);
        InputViewFree(&view);
    }
}

// state.rs test_deleting_nothing_is_not_a_change: Delete at the end, or
// deleting a word or line at either end, changes nothing, so nothing is
// reported and the diagnostics stay.
static void DeletingNothingIsNotAChange() {
    InputView view = InputViewNew();
    InputSetValue(view.input, StrL("hello"));
    Diagnostic word;
    word.range = {0, 5};
    word.message = StrL("unknown word");
    InputPushDiagnostic(view.input, word);
    auto events = EntityNewState<KeptPreeditEvents>(view.app);
    auto* seen = events.Get(view.app);
    view.input->onChange = ListenTo(events, &KeptPreeditEvents::OnChange);

    InputSetSelectedRange(view.input, view.app, view.win, 5, 5);
    ViewAct(view, InputAction::Delete);
    ViewAct(view, InputAction::DeleteToNextWordEnd);
    ViewAct(view, InputAction::DeleteToEndOfLine);
    InputSetSelectedRange(view.input, view.app, view.win, 0, 0);
    ViewAct(view, InputAction::Backspace);
    ViewAct(view, InputAction::DeleteToPreviousWordStart);
    ViewAct(view, InputAction::DeleteToBeginningOfLine);
    utassert(ViewValueIs(view, "hello"));
    utassert(len(view.input->diagnostics) == 1);
    utassert(seen->changes == 0);

    ViewAct(view, InputAction::Delete);
    utassert(seen->changes == 1);
    utassert(ViewValueIs(view, "ello"));
    InputViewFree(&view);
}

// state.rs folds_follow_their_candidates: new candidates decide what stays
// folded, so the lines of a fold they drop or shorten show again while the
// other folds stay closed.
static void FoldsFollowTheirCandidates() {
    InputView view = InputViewNew();
    InputState* s = view.input;
    InputSetValue(s, StrL("a\nb\nc\nd\ne\nf\ng\nh\ni\nj"));
    FoldRange folds[] = {{0, 3}, {4, 9}};
    InputSetFoldCandidates(s, folds, 2);
    InputSetFolded(s, view.app, view.win, 0, true);
    InputSetFolded(s, view.app, view.win, 4, true);
    int lines = InputLinesLen(s);
    // What the next frame does before it reads the map.
    FoldMapRebuild(&s->folds, lines);
    utassert(FoldMapLineHidden(&s->folds, 8));

    folds[1] = {4, 7};
    InputSetFoldCandidates(s, folds, 2);
    FoldMapRebuild(&s->folds, lines);
    utassert(len(s->folds.folded) == 2);
    utassert(s->folds.folded[0].endLine == 3);
    utassert(s->folds.folded[1].startLine == 4 && s->folds.folded[1]
                                                          .endLine == 7);
    utassert(FoldMapLineHidden(&s->folds, 6));
    utassert(!FoldMapLineHidden(&s->folds, 8));

    InputSetFoldCandidates(s, folds, 1);
    FoldMapRebuild(&s->folds, lines);
    utassert(len(s->folds.folded) == 1);
    utassert(FoldMapLineHidden(&s->folds, 1));
    utassert(!FoldMapLineHidden(&s->folds, 6));
    InputViewFree(&view);
}

// diagnostics.rs test_diagnostic_around_others: a long diagnostic is found
// below the short ones inside it.
static void ADiagnosticIsFoundAroundOthers() {
    Str text = RepeatedText(GetTempArena(), "abcdefgh\n", 200);
    DiagnosticSet set(text);
    auto push = [&](int start, int end, Str message) {
        Diagnostic item;
        item.range = {start, end};
        item.message = message;
        set.Push(item);
    };
    push(0, 150 * 9, StrL("outer"));
    for (int line = 0; line < 40; line++) {
        push(line * 9 + 2, line * 9 + 5, fmt("%d", line));
    }
    push(100 * 9 + 2, 100 * 9 + 5, StrL("100"));
    utassert(set.Summary().end == 150 * 9);

    auto messages = [&](Selection range, const char* first,
                        const char* second) {
        const DiagnosticEntry* found[4] = {};
        int n = set.Range(range, found, 4);
        utassert(n == (second ? 2 : 1));
        utassert(found[0] && StrEq(found[0]->diagnostic.message, Str(first)));
        utassert(!second || (found[1] &&
                             StrEq(found[1]->diagnostic.message, Str(second))));
    };
    const DiagnosticEntry* at = set.ForOffset(90 * 9 + 3);
    utassert(at && StrEq(at->diagnostic.message, StrL("outer")));
    messages({90 * 9, 95 * 9}, "outer", nullptr);
    messages({99 * 9, 101 * 9}, "outer", "100");
    messages({0, 9}, "outer", "0");
    utassert(!set.ForOffset(160 * 9));
}

// state.rs test_select_all_after_a_reversed_selection: Select All puts the
// caret at the end, whichever way the selection it replaces was made.
static void SelectAllAfterAReversedSelection() {
    InputView view = InputViewBuildTextarea(
        [](InputState* s, App*) { InputSetValue(s, StrL("one\ntwo")); });
    InputState* s = view.input;
    InputSetSelectedRange(s, view.app, view.win, 3, 3);
    ViewAct(view, InputAction::SelectLeft);
    utassert(InputIsSelectionReversed(s));

    InputSelectAll(s, view.app, view.win);
    utassert(!InputIsSelectionReversed(s));
    utassert(InputCursor(s) == 7);
    utassert(s->preferredColumn == 3);

    ViewAct(view, InputAction::SelectLeft);
    utassert(ViewRangeIs(view, 0, 6));
    InputViewFree(&view);
}

static void CheckCaretInView(const InputView& v) {
    TestDraw(v.win);
    Point caret = {};
    utassert(InputLastCaretPoint(v.input, v.win, InputCursor(v.input), &caret));
    utassert(caret.x >= v.input->inputBounds.x - 0.01f);
    utassert(caret.x + base::PlatCaretWidth() <=
             v.input->inputBounds.Right() + 0.01f);
}

// state.rs test_toggle_masked_keeps_the_caret_in_view: showing or hiding the
// value changes its width. A caret in view stays in view, at the end without
// a gap after it; a field at its start stays there.
static void ToggleMaskedKeepsTheCaretInView() {
    // Each crab is wider than a bullet.
    Arena* arena = ArenaNew();
    Str text = RepeatedText(arena, "🦀", 50);
    InputView view = InputViewBuildWith(InputKind::Input, nullptr, 240, 60);
    InputState* s = view.input;
    s->masked = true;
    InputSetValue(s, text);
    TestDraw(view.win);
    auto toggle = [&]() { s->masked = !s->masked; };
    auto atEnd = [&]() {
        CheckCaretInView(view);
        utassert(fabsf(s->lastBounds.Right() + base::PlatCaretWidth() -
                       s->inputBounds.Right()) < 0.1f);
    };
    ViewAct(view, InputAction::MoveEnd);
    atEnd();
    toggle();
    atEnd();
    toggle();
    atEnd();

    InputMoveTo(s, view.app, view.win, len(text) / 2);
    CheckCaretInView(view);
    for (int i = 0; i < 2; i++) {
        toggle();
        CheckCaretInView(view);
    }

    // A new value shows its start, with the caret out of view at the end.
    InputSetValue(s, text);
    TestDraw(view.win);
    for (int i = 0; i < 2; i++) {
        toggle();
        TestDraw(view.win);
        utassert(InputCursor(s) == len(text));
        utassert(s->scrollX == 0);
    }
    InputViewFree(&view);
    ArenaDelete(arena);
}

// state.rs
// test_set_masked_and_move_in_same_update_keeps_caret_in_view: changing the
// mask and moving the caret in the same update reveals the caret on the next
// draw.
static void SetMaskedAndMoveInOneUpdateKeepsTheCaretInView() {
    Arena* arena = ArenaNew();
    Str text = RepeatedText(arena, "0123456789", 5);
    InputView view = InputViewBuildWith(InputKind::Input, nullptr, 120, 60);
    InputState* s = view.input;
    InputSetValue(s, text);
    TestDraw(view.win);
    s->masked = true;
    ViewAct(view, InputAction::MoveEnd);
    CheckCaretInView(view);

    ViewAct(view, InputAction::MoveHome);
    TestDraw(view.win);
    s->masked = false;
    ViewAct(view, InputAction::MoveEnd);
    CheckCaretInView(view);

    // After a new value the caret is already at the end and out of view.
    InputSetValue(s, text);
    TestDraw(view.win);
    s->masked = true;
    ViewAct(view, InputAction::MoveEnd);
    CheckCaretInView(view);

    // Selecting the whole value brings the end that moved into view.
    s->masked = false;
    ViewAct(view, InputAction::SelectToStart);
    CheckCaretInView(view);
    s->masked = true;
    InputSetSelectedRange(s, view.app, view.win, 0, len(text));
    CheckCaretInView(view);

    // A new value and a new mask without moving keep the start.
    InputSetValue(s, text);
    s->masked = false;
    TestDraw(view.win);
    utassert(InputCursor(s) == len(text));
    utassert(s->scrollX == 0);
    InputViewFree(&view);
    ArenaDelete(arena);
}

// crates/kit/tests/integration/input/constraints.rs protected_after_focus:
// the text did not change while it was protected, so what was pasted before
// can still be undone; the rejected edits left nothing of their own to undo.
static void ProtectedAfterFocusKeepsHistory() {
    for (bool disabled : {false, true}) {
        InputView view = InputViewBuild();
        InputState* s = view.input;
        InputFocus(s, view.app, view.win);
        TestWriteToClipboard(StrL("edit"));
        ViewAct(view, InputAction::Paste);
        utassert(ViewValueIs(view, "edit"));
        InputSetEditability(s, disabled, !disabled);
        TestDraw(view.win);
        ViewTypeText(view, "x");
        ViewAct(view, InputAction::Backspace);
        ViewAct(view, InputAction::Undo);
        utassert(ViewValueIs(view, "edit"));

        InputSetEditability(s, false, false);
        TestDraw(view.win);
        ViewAct(view, InputAction::SelectAll);
        ViewTypeText(view, "R");
        utassert(ViewValueIs(view, "R"));
        ViewAct(view, InputAction::Undo);
        utassert(ViewValueIs(view, "edit"));
        ViewAct(view, InputAction::Undo);
        utassert(ViewValueIs(view, ""));
        ViewAct(view, InputAction::Undo);
        utassert(ViewValueIs(view, ""));
        InputViewFree(&view);
    }
}

struct EmptyCaretView {
    InputState input;
    int align = 0;
    float width = 240;
    El* field = nullptr;

    static El* Render(EmptyCaretView* self, Ctx* cx) {
        InputEditorStyle style;
        style.fontSize = 14;
        style.align = self->align;
        InputState* s = &self->input;
        self->field =
            s->kind == InputKind::Input    ? gpui::Input::New(cx, s, style)
            : s->kind == InputKind::Editor ? gpui::Editor::New(cx, s, style)
                                           : gpui::Textarea::New(cx, s, style);
        return Div(cx->a)->W(self->width)->H(60)->FlexRow()->Child(self->field);
    }
};

struct EmptyCaretTest {
    App* app = nullptr;
    Window* win = nullptr;
    EmptyCaretView* root = nullptr;

    explicit EmptyCaretTest(InputKind kind) {
        app = TestAppNew();
        auto view = EntityNew<EmptyCaretView>(app);
        root = view.Get(app);
        root->input.kind = kind;
        if (kind == InputKind::Editor) MakeCodeEditor(&root->input);
        win = TestWindowOpen(app, view, 240, 60);
    }

    // How far the caret is from the left of the field.
    float Caret(Str placeholder, LayoutDirection direction) {
        InputState* s = &root->input;
        LayoutDirectionSetGlobal(app, direction);
        InputSetPlaceholder(s, placeholder);
        TestDraw(win);
        TestSimulateClick(win, {root->field->x + root->field->w / 2,
                                root->field->y + s->lastLineH / 2});
        TestDraw(win);
        utassert(s->focused && s->selectedRange.end == 0);
        Point caret = {};
        Bounds range = {}, ime = {};
        utassert(InputLastCaretPoint(s, win, 0, &caret));
        utassert(InputRangeToBounds(s, win, {0, 0}, &range));
        utassert(InputImeCandidateBounds(s, win, {0, 0}, &ime));
        utassertnear(range.x, caret.x);
        utassertnear(ime.x, caret.x);
        // A caret at the far right is drawn inside the field.
        float drawn = s->caretX;
        float left = root->field->x;
        if (s->kind == InputKind::Editor) {
            left = s->contentBox.x + s->textOriginOffset;
        }
        float at = caret.x - left;
        float inside = std::min(at, root->field->w - base::PlatCaretWidth());
        utassertnear(drawn, inside);
        utassert(s->scrollX == 0);
        return at;
    }
};

// state.rs test_empty_caret_ignores_the_placeholder.
static void EmptyCaretIgnoresThePlaceholder() {
    Arena* a = ArenaNew();
    LayoutDirection directions[] = {LayoutDirection::Ltr, LayoutDirection::Rtl};
    {
        EmptyCaretTest t(InputKind::Input);
        Str longCue = RepeatedText(a, "بحث ", 400);
        for (Str cue : {StrL(""), StrL("Search"), StrL("بحث"),
                        StrL("بحث Search"), StrL("Search بحث"), longCue}) {
            for (int align = 0; align < 3; align++) {
                t.root->align = align;
                for (LayoutDirection direction : directions) {
                    float x = t.Caret(cue, direction);
                    utassertnear(x, t.root->field->w * (float)align / 2);
                }
            }
        }
        TestAppFree(t.app);
    }
    // Code reads left to right in any layout, and a text area starts at the
    // edge its paragraph reads from.
    for (LayoutDirection direction : directions) {
        EmptyCaretTest code(InputKind::Editor);
        utassert(code.Caret(StrL("بحث\nSearch"), direction) == 0);
        TestAppFree(code.app);
        EmptyCaretTest area(InputKind::Textarea);
        utassert(area.Caret(StrL("Search\nبحث"), direction) == 0);
        utassertnear(area.Caret(StrL("بحث\nSearch"), direction),
                     area.root->field->w);
        TestAppFree(area.app);
    }
    ArenaDelete(a);
}

// kit integration inlay_hints.rs
// an_edit_drops_the_answer_of_a_removed_provider.
static void AnEditDropsTheAnswerOfARemovedProvider() {
    InlayHint hint = TestHint(3, StrL(": x"));
    TestInlayAnswer answer = {&hint, 1};
    InputView view = InlayView(StrL("abcd"), &answer);
    InputSetSelectedRange(view.input, view.app, view.win, 4, 4);
    TestSimulateInput(view.win, StrL("e"));
    // The provider goes away before it is asked, and the next edit has nobody
    // to ask.
    int requests = answer.requests;
    Lsp().InlayHints({}).Install(view.input);
    ViewAct(view, InputAction::SelectAll);
    TestSimulateInput(view.win, StrL("ééé"));
    // Its answer would now be in the middle of a character.
    TestAdvanceClock(view.app, 100);
    TestDraw(view.win);
    utassert(answer.requests == requests);
    utassert(ViewValueIs(view, "ééé"));
    float end = InlayCaret(view, 6).x;
    TestAppFree(view.app);

    InputView plain = InlayView(StrL("ééé"));
    utassertnear(end, InlayCaret(plain, 6).x);
    TestAppFree(plain.app);
}

struct CompletionLinesView {
    InputState input;

    static El* Render(CompletionLinesView* self, Ctx* cx) {
        InputEditorStyle style;
        style.background = Rgba8(255, 0, 0, 255);
        InputState* s = &self->input;
        return Div(cx->a)
            ->SizeFull()
            ->FlexRow()
            ->ClipY()
            ->ScrollX(s->scrollX)
            ->BindInputText(s)
            ->Child(gpui::Editor::New(cx, s, style));
    }
};

struct CompletionLinesPaint {
    Bounds mask = {};
    int rows = 0;

    static void Visit(CompletionLinesPaint* self,
                      const scene::PaintedShape& shape) {
        if (!RgbaEq(shape.color, Rgba8(255, 0, 0, 255))) return;
        self->rows++;
        // A quad snaps to the nearest pixel, and the mask to the one outside.
        utassert(shape.bounds.x <= self->mask.x + 1.f);
        utassert(shape.bounds.Right() >= self->mask.Right() - 1.f);
    }
};

// element.rs the_lines_of_an_inline_completion_cover_the_view_when_scrolled.
static void TheLinesOfAnInlineCompletionCoverTheViewWhenScrolled() {
    Arena* a = ArenaNew();
    App* app = TestAppNew();
    auto view = EntityNew<CompletionLinesView>(app);
    InputState* s = &view.Get(app)->input;
    MakeCodeEditor(s);
    s->softWrap = false;
    Str line = RepeatedText(a, "wide ", 40);
    InputSetValue(s, fmt("%s\n%s", line, line));
    Window* win = TestWindowOpen(app, view, 240, 140);
    InputFocus(s, app, win);
    TestDraw(win);
    s->inlineCompletion.text = StrL("\nghost\nghost");
    s->inlineCompletion.at = 0;
    s->inlineCompletion.asked = true;
    InputSetScrollOffset(s, app, win, {40, 0});
    TestDraw(win);
    scene::FrameBegin(&win->paint);
    TestDraw(win);
    scene::FrameEnd(&win->paint, nullptr);
    utassert(s->scrollX == 40);
    CompletionLinesPaint paint;
    utassert(InputLastTextMask(s, win, &paint.mask));
    scene::VisitPaintedShapes(&win->paint,
                              MkFunc1(&CompletionLinesPaint::Visit, &paint));
    // One for each line below the caret.
    utassert(paint.rows == 2);
    TestAppFree(app);
    ArenaDelete(a);
}

static bool SearchRangesAre(const InputState* s, const Selection* want, int n) {
    const SearchMatcher& m = s->search.matcher;
    if (SearchMatcherLen(&m) != n) return false;
    for (int i = 0; i < n; i++) {
        if (m.ranges[i].start != want[i].start || m.ranges[i].end != want[i]
                                                                         .end)
            return false;
    }
    return true;
}

// state.rs test_regex_search_replaces_each_match_once.
static void RegexSearchReplacesEachMatchOnce() {
    InputView view = InputViewBuildEditor();
    InputState* s = view.input;
    InputSetValue(s, StrL("a1 b2 a3"));
    InputSetSearchQuery(s, view.app, view.win, StrL("([a-z])\\d"), true);
    InputSetSearchRegex(s, view.app, view.win, true);
    // The replacement is a match of its own, which is not replaced again. It
    // is shorter than its template, and the next match is still found right
    // after it.
    const char* steps[] = {"a0 b2 a3", "a0 b0 a3", "a0 b0 a0"};
    for (int i = 0; i < 3; i++) {
        utassert(SearchMatcherCurrentIndex(&s->search.matcher) == i);
        utassert(InputSearchReplaceOne(s, view.app, view.win, StrL("${1}0")));
        utassert(ViewValueIs(view, steps[i]));
    }

    InputSetValue(s, StrL("one\r\n\r\ntwo\r\n"));
    InputSetSearchQuery(s, view.app, view.win, StrL("^.*$"), true);
    utassert(InputSearchReplaceAll(s, view.app, view.win, StrL("<$0>")) == 2);
    utassert(ViewValueIs(view, "<one>\r\n\r\n<two>\r\n"));

    // A pattern that matches no characters has nothing to replace.
    InputSetSearchQuery(s, view.app, view.win, StrL("^"), true);
    utassert(!InputSearchReplaceOne(s, view.app, view.win, StrL("> ")));
    utassert(InputSearchReplaceAll(s, view.app, view.win, StrL("> ")) == 0);
    utassert(ViewValueIs(view, "<one>\r\n\r\n<two>\r\n"));
    InputViewFree(&view);
}

// Replace the matches one by one and then all at once, which have to agree.
static void CheckReplacement(const InputView& view, const char* text,
                             const char* query, const char* replacement,
                             const char* expected) {
    InputState* s = view.input;
    InputSetValue(s, Str(text));
    InputSetSearchQuery(s, view.app, view.win, Str(query), false);
    int count = SearchMatcherLen(&s->search.matcher);
    utassert(count > 0);
    for (int i = 0; i < count; i++) {
        utassert(
            InputSearchReplaceOne(s, view.app, view.win, Str(replacement)));
    }
    utassert(ViewValueIs(view, expected));

    InputSetValue(s, Str(text));
    utassert(InputSearchReplaceAll(s, view.app, view.win, Str(replacement)) ==
             count);
    utassert(ViewValueIs(view, expected));
}

// state.rs test_regex_replacement_expands_capture_groups.
static void RegexReplacementExpandsCaptureGroups() {
    InputView view = InputViewBuildEditor();
    InputState* s = view.input;
    InputSetSearchRegex(s, view.app, view.win, true);
    struct Case {
        const char* text;
        const char* query;
        const char* replacement;
        const char* expected;
    };
    const Case cases[] = {
        {"a=1 b=2", "(\\w)=(\\d)", "$2=$1", "1=a 2=b"},
        {"a=1 b=2", "(?<key>\\w)=(?<n>\\d)", "$n=${key}s", "1=as 2=bs"},
        {"a=1 b=2", "\\w=\\d", "[$0]", "[a=1] [b=2]"},
        // A group that is not in the pattern or not in the match is empty.
        {"a b", "(a)|(b)", "<$1$2$3$no>", "<a> <b>"},
        {"a b", "(a)|(b)", "<$1|$2>", "<a|> <|b>"},
        // A number ends at the last digit that still names a group.
        {"a=1 b=2", "(\\w)=(\\d)", "$1_$2", "a_1 b_2"},
        {"a=1 b=2", "(\\w)=(\\d)", "$12$20", "a210 b220"},
        {"a b", "(a|b)", "$1st ${1}st", "ast ast bst bst"},
        {"a b", "(a|b)", "$$1_ $$$1_", "$1_ $a_ $1_ $b_"},
        {"a b", "(a|b)", "$$1 $ $$$1", "$1 $ $a $1 $ $b"},
        // The groups depend on the text around the match.
        {"xcatx cat", "\\B(cat)\\B|(cat)", "<$1|$2>", "x<cat|>x <|cat>"},
        {"aa\naa", "^(a)|(a)", "<$1|$2>", "<a|><|a>\n<a|><|a>"},
        {"aa\naa", "(a)$|(a)", "<$1|$2>", "<|a><a|>\n<|a><a|>"},
        {"one\r\ntwo\r\n", "^(\\w)(\\w+)$", "$2$1", "neo\r\nwot\r\n"},
        {"one\r\ntwo", "(\\w+)(\\s+)(\\w+)", "$3$2$1", "two\r\none"},
        {"clé=été 键=値🦀", "(\\w+)=(\\w+)", "$2=$1", "été=clé 値=键🦀"},
    };
    for (const Case& one : cases) {
        CheckReplacement(view, one.text, one.query, one.replacement,
                         one.expected);
    }

    // The bounds of a whole word do not shift the group numbers.
    InputSetSearchWholeWord(s, view.app, view.win, true);
    CheckReplacement(view, "cat cats", "(cat)(s)?", "$2-$1", "-cat s-cat");
    InputViewFree(&view);
}

// state.rs test_regex_replacement_expands_capture_groups_in_one_line.
static void RegexReplacementExpandsCaptureGroupsInOneLine() {
    InputView view = InputViewBuild();
    InputSetSearchRegex(view.input, view.app, view.win, true);
    CheckReplacement(view, "é=1 bb=22", "(\\w+)=(\\d+)", "$2=$1$1",
                     "1=éé 22=bbbb");
    InputViewFree(&view);
}

// state.rs test_literal_search_inserts_the_replacement_as_typed.
static void LiteralSearchInsertsTheReplacementAsTyped() {
    InputView view = InputViewBuildEditor();
    InputState* s = view.input;
    CheckReplacement(view, "(a) (a)", "(a)", "$0 $1 ${1} $$",
                     "$0 $1 ${1} $$ $0 $1 ${1} $$");

    // Turning the option off ends the expansion.
    InputSetSearchRegex(s, view.app, view.win, true);
    CheckReplacement(view, "a a", "(a)", "$1$1", "aa aa");
    InputSetSearchRegex(s, view.app, view.win, false);
    CheckReplacement(view, "(a) (a)", "(a)", "$0 $1 ${1} $$",
                     "$0 $1 ${1} $$ $0 $1 ${1} $$");
    InputViewFree(&view);
}

// state.rs test_regex_replace_all_is_one_undo_step_and_keeps_the_cursor.
static void RegexReplaceAllIsOneUndoStepAndKeepsTheCursor() {
    InputView view = InputViewBuildEditor();
    InputState* s = view.input;
    // One replacement is longer than its match and one is shorter.
    InputSetValue(s, StrL("a=1\nb=22222\nlast"));
    int last = StrFind(InputValue(s), StrL("last"));
    InputSetSelectedRange(s, view.app, view.win, last, last);

    InputSetSearchRegex(s, view.app, view.win, true);
    InputSetSearchQuery(s, view.app, view.win, StrL("(\\w)=(\\d)\\d*"), true);
    utassert(InputSearchReplaceAll(s, view.app, view.win, StrL("$1$1$1$1$2")) ==
             2);
    utassert(ViewValueIs(view, "aaaa1\nbbbb2\nlast"));
    last = StrFind(InputValue(s), StrL("last"));
    utassert(RangeIs(*s, last, last));

    UndoB(view);
    utassert(ViewValueIs(view, "a=1\nb=22222\nlast"));
    RedoB(view);
    utassert(ViewValueIs(view, "aaaa1\nbbbb2\nlast"));
    InputViewFree(&view);
}

// state.rs test_open_search_finds_the_selected_text_with_regex_on.
static void OpenSearchFindsTheSelectedTextWithRegexOn() {
    InputView view = InputViewBuildEditor();
    InputState* s = view.input;
    s->searchable = true;
    InputSetValue(s, StrL("f(x)\r\n\ty f(x)\r\n\ty"));
    InputSetSearchRegex(s, view.app, view.win, true);
    InputSetSelectedRange(s, view.app, view.win, 0, 8);
    InputOpenSearch(s, view.app, view.win, false);
    utassert(StrEq(s->search.query, StrL("f\\(x\\)\\r\\n\\ty")));
    const Selection want[] = {{0, 8}, {9, 17}};
    utassert(SearchRangesAre(s, want, 2));

    // The same selection keeps the current match.
    Selection next = {};
    InputSearchNext(s, view.app, view.win, &next);
    InputOpenSearch(s, view.app, view.win, false);
    utassert(StrEq(SearchMatcherLabel(GetTempArena(), &s->search.matcher),
                   StrL("2/2")));
    InputViewFree(&view);
}

// state.rs test_search_changes_look_at_text_edited_while_closed.
static void SearchChangesLookAtTextEditedWhileClosed() {
    InputView view = InputViewBuildEditor();
    InputState* s = view.input;
    InputSetSearchQuery(s, view.app, view.win, StrL("b.r"), true);
    InputCloseSearch(s, view.app, view.win);

    InputSetValue(s, StrL("ab.r b.r bar"));
    InputSetSearchWholeWord(s, view.app, view.win, true);
    const Selection whole[] = {{5, 8}};
    utassert(SearchRangesAre(s, whole, 1));

    InputSetValue(s, StrL("bar abar b.r"));
    InputSetSearchRegex(s, view.app, view.win, true);
    const Selection regex[] = {{0, 3}, {9, 12}};
    utassert(SearchRangesAre(s, regex, 2));

    InputSetValue(s, StrL("a foo"));
    InputSetSearchQuery(s, view.app, view.win, StrL("f.+"), true);
    const Selection query[] = {{2, 5}};
    utassert(SearchRangesAre(s, query, 1));
    InputViewFree(&view);
}

// The styled editor of the kit's integration tests.
struct StyledEditorView {
    InputState editor;

    static El* Render(StyledEditorView* self, Ctx* cx) {
        return Div(cx->a)
            ->SizeFull()
            ->Child(component::Editor::New(cx, StrL("editor"), &self->editor)
                        ->IntoEl());
    }
};

static Window* StyledEditorOpen(App* app, const char* text, InputState** out) {
    component::Init(app);
    auto entity = EntityNew<StyledEditorView>(app);
    InputState* s = &entity.Get(app)->editor;
    MakeCodeEditor(s);
    s->searchable = true;
    InputSetValue(s, Str(text));
    Window* win = TestWindowOpen(app, entity, 900, 600, 1);
    InputFocus(s, app, win);
    InputSetSelectedRange(s, app, win, 0, 0);
    TestDraw(win);
    *out = s;
    return win;
}

struct ColorSeen {
    Rgba color = {};
    bool seen = false;

    static void Visit(ColorSeen* self, const scene::PaintedShape& shape) {
        if (RgbaEq(shape.color, self->color)) self->seen = true;
    }
};

static bool FramePaintsColor(Window* win, Rgba color) {
    scene::FrameBegin(&win->paint);
    TestDraw(win);
    scene::FrameEnd(&win->paint, nullptr);
    ColorSeen seen;
    seen.color = color;
    scene::VisitPaintedShapes(&win->paint, MkFunc1(&ColorSeen::Visit, &seen),
                              true);
    return seen.seen;
}

// kit editor.rs
// search_regex_key_keeps_the_field_focused_while_a_pattern_is_typed.
static void SearchRegexKeyKeepsTheFieldFocusedWhileAPatternIsTyped() {
    App* app = TestAppNew();
    InputState* s = nullptr;
    Window* win = StyledEditorOpen(app, "a.b axb a.b", &s);
    Rgba danger = ThemeNow(app).danger;
    TestSimulateKeystrokes(win, "secondary-f");
    struct Row {
        const char* typed;
        const char* label;
        bool invalid;
    };
    const Row rows[] = {
        {"a.b", "1/2", false},
        {"[", "0/0", true},
        {"[z]", "0/0", false},
        {"a.b", "1/3", false},
    };
    for (const Row& row : rows) {
        TestSimulateKeystrokes(win, "secondary-a");
        TestSimulateInput(win, Str(row.typed));
        utassert(StrEq(s->search.query, Str(row.typed)));
        utassert(StrEq(SearchMatcherLabel(GetTempArena(), &s->search.matcher),
                       Str(row.label)));
        utassert(SearchMatcherIsInvalid(&s->search.matcher) == row.invalid);
        utassert(FramePaintsColor(win, danger) == row.invalid);
        if (!SearchSessionIsRegex(&s->search)) {
            TestSimulateKeystrokes(
                win, PlatSecondaryIsCommand() ? "cmd-alt-r" : "alt-r");
            utassert(SearchSessionIsRegex(&s->search));
        }
    }
    utassert(StrEq(InputValue(s), StrL("a.b axb a.b")));
    TestAppFree(app);
}

// kit editor.rs search_regex_panel_keeps_a_pattern_of_several_lines.
static void SearchRegexPanelKeepsAPatternOfSeveralLines() {
    App* app = TestAppNew();
    InputState* s = nullptr;
    Window* win = StyledEditorOpen(app, "foo foobar foobar", &s);
    Str pattern = StrL("(?x)foo # comment\nbar");
    InputSetSearchRegex(s, app, win, true);
    InputSetSearchQuery(s, app, win, pattern, true);
    Selection next = {};
    utassert(InputSearchNext(s, app, win, &next));
    InputOpenSearch(s, app, win, true);
    TestRunUntilParked(app);
    TestDraw(win);
    utassert(StrEq(s->search.query, pattern));
    TestSimulateKeystrokes(win, "tab");
    TestSimulateInput(win, StrL("-"));
    TestDispatchAction(win, input::ReplaceNext());
    utassert(StrEq(InputValue(s), StrL("foo foobar -")));

    // Without its line break, the comment would hide what is not valid.
    InputSetSearchQuery(s, app, win, StrL("(?x)foo # comment\n["), true);
    TestDraw(win);
    utassert(StrEq(s->search.query, StrL("(?x)foo # comment\n[")));
    utassert(SearchMatcherIsInvalid(&s->search.matcher));
    TestAppFree(app);
}

static bool ClickNamedButton(Window* win, const char* label) {
    Vec<TestElementSnapshot> matches;
    TestTryFindAll(win, {}, &matches, nullptr);
    for (const TestElementSnapshot& node : matches) {
        if (node.semantic &&
            node.semantic->info.role == AccessibilityRole::Button &&
            StrEq(node.semantic->info.label, Str(label))) {
            Bounds b =
                node.target ? node.target->bounds : node.semantic->bounds;
            TestSimulateClick(win, {b.x + b.w / 2, b.y + b.h / 2});
            return true;
        }
    }
    return false;
}

// kit editor.rs search_regex_replacement_expands_groups_and_undoes_in_one_step.
static void SearchRegexReplacementExpandsGroupsAndUndoesInOneStep() {
    App* app = TestAppNew();
    InputState* s = nullptr;
    Window* win = StyledEditorOpen(app, "a=1 b=2 c=3", &s);
    TestSimulateKeystrokes(win,
                           PlatSecondaryIsCommand() ? "cmd-up" : "ctrl-home");
    TestSimulateKeystrokes(win,
                           PlatSecondaryIsCommand() ? "cmd-shift-f" : "ctrl-h");
    TestRunUntilParked(app);
    TestDraw(win);
    TestSimulateKeystrokes(win,
                           PlatSecondaryIsCommand() ? "cmd-alt-r" : "alt-r");
    TestSimulateInput(win, StrL("(\\w)=(\\d)"));
    TestRunUntilParked(app);
    utassert(SearchMatcherLen(&s->search.matcher) == 3);
    TestSimulateKeystrokes(win, "tab");
    TestSimulateInput(win, StrL("$2:$1"));
    TestDraw(win);
    utassert(ClickNamedButton(win, "Replace"));
    utassert(StrEq(InputValue(s), StrL("1:a b=2 c=3")));
    TestDraw(win);
    utassert(ClickNamedButton(win, "Replace All"));
    utassert(StrEq(InputValue(s), StrL("1:a 2:b 3:c")));
    // The close button is an icon. Closing puts the caret back in the editor,
    // which is what the undo below needs.
    InputCloseSearch(s, app, win);
    InputFocus(s, app, win);
    TestDraw(win);
    TestSimulateKeystrokes(win, "secondary-z");
    utassert(StrEq(InputValue(s), StrL("1:a b=2 c=3")));
    TestSimulateKeystrokes(win, "secondary-z");
    utassert(StrEq(InputValue(s), StrL("a=1 b=2 c=3")));
    TestAppFree(app);
}

// kit editor.rs
// search_panel_finds_a_selection_of_several_lines_until_its_field_is_edited,
// and the end of overlay.rs reopening_search_selects_the_query_again.
static void SearchPanelFindsASelectionOfSeveralLines() {
    App* app = TestAppNew();
    InputState* s = nullptr;
    Window* win = StyledEditorOpen(app, "a\n\tb ab", &s);
    InputSetSelectedRange(s, app, win, 0, 4);
    TestSimulateKeystrokes(win, "secondary-f");
    TestDraw(win);
    const Selection both[] = {{0, 4}};
    utassert(SearchRangesAre(s, both, 1));
    // The one-line field already shows this text.
    TestSimulateInput(win, StrL("ab"));
    const Selection last[] = {{5, 7}};
    utassert(SearchRangesAre(s, last, 1));

    // The field would look empty with a line break and a tab alone.
    TestSimulateKeystrokes(win, "escape");
    InputSetSelectedRange(s, app, win, 1, 3);
    TestSimulateKeystrokes(win, "secondary-f");
    TestDraw(win);
    utassert(s->search.open);
    utassert(len(s->search.query) == 0);
    utassert(SearchMatcherIsEmpty(&s->search.matcher));

    // A query cleared from code clears the field, which must not put the old
    // one back.
    TestSimulateInput(win, StrL("ab"));
    InputState* field = win->input;
    utassert(field != s && StrEq(InputValue(field), StrL("ab")));
    InputSetSearchQuery(s, app, win, Str{}, true);
    TestDraw(win);
    utassert(len(InputValue(field)) == 0);
    utassert(len(s->search.query) == 0);
    TestAppFree(app);
}

// The lines of the field as they are drawn, and whether they all fit in it.
struct DrawnField {
    Vec<Str> rows;
    bool fit = true;

    DrawnField(EmptyCaretTest& t, float width) {
        t.root->width = width;
        AppInvalidate(t.win);
        TestDraw(t.win);
        TestDraw(t.win);
        El* field = t.root->field;
        utassertnear(field->w, width);
        for (El* child = field->first; child; child = child->next) {
            El* text = child->kind == ElKind::Text ? child : child->first;
            if (!text) continue;
            float x = text->x + text->paintDx;
            fit = fit && x >= field->x - 0.01f &&
                  x + text->w <= field->x + width + 1.f;
            Str rest = text->text;
            for (;;) {
                int newline = StrFind(rest, StrL("\n"));
                VecAppend(rows, newline < 0 ? rest : Str(rest.s, newline));
                if (newline < 0) break;
                rest = Str(rest.s + newline + 1, len(rest) - newline - 1);
            }
        }
    }
    bool Is(const char* want) const {
        return len(rows) == 1 && StrEq(rows[0], Str(want));
    }
    // Whether the row is the start of `text` and an ellipsis.
    bool IsCut(int row, Str text) const {
        if (row >= len(rows)) return false;
        int kept = len(rows[row]) - 3;
        return kept > 0 && kept < len(text) &&
               StrEndsWith(rows[row], StrL("…")) &&
               StrEq(Str(rows[row].s, kept), Str(text.s, kept));
    }
};

static const El* FindTextStarting(const El* root, Str start) {
    if (!root) return nullptr;
    if (root->kind == ElKind::Text && StrStartsWith(root->text, start)) {
        return root;
    }
    for (const El* child = root->first; child; child = child->next) {
        if (const El* hit = FindTextStarting(child, start)) return hit;
    }
    return nullptr;
}

// state.rs test_single_line_placeholder_with_line_breaks. A single line
// draws each line break of its placeholder as one space.
static void TestSingleLinePlaceholderWithLineBreaks() {
    InputView v = InputViewBuild([](InputState* s, App*) {
        InputSetPlaceholder(s, StrL("Name\nor\r\nnumber"));
    });
    TestDraw(v.win);
    InputTestRoot* root = v.root.Get(v.app);
    utassert(root && root->field);
    const El* drawn = nullptr;
    if (root && root->field) {
        drawn = FindTextStarting(root->field, StrL("Name"));
    }
    utassert(drawn && StrEq(drawn->text, StrL("Name or number")));
    utassert(v.input &&
             StrEq(v.input->placeholder, StrL("Name\nor\r\nnumber")));
    InputViewFree(&v);
}

// state.rs test_long_placeholder_ends_in_an_ellipsis.
static void LongPlaceholderEndsInAnEllipsis() {
    EmptyCaretTest t(InputKind::Input);
    InputState* s = &t.root->input;
    const char* arabic = "ابحث عن اسم أو رقم هاتف";
    const struct {
        const char* placeholder;
        LayoutDirection direction;
    } cases[] = {
        {"Search by name or number", LayoutDirection::Ltr},
        {arabic, LayoutDirection::Ltr},
        {arabic, LayoutDirection::Rtl},
    };
    // Shortening drops punctuation, so a pattern made of it is cut instead.
    for (const char* pattern :
         {"(___) ___-____", "-- / -- / ----", "********"}) {
        InputSetPlaceholder(s, Str(pattern));
        utassert(DrawnField(t, 50).Is(pattern));
    }
    InputSetPlaceholder(s, StrL("ab, ,,,,,,,,,,,,,,,,,,,,,,,,,,,,"));
    utassert(DrawnField(t, 100).Is("ab…"));

    for (const auto& test : cases) {
        LayoutDirectionSetGlobal(t.app, test.direction);
        InputSetPlaceholder(s, Str(test.placeholder));
        for (int align = 0; align < 3; align++) {
            t.root->align = align;
            DrawnField narrow(t, 100);
            utassert(len(narrow.rows) == 1 && narrow.fit);
            utassert(narrow.IsCut(0, Str(test.placeholder)));
            // Without room for a letter it is cut, and with room it is whole.
            utassert(DrawnField(t, 0).Is(test.placeholder));
            DrawnField whole(t, 600);
            utassert(whole.Is(test.placeholder) && whole.fit);
        }
    }
    utassert(StrEq(s->placeholder, Str(arabic)));
    LayoutDirectionSetGlobal(t.app, LayoutDirection::Ltr);
    t.root->align = 0;

    // The pattern of a mask stays whole.
    InputSetMaskPattern(s, MaskPatternNew(StrL("+1 (999) 999-9999")));
    utassert(DrawnField(t, 50).Is("+1 (___) ___-____"));

    const char* typed = "Typed text wider than the field";
    InputSetMaskPattern(s, {});
    InputSetValue(s, Str(typed));
    utassert(DrawnField(t, 100).Is(typed));

    // IME preedit in an empty field is never shortened either, and cancelling
    // it brings back the shortened placeholder.
    InputSetValue(s, StrL(""));
    InputSetPlaceholder(s, StrL("Search by name or number"));
    const char* preedit = "Composed text wider than the field";
    InputReplaceAndMarkText(s, t.app, t.win, nullptr, Str(preedit), nullptr);
    utassert(DrawnField(t, 100).Is(preedit));
    InputReplaceAndMarkText(s, t.app, t.win, nullptr, StrL(""), nullptr);
    utassert(DrawnField(t, 100).IsCut(0, StrL("Search by name or number")));
    TestAppFree(t.app);

    // Each line of a text area's placeholder has the width to itself.
    for (InputKind kind : {InputKind::Textarea, InputKind::Editor}) {
        EmptyCaretTest area(kind);
        InputSetPlaceholder(&area.root->input,
                            StrL("Notes\n\nWrite them down here"));
        if (kind == InputKind::Editor) {
            area.root->width = 160;
            TestDraw(area.win);
            TestDraw(area.win);
            const El* cue = FindTextStarting(area.root->field, StrL("Notes"));
            utassert(cue && StrStartsWith(cue->text, StrL("Notes\n\nWr")));
            utassert(cue && StrEndsWith(cue->text, StrL("…")));
            utassert(cue && cue->x + cue->w <= area.root->field->x + 161.f);
            TestAppFree(area.app);
            continue;
        }
        DrawnField lines(area, 100);
        utassert(len(lines.rows) == 3 && lines.fit);
        if (len(lines.rows) == 3) {
            utassert(StrEq(lines.rows[0], StrL("Notes")));
            utassert(len(lines.rows[1]) == 0);
            utassert(lines.IsCut(2, StrL("Write them down here")));
        }
        DrawnField whole(area, 600);
        utassert(len(whole.rows) == 3 &&
                 StrEq(whole.rows[2], StrL("Write them down here")));

        // A text area keeps its placeholder's direction even if shortening
        // drops the first strong letter.
        Str digits = StrL("12345678901234567890 ابحث عن اسم");
        InputSetPlaceholder(&area.root->input, digits);
        DrawnField cut(area, 100);
        utassert(cut.IsCut(0, digits) && cut.fit);
        utassert(StrStartsWith(cut.rows[0], StrL("1234")));
        El* field = area.root->field;
        El* text = field->first->first;
        utassert(text && fabsf(text->x + text->w - field->x - 100) < 1.f);
        TestAppFree(area.app);
    }
}

// Two hints that say `42`, after the words of `alpha beta`. The one marked in
// its `data` has a color of its own.
struct InlayValues {
    Rgba color = {};
    int marked = 0;
    int requests = 0;
    // The columns of the hints it was asked to color, one bit each.
    uint32_t askedAbout = 0;

    static int Fetch(void* data, Str text, Selection, InlayHint* out, int cap) {
        auto* self = (InlayValues*)data;
        self->requests++;
        int ends[2] = {len(text) - 5, len(text)};
        for (int i = 0; i < 2 && i < cap; i++) {
            out[i] = TestHint(ends[i], StrL("42"), InlayHintKind::Other);
            out[i].paddingLeft = true;
            out[i].data = self->marked == i;
        }
        return 2;
    }
    static bool Color(void* data, const InlayHint& hint, App*, Rgba* color) {
        auto* self = (InlayValues*)data;
        self->askedAbout |= 1u << hint.position.column;
        utassert(StrEq(hint.label, StrL("42")));
        if (!hint.data) return false;
        *color = self->color;
        return true;
    }
    uint32_t TakeAsked() {
        uint32_t asked = askedAbout;
        askedAbout = 0;
        return asked;
    }
    InlayHintProvider Provider() { return {this, &Fetch, &Color}; }
};

struct InlayColorView {
    InputState editor;
    El* field = nullptr;

    static El* Render(InlayColorView* self, Ctx* cx) {
        InputEditorStyle style;
        style.mutedForeground = {90, 91, 92, 255};
        self->field = Editor::New(cx, &self->editor, style);
        return Div(cx->a)->SizeFull()->Child(self->field);
    }
};

static int CollectHintColors(const El* root, Rgba* out, int n) {
    if (!root) return n;
    if (root->kind == ElKind::Text && StrEq(root->text, StrL(" 42"))) {
        if (n < 2) out[n] = root->style.color;
        n++;
    }
    for (const El* child = root->first; child; child = child->next) {
        n = CollectHintColors(child, out, n);
    }
    return n;
}

struct InlayColorTest {
    App* app = nullptr;
    Window* win = nullptr;
    InlayColorView* view = nullptr;
    InputState* s = nullptr;

    explicit InlayColorTest(InlayValues* provider) {
        app = TestAppNew();
        auto entity = EntityNew<InlayColorView>(app);
        view = entity.Get(app);
        s = &view->editor;
        MakeCodeEditor(s);
        s->mode.lineNumber = false;
        InputSetValue(s, StrL("alpha beta"));
        Lsp().InlayHints(provider->Provider()).Install(s);
        win = TestWindowOpen(app, entity, 400, 140);
        TestDraw(win);
    }
    ~InlayColorTest() { TestAppFree(app); }

    void Draw() {
        AppInvalidate(win);
        TestDraw(win);
    }
    void Answer() {
        TestAdvanceClock(app, 101);
        Draw();
    }
    // The colors of the two hints in the last frame.
    bool ColorsAre(Rgba first, Rgba second) const {
        Rgba got[2] = {};
        return CollectHintColors(view->field, got, 0) == 2 &&
               RgbaEq(got[0], first) && RgbaEq(got[1], second);
    }
};

static const Rgba kHintGreen = {0, 128, 0, 255};
static const Rgba kHintBlue = {0, 0, 255, 255};
static const Rgba kHintMuted = {90, 91, 92, 255};

// element.rs inlay_hints_take_the_color_of_their_provider.
static void InlayHintsTakeTheColorOfTheirProvider() {
    InlayValues provider;
    provider.color = kHintGreen;
    InlayColorTest t(&provider);
    t.Answer();
    utassert(t.ColorsAre(kHintGreen, kHintMuted));

    // A redraw is enough for another color.
    int requests = provider.requests;
    provider.color = kHintBlue;
    t.Draw();
    utassert(t.ColorsAre(kHintBlue, kHintMuted));
    t.s->disabled = true;
    t.Draw();
    utassert(
        t.ColorsAre(RgbaOpacity(kHintBlue, .5f), RgbaOpacity(kHintMuted, .5f)));
    t.s->disabled = false;
    t.Answer();
    utassert(t.ColorsAre(kHintBlue, kHintMuted));
    utassert(provider.requests == requests);

    // Only `data` changes here, not what the hints say, nor the room they take.
    float width = t.s->inlayHints->items[1].width;
    utassert(width > 0);
    provider.marked = 1;
    Lsp lsp;
    lsp.state = t.s;
    lsp.Update();
    t.Draw();
    t.Answer();
    utassert(provider.requests == requests + 1);
    utassert(t.ColorsAre(kHintMuted, kHintBlue));
    utassert(t.s->inlayHints->items[1].width == width);
}

// element.rs a_provider_colors_only_the_hints_of_its_own_last_answer.
static void AProviderColorsOnlyTheHintsOfItsOwnLastAnswer() {
    InlayValues first;
    first.color = kHintGreen;
    InlayColorTest t(&first);
    t.Answer();
    utassert(t.ColorsAre(kHintGreen, kHintMuted));
    const uint32_t before = 1u << 5 | 1u << 10;
    utassert(first.TakeAsked() == before);

    // Until the answer to an edit, the provider is asked about the hints of
    // the last one. They moved with the text, but have the positions that it
    // gave them.
    Selection start = {0, 0};
    InputReplaceTextInRange(t.s, t.app, t.win, &start, StrL("x"));
    const Vec<InputInlay>& items = t.s->inlayHints->items;
    utassert(len(items) == 2 && items[0].offset == 6 && items[1].offset == 11);
    t.Draw();
    utassert(t.ColorsAre(kHintGreen, kHintMuted));
    utassert(first.TakeAsked() == before);

    // Another provider starts without hints, so it is not asked about these.
    InlayValues second;
    second.color = kHintBlue;
    Lsp().InlayHints(second.Provider()).Install(t.s);
    t.Draw();
    utassert(len(items) == 0 && second.TakeAsked() == 0);
    t.Answer();
    utassert(t.ColorsAre(kHintBlue, kHintMuted));
    utassert(second.TakeAsked() == (1u << 6 | 1u << 11));
    Lsp().InlayHints({}).Install(t.s);
    t.Draw();
    utassert(first.TakeAsked() == 0 && second.TakeAsked() == 0);
}

// textarea.rs auto_grow_textarea_scrolls_in_a_limited_height: a field limited
// to fewer rows than its text scrolls to the last row.
static void AutoGrowTextareaScrollsInALimitedHeight() {
    struct Host {
        InputState input;
        bool softWrap = true;
        float height = 0;
        float minHeight = 0;
        float maxHeight = 0;
        Bounds box = {};
        El* text = nullptr;

        static El* Render(Host* self, Ctx* cx) {
            auto* area =
                component::Textarea::New(cx, StrL("limited"), &self->input)
                    ->SoftWrap(self->softWrap);
            if (self->height > 0) area->H(self->height);
            El* box = area->IntoEl()->BoundsOut(&self->box);
            if (self->minHeight > 0) box->MinH(self->minHeight);
            if (self->maxHeight > 0) box->MaxH(self->maxHeight);
            self->text = box->first;
            return Div(cx->a)->W(240)->FlexCol()->Child(box);
        }
    };

    for (bool softWrap : {true, false}) {
        // Limited by `max_h`, and by `h`.
        for (bool fixed : {false, true}) {
            App* app = TestAppNew();
            component::Init(app);
            auto entity = EntityNew<Host>(app);
            Host* host = entity.Get(app);
            host->softWrap = softWrap;
            (fixed ? host->height : host->maxHeight) = 80;
            InputState* s = &host->input;
            s->kind = InputKind::Textarea;
            TextareaSetAutoGrow(s, 1, 10);
            InputDefaultValue(s, StrL("1\n2\n3\n4\n5\n6\n7\n8"));
            Window* win = TestWindowOpen(app, entity, 400, 300, 1);
            TestDraw(win);
            TestDraw(win);
            float line = s->lastLineH;
            utassertnear(host->box.h, 80);
            utassert(s->viewH > line && s->viewH < 80);
            utassertnear((float)s->contentH, 8 * line);

            TestSimulateScrollWheel(win, {host->box.x + 20, host->box.y + 40},
                                    {0, -1000});
            TestDraw(win);
            TestDraw(win);
            // The last row is in view, at the bottom of the text area.
            utassertnear((float)s->scrollY + s->viewH, 8 * line);
            Point last = {};
            utassert(InputLastCaretPoint(s, win, 14, &last));
            utassert(last.y + line <= host->box.Bottom() && last.y > host->box
                                                                         .y);
            TestAppFree(app);
        }
        // Short text starts at the top of a taller field.
        App* app = TestAppNew();
        component::Init(app);
        auto entity = EntityNew<Host>(app);
        Host* host = entity.Get(app);
        host->softWrap = softWrap;
        host->minHeight = 100;
        InputState* s = &host->input;
        s->kind = InputKind::Textarea;
        TextareaSetAutoGrow(s, 1, 10);
        for (const char* value : {"1", "1\n2\n3\n4\n5\n6"}) {
            InputSetValue(s, Str(value));
            Window* win = TestWindowOpen(app, entity, 400, 300, 1);
            TestDraw(win);
            TestDraw(win);
            Point first = {};
            utassert(InputLastCaretPoint(s, win, 0, &first));
            utassert(first.y - host->box.y < s->lastLineH);
            if (len(InputValue(s)) == 1) utassertnear(host->box.h, 100);
        }
        TestAppFree(app);
    }
}

// state.rs test_auto_grow_accepts_a_maximum_below_the_minimum.
static void AutoGrowAcceptsAMaximumBelowTheMinimum() {
    InputView view = InputViewBuildTextarea(
        [](InputState* s, App*) { TextareaSetAutoGrow(s, 3, 2); });
    auto rowsAfterTyping = [&] {
        InputReplaceTextInRange(view.input, view.app, view.win, nullptr,
                                StrL("a"));
        return view.input->mode.rows;
    };
    utassert(rowsAfterTyping() == 3);
    TextareaSetAutoGrow(view.input, 3, 6);
    TextareaSetRows(view.input, 2);
    utassert(rowsAfterTyping() == 2);
    utassert(view.input->mode.minRows == 2 && view.input->mode.maxRows == 2);
    InputViewFree(&view);

    view = InputViewBuildTextarea([](InputState* s, App*) {
        TextareaSetAutoGrow(s, 3, 6);
        TextareaSetRows(s, 2);
    });
    utassert(rowsAfterTyping() == 2);
    InputViewFree(&view);
}

struct TabFieldsView {
    InputState fields[3];
    bool themed = false;

    static El* Render(TabFieldsView* self, Ctx* cx) {
        El* root = Div(cx->a)->FlexCol()->SizeFull();
        for (int i = 0; i < 3; i++) {
            InputState* s = &self->fields[i];
            if (!self->themed) {
                root->Child(s->kind == InputKind::Input
                                ? gpui::Input::New(cx, s)
                                : gpui::Textarea::New(cx, s));
            } else if (s->kind == InputKind::Input) {
                root->Child(component::Input::New(cx, IdxId(cx, i), s)
                                ->IntoEl());
            } else {
                root->Child(component::Textarea::New(cx, IdxId(cx, i), s)
                                ->IntoEl());
            }
        }
        return root;
    }

    static Str IdxId(Ctx* cx, int i) {
        return StrDup(cx->a, fmt("field-%d", i));
    }
};

// state.rs test_tab_skips_a_disabled_input, over the unstyled and the themed
// field, and over a textarea too.
static void TabSkipsADisabledInput() {
    for (int k = 0; k < 4; k++) {
        App* app = TestAppNew();
        component::Init(app);
        auto entity = EntityNew<TabFieldsView>(app);
        TabFieldsView* view = entity.Get(app);
        view->themed = k >= 2;
        for (InputState& s : view->fields) {
            s.kind = k % 2 ? InputKind::Textarea : InputKind::Input;
        }
        Window* win = TestWindowOpen(app, entity, 400, 300, 1);
        auto nextToFirst = [&] {
            AppInvalidate(win);
            TestDraw(win);
            InputFocus(&view->fields[0], app, win);
            FocusNext(win, 0, false);
            for (int i = 1; i < 3; i++) {
                if (FocusHandleIsFocused(win, view->fields[i].focus)) return i;
            }
            return 0;
        };
        InputState* middle = &view->fields[1];
        utassert(nextToFirst() == 1);
        // Read-only text can be copied.
        InputSetEditability(middle, false, true);
        utassert(nextToFirst() == 1);
        InputSetEditability(middle, true, false);
        utassert(nextToFirst() == 2);
        InputSetEditability(middle, false, false);
        utassert(nextToFirst() == 1);
        TestAppFree(app);
    }
}

// input.rs tab_visits_the_fields_by_their_tab_index. Indexed fields are
// drawn last to first, with an unindexed input at the end. Tab visits the
// unindexed input, then the field at 1, its suffix, the textarea at 2 and
// the editor at 3.
struct TabIndexForm {
    InputState unindexed;
    InputState input;
    InputState textarea;
    InputState editor;
    FocusHandle suffix;

    static El* Render(TabIndexForm* self, Ctx* cx) {
        self->textarea.kind = InputKind::Textarea;
        self->editor.kind = InputKind::Editor;
        El* suffix = Div(cx->a)
                         ->Id(StrL("suffix"))
                         ->TrackFocus(self->suffix)
                         ->TabStop(true);
        return Div(cx->a)
            ->SizeFull()
            ->Child(component::Editor::New(cx, StrL("editor"), &self->editor)
                        ->TabIndex(3)
                        ->H(80)
                        ->IntoEl())
            ->Child(
                component::Textarea::New(cx, StrL("textarea"), &self->textarea)
                    ->TabIndex(2)
                    ->IntoEl())
            ->Child(component::Input::New(cx, StrL("input"), &self->input)
                        ->TabIndex(1)
                        ->Suffix(suffix)
                        ->IntoEl())
            ->Child(
                component::Input::New(cx, StrL("unindexed"), &self->unindexed)
                    ->IntoEl());
    }
};

static void TabVisitsTheFieldsByTheirTabIndex() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<TabIndexForm>(app);
    TabIndexForm* form = entity.Get(app);
    form->suffix = FocusHandleNew(app);
    Window* win = TestWindowOpen(app, entity, 400, 360, 1);
    TestDraw(win);
    FocusHandle handles[5] = {form->unindexed.focus, form->input.focus,
                              form->suffix, form->textarea.focus,
                              form->editor.focus};
    for (int i = 0; i < 5; i++) {
        FocusNext(win, 0, false);
        utassert(FocusHandleIsFocused(win, handles[i]));
    }
    TestAppFree(app);
}

// state.rs test_replace_all_edits_only_the_matches.
static void ReplaceAllEditsOnlyTheMatches() {
    InputView view = InputViewBuildEditor();
    InputState* s = view.input;
    auto lastIsAt = [&](Str value) {
        int at = StrFind(value, StrL("last"));
        return at > 0 && ViewRangeIs(view, at, at);
    };
    auto foldsAre = [&] {
        return len(s->folds.folded) == 1 && s->folds.folded[0].startLine == 1;
    };
    Str text = StrL("foo\nb {\n  c\n}\nfoo foo\nlast");
    InputSetValue(s, text);
    FoldRange fold = {1, 3};
    InputSetFoldCandidates(s, &fold, 1);
    utassert(InputSetFolded(s, view.app, view.win, 1, true));
    int last = StrFind(text, StrL("last"));
    InputSetSelectedRange(s, view.app, view.win, last, last);

    InputSetSearchQuery(s, view.app, view.win, StrL("foo"), true);
    utassert(InputSearchReplaceAll(s, view.app, view.win, StrL("quux")) == 3);
    Str replaced = StrL("quux\nb {\n  c\n}\nquux quux\nlast");
    utassert(StrEq(InputValue(s), replaced));
    utassert(foldsAre() && lastIsAt(replaced));
    UndoB(view);
    utassert(StrEq(InputValue(s), text));
    utassert(foldsAre() && lastIsAt(text));
    RedoB(view);
    utassert(StrEq(InputValue(s), replaced));
    utassert(foldsAre() && lastIsAt(replaced));

    // Inside of a match the cursor goes to the end of the replacement, and at
    // the start of one it stays there.
    int carets[][2] = {{1, 1}, {0, 0}, {3, 1}, {5, 3}, {4, 2}};
    for (auto& caret : carets) {
        InputSetValue(s, StrL("foo foo"));
        InputSetSelectedRange(s, view.app, view.win, caret[0], caret[0]);
        utassert(InputSearchReplaceAll(s, view.app, view.win, StrL("x")) == 2);
        utassert(ViewValueIs(view, "x x"));
        utassert(ViewRangeIs(view, caret[1], caret[1]));
        utassert(SearchMatcherLen(&s->search.matcher) == 0);
    }
    InputViewFree(&view);
}

// state.rs dense_replace_all_keeps_the_fold_between_matches_through_undo.
static void DenseReplaceAllKeepsTheFoldBetweenMatchesThroughUndo() {
    InputView view = InputViewBuildEditor();
    InputState* s = view.input;
    Arena* a = ArenaNew();
    auto build = [&](const char* match) {
        StrBuilder out;
        out.Append(StrL("before\r\n"));
        for (int side = 0; side < 2; side++) {
            for (int i = 0; i < 40; i++) {
                out.Append(StrL("x "));
                out.Append(Str(match));
                out.Append(StrL("\r\n"));
            }
            out.Append(side ? StrL("after") : StrL("b {\r\n  c\r\n}\r\n"));
        }
        return StrDup(a, Str(out.els, len(out)));
    };
    Str text = build("命中");
    Str expected = build("a\r\nb");
    InputSetValue(s, text);
    FoldRange fold = {41, 43};
    InputSetFoldCandidates(s, &fold, 1);
    utassert(InputSetFolded(s, view.app, view.win, 41, true));
    int at = StrFind(text, StrL("after"));
    InputSetSelectedRange(s, view.app, view.win, at, at);
    Flush(view);
    auto check = [&](Str value, int row) {
        utassert(StrEq(InputValue(s), value));
        utassert(InputWrapRowCount(InputDisplayMap(s)) == InputLinesLen(s));
        utassert(len(s->folds.folded) == 1 &&
                 s->folds.folded[0].startLine == row &&
                 s->folds.folded[0].endLine == row + 2);
        int after = StrFind(value, StrL("after"));
        utassert(ViewRangeIs(view, after, after));
    };
    InputSetSearchQuery(s, view.app, view.win, StrL("命中"), false);
    utassert(InputSearchReplaceAll(s, view.app, view.win, StrL("a\r\nb")) ==
             80);
    utassert(InputLastEditCount(s) == 80);
    check(expected, 81);
    UndoB(view);
    check(text, 41);
    RedoB(view);
    check(expected, 81);
    ArenaDelete(a);
    InputViewFree(&view);
}

// Replace All of many matches in a large text is one edit, since each edit of
// the flat text copies it.
static void ReplaceAllOfALargeTextIsOneEdit() {
    InputView view = InputViewBuildEditor();
    InputState* s = view.input;
    StrBuilder text;
    for (int i = 0; i < 100; i++) {
        text.Append(StrL("foo "));
        for (int k = 0; k < 7500; k++) text.Append(StrL("1234567 "));
        text.AppendChar('\n');
    }
    text.Append(StrL("foo last"));
    Str before = Str(text.els, len(text));
    InputSetValue(s, before);
    InputSetSelectedRange(s, view.app, view.win, len(before) - 4,
                          len(before) - 4);
    InputSetSearchQuery(s, view.app, view.win, StrL("foo"), true);
    utassert(InputSearchReplaceAll(s, view.app, view.win, StrL("a")) == 101);
    utassert(InputLastEditCount(s) == 1);
    Str after = InputValue(s);
    utassert(len(after) == len(before) - 202);
    utassert(StrStartsWith(after, StrL("a 1234567 ")));
    utassert(StrEndsWith(after, StrL("1234567 \na last")));
    utassert(ViewRangeIs(view, len(after) - 4, len(after) - 4));
    UndoB(view);
    utassert(StrEq(InputValue(s), before));
    utassert(ViewRangeIs(view, len(before) - 4, len(before) - 4));
    InputViewFree(&view);
}

void TestInputState() {
    TestSuite("editor windowed long lines");
    AccessibilityProjectsTheExpandedState();
    LongMonospaceLinesShapeOnlyTheirVisibleWindow();
    LongLinesWithIncompatibleGeometryShapeInFull();
    AFreedFieldLeavesThePaintedInputs();
    AFieldPaintedInTwoWindowsLeavesBoth();
    EditorGutterOverridesApplyOnlyToTheNumberLane();
    LaterHighlightLayerWinsOverEarlierOne();
    DecorationColorIsStableAcrossCompositions();
    TextareaPrewrapPreparesContentRowsBeforeLayout();
    SetValueWaitsForTheFirstLayout();
    TextareaPrewrapRespectsSoftWrapBeforeLayout();
    PrewrapCountsWrappedRowsBeforeTheFirstPaint();
    TabStopsWidenToTheNextStop();
    PrewrapUsesTheConfiguredTabStops();
    PrewrapWrapsWithTheWrappingIndent();
    PrewrapDoesNothingOnceLaidOut();
    TestSuite("input_state");
    TheEditorShowsHoverAtTheCaret();
    AnOpenHoverKeepsTheTextAreaWidth();
    AShortHoverShrinksToItsText();
    ALongHoverWrapsAtTheReadableWidth();
    EditorHoverScrollsInsideTheWindow();
    TheHoverPopoverClosesOnAPressOutsideIt();
    TheHoverPopoverClosesWhenThePointerLeavesTheWindow();
    LosingFocusEndsImeComposition();
    ForwardWordDeletionStopsAtWhitespaceAndLineBreaks();
    DeferredScrollMovesBothAxesAndEveryCaret();
    DeferredScrollClampsToTheNewSingleLineWidth();
    DeferredScrollUsesWidthFromTheRebuiltRowBand();
    DeferredScrollUsesTheResizedTextareaViewport();
    LargeEditorKeepsViewportLocalRowGeometry();
    TextareaStartsEachParagraphAtItsReadingEdge();
    LastInputEditsFollowTheChange();
    InputEditsEventsReplayEachChange();
    SelectedRangeRestoresUnicodeDirection();
    ScrollbarRendererReceivesTheEditorsScrollRange();
    FocusedInputAsksItsScrollContainerToRevealIt();
    AFocusedInputReportsAMovedCaretToThePlatform();
    ImeCandidateBoundsStayOnTheMatchingRow();
    CharacterIndexForPointFindsEachDrawnLetter();
    TapAsksForTheVirtualKeyboard();
    AccessibilityActionsRecheckLiveEditability();
    ReadonlyTextareaKeepsProgrammaticEditsWithoutHistory();
    LeavingEditableModeKeepsUndoAndRedo();
    TypingAfterALockIsItsOwnUndoStep();
    EditingALockedInputClearsUndoAndRedo();
    CompositionResumesAfterReadonlyMode();
    AccessibilitySetValuePreservesExactEditorText();
    AccessibilitySetValueCannotReplaceFoldedText();
    PasswordContentTypesKeepAccessibilityValuesPrivate();
    WhitespaceMarksFollowTheShapedGlyphs();
    IndentGuidesStandAtTheMeasuredIndentWidth();
    EachRowCarriesItsIndentGuides();
    TheActiveIndentGuideFollowsTheCursorBlock();
    RepeatedPausesKeepCursorVisibleUntilIdle();
    PausingACursorThatIsNotBlinkingDoesNotStartIt();
    SetValueOnUnfocusedInputStaysQuiet();
    BlurringAPausedCursorLeavesTheNextFocusBlinking();
    StoppingAPausedCursorEndsTheBlinkLoop();
    StoppingABlinkingCursorEndsTheBlinkLoop();
    StartingABlinkingCursorKeepsItVisible();
    CursorBlinkBuilder();
    IdleTimeoutStopsBetweenBlinksAndActivityRestartsIt();
    IdleTimeoutIncludesTheTypingPause();
    SteadyAndZeroDurationsNeverScheduleBlinks();
    PolicyChangesResumeIdleCursorsWithoutResettingActivity();
    ChangingTheIntervalRestartsTheVisiblePhaseAndCancelsOldBlinks();
    UnchangedPolicyPreservesThePhaseAndIdleDeadline();
    UnrelatedThemeChangesPreserveTheBlinkPhaseAndIdleDeadline();
    PolicyChangesPreserveTheRemainingTypingPause();
    SteadyPolicyCancelsTheTypingPause();
    UnfocusedCursorsIgnorePolicyChanges();
    ShorteningTheTimeoutStopsAHiddenCursorImmediately();
    InitializationPreservesAnApplicationPolicy();
    InlineTokenContentValidatesRanges();
    InlineTokensRespectModeAndContent();
    InlineTokenWrapAndSizeRefresh();
    AnAltClickAddsACursorAndTypingWritesAtEach();
    EnterIndentsEachCursorFromItsOwnLine();
    DeletesAtEveryCursorAreOneUndoStep();
    TypingAtEveryCursorUndoesToEveryCursor();
    EscapeCollapsesTheExtraCursorsFirst();
    EscapePropagatesWhenCleanOnEscapeHasNothingToClear();
    AddCursorBelowKeepsTheColumn();
    MovementFansOutOverEveryCursor();
    AColumnarSelectionIsOneSelectionPerRow();
    AShortRowDoesNotNarrowAColumnarSelection();
    ACrLfIsOneCursorBoundary();
    AColumnarSelectionFollowsTheWrappedRows();
    IndentMovesEveryCursorsLine();
    RangesAreReplacedHighestFirst();
    LanguagePairsAndSmartIndent();
    IndentationPatternsMatchPythonRules();
    GeneratedPairsAreTrackedThroughEditsAndHistory();
    TheThreeInputBuildersInstallPasteInterception();
    SingleLineIsCenteredInATallerFrame();
    MaskPatternAcceptsNonAsciiText();
    MaskedRedoRestoresActualCursor();
    AMaskedValueStaysInTheField();
    MaskedInputRedactsImeText();
    TextLengthUtf16();
    RevealingAPasswordKeepsTextAssistanceDisabled();
    TextInputConfigurationFollowsTheInput();
    AFocusedFieldGoingTakesItsRegistrationWithIt();
    ABlurAgainstTheWrongWindowReleasesTheRightOne();
    WordMovement();
    SetSelectedTextRangeFollowsTheHandleThatMoved();
    DeleteToWordAndLineBoundaries();
    LineBoundaries();
    PageMovesByTheViewport();
    WindowsEditorChords();
    EveryProviderIsAsked();
    CodeActionCollectionsGrowToTheirAnswers();
    ResetDropsWhatTheLayerHeld();
    AHostCanPresentItsOwnItems();
    HidingAnOldMenuDoesNotDismissANewCompletionResponse();
    AHostCanTakeTheKeys();
    AnInsertIsNotTyping();
    AnEditListIsOneStep();
    ACodeActionCanBeMoreThanOneEdit();
    AnAcceptedItemBringsItsImport();
    CompletionAppliesAdditionalEditsAsOneUndoStep();
    AdditionalEditsKeepTheirOrderAroundTheCompletedWord();
    AdditionalEditsOverTheCompletedWordAreIgnored();
    CompletionAndActionEditListsGrowPastThirtyTwo();
    CompletionResponsesGrowPastTheOldBuffer();
    ShowCompletionsAsksWithoutTyping();
    TheProviderSaysWhenTheMenuOpens();
    PrefixUsesTheQueryLengthUnlessFilterTextIsSet();
    PrefixDoesNotSplitACharacter();
    ContainsHighlightsTheFirstContiguousMatch();
    CharactersHighlightGapsAndMergeAdjacentHits();
    TestLspBuilder();
    HighlightRangesAreOrderedAndDoNotOverlap();
    DocumentationIsResolvedOnce();
    TheSuggestionWaitsForTheDebounce();
    ASuggestionThatMissedItsMomentIsDropped();
    MovingOrExtendingTheCaretDismissesInlineCompletion();
    TabAcceptsAndEscapeDeclines();
    ALongInlineCompletionSurvivesAcceptance();
    TheDeltaEncodingIsUnpacked();
    ATokenOutsideTheLegendIsSkipped();
    OnlyTheVisibleTokensAreResolved();
    TheWindowIsBinarySearched();
    SemanticTokenResponsesGrowPastTheOldBuffer();
    AHoveredSymbolIsAskedAboutOnce();
    ASecondaryClickFollowsTheDefinition();
    SecondaryClickFollowsDefinitionAfterThePointerRests();
    SecondaryClickFollowsDefinitionWithHoverPopover();
    PointerModifiersUseThePlatformOnlyWhileInactive();
    TheActionAsksAboutTheCaretWithoutAHover();
    VerticalSelectionReachesDocumentEdges();
    EditsAndEscapeDropStaleProviderResponses();
    AHandledConfirmClosesTheMenus();
    ACancelledPreeditSeparatesTyping();
    ClosedSearchResyncsMatchesAfterEdits();
    CustomSearchAnchorsAChangedQueryToTheViewport();
    CustomSearchKeepsTheOccurrenceWhenTheQueryDoesNotChange();
    RequestingCodeActionsAgainReplacesTheOpenMenu();
    TheHostSeesTheDocumentFirst();
    DefinitionResponsesGrowPastTheOldBuffer();
    BoundariesStepCharacters();
    SelectionFollowsTheDragDirection();
    SelectWordAndLine();
    SelectWordRtl();
    DraggingCannotEatIntoTheSelectedWord();
    DraggingAfterTripleClickKeepsTheClickedLine();
    DraggingAfterDoubleClickExtendsByWords();
    ReadonlyRejectsUserEditsOnly();
    ACompositionReplacesItselfUntilItCommits();
    ACommitReplacesWhatWasMarked();
    EnterInsertsANewlineOnlyWhereItShould();
    EnterDismissesInlineCompletion();
    MaskFormatsWhileTyping();
    TabIndentsOnlyWhereThereIsSomethingToIndent();
    TabIndentsEveryLineOfASelection();
    TheBlockPairMovesTheWholeLine();
    ActionForKey();
    LayoutModeRowsClamp();
    CodeEditorActiveLineOnlyWhenFocused();
    ScrollToBringsTheCaretIntoView();
    RowRevealContainsTheWholeRowAndHasAStableOffset();
    UndersizedRowRevealAlignsTheStartWithoutOscillating();
    OneRowViewportKeepsTheEditedRowInside();
    ResizeKeepsAVisibleCaretUntilTheScrollChanges();
    AVerticalWalkDoesNotFightItself();
    RtlLayoutKeepsArrowsLogicalInLtrRuns();
    RtlCaretUsesVisualEdges();
    UpAndDownPastTheFirstAndLastRow();
    UpAndDownLeaveASelectionFromItsStartAndEnd();
    UpAndDownPastTheFirstAndLastWrappedRow();
    TheOffsetStaysInsideTheContent();
    EmptyBottomHeightMatchesRust();
    CursorSurroundingPaddingMatchesRust();
    CodeEditorSurroundingUsesTheOverride();
    ASidewaysCaretPullsTheRunAcross();
    TheNumberKeysStepTheField();
    TypingAWordOpensTheMenu();
    TheMenuKeysMoveTheSelectionAndAccept();
    AnAcceptedItemWritesItsInsertText();
    TheCodeActionMenuRewritesWhatIsSelected();
    DocumentColorsAreAskedForAgainAfterAnEdit();
    DocumentColorResponsesUseTheRustLimit();
    TwoFindBarsHaveTwoPrevButtons();
    ReopeningFindSelectsItsQueryWithoutChangingUntouchedFrames();
    ReopeningSearchPanelPreservesThePreviousMatch();
    TypingASearchQueryKeepsTheFirstCharacter();
    SearchShortcutPropagatesWhenTheEditorIsNotSearchable();
    TheUiInputFacadeKeepsTheSourceShapes();
    BaseInputCoreKeepsTheSourceModeAndPresentationSeams();
    DecorationsAreIndependentClippedAndTrackEdits();
    LineNumberColumnStaysAtThreeDigitsThenGrowsUpToSeven();
    GeometricCollectionsShareUtf8NormalizationAndEditAffinity();
    VisibleQueryPreservesLayersAndSkipsFoldedSpans();
    IntervalIndexCullsLargeCollectionsEvenWithASpanningRange();
    IntervalIndexMatchesLinearReferenceForOverlapsAndMutations();
    FrameOutlineIsContinuousAcrossDifferentLineWidths();
    FrameOutlineKeepsHorizontalSpaceBetweenTheStrokeAndText();
    FrameOutlineStrokeIsAlignedToPhysicalPixelsAtEachScaleFactor();
    FrameOutlineKeepsItsVerticalEdgesInsideTheContentMask();
    GeometricDecorationsTrackEditsHistoryReplacementAndOwnerLifetime();

    DiagnosticSetOwnsMetadataAndAnswersRanges();
    HighlighterContractsAreDependencyFreeAndFunctional();
    DiagnosticTagsPreserveSyntaxAndSeverity();
    OverlappingDiagnosticTagsFadeOnceAndKeepOtherUnderlines();
    DiagnosticsWithoutHighlighterArePainted();
    SemanticTokensWithoutHighlighterAreStyled();
    HoverDefinitionUnderlineWithoutHighlighterIsPainted();
    LspFacadesInstallCapabilitiesAndExposeOverlayState();
    SoftWrapBoundariesKeepTheVisualRowAffinity();
    ALongDocumentBuildsOnlyTheVisibleBand();
    TheActiveLineWashCoversTheLeftPadding();
    ActiveLineFollowsTheInputAndItsMenuFocus();
    AClickInAScrolledEditorMapsThroughScrollY();
    AClickInAWrappedScrolledEditorIgnoresStaleWindowY();
    ScrollToCursorUsesDocumentYNotStaleWindowY();
    InputSemanticOwnerMakesTheFramePresentational();
    InputFocusCyclesThroughInputsAndAddons();
    TabLeavesTheFieldThePressFocused();
    APressIsMeasuredInTheFaceTheRunPaintsIn();
    RunWindowTests();
    RunElementWindowTests();
    RunTouchWindowTests();
    AlignedInputPaintsAtTheScrolledTextOrigin();
    EditorReplaceRangesIsASingleUndoStep();
    EditorReplaceRangesOrdersAdjacentInserts();
    EditorReplaceRangesEdgeCases();
    EditorReplaceRangesIsAtomicAndIgnoresDisabled();
    MaskedInputScrollsToTheCaret();
    MaskedTouchSelectionPutsAHandleAtEachEnd();
    DeletingNothingIsNotAChange();
    FoldsFollowTheirCandidates();
    ADiagnosticIsFoundAroundOthers();
    SelectAllAfterAReversedSelection();
    ToggleMaskedKeepsTheCaretInView();
    SetMaskedAndMoveInOneUpdateKeepsTheCaretInView();
    ProtectedAfterFocusKeepsHistory();
    EmptyCaretIgnoresThePlaceholder();
    AnEditDropsTheAnswerOfARemovedProvider();
    TheLinesOfAnInlineCompletionCoverTheViewWhenScrolled();
    RegexSearchReplacesEachMatchOnce();
    RegexReplacementExpandsCaptureGroups();
    RegexReplacementExpandsCaptureGroupsInOneLine();
    LiteralSearchInsertsTheReplacementAsTyped();
    RegexReplaceAllIsOneUndoStepAndKeepsTheCursor();
    OpenSearchFindsTheSelectedTextWithRegexOn();
    SearchChangesLookAtTextEditedWhileClosed();
    SearchRegexKeyKeepsTheFieldFocusedWhileAPatternIsTyped();
    SearchRegexPanelKeepsAPatternOfSeveralLines();
    SearchRegexReplacementExpandsGroupsAndUndoesInOneStep();
    SearchPanelFindsASelectionOfSeveralLines();
    LongPlaceholderEndsInAnEllipsis();
    TestSingleLinePlaceholderWithLineBreaks();
    InlayHintsTakeTheColorOfTheirProvider();
    AProviderColorsOnlyTheHintsOfItsOwnLastAnswer();
    AutoGrowTextareaScrollsInALimitedHeight();
    AutoGrowAcceptsAMaximumBelowTheMinimum();
    TabSkipsADisabledInput();
    TabVisitsTheFieldsByTheirTabIndex();
    ReplaceAllEditsOnlyTheMatches();
    DenseReplaceAllKeepsTheFoldBetweenMatchesThroughUndo();
    ReplaceAllOfALargeTextIsOneEdit();
}
