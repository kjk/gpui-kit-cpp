/* Ported from crates/base/src/input/editor/search.rs, mod tests.
 *
 * All four Rust cases are here: they drive `SearchMatcher` directly and never
 * touch a window, so they come over whole. The one thing that had to change
 * is the shape of an assertion — Rust compares `matcher.next()` against an
 * `Option<Range>`, and here `next` answers whether there was one and writes
 * the range through a pointer. */

#include "Test.h"

static bool RangeIs(Selection s, int lo, int hi) {
    return s.start == lo && s.end == hi;
}

static bool LabelIs(const SearchMatcher* m, const char* want) {
    Arena* a = ArenaNew();
    Str got = SearchMatcherLabel(a, m);
    bool ok = base::StrEq(got, want);
    ArenaDelete(a);
    return ok;
}

// finds_navigates_and_preserves_replacement_position
static void FindsNavigatesAndKeepsItsPlaceThroughAReplacement() {
    SearchMatcher m;
    SearchMatcherUpdate(&m, StrL("foo FOO foo"));
    SearchMatcherUpdateQuery(&m, StrL("foo"), true);
    utassert(SearchMatcherLen(&m) == 3);
    utassert(RangeIs(m.ranges[0], 0, 3));
    utassert(RangeIs(m.ranges[1], 4, 7));
    utassert(RangeIs(m.ranges[2], 8, 11));

    Selection r = {};
    utassert(SearchMatcherNext(&m, &r) && RangeIs(r, 4, 7));
    utassert(SearchMatcherPrev(&m, &r) && RangeIs(r, 0, 3));

    // A replacement is announced before the text changes, so the cursor is
    // clamped into the shorter list instead of going back to the top.
    SearchMatcherSetIndex(&m, 2);
    SearchMatcherBeginReplacement(&m);
    SearchMatcherUpdate(&m, StrL("foo FOO bar"));
    utassert(SearchMatcherIndex(&m) == 1);
}

// next_wraps_to_start
static void NextWrapsToTheStart() {
    SearchMatcher m;
    SearchMatcherUpdate(&m, StrL(".....aaaaa.....aaaaa.....aaaaa"));
    SearchMatcherUpdateQuery(&m, StrL("aaaaa"), false);
    SearchMatcherSetIndex(&m, 2);
    Selection r = {};
    utassert(SearchMatcherNext(&m, &r) && RangeIs(r, 5, 10));
}

// replacement_keeps_current_match_index_on_next_match
static void AReplacementLeavesTheCursorOnWhatIsNowUnderIt() {
    SearchMatcher m;
    SearchMatcherUpdate(&m, StrL("foo foo foo"));
    SearchMatcherUpdateQuery(&m, StrL("foo"), true);
    utassert(LabelIs(&m, "1/3"));

    utassert(SearchMatcherHasNextWithoutWrap(&m));
    SearchMatcherBeginReplacement(&m);
    SearchMatcherUpdate(&m, StrL("bar foo foo"));
    utassert(SearchMatcherIndex(&m) == 0);
    utassert(RangeIs(m.ranges[0], 4, 7));
    utassert(LabelIs(&m, "1/2"));

    SearchMatcherSetIndex(&m, 1);
    utassert(!SearchMatcherHasNextWithoutWrap(&m));
    SearchMatcherSetIndex(&m, 0);
    SearchMatcherBeginReplacement(&m);
    SearchMatcherUpdate(&m, StrL("bar foo bar"));
    utassert(SearchMatcherIndex(&m) == 0);
    utassert(RangeIs(m.ranges[0], 4, 7));
    utassert(LabelIs(&m, "1/1"));
}

// update_matches_clamps_current_match_index_while_replacing
static void AReplacementClampsTheCursorIntoWhatIsLeft() {
    SearchMatcher m;
    SearchMatcherUpdate(&m, StrL("foo foo foo"));
    SearchMatcherUpdateQuery(&m, StrL("foo"), true);
    SearchMatcherSetIndex(&m, 2);
    SearchMatcherBeginReplacement(&m);

    SearchMatcherUpdate(&m, StrL("foo xoo foo"));

    utassert(SearchMatcherLen(&m) == 2);
    utassert(SearchMatcherIndex(&m) == 1);
    utassert(LabelIs(&m, "2/2"));
}

