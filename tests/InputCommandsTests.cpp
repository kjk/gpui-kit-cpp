/* Port of the tests of crates/base/src/input/editor/comment.rs and
   line_commands.rs, and of theirs in crates/kit/tests/integration/input/
   editor.rs. The commands of an editor that change whole lines. */

#include "Test.h"

namespace {

constexpr InputAction MoveUp = InputAction::MoveLineUp;
constexpr InputAction MoveDown = InputAction::MoveLineDown;
constexpr InputAction CopyUp = InputAction::CopyLineUp;
constexpr InputAction CopyDown = InputAction::CopyLineDown;
constexpr InputAction Delete = InputAction::DeleteLine;

Str CommandLanguage(void* data) {
    return *(Str*)data;
}

struct CommandView {
    InputState editor;
    // The language of the themed editor, or empty for the unstyled one.
    Str themed = {};

    static El* Render(CommandView* self, Ctx* cx) {
        InputState* s = &self->editor;
        El* editor = len(self->themed) > 0
                         ? component::Editor::New(cx, StrL("editor"), s)
                               ->Language(self->themed)
                               ->H(200)
                               ->IntoEl()
                         : Editor::New(cx, s);
        return Div(cx->a)->SizeFull()->Child(editor);
    }
};

// Reads `marked`, where `|` is a caret and `« »` a selection.
Str Unmark(Arena* a, Str marked, Vec<InputSelection>* selections) {
    StrBuilder text;
    int start = 0;
    for (int at = 0; at < len(marked); at++) {
        Str rest = Str(marked.s + at, len(marked) - at);
        if (rest.s[0] == '|') {
            VecAppend(*selections, InputSelection{{len(text), len(text)}});
        } else if (StrStartsWith(rest, StrL("«"))) {
            start = len(text);
            at++;
        } else if (StrStartsWith(rest, StrL("»"))) {
            VecAppend(*selections, InputSelection{{start, len(text)}});
            at++;
        } else {
            text.AppendChar(rest.s[0]);
        }
    }
    return StrDup(a, Str(text.els, len(text)));
}

struct CommandEditor {
    App* app = nullptr;
    Window* win = nullptr;
    CommandView* view = nullptr;
    InputState* s = nullptr;
    Arena* arena = nullptr;
    Str language = {};
    // Whether the ranges in the new text come in before the folds are read.
    bool parsesAfter = false;

    explicit CommandEditor(const char* name, bool themed = false) {
        arena = ArenaNew();
        app = TestAppNew();
        if (themed) component::Init(app);
        auto entity = EntityNew<CommandView>(app);
        view = entity.Get(app);
        if (themed) view->themed = Str(name);
        s = &view->editor;
        s->kind = InputKind::Editor;
        s->mode.kind = LayoutModeKind::CodeEditor;
        s->mode.folding = true;
        language = Str(name);
        s->highlighter.language = &CommandLanguage;
        s->highlighter.data = &language;
        win = TestWindowOpen(app, entity, 400, 200, 1);
        InputFocus(s, app, win);
        TestDraw(win);
    }
    ~CommandEditor() {
        TestAppFree(app);
        ArenaDelete(arena);
    }

