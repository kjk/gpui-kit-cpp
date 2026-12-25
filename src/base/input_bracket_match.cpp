/* crates/base/src/input/editor/bracket_match.rs. */

#include "base/input_bracket_match.h"
#include "base/input.h"
#include "base/text_boundary.h"
#include "sys/clock.h"

namespace gpui {

// How long a search may take, about half a frame at 120 Hz.
static const double kSearchBudget = 0.004;

static char AsciiLower(char c) {
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

// rope_ext.rs is_word_char.
static bool IsWordChar(uint32_t c) {
    return TextIsIdentifierWord(c) || TextExtendsWord(c);
}

static bool StartsWithWordChar(Str text, int at) {
    uint32_t code = 0;
    return at < len(text) && Utf8At(text, at, &code) > 0 && IsWordChar(code);
}

static bool EndsWithWordChar(Str text, int at) {
    return at > 0 && StartsWithWordChar(text, Utf8Prev(text, at));
}

namespace {

// A delimiter in lower case, and what a search asks about it.
struct Delimiter {
    Str text = {};
    bool isOpen = false;
    bool isLong = false; // more than one character
    bool wordStart = false;
    bool wordEnd = false;
};

// A pair as the indexes of its delimiters.
struct DelimiterPair {
    int open = 0;
    int close = 0;
};

struct FoundBracket {
    int delimiter = 0;
    Selection range = {};
};

struct BracketSearch {
    Str text = {};
    Vec<DelimiterPair> pairs;
    // Every delimiter of `pairs` once, the longest first, so that `end if` is
    // found before the `if` in it.
    Vec<Delimiter> delimiters;
    bool canOverlap = false;
    BracketQueries queries;
    int maxDistance = 0;

    bool IsCode(int offset) const {
        return queries.isCode(queries.data, offset);
    }
    bool IsLate() const { return queries.isLate(queries.data); }

    // Whether the delimiter is at `start`, and not as a part of a longer word.
    bool IsAt(const Delimiter& delimiter, int start) const {
        int n = len(delimiter.text);
        if (start < 0 || start + n > len(text)) return false;
        for (int i = 0; i < n; i++) {
            if (AsciiLower(text.s[start + i]) != delimiter.text.s[i]) {
                return false;
            }
        }
        return !(delimiter.wordEnd && StartsWithWordChar(text, start + n)) &&
               !(delimiter.wordStart && EndsWithWordChar(text, start));
    }

    // Whether the delimiter at `range` is a part of a longer one in code.
    bool IsInsideLonger(Selection range) const {
        for (const Delimiter& longer : delimiters) {
            if (len(longer.text) <= range.Len()) return false;
            int start = std::max(0, range.end - len(longer.text));
            for (; start <= range.start; start++) {
                if (IsAt(longer, start) && IsCode(start)) return true;
            }
        }
        return false;
    }

    bool Partner(int delimiter, Selection range, FoundBracket* out) const;
    bool PairAt(int caret, Selection* bracket, Selection* partner) const;
};

} // namespace

// Reads away from the bracket at `range`, forward from an opening one and
// backward from a closing one, past the pairs nested in between.
bool BracketSearch::Partner(int delimiter, Selection range,
                            FoundBracket* out) const {
    // Pairs that share a delimiter, such as `if`/`end` and `do`/`end`, nest in
    // each other, so all of theirs count. One pass for each pair finds them.
    Vec<bool> related;
    for (int i = 0; i < len(delimiters); i++)
        VecAppend(related, i == delimiter);
    for (bool changed = true; changed;) {
        changed = false;
        for (const DelimiterPair& pair : pairs) {
            if (related[pair.open] == related[pair.close]) continue;
            related[pair.open] = related[pair.close] = true;
            changed = true;
        }
    }

    bool forward = delimiters[delimiter].isOpen;
    int origin = forward ? range.end : range.start;
    int offset = origin;
    int depth = 0;
    for (int steps = 0; abs(offset - origin) < maxDistance; steps++) {
        // Not at each character, because the clock costs more than one.
        if (steps % 256 == 0 && IsLate()) return false;
        if (forward ? offset >= len(text) : offset <= 0) return false;
        char c = AsciiLower(text.s[forward ? offset : offset - 1]);
        int found = -1;
        int start = 0;
        for (int i = 0; i < len(delimiters) && found < 0; i++) {
            const Delimiter& it = delimiters[i];
            // Of the others, only those of several characters can have a
            // related one in them.
            if (!related[i] && !it.isLong) continue;
            int n = len(it.text);
            if (it.text.s[forward ? 0 : n - 1] != c) continue;
            start = forward ? offset : offset - n;
            if (IsAt(it, start) && IsCode(start)) found = i;
        }
        if (found < 0) {
            uint32_t code = 0;
            offset = forward ? offset + std::max(1, Utf8At(text, offset, &code))
                             : Utf8Prev(text, offset);
            continue;
        }

        int n = len(delimiters[found].text);
        offset = forward ? offset + n : offset - n;
        if (!related[found]) continue;
        if (delimiters[found].isOpen == forward) {
            depth++;
        } else if (depth > 0) {
            depth--;
        } else {
            int open = forward ? delimiter : found;
            int close = forward ? found : delimiter;
            out->delimiter = found;
            out->range = {start, start + n};
            for (const DelimiterPair& pair : pairs) {
                if (pair.open == open && pair.close == close) return true;
            }
            return false;
        }
    }
    return false;
}

// The bracket that touches `caret` and its partner.
//
// Between two brackets the one after the caret is taken, or the one before it
// when that one has no partner, as in Monaco.
bool BracketSearch::PairAt(int caret, Selection* bracket,
                           Selection* partner) const {
    Vec<FoundBracket> touching;
    for (int i = 0; i < len(delimiters); i++) {
        int n = len(delimiters[i].text);
        for (int start = std::max(0, caret - n); start <= caret; start++) {
            FoundBracket one = {i, {start, start + n}};
            if (!IsAt(delimiters[i], start) || IsInsideLonger(one.range)) {
                continue;
            }
            // The last one in the text first.
            int at = 0;
            while (at < len(touching) && touching[at].range.start >= start) {
                at++;
            }
            VecInsertAt(touching, at, one);
        }
    }
    for (const FoundBracket& one : touching) {
        if (!IsCode(one.range.start)) continue;
        FoundBracket other;
        if (!Partner(one.delimiter, one.range, &other)) continue;
        // Overlapping delimiters, such as `]` and `]]`, can read differently
        // from the other side. A pair holds from both. Single characters do not
        // overlap.
        if (canOverlap) {
            FoundBracket back;
            if (IsInsideLonger(other.range) ||
                !Partner(other.delimiter, other.range, &back) ||
                back.range.start != one.range.start ||
                back.range.end != one.range.end) {
                continue;
            }
        }
        *bracket = one.range;
        *partner = other.range;
        return true;
    }
    return false;
}

static int CompareDelimiters(const void* va, const void* vb) {
    Str a = ((const Delimiter*)va)->text;
    Str b = ((const Delimiter*)vb)->text;
    if (len(a) != len(b)) return len(b) - len(a);
    return memcmp(a.s, b.s, (size_t)len(a));
}

static int CompareInts(const void* a, const void* b) {
    return *(const int*)a - *(const int*)b;
}

static int DelimiterIndex(const Vec<Delimiter>& delimiters, Str text) {
    for (int i = 0; i < len(delimiters); i++) {
        if (StrEq(delimiters[i].text, text)) return i;
    }
    return 0;
}

static Str LowerCopy(Arena* a, Str text) {
    Str out = StrDup(a, text);
    for (int i = 0; i < len(out); i++) out.s[i] = AsciiLower(out.s[i]);
    return out;
}

// The index of the first range that starts at `offset` or after it.
static int RangesBefore(const Vec<Selection>& ranges, int offset) {
    int lo = 0;
    int hi = len(ranges);
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (ranges[mid].start < offset) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

static bool IsFree(const Vec<Selection>& found, Selection range) {
    int before = RangesBefore(found, range.end);
    return before == 0 || found[before - 1].end <= range.start;
}

void MatchingBrackets(Str text, const int* carets, int nCarets,
                      const BracketPair* pairs, int nPairs,
                      const BracketQueries& queries, Vec<Selection>* out) {
    VecClear(*out);
    Arena* a = ArenaNew();
    BracketSearch search;
    search.text = text;
    search.queries = queries;
    search.maxDistance = kMaxBracketSearchDistance / std::max(nCarets, 1);

    Vec<Str> lower;
    for (int i = 0; i < nPairs; i++) {
        Str open = LowerCopy(a, pairs[i].open);
        Str close = LowerCopy(a, pairs[i].close);
        // Nothing tells whether a delimiter opens or closes when both are the
        // same.
        if (len(open) == 0 || len(close) == 0 || StrEq(open, close)) continue;
        VecAppend(lower, open);
        VecAppend(lower, close);
    }
    Vec<Delimiter>& delimiters = search.delimiters;
    for (Str one : lower) {
        Delimiter delimiter;
        delimiter.text = one;
        delimiter.isLong = Utf8CharCount(one) > 1;
        delimiter.wordStart = StartsWithWordChar(one, 0);
        delimiter.wordEnd = EndsWithWordChar(one, len(one));
        search.canOverlap = search.canOverlap || delimiter.isLong;
        VecAppend(delimiters, delimiter);
    }
    if (len(delimiters) > 0) {
        qsort(delimiters.els, (size_t)len(delimiters), sizeof(Delimiter),
              &CompareDelimiters);
    }
    int kept = 0;
    for (int i = 0; i < len(delimiters); i++) {
        if (kept > 0 && StrEq(delimiters[kept - 1].text, delimiters[i].text)) {
            continue;
        }
        delimiters[kept++] = delimiters[i];
    }
    VecRemoveAtN(delimiters, kept, len(delimiters) - kept);
    for (int i = 0; i < len(lower); i += 2) {
        DelimiterPair pair = {DelimiterIndex(delimiters, lower[i]),
                              DelimiterIndex(delimiters, lower[i + 1])};
        delimiters[pair.open].isOpen = true;
        VecAppend(search.pairs, pair);
    }

    // In document order, whichever caret was added first.
    Vec<int> sorted;
    for (int i = 0; i < nCarets; i++) VecAppend(sorted, carets[i]);
    if (nCarets > 1) {
        qsort(sorted.els, (size_t)nCarets, sizeof(int), &CompareInts);
    }
    for (int i = 0; i < nCarets; i++) {
        if (i > 0 && sorted[i] == sorted[i - 1]) continue;
        if (search.IsLate()) break;
        Selection one = {};
        Selection other = {};
        if (!search.PairAt(sorted[i], &one, &other)) continue;
        // Two carets can read the same characters as parts of different pairs,
        // as in the `]]]` of `[[a]]]`. The pair of the first caret stays, and
        // stays whole.
        if (!IsFree(*out, one) || !IsFree(*out, other)) continue;
        for (Selection range : {one, other}) {
            int at = RangesBefore(*out, range.start);
            if (at < len(*out) && (*out)[at].start == range.start) continue;
            VecInsertAt(*out, at, range);
        }
    }
    ArenaDelete(a);
}

// ─── the editor ───────────────────────────────────────────────────────────

void InputSetMatchBrackets(InputState* s, bool matchBrackets, App* app,
                           Window* win) {
    if (!s) return;
    s->matchBrackets = matchBrackets;
    if (!matchBrackets) s->bracketMatches = InputBracketMatches();
    if (win) AppInvalidate(win);
    (void)app;
}

void InputRefreshBracketMatches(InputState* s) {
    if (s) s->bracketMatches.hasNewTree = true;
}

void InputAdjustBracketMatches(InputState* s, Selection edit, int newLen) {
    Vec<Selection>& ranges = s->bracketMatches.ranges;
    int kept = 0;
    for (Selection range : ranges) {
        if (edit.end <= range.start) {
            int by = newLen - edit.Len();
            range = {range.start + by, range.end + by};
        } else if (range.end > edit.start) {
            continue;
        }
        ranges[kept++] = range;
    }
    VecRemoveAtN(ranges, kept, len(ranges) - kept);
}

namespace {

// Asks the highlighter, or the provider of the language without its answer.
struct EditorQueries {
    InputState* s = nullptr;
    App* app = nullptr;
    Arena* arena = nullptr;
    double start = 0;
    bool late = false;
    // What the highlighter tells of the piece of text that was asked about
    // last.
    Selection known = {};
    SyntaxContextRange* contexts = nullptr;
    int nContexts = 0;

    static bool IsLate(void* data) {
        auto* q = (EditorQueries*)data;
        q->late = q->late || TimeNow() - q->start >= kSearchBudget - 1e-9;
        return q->late;
    }
    static bool IsCode(void* data, int offset) {
        auto* q = (EditorQueries*)data;
        if (IsLate(q)) return false;
        Str text = InputValue(q->s);
        if (!q->known.Contains(offset)) {
            // As much as a rope has in a chunk.
            constexpr int kChunk = 1024;
            Selection chunk = {offset - offset % kChunk, 0};
            chunk.end = std::min(chunk.start + kChunk, len(text));
            int n = q->s->highlighter
                        .SyntaxContexts(chunk, q->arena, &q->contexts);
            if (n < 0) {
                return InputSyntaxContextAt(q->s, q->app, text, offset) ==
                       SyntaxContext::Code;
            }
            q->known = chunk;
            q->nContexts = n;
        }
        int lo = 0;
        int hi = q->nContexts;
        while (lo < hi) {
            int mid = lo + (hi - lo) / 2;
            if (q->contexts[mid].range.end <= offset) {
                lo = mid + 1;
            } else {
                hi = mid;
            }
        }
        return lo == q->nContexts || offset < q->contexts[lo].range.start ||
               q->contexts[lo].context == SyntaxContext::Code;
    }
};

} // namespace

static void FindBracketMatches(InputState* s, App* app) {
    InputBracketMatches& matches = s->bracketMatches;
    matches.isWaiting = false;
    matches.hasNewTree = false;
    LanguageConfig config = InputLanguageConfig(app, s->highlighter.Language());
    EditorQueries queries;
    queries.s = s;
    queries.app = app;
    queries.arena = ArenaNew();
    queries.start = TimeNow();
    MatchingBrackets(InputValue(s), matches.carets.els, len(matches.carets),
                     config.brackets, config.nBrackets,
                     {&queries, &EditorQueries::IsCode, &EditorQueries::IsLate},
                     &matches.ranges);
    // Unread text can hold the right partner, so a part of the answer is none.
    if (EditorQueries::IsLate(&queries)) VecClear(matches.ranges);
    ArenaDelete(queries.arena);
}

// The carets with a bracket to outline: there are none while the outlines are
// turned off, or without focus in the active window.
static void BracketCarets(const InputState* s, const Window* win,
                          Vec<int>* out) {
    if (!s->matchBrackets || s->masked || s->disabled || !win->active ||
        !s->HasSelectionFocus(win)) {
        return;
    }
    if (s->imeMarking) {
        // While composing, the active caret is drawn after the marked text,
        // whatever is selected in it.
        VecAppend(*out, s->imeMarked.end);
    } else if (s->selectedRange.IsEmpty()) {
        VecAppend(*out, InputCursor(s));
    }
    for (const CursorSelection& extra : s->extraCursors) {
        if (extra.IsEmpty()) VecAppend(*out, extra.Cursor());
    }
}

void InputSyncBracketMatches(InputState* s, App* app, Window* win) {
    if (s->mode.kind != LayoutModeKind::CodeEditor || !win) return;
    InputBracketMatches& matches = s->bracketMatches;
    // set_highlighter: another language, or another highlighter, has other
    // brackets.
    Str language = s->highlighter.Language();
    uint64_t highlighter = Fnv1a64(kFnv1aBasis64, language.s, len(language));
    highlighter = Fnv1a64(highlighter, &s->highlighter.data, sizeof(void*));
    if (matches.highlighter != highlighter) {
        matches = InputBracketMatches();
        matches.highlighter = highlighter;
    }

    Vec<int> carets;
    BracketCarets(s, win, &carets);
    bool isSame =
        matches.revision == s->docVersion &&
        len(carets) == len(matches.carets) &&
        (len(carets) == 0 || memcmp(carets.els, matches.carets.els,
                                    sizeof(int) * (size_t)len(carets)) == 0);
    if (!isSame) {
        if (len(carets) == 0) VecClear(matches.ranges);
        matches.revision = s->docVersion;
        matches.isWaiting = len(carets) > 0;
        matches.dueAt = TimeNow() + kBracketSearchDelayMs / 1000.0;
        matches.carets = std::move(carets);
    }
    if (matches.isWaiting) {
        if (TimeNow() < matches.dueAt) {
            WindowRequestAnimationFrameAt(win, matches.dueAt);
        } else {
            FindBracketMatches(s, app);
        }
    } else if (matches.hasNewTree) {
        FindBracketMatches(s, app);
    }
}

} // namespace gpui
