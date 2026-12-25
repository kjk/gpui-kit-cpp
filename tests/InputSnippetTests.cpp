/* Ported from crates/base/src/input/editor/lsp/snippet.rs, and
   tab_walks_through_the_stops_of_an_accepted_snippet of
   crates/kit/tests/integration/input/completions.rs. */

#define GPUI_INCLUDE_PRIVATE_API 1
#include "Test.h"

#include <ctype.h>

using namespace gpui;

// The text of a snippet, and the texts of its stops in the order Tab takes:
// "1:min|min 2:max 0:".
static Str ParseStops(Arena* a, Str source, Str* stops) {
    const SnippetVariable variables[] = {
        {StrL("TM_LINE_NUMBER"), StrL("7")},
        {StrL("TM_FILENAME"), {}},
    };
    SnippetSurroundings surroundings;
    surroundings.indent = StrL("  ");
    surroundings.tab = StrL("    ");
    surroundings.variables = variables;
    surroundings.nVariables = dimofi(variables);
    Snippet snippet;
    SnippetParse(a, source, surroundings, &snippet);
    ActiveSnippet active;
    for (const SnippetField& field : snippet.fields) {
        VecAppend(active.fields, field);
    }
    StrBuilder out(a);
    uint64_t stop = 0;
    while (active.Neighbor(true, &stop)) {
        active.stop = stop;
        if (len(out) > 0) out.AppendChar(' ');
        // An unknown variable's number depends on where it is.
        if (stop != kSnippetFinal && stop > UINT32_MAX) {
            out.AppendChar('?');
        } else {
            out.Append(fmt("%d", stop == kSnippetFinal ? 0 : (int)stop));
        }
        out.AppendChar(':');
        Vec<Selection> ranges;
        active.Ranges(stop, &ranges);
        for (int i = 0; i < len(ranges); i++) {
            if (i > 0) out.AppendChar('|');
            out.Append(Str(snippet.text.s + ranges[i].start,
                           ranges[i].end - ranges[i].start));
        }
    }
    *stops = StrDup(a, Str(out.els, len(out)));
    return snippet.text;
}

static void CheckSnippet(const char* source, const char* text,
                         const char* stops) {
    Arena* a = ArenaNew();
    Str parsedStops;
    Str parsed = ParseStops(a, Str(source), &parsedStops);
    bool ok = StrEq(parsed, Str(text)) && StrEq(parsedStops, Str(stops));
    if (!ok)
        printf("snippet %s: %.*s; %.*s\n", source, len(parsed), parsed.s,
               len(parsedStops), parsedStops.s);
    utassert(ok);
    ArenaDelete(a);
}

// snippet.rs parses_the_protocol_grammar.
static void ParsesTheProtocolGrammar() {
    CheckSnippet("print()", "print()", "0:");
    CheckSnippet("f(${2:b}, $1)$0;", "f(b, );", "1: 2:b 0:");
    CheckSnippet("${1:a ${2:b}}${0:c}", "a bc", "1:a b 2:b 0:c");
    // Every place of a stop shows the text one of them gives.
    CheckSnippet("$1 = ${1:x}; $1", "x = x; x", "1:x|x|x 0:");
    CheckSnippet("${1|one\\,two,three,\\|four|}", "one,two", "1:one,two 0:");
    CheckSnippet("\\$1 \\} \\\\ \\n }", "$1 } \\ \\n }", "0:");
    CheckSnippet("${1:a\\}b}", "a}b", "1:a}b 0:");
    CheckSnippet("${1:ç}é$1", "çéç", "1:ç|ç 0:");
    // That text may hold other stops, before or after they have one.
    CheckSnippet("$1 ${1:a$2} ${2:b}", "ab ab b", "1:ab|ab 2:b|b 0:");
    CheckSnippet("${1:$2}${2:<$3>}$1 ${3:c}", "<c><c><c> c",
                 "1:<c>|<c> 2:<c>|<c> 3:c|c 0:");
    // Stops in each other have no end.
    CheckSnippet("${1:a$1}", "a", "1:a| 0:");
    CheckSnippet("${1:a$2} ${2:b$1}", "a b", "1:a| 2:|b 0:");
}