    void Set(Str marked) {
        Vec<InputSelection> selections;
        Str text = Unmark(arena, marked, &selections);
        InputSetValue(s, text);
        InputSetSelections(s, app, win, selections.els, len(selections));
    }
    bool Perform(InputAction action) {
        return InputPerform(s, app, win, action, false);
    }
    // The text and the selections, as Unmark reads them.
    Str Mark() {
        Vec<InputSelection> selections = InputSelections(s);
        Str text = InputValue(s);
        StrBuilder out;
        for (int at = 0; at <= len(text); at++) {
            for (const InputSelection& one : selections) {
                if (!one.range.IsEmpty() && one.range.end == at) {
                    out.Append(StrL("»"));
                }
            }
            for (const InputSelection& one : selections) {
                if (one.range.start == at) {
                    out.Append(one.range.IsEmpty() ? StrL("|") : StrL("«"));
                }
            }
            if (at < len(text)) out.AppendChar(text.s[at]);
        }
        return StrDup(arena, Str(out.els, len(out)));
    }
    void Expect(Str want, Str before, const char* step) {
        Str got = Mark();
        if (!StrEq(got, want)) {
            printf("%s %.*s\n got: %.*s\nwant: %.*s\n", step, len(before),
                   before.s, len(got), got.s, len(want), want.s);
        }
        utassert(StrEq(got, want));
    }
    // Turns `before` into `after`, undoes it, and does it again.
    void Check(InputAction action, Str before, Str after) {
        Set(before);
        utassert(Perform(action));
        Expect(after, before, "ran");
        if (StrEq(before, after)) return;
        Perform(InputAction::Undo);
        Expect(before, before, "undone");
        Perform(InputAction::Redo);
        Expect(after, before, "redone");
    }
    void Line(InputAction action, const char* before, const char* after) {
        Check(action, Str(before), Str(after));
    }
    // The ranges to fold: four lines from each brace.
    int FoldsOf(Str text, FoldRange* out) {
        int n = 0;
        int row = 0;
        for (int at = 0; at < len(text); at++) {
            if (text.s[at] == '{') out[n++] = {row, row + 3};
            row += text.s[at] == '\n';
        }
        return n;
    }
    // Runs commands on `before`, with its fold closed, and reads the rows of
    // the closed folds.
    void Folds(std::initializer_list<InputAction> actions, const char* before,
               const char* after, std::initializer_list<int> rows) {
        FoldRange ranges[8];
        Set(Str(before));
        FoldMap* folds = &s->folds;
        InputSetFoldCandidates(s, ranges, FoldsOf(Str(before), ranges));
        FoldMapSetFolded(folds, ranges[0].startLine, true);
        for (InputAction action : actions) utassert(Perform(action));
        Expect(Str(after), Str(before), "ran");
        if (parsesAfter) {
            InputSetFoldCandidates(s, ranges, FoldsOf(Str(after), ranges));
        }
        bool same = len(folds->folded) == (int)rows.size();
        utassert(same);
        if (!same) return;
        int i = 0;
        for (int row : rows) {
            utassert(folds->folded[i].startLine == row);
            utassert(folds->folded[i].endLine == row + 3);
            i++;
        }
        // Unfolding and folding works before the parse too.
        for (int row : rows) {
            FoldMapSetFolded(folds, row, false);
            FoldMapSetFolded(folds, row, true);
            utassert(FoldMapIsFolded(folds, row));
        }
    }
    void Comment(const char* before, const char* after) {
        Check(InputAction::ToggleComments, Str(before), Str(after));
    }
};

void LineComments() {
    CommandEditor e("rust");
    e.Comment("  a|b\nc", "  // a|b\nc");
    e.Comment("  // a|b\nc", "  a|b\nc");
    // The space after the token is optional, and only one is removed.
    e.Comment("//|a", "|a");
    e.Comment("//  a|", " a|");
    // The caret keeps to its text, and goes after the token of an empty line.
    e.Comment("|a", "// |a");
    e.Comment("| a", "| // a");
    e.Comment("a\n|\nb", "a\n// |\nb");
    e.Comment("a\n// |\nb", "a\n|\nb");
    e.Comment("/|/ a", "|a");
    // The comments line up, and blank lines stay blank.
    e.Comment("«  if a {\n\n    b\n  }»", "«  // if a {\n\n  //   b\n  // }»");
    e.Comment("  «// if a {\n\n  //   b\n  // }»", "  «if a {\n\n    b\n  }»");
    e.Comment("«\ta\n\t\tb»", "«\t// a\n\t// \tb»");
    e.Comment("«\ta\n    b»", "// «\ta\n//     b»");
    // One line without a comment comments them all.
    e.Comment("«// a\nb»", "// «// a\n// b»");
    // A selection that ends at the start of a line does not cover it.
    e.Comment("«a\n»b", "// «a\n»b");
    // A line break of CRLF is not part of an empty line.
    e.Comment("a\r\n|\r\nb", "a\r\n// |\r\nb");
    e.Comment("«a\r\n\r\nb»\r\n", "// «a\r\n\r\n// b»\r\n");
    e.Comment("«é\n  语»", "// «é\n//   语»");
}

void EachSelectionTogglesItsLines() {
    CommandEditor e("python");
    e.Comment("a|\nb\n# c|", "# a|\nb\nc|");
    // Several selections in a line toggle it once.
    e.Comment("«a» b| c\n«d»", "# «a» b| c\n# «d»");
    e.Comment("a «b\nc» d| e", "# a «b\n# c» d| e");
    e.Comment("#| |a", "|a");
}

void BlockComments() {
    CommandEditor e("html");
    e.Comment("  <a>|  \nb", "  <!-- <a>| -->  \nb");
    e.Comment("  <!-- <a>| -->  \nb", "  <a>|  \nb");
    e.Comment("<!--a|-->", "a|");
    e.Comment("<!-- a --|>", "a|");
    e.Comment("a\n  |\n", "a\n  <!-- | -->\n");
    e.Comment("<!-- | -->", "|");
    e.Comment("<!--|-->", "|");
    // One comment holds all lines of a selection.
    e.Comment("«  <a>\r\n  </a>\r\n»b", "«  <!-- <a>\r\n  </a> -->\r\n»b");
    e.Comment("«  <!-- <a>\r\n  </a> -->\r\n»b", "«  <a>\r\n  </a>\r\n»b");
    e.Comment("a|\nb|", "<!-- a| -->\n<!-- b| -->");
}

// Text from one comment to another is not a comment, though it starts and ends
// like one.
void ABlockCommentAroundOthers() {
    CommandEditor e("html");
    const char* pairs[][2] = {
        {"<!-- a --> |x <!-- b -->", "<!-- <!-- a --> |x <!-- b --> -->"},
        {"<!-- a| -->\n<!-- b| -->", "a|\nb|"},
        {"<!-- «a -->\n<p>x</p>\n<!-- b» -->",
         "<!-- <!-- «a -->\n<p>x</p>\n<!-- b» --> -->"},
        // A comment may hold the start of another one.
        {"<!-- a| <!-- b -->", "a| <!-- b"},
    };
    for (const auto& pair : pairs) {
        e.Comment(pair[0], pair[1]);
        e.Comment(pair[1], pair[0]);
    }
}

// The two ends look the same, so any in between ends the comment.
void BlockCommentsWithOneToken() {
    CommandEditor e("rust");
    const char* cases[][2] = {
        {"%% a %%", "a"},
        {"%% a %% x %% b %%", "%% %% a %% x %% b %% %%"},
    };
    for (const auto& test : cases) {
        Str before = Str(test[0]);
        InputSetValue(e.s, before);
        Vec<CommentEdit> edits;
        InputToggleComment(e.arena, e.s, {0, 1}, {"%%", "%%"}, &edits);
        StrBuilder after;
        int at = 0;
        for (const CommentEdit& edit : edits) {
            after.Append(Str(before.s + at, edit.range.start - at));
            after.Append(edit.text);
            at = edit.range.end;
        }
        after.Append(Str(before.s + at, len(before) - at));
        utassert(StrEq(Str(after.els, len(after)), Str(test[1])));
    }
}

// The comments are not among the rules that an application sets.
void ALanguageWithOtherRulesKeepsItsComments() {
    CommandEditor e("rust");
    LanguageConfig rules = LanguageConfig::Default();
    rules.brackets = nullptr;
    rules.nBrackets = 0;
    InputSetLanguageConfig(e.app, StrL("rust"), rules);
    e.Comment("a|", "// a|");
}

void CommentsLeaveTheTextAlone() {
    CommandEditor e("rust");
    e.Set(StrL("a|"));
    e.s->readonly = true;
    utassert(!e.Perform(InputAction::ToggleComments));
    utassert(StrEq(InputValue(e.s), StrL("a")));

    // Languages without comments, and one the editor doesn't know.
    e.s->readonly = false;
    for (const char* language : {"text", "diff", "ini", ""}) {
        e.language = Str(language);
        utassert(!e.Perform(InputAction::ToggleComments));
        utassert(StrEq(InputValue(e.s), StrL("a")));
    }
}

// kit toggle_comment_uses_the_syntax_of_the_language.
void ToggleCommentUsesTheSyntaxOfTheLanguage() {
    const char* cases[][3] = {
        {"rust", "  a();\n", "  // a();\n"},
        {"jsonc", "  1\n", "  // 1\n"},
        {"py", "  a()\n", "  # a()\n"},
        {"sql", "  a\n", "  -- a\n"},
        {"css", "  a {}\n", "  /* a {} */\n"},
        {"html", "  <a>\n", "  <!-- <a> -->\n"},
        {"md", "  a\n", "  <!-- a -->\n"},
        {"text", "  a\n", "  a\n"},
    };
    CommandEditor e("rust", true);
    KeyBinding key = {"secondary-/", input::ToggleComments(),
                      "Input && mode == editor"};
    KeymapBind(&key, 1);
    for (const auto& test : cases) {
        e.view->themed = Str(test[0]);
        InputSetValue(e.s, Str(test[1]));
        AppInvalidate(e.win);
        TestDraw(e.win);
        TestSimulateKeystrokes(e.win, "secondary-/");
        utassert(StrEq(InputValue(e.s), Str(test[2])));
        TestSimulateKeystrokes(e.win, "secondary-/");
        utassert(StrEq(InputValue(e.s), Str(test[1])));
    }
}

void MovesLines() {
    CommandEditor e("text");
    e.Line(MoveUp, "a\nb\nc|d\ne", "a\nc|d\nb\ne");
    e.Line(MoveDown, "a|b\nc\nd", "c\na|b\nd");
    // At the edges there is nowhere to go.
    e.Line(MoveUp, "a|\nb", "a|\nb");
    e.Line(MoveDown, "a\nb|", "a\nb|");
    // The last line has no line break, and gets one when it moves up.
    e.Line(MoveUp, "a\nb|", "b|\na");
    e.Line(MoveDown, "|a\nb", "b\n|a");
    e.Line(MoveDown, "a|\n", "\na|");
    e.Line(MoveUp, "a\r\nb|\r\nc", "b|\r\na\r\nc");
    e.Line(MoveDown, "a|\r\nb", "b\r\na|");
    // A blank line moves too, and lines move past one.
    e.Line(MoveDown, "a\n|\nbcd\ne", "a\nbcd\n|\ne");
    e.Line(MoveDown, "a\r\n|\r\nbcd\r\ne", "a\r\nbcd\r\n|\r\ne");
    e.Line(MoveDown, "|\na", "a\n|");
    e.Line(MoveDown, "«\n»a\nb", "a\n«\n»b");
    e.Line(MoveDown, "a|\n\nb", "\na|\nb");
    e.Line(MoveUp, "a\n|\nb", "|\na\nb");
    e.Line(MoveUp, "a\r\n|\r\nb", "|\r\na\r\nb");
    e.Line(MoveUp, "a\n|", "|\na");
    e.Line(MoveUp, "\na|\nb", "a|\n\nb");
    // The lines of a selection move together.
    e.Line(MoveUp, "a\nb«b\nc»c\nd", "b«b\nc»c\na\nd");
    e.Line(MoveDown, "b«b\nc»c\nd\ne", "d\nb«b\nc»c\ne");
    // A selection that ends at the start of a line does not cover it.
    e.Line(MoveUp, "a\n«b\n»c", "«b\n»a\nc");
    e.Line(MoveDown, "«a\n»b\nc", "b\n«a\n»c");
    e.Line(MoveDown, "«a\n»b", "b\n«a»");
}

void MovesTheLinesOfEveryCursor() {
    CommandEditor e("text");
    e.Line(MoveUp, "a\nb|\nc\nd|\ne", "b|\na\nd|\nc\ne");
    e.Line(MoveDown, "a|\nb\nc|\nd", "b\na|\nd\nc|");
    e.Line(MoveDown, "|\nb\n|\nd", "b\n|\nd\n|");
    // Lines next to each other keep their order.
    e.Line(MoveUp, "a\nb|\nc|", "b|\nc|\na");
    e.Line(MoveDown, "a|\n|b|\nc", "c\na|\n|b|");
    // The first lines stay, and the others catch up with them.
    e.Line(MoveUp, "a|\nb\nc|\nd", "a|\nc|\nb\nd");
    e.Line(MoveUp, "a|\nc|\nb", "a|\nc|\nb");
    e.Line(MoveDown, "a|\nb\nc|", "b\na|\nc|");
}

void CopiesLines() {
    CommandEditor e("text");
    e.Line(CopyDown, "a|b\nc", "ab\na|b\nc");
    e.Line(CopyUp, "a|b\nc", "a|b\nab\nc");
    e.Line(CopyDown, "a|", "a\na|");
    e.Line(CopyUp, "|", "|\n");
    e.Line(CopyDown, "a\r\nb|", "a\r\nb\r\nb|");
    e.Line(CopyDown, "a|\r\nb", "a\r\na|\r\nb");
    e.Line(CopyDown, "a«b\nc»d", "ab\ncd\na«b\nc»d");
    e.Line(CopyUp, "a«b\nc»d", "a«b\nc»d\nab\ncd");
    e.Line(CopyDown, "«a\n»b", "a\n«a\n»b");
    e.Line(CopyUp, "«a\n»b", "«a\n»a\nb");
    // Several cursors copy their own lines, one line only once.
    e.Line(CopyDown, "a|\nb|\nc", "a\na|\nb\nb|\nc");
    e.Line(CopyUp, "a|\nb\nc|", "a|\na\nb\nc|\nc");
    e.Line(CopyDown, "|a|\nb", "a\n|a|\nb");
}

void DeletesLines() {
    CommandEditor e("text");
    e.Line(Delete, "ab\nc|d\nef", "ab\ne|f");
    e.Line(Delete, "a\nb|", "a|");
    e.Line(Delete, "a\r\nb|", "a|");
    e.Line(Delete, "a\r\nb|\r\nc", "a\r\nc|");
    e.Line(Delete, "a|", "|");
    e.Line(Delete, "a\n|", "|a");
    e.Line(Delete, "|", "|");
    // The caret keeps its column as far as the line goes.
    e.Line(Delete, "abcd|\nef\n", "ef|\n");
    e.Line(Delete, "abcd|\nef\r\n", "ef|\r\n");
    e.Line(Delete, "ab|\n语", "语|");
    e.Line(Delete, "语言|文\nabcd", "ab|cd");
    e.Line(Delete, "ab\n语言|文\n语abc", "ab\n语a|bc");
    e.Line(Delete, "a|\ne\xCC\x81", "|e\xCC\x81");
    e.Line(Delete, "a\nb«b\nc»c\nd", "a\nd|");
    e.Line(Delete, "a«a\n»b", "|b");
    e.Line(Delete, "a|\nb\nc|\nd|\ne", "b|\ne|");
    e.Line(Delete, "a|\nb|\n", "|");
    e.Line(Delete, "a\nb|\nc|", "a|");
}

void AFoldGoesAsOne() {
    CommandEditor e("text");
    e.parsesAfter = true;
    e.Folds({MoveDown}, "{|\n1\n2\n}\na", "a\n{|\n1\n2\n}", {1});
    e.Folds({MoveUp}, "a\n{|\n1\n2\n}", "{|\n1\n2\n}\na", {0});
    e.Folds({MoveUp}, "a\n{\n1\n2\n}|", "{\n1\n2\n}|\na", {0});
    // A line passes the whole fold.
    e.Folds({MoveDown}, "a|\n{\n1\n2\n}", "{\n1\n2\n}\na|", {0});
    e.Folds({MoveUp}, "{\n1\n2\n}\na|", "a|\n{\n1\n2\n}", {1});
    e.Folds({CopyDown}, "{|\n1\n2\n}\na", "{\n1\n2\n}\n{|\n1\n2\n}\na", {0, 4});
    e.Folds({Delete}, "a\n{|\n1\n2\n}\nb", "a\nb|", {});
    // Only the last line of the fold is selected, and it is visible.
    e.Folds({Delete}, "a\n{\n1\n2\n}|\nb", "a\n{\n1\n2\nb|", {});
    e.Folds({CopyDown}, "{\n1\n2\n}|", "{\n1\n2\n}\n}|", {0});
    // The lines above and below a fold leave it closed.
    e.Folds({Delete}, "a|\n{\n1\n2\n}", "{|\n1\n2\n}", {0});
    e.Folds({Delete}, "{\n1\n2\n}\na|", "{\n1\n2\n}|", {0});
    e.Folds({CopyDown}, "a|\n{\n1\n2\n}", "a\na|\n{\n1\n2\n}", {2});
}

// The highlighter parses a while after an edit, and the next command often
// comes before it.
void TheNextCommandFindsTheFoldsOfTheLastOne() {
    CommandEditor e("text");
    const char* fold = "{|\n1\n2\n}\na\nb";
    e.Folds({MoveDown, MoveDown}, fold, "a\nb\n{|\n1\n2\n}", {2});
    e.Folds({MoveDown, MoveUp}, fold, fold, {0});
    e.Folds({CopyDown, MoveDown}, fold, "{\n1\n2\n}\na\n{|\n1\n2\n}\nb",
            {0, 5});
    e.Folds({CopyUp, CopyUp}, "{|\n1\n2\n}",
            "{|\n1\n2\n}\n{\n1\n2\n}\n{\n1\n2\n}", {0, 4, 8});
    e.Folds({CopyDown, Delete}, fold, "{\n1\n2\n}\na|\nb", {0});
    e.Folds({MoveDown, Delete}, fold, "a\nb|", {});
    // A line that passes the fold comes back over it.
    e.Folds({MoveDown, MoveUp}, "a|\n{\n1\n2\n}", "a|\n{\n1\n2\n}", {1});
    e.Folds({Delete, Delete}, "a|\n{\n1\n2\n}\nb", "b|", {});
}

// Each selection is placed without looking at every other one.
void ManyCursorsArePlacedInOrder() {
    CommandEditor e("text");
    struct {
        InputAction action;
        const char* before;
        const char* after;
    } cases[] = {
        {MoveUp, "a\nb|\n", "b|\na\n"},
        {MoveDown, "a|\nb\n", "b\na|\n"},
        {CopyDown, "a|\nb\n", "a\na|\nb\n"},
        {Delete, "a\n12|\nbcd\n", "a\nbc|d\n"},
    };
    for (const auto& test : cases) {
        StrBuilder before;
        StrBuilder after;
        for (int i = 0; i < 100; i++) {
            before.Append(Str(test.before));
            after.Append(Str(test.after));
        }
        e.Check(test.action, Str(before.els, len(before)),
                Str(after.els, len(after)));
    }
}

void AReadonlyEditorKeepsItsLines() {
    CommandEditor e("text");
    for (InputAction action : {MoveUp, MoveDown, CopyUp, CopyDown, Delete}) {
        e.s->readonly = false;
        e.Set(StrL("a\nb|\nc"));
        e.s->readonly = true;
        utassert(!e.Perform(action));
        e.Expect(StrL("a\nb|\nc"), StrL("a readonly editor"), "ran");
    }
}

// kit line_commands_run_from_the_keyboard_at_every_cursor.
void LineCommandsRunFromTheKeyboardAtEveryCursor() {
    CommandEditor e("plaintext", true);
    const char* context = "Input && mode == editor";
    KeyBinding keys[] = {
        {"alt-up", input::MoveLineUp(), context},
        {"alt-down", input::MoveLineDown(), context},
        {"f5", input::CopyLineUp(), context},
        {"f6", input::CopyLineDown(), context},
        {"f7", input::DeleteLine(), context},
    };
    KeymapBind(keys, 5);
    e.Set(StrL("|a\nb\nc\nd"));
    utassert(e.Perform(InputAction::AddCursorBelow));
    AppInvalidate(e.win);
    TestDraw(e.win);
    auto press = [&](const char* key, const char* text) {
        TestSimulateKeystrokes(e.win, key);
        utassert(StrEq(InputValue(e.s), Str(text)));
    };
    press("alt-down", "c\na\nb\nd");
    press("alt-up", "a\nb\nc\nd");
    press("f6", "a\na\nb\nb\nc\nd");
    // The carets are in the lower copies, and stay above the next ones.
    TestSimulateKeystrokes(e.win, "f5");
    TestSimulateInput(e.win, StrL("!"));
    utassert(StrEq(InputValue(e.s), StrL("a\n!a\na\nb\n!b\nb\nc\nd")));
    press("f7", "a\na\nb\nb\nc\nd");
    TestSimulateInput(e.win, StrL("?"));
    utassert(StrEq(InputValue(e.s), StrL("a\na?\nb\nb?\nc\nd")));
}

} // namespace

void TestInputCommands() {
    LineComments();
    EachSelectionTogglesItsLines();
    BlockComments();
    ABlockCommentAroundOthers();
    BlockCommentsWithOneToken();
    ALanguageWithOtherRulesKeepsItsComments();
    CommentsLeaveTheTextAlone();
    ToggleCommentUsesTheSyntaxOfTheLanguage();
    MovesLines();
    MovesTheLinesOfEveryCursor();
    CopiesLines();
    DeletesLines();
    AFoldGoesAsOne();
    TheNextCommandFindsTheFoldsOfTheLastOne();
    ManyCursorsArePlacedInOrder();
    AReadonlyEditorKeepsItsLines();
    LineCommandsRunFromTheKeyboardAtEveryCursor();
}
