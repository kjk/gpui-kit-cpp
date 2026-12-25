/* Port of the tests of crates/base/src/input/editor/bracket_match.rs, and of
   the bracket tests of input/base/state.rs, input/base/element.rs,
   crates/component/src/highlighter/input_adapter.rs, input/syntax_context.rs
   and crates/kit/tests/integration/input/editor.rs. */

#include "Test.h"

namespace {

bool Always(void*, int) {
    return true;
}
bool Never(void*) {
    return false;
}

// Text in double quotes is not code.
bool OutsideQuotes(void* data, int offset) {
    Str text = *(Str*)data;
    int quotes = 0;
    for (int i = 0; i < offset; i++) quotes += text.s[i] == '"';
    return quotes % 2 == 0;
}

// Matches the brackets of `spec`, where `|` is a caret, and writes what was
// found between `<` and `>`.
Str Matched(Arena* a, const char* spec, const BracketPair* pairs, int nPairs) {
    StrBuilder raw;
    Vec<int> carets;
    for (const char* c = spec; *c; c++) {
        if (*c == '|') {
            VecAppend(carets, len(raw));
        } else {
            raw.AppendChar(*c);
        }
    }
    Str text = StrDup(a, Str(raw.els, len(raw)));
    BracketQueries queries = {&text, &OutsideQuotes, &Never};
    Vec<Selection> found;
    MatchingBrackets(text, carets.els, len(carets), pairs, nPairs, queries,
                     &found);
    Vec<int> reversed;
    for (int i = len(carets) - 1; i >= 0; i--) VecAppend(reversed, carets[i]);
    Vec<Selection> again;
    MatchingBrackets(text, reversed.els, len(reversed), pairs, nPairs, queries,
                     &again);
    utassert(len(again) == len(found));
    StrBuilder out;
    int at = 0;
    for (int i = 0; i < len(found); i++) {
        utassert(i < len(again) && again[i].start == found[i].start &&
                 again[i].end == found[i].end);
        out.Append(Str(text.s + at, found[i].start - at));
        out.AppendChar('<');
        out.Append(Str(text.s + found[i].start, found[i].Len()));
        out.AppendChar('>');
        at = found[i].end;
    }
    out.Append(Str(text.s + at, len(text) - at));
    return StrDup(a, Str(out.els, len(out)));
}

template <int N, int M>
void CheckMatched(const BracketPair (&pairs)[N],
                  const char* const (&cases)[M][2]) {
    Arena* a = ArenaNew();
    for (const auto& test : cases) {
        Str got = Matched(a, test[0], pairs, N);
        if (!StrEq(got, Str(test[1]))) {
            printf("%s\n got: %.*s\nwant: %s\n", test[0], len(got), got.s,
                   test[1]);
        }
        utassert(StrEq(got, Str(test[1])));
    }
    ArenaDelete(a);
}

void ABracketIsMatchedPastNestedPairsAndStrings() {
    const BracketPair pairs[] = {
        {StrL("("), StrL(")")}, {StrL("["), StrL("]")}, {StrL("{"), StrL("}")}};
    CheckMatched(pairs, {
                            {"|(a (é) [)", "<(>a (é) [<)>"},
                            {"(|a (é) [)", "<(>a (é) [<)>"},
                            {"(a (é) [)|", "<(>a (é) [<)>"},
                            {"(a (é|) [)", "(a <(>é<)> [)"},
                            {"|(\")\" )", "<(>\")\" <)>"},
                            {"(\"(|)\")", "(\"()\")"},
                            {"{|\r\n  a\r\n}", "<{>\r\n  a\r\n<}>"},
                            {"|(a) [b|]", "<(>a<)> <[>b<]>"},
                            // Between two brackets, the one after the caret if
                            // it has a partner.
                            {"()|()", "()<(><)>"},
                            {"()|(", "<(><)>("},
                            {"(|)", "<(><)>"},
                            // Without a partner.
                            {"|(", "("},
                            {"|(a]", "(a]"},
                            {")|", ")"},
                            {"(a|b)", "(ab)"},
                        });
}

void WordsMatchWholeAndInAnyLetterCase() {
    const BracketPair pairs[] = {
        {StrL("IF"), StrL("END_IF")}, {StrL("begin"), StrL("end")},
        {StrL("do"), StrL("end")},    {StrL("try"), StrL("catch")},
        {StrL("catch"), StrL("end")}, {StrL("~"), StrL("~")}};
    CheckMatched(
        pairs,
        {
            {"|IF elif if END_IF end_if", "<IF> elif if END_IF <end_if>"},
            {"if iffy END|_IF", "<if> iffy <END_IF>"},
            // `end` closes both, so the one of the nested `do` is not taken.
            {"|begin do end end", "<begin> do end <end>"},
            {"begin do end end|", "<begin> do end <end>"},
            // `catch` closes one pair and opens another, so it is an opening
            // one.
            {"try |catch end", "try <catch> <end>"},
            {"|try catch end", "try catch end"},
            {"|~a~", "~a~"},
        });
}

void OverlappingDelimitersAreMarkedOnlyInWholePairs() {
    const BracketPair pairs[] = {
        {StrL("["), StrL("]")},   {StrL("[["), StrL("]]")},
        {StrL("/*"), StrL("*/")}, {StrL("if"), StrL("end if")},
        {StrL("("), StrL(")")},   {StrL("(\""), StrL("\")")}};
    CheckMatched(
        pairs,
        {
            {"|[[a [b] ]]", "<[[>a [b] <]]>"},
            {"[[a [b] ]]|", "<[[>a [b] <]]>"},
            // The first two of `]]]` close `[[` from either end.
            {"|[[a[b]]]", "<[[>a[b<]]>]"},
            {"[[a[b]]]|", "[[a[b]]]"},
            {"|[[a[b]]]|", "<[[>a[b<]]>]"},
            // The `]` that is left of `]]]` is also a half of `]]`.
            {"|[x]]]", "[x]]]"},
            {"[x]]|]", "[x]]]"},
            {"[x]]]|", "[x]]]"},
            // Two carets read the same characters as parts of different pairs.
            {"|/*a*/*b*/", "</*>a<*/>*b*/"},
            {"/*a*/*b*/|", "/*a*</*>b<*/>"},
            {"|/*a*/*b*/|", "</*>a<*/>*b*/"},
            {"|if a end if", "<if> a <end if>"},
            {"if a end if|", "<if> a <end if>"},
            // The longer `")` starts in the string, so only the `)` in it
            // counts.
            {"|( \"a\")", "<(> \"a\"<)>"},
            {"( \"a\")|", "<(> \"a\"<)>"},
        });
}

Str Repeated(Arena* a, const char* open, const char* unit, int times,
             const char* close) {
    StrBuilder out;
    out.Append(Str(open));
    for (int i = 0; i < times; i++) out.Append(Str(unit));
    out.Append(Str(close));
    return StrDup(a, Str(out.els, len(out)));
}

void APartnerIsSearchedForUpToADistanceTheCaretsDivide() {
    Arena* a = ArenaNew();
    const BracketPair pair = {StrL("("), StrL(")")};
    auto find = [&](int distance, int nCarets) {
        Str text = Repeated(a, "(", " ", distance, ")");
        const int carets[] = {0, 10};
        Vec<Selection> found;
        MatchingBrackets(text, carets, nCarets, &pair, 1,
                         {nullptr, &Always, &Never}, &found);
        return len(found);
    };
    utassert(find(kMaxBracketSearchDistance - 1, 1) == 2);
    utassert(find(kMaxBracketSearchDistance, 1) == 0);
    utassert(find(kMaxBracketSearchDistance / 2, 2) == 0);
    ArenaDelete(a);
}

void ALateSearchReadsNoFurther() {
    Arena* a = ArenaNew();
    const BracketPair pair = {StrL("("), StrL(")")};
    int distance = kMaxBracketSearchDistance - 1;
    // In text without brackets too, where nothing asks what is code.
    for (Str text : {Repeated(a, "(", " ", distance, ")"),
                     Repeated(a, "(", "()", distance / 2, ")")}) {
        int checks = 0;
        const int carets[] = {0, 1, 2};
        Vec<Selection> found;
        MatchingBrackets(
            text, carets, 3, &pair, 1,
            {&checks, &Always, [](void* data) { return (*(int*)data)++ >= 2; }},
            &found);
        // The last check is for the second caret, which is not looked at.
        utassert(len(found) == 0 && checks == 4);
    }
    ArenaDelete(a);
}

// ─── in an editor ─────────────────────────────────────────────────────────

struct SyntaxAnswer {
    int queries = 0;
    double takesMs = 0;
    bool quotes = false;