// snippet.rs fills_in_variables.
static void FillsInVariables() {
    CheckSnippet("$TM_LINE_NUMBER.", "7.", "0:");
    // A variable without a value leaves its default, one with a value drops
    // it.
    CheckSnippet("${TM_FILENAME}${TM_FILENAME:$1}${TM_LINE_NUMBER:${2:a}}", "7",
                 "1: 0:");
    CheckSnippet("${TM_LINE_NUMBER/(.{1})/${1:/upcase}/}", "7", "0:");
    // An unknown one becomes a placeholder, after the numbered stops.
    CheckSnippet("$name ${1:a}", "name a", "1:a ?:name 0:");
}

// snippet.rs keeps_what_is_not_snippet_syntax.
static void KeepsWhatIsNotSnippetSyntax() {
    for (const char* text : {"$", "a$ b", "$-1", "${}", "${1", "${1-2}",
                             "${1|a,b}", "${foo|a|}", "$99999999999"}) {
        CheckSnippet(text, text, "0:");
    }
    // Many transforms without an end are read once each.
    StrBuilder many;
    for (int i = 0; i < 50000; i++) many.Append(StrL("${1/"));
    CheckSnippet(many.els, many.els, "0:");
    CheckSnippet("${1:a ${2:b", "a b", "1:a b 2:b 0:");
}

// snippet.rs indents_further_lines.
static void IndentsFurtherLines() {
    CheckSnippet("if ${1:x} {\n\t$0\n}\t.", "if x {\n      \n  }\t.", "1:x 0:");
}

// The text of the editor with the selections marked: ‹min›, or | for a caret.
static Str Marked(Arena* a, const InputState* s) {
    Vec<InputSelection> selections = InputSelections(s);
    Str text = InputValue(s);
    StrBuilder out(a);
    for (int at = 0; at <= len(text); at++) {
        for (const InputSelection& one : selections) {
            if (!one.range.IsEmpty() && one.range.end == at) {
                out.Append(StrL("›"));
            }
        }
        for (const InputSelection& one : selections) {
            if (one.range.start != at) continue;
            out.Append(one.range.IsEmpty() ? StrL("|") : StrL("‹"));
        }
        if (at < len(text)) out.AppendChar(text.s[at]);
    }
    return Str(out.els, len(out));
}

enum class SnippetStep : uint8_t {
    Accept,
    // An item without a range, which goes in after the caret.
    Insert,
    Type,
    // Text an input method is still composing.
    Compose,
    Unmark,
    Tab,
    ShiftTab,
    Escape,
    Undo,
    Redo,
    Select,
    Readonly,
};

struct SnippetTestStep {
    SnippetStep step;
    const char* expected;
    const char* text = "";
    void (*change)(CompletionItem* item) = nullptr;
    Selection range = {};
};

static void SnippetAction(InputState* s, InputAction action) {
    InputPerform(s, nullptr, nullptr, action, false);
}

static void AcceptSnippet(InputState* s, const SnippetTestStep& step) {
    // An item that puts the text over the word before the caret.
    CompletionItem item;
    item.label = StrL("item");
    item.insertTextFormat = InsertTextFormat::Snippet;
    item.insertText = Str(step.text);
    if (step.change) step.change(&item);
    int end = InputCursor(s);
    if (step.step == SnippetStep::Insert) {
        InputInsertCompletion(s, nullptr, nullptr, &item, {end, end});
        return;
    }
    Str text = InputValue(s);
    int start = end;
    while (start > 0 && isalnum((unsigned char)text.s[start - 1])) start--;
    InputPresentCompletionItems(s, start, StrL(""), &item, 1);
    InputAcceptCompletion(s, nullptr, nullptr);
}

static void PerformStep(InputState* s, const SnippetTestStep& step) {
    switch (step.step) {
        case SnippetStep::Accept:
        case SnippetStep::Insert:
            return AcceptSnippet(s, step);
        case SnippetStep::Type:
            InputReplaceTextInRange(s, nullptr, nullptr, nullptr,
                                    Str(step.text));
            return;
        case SnippetStep::Compose:
            InputReplaceAndMarkText(s, nullptr, nullptr, nullptr,
                                    Str(step.text), nullptr);
            return;
        case SnippetStep::Unmark:
            return InputUnmarkText(s, nullptr, nullptr);
        case SnippetStep::Tab:
            return SnippetAction(s, InputAction::IndentInline);
        case SnippetStep::ShiftTab:
            return SnippetAction(s, InputAction::OutdentInline);
        case SnippetStep::Escape:
            return SnippetAction(s, InputAction::Escape);
        case SnippetStep::Undo:
            return SnippetAction(s, InputAction::Undo);
        case SnippetStep::Redo:
            return SnippetAction(s, InputAction::Redo);
        case SnippetStep::Select:
            return InputSetSelectedRange(s, nullptr, nullptr, step.range.start,
                                         step.range.end);
        case SnippetStep::Readonly:
            return InputSetEditability(s, false, !s->readonly);
    }
}