// The parts Rust's tests take for granted because aho-corasick is doing them.
// Here the scan is ours, so they are pinned.
static void TheScanItself() {
    SearchMatcher m;
    SearchMatcherUpdate(&m, StrL("Foo foo FOO fOo"));

    // ascii_case_insensitive(true) is a fold, not a locale.
    SearchMatcherUpdateQuery(&m, StrL("foo"), true);
    utassert(SearchMatcherLen(&m) == 4);
    SearchMatcherUpdateQuery(&m, StrL("foo"), false);
    utassert(SearchMatcherLen(&m) == 1);
    utassert(RangeIs(m.ranges[0], 4, 7));

    // An empty query is Rust's `None`: no automaton and no matches, rather
    // than a match at every offset.
    SearchMatcherUpdateQuery(&m, StrL(""), true);
    utassert(SearchMatcherIsEmpty(&m));
    utassert(LabelIs(&m, "0/0"));

    // Overlapping candidates come back leftmost and non-overlapping, which is
    // what `stream_find_iter` answers.
    SearchMatcherUpdate(&m, StrL("aaaa"));
    SearchMatcherUpdateQuery(&m, StrL("aa"), false);
    utassert(SearchMatcherLen(&m) == 2);
    utassert(RangeIs(m.ranges[0], 0, 2));
    utassert(RangeIs(m.ranges[1], 2, 4));

    // A query longer than the text matches nothing rather than reading past
    // the end of it.
    SearchMatcherUpdateQuery(&m, StrL("aaaaaaaa"), false);
    utassert(SearchMatcherIsEmpty(&m));

    // Neither end of the walk falls off: next wraps forward from the last and
    // prev wraps back from the first.
    SearchMatcherUpdate(&m, StrL("a.a"));
    SearchMatcherUpdateQuery(&m, StrL("a"), false);
    Selection r = {};
    utassert(SearchMatcherNext(&m, &r) && RangeIs(r, 2, 3));
    utassert(SearchMatcherNext(&m, &r) && RangeIs(r, 0, 1));
    utassert(SearchMatcherPrev(&m, &r) && RangeIs(r, 2, 3));

    // With nothing matched there is nowhere to go, and the walk says so
    // rather than answering a stale range.
    SearchMatcherUpdateQuery(&m, StrL("z"), false);
    utassert(!SearchMatcherNext(&m, &r));
    utassert(!SearchMatcherPrev(&m, &r));
    utassert(!SearchMatcherCurrent(&m, &r));
    utassert(!SearchMatcherPeek(&m, &r));
}

// update_cursor_by_offset: where a freshly opened panel starts from, which is
// the first match at or after what was on screen.
static void TheCursorStartsAtWhatWasOnScreen() {
    SearchMatcher m;
    SearchMatcherUpdate(&m, StrL("x..x..x..x"));
    SearchMatcherUpdateQuery(&m, StrL("x"), false);
    utassert(SearchMatcherLen(&m) == 4);

    SearchMatcherCursorByOffset(&m, 0);
    utassert(SearchMatcherIndex(&m) == 0);
    // Inside a match takes that match.
    SearchMatcherCursorByOffset(&m, 6);
    utassert(SearchMatcherIndex(&m) == 2);
    // Between two takes the one after.
    SearchMatcherCursorByOffset(&m, 5);
    utassert(SearchMatcherIndex(&m) == 2);
    // Past the last one there is nothing after, so it stops on the last —
    // Rust walks the whole list and leaves the index where it ended.
    SearchMatcherCursorByOffset(&m, 100);
    utassert(SearchMatcherIndex(&m) == 3);
}

// The unchanged text is an early return in Rust, and it ends a replacement on
// the way out — so a replacement that did not move a byte still ends.
static void TheSameTextIsNotRescanned() {
    SearchMatcher m;
    SearchMatcherUpdate(&m, StrL("foo foo foo"));
    SearchMatcherUpdateQuery(&m, StrL("foo"), true);
    SearchMatcherSetIndex(&m, 2);

    SearchMatcherUpdate(&m, StrL("foo foo foo"));
    utassert(SearchMatcherIndex(&m) == 2);
    utassert(SearchMatcherLen(&m) == 3);

    SearchMatcherBeginReplacement(&m);
    SearchMatcherUpdate(&m, StrL("foo foo foo"));
    utassert(!m.replacing);
    // And with the flag down, the next real change puts the cursor back to
    // the top rather than clamping it.
    SearchMatcherUpdate(&m, StrL("foo foo"));
    utassert(SearchMatcherIndex(&m) == 0);
}

