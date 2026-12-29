/* The code-block scanner — crates/ui/src/highlighter without tree-sitter.
   Rust's own tests drive a real parser; these pin what a scanner can answer:
   which language a fence names, and which token every byte belongs to. */

#include "Test.h"

using namespace gpui::component;

// The token covering the first byte of `needle`, or Text when the scan never
// reaches it.
static SyntaxTok TokAt(SyntaxLang lang, const char* src, const char* needle) {
    Str s(src);
    Str n(needle);
    int want = -1;
    for (int i = 0; i + len(n) <= len(s); i++) {
        if (StrEq(Str(s.s + i, len(n)), n)) {
            want = i;
            break;
        }
    }
    if (want < 0) {
        return SyntaxTok::Text;
    }
    SyntaxLexer lx;
    SyntaxLexStart(&lx, lang, s);
    while (SyntaxLexNext(&lx)) {
        int off = (int)(lx.text.s - s.s);
        if (want >= off && want < off + len(lx.text)) {
            return lx.tok;
        }
    }
    return SyntaxTok::Text;
}

// Every byte belongs to exactly one token, in order: what the renderer walks
// to put the block back together.
static bool Partitions(SyntaxLang lang, const char* src) {
    Str s(src);
    SyntaxLexer lx;
    SyntaxLexStart(&lx, lang, s);
    int at = 0;
    while (SyntaxLexNext(&lx)) {
        if (lx.text.s != s.s + at || len(lx.text) <= 0) {
            return false;
        }
        at += len(lx.text);
    }
    return at == len(s);
}

static bool NameIs(SyntaxLang lang, const char* want) {
    Str got = SyntaxLangName(lang);
    return base::StrEq(got, want);
}

static void TestSyntaxLangFor() {
    utassert(NameIs(SyntaxLangFor(StrL("cpp")), "cpp"));
    utassert(NameIs(SyntaxLangFor(StrL("C++")), "cpp"));
    utassert(NameIs(SyntaxLangFor(StrL("rs")), "rust"));
    utassert(NameIs(SyntaxLangFor(StrL("tsx")), "js"));
    // An HTML <code class="language-python"> names its language the long way.
    utassert(NameIs(SyntaxLangFor(StrL("language-python")), "python"));
    // A fence may carry more than the name.
    utassert(NameIs(SyntaxLangFor(StrL("go title=main.go")), "go"));
    utassert(SyntaxLangFor(StrL("")) == SyntaxLangNone);
    utassert(SyntaxLangFor(StrL("brainfuck")) == SyntaxLangNone);
}

static void TestSyntaxCpp() {
    SyntaxLang cpp = SyntaxLangFor(StrL("cpp"));
    const char* src =
        "#include \"a.h\"\n"
        "// comment\n"
        "int Add(int a) { return a + 0x2a; /* tail */ }\n";
    utassert(Partitions(cpp, src));
    utassert(TokAt(cpp, src, "#include") == SyntaxTok::Keyword);
    utassert(TokAt(cpp, src, "\"a.h\"") == SyntaxTok::String);
    utassert(TokAt(cpp, src, "// comment") == SyntaxTok::Comment);
    utassert(TokAt(cpp, src, "int Add") == SyntaxTok::Type);
    utassert(TokAt(cpp, src, "Add") == SyntaxTok::Function);
    utassert(TokAt(cpp, src, "return") == SyntaxTok::Keyword);
    utassert(TokAt(cpp, src, "0x2a") == SyntaxTok::Number);
    utassert(TokAt(cpp, src, "/* tail */") == SyntaxTok::Comment);
    // C does not capitalize its types, so a name is a name.
    utassert(TokAt(cpp, "Widget w;", "Widget") == SyntaxTok::Text);
}

// highlighter/highlighter.rs test_tsx_component_tags_are_types. The scanner
// colors no JSX tag, so a lowercase one stays plain text.
static void TsxComponentTagsAreTypes() {
    SyntaxLang tsx = SyntaxLangFor(StrL("tsx"));
    const char* src =
        "const a = <div><Banner x={1} /><Menu.Item>t</Menu.Item></div>;\n";
    utassert(Partitions(tsx, src));
    utassert(TokAt(tsx, src, "Banner") == SyntaxTok::Type);
    utassert(TokAt(tsx, src, "Menu") == SyntaxTok::Type);
    utassert(TokAt(tsx, src, "Item") == SyntaxTok::Type);
    utassert(TokAt(tsx, src, "div") == SyntaxTok::Text);
}

// highlighter/highlighter.rs
// test_shipped_queries_highlight_swift_csharp_proto_and_cmake.
static void ShippedLanguagesHighlightCommentsAndStrings() {
    const struct {
        Str language;
        const char* code;
        const char* comment;
        const char* string;
    } cases[] = {
        {StrL("swift"), "// a comment\nlet s = \"hi\"\n", "// a comment", "hi"},
        {StrL("csharp"), "// a comment\nvar s = \"hi\";\n", "// a comment",
         "hi"},
        {StrL("proto"), "// a comment\nimport \"other.proto\";\n",
         "// a comment", "other.proto"},
        {StrL("cmake"), "set(NAME \"hi\")\n# a comment\n", "# a comment", "hi"},
    };
    for (const auto& test : cases) {
        SyntaxLang lang = SyntaxLangFor(test.language);
        utassert(StrEq(SyntaxLangName(lang), test.language));
        utassert(Partitions(lang, test.code));
        utassert(TokAt(lang, test.code, test.comment) == SyntaxTok::Comment);
        utassert(TokAt(lang, test.code, test.string) == SyntaxTok::String);
    }

    SyntaxLang swift = SyntaxLangFor(StrL("swift"));
    utassert(TokAt(swift, "/* outer /* nested */ end */\nlet s = 1",
                   "end */") == SyntaxTok::Comment);
    utassert(TokAt(swift, "let s = \"\"\"\nabc\n\"\"\"\n", "abc") ==
             SyntaxTok::String);
    SyntaxLang proto = SyntaxLangFor(StrL("protobuf"));
    const char* service = "service Feeds { rpc list(Feed) returns (Feed); }";
    utassert(TokAt(proto, service, "rpc") == SyntaxTok::Keyword);
    utassert(TokAt(proto, service, "list") == SyntaxTok::Type);

    SyntaxLang cmake = SyntaxLangFor(StrL("cmake"));
    const char* brackets = "#[=[say hello]=]\nset(NAME [==[hello\nworld]==])";
    utassert(Partitions(cmake, brackets));
    utassert(TokAt(cmake, brackets, "say hello") == SyntaxTok::Comment);
    utassert(TokAt(cmake, brackets, "set") == SyntaxTok::Function);
    utassert(TokAt(cmake, brackets, "world") == SyntaxTok::String);
}