// Take each step in an editor with the caret at the end of the text, and
// compare the marked text after it.
static void RunSteps(const char* name, const char* text,
                     const SnippetTestStep* steps, int n) {
    InputState s;
    s.kind = InputKind::Editor;
    s.mode.kind = LayoutModeKind::CodeEditor;
    InputSetValue(&s, Str(text));
    int end = len(InputValue(&s));
    InputSetSelectedRange(&s, nullptr, nullptr, end, end);
    for (int i = 0; i < n; i++) {
        PerformStep(&s, steps[i]);
        Arena* a = ArenaNew();
        Str marked = Marked(a, &s);
        bool ok = StrEq(marked, Str(steps[i].expected));
        if (!ok) {
            printf("%s, after step %d: %.*s, not %s\n", name, i + 1,
                   len(marked), marked.s, steps[i].expected);
        }
        utassert(ok);
        ArenaDelete(a);
        if (!ok) return;
    }
}

static void PlainText(CompletionItem* item) {
    item->insertTextFormat = InsertTextFormat::PlainText;
}

static void AsIs(CompletionItem* item) {
    item->insertTextMode = InsertTextMode::AsIs;
}

static void LabelOnly(CompletionItem* item) {
    item->insertText = {};
    item->label = StrL(" $1");
}

static void InsertOnly(CompletionItem* item) {
    item->insertText = StrL(" ${1:b};");
}

static void WithUse(CompletionItem* item) {
    static const TextEditItem edit = {{0, 0}, StrL("use f;")};
    item->additionalEdits = &edit;
    item->nAdditionalEdits = 1;
}

static void WithImport(CompletionItem* item) {
    static const TextEditItem edit = {{0, 0}, StrL("use abc;")};
    PlainText(item);
    item->additionalEdits = &edit;
    item->nAdditionalEdits = 1;
}

// snippet.rs tab_goes_through_the_stops.
static void TabGoesThroughTheStops() {
    const SnippetTestStep steps[] = {
        {SnippetStep::Accept, "x = clamp(‹min›, max);",
         "clamp(${1:min}, ${2:max})$0;"},
        {SnippetStep::Type, "x = clamp(0|, max);", "0"},
        {SnippetStep::Tab, "x = clamp(0, ‹max›);"},
        {SnippetStep::ShiftTab, "x = clamp(‹0›, max);"},
        {SnippetStep::Tab, "x = clamp(0, ‹max›);"},
        {SnippetStep::Tab, "x = clamp(0, max)|;"},
        // The snippet is over, so these change the indent again.
        {SnippetStep::Tab, "x = clamp(0, max)  |;"},
        {SnippetStep::Select, "|x = clamp(0, max)  ;", "", nullptr, {0, 0}},
    };
    RunSteps("TabGoesThroughTheStops", "x = cla", steps, dimofi(steps));
}

// snippet.rs a_snippet_without_stops_places_the_caret.
static void ASnippetWithoutStopsPlacesTheCaret() {
    const SnippetTestStep steps[] = {
        {SnippetStep::Accept, "vec![|]", "vec![$0]"},
        {SnippetStep::Tab, "vec![  |]"},
        {SnippetStep::Accept, "vec![  a()|]", "a()"},
        {SnippetStep::Tab, "vec![  a()  |]"},
    };
    RunSteps("ASnippetWithoutStopsPlacesTheCaret", "", steps, dimofi(steps));
}

