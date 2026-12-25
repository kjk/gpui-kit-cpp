#ifndef GPUI_BASE_INPUT_BRACKET_MATCH_H_
#define GPUI_BASE_INPUT_BRACKET_MATCH_H_

/* crates/base/src/input/editor/bracket_match.rs. The bracket at each caret and
   the one that pairs with it. */

#include "base/input_editor.h"

namespace gpui {

// How far from a bracket its partner is searched for, in bytes. Several carets
// divide it, so that a caret on every line does not read the text once for
// each.
constexpr int kMaxBracketSearchDistance = 100000;
// How long the text and the carets rest before the search, as in Monaco, so
// that no key pays for it.
constexpr double kBracketSearchDelayMs = 50;

// What a search asks: whether the text at an offset is code, and whether it has
// run out of time.
struct BracketQueries {
    void* data = nullptr;
    bool (*isCode)(void* data, int offset) = nullptr;
    bool (*isLate)(void* data) = nullptr;
};

// matching_brackets: the bracket each of `carets` touches and its partner, in
// document order and without overlaps. What was not found when `isLate` turns
// true is missing.
void MatchingBrackets(Str text, const int* carets, int nCarets,
                      const BracketPair* pairs, int nPairs,
                      const BracketQueries& queries, Vec<Selection>* out);

// set_match_brackets: whether to outline the bracket at the caret and its
// partner, default is true. The pairs are the LanguageConfig::brackets of the
// language, which stay the same, as does auto-closing.
void InputSetMatchBrackets(InputState* s, bool matchBrackets, App* app,
                           Window* win);
// sync_bracket_matches: searches again after an edit or a caret move, once both
// rest. Until then the outlines stay at their brackets.
void InputSyncBracketMatches(InputState* s, App* app, Window* win);
// refresh_bracket_matches: the highlighter has a new tree of the same text, so
// the next frame searches again. Rust does this when the highlighter applies
// its fold candidates; here they are handed over with every frame.
void InputRefreshBracketMatches(InputState* s);
// BracketMatches::adjust: moves the outlines over an edit into `newLen` bytes.
// The brackets that it changes lose theirs.
void InputAdjustBracketMatches(InputState* s, Selection edit, int newLen);

} // namespace gpui
#endif // GPUI_BASE_INPUT_BRACKET_MATCH_H_