static void TestSyntaxRust() {
    SyntaxLang rust = SyntaxLangFor(StrL("rust"));
    const char* src = "fn main() { let v: Vec<u8> = vec![]; true }";
    utassert(Partitions(rust, src));
    utassert(TokAt(rust, src, "fn") == SyntaxTok::Keyword);
    utassert(TokAt(rust, src, "main") == SyntaxTok::Function);
    utassert(TokAt(rust, src, "u8") == SyntaxTok::Type);
    // capsAreTypes: Rust spells its types with a capital, so Vec is one.
    utassert(TokAt(rust, src, "Vec") == SyntaxTok::Type);
    utassert(TokAt(rust, src, "true") == SyntaxTok::Boolean);
    utassert(TokAt(rust, src, "vec") == SyntaxTok::Function);
}

static void TestRustLiteralAndCommentBoundaries() {
    SyntaxLang rust = SyntaxLangFor(StrL("rust"));
    const char* src =
        "fn get<'a>(v: &'a str) -> &'a str { return v; }\n"
        "fn /* trivia */ r#match<T>() {}\n"
        "type Handler = fn(u32);\n"
        "let r#type = r##\"raw \"# quote\nstays raw\"##;\n"
        "let bytes = br#\"raw bytes\"#; let cstr = cr\"raw c\";\n"
        "let byte = b'x'; let mark = '\\n'; let wide = \"two\nlines\";\n"
        "/* outside /* inside */ still a comment */\n"
        "'outer: loop { break 'outer; }\n";
    utassert(Partitions(rust, src));
    utassert(TokAt(rust, src, "get") == SyntaxTok::Function);
    utassert(TokAt(rust, src, "r#match") == SyntaxTok::Function);
    utassert(TokAt(rust, src, "u32") == SyntaxTok::Type);
    utassert(TokAt(rust, src, "return") == SyntaxTok::Keyword);
    utassert(TokAt(rust, src, "str)") == SyntaxTok::Type);
    utassert(TokAt(rust, src, "type =") == SyntaxTok::Text);
    utassert(TokAt(rust, src, "stays raw") == SyntaxTok::String);
    utassert(TokAt(rust, src, "br#\"") == SyntaxTok::String);
    utassert(TokAt(rust, src, "cr\"") == SyntaxTok::String);
    utassert(TokAt(rust, src, "b'x'") == SyntaxTok::String);
    utassert(TokAt(rust, src, "'\\n'") == SyntaxTok::String);
    utassert(TokAt(rust, src, "lines\"") == SyntaxTok::String);
    utassert(TokAt(rust, src, "still a comment") == SyntaxTok::Comment);
    utassert(TokAt(rust, src, "loop") == SyntaxTok::Keyword);
    utassert(TokAt(rust, "Type != other", "Type") == SyntaxTok::Type);
}

static void TestSyntaxPython() {
    SyntaxLang py = SyntaxLangFor(StrL("py"));
    const char* src =
        "def f(x):  # note\n"
        "    \"\"\"doc\n"
        "    string\"\"\"\n"
        "    return None\n";
    utassert(Partitions(py, src));
    utassert(TokAt(py, src, "def") == SyntaxTok::Keyword);
    utassert(TokAt(py, src, "f(") == SyntaxTok::Function);
    utassert(TokAt(py, src, "# note") == SyntaxTok::Comment);
    // A triple-quoted string spans lines; a scanner that stopped at the
    // first line would paint the rest as code.
    utassert(TokAt(py, src, "doc") == SyntaxTok::String);
    utassert(TokAt(py, src, "string") == SyntaxTok::String);
    utassert(TokAt(py, src, "None") == SyntaxTok::Boolean);
}

static void TestSyntaxJson() {
    SyntaxLang json = SyntaxLangFor(StrL("json"));
    const char* src = "{\"name\": \"gpui\", \"n\": 3, \"ok\": true}";
    utassert(Partitions(json, src));
    // The key is a property, the value beside it a string.
    utassert(TokAt(json, src, "\"name\"") == SyntaxTok::Property);
    utassert(TokAt(json, src, "\"gpui\"") == SyntaxTok::String);
    utassert(TokAt(json, src, "3") == SyntaxTok::Number);
    utassert(TokAt(json, src, "true") == SyntaxTok::Boolean);
}

static void TestSyntaxMarkup() {
    SyntaxLang html = SyntaxLangFor(StrL("html"));
    const char* src = "<!-- hi --><a href=\"/x\">text</a>";
    utassert(Partitions(html, src));
    utassert(TokAt(html, src, "<!-- hi -->") == SyntaxTok::Comment);
    utassert(TokAt(html, src, "a href") == SyntaxTok::Tag);
    utassert(TokAt(html, src, "href") == SyntaxTok::Attribute);
    utassert(TokAt(html, src, "\"/x\"") == SyntaxTok::String);
    utassert(TokAt(html, src, "text") == SyntaxTok::Text);
    // The name after the closing `</` is the tag again, not an attribute.
    utassert(TokAt(html, src, "a>") == SyntaxTok::Tag);
}

