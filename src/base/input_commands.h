#ifndef GPUI_BASE_INPUT_COMMANDS_H_
#define GPUI_BASE_INPUT_COMMANDS_H_

/* What the editor commands that change whole lines share. Each command is a
   module of crates/base/src/input/editor: comment.rs, line_commands.rs and
   occurrences.rs. */

#include "gpui/gpui.h"

namespace gpui {

// The cursors, the active one first.
CursorSelection* InputAllCursors(Arena* a, const InputState* s, int* n);
// selected_row_blocks: the rows each selection covers, in order. Selections
// that share a row make one block, so no line is edited twice.
Vec<Selection> InputSelectedRowBlocks(const InputState* s);
// An edit of the whole document in one undo step. End puts the cursors at
// `after`, joins those at one place when `merge`, and shows the active one.
void InputBeginCommand(InputState* s);
void InputEndCommand(InputState* s, App* app, Window* win,
                     const CursorSelection* before,
                     const CursorSelection* after, int n, bool merge);

// comment.rs on_action_toggle_comments: comments the selected lines out with
// the syntax of the language, or back in. False without such a syntax and in a
// field that cannot be edited, for whoever is outside it.
bool InputToggleComments(InputState* s, App* app, Window* win);
// How a language comments a line out: what starts a comment that runs to the
// end of the line, or the pair to wrap the lines in when `close` is set.
struct CommentSyntax {
    const char* open = nullptr;
    const char* close = nullptr;
};
// One replacement, and how far into the new text a caret at its start moves.
struct CommentEdit {
    Selection range = {};
    Str text = {};
    int caret = 0;
};
// toggle_comment: the edits that comment `rows` out, or back in when they all
// are comments. They are disjoint and in order.
void InputToggleComment(Arena* a, const InputState* s, Selection rows,
                        const CommentSyntax& syntax, Vec<CommentEdit>* out);

// line_commands.rs: moves the selected lines past the line above or below them,
// repeats them and selects the copy on the side named, and deletes them. A
// folded range counts as one line. False in a field that cannot be edited.
bool InputMoveLines(InputState* s, App* app, Window* win, bool down);
bool InputCopyLines(InputState* s, App* app, Window* win, bool down);
bool InputDeleteLine(InputState* s, App* app, Window* win);

// occurrences.rs: selects the word at each caret, or else adds the next match
// of the selected text, starting over at the top of the text; and selects every
// match of the selected text, or of the word at the caret.
void InputSelectNextOccurrence(InputState* s, App* app, Window* win);
void InputSelectAllOccurrences(InputState* s, App* app, Window* win);
// has_whole_word_boundaries.
bool InputHasWholeWordBoundaries(Str text, Selection range);
// Replaces the cursors, the active one first.
void InputReplaceCursors(InputState* s, const CursorSelection* all, int n);
// The caret changed without InputMoveTo: ends the gesture and what was shown
// for the old one.
void InputBeginOccurrenceSelection(InputState* s, App* app, Window* win);

} // namespace gpui
#endif // GPUI_BASE_INPUT_COMMANDS_H_
