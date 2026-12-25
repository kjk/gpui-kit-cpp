#ifndef GPUI_BASE_INPUT_RENAME_H_
#define GPUI_BASE_INPUT_RENAME_H_

/* crates/base/src/input/editor/lsp/rename.rs. The steps of a rename that the
   editor and the tests share; the calls of an application are in gpui.h. */

#include "gpui/gpui.h"

namespace gpui {

// prepared_symbol: the symbol in the answer about `offset`, and the name to
// start from. False unless `offset` is in the symbol or right after it.
bool RenamePreparedSymbol(const InputState* s, int offset,
                          const PrepareRenameResponse& answer,
                          Selection* symbol, Str* name);
// rename_edits: sorts `edits` and drops those that change nothing. False when
// two of them overlap, one ends before it starts, or none touches `symbol`.
bool RenameEdits(const InputState* s, Vec<TextEditItem>* edits,
                 Selection symbol);
// caret_after: where `symbol` ends after `edits`, which are in order: after
// the new text when one reaches past the symbol or adds to its end.
int RenameCaretAfter(Selection symbol, const Vec<TextEditItem>& edits);
// apply_rename: what the provider answered about the name in the field.
// `failed` shows `error` instead.
void InputApplyRename(InputState* s, App* app, Window* win,
                      Vec<TextEditItem>* edits, bool failed, Str error);

// dismiss_rename: gives up a rename when the caret moves, the text changes or
// the editor loses the focus. An open field stays while the text is the same
// and can be edited, because opening it is what blurs the editor.
void InputDismissRename(InputState* s);
// escape_rename: lets Escape close the message of a refused rename. True when
// it was on screen, so the Escape is consumed.
bool InputEscapeRename(InputState* s);
// on_rename_input_event: an event of the field `input` of `editor`.
void InputRenameFieldEvent(InputState* editor, InputState* input,
                           const InputEvent& event);
// Closes a rename whose field nobody sees any more, as the frame is built.
void InputRefreshRename(InputState* s, Window* win);

} // namespace gpui
#endif // GPUI_BASE_INPUT_RENAME_H_