static void TestSyntaxShellAndSql() {
    SyntaxLang sh = SyntaxLangFor(StrL("bash"));
    const char* src = "for f in *.c; do echo 'a $b'; done # done\n";
    utassert(Partitions(sh, src));
    utassert(TokAt(sh, src, "for") == SyntaxTok::Keyword);
    // A shell's single quotes take no escapes and no expansion.
    utassert(TokAt(sh, src, "'a $b'") == SyntaxTok::String);
    utassert(TokAt(sh, src, "# done") == SyntaxTok::Comment);

    // SQL is written in either case and means the same thing.
    SyntaxLang sql = SyntaxLangFor(StrL("sql"));
    utassert(TokAt(sql, "SELECT a FROM t -- all", "SELECT") ==
             SyntaxTok::Keyword);
    utassert(TokAt(sql, "select a from t", "select") == SyntaxTok::Keyword);
    utassert(TokAt(sql, "SELECT a FROM t -- all", "-- all") ==
             SyntaxTok::Comment);
}

// An unterminated string or comment must not swallow the rest of the block.
static void TestSyntaxUnterminated() {
    SyntaxLang cpp = SyntaxLangFor(StrL("cpp"));
    const char* src = "char* s = \"oops;\nint n = 1;\n";
    utassert(Partitions(cpp, src));
    utassert(TokAt(cpp, src, "int n") == SyntaxTok::Type);
    utassert(Partitions(cpp, "/* never closed\nint n;\n"));
}

// A language the table does not know hands the whole block back as one run,
// which is what the renderer paints unhighlighted.
static void TestSyntaxUnknownLang() {
    SyntaxLexer lx;
    Str src = StrL("anything at all");
    SyntaxLexStart(&lx, SyntaxLangNone, src);
    utassert(SyntaxLexNext(&lx));
    utassert(lx.tok == SyntaxTok::Text);
    utassert(len(lx.text) == len(src));
    utassert(!SyntaxLexNext(&lx));
}

// Markdown: the line shapes and the marks inside a line. Upstream reads a
// tree-sitter grammar with an injection per fence; what a scanner can answer
// is which of these a byte belongs to.
static void TestSyntaxMarkdown() {
    SyntaxLang md = SyntaxLangFor(StrL("markdown"));
    utassert(md != SyntaxLangNone);
    utassert(md == SyntaxLangFor(StrL("md")));

    const char* src =
        "# Heading **one**\n"
        "\n"
        "Prose with `a span` and [a link](https://example.com/x) in it.\n"
        "\n"
        "- a list item\n"
        "2. an ordered one\n"
        "> a quote\n"
        "\n"
        "An <img src=\"x.png\" /> tag.\n"
        "\n"
        "```rust\n"
        "let x = [1];\n"
        "```\n"
        "\n"
        "After the fence.\n";

    utassert(TokAt(md, src, "# Heading") == SyntaxTok::Title);
    // The emphasis inside a heading is the heading's own colour: the whole
    // line is one token.
    utassert(TokAt(md, src, "**one**") == SyntaxTok::Title);
    utassert(TokAt(md, src, "Prose with") == SyntaxTok::Text);
    utassert(TokAt(md, src, "`a span`") == SyntaxTok::Literal);
    utassert(TokAt(md, src, "[a link]") == SyntaxTok::Function);
    utassert(TokAt(md, src, "(https://example.com/x)") == SyntaxTok::Comment);
    utassert(TokAt(md, src, "in it.") == SyntaxTok::Text);
    utassert(TokAt(md, src, "- a list") == SyntaxTok::Keyword);
    utassert(TokAt(md, src, "a list item") == SyntaxTok::Text);
    utassert(TokAt(md, src, "2. an ordered") == SyntaxTok::Keyword);
    utassert(TokAt(md, src, "> a quote") == SyntaxTok::Comment);
    utassert(TokAt(md, src, "<img src=") == SyntaxTok::Tag);
    utassert(TokAt(md, src, "tag.") == SyntaxTok::Text);
    // The delimiters and the gaps between captures keep the block colour.
    utassert(TokAt(md, src, "```rust") == SyntaxTok::Literal);
    utassert(TokAt(md, src, "let x = [1];") == SyntaxTok::Keyword);
    utassert(TokAt(md, src, "[1];") == SyntaxTok::Literal);
    utassert(TokAt(md, src, "1];") == SyntaxTok::Number);
    utassert(TokAt(md, src, "After the fence.") == SyntaxTok::Text);
    utassert(Partitions(md, src));

    // A `(` that follows no link text is prose, and an unclosed `[` is too.
    const char* plain = "Not a link (just parens) and [an unclosed one.\n";
    utassert(TokAt(md, plain, "(just parens)") == SyntaxTok::Text);
    utassert(TokAt(md, plain, "[an unclosed") == SyntaxTok::Text);
    utassert(Partitions(md, plain));

    const char* fences =
        "~~~~ rust\r\n"
        "/* a multiline comment\n"
        "~~~\n"
        "*/ fn after_comment() {}\n"
        "/* left open\n"
        "~~~~\r\n"
        "# After a code fence\n"
        "```unrecognized\n"
        "fn raw_example() {}\n"
        "```\n"
        "~~~python\n"
        "def python_example():\n"
        "    pass\n"
        "~~~\n";
    utassert(TokAt(md, fences, "~~~\n") == SyntaxTok::Comment);
    utassert(TokAt(md, fences, "fn after_comment") == SyntaxTok::Keyword);
    utassert(TokAt(md, fences, "~~~~\r\n") == SyntaxTok::Literal);
    utassert(TokAt(md, fences, "# After a code fence") == SyntaxTok::Title);
    utassert(TokAt(md, fences, "fn raw_example") == SyntaxTok::Literal);
    utassert(TokAt(md, fences, "def python_example") == SyntaxTok::Keyword);
    utassert(Partitions(md, fences));
}