// identical_query_keeps_the_current_match
static void IdenticalQueryKeepsTheCurrentMatch() {
    SearchSession session;
    SearchSessionSetQuery(&session, StrL("foo"), true);
    SearchMatcherUpdate(&session.matcher, StrL("foo bar foo baz foo"));
    SearchMatcherCursorByOffset(&session.matcher, 12);
    utassert(SearchMatcherIndex(&session.matcher) == 2);

    // Reopening Find and the styled search panel's initial query echo both
    // update the session with the same query. Neither should reset the
    // previously active occurrence.
    SearchSessionSetQuery(&session, StrL("foo"), true);

    utassert(SearchMatcherIndex(&session.matcher) == 2);
    utassert(LabelIs(&session.matcher, "3/3"));
}

// a_query_set_without_the_panel_keeps_the_session_active_until_closed
static void AQuerySetWithoutThePanelKeepsTheSessionActiveUntilClosed() {
    SearchSession session;
    utassert(!SearchSessionIsActive(&session));

    session.open = true;
    session.active = true;
    utassert(SearchSessionIsActive(&session));
    session.open = false;
    session.active = false;
    utassert(!SearchSessionIsActive(&session));

    // A custom search UI never opens the panel; setting a query is what
    // turns the match highlights on, and closing turns them off again.
    session.active = true;
    utassert(SearchSessionIsActive(&session));
    utassert(!session.open);
    session.active = false;
    utassert(!SearchSessionIsActive(&session));
}

static void ExpectWhole(Str text, Str query, const Selection* want, int n) {
    SearchMatcher m;
    SearchMatcherUpdate(&m, text);
    SearchMatcherUpdateQuery(&m, query, false);
    SearchMatcherSetWholeWord(&m, true);
    utassert(SearchMatcherIsWholeWord(&m));
    utassert(SearchMatcherLen(&m) == n);
    for (int i = 0; i < n; i++) {
        utassert(RangeIs(m.ranges[i], want[i].start, want[i].end));
    }
}

// whole_word_filters_ascii_separators_digits_and_underscores
static void WholeWordFiltersAsciiSeparatorsDigitsAndUnderscores() {
    Selection one[] = {{0, 3}};
    ExpectWhole(StrL("cat catalog"), StrL("cat"), one, 1);
    Selection later[] = {{8, 11}};
    ExpectWhole(StrL("catalog cat"), StrL("cat"), later, 1);
    Selection both[] = {{0, 3}, {5, 8}};
    ExpectWhole(StrL("cat, cat."), StrL("cat"), both, 2);
    Selection tail[] = {{11, 14}};
    ExpectWhole(StrL("cat_2 cat2 cat"), StrL("cat"), tail, 1);
    Selection last[] = {{10, 13}};
    ExpectWhole(StrL("2cat cat3 cat"), StrL("cat"), last, 1);
}

// whole_word_checks_whole_unicode_characters_on_both_sides
static void WholeWordChecksWholeUnicodeCharactersOnBothSides() {
    Selection cats[] = {{12, 15}, {30, 33}};
    ExpectWhole(StrL("caté écat cat 猫cat cat猫 cat"), StrL("cat"), cats, 2);
    Selection ideo[] = {{0, 3}, {11, 14}};
    ExpectWhole(StrL("猫 猫猫 猫"), StrL("猫"), ideo, 2);
}

// whole_word_keeps_later_valid_overlapping_match
static void WholeWordKeepsLaterValidOverlappingMatch() {
    Selection second[] = {{2, 6}};
    ExpectWhole(StrL("a-a-a-"), StrL("a-a-"), second, 1);
}