    static SyntaxContext At(void* data, Str text, int offset) {
        auto* self = (SyntaxAnswer*)data;
        self->queries++;
        TestMoveClock(self->takesMs);
        return self->quotes && !OutsideQuotes(&text, offset)
                   ? SyntaxContext::String
                   : SyntaxContext::Code;
    }
    static bool Provide(void* data, Str, SyntaxContextProvider* out) {
        *out = {data, &SyntaxAnswer::At};
        return true;
    }
};

struct BracketView {
    InputState editor;
    bool themed = false;
    float width = 0;

    static El* Render(BracketView* self, Ctx* cx) {
        InputState* s = &self->editor;
        El* editor = nullptr;
        if (self->themed) {
            editor = component::Editor::New(cx, StrL("editor"), s)
                         ->Language(StrL("json"))
                         ->H(200)
                         ->IntoEl();
        } else {
            InputEditorStyle style;
            style.background = Rgba8(255, 255, 255, 255);
            editor =
                InputBase::New(cx, StrL("frame"), true, AccessibilityRole::None)
                    ->BindInputText(s)
                    ->W(kFill)
                    ->H(kFill)
                    ->ClipY()
                    ->ScrollY(InputLayoutScrollY(s))
                    ->ScrollFromPath()
                    ->Child(Editor::New(cx, s, style));
        }
        return Div(cx->a)->SizeFull()->Child(editor);
    }
};

Str LanguageOf(void* data) {
    return *(Str*)data;
}

// An editor with focus in an active window, where brackets are outlined.
struct BracketEditor {
    App* app = nullptr;
    Window* win = nullptr;
    InputState* s = nullptr;
    Str language = StrL("sql");
    SyntaxAnswer answer;