static void TestSyntaxColors() {
    Rgba fg = Rgb(1, 2, 3);
    // theme/default-theme.json: keyword is #0433ff light, #c28b12 dark.
    Rgba light = SyntaxTokColor(SyntaxTok::Keyword, ThemeMode::Light, fg);
    utassert(light.r == 0x04 && light.g == 0x33 && light.b == 0xff);
    Rgba dark = SyntaxTokColor(SyntaxTok::Keyword, ThemeMode::Dark, fg);
    utassert(dark.r == 0xc2 && dark.g == 0x8b && dark.b == 0x12);
    // Text has no entry: the block's own foreground stands.
    Rgba text = SyntaxTokColor(SyntaxTok::Text, ThemeMode::Dark, fg);
    utassert(text.r == 1 && text.g == 2 && text.b == 3);
}

// A document past the sync budget waits out a debounce before it is lexed
// on the pool. One timer keeps that time, not an animation frame requested
// every frame for the 150 ms.
struct LargeEditorView {
    InputState input;
    static El* Render(LargeEditorView* self, Ctx* cx) {
        return component::Editor::New(cx, StrL("large"), &self->input)
            ->H(200)
            ->Language(StrL("rust"))
            ->IntoEl();
    }
};

static void TheLexDebounceIsOneTimer() {
    App* app = TestAppNew();
    component::Init(app);
    Entity<LargeEditorView> view = EntityNew<LargeEditorView>(app);
    StrBuilder text;
    while (len(text) < 300 * 1024) {
        text.Append(StrL("fn main() { let x = 1; }\n"));
    }
    Window* win = TestWindowOpen(app, view, 400, 300);
    TestDraw(win);
    InputSetValue(&view.Get(app)->input, Str(text.els, len(text)));
    TestDraw(win);
    utassert(!win->animFrame);
    int timers = len(win->timers);
    utassert(timers >= 1);
    // Another frame inside the debounce arms nothing new.
    TestDraw(win);
    utassert(!win->animFrame);
    utassert(len(win->timers) == timers);
    TestAdvanceClock(app, 400);
    TestAppFree(app);
}

struct FoldLineView {
    InputState input;
    Str language;

    static El* Render(FoldLineView* self, Ctx* cx) {
        return component::Editor::New(cx, StrL("fold-line"), &self->input)
            ->Language(self->language)
            ->Folding(true)
            ->IntoEl();
    }
};

// input_adapter.rs
// large_file_rapid_edits_coalesce_and_match_fresh_parse_after_debounce.
static void RapidLargeEditsPublishTheSettledSnapshot() {
    App* app = TestAppNew();
    component::Init(app);
    ThemeSet(app, ThemeMode::Dark);
    StrBuilder source;
    source.Append(StrL("// typing\n"));
    while (len(source) < 260 * 1024) {
        source
            .Append(StrL("fn log() {\n    println!(\"ordinary line\");\n}\n"));
    }
    int start = len(source);
    source.Append(StrL("fn tail() {\n    println!(\"last\");\n}\n"));

    auto entity = EntityNew<FoldLineView>(app);
    FoldLineView* view = entity.Get(app);
    view->input.kind = InputKind::Editor;
    view->language = StrL("rust");
    InputSetValue(&view->input, Str(source.els, len(source)));
    Window* win = TestWindowOpen(app, entity, 420, 300);
    TestRunUntilParked(app);
    TestDraw(win);

    for (int i = 0; i < 12; i++) {
        InputSetSelectedRange(&view->input, app, win, 3, 3);
        InputInsert(&view->input, app, win, StrL("x"));
        TestDraw(win);
        TestAdvanceClock(app, 10);
    }
    Window* freshWindow = nullptr;
    auto freshEntity = EntityNew<FoldLineView>(app);
    FoldLineView* fresh = freshEntity.Get(app);
    fresh->language = view->language;
    fresh->input.kind = InputKind::Editor;
    Str edited = InputValue(&view->input);
    InputSetValue(&fresh->input, edited);
    freshWindow = TestWindowOpen(app, freshEntity, 420, 300);
    TestAdvanceClock(app, 200);
    TestDraw(win);
    TestDraw(freshWindow);

    Arena* a = ArenaNew();
    Selection tail = {start + 12, len(edited)};
    TextSpan* actual = nullptr;
    TextSpan* expected = nullptr;
    int n = view->input.highlighter.Styles(tail, nullptr, a, &actual);
    int count = fresh->input.highlighter.Styles(tail, nullptr, a, &expected);
    utassert(n > 0 && n == count);
    for (int i = 0; i < n && i < count; i++) {
        utassert(actual[i].lo == expected[i].lo &&
                 actual[i].hi == expected[i].hi &&
                 RgbaEq(actual[i].color, expected[i].color));
    }
    utassert(len(view->input.folds.candidates) ==
             len(fresh->input.folds.candidates));
    ArenaDelete(a);
    TestAppFree(app);
}

static bool SameHighlightStyles(InputState* left, InputState* right, int n) {
    Arena* a = ArenaNew();
    TextSpan* actual = nullptr;
    TextSpan* expected = nullptr;
    int count = left->highlighter.Styles({0, n}, nullptr, a, &actual);
    int want = right->highlighter.Styles({0, n}, nullptr, a, &expected);
    bool same = count > 0 && count == want;
    for (int i = 0; same && i < count; i++) {
        same = actual[i].lo == expected[i].lo &&
               actual[i].hi == expected[i].hi &&
               RgbaEq(actual[i].color, expected[i].color);
    }
    ArenaDelete(a);
    return same;
}

