/* The input's keyboard, as the keymap holds it — the port of
   `crates/base/src/input/base/state.rs::init`.

   Every chord in that function is a `KeyBinding` here, in the `Input` key
   context an editable field declares. The chords every target shares are
   bound below; the ones Rust splits with `#[cfg(target_os = "macos")]`, and
   the Linux and Windows extras, are `InputBindPlatformKeys` in
   `input_keys_{mac,win,linux,wasm,ios,android}.cpp`. It had been a `switch`
   over the key code, which could say nothing about `ctrl-a` and `cmd-a`
   being different chords on a Mac and which no application could rebind.

   `Enter { secondary, shift }` is the one action here that carries a payload:
   bit 0 is `secondary`, bit 1 is `shift`. */

#include "base/input_keys.h"

namespace gpui {

namespace input {

// One accessor per action, since a name spelled two ways is two actions and
// nothing would say so. Rust's `actions!(input, [..])`, namespace included.
#define GPUI_INPUT_ACTION(name, spelled)              \
    uint32_t name() {                                 \
        static uint32_t id = ActionOf(StrL(spelled)); \
        return id;                                    \
    }

GPUI_INPUT_ACTION(ActivateToken, "input::ActivateToken")
GPUI_INPUT_ACTION(AddCursorAbove, "input::AddCursorAbove")
GPUI_INPUT_ACTION(AddCursorBelow, "input::AddCursorBelow")
GPUI_INPUT_ACTION(Backspace, "input::Backspace")
GPUI_INPUT_ACTION(Copy, "input::Copy")
GPUI_INPUT_ACTION(CorrectSpelling, "input::CorrectSpelling")
GPUI_INPUT_ACTION(Cut, "input::Cut")
GPUI_INPUT_ACTION(Delete, "input::Delete")
GPUI_INPUT_ACTION(DeleteToBeginningOfLine, "input::DeleteToBeginningOfLine")
GPUI_INPUT_ACTION(DeleteToEndOfLine, "input::DeleteToEndOfLine")
GPUI_INPUT_ACTION(DeleteToNextWordEnd, "input::DeleteToNextWordEnd")
GPUI_INPUT_ACTION(DeleteToPreviousWordStart, "input::DeleteToPreviousWordStart")
GPUI_INPUT_ACTION(Escape, "input::Escape")
GPUI_INPUT_ACTION(Indent, "input::Indent")
GPUI_INPUT_ACTION(IndentInline, "input::IndentInline")
GPUI_INPUT_ACTION(LearnSpelling, "input::LearnSpelling")
GPUI_INPUT_ACTION(MoveDown, "input::MoveDown")
GPUI_INPUT_ACTION(MoveEnd, "input::MoveEnd")
GPUI_INPUT_ACTION(MoveHome, "input::MoveHome")
GPUI_INPUT_ACTION(MoveLeft, "input::MoveLeft")
GPUI_INPUT_ACTION(MovePageDown, "input::MovePageDown")
GPUI_INPUT_ACTION(MovePageUp, "input::MovePageUp")
GPUI_INPUT_ACTION(MoveRight, "input::MoveRight")
GPUI_INPUT_ACTION(MoveToEnd, "input::MoveToEnd")
GPUI_INPUT_ACTION(MoveToNextWord, "input::MoveToNextWord")
GPUI_INPUT_ACTION(MoveToPreviousWord, "input::MoveToPreviousWord")
GPUI_INPUT_ACTION(MoveToStart, "input::MoveToStart")
GPUI_INPUT_ACTION(MoveUp, "input::MoveUp")
GPUI_INPUT_ACTION(Outdent, "input::Outdent")
GPUI_INPUT_ACTION(OutdentInline, "input::OutdentInline")
GPUI_INPUT_ACTION(Paste, "input::Paste")
GPUI_INPUT_ACTION(Redo, "input::Redo")
GPUI_INPUT_ACTION(Replace, "input::Replace")
GPUI_INPUT_ACTION(ReplaceAll, "input::ReplaceAll")
GPUI_INPUT_ACTION(ReplaceNext, "input::ReplaceNext")
GPUI_INPUT_ACTION(ToggleSearchRegex, "input::ToggleSearchRegex")
GPUI_INPUT_ACTION(Search, "input::Search")
GPUI_INPUT_ACTION(SelectAll, "input::SelectAll")
GPUI_INPUT_ACTION(SelectDown, "input::SelectDown")
GPUI_INPUT_ACTION(SelectPageDown, "input::SelectPageDown")
GPUI_INPUT_ACTION(SelectPageUp, "input::SelectPageUp")
GPUI_INPUT_ACTION(SelectLeft, "input::SelectLeft")
GPUI_INPUT_ACTION(SelectRight, "input::SelectRight")
GPUI_INPUT_ACTION(SelectToEnd, "input::SelectToEnd")
GPUI_INPUT_ACTION(SelectToEndOfLine, "input::SelectToEndOfLine")
GPUI_INPUT_ACTION(SelectToNextWordEnd, "input::SelectToNextWordEnd")
GPUI_INPUT_ACTION(SelectToPreviousWordStart, "input::SelectToPreviousWordStart")
GPUI_INPUT_ACTION(SelectToStart, "input::SelectToStart")
GPUI_INPUT_ACTION(SelectToStartOfLine, "input::SelectToStartOfLine")
GPUI_INPUT_ACTION(SelectUp, "input::SelectUp")
GPUI_INPUT_ACTION(Undo, "input::Undo")
GPUI_INPUT_ACTION(Enter, "input::Enter")
GPUI_INPUT_ACTION(ToggleCodeActions, "input::ToggleCodeActions")
GPUI_INPUT_ACTION(ShowCompletions, "input::ShowCompletions")
GPUI_INPUT_ACTION(ShowHover, "input::ShowHover")
GPUI_INPUT_ACTION(ShowSignatureHelp, "input::ShowSignatureHelp")
GPUI_INPUT_ACTION(SignatureHelpPrevious, "input::SignatureHelpPrevious")
GPUI_INPUT_ACTION(SignatureHelpNext, "input::SignatureHelpNext")
GPUI_INPUT_ACTION(Rename, "input::Rename")
GPUI_INPUT_ACTION(ToggleComments, "input::ToggleComments")
GPUI_INPUT_ACTION(MoveLineUp, "input::MoveLineUp")
GPUI_INPUT_ACTION(MoveLineDown, "input::MoveLineDown")
GPUI_INPUT_ACTION(CopyLineUp, "input::CopyLineUp")
GPUI_INPUT_ACTION(CopyLineDown, "input::CopyLineDown")
GPUI_INPUT_ACTION(DeleteLine, "input::DeleteLine")
GPUI_INPUT_ACTION(SelectNextOccurrence, "input::SelectNextOccurrence")
GPUI_INPUT_ACTION(SelectAllOccurrences, "input::SelectAllOccurrences")
// Not in Rust: the Windows editor chords InputBindKeysNonMac adds.
GPUI_INPUT_ACTION(CutOrDelete, "input::CutOrDelete")
GPUI_INPUT_ACTION(ScrollLineDown, "input::ScrollLineDown")
GPUI_INPUT_ACTION(ScrollLineUp, "input::ScrollLineUp")
GPUI_INPUT_ACTION(ShowContextMenu, "input::ShowContextMenu")
#undef GPUI_INPUT_ACTION

} // namespace input

Str InputContext() {
    return StrL("Input");
}

void InputBindKeysNonMac(const char* ctx, const KeyBinding* extra, int nExtra) {
    if (extra && nExtra > 0) {
        KeymapBind(extra, nExtra);
    }
    KeyBinding bindings[] = {
        // Windows/Linux convention: Ctrl+Insert copies, Shift+Insert pastes.
        // They come first so that ctrl-c and ctrl-v, bound later, stay the
        // chords a menu shows for Copy and Paste: the last binding wins.
        {"ctrl-insert", input::Copy(), ctx},
        {"shift-insert", input::Paste(), ctx},
        // Windows/Linux convention: Shift+Delete cuts the selection. Rust
        // binds Cut, which does nothing at a caret; the Win32 edit control
        // deletes forward there, and so does this.
        {"shift-delete", input::CutOrDelete(), ctx},
        // The rest of the common Windows editor keyboard, which state.rs
        // does not bind: scrolling by a line without moving the caret, the
        // line-boundary deletes, and the keyboard's context menu keys.
        {"ctrl-up", input::ScrollLineUp(), ctx},
        {"ctrl-down", input::ScrollLineDown(), ctx},
        {"ctrl-shift-backspace", input::DeleteToBeginningOfLine(), ctx},
        {"ctrl-shift-delete", input::DeleteToEndOfLine(), ctx},
        {"shift-f10", input::ShowContextMenu(), ctx},
        {"menu", input::ShowContextMenu(), ctx},
        {"ctrl-backspace", input::DeleteToPreviousWordStart(), ctx},
        {"ctrl-delete", input::DeleteToNextWordEnd(), ctx},
        {"ctrl-]", input::Indent(), ctx},
        {"ctrl-[", input::Outdent(), ctx},
        {"ctrl-shift-left", input::SelectToPreviousWordStart(), ctx},
        {"ctrl-shift-right", input::SelectToNextWordEnd(), ctx},
        {"ctrl-a", input::SelectAll(), ctx},
        {"ctrl-c", input::Copy(), ctx},
        {"ctrl-x", input::Cut(), ctx},
        {"ctrl-v", input::Paste(), ctx},
        {"ctrl-left", input::MoveToPreviousWord(), ctx},
        {"ctrl-right", input::MoveToNextWord(), ctx},
        {"ctrl-z", input::Undo(), ctx},
        {"ctrl-y", input::Redo(), ctx},
        {"ctrl-.", input::ToggleCodeActions(), ctx},
        {"ctrl-f", input::Search(), ctx},
        {"ctrl-h", input::Replace(), ctx},
        // ctrl-home / ctrl-end are the document ends state.rs spells cmd-up /
        // cmd-down and binds on macOS only. ctrl-shift-z is redo beside
        // ctrl-y.
        {"ctrl-home", input::MoveToStart(), ctx},
        {"ctrl-end", input::MoveToEnd(), ctx},
        {"ctrl-shift-home", input::SelectToStart(), ctx},
        {"ctrl-shift-end", input::SelectToEnd(), ctx},
        {"ctrl-shift-z", input::Redo(), ctx},
    };
    KeymapBind(bindings, (int)(sizeof(bindings) / sizeof(bindings[0])));
}

void InputBindKeysOther(const char* ctx) {
    KeyBinding extra[] = {
        {"shift-alt-left", input::SelectLeft(), ctx},
        {"shift-alt-right", input::SelectRight(), ctx},
        {"shift-alt-up", input::AddCursorAbove(), ctx},
        {"shift-alt-down", input::AddCursorBelow(), ctx},
    };
    InputBindKeysNonMac(ctx, extra, (int)(sizeof(extra) / sizeof(extra[0])));
}

void InputInitKeys() {
    static uint32_t bound = 0;
    if (bound == KeymapGeneration()) {
        return;
    }
    bound = KeymapGeneration();
    const char* ctx = "Input";
    KeyBinding bindings[] = {
        {"backspace", input::Backspace(), ctx},
        {"shift-backspace", input::Backspace(), ctx},
        {"delete", input::Delete(), ctx},
        {"shift-delete", input::Delete(), ctx},
        {"enter", input::Enter(), ctx},
        {"shift-enter", input::Enter(), ctx, 2},
        {"secondary-enter", input::Enter(), ctx, 1},
        {"escape", input::Escape(), ctx},
        {"up", input::MoveUp(), ctx},
        {"down", input::MoveDown(), ctx},
        {"alt-up", input::SignatureHelpPrevious(), ctx},
        {"alt-down", input::SignatureHelpNext(), ctx},
        {"left", input::MoveLeft(), ctx},
        {"right", input::MoveRight(), ctx},
        {"pageup", input::MovePageUp(), ctx},
        {"pagedown", input::MovePageDown(), ctx},
        {"tab", input::IndentInline(), ctx},
        {"shift-tab", input::OutdentInline(), ctx},
        {"shift-left", input::SelectLeft(), ctx},
        {"shift-right", input::SelectRight(), ctx},
        {"shift-up", input::SelectUp(), ctx},
        {"shift-down", input::SelectDown(), ctx},
        // Rust's init does not bind these. They extend the selection by a
        // page, the way shift-up and shift-down do by a line.
        {"shift-pageup", input::SelectPageUp(), ctx},
        {"shift-pagedown", input::SelectPageDown(), ctx},
        {"home", input::MoveHome(), ctx},
        {"end", input::MoveEnd(), ctx},
        {"shift-home", input::SelectToStartOfLine(), ctx},
        {"shift-end", input::SelectToEndOfLine(), ctx},
    };
    KeymapBind(bindings, (int)(sizeof(bindings) / sizeof(bindings[0])));
    InputBindPlatformKeys(ctx);
}

// The action the keymap resolved, read as the edit it names. Rust dispatches
// the type; this is the same table, spelled out once.
InputAction InputActionOf(uint32_t id, int64_t arg) {
    (void)arg;
    if (!id) {
        return InputAction::None;
    }

    if (id == input::Backspace()) {
        return InputAction::Backspace;
    }
    if (id == input::Copy()) {
        return InputAction::Copy;
    }
    if (id == input::Cut()) {
        return InputAction::Cut;
    }
    if (id == input::Delete()) {
        return InputAction::Delete;
    }
    if (id == input::DeleteToBeginningOfLine()) {
        return InputAction::DeleteToBeginningOfLine;
    }
    if (id == input::DeleteToEndOfLine()) {
        return InputAction::DeleteToEndOfLine;
    }
    if (id == input::DeleteToNextWordEnd()) {
        return InputAction::DeleteToNextWordEnd;
    }
    if (id == input::DeleteToPreviousWordStart()) {
        return InputAction::DeleteToPreviousWordStart;
    }
    if (id == input::Escape()) {
        return InputAction::Escape;
    }
    if (id == input::Indent()) {
        return InputAction::Indent;
    }
    if (id == input::IndentInline()) {
        return InputAction::IndentInline;
    }
    if (id == input::MoveDown()) {
        return InputAction::MoveDown;
    }
    if (id == input::MoveEnd()) {
        return InputAction::MoveEnd;
    }
    if (id == input::MoveHome()) {
        return InputAction::MoveHome;
    }
    if (id == input::MoveLeft()) {
        return InputAction::MoveLeft;
    }
    if (id == input::MovePageDown()) {
        return InputAction::MovePageDown;
    }
    if (id == input::MovePageUp()) {
        return InputAction::MovePageUp;
    }
    if (id == input::MoveRight()) {
        return InputAction::MoveRight;
    }
    if (id == input::MoveToEnd()) {
        return InputAction::MoveToEnd;
    }
    if (id == input::MoveToNextWord()) {
        return InputAction::MoveToNextWord;
    }
    if (id == input::MoveToPreviousWord()) {
        return InputAction::MoveToPreviousWord;
    }
    if (id == input::MoveToStart()) {
        return InputAction::MoveToStart;
    }
    if (id == input::MoveUp()) {
        return InputAction::MoveUp;
    }
    if (id == input::Outdent()) {
        return InputAction::Outdent;
    }
    if (id == input::OutdentInline()) {
        return InputAction::OutdentInline;
    }
    if (id == input::Paste()) {
        return InputAction::Paste;
    }
    if (id == input::Redo()) {
        return InputAction::Redo;
    }
    if (id == input::Replace()) {
        return InputAction::Replace;
    }
    if (id == input::ToggleCodeActions()) {
        return InputAction::ToggleCodeActions;
    }
    if (id == input::ShowCompletions()) {
        return InputAction::ShowCompletions;
    }
    if (id == input::ShowHover()) {
        return InputAction::ShowHover;
    }
    if (id == input::ShowSignatureHelp()) {
        return InputAction::ShowSignatureHelp;
    }
    if (id == input::SignatureHelpPrevious()) {
        return InputAction::SignatureHelpPrevious;
    }
    if (id == input::SignatureHelpNext()) {
        return InputAction::SignatureHelpNext;
    }
    if (id == input::Rename()) {
        return InputAction::Rename;
    }
    if (id == input::ToggleComments()) {
        return InputAction::ToggleComments;
    }
    if (id == input::MoveLineUp()) {
        return InputAction::MoveLineUp;
    }
    if (id == input::MoveLineDown()) {
        return InputAction::MoveLineDown;
    }
    if (id == input::CopyLineUp()) {
        return InputAction::CopyLineUp;
    }
    if (id == input::CopyLineDown()) {
        return InputAction::CopyLineDown;
    }
    if (id == input::DeleteLine()) {
        return InputAction::DeleteLine;
    }
    if (id == input::SelectNextOccurrence()) {
        return InputAction::SelectNextOccurrence;
    }
    if (id == input::SelectAllOccurrences()) {
        return InputAction::SelectAllOccurrences;
    }
    if (id == input::ActivateToken()) {
        return InputAction::ActivateToken;
    }
    if (id == input::Search()) {
        return InputAction::Search;
    }
    if (id == input::SelectAll()) {
        return InputAction::SelectAll;
    }
    if (id == input::SelectDown()) {
        return InputAction::SelectDown;
    }
    if (id == input::SelectPageDown()) {
        return InputAction::SelectPageDown;
    }
    if (id == input::SelectPageUp()) {
        return InputAction::SelectPageUp;
    }
    if (id == input::SelectLeft()) {
        return InputAction::SelectLeft;
    }
    if (id == input::SelectRight()) {
        return InputAction::SelectRight;
    }
    if (id == input::SelectToEnd()) {
        return InputAction::SelectToEnd;
    }
    if (id == input::SelectToEndOfLine()) {
        return InputAction::SelectToEndOfLine;
    }
    if (id == input::SelectToNextWordEnd()) {
        return InputAction::SelectToNextWordEnd;
    }
    if (id == input::SelectToPreviousWordStart()) {
        return InputAction::SelectToPreviousWordStart;
    }
    if (id == input::SelectToStart()) {
        return InputAction::SelectToStart;
    }
    if (id == input::SelectToStartOfLine()) {
        return InputAction::SelectToStartOfLine;
    }
    if (id == input::SelectUp()) {
        return InputAction::SelectUp;
    }
    if (id == input::AddCursorAbove()) {
        return InputAction::AddCursorAbove;
    }
    if (id == input::AddCursorBelow()) {
        return InputAction::AddCursorBelow;
    }
    if (id == input::Undo()) {
        return InputAction::Undo;
    }
    if (id == input::Enter()) {
        return InputAction::Enter;
    }
    if (id == input::CutOrDelete()) {
        return InputAction::CutOrDelete;
    }
    if (id == input::ScrollLineDown()) {
        return InputAction::ScrollLineDown;
    }
    if (id == input::ScrollLineUp()) {
        return InputAction::ScrollLineUp;
    }
    // The component layer's ShowContextMenu, Shift+F10 on every platform,
    // opens the focused field's own menu too.
    static const uint32_t menuShow = ActionOf(StrL("menu::ShowContextMenu"));
    if (id == input::ShowContextMenu() || id == menuShow) {
        return InputAction::ShowContextMenu;
    }
    return InputAction::None;
}

} // namespace gpui
