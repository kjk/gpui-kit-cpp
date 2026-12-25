/* Port of the tests of crates/base/src/input/editor/comment.rs, and of the
   comment test of crates/kit/tests/integration/input/editor.rs. The commands of
   an editor that change whole lines. */

#include "Test.h"

namespace {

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
        Perform(InputAction::Undo);
        Expect(before, before, "undone");
        Perform(InputAction::Redo);
        Expect(after, before, "redone");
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
}