static bool SameFoldCandidates(const InputState* left,
                               const InputState* right) {
    if (len(left->folds.candidates) != len(right->folds.candidates)) {
        return false;
    }
    for (int i = 0; i < len(left->folds.candidates); i++) {
        if (left->folds.candidates[i].startLine != right->folds.candidates[i]
                                                       .startLine ||
            left->folds.candidates[i].endLine != right->folds.candidates[i]
                                                     .endLine) {
            return false;
        }
    }
    return true;
}

// input_adapter.rs check_batch. The scanner answers a small file on the
// edit itself; a file past the synchronous size cap waits for the
// background scan, which a large batch starts without the typing debounce.
static void CheckBatch(int count, int padding) {
    App* app = TestAppNew();
    component::Init(app);
    ThemeSet(app, ThemeMode::Dark);
    Str needle = StrL("\"\xe5\x91\xbd\xe4\xb8\xad\"");
    StrBuilder source;
    source.Append(StrL("[\n"));
    for (int i = 0; i < count; i++) {
        source.Append(StrL("  "));
        source.Append(needle);
        source.Append(StrL(",\n"));
    }
    source.Append(StrL("0\n]"));
    for (int i = 0; i < padding; i++) source.Append(StrL(" "));

    auto entity = EntityNew<FoldLineView>(app);
    InputState* s = &entity.Get(app)->input;
    s->kind = InputKind::Editor;
    entity.Get(app)->language = StrL("json");
    InputSetValue(s, Str(source.els, len(source)));
    Window* win = TestWindowOpen(app, entity, 420, 300);
    TestRunUntilParked(app);
    TestDraw(win);

    double now = TestClockNow();
    int foldsBefore = len(s->folds.candidates);
    InputSetSearchQuery(s, app, win, needle, true);
    utassert(InputSearchReplaceAll(s, app, win, StrL("[1,\n2]")) == count);
    utassert(InputLastEditCount(s) == count);

    // Snapshot before any later park can repair a deferred scan.
    Arena* snap = ArenaNew();
    TextSpan* immediate = nullptr;
    int immediateCount = 0;
    if (padding == 0) {
        immediateCount = s->highlighter.Styles({0, len(InputValue(s))}, nullptr,
                                               snap, &immediate);
        utassert(immediateCount > 0);
    } else {
        TestDraw(win);
        utassert(len(s->folds.candidates) == foldsBefore);
    }

    auto freshEntity = EntityNew<FoldLineView>(app);
    FoldLineView* fresh = freshEntity.Get(app);
    fresh->input.kind = InputKind::Editor;
    fresh->language = StrL("json");
    InputSetValue(&fresh->input, InputValue(s));
    Window* freshWin = TestWindowOpen(app, freshEntity, 420, 300);
    TestRunUntilParked(app);
    TestDraw(freshWin);
    utassert(len(fresh->input.folds.candidates) > 0);

    if (padding == 0) {
        Arena* a = ArenaNew();
        TextSpan* expected = nullptr;
        int want = fresh->input.highlighter
                       .Styles({0, len(InputValue(s))}, nullptr, a, &expected);
        utassert(immediateCount == want);
        for (int i = 0; i < immediateCount && i < want; i++) {
            utassert(immediate[i].lo == expected[i].lo &&
                     immediate[i].hi == expected[i].hi &&
                     RgbaEq(immediate[i].color, expected[i].color));
        }
        ArenaDelete(a);
    }
    ArenaDelete(snap);

    TestRunUntilParked(app);
    TestDraw(win);
    utassert(TestClockNow() == now);
    utassert(SameHighlightStyles(s, &fresh->input, len(InputValue(s))));
    utassert(SameFoldCandidates(s, &fresh->input));
    TestAppFree(app);
}

// input_adapter.rs a_small_file_keeps_its_highlights_across_the_batch_cutoff.
static void ASmallFileKeepsItsHighlightsAcrossTheBatchCutoff() {
    for (int count : {32, 33, 40}) CheckBatch(count, 0);
}

// input_adapter.rs
// a_large_batch_over_the_size_cap_recovers_its_folds_without_a_debounce.
static void ALargeBatchOverTheSizeCapRecoversItsFoldsWithoutADebounce() {
    CheckBatch(40, 256 * 1024);
}

// highlighter/input_adapter.rs first_parse. The scanner can finish the
// larger tree-sitter example synchronously, so the background case crosses
// the same 256 KiB synchronous size cap.
static void EditorFirstParseUsesTheFirstFrameBudget() {
    for (int rows : {1100, 8000}) {
        App* app = TestAppNew();
        component::Init(app);
        auto entity = EntityNew<FoldLineView>(app);
        auto* view = entity.Get(app);
        view->input.kind = InputKind::Editor;
        view->language = StrL("c");
        StrBuilder text;
        for (int i = 0; i < rows; i++) {
            text.Append(StrL("int add_value(int x) {\n    return x + 1;\n}\n"));
        }
        bool background = len(text) > 256 * 1024;
        InputSetValue(&view->input, Str(text.els, len(text)));
        double now = TestClockNow();
        Window* win = TestWindowOpen(app, entity, 420, 300);
        if (background) {
            utassert(len(view->input.folds.candidates) == 0);
        }
        TestRunUntilParked(app);
        TestDraw(win);
        utassert(len(view->input.folds.candidates) == rows);
        utassert(TestClockNow() == now);
        TestAppFree(app);
    }
}