// snippet.rs the_places_of_a_stop_are_edited_together.
static void ThePlacesOfAStopAreEditedTogether() {
    const SnippetTestStep steps[] = {
        {SnippetStep::Accept, "for ‹i› in 0..n { ‹i›; }",
         "for ${1:i} in 0..${2:n} { $1; }"},
        {SnippetStep::Type, "for row| in 0..n { row|; }", "row"},
        {SnippetStep::Type, "for rows| in 0..n { rows|; }", "s"},
        {SnippetStep::Tab, "for rows in 0..‹n› { rows; }"},
        {SnippetStep::ShiftTab, "for ‹rows› in 0..n { ‹rows›; }"},
        // Escape stops there, with one caret left.
        {SnippetStep::Escape, "for ‹rows› in 0..n { rows; }"},
        {SnippetStep::Type, "for a| in 0..n { rows; }", "a"},
        {SnippetStep::Tab, "for a  | in 0..n { rows; }"},
    };
    RunSteps("ThePlacesOfAStopAreEditedTogether", "", steps, dimofi(steps));
}

// snippet.rs neighboring_stops_keep_apart.
static void NeighboringStopsKeepApart() {
    const SnippetTestStep steps[] = {
        {SnippetStep::Accept, "[|]", "[$1$2$0]"},
        {SnippetStep::Type, "[a|]", "a"},
        {SnippetStep::Tab, "[a|]"},
        {SnippetStep::Type, "[ab|]", "b"},
        {SnippetStep::ShiftTab, "[‹a›b]"},
        {SnippetStep::Type, "[cd|b]", "cd"},
        {SnippetStep::Tab, "[cd‹b›]"},
        {SnippetStep::Tab, "[cdb|]"},
        {SnippetStep::Type, "[cdbe|]", "e"},
    };
    RunSteps("NeighboringStopsKeepApart", "", steps, dimofi(steps));
}

// snippet.rs replacing_a_stop_drops_the_ones_inside_it.
static void ReplacingAStopDropsTheOnesInsideIt() {
    const SnippetTestStep steps[] = {
        {SnippetStep::Accept, "f(‹a, b›, c)", "f(${1:a, ${2:b}}, ${3:c})"},
        {SnippetStep::Tab, "f(a, ‹b›, c)"},
        {SnippetStep::Type, "f(a, bb|, c)", "bb"},
        {SnippetStep::ShiftTab, "f(‹a, bb›, c)"},
        {SnippetStep::Type, "f(x|, c)", "x"},
        {SnippetStep::Tab, "f(x, ‹c›)"},
    };
    RunSteps("ReplacingAStopDropsTheOnesInsideIt", "", steps, dimofi(steps));
}

// snippet.rs a_snippet_accepted_in_a_stop_returns_to_the_outer_one.
static void ASnippetAcceptedInAStopReturnsToTheOuterOne() {
    const SnippetTestStep steps[] = {
        {SnippetStep::Accept, "f(‹a›, b)", "f(${1:a}, ${2:b})"},
        {SnippetStep::Type, "f(g|, b)", "g"},
        {SnippetStep::Accept, "f(g(‹x›, y), b)", "g(${1:x}, ${2:y})"},
        {SnippetStep::Tab, "f(g(x, ‹y›), b)"},
        {SnippetStep::Tab, "f(g(x, y)|, b)"},
        {SnippetStep::Tab, "f(g(x, y), ‹b›)"},
        {SnippetStep::ShiftTab, "f(‹g(x, y)›, b)"},
    };
    RunSteps("ASnippetAcceptedInAStopReturnsToTheOuterOne", "", steps,
             dimofi(steps));
}

// snippet.rs moving_away_from_the_stops_ends_the_snippet.
static void MovingAwayFromTheStopsEndsTheSnippet() {
    const SnippetTestStep steps[] = {
        {SnippetStep::Accept, "f(‹a›, b, c)", "f(${1:a}, ${2:b}, ${3:c})"},
        // Another stop goes on from there.
        {SnippetStep::Select, "f(a, ‹b›, c)", "", nullptr, {5, 6}},
        {SnippetStep::Tab, "f(a, b, ‹c›)"},
        {SnippetStep::Select, "f|(a, b, c)", "", nullptr, {1, 1}},
        {SnippetStep::Select, "f(‹a›, b, c)", "", nullptr, {2, 3}},
        {SnippetStep::Type, "f(x|, b, c)", "x"},
        {SnippetStep::Tab, "f(x  |, b, c)"},
    };
    RunSteps("MovingAwayFromTheStopsEndsTheSnippet", "", steps, dimofi(steps));
}