// whole_word_persists_across_query_edits_and_combines_with_case_mode
static void WholeWordPersistsAcrossQueryEditsAndCombinesWithCaseMode() {
    SearchMatcher m;
    SearchMatcherUpdate(&m, StrL("Cat cat CAT catalog"));
    SearchMatcherUpdateQuery(&m, StrL("cat"), true);
    utassert(SearchMatcherLen(&m) == 4);
    SearchMatcherSetWholeWord(&m, true);
    utassert(SearchMatcherIsWholeWord(&m));
    utassert(SearchMatcherLen(&m) == 3);
    utassert(RangeIs(m.ranges[0], 0, 3));
    utassert(RangeIs(m.ranges[1], 4, 7));
    utassert(RangeIs(m.ranges[2], 8, 11));

    SearchMatcherUpdateQuery(&m, StrL("Cat"), false);
    utassert(SearchMatcherIsWholeWord(&m));
    utassert(SearchMatcherLen(&m) == 1);
    utassert(RangeIs(m.ranges[0], 0, 3));

    SearchMatcherUpdateQuery(&m, StrL("cat"), true);
    utassert(SearchMatcherLen(&m) == 3);
    utassert(RangeIs(m.ranges[0], 0, 3));
    utassert(RangeIs(m.ranges[1], 4, 7));
    utassert(RangeIs(m.ranges[2], 8, 11));

    SearchMatcherSetWholeWord(&m, false);
    utassert(!SearchMatcherIsWholeWord(&m));
    utassert(SearchMatcherLen(&m) == 4);
    utassert(RangeIs(m.ranges[3], 12, 15));
}

// case_insensitive_search_folds_non_ascii_letters
static void CaseInsensitiveSearchFoldsNonAsciiLetters() {
    SearchMatcher m;
    SearchMatcherUpdate(&m, StrL("Привет привет ÄPFEL äpfel"));
    SearchMatcherUpdateQuery(&m, StrL("ПРИВЕТ"), true);
    utassert(SearchMatcherLen(&m) == 2);
    SearchMatcherUpdateQuery(&m, StrL("äpfel"), true);
    utassert(SearchMatcherLen(&m) == 2);

    // A case-sensitive search still tells the cases apart.
    SearchMatcherUpdateQuery(&m, StrL("привет"), false);
    utassert(SearchMatcherLen(&m) == 1);

    // Whole-word search applies to these matches too.
    SearchMatcherUpdate(&m, StrL("Été été étés"));
    SearchMatcherUpdateQuery(&m, StrL("été"), true);
    SearchMatcherSetWholeWord(&m, true);
    utassert(SearchMatcherLen(&m) == 2);
    utassert(RangeIs(m.ranges[0], 0, 5));
    utassert(RangeIs(m.ranges[1], 6, 11));

    // Local: the cases of a letter can differ in length, all three sigmas are
    // one letter, and a dotless i is not an i.
    SearchMatcherSetWholeWord(&m, false);
    SearchMatcherUpdate(&m, StrL("ẞa ßa"));
    SearchMatcherUpdateQuery(&m, StrL("ßA"), true);
    utassert(SearchMatcherLen(&m) == 2);
    utassert(RangeIs(m.ranges[0], 0, 4));
    utassert(RangeIs(m.ranges[1], 5, 8));
    SearchMatcherUpdate(&m, StrL("Σσς"));
    SearchMatcherUpdateQuery(&m, StrL("ς"), true);
    utassert(SearchMatcherLen(&m) == 3);
    SearchMatcherUpdate(&m, StrL("I i ı İ"));
    SearchMatcherUpdateQuery(&m, StrL("ı"), true);
    utassert(SearchMatcherLen(&m) == 1);
}

static void CurrentIsNoneWhileThereIsNoMatch() {
    SearchMatcher m;
    utassert(SearchMatcherCurrentIndex(&m) == -1);
    utassert(LabelIs(&m, "0/0"));
    SearchMatcherUpdate(&m, StrL("foo bar foo"));
    SearchMatcherUpdateQuery(&m, StrL("foo"), true);
    utassert(SearchMatcherCurrentIndex(&m) == 0);
    utassert(LabelIs(&m, "1/2"));
    SearchMatcherSetIndex(&m, 1);
    utassert(SearchMatcherCurrentIndex(&m) == 1);
    utassert(LabelIs(&m, "2/2"));
}

struct SearchSpans {
    const char* query;
    int n;
    Selection spans[4];
};