// highlighter/highlighter.rs test_cpp_highlights_c_shaped_constructs and
// highlighter/languages.rs test_cpp_highlights_query_chains_the_c_query.
static void CppHighlightsCShapedConstructs() {
    constexpr Str source = StrL(
        "template <typename T> T identity(T x) { return x; }\n"
        "char *s = \"hi\";\n/* a comment */ int n = 7;\n");
    const struct {
        const char* text;
        SyntaxTok token;
    } cases[] = {{"/* a comment */", SyntaxTok::Comment},
                 {"\"hi\"", SyntaxTok::String},
                 {"7", SyntaxTok::Number},
                 {"char", SyntaxTok::Type},
                 {"identity", SyntaxTok::Function},
                 {"typename", SyntaxTok::Keyword}};

    SyntaxLang cpp = SyntaxLangFor(StrL("cpp"));
    utassert(cpp == SyntaxLangFor(StrL("c")));
    utassert(Partitions(cpp, source.s));

    App* app = TestAppNew();
    component::Init(app);
    ThemeSet(app, ThemeMode::Light);
    auto entity = EntityNew<FoldLineView>(app);
    auto* view = entity.Get(app);
    view->input.kind = InputKind::Editor;
    view->language = StrL("cpp");
    InputSetValue(&view->input, source);
    Window* win = TestWindowOpen(app, entity, 420, 300);
    TextSpan* spans = nullptr;
    int count = view->input.highlighter
                    .Styles({0, len(source)}, nullptr, win->frameArena, &spans);
    for (const auto& test : cases) {
        utassert(TokAt(cpp, source.s, test.text) == test.token);
        const char* match = strstr(source.s, test.text);
        utassert(match != nullptr);
        if (!match) continue;
        int lo = (int)(match - source.s);
        int hi = lo + (int)strlen(test.text);
        Rgba want = SyntaxTokColor(test.token, ThemeMode::Light, {});
        bool styled = false;
        for (int ix = 0; ix < count; ix++) {
            const TextSpan& span = spans[ix];
            styled |=
                span.lo <= lo && span.hi >= hi && RgbaEq(span.color, want);
        }
        utassert(styled);
    }
    TestAppFree(app);
}

struct CountedHighlightPalette {
    Rgba keyword;
    int calls = 0;

    static bool Resolve(void* data, Str capture, TextSpan* out) {
        if (!StrEq(capture, StrL("keyword"))) return false;
        auto* palette = (CountedHighlightPalette*)data;
        palette->calls++;
        out->color = palette->keyword;
        return true;
    }
};

// highlighter.rs test_styles_cache_handles_theme_switch_edits_and_injections.
static void RetainedViewportRunsResolveAgainstEachCurrentPalette() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<FoldLineView>(app);
    auto* view = entity.Get(app);
    view->input.kind = InputKind::Editor;
    view->language = StrL("rust");
    InputSetValue(&view->input, StrL("let a = 1;\nlet b = 2;"));
    Window* win = TestWindowOpen(app, entity, 420, 300);
    auto check = [&](Rgba keyword, int first, int second) {
        CountedHighlightPalette palette{keyword};
        HighlightStyleResolver resolver{&palette,
                                        &CountedHighlightPalette::Resolve};
        TextSpan* spans = nullptr;
        int count = view->input.highlighter
                        .Styles({0, len(InputValue(&view->input))}, &resolver,
                                win->frameArena, &spans);
        bool seenFirst = false;
        bool seenSecond = false;
        for (int i = 0; i < count; i++) {
            const TextSpan& span = spans[i];
            if (!RgbaEq(span.color, keyword)) continue;
            seenFirst |= span.lo == first && span.hi == first + 3;
            seenSecond |= span.lo == second && span.hi == second + 3;
        }
        utassert(seenFirst && seenSecond);
        utassert(palette.calls == 1);
    };
    check(Rgb(1, 2, 3), 0, 11);
    check(Rgb(4, 5, 6), 0, 11);
    InputSetValue(&view->input, StrL("// comment\nlet a = 1;\nlet b = 2;"));
    TestDraw(win);
    check(Rgb(7, 8, 9), 11, 22);
    TestAppFree(app);
}

// highlighter/highlighter.rs
// test_markdown_deferred_fences_highlight_when_styled. The scanner has no
// injection layers. Check the visible tail style and the shifted run after an
// edit, with the same 704 fences as the Rust test.
static void TheLastMarkdownFenceHighlightsAfterAnEdit() {
    constexpr int kFenceCount = 704;
    StrBuilder markdown;
    int tailStart = 0;
    for (int i = 0; i < kFenceCount; i++) {
        markdown.Append(StrL("```rust\n"));
        tailStart = len(markdown);
        markdown.Append(fmt("fn function_%d() {}\n```\n", i));
    }

    App* app = TestAppNew();
    component::Init(app);
    ThemeSet(app, ThemeMode::Dark);
    auto open = [app](Str text, Window** window) {
        auto entity = EntityNew<FoldLineView>(app);
        auto* view = entity.Get(app);
        view->input.kind = InputKind::Editor;
        view->language = StrL("markdown");
        InputSetValue(&view->input, text);
        Window* opened = TestWindowOpen(app, entity, 420, 300);
        TestRunUntilParked(app);
        if (window) *window = opened;
        return &view->input;
    };
    Window* win = nullptr;
    InputState* edited = open(Str(markdown.els, len(markdown)), &win);
    Arena* a = ArenaNew();
    Rgba keyword = SyntaxTokColor(SyntaxTok::Keyword, ThemeMode::Dark, {});
    auto hasKeyword = [keyword](const TextSpan* spans, int count, int start) {
        for (int i = 0; i < count; i++) {
            if (spans[i].lo <= start && spans[i].hi >= start + 2 &&
                RgbaEq(spans[i].color, keyword)) {
                return true;
            }
        }
        return false;
    };

    Selection tail = {tailStart, len(markdown)};
    TextSpan* spans = nullptr;
    int n = edited->highlighter.Styles(tail, nullptr, a, &spans);
    utassert(hasKeyword(spans, n, tail.start));

    InputSetSelectedRange(edited, app, win, 0, 0);
    InputInsert(edited, app, win, StrL("\n"));
    TestDraw(win);
    TestAdvanceClock(app, 200);
    Str afterEdit = InputValue(edited);
    utassert(len(afterEdit) == len(markdown) + 1);
    tail = {tailStart + 1, len(afterEdit)};
    n = edited->highlighter.Styles(tail, nullptr, a, &spans);
    utassert(hasKeyword(spans, n, tail.start));

    InputState* fresh = open(afterEdit, nullptr);
    TextSpan* expected = nullptr;
    int count = fresh->highlighter.Styles(tail, nullptr, a, &expected);
    utassert(n == count);
    for (int i = 0; i < n && i < count; i++) {
        utassert(spans[i].lo == expected[i].lo &&
                 spans[i].hi == expected[i].hi &&
                 RgbaEq(spans[i].color, expected[i].color));
    }
    ArenaDelete(a);
    TestAppFree(app);
}