// snippet.rs composed_text_stays_in_its_stop.
static void ComposedTextStaysInItsStop() {
    const SnippetTestStep steps[] = {
        {SnippetStep::Accept, "f(|, c)", "f($1$2, ${3:c})"},
        {SnippetStep::Compose, "f(ni|, c)", "ni"},
        {SnippetStep::Compose, "f(ni'hao|, c)", "ni'hao"},
        {SnippetStep::Type, "f(你好|, c)", "你好"},
        {SnippetStep::Tab, "f(你好|, c)"},
        {SnippetStep::Type, "f(你好!|, c)", "!"},
        {SnippetStep::ShiftTab, "f(‹你好›!, c)"},
    };
    RunSteps("ComposedTextStaysInItsStop", "", steps, dimofi(steps));
}

// snippet.rs a_completion_reaches_every_place_of_a_stop.
static void ACompletionReachesEveryPlaceOfAStop() {
    const char* kLoop = "for ${1:item} in ${2:items} { use($1); }";
    const SnippetTestStep steps[] = {
        {SnippetStep::Accept, "for ‹item› in items { use(‹item›); }", kLoop},
        {SnippetStep::Type, "for i| in items { use(i|); }", "i"},
        {SnippetStep::Accept, "for index| in items { use(index|); }", "index",
         &PlainText},
        {SnippetStep::Type, "for index2| in items { use(index2|); }", "2"},
        {SnippetStep::Undo, "for index| in items { use(index|); }"},
        {SnippetStep::Undo, "for i| in items { use(i|); }"},
        {SnippetStep::Redo, "for index| in items { use(index|); }"},
        {SnippetStep::Tab, "for index in ‹items› { use(index); }"},
        {SnippetStep::ShiftTab, "for ‹index› in items { use(‹index›); }"},
    };
    RunSteps("ACompletionReachesEveryPlaceOfAStop", "", steps, dimofi(steps));
    const SnippetTestStep steps1[] = {
        {SnippetStep::Accept, "\n[|, |]", "[$1, $1]"},
        {SnippetStep::Type, "\n[a|, a|]", "a"},
        {SnippetStep::Accept, "use abc;\n[abc|, abc|]", "abc", &WithImport},
        {SnippetStep::Type, "use abc;\n[abcd|, abcd|]", "d"},
        {SnippetStep::Undo, "use abc;\n[abc|, abc|]"},
        {SnippetStep::Undo, "\n[a|, a|]"},
    };
    RunSteps("ACompletionReachesEveryPlaceOfAStop", "\n", steps1,
             dimofi(steps1));
}

// snippet.rs a_snippet_accepted_in_a_repeated_stop_is_filled_in_everywhere.
static void ASnippetAcceptedInARepeatedStopIsFilledInEverywhere() {
    const SnippetTestStep steps[] = {
        {SnippetStep::Accept, "[|, |];", "[$1, $1]$0;"},
        {SnippetStep::Type, "[f|, f|];", "f"},
        {SnippetStep::Accept, "[f(‹x›, y), f(‹x›, y)];", "f(${1:x}, ${2:y})"},
        {SnippetStep::Type, "[f(1|, y), f(1|, y)];", "1"},
        {SnippetStep::Tab, "[f(1, ‹y›), f(1, ‹y›)];"},
        {SnippetStep::Type, "[f(1, 2|), f(1, 2|)];", "2"},
        {SnippetStep::ShiftTab, "[f(‹1›, 2), f(‹1›, 2)];"},
        {SnippetStep::Tab, "[f(1, ‹2›), f(1, ‹2›)];"},
        {SnippetStep::Tab, "[f(1, 2)|, f(1, 2)|];"},
        // The outer stop goes on in both places.
        {SnippetStep::Type, "[f(1, 2)?|, f(1, 2)?|];", "?"},
        {SnippetStep::Tab, "[f(1, 2)?, f(1, 2)?]|;"},
    };
    RunSteps("ASnippetAcceptedInARepeatedStopIsFilledInEverywhere", "", steps,
             dimofi(steps));
    const SnippetTestStep steps1[] = {
        {SnippetStep::Accept, "[|, |];", "[$1, $1]$0;"},
        {SnippetStep::Type, "[f|, f|];", "f"},
        {SnippetStep::Accept, "[f(|), f(|)];", "f($1)"},
        {SnippetStep::Undo, "[f|, f|];"},
        {SnippetStep::Type, "[fg|, fg|];", "g"},
        {SnippetStep::Tab, "[fg, fg]|;"},
    };
    RunSteps("ASnippetAcceptedInARepeatedStopIsFilledInEverywhere", "", steps1,
             dimofi(steps1));
}