static bool MatchesAre(const SearchMatcher* m, const Selection* want, int n) {
    if (SearchMatcherLen(m) != n) return false;
    for (int i = 0; i < n; i++) {
        if (!RangeIs(m->ranges[i], want[i].start, want[i].end)) return false;
    }
    return true;
}

static void RegexMatcher(SearchMatcher* m, const char* text, const char* query,
                         bool caseInsensitive) {
    SearchMatcherUpdate(m, Str(text));
    SearchMatcherUpdateQuery(m, Str(query), caseInsensitive);
    SearchMatcherSetRegex(m, true);
}

static void CheckRegexSpans(const char* text, const SearchSpans& row) {
    SearchMatcher m;
    RegexMatcher(&m, text, row.query, false);
    bool ok = !SearchMatcherIsInvalid(&m) && MatchesAre(&m, row.spans, row.n);
    if (!ok) {
        logf("regex %s in %s: %d matches\n", Str(row.query), Str(text),
             SearchMatcherLen(&m));
        for (int i = 0; i < SearchMatcherLen(&m); i++) {
            logf("  %d..%d\n", m.ranges[i].start, m.ranges[i].end);
        }
    }
    utassert(ok);
}

static void RegexAnchorsToLinesAndSpansThemOnlyWhenAsked() {
    const char* text = "\xC3\xA9t\xC3\xA9\r\ntwo\nthree four\r\n";
    const SearchSpans rows[] = {
        // The line break is in neither match, whichever one it is.
        {"^\\w+$", 2, {{0, 5}, {7, 10}}},
        {"^.+$", 3, {{0, 5}, {7, 10}, {11, 21}}},
        // A line break in the query matches one in the text, as it does in a
        // literal search.
        {"two\nthree", 1, {{7, 16}}},
        {"two\\sthree", 1, {{7, 16}}},
        {"two.three", 0, {}},
    };
    for (const SearchSpans& row : rows) CheckRegexSpans(text, row);
}

static void RegexLeavesOutMatchesOfNoCharacters() {
    SearchMatcher m;
    RegexMatcher(&m, "baac\n\na", "a*", false);
    const Selection want[] = {{1, 3}, {6, 7}};
    utassert(MatchesAre(&m, want, 2));
    utassert(LabelIs(&m, "1/2"));
    const char* queries[] = {"^", "$", "\\b", "x*", "a*?", "()"};
    for (const char* query : queries) {
        SearchMatcherUpdateQuery(&m, Str(query), false);
        utassert(SearchMatcherIsEmpty(&m));
        utassert(!SearchMatcherIsInvalid(&m));
        utassert(LabelIs(&m, "0/0"));
        Selection r = {};
        utassert(!SearchMatcherNext(&m, &r));
        utassert(!SearchMatcherPrev(&m, &r));
    }
}

static void AMatchThatEndsAtTheOffsetIsBeforeIt() {
    SearchMatcher m;
    RegexMatcher(&m, "a\nb\nc\n", ".\\n", false);
    const int rows[][2] = {{0, 0}, {1, 0}, {2, 1}, {4, 2}, {6, 2}};
    for (const auto& row : rows) {
        SearchMatcherCursorByOffset(&m, row[0]);
        utassert(SearchMatcherIndex(&m) == row[1]);
    }
}

static void InvalidRegexMatchesNothingUntilItIsCompleted() {
    SearchMatcher m;
    RegexMatcher(&m, "f(x) [y]", "", true);
    utassert(!SearchMatcherIsInvalid(&m));
    struct Row {
        const char* query;
        bool invalid;
        int n;
    };
    const Row rows[] = {
        {"[", true, 0},
        {"[x", true, 0},
        {"[xy]", false, 2},
        {"*", true, 0},
        // Valid syntax, refused for the memory it would take.
        {"((\\w{100}){100}){100}", true, 0},
        {"", false, 0},
        {"[", true, 0},
    };
    for (const Row& row : rows) {
        SearchMatcherUpdateQuery(&m, Str(row.query), true);
        utassert(SearchMatcherIsInvalid(&m) == row.invalid);
        utassert(SearchMatcherLen(&m) == row.n);
    }
    // The same query is fine as literal text.
    SearchMatcherSetRegex(&m, false);
    utassert(!SearchMatcherIsInvalid(&m));
    const Selection want[] = {{5, 6}};
    utassert(MatchesAre(&m, want, 1));
}

