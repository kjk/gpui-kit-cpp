#ifndef GPUI_BASE_INPUT_SNIPPET_H_
#define GPUI_BASE_INPUT_SNIPPET_H_

/* crates/base/src/input/editor/lsp/snippet.rs. Snippets in accepted
   completions: the parser and the tab stops Tab walks through.

   https://microsoft.github.io/language-server-protocol/specifications/lsp/3.17/specification/#snippet_syntax
 */

#include "gpui/gpui.h"

namespace gpui {

// The stop of the field that spans the whole snippet. Tab never goes there.
constexpr uint64_t kSnippetWhole = 0;
// `$0`, visited after every other stop.
constexpr uint64_t kSnippetFinal = UINT64_MAX;

// One place Tab selects. Fields with the same stop are edited together.
struct SnippetField {
    uint64_t stop = kSnippetWhole;
    Selection range = {};
    // Set once an edit replaced the text around the field.
    bool gone = false;
    // The field had no text of its own and got the default.
    bool filledIn = false;
    // The index of the field this one is nested in. The field of a whole
    // snippet is its own parent.
    int parent = 0;
};

// The text of a snippet without its syntax, and where the tab stops are in it.
struct Snippet {
    Str text = {};
    // In document order, a field before the ones nested in it. The first one
    // spans the whole snippet.
    Vec<SnippetField> fields;
};

struct SnippetVariable {
    Str name = {};
    Str value = {};
};

// What a snippet needs to know about the place it is inserted at.
struct SnippetSurroundings {
    // The indent of the current line, repeated on every further line.
    Str indent = {};
    // Written for a tab that indents a line.
    Str tab = {};
    const SnippetVariable* variables = nullptr;
    int nVariables = 0;
};

// The text is allocated in `a`.
void SnippetParse(Arena* a, Str source, const SnippetSurroundings& surroundings,
                  Snippet* out);

// An inserted snippet that still has stops to visit.
struct ActiveSnippet {
    Vec<SnippetField> fields;
    // The stop the cursors are at.
    uint64_t stop = kSnippetWhole;

    int Ranges(uint64_t of, Vec<Selection>* out) const;
    // The stop after or before the current one.
    bool Neighbor(bool forward, uint64_t* out) const;
    // Make the stop that holds every selection the current one. Returns false
    // when there is none, so the user has moved on.
    bool Follow(const Selection* selections, int n);
    // Move the fields along with an edit. Returns false when the edit replaced
    // the whole snippet, as undoing it does.
    bool Adjust(Selection edit, int insertedLen);
};

// The snippets being filled in, each inside a stop of the one before it.
struct InputSnippets {
    Vec<ActiveSnippet*> items;

    ~InputSnippets() { Clear(); }
    void Clear();
    void Pop();
};

// The snippet of a completion accepted at `offset`. Further lines get the
// indent of the current one, unless `asIs`.
void InputParseSnippet(Arena* a, const InputState* s, Str source, int offset,
                       bool asIs, Snippet* out);
// Keep the stops of a snippet whose text ends at every cursor, and select the
// first one.
void InputActivateSnippet(InputState* s, App* app, Window* win,
                          const Snippet& snippet);
// Select the next or previous stop of the innermost snippet. Returns false
// when there is none to go to.
bool InputMoveToSnippetStop(InputState* s, App* app, Window* win, bool forward);
// Whether the selections are in a stop that has more than one place.
bool InputIsInRepeatedStop(InputState* s);
// Give the other places of the current stop the text of the one the active
// cursor is in, after an edit that reached only that one, and put a cursor in
// each of them.
void InputRepeatSnippetStop(InputState* s, App* app, Window* win);
// Whether a snippet still has stops to visit.
bool InputIsInSnippet(InputState* s);
// Forget the snippets, keeping only the active cursor. Returns false when
// there was none.
bool InputLeaveSnippets(InputState* s);
// Forget the snippets the selections have left.
void InputFollowSnippets(InputState* s);
// Move the stops along with an edit.
void InputAdjustSnippets(InputState* s, Selection edit, int insertedLen);

} // namespace gpui
#endif // GPUI_BASE_INPUT_SNIPPET_H_