// snippet.rs composed_text_reaches_every_place_of_a_stop.
static void ComposedTextReachesEveryPlaceOfAStop() {
    const SnippetTestStep steps[] = {
        {SnippetStep::Accept, "[‹a›, ‹a›, b]", "[${1:a}, $1, ${2:b}]"},
        {SnippetStep::Compose, "[ni|, a, b]", "ni"},
        {SnippetStep::Compose, "[ni'hao|, a, b]", "ni'hao"},
        {SnippetStep::Type, "[你好|, 你好|, b]", "你好"},
        {SnippetStep::Type, "[你好!|, 你好!|, b]", "!"},
        {SnippetStep::Compose, "[你好!a|, 你好!, b]", "a"},
        // Some platforms end a composition without the text.
        {SnippetStep::Unmark, "[你好!a|, 你好!a|, b]"},
        {SnippetStep::Undo, "[你好!|, 你好!|, b]"},
        {SnippetStep::Undo, "[你好|, 你好|, b]"},
        {SnippetStep::Undo, "[‹a›, ‹a›, b]"},
        // A canceled one has taken the selected text away.
        {SnippetStep::Compose, "[x|, a, b]", "x"},
        {SnippetStep::Compose, "[|, |, b]", ""},
        {SnippetStep::Type, "[c|, c|, b]", "c"},
        {SnippetStep::Tab, "[c, c, ‹b›]"},
    };
    RunSteps("ComposedTextReachesEveryPlaceOfAStop", "", steps, dimofi(steps));
}

// snippet.rs an_edit_at_one_place_of_a_stop_reaches_the_others.
static void AnEditAtOnePlaceOfAStopReachesTheOthers() {
    const SnippetTestStep steps[] = {
        {SnippetStep::Accept, "| é|; |", "$1 é$1; $1"},
        {SnippetStep::Type, "ab| éab|; ab|", "ab"},
        // The cursor is in the second place now, which stays the active one.
        {SnippetStep::Select, "ab éa|b; ab", "", nullptr, {6, 6}},
        {SnippetStep::Type, "a語|b éa語|b; a語|b", "語"},
        {SnippetStep::Type, "a語c|b éa語c|b; a語c|b", "c"},
        {SnippetStep::Undo, "a語|b éa語|b; a語|b"},
        {SnippetStep::Undo, "ab éa|b; ab"},
        {SnippetStep::Escape, "ab éa|b; ab"},
        {SnippetStep::Type, "ab éax|b; ab", "x"},
    };
    RunSteps("AnEditAtOnePlaceOfAStopReachesTheOthers", "", steps,
             dimofi(steps));
}

// snippet.rs undo_takes_the_snippet_back_in_one_step.
static void UndoTakesTheSnippetBackInOneStep() {
    const SnippetTestStep steps[] = {
        {SnippetStep::Type, "af|", "f"},
        {SnippetStep::Accept, "f(‹x›, y)", "f(${1:x}, ${2:y})"},
        {SnippetStep::Type, "f(1|, y)", "1"},
        {SnippetStep::Tab, "f(1, ‹y›)"},
        {SnippetStep::Type, "f(1, 2|)", "2"},
        {SnippetStep::Undo, "f(1, ‹y›)"},
        {SnippetStep::Undo, "f(‹x›, y)"},
        {SnippetStep::Tab, "f(x, ‹y›)"},
        {SnippetStep::Undo, "af|"},
        {SnippetStep::Tab, "af  |"},
        {SnippetStep::Undo, "af|"},
    };
    RunSteps("UndoTakesTheSnippetBackInOneStep", "a", steps, dimofi(steps));
    const SnippetTestStep steps1[] = {
        {SnippetStep::Accept, "f(‹x›)", "f(${1:x})"},
        {SnippetStep::Undo, "f|"},
        {SnippetStep::Redo, "f(‹x›)"},
    };
    RunSteps("UndoTakesTheSnippetBackInOneStep", "f", steps1, dimofi(steps1));
}

