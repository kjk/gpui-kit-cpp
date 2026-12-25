#ifndef GPUI_BASE_INPUT_KEYS_H_
#define GPUI_BASE_INPUT_KEYS_H_
/* The input's key bindings and the actions they name — the declarations for
   `input_keys.cpp`, which is `state.rs::init`. */

#include "gpui/gpui.h"
#include "gpui/keymap.h"

namespace gpui {

namespace input {

uint32_t ActivateToken();
uint32_t Backspace();
uint32_t Copy();
uint32_t Cut();
uint32_t Delete();
uint32_t DeleteToBeginningOfLine();
uint32_t DeleteToEndOfLine();
uint32_t DeleteToNextWordEnd();
uint32_t DeleteToPreviousWordStart();
uint32_t Escape();
uint32_t Indent();
uint32_t IndentInline();
uint32_t MoveDown();
uint32_t MoveEnd();
uint32_t MoveHome();
uint32_t MoveLeft();
uint32_t MovePageDown();
uint32_t MovePageUp();
uint32_t MoveRight();
uint32_t MoveToEnd();
uint32_t MoveToNextWord();
uint32_t MoveToPreviousWord();
uint32_t MoveToStart();
uint32_t MoveUp();
uint32_t Outdent();
uint32_t OutdentInline();
uint32_t Paste();
uint32_t Redo();
uint32_t Replace();
uint32_t ReplaceAll();
uint32_t ReplaceNext();
uint32_t ToggleSearchRegex();
uint32_t Search();
uint32_t SelectAll();
uint32_t SelectDown();
uint32_t SelectPageDown();
uint32_t SelectPageUp();
uint32_t SelectLeft();
uint32_t SelectRight();
uint32_t SelectToEnd();
uint32_t SelectToEndOfLine();
uint32_t SelectToNextWordEnd();
uint32_t AddCursorAbove();
uint32_t AddCursorBelow();
uint32_t SelectToPreviousWordStart();
uint32_t SelectToStart();
uint32_t SelectToStartOfLine();
uint32_t SelectUp();
uint32_t Undo();
uint32_t CutOrDelete();
uint32_t ScrollLineDown();
uint32_t ScrollLineUp();
uint32_t ShowContextMenu();
uint32_t CorrectSpelling();
uint32_t LearnSpelling();
uint32_t Enter();
uint32_t ToggleCodeActions();
uint32_t ShowCompletions();
uint32_t ShowHover();
uint32_t ShowSignatureHelp();
uint32_t SignatureHelpPrevious();
uint32_t SignatureHelpNext();
// Opens a field to rename the symbol at the caret of an editor.
uint32_t Rename();
// Comments the selected lines of an editor out, or back in.
uint32_t ToggleComments();
// Move, repeat and delete the lines that the selections of an editor cover.
uint32_t MoveLineUp();
uint32_t MoveLineDown();
uint32_t CopyLineUp();
uint32_t CopyLineDown();
uint32_t DeleteLine();
// Selects the word at the caret of an editor, and then the next match of the
// selected text, or every match at once.
uint32_t SelectNextOccurrence();
uint32_t SelectAllOccurrences();

} // namespace input

// The key context an editable field declares, which is what scopes every
// binding below to a focused input.
Str InputContext();

// Bind them, once per keymap. A field's element calls this as it is built,
// the way each component's `init` does.
void InputInitKeys();

// The platform half of InputInitKeys, one per target's input_keys_*.cpp.
void InputBindPlatformKeys(const char* ctx);
// Everywhere but macOS: `extra` (what one platform binds on its own — which
// chord adds a cursor, what shift-alt-arrow selects) and then the ctrl-chord
// set every non-mac target shares.
void InputBindKeysNonMac(const char* ctx, const KeyBinding* extra, int nExtra);
// wasm, iOS and Android: the non-mac set, with shift-alt cursors rather than
// ctrl-alt (Linux desktops reserve those, and these targets follow that).
void InputBindKeysOther(const char* ctx);

// The edit an action names. `arg` is the action's payload — for
// `input::Enter` it is bit 0 `secondary`, bit 1 `shift`.
InputAction InputActionOf(uint32_t id, int64_t arg = 0);

// Whether `arg` on an `input::Enter` says the shift variant.
constexpr bool InputEnterShift(int64_t arg) {
    return (arg & 2) != 0;
}

constexpr bool InputEnterSecondary(int64_t arg) {
    return (arg & 1) != 0;
}

} // namespace gpui
#endif // GPUI_BASE_INPUT_KEYS_H_