    explicit BracketEditor(const char* spec = "", bool wrap = false,
                           bool themed = false) {
        app = TestAppNew();
        if (themed) component::Init(app);
        auto entity = EntityNew<BracketView>(app);
        entity.Get(app)->themed = themed;
        s = &entity.Get(app)->editor;
        s->kind = InputKind::Editor;
        s->mode.kind = LayoutModeKind::CodeEditor;
        s->mode.folding = true;
        s->softWrap = wrap;
        s->highlighter.language = &LanguageOf;
        s->highlighter.data = &language;
        if (!themed) {
            LanguageProvider provider;
            provider.data = &answer;
            provider.syntaxContextProvider = &SyntaxAnswer::Provide;
            InputSetLanguageProvider(app, provider);
        }
        win = TestWindowOpen(app, entity, 240, 240, 1);
        WindowSetActive(win, true);
        InputFocus(s, app, win);
        if (spec[0]) Set(spec);
    }
    ~BracketEditor() { TestAppFree(app); }

    void Draw() {
        AppInvalidate(win);
        TestDraw(win);
    }
    void Caret(int start, int end) {
        InputSetSelectedRange(s, app, win, start, end);
        Draw();
    }
    // `|` is a caret, the first one the active one.
    void Set(const char* spec) {
        StrBuilder text;
        Vec<InputSelection> carets;
        for (const char* c = spec; *c; c++) {
            if (*c == '|') {
                VecAppend(carets, InputSelection{{len(text), len(text)}});
            } else {
                text.AppendChar(*c);
            }
        }
        InputSetValue(s, Str(text.els, len(text)));
        InputSetSelections(s, app, win, carets.els, len(carets));
        Draw();
    }
    // What is outlined now, as `start-end` for each.
    bool Shows(const char* want) {
        Draw();
        StrBuilder got;
        for (Selection range : s->bracketMatches.ranges) {
            if (len(got) > 0) got.AppendChar(' ');
            got.Append(fmt("%d-%d", range.start, range.end));
        }
        Str text = Str(got.els, len(got));
        bool same = StrEq(text, Str(want));
        if (!same) printf("got: %.*s want: %s\n", len(text), text.s, want);
        return same;
    }
    // The same once the text and the carets rest.
    bool Finds(const char* want) {
        Draw();
        TestAdvanceClock(app, kBracketSearchDelayMs);
        return Shows(want);
    }
    void Type(const char* text) {
        InputReplaceTextInRange(s, app, win, nullptr, Str(text));
    }
    void Replace(int start, int end, const char* text) {
        Selection range = {start, end};
        InputReplaceTextInRange(s, app, win, &range, Str(text));
    }
    void Perform(InputAction action) {
        InputPerform(s, app, win, action, false);
    }
    int Outlines(Bounds* out, int cap) {
        Draw();
        TestAdvanceClock(app, kBracketSearchDelayMs);
        Draw();
        return InputLastBracketOutlines(s, win, out, cap);
    }
};

// state.rs test_bracket_matches_follow_the_text_the_carets_and_the_language.
void BracketMatchesFollowTheTextTheCaretsAndTheLanguage() {
    BracketEditor e;
    e.answer.quotes = true;
    static const BracketPair words[] = {{StrL("begin"), StrL("end")}};
    LanguageConfig config = LanguageConfig::Default();
    config.brackets = words;
    config.nBrackets = 1;
    InputSetLanguageConfig(e.app, StrL("words"), config);
    config.brackets = nullptr;
    config.nBrackets = 0;
    InputSetLanguageConfig(e.app, StrL("prose"), config);

    e.answer.queries = 0;
    e.Set("|(\")\") begin [b|] end");
    utassert(e.Finds("0-1 4-5 12-13 14-15"));
    utassert(e.Finds("0-1 4-5 12-13 14-15"));
    // Each bracket once, and not again.
    utassert(e.answer.queries == 5);

    // The caret stays at the same offset through the edit and its undo.
    e.Set("a(b)|");
    utassert(e.Finds("1-2 3-4"));
    e.Replace(0, 4, "(é)");
    utassert(e.Finds("0-1 3-4"));
    e.Perform(InputAction::Undo);
    utassert(e.Finds("1-2 3-4"));
    InputSetValue(e.s, StrL("[ab]"));
    e.Caret(4, 4);
    utassert(e.Finds("0-1 3-4"));

    e.Set("(a) |begin end");
    utassert(e.Finds(""));
    e.language = StrL("words");
    utassert(e.Finds("4-9 10-13"));

    // A selection.
    e.Caret(4, 9);
    utassert(e.Finds(""));
    e.Set("|begin end");
    InputSetEditability(e.s, true, false);
    utassert(e.Finds(""));
    InputSetEditability(e.s, false, false);
    utassert(e.Finds("0-5 6-9"));
    InputBlur(e.s, e.app, e.win);
    utassert(e.Finds(""));
    InputFocus(e.s, e.app, e.win);
    utassert(e.Finds("0-5 6-9"));
    WindowSetActive(e.win, false);
    utassert(e.Finds(""));
    WindowSetActive(e.win, true);
    utassert(e.Finds("0-5 6-9"));
    e.language = StrL("prose");
    utassert(e.Finds(""));
}

// state.rs test_bracket_matches_wait_until_the_text_and_the_carets_rest.
void BracketMatchesWaitUntilTheTextAndTheCaretsRest() {
    BracketEditor e("f(|) [b]");
    utassert(e.Finds("1-2 2-3"));

    // Until the search, the outlines move with the text.
    e.answer.queries = 0;
    for (int close = 3; close <= 5; close++) {
        e.Type("a");
        Arena* a = ArenaNew();
        Str want = StrDup(a, fmt("1-2 %d-%d", close, close + 1));
        utassert(e.Shows(want.s));
        TestAdvanceClock(e.app, kBracketSearchDelayMs / 2);
        utassert(e.Shows(want.s));
        ArenaDelete(a);
    }
    e.Perform(InputAction::Undo);
    utassert(e.Shows("1-2 2-3"));
    e.Perform(InputAction::Redo);
    utassert(e.Shows("1-2 5-6"));
    // Typing does not pay for a search.
    utassert(e.answer.queries == 0);
    utassert(e.Finds("1-2 5-6"));

    // An edited bracket loses its outline, and so does all of a new text.
    e.Replace(0, 2, "g");
    utassert(e.Shows("4-5"));
    InputSetValue(e.s, StrL("f(aaa) [b]"));
    e.Caret(5, 5);
    utassert(e.Shows(""));
    utassert(e.Finds("1-2 5-6"));

    // A caret on its way to another bracket does not make the outlines blink.
    for (int offset : {6, 7}) {
        e.Caret(offset, offset);
        utassert(e.Shows("1-2 5-6"));
        TestAdvanceClock(e.app, kBracketSearchDelayMs / 2);
    }
    utassert(e.Finds("7-8 9-10"));
    e.Caret(6, 9);
    utassert(e.Shows(""));
}

// state.rs test_bracket_matches_can_be_turned_off.
void BracketMatchesCanBeTurnedOff() {
    BracketEditor e("f(|)");
    utassert(e.s->matchBrackets);
    utassert(e.Finds("1-2 2-3"));

    // Off, the outlines go at once, and nothing searches or waits to: not after
    // a new tree of the highlighter, an edit, nor a caret move.
    auto isWaiting = [&] {
        e.Draw();
        return e.s->bracketMatches.isWaiting;
    };
    e.answer.queries = 0;
    InputSetMatchBrackets(e.s, false, e.app, e.win);
    utassert(len(e.s->bracketMatches.ranges) == 0);
    InputRefreshBracketMatches(e.s);
    utassert(!isWaiting());
    e.Type("a");
    utassert(!isWaiting());
    e.Caret(1, 1);
    utassert(!isWaiting());
    utassert(e.Finds(""));
    utassert(e.answer.queries == 0);

    // On again, it searches without an edit, also when it is off for a moment.
    for (int i = 0; i < 2; i++) {
        e.answer.queries = 0;
        InputSetMatchBrackets(e.s, false, e.app, e.win);
        InputSetMatchBrackets(e.s, true, e.app, e.win);
        utassert(isWaiting());
        utassert(e.Finds("1-2 3-4"));
        utassert(e.answer.queries != 0);
    }

    // Turning it off drops a search that was on its way.
    e.Caret(0, 0);
    utassert(isWaiting());
    e.answer.queries = 0;
    InputSetMatchBrackets(e.s, false, e.app, e.win);
    utassert(e.Finds(""));
    utassert(e.answer.queries == 0);
}

// state.rs test_bracket_matches_are_none_when_the_search_is_late.
void BracketMatchesAreNoneWhenTheSearchIsLate() {
    BracketEditor e;
    e.answer.takesMs = 1;
    e.Set("|([])");
    utassert(e.Finds("0-1 3-4"));
    // The first caret has its pair by then, but not the second.
    e.Set("|() |((((((((()))))))))");
    utassert(e.Finds(""));
    // The last query is the one that takes too long.
    e.answer.takesMs = 2;
    e.Set("|()");
    utassert(e.Finds(""));
}

// Tells what is code from a tree that arrives after the text.
struct LateTree {
    bool parsed = false;
    int n = 0;
    SyntaxContextRange one = {};