// snippet.rs additional_edits_shift_the_stops.
static void AdditionalEditsShiftTheStops() {
    const SnippetTestStep steps[] = {
        {SnippetStep::Accept, "use f;\nf(‹x›)", "f(${1:x})", &WithUse},
        {SnippetStep::Type, "use f;\nf(y|)", "y"},
        {SnippetStep::Tab, "use f;\nf(y)|"},
        {SnippetStep::Undo, "use f;\nf(‹x›)"},
        {SnippetStep::Undo, "\nf|"},
    };
    RunSteps("AdditionalEditsShiftTheStops", "\nf", steps, dimofi(steps));
}

// snippet.rs further_lines_follow_the_indent_unless_as_is.
static void FurtherLinesFollowTheIndentUnlessAsIs() {
    const SnippetTestStep steps[] = {
        {SnippetStep::Accept, "    if {\n      |\n    }", "if {\n\t$0\n}"},
        {SnippetStep::Undo, "    i|"},
        {SnippetStep::Accept, "    if {\n\t|\n}", "if {\n\t$0\n}", &AsIs},
    };
    RunSteps("FurtherLinesFollowTheIndentUnlessAsIs", "    i", steps,
             dimofi(steps));
}

// snippet.rs only_the_text_of_a_snippet_item_is_parsed.
static void OnlyTheTextOfASnippetItemIsParsed() {
    const SnippetTestStep steps[] = {
        {SnippetStep::Accept, "${1:a}|", "${1:a}", &PlainText},
        {SnippetStep::Insert, "${1:a} $1|", "", &LabelOnly},
        {SnippetStep::Insert, "${1:a} $1 ‹b›;", "", &InsertOnly},
    };
    RunSteps("OnlyTheTextOfASnippetItemIsParsed", "", steps, dimofi(steps));
}

// snippet.rs a_readonly_editor_keeps_no_stops.
static void AReadonlyEditorKeepsNoStops() {
    const SnippetTestStep steps[] = {
        {SnippetStep::Accept, "f(‹x›, y)", "f(${1:x}, ${2:y})"},
        {SnippetStep::Readonly, "f(‹x›, y)"},
        {SnippetStep::Accept, "f(‹x›, y)", "g($1)"},
        {SnippetStep::Readonly, "f(‹x›, y)"},
        {SnippetStep::Type, "f(z|, y)", "z"},
        {SnippetStep::Tab, "f(z  |, y)"},
    };
    RunSteps("AReadonlyEditorKeepsNoStops", "", steps, dimofi(steps));
}

static int gSnippetInlineCalls;

static Str SuggestBang(void*, Arena* a, Str, int) {
    gSnippetInlineCalls++;
    return StrDup(a, StrL("!"));
}

// snippet.rs inline_completions_wait_for_the_end_of_a_snippet.
static void InlineCompletionsWaitForTheEndOfASnippet() {
    InputState s;
    s.kind = InputKind::Editor;
    s.mode.kind = LayoutModeKind::CodeEditor;
    s.inlineCompletionProvider = &SuggestBang;
    gSnippetInlineCalls = 0;
    Arena* a = ArenaNew();
    auto wait = [&] {
        s.inlineCompletion.dueAt = 0;
        InputUpdateInlineCompletion(&s, false);
    };
    auto type = [&](const char* text) {
        InputReplaceTextInRange(&s, nullptr, nullptr, nullptr, Str(text));
    };

    // The request of the typed letter ends with the accepted snippet, though
    // the caret is where it was.
    type("f");
    AcceptSnippet(&s, {SnippetStep::Accept, "", "f$1 + ${2:b};"});
    utassert(StrEq(Marked(a, &s), StrL("f| + b;")));
    wait();
    utassert(gSnippetInlineCalls == 0);

    type("a");
    wait();
    utassert(gSnippetInlineCalls == 0);
    utassert(!InputHasInlineCompletion(&s));
    SnippetAction(&s, InputAction::IndentInline);
    utassert(StrEq(Marked(a, &s), StrL("fa + ‹b›;")));
    SnippetAction(&s, InputAction::IndentInline);
    utassert(StrEq(Marked(a, &s), StrL("fa + b;|")));
    type("c");
    wait();
    // The snippet is over, so there is a suggestion again, and Tab takes it.
    utassert(gSnippetInlineCalls == 1);
    utassert(InputHasInlineCompletion(&s));
    SnippetAction(&s, InputAction::IndentInline);
    utassert(StrEq(Marked(a, &s), StrL("fa + b;c!|")));
    ArenaDelete(a);
}