// highlighter/input_adapter.rs: statements ending with a closer, a suffix
// of code, a trailing comment, the last byte, or an ordinary line break.
static void FoldCandidatesCoverTheirLastLineWhenItCanBeHidden() {
    struct Case {
        const char* language;
        const char* code;
        FoldRange folds[6];
        int count;
    };
    const Case cases[] = {
        // section_fold_keeps_the_next_heading_visible.
        {"markdown",
         "## Test\n\n### Level 3\n\n## Next Week\n\n### Thursday\n",
         {{0, 4}, {2, 4}, {4, 7}},
         3},
        {"markdown",
         "  ## First\n```text\n## fenced\n```\n##not-a-heading\n"
         "## Next\nbody",
         {{0, 5}, {5, 7}},
         2},
        {"sql", "SELECT id\nFROM users\nWHERE id = 1;\n", {{0, 3}, {1, 3}}, 2},
        {"sql", "SELECT 1\nFROM t\nWHERE a = 1", {{0, 3}, {1, 3}}, 2},
        {"sql", "SELECT 1\nFROM t\nWHERE a = 1; SELECT 3\n", {{0, 2}}, 1},
        {"sql",
         "SELECT id\nFROM users\nWHERE id = 1; -- done\n",
         {{0, 3}, {1, 3}},
         2},
        {"sql", "SELECT id\nFROM users;\n", {{0, 2}}, 1},
        {"sql", "SELECT 1;\n", {}, 0},
        {"json", "{\n  \"a\": 1,\n  \"b\": 2\n}", {{0, 3}}, 1},
        {"rust", "fn main() {\n    let x = 1;\n}\n", {{0, 2}}, 1},
        {"rust",
         "fn sample<'a>(s: &'a str) {\n"
         "    let raw = r#\"{ \" }\"#;\n"
         "    /* outer /* inner */ } */\n"
         "}\n",
         {{0, 3}},
         1},
        {"python",
         "if ok:\n    a()\n    b()\nelif alternate:\n    c()\n"
         "else:\n    d()\n    e()\noutside()",
         {{0, 8}, {1, 3}, {3, 5}, {5, 8}, {6, 8}},
         5},
        {"python",
         "@deco(\n    x,\n)\n@second\nasync def f(\n    one,\n    two,\n"
         "):\n    with one:\n        return two\noutside()",
         {{0, 10}, {4, 10}, {8, 10}},
         3},
        {"python",
         "def f():\n    # leading\n    a()\n\n    # indented trailing\n"
         "# dedented trailing\n\noutside()",
         {{0, 5}, {2, 5}},
         2},
        {"python",
         "match value:\n    case 0:\n        zero()\n    case 1:\n"
         "        one()\n        extra()\n    case _:\n        more()\nnext()",
         {{0, 8}, {1, 3}, {3, 6}, {4, 6}, {6, 8}},
         5},
        {"python",
         "def f():\n    \"\"\"from top\nif example:\n    pass\n    \"\"\"\n"
         "    x = (\n        1 + 2\n    )\nnext()",
         {{0, 8}, {1, 8}, {5, 7}},
         3},
        {"python",
         "if x \\\n   and y:\n    a()\n    b()\nelse:\n    c()\n",
         {{0, 6}, {2, 4}, {4, 6}},
         3},
        {"python",
         "if flag: a()\nelse: b()\nfor x in values: print(x)\nelse:\n"
         "    print(\"end\")\n",
         {{0, 2}, {2, 5}, {3, 5}},
         3},
        {"python",
         "try:\n    first()\nexcept ValueError:\n    fail()\nelse:\n"
         "    pass\nfinally:\n    clean()\nnext()",
         {{0, 8}, {2, 4}, {4, 6}, {6, 8}},
         4},
        {"python",
         "def f():\n\tif True:\n\t\tpass\n\tprint(\"end\")\noutside()\n",
         {{0, 4}, {1, 4}},
         2},
        {"python",
         "result = (\n    a or\n    b and\n    c\n)\n",
         {{0, 4}, {1, 4}, {2, 4}},
         3},
        {"python",
         "logger(\n    \"first \"\n    f\"second {amount}\"\n    r\" third\",\n"
         "    other,\n)\n",
         {{0, 5}, {1, 4}},
         2},
        {"python",
         "raise ValueError(\n    \"invalid %s\"\n    % (value,)\n)\n",
         {{0, 3}, {1, 3}},
         2},
        {"python",
         "result = (\n    a **\n    b **\n    c\n)\n",
         {{0, 4}, {1, 4}, {2, 4}},
         3},
        {"python",
         "result = (\n    name is not\n    other and\n    name not in\n    "
         "bag\n)\n",
         {{0, 5}, {1, 5}, {3, 5}},
         3},
        {"python",
         "result = (\n    first,\n    second,\n    third,\n)\n",
         {{0, 4}},
         1},
        {"python",
         "result = first or \\\n    second and \\\n    third\n",
         {{0, 3}, {1, 3}},
         2},
        {"python",
         "result = (\n    -\n    number **\n    3\n)\n",
         {{0, 4}, {1, 4}, {2, 4}},
         3},
        {"python",
         "f(\n    \"before\" if ok\n      else \"after\",\n    \"other\",\n)\n",
         {{0, 4}, {1, 3}},
         2},
        {"python",
         "result = [\n    row\n    for row in data\n    if row is not "
         "None\n]\n",
         {{0, 4}},
         1},
        {"python", "x, y = \\\n    values\n", {{0, 2}}, 1},
        {"python", "from pkg import x, \\\n    y, \\\n    z\n", {{0, 3}}, 1},
        {"python", "x = first or \\\n    second; other()\n", {}, 0},
        {"python",
         "value.update({\n    \"a\": 1,\n    \"b\": 2,\n})\n",
         {{0, 3}},
         1},
        {"python", "(first,\n second) = values\n", {{0, 2}}, 1},
        {"python",
         "vals = (\n    a if b else\n    c if d else\n    e\n)\n",
         {{0, 4}, {1, 4}, {2, 4}},
         3},
    };
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<FoldLineView>(app);
    auto* view = entity.Get(app);
    view->input.kind = InputKind::Editor;
    Window* win = TestWindowOpen(app, entity, 420, 300);
    for (const auto& test : cases) {
        view->language = Str(test.language);
        InputSetValue(&view->input, Str(test.code));
        TestDraw(win);
        TestAdvanceClock(app, 200);
        const auto& actual = view->input.folds.candidates;
        utassert(len(actual) == test.count);
        for (int i = 0; i < len(actual) && i < test.count; i++) {
            utassert(actual[i].startLine == test.folds[i].startLine &&
                     actual[i].endLine == test.folds[i].endLine);
        }
    }
    TestAppFree(app);
}