static void RegexCombinesWithCaseModeAndWholeWord() {
    const char* text =
        "Cat cat catalog CATALOG \xE7\x8C\xAB"
        "cat";
    SearchMatcher m;
    RegexMatcher(&m, text, "cat|catalog", false);
    const Selection plain[] = {{4, 7}, {8, 11}, {27, 30}};
    utassert(MatchesAre(&m, plain, 3));

    // The bounds choose the alternative, so the first one that matches does
    // not hide the whole word.
    SearchMatcherSetWholeWord(&m, true);
    const Selection whole[] = {{4, 7}, {8, 15}};
    utassert(MatchesAre(&m, whole, 2));
    SearchMatcherUpdateQuery(&m, StrL("cat|catalog"), true);
    const Selection folded[] = {{0, 3}, {4, 7}, {8, 15}, {16, 23}};
    utassert(MatchesAre(&m, folded, 4));

    // The comment does not hide the bounds.
    SearchMatcherUpdateQuery(&m, StrL("(?x)cat # animal"), false);
    utassert(!SearchMatcherIsInvalid(&m));
    utassert(MatchesAre(&m, plain, 1));

    // Unlike \b, the bounds need no word character at the ends of the match.
    SearchMatcher symbols;
    RegexMatcher(&symbols, "a+b + ", "\\+", false);
    SearchMatcherSetWholeWord(&symbols, true);
    const Selection plus[] = {{4, 5}};
    utassert(MatchesAre(&symbols, plus, 1));

    // Not a pattern on its own, even if a group around it makes it one.
    SearchMatcherUpdateQuery(&m, StrL("cat)(alog"), true);
    utassert(SearchMatcherIsInvalid(&m));

    SearchMatcherUpdateQuery(&m, StrL("cat.*"), true);
    SearchMatcherSetWholeWord(&m, false);
    const Selection all[] = {{0, 30}};
    utassert(MatchesAre(&m, all, 1));
    SearchMatcherUpdate(&m, StrL("a xcat"));
    const Selection last[] = {{3, 6}};
    utassert(MatchesAre(&m, last, 1));
}

// The rest is for base/regex.cpp, which stands in for the regex crate. Each
// answer is what the crate finds.
static void RegexSyntaxOfTheCrate() {
    const SearchSpans abc[] = {
        // Leftmost first, not longest.
        {"b|bc|abd", 2, {{1, 2}, {5, 6}}},
        {"a(?:b|bc)", 2, {{0, 2}, {4, 6}}},
        {"[a-c]+", 2, {{0, 3}, {4, 7}}},
        {"[a-c]{2}", 2, {{0, 2}, {4, 6}}},
        {"[a-c]{2,}?", 2, {{0, 2}, {4, 6}}},
        {"[^a-c]", 1, {{3, 4}}},
        {"(?P<x>a)(?<y>b)", 2, {{0, 2}, {4, 6}}},
        {"(?i)B", 2, {{1, 2}, {5, 6}}},
        {"(?i:B)c", 2, {{1, 3}, {5, 7}}},
        {"\\Aabc", 1, {{0, 3}}},
        {"abc\\z", 1, {{4, 7}}},
        {"\\x62", 2, {{1, 2}, {5, 6}}},
        {"\\x{62}c", 2, {{1, 3}, {5, 7}}},
        {"[[:alpha:]&&[^b]]", 4, {{0, 1}, {2, 3}, {4, 5}, {6, 7}}},
        {"[a-c--b]", 4, {{0, 1}, {2, 3}, {4, 5}, {6, 7}}},
        {"[a-b~~b-c]", 4, {{0, 1}, {2, 3}, {4, 5}, {6, 7}}},
        {"(?x) a b # c", 2, {{0, 2}, {4, 6}}},
        {"(a|ab)(c|bcd)?", 2, {{0, 1}, {4, 5}}},
        {"(?:a?)*b", 2, {{0, 2}, {4, 6}}},
        {"(?:|a)+", 0, {}},
        {"(?:a|)+", 2, {{0, 1}, {4, 5}}},
        {"\\<a", 2, {{0, 1}, {4, 5}}},
        {"c\\b{end}", 2, {{2, 3}, {6, 7}}},
    };
    for (const SearchSpans& row : abc) CheckRegexSpans("abc abc", row);

    const SearchSpans mixed[] = {
        {"\\d+", 1, {{5, 7}}},
        {"\\p{Lu}", 1, {{0, 2}}},
        {"\\p{Greek}+", 1, {{8, 10}}},
        {"\\p{Han}", 1, {{11, 14}}},
        {"\\PL+", 3, {{4, 8}, {10, 11}, {14, 16}}},
        {"(?-u)[a-z]+", 1, {{2, 4}}},
        // The square is a number, but not a word character.
        {"\\w+$", 0, {}},
        {"(?i)\xC3\xA9", 1, {{0, 2}}},
        {"[-a]", 0, {}},
        {"[]a]", 0, {}},
    };
    // É, "te 12 ", omega, a space, a character of Han and a square.
    const char* text = "\xC3\x89te 12 \xCF\x89 \xE7\x8C\xAB\xC2\xB2";
    for (const SearchSpans& row : mixed) CheckRegexSpans(text, row);
}

