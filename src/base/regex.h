#ifndef GPUI_BASE_REGEX_H_
#define GPUI_BASE_REGEX_H_
/* A regular expression matcher, which is what crates/base takes from the
 * regex crate for the search of an editor.
 *
 * The syntax is the one of the crate: no look-around and no
 * back-references, so a search takes time in proportion to the text times
 * the pattern whatever the pattern is. It finds where a match starts and
 * ends, and what its groups captured. The program is run by a Pike VM, in
 * the crate's leftmost-first order.
 *
 * What the crate has and this does not: the general categories and scripts
 * of \p{..} beyond the ones in RegexProp (regex.cpp), and case folds
 * outside of the tables CharUpper and CharLowerSimple have. */

#include "gpui/gpui.h"

namespace gpui {

struct Regex;

// RegexBuilder's options, before the pattern's own flags.
struct RegexOptions {
    bool caseInsensitive = false;
    // '^' and '$' match at every line.
    bool multiLine = false;
    // A line can end in \r, \n or both, and '.' matches neither.
    bool crlf = false;
};

// Null when the pattern is not valid, or compiles to more than
// kRegexMaxInsts instructions.
Regex* RegexNew(Str pattern, const RegexOptions& options);
void RegexFree(Regex* re);
// find_at: the leftmost match that starts at start or after it. What is
// before start still counts for '^' and \b.
bool RegexFindAt(Regex* re, Str text, int start, Selection* out);
// captures_len: the whole match and every capturing group.
int RegexCapturesLen(const Regex* re);
// The index of a named group, or -1.
int RegexGroupIndex(const Regex* re, Str name);
// captures_at: the leftmost match at or after start, with its groups.
// slots has 2 * RegexCapturesLen entries, start and end of each group, and
// -1 where the group did not take part.
bool RegexCapturesAt(Regex* re, Str text, int start, int* slots, int nSlots);
// regex::escape: text as a pattern that matches it literally.
void RegexEscape(StrBuilder* out, Str text);

} // namespace gpui
#endif // GPUI_BASE_REGEX_H_