struct SnippetEditor {
    InputState editor;

    static El* Render(SnippetEditor* self, Ctx* cx) {
        return Div(cx->a)->W(400)->H(200)->Child(
            component::Editor::New(cx, StrL("editor"), &self->editor)
                ->IntoEl());
    }
};

static int OfferSnippet(void*, Str, int, Str query, const CompletionContext*,
                        CompletionItem* out, int cap) {
    if (!StrStartsWith(StrL("snippet"), query)) return 0;
    if (out && cap > 0) {
        out[0] = {};
        out[0].label = StrL("snippet");
        out[0].insertText = StrL("clamp(${1:min}, ${2:max})$0");
        out[0].insertTextFormat = InsertTextFormat::Snippet;
    }
    return 1;
}

// completions.rs tab_walks_through_the_stops_of_an_accepted_snippet.
static void TabWalksThroughTheStopsOfAnAcceptedSnippet() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<SnippetEditor>(app);
    InputState* s = &entity.Get(app)->editor;
    s->kind = InputKind::Editor;
    s->mode.kind = LayoutModeKind::CodeEditor;
    s->completionProvider = &OfferSnippet;
    Window* win = TestWindowOpen(app, entity, 800, 400);
    InputFocus(s, app, win);
    TestDraw(win);
    TestSimulateInput(win, StrL("s"));
    TestDraw(win);
    TestSimulateKeystrokes(win, "tab");
    utassert(StrEq(InputValue(s), StrL("clamp(min, max)")));

    // The text of a stop is selected, so typing replaces it.
    TestSimulateInput(win, StrL("0"));
    TestSimulateKeystrokes(win, "tab");
    TestSimulateInput(win, StrL("9"));
    utassert(StrEq(InputValue(s), StrL("clamp(0, 9)")));

    TestSimulateKeystrokes(win, "shift-tab");
    TestSimulateInput(win, StrL("1"));
    utassert(StrEq(InputValue(s), StrL("clamp(1, 9)")));

    // The last stop ends the snippet, and Tab indents again.
    TestSimulateKeystrokes(win, "tab tab");
    TestSimulateInput(win, StrL(";"));
    utassert(StrEq(InputValue(s), StrL("clamp(1, 9);")));
    TestSimulateKeystrokes(win, "tab");
    utassert(StrEq(InputValue(s), StrL("clamp(1, 9);  ")));
    TestAppFree(app);
}

void TestInputSnippet() {
    TestSuite("input_snippet");
    ParsesTheProtocolGrammar();
    FillsInVariables();
    KeepsWhatIsNotSnippetSyntax();
    IndentsFurtherLines();
    TabGoesThroughTheStops();
    ASnippetWithoutStopsPlacesTheCaret();
    ThePlacesOfAStopAreEditedTogether();
    NeighboringStopsKeepApart();
    ReplacingAStopDropsTheOnesInsideIt();
    ASnippetAcceptedInAStopReturnsToTheOuterOne();
    MovingAwayFromTheStopsEndsTheSnippet();
    ComposedTextStaysInItsStop();
    ACompletionReachesEveryPlaceOfAStop();
    ASnippetAcceptedInARepeatedStopIsFilledInEverywhere();
    ComposedTextReachesEveryPlaceOfAStop();
    AnEditAtOnePlaceOfAStopReachesTheOthers();
    UndoTakesTheSnippetBackInOneStep();
    AdditionalEditsShiftTheStops();
    FurtherLinesFollowTheIndentUnlessAsIs();
    OnlyTheTextOfASnippetItemIsParsed();
    AReadonlyEditorKeepsNoStops();
    InlineCompletionsWaitForTheEndOfASnippet();
    TabWalksThroughTheStopsOfAnAcceptedSnippet();
}