// input/input.rs: compare incremental editing with a fresh installation of
// the same document. The scanner recomputes the whole candidate list.
static void FoldCandidatesSurviveEditsBesideANode() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<FoldLineView>(app);
    auto* view = entity.Get(app);
    InputState* input = &view->input;
    input->kind = InputKind::Editor;
    view->language = StrL("sql");
    Window* win = TestWindowOpen(app, entity, 420, 300);
    auto checkAgainstReload = [&](int expected = -1) {
        Vec<FoldRange> edited;
        for (const auto& candidate : input->folds.candidates) {
            VecAppend(edited, candidate);
        }
        Str copy = StrDup(InputValue(input));
        InputSetValue(input, Str{});
        InputSetValue(input, copy);
        StrFree(copy);
        TestDraw(win);
        const auto& fresh = input->folds.candidates;
        utassert(len(fresh) > 0 && len(fresh) == len(edited));
        if (expected >= 0) utassert(len(fresh) == expected);
        for (int i = 0; i < len(fresh) && i < len(edited); i++) {
            utassert(fresh[i].startLine == edited[i].startLine &&
                     fresh[i].endLine == edited[i].endLine);
        }
        VecReset(edited);
    };

    Str typed =
        StrL("SELECT id, name\nFROM (\n  SELECT 1\n) t\nWHERE id > 0;\n");
    for (int i = 0; i < len(typed); i++) {
        InputInsert(input, app, win, Str(typed.s + i, 1));
        TestDraw(win);
    }
    checkAgainstReload();

    Str sql = StrL("SELECT id\nFROM t\nWHERE id = 1;\nSELECT 2;\n");
    InputSetValue(input, sql);
    TestDraw(win);
    int nextStatement = StrFind(sql, StrL("SELECT 2"));
    InputSetSelectedRange(input, app, win, nextStatement, nextStatement);
    InputInsert(input, app, win, StrL(" "));
    TestDraw(win);
    checkAgainstReload();

    view->language = StrL("rust");
    Str rust = StrL("fn a() {\n    1;\n}\n\n\nfn b() {\n    2;\n}\n");
    int fnB = StrFind(rust, StrL("fn b"));
    int afterA = StrFind(rust, StrL("}")) + 1;
    int afterB = len(rust) - 1;
    auto edit = [&](const Selection* ranges, const Str* insertions, int n) {
        InputSetValue(input, rust);
        TestDraw(win);
        utassert(
            InputReplaceTextInRanges(input, app, win, ranges, insertions, n));
        TestDraw(win);
        checkAgainstReload(2);
    };
    const Selection beforeB = {fnB, fnB};
    const Str comment = StrL("// b\n");
    edit(&beforeB, &comment, 1);
    const Selection blankLines = {afterA, fnB - 1};
    const Str deletion = {};
    edit(&blankLines, &deletion, 1);
    const Selection afterBraces[] = {{afterA, afterA}, {afterB, afterB}};
    const Str spaces[] = {StrL(" "), StrL(" ")};
    edit(afterBraces, spaces, 2);
    TestAppFree(app);
}

void TestSyntax() {
    TestSuite("Syntax");
    TestSyntaxLangFor();
    TestSyntaxCpp();
    TsxComponentTagsAreTypes();
    ShippedLanguagesHighlightCommentsAndStrings();
    TestSyntaxRust();
    TestRustLiteralAndCommentBoundaries();
    TestSyntaxPython();
    TestSyntaxJson();
    TestSyntaxMarkup();
    TestSyntaxMarkdown();
    TheLastMarkdownFenceHighlightsAfterAnEdit();
    TestSyntaxShellAndSql();
    TestSyntaxUnterminated();
    TestSyntaxUnknownLang();
    TestSyntaxColors();
    TheLexDebounceIsOneTimer();
    RapidLargeEditsPublishTheSettledSnapshot();
    ASmallFileKeepsItsHighlightsAcrossTheBatchCutoff();
    ALargeBatchOverTheSizeCapRecoversItsFoldsWithoutADebounce();
    EditorFirstParseUsesTheFirstFrameBudget();
    CppHighlightsCShapedConstructs();
    RetainedViewportRunsResolveAgainstEachCurrentPalette();
    FoldCandidatesCoverTheirLastLineWhenItCanBeHidden();
    FoldCandidatesSurviveEditsBesideANode();
}