static void RegexRefusesWhatTheCrateDoes() {
    const char* bad[] = {
        "(",           ")",         "a)",        "(?=a)",    "(?!a)",
        "(?<=a)",      "(?<!a)",    "(a)\\1",    "\\0",      "\\q",
        "\\",          "a{",        "a{2",       "a{3,2}",   "a{,}",
        "{2}",         "|*",        "(?i)*",     "[z-a]",    "[a-\\d]",
        "[]",          "[a",        "(?P<a>b",   "(?P<1>b)", "(?P<a>b)(?P<a>c)",
        "(?ii)a",      "(?-)a",     "(?)a",      "(?z)a",    "\\xZZ",
        "\\x{110000}", "\\p{Nope}", "\\b{nope}", "(?-u)\\W", "[\\b]",
    };
    for (const char* pattern : bad) {
        Regex* re = RegexNew(Str(pattern), RegexOptions{});
        if (re) logf("regex %s is valid\n", Str(pattern));
        utassert(!re);
        RegexFree(re);
    }
    const char* good[] = {
        "]",     "}",          "a{2,3}?", "\\-\\#\\&\\~", "^*",       "a**",
        "()",    "(?i)",       "[a-]",    "[\\]]",        "[&&a]",    "a{ 2 }",
        "a{,2}", "\\b{start}", "|",       "[[:^digit:]]", "[a[b-c]]",
    };
    for (const char* pattern : good) {
        Regex* re = RegexNew(Str(pattern), RegexOptions{});
        if (!re) logf("regex %s is not valid\n", Str(pattern));
        utassert(re);
        RegexFree(re);
    }
}

void TestSearchMatcher() {
    FindsNavigatesAndKeepsItsPlaceThroughAReplacement();
    IdenticalQueryKeepsTheCurrentMatch();
    NextWrapsToTheStart();
    AReplacementLeavesTheCursorOnWhatIsNowUnderIt();
    AReplacementClampsTheCursorIntoWhatIsLeft();
    TheScanItself();
    TheCursorStartsAtWhatWasOnScreen();
    TheSameTextIsNotRescanned();
    AQuerySetWithoutThePanelKeepsTheSessionActiveUntilClosed();
    CurrentIsNoneWhileThereIsNoMatch();
    WholeWordFiltersAsciiSeparatorsDigitsAndUnderscores();
    WholeWordChecksWholeUnicodeCharactersOnBothSides();
    WholeWordKeepsLaterValidOverlappingMatch();
    WholeWordPersistsAcrossQueryEditsAndCombinesWithCaseMode();
    CaseInsensitiveSearchFoldsNonAsciiLetters();
    RegexAnchorsToLinesAndSpansThemOnlyWhenAsked();
    RegexLeavesOutMatchesOfNoCharacters();
    AMatchThatEndsAtTheOffsetIsBeforeIt();
    InvalidRegexMatchesNothingUntilItIsCompleted();
    RegexCombinesWithCaseModeAndWholeWord();
    RegexSyntaxOfTheCrate();
    RegexRefusesWhatTheCrateDoes();
}