    static int Contexts(void* data, Selection, Arena* a,
                        SyntaxContextRange** out) {
        auto* self = (LateTree*)data;
        if (!self->parsed) return -1;
        *out = ArenaNew<SyntaxContextRange>(a);
        **out = self->one;
        return self->n;
    }
};

// state.rs test_bracket_matches_ask_the_highlighter_before_the_provider.
void BracketMatchesAskTheHighlighterBeforeTheProvider() {
    BracketEditor e;
    LateTree tree;
    e.s->highlighter = {};
    e.s->highlighter.data = &tree;
    e.s->highlighter.syntaxContexts = &LateTree::Contexts;
    e.Set("|()))");
    utassert(e.Finds("0-1 1-2"));
    // The highlighter has no answer yet.
    utassert(e.answer.queries == 2);
    e.answer.queries = 0;
    tree = {true, 1, {{1, 2}, SyntaxContext::String}};
    utassert(e.Finds("0-1 1-2"));
    InputRefreshBracketMatches(e.s);
    utassert(e.Shows("0-1 2-3"));
    LateTree onlyCode = {true, 0, {}};
    e.s->highlighter.data = &onlyCode;
    utassert(e.Finds("0-1 1-2"));
    utassert(e.answer.queries == 0);
}

// state.rs test_bracket_matches_are_at_the_caret_of_a_composition.
void BracketMatchesAreAtTheCaretOfAComposition() {
    BracketEditor e;
    // The composition selects its start, and its caret is drawn at its end.
    Selection start = {0, 0};
    InputReplaceAndMarkText(e.s, e.app, e.win, nullptr, StrL("x()"), &start);
    utassert(e.Finds("1-2 2-3"));
    InputUnmarkText(e.s, e.app, e.win);
    utassert(e.Finds(""));
}

bool Near(float a, float b) {
    return fabsf(a - b) <= 1.f;
}

int ParameterHint(void*, Str, Selection, InlayHint* out, int cap) {
    if (cap > 0) {
        out[0] = InlayHint{};
        out[0].position.column = 2;
        out[0].label = StrL("name: ");
        out[0].kind = InlayHintKind::Parameter;
    }
    return 1;
}

void ShowCompletion(BracketEditor& e, const char* text) {
    e.s->inlineCompletion.text = Str(text);
    e.s->inlineCompletion.at = InputCursor(e.s);
    e.s->inlineCompletion.asked = true;
}

// element.rs
// bracket_outlines_are_on_the_brackets_past_hints_wraps_and_ghost_lines.
void BracketOutlinesAreOnTheBracketsPastHintsWrapsAndGhostLines() {
    BracketEditor e(
        "f|(x,\nword word word word word word word word word word )", true);
    Lsp lsp;
    lsp.InlayHints({nullptr, &ParameterHint}).Install(e.s);
    TestAdvanceClock(e.app, 200);
    utassert(e.s->inlayHints && len(e.s->inlayHints->items) == 1);
    Bounds before[4];
    utassert(e.Outlines(before, 4) == 2);
    // The hint after the opening bracket is not part of its outline.
    utassert(Near(before[0].w, before[1].w));
    InputPaintedVisualRow rows[8];
    int n = InputLastVisualRows(e.s, e.win, rows, 8);
    utassert(n > 2);
    utassert(Near(before[0].y, rows[0].text.y));
    utassert(Near(before[1].y, rows[n - 1].text.y));

    ShowCompletion(e, "\nghost");
    Bounds after[4];
    utassert(e.Outlines(after, 4) == 2);
    utassert(Near(after[0].y, before[0].y));
    utassert(Near(after[1].y, before[1].y + before[1].h));
    e.s->inlineCompletion = {};
}

// element.rs a_bracket_under_an_inline_completion_has_no_outline.
void ABracketUnderAnInlineCompletionHasNoOutline() {
    BracketEditor e("f(|)");
    Bounds before[4];
    utassert(e.Outlines(before, 4) == 2);
    ShowCompletion(e, "value");
    Bounds after[4];
    utassert(e.Outlines(after, 4) == 1);
    utassert(Near(after[0].x, before[0].x));
    e.s->inlineCompletion = {};
    utassert(e.Outlines(after, 4) == 2);
}

// element.rs a_folded_bracket_has_no_outline.
void AFoldedBracketHasNoOutline() {
    BracketEditor e("|(\n)\nend");
    Bounds outlines[4];
    utassert(e.Outlines(outlines, 4) == 2);
    FoldRange fold = {0, 2};
    InputSetFoldCandidates(e.s, &fold, 1);
    FoldMapSetFolded(&e.s->folds, 0, true);
    utassert(e.Outlines(outlines, 4) == 1);
}

// kit the_bracket_at_the_caret_and_its_partner_are_outlined.
void TheBracketAtTheCaretAndItsPartnerAreOutlined() {
    BracketEditor e("", false, true);
    e.Set("|{\"a\": {}, \"b\": [1]}");
    utassert(e.Finds("0-1 18-19"));
    Bounds outlines[4];
    utassert(InputLastBracketOutlines(e.s, e.win, outlines, 4) == 2);
    Vec<RangeCorners> corners;
    utassert(InputLastRangeCorners(e.s, e.win, {18, 19}, &corners) == 1);
    utassert(Near(outlines[1].x, corners[0].topLeft.x));
    utassert(Near(outlines[1].Right(), corners[0].topRight.x));
    utassert(outlines[1].x > outlines[0].Right());
    e.Perform(InputAction::MoveRight);
    e.Perform(InputAction::MoveRight);
    utassert(e.Finds(""));
    e.Caret(17, 17);
    utassert(e.Finds("15-16 17-18"));
    e.Type("2");
    utassert(e.Finds("15-16 18-19"));
}

// input_adapter.rs
// the_syntax_contexts_are_from_the_last_tree_moved_along_with_the_edits, and
// syntax_context.rs over what the scanner knows.
void TheSyntaxContextsAreFromTheLastScanMovedAlongWithTheEdits() {
    BracketEditor e("", false, true);
    e.Set("[\"[\", 1]|");
    Arena* a = ArenaNew();
    const InputHighlighter& highlighter = e.s->highlighter;
    SyntaxContextRange* contexts = nullptr;
    utassert(highlighter.SyntaxContexts({0, 9}, a, &contexts) == 1);
    utassert(contexts[0].range.start == 1 && contexts[0].range.end == 4);
    utassert(contexts[0].context == SyntaxContext::String);
    // Clipped to the range.
    utassert(highlighter.SyntaxContexts({2, 3}, a, &contexts) == 1);
    utassert(contexts[0].range.start == 2 && contexts[0].range.end == 3);
    utassert(highlighter.SyntaxContexts({4, 9}, a, &contexts) == 0);

    // The key of an object is a string too.
    e.Set("{\"{\": 1}|");
    utassert(e.Finds("0-1 7-8"));

    // Too long to scan at once, so the runs are moved until the scan is done.
    StrBuilder text;
    text.Append(StrL("[\"[\", 1]"));
    for (int i = 0; i < 300 * 1024; i++) text.AppendChar(' ');
    InputSetValue(e.s, Str(text.els, len(text)));
    e.Draw();
    for (int i = 0; i < 200; i++) {
        if (highlighter.SyntaxContexts({0, 9}, a, &contexts) == 1) break;
        TestAdvanceClock(e.app, 20);
    }
    utassert(highlighter.SyntaxContexts({0, 9}, a, &contexts) == 1);
    e.Replace(0, 0, "  ");
    e.Draw();
    utassert(highlighter.SyntaxContexts({0, 11}, a, &contexts) == 1);
    utassert(contexts[0].range.start == 3 && contexts[0].range.end == 6);
    ArenaDelete(a);
}

} // namespace

void TestInputBrackets() {
    ABracketIsMatchedPastNestedPairsAndStrings();
    WordsMatchWholeAndInAnyLetterCase();
    OverlappingDelimitersAreMarkedOnlyInWholePairs();
    APartnerIsSearchedForUpToADistanceTheCaretsDivide();
    ALateSearchReadsNoFurther();
    BracketMatchesFollowTheTextTheCaretsAndTheLanguage();
    BracketMatchesWaitUntilTheTextAndTheCaretsRest();
    BracketMatchesCanBeTurnedOff();
    BracketMatchesAreNoneWhenTheSearchIsLate();
    BracketMatchesAskTheHighlighterBeforeTheProvider();
    BracketMatchesAreAtTheCaretOfAComposition();
    BracketOutlinesAreOnTheBracketsPastHintsWrapsAndGhostLines();
    ABracketUnderAnInlineCompletionHasNoOutline();
    AFoldedBracketHasNoOutline();
    TheBracketAtTheCaretAndItsPartnerAreOutlined();
    TheSyntaxContextsAreFromTheLastScanMovedAlongWithTheEdits();
}
