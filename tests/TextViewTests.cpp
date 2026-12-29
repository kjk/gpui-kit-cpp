/* Ports of the parse tests in crates/ui/src/text — format/markdown.rs and
   format/html.rs both end at a BlockNode tree, and these check the MdNode
   tree ui/text.cpp and ui/html.cpp build in its place. */

#include "Test.h"

// state.rs MAX_SYNC_FULL_REPLACE_BYTES.
static const int kMaxSyncFullReplaceBytes = 4 * 1024;

// run_until_parked for a fixture with no test platform: every parse in
// flight lands, and whatever it posted back runs.
static void RhPark() {
    for (int round = 0; round < 64; round++) {
        if (ExecPending() > 0) {
            ExecWaitIdle(10000);
        }
        if (ExecDrain() == 0 && ExecPending() == 0 && ExecQueued() == 0) {
            return;
        }
    }
}

using namespace gpui::component;

// The n-th child of `n`, or null.
static MdNode* Child(MdNode* n, int ix) {
    if (!n) {
        return nullptr;
    }
    for (MdNode* c = n->first; c; c = c->next) {
        if (ix-- == 0) {
            return c;
        }
    }
    return nullptr;
}

static int Children(MdNode* n) {
    int count = 0;
    for (MdNode* c = n ? n->first : nullptr; c; c = c->next) {
        count++;
    }
    return count;
}

// Every run of a node concatenated, which is the text it shows.
static Str NodeText(Arena* a, const MdNode* n) {
    int total = 0;
    for (MdRun* r = n ? n->runFirst : nullptr; r; r = r->next) {
        total += len(r->text);
    }
    char* buf = (char*)Alloc(a, total + 1);
    int at = 0;
    for (MdRun* r = n ? n->runFirst : nullptr; r; r = r->next) {
        memcpy(buf + at, r->text.s, (size_t)len(r->text));
        at += len(r->text);
    }
    buf[at] = 0;
    return Str(buf, at);
}

static bool TextIs(Arena* a, MdNode* n, const char* want) {
    Str got = NodeText(a, n);
    return base::StrEq(got, want);
}

// The marks on the run covering `needle`, or 0xff when no run holds it.
static uint8_t MarksOf(MdNode* n, const char* needle) {
    int needleLen = (int)strlen(needle);
    for (MdRun* r = n ? n->runFirst : nullptr; r; r = r->next) {
        for (int i = 0; i + needleLen <= len(r->text); i++) {
            if (StrEq(Str(r->text.s + i, needleLen), Str(needle, needleLen))) {
                return r->marks;
            }
        }
    }
    return 0xff;
}

static Str HrefOf(MdNode* n, const char* needle) {
    int needleLen = (int)strlen(needle);
    for (MdRun* r = n ? n->runFirst : nullptr; r; r = r->next) {
        for (int i = 0; i + needleLen <= len(r->text); i++) {
            if (StrEq(Str(r->text.s + i, needleLen), Str(needle, needleLen))) {
                return r->href;
            }
        }
    }
    return {};
}

// ─── markdown ─────────────────────────────────────────────────────────────

static void TestMarkdownBlocks(Arena* a) {
    MdNode* doc = MdParse(a, StrL("# Title\n\nSome *text*.\n\n- one\n- two\n"));
    utassert(Children(doc) == 3);
    MdNode* h = Child(doc, 0);
    utassert(h->kind == MdKind::Heading);
    utassert(h->level == 1);
    utassert(TextIs(a, h, "Title"));
    MdNode* p = Child(doc, 1);
    utassert(p->kind == MdKind::Paragraph);
    utassert(MarksOf(p, "text") == MdItalic);
    MdNode* list = Child(doc, 2);
    utassert(list->kind == MdKind::List);
    utassert(!list->ordered);
    utassert(Children(list) == 2);
    // An item holds blocks: mdast gives even a tight list item a paragraph
    // of its own.
    utassert(TextIs(a, Child(Child(list, 1), 0), "two"));
}

#if GPUI_MARKDOWN_FULL

// format/markdown.rs parser_panic_falls_back_to_plain_text.
static void InvalidParserEventsKeepAllSourceText(Arena* a) {
    const char* source = "a\n===\n---\nb\n===";
    MdNode* doc = MdParse(a, Str(source));
    utassert(Children(doc) == 1);
    MdNode* paragraph = Child(doc, 0);
    utassert(paragraph && paragraph->kind == MdKind::Paragraph);
    utassert(TextIs(a, paragraph, source));
}

// GFM task list items: mdast reports the `[x]` as the item's `checked` and
// takes the marker off the text, which is what markdown.rs carries onto the
// BlockNode.
static void TestMarkdownTaskList(Arena* a) {
    MdNode* doc = MdParse(a, StrL("- [x] done\n- [ ] todo\n- plain\n"));
    MdNode* list = Child(doc, 0);
    utassert(list->kind == MdKind::List);
    MdNode* done = Child(list, 0);
    utassert(done->hasCheck && done->checked);
    utassert(TextIs(a, Child(done, 0), "done"));
    MdNode* todo = Child(list, 1);
    utassert(todo->hasCheck && !todo->checked);
    utassert(TextIs(a, Child(todo, 0), "todo"));
    // An item with no checkbox carries neither half of the Option.
    MdNode* plain = Child(list, 2);
    utassert(!plain->hasCheck && !plain->checked);
}

// The delimiter row's colons, which node.rs render_wrap_table aligns each
// column by. mdast reports them once per column, as `Table::align`.
static void TestMarkdownTableAlign(Arena* a) {
    MdNode* doc = MdParse(a, StrL("| a | b | c |\n"
                                  "|:--|:-:|--:|\n"
                                  "| 1 | 2 | 3 |\n"));
    MdNode* table = Child(doc, 0);
    utassert(table->kind == MdKind::Table);
    MdNode* head = Child(table, 0);
    utassert(head->head);
    utassert(Child(head, 0)->align == MdAlignLeft);
    utassert(Child(head, 1)->align == MdAlignCenter);
    utassert(Child(head, 2)->align == MdAlignRight);
    MdNode* body = Child(table, 1);
    utassert(!body->head);
    utassert(Child(body, 2)->align == MdAlignRight);
}

// format/markdown.rs table_rows_keep_missing_cells_implicit. A short body
// row stays short, a long one loses the cells past the delimiter, and an
// explicit empty cell stays in place.
static void TestMarkdownTableColumnCount(Arena* a) {
    MdNode* doc = MdParse(a, StrL("| A | B | C |\n"
                                  "| --- | --- | --- |\n"
                                  "| one |\n"
                                  "| two | three | four | ignored |\n"
                                  "| five | | six |\n"));
    MdNode* table = Child(doc, 0);
    utassert(table && table->kind == MdKind::Table);
    utassert(Children(table) == 4);
    utassert(Children(Child(table, 0)) == 3);
    utassert(Children(Child(table, 1)) == 1);
    utassert(Children(Child(table, 2)) == 3);
    utassert(Children(Child(table, 3)) == 3);
    utassert(TextIs(a, Child(Child(table, 1), 0), "one"));
    utassert(TextIs(a, Child(Child(table, 2), 2), "four"));
    utassert(TextIs(a, Child(Child(table, 3), 1), ""));
    utassert(TextIs(a, Child(Child(table, 3), 2), "six"));
}

// format/markdown.rs sparse_table_cell_count_tracks_source_cells. A wide
// header and one-cell body rows keep one cell per source cell.
static void TestMarkdownSparseTableCellCount(Arena* a) {
    const int cases[][2] = {{32, 64}, {64, 128}};
    for (int n = 0; n < 2; n++) {
        int columns = cases[n][0];
        int rows = cases[n][1];
        StrBuilder source;
        for (int i = 0; i < columns; i++) source.Append(StrL("|h"));
        source.Append(StrL("|\n"));
        for (int i = 0; i < columns; i++) source.Append(StrL("|---"));
        source.Append(StrL("|\n"));
        for (int i = 0; i < rows; i++) source.Append(StrL("|x|\n"));
        Str text = source.TakeStr();
        MdNode* doc = MdParse(a, text);
        StrFree(text);
        MdNode* table = Child(doc, 0);
        utassert(table && table->kind == MdKind::Table);
        utassert(Children(table) == rows + 1);
        utassert(Children(Child(table, 0)) == columns);
        int cells = Children(Child(table, 0));
        bool bodyIsOne = true;
        for (MdNode* row = Child(table, 0)->next; row; row = row->next) {
            bodyIsOne = bodyIsOne && Children(row) == 1;
            cells += Children(row);
        }
        utassert(bodyIsOne);
        utassert(cells == columns + rows);
    }
}

// Inline HTML inside a paragraph: the parser hands the tags over as mdast
// Html nodes and text.cpp turns them into the marks html5ever would have
// produced.
static void TestMarkdownInlineHtml(Arena* a) {
    MdNode* doc = MdParse(
        a, StrL("Plain <b>bold</b> and <a href=\"http://x/\">link</a>.\n"));
    MdNode* p = Child(doc, 0);
    utassert(p->kind == MdKind::Paragraph);
    utassert(MarksOf(p, "Plain") == 0);
    utassert(MarksOf(p, "bold") == MdBold);
    utassert(MarksOf(p, "link") == MdLink);
    utassert(base::StrEq(HrefOf(p, "link"), StrL("http://x/")));
    // The mark ends with the tag: what follows is unmarked again.
    utassert(MarksOf(p, "and") == 0);
}

// A raw HTML block is parsed rather than dropped — Rust hands the same node
// to format::html from markdown_ext.rs.
static void TestMarkdownHtmlBlock(Arena* a) {
    MdNode* doc = MdParse(a, StrL("Before\n\n<div>\n  <p>Inside</p>\n"
                                  "</div>\n\nAfter\n"));
    utassert(Children(doc) == 3);
    utassert(TextIs(a, Child(doc, 0), "Before"));
    MdNode* html = Child(doc, 1);
    utassert(html->kind == MdKind::Html);
    utassert(html->runFirst == nullptr);
    MdNode* div = Child(html, 0);
    utassert(div->kind == MdKind::Group);
    utassert(TextIs(a, Child(div, 0), "Inside"));
    utassert(TextIs(a, Child(doc, 2), "After"));
}

#endif // GPUI_MARKDOWN_FULL

// ─── html ─────────────────────────────────────────────────────────────────

static void TestHtmlBlocks(Arena* a) {
    MdNode* doc = HtmlParse(a, StrL("<html><head><title>t</title></head>"
                                    "<body><h2>Head</h2><p>Body text</p>"
                                    "<script>if (a < b) {}</script>"
                                    "</body></html>"));
    MdNode* body = Child(Child(doc, 0), 0);
    utassert(body->kind == MdKind::Group);
    MdNode* h = Child(body, 0);
    utassert(h->kind == MdKind::Heading);
    utassert(h->level == 2);
    utassert(TextIs(a, h, "Head"));
    MdNode* p = Child(body, 1);
    utassert(TextIs(a, p, "Body text"));
    // <head>, <title>, <script> and <style> take their content with them.
    utassert(Children(body) == 2);
}

static void TestHtmlInlineMarks(Arena* a) {
    MdNode* doc =
        HtmlParse(a, StrL("<p>a <b>b</b> <i>i</i> <code>c</code> <s>s</s> "
                          "<mark>m</mark> <a href='/go'>go</a></p>"));
    MdNode* p = Child(doc, 0);
    utassert(p->kind == MdKind::Paragraph);
    utassert(MarksOf(p, "b") == MdBold);
    utassert(MarksOf(p, "i") == MdItalic);
    utassert(MarksOf(p, "c") == MdCode);
    utassert(MarksOf(p, "s") == MdDel);
    utassert(MarksOf(p, "m") == MdHighlight);
    utassert(MarksOf(p, "go") == MdLink);
    utassert(base::StrEq(HrefOf(p, "go"), StrL("/go")));
}

// Nested marks: html.rs merges the child's marks with the parent's, so the
// inner text carries both.
static void TestHtmlNestedMarks(Arena* a) {
    MdNode* doc = HtmlParse(a, StrL("<p><b>bold <i>both</i></b></p>"));
    MdNode* p = Child(doc, 0);
    utassert(MarksOf(p, "bold") == MdBold);
    utassert(MarksOf(p, "both") == (MdBold | MdItalic));
}

// Whitespace between block elements is layout, not content; inside a
// paragraph a run of it collapses to one space.
static void TestParagraphHighlightRuns(Arena* a) {
    // text/node.rs, paragraph_highlights_preserve_overlaps_and_utf8_boundaries
    // and paragraph_highlight_builders_merge_each_mark_once. The HTML and
    // Markdown projectors emit disjoint MdRuns with the marks already combined.
    Str segment = StrL(
        "<b>a<i>\xE4\xBD\xA0<code>\xF0\x9F\x99\x82</code></i></b>"
        "<a href='https://example.com'><b>\xE5\x85\x83</b>b</a>");
    const Str texts[] = {StrL("a"), StrL("\xE4\xBD\xA0"),
                         StrL("\xF0\x9F\x99\x82"), StrL("\xE5\x85\x83"),
                         StrL("b")};
    const int marks[] = {MdBold, MdBold | MdItalic, MdBold | MdItalic | MdCode,
                         MdLink | MdBold, MdLink};
    const int ends[] = {1, 4, 8, 11, 12};
    for (int count : {1, 64, 128}) {
        StrBuilder source(a);
        source.Append(StrL("<p>"));
        for (int i = 0; i < count; i++) {
            source.Append(segment);
        }
        source.Append(StrL("</p>"));
        const MdNode* paragraph = Child(HtmlParse(a, source.TakeStr()), 0);
        utassert(paragraph && paragraph->kind == MdKind::Paragraph);
        const MdRun* run = paragraph ? paragraph->runFirst : nullptr;
        const MdRun* last = nullptr;
        for (int i = 0; i < count; i++) {
            int offset = 0;
            for (int j = 0; j < 5; j++) {
                utassert(run && StrEq(run->text, texts[j]));
                if (!run) {
                    break;
                }
                offset += len(run->text);
                utassert(offset == ends[j] && run->marks == marks[j]);
                if (marks[j] & MdLink) {
                    utassert(StrEq(run->href, StrL("https://example.com")));
                }
                last = run;
                run = run->next;
            }
        }
        utassert(!run && paragraph && paragraph->runLast == last);
    }
}

static void TestHtmlWhitespace(Arena* a) {
    MdNode* doc = HtmlParse(a, StrL("<div>\n   <p>one\n   two</p>\n</div>"));
    MdNode* div = Child(doc, 0);
    utassert(Children(div) == 1);
    utassert(TextIs(a, Child(div, 0), "one two"));
}

static void TestHtmlEntities(Arena* a) {
    MdNode* doc = HtmlParse(a, StrL("<p>a &amp; b &lt;c&gt; &#65; &nope;</p>"));
    utassert(TextIs(a, Child(doc, 0), "a & b <c> A &nope;"));

    // The longest HTML5 entity name is well beyond the former twelve-byte
    // lexer window.
    MdNode* longName =
        HtmlParse(a, StrL("<p>&CounterClockwiseContourIntegral;</p>"));
    utassert(TextIs(a, Child(longName, 0), "\xE2\x88\xB3"));
}

static void TestHtmlNestingHasNoPortLimit(Arena* a) {
    StrBuilder source;
    for (int i = 0; i < 100; i++) {
        source.Append(StrL("<div>"));
    }
    source.Append(StrL("<p>deep</p>"));
    for (int i = 0; i < 100; i++) {
        source.Append(StrL("</div>"));
    }
    Str html = source.TakeStr();
    MdNode* node = HtmlParse(a, html);
    for (int i = 0; i < 100; i++) {
        node = Child(node, 0);
        utassert(node && node->kind == MdKind::Group);
    }
    utassert(TextIs(a, Child(node, 0), "deep"));
    StrFree(html);
}

static bool PrefixIs(Arena* a, uint32_t ix, uint32_t start, bool ordered,
                     int depth, const char* want) {
    return base::StrEq(ListItemPrefix(a, ix, start, ordered, depth), Str(want));
}

// text/utils.rs: test_alphabetic_list_item_prefix. Past Z the marker
// continues AA, AB, … Depth 1 is uppercase; every deeper depth is lowercase.
// `None` is start 1 here. `usize::MAX as u32` is u32::MAX, then saturates.
static void TestAlphabeticListItemPrefix(Arena* a) {
    struct Pair {
        uint32_t ordinal;
        const char* label;
    };
    Pair pairs[] = {
        {1, "A"},    {26, "Z"},    {27, "AA"},
        {28, "AB"},  {52, "AZ"},   {53, "BA"},
        {702, "ZZ"}, {703, "AAA"}, {0xffffffffu, "MWLQKWU"},
    };
    for (int i = 0; i < 9; i++) {
        uint32_t ordinal = pairs[i].ordinal;
        const char* label = pairs[i].label;
        char lower[8];
        int n = 0;
        for (; label[n] && n < 7; n++) {
            lower[n] = (char)(label[n] - 'A' + 'a');
        }
        lower[n] = 0;
        Str upperWant = fmt("%s. ", Str(label));
        Str lowerWant = fmt("%s. ", Str(lower));
        for (int depth = 1; depth <= 3; depth++) {
            Str want = depth == 1 ? upperWant : lowerWant;
            utassert(
                base::StrEq(ListItemPrefix(a, 0, ordinal, true, depth), want));
            utassert(base::StrEq(ListItemPrefix(a, ordinal - 1, 1, true, depth),
                                 want));
        }
    }
    utassert(PrefixIs(a, 1, 26, true, 1, "AA. "));
    utassert(PrefixIs(a, 1, 26, true, 2, "aa. "));
    utassert(PrefixIs(a, 0xffffffffu, 1, true, 1, "MWLQKWU. "));
    utassert(PrefixIs(a, 26, 1, true, 0, "27. "));
    utassert(PrefixIs(a, 27, 0, true, 1, "27. "));
}

// text/utils.rs: test_list_item_prefix. A start of 1 is Rust's Some(1) and
// what an unordered list's None comes to here.
static void TestListItemPrefix(Arena* a) {
    utassert(PrefixIs(a, 0, 1, true, 0, "1. "));
    utassert(PrefixIs(a, 1, 1, true, 0, "2. "));
    utassert(PrefixIs(a, 2, 1, true, 0, "3. "));
    utassert(PrefixIs(a, 10, 1, true, 0, "11. "));
    utassert(PrefixIs(a, 0, 3, true, 0, "3. "));
    utassert(PrefixIs(a, 1, 3, true, 0, "4. "));
    utassert(PrefixIs(a, 0, 1, true, 1, "A. "));
    utassert(PrefixIs(a, 1, 1, true, 1, "B. "));
    utassert(PrefixIs(a, 0, 4, true, 1, "D. "));
    utassert(PrefixIs(a, 1, 4, true, 1, "E. "));
    utassert(PrefixIs(a, 0, 1, true, 2, "a. "));
    utassert(PrefixIs(a, 1, 1, true, 2, "b. "));
    utassert(PrefixIs(a, 6, 1, true, 2, "g. "));
    utassert(PrefixIs(a, 0, 0, true, 1, "0. "));
    utassert(PrefixIs(a, 1, 0, true, 1, "1. "));
    utassert(PrefixIs(a, 0, 1, false, 0, "\xE2\x80\xA2 "));
    utassert(PrefixIs(a, 0, 1, false, 1, "\xE2\x97\xA6 "));
    utassert(PrefixIs(a, 0, 1, false, 2, "\xE2\x96\xAA "));
    utassert(PrefixIs(a, 0, 1, false, 3, "\xE2\x80\xA3 "));
    utassert(PrefixIs(a, 0, 1, false, 4, "\xE2\x81\x83 "));
}

// text_view.rs: ordered_markdown_list_start_reaches_layout_marker, from the
// parsed start to the marker an item is drawn with (the list's depth is the
// one Blocks hands ListItemPrefix). state.rs:
// streamed_ordered_list_continuation_preserves_start — an append reparses
// the whole text here, so the continued list keeps its start. node.rs:
// ordered_list_selected_source_preserves_start — the Source marker is the
// ordinal whatever the depth.
static void TestOrderedListStarts(Arena* a) {
    MdNode* one = Child(MdParse(a, StrL("1. one\n2. two")), 0);
    utassert(one->ordered && one->start == 1);
    utassert(PrefixIs(a, 1, one->start, true, 0, "2. "));
    MdNode* html =
        Child(HtmlParse(a, StrL("<ol><li>one</li><li>two</li></ol>")), 0);
    utassert(html->ordered && html->start == 1);

    MdNode* three = Child(MdParse(a, StrL("3. hello\n4. world")), 0);
    utassert(three->start == 3 && Children(three) == 2);
    utassert(PrefixIs(a, 0, three->start, true, 0, "3. "));
    utassert(PrefixIs(a, 1, three->start, true, 0, "4. "));

    MdNode* outer =
        Child(MdParse(a, StrL("1. outer\n\n   4. nested\n   5. again")), 0);
    MdNode* nested = Child(Child(outer, 0), 1);
    utassert(nested && nested->kind == MdKind::List && nested->start == 4);
    utassert(PrefixIs(a, 0, nested->start, true, 1, "D. "));
    utassert(PrefixIs(a, 1, nested->start, true, 1, "E. "));
    utassert(OrderedListOrdinal((uint32_t)nested->start, 1) == 5);

    MdNode* zero = Child(
        Child(Child(MdParse(a, StrL("1. outer\n\n   0. zero")), 0), 0), 1);
    utassert(zero && zero->start == 0);
    utassert(PrefixIs(a, 0, zero->start, true, 1, "0. "));

    MdNode* streamed = Child(MdParse(a, StrL("3. three\n4. four")), 0);
    utassert(streamed->start == 3 && Children(streamed) == 2);
}

static void TestHtmlList(Arena* a) {
    MdNode* doc =
        HtmlParse(a, StrL("<ol start=\"3\"><li>one</li><li>two</li></ol>"));
    MdNode* list = Child(doc, 0);
    utassert(list->kind == MdKind::List);
    utassert(list->ordered);
    utassert(list->start == 3);
    utassert(Children(list) == 2);
    utassert(TextIs(a, Child(list, 0), "one"));
}

// <pre> keeps its text as typed, and the <code class> inside it names the
// language the way a fenced block's info string does.
static void TestHtmlPre(Arena* a) {
    MdNode* doc =
        HtmlParse(a, StrL("<pre><code class=\"language-cpp\">int a;\n  int b;\n"
                          "</code></pre>"));
    MdNode* code = Child(doc, 0);
    utassert(code->kind == MdKind::Code);
    utassert(base::StrEq(code->lang, StrL("cpp")));
    utassert(TextIs(a, code, "int a;\n  int b;"));
}

// html.rs test_pre_is_a_code_block and test_pre_lang.
static void HtmlPreIsAStandaloneCodeBlock(Arena* a) {
    MdNode* doc = HtmlParse(a, StrL("one<pre>\na  1\nbb 2\n</pre>three"));
    utassert(Children(doc) == 3);
    utassert(TextIs(a, Child(doc, 0), "one"));
    MdNode* block = Child(doc, 1);
    utassert(block && block->kind == MdKind::Code &&
             TextIs(a, block, "a  1\nbb 2") && !block->lang.s);
    utassert(TextIs(a, Child(doc, 2), "three"));
    MdNode* raw = Child(MdParse(a, StrL("<pre>\na  1\nbb 2\n</pre>\n")), 0);
    utassert(raw && raw->kind == MdKind::Html);
    block = Child(raw, 0);
    utassert(block && block->kind == MdKind::Code &&
             TextIs(a, block, "a  1\nbb 2"));
    utassert(Children(HtmlParse(a, StrL("<pre>\n</pre>"))) == 0);
    utassert(TextIs(a, Child(HtmlParse(a, StrL("one<pre></pre>three")), 0),
                    "onethree"));

    struct Example {
        const char* html;
        const char* lang;
    };
    const Example cases[] = {
        {"<pre><code class='language-rust'>x</code></pre>", "rust"},
        {"<pre><code class='hljs lang-js'>x</code></pre>", "js"},
        {"<pre><code class='hljs lang-js'>x</code></pre>", "js"},
        {"<pre class='language-py'><code>x</code></pre>", "py"},
        {"<pre class='language-py'>\n<code "
         "class='language-rust'>x</code></pre>",
         "rust"},
        {"<pre><code class='language- hljs lang-js'>x</code></pre>", "js"},
        {"<pre><code class='language-'>x</code></pre>", nullptr},
        {"<pre><code class='rust'>x</code></pre>", nullptr},
    };
    for (const Example& test : cases) {
        MdNode* pre = Child(HtmlParse(a, Str(test.html)), 0);
        utassert(pre && pre->kind == MdKind::Code);
        utassert(pre &&
                 (test.lang ? StrEq(pre->lang, test.lang) : !pre->lang.s));
    }
}

// html.rs test_pre_text_stays_text. Escaped markup inside pre is text, and
// the parser drops only the line feed right after the tag.
static void TestPreTextStaysText(Arena* a) {
    const char* html[] = {
        "<pre>&lt;b&gt;bold&lt;/b&gt; &amp;amp;</pre>",
        "<pre>  one\n\n\ttwo  </pre>",
        "<pre>\none</pre>",
        "<pre>\n\none</pre>",
        "<pre><!-- note -->\none</pre>",
    };
    const char* text[] = {
        "<b>bold</b> &amp;", "  one\n\n\ttwo  ", "one", "\none", "\none",
    };
    for (int i = 0; i < 5; i++) {
        MdNode* doc = HtmlParse(a, Str(html[i]));
        MdNode* block = Child(doc, 0);
        utassert(block != nullptr);
        utassert(TextIs(a, block, text[i]));
    }
}

// html.rs test_pre_keeps_whitespace_in_nested_elements. Text under pre
// keeps its spaces one level down, and a line feed after <code> stays.
static void TestPreKeepsWhitespaceInNestedElements(Arena* a) {
    const char* html[] = {
        "<pre><code>fn main() {\n    one();\n}</code></pre>",
        "<pre><code><b>one</b>  <i>two\n\tthree</i></code></pre>",
        "<pre><code>\none</code></pre>",
        "<pre><code>&lt;b&gt; &amp;amp;</code></pre>",
        "<p><code>one\n   two</code></p>",
    };
    const char* text[] = {
        "fn main() {\n    one();\n}",
        "one  two\n\tthree",
        "\none",
        "<b> &amp;",
        "one two",
    };
    for (int i = 0; i < 5; i++) {
        MdNode* doc = HtmlParse(a, Str(html[i]));
        MdNode* block = Child(doc, 0);
        utassert(block != nullptr);
        utassert(TextIs(a, block, text[i]));
    }
}

static void TestHtmlTable(Arena* a) {
    MdNode* doc = HtmlParse(
        a, StrL("<table><thead><tr><th>h</th></tr></thead>"
                "<tbody><tr><td align=\"center\">c</td>"
                "<td style=\"text-align: right\">r</td></tr></tbody></table>"));
    MdNode* table = Child(doc, 0);
    utassert(table->kind == MdKind::Table);
    utassert(Children(table) == 2);
    MdNode* head = Child(table, 0);
    utassert(head->head);
    MdNode* row = Child(table, 1);
    utassert(!row->head);
    utassert(Child(row, 0)->align == MdAlignCenter);
    utassert(Child(row, 1)->align == MdAlignRight);
    MdNode* middle = HtmlParse(a, StrL("<table><tr><td align=\"middle\">m</td>"
                                       "</tr></table>"));
    utassert(Child(Child(Child(middle, 0), 0), 0)->align == MdAlignCenter);
}

// An <img> has no loader behind it, so it contributes its alt text — the same
// place a markdown ![alt](url) lands.
static void TestHtmlImageAlt(Arena* a) {
    MdNode* doc = HtmlParse(a, StrL("<p>see <img src=\"a.png\" alt=\"a cat\">"
                                    " here</p>"));
    utassert(TextIs(a, Child(doc, 0), "see a cat here"));
}

// A tag left open is closed by its ancestor, and a stray close tag that
// matches nothing is ignored.
static void TestHtmlUnbalanced(Arena* a) {
    MdNode* doc = HtmlParse(a, StrL("<div><p>one<b>two</div></i><p>three</p>"));
    MdNode* div = Child(doc, 0);
    utassert(div->kind == MdKind::Group);
    utassert(TextIs(a, Child(div, 0), "onetwo"));
    utassert(TextIs(a, Child(doc, 1), "three"));
}

static void TestHtmlComments(Arena* a) {
    MdNode* doc =
        HtmlParse(a, StrL("<!doctype html><!-- <p>hidden</p> --><p>shown</p>"));
    utassert(Children(doc) == 1);
    utassert(TextIs(a, Child(doc, 0), "shown"));
}

// The node whose runs hold the text of one HTML text block. A list item and
// a table cell keep theirs on the item and the cell.
static MdNode* HtmlTextBlock(MdNode* doc) {
    MdNode* node = Child(doc, 0);
    if (node && node->kind == MdKind::List) node = Child(node, 0);
    if (node && node->kind == MdKind::Table) {
        node = Child(Child(node, 0), 0);
    }
    return node;
}

// html.rs test_br_breaks_the_line_where_it_stands. A <br> is a newline where
// it stands. One that ends a block adds no line, and a break on its own stays.
static void TestHtmlBreak(Arena* a) {
    utassert(TextIs(a, Child(HtmlParse(a, StrL("<p>one<br>two</p>")), 0),
                    "one\ntwo"));
    utassert(TextIs(a, Child(HtmlParse(a, StrL("one<br>two<br><br>three")), 0),
                    "one\ntwo\n\nthree"));
    utassert(TextIs(a, Child(HtmlParse(a, StrL("<b>one<br>two</b>")), 0),
                    "one\ntwo"));
    utassert(TextIs(a, Child(HtmlParse(a, StrL("<p>one <br> two</p>")), 0),
                    "one\ntwo"));
    utassert(TextIs(a, Child(HtmlParse(a, StrL("<p>one<br></p>")), 0), "one"));
    utassert(
        TextIs(a, Child(HtmlParse(a, StrL("<p>one<br><br></p>")), 0), "one\n"));
    utassert(TextIs(a, Child(HtmlParse(a, StrL("<br>")), 0), "\n"));
}

struct AlignedBlockText {
    const char* text;
    uint8_t align;
    int indentation = 0;
};

static void ExpectAlignedBlocks(Arena* a, const MdNode* doc,
                                const AlignedBlockText* expected, int count) {
    int index = 0;
    auto visit = [&](auto& visit, const MdNode* node, uint8_t inherited,
                     int indentation) -> void {
        uint8_t align = node->align ? node->align : inherited;
        indentation += node->indent;
        if (node->kind == MdKind::Paragraph || node->kind == MdKind::Heading) {
            Str content = StrTrim(NodeText(a, node));
            if (!len(content)) return;
            utassert(index < count);
            if (index < count) {
                utassert(StrEq(content, expected[index].text));
                utassert(align == expected[index].align);
                utassert(indentation == expected[index].indentation);
            }
            index++;
            return;
        }
        for (const MdNode* child = node->first; child; child = child->next) {
            visit(visit, child, align, indentation);
        }
    };
    utassert(doc);
    if (doc) visit(visit, doc, MdAlignDefault, 0);
    utassert(index == count);
}

// html.rs test_block_align_attribute.
static void TestHtmlBlockAlign(Arena* a) {
    const AlignedBlockText expected[] = {
        {"Logo", MdAlignCenter},    {"Title", MdAlignCenter},
        {"Body", MdAlignDefault},   {"One", MdAlignRight},
        {"Two", MdAlignRight},      {"Logo", MdAlignCenter},
        {"Before", MdAlignDefault}, {"Inside", MdAlignCenter},
        {"Text", MdAlignDefault},   {"Left", MdAlignLeft},
    };
    MdNode* doc =
        HtmlParse(a, StrL("<p align=\"center\">Logo</p>"
                          "<h1 align=\"center\">Title</h1><p>Body</p>"
                          "<div align=\" RIGHT \"><p>One</p><p>Two</p></div>"
                          "<p align=\"middle\">Logo</p>"
                          "Before<p align=\"center\">Inside</p>"
                          "<p align=\"justify\">Text</p>"
                          "<p align=\"left\">Left</p>"));
    ExpectAlignedBlocks(a, doc, expected, (int)dimof(expected));
}

// html.rs and markdown.rs superscript, subscript, nesting and bold cases.
static void TestScriptMarks(Arena* a, bool markdown) {
    struct Case {
        const char* text;
        const char* marked;
        TextScript script;
        bool bold = false;
    };
    const Case cases[] = {
        {"mc<sup>2</sup>", "2", TextScript::Super},
        {"H<sub>2</sub>O", "2", TextScript::Sub},
        {"x<sup><sub>2</sub></sup>", "2", TextScript::Sub},
        {markdown ? "**mc<sup>2</sup>**" : "<strong>mc<sup>2</sup></strong>",
         "2", TextScript::Super, true},
    };
    for (const Case& test : cases) {
        MdNode* doc = markdown ? MdParse(a, Str(test.text))
                               : HtmlParse(a, Str(test.text));
        MdNode* paragraph = Child(doc, 0);
        const MdRun* script = nullptr;
        for (const MdRun* run = paragraph ? paragraph->runFirst : nullptr; run;
             run = run->next) {
            if (StrEq(run->text, test.marked))
                script = run;
            else
                utassert(run->script == TextScript::None);
        }
        utassert(script && script->script == test.script);
        utassert(script && ((script->marks & MdBold) != 0) == test.bold);
    }

    TextMark super;
    TextMark sub;
    super.Superscript().Bold();
    sub.Subscript();
    sub.Merge(super);
    utassert(sub.script == TextScript::Sub && sub.bold);
    TextMark plain;
    plain.Merge(sub);
    utassert(plain.script == TextScript::Sub);

    // node.rs paragraph_to_markdown_emits_sup_and_sub_tags and _link.
    MdNode* doc = HtmlParse(a, StrL("<p>mc<sup>2</sup>, H<sub>2</sub>O</p>"));
    utassert(StrEq(StrTrim(MdToMarkdown(a, Child(doc, 0))),
                   StrL("mc<sup>2</sup>, H<sub>2</sub>O")));
    doc = HtmlParse(a,
                    StrL("<p><a href='https://x.test/2'><sup>2</sup></a></p>"));
    utassert(StrEq(StrTrim(MdToMarkdown(a, Child(doc, 0))),
                   StrL("[<sup>2</sup>](https://x.test/2)")));
}

struct ScriptTextView {
    Str source;
    float font = 16;
    float width = 300;
    bool markdown = false;
    Bounds bounds;

    static El* Render(ScriptTextView* self, Ctx* cx) {
        auto* view = self->markdown ? gpui::TextView::New(cx, self->source)
                                    : gpui::TextView::NewHtml(cx, self->source);
        return Div(cx->a)
            ->W(self->width)
            ->Child(view->Font(self->font)->IntoEl()->BoundsOut(&self->bounds));
    }
};

static const TextHit* ScriptTestHit(const Window* win, Str text) {
    for (const TextHit& hit : win->paint.texts) {
        if (StrEq(StrTrim(hit.text), text)) return &hit;
    }
    return nullptr;
}

static float ScriptTestBaseline(PaintCtx* paint, const TextHit& hit) {
    TextLayout* layout =
        TextLayoutNew(paint, hit.text, hit.font, hit.maxW, hit.wrap, hit.weight,
                      hit.lineH, nullptr, hit.align);
    float baseline = layout ? TextLayoutBaseline(layout) : hit.font * 0.8f;
    if (layout) TextLayoutRelease(layout);
    return hit.bounds.y + baseline;
}

// inline_flow.rs relative baselines, adjacent scripts and wrapped scripts.
static void TestScriptLayoutAndSelection() {
    App* app = TestAppNew();
    auto entity = EntityNew<ScriptTextView>(app);
    ScriptTextView* view = entity.Get(app);
    view->source = StrL("<p>x</p>");
    Window* win = TestWindowOpen(app, entity, 400, 250);
    for (float font : {16.f, 20.f, 24.f}) {
        view->font = font;
        view->source = StrL("<p>x</p>");
        TestDraw(win);
        float plainHeight = view->bounds.h;
        view->source = StrL("<p>x<sup>a</sup><sub>b</sub></p>");
        TestDraw(win);
        const TextHit* body = ScriptTestHit(win, StrL("x"));
        const TextHit* super = ScriptTestHit(win, StrL("a"));
        const TextHit* sub = ScriptTestHit(win, StrL("b"));
        utassert(body && super && sub);
        if (body && super && sub) {
            utassertnear(super->font, font * 0.75f);
            utassertnear(sub->font, font * 0.75f);
            float baseline = ScriptTestBaseline(&win->paint, *body);
            utassertnear(baseline - ScriptTestBaseline(&win->paint, *super),
                         super->font * 0.5f);
            utassertnear(ScriptTestBaseline(&win->paint, *sub) - baseline,
                         sub->font * 0.25f);
            Point caret = TextHitCaretPoint(&win->paint, *super, 0, false);
            utassert(TextHitOffsetAt(&win->paint, caret.x + 0.1f, caret.y,
                                     true) == super->docOff);
            // reconstruct_markdown_emits_sup_and_sub_tags, through copy.
            char copied[64];
            for (const TextHit* hit : {super, sub}) {
                int n = CopyTextHitsIn(
                    &win->paint, hit->docOff, hit->docOff + 1, -1, copied,
                    (int)sizeof(copied), SelectionFormat::Source);
                utassert(StrEq(Str(copied, n),
                               hit == super ? "<sup>a</sup>" : "<sub>b</sub>"));
            }
        }
        utassertnear(view->bounds.h, plainHeight);
    }

    view->font = 16;
    view->width = 38;
    view->source = StrL("<p>x</p>");
    TestDraw(win);
    float lineHeight = view->bounds.h;
    const TextHit* plain = ScriptTestHit(win, StrL("x"));
    float plainBaseline = plain ? ScriptTestBaseline(&win->paint, *plain) : 0;
    view->source = StrL("<p>x<sup>aaa bbb</sup></p>");
    TestDraw(win);
    const TextHit* first = ScriptTestHit(win, StrL("aaa"));
    const TextHit* second = ScriptTestHit(win, StrL("bbb"));
    utassert(plain && first && second);
    if (first && second) {
        float a = ScriptTestBaseline(&win->paint, *first);
        float b = ScriptTestBaseline(&win->paint, *second);
        utassertnear(plainBaseline - a, 6);
        utassertnear(b - a, lineHeight);
    }
    utassertnear(view->bounds.h, 2.f * lineHeight);

    // The superscript travels with the word it belongs to at a wrap.
    float leading = 0;
    if (TextMeasureAdvance(&win->paint, StrL("aaaa bbbb "), 16,
                           kFontWeightNormal, &leading)) {
        view->width = ceilf(leading);
        view->source = StrL("<p>aaaa bbbb x<sup>2</sup></p>");
        TestDraw(win);
        const TextHit* x = ScriptTestHit(win, StrL("x"));
        const TextHit* digit = ScriptTestHit(win, StrL("2"));
        utassert(x && digit);
        if (x && digit) {
            float baseline = ScriptTestBaseline(&win->paint, *x);
            utassertnear(baseline, plainBaseline + lineHeight);
            utassertnear(baseline - ScriptTestBaseline(&win->paint, *digit), 6);
        }
        utassertnear(view->bounds.h, 2.f * lineHeight);
    }
    TestAppFree(app);
}

// A styled paragraph is laid out word by word; a word's trailing space hangs
// past the line end as in a browser, so a word that fits without its space
// stays on the line (and adding a space after the last word doesn't rewrap the
// words before it).
static void TestInlineTrailingSpaceHangs() {
    App* app = TestAppNew();
    auto entity = EntityNew<ScriptTextView>(app);
    ScriptTextView* view = entity.Get(app);
    view->source = StrL("<p>aaaa <b>bbbb</b> cccc dd</p>");
    view->width = 400;
    Window* win = TestWindowOpen(app, entity, 500, 250);
    TestDraw(win);
    const TextHit* first = ScriptTestHit(win, StrL("aaaa"));
    const TextHit* word = ScriptTestHit(win, StrL("cccc"));
    float advance = 0;
    utassert(first && word &&
             TextMeasureAdvance(&win->paint, StrL("cccc"), 16,
                                kFontWeightNormal, &advance));
    if (first && word) {
        float y = first->bounds.y;
        float right = word->bounds.x - view->bounds.x + advance;
        utassertnear(word->bounds.y, y);
        view->width = ceilf(right) + 0.5f;
        TestDraw(win);
        word = ScriptTestHit(win, StrL("cccc"));
        const TextHit* last = ScriptTestHit(win, StrL("dd"));
        utassert(word && last);
        if (word && last) {
            utassertnear(word->bounds.y, y);
            utassert(last->bounds.y > y);
        }
        view->width = floorf(right) - 1;
        TestDraw(win);
        word = ScriptTestHit(win, StrL("cccc"));
        utassert(word && word->bounds.y > y);
    }
    TestAppFree(app);
}

// text_view.rs superscript_digit_paints_smaller_and_higher_than_its_body.
static void TestMarkdownSuperscriptPaint() {
    App* app = TestAppNew();
    auto entity = EntityNew<ScriptTextView>(app);
    ScriptTextView* view = entity.Get(app);
    view->markdown = true;
    view->source = StrL("mc<sup>2</sup>");
    Window* win = TestWindowOpen(app, entity, 400, 250);
    const TextHit* body = ScriptTestHit(win, StrL("mc"));
    const TextHit* super = ScriptTestHit(win, StrL("2"));
    utassert(body && super);
    if (body && super) {
        utassert(super->font < body->font);
        utassert(ScriptTestBaseline(&win->paint, *super) <
                 ScriptTestBaseline(&win->paint, *body));
    }
    TestAppFree(app);
}

// html.rs test_dt_and_dd_are_blocks.
static void TestHtmlDefinitionListBlocks(Arena* a) {
    const AlignedBlockText expected[] = {
        {"Term", MdAlignDefault},
        {"Its description", MdAlignDefault, 1},
    };
    MdNode* doc =
        HtmlParse(a, StrL("<dl><dt>Term</dt><dd>Its description</dd></dl>"));
    ExpectAlignedBlocks(a, doc, expected, (int)dimof(expected));
}

// html.rs test_dd_is_indented.
static void TestHtmlDefinitionDescriptionIndent(Arena* a) {
    const AlignedBlockText expected[] = {
        {"Alone", MdAlignDefault, 1},    {"A", MdAlignDefault},
        {"B", MdAlignDefault, 1},        {"C", MdAlignDefault, 1},
        {"D", MdAlignDefault, 2},        {"T", MdAlignCenter},
        {"Inherited", MdAlignCenter, 1}, {"Right", MdAlignRight, 1},
    };
    MdNode* doc = HtmlParse(
        a, StrL("<dd>Alone</dd>"
                "<dl><dt>A</dt><dd>B<dl><dt>C</dt><dd>D</dd></dl></dd></dl>"
                "<div align=\"center\"><dl><dt>T</dt><dd>Inherited</dd>"
                "<dd align=\"right\">Right</dd></dl></div>"));
    ExpectAlignedBlocks(a, doc, expected, (int)dimof(expected));
#if GPUI_HTML5EVER_FULL
    // Omitted end tags still close the preceding item in the same list.
    MdNode* implicit =
        HtmlParse(a, StrL("<dl><dt>A<dd>B<dl><dt>C<dd>D</dl></dl>"));
    ExpectAlignedBlocks(a, implicit, expected + 1, 4);
#endif
}

static void DefinitionDescriptionIndentUsesTheBodyFontOnTheLeft() {
    struct Host {
        static El* Render(Host*, Ctx* cx) {
            return gpui::TextView::NewHtml(
                       cx, StrL("<dl align=\"left\"><dt>A</dt><dd>B"
                                "<dl><dt>C</dt><dd>D</dd></dl></dd></dl>"))
                ->Font(15)
                ->IntoEl();
        }
    };
    App* app = TestAppNew();
    auto entity = EntityNew<Host>(app);
    Window* win = TestWindowOpen(app, entity, 300, 240);
    for (LayoutDirection direction :
         {LayoutDirection::Ltr, LayoutDirection::Rtl}) {
        LayoutDirectionSetGlobal(app, direction);
        for (float rem : {16.f, 32.f}) {
            WindowSetRemSize(win, rem);
            TestDraw(win);
            const TextHit* hits[4] = {};
            for (const TextHit& hit : win->paint.texts) {
                if (len(hit.text) == 1 && hit.text.s[0] >= 'A' &&
                    hit.text.s[0] <= 'D') {
                    hits[hit.text.s[0] - 'A'] = &hit;
                }
            }
            utassert(hits[0] && hits[1] && hits[2] && hits[3]);
            if (hits[0] && hits[1] && hits[2] && hits[3]) {
                float origin = hits[0]->bounds.x;
                float indent = 15.f * 1.4f * rem / 16.f;
                utassertnear(hits[1]->bounds.x - origin, indent);
                utassertnear(hits[2]->bounds.x - origin, indent);
                utassertnear(hits[3]->bounds.x - origin, 2.f * indent);
            }
        }
    }
    TestAppFree(app);
}

// markdown.rs test_markdown_inside_an_aligned_div.
static void TestMarkdownAlignedDiv(Arena* a) {
    const AlignedBlockText expected[] = {
        {"Title", MdAlignCenter},       {"Subtitle", MdAlignCenter},
        {"Body", MdAlignDefault},       {"Inner", MdAlignRight},
        {"Outer", MdAlignRight},        {"Local paragraph", MdAlignLeft},
        {"Local group", MdAlignCenter}, {"Logo", MdAlignCenter},
        {"Tail", MdAlignDefault},
    };
    MdNode* doc = MdParse(
        a, StrL("<div align=\"center\">\n\n# Title\n\nSubtitle\n\n</div>\n\n"
                "Body\n\n<div align=\"right\">\n\n<div>\n\nInner\n\n</div>\n\n"
                "Outer\n\n<p align=\"left\">Local paragraph</p>\n\n"
                "<div align=\"center\"><p>Local group</p></div>\n\n</div>\n\n"
                "<p align=\"center\">Logo</p>\n\nTail"));
    ExpectAlignedBlocks(a, doc, expected, (int)dimof(expected));

    App* app = TestAppNew();
    auto entity =
        TextViewState::Markdown(app, StrL("<div align=right>\n\nFirst"));
    TextViewState* state = entity.Get(app);
    TestRunUntilParked(app);
    state->PushStr(StrL("\n\nSecond"), app);
    TestRunUntilParked(app);
    const AlignedBlockText open[] = {
        {"First", MdAlignRight},
        {"Second", MdAlignRight},
    };
    ExpectAlignedBlocks(a, state->ParsedDocument(), open, (int)dimof(open));

    state->PushStr(StrL("\n\n</div>\n\nBody"), app);
    TestRunUntilParked(app);
    const AlignedBlockText closed[] = {
        {"First", MdAlignRight},
        {"Second", MdAlignRight},
        {"Body", MdAlignDefault},
    };
    ExpectAlignedBlocks(a, state->ParsedDocument(), closed, (int)dimof(closed));
    TestAppFree(app);
}

static void HtmlBlockAlignmentMovesTheGlyphs() {
    struct Host {
        static El* Render(Host*, Ctx* cx) {
            return gpui::TextView::NewHtml(
                       cx, StrL("<div align=\"center\"><p><b>Center</b></p>"
                                "<p align=\"left\">Override</p></div>"
                                "<p align=\"right\">Right</p>"))
                ->IntoEl();
        }
    };
    App* app = TestAppNew();
    auto entity = EntityNew<Host>(app);
    Window* win = TestWindowOpen(app, entity, 300, 240);
    const TextHit* center = nullptr;
    const TextHit* left = nullptr;
    const TextHit* right = nullptr;
    for (const TextHit& hit : win->paint.texts) {
        if (StrEq(hit.text, "Center")) center = &hit;
        if (StrEq(hit.text, "Override")) left = &hit;
        if (StrEq(hit.text, "Right")) right = &hit;
    }
    utassert(left && center && right);
    if (left && center && right) {
        float leftX = TextHitCaretPoint(&win->paint, *left, 0, false).x;
        float centerX = TextHitCaretPoint(&win->paint, *center, 0, false).x;
        float rightX = TextHitCaretPoint(&win->paint, *right, 0, false).x;
        utassert(centerX > leftX + 80);
        utassert(rightX > centerX + 80);
    }
    TestAppFree(app);
}

// text_view.rs inline_code_paragraph_follows_the_align_of_an_open_div.
static void InlineCodeParagraphFollowsAlignOfOpenDiv() {
    struct Host {
        Str source;
        static El* Render(Host* self, Ctx* cx) {
            return Div(cx->a)
                ->W(640)
                ->Child(gpui::TextView::New(cx, self->source)->IntoEl());
        }
    };
    for (bool center : {true, false}) {
        App* app = TestAppNew();
        auto entity = EntityNew<Host>(app);
        entity.Get(app)->source =
            center ? StrL(
                         "<div align=\"center\">\n\n"
                         "**Markdown** inside an open `<div>` block\n\n</div>")
                   : StrL(
                         "<div align=\"right\">\n\n"
                         "**Markdown** inside an open `<div>` block\n\n</div>");
        Window* win = TestWindowOpen(app, entity, 800, 240);
        TestRunUntilParked(app);
        float left = 640.f, right = 0.f;
        bool code = false;
        for (const TextHit& hit : win->paint.texts) {
            if (!len(hit.text)) continue;
            code |= StrEq(hit.text, "<div>");
            utassert(hit.align == TextAlign::Left);
            left =
                std::min(left, TextHitCaretPoint(&win->paint, hit, 0, false).x);
            right = std::max(
                right, TextHitCaretPoint(&win->paint, hit, len(hit.text), true)
                           .x);
        }
        utassert(code && right > left);
        utassert(left > 100);
        utassert(std::abs(640.f - right - (center ? left : 0)) <= 1.f);
        TestAppFree(app);
    }
}

// The text of every cell of the table `html` parses to: cells end in `|`,
// rows in `;`.
static Str HtmlTableCells(Arena* a, const char* html) {
    StrBuilder out(a);
    MdNode* table = Child(HtmlParse(a, Str(html)), 0);
    utassert(table && table->kind == MdKind::Table);
    for (MdNode* row = table ? table->first : nullptr; row; row = row->next) {
        for (MdNode* cell = row->first; cell; cell = cell->next) {
            for (MdRun* run = cell->runFirst; run; run = run->next) {
                out.Append(run->text);
            }
            out.AppendChar('|');
        }
        out.AppendChar(';');
    }
    return out.TakeStr();
}

// The text of the first paragraph `html` parses to.
static Str HtmlFirstText(Arena* a, const char* html) {
    MdNode* paragraph = Child(HtmlParse(a, Str(html)), 0);
    StrBuilder out(a);
    for (MdRun* run = paragraph ? paragraph->runFirst : nullptr; run;
         run = run->next) {
        out.Append(run->text);
    }
    return out.TakeStr();
}

// html.rs test_spaces_at_the_edges_of_inline_elements.
static void TestHtmlSpacesAtTheEdgesOfInlineElements(Arena* a) {
    struct {
        const char* html;
        const char* text;
    } const cases[] = {
        // The space may stand on either side of the tag.
        {"<p><b>Note: </b>read this</p>", "Note: read this"},
        {"<p>Hello<i> world</i></p>", "Hello world"},
        {"<p>Hello<b><i> big </i></b>world</p>", "Hello big world"},
        {"<b>one </b><i>two</i>", "one two"},
        {"<p>one <!-- c --> two</p>", "one two"},
        // Spaces that meet are one.
        {"<p><b>one </b> two</p>", "one two"},
        {"<p>one <b> two </b> <i> three</i></p>", "one two three"},
        // None is left at the edges of a line.
        {"<p> <b> one </b> </p>", "one"},
        {"<p><b>one </b><br><i> two</i></p>", "one\ntwo"},
        {"<b>one </b><div>two</div>", "one"},
    };
    for (auto& test : cases) {
        utassert(StrEq(HtmlFirstText(a, test.html), Str(test.text)));
    }
}

// html.rs test_inline_content_of_a_blockquote_is_one_paragraph.
static void TestHtmlInlineContentOfABlockquoteIsOneParagraph(Arena* a) {
    struct {
        const char* html;
        const char* markdown;
    } const cases[] = {
        {"<blockquote>Stay <b>hungry</b>, stay foolish.</blockquote>",
         "> Stay **hungry**, stay foolish."},
        {"<blockquote>One <i>two</i><p>Three</p>Four <b>five</b></blockquote>",
         "> One *two*\n> \n> Three\n> \n> Four **five**"},
        {"<blockquote>To <b>do</b>:<ul><li>Rest</li></ul></blockquote>",
         "> To **do**:\n> \n> - Rest"},
        {"<ul>Fresh <b>fruit</b><li>Apple</li><li>Pear</li></ul>",
         "- Fresh **fruit**\n- Apple\n- Pear"},
    };
    for (auto& test : cases) {
        utassert(StrEq(MdToMarkdown(a, HtmlParse(a, Str(test.html))),
                       Str(test.markdown)));
    }
    MdNode* quote =
        Child(HtmlParse(a, StrL("<blockquote>one<br>two</blockquote>")), 0);
    utassert(quote && quote->kind == MdKind::Quote && Children(quote) == 1);
}

// html.rs test_text_before_a_list_or_a_quote_stays_before_it.
static void TestHtmlTextBeforeAListOrAQuoteStaysBeforeIt(Arena* a) {
    struct {
        const char* html;
        const char* markdown;
    } const cases[] = {
        {"<div>Buy:<ul><li>Milk</li><li>Tea</li></ul>Then rest.</div>",
         "Buy:\n\n- Milk\n- Tea\n\nThen rest."},
        {"Steps<ol><li>Go</li></ol>", "Steps\n\n1. Go"},
        {"Before<blockquote>Quote</blockquote>", "Before\n\n> Quote"},
    };
    for (auto& test : cases) {
        utassert(StrEq(MdToMarkdown(a, HtmlParse(a, Str(test.html))),
                       Str(test.markdown)));
    }
}

// html.rs test_hr_is_a_horizontal_rule.
static void TestHtmlHrIsAHorizontalRule(Arena* a) {
    struct {
        const char* html;
        const char* markdown;
    } const cases[] = {
        {"<p>one</p><hr><p>two</p>", "one\n\n---\n\ntwo"},
        {"<div>one<hr/>two</div>", "one\n\n---\n\ntwo"},
    };
    for (auto& test : cases) {
        utassert(StrEq(MdToMarkdown(a, HtmlParse(a, Str(test.html))),
                       Str(test.markdown)));
    }
}

// html.rs test_an_ordered_list_counts_from_its_start_attribute.
static void TestHtmlOrderedListCountsFromItsStartAttribute(Arena* a) {
    struct {
        const char* html;
        const char* markdown;
    } const cases[] = {
        {"<ol start=\"3\"><li>A</li><li>B</li></ol>", "3. A\n4. B"},
        {"<ol start=\"0\"><li>A</li><li>B</li></ol>", "0. A\n1. B"},
        {"<ol start=\" 3 \"><li>A</li><li>B</li></ol>", "3. A\n4. B"},
        {"<ol start=\"x\"><li>A</li><li>B</li></ol>", "1. A\n2. B"},
        {"<ol><li>A</li><li>B</li></ol>", "1. A\n2. B"},
    };
    for (auto& test : cases) {
        utassert(StrEq(MdToMarkdown(a, HtmlParse(a, Str(test.html))),
                       Str(test.markdown)));
    }
}

// html.rs test_empty_table_cells_keep_their_column.
static void TestHtmlEmptyTableCellsKeepTheirColumn(Arena* a) {
    utassert(
        StrEq(HtmlTableCells(
                  a, "<table><tr><td>1</td><td></td><td>3</td></tr></table>"),
              StrL("1||3|;")));
    utassert(
        StrEq(HtmlTableCells(a,
                             "<table><tr><th>A</th><th> </th><th>C</th></tr>"
                             "<tr><td></td><td></td><td></td></tr>"
                             "<tr><td>x</td></tr></table>"),
              StrL("A||C|;|||;x|;")));
}

// html.rs test_title_styles_and_scripts_are_not_drawn. The page title and
// the source of styles and scripts are not page text, wherever they stand.
static void TitleStylesAndScriptsAreNotDrawn(Arena* a) {
    utassert(
        StrEq(MdToMarkdown(a, HtmlParse(a, StrL("<html><head><title>Tab "
                                                "title</title></head><body>"
                                                "<p>Hi</p></body></html>"))),
              StrL("Hi")));
    utassert(
        StrEq(MdToMarkdown(a, HtmlParse(a, StrL("<div><style>p { color: red }"
                                                "</style><p>Hi</p></div>"))),
              StrL("Hi")));
    utassert(StrEq(MdToMarkdown(a, HtmlParse(a, StrL("<h1><style>h1 { margin: "
                                                     "0 }</style>Hi</h1>"))),
                   StrL("# Hi")));
    utassert(
        StrEq(MdToMarkdown(a, HtmlParse(a, StrL("<p>Hi<span><script>track()"
                                                "</script></span></p>"))),
              StrL("Hi")));
    MdNode* table = Child(
        HtmlParse(a, StrL("<table><tr><td><style>td { margin: 0 }</style>Hi"
                          "</td></tr></table>")),
        0);
    utassert(table && table->kind == MdKind::Table);
    // Rust writes the default delimiter as `:--`. This tree writes `---`.
    utassert(StrEq(MdTableToMarkdown(a, table), StrL("| Hi |\n| --- |\n")));
    MdNode* cell = Child(Child(table, 0), 0);
    utassert(TextIs(a, cell, "Hi"));
}

// html.rs inline_tags_are_marked_as_in_markdown. The same tag is drawn
// alike in an HTML document and as inline HTML in a Markdown one.
static void InlineTagsAreMarkedAsInMarkdown(Arena* a) {
    const char* tags[] = {
        "<kbd>x</kbd>",
        "<samp>x</samp>",
        "<tt>x</tt>",
        "<ins>x</ins>",
        "<var>x</var>",
        "<strike>x</strike>",
        "<a href=\"https://example.com\">x</a>",
        "<a id=\"top\">x</a>",
    };
    for (const char* tag : tags) {
        TempStr source = fmt("Press %s", Str(tag));
        MdNode* html = Child(HtmlParse(a, source), 0);
        MdNode* markdown = Child(MdParse(a, source), 0);
        utassert(html && markdown);
        utassert(MarksOf(html, "x") == MarksOf(markdown, "x"));
        utassert(StrEq(HrefOf(html, "x"), HrefOf(markdown, "x")));
    }
}

// html.rs blocks_inside_a_table_cell_keep_their_own_lines. Paragraphs,
// lists and line <div>s in a table cell, a heading or a <pre> each keep a
// line of their own, as a browser draws them.
static void BlocksInsideATableCellKeepTheirOwnLines(Arena* a) {
    struct Case {
        const char* html;
        const char* text;
    };
    const Case cases[] = {
        {"<p>One</p><p>Two</p>", "One\nTwo"},
        {"<p>One</p>\n  <p>Two</p>\n", "One\nTwo"},
        {"Before<p>One</p>after", "Before\nOne\nafter"},
        {"<ul><li>A</li><li><b>B</b></li></ul>", "A\nB"},
        {"<div><div>A</div><div>B</div></div>C", "A\nB\nC"},
        {"<div>A<br></div><div>B</div>", "A\nB"},
        {"<p>One</p><p></p>", "One"},
        {"<pre>a</pre><pre>b</pre>", "a\nb"},
        {"<center>a</center><center>b</center>", "a\nb"},
        {"<table><tr><td>a</td></tr><tr><td>b</td></tr></table>", "a\nb"},
        {"One<span><div>Two</div></span>Three", "One\nTwo\nThree"},
        {"<b>One<div>Two</div>Three</b>", "One\nTwo\nThree"},
        {"One <b>two</b> three", "One two three"},
    };
    for (const Case& test : cases) {
        TempStr html =
            fmt("<table><tr><td>%s</td></tr></table>", Str(test.html));
        MdNode* table = Child(HtmlParse(a, html), 0);
        MdNode* cell = table ? Child(Child(table, 0), 0) : nullptr;
        utassert(cell != nullptr);
        utassert(TextIs(a, cell, test.text));
    }

    MdNode* pre = Child(
        HtmlParse(a, StrL("<pre><div>let a = 1;</div><div>let b = 2;</div></"
                          "pre>")),
        0);
    utassert(pre && pre->kind == MdKind::Code);
    utassert(
        StrEq(MdToMarkdown(a, pre), StrL("```\nlet a = 1;\nlet b = 2;\n```")));
    const Case preCases[] = {
        {"<pre><div>a</div>\n<div>b</div></pre>", "a\n\nb"},
        {"<pre>a\n<div>b</div>c</pre>", "a\nb\nc"},
    };
    for (const Case& test : preCases) {
        MdNode* block = Child(HtmlParse(a, Str(test.html)), 0);
        utassert(block && block->kind == MdKind::Code);
        TempStr want = fmt("```\n%s\n```", Str(test.text));
        utassert(StrEq(MdToMarkdown(a, block), want));
    }
}

// html.rs test_table_footer_rows_are_kept.
static void TestHtmlTableFooterRowsAreKept(Arena* a) {
    utassert(
        StrEq(HtmlTableCells(a,
                             "<table><thead><tr><th>Item</th></tr></thead>"
                             "<tbody><tr><td>Tea</td></tr></tbody>"
                             "<tfoot><tr><td>Total</td></tr></tfoot></table>"),
              StrL("Item|;Tea|;Total|;")));
    // HTML 4 put the footer before the body; it is still drawn last.
    utassert(
        StrEq(HtmlTableCells(a,
                             "<table><thead><tr><th>Item</th></tr></thead>"
                             "<tfoot><tr><td>Total</td></tr></tfoot><tbody>"
                             "<tr><td>Tea</td></tr><tr><td>Milk</td></tr>"
                             "</tbody></table>"),
              StrL("Item|;Tea|;Milk|;Total|;")));
}

// html.rs test_br_that_ends_inline_markup. The break joins the text before
// it, and at the end of the block it still adds no line. The mark covers
// the text that stayed.
static void TestHtmlBreakEndsInlineMarkup(Arena* a) {
    const char* tags[] = {"b", "span"};
    for (const char* tag : tags) {
        Str name = Str(tag);
        Str closed = fmt("<p><%s>one<br></%s></p>", name, name);
        Str twice = fmt("<p><%s>one<br><br></%s></p>", name, name);
        Str split = fmt("<p><%s>one<br>two</%s></p>", name, name);
        utassert(TextIs(a, Child(HtmlParse(a, closed), 0), "one"));
        utassert(TextIs(a, Child(HtmlParse(a, twice), 0), "one\n"));
        utassert(TextIs(a, Child(HtmlParse(a, split), 0), "one\ntwo"));
    }
    utassert(TextIs(a, Child(HtmlParse(a, StrL("<p>one<b><br></b></p>")), 0),
                    "one"));
    utassert(TextIs(
        a, Child(HtmlParse(a, StrL("<p><b>one<br></b><br></p>")), 0), "one\n"));
    MdNode* marked = Child(HtmlParse(a, StrL("<p><b>one<br></b></p>")), 0);
    utassert(TextIs(a, marked, "one"));
    utassert(MarksOf(marked, "one") == MdBold);
}

// A code block drops one final line break. Textarea preserves its final line
// feed as ordinary text.
static void TestHtmlLiteralTrailingLineFeeds(Arena* a) {
    const char* html[] = {
        "<pre>one\n</pre>",           "<pre>one\n\n</pre>",
        "<pre>one\n<br></pre>",       "<pre>one<br>\n</pre>",
        "<textarea>one\n</textarea>",
    };
    const char* want[] = {"one", "one\n", "one\n", "one\n", "one\n"};
    for (int i = 0; i < 5; i++) {
        utassert(TextIs(a, Child(HtmlParse(a, Str(html[i])), 0), want[i]));
    }
}

// html.rs test_trailing_breaks_at_text_block_boundaries.
static void TestHtmlTrailingBreaksAtTextBlocks(Arena* a) {
    const char* tags[] = {"p", "h1", "h6", "td", "th", "li"};
    const char* content[] = {
        "one<br>",        "one<br><br>",
        "<b>one<br></b>", "<span>one<br><br></span>",
        "one<br>two",     "one<br><span></span>",
    };
    const char* want[] = {"one", "one\n", "one", "one\n", "one\ntwo", "one"};
    for (const char* tag : tags) {
        for (int i = 0; i < 6; i++) {
            Str name = Str(tag);
            Str inner = Str(content[i]);
            Str html;
            if (StrEq(name, "td") || StrEq(name, "th")) {
                html = fmt("<table><tr><%s>%s</%s></tr></table>", name, inner,
                           name);
            } else if (StrEq(name, "li")) {
                html = fmt("<ul><li>%s</li></ul>", inner);
            } else {
                html = fmt("<%s>%s</%s>", name, inner, name);
            }
            MdNode* block = HtmlTextBlock(HtmlParse(a, html));
            utassert(TextIs(a, block, want[i]));
            for (MdRun* run = block ? block->runFirst : nullptr; run;
                 run = run->next) {
                utassert(len(run->text) > 0 || len(run->imgSrc) > 0);
            }
        }
    }
}

static void TestMarkdownSoftBreak(Arena* a) {
    const char* sources[] = {"this sentence\ncontinues as a soft wrap",
                             "this sentence\r\ncontinues as a soft wrap",
                             "this sentence\rcontinues as a soft wrap"};
    for (const char* source : sources) {
        MdNode* doc = MdParse(a, Str(source));
        MdNode* paragraph = Child(doc, 0);
        utassert(
            TextIs(a, paragraph, "this sentence continues as a soft wrap"));
        int count = 0;
        const Span* ranges = paragraph && paragraph->runFirst
                                 ? paragraph->runFirst->SoftBreakRanges(&count)
                                 : nullptr;
        utassert(count == 1 && ranges[0].start == 13 && ranges[0].end == 14);
    }
    MdNode* doc = MdParse(a, StrL("a\nb  \nc"));
    MdNode* paragraph = Child(doc, 0);
    utassert(TextIs(a, paragraph, "a b\nc"));
    if (paragraph && paragraph->runFirst && paragraph->runFirst->next) {
        int count = 0;
        const Span* ranges = paragraph->runFirst->SoftBreakRanges(&count);
        utassert(count == 1 && ranges[0].start == 1 && ranges[0].end == 2);
        paragraph->runFirst->next->SoftBreakRanges(&count);
        utassert(count == 0);
    }
}

// markdown.rs editor_host_can_distinguish_soft_breaks_from_typed_spaces.
static void EditorHostCanDistinguishSoftBreaksFromTypedSpaces(Arena* a) {
    MdNode* paragraph =
        Child(MdParse(a, StrL("# T\n\nLine four.\nLine five.\n")), 1);
    utassert(TextIs(a, paragraph, "Line four. Line five."));
    int count = 0;
    const Span* ranges = paragraph && paragraph->runFirst
                             ? paragraph->runFirst->SoftBreakRanges(&count)
                             : nullptr;
    utassert(count == 1 && ranges[0].start == 10 && ranges[0].end == 11);
}

// markdown.rs soft_break_ranges_follow_marked_runs_and_cjk_joins.
static void SoftBreakRangesFollowMarkedRunsAndCjkJoins(Arena* a) {
    MdNode* paragraph =
        Child(MdParse(a, StrL("**甲*乙丙\n丁戊* tail\nend**")), 0);
    utassert(TextIs(a, paragraph, "甲乙丙丁戊 tail end"));
    if (!paragraph) return;
    Vec<Span> ranges;
    int offset = 0;
    for (const MdRun* run = paragraph->runFirst; run; run = run->next) {
        int count = 0;
        const Span* local = run->SoftBreakRanges(&count);
        for (int i = 0; i < count; ++i)
            VecAppend(ranges,
                      Span{local[i].start + offset, local[i].end + offset});
        offset += len(run->text);
    }
    utassert(len(ranges) == 2 && ranges[0].start == 9 && ranges[0].end == 9 &&
             ranges[1].start == 20 && ranges[1].end == 21);
}

// markdown.rs soft_break_between_cjk_characters_joins_without_a_space.
static void TestMarkdownCjkSoftBreak(Arena* a) {
    struct Case {
        const char* source;
        const char* expected;
    };
    const Case cases[] = {
        {"第一行\n第二行", "第一行第二行"},
        {"第一行\r\n第二行", "第一行第二行"},
        {"第一行\r第二行", "第一行第二行"},
        {"第一行 \n  第二行", "第一行第二行"},
        {"日本語の\nテキスト", "日本語のテキスト"},
        {"句子结束。\n下一句", "句子结束。下一句"},
        {"（括号）\n继续", "（括号）继续"},
        {"ｶﾀｶﾅ\nｶﾀｶﾅ", "ｶﾀｶﾅｶﾀｶﾅ"},
        {"中文\nEnglish", "中文 English"},
        {"English\n中文", "English 中文"},
        {"中文,\n中文", "中文, 中文"},
        {"한국어\n문장", "한국어 문장"},
        {"one\ntwo", "one two"},
    };
    for (const Case& c : cases) {
        MdNode* doc = MdParse(a, Str(c.source));
        utassert(TextIs(a, Child(doc, 0), c.expected));
    }
}

// markdown.rs white_space_folds_like_html.
static void TestMarkdownWhitespaceFoldsLikeHtml(Arena* a) {
    MdNode* doc = MdParse(a, StrL("two  spaces\n\nText <!-- note --> "
                                  "after.\n\nline one<br>\nline two"));
    utassert(TextIs(a, Child(doc, 0), "two spaces"));
    utassert(TextIs(a, Child(doc, 1), "Text after."));
    utassert(TextIs(a, Child(doc, 2), "line one\nline two"));
    MdNode* code = MdParse(a, StrL("Keep `two  spaces` here"));
    utassert(TextIs(a, Child(code, 0), "Keep two  spaces here"));
}

// markdown.rs white_space_folds_after_a_marked_break.
static void TestMarkdownWhitespaceFoldsAfterAMarkedBreak(Arena* a) {
    struct Case {
        const char* source;
        const char* want;
    };
    Case cases[] = {
        {"**line one<br>\nline two**", "line one\nline two"},
        {"<u>line one<br></u>\nline two", "line one\nline two"},
        {"<b>a<br></b>\nb", "a\nb"},
        {"**a<br>\n   b**", "a\nb"},
        {"a<br><br>b", "a\n\nb"},
    };
    for (const Case& test : cases) {
        MdNode* doc = MdParse(a, Str(test.source));
        utassert(TextIs(a, Child(doc, 0), test.want));
    }
}

// markdown.rs white_space_folds_do_not_reach_into_a_code_span.
static void TestMarkdownWhitespaceKeepsLeadingCodeSpaces(Arena* a) {
    struct Case {
        const char* source;
        const char* want;
    };
    Case cases[] = {
        {"x `  y`", "x   y"},
        {"`  y` x", "  y x"},
        {"x *`  y`*", "x   y"},
    };
    for (const Case& test : cases) {
        MdNode* doc = MdParse(a, Str(test.source));
        utassert(TextIs(a, Child(doc, 0), test.want));
    }
}

static void TestMarkdownHardBreak(Arena* a) {
    const char* sources[] = {"Owner: Jane  \nPersona: assistant",
                             "Owner: Jane\\\nPersona: assistant"};
    for (const char* source : sources) {
        MdNode* doc = MdParse(a, Str(source));
        utassert(TextIs(a, Child(doc, 0), "Owner: Jane\nPersona: assistant"));
    }
}

// The run covering `needle`, or the first image run when `needle` is null.
static MdRun* ImageRunOf(MdNode* n) {
    for (MdRun* r = n ? n->runFirst : nullptr; r; r = r->next) {
        if (len(r->imgSrc) > 0) {
            return r;
        }
    }
    return nullptr;
}

// node.rs InlineNode::image: a markdown image is a run of its own, carrying
// the source and the alt text beside the words.
static void TestMarkdownImage(Arena* a) {
    MdNode* doc = MdParse(a, StrL("see ![a cat](cat.png) here\n"));
    MdNode* p = Child(doc, 0);
    MdRun* img = ImageRunOf(p);
    utassert(img != nullptr);
    utassert(base::StrEq(img->imgSrc, StrL("cat.png")));
    utassert(base::StrEq(img->text, StrL("a cat")));
    // The words around it are still their own runs, in order.
    utassert(TextIs(a, p, "see a cat here"));
    // An image inside a link is a link, the way ImageNode::link is.
    MdNode* linked = MdParse(a, StrL("[![alt](c.png)](https://x/)\n"));
    MdRun* r = ImageRunOf(Child(linked, 0));
    utassert(r != nullptr);
    utassert((r->marks & MdLink) != 0);
    utassert(base::StrEq(r->href, StrL("https://x/")));
}

#if GPUI_MARKDOWN_FULL

// The paragraph that holds the first image run, which is markdown.rs
// first_paragraph for these fixtures: the image is a direct child.
static MdNode* ParagraphWithImage(MdNode* doc) {
    for (MdNode* c = doc ? doc->first : nullptr; c; c = c->next) {
        if (ImageRunOf(c)) {
            return c;
        }
    }
    return nullptr;
}

static int RunCount(MdNode* n) {
    int count = 0;
    for (MdRun* r = n ? n->runFirst : nullptr; r; r = r->next) {
        count++;
    }
    return count;
}

// markdown.rs test_reference_images. Full, collapsed and shortcut
// references take the definition's destination and title. The span is
// the reference in the source; offset 0 puts it at the end of "Before ".
static void TestMarkdownReferenceImages(Arena* a) {
    const char* references[] = {
        "![Alt &amp; text][PiCtUrE]",
        "![picture][]",
        "![picture]",
    };
    const char* alts[] = {"Alt & text", "picture", "picture"};
    const char* destinations[] = {
        "https://example.com/image.png",
        "./image.png",
        "file:///image.png",
        "data:image/png;base64,iVBORw0KGgo=",
    };
    for (int i = 0; i < 3; i++) {
        for (const char* destination : destinations) {
            StrBuilder built(a);
            built.Append(StrL("Before "));
            built.Append(Str(references[i]));
            built.Append(StrL(" after.\n\n[picture]: "));
            built.Append(Str(destination));
            built.Append(StrL(" \"Title\"\n"));
            MdNode* doc = MdParse(a, built.TakeStr());
            MdNode* p = ParagraphWithImage(doc);
            utassert(p != nullptr);
            utassert(RunCount(p) == 3);
            utassert(base::StrEq(p->runFirst->text, StrL("Before ")));
            utassert(base::StrEq(p->runLast->text, StrL(" after.")));
            MdRun* img = ImageRunOf(p);
            utassert(img != nullptr);
            utassert(base::StrEq(img->imgSrc, Str(destination)));
            utassert(base::StrEq(img->text, Str(alts[i])));
            utassert(base::StrEq(img->imgTitle, StrL("Title")));
            utassert(img->hasImgSpan);
            utassert(img->imgSpan.start == 7);
            utassert(img->imgSpan.end == 7 + (int)strlen(references[i]));
            utassert(img->imgW == 0 && img->imgH == 0);
        }
    }
}

// markdown.rs test_reference_image_definition_lookup. The first
// definition wins, including one nested in a blockquote. A link around
// the image keeps its own url. A reference with no definition stays
// the source and is not an image.
static void TestMarkdownReferenceImageDefinitions(Arena* a) {
    MdNode* nested = MdParse(
        a, StrL("![alt][Some   LABEL]\n\n> [some label]: first.png\n\n[some "
                "label]: second.png \"Ignored\"\n"));
    MdRun* img = ImageRunOf(ParagraphWithImage(nested));
    utassert(img != nullptr);
    utassert(base::StrEq(img->imgSrc, StrL("first.png")));
    utassert(len(img->imgTitle) == 0);
    utassert(base::StrEq(img->text, StrL("alt")));

    MdNode* linked =
        MdParse(a, StrL("[picture]: image.png\n\n[![alt][picture]](https://"
                        "example.com)"));
    MdRun* linkedImg = ImageRunOf(ParagraphWithImage(linked));
    utassert(linkedImg != nullptr);
    utassert(base::StrEq(linkedImg->imgSrc, StrL("image.png")));
    utassert((linkedImg->marks & MdLink) != 0);
    utassert(base::StrEq(linkedImg->href, StrL("https://example.com")));

    const char* missing = "![missing][unknown] ![collapsed][] ![shortcut]";
    MdNode* plain = MdParse(a, StrL("![missing][unknown] ![collapsed][] "
                                    "![shortcut]"));
    utassert(TextIs(a, Child(plain, 0), missing));
    utassert(ImageRunOf(Child(plain, 0)) == nullptr);
}

#endif // GPUI_MARKDOWN_FULL

// html.rs test_img_without_src_keeps_the_text_around_it.
static void TestHtmlImageWithoutSrcKeepsSurroundingText(Arena* a) {
    struct Case {
        const char* source;
        const char* want;
    };
    Case cases[] = {
        {"one<img>two", "onetwo"},    {"one<img alt=\"x\">two", "onetwo"},
        {"<img>two", "two"},          {"one<img>", "one"},
        {"one <img> two", "one two"},
    };
    for (const Case& test : cases) {
        MdNode* doc = HtmlParse(a, Str(test.source));
        utassert(TextIs(a, Child(doc, 0), test.want));
    }
}

// html.rs test_images_stay_in_their_line.
static void TestHtmlImagesStayInTheirLine(Arena* a) {
    struct {
        const char* html;
        const char* markdown;
    } const cases[] = {
        {"<p><a href=\"x\"><img src=\"a.png\"></a> <img src=\"b.png\"> "
         "text</p>",
         "![](a.png) ![](b.png) text"},
        {"<blockquote>One <img src=\"a.png\"> two</blockquote>",
         "> One ![](a.png) two"},
        {"<ul><li><a href=\"x\"><img src=\"a.png\"></a></li></ul>",
         "- ![](a.png)"},
    };
    for (auto& test : cases) {
        utassert(StrEq(MdToMarkdown(a, HtmlParse(a, Str(test.html))),
                       Str(test.markdown)));
    }
}

// html.rs attr_width_height: the size the tag gives, in pixels. A percentage
// is not a size this layout can use, so it reads as none.
static void TestHtmlImage(Arena* a) {
    MdNode* doc =
        HtmlParse(a, StrL("<p>a <img src=\"x.png\" alt=\"alt\" width=\"60\" "
                          "height=\"40\"> b</p>"));
    MdRun* img = ImageRunOf(Child(doc, 0));
    utassert(img != nullptr);
    utassert(base::StrEq(img->imgSrc, StrL("x.png")));
    utassert(base::StrEq(img->text, StrL("alt")));
    utassert(img->imgW == 60 && img->imgH == 40);

    // The README showcase uses this shape: a remote bitmap with a width and
    // no height. It remains an image run and lets the decoded aspect supply
    // the missing dimension.
    MdNode* widthOnly =
        HtmlParse(a, StrL("<img width=\"1763\" alt=\"Image\" "
                          "src=\"https://example.com/showcase.png\">"));
    MdRun* widthRun = ImageRunOf(Child(widthOnly, 0));
    utassert(widthRun != nullptr);
    utassert(widthRun->imgW == 1763 && widthRun->imgH == 0);
    utassert(base::StrEq(widthRun->imgSrc,
                         StrL("https://example.com/showcase.png")));

    MdNode* pct =
        HtmlParse(a, StrL("<img src=\"y.png\" style=\"width: 50%\">"));
    MdRun* r = ImageRunOf(Child(pct, 0));
    utassert(r != nullptr);
    utassert(r->imgW == 0 && r->imgWFrac == 0.5f);

    // html.rs style_attrs: whole property names, the last declaration wins.
    MdNode* styled = HtmlParse(
        a, StrL("<img src=\"z.png\" style=\"max-width: 200px; width: 30px; "
                "width: 40px\">"));
    MdRun* sr = ImageRunOf(Child(styled, 0));
    utassert(sr != nullptr);
    utassert(sr->imgW == 40);

    // html.rs drops an image with no src; so does this.
    MdNode* nosrc = HtmlParse(a, StrL("<p><img alt=\"x\"></p>"));
    utassert(ImageRunOf(Child(nosrc, 0)) == nullptr);
}

// gpui/image.h: local paths use assets and URLs remain network resources.
static bool TestImageAssetLoad(void*, Str, Vec<uint8_t>*) {
    return false;
}

static bool TestImageAssetExists(void*, Str path) {
    return base::StrEq(path, StrL("story/logo.svg"));
}

static void TestImageSrc() {
    utassert(ImageSrcIsLocal(StrL("logo.png")));
    utassert(ImageSrcIsLocal(StrL("icons/logo.png")));
    utassert(ImageSrcIsLocal(StrL("data:image/png;base64,iVBORw0KGgo=")));
    utassert(!ImageSrcIsLocal(StrL("https://example.com/a.png")));
    utassert(!ImageSrcIsLocal(StrL("http://example.com/a.png")));
    utassert(!ImageSrcIsLocal(StrL("")));

    AssetsClear();
    int sourceMarker = 1;
    int source = AssetsAddSource(&sourceMarker, TestImageAssetLoad,
                                 TestImageAssetExists);
    utassert(source != 0);
    Arena* a = ArenaNew();
    utassert(base::StrEq(ImageAssetFor(a, StrL("story/logo.svg")),
                         StrL("story/logo.svg")));
    // Rust sends a URI to its HTTP client. A coincidentally matching asset
    // basename must not replace it.
    utassert(!ImageAssetFor(a, StrL("https://example.com/logo.svg")));
    ArenaDelete(a);
    ImageCacheClear();
    AssetsClear();
    AssetsAddDefaultRoots({});
}

// ─── SelectionFormat::Source ──────────────────────────────────────────────
//
// Ports of node.rs's own reconstruct tests — reconstruct_markdown_wraps_
// marked_runs, reconstruct_markdown_emits_unmarked_text_verbatim, and the
// selected_source cases for headings, blockquotes, code blocks and tables.
// Rust rebuilds the markdown by walking the BlockNode tree; here the walk
// happens as the tree is built and each painted run carries its piece of it,
// so what these drive is the other end: CopyTextHitsIn putting the pieces
// back together over a frame's registered runs.

// A frame's text registrations, built by hand the way a paint pass builds
// them.
struct SrcDoc {
    PaintCtx ctx;

    void Run(const char* text, const SelSource* src, bool join) {
        TextHit h;
        h.bounds = {0, 0, 100, 20};
        h.text = Str((char*)text);
        h.font = 14;
        h.maxW = 100;
        h.docOff = ctx.textDocLen;
        h.src = src;
        h.join = join;
        VecAppend(ctx.texts, h);
        // The gap of one between runs, which is what the copier's document
        // order leaves room for.
        ctx.textDocLen += len(h.text) + 1;
    }

    // An inline image: a run with no text of its own, holding one place in
    // the document order.
    void Image(const SelSource* src, bool join) {
        TextHit h;
        h.bounds = {0, 0, 20, 20};
        h.font = 14;
        h.docOff = ctx.textDocLen;
        h.src = src;
        h.join = join;
        h.atom = true;
        VecAppend(ctx.texts, h);
        ctx.textDocLen += 1;
    }
};

// The whole document, copied in `fmt`.
static TempStr SrcCopyTemp(SrcDoc* d, SelectionFormat fmt) {
    TempStr buf = AllocStrTemp(511);
    // One short of the gap after the last run, so nothing reaches past it.
    int n = CopyTextHitsIn(&d->ctx, 0, d->ctx.textDocLen - 1, -1, buf.s,
                           len(buf) + 1, fmt);
    buf.len = n;
    return buf;
}

static TempStr SrcRangeCopyTemp(SrcDoc* d, int start, int end,
                                SelectionFormat fmt = SelectionFormat::Source) {
    TempStr buf = AllocStrTemp(511);
    buf.len = CopyTextHitsIn(&d->ctx, start, end, -1, buf.s, len(buf) + 1, fmt);
    return buf;
}

// A mark group split over several word elements wraps once, not per word —
// which is what reconstruct_markdown gets from walking mark ranges rather
// than words.
// source_across_styles_*: rendered text inside one style, source once the
// selection takes in a second mark group, a second block, or an object.
// The run copier does not add the paragraph newline document.selected_text
// appends; a single style matches Plain, and several match Source.
static void TestSourceAcrossStyles() {
    SelBlock para = {};
    SelSource plain = {{}, {}, &para};
    SelSource bold = {StrL("**"), StrL("**"), &para};
    SrcDoc d;
    d.Run("This has ", &plain, false);
    d.Run("bold", &bold, true);
    d.Run(" text.", &plain, true);
    utassert(base::StrEq(SrcCopyTemp(&d, SelectionFormat::SourceAcrossStyles),
                         SrcCopyTemp(&d, SelectionFormat::Source)));
    // "bold" sits at document offset 10, after "This has " and its gap.
    utassert(base::StrEq(
        SrcRangeCopyTemp(&d, 10, 14, SelectionFormat::SourceAcrossStyles),
        StrL("bold")));
    utassert(base::StrEq(SrcRangeCopyTemp(&d, 10, 14), StrL("**bold**")));
    utassert(base::StrEq(
        SrcRangeCopyTemp(&d, 0, 9, SelectionFormat::SourceAcrossStyles),
        StrL("This has ")));
    utassert(base::StrEq(
        SrcRangeCopyTemp(&d, 5, 12, SelectionFormat::SourceAcrossStyles),
        SrcRangeCopyTemp(&d, 5, 12)));

    SelSource link = {StrL("["), StrL("](https://example.com)"), &para};
    SrcDoc linked;
    linked.Run("the docs", &link, false);
    utassert(
        base::StrEq(SrcCopyTemp(&linked, SelectionFormat::SourceAcrossStyles),
                    StrL("the docs")));

    SelBlock head = {StrL("## "), {}, {}, false, {}};
    SelSource title = {{}, {}, &head};
    SrcDoc heading;
    heading.Run("Title", &title, false);
    utassert(
        base::StrEq(SrcCopyTemp(&heading, SelectionFormat::SourceAcrossStyles),
                    StrL("Title")));

    SelBlock fence = {StrL("```rust\n"), StrL("\n```"), {}, false, {}};
    SelSource code = {{}, {}, &fence};
    SrcDoc fenced;
    fenced.Run("let a = 1;", &code, false);
    utassert(
        base::StrEq(SrcCopyTemp(&fenced, SelectionFormat::SourceAcrossStyles),
                    StrL("let a = 1;")));

    SelBlock item = {StrL("- "), {}, StrL("  "), false, {}};
    SelSource one = {{}, {}, &item};
    SrcDoc single;
    single.Run("one", &one, false);
    utassert(
        base::StrEq(SrcCopyTemp(&single, SelectionFormat::SourceAcrossStyles),
                    StrL("one")));
    SelBlock item2 = {StrL("- "), {}, StrL("  "), false, {}};
    SelSource two = {{}, {}, &item2};
    SrcDoc both;
    both.Run("one", &one, false);
    both.Run("two", &two, false);
    utassert(
        base::StrEq(SrcCopyTemp(&both, SelectionFormat::SourceAcrossStyles),
                    SrcCopyTemp(&both, SelectionFormat::Source)));

    SelSource words = {{}, {}, &para};
    SelSource img = {StrL("$x$"), {}, &para};
    SrcDoc object;
    object.Image(&img, false);
    // A lone image occupies one document slot. The whole-document copy stops
    // one short of the gap after the last run, which would be an empty range.
    utassert(base::StrEq(
        SrcRangeCopyTemp(&object, 0, 1, SelectionFormat::SourceAcrossStyles),
        StrL("$x$")));
    object.Run(" after", &words, true);
    utassert(
        base::StrEq(SrcCopyTemp(&object, SelectionFormat::SourceAcrossStyles),
                    SrcCopyTemp(&object, SelectionFormat::Source)));
}

static void TestSourceMarks() {
    SelBlock para = {};
    SelSource bold = {StrL("**"), StrL("**"), &para};
    SelSource plain = {{}, {}, &para};
    SrcDoc d;
    d.Run("one ", &bold, false);
    d.Run("two ", &bold, true);
    d.Run("three", &plain, true);
    utassert(base::StrEq(SrcCopyTemp(&d, SelectionFormat::Source),
                         StrL("**one two **three")));
    // The same runs in Plain are the text as rendered, on one line: a
    // paragraph is one InlineState.text in Rust however it is copied.
    utassert(base::StrEq(SrcCopyTemp(&d, SelectionFormat::Plain),
                         StrL("one two three")));
}

// node.rs paragraph_selected_source_keeps_overlapping_marks. A longer mark
// stays outside the shorter one, and each byte is copied once.
static void OverlappingMarksCopyOnce() {
    App* app = TestAppNew();
    auto entity = EntityNew<ScriptTextView>(app);
    ScriptTextView* view = entity.Get(app);
    view->markdown = true;
    view->source = StrL("~~<u>ab</u>cd~~\n\n**bold `code`**");
    Window* win = TestWindowOpen(app, entity, 480, 200);
    TestDraw(win);
    const TextHit* strike = nullptr;
    const TextHit* bold = nullptr;
    const TextHit* code = nullptr;
    for (const TextHit& hit : win->paint.texts) {
        if (!strike && StrContains(hit.text, StrL("abcd"))) {
            strike = &hit;
        }
        if (!bold && StrContains(hit.text, StrL("bold"))) {
            bold = &hit;
        }
        if (StrContains(hit.text, StrL("code"))) {
            code = &hit;
        }
    }
    auto copyRange = [&](const TextHit* from, const TextHit* to) -> TempStr {
        if (!from || !to) {
            return {};
        }
        char buf[128];
        int n = CopyTextHitsIn(&win->paint, from->docOff,
                               to->docOff + len(to->text), -1, buf,
                               (int)sizeof(buf), SelectionFormat::Source);
        return StrDupTemp(Str(buf, n));
    };
    utassert(strike &&
             base::StrEq(copyRange(strike, strike), StrL("~~<u>ab</u>cd~~")));
    utassert(bold && code &&
             base::StrEq(copyRange(bold, code), StrL("**bold `code`**")));
    TestAppFree(app);
}

// node.rs blockquote_selected_source_keeps_paragraphs_apart: the quoted blank
// line stays between the blocks of a quote or a surface, and not between the
// blocks of a list in one.
static void QuoteSourceKeepsParagraphsApart() {
    App* app = TestAppNew();
    auto entity = EntityNew<ScriptTextView>(app);
    ScriptTextView* view = entity.Get(app);
    view->markdown = true;
    Window* win = TestWindowOpen(app, entity, 480, 400);
    for (const char* source :
         {"> first paragraph\n>\n> second paragraph",
          "> outer\n>\n> > first\n> >\n> > second\n>\n> last",
          "> intro\n>\n> - one\n> - two\n>\n> outro"}) {
        view->source = Str(source);
        TestDraw(win);
        TestDraw(win);
        int count = len(win->paint.texts);
        utassert(count > 1);
        if (count < 2) continue;
        const TextHit& last = win->paint.texts[count - 1];
        char buf[256];
        int n = CopyTextHitsIn(&win->paint, win->paint.texts[0].docOff,
                               last.docOff + len(last.text), -1, buf,
                               (int)sizeof(buf), SelectionFormat::Source);
        utassert(StrEq(Str(buf, n), Str(source)));
    }
    TestAppFree(app);
}

// node.rs code_with_backticks_is_copied_as_the_same_code.
static void CodeWithBackticksIsCopiedAsTheSameCode() {
    App* app = TestAppNew();
    auto entity = EntityNew<ScriptTextView>(app);
    ScriptTextView* view = entity.Get(app);
    view->markdown = true;
    Window* win = TestWindowOpen(app, entity, 480, 400);
    for (const char* source : {"````md\nRun it:\n\n```sh\nls\n```\n````",
                               "``a`b``", "```a``b`c```", "`` `ls` ``"}) {
        view->source = Str(source);
        TestDraw(win);
        TestDraw(win);
        int count = len(win->paint.texts);
        utassert(count > 0);
        if (!count) continue;
        const TextHit& last = win->paint.texts[count - 1];
        char buf[256];
        int n = CopyTextHitsIn(&win->paint, win->paint.texts[0].docOff,
                               last.docOff + len(last.text), -1, buf,
                               (int)sizeof(buf), SelectionFormat::Source);
        utassert(StrEq(Str(buf, n), Str(source)));
        Arena* a = ArenaNew();
        utassert(StrEq(MdToMarkdown(a, MdParse(a, Str(source))), Str(source)));
        ArenaDelete(a);
    }
    TestAppFree(app);
}

// reconstruct_markdown: a partial selection inside a marked run still wraps
// the slice.
static void TestSourcePartialMark() {
    SelBlock para = {};
    SelSource bold = {StrL("**"), StrL("**"), &para};
    SrcDoc d;
    d.Run("bold", &bold, false);
    utassert(base::StrEq(SrcRangeCopyTemp(&d, 1, 3), StrL("**ol**")));
}

// reconstruct_markdown_emits_unmarked_text_verbatim, and a link's tail.
static void TestSourceCodeAndLink() {
    SelBlock para = {};
    SelSource plain = {{}, {}, &para};
    SelSource code = {StrL("`"), StrL("`"), &para};
    SelSource link = {StrL("["), StrL("](https://x.dev)"), &para};
    SrcDoc d;
    d.Run("a ", &plain, false);
    d.Run("b", &code, true);
    d.Run(" c ", &plain, true);
    d.Run("home", &link, true);
    utassert(base::StrEq(SrcCopyTemp(&d, SelectionFormat::Source),
                         StrL("a `b` c [home](https://x.dev)")));
}

// A selected heading round-trips with its marker, and the paragraph under it
// starts a line of its own.
static void TestSourceHeading() {
    SelBlock head = {StrL("## "), {}, {}, false, {}};
    SelBlock para = {};
    SelSource h = {{}, {}, &head};
    SelSource p = {{}, {}, &para};
    SrcDoc d;
    d.Run("Title", &h, false);
    d.Run("body", &p, false);
    utassert(base::StrEq(SrcCopyTemp(&d, SelectionFormat::Source),
                         StrL("## Title\nbody")));
    utassert(base::StrEq(SrcCopyTemp(&d, SelectionFormat::Plain),
                         StrL("Title\nbody")));
}

// Every line of a blockquote carries its prefix, including the ones inside a
// run that holds its own line breaks.
static void TestSourceBlockquote() {
    SelBlock q1 = {StrL("> "), {}, StrL("> "), false, {}};
    SelBlock q2 = {StrL("> "), {}, StrL("> "), false, {}};
    SelSource a = {{}, {}, &q1};
    SelSource b = {{}, {}, &q2};
    SrcDoc d;
    d.Run("first", &a, false);
    d.Run("second\nthird", &b, false);
    utassert(base::StrEq(SrcCopyTemp(&d, SelectionFormat::Source),
                         StrL("> first\n> second\n> third")));
}

// code_block.selected_source: the code comes back fenced, with the block's
// language on the opening fence.
static void TestSourceCodeBlock() {
    SelBlock fence = {StrL("```rust\n"), StrL("\n```"), {}, false, {}};
    SelSource tok = {{}, {}, &fence};
    SrcDoc d;
    d.Run("let x", &tok, false);
    d.Run(" = 1;", &tok, true);
    utassert(base::StrEq(SrcCopyTemp(&d, SelectionFormat::Source),
                         StrL("```rust\nlet x = 1;\n```")));
}

// table_selected_source: the row is piped and the alignment row follows the
// header. In Plain the cells of a row are joined with a space.
static void TestSourceTable() {
    SelBlock h0 = {StrL("| "), StrL(" "), {}, false, {}};
    SelBlock h1 = {StrL("| "), StrL(" |\n| :-- | :-: |"), {}, true, {}};
    SelBlock b0 = {StrL("| "), StrL(" "), {}, false, {}};
    SelBlock b1 = {StrL("| "), StrL(" |"), {}, true, {}};
    SelSource s0 = {{}, {}, &h0};
    SelSource s1 = {{}, {}, &h1};
    SelSource s2 = {{}, {}, &b0};
    SelSource s3 = {{}, {}, &b1};
    SrcDoc d;
    d.Run("Name", &s0, false);
    d.Run("Qty", &s1, false);
    d.Run("Nut", &s2, false);
    d.Run("3", &s3, false);
    utassert(base::StrEq(SrcCopyTemp(&d, SelectionFormat::Source),
                         StrL("| Name | Qty |\n| :-- | :-: |\n| Nut | 3 |")));
    utassert(base::StrEq(SrcCopyTemp(&d, SelectionFormat::Plain),
                         StrL("Name Qty\nNut 3")));
}

// node.rs a_copied_table_keeps_a_pipe_inside_its_cell. The row a source copy
// writes escapes the pipe, so `A | B` stays one cell.
static void ACopiedTableKeepsAPipeInsideItsCell() {
    SelBlock h0 = {StrL("| "), StrL(" "), {}, false, {}};
    SelBlock h1 = {StrL("| "), StrL(" |\n| :-- | :-- |"), {}, true, {}};
    SelBlock b0 = {StrL("| "), StrL(" "), {}, false, {}};
    SelBlock b1 = {StrL("| "), StrL(" |"), {}, true, {}};
    h0.tableCell = h1.tableCell = b0.tableCell = b1.tableCell = true;
    SelSource s0 = {{}, {}, &h0};
    SelSource s1 = {{}, {}, &h1};
    SelSource s2 = {{}, {}, &b0};
    SelSource s3 = {{}, {}, &b1};
    SrcDoc d;
    d.Run("Type", &s0, false);
    d.Run("Means", &s1, false);
    d.Run("A | B", &s2, false);
    d.Run("either", &s3, false);
    utassert(base::StrEq(
        SrcCopyTemp(&d, SelectionFormat::Source),
        StrL("| Type | Means |\n| :-- | :-- |\n| A \\| B | either |")));
    utassert(base::StrEq(SrcCopyTemp(&d, SelectionFormat::Plain),
                         StrL("Type Means\nA | B either")));
}

// A list item's marker is the markdown one, not the bullet glyph it draws
// with, and the lines under it are indented by the marker's width.
static void TestSourceList() {
    SelBlock item = {StrL("- "), {}, StrL("  "), false, {}};
    SelBlock nested = {StrL("  - "), {}, StrL("    "), false, {}};
    SelSource a = {{}, {}, &item};
    SelSource b = {{}, {}, &nested};
    SrcDoc d;
    d.Run("first", &a, false);
    d.Run("under", &b, false);
    utassert(base::StrEq(SrcCopyTemp(&d, SelectionFormat::Source),
                         StrL("- first\n  - under")));
}

// A task list item: list_selected_source puts the checkbox after the marker
// and indents the lines under it by the marker alone, so the `[x] ` stays on
// the first line.
static void TestSourceTaskList() {
    SelBlock done = {StrL("- [x] "), {}, StrL("  "), false, {}};
    SelBlock todo = {StrL("- [ ] "), {}, StrL("  "), false, {}};
    SelSource a = {{}, {}, &done};
    SelSource b = {{}, {}, &todo};
    SrcDoc d;
    d.Run("shipped", &a, false);
    d.Run("pending", &b, false);
    utassert(base::StrEq(SrcCopyTemp(&d, SelectionFormat::Source),
                         StrL("- [x] shipped\n- [ ] pending")));
    // The rendered text is the item's words: the checkbox is drawn, not
    // written.
    utassert(base::StrEq(SrcCopyTemp(&d, SelectionFormat::Plain),
                         StrL("shipped\npending")));
}

// node.rs selected_source: an inline image is emitted when the selection runs
// into it — the run before it selected to its end, the run after it from its
// beginning — and copies as nothing in Plain, since Paragraph::text lays the
// children's text end to end and an image child has none.
static void TestSourceImage() {
    SelBlock para = {};
    SelSource plain = {{}, {}, &para};
    SelSource img = {StrL("![alt](a.png)"), {}, &para};
    SrcDoc d;
    d.Run("see ", &plain, false);
    d.Image(&img, true);
    d.Run(" now", &plain, true);
    utassert(base::StrEq(SrcCopyTemp(&d, SelectionFormat::Source),
                         StrL("see ![alt](a.png) now")));
    utassert(
        base::StrEq(SrcCopyTemp(&d, SelectionFormat::Plain), StrL("see  now")));
    // Stopping at the end of the run before it still reaches it: the run
    // after has nothing selected in it, which is the trailing case.
    utassert(
        base::StrEq(SrcRangeCopyTemp(&d, 0, 4), StrL("see ![alt](a.png)")));
    // Stopping short of that end does not.
    utassert(base::StrEq(SrcRangeCopyTemp(&d, 0, 2), StrL("se")));
    // Nor does a selection that starts after the picture.
    utassert(base::StrEq(SrcRangeCopyTemp(&d, 6, 10), StrL(" now")));
}

// The two ends of the same rule: a paragraph that begins or ends with an
// image has no run on that side, and that counts as reaching it.
static void TestSourceImageAtTheEnds() {
    SelBlock para = {};
    SelSource plain = {{}, {}, &para};
    SelSource img = {StrL("![alt](a.png)"), {}, &para};
    // Leading: selecting the words after the picture takes the picture.
    SrcDoc lead;
    lead.Image(&img, false);
    lead.Run(" now", &plain, true);
    utassert(
        base::StrEq(SrcRangeCopyTemp(&lead, 1, 5), StrL("![alt](a.png) now")));
    // Trailing: selecting the words before it does too.
    SrcDoc tail;
    tail.Run("see ", &plain, false);
    tail.Image(&img, true);
    utassert(
        base::StrEq(SrcRangeCopyTemp(&tail, 0, 4), StrL("see ![alt](a.png)")));
    // A picture with no words either side is the whole paragraph, and Rust
    // emits nothing for such a paragraph: it is the document walk that takes
    // it when what encloses it is selected. Here that is the selection having
    // run past the place it sits in.
    SelBlock next = {};
    SelSource below = {{}, {}, &next};
    SrcDoc lone;
    lone.Image(&img, false);
    lone.Run("after", &below, false);
    utassert(base::StrEq(SrcCopyTemp(&lone, SelectionFormat::Source),
                         StrL("![alt](a.png)\nafter")));
    // The paragraph below it on its own leaves it behind.
    utassert(base::StrEq(SrcRangeCopyTemp(&lone, 1, 6), StrL("after")));
}

// A run that names no source — everything outside a TextView — copies as its
// own text in both formats, one run per line, which is what the copier did
// before there was a second format at all.
static void TestSourceIgnoresPlainRuns() {
    SrcDoc d;
    d.Run("hello", nullptr, false);
    d.Run("world", nullptr, false);
    utassert(base::StrEq(SrcCopyTemp(&d, SelectionFormat::Source),
                         StrL("hello\nworld")));
    utassert(base::StrEq(SrcCopyTemp(&d, SelectionFormat::Plain),
                         StrL("hello\nworld")));
}

#if GPUI_MARKDOWN_FULL

// `Table::to_markdown`, which gpui-kit b1e78a51 fixed on its way to the
// table_actions hook: it used to join cells straight out of the paragraph
// writer -- which trails a blank line -- and emit no outer pipes, so a
// single-column table did not round-trip as GFM.
static void TestTableToMarkdown(Arena* a) {
    MdNode* doc = MdParse(a, StrL("| a | b |\n| --- | ---: |\n| 1 | 2 |\n"));
    MdNode* table = Child(doc, 0);
    utassert(table && table->kind == MdKind::Table);
    utassert(base::StrEq(MdTableToMarkdown(a, table),
                         StrL("| a | b |\n| --- | ---: |\n| 1 | 2 |\n")));

    // One column, which is the shape that was not valid GFM before.
    MdNode* one = Child(MdParse(a, StrL("| only |\n| --- |\n| x |\n")), 0);
    utassert(one && one->kind == MdKind::Table);
    Str md1 = MdTableToMarkdown(a, one);
    utassert(base::StrEq(md1, StrL("| only |\n| --- |\n| x |\n")));
    // And it parses back to the table it came from.
    MdNode* again = Child(MdParse(a, md1), 0);
    utassert(again && again->kind == MdKind::Table);
    utassert(Children(again) == Children(one));

    // node.rs table_to_markdown_keeps_every_style_of_a_cell.
    for (const char* cell :
         {"[**bold link**](https://example.com)", "***bold italic***",
          "~~**gone**~~", "see **bold with `code`** and *more*",
          "[link](https://example.com \"Title\")", "a\\|b"}) {
        Str source = StrDup(
            a, fmt("| %s | b |\n| :--- | :--- |\n| c | d |\n", Str(cell)));
        utassert(
            StrEq(MdTableToMarkdown(a, Child(MdParse(a, source), 0)), source));
    }

    // Alignment rides in the delimiter row, column by column.
    MdNode* aligned = Child(
        MdParse(a, StrL("| l | c | r |\n| :-- | :-: | --: |\n| 1 | 2 | 3 |\n")),
        0);
    utassert(base::StrEq(
        MdTableToMarkdown(a, aligned),
        StrL("| l | c | r |\n| :--- | :---: | ---: |\n| 1 | 2 | 3 |\n")));
}

#endif // GPUI_MARKDOWN_FULL

static int CountByte(Str s, char needle) {
    int n = 0;
    for (int i = 0; i < len(s); i++) {
        n += s.s[i] == needle ? 1 : 0;
    }
    return n;
}

static int gTableActionCols = 0;
static int gTableActionRows = 0;

static El* CaptureLargeTable(Ctx* cx, void* data, const TableData* table) {
    (void)cx;
    (void)data;
    gTableActionCols = table->cols;
    gTableActionRows = table->rowCount;
    return nullptr;
}

static bool NeverClaimPlugin(Ctx* cx, MdNode* node, Str text, void* data,
                             MdPluginNode* out) {
    (void)cx;
    (void)node;
    (void)text;
    (void)data;
    (void)out;
    return false;
}

static El* NeverRenderPlugin(Ctx* cx, const MdPluginNode* node, void* data) {
    (void)cx;
    (void)node;
    (void)data;
    return nullptr;
}

static int ElementTextBytes(El* e) {
    int n = e ? len(e->text) : 0;
    for (El* child = e ? e->first : nullptr; child; child = child->next) {
        n += ElementTextBytes(child);
    }
    return n;
}

static Str HtmlTableSource(int rows, int cols) {
    StrBuilder source;
    source.Append(StrL("<table>"));
    for (int r = 0; r < rows; r++) {
        source.Append(StrL("<tr>"));
        for (int c = 0; c < cols; c++) {
            source.Append(r == 0 ? StrL("<th>x</th>") : StrL("<td>x</td>"));
        }
        source.Append(StrL("</tr>"));
    }
    source.Append(StrL("</table>"));
    return source.TakeStr();
}

static void TestTextCollectionsGrowWithTheDocument(Arena* a) {
    Ctx cx = {};
    App app;
    cx.app = &app;
    cx.a = a;

    TextView* plugins = TextView::New(&cx, StrL("plain"));
    for (int i = 0; i < 20; i++) {
        plugins->Plugin(StrL("test"), &NeverClaimPlugin, &NeverRenderPlugin,
                        (void*)(int64_t)(i + 1));
    }
    utassert(len(plugins->plugins) == 20);
    utassert(plugins->plugins[19].data == (void*)(int64_t)20);

    // A marked word and a highlighted code token both used 512-byte scratch
    // arrays. Render enough bytes to cross those arrays and count the text in
    // the resulting element tree.
    StrBuilder markedSource;
    markedSource.Append(StrL("<p><b>"));
    for (int i = 0; i < 700; i++) {
        markedSource.Append(StrL("x"));
    }
    markedSource.Append(StrL("</b></p>"));
    Str marked = markedSource.TakeStr();
    El* markedEl = TextView::NewHtml(&cx, marked)->IntoEl();
    utassert(ElementTextBytes(markedEl) == 700);
    StrFree(marked);

    StrBuilder codeSource;
    codeSource.Append(StrL("<pre><code class='language-cpp'>"));
    for (int i = 0; i < 700; i++) {
        codeSource.Append(StrL("x"));
    }
    codeSource.Append(StrL("</code></pre>"));
    Str code = codeSource.TakeStr();
    El* codeEl = TextView::NewHtml(&cx, code)->IntoEl();
    // The fence's language is painted beside the code ("cpp"), so the tree
    // holds the 700 source bytes plus that label.
    utassert(ElementTextBytes(codeEl) == 703);
    StrFree(code);

    // Forty columns cross the old column cap; seventy rows also cross the
    // old table-actions cell cap. Serialization and rendering see all of it.
    Str tableSource = HtmlTableSource(70, 40);
    MdNode* table = Child(HtmlParse(a, tableSource), 0);
    utassert(table && table->kind == MdKind::Table);
    utassert(Children(Child(table, 0)) == 40);
    Str markdown = MdTableToMarkdown(a, table);
    utassert(CountByte(markdown, '|') == 41 * 71);

    gTableActionCols = 0;
    gTableActionRows = 0;
    TextView::NewHtml(&cx, tableSource)
        ->TableActions(&CaptureLargeTable)
        ->IntoEl();
    utassert(gTableActionCols == 40);
    utassert(gTableActionRows == 69);
    StrFree(tableSource);
}

// with_heading(|_| StyleRefinement::default().text_size(px(14.))), and the
// same at 28.
static uint32_t Heading14(uint8_t, gpui::Style* out, void*) {
    out->fontSize = 14;
    return StyleFieldFontSize;
}

static uint32_t Heading28(uint8_t, gpui::Style* out, void*) {
    out->fontSize = 28;
    return StyleFieldFontSize;
}

// A second callback with the same answer, so equality cannot treat it as
// the shared one. `data` counts evaluations when it is an int*.
static uint32_t Heading14Other(uint8_t, gpui::Style* out, void*) {
    out->fontSize = 14;
    return StyleFieldFontSize;
}

static uint32_t Heading14Counted(uint8_t, gpui::Style* out, void* data) {
    if (data) *(int*)data += 1;
    out->fontSize = 14;
    return StyleFieldFontSize;
}

static uint32_t HeadingDiffersAtLevel6(uint8_t level, gpui::Style* out, void*) {
    out->fontSize = level == 6 ? 28.f : 14.f;
    return StyleFieldFontSize;
}

static void TestSourceShapedTextValues(Arena* a) {
    TextMark mark;
    mark.Bold().Italic().Code().Underline();
    TextMark more;
    LinkMark link;
    link.url = StrL("https://example.com");
    more.Strikethrough().Highlight(Rgba8(1, 2, 3, 255)).Link(link);
    mark.Merge(more);
    utassert(mark.bold && mark.italic && mark.code && mark.underline);
    utassert(mark.strikethrough && mark.hasHighlight && mark.hasLink);
    utassert(base::StrEq(mark.link.url, StrL("https://example.com")));

    ImageNode image;
    image.alt = StrL("fallback");
    utassert(base::StrEq(image.Title(a), StrL("fallback")));
    image.title = StrL("title");
    utassert(base::StrEq(image.Title(a), StrL("title")));

    MarkdownNode node = MarkdownNode::New(StrL("demo"), &image);
    node.Text(StrL("plain")).Markdown(StrL("**plain**"));
    utassert(base::StrEq(node.ToMarkdown(), StrL("**plain**")));
    node.markdown = {};
    utassert(base::StrEq(node.ToMarkdown(), StrL("plain")));

    TextViewStyle base = TextViewStyle::Default();
    TextViewStyle same = TextViewStyle::Default();
    utassert(base.Equals(same));
    // selection_layout_fingerprint_covers_callback_table_and_theme_fields and
    // cloning_preserves_the_same_heading_callback_fingerprint: a heading
    // callback is compared by what it answers.
    same.WithHeading(&Heading14);
    utassert(!base.Equals(same));
    base.WithHeading(&Heading14);
    utassert(base.Equals(same));
    TextViewStyle copy = same;
    utassert(copy.Equals(same));
    same.WithHeading(&Heading28);
    utassert(!base.Equals(same));

    // heading_equality_skips_shared_callbacks_and_compares_distinct_ones.
    int calls = 0;
    TextViewStyle shared = TextViewStyle::Default();
    shared.WithHeading(&Heading14Counted, &calls);
    TextViewStyle sharedCopy = shared;
    utassert(shared.Equals(sharedCopy));
    utassert(calls == 0);
    TextViewStyle gapped = shared;
    gapped.WithParagraphGap(shared.paragraphGap + 1.f);
    utassert(!shared.Equals(gapped));
    TextViewStyle dark = shared;
    dark.isDark = !shared.isDark;
    utassert(!shared.Equals(dark));
    utassert(calls == 0);

    TextViewStyle equal = shared;
    equal.WithHeading(&Heading14Other);
    utassert(shared.Equals(equal));
    utassert(calls == 6);

    calls = 0;
    TextViewStyle different = shared;
    different.WithHeading(&HeadingDiffersAtLevel6);
    utassert(!shared.Equals(different));
    utassert(calls == 6);

    TextViewStyle styledA = TextViewStyle::Default();
    TextViewStyle styledB = TextViewStyle::Default();
    gpui::Style codeA;
    gpui::Style codeB;
    codeA.bg = Rgb(10, 20, 30);
    codeB.bg = codeA.bg;
    codeB.fontSize = 99;
    styledA.WithCodeBlock(codeA, StyleFieldBg);
    styledB.WithCodeBlock(codeB, StyleFieldBg);
    utassert(styledA.Equals(styledB));
    codeB.bg = Rgb(30, 20, 10);
    styledB.WithCodeBlock(codeB, StyleFieldBg);
    utassert(!styledA.Equals(styledB));

    // style.rs: the default has no table-row hover, and setting one changes
    // equality. Rust's red.
    TextViewStyle noHover = TextViewStyle::Default();
    utassert(!noHover.hasTableRowHover);
    TextViewStyle rowHover = TextViewStyle::Default();
    Rgba red = RgbaHex(0xff0000);
    rowHover.WithTableRowHover(red);
    utassert(rowHover.hasTableRowHover);
    utassert(rowHover.tableRowHover.r == red.r &&
             rowHover.tableRowHover.g == red.g &&
             rowHover.tableRowHover.b == red.b &&
             rowHover.tableRowHover.a == red.a);
    utassert(!noHover.Equals(rowHover));

    gpui::Style head;
    head.color = Rgb(1, 2, 3);
    styledA = TextViewStyle::Default();
    styledB = TextViewStyle::Default();
    styledA.WithTableHead(head, StyleFieldColor);
    utassert(!styledA.Equals(styledB));
    styledB.WithTableHead(head, StyleFieldColor);
    utassert(styledA.Equals(styledB));
}

static void TestHtmlMinifier(Arena* a) {
    Minifier minifier;
    utassert(base::StrEq(
        minifier.WriteCollapseWhitespace(a, StrL(" x   \n  \t y  ")),
        StrL(" x y ")));
    minifier.precedingWhitespace = true;
    utassert(base::StrEq(minifier.WriteCollapseWhitespace(a, StrL("   x")),
                         StrL("x")));

    minifier = {};
    minifier.OmitDoctype();
    Str minified =
        minifier.Minify(a, StrL("<!doctype html><p> a   b </p><!-- gone -->"
                                "<pre> x   y </pre>"));
    utassert(base::StrEq(minified, StrL("<p> a b <pre> x   y </pre>")));
    minifier = {};
    minifier.PreserveComments();
    utassert(base::StrEq(minifier.Minify(a, StrL("<p>x</p><!-- keep -->")),
                         StrL("<p>x</p><!-- keep -->")));
}

// html5minify/mod.rs test_minify: content after a paragraph stays outside it.
static void HtmlMinifierKeepsParagraphEndsBeforeContent(Arena* a) {
    struct Case {
        Str input;
        Str expected;
        bool preserveComments = false;
    };
    const Case cases[] = {
        {StrL("<p>A</p>B"), StrL("<p>A</p>B")},
        {StrL("<p>A</p>B<div>C</div>"), StrL("<p>A</p>B<div>C</div>")},
        {StrL("<p>A</p> <div>C</div>"), StrL("<p>A<div>C</div>")},
        {StrL("<p>A</p><!--x--><div>C</div>"),
         StrL("<p>A</p><!--x--><div>C</div>"), true},
        {StrL("<p>A</p><!--x--><div>C</div>"), StrL("<p>A<div>C</div>")},
        {StrL("<p>A</p><!--x--> <div>C</div>"), StrL("<p>A<div>C</div>")},
        {StrL("<p>A</p>"), StrL("<p>A")},
        // The end tag stays when the paragraph ends a parent the parser
        // closes it out of. A plain parent, and a dropped trailing space
        // inside one, still omit it.
        {StrL("<a><p>A</p></a>"), StrL("<a><p>A</p></a>")},
        {StrL("<a><p>A</p> </a>"), StrL("<a><p>A</p></a>")},
        {StrL("<my-widget><p>A</p></my-widget>B"),
         StrL("<my-widget><p>A</p></my-widget>B")},
        {StrL("<div><p>A</p></div>"), StrL("<div><p>A</div>")},
        // The same rule for the other optional end tags: a tag that does
        // not close the element keeps its end tag.
        {StrL("<ul><li>A</li><div>B</div></ul>"),
         StrL("<ul><li>A</li><div>B</div></ul>")},
        {StrL("<ul><li>A</li><span>B</span></ul>"),
         StrL("<ul><li>A</li><span>B</span></ul>")},
        {StrL("<dl><dt>A</dt><p>B</p></dl>"), StrL("<dl><dt>A</dt><p>B</dl>")},
        {StrL("<ul><li>A</li><!--x--><li>B</li></ul>"),
         StrL("<ul><li>A</li><!--x--><li>B</ul>"), true},
        {StrL("<ul><li>A</li><!--x--><li>B</li></ul>"),
         StrL("<ul><li>A<li>B</ul>")},
        {StrL("<ul><li>A</li><li>B</li></ul>"), StrL("<ul><li>A<li>B</ul>")},
        {StrL("<dl><dt>A</dt><dd>B</dd></dl>"), StrL("<dl><dt>A<dd>B</dl>")},
        {StrL("<table><thead><tr><th>A</th></tr></thead><tbody><tr><td>B</"
              "td></tr></tbody></table>"),
         StrL("<table><thead><tr><th>A<tbody><tr><td>B</table>")},
    };
    for (const Case& test : cases) {
        Minifier minifier;
        minifier.OmitDoctype().PreserveComments(test.preserveComments);
        utassert(StrEq(minifier.Minify(a, test.input), test.expected));
    }
}

// html5minify/mod.rs test_unquoted_attribute_values_escape_markup.
static void HtmlMinifierEscapesMarkupInUnquotedAttributes(Arena* a) {
    Minifier minifier;
    minifier.OmitDoctype();
    utassert(StrEq(minifier.Minify(a, StrL("<a href=\"x&amp;amp;y\">x</a>")),
                   StrL("<a href=x&#38;amp;y>x</a>")));
    utassert(StrEq(minifier.Minify(a, StrL("<a title=\"a&lt;b&gt;c\">x</a>")),
                   StrL("<a title=a&lt;b&gt;c>x</a>")));
}

// html5minify: an image with a source is content, so the space after it stays.
static void HtmlMinifierKeepsTheSpaceAfterAnImage(Arena* a) {
    Minifier minifier;
    minifier.OmitDoctype();
    Str minified = minifier.Minify(
        a, StrL("One <a href=\"x\"><img src=\"a.png\"></a> two"));
    utassert(StrFind(minified, StrL(" two")) >= 0);
    utassert(StrFind(minified, StrL("</a>two")) < 0);
}

static int gParseTimePluginCalls = 0;
static int gParseTimeRenderCalls = 0;

static bool ParseCodeNode(const markdown::Node* source,
                          const MarkdownParseContext* context, void*,
                          MarkdownNode* out) {
    gParseTimePluginCalls++;
    if (source->kind != markdown::NodeKind::Code) return false;
    *out = MarkdownNode::New(context->Copy(StrL("code-card")));
    out->Text(context->Value(source, markdown::NodeStrKind::Value));
    out->Markdown(context->Copy(StrL("```demo\nclaimed\n```")));
    return true;
}

static El* RenderCodeNode(Ctx* cx, const MarkdownNode* node, void*) {
    gParseTimeRenderCalls++;
    return TextEl(cx->a, node->text);
}

static bool FindSelectionOwner(El* element, EntityId owner) {
    if (!element) return false;
    if (element->kind == ElKind::Text && element->selectionOwner == owner) {
        return true;
    }
    for (El* child = element->first; child; child = child->next) {
        if (FindSelectionOwner(child, owner)) return true;
    }
    return false;
}

static bool SameTextViewColor(Rgba a, Rgba b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

static El* FindMarkdownTableFrame(El* element, Rgba border) {
    if (!element) return nullptr;
    if (element->style.border == 1 &&
        SameTextViewColor(element->style.borderColor, border)) {
        return element;
    }
    for (El* child = element->first; child; child = child->next) {
        if (El* found = FindMarkdownTableFrame(child, border)) return found;
    }
    return nullptr;
}

// text/node.rs table_column_of_an_image_cell_fits_the_image_width.
static El* FindTableCell(El* e);
static void TableColumnOfAnImageCellFitsTheImageWidth() {
    App* app = TestAppNew();
    Window* win = new Window();
    win->app = app;
    Arena* a = ArenaNew();
    Ctx cx = {app, win, a, {}};
    const Str source = StrL(
        "<table><tr><td><img src='photo.png' width='100' height='50' "
        "alt='A picture'></td></tr></table>");
    MdNode* doc = HtmlParse(a, source);
    for (bool scroll : {false, true}) {
        El* root = TextView::New(&cx, StrL(""))
                       ->TableScroll(scroll)
                       ->RenderDocument(doc);
        El* cell = FindTableCell(root);
        utassert(cell && cell->style.maxW == 100.f + 24.f);
    }
    WindowKeyedFree(win);
    delete win;
    ArenaDelete(a);
    TestAppFree(app);
}

static void TestMarkdownTableThemeTokens() {
    App app;
    ThemeSet(&app, ThemeMode::Dark);
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    const Theme& th = ThemeNow(&app);
    // Rich text reads no theme any more: the themed palette reaches it as the
    // TextViewDefaults ThemeSet installs, and the table's header pair and
    // row rules arrive as style refinements on top of the Base defaults.
    TextViewDefaults installed = TextViewDefaults::Global(&app);
    utassert(installed.hasStyle);
    utassert(installed.HasCodeBlockHighlighter());
    utassert(installed.style.tableHeadFields != 0);
    Str source = StrL("| head | other |\n|---|---|\n| body | value |\n");

    // This structural test inspects refinements before layout applies them.
    installed.WithInheritTextColor(false).Install(&app);
    for (int scroll = 0; scroll < 2; scroll++) {
        El* rendered =
            TextView::New(&cx, source)->TableScroll(scroll != 0)->IntoEl();
        El* table = FindMarkdownTableFrame(rendered, th.border);
        utassert(table && table->style.hasBg);
        utassert(table && SameTextViewColor(table->style.bg.color,
                                            th.tokens.tableBg.color));
        El* head = table ? table->first : nullptr;
        // A scrolling table's frame is the viewport. The rows sit on the
        // track inside it, so the header is one level down from the border.
        if (head && !head->style.hasBg && head->first) {
            head = head->first;
        }
        utassert(head && head->style.hasBg && head->style.hasColor);
        // Base paints the header from the style's own code background and
        // foreground; the themed pair arrives on top of it as the
        // `table_head` refinement, which is what the façade fills in.
        utassert(head && SameTextViewColor(head->style.bg.color,
                                           installed.style.codeBackground));
        utassert(head && SameTextViewColor(head->style.color, installed.style
                                                                  .foreground));
        utassert(head && (head->StyleStates()->refineSet & StyleFieldBg) &&
                 SameTextViewColor(head->StyleStates()->refine.bg.color,
                                   th.tokens.tableHead.color));
        utassert(head && (head->StyleStates()->refineSet & StyleFieldColor) &&
                 SameTextViewColor(head->StyleStates()->refine.color,
                                   th.tableHeadFg));
        // Row rules and column rules are the style's border now, not the
        // table theme's own row border.
        utassert(head && head->style.borderB == 1 &&
                 SameTextViewColor(head->style.borderColor, th.border));
        // The column rule is the slack after the cell, outside the cell's
        // max width, the way node.rs draws the divider.
        El* divider = head && head->first ? head->first->next : nullptr;
        utassert(divider && divider->style.borderR == 1 &&
                 SameTextViewColor(divider->style.borderColor, th.border));
    }
    // The component palette installs the table-row hover.
    utassert(installed.style.hasTableRowHover);
    utassert(SameTextViewColor(installed.style.tableRowHover, th.tableHover));

    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

// text_view.rs table_body_row_under_the_pointer_takes_the_hover_background.
// Rust paints one hover quad under the pointer. This tree has no paint log,
// so the same colors are checked on the element tree before layout applies
// hover: each table frame is its own id, the header never highlights, and
// every body row carries the hover background.
struct TableHoverCounts {
    int tables = 0;
    int headers = 0;
    int bodies = 0;
    Str tableIds[4] = {};
};

static void CountTableRowHover(El* e, TableHoverCounts* counts, Rgba hover) {
    if (!e) return;
    if (e->id.s && StrStartsWith(e->id, StrL("table-"))) {
        utassert(e->clickFromPath);
        if (counts->tables < 4) {
            counts->tableIds[counts->tables] = e->id;
        }
        counts->tables++;
    }
    if (e->id.s && StrStartsWith(e->id, StrL("row-"))) {
        utassert(e->clickFromPath);
        bool header = StrEq(e->id, StrL("row-0"));
        if (header) {
            utassert(!e->style.hasHoverBg);
            counts->headers++;
        } else {
            utassert(e->style.hasHoverBg);
            utassert(SameTextViewColor(e->style.hoverBg.color, hover));
            counts->bodies++;
        }
    }
    for (El* child = e->first; child; child = child->next) {
        CountTableRowHover(child, counts, hover);
    }
}

static void TableBodyRowUnderThePointerTakesTheHoverBackground() {
    // HEAD_BACKGROUND 0x11aa77, ROW_HOVER 0x7711aa, two markdown tables.
    const Rgba kHead = RgbaHex(0x11aa77);
    const Rgba kHover = RgbaHex(0x7711aa);
    Str source = StrL(
        "| a | b |\n"
        "| --- | --- |\n"
        "| 1 | 2 |\n"
        "| 3 | 4 |\n"
        "\n"
        "| a | b |\n"
        "| --- | --- |\n"
        "| 1 | 2 |\n"
        "| 3 | 4 |\n");
    TextViewStyle style = TextViewStyle::Default();
    style.WithCodeBackground(kHead).WithTableRowHover(kHover);

    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    for (int scroll = 0; scroll < 2; scroll++) {
        El* rendered = TextView::New(&cx, source)
                           ->TableScroll(scroll != 0)
                           ->Style(style)
                           ->IntoEl();
        TableHoverCounts counts;
        CountTableRowHover(rendered, &counts, kHover);
        utassert(counts.tables == 2);
        utassert(counts.headers == 2);
        utassert(counts.bodies == 4);
        utassert(counts.tableIds[0].s && counts.tableIds[1].s);
        utassert(!StrEq(counts.tableIds[0], counts.tableIds[1]));
        utassert(StrEq(counts.tableIds[0], StrL("table-1")));
        utassert(StrEq(counts.tableIds[1], StrL("table-2")));
    }
    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

static int CountReportedLineSpans(El* e) {
    if (!e) return 0;
    int count = e->lineSpan ? 1 : 0;
    for (El* child = e->first; child; child = child->next) {
        count += CountReportedLineSpans(child);
    }
    return count;
}

static float TextViewSubtreeBottom(El* e) {
    if (!e) return 0;
    float bottom = e->y + e->h;
    for (El* child = e->first; child; child = child->next) {
        float childBottom = TextViewSubtreeBottom(child);
        if (childBottom > bottom) bottom = childBottom;
    }
    return bottom;
}

static void TestTextViewMaxLines() {
    LineSpan spans[] = {
        {0, 60, 20},
        {68, 128, 20},
    };
    float clip = 0;
    utassert(LineSafeClipBottom(spans, 2, 100, 400, &clip));
    utassert(fabsf(clip - 88) < 0.01f);
    utassert(!LineSafeClipBottom(spans, 2, 88, 400, &clip));
    utassert(LineSafeClipBottom(spans, 2, 64, 400, &clip));
    utassert(fabsf(clip - 60) < 0.01f);
    utassert(!LineSafeClipBottom(spans, 1, 200, 400, &clip));
    utassert(!LineSafeClipBottom(spans, 2, 130, 128, &clip));

    LineSpan heading[] = {{70, 98, 28}};
    utassert(!LineSafeClipBottom(heading, 1, 96, 400, &clip));
    LineSpan rows[] = {{100, 126, 26}, {135, 161, 26}};
    utassert(LineSafeClipBottom(rows, 2, 148, 400, &clip));
    utassert(fabsf(clip - 126) < 0.01f);

    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    Entity<TextViewState> state = TextViewState::Markdown(
        &app, StrL("first\n\nsecond\n\nthird\n\nfourth"));
    El* clamped = TextView::New(&cx, state)->MaxLines(2)->IntoEl();
    TextViewState* managed = state.Get(&app);
    utassert(clamped && clamped->lineClamp);
    utassert(clamped && clamped->style.overflowX == Overflow::Hidden &&
             clamped->style.overflowY == Overflow::Hidden);
    utassert(clamped &&
             fabsf(clamped->lineClampCap - 2 * 16.f * kLineHeight) < 0.01f);
    utassert(CountReportedLineSpans(clamped) == 4);
    utassert(managed && managed->maxLines == 2 && !managed->IsClamped());
    win->paint.app = &app;
    win->paint.window = win;
    const Theme& th = ThemeNow(&app);
    LayoutEl(&win->paint, clamped, 0, 0, 200, 500, th.fontSize, th.foreground);
    utassert(clamped->h <= clamped->lineClampCap + 0.01f);
    utassert(TextViewSubtreeBottom(clamped) > clamped->y + clamped->h + 1.f);

    El* scrolling =
        TextView::New(&cx, state)->MaxLines(2)->Scrollable()->IntoEl();
    utassert(scrolling && !scrolling->lineClamp);
    utassert(managed && managed->maxLines == -1);

    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

static void TestEqualBlockCountReplacementRemeasures() {
    App app;
    app.paint = PaintAppNew();
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    win->paint.pa = app.paint;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    Entity<TextViewState> state = TextViewState::Markdown(&app, StrL(""));
    LayoutCache* layout = LayoutCacheNew();
    float heights[2] = {};
    for (int pass = 0; pass < 2; pass++) {
        StrBuilder source(a);
        for (int block = 0; block < 24; block++) {
            if (block) source.Append(StrL("\n\n"));
            source.Append(fmt("Block %d: ", block + 1));
            for (int word = 0; word < (pass ? 60 : 1); word++) {
                source.Append(StrL("lorem ipsum dolor "));
            }
        }
        state.Get(&app)->SetText(source.TakeStr(), &app, win);
        RhPark();
        El* view = TextView::New(&cx, state)->IntoEl();
        LayoutEl(&win->paint, view, 0, 0, 400, 200, 16, Rgba{}, layout);
        heights[pass] = TextViewSubtreeBottom(view);
    }
    utassert(heights[0] > 0);
    utassert(heights[1] > heights[0] * 5);
    LayoutCacheFree(layout);
    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
    PaintAppFree(app.paint);
}

static void TestTextViewKeys() {
    KeymapClear();
    TextViewInitKeys();

    uint32_t context = KeyContextOf(StrL("TextView"));
    KeyChord chord = {};
    utassert(KeyChordParse(StrL("secondary-c"), &chord));
    utassert(KeymapMatch(chord, &context, 1).action == input::Copy());
    utassert(KeyChordParse(StrL("secondary-a"), &chord));
    utassert(KeymapMatch(chord, &context, 1).action == input::SelectAll());

    uint32_t other = KeyContextOf(StrL("Other"));
    utassert(KeymapMatch(chord, &other, 1).action == 0);
    KeymapClear();
}

static void TestManagedTextViewAndParseTimePlugins(Arena* a) {
    App app;
    Ctx cx = {};
    cx.app = &app;
    cx.a = a;

    Entity<TextViewState> state =
        TextViewState::Markdown(&app, StrL("```cpp\nclaimed\n```"));
    TextViewState* managed = state.Get(&app);
    utassert(managed &&
             base::StrEq(managed->Source(), StrL("```cpp\nclaimed\n```")));
    uint64_t revision = managed->revision;
    managed->PushStr(StrL("\n"), &app);
    utassert(managed->revision == revision + 1);
    utassert(managed->selectionRevision == 0);
    managed->SetText(StrL("```cpp\nclaimed\n```"), &app);
    utassert(managed->selectionRevision == 1);

    gParseTimePluginCalls = 0;
    gParseTimeRenderCalls = 0;
    El* element =
        TextView::New(&cx, state)
            ->Selectable()
            ->MarkdownBlockParser(&ParseCodeNode)
            ->MarkdownBlockRenderer(StrL("code-card"), &RenderCodeNode)
            ->IntoEl();
    utassert(gParseTimePluginCalls > 0);
    utassert(gParseTimeRenderCalls == 1);
    // The card paints "claimed", and the selection box holds the same
    // plain string for a whole-block copy.
    utassert(ElementTextBytes(element) == 14);
    El* owned = TextView::New(&cx, state)->Selectable()->IntoEl();
    utassert(FindSelectionOwner(owned, state.id));
    utassert(!UiTextViewStateCurrent(&app).IsValid());

    Window window;
    window.app = &app;
    TextHit first;
    first.text = StrL("alpha");
    first.docOff = 0;
    first.owner = state.id;
    first.bounds = {0, 0, 40, 20};
    VecAppend(window.paint.texts, first);
    TextHit other;
    other.text = StrL("other");
    other.docOff = 6;
    other.owner = EntityId{100, 1};
    other.bounds = {0, 20, 40, 20};
    VecAppend(window.paint.texts, other);
    TextHit last;
    last.text = StrL("omega");
    last.docOff = 12;
    last.owner = state.id;
    last.bounds = {0, 40, 40, 20};
    VecAppend(window.paint.texts, last);
    window.paint.textDocLen = 18;

    managed->SelectAll(&window, &app);
    utassert(managed->HasSelection(&window));
    TempStr selected = AllocStrTemp(63);
    int n =
        WindowSelectionTextForEntity(&window, state.id, selected.s,
                                     len(selected) + 1, SelectionFormat::Plain);
    utassert(base::StrEq(Str(selected.s, n), StrL("alpha\nomega")));
    managed->ClearSelection(&window, &app);
    utassert(!managed->HasSelection(&window));

    WindowSelectionFree(&window);
    VecReset(window.paint.texts);
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

// text/style.rs: default_style_is_readable_without_an_application_theme,
// from_theme_maps_base_semantic_tokens, inline_code_falls_back_to_the_code_
// background and heading_refinement_defaults_empty_and_resolves_by_level.
static uint32_t HeadingByLevel(uint8_t level, gpui::Style* out, void*) {
    if (level == 1) {
        // pt(rems(1.)).pb(rems(0.5))
        out->pad.top = 16;
        out->pad.bottom = 8;
    } else {
        out->pad.bottom = 4;
    }
    return StyleFieldPad;
}

// component text/mod.rs: legacy_heading_configuration_maps_to_base_heading_
// refinements.
static float LegacyHeadingByLevel(uint8_t level, float base, void*) {
    return base * (float)level;
}

static void TestTextViewStyleIsReadableWithoutATheme() {
    TextViewStyle style = TextViewStyle::Default();
    utassert(style.foreground.a == 255);
    utassert(style.link.a == 255);
    utassert(style.selection.a > 0);
    utassert(style.codeBackground.a > 0);
    utassert(style.border.a > 0);
    utassert(style.InlineCodeBackground().a > 0);
    utassert(style.codeBlockFields == 0);
    // The default is the light palette, not a bag of zeroes.
    utassert(
        SameTextViewColor(style.foreground, ColorTokens::Light().foreground));

    base_theme::Theme theme;
    theme.appearance = base_theme::ThemeAppearance::Dark;
    theme.tokens.colors.foreground = RgbaHex(0x112233);
    theme.tokens.colors.mutedForeground = RgbaHex(0x445566);
    theme.tokens.colors.primary = RgbaHex(0x3366ff);
    theme.tokens.colors.accent = RgbaHex(0xddeeff);
    theme.tokens.colors.border = RgbaHex(0x778899);
    theme.tokens.colors.selection = RgbaHex(0x55a0fc);
    TextViewStyle themed = TextViewStyle::FromTheme(theme);
    utassert(SameTextViewColor(themed.foreground, RgbaHex(0x112233)));
    utassert(SameTextViewColor(themed.mutedForeground, RgbaHex(0x445566)));
    utassert(SameTextViewColor(themed.link, RgbaHex(0x3366ff)));
    utassert(SameTextViewColor(themed.selection, RgbaHex(0x55a0fc)));
    utassert(SameTextViewColor(themed.codeBackground, RgbaHex(0xddeeff)));
    utassert(SameTextViewColor(themed.border, RgbaHex(0x778899)));
    utassert(themed.isDark);

    // inline_code_highlight falls back to the code background.
    TextViewStyle fallback = TextViewStyle::Default()
                                 .WithCodeBackground(RgbaHex(0x123456));
    utassert(
        SameTextViewColor(fallback.InlineCodeBackground(), RgbaHex(0x123456)));
    gpui::Style named = {};
    named.bg = Background(RgbaHex(0x654321));
    fallback.WithInlineCode(named, StyleFieldBg);
    utassert(
        SameTextViewColor(fallback.InlineCodeBackground(), RgbaHex(0x654321)));

    // The heading refinement is empty by default and resolves by level.
    TextViewStyle heading = TextViewStyle::Default();
    gpui::Style resolved;
    utassert(heading.Heading(1, &resolved) == 0);
    TextViewStyle byLevel = TextViewStyle::Default();
    byLevel.WithHeading(&HeadingByLevel);
    utassert(byLevel.Heading(1, &resolved) == StyleFieldPad);
    utassert(resolved.pad.top == 16 && resolved.pad.bottom == 8);
    utassert(byLevel.Heading(2, &resolved) == StyleFieldPad);
    utassert(resolved.pad.top == 0 && resolved.pad.bottom == 4);
    utassert(!byLevel.Equals(heading));

    // The legacy base size and resolver become a text-size refinement.
    component::TextViewHeadingCompat legacy;
    legacy.headingBaseFontSize = 10;
    legacy.headingFontSize = &LegacyHeadingByLevel;
    TextViewStyle compat = TextViewStyle::Default();
    compat.WithHeading(&component::TextViewHeadingCompatRefine, &legacy);
    utassert(compat.Heading(2, &resolved) == StyleFieldFontSize);
    utassert(resolved.fontSize == 20.f);
}

// style.rs text_color_of_a_matching_surface_only_replaces_the_body_text.
static void TextColorOfAMatchingSurfaceOnlyReplacesTheBodyText() {
    TextViewStyle style =
        TextViewStyle::FromColors(ColorTokens::Light(), false);
    Rgba destructive = ColorTokens::Light().destructive;

    TextViewStyle adapted = style.OnTextColor(destructive);
    utassert(SameTextViewColor(adapted.foreground, destructive));
    utassert(SameTextViewColor(adapted.link, style.link));
    utassert(SameTextViewColor(adapted.mutedForeground, style.mutedForeground));
    utassert(SameTextViewColor(adapted.codeBackground, style.codeBackground));
    utassert(!adapted.hasTableBackground);
    utassert(!adapted.isDark);

    // A matching surface keeps a table-row hover that was already set.
    style.WithTableRowHover(ColorTokens::Light().muted);
    TextViewStyle kept = style.OnTextColor(destructive);
    utassert(kept.hasTableRowHover);
    utassert(SameTextViewColor(kept.tableRowHover, ColorTokens::Light().muted));
}

// style.rs text_color_of_an_inverted_surface_derives_every_color_from_it.
static void TextColorOfAnInvertedSurfaceDerivesEveryColorFromIt() {
    for (int dark = 0; dark < 2; dark++) {
        ColorTokens colors = dark ? ColorTokens::Dark() : ColorTokens::Light();
        TextViewStyle style = TextViewStyle::FromColors(colors, dark != 0);
        Rgba text = colors.primaryForeground;

        TextViewStyle adapted = style.OnTextColor(text);
        utassert(SameTextViewColor(adapted.foreground, text));
        utassert(SameTextViewColor(adapted.link, text));
        utassert(SameTextViewColor(adapted.mutedForeground,
                                   RgbaOpacity(text, 0.7f)));
        utassert(SameTextViewColor(adapted.codeBackground,
                                   RgbaOpacity(text, 0.12f)));
        utassert(SameTextViewColor(adapted.InlineCodeBackground(),
                                   RgbaOpacity(text, 0.12f)));
        utassert(SameTextViewColor(adapted.border, RgbaOpacity(text, 0.2f)));
        utassert(
            SameTextViewColor(adapted.selection, RgbaOpacity(text, 0.25f)));
        utassert(adapted.hasTableBackground && adapted.tableBackground.a == 0);
        utassert((adapted.tableHeadFields & StyleFieldColor) &&
                 SameTextViewColor(adapted.tableHead.color, text));
        utassert(adapted.isDark == (dark == 0));
        // Unset stays unset. A set hover is derived at opacity 0.08.
        utassert(!adapted.hasTableRowHover);
        TextViewStyle withHover = style;
        withHover.WithTableRowHover(colors.muted);
        TextViewStyle hovered = withHover.OnTextColor(text);
        utassert(hovered.hasTableRowHover);
        utassert(
            SameTextViewColor(hovered.tableRowHover, RgbaOpacity(text, 0.08f)));
    }
}

// text_view.rs text_view_follows_the_text_color_of_its_container. Rust's
// view reads the color its container pushed on the window's text style; the
// view resolves the ancestor color during layout, without a view refinement.
struct FollowsTextColorRoot {
    Entity<gpui::TextViewState> inherited = {};
    Entity<gpui::TextViewState> explicitStyle = {};
    Rgba surfaceText = {};

    static El* Render(FollowsTextColorRoot* self, Ctx* cx) {
        gpui::Style color;
        color.color = self->surfaceText;
        return Div(cx->a)
            ->W(300)
            ->Fg(ColorTokens::Light().foreground)
            ->Child(
                Div(cx->a)
                    ->Fg(self->surfaceText)
                    ->Child(gpui::TextView::New(cx, self->inherited)->IntoEl())
                    ->Child(gpui::TextView::New(cx, self->explicitStyle)
                                ->Refine(color, StyleFieldColor)
                                ->Style(TextViewStyle::Default())
                                ->IntoEl()));
    }
};

static void TextViewFollowsTheTextColorOfItsContainer() {
    ColorTokens colors = ColorTokens::Light();
    App* app = TestAppNew();
    TextViewDefaults::New()
        .WithStyle(TextViewStyle::Default())
        .WithInheritTextColor(true)
        .Install(app);
    utassert(TextViewDefaults::Global(app).InheritTextColor());
    Entity<FollowsTextColorRoot> root = EntityNew<FollowsTextColorRoot>(app);
    root.Get(app)->inherited =
        gpui::TextViewState::Markdown(app, StrL("[link](https://a.b) `code`"));
    root.Get(app)
        ->explicitStyle = gpui::TextViewState::Markdown(app, StrL("text"));
    root.Get(app)->surfaceText = colors.primaryForeground;
    Window* win = TestWindowOpen(app, root);
    TestRunUntilParked(app);
    TestDraw(win);

    const TextViewStyle& inherited =
        root.Get(app)->inherited.Get(app)->textViewStyle;
    utassert(SameTextViewColor(inherited.foreground, colors.primaryForeground));
    utassert(SameTextViewColor(inherited.link, colors.primaryForeground));
    utassert(inherited.isDark);

    const TextViewStyle& explicitStyle =
        root.Get(app)->explicitStyle.Get(app)->textViewStyle;
    utassert(SameTextViewColor(explicitStyle.foreground, colors.foreground));
    utassert(
        SameTextViewColor(explicitStyle.link, TextViewStyle::Default().link));
    TestAppFree(app);
}

// text_view.rs: text_view_constructors_are_selectable_by_default and
// syntax_highlighting_is_opt_in.
static int gTestHighlighterCalls = 0;

static void TestHighlighter(void* data, const CodeBlock* block, Arena* a,
                            ArenaVec<CodeHighlight>* out) {
    (void)data;
    gTestHighlighterCalls++;
    CodeHighlight span;
    span.start = 0;
    span.end = block->Code().len;
    span.color = RgbaHex(0x3366ff);
    out->Append(a, span);
}

static void InheritedInvertedColorSuppressesTheDefaultHighlighter() {
    App* app = TestAppNew();
    TextViewDefaults::New()
        .WithStyle(TextViewStyle::Default())
        .WithInheritTextColor(true)
        .WithCodeBlockHighlighter(&TestHighlighter)
        .Install(app);
    auto root = EntityNew<FollowsTextColorRoot>(app);
    auto* view = root.Get(app);
    view->inherited =
        gpui::TextViewState::Markdown(app, StrL("```cpp\nint x;\n```"));
    view->explicitStyle = gpui::TextViewState::Markdown(app, StrL("plain"));
    view->surfaceText = ColorTokens::Light().primaryForeground;
    gTestHighlighterCalls = 0;
    Window* win = TestWindowOpen(app, root);
    TestRunUntilParked(app);
    TestDraw(win);
    utassert(gTestHighlighterCalls == 0);
    view->surfaceText = ColorTokens::Light().foreground;
    TestDraw(win);
    utassert(gTestHighlighterCalls > 0);
    utassert(SameTextViewColor(
        view->inherited.Get(app)->textViewStyle.foreground, view->surfaceText));
    TestAppFree(app);
}

static gpui::ImageSource BuilderResolvesTheDocumentUri(Str uri, void*) {
    return gpui::ImageSource::FromResource(uri);
}

// crates/component/src/text/mod.rs test_text_view_builder. The component
// façade is Base's TextView, so image_source is already this method.
static void BuilderTaskToggle(void*, Ctx*, const void*) {}

static void TestTextViewBuilder() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    TextView* view = TextView::New(&cx, StrL("# compatible"))
                         ->Style(TextViewStyle::Default())
                         ->Selectable(true)
                         ->Scrollable(true)
                         ->ImageSource(BuilderResolvesTheDocumentUri);
    Listener taskToggle;
    taskToggle.SetFn(BuilderTaskToggle);
    view->OnTaskToggle(taskToggle);
    utassert(view->onTaskToggle.IsValid());
    utassert(view->selectable && view->scrollable);
    utassert(view->imageSource == BuilderResolvesTheDocumentUri);
    gpui::ImageSource resolved =
        view->imageSource(StrL("images/a.png"), nullptr);
    utassert(resolved.kind == gpui::ImageSourceKind::Resource);
    utassert(StrEq(resolved.resource, "images/a.png"));
    ArenaDelete(a);
    (void)win;
}

struct ImageSourceAsked {
    int data = 0;
    int remote = 0;
};

static gpui::ImageSource KeepsDataUrls(Str uri, void* user) {
    auto* asked = (ImageSourceAsked*)user;
    if (StrStartsWith(uri, "data:")) {
        asked->data++;
        return gpui::ImageSource::FromResource(uri);
    }
    asked->remote++;
    return gpui::ImageSource::FromCustom(
        [](PaintApp*, void*, RenderImage**) { return ImageLoadState::Failed; },
        nullptr);
}

struct KeepsDataUrlsView {
    Str source;
    ImageSourceAsked asked;

    static El* Render(KeepsDataUrlsView* self, Ctx* cx) {
        return gpui::TextView::New(cx, self->source)
            ->ImageSource(&KeepsDataUrls, &self->asked)
            ->IntoEl();
    }
};

static El* FindImageEl(El* e) {
    if (!e) {
        return nullptr;
    }
    if (e->kind == ElKind::Image) {
        return e;
    }
    for (El* child = e->first; child; child = child->next) {
        if (El* found = FindImageEl(child)) {
            return found;
        }
    }
    return nullptr;
}

// text_view.rs
// image_source_that_returns_a_data_url_unchanged_keeps_it_decoded. One image
// inside a text line, one alone in its paragraph.
static void ImageSourceKeepsAnUnchangedDataUrlDecoded() {
    const char* documents[] = {
        "Inline ![dot](data:image/png;base64,"
        "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAADElEQVR4nGNgYPgPAAED"
        "AQAIicLsAAAAAElFTkSuQmCC) and ![remote](https://example.com/a.png)",
        "![dot](data:image/png;base64,"
        "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAADElEQVR4nGNgYPgPAAED"
        "AQAIicLsAAAAAElFTkSuQmCC)\n\n![remote](https://example.com/a.png)",
    };
    for (const char* document : documents) {
        App* app = TestAppNew();
        auto entity = EntityNew<KeepsDataUrlsView>(app);
        KeepsDataUrlsView* view = entity.Get(app);
        view->source = Str(document);
        Window* win = TestWindowOpen(app, entity, 480, 200);
        El* root = EntityRender(app, win, win->frameArena, entity.id);
        const RuntimeStyle& theme = RuntimeStyleNow(app);
        LayoutEl(&win->paint, root, 0, 0, 480, 200, theme.fontSize,
                 theme.foreground);
        // The resolver sees every image, and the data URL is decoded.
        utassert(view->asked.data > 0 && view->asked.remote > 0);
        El* image = FindImageEl(root);
        utassert(image && StrStartsWith(image->imageSource.resource, "data:"));
#if !GPUI_OS_WASM
        // node decodes no image, so there it always reads as failed.
        utassert(image && image->imageLoadState != ImageLoadState::Failed);
#endif
        TestAppFree(app);
    }
}

static void TestTextViewDefaultsAndOptInHighlighting() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};

    // Every constructor is selectable now; `.selectable(false)` opts out.
    utassert(TextView::New(&cx, StrL("text"))->selectable);
    utassert(TextView::NewHtml(&cx, StrL("<p>text</p>"))->selectable);
    utassert(!TextView::New(&cx, StrL("text"))->Selectable(false)->selectable);
    // The two free constructors are the same two calls.
    utassert(MarkdownView(&cx, StrL("# hi"))->selectable);
    utassert(HtmlView(&cx, StrL("<p>hi</p>"))->html);

    // Without a highlighter a fenced block is one plain run; with one, the
    // colours it answers reach the painted words.
    Str source = StrL("```rust\nfn main() {}\n```");
    gTestHighlighterCalls = 0;
    El* plain = TextView::New(&cx, source)->IntoEl();
    utassert(plain && gTestHighlighterCalls == 0);

    El* highlighted = TextView::New(&cx, source)
                          ->CodeBlockHighlighter(&TestHighlighter)
                          ->IntoEl();
    utassert(highlighted && gTestHighlighterCalls == 1);

    // TextViewDefaults installs one for every view that names none.
    TextViewDefaults::New()
        .WithCodeBlockHighlighter(&TestHighlighter)
        .Install(&app);
    utassert(TextViewDefaults::Global(&app).HasCodeBlockHighlighter());
    gTestHighlighterCalls = 0;
    El* fromDefaults = TextView::New(&cx, source)->IntoEl();
    utassert(fromDefaults && gTestHighlighterCalls == 1);

    // An installed style is what an unstyled view renders with, so a Base
    // application's link and selection colours are its own.
    TextViewStyle style = TextViewStyle::Default()
                              .WithLink(RgbaHex(0x55aaff))
                              .WithSelection(RgbaHex(0x335577));
    TextViewDefaults::New().WithStyle(style).Install(&app);
    Entity<TextViewState> state =
        TextViewState::Markdown(&app, StrL("[link](url)"));
    TextView::New(&cx, state)->IntoEl();
    TextViewState* managed = state.Get(&app);
    utassert(managed &&
             SameTextViewColor(managed->textViewStyle.link, RgbaHex(0x55aaff)));
    utassert(managed && SameTextViewColor(managed->textViewStyle.selection,
                                          RgbaHex(0x335577)));

    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

// text_view.rs request_layout: `.text_color(text_view_style.foreground())`
// on the root, then `.refine_style(&self.style)`. The view names its own
// colour, so a parent's `text_color` stops at it — a muted description
// around a markdown TextView still draws the body foreground — and only a
// colour refined onto the view itself wins.
static void TestTextViewRootNamesItsForeground() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};

    TextViewStyle style = TextViewStyle::Default()
                              .WithForeground(RgbaHex(0x112233));
    El* view = TextView::New(&cx, StrL("plain words"))
                   ->Selectable(false)
                   ->Style(style)
                   ->IntoEl();
    utassert(view && view->style.hasColor &&
             SameTextViewColor(view->style.color, RgbaHex(0x112233)));

    gpui::Style muted = {};
    muted.color = RgbaHex(0x445566);
    muted.hasColor = true;
    El* refined = TextView::New(&cx, StrL("plain words"))
                      ->Selectable(false)
                      ->Style(style)
                      ->Refine(muted, StyleFieldColor)
                      ->IntoEl();
    // The refinement lands on the root over the foreground, and PrepareEl
    // applies it before the colour cascades.
    utassert(refined && refined->style.hasColor &&
             SameTextViewColor(refined->style.color, RgbaHex(0x112233)));
    utassert(refined && refined->StyleStates() &&
             (refined->StyleStates()->refineSet & StyleFieldColor) &&
             SameTextViewColor(refined->StyleStates()->refine.color,
                               RgbaHex(0x445566)));

    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

// markdown_ext.rs has_same_parser_configuration, and the render loop it
// exists to stop: a view that rebuilds equivalent plugins every frame must
// reuse the parsed document — `stateless_markdown_with_rebuilt_parser_
// settles`.
static bool NeverClaims(const markdown::Node*, const MarkdownParseContext*,
                        void*, MarkdownNode*) {
    return false;
}

static El* RenderNothing(Ctx*, const MarkdownNode*, void*) {
    return nullptr;
}

static int gInlineParses = 0;
static int gInlineRenders = 0;
static bool gInlineInheritedBold = false;
static bool gInlineInheritedLink = false;

static bool ParseInlineMath(const markdown::Node* source,
                            const MarkdownParseContext* context, void*,
                            MarkdownNode* out) {
    if (source->kind != markdown::NodeKind::InlineMath) return false;
    gInlineParses++;
    utassert(
        StrEq(context->Value(source, markdown::NodeStrKind::Value), StrL("x")));
    *out = MarkdownNode::New(context->Copy(StrL("formula")))
               .Text(context->Copy(StrL("formula")))
               .Markdown(context->Copy(StrL("$x$")));
    return true;
}

static InlineElement RenderInlineMath(Ctx* cx, const MarkdownNode* node,
                                      const InlineRenderContext* context,
                                      void*) {
    gInlineRenders++;
    gInlineInheritedBold = context->textStyle.fontBold;
    gInlineInheritedLink = context->textStyle.underline;
    return InlineElement::New(TextEl(cx->a, node->text)->Id(StrL("formula")))
        .WithBaseline(context->fontSize * 0.75f);
}

static MdRun* FirstRunOfKind(MdNode* node, MdKind kind) {
    if (!node) return nullptr;
    if (node->kind == kind) return node->runFirst;
    for (MdNode* child = node->first; child; child = child->next) {
        if (MdRun* run = FirstRunOfKind(child, kind)) return run;
    }
    return nullptr;
}

static El* FindTextViewElement(El* element, const char* id) {
    if (!element) return nullptr;
    if (element->id.s && StrEqI(element->id, id)) return element;
    for (El* child = element->first; child; child = child->next) {
        if (El* found = FindTextViewElement(child, id)) return found;
    }
    return nullptr;
}

static void TestMarkdownInlinePlugin() {
    App app;
    ThemeSet(&app, ThemeMode::Light);
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};

    MarkdownPlugin plugin;
    plugin.name = StrL("formula");
    plugin.parse = &ParseInlineMath;
    plugin.renderInline = &RenderInlineMath;
    MarkdownExtensions extensions;
    extensions.Plugin(a, plugin);

    gInlineParses = 0;
    gInlineRenders = 0;
    MdNode* doc = MdParseCachedForTest(
        &cx, a, StrL("before **[$x$](https://example.com)** after"),
        &extensions);
    MdRun* custom = FirstRunOfKind(doc, MdKind::Paragraph);
    while (custom && !custom->hasCustom) custom = custom->next;
    utassert(custom && custom->hasCustom);
    utassert(custom && StrEq(custom->text, StrL("formula")));
    utassert(custom && StrEq(custom->custom.ToMarkdown(), StrL("$x$")));
    utassert(custom && (custom->marks & MdBold) && (custom->marks & MdLink));
    utassert(custom && StrEq(custom->href, StrL("https://example.com")));

    El* root =
        TextView::New(&cx, StrL("before **[$x$](https://example.com)** after"))
            ->MarkdownExtensionsSet(extensions)
            ->IntoEl();
    if (root->lifecycle && root->lifecycle->prepareStyle) {
        root->lifecycle
            ->prepareStyle(&win->paint, root, RuntimeStyleNow(&app).foreground,
                           root->lifecycle->user);
    }
    utassert(FindTextViewElement(root, "formula") != nullptr);
    utassert(gInlineParses >= 1 && gInlineRenders == 1);
    utassert(gInlineInheritedBold && gInlineInheritedLink);

    // Math syntax is enabled even without a plugin; an unclaimed expression
    // remains the literal text the author typed and code spans stay code.
    MdNode* plain = MdParse(a, StrL("spent $5 and $10, but `$code$` stayed"));
    MdRun* run = FirstRunOfKind(plain, MdKind::Paragraph);
    StrBuilder text;
    for (; run; run = run->next) text.Append(run->text);
    Str flattened = text.TakeStr();
    utassert(StrEq(flattened, StrL("spent $5 and $10, but $code$ stayed")));
    StrFree(flattened);

    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

static Str gInlineObjectText = {};
static Bounds gInlineObjectBounds = {};

static bool ParseInlineObjectText(const markdown::Node* source,
                                  const MarkdownParseContext* context, void*,
                                  MarkdownNode* out) {
    if (source->kind != markdown::NodeKind::InlineMath) return false;
    *out = MarkdownNode::New(context->Copy(StrL("mark")))
               .Text(context->Copy(gInlineObjectText));
    return true;
}

static bool ParseInlineObjectUnset(const markdown::Node* source,
                                   const MarkdownParseContext* context, void*,
                                   MarkdownNode* out) {
    if (source->kind != markdown::NodeKind::InlineMath) return false;
    *out = MarkdownNode::New(context->Copy(StrL("mark")));
    return true;
}

static InlineElement RenderInlineObjectBox(Ctx* cx, const MarkdownNode*,
                                           const InlineRenderContext*, void*) {
    return InlineElement::New(Div(cx->a)
                                  ->W(40)
                                  ->H(20)
                                  ->Id(StrL("mark"))
                                  ->BoundsOut(&gInlineObjectBounds));
}

struct InlineObjectSelectionView {
    MarkdownExtensions extensions;

    static El* Render(InlineObjectSelectionView* self, Ctx* cx) {
        return Div(cx->a)
            ->W(300)
            ->Child(TextView::New(cx, StrL("before $x$ after"))
                        ->Selectable()
                        ->MarkdownExtensionsSet(self->extensions)
                        ->IntoEl());
    }
};

static int InlinePluginHits(Window* win) {
    int n = 0;
    for (const TextHit& hit : win->paint.texts) {
        if (hit.inlinePlugin) n++;
    }
    return n;
}

// text_view.rs inline_object_without_text_takes_no_part_in_selection.
static void InlineObjectWithoutTextTakesNoPartInSelection() {
    App* app = TestAppNew();
    Arena* a = ArenaNew();
    Window scratch;
    scratch.app = app;
    Ctx cx = {app, &scratch, a, {}};

    MarkdownPlugin unset;
    unset.name = StrL("mark");
    unset.parse = &ParseInlineObjectUnset;
    unset.renderInline = &RenderInlineObjectBox;
    MarkdownExtensions unsetExt;
    unsetExt.Plugin(a, unset);
    MdNode* sourced =
        MdParseCachedForTest(&cx, a, StrL("before $x$ after"), &unsetExt);
    MdRun* run = FirstRunOfKind(sourced, MdKind::Paragraph);
    while (run && !run->hasCustom) run = run->next;
    utassert(run && !run->custom.textSet && StrEq(run->text, StrL("$x$")));

    gInlineObjectText = StrL("");
    MarkdownPlugin empty;
    empty.name = StrL("mark");
    empty.parse = &ParseInlineObjectText;
    empty.renderInline = &RenderInlineObjectBox;
    MarkdownExtensions emptyExt;
    emptyExt.Plugin(a, empty);
    MdNode* blank =
        MdParseCachedForTest(&cx, a, StrL("empty $x$ marker"), &emptyExt);
    run = FirstRunOfKind(blank, MdKind::Paragraph);
    while (run && !run->hasCustom) run = run->next;
    utassert(run && run->custom.textSet && len(run->custom.text) == 0);
    utassert(run && StrEq(run->custom.ToMarkdown(), StrL("$x$")));

    auto open = [&](MarkdownExtensions extensions) {
        auto view = EntityNew<InlineObjectSelectionView>(app);
        view.Get(app)->extensions = extensions;
        return TestWindowOpen(app, view, 360, 80);
    };
    gInlineObjectText = StrL("formula");
    MarkdownPlugin withText = empty;
    MarkdownExtensions withExt;
    withExt.Plugin(a, withText);
    gInlineObjectBounds = {};
    Window* win = open(withExt);
    TestDraw(win);
    utassert(InlinePluginHits(win) == 1);
    utassert(gInlineObjectBounds.w > 0);
    utassert(TextSelectionIsSelectableAt(win, gInlineObjectBounds.CenterX(),
                                         gInlineObjectBounds.CenterY()));

    gInlineObjectText = StrL("");
    gInlineObjectBounds = {};
    win = open(emptyExt);
    TestDraw(win);
    utassert(InlinePluginHits(win) == 0);
    utassert(gInlineObjectBounds.w > 0);
    utassert(!TextSelectionIsSelectableAt(win, gInlineObjectBounds.CenterX(),
                                          gInlineObjectBounds.CenterY()));
    if (len(win->paint.texts) > 0) {
        const TextHit& first = win->paint.texts[0];
        const TextHit& last = win->paint.texts[len(win->paint.texts) - 1];
        Point from = {first.bounds.x + 1, first.bounds.CenterY()};
        Point to = {last.bounds.Right() - 1, last.bounds.CenterY()};
        TestSimulateMouseDown(win, from);
        TestSimulateMouseMove(win, to, true);
        TestSimulateMouseUp(win, to);
        TestDraw(win);
        char buf[128];
        int n = WindowSelectionText(win, buf, (int)sizeof(buf));
        utassert(!StrContains(Str(buf, n), StrL("$x$")));
        utassert(!StrContains(Str(buf, n), StrL("formula")));
        utassert(StrContains(Str(buf, n), StrL("before")));
        utassert(StrContains(Str(buf, n), StrL("after")));
    }
    ArenaDelete(a);
    TestAppFree(app);
}

// The paragraph's text, and the stretches of it that carry `mark`: runs
// next to each other that both carry it are one stretch, which is what one
// mdast node's mark range is in markdown.rs's tests.
static Str ParagraphText(MdNode* doc, uint8_t mark, Str* runs, int cap,
                         int* count) {
    MdRun* run = FirstRunOfKind(doc, MdKind::Paragraph);
    StrBuilder text;
    StrBuilder stretch;
    bool open = false;
    *count = 0;
    for (; run; run = run->next) {
        text.Append(run->text);
        bool marked = (run->marks & mark) != 0;
        if (marked) {
            stretch.Append(run->text);
            open = true;
        } else if (open) {
            if (*count < cap) runs[(*count)++] = stretch.TakeStr();
            open = false;
        }
    }
    if (open && *count < cap) runs[(*count)++] = stretch.TakeStr();
    return text.TakeStr();
}

static void FreeRuns(Str* runs, int count) {
    for (int i = 0; i < count; i++) StrFree(runs[i]);
}

// markdown.rs: unclaimed_inline_math_parses_its_span_as_prose. Two dollar
// amounts pair up into an unclaimed math span; what lies between them is
// ordinary prose, so inline HTML there still pairs with tags outside the span
// and emphasis inside it renders.
static void UnclaimedInlineMathParsesItsSpanAsProse() {
    Arena* a = ArenaNew();
    MdNode* doc = MdParse(a, StrL("EPS of <strong>$1.56</strong> beat the "
                                  "<strong>$1.50</strong> consensus, *up $2*"));
    Str bold[4];
    int nBold = 0;
    Str text = ParagraphText(doc, MdBold, bold, 4, &nBold);
    utassert(StrEq(text, StrL("EPS of $1.56 beat the $1.50 consensus, up $2")));
    utassert(nBold == 2 && StrEq(bold[0], StrL("$1.56")) &&
             StrEq(bold[1], StrL("$1.50")));
    Str italic[4];
    int nItalic = 0;
    Str again = ParagraphText(doc, MdItalic, italic, 4, &nItalic);
    utassert(nItalic == 1 && StrEq(italic[0], StrL("up $2")));
    FreeRuns(bold, nBold);
    FreeRuns(italic, nItalic);
    StrFree(text);
    StrFree(again);
    ArenaDelete(a);
}

static bool ParseBracketedMath(const markdown::Node* source,
                               const MarkdownParseContext* context, void*,
                               MarkdownNode* out) {
    if (source->kind != markdown::NodeKind::InlineMath) return false;
    Str value = context->Value(source, markdown::NodeStrKind::Value);
    StrBuilder text(context->arena);
    text.AppendChar('[');
    text.Append(value);
    text.AppendChar(']');
    *out = MarkdownNode::New(context->Copy(StrL("formula")))
               .Text(text.TakeStr());
    return true;
}

// markdown.rs: claimed_inline_math_survives_prose_flattening.
static void ClaimedInlineMathSurvivesProseFlattening() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    MarkdownPlugin plugin;
    plugin.name = StrL("formula");
    plugin.parse = &ParseBracketedMath;
    // An inline plugin registers with a renderer; the parse is what counts.
    plugin.renderInline = &RenderInlineMath;
    MarkdownExtensions extensions;
    extensions.Plugin(a, plugin);
    MdNode* doc = MdParseCachedForTest(
        &cx, a, StrL("area $x^2$ costs $5 and $10"), &extensions);
    Str none[1];
    int n = 0;
    Str text = ParagraphText(doc, 0, none, 1, &n);
    utassert(StrEq(text, StrL("area [x^2] costs [5 and ]10")));
    StrFree(text);
    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

// markdown.rs: inline_html_formatting_tags_pair_across_siblings. A tag with
// no partner is dropped, as it is when Rust parses it alone.
static void InlineHtmlFormattingTagsPairAcrossSiblings() {
    Arena* a = ArenaNew();
    MdNode* doc =
        MdParse(a, StrL("a <strong>b *c* <em>d</em></strong> e <b>f</b> "
                        "<i>g</i> <del>h</del> <br> <strong>unclosed"));
    Str bold[4];
    int nBold = 0;
    Str text = ParagraphText(doc, MdBold, bold, 4, &nBold);
    utassert(StrEq(text, StrL("a b c d e f g h \nunclosed")));
    utassert(nBold == 2 && StrEq(bold[0], StrL("b c d")) &&
             StrEq(bold[1], StrL("f")));
    Str italic[4];
    int nItalic = 0;
    Str t2 = ParagraphText(doc, MdItalic, italic, 4, &nItalic);
    utassert(nItalic == 3 && StrEq(italic[0], StrL("c")) &&
             StrEq(italic[1], StrL("d")) && StrEq(italic[2], StrL("g")));
    Str struck[2];
    int nStruck = 0;
    Str t3 = ParagraphText(doc, MdDel, struck, 2, &nStruck);
    utassert(nStruck == 1 && StrEq(struck[0], StrL("h")));
    FreeRuns(bold, nBold);
    FreeRuns(italic, nItalic);
    FreeRuns(struck, nStruck);
    StrFree(text);
    StrFree(t2);
    StrFree(t3);
    ArenaDelete(a);
}

static MdRun* RunText(MdRun* run, const char* needle) {
    int n = (int)strlen(needle);
    for (; run; run = run->next) {
        for (int i = 0; i + n <= len(run->text); i++) {
            if (StrEq(Str(run->text.s + i, n), Str(needle, n))) return run;
        }
    }
    return nullptr;
}

// markdown.rs inline_html_code_link_and_underline_tags_are_marked.
static void InlineHtmlCodeLinkAndUnderlineTagsAreMarked() {
    Arena* a = ArenaNew();
    MdNode* doc = MdParse(
        a, StrL("<kbd>K</kbd> <code>C</code> <samp>S</samp> <tt>T</tt> "
                "<a href=\"https://example.com\" title=\"E\">L</a> <a>N</a> "
                "<ins>I</ins> <var>V</var>"));
    MdNode* paragraph = Child(doc, 0);
    utassert(paragraph && paragraph->kind == MdKind::Paragraph);
    utassert(TextIs(a, paragraph, "K C S T L N I V"));
    MdRun* runs = FirstRunOfKind(doc, MdKind::Paragraph);
    const struct {
        const char* text;
        uint8_t mark;
    } expected[] = {
        {"K", MdCode}, {"C", MdCode}, {"S", MdCode},      {"T", MdCode},
        {"L", MdLink}, {"N", 0},      {"I", MdUnderline}, {"V", MdItalic},
    };
    for (const auto& test : expected) {
        MdRun* run = RunText(runs, test.text);
        utassert(run && run->marks == test.mark);
    }
    MdRun* link = RunText(runs, "L");
    utassert(link && StrEq(link->href, StrL("https://example.com")));
    utassert(link && StrEq(link->linkTitle, StrL("E")));

    // Only matched tags with a nonempty href scope a link; other Markdown
    // marks still apply inside it.
    MdNode* nested = MdParse(
        a, StrL("before <a href='/url?x=1&amp;y=2' title='A B'>**B**</a> "
                "<a href=''>Empty</a> <code />After <a href='/tail'>Tail"));
    paragraph = Child(nested, 0);
    utassert(TextIs(a, paragraph, "before B Empty After Tail"));
    runs = FirstRunOfKind(nested, MdKind::Paragraph);
    link = RunText(runs, "B");
    utassert(link && link->marks == (MdLink | MdBold));
    utassert(link && StrEq(link->href, StrL("/url?x=1&y=2")));
    utassert(link && StrEq(link->linkTitle, StrL("A B")));
    for (const char* plain : {"Empty", "After", "Tail"}) {
        MdRun* run = RunText(runs, plain);
        utassert(run && run->marks == 0 && !run->href.s);
    }
    ArenaDelete(a);
}

// markdown.rs inline_html_link_attributes_are_decoded. A reference without
// its semicolon is part of the URL.
static void InlineHtmlLinkAttributesAreDecoded() {
    Arena* a = ArenaNew();
    MdNode* doc = MdParse(
        a,
        StrL("<a href=\"https://example.com/?a=1&amp;b=2&copy=3\" "
             "title=\"Q&#38;A\">L</a> [M](https://example.com/?a=1&amp;b=2)"));
    MdRun* runs = FirstRunOfKind(doc, MdKind::Paragraph);
    MdRun* html = RunText(runs, "L");
    MdRun* link = RunText(runs, "M");
    utassert(html &&
             StrEq(html->href, StrL("https://example.com/?a=1&b=2&copy=3")));
    utassert(html && StrEq(html->linkTitle, StrL("Q&A")));
    utassert(link && StrEq(link->href, StrL("https://example.com/?a=1&b=2")));
    ArenaDelete(a);
}

static bool WashIs(MdRun* run, Rgba color) {
    return run && (run->marks & MdHighlight) != 0 && run->hasHighlight &&
           RgbaEq(run->highlight, color);
}

// markdown.rs: inline_html_mark_applies_highlight_colors. Inline <mark>
// pairs like <strong>. The wash is color, then style background-color,
// then #fef08a. An HTML document uses the same rules.
static void InlineHtmlMarkAppliesHighlightColors() {
    Arena* a = ArenaNew();
    MdNode* doc = MdParse(
        a, StrL("Plain <mark>highlighted</mark> text and "
                "<mark data_id=\"1\" color=\"#ff000059\">red</mark> and "
                "<mark style=\"background-color: #336699\">hex</mark>."));
    Str marked[4];
    int nMarked = 0;
    Str text = ParagraphText(doc, MdHighlight, marked, 4, &nMarked);
    utassert(StrEq(text, StrL("Plain highlighted text and red and hex.")));
    utassert(nMarked == 3 && StrEq(marked[0], StrL("highlighted")) &&
             StrEq(marked[1], StrL("red")) && StrEq(marked[2], StrL("hex")));
    MdRun* runs = FirstRunOfKind(doc, MdKind::Paragraph);
    utassert(WashIs(RunText(runs, "highlighted"), DefaultMarkColor()));
    utassert(WashIs(RunText(runs, "red"), Rgba{0xff, 0x00, 0x00, 0x59}));
    utassert(WashIs(RunText(runs, "hex"), Rgba{0x33, 0x66, 0x99, 0xff}));
    utassert(RunText(runs, "Plain") &&
             (RunText(runs, "Plain")->marks & MdHighlight) == 0);
    FreeRuns(marked, nMarked);
    StrFree(text);

    MdNode* html = HtmlParse(
        a, StrL("<p><mark>m</mark> <mark color=\"#ff000059\">r</mark> "
                "<mark style=\"background-color: yellow\">h</mark></p>"));
    MdRun* htmlRuns = FirstRunOfKind(html, MdKind::Paragraph);
    utassert(WashIs(RunText(htmlRuns, "m"), DefaultMarkColor()));
    utassert(WashIs(RunText(htmlRuns, "r"), Rgba{0xff, 0x00, 0x00, 0x59}));
    utassert(WashIs(RunText(htmlRuns, "h"), Rgba{0xfa, 0xcc, 0x15, 0xff}));

    MdNode* open = MdParse(a, StrL("before <mark>nope"));
    Str openMarked[2];
    int nOpen = 0;
    Str openText = ParagraphText(open, MdHighlight, openMarked, 2, &nOpen);
    utassert(StrEq(openText, StrL("before nope")) && nOpen == 0);
    FreeRuns(openMarked, nOpen);
    StrFree(openText);
    ArenaDelete(a);
}

static bool TextStartsWithWord(Str text, const char* needle) {
    int n = (int)strlen(needle);
    if (!text.s || len(text) < n) {
        return false;
    }
    if (!StrEq(Str(text.s, n), Str(needle, n))) {
        return false;
    }
    return len(text) == n || text.s[n] == ' ';
}

static El* FindWord(El* e, const char* needle) {
    if (!e) {
        return nullptr;
    }
    if (TextStartsWithWord(e->text, needle)) {
        return e;
    }
    for (El* c = e->first; c; c = c->next) {
        if (El* hit = FindWord(c, needle)) {
            return hit;
        }
    }
    return nullptr;
}

// node.rs mark_sets_a_readable_text_color_with_its_background, and
// translucent_mark_cache_tracks_theme_background. The mark's ink is black
// or white against the wash composited on the theme surface. A fully
// transparent mark and ordinary bold text keep the inherited color. A link
// on a mark stays the link color. Rebuilding after the surface changes
// picks the ink again.
static void MarkSetsAReadableTextColorWithItsBackground() {
    Rgba black = {0, 0, 0, 255};
    Rgba white = {255, 255, 255, 255};
    utassert(RgbaEq(MarkTextColor(RgbaHex(0xfef08a), white), black));
    utassert(RgbaEq(MarkTextColor(RgbaHex(0x1e3a8a), white), white));
    utassert(RgbaEq(MarkTextColor(Rgba{0, 0, 0, 0x80}, white), black));
    utassert(RgbaEq(MarkTextColor(Rgba{255, 255, 255, 0x4d}, black), white));

    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    base_theme::Theme* theme = base_theme::Theme::GlobalMut(&app);
    theme->tokens.colors.background = white;
    El* root =
        TextView::NewHtml(
            &cx,
            StrL("<p>plain <mark>yellow</mark> "
                 "<mark style=\"background-color: #1e3a8a\">navy</mark> "
                 "<mark style=\"background-color: #00000000\">clear</mark> "
                 "<a href=\"https://example.com\">plainlink</a> "
                 "<mark><a href=\"https://example.com\">golink</a></mark> "
                 "<strong>bold</strong> "
                 "<mark style=\"background-color: #00000033\">fade</mark></p>"))
            ->IntoEl();
    El* plain = FindWord(root, "plain");
    El* yellow = FindWord(root, "yellow");
    El* navy = FindWord(root, "navy");
    El* clear = FindWord(root, "clear");
    El* plainlink = FindWord(root, "plainlink");
    El* golink = FindWord(root, "golink");
    El* bold = FindWord(root, "bold");
    El* fade = FindWord(root, "fade");
    utassert(yellow && SameTextViewColor(yellow->style.color, black));
    utassert(navy && SameTextViewColor(navy->style.color, white));
    utassert(clear && plain &&
             SameTextViewColor(clear->style.color, plain->style.color));
    utassert(plainlink && golink &&
             SameTextViewColor(golink->style.color, plainlink->style.color));
    utassert(bold && plain &&
             SameTextViewColor(bold->style.color, plain->style.color));
    utassert(fade && SameTextViewColor(fade->style.color, black));

    theme->tokens.colors.background = black;
    El* dark = TextView::NewHtml(&cx, StrL("<p><mark style=\"background-color: "
                                           "#00000033\">fade</mark></p>"))
                   ->IntoEl();
    El* fadeDark = FindWord(dark, "fade");
    utassert(fadeDark && SameTextViewColor(fadeDark->style.color, white));

    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

// node.rs mark_highlight and inline_flow.rs code_background combine the
// mark's colors with the code span's font and box refinement.
static void MarkedInlineCodeRetainsItsBoxAndFont() {
    App* app = TestAppNew();
    Arena* arena = ArenaNew();
    Ctx cx{app, nullptr, arena, {}};
    Style code{};
    code.color = RgbaHex(0x123456);
    code.fontSize = 16.f;
    code.pad = Edges::New(9.f, 11.f, 0.f, 0.f);
    code.border = 1.f;
    code.underline = true;
    uint32_t fields = StyleFieldColor | StyleFieldFontSize | StyleFieldPad |
                      StyleFieldBorder | StyleFieldUnderline;
    Str html = StrL(
        "<p><mark><code>marked</code></mark> "
        "<mark color='#00000000'><code>clear</code></mark> "
        "<a href='/go'><mark><code>linked</code></mark></a></p>");
    for (bool explicitBackground : {false, true}) {
        code.bg = Background(RgbaHex(0xabcdef));
        El* root =
            TextView::NewHtml(&cx, html)
                ->InlineCodeStyle(
                    code, fields | (explicitBackground ? StyleFieldBg : 0u))
                ->IntoEl();
        El* marked = FindWord(root, "marked");
        El* clear = FindWord(root, "clear");
        El* linked = FindWord(root, "linked");
        utassert(marked && clear && linked);
        if (marked && clear && linked) {
            for (El* run : {marked, clear, linked}) {
                utassert(run->style.fontMono && run->style.fontSize == 16.f);
                utassert(run->style.pad.left == 9.f &&
                         run->style.pad.right == 11.f &&
                         run->style.border == 1.f);
                utassert(run->lifecycle && run->lifecycle->inlineCodeBox);
            }
            utassert(RgbaEq(marked->style.color, RgbaHex(0x000000)));
            utassert(RgbaEq(clear->style.color, code.color));
            utassert(marked->style.underline && !linked->style.underline);
            utassert(!RgbaEq(linked->style.color, marked->style.color) &&
                     !RgbaEq(linked->style.color, code.color));
            utassert(RgbaEq(marked->style.bg.color, explicitBackground
                                                        ? code.bg.color
                                                        : RgbaHex(0xfef08a)));
            utassert(explicitBackground
                         ? RgbaEq(clear->style.bg.color, code.bg.color)
                         : clear->style.bg.color.a == 0);
        }
        arena->Reset();
    }
    ArenaDelete(arena);
    TestAppFree(app);
}

static uint32_t HeadingOnePadded(uint8_t level, gpui::Style* out, void*) {
    if (level != 1) return 0;
    out->pad.bottom = 32; // pb(rems(2.))
    return StyleFieldPad;
}

static bool HasBottomPad(El* e, float pad) {
    if (!e) return false;
    if (e->style.pad.bottom == pad) return true;
    for (El* c = e->first; c; c = c->next) {
        if (HasBottomPad(c, pad)) return true;
    }
    return false;
}

// The heading's own bottom gap: 0.35 of its size, which is the body size
// times the level's scale. FontPx is what Block applies before the gap.
static float HeadingBottomGap(const Ctx* cx, float scale) {
    return FontPx(cx, 16.f * scale) * 0.35f;
}

// text_view.rs: heading_refinement_changes_rendered_heading_geometry. The
// level-1 refinement reaches an h1's box. An h2 keeps the default bottom
// gap, 0.35 of its own size.
static void HeadingRefinementChangesRenderedHeadingGeometry() {
    App app;
    ThemeSet(&app, ThemeMode::Light);
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    TextViewStyle custom = TextViewStyle::Default();
    custom.WithHeading(&HeadingOnePadded);
    // A following paragraph keeps the heading from being the last block,
    // which is the only time the default bottom gap is dropped.
    El* defaultH1 = TextView::New(&cx, StrL("# Heading\n\nnext"))
                        ->Style(TextViewDefaults::Global(&app).style)
                        ->IntoEl();
    El* customH1 =
        TextView::New(&cx, StrL("# Heading"))->Style(custom)->IntoEl();
    El* customH2 =
        TextView::New(&cx, StrL("## Heading\n\nnext"))->Style(custom)->IntoEl();
    utassert(!HasBottomPad(defaultH1, 32.f) &&
             HasBottomPad(defaultH1, HeadingBottomGap(&cx, 1.8f)));
    utassert(HasBottomPad(customH1, 32.f));
    utassert(!HasBottomPad(customH2, 32.f) &&
             HasBottomPad(customH2, HeadingBottomGap(&cx, 4.f / 3.f)));
    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

static El* StreamTextEl(El* e, Str needle);

// IntoEl may wrap the block column. The column is the element whose
// children are the blocks, so a one-child wrapper is stepped through.
static El* FlowColumn(El* e) {
    while (e && e->first && !e->first->next && e->first->first) {
        e = e->first;
    }
    return e;
}

// document.rs flow_position. Link definitions never become blocks, so a
// heading after one still opens the flow and takes no gap above it.
static void FlowPositionSkipsBlocksThatRenderNothing() {
    App app;
    ThemeSet(&app, ThemeMode::Light);
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    El* root = FlowColumn(
        TextView::New(&cx,
                      StrL("[ref]: https://example.com\n\n# Title\n\ntext"))
            ->Style(TextViewStyle::Default())
            ->IntoEl());
    El* heading = root ? root->first : nullptr;
    El* para = heading ? heading->next : nullptr;
    utassert(heading && StreamTextEl(heading, StrL("Title")));
    utassert(heading && heading->style.pad.top == 0.f);
    utassertnear(heading ? heading->style.pad.bottom : -1.f,
                 HeadingBottomGap(&cx, 1.8f));
    utassert(para && StreamTextEl(para, StrL("text")) && !para->next);
    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

// document.rs flow_position_reports_the_previous_heading_or_rule. The gap
// above a heading or a rule is what the previous visible block already
// contributed: a paragraph's gap, a heading's bottom gap, or a rule's space.
static void FlowPositionReportsThePreviousHeadingOrRule() {
    App app;
    ThemeSet(&app, ThemeMode::Light);
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    El* root =
        FlowColumn(TextView::New(&cx, StrL("text\n\n## A\n\n---\n\n### B"))
                       ->Style(TextViewStyle::Default())
                       ->IntoEl());
    El* para = root ? root->first : nullptr;
    El* h2 = para ? para->next : nullptr;
    El* rule = h2 ? h2->next : nullptr;
    El* h3 = rule ? rule->next : nullptr;
    utassert(para && h2 && rule && h3 && !h3->next);
    if (!para || !h2 || !rule || !h3) {
        WindowKeyedFree(win);
        ArenaDelete(a);
        delete win;
        EntityDropAll(&app);
        AppGlobalClear(&app);
        return;
    }
    float gap = Rems(&cx, 12.f / 16.f);
    utassertnear(para->style.pad.bottom, gap);
    float h2Font = FontPx(&cx, 16.f * (4.f / 3.f));
    utassertnear(h2->style.pad.top, h2Font * 1.6f - gap);
    utassertnear(h2->style.pad.bottom, h2Font * 0.35f);
    float space = 16.f * 1.6f;
    utassertnear(rule->style.pad.top, space - h2Font * 0.35f);
    utassertnear(rule->style.pad.bottom, space);
    float h3Font = FontPx(&cx, 16.f * (17.f / 15.f));
    float h3Top = h3Font * 1.4f - space;
    if (h3Top < 0.f) {
        h3Top = 0.f;
    }
    utassertnear(h3->style.pad.top, h3Top);
    utassert(h3->style.pad.bottom == 0.f);
    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

// inline_flow.rs: an_unchanged_flow_is_not_laid_out_again and
// a_flow_is_laid_out_again_when_its_text_changes. A paragraph with code spans
// is a flex-wrap row of words here, and the window's layout cache is what
// keeps it: a frame that changes nothing makes, restyles and remeasures no
// node, and new text does. (Rust's at-another-width case is taffy relaying
// out the kept nodes, which the stats do not count.)
static El* InlineCodeAnswer(Ctx* cx, Str source) {
    return TextView::New(cx, source)->IntoEl();
}

static void AnUnchangedFlowIsNotLaidOutAgain() {
    App app;
    ThemeSet(&app, ThemeMode::Light);
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    LayoutCache* lc = LayoutCacheNew();
    Str source = StrL("Call `parse` then `render` on the `TextView`.");
    for (int frame = 0; frame < 3; frame++) {
        a->Reset();
        LayoutEl(nullptr, InlineCodeAnswer(&cx, source), 0, 0, 400, 300, 14,
                 Rgba{}, lc);
    }
    LayoutCacheStats same = LayoutCacheLastStats(lc);
    utassert(same.made == 0 && same.restyled == 0 && same.remeasured == 0);
    a->Reset();
    LayoutEl(nullptr,
             InlineCodeAnswer(&cx, StrL("Call `parse` then `paint` on the "
                                        "`TextView` twice.")),
             0, 0, 400, 300, 14, Rgba{}, lc);
    LayoutCacheStats changed = LayoutCacheLastStats(lc);
    utassert(changed.made > 0 || changed.restyled > 0 ||
             changed.remeasured > 0);
    LayoutCacheFree(lc);
    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

// text/node.rs inline_flow_items_share_the_cached_highlights_and_links.
static void InlineFlowSharesCachedMarksAndLinks() {
    App app;
    ThemeSet(&app, ThemeMode::Light);
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    Str source = StrL("[see](https://example.com) `run()`");
    const MdRun* first = nullptr;
    for (int frame = 0; frame < 3; frame++) {
        a->Reset();
        auto* view = TextView::New(&cx, source);
        MdNode* doc =
            MdParseCachedForTest(&cx, a, source, &view->markdownExtensions);
        LayoutEl(nullptr, view->RenderDocument(doc), 0, 0, 400, 300, 14,
                 Rgba{});
        const MdRun* run = doc->first->runFirst;
        if (frame == 0) {
            first = run;
        }
        utassert(run == first);
        utassert(run && (run->marks & MdLink) &&
                 StrEq(run->href, StrL("https://example.com")));
        const MdRun* code = RunText(doc->first->runFirst, "run()");
        utassert(code && (code->marks & MdCode));
    }
    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

static bool ListBodyIsFlexAuto(El* e) {
    if (!e) {
        return false;
    }
    // The list body: grow 1, shrink 1, basis auto, min width 0.
    if (e->style.flexGrow == 1.f && e->style.flexShrink == 1.f &&
        e->style.flexBasis == kAuto && !e->style.flexBasisPercent &&
        e->style.minW == 0.f) {
        return true;
    }
    for (El* c = e->first; c; c = c->next) {
        if (ListBodyIsFlexAuto(c)) {
            return true;
        }
    }
    return false;
}

// text_view.rs fitted_lists_include_their_body_width and
// fitted_lists_wrap_their_body_within_the_available_width.
static void FittedListsKeepTheirBodyWidth() {
    App app;
    ThemeSet(&app, ThemeMode::Light);
    app.paint = PaintAppNew();
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    win->paint.pa = app.paint;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    const char* sources[] = {
        "Hello world",
        "3. Hello world",
        "- Hello world",
        "- [ ] Hello world",
        "- [x] Hello world",
        "Intro\n\n- Hello world",
        "- Outer\n  - Hello world",
    };
    auto measure = [&](const char* source, float width) {
        El* view = TextView::New(&cx, Str(source))->Font(16)->IntoEl();
        El* bubble = Div(a)->FlexCol()->MaxW(width)->Pad(8)->Child(view);
        El* row = Div(a)->FlexRow()->ItemsStart()->Child(bubble);
        LayoutEl(&win->paint, row, 0, 0, 600, 400, 16, Rgba{});
        bool list = source[0] == '-' || source[0] == '3' || source[0] == 'I';
        utassert(ListBodyIsFlexAuto(view) == list);
        return Size{bubble->w, bubble->h};
    };
    Size plain = measure(sources[0], 600);
    utassert(plain.w > 50 && plain.w < 200);
    for (int i = 1; i < (int)(sizeof(sources) / sizeof(sources[0])); i++) {
        Size wide = measure(sources[i], 600);
        Size narrow = measure(sources[i], 72);
        utassert(wide.w > plain.w && wide.w < 260);
        utassert(narrow.w <= 72 && narrow.h > wide.h);
    }
    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
    PaintAppFree(app.paint);
}

// Lays `source` out in a box that shrinks to it within `limit`, then once
// more in a box of the width it took. Whether both have the same lines, all
// inside the box.
static bool FlowKeepsItsLinesAtItsOwnWidth(Ctx* cx, const char* source,
                                           float font, float limit) {
    Size sizes[2] = {};
    bool inside = true;
    for (int pass = 0; pass < 2; pass++) {
        Arena* a = cx->a;
        El* view = TextView::New(cx, Str(source))->Font(font)->IntoEl();
        El* bubble = Div(a)->FlexCol()->Child(view);
        if (pass == 0)
            bubble->MaxW(limit);
        else
            bubble->W(sizes[0].w);
        El* row = Div(a)->FlexRow()->ItemsStart()->Child(bubble);
        LayoutEl(&cx->win->paint, row, 0, 0, 1200, 2000, font, Rgba{});
        sizes[pass] = {bubble->w, bubble->h};
        inside = inside && view->y + view->h <= bubble->y + bubble->h + 0.5f;
    }
    return inside && sizes[0].h > 0 && TestNear(sizes[0].h, sizes[1].h);
}

struct FlowWidthFixture {
    App app;
    Window* win = new Window();
    Ctx cx = {};

    FlowWidthFixture() {
        ThemeSet(&app, ThemeMode::Light);
        app.paint = PaintAppNew();
        win->app = &app;
        win->paint.app = &app;
        win->paint.window = win;
        win->paint.pa = app.paint;
        cx = {&app, win, ArenaNew(), {}};
    }

    ~FlowWidthFixture() {
        WindowKeyedFree(win);
        ArenaDelete(cx.a);
        delete win;
        EntityDropAll(&app);
        AppGlobalClear(&app);
        PaintAppFree(app.paint);
    }
};

// inline_flow.rs a_flow_wraps_the_same_at_the_width_it_measured. The word
// box carries its trailing space, so the width a line takes has room for it.
static void AFlowWrapsTheSameAtTheWidthItMeasured() {
    FlowWidthFixture f;
    int differ = 0;
    for (const char* text : {"aaaa bbbb cc", "**aaaa** bbbb cc",
                             "**aaaa** bbbb  cc", "**aaaa** bbbb  \ncc"}) {
        for (int width = 20; width <= 80; width++) {
            f.cx.a->Reset();
            if (!FlowKeepsItsLinesAtItsOwnWidth(&f.cx, text, 10, (float)width))
                differ++;
        }
    }
    utassert(differ == 0);
}

// inline_flow.rs inline_code_flow_measurement_is_idempotent_across_widths_and_
// kerning, and bubble.rs bubble_shrink_to_fit_never_clips_inline_flow_text.
static void AShrinkToFitFlowNeverWrapsAgain() {
    FlowWidthFixture f;
    int differ = 0;
    for (const char* text :
         {"prefix `a` word word word word word word word word word word word "
          "word word word word word word word word word word word word word",
          "Run `/ship <additional instructions>` to commit these changes, push "
          "the branch to the intended remote, and monitor the PR until "
          "merged.\n\nFollow up with `cargo test` if CI reports a failure in "
          "an unrelated crate.",
          "prefix `a` supercalifragilisticexpialidocious end",
          "plain words only, in a paragraph that is shaped as one run"}) {
        for (float font : {10.f, 14.f, 13.3f}) {
            for (int width = 80; width <= 420; width += 17) {
                f.cx.a->Reset();
                float limit = (float)width + (width % 2 ? 0.3f : 0.f);
                if (!FlowKeepsItsLinesAtItsOwnWidth(&f.cx, text, font, limit))
                    differ++;
            }
        }
    }
    utassert(differ == 0);
}

// text_view.rs inline_code_line_is_as_tall_as_a_plain_line and
// inline_flow.rs inline_code_line_is_as_tall_as_a_plain_line_when_glyphs_
// overflow_it (#3162). A line with a code span is a row of words here and a
// plain line one text run; the smaller mono run joins the row inside the
// body's line box, so both come out the same height at every scale and
// zoom, and a list with one code item is evenly spaced.

static void InlineCodeLineIsAsTallAsAPlainLine() {
    App app;
    ThemeSet(&app, ThemeMode::Light);
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    const float dpis[2] = {96.f * 1.6f, 96.f * 2.f};
    const float zooms[2] = {1.f, 1.25f};
    for (float dpi : dpis) {
        for (float zoom : zooms) {
            a->Reset();
            win->paint.dpi = dpi;
            float font = 16.f * zoom;
            // Rust zooms with the root's rem size; the view's base font is
            // the same knob here.
            El* plain = TextView::New(&cx, StrL("plain body words"))
                            ->Font(font)
                            ->IntoEl();
            El* code = TextView::New(&cx, StrL("plain `code` words"))
                           ->Font(font)
                           ->IntoEl();
            El* root = Div(a)->W(600)->FlexCol()->Child(plain)->Child(code);
            LayoutEl(&win->paint, root, 0, 0, 600, 400, font, Rgba{});
            utassertnear(code->h, plain->h);
        }
    }
    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

struct OversizedCodeSpanView {
    bool customInsets = false;
    static El* Render(OversizedCodeSpanView* self, Ctx* cx) {
        auto* view = TextView::New(
            cx, StrL("`0123456789abcdefghijklmnopqrstuvwxyz0123`"));
        if (self->customInsets) {
            Style style = {};
            style.pad.left = style.pad.right = 12;
            view->InlineCodeStyle(style, StyleFieldPad);
        }
        return view->Selectable()->IntoEl()->W(102);
    }
};

// text/inline_flow.rs long_inline_code_word_fills_each_line.
static void OversizedInlineCodeWrapsWithOneInsetPerSide() {
    App* app = TestAppNew();
    auto view = EntityNew<OversizedCodeSpanView>(app);
    Window* win = TestWindowOpen(app, view, 300, 220, 1);
    for (bool customInsets : {false, true}) {
        view.Get(app)->customInsets = customInsets;
        TestDraw(win);
        bool found = false;
        for (const TextHit& text : win->paint.texts) {
            if (len(text.text) != 40) continue;
            found = true;
            utassert(text.wrap && text.bounds.w <= 102);
            utassert(text.bounds.h > 2 * text.font);
            utassertnear(text.bounds.x, customInsets ? 12.f : 4.f);
            // Compare the first caret on the next line to the available
            // width with a single pair of insets.
            float x = 0, y = 0, h = 0;
            int lineStart = 1;
            for (; lineStart < len(text.text); lineStart++) {
                if (TextPointAt(&win->paint, text.text, text.font, text.maxW,
                                true, lineStart, &x, &y, &h, kFontMono, 0,
                                false) &&
                    y > 0)
                    break;
            }
            float glyph = MeasureText(&win->paint, StrL("0"), text.font, 0,
                                      false, kFontMono)
                              .w;
            int capacity = (int)((102.f - (customInsets ? 24 : 8)) / glyph);
            utassert(lineStart >= capacity - 1 && lineStart <= capacity + 1);
        }
        utassert(found);
    }
    TestAppFree(app);
}

// inline_flow.rs positions one CodeBox for each visual-line fragment.
static void InlineCodePaintsOneBoxPerBidiLine() {
    Bounds box = {10, 10, 100, 47};
    Bounds content = {14, 13, 89, 40};
    // Backends can return the same visual line in separate x intervals.
    Bounds glyphs[] = {
        {49, 13, 20, 20}, {14, 13, 31, 20}, {25, 33, 20, 20}, {14, 33, 8, 20}};
    utassert(InlineCodeLineBoxes(glyphs, dimofi(glyphs), box, content) == 2);
    utassert(glyphs[0].x == 10 && glyphs[0].y == 10 && glyphs[0].w == 66 &&
             glyphs[0].h == 23);
    utassert(glyphs[1].x == 10 && glyphs[1].y == 33 && glyphs[1].w == 42 &&
             glyphs[1].h == 24);

    Bounds singleLine[] = {{49, 13, 20, 20}, {14, 13, 31, 20}};
    utassert(
        InlineCodeLineBoxes(singleLine, dimofi(singleLine), box, content) == 0);
}

struct HangingInlineCodeView {
    Str source;
    float width;

    static El* Render(HangingInlineCodeView* self, Ctx* cx) {
        Style code = {};
        code.fontSize = 14;
        return TextView::New(cx, self->source)
            ->InlineCodeStyle(code, StyleFieldPad | StyleFieldFontSize)
            ->Selectable()
            ->IntoEl()
            ->W(self->width);
    }
};

// inline_flow.rs
// a_period_or_space_after_inline_code_as_wide_as_the_line_stays_on_it.
static void ClosingMarkAndSpaceStayWithInlineCode() {
    App* app = TestAppNew();
    auto view = EntityNew<HangingInlineCodeView>(app);
    Window* win = TestWindowOpen(app, view, 480, 220, 1);
    auto check = [&](Str source, Str span, Str suffix, Str next) {
        auto* state = view.Get(app);
        state->source = source;
        state->width =
            ceilf(MeasureText(&win->paint, span, 14, 0, false, kFontMono).w);
        TestDraw(win);
        const TextHit* code = nullptr;
        const TextHit* closing = nullptr;
        const TextHit* following = nullptr;
        for (const auto& hit : win->paint.texts) {
            if (StrEq(hit.text, span)) code = &hit;
            if (StrEq(hit.text, suffix)) closing = &hit;
            if (StrEq(hit.text, next)) following = &hit;
        }
        utassert(code && closing && following);
        if (code && closing && following) {
            // The code drops to the shared baseline, inside the line's box.
            utassert(code->bounds.y >= closing->bounds.y - 0.5f);
            utassert(code->bounds.y + code->bounds.h <=
                     closing->bounds.y + closing->bounds.h + 0.5f);
            utassert(following->bounds.y > closing->bounds.y);
        }
    };
    check(StrL("It's `transform_columns`. Next."), StrL("transform_columns"),
          StrL(". "), StrL("Next."));
    check(StrL("It's `transform_columns.` Next."), StrL("transform_columns."),
          StrL(" "), StrL("Next."));
    check(StrL("Use `transform_columns:a` now"), StrL("transform_columns:a"),
          StrL(" "), StrL("now"));

    auto* state = view.Get(app);
    Str span = StrL("0123456789abcdefghijklmnopqrstuvwxyz0123");
    state->source = StrL("`0123456789abcdefghijklmnopqrstuvwxyz0123`. Next.");
    state->width = 102.f;
    TestDraw(win);
    const TextHit* code = nullptr;
    const TextHit* closing = nullptr;
    for (const auto& hit : win->paint.texts) {
        if (StrEq(hit.text, span)) code = &hit;
        if (StrEq(hit.text, ". ")) closing = &hit;
    }
    utassert(code && closing);
    if (code && closing) {
        float endX = 0, endY = 0, height = 0;
        utassert(TextPointAt(&win->paint, code->text, code->font, code->maxW,
                             code->wrap, len(code->text), &endX, &endY, &height,
                             kFontMono));
        utassert(endY > 0);
        utassertnear(closing->bounds.y, code->bounds.y + endY);
        utassertnear(closing->bounds.x, code->bounds.x + endX);
        char copied[80];
        int n = CopyTextHitsIn(&win->paint, code->docOff, closing->docOff + 1,
                               code->scope, copied, dimofi(copied),
                               SelectionFormat::Source);
        utassert(StrEq(Str(copied, n),
                       "`0123456789abcdefghijklmnopqrstuvwxyz0123`."));
    }
    TestAppFree(app);
}

// inline_flow.rs hanging_len_ignores_a_break_inside_a_character.
static void HangingBreaksKeepMultibyteCharactersWhole() {
    App* app = TestAppNew();
    auto view = EntityNew<HangingInlineCodeView>(app);
    Window* win = TestWindowOpen(app, view, 480, 220, 1);
    auto* state = view.Get(app);
    Str span = StrL(
        "abc"
        "\xe4\xb8\x8e"
        "def");
    Str suffix = StrL("\xe2\x80\x9d ");
    state->source = StrL(
        "`abc"
        "\xe4\xb8\x8e"
        "def`"
        "\xe2\x80\x9d"
        " Next.");
    const int breaks[] = {3, 6};
    for (int breakAt : breaks) {
        state->width = ceilf(MeasureText(&win->paint, Str(span.s, breakAt), 14,
                                         0, false, kFontMono)
                                 .w);
        TestDraw(win);
        const TextHit* code = nullptr;
        const TextHit* closing = nullptr;
        for (const auto& hit : win->paint.texts) {
            if (StrEq(hit.text, span)) code = &hit;
            if (StrEq(hit.text, suffix)) closing = &hit;
        }
        utassert(code && closing);
        if (!code || !closing) continue;
        float endX = 0, endY = 0, height = 0;
        utassert(TextPointAt(&win->paint, code->text, code->font, code->maxW,
                             code->wrap, len(code->text), &endX, &endY, &height,
                             kFontMono));
        utassert(endY > 0);
        utassertnear(closing->bounds.x, code->bounds.x + endX);
        utassertnear(closing->bounds.y, code->bounds.y + endY);
        if (height > 0) {
            for (float y = height / 2; y < endY + height; y += height) {
                for (float x = 0; x <= code->bounds.w; x += 2) {
                    int off =
                        TextIndexAt(&win->paint, code->text, code->font,
                                    code->maxW, code->wrap, x, y, kFontMono);
                    utassert(Utf8IsCharBoundary(span, off));
                }
            }
        }
        char copied[32];
        int n = CopyTextHitsIn(&win->paint, code->docOff, closing->docOff + 3,
                               code->scope, copied, dimofi(copied),
                               SelectionFormat::Source);
        utassert(StrEq(Str(copied, n),
                       "`abc"
                       "\xe4\xb8\x8e"
                       "def`"
                       "\xe2\x80\x9d"));
    }
    TestAppFree(app);
}

// inline_flow.rs
// hanging_punctuation_does_not_split_inline_code_element_or_panic_on_cjk.
static void HangingPunctuationKeepsInlineCodeWhole() {
    App* app = TestAppNew();
    auto view = EntityNew<HangingInlineCodeView>(app);
    Window* win = TestWindowOpen(app, view, 480, 220, 1);
    auto* state = view.Get(app);
    state->width = 100;
    auto check = [&](Str source, Str expected) {
        state->source = source;
        TestDraw(win);
        int codeBoxes = 0;
        StrBuilder reconstructed(win->frameArena);
        for (const TextHit& hit : win->paint.texts) {
            reconstructed.Append(hit.text);
            if (StrEq(hit.text, StrL(". bar_code")) && hit.wrap) codeBoxes++;
        }
        utassert(codeBoxes == 1);
        utassert(StrEq(reconstructed.TakeStr(), expected));
    };
    check(StrL("prefixword_long `. bar_code`与))))))))"),
          StrL("prefixword_long . bar_code与))))))))"));
    // With no separating space, prose punctuation could hang from the word.
    check(StrL("prefixword_long`. bar_code`与))))))))"),
          StrL("prefixword_long. bar_code与))))))))"));
    TestAppFree(app);
}

#if !GPUI_MARKDOWN_MINI
// text/format/markdown.rs raw_html_off_keeps_html_as_text.
static void RawHtmlOffKeepsHtmlAsText(Arena* a) {
    Str source = StrL(
        "a <b>bold</b> <img src=\"https://example.com/x.png\"> "
        "<https://example.com>\n\n<div>block</div>");
    MdNode* doc = MdParse(a, source);
    const MdNode* first = doc->first;
    const MdRun* bold = RunText(first->runFirst, "bold");
    utassert(bold && (bold->marks & MdBold));

    MarkdownExtensions ext;
    ext.RawHtml(false);
    MdNode* literal = MdParseCachedForTest(nullptr, a, source, &ext);
    StrBuilder prose;
    bool link = false;
    for (MdRun* run = literal->first->runFirst; run; run = run->next) {
        utassert((run->marks & MdBold) == 0 && len(run->imgSrc) == 0);
        prose.Append(run->text);
        link |= (run->marks & MdLink) &&
                StrEq(run->href, StrL("https://example.com"));
    }
    utassert(StrStartsWith(
        Str(prose.els, len(prose)),
        StrL("a <b>bold</b> <img src=\"https://example.com/x.png\"> ")));
    utassert(link);
    const MdNode* block = literal->first->next;
    utassert(block && block->kind == MdKind::Paragraph && block->runFirst &&
             StrEq(block->runFirst->text, StrL("<div>block</div>")));
}
#endif

static bool ClaimsNamedNode(const markdown::Node*, const MarkdownParseContext*,
                            void*, MarkdownNode* out) {
    out->name = StrL("same-name");
    return true;
}

static void TestMarkdownExtensionsParserConfiguration(Arena* a) {
    MarkdownExtensions first;
    first.BlockParser(a, &NeverClaims);
    first.BlockRenderer(a, StrL("card"), &RenderNothing);
    MarkdownExtensions second;
    second.BlockParser(a, &NeverClaims);
    second.BlockRenderer(a, StrL("card"), &RenderNothing);

    // Rebuilt handles: different revisions, the same parser.
    utassert(first.revision != second.revision);
    utassert(first.HasSameParserConfiguration(second));
    utassert(first.ParserFingerprint() == second.ParserFingerprint());

    MarkdownExtensions renamed;
    renamed.BlockParser(a, &NeverClaims);
    renamed.BlockRenderer(a, StrL("ticker"), &RenderNothing);
    utassert(!first.HasSameParserConfiguration(renamed));
    utassert(first.ParserFingerprint() != renamed.ParserFingerprint());

    MarkdownExtensions extra;
    extra.BlockParser(a, &NeverClaims);
    utassert(!first.HasSameParserConfiguration(extra));

    // markdown_ext.rs plugin_types_are_part_of_the_parser_configuration and
    // different_parser_registrations_need_distinct_parser_revisions.
    for (bool block : {true, false}) {
        MarkdownPlugin plugin;
        plugin.isBlock = block;
        plugin.name = StrL("same-name");
        plugin.render = &RenderNothing;
        plugin.parse = &NeverClaims;
        MarkdownExtensions one;
        one.Plugin(a, plugin);
        plugin.parse = &ClaimsNamedNode;
        MarkdownExtensions two;
        two.Plugin(a, plugin);
        utassert(!one.HasSameParserConfiguration(two));
        utassert(one.ParserFingerprint() != two.ParserFingerprint());
        utassert(one.HasSameParserConfiguration(one));
        one.ParserRevision(7);
        two.ParserRevision(7);
        utassert(one.HasSameParserConfiguration(two));
        utassert(one.ParserFingerprint() == two.ParserFingerprint());
    }

    MarkdownExtensions mdx;
    mdx.BlockParser(a, &NeverClaims);
    mdx.BlockRenderer(a, StrL("card"), &RenderNothing);
    mdx.Mdx();
    utassert(!first.HasSameParserConfiguration(mdx));
}

static El* RenderSummarySurface(Ctx* cx, void*) {
    return Div(cx->a);
}

static bool MdSame(const MdNode* a, const MdNode* b) {
    if (!a || !b) {
        return a == b;
    }
    if (a->kind != b->kind || a->ordered != b->ordered ||
        a->start != b->start || a->level != b->level ||
        a->hasCheck != b->hasCheck || a->checked != b->checked ||
        !StrEq(a->surfaceName, b->surfaceName) || !StrEq(a->raw, b->raw) ||
        !StrEq(a->lang, b->lang)) {
        return false;
    }
    const MdRun* ra = a->runFirst;
    const MdRun* rb = b->runFirst;
    while (ra && rb) {
        if (ra->marks != rb->marks || !StrEq(ra->text, rb->text)) {
            return false;
        }
        ra = ra->next;
        rb = rb->next;
    }
    if (ra || rb) {
        return false;
    }
    const MdNode* ca = a->first;
    const MdNode* cb = b->first;
    while (ca && cb) {
        if (!MdSame(ca, cb)) {
            return false;
        }
        ca = ca->next;
        cb = cb->next;
    }
    return !ca && !cb;
}

static Str SurfaceChildrenMarkdown(Arena* a, MdNode* surface) {
    StrBuilder out(a);
    bool any = false;
    for (MdNode* c = surface ? surface->first : nullptr; c; c = c->next) {
        if (any) {
            out.Append(StrL("\n\n"));
        }
        out.Append(MdToMarkdown(a, c));
        any = true;
    }
    return out.TakeStr();
}

static int FindIn(const char* hay, const char* needle) {
    Str h(hay);
    Str n(needle);
    for (int i = 0; i + len(n) <= len(h); i++) {
        if (memcmp(h.s + i, n.s, (size_t)len(n)) == 0) {
            return i;
        }
    }
    return -1;
}

// block_surface_tests.rs
static void TestBlockSurfaces(Arena* a) {
    App app;
    Window* win = new Window();
    win->app = &app;
    Ctx cx = {&app, win, a, {}};
    MarkdownExtensions extensions;
    extensions.ParserRevision(1)
        .BlockSurface(a, StrL("summary"), &RenderSummarySurface);
    auto parse = [&](const char* source, const MarkdownExtensions* ext) {
        return MdParseCachedForTest(&cx, a, Str(source), ext);
    };

    struct Case {
        const char* source;
        const char* children;
    };
    Case cases[] = {
        {"> [!summary]\n> one\n> two", "one two"},
        {"> [!SUMMARY]\n>\n> one", "one"},
        {"> [!Summary]  \n> one", "one"},
        {"> [!summary] \n> *one*", "*one*"},
        {"> [!summary]\nlazy", "lazy"},
        {"> [!summary]\n> - one\n> - two", "- one\n- two"},
        {"> [!summary]", ""},
    };
    for (const Case& c : cases) {
        MdNode* doc = parse(c.source, &extensions);
        utassert(Children(doc) == 1);
        MdNode* surface = Child(doc, 0);
        utassert(surface && surface->kind == MdKind::Surface);
        utassert(StrEq(surface->surfaceName, StrL("summary")));
        utassert(StrEq(SurfaceChildrenMarkdown(a, surface), Str(c.children)));
    }

    const char* spanned = "> [!summary]\n>  one";
    MdNode* spannedDoc = parse(spanned, &extensions);
    MdNode* surface = Child(spannedDoc, 0);
    utassert(surface && surface->kind == MdKind::Surface);
    utassert(surface->blockStart == 0);
    utassert(surface->first && surface->first->kind == MdKind::Paragraph);
    utassert(surface->first->leafStart == FindIn(spanned, "one"));

    const char* negatives[] = {
        "> [!other]\n> one",
        "> [!summary] Title\n> one",
        "> [!summary]*one*",
        "> [!summary\n> one",
        "> \\[!summary]\n> one",
        "> &#91;!summary]\n> one",
        "> one\n> [!summary]",
        "> > [!summary]\n> > one",
        "- > [!summary]\n  > one",
        "[!summary]\n\none",
        "[!summary]: http://x\n\n> [!summary]\n> one",
    };
    MarkdownExtensions plain;
    plain.ParserRevision(1);
    for (const char* source : negatives) {
        utassert(MdSame(parse(source, &extensions), parse(source, &plain)));
    }

    const char* round = "> [!SUMMARY]\n> one\n>\n> - two";
    MdNode* roundDoc = parse(round, &extensions);
    Str written = MdToMarkdown(a, Child(roundDoc, 0));
    utassert(StrEq(written, StrL("> [!summary]\n> one\n>\n> - two")));
    MdNode* again = parse(written.s, &extensions);
    utassert(StrEq(MdToMarkdown(a, Child(again, 0)), written));

    utassert(!plain.HasSameParserConfiguration(extensions));
    MarkdownExtensions rebuilt;
    rebuilt.ParserRevision(1)
        .BlockSurface(a, StrL("SUMMARY"), &RenderSummarySurface);
    utassert(extensions.HasSameParserConfiguration(rebuilt));
    utassert(extensions.ParserFingerprint() == rebuilt.ParserFingerprint());

    WindowKeyedFree(win);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

static int gSurfaceContainerRenders = 0;

static El* RenderCountedSurface(Ctx* cx, void*) {
    gSurfaceContainerRenders++;
    return Div(cx->a);
}

// a_new_container_needs_no_new_parse
static void ANewSurfaceContainerNeedsNoNewParse() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    Str source = StrL("> [!summary]\n> one");
    gSurfaceContainerRenders = 0;
    MarkdownExtensions first;
    first.ParserRevision(1)
        .BlockSurface(a, StrL("summary"), &RenderCountedSurface);
    // IntoEl is what binds the keyed state. A second frame with the same
    // names and a new callback renders again and keeps that document.
    TextView* firstView = TextView::New(&cx, source)
                              ->MarkdownExtensionsSet(first);
    firstView->IntoEl();
    TextViewState* state = firstView->state.Get(&app);
    const MdNode* document = state ? state->ParsedDocument() : nullptr;
    int before = gSurfaceContainerRenders;
    utassert(before > 0 && document);
    MarkdownExtensions second;
    second.ParserRevision(1)
        .BlockSurface(a, StrL("summary"), &RenderCountedSurface);
    TextView::New(&cx, source)->MarkdownExtensionsSet(second)->IntoEl();
    utassert(gSurfaceContainerRenders > before);
    utassert(state && state->ParsedDocument() == document);
    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

static void TestMarkdownFrontmatter() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    MarkdownExtensions extensions;
    extensions.Frontmatter().Plugin(a, FrontmatterPlugin::New());
    MdNode* doc =
        MdParseCachedForTest(&cx, a,
                             StrL("---\ntitle: GPUI\nsummary: >-\n  Small "
                                  "native UI\n  toolkit\n---\n\n# Hello\n"),
                             &extensions);
    utassert(Children(doc) == 2);
    MdNode* frontmatter = Child(doc, 0);
    utassert(frontmatter && frontmatter->kind == MdKind::Custom);
    utassert(StrEq(frontmatter->custom.name, StrL("frontmatter")));
    utassert(StrEq(frontmatter->custom.text,
                   StrL("title: GPUI\nsummary: Small native UI toolkit")));
    utassert(TextIs(a, Child(doc, 1), "Hello"));

    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

static void TestStatelessMarkdownSettles() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    Str source = StrL("# Heading\n\nA paragraph with `code` in it.\n");

    // Two frames, each building its plugin table again. The parse cache is
    // keyed on the parser's shape, so the second frame reuses the first
    // frame's document instead of reparsing and notifying forever.
    MdNode* first = nullptr;
    MdNode* second = nullptr;
    uint64_t settledRevision = 0;
    for (int frame = 0; frame < 2; frame++) {
        TextView* view =
            TextView::New(&cx, source)
                ->MarkdownBlockParser(&NeverClaims)
                ->MarkdownBlockRenderer(StrL("card"), &RenderNothing);
        view->IntoEl();
        MdNode* doc =
            MdParseCachedForTest(&cx, a, source, &view->markdownExtensions);
        if (frame == 0) {
            first = doc;
            TextViewState* state = view->state.Get(&app);
            settledRevision = state ? state->revision : 0;
        } else {
            second = doc;
            TextViewState* state = view->state.Get(&app);
            utassert(state && state->revision == settledRevision);
            utassert(state->elementTextPtr == source.s);
        }
    }
    utassert(first && first == second);

    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

// state.rs set_text_extending_markdown_appends_and_keeps_selection: Markdown
// that extends the current text is appended and keeps the selection; text
// that is not an extension replaces it. Rust also checks its
// full_update_revision; this state has no background parse to restart, so
// the selection revision is the whole of it.
static void SetTextExtendingMarkdownAppendsAndKeepsSelection() {
    App app;
    Entity<TextViewState> entity = TextViewState::Markdown(&app, StrL("hello"));
    TextViewState* state = entity.Get(&app);
    uint64_t initial = state->selectionRevision;

    state->SetText(StrL("hello world"), &app);
    utassert(base::StrEq(state->Source(), StrL("hello world")));
    utassert(state->selectionRevision == initial);

    state->SetText(StrL("hello"), &app);
    utassert(base::StrEq(state->Source(), StrL("hello")));
    utassert(state->selectionRevision != initial);
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

// state.rs set_text_streaming_markdown_matches_a_full_parse: chunks that
// continue a heading, a paragraph, an inline code span, a list and a fenced
// code block, past the size Rust parses synchronously, stream in as appends
// and leave the same source a full set would. The document is parsed from
// the source when it renders, so the same source is the same parse.
static void SetTextStreamingMarkdownMatchesAFullParse() {
    App app;
    Entity<TextViewState> streamed =
        TextViewState::Markdown(&app, StrL("# Title"));
    TextViewState* state = streamed.Get(&app);
    uint64_t selection = state->selectionRevision;
    Arena* a = ArenaNew();
    StrBuilder text(a);
    text.Append(StrL("# Title"));
    // MAX_SYNC_FULL_REPLACE_BYTES / 5 + 1 words.
    StrBuilder filler(a);
    for (int i = 0; i < 4096 / 5 + 1; i++) {
        filler.Append(StrL("word "));
    }
    const Str chunks[] = {
        StrL("\n\nfirst para"), StrL("graph with `co"),
        StrL("de`\n\n- one\n"), StrL("- two\n\n```rust\nfn main() {"),
        StrL("}\n```\n\n"),     Str(filler.els, len(filler)),
        StrL("\n\nlast")};
    for (const Str& chunk : chunks) {
        text.Append(chunk);
        state->SetText(Str(text.els, len(text)), &app);
    }
    utassert(state->selectionRevision == selection);
    RhPark();
    utassert(base::StrEq(state->Source(), Str(text.els, len(text))));
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(a);
}

// state.rs set_text_extending_html_parses_it_again: HTML blocks carry no
// source spans, so an extension of HTML is a replacement.
static void SetTextExtendingHtmlParsesItAgain() {
    App app;
    Entity<TextViewState> streamed =
        TextViewState::Html(&app, StrL("<ul><li>a</li>"));
    TextViewState* state = streamed.Get(&app);
    uint64_t selection = state->selectionRevision;
    state->SetText(StrL("<ul><li>a</li><li>b</li></ul>"), &app);
    utassert(state->selectionRevision != selection);
    utassert(
        base::StrEq(state->Source(), StrL("<ul><li>a</li><li>b</li></ul>")));
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

// The first text run under `e` whose text holds `needle`.
static El* StreamTextEl(El* e, Str needle) {
    if (!e) {
        return nullptr;
    }
    if (e->kind == ElKind::Text && base::StrContains(e->text, needle)) {
        return e;
    }
    for (El* c = e->first; c; c = c->next) {
        if (El* t = StreamTextEl(c, needle)) {
            return t;
        }
    }
    return nullptr;
}

// stream_fade.rs fade_units_are_words_with_their_trailing_space and
// fade_units_split_cjk_by_character.
static void StreamFadeUnitsAreWordsOrCjkCharacters() {
    Vec<Span> units;
    StreamFadeUnits(StrL("hello one two  three"), 5, 20, &units);
    utassert(len(units) == 3);
    utassert(units[0].start == 5 && units[0].end == 10);
    utassert(units[1].start == 10 && units[1].end == 15);
    utassert(units[2].start == 15 && units[2].end == 20);
    // A unit that is only whitespace joins the word after it.
    VecClear(units);
    StreamFadeUnits(StrL("a  b"), 1, 4, &units);
    utassert(len(units) == 1 && units[0].start == 1 && units[0].end == 4);
    VecClear(units);
    StreamFadeUnits(StrL("abc"), 3, 3, &units);
    utassert(len(units) == 0);

    VecClear(units);
    StreamFadeUnits(StrL("你好，世界 ok"), 0, 18, &units);
    const int want[][2] = {{0, 3}, {3, 6}, {6, 9}, {9, 12}, {12, 16}, {16, 18}};
    utassert(len(units) == 6);
    for (int i = 0; i < 6 && i < len(units); i++) {
        utassert(units[i].start == want[i][0] && units[i].end == want[i][1]);
    }
    // Latin before CJK starts a unit at the script change.
    VecClear(units);
    StreamFadeUnits(StrL("ab中"), 0, 5, &units);
    utassert(len(units) == 2 && units[0].end == 2 && units[1].start == 2);
}

// inline.rs fade_highlights_tests: a fade takes its share of the colour and
// the background of whatever it lands on, and nothing outside it.
static void FadesLayerOverHighlightsInsideTheirRange() {
    Arena* a = ArenaNew();
    Rgba base = Rgba8(0, 0, 0, 255);
    TextSpan code;
    code.lo = 0;
    code.hi = 4;
    code.color = Rgba8(200, 0, 0, 255);
    code.bg = Rgba8(0, 0, 200, 200);
    TextFade half = {2, 6, 0.5f};
    const TextSpan* out = nullptr;
    int n = TextFadeSpans(a, 8, base, &code, 1, &half, 1, &out);
    utassert(n == 3);
    if (n == 3) {
        // Untouched highlight, faded highlight, faded plain text.
        utassert(out[0].lo == 0 && out[0].hi == 2 && out[0].color.a == 255 &&
                 out[0].bg.a == 200);
        utassert(out[1].lo == 2 && out[1].hi == 4 && out[1].color.r == 200 &&
                 out[1].color.a == 128 && out[1].bg.a == 100);
        utassert(out[2].lo == 4 && out[2].hi == 6 && out[2].color.a == 128 &&
                 out[2].color.r == 0 && out[2].bg.a == 0);
    }
    // No fades leave the highlights untouched: the same array comes back.
    utassert(TextFadeSpans(a, 8, base, &code, 1, nullptr, 0, &out) == 1 &&
             out == &code);
    ArenaDelete(a);
}

// inline.rs fades_explicit_decoration_colors_with_the_text. A fade of 0.75
// leaves a quarter of an explicit decoration colour. The underline is the
// span colour PaintTextSpans draws the rule in; a strikethrough is that
// same run colour, faded by TextFadeColor before the line is stroked.
static void FadesExplicitDecorationColorsWithTheText() {
    Arena* a = ArenaNew();
    TextSpan link = {};
    link.lo = 0;
    link.hi = 4;
    link.color = Rgba8(0, 0, 255, 255);
    link.underline = true;
    TextFade fade = {0, 4, 0.75f};
    const TextSpan* out = nullptr;
    int n = TextFadeSpans(a, 4, Rgba8(0, 0, 0, 255), &link, 1, &fade, 1, &out);
    utassert(n == 1 && out && out[0].underline);
    if (n == 1 && out) {
        utassert(out[0].color.b == 255 && out[0].color.a == 64);
    }
    Rgba strike = TextFadeColor(Rgba8(255, 0, 0, 255), 0.75f);
    utassert(strike.r == 255 && strike.a == 64);
    ArenaDelete(a);
}

// A staggered update fades word by word: each word starts a step after the
// one before it, so mid-fade the earlier words are further along.
static void StreamedWordsFadeInOneAfterAnother() {
    bool wasReduced = MotionReduced();
    MotionSetReduced(false);
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    win->frameNow = 100.0;
    Entity<TextViewState> entity = TextViewState::Markdown(&app, StrL("hello"));
    TextViewState* state = entity.Get(&app);
    state->SetMotion(TextViewMotion{}
                         .WithStreamFade(600.f)
                         .WithStreamFadeStagger(100.f)
                         .WithStreamFadeEasing(Easing::Linear()),
                     &app, win);
    TextView::New(&cx, entity)->IntoEl();

    state->PushStr(StrL(" one two  three"), &app, win);
    RhPark();
    TextView::New(&cx, entity)->IntoEl();
    utassert(len(state->fadeSegments) == 3);
    if (len(state->fadeSegments) == 3) {
        utassert(state->fadeSegments[0].range.start == 5);
        utassertnear((float)(state->fadeSegments[1].startedAt -
                             state->fadeSegments[0].startedAt),
                     0.1f);
        utassertnear((float)(state->fadeSegments[2].startedAt -
                             state->fadeSegments[0].startedAt),
                     0.2f);
    }

    // 150 ms in: the first word is a quarter lit, the second a twelfth, the
    // third has not started.
    win->frameNow = 100.15;
    a->Reset();
    El* view = TextView::New(&cx, entity)->IntoEl();
    El* run = StreamTextEl(view, StrL("three"));
    int n = 0;
    const TextFade* fades = run ? run->FadesGet(&n) : nullptr;
    utassert(fades && n == 3);
    if (fades && n == 3) {
        utassertnear(fades[0].fadeOut, 0.75f);
        utassertnear(fades[1].fadeOut, 1.f - 50.f / 600.f);
        utassertnear(fades[2].fadeOut, 1.f);
        utassert(StrEq(run->text, StrL("hello one two three")));
        utassert(fades[0].lo == 5 && fades[2].hi == len(run->text));
    }

    // Once the first word is lit it stops fading; the others carry on.
    win->frameNow = 100.65;
    a->Reset();
    view = TextView::New(&cx, entity)->IntoEl();
    run = StreamTextEl(view, StrL("three"));
    fades = run ? run->FadesGet(&n) : nullptr;
    utassert(fades && n == 2 && fades[0].lo == 10);
    win->frameNow = 101.0;
    a->Reset();
    TextView::New(&cx, entity)->IntoEl();
    utassert(len(state->fadeSegments) == 0);

    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
    MotionSetReduced(wasReduced);
}

static void TestStreamFadeTracksRenderedAppends() {
    bool wasReduced = MotionReduced();
    MotionSetReduced(false);
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    Entity<TextViewState> entity = TextViewState::Markdown(&app, StrL("hello"));
    TextViewState* state = entity.Get(&app);
    state->SetMotion(TextViewMotion{}.WithStreamFade(10000.f), &app, win);

    TextView::New(&cx, entity)->IntoEl();
    utassert(len(state->fadeSegments) == 0);

    // The appended bytes of the leaf fade; the text before them does not,
    // and nothing fades by opacity on a whole block any more.
    state->PushStr(StrL(" world"), &app, win);
    El* faded = TextView::New(&cx, entity)->IntoEl();
    utassert(len(state->fadeSegments) == 1);
    utassert(state->fadeSegments[0].range.start == 5 &&
             state->fadeSegments[0].range.end == 11);
    utassert(faded && faded->first && faded->first->style.opacity == 1.f);
    El* run = StreamTextEl(faded, StrL("world"));
    int n = 0;
    const TextFade* fades = run ? run->FadesGet(&n) : nullptr;
    utassert(fades && n == 1 && fades[0].lo == 5 && fades[0].hi == 11);
    utassert(fades && fades[0].fadeOut > 0.99f);

    state->SetText(StrL("replacement"), &app, win);
    TextView::New(&cx, entity)->IntoEl();
    utassert(len(state->fadeSegments) == 0);

    TextView* compat = TextView::New(&cx, entity)->StreamFade();
    utassert(compat->motionSet && compat->motion.streamFadeMs == 280.f);
    utassert(compat->motion.streamFadeStaggerMs == 10.f);

    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
    MotionSetReduced(wasReduced);
}

// state.rs: a_fade_repaints_on_a_timer_until_nothing_fades. Rust advances
// TestAppContext's clock; the tick here is the window timer the frame arms,
// fired by hand.
static void AFadeRepaintsOnATimerUntilNothingFades() {
    bool wasReduced = MotionReduced();
    MotionSetReduced(false);
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    Entity<TextViewState> entity = TextViewState::Markdown(&app, StrL("hello"));
    TextViewState* state = entity.Get(&app);
    state->SetMotion(TextViewMotion{}.WithStreamFade(10000.f), &app, win);
    TextView::New(&cx, entity)->IntoEl();
    utassert(state->fadeTick == 0 && len(win->timers) == 0);

    state->PushStr(StrL(" world"), &app, win);
    TextView::New(&cx, entity)->IntoEl();
    utassert(state->fadeTick != 0 && len(win->timers) == 1);
    utassert(win->timers[0].ms == 33);
    // A frame painted before the tick arms no second one.
    TextView::New(&cx, entity)->IntoEl();
    utassert(len(win->timers) == 1);

    // Each tick repaints once, and that frame schedules the next tick.
    for (int tick = 0; tick < 3; tick++) {
        WindowCancelTimer(win, state->fadeTick);
        TextViewState::OnFadeTick(state, &cx, nullptr);
        utassert(state->fadeTick == 0);
        TextView::New(&cx, entity)->IntoEl();
        utassert(state->fadeTick != 0 && len(win->timers) == 1);
    }

    // Replacing the text drops the fade, so the ticks stop.
    state->SetText(StrL("other"), &app, win);
    WindowCancelTimer(win, state->fadeTick);
    TextViewState::OnFadeTick(state, &cx, nullptr);
    TextView::New(&cx, entity)->IntoEl();
    utassert(state->fadeTick == 0 && len(win->timers) == 0);

    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
    MotionSetReduced(wasReduced);
}

// stream_fade.rs: stagger_holds_while_the_update_lights_up_within_one_fade
// and stagger_compresses_so_the_last_word_starts_within_one_fade.
static void TestStreamFadeStaggerStep() {
    TextViewMotion motion =
        TextViewMotion{}.WithStreamFade(600.f).WithStreamFadeStagger(100.f);
    utassert(motion.StaggerStepMs(0) == 0.f);
    utassert(motion.StaggerStepMs(1) == 0.f);
    utassert(motion.StaggerStepMs(3) == 100.f);
    // The 7th word starts at 600 ms, exactly one fade in -- still the
    // stagger as asked.
    utassert(motion.StaggerStepMs(7) == 100.f);
    utassertnear((float)motion.StaggerStepMs(8), 600.f / 7);
    utassertnear((float)(motion.StaggerStepMs(8) * 7), 600.f);
    utassert(motion.StaggerStepMs(31) == 20.f);
    utassert(motion.StaggerStepMs(201) == 3.f);
    TextViewMotion wide = motion.WithStreamFade(500.f)
                              .WithStreamFadeStagger(600.f);
    utassert(wide.StaggerStepMs(2) == 500.f);
    // Without a stagger nothing changes -- every update was already one
    // chunk.
    TextViewMotion plain = TextViewMotion{}.WithStreamFade(600.f);
    utassert(plain.StaggerStepMs(200) == 0.f);
    utassert(motion.WithStreamFade(0.f).StaggerStepMs(10) == 0.f);
}

// ─── selected_source_range
// ────────────────────────────────────────────────
//
// Ports of format/markdown.rs's selected_source_range_* and
// source_segments_* tests and state.rs's selected_source_range_* ones. Rust
// sets a rendered selection on the paragraph's inline state; here
// MdSelectedSourceRange takes the same selection of the node's rendered
// text. The two MDX cases (selected_source_range_maps_mdx_*) are not
// ported: MDX is not (src/markdown/readme.md).

#if GPUI_MARKDOWN_FULL
// first_paragraph / first_code_block.
static const MdNode* FirstOfKind(const MdNode* n, MdKind kind) {
    if (!n) {
        return nullptr;
    }
    if (n->kind == kind ||
        (kind == MdKind::Paragraph && n->kind == MdKind::Heading)) {
        return n;
    }
    if (n->kind != MdKind::Doc && n->kind != MdKind::Quote &&
        n->kind != MdKind::List && n->kind != MdKind::Item &&
        n->kind != MdKind::Group) {
        return nullptr;
    }
    for (const MdNode* c = n->first; c; c = c->next) {
        if (const MdNode* found = FirstOfKind(c, kind)) {
            return found;
        }
    }
    return nullptr;
}

// selected_rendered_range / selected_code_range: the source range behind
// [start, end) of the first paragraph (or code block) of `source`, as
// "start..end", or "None".
static TempStr SourceRangeTemp(const char* source, int start, int end,
                               MdKind kind = MdKind::Paragraph) {
    Arena* a = ArenaNew();
    MdNode* doc = MdParse(a, Str((char*)source));
    const MdNode* n = FirstOfKind(doc, kind);
    Span span;
    TempStr out = n && MdSelectedSourceRange(n, start, end).IntoRange(&span)
                      ? fmt("%d..%d", span.start, span.end)
                      : TempStr("None");
    ArenaDelete(a);
    return out;
}

static bool RangeIs(const char* source, int start, int end, const char* want,
                    MdKind kind = MdKind::Paragraph) {
    return base::StrEq(SourceRangeTemp(source, start, end, kind), want);
}

static bool CodeRangeIs(const char* source, int start, int end,
                        const char* want) {
    return RangeIs(source, start, end, want, MdKind::Code);
}

static bool HasSegment(const MdRun* r, int rs, int re, int ss, int se,
                       bool linear) {
    for (int i = 0; r && i < r->segmentCount; i++) {
        const SourceSegment& s = r->segments[i];
        if (s.renderedStart == rs && s.renderedEnd == re &&
            s.sourceStart == ss && s.sourceEnd == se && s.linear == linear) {
            return true;
        }
    }
    return false;
}

// selected_source_range_uses_the_selected_identical_styled_occurrence,
// selected_source_range_maps_partial_styled_text,
// selected_source_range_crosses_style_boundaries,
// selected_source_range_maps_inline_code_in_merged_styled_node.
static void TestSourceRangeStyled() {
    utassert(RangeIs("**same** then **same**", 10, 14, "16..20"));
    utassert(RangeIs("**same** then **same**", 11, 13, "17..19"));
    utassert(RangeIs("left **bold** right", 2, 12, "2..16"));
    utassert(RangeIs("**left `code` right**", 5, 9, "8..12"));
}

// source_segments_compact_contiguous_one_to_one_mappings,
// source_segments_keep_non_linear_mappings_atomic.
static void TestSourceSegmentsCompact() {
    Arena* a = ArenaNew();
    MdNode* doc = MdParse(a, StrL("plain text"));
    const MdRun* r = FirstOfKind(doc, MdKind::Paragraph)->runFirst;
    utassert(r && r->segmentCount == 1 && HasSegment(r, 0, 10, 0, 10, true));
    utassert(RangeIs("plain text", 2, 7, "2..7"));

    doc = MdParse(a, StrL("a\\* &amp; b"));
    r = FirstOfKind(doc, MdKind::Paragraph)->runFirst;
    // "ordinary characters should be compacted into runs"
    utassert(r && r->segmentCount < len(r->text));
    utassert(HasSegment(r, 1, 2, 1, 3, false));
    utassert(HasSegment(r, 3, 4, 4, 9, false));
    utassert(RangeIs("a\\* &amp; b", 1, 2, "1..3"));
    utassert(RangeIs("a\\* &amp; b", 3, 4, "4..9"));
    ArenaDelete(a);
}

// `pre` + `unit` repeated `n` times + `post`, NUL-terminated in `a`.
static Str Repeat(Arena* a, const char* pre, const char* unit, int n,
                  const char* post) {
    int lp = (int)strlen(pre), lu = (int)strlen(unit), lq = (int)strlen(post);
    int total = lp + lu * n + lq;
    char* buf = (char*)Alloc(a, total + 1);
    memcpy(buf, pre, (size_t)lp);
    for (int i = 0; i < n; i++) {
        memcpy(buf + lp + i * lu, unit, (size_t)lu);
    }
    memcpy(buf + lp + lu * n, post, (size_t)lq);
    buf[total] = 0;
    return Str(buf, total);
}

// The segments `AlignedSourceSegments` produced, against `want` rows of
// {renderedStart, renderedEnd, sourceStart, sourceEnd, linear}.
static bool SegmentsAre(const Vec<SourceSegment>& got, const int (*want)[5],
                        int n) {
    if (len(got) != n) {
        return false;
    }
    for (int i = 0; i < n; i++) {
        const SourceSegment& s = got[i];
        if (s.renderedStart != want[i][0] || s.renderedEnd != want[i][1] ||
            s.sourceStart != want[i][2] || s.sourceEnd != want[i][3] ||
            s.linear != (want[i][4] != 0)) {
            return false;
        }
    }
    return true;
}

// source_alignment_compacts_long_whitespace_runs: a long run of blanks is
// one segment, and the compaction as it goes never holds one per character.
static void TestSourceAlignmentCompactsLongWhitespaceRuns() {
    Arena* a = ArenaNew();
    Str raws[3] = {
        Repeat(a, "", "a ", 16384, ""),
        Repeat(a, "a", " ", 32768, "b"),
        Repeat(a, "a", " \t", 16384, "b\n"),
    };
    for (Str raw : raws) {
        Vec<SourceSegment> segments;
        AlignedSourceSegments(a, raw, raw, 7, true, true, segments);
        const int want[1][5] = {{0, len(raw), 7, 7 + len(raw), 1}};
        utassert(SegmentsAre(segments, want, 1));
        // "compaction must not retain a per-character allocation"
        utassert(segments.cap < 64);
    }
    ArenaDelete(a);
}

// source_alignment_preserves_multiline_code_and_final_newline.
static void TestSourceAlignmentPreservesMultilineCodeAndFinalNewline() {
    Arena* a = ArenaNew();
    Str raw = Repeat(a, "", "x\n", 16384, "");
    Str rendered(raw.s, len(raw) - 1);
    Vec<SourceSegment> segments;
    AlignedSourceSegments(a, raw, rendered, 4, false, false, segments);
    const int want[1][5] = {{0, len(rendered), 4, 4 + len(rendered), 1}};
    utassert(SegmentsAre(segments, want, 1));

    Vec<SourceSegment> quote;
    AlignedSourceSegments(a, StrL("a\n> \n"), StrL("a\n\n"), 0, false, false,
                          quote);
    const int wantQuote[2][5] = {{0, 2, 0, 2, 1}, {2, 3, 2, 5, 0}};
    utassert(SegmentsAre(quote, wantQuote, 2));
    ArenaDelete(a);
}

// source_alignment_keeps_soft_breaks_and_entities_atomic.
static void TestSourceAlignmentKeepsSoftBreaksAndEntitiesAtomic() {
    Arena* a = ArenaNew();
    Vec<SourceSegment> soft;
    AlignedSourceSegments(a, StrL("a \r\nb"), StrL("a b"), 9, true, true, soft);
    const int wantSoft[3][5] = {
        {0, 1, 9, 10, 1}, {1, 2, 11, 13, 0}, {2, 3, 13, 14, 1}};
    utassert(SegmentsAre(soft, wantSoft, 3));

    Str entity = StrL("&NotEqualTilde;");
    // U+2242 U+0338.
    Str decoded = StrL("\xE2\x89\x82\xCC\xB8");
    Vec<SourceSegment> atomic;
    AlignedSourceSegments(a, entity, decoded, 3, true, true, atomic);
    const int wantAtomic[1][5] = {{0, len(decoded), 3, 3 + len(entity), 0}};
    utassert(SegmentsAre(atomic, wantAtomic, 1));
    ArenaDelete(a);
}

// source_alignment_resumes_after_unmapped_characters.
static void TestSourceAlignmentResumesAfterUnmappedCharacters() {
    Arena* a = ArenaNew();
    Str raw = Repeat(a, "", "abc", 4096, "");
    const char* replacement = "\xEF\xBF\xBD"; // U+FFFD
    SourceCharIndex positions;
    utassert(SourceCharOffset(raw, 0, "b", 1, &positions) == 1);
    // "successful scans need no index"
    utassert(!positions.built);
    utassert(SourceCharOffset(raw, 0, replacement, 3, &positions) == -1);
    // "failed scans must not be repeated"
    utassert(positions.built);
    utassert(SourceCharOffset(raw, 2, "b", 1, &positions) == 4);
    utassert(SourceCharOffset(raw, len(raw), "a", 1, &positions) == -1);

    Str missing = Repeat(a, "", replacement, 4096, "");
    int m = len(missing);
    Vec<SourceSegment> resumed;
    AlignedSourceSegments(a, raw, Repeat(a, "", replacement, 4096, "abc"), 5,
                          true, true, resumed);
    const int wantResumed[1][5] = {{m, m + 3, 5, 8, 1}};
    utassert(SegmentsAre(resumed, wantResumed, 1));

    Vec<SourceSegment> entity;
    AlignedSourceSegments(a, StrL("&amp;z"),
                          Repeat(a, "", replacement, 4096, "&z"), 0, true, true,
                          entity);
    const int wantEntity[2][5] = {{m, m + 1, 0, 5, 0}, {m + 1, m + 2, 5, 6, 1}};
    utassert(SegmentsAre(entity, wantEntity, 2));
    ArenaDelete(a);
}

// source_alignment_parses_long_text_and_code_without_selection.
static void TestSourceAlignmentParsesLongTextAndCode() {
    Arena* a = ArenaNew();
    Str source = Repeat(a, "", "a ", 4096, "end");
    MdNode* doc = MdParse(a, source);
    const MdNode* paragraph = FirstOfKind(doc, MdKind::Paragraph);
    utassert(paragraph && paragraph->runFirst && !paragraph->runFirst->next);
    const MdRun* r = paragraph->runFirst;
    utassert(r && base::StrEq(r->text, source));
    utassert(r && r->segmentCount == 1 && r->segments[0].sourceStart == 0 &&
             r->segments[0].sourceEnd == len(source));
    utassert(RangeIs(source.s, len(source) - 3, len(source),
                     fmt("%d..%d", len(source) - 3, len(source)).s));

    Str body = Repeat(a, "", "x\n", 4096, "");
    Str code = Repeat(a, "```\n", "x\n", 4096, "```");
    doc = MdParse(a, code);
    utassert(FirstOfKind(doc, MdKind::Code) != nullptr);
    utassert(CodeRangeIs(code.s, len(body) - 2, len(body) - 1,
                         fmt("%d..%d", len(body) + 2, len(body) + 3).s));
    ArenaDelete(a);
}

// selected_source_range_maps_inline_code_delimiters_and_boundaries,
// selected_source_range_maps_footnote_reference_syntax.
static void TestSourceRangeInlineCodeAndFootnote() {
    utassert(RangeIs("`code` x", 0, 4, "1..5"));
    utassert(RangeIs("`code` x", 5, 6, "7..8"));
    utassert(RangeIs("`code` x", 3, 6, "4..8"));
    utassert(RangeIs("`` code ` value ``", 0, 4, "3..7"));
    utassert(RangeIs("`` code ` value ``", 5, 6, "8..9"));
    utassert(RangeIs("`&amp;`", 0, 5, "1..6"));

    const char* note = "before[^note] after\n\n[^note]: body";
    utassert(RangeIs(note, 0, 6, "0..6"));
    if (TestMarkdownIsFull()) {
        utassert(RangeIs(note, 6, 7, "6..13"));
        utassert(RangeIs(note, 7, 13, "13..19"));
        utassert(RangeIs(note, 4, 9, "4..15"));
    }
}

// selected_source_range_maps_math_block_body,
// selected_source_range_maps_fenced_code_body_after_matching_info_string,
// selected_source_range_excludes_closing_fence_candidate,
// selected_source_range_maps_indented_code_content,
// selected_source_range_maps_multiline_indented_code,
// selected_source_range_maps_fenced_code_nested_in_a_list,
// selected_source_range_maps_fenced_code_nested_in_a_blockquote,
// selected_source_range_maps_fenced_code_with_blank_lines_and_repeated_text.
static void TestSourceRangeCodeBlocks() {
    utassert(CodeRangeIs("$$\nx + y\n$$", 0, 5, "3..8"));
    utassert(CodeRangeIs("$$\nx + y\n$$", 2, 3, "5..6"));
    utassert(CodeRangeIs("```rust\nrust\n```", 0, 4, "8..12"));
    utassert(CodeRangeIs("````text\n```\n````", 0, 3, "9..12"));
    utassert(CodeRangeIs("    rust", 0, 4, "4..8"));
    const char* indented = "    one\n    two\n    three";
    utassert(CodeRangeIs(indented, 0, 3, "4..7"));
    utassert(CodeRangeIs(indented, 4, 7, "12..15"));
    utassert(CodeRangeIs(indented, 0, 13, "4..25"));
    const char* list = "- ```rust\n  one\n  two\n  ```";
    utassert(CodeRangeIs(list, 0, 3, "12..15"));
    utassert(CodeRangeIs(list, 4, 7, "18..21"));
    utassert(CodeRangeIs(list, 0, 7, "12..21"));
    const char* quote = "> ```\n> one\n> two\n> ```";
    utassert(CodeRangeIs(quote, 0, 3, "8..11"));
    utassert(CodeRangeIs(quote, 4, 7, "14..17"));
    utassert(CodeRangeIs(quote, 0, 7, "8..17"));
    const char* blank = "```\nsame\n\nsame\n```";
    utassert(CodeRangeIs(blank, 0, 4, "4..8"));
    utassert(CodeRangeIs(blank, 6, 10, "10..14"));
    utassert(CodeRangeIs(blank, 0, 10, "4..14"));
}

// selected_source_range_maps_the_whole_markdown_escape,
// selected_source_range_maps_after_an_escaped_backslash,
// selected_source_range_does_not_borrow_an_escape_from_the_previous_node,
// selected_source_range_does_not_shift_a_hard_break_after_an_escape.
static void TestSourceRangeEscapes() {
    utassert(RangeIs("\\*", 0, 1, "0..2"));
    utassert(RangeIs("a\\\\b", 1, 2, "1..3"));
    utassert(RangeIs("a\\\\b", 2, 3, "3..4"));
    utassert(RangeIs("a\\\\b", 1, 3, "1..4"));
    utassert(RangeIs("\\\\\\\\b", 2, 3, "4..5"));
    utassert(RangeIs("a\\\\$x$", 2, 3, "3..4"));
    utassert(RangeIs("a\\\\$x$", 1, 3, "1..4"));
    utassert(RangeIs("a\\\\  \nb", 2, 3, "3..6"));
    utassert(RangeIs("a\\\\  \nb", 1, 3, "1..6"));
}

// source_segments_keep_an_entity_as_long_as_its_characters_atomic: `&acE;`
// decodes to U+223E U+0333, five bytes each, but not one for one.
static void TestSourceSegmentsKeepAnEntityAsLongAsItsCharactersAtomic() {
    Arena* a = ArenaNew();
    const char* source = "a &acE; b";
    MdNode* doc = MdParse(a, Str(source));
    const MdRun* r = FirstOfKind(doc, MdKind::Paragraph)->runFirst;
    utassert(r && StrEq(r->text, StrL("a \xE2\x88\xBE\xCC\xB3 b")));
    utassert(r && r->segmentCount == 3);
    utassert(HasSegment(r, 0, 2, 0, 2, true));
    utassert(HasSegment(r, 2, 7, 2, 7, false));
    utassert(HasSegment(r, 7, 9, 7, 9, true));
    // Selecting the combining mark alone reports the whole entity.
    utassert(RangeIs(source, 5, 7, "2..7"));
    ArenaDelete(a);
}

// selected_source_range_keeps_inline_code_escapes_literal,
// selected_source_range_maps_each_literal_backslash_in_fenced_code,
// selected_source_range_maps_literal_backslashes_in_indented_code,
// selected_source_range_maps_literal_backslashes_in_nested_fences,
// selected_source_range_maps_text_after_an_escape_character_for_character.
static void TestSourceRangeLiteralBackslashes() {
    utassert(RangeIs("`a\\\\b`", 1, 2, "2..3"));
    utassert(RangeIs("`a\\\\b`", 2, 3, "3..4"));
    utassert(RangeIs("`a\\*b`", 1, 2, "2..3"));
    utassert(RangeIs("`a\\*b`", 2, 3, "3..4"));
    // The same punctuation is still an escape outside code.
    utassert(RangeIs("a\\*b", 1, 2, "1..3"));

    const char* source = "```\na\\\\b\n```";
    utassert(CodeRangeIs(source, 1, 2, "5..6"));
    utassert(CodeRangeIs(source, 2, 3, "6..7"));
    utassert(CodeRangeIs(source, 1, 3, "5..7"));
    const char* punctuation = "```\na\\*b\n```";
    utassert(CodeRangeIs(punctuation, 1, 2, "5..6"));
    utassert(CodeRangeIs(punctuation, 2, 3, "6..7"));
    utassert(CodeRangeIs("```\na\\\\b\r\n```", 1, 3, "5..7"));
    const char* multiline = "```\na\\\\\nb\n```";
    utassert(CodeRangeIs(multiline, 1, 2, "5..6"));
    utassert(CodeRangeIs(multiline, 2, 3, "6..7"));
    utassert(CodeRangeIs(multiline, 3, 4, "7..8"));
    utassert(CodeRangeIs(multiline, 4, 5, "8..9"));

    const char* indented = "    one\n    a\\\\b";
    utassert(CodeRangeIs(indented, 5, 6, "13..14"));
    utassert(CodeRangeIs(indented, 6, 7, "14..15"));
    utassert(CodeRangeIs(indented, 5, 7, "13..15"));

    const char* nested[] = {"- ```\n  a\\\\b\n  ```", "> ```\n> a\\\\b\n> ```"};
    for (const char* fence : nested) {
        utassert(CodeRangeIs(fence, 1, 2, "9..10"));
        utassert(CodeRangeIs(fence, 2, 3, "10..11"));
    }

    const char* escaped = "\\*abc";
    utassert(RangeIs(escaped, 0, 1, "0..2"));
    utassert(RangeIs(escaped, 2, 3, "3..4"));
    utassert(RangeIs(escaped, 0, 2, "0..3"));
    // Only punctuation escapes, so a backslash before a letter is text:
    // "\été".
    const char* letter = "\\\xC3\xA9t\xC3\xA9";
    utassert(RangeIs(letter, 0, 1, "0..1"));
    utassert(RangeIs(letter, 1, 3, "1..3"));
}

// selected_source_range_includes_a_trailing_inline_image, _a_leading_,
// _an_enclosed_, excludes_an_unreached_inline_image and
// includes_consecutive_inline_images. An image has no rendered text of its
// own, so "before " is 0..7 and " after" follows it.
static void TestSourceRangeImages() {
    utassert(RangeIs("before ![alt](image.png)", 0, 7, "0..24"));
    utassert(RangeIs("![alt](image.png) after", 0, 6, "0..23"));
    const char* enclosed = "before ![alt](image.png) after";
    utassert(RangeIs(enclosed, 0, 13, "0..30"));
    utassert(RangeIs(enclosed, 0, 3, "0..3"));
    // " after" selected from its third byte: "fter", after the image.
    utassert(RangeIs(enclosed, 9, 13, "26..30"));
    utassert(
        RangeIs("![first](one.png)![second](two.png) after", 0, 6, "0..41"));
}

// selected_source_range_maps_decoded_entity_to_its_source_syntax,
// selected_source_range_maps_around_named_and_numeric_entities,
// selected_source_range_rejects_mapped_block_plus_unmappable_entity.
static void TestSourceRangeEntities() {
    Arena* a = ArenaNew();
    MdNode* doc = MdParse(a, StrL("A &amp; B"));
    utassert(TextIs(a, (MdNode*)FirstOfKind(doc, MdKind::Paragraph), "A & B"));
    utassert(RangeIs("A &amp; B", 2, 3, "2..7"));

    const char* refs = "Copyright &copy; &#x1F600; &#169; 2024";
    utassert(RangeIs(refs, 0, 9, "0..9"));
    utassert(RangeIs(refs, 10, 12, "10..16"));
    utassert(RangeIs(refs, 13, 17, "17..26"));
    utassert(RangeIs(refs, 18, 20, "27..33"));
    utassert(RangeIs(refs, 21, 25, "34..38"));
    utassert(RangeIs(refs, 8, 22, "8..35"));

    // selected_source_range_maps_numeric_entities_rendered_as_replacement
    // _characters: each renders as U+FFFD, three bytes long.
    const char* replaced = "a &#0; &#xD800; &#x110000; b";
    utassert(RangeIs(replaced, 2, 5, "2..6"));
    utassert(RangeIs(replaced, 6, 9, "7..15"));
    utassert(RangeIs(replaced, 10, 13, "16..26"));
    utassert(RangeIs(replaced, 14, 15, "27..28"));

    // Two paragraphs: the document's range is the merge of each one's.
    doc = MdParse(a, StrL("mapped\n\nA &amp; B"));
    const MdNode* mapped = Child(doc, 0);
    const MdNode* entity = Child(doc, 1);
    SourceRangeSelection selected = MdSelectedSourceRange(mapped, 0, 6);
    selected.Merge(MdSelectedSourceRange(entity, 2, 2));
    Span span;
    utassert(selected.IntoRange(&span) && span.start == 0 && span.end == 6);
    selected.Merge(MdSelectedSourceRange(entity, 2, 3));
    utassert(selected.IntoRange(&span) && span.start == 0 && span.end == 15);
    ArenaDelete(a);
}

// selected_source_range_maps_soft_breaks_with_source_prefixes,
// selected_source_range_maps_soft_breaks_with_trailing_spaces_and_crlf.
// markdown.rs uses these ranges to pin folded spaces, comment boundaries
// and the line start after an HTML break to their original bytes.
static void TestSourceRangesAcrossFoldedWhitespace() {
    utassert(RangeIs("two  spaces", 0, 4, "0..4"));
    utassert(RangeIs("two  spaces", 3, 4, "3..4"));
    utassert(RangeIs("two  spaces", 4, 5, "5..6"));
    utassert(RangeIs("two  spaces", 4, 10, "5..11"));
    utassert(RangeIs("Text <!-- note --> after.", 0, 4, "0..4"));
    utassert(RangeIs("Text <!-- note --> after.", 5, 11, "19..25"));
    utassert(RangeIs("line one<br>\nline two", 9, 17, "13..21"));
    utassert(RangeIs("line one<br>\nline two", 10, 17, "14..21"));
}

static void TestSourceRangeSoftBreaks() {
    // selected_source_range_maps_cjk_joined_across_a_soft_break.
    utassert(RangeIs("第一\n第二", 0, 6, "0..6"));
    utassert(RangeIs("第一\n第二", 6, 12, "7..13"));
    utassert(RangeIs("第一\n第二", 0, 12, "0..13"));
    utassert(RangeIs("a\n   b", 0, 1, "0..1"));
    utassert(RangeIs("a\n   b", 2, 3, "5..6"));
    utassert(RangeIs("a\n   b", 0, 3, "0..6"));
    utassert(RangeIs("> a\n> b", 0, 1, "2..3"));
    utassert(RangeIs("> a\n> b", 2, 3, "6..7"));
    utassert(RangeIs("> a\n> b", 0, 3, "2..7"));
    utassert(RangeIs("- a\n  b", 0, 1, "2..3"));
    utassert(RangeIs("- a\n  b", 2, 3, "6..7"));
    utassert(RangeIs("- a\n  b", 0, 3, "2..7"));

    utassert(RangeIs("a \nb", 0, 1, "0..1"));
    utassert(RangeIs("a \nb", 1, 2, "2..3"));
    utassert(RangeIs("a \nb", 2, 3, "3..4"));
    utassert(RangeIs("a \nb", 0, 3, "0..4"));
    utassert(RangeIs("a \r\nb", 1, 2, "2..4"));
    utassert(RangeIs("a \r\nb", 2, 3, "4..5"));
    utassert(RangeIs("a\r\nb", 0, 1, "0..1"));
    utassert(RangeIs("a\r\nb", 2, 3, "3..4"));
    utassert(RangeIs("a\r\nb", 0, 3, "0..4"));
}

// state.rs selected_source_range_keeps_global_offsets_after_incremental_
// tail_parse. The C++ parse is always of the whole source, so the appended
// paragraph's offsets are the document's without a tail offset to add.
static void TestSourceRangeAfterAppend() {
    Arena* a = ArenaNew();
    MdNode* doc = MdParse(a, StrL("first\n\nsecond\n\n**\xC3\xA9"
                                  "cho**"));
    utassert(Children(doc) == 3);
    Span span;
    utassert(MdSelectedSourceRange(Child(doc, 2), 0, 5).IntoRange(&span) &&
             span.start == 17 && span.end == 22);
    ArenaDelete(a);
}

// The view's own path: the runs a frame painted, each carrying the source
// map of the run it came from, and a selection over them. A run painted as
// two word elements maps each from its own offset into the run.
static void TestSourceRangeOverPaintedRuns() {
    Arena* a = ArenaNew();
    MdNode* doc = MdParse(a, StrL("**same** then **same**"));
    const MdNode* p = FirstOfKind(doc, MdKind::Paragraph);
    EntityId owner = EntityId{7, 1};
    PaintCtx ctx;
    SelSourceMap maps[8];
    int nMaps = 0;
    for (const MdRun* r = p->runFirst; r; r = r->next) {
        // " then " as two words, the way Inline splits a run.
        int starts[2] = {0, len(r->text)};
        int nWords = 1;
        if (len(r->text) == 6) {
            starts[1] = 1;
            nWords = 2;
        }
        for (int w = 0; w < nWords; w++) {
            int end = w + 1 < nWords ? starts[w + 1] : len(r->text);
            SelSourceMap& m = maps[nMaps++];
            m.segments = r->segments;
            m.count = r->segmentCount;
            m.offset = starts[w];
            TextHit h;
            h.text = Str((char*)r->text.s + starts[w], end - starts[w]);
            h.docOff = ctx.textDocLen;
            h.owner = owner;
            h.map = &m;
            VecAppend(ctx.texts, h);
            ctx.textDocLen += len(h.text) + 1;
        }
    }
    // Runs: "same" 0..4, " " 5..6, "then " 7..12, "same" 13..17.
    Span span;
    utassert(TextHitsSourceRange(&ctx, 13, 17, 0, owner).IntoRange(&span) &&
             span.start == 16 && span.end == 20);
    utassert(TextHitsSourceRange(&ctx, 8, 10, 0, owner).IntoRange(&span) &&
             span.start == 10 && span.end == 12);
    // Another view's runs have no part in it.
    utassert(TextHitsSourceRange(&ctx, 13, 17, 0, EntityId{8, 1})
                 .kind == SourceRangeSelection::Unselected);
    VecReset(ctx.texts);
    ArenaDelete(a);
}

static void PaintedImageMappingIncludesSelectedRunBoundaries() {
    PaintCtx paint;
    EntityId owner{7, 1};
    SelBlock block;
    SelSource source;
    source.block = &block;
    SourceSegment segments[3] = {{0, 2, 0, 2}, {0, 1, 2, 12}, {0, 2, 12, 14}};
    SelSourceMap maps[3];
    for (int i = 0; i < 3; i++) {
        segments[i].linear = i != 1;
        maps[i].segments = &segments[i];
        maps[i].count = 1;
        maps[i].atomic = i == 1;
        TextHit hit;
        hit.owner = owner;
        hit.src = &source;
        hit.map = &maps[i];
        hit.atom = i == 1;
        hit.text = i == 1 ? Str{} : StrL("ab");
        hit.docOff = i == 0 ? 0 : i == 1 ? 3 : 5;
        VecAppend(paint.texts, hit);
    }
    Span range;
    utassert(TextHitsSourceRange(&paint, 0, 2, 0, owner).IntoRange(&range));
    utassert(range.start == 0 && range.end == 12);
    utassert(TextHitsSourceRange(&paint, 7, 5, 0, owner).IntoRange(&range));
    utassert(range.start == 2 && range.end == 14);
    utassert(TextHitsSourceRange(&paint, 0, 1, 0, owner).IntoRange(&range));
    utassert(range.start == 0 && range.end == 1);
    VecReset(paint.texts);
}

// selected_source_range_returns_full_markdown_source_for_select_all,
// selected_source_range_returns_none_for_html.
static void TestSourceRangeSelectAllAndHtml() {
    App app;
    Entity<TextViewState> md =
        TextViewState::Markdown(&app, StrL("**quick** value"));
    Entity<TextViewState> html =
        TextViewState::Html(&app, StrL("<b>quick</b>"));
    Window window;
    window.app = &app;
    TextHit first;
    first.text = StrL("quick");
    first.owner = md.id;
    first.bounds = {0, 0, 40, 20};
    VecAppend(window.paint.texts, first);
    TextHit other;
    other.text = StrL("quick");
    other.docOff = 6;
    other.owner = html.id;
    other.bounds = {0, 20, 40, 20};
    VecAppend(window.paint.texts, other);
    window.paint.textDocLen = 12;

    Span span;
    md.Get(&app)->SelectAll(&window, &app);
    utassert(md.Get(&app)->SelectedSourceRange(&window, &span) &&
             span.start == 0 && span.end == 15);
    html.Get(&app)->SelectAll(&window, &app);
    utassert(!html.Get(&app)->SelectedSourceRange(&window, &span));

    WindowSelectionFree(&window);
    VecReset(window.paint.texts);
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

#endif

static void AppendBlockText(StrBuilder& text, const MdNode* node) {
    for (const MdRun* run = node->runFirst; run; run = run->next)
        text.Append(run->text);
    for (const MdNode* child = node->first; child; child = child->next)
        AppendBlockText(text, child);
}

static Str BlockTreeText(Arena* a, const MdNode* node) {
    StrBuilder text(a);
    if (node) AppendBlockText(text, node);
    return text.TakeStr();
}

// markdown.rs q_is_drawn_in_quotation_marks.
static void HtmlQuotesRenderAtTheirNestingDepth(Arena* a) {
    const Str html =
        StrL("<p>A <q>quotation</q> and <q>a <q>nested</q> one</q>.</p>");
    const Str htmlExpected = StrL("A “quotation” and “a ‘nested’ one”.");
    utassert(StrEq(BlockTreeText(a, HtmlParse(a, html)), htmlExpected));

    Str source =
        fmt("A <q>quotation</q> in a line, and one "
            "<q>with a <q>quotation</q> in it</q>, "
            "<strong><q>bold</q></strong>.\n\n%s\n",
            html);
    const auto* doc = MdParse(a, source);
    if (!TestMarkdownIsFull()) {
        utassert(StrContains(BlockTreeText(a, doc), StrL("<q>quotation</q>")));
        return;
    }
    utassert(doc && doc->first && doc->first != doc->last);
    if (!doc || !doc->first || doc->first == doc->last) return;
    utassert(StrEq(BlockTreeText(a, doc->first),
                   StrL("A “quotation” in a line, and one “with a ‘quotation’ "
                        "in it”, “bold”.")));
    utassert(StrEq(BlockTreeText(a, doc->last), htmlExpected));
    const MdRun* opening = nullptr;
    int bold = 0;
    for (const MdRun* run = doc->first->runFirst; run; run = run->next) {
        if (!opening && StrEq(run->text, StrL("“"))) opening = run;
        if (run->marks & MdBold) bold += len(run->text);
    }
    utassert(bold == len(StrL("“bold”")));
    utassert(opening && opening->segmentCount == 1);
    if (opening && opening->segmentCount == 1) {
        const auto& segment = opening->segments[0];
        utassert(segment.renderedStart == 0 &&
                 segment.renderedEnd == len(StrL("“")));
        utassert(segment.sourceStart == 2 && segment.sourceEnd == 5 &&
                 !segment.linear);
    }
}

static int CheckFootnoteLinks(const MdNode* paragraph, const Str* labels,
                              const Str* hrefs, int count) {
    int linked = 0;
    for (const MdRun* r = paragraph->runFirst; r; r = r->next) {
        if (!(r->marks & MdLink)) continue;
        if (linked < count) {
            utassert(StrEq(r->text, labels[linked]));
            utassert(StrEq(r->href, hrefs[linked]));
        }
        linked++;
    }
    return linked;
}

// markdown.rs footnote conversion, source targets and back links.
static void TestNumberedMarkdownFootnotes(Arena* a) {
    MdNode* doc = MdParse(
        a, StrL("A sentence with a footnote[^note], another one[^2], and the "
                "first again[^note].\n\n[^note]: The first footnote.\n"
                "[^2]: The second footnote.\n\n"
                "The text goes on after the definitions."));
    if (!TestMarkdownIsFull()) {
        utassert(!doc->footnotes);
        utassert(StrContains(BlockTreeText(a, doc), StrL("footnote[^note]")));
        return;
    }
    utassert(doc->footnotes && doc->footnotes->count == 5);
    const MdNode* list = doc->last;
    utassert(list && list->kind == MdKind::List && list->ordered &&
             list->start == 1 && list->blockStart < 0);
    if (!list || !list->first || !list->last || !list->first->first) return;
    const Str callLabels[] = {StrL("1"), StrL("2"), StrL("1")};
    const Str callHrefs[] = {StrL("#fn-1"), StrL("#fn-2"), StrL("#fn-1")};
    utassert(CheckFootnoteLinks(doc->first, callLabels, callHrefs, 3) == 3);
    int raised = 0;
    for (const MdRun* run = doc->first->runFirst; run; run = run->next)
        if (run->script == TextScript::Super) raised++;
    utassert(raised == 3);
    utassert(StrContains(MdToMarkdown(a, doc->first),
                         StrL("[<sup>1</sup>](#fn-1)")));
    const Str backLabels[] = {StrL("\xE2\x86\xA9"), StrL("\xE2\x86\xA9"),
                              StrL("2")};
    const Str backHrefs[] = {StrL("#fnref-1"), StrL("#fnref-1-2"),
                             StrL("#fnref-1-2")};
    utassert(CheckFootnoteLinks(list->first->first, backLabels, backHrefs, 3) ==
             3);
    utassert(list->first->first->runLast->script == TextScript::Super);
    utassert(doc->first->next && doc->first->next->next == list);
    utassert(StrEq(NodeText(a, doc->first->next),
                   StrL("The text goes on after the definitions.")));

    doc = MdParse(a, StrL("Defined[^a] and undefined[^x].\n\n[^a]: Used.\n\n"
                          "[^b]: Never referenced."));
    utassert(StrContains(BlockTreeText(a, doc),
                         StrL("Defined1 and undefined[^x].")));
    utassert(!StrContains(BlockTreeText(a, doc), StrL("Never referenced.")));
    utassert(doc->last->first == doc->last->last);

    doc = MdParse(a, StrL("First[^a], then[^b].\n\n[^b]: B cites[^c].\n\n"
                          "[^a]: A.\n\n[^c]: C."));
    utassert(StrContains(BlockTreeText(a, doc), StrL("B cites3.")));
    utassert(doc->last->first->next->next == doc->last->last);
    utassert(StrContains(BlockTreeText(a, doc->last->first), StrL("A.")));
    utassert(StrContains(BlockTreeText(a, doc->last->last), StrL("C.")));

    doc =
        MdParse(a, StrL("Text[^a] and[^b].\n\n[^a]: A.\n\n[^b]: B, see[^a]."));
    utassert(CheckFootnoteLinks(doc->last->first->first, backLabels, backHrefs,
                                3) == 3);

    doc =
        MdParse(a, StrL("Quoted[^q] and listed[^l].\n\n> [^q]: In a quote.\n\n"
                        "- item\n\n  [^l]: In a list."));
    utassert(doc->last->first->next == doc->last->last);
    utassert(
        StrContains(BlockTreeText(a, doc->last->first), StrL("In a quote.")));
    utassert(
        StrContains(BlockTreeText(a, doc->last->last), StrL("In a list.")));

    doc = MdParse(a, StrL("Run it[^run].\n\n[^run]: Like this:\n\n"
                          "    ```\n    cargo run\n    ```"));
    const MdNode* item = doc->last->first;
    utassert(item && item->first && item->first->next &&
             item->first->next->kind == MdKind::Code);
    utassert(item && item->last->kind == MdKind::Paragraph &&
             StrEq(NodeText(a, item->last), backLabels[0]));

    doc = MdParse(a, StrL("One[^n] two[^n].\n\n[^n]: Note."));
    utassert(doc->footnotes && doc->footnotes->count == 3);
    if (doc->footnotes && doc->footnotes->count == 3) {
        const MdFootnoteTarget* targets = doc->footnotes->targets;
        utassert(StrEq(targets[0].href, StrL("#fn-1")) &&
                 targets[0].source.start == 18 && targets[0].source.end == 29);
        utassert(StrEq(targets[1].href, StrL("#fnref-1")) &&
                 targets[1].source.start == 3 && targets[1].source.end == 7);
        utassert(StrEq(targets[2].href, StrL("#fnref-1-2")) &&
                 targets[2].source.start == 11 && targets[2].source.end == 15);
    }
    utassert(!MdParse(a, StrL("No footnotes[^here]."))->footnotes);
}

// The tree's parser is always the full one; a dist built with the mini
// parser has no tables to highlight.
struct InlineImageHost {
    App app;
    Window* win = nullptr;
    Arena* a = nullptr;
    Ctx cx = {};
    RenderImage* photo = nullptr;
};

static bool InlineImageOpen(InlineImageHost* host) {
    host->app.paint = PaintAppNew();
    host->win = new Window();
    host->win->app = &host->app;
    host->win->paint.app = &host->app;
    host->win->paint.window = host->win;
    host->win->paint.pa = host->app.paint;
    host->a = ArenaNew();
    host->cx = Ctx{&host->app, host->win, host->a, {}};
    return host->app.paint != nullptr;
}

static void InlineImageClose(InlineImageHost* host) {
    if (host->photo) {
        RenderImageRelease(host->photo);
    }
    WindowKeyedFree(host->win);
    ArenaDelete(host->a);
    delete host->win;
    EntityDropAll(&host->app);
    AppGlobalClear(&host->app);
    ImageCacheClear(&host->app);
    ImageCacheClear();
    if (host->app.paint) {
        PaintAppFree(host->app.paint);
    }
}

#if !GPUI_MARKDOWN_MINI
// ─── range highlights ─────────────────────────────────────────────────────
//
// range_highlight.rs and state.rs `mod range_highlights`. Rust's tests run a
// parse through TestAppContext and read the resolved frame; each fixture
// here runs until parked and renders after every change (RhRender).

// ─── inline.rs highlight geometry ─────────────────────────────────────────
//
// glyph_boxes / range_boxes: where a range highlight paints. Rust's layout
// tests measure the test text system's fixed-width font; these shape in the
// platform's monospace face, which keeps the same arithmetic.

static TextGlyphBox GlyphAt(int lo, int hi, int row, float left, float right) {
    TextGlyphBox g;
    g.lo = lo;
    g.hi = hi;
    g.row = row;
    g.left = left;
    g.right = right;
    return g;
}

static bool BoxesAre(const Vec<TextGlyphBox>& got,
                     std::initializer_list<TextGlyphBox> want) {
    if (len(got) != (int)want.size()) {
        return false;
    }
    int i = 0;
    for (const TextGlyphBox& w : want) {
        const TextGlyphBox& g = got[i++];
        if (g.row != w.row || g.left != w.left || g.right != w.right) {
            return false;
        }
    }
    return true;
}

// inline.rs rows_align_the_way_gpui_paints_them.
static void RowsAlignTheWayGpuiPaintsThem() {
    utassert(TextAlignedRowLeft(TextAlign::Left, 100, 40) == 0);
    utassert(TextAlignedRowLeft(TextAlign::Center, 100, 40) == 30);
    utassert(TextAlignedRowLeft(TextAlign::Right, 100, 40) == 60);
}

// inline.rs range_boxes_join_the_glyphs_of_a_range_on_each_row.
static void RangeBoxesJoinTheGlyphsOfARangeOnEachRow() {
    // "ab cd" wrapped after the space, glyphs 8px wide.
    TextGlyphBox glyphs[] = {
        GlyphAt(0, 1, 0, 0, 8),   GlyphAt(1, 2, 0, 8, 16),
        GlyphAt(2, 3, 0, 16, 24), GlyphAt(3, 4, 1, 0, 8),
        GlyphAt(4, 5, 1, 8, 16),
    };
    auto boxes = [&](int lo, int hi) {
        Vec<TextGlyphBox> out;
        TextRangeBoxes(glyphs, 5, lo, hi, &out);
        return out;
    };
    utassert(BoxesAre(boxes(1, 2), {GlyphAt(0, 0, 0, 8, 16)}));
    utassert(BoxesAre(boxes(0, 5),
                      {GlyphAt(0, 0, 0, 0, 24), GlyphAt(0, 0, 1, 0, 16)}));
    // Starting at the wrap paints the next row only.
    utassert(BoxesAre(boxes(3, 5), {GlyphAt(0, 0, 1, 0, 16)}));
    utassert(len(boxes(2, 2)) == 0);
}

// inline.rs range_boxes_follow_right_to_left_glyphs.
static void RangeBoxesFollowRightToLeftGlyphs() {
    // Three two-byte letters painted right to left: the first letter's glyph
    // is the rightmost.
    TextGlyphBox glyphs[] = {GlyphAt(0, 2, 0, 16, 24), GlyphAt(2, 4, 0, 8, 16),
                             GlyphAt(4, 6, 0, 0, 8)};
    Vec<TextGlyphBox> first;
    TextRangeBoxes(glyphs, 3, 0, 2, &first);
    utassert(BoxesAre(first, {GlyphAt(0, 0, 0, 16, 24)}));
    Vec<TextGlyphBox> rest;
    TextRangeBoxes(glyphs, 3, 2, 6, &rest);
    utassert(BoxesAre(rest, {GlyphAt(0, 0, 0, 0, 16)}));
}

// inline.rs range_boxes_cover_a_glyph_drawing_part_of_the_range.
static void RangeBoxesCoverAGlyphDrawingPartOfTheRange() {
    // A ligature drawing "fi" in one glyph.
    TextGlyphBox glyphs[] = {GlyphAt(0, 2, 0, 0, 10), GlyphAt(2, 3, 0, 10, 15)};
    Vec<TextGlyphBox> out;
    TextRangeBoxes(glyphs, 2, 1, 2, &out);
    utassert(BoxesAre(out, {GlyphAt(0, 0, 0, 0, 10)}));
}

// A window to shape in.
struct GeometryView {
    static El* Render(GeometryView*, Ctx* cx) { return Div(cx->a); }
};

// inline.rs's `boxes`: `text` laid out `width` wide, its range boxes.
struct GeometryFixture {
    App* app = nullptr;
    Window* win = nullptr;

    GeometryFixture() {
        app = TestAppNew();
        win = TestWindowOpen(app, EntityNew<GeometryView>(app), 400, 200);
    }
    ~GeometryFixture() { TestAppFree(app); }

    float CharWidth() {
        Size size = {};
        TextLayout* tl = TextLayoutNew(&win->paint, StrL("aaaa"), 16, 0, false,
                                       kFontMono, 0, &size);
        if (tl) TextLayoutRelease(tl);
        return size.w / 4;
    }

    Vec<TextGlyphBox> Boxes(Str text, float width, TextAlign align, int lo,
                            int hi) {
        Vec<TextGlyphBox> out;
        Size size = {};
        TextLayout* tl = TextLayoutNew(&win->paint, text, 16, width, true,
                                       kFontMono, 0, &size, align);
        if (!tl) return out;
        Vec<TextGlyphBox> glyphs;
        TextGlyphBoxes(tl, text, &glyphs);
        TextRangeBoxes(glyphs.els, len(glyphs), lo, hi, &out);
        TextLayoutRelease(tl);
        return out;
    }
};

// inline.rs a_highlight_starting_a_wrapped_row_paints_only_that_row.
static void AHighlightStartingAWrappedRowPaintsOnlyThatRow() {
    GeometryFixture f;
    // Three rows of "aaaa ", "bbbb ", "cccc": five characters fit, six do not.
    float width = f.CharWidth() * 5.5f;
    Str text = StrL("aaaa bbbb cccc");
    Vec<TextGlyphBox> rows =
        f.Boxes(text, width, TextAlign::Left, 0, len(text));
    utassert(len(rows) == 3);
    Vec<TextGlyphBox> highlight = f.Boxes(text, width, TextAlign::Left, 5, 9);
    utassert(len(highlight) == 1);
    if (len(highlight) == 1) {
        utassert(highlight[0].left == 0 && highlight[0].row == 1);
    }
    // Across the wrap, each row only as far as its text.
    Vec<TextGlyphBox> across = f.Boxes(text, width, TextAlign::Left, 2, 7);
    utassert(len(across) == 2);
    if (len(across) == 2 && len(rows) == 3) {
        utassert(fabsf(across[0].right - rows[0].right) < 0.5f);
        utassert(across[1].left == 0 && across[1].row == 1);
    }
}

// inline.rs highlights_after_a_hard_line_break_start_on_its_row.
static void HighlightsAfterAHardLineBreakStartOnItsRow() {
    GeometryFixture f;
    // Rows "aa", "bbb cc": the break is one byte of the text, not a glyph.
    Str text = StrL("aa\nbbb cc");
    Vec<TextGlyphBox> aa = f.Boxes(text, 1000, TextAlign::Left, 0, 2);
    Vec<TextGlyphBox> highlight = f.Boxes(text, 1000, TextAlign::Left, 3, 6);
    utassert(len(highlight) == 1 && len(aa) == 1);
    if (len(highlight) == 1 && len(aa) == 1) {
        utassert(highlight[0].left == 0 && highlight[0].row == 1);
        // Three glyphs as wide as the two of "aa" and a half.
        float two = aa[0].right - aa[0].left;
        utassert(fabsf(highlight[0].right - two * 1.5f) < 0.5f);
    }
}

// inline.rs highlights_follow_centered_and_right_aligned_rows.
static void HighlightsFollowCenteredAndRightAlignedRows() {
    GeometryFixture f;
    // Rows "aaaa ", "bbbb ", "cc": the last is narrower than the text, so
    // alignment moves it.
    float width = f.CharWidth() * 5.5f;
    Str text = StrL("aaaa bbbb cc");
    int cc = 10;
    Vec<TextGlyphBox> widest = f.Boxes(text, width, TextAlign::Left, 0, 5);
    Vec<TextGlyphBox> left =
        f.Boxes(text, width, TextAlign::Left, cc, len(text));
    Vec<TextGlyphBox> center =
        f.Boxes(text, width, TextAlign::Center, cc, len(text));
    Vec<TextGlyphBox> right =
        f.Boxes(text, width, TextAlign::Right, cc, len(text));
    utassert(len(widest) == 1 && len(left) == 1 && len(center) == 1 &&
             len(right) == 1);
    if (len(widest) != 1 || len(left) != 1 || len(center) != 1 ||
        len(right) != 1) {
        return;
    }
    float w = left[0].right - left[0].left;
    utassert(w > 0 && w < widest[0].right);
    // GPUI aligns each row in the width of the laid-out text, the wrap width
    // here.
    utassert(left[0].left == 0);
    float centerLeft = TextAlignedRowLeft(TextAlign::Center, width, w);
    float rightLeft = TextAlignedRowLeft(TextAlign::Right, width, w);
    // Within a pixel: Pango places a centered row on a whole pixel, where
    // half the spare width can fall between two.
    utassert(fabsf(center[0].left - centerLeft) < 1.f);
    utassert(fabsf(right[0].left - rightLeft) < 1.f);
    utassert(center[0].row == 2 && right[0].row == 2);
}

// inline.rs selection_preserves_spaces_and_skips_empty_rows.
// The same boxes PaintTextRangeBoxes paints for a TextView selection.
static void SelectionPreservesSpacesAndSkipsEmptyRows() {
    GeometryFixture f;
    Str text = StrL("aa  \n\nbbbbb");
    Vec<TextGlyphBox> rows = f.Boxes(text, 200, TextAlign::Left, 0, len(text));
    utassert(len(rows) == 2);
    if (len(rows) >= 2) {
        utassert(rows[1].row == 2);
    }
    Vec<TextGlyphBox> letters = f.Boxes(text, 200, TextAlign::Left, 0, 2);
    utassert(len(letters) == 1);
    if (len(rows) >= 1 && len(letters) == 1) {
        utassert(fabsf(rows[0].right - letters[0].right * 2.f) < 0.5f);
    }
    Vec<TextGlyphBox> breaks = f.Boxes(text, 200, TextAlign::Left, 4, 6);
    utassert(len(breaks) == 0);
}

// The nth (from 0) Image element under e in tree order, or null.
static El* FindNthImageEl(El* e, int n) {
    El* found = nullptr;
    auto walk = [&](auto&& self, El* el) -> void {
        for (; el && !found; el = el->next) {
            if (el->kind == ElKind::Image && n-- == 0) {
                found = el;
                return;
            }
            self(self, el->first);
        }
    };
    if (e) walk(walk, e->first);
    return found;
}

// kit/tests/rendering.rs a_lone_image_takes_its_height.
static void LoneImageUsesItsDeclaredHeight() {
    if (!TestMarkdownIsFull()) return;
    const Str red = StrL(
        "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAEAAAABACAIAAAAlC+aJ"
        "AAAAb0lEQVR4nO3PAQkAAAyEwO9feoshgnABdLep8QUNyPEFDcjxBQ3I8QUNyPEFD"
        "cjxBQ3I8QUNyPEFDcjxBQ3I8QUNyPEFDcjxBQ3I8QUNyPEFDcjxBQ3I8QUNyPEFD"
        "cjxBQ3I8QUNyPEFDcjxBQ3IPanc8OLDQitxAAAAAElFTkSuQmCC");
    struct LoneImageView {
        Entity<TextViewState> state;
        El* image = nullptr;
        static El* Render(LoneImageView* self, Ctx* cx) {
            El* view = TextView::New(cx, self->state)->IntoEl();
            self->image = FindImageEl(view);
            return Div(cx->a)->SizeFull()->Pad(8)->Child(view);
        }
    };
    App* app = TestAppNew();
    auto entity = EntityNew<LoneImageView>(app);
    auto* root = entity.Get(app);
    root->state = TextViewState::Markdown(
        app, fmt("<img src=\"%s\" height=\"40\">\n\n"
                 "The paragraph above has only a picture in it.\n\n"
                 "<q>quotation</q>\n",
                 red));
    Window* win = TestWindowOpen(app, entity, 320, 200, 1);
    TestRunUntilParked(app);
    TestDraw(win);
    const El* image = root->image;
    utassert(image != nullptr);
    if (image) {
        // Node and the headless mobile adapter have no native PNG decoder.
#if !GPUI_OS_WASM && !GPUI_OS_ANDROID && !GPUI_OS_IOS
        utassert(image->imageLoadState == ImageLoadState::Ready &&
                 !image->imageReplacement);
#endif
        utassert(fabsf(image->Bounds().h - 40.f) <= 1.f);
        utassert(fabsf(image->Bounds().w - 40.f) <= 1.f);
    }
    TestAppFree(app);
}

// inline_flow.rs
// inline_image_without_explicit_size_is_drawn_at_its_intrinsic_size.
// image_size(None, None, 160x40, line 20) is the picture's own size.
static void InlineImageWithoutExplicitSizeIsDrawnAtItsIntrinsicSize() {
    Size measured = InlineImageExtent(Size{160, 40}, 20, 0);
    utassert(measured.w == 160 && measured.h == 40);

    InlineImageHost host;
    if (!InlineImageOpen(&host)) {
        InlineImageClose(&host);
        utassert(false);
        return;
    }
    host.photo = TestMakeSizedImage(host.app.paint, 160, 40);
    utassert(host.photo != nullptr);
    Entity<TextViewState> state =
        TextViewState::Markdown(&host.app, StrL("see ![cat](cat.png) here"));
    El* view = TextView::New(&host.cx, state)
                   ->ImageSource(TestSizedImageSource, host.photo)
                   ->IntoEl();
    LayoutEl(&host.win->paint, view, 0, 0, 400, 400, 16, Rgba{});
    El* image = FindImageEl(view);
    utassert(image != nullptr && image->imageUnsized);
    if (image) {
        utassert(fabsf(image->w - 160.f) < 0.01f);
        utassert(fabsf(image->h - 40.f) < 0.01f);
    }
    InlineImageClose(&host);
}

static ImageSource InlineTestImageSource(Str, void* data) {
    return ImageSource::FromCustom(
        [](PaintApp*, void* status, RenderImage**) {
            return *static_cast<ImageLoadState*>(status);
        },
        data);
}

// inline_flow.rs inline_image_before_it_loads_keeps_a_compact_square.
// image_size(None, None, None, line 20) is a 15px square.
static void InlineImageBeforeItLoadsKeepsACompactSquare() {
    Size measured = InlineImageExtent(Size{}, 20, 0);
    utassert(measured.w == 15 && measured.h == 15);

    InlineImageHost host;
    if (!InlineImageOpen(&host)) {
        InlineImageClose(&host);
        utassert(false);
        return;
    }
    auto status = ImageLoadState::Loading;
    Entity<TextViewState> state = TextViewState::Markdown(
        &host.app, StrL("see ![The build graph](pending.png) here"));
    El* view = TextView::New(&host.cx, state)
                   ->ImageSource(InlineTestImageSource, &status)
                   ->IntoEl();
    LayoutEl(&host.win->paint, view, 0, 0, 400, 400, 16, Rgba{});
    El* image = FindImageEl(view);
    utassert(image != nullptr && image->imageUnsized);
    if (image) {
        utassert(image->imageLoadState == ImageLoadState::Loading &&
                 !image->imageReplacement);
        float side = 16.f * kLineHeight * 0.75f;
        if (side < 1.f) {
            side = 1.f;
        }
        utassert(fabsf(image->w - side) < 0.01f);
        utassert(fabsf(image->h - side) < 0.01f);
    }
    InlineImageClose(&host);
}

// inline_flow.rs: failed images with alt, without alt, and with an explicit
// size.
static void FailedInlineImagesHaveTheExpectedFallbackGeometry() {
    InlineImageHost host;
    if (!InlineImageOpen(&host)) {
        InlineImageClose(&host);
        utassert(false);
        return;
    }
    const Str alt = StrL("The build graph");
    constexpr float font = 16;
    float expected =
        ceilf(font * 1.25f + MeasureText(&host.win->paint, alt, font, 0).w);
    auto status = ImageLoadState::Failed;
    const struct {
        Str html;
        float width;
        float height;
        Str alt;
    } cases[] = {
        {StrL("<p>Before <img src='failure' alt='The build graph'> after</p>"),
         expected, font * kLineHeight, alt},
        {StrL("<p>Before <img src='failure' alt=''> after</p>"),
         font,
         font * kLineHeight,
         {}},
        {StrL("<p>Before <img src='failure' alt='The build graph' width='40'> "
              "after</p>"),
         40, font * kLineHeight, alt},
        {StrL("<p>Before <img src='failure' alt='The build graph' height='20'> "
              "after</p>"),
         20, 20, alt},
    };
    for (const auto& test : cases) {
        Entity<TextViewState> state = TextViewState::Html(&host.app, test.html);
        El* view = TextView::New(&host.cx, state)
                       ->Font(font)
                       ->ImageSource(InlineTestImageSource, &status)
                       ->IntoEl();
        LayoutEl(&host.win->paint, view, 0, 0, 400, 400, font, Rgba{});
        El* image = FindImageEl(view);
        utassert(image && image->imageLoadState == ImageLoadState::Failed &&
                 image->imageReplacement);
        if (!image || !image->imageReplacement) {
            continue;
        }
        El* fallback = image->imageReplacement;
        utassertnear(image->w, test.width);
        utassertnear(image->h, test.height);
        utassert(fallback->first->kind == ElKind::Canvas);
        utassertnear(fallback->first->w, font);
        if (len(test.alt)) {
            utassert(StrEq(fallback->last->text, test.alt));
            utassertnear(fallback->last->x - fallback->first->Bounds().Right(),
                         font * 0.25f);
        } else {
            utassert(fallback->first == fallback->last);
        }
    }

    // a_flow_draws_a_broken_image_with_its_alt_text: intrinsic table
    // measurement and the rendered image consume the same fallback width.
    auto table = TextViewState::Html(
        &host.app,
        StrL("<table><tr><td>X<img src='failure' alt='The build graph'>Y"
             "</td></tr></table>"));
    El* tableView = TextView::New(&host.cx, table)
                        ->Font(font)
                        ->ImageSource(InlineTestImageSource, &status)
                        ->IntoEl();
    El* cell = FindTableCell(tableView);
    LayoutEl(&host.win->paint, tableView, 0, 0, 400, 400, font, Rgba{});
    El* tableImage = FindImageEl(tableView);
    utassert(cell && tableImage && tableImage->imageReplacement);
    if (cell && tableImage) {
        float cellFont = tableImage->laidFont;
        float surrounding =
            MeasureText(&host.win->paint, StrL("X"), cellFont, 0).w +
            MeasureText(&host.win->paint, StrL("Y"), cellFont, 0).w;
        utassertnear(cell->style.maxW, ceilf(24 + surrounding + tableImage->w));
    }

    InlineImageClose(&host);
}

// node.rs image_only_paragraph_that_fails_to_load_shows_its_alt_text.
static void FailedImageOnlyParagraphShowsItsAltText() {
    InlineImageHost host;
    if (!InlineImageOpen(&host)) {
        InlineImageClose(&host);
        utassert(false);
        return;
    }
    const Str alt = StrL("The build graph");
    const Str markdown = StrL("![The build graph](missing.png)");
    constexpr float font = 10;
    constexpr float lineHeight = 2;
    float expected =
        ceilf(font * 1.25f + MeasureText(&host.win->paint, alt, font, 0).w);
    auto status = ImageLoadState::Loading;
    auto draw = [&](Entity<TextViewState> state, float availableWidth = 300.f) {
        El* view = TextView::New(&host.cx, state)
                       ->Font(font)
                       ->Selectable()
                       ->ImageSource(InlineTestImageSource, &status)
                       ->IntoEl();
        El* root = Div(host.a)->LineHeight(lineHeight)->Child(view);
        LayoutEl(&host.win->paint, root, 0, 0, availableWidth, 400, font, {});
        return FindImageEl(view);
    };
    auto state = TextViewState::Markdown(&host.app, markdown);
    El* image = draw(state);
    utassert(image && image->imageLoadState == ImageLoadState::Loading &&
             !image->imageReplacement && image->imageUnsized);

    status = ImageLoadState::Failed;
    image = draw(state);
    utassert(image && image->imageLoadState == ImageLoadState::Failed &&
             image->imageUnsized && image->imageReplacement);
    if (image && image->imageReplacement) {
        El* fallback = image->imageReplacement;
        utassertnear(image->w, expected);
        utassertnear(image->h, font * lineHeight);
        utassert(fallback->first->kind == ElKind::Canvas);
        utassertnear(fallback->first->w, font);
        utassertnear(fallback->last->x - fallback->first->Bounds().Right(),
                     font * 0.25f);
        utassert(StrEq(fallback->last->text, alt));
        utassert(image->selectable && image->selSrc &&
                 StrEq(image->selSrc->pre, markdown));
        utassert(!fallback->last->selectable);
    }

    El* narrow = draw(state, 40);
    utassert(narrow && narrow->imageReplacement);
    if (narrow && narrow->imageReplacement) {
        utassertnear(narrow->w, 40.f);
        utassertnear(narrow->h, font * lineHeight);
    }

    El* noAlt =
        draw(TextViewState::Markdown(&host.app, StrL("![](empty.png)")));
    utassert(noAlt && noAlt->imageReplacement);
    if (noAlt && noAlt->imageReplacement) {
        utassertnear(noAlt->w, font);
        utassert(noAlt->imageReplacement->first == noAlt->imageReplacement
                                                       ->last);
    }

    El* sized = draw(TextViewState::Html(
        &host.app, StrL("<p><img src='missing.png' alt='The build graph' "
                        "width='48' height='25'></p>")));
    utassert(sized && sized->imageReplacement);
    if (sized && sized->imageReplacement) {
        utassertnear(sized->w, 48.f);
        utassertnear(sized->h, 25.f);
    }
    El* heading = draw(TextViewState::Markdown(
        &host.app, StrL("# ![The build graph](missing.png)")));
    utassert(heading && heading->imageUnsized && heading->imageReplacement);
    if (heading && heading->imageReplacement) {
        utassert(StrEq(heading->imageReplacement->last->text, alt));
        utassertnear(heading->imageReplacement->first->w, heading->laidFont);
    }

    El* cell = draw(TextViewState::Html(
        &host.app, StrL("<table><tr><td><img src='missing.png' "
                        "alt='The build graph'></td></tr></table>")));
    utassert(cell && cell->imageUnsized && cell->imageReplacement);
    if (cell && cell->imageReplacement) {
        utassert(StrEq(cell->imageReplacement->last->text, alt));
    }
    InlineImageClose(&host);
}

// inline_flow.rs inline_image_wider_than_the_wrap_is_narrowed_to_it.
// A 200x60 picture at a 100px wrap is a 100x30 fragment, and the flow is
// no wider than the wrap.
static void SeveralImagesShareAnInlineFlow() {
    InlineImageHost host;
    if (!InlineImageOpen(&host)) {
        InlineImageClose(&host);
        utassert(false);
        return;
    }
    auto draw = [&](Str source) {
        auto state = TextViewState::Markdown(&host.app, source);
        El* view = TextView::New(&host.cx, state)->IntoEl();
        LayoutEl(&host.win->paint, view, 0, 0, 400, 400, 16, Rgba{});
        return view;
    };
    El* single = FindImageEl(draw(StrL("![a](missing-a.png)")));
    utassert(single && single->imageUnsized);
    for (Str source : {
             StrL("![a](missing-a.png)![b](missing-b.png)"),
             StrL("[![a](missing-a.png)](https://example.test/a)"
                  "[![b](missing-b.png)](https://example.test/b)"),
         }) {
        // Each inline image sits in its own alignment group with a strut,
        // so the second image is the next Image in tree order, not a
        // sibling of the first.
        El* view = draw(source);
        El* first = FindImageEl(view);
        El* second = FindNthImageEl(view, 1);
        utassert(first && first->imageUnsized);
        utassert(second && second->imageUnsized);
        if (first && second) {
            utassertnear(second->y, first->y);
            utassertnear(second->x, first->x + first->w);
            utassert(first->w > 0 && second->w > 0);
        }
    }
    InlineImageClose(&host);
}

static void InlineImageWiderThanTheWrapIsNarrowedToIt() {
    Size measured = InlineImageExtent(Size{200, 60}, 20, 100);
    utassert(measured.w == 100 && measured.h == 30);

    InlineImageHost host;
    if (!InlineImageOpen(&host)) {
        InlineImageClose(&host);
        utassert(false);
        return;
    }
    host.photo = TestMakeSizedImage(host.app.paint, 200, 60);
    utassert(host.photo != nullptr);
    Entity<TextViewState> state = TextViewState::Markdown(
        &host.app, StrL("see ![photo](photo.png) here"));
    El* view = TextView::New(&host.cx, state)
                   ->ImageSource(TestSizedImageSource, host.photo)
                   ->IntoEl();
    LayoutEl(&host.win->paint, view, 0, 0, 100, 400, 16, Rgba{});
    El* image = FindImageEl(view);
    utassert(image != nullptr);
    if (image) {
        utassert(fabsf(image->w - 100.f) < 0.01f);
        utassert(fabsf(image->h - 30.f) < 0.01f);
    }
    utassert(view && view->w <= 100.f);
    InlineImageClose(&host);
}

// inline_flow.rs inline_image_width_in_percent_is_of_the_wrap_width.
// Wrap 400, intrinsic 200x50: 25% is 100x25, 100% is 400x100. Unloaded, the
// height is the line. Rust's fixture sets that line to 20; this tree's
// default line is the font times kLineHeight.
static void InlineImageWidthInPercentIsOfTheWrapWidth() {
    InlineImageHost host;
    if (!InlineImageOpen(&host)) {
        InlineImageClose(&host);
        utassert(false);
        return;
    }
    host.photo = TestMakeSizedImage(host.app.paint, 200, 50);
    utassert(host.photo != nullptr);
    const struct {
        Str html;
        bool loaded;
        float w;
        float h;
    } cases[] = {
        {StrL("<p><img src=\"photo.png\" width=\"25%\"></p>"), true, 100, 25},
        {StrL("<p><img src=\"photo.png\" width=\"100%\"></p>"), true, 400, 100},
        {StrL("<p><img src=\"photo.png\" width=\"25%\"></p>"), false, 100,
         16.f * kLineHeight},
    };
    auto loading = ImageLoadState::Loading;
    for (const auto& test : cases) {
        Entity<TextViewState> state = TextViewState::Html(&host.app, test.html);
        TextView* view = TextView::New(&host.cx, state)->Font(16);
        if (test.loaded) {
            view->ImageSource(TestSizedImageSource, host.photo);
        } else {
            view->ImageSource(InlineTestImageSource, &loading);
        }
        El* el = view->IntoEl();
        LayoutEl(&host.win->paint, el, 0, 0, 400, 400, 16, Rgba{});
        El* image = FindImageEl(el);
        utassert(image != nullptr);
        if (image) {
            utassert(fabsf(image->w - test.w) < 0.01f);
            utassert(fabsf(image->h - test.h) < 0.01f);
        }
    }
    InlineImageClose(&host);
}

// range_highlight.rs: range_highlight_requires_a_background.
static void RangeHighlightRequiresABackground() {
    Hsla color = HslaNew(0.15f, 1.f, 0.5f, 0.4f);
    RangeHighlight highlight = RangeHighlight::New(Span{2, 5}, color);
    utassert(highlight.Range().start == 2 && highlight.Range().end == 5);
    Rgba want = HslaToRgba(color);
    Rgba got = highlight.Background();
    utassert(got.r == want.r && got.g == want.g && got.b == want.b &&
             got.a == want.a);
}

static RangeBackground RangePaintNew(int start, int end, Rgba background) {
    RangeBackground paint;
    paint.range = {start, end};
    paint.color = background;
    return paint;
}

static El* FindTextEl(El* e, const char* text);

// node.rs strong_highlight_follows_the_style.
static void StrongHighlightFollowsTheStyle() {
    App app;
    ThemeSet(&app, ThemeMode::Light);
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    Rgba red = RgbaHex(0xff0000);
    HighlightStyle strong;
    strong.color = red;
    strong.hasColor = true;
    TextViewStyle style = TextViewStyle::Default();
    style.WithStrong(strong);
    utassert(!style.Equals(TextViewStyle::Default()));

    for (bool styled : {true, false}) {
        TextViewStyle use = styled ? style : TextViewStyle::Default();
        El* root =
            TextView::New(&cx, StrL("**a** x [**b**](https://example.com)"))
                ->Style(use)
                ->IntoEl();
        El* text = FindTextEl(root, "a x b");
        utassert(text && text->lifecycle &&
                 text->lifecycle->highlightCount == 2);
        if (text && text->lifecycle && text->lifecycle->highlightCount == 2) {
            const TextHighlight* runs = text->lifecycle->highlights;
            utassert(runs[0].style.weight == FontWeight::Bold);
            utassert(runs[0].style.hasColor == styled);
            if (styled) utassert(RgbaEq(runs[0].style.color, red));
            // Bold link keeps the link color.
            utassert(RgbaEq(runs[1].style.color, use.link));
        }
    }
    // The word flow a run of inline code lays out as takes the same style.
    El* root =
        TextView::New(&cx, StrL("`x` **strong** [**link**](https://a.example)"))
            ->Style(style)
            ->IntoEl();
    El* word = FindWord(root, "strong");
    utassert(word && RgbaEq(word->style.color, red));
    El* link = FindWord(root, "link");
    utassert(link && RgbaEq(link->style.color, style.link));
    ArenaDelete(a);
    WindowKeyedFree(win);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

// range_highlight.rs: range_highlight_builder.
static void RangeHighlightBuilder() {
    Rgba white = RgbaHex(0xffffff);
    Rgba red = RgbaHex(0xff0000);
    RangeHighlight highlight = RangeHighlight::New(Span{1, 3}, white);
    Rgba got = {};
    utassert(highlight.Range().start == 1 && highlight.Range().end == 3);
    utassert(RgbaEq(highlight.Background(), white));
    utassert(!highlight.Foreground(&got));
    highlight.WithForeground(red);
    utassert(highlight.Foreground(&got) && RgbaEq(got, red));
}

// inline.rs: a_range_highlight_with_a_foreground_recolors_only_its_range and
// a_background_only_range_highlight_leaves_the_text_alone.
static void ARangeHighlightWithAForegroundRecolorsOnlyItsRange() {
    Arena* a = ArenaNew();
    Rgba black = RgbaHex(0x000000);
    Rgba red = RgbaHex(0xff0000);
    Rgba blue = RgbaHex(0x0000ff);
    El* text = TextEl(a, StrL("find the run"));
    RangeBackground paints[2] = {RangePaintNew(4, 8, RgbaHex(0xffffff)),
                                 RangePaintNew(6, 12, RgbaHex(0xffffff))};
    RecolorRangeText(a, text, black, paints, 1, 0);
    utassert(text->nSpans == 0);

    paints[0].foreground = red;
    paints[0].hasForeground = true;
    RecolorRangeText(a, text, black, paints, 1, 0);
    utassert(text->nSpans == 1 && text->spans[0].lo == 4 &&
             text->spans[0].hi == 8 && RgbaEq(text->spans[0].color, red));

    // A later color wins, and a styled run keeps its other marks.
    TextHighlight bold = {2, 10, {}};
    bold.style.weight = FontWeight::Bold;
    El* styled = TextEl(a, StrL("find the run"))->Highlights(&bold, 1);
    paints[1].foreground = blue;
    paints[1].hasForeground = true;
    RecolorRangeText(a, styled, black, paints, 2, 0);
    struct {
        int lo, hi;
        bool bold;
        Rgba color;
    } want[] = {{2, 4, true, {}},
                {4, 6, true, red},
                {6, 8, true, blue},
                {8, 10, true, blue},
                {10, 12, false, blue}};
    utassert(styled->lifecycle->highlightCount == dimofi(want));
    if (styled->lifecycle->highlightCount == dimofi(want)) {
        for (int i = 0; i < dimofi(want); i++) {
            const TextHighlight& run = styled->lifecycle->highlights[i];
            utassert(run.lo == want[i].lo && run.hi == want[i].hi);
            utassert((run.style.weight == FontWeight::Bold) == want[i].bold);
            utassert(run.style.hasColor == (i > 0));
            if (i > 0) utassert(RgbaEq(run.style.color, want[i].color));
        }
    }
    ArenaDelete(a);
}

struct RhView {
    App app;
    Window* win = nullptr;
    Arena* a = nullptr;
    Ctx cx = {};
    Entity<gpui::TextViewState> state = {};
    const MarkdownExtensions* extensions = nullptr;
};

static void RhRenderOnce(RhView* v) {
    gpui::TextView* view = gpui::TextView::New(&v->cx, v->state);
    if (v->extensions) {
        view->MarkdownExtensionsSet(*v->extensions);
    }
    view->IntoEl();
}

// The update parks before it renders, as Rust's tests run until parked,
// and a parse the render started lands before the frame after it.
static void RhRender(RhView* v) {
    RhPark();
    RhRenderOnce(v);
    RhPark();
    RhRenderOnce(v);
}

static void RhOpen(RhView* v, const char* markdown, bool html = false) {
    v->win = new Window();
    v->win->app = &v->app;
    v->a = ArenaNew();
    v->cx = Ctx{&v->app, v->win, v->a, {}};
    v->state = html ? gpui::TextViewState::Html(&v->app, Str(markdown))
                    : gpui::TextViewState::Markdown(&v->app, Str(markdown));
    RhRender(v);
}

static void RhClose(RhView* v) {
    WindowKeyedFree(v->win);
    ArenaDelete(v->a);
    delete v->win;
    EntityDropAll(&v->app);
    AppGlobalClear(&v->app);
}

static gpui::TextViewState* RhState(RhView* v) {
    return v->state.Get(&v->app);
}

// Highlights `ranges` of the current rendered text.
static RangeHighlightError RhSet(RhView* v, const Span* ranges, int count) {
    RangeHighlight highlights[64];
    for (int i = 0; i < count; i++) {
        highlights[i] =
            RangeHighlight::New(ranges[i], HslaNew(0.15f, 1.f, 0.5f, 0.4f));
    }
    return RhState(v)->SetRangeHighlights(highlights, count, &v->app, v->win);
}

// Whether leaf `key` paints exactly `want`, in its own byte space.
static bool RhPainted(RhView* v, gpui::TextLeafKey key, const Span* want,
                      int count) {
    const gpui::RangeHighlightFrame* frame = RhState(v)->rangeHighlights;
    int n = 0;
    const gpui::RangeBackground* bgs =
        frame ? frame->Backgrounds(key, &n) : nullptr;
    if (n != count) {
        return false;
    }
    for (int i = 0; i < n; i++) {
        if (bgs[i].range.start != want[i].start ||
            bgs[i].range.end != want[i].end) {
            return false;
        }
    }
    return true;
}

static bool RhUnpainted(RhView* v, gpui::TextLeafKey key) {
    return RhPainted(v, key, nullptr, 0);
}

static int RhFind(Str hay, const char* needle, bool last = false) {
    Str n = Str(needle);
    int found = -1;
    for (int i = 0; i + len(n) <= len(hay); i++) {
        if (memcmp(hay.s + i, n.s, (size_t)len(n)) == 0) {
            found = i;
            if (!last) break;
        }
    }
    return found;
}

using gpui::TextLeafKey;

// rendered_text_is_the_plain_copy_text.
static void RenderedTextIsThePlainCopyText() {
    RhView v;
    RhOpen(&v,
           "# Title\n\nhello **world** \\*\n\n- item\n\n| a | b |\n|---|---|\n"
           "| c | d |\n\n```\nlet x\n```");
    utassert(StrEq(RhState(&v)->RenderedText().AsStr(),
                   StrL("Title\nhello world *\nitem\na b\nc d\n\nlet x\n")));
    RhClose(&v);
}

// a_match_across_marks_paints_in_its_paragraph.
static void AMatchAcrossMarksPaintsInItsParagraph() {
    RhView v;
    RhOpen(&v, "hello **world**");
    Span range = {0, 11};
    utassert(RhSet(&v, &range, 1).IsOk());
    utassert(RhPainted(&v, TextLeafKey::Block(0), &range, 1));
    RhClose(&v);
}

// repeated_text_maps_to_the_occurrence_addressed.
static void RepeatedTextMapsToTheOccurrenceAddressed() {
    RhView v;
    RhOpen(&v, "foo\n\nfoo");
    int second = RhFind(RhState(&v)->RenderedText().AsStr(), "foo", true);
    Span range = {second, second + 3};
    utassert(RhSet(&v, &range, 1).IsOk());
    utassert(RhUnpainted(&v, TextLeafKey::Block(0)));
    Span want = {0, 3};
    utassert(RhPainted(&v, TextLeafKey::Block(5), &want, 1));
    RhClose(&v);
}

// a_range_across_blocks_skips_the_separator.
static void ARangeAcrossBlocksSkipsTheSeparator() {
    RhView v;
    RhOpen(&v, "ab\n\ncd");
    // "ab\ncd\n": 1..4 is "b\nc".
    Span range = {1, 4};
    utassert(RhSet(&v, &range, 1).IsOk());
    Span first = {1, 2};
    Span second = {0, 1};
    utassert(RhPainted(&v, TextLeafKey::Block(0), &first, 1));
    utassert(RhPainted(&v, TextLeafKey::Block(4), &second, 1));
    RhClose(&v);
}

// table_cells_and_code_blocks_are_leaves.
static void TableCellsAndCodeBlocksAreLeaves() {
    RhView v;
    const char* source = "| a | b |\n|---|---|\n| c | d |\n\n```\nlet x\n```";
    RhOpen(&v, source);
    // "a b\nc d\n\nlet x\n"
    Span ranges[] = {{0, 3}, {6, 7}, {9, 12}};
    utassert(RhSet(&v, ranges, 3).IsOk());
    Span one = {0, 1};
    utassert(RhPainted(&v, TextLeafKey::TableCell(0, 0), &one, 1));
    utassert(RhPainted(&v, TextLeafKey::TableCell(0, 1), &one, 1));
    utassert(RhPainted(&v, TextLeafKey::TableCell(0, 3), &one, 1));
    int codeStart = RhFind(Str(source), "```");
    Span code = {0, 3};
    utassert(RhPainted(&v, TextLeafKey::Block(codeStart), &code, 1));
    RhClose(&v);
}

// invalid_ranges_reject_the_whole_set.
static void InvalidRangesRejectTheWholeSet() {
    RhView v;
    // "中文\n\nab" renders "中文\nab\n".
    RhOpen(&v, "\xE4\xB8\xAD\xE6\x96\x87\n\nab");
    Span first = {0, 3};
    utassert(RhSet(&v, &first, 1).IsOk());
    Span invalid[] = {{6, 3}, {0, 1}, {0, 100}};
    for (Span range : invalid) {
        Span set[] = {{0, 3}, range};
        utassert(RhSet(&v, set, 2) == RangeHighlightError::InvalidRange(1));
    }
    // The rejected sets left the earlier highlight in place.
    utassert(RhPainted(&v, TextLeafKey::Block(0), &first, 1));
    RhClose(&v);
}

// text_outside_every_block_is_left_unpainted.
static void TextOutsideEveryBlockIsLeftUnpainted() {
    RhView v;
    const char* source =
        "foo one\n\n<div>foo two</div>\n\n| foo | x |\n|---|---|\n\nfoo "
        "three";
    RhOpen(&v, source);
    Str text = RhState(&v)->RenderedText().AsStr();
    // Every "foo" and " ", an empty range, and the separator after the
    // first block: the HTML block's text and the separators are not any
    // block's text, so they paint nothing, but nothing fails.
    Span ranges[64];
    int n = 0;
    for (int i = 0; i + 3 <= len(text); i++) {
        if (memcmp(text.s + i, "foo", 3) == 0) ranges[n++] = Span{i, i + 3};
    }
    for (int i = 0; i < len(text); i++) {
        if (text.s[i] == ' ') ranges[n++] = Span{i, i + 1};
    }
    ranges[n++] = Span{3, 3};
    ranges[n++] = Span{7, 8};
    utassert(RhSet(&v, ranges, n).IsOk());
    Span fooSpace[] = {{0, 3}, {3, 4}};
    utassert(RhPainted(&v, TextLeafKey::Block(0), fooSpace, 2));
    int table = RhFind(Str(source), "| foo");
    utassert(RhPainted(&v, TextLeafKey::TableCell(table, 0), fooSpace, 1));
    int last = RhFind(Str(source), "foo three");
    utassert(RhPainted(&v, TextLeafKey::Block(last), fooSpace, 2));
    RhClose(&v);
}

// a_later_highlight_paints_over_an_earlier_one.
static void ALaterHighlightPaintsOverAnEarlierOne() {
    RhView v;
    RhOpen(&v, "abcdef");
    Span ranges[] = {{0, 6}, {2, 3}};
    utassert(RhSet(&v, ranges, 2).IsOk());
    utassert(RhPainted(&v, TextLeafKey::Block(0), ranges, 2));
    RhClose(&v);
}

// html_text_is_unsupported.
static void HtmlTextIsUnsupported() {
    RhView v;
    RhOpen(&v, "<p>one</p>", true);
    Span range = {0, 3};
    utassert(RhSet(&v, &range, 1) == RangeHighlightError::Unsupported());
    RhClose(&v);
}

static bool ParseFormula(const markdown::Node* source,
                         const MarkdownParseContext* context, void*,
                         MarkdownNode* out) {
    if (source->kind != markdown::NodeKind::InlineMath) return false;
    *out = MarkdownNode::New(context->Copy(StrL("formula")))
               .Text(context->Copy(
                   context->Value(source, markdown::NodeStrKind::Value)));
    return true;
}

// inline_objects_are_skipped.
static void InlineObjectsAreSkipped() {
    RhView v;
    RhOpen(&v, "x $a$ y");
    Arena* ext = ArenaNew();
    MarkdownPlugin plugin;
    plugin.name = StrL("formula");
    plugin.parse = &ParseFormula;
    plugin.renderInline = &RenderInlineMath;
    MarkdownExtensions extensions;
    extensions.Plugin(ext, plugin);
    v.extensions = &extensions;
    RhRender(&v);
    // "x a y\n", where "a" is the formula.
    utassert(StrEq(RhState(&v)->RenderedText().AsStr(), StrL("x a y\n")));
    Span object = {2, 3};
    utassert(RhSet(&v, &object, 1).IsOk());
    utassert(RhUnpainted(&v, TextLeafKey::Block(0)));
    Span all = {0, 5};
    utassert(RhSet(&v, &all, 1).IsOk());
    Span around[] = {{0, 2}, {3, 5}};
    utassert(RhPainted(&v, TextLeafKey::Block(0), around, 2));
    RhClose(&v);
    ArenaDelete(ext);
}

// push_str_keeps_earlier_blocks_and_clips_the_changed_tail.
static void PushStrKeepsEarlierBlocksAndClipsTheChangedTail() {
    RhView v;
    RhOpen(&v, "first\n\na **b");
    // "first\na **b\n"
    Span ranges[] = {{0, 5}, {6, 11}};
    utassert(RhSet(&v, ranges, 2).IsOk());
    // Closing the emphasis renders the tail as "a bc".
    RhState(&v)->PushStr(StrL("c**"), &v.app, v.win);
    RhRender(&v);
    Span first = {0, 5};
    Span tail = {0, 2};
    utassert(RhPainted(&v, TextLeafKey::Block(0), &first, 1));
    utassert(RhPainted(&v, TextLeafKey::Block(7), &tail, 1));
    RhClose(&v);
}

// push_str_keeps_a_block_whose_text_is_unchanged.
static void PushStrKeepsABlockWhoseTextIsUnchanged() {
    RhView v;
    RhOpen(&v, "first\n\nsecond");
    Span range = {6, 12};
    utassert(RhSet(&v, &range, 1).IsOk());
    // A setext underline turns the paragraph into a heading at the same
    // source start, rendering the same text.
    RhState(&v)->PushStr(StrL("\n==="), &v.app, v.win);
    RhRender(&v);
    Span want = {0, 6};
    utassert(RhPainted(&v, TextLeafKey::Block(7), &want, 1));
    RhClose(&v);
}

// push_str_drops_highlights_of_a_leaf_that_is_gone.
static void PushStrDropsHighlightsOfALeafThatIsGone() {
    RhView v;
    RhOpen(&v, "first\n\n| a |");
    Span ranges[] = {{0, 5}, {6, 11}};
    utassert(RhSet(&v, ranges, 2).IsOk());
    // A delimiter row turns the paragraph into a table, whose text lives in
    // cells instead.
    RhState(&v)->PushStr(StrL("\n|---|"), &v.app, v.win);
    RhRender(&v);
    utassert(RhPainted(&v, TextLeafKey::Block(0), ranges, 1));
    utassert(RhUnpainted(&v, TextLeafKey::Block(7)));
    utassert(RhUnpainted(&v, TextLeafKey::TableCell(7, 0)));
    RhClose(&v);
}

// replacing_text_drops_highlights_only_where_it_changed.
static void ReplacingTextDropsHighlightsOnlyWhereItChanged() {
    RhView v;
    RhOpen(&v, "first\n\nsecond");
    Span ranges[] = {{0, 5}, {6, 12}};
    utassert(RhSet(&v, ranges, 2).IsOk());
    RhState(&v)->SetText(StrL("first\n\nchanged"), &v.app, v.win);
    RhRender(&v);
    utassert(RhPainted(&v, TextLeafKey::Block(0), ranges, 1));
    utassert(RhUnpainted(&v, TextLeafKey::Block(7)));

    // Rust replaces with MAX_SYNC_FULL_REPLACE_BYTES + 1 bytes to go
    // through its background parse; every parse here is the same one.
    char large[513];
    memset(large, 'x', sizeof(large) - 1);
    large[sizeof(large) - 1] = 0;
    RhState(&v)->SetText(Str(large), &v.app, v.win);
    RhRender(&v);
    utassert(RhState(&v)->rangeHighlights == nullptr);
    RhClose(&v);
}

// a_highlight_follows_its_block_past_an_earlier_edit.
static void AHighlightFollowsItsBlockPastAnEarlierEdit() {
    {
        RhView v;
        RhOpen(&v, "foo\n\nbar\n\nbar");
        // "foo\nbar\nbar\n": the first "bar", in the block at source 5.
        Span range = {4, 7};
        utassert(RhSet(&v, &range, 1).IsOk());
        // Deleting "foo" moves that "bar" to 0, and the second one to 5.
        RhState(&v)->SetText(StrL("bar\n\nbar"), &v.app, v.win);
        RhRender(&v);
        Span want = {0, 3};
        utassert(RhPainted(&v, TextLeafKey::Block(0), &want, 1));
        utassert(RhUnpainted(&v, TextLeafKey::Block(5)));
        RhClose(&v);
    }
    {
        RhView v;
        RhOpen(&v, "ERROR a\n\nERROR b\n\nERROR c");
        Span range = {8, 15};
        utassert(RhSet(&v, &range, 1).IsOk());
        RhState(&v)->SetText(StrL("ERROR b\n\nERROR c"), &v.app, v.win);
        RhRender(&v);
        Span want = {0, 7};
        utassert(RhPainted(&v, TextLeafKey::Block(0), &want, 1));
        utassert(RhUnpainted(&v, TextLeafKey::Block(9)));
        RhClose(&v);
    }
}

// appending_a_copy_of_the_last_block_keeps_the_highlight_on_it.
static void AppendingACopyOfTheLastBlockKeepsTheHighlightOnIt() {
    RhView v;
    RhOpen(&v, "a\n\nfoo");
    // "a\nfoo\n"
    Span range = {2, 5};
    utassert(RhSet(&v, &range, 1).IsOk());
    RhState(&v)->SetText(StrL("a\n\nfoo\n\nfoo"), &v.app, v.win);
    RhRender(&v);
    Span want = {0, 3};
    utassert(RhPainted(&v, TextLeafKey::Block(3), &want, 1));
    utassert(RhUnpainted(&v, TextLeafKey::Block(8)));
    RhClose(&v);
}

// deleting_a_table_row_drops_highlights_in_the_rows_it_moves.
static void DeletingATableRowDropsHighlightsInTheRowsItMoves() {
    const char* table = "| a | b |\n|---|---|\n| x | 1 |\n| x | 2 |";
    const char* withoutMiddleRow = "| a | b |\n|---|---|\n| x | 2 |";
    // "a b\nx 1\nx 2\n\n": the last row's cells, then the middle row's "x".
    Span lastRow[] = {{0, 1}, {8, 9}, {10, 11}};
    Span middle[] = {{0, 1}, {4, 5}};
    for (int round = 0; round < 2; round++) {
        RhView v;
        RhOpen(&v, table);
        utassert(round == 0 ? RhSet(&v, lastRow, 3).IsOk()
                            : RhSet(&v, middle, 2).IsOk());
        RhState(&v)->SetText(Str(withoutMiddleRow), &v.app, v.win);
        RhRender(&v);
        Span one = {0, 1};
        utassert(RhPainted(&v, TextLeafKey::TableCell(0, 0), &one, 1));
        for (int cell = 1; cell < 4; cell++) {
            utassert(RhUnpainted(&v, TextLeafKey::TableCell(0, cell)));
        }
        RhClose(&v);
    }
}

// range_highlight.rs long_and_wide_tables_remap_highlights_by_whole_rows
// (#3247). Every cell highlighted, then the last cell of the first data row
// edited: even the unchanged cells earlier in that row lose their highlights,
// as do the rows after it, and only the header keeps its own. Rust's fix
// collects each row's source end once instead of rescanning the table per
// cell; here the rendered index already records it on every cell leaf as the
// row is built, and a leaf is found by binary search, so the remap is linear
// either way. The row-index tests (table_row_index_keeps_empty_cells_in_
// their_row, table_row_index_finds_nested_tables_without_crossing_between_
// them, append_remapping_does_not_build_a_table_row_index) are about that
// Rust structure, which this tree does not have.
static void LongAndWideTablesRemapHighlightsByWholeRows() {
    const int shapes[][2] = {{4096, 1}, {2, 1024}, {64, 16}};
    Rgba color = HslaToRgba(HslaNew(0.15f, 1.f, 0.5f, 0.4f));
    for (const auto& shape : shapes) {
        int rows = shape[0];
        int columns = shape[1];
        StrBuilder row;
        StrBuilder separator;
        row.Append(StrL("|"));
        separator.Append(StrL("|"));
        for (int c = 0; c < columns; c++) {
            row.Append(StrL(" x |"));
            separator.Append(StrL("---|"));
        }
        row.AppendChar('\n');
        separator.AppendChar('\n');
        Str rowText = row.TakeStr();
        Str separatorText = separator.TakeStr();
        StrBuilder source;
        source.Append(rowText);
        source.Append(separatorText);
        for (int r = 0; r < rows; r++) {
            source.Append(rowText);
        }
        Str old = source.TakeStr();
        RhView v;
        RhOpen(&v, old.s);
        Str text = RhState(&v)->RenderedText().AsStr();
        Vec<RangeHighlight> highlights;
        for (int i = 0; i < len(text); i++) {
            if (text.s[i] == 'x') {
                VecAppend(highlights,
                          RangeHighlight::New(Span{i, i + 1}, color));
            }
        }
        utassert(len(highlights) == (rows + 1) * columns);
        utassert(RhState(&v)
                     ->SetRangeHighlights(highlights.els, len(highlights),
                                          &v.app, v.win)
                     .IsOk());
        utassert(len(RhState(&v)->rangeHighlights->leaves) ==
                 (rows + 1) * columns);
        Str changed = StrDup(old);
        int edit = len(rowText) + len(separatorText) + len(rowText) - 1;
        while (changed.s[edit] != 'x') {
            edit--;
        }
        ((char*)changed.s)[edit] = 'y';
        RhState(&v)->SetText(changed, &v.app, v.win);
        RhRender(&v);
        const gpui::RangeHighlightFrame* kept = RhState(&v)->rangeHighlights;
        utassert(kept && len(kept->leaves) == columns);
        Span one = {0, 1};
        for (int c = 0; c < columns; c++) {
            utassert(RhPainted(&v, TextLeafKey::TableCell(0, c), &one, 1));
        }
        StrFree(changed);
        StrFree(old);
        StrFree(rowText);
        StrFree(separatorText);
        RhClose(&v);
    }
}

// streaming_table_rows_keeps_the_highlights_of_earlier_rows.
static void StreamingTableRowsKeepsTheHighlightsOfEarlierRows() {
    RhView v;
    RhOpen(&v, "| a | b |\n|---|---|\n| x | 1 |");
    // "a b\nx 1\n\n"
    Span ranges[] = {{0, 1}, {4, 5}};
    utassert(RhSet(&v, ranges, 2).IsOk());
    RhState(&v)->SetText(StrL("| a | b |\n|---|---|\n| x | 1 |\n| y | 2 |"),
                         &v.app, v.win);
    RhRender(&v);
    Span one = {0, 1};
    utassert(RhPainted(&v, TextLeafKey::TableCell(0, 0), &one, 1));
    utassert(RhPainted(&v, TextLeafKey::TableCell(0, 2), &one, 1));
    RhClose(&v);
}

// an_edit_in_an_earlier_block_keeps_later_highlights.
static void AnEditInAnEarlierBlockKeepsLaterHighlights() {
    RhView v;
    RhOpen(&v, "one\n\ntwo");
    Span ranges[] = {{0, 3}, {4, 7}};
    utassert(RhSet(&v, ranges, 2).IsOk());
    RhState(&v)->SetText(StrL("one!\n\ntwo"), &v.app, v.win);
    RhRender(&v);
    Span want = {0, 3};
    utassert(RhPainted(&v, TextLeafKey::Block(0), &want, 1));
    utassert(RhPainted(&v, TextLeafKey::Block(6), &want, 1));
    RhClose(&v);
}

// streaming_through_set_text_keeps_highlights.
static void StreamingThroughSetTextKeepsHighlights() {
    RhView v;
    RhOpen(&v, "first\n\nsec");
    // "first\nsec\n"
    Span ranges[] = {{0, 5}, {6, 9}};
    utassert(RhSet(&v, ranges, 2).IsOk());
    RhState(&v)->SetText(StrL("first\n\nsecond"), &v.app, v.win);
    RhRender(&v);
    Span sec = {0, 3};
    utassert(RhPainted(&v, TextLeafKey::Block(0), ranges, 1));
    utassert(RhPainted(&v, TextLeafKey::Block(7), &sec, 1));
    RhClose(&v);
}

// a_full_parse_merged_with_an_append_compares_every_block: the small text
// is committed at once, and its background parse merges with the append into
// one full parse, in which the definition turns the earlier `[foo]` into the
// link text `foo`. As in Rust, the text, the highlight and the append are one
// update, with nothing parked between them: an append made after the first
// parse has landed is parsed on its own. (Rust's
// an_append_after_a_full_update_compares_every_block drives the same
// reconcile with internal revisions this tree keeps inside the commit.)
static void AnAppendComparesEveryBlock() {
    RhView v;
    RhOpen(&v, "");
    RhState(&v)->SetText(StrL("[foo] and some text\n\nmore"), &v.app, v.win);
    int some = RhFind(RhState(&v)->RenderedText().AsStr(), "some");
    Span range = {some, some + 4};
    utassert(RhSet(&v, &range, 1).IsOk());
    // The definition turns the earlier `[foo]` into the link text `foo`.
    RhState(&v)->PushStr(StrL("\n\n[foo]: https://example.com"), &v.app, v.win);
    RhRender(&v);
    utassert(StrStartsWith(RhState(&v)->RenderedText().AsStr(),
                           StrL("foo and some")));
    utassert(RhUnpainted(&v, TextLeafKey::Block(0)));
    RhClose(&v);
}

// a_full_update_before_an_append_drops_replaced_highlights.
static void AFullUpdateBeforeAnAppendDropsReplacedHighlights() {
    RhView v;
    RhOpen(&v, "first");
    Span range = {0, 5};
    utassert(RhSet(&v, &range, 1).IsOk());
    RhState(&v)->SetText(StrL("xxxxxxxx"), &v.app, v.win);
    RhState(&v)->PushStr(StrL(" tail"), &v.app, v.win);
    RhRender(&v);
    utassert(RhState(&v)->rangeHighlights == nullptr);
    RhClose(&v);
}

// reparsing_unchanged_text_keeps_highlights, and the RenderedText identity
// the markdown example compares: a parse that rendered the same source with
// other extensions is a new snapshot, one that did not re-parse is not.
static void ReparsingUnchangedTextKeepsHighlights() {
    RhView v;
    RhOpen(&v, "first");
    Span range = {0, 5};
    utassert(RhSet(&v, &range, 1).IsOk());
    gpui::RenderedText before = RhState(&v)->RenderedText();
    RhRender(&v);
    utassert(RhState(&v)->RenderedText() == before);
    Arena* ext = ArenaNew();
    MarkdownPlugin plugin;
    plugin.name = StrL("formula");
    plugin.parse = &ParseFormula;
    plugin.renderInline = &RenderInlineMath;
    MarkdownExtensions extensions;
    extensions.Plugin(ext, plugin);
    v.extensions = &extensions;
    RhRender(&v);
    utassert(RhState(&v)->RenderedText() != before);
    utassert(RhPainted(&v, TextLeafKey::Block(0), &range, 1));
    RhClose(&v);
    ArenaDelete(ext);
}

static int RhWashedElements(El* e) {
    if (!e) return 0;
    int n = e->nWashes > 0 ? 1 : 0;
    for (El* c = e->first; c; c = c->next) n += RhWashedElements(c);
    return n;
}

// highlights_paint_across_inline_code_tables_and_code_blocks: every
// character, part of the inline code and the whole text highlighted, and the
// view still builds, with the washes on its text elements.
static void HighlightsPaintAcrossInlineCodeTablesAndCodeBlocks() {
    RhView v;
    RhOpen(&v,
           "wrapping text with `inline code` and a [link](https://x.y) that "
           "wraps\n\n| a | b |\n|---|---|\n| c | d |\n\n```\nlet x = 1;\n```");
    Str text = RhState(&v)->RenderedText().AsStr();
    int code = RhFind(text, "code");
    Vec<RangeHighlight> highlights;
    Rgba color = HslaToRgba(HslaNew(0.15f, 1.f, 0.5f, 0.4f));
    VecAppend(highlights, RangeHighlight::New(Span{code, code + 2}, color));
    for (int i = 0; i < len(text); i++) {
        char c = text.s[i];
        if (c != ' ' && c != '\n') {
            VecAppend(highlights, RangeHighlight::New(Span{i, i + 1}, color));
        }
    }
    VecAppend(highlights, RangeHighlight::New(Span{0, len(text)}, color));
    utassert(
        RhState(&v)
            ->SetRangeHighlights(highlights.els, len(highlights), &v.app, v.win)
            .IsOk());
    El* root = gpui::TextView::New(&v.cx, v.state)->Selectable()->IntoEl();
    utassert(RhWashedElements(root) > 0);
    int n = 0;
    const gpui::RangeBackground* bgs =
        RhState(&v)->rangeHighlights->Backgrounds(TextLeafKey::Block(0), &n);
    utassert(n > 0 && bgs[0].range.start == code &&
             bgs[0].range.end == code + 2);
    RhClose(&v);
}

// clear_range_highlights_removes_them.
static void ClearRangeHighlightsRemovesThem() {
    RhView v;
    RhOpen(&v, "first");
    Span range = {0, 5};
    utassert(RhSet(&v, &range, 1).IsOk());
    RhState(&v)->ClearRangeHighlights(&v.app, v.win);
    utassert(RhState(&v)->rangeHighlights == nullptr);
    RhClose(&v);
}

// ─── reveal_range ─────────────────────────────────────────────────────────
//
// state.rs `mod reveal_range` and range_highlight.rs. Rust drives a window
// through TestAppContext and reads where lists scrolled; the frame here marks
// the text the reveal starts in, paint reports where that text landed, and
// the root consumes the report in that same paint. These tests hand it in.

static Span RhRangeOf(RhView* v, const char* needle) {
    Str text = RhState(v)->RenderedText().AsStr();
    int start = RhFind(text, needle);
    return Span{start, start + (int)strlen(needle)};
}

// The element the frame marked to report the reveal's line, or null.
static El* RevealMarked(El* e, const Bounds* out) {
    if (!e) return nullptr;
    if (e->rangeOut == out || e->boundsOut == out) return e;
    for (El* c = e->first; c; c = c->next) {
        if (El* found = RevealMarked(c, out)) return found;
    }
    return nullptr;
}

static El* RhRenderScrollable(RhView* v) {
    // This fixture inspects the full tree before layout and supplies its own
    // paint report. Window tests below exercise the virtual layout path.
    WindowSelection partial;
    partial.gesture.selecting = true;
    WindowSelection* previous = v->win->sel;
    v->win->sel = &partial;
    El* root = gpui::TextView::New(&v->cx, v->state)->Scrollable()->IntoEl();
    v->win->sel = previous;
    return root;
}

// The bounce wrapper has no lifecycle of its own. Reveal is painted on the
// scroll box, whose content height is the document.
static El* RhRevealHost(El* root) {
    if (root && root->lifecycle && root->lifecycle->afterPaint) return root;
    if (root) {
        for (El* c = root->first; c; c = c->next) {
            if (c->lifecycle && c->lifecycle->afterPaint) return c;
        }
    }
    return root;
}

// Hand the current paint report to the root's lifecycle, with its live mask.
static void RhRevealReport(RhView* v, El* root, Bounds line, Bounds mask,
                           float contentH = 0) {
    RhState(v)->reveal.line = line;
    El* host = RhRevealHost(root);
    if (!host || !host->lifecycle || !host->lifecycle->afterPaint) return;
    host->h = mask.h;
    host->contentH = contentH;
    PaintCtx paint;
    paint.app = &v->app;
    paint.window = v->win;
    paint.hitMask = mask;
    paint.hasHitMask = true;
    host->lifecycle->afterPaint(&paint, host, host->lifecycle->user);
}

// The scroll box a scrollable view puts its document in, the way
// text.cpp names it.
static int RhScrollKey(RhView* v) {
    uint32_t name = (uint32_t)(v->state.id.index + 1) * 1000003u +
                    (uint32_t)(v->state.id.gen + 1);
    return (int)KeyedKey(name,
                         (uint32_t)HashClickId(StrL("TextViewScrollState")));
}

// range_highlight.rs locate, and
// a_position_in_an_inline_object_moves_onto_text: a range starts on its first
// leaf text; one covering none on the line of the text at or before its start
// in its block; one in text outside every leaf on its whole block; one inside
// an inline object on the text after it.
static void ARevealStartsOnTheLineOfItsRange() {
    RhView v;
    RhOpen(&v, "hello **world**\n\n<div>html text</div>\n\nlast");
    gpui::TextViewState* s = RhState(&v);
    Span world = RhRangeOf(&v, "world");
    utassert(s->RevealRange(world, &v.app, v.win).IsOk());
    utassert(s->reveal.pending && !s->reveal.block);
    utassert(s->reveal.key == TextLeafKey::Block(0) && s->reveal.offset == 6);
    // The separator after the first block: the line of its last character.
    Span after = {11, 11};
    utassert(s->RevealRange(after, &v.app, v.win).IsOk());
    utassert(!s->reveal.block && s->reveal.offset == 10);
    // The HTML block's text belongs to no leaf.
    utassert(s->RevealRange(RhRangeOf(&v, "html text"), &v.app, v.win).IsOk());
    utassert(s->reveal.block && s->reveal.blockIx == 1);
    RhClose(&v);

    RhView objects;
    RhOpen(&objects, "x $a$ y");
    Arena* ext = ArenaNew();
    MarkdownPlugin plugin;
    plugin.name = StrL("formula");
    plugin.parse = &ParseFormula;
    plugin.renderInline = &RenderInlineMath;
    MarkdownExtensions extensions;
    extensions.Plugin(ext, plugin);
    objects.extensions = &extensions;
    RhRender(&objects);
    // "x a y\n", where "a" is the formula: onto the text after it.
    gpui::TextViewState* o = RhState(&objects);
    utassert(o->RevealRange(Span{2, 2}, &objects.app, objects.win).IsOk());
    utassert(!o->reveal.block && o->reveal.offset == 3);
    RhClose(&objects);
    ArenaDelete(ext);
}

// malformed_ranges_and_html_views_are_rejected and
// an_empty_view_has_nothing_to_reveal.
static void MalformedRangesAndHtmlViewsAreRejected() {
    RhView v;
    RhOpen(&v, "first\n\nsecond");
    gpui::TextViewState* s = RhState(&v);
    utassert(s->RevealRange(Span{5, 3}, &v.app, v.win) ==
             RangeHighlightError::InvalidRange(0));
    utassert(s->RevealRange(Span{0, 100}, &v.app, v.win) ==
             RangeHighlightError::InvalidRange(0));
    utassert(s->RevealRange(Span{0, 5}, &v.app, v.win).IsOk());
    RhClose(&v);

    RhView html;
    RhOpen(&html, "<p>one</p>", true);
    utassert(RhState(&html)->RevealRange(Span{0, 3}, &html.app, html.win) ==
             RangeHighlightError::Unsupported());
    RhClose(&html);

    RhView empty;
    RhOpen(&empty, "");
    utassert(
        RhState(&empty)->RevealRange(Span{0, 0}, &empty.app, empty.win).IsOk());
    utassert(!RhState(&empty)->reveal.pending);
    RhClose(&empty);
}

// a_scrollable_view_scrolls_to_a_line_inside_a_long_paragraph and
// revealing_a_visible_line_does_not_scroll: the frame marks the word the
// range starts in; a report below the viewport scrolls it just into view,
// and one inside it ends the reveal.
static void AScrollableViewScrollsToItsLine() {
    RhView v;
    RhOpen(&v, "w0 w1 w2 `c3` w4 w5");
    gpui::TextViewState* s = RhState(&v);
    utassert(s->RevealRange(RhRangeOf(&v, "w4"), &v.app, v.win).IsOk());
    El* root = RhRenderScrollable(&v);
    El* marked = RevealMarked(root, &s->reveal.line);
    utassert(marked && StrStartsWith(marked->text, StrL("w4")));
    utassert(marked->rangeOutLo == 0 && marked->rangeOutHi == 1);

    ScrollRect viewport;
    viewport.id = RhScrollKey(&v);
    viewport.bounds = {0, 0, 200, 100};
    viewport.contentH = 5000;
    VecAppend(v.win->prevScrolls, viewport);
    // Painted below the viewport: the least scroll that shows it.
    root = RhRenderScrollable(&v);
    RhRevealReport(&v, root, {10, 2000, 20, 20}, {0, 0, 200, 100}, 5000);
    utassertnear(s->scrollY, 1920.f);
    utassert(s->reveal.pending && s->reveal.attempts == 1);
    // Painted inside it: shown, and nothing moves.
    root = RhRenderScrollable(&v);
    RhRevealReport(&v, root, {10, 80, 20, 20}, {0, 0, 200, 100}, 5000);
    utassert(!s->reveal.pending);
    utassertnear(s->scrollY, 1920.f);
    VecReset(v.win->prevScrolls);
    RhClose(&v);
}

static int gRevealCalls = 0;
static Bounds gRevealLine = {};
struct RevealProbe {
    static void OnReveal(RevealProbe*, Ctx*,
                         const gpui::TextViewRevealEvent* ev) {
        gRevealCalls++;
        gRevealLine = ev->line;
    }
};

// on_reveal_scrolls_a_container_that_ignores_scroll_requests: a fit-content
// view hands a hidden line to on_reveal, judged against the scroll box
// around it.
static void OnRevealHearsAHiddenLine() {
    RhView v;
    RhOpen(&v, "one\n\ntwo");
    gpui::TextViewState* s = RhState(&v);
    Entity<RevealProbe> probe = EntityNewState<RevealProbe>(&v.app);
    gRevealCalls = 0;
    utassert(s->RevealRange(RhRangeOf(&v, "two"), &v.app, v.win).IsOk());
    gpui::TextView::New(&v.cx, v.state)
        ->OnReveal(ListenTo(probe, &RevealProbe::OnReveal))
        ->IntoEl();
    ScrollRect around;
    around.bounds = {0, 0, 300, 100};
    around.contentH = 400;
    VecAppend(v.win->prevScrolls, around);
    s->reveal.view = {10, 0, 200, 400};
    El* root = gpui::TextView::New(&v.cx, v.state)
                   ->OnReveal(ListenTo(probe, &RevealProbe::OnReveal))
                   ->IntoEl();
    utassert(gRevealCalls == 0);
    RhRevealReport(&v, root, {10, 300, 20, 20}, {0, 0, 300, 100});
    utassert(gRevealCalls == 1 && gRevealLine.y == 300.f);
    utassert(s->reveal.pending);
    VecReset(v.win->prevScrolls);
    RhClose(&v);
}

// a_reveal_that_cannot_be_shown_gives_up, a_reveal_not_carried_out_in_time_
// is_dropped and a_clamped_view_does_not_reveal.
static void ARevealGivesUp() {
    RhView v;
    RhOpen(&v, "one\n\ntwo");
    gpui::TextViewState* s = RhState(&v);
    // Hidden frame after frame, with nothing to scroll.
    utassert(s->RevealRange(RhRangeOf(&v, "two"), &v.app, v.win).IsOk());
    for (int i = 0; i < 10 && s->reveal.pending; i++) {
        El* root = gpui::TextView::New(&v.cx, v.state)->IntoEl();
        RhRevealReport(&v, root, {0, 5000, 10, 10}, {0, 0, 200, 100});
    }
    utassert(!s->reveal.pending);
    // Not carried out within a second.
    utassert(s->RevealRange(RhRangeOf(&v, "two"), &v.app, v.win).IsOk());
    s->reveal.requestedAt -= 2.0;
    RhRender(&v);
    utassert(!s->reveal.pending);
    // A view clamped to its first lines does not reveal.
    utassert(s->RevealRange(RhRangeOf(&v, "two"), &v.app, v.win).IsOk());
    gpui::TextView::New(&v.cx, v.state)->MaxLines(1)->IntoEl();
    utassert(!s->reveal.pending);
    RhClose(&v);
}

// a_reveal_follows_its_text_past_an_edit_before_it and
// a_reveal_is_dropped_when_its_text_before_it_changes.
static void ARevealFollowsItsText() {
    RhView v;
    RhOpen(&v, "first words then the target\n\nlast");
    gpui::TextViewState* s = RhState(&v);
    // A paragraph inserted above moves it down one block.
    utassert(s->RevealRange(RhRangeOf(&v, "target"), &v.app, v.win).IsOk());
    s->SetText(StrL("inserted\n\nfirst words then the target\n\nlast"), &v.app,
               v.win);
    RhRender(&v);
    utassert(s->reveal.pending && s->reveal.key == TextLeafKey::Block(10));
    // Appending to its paragraph keeps it.
    s->SetText(StrL("inserted\n\nfirst words then the target and more\n\nlast"),
               &v.app, v.win);
    RhRender(&v);
    utassert(s->reveal.pending);
    // An edit before it in its paragraph drops it.
    s->SetText(StrL("inserted\n\nfirst WORDS then the target and more\n\nlast"),
               &v.app, v.win);
    RhRender(&v);
    utassert(!s->reveal.pending);
    RhClose(&v);
}

// state.rs an_append_adding_blocks_keeps_the_scroll_position (#3261):
// streaming a new paragraph into a scrolled view leaves the scroll where it
// was. Upstream had reset its ListState on every append; the scroll box here
// keeps its offset on the state, and an append does not touch it.
static void AnAppendAddingBlocksKeepsTheScrollPosition() {
    RhView v;
    RhOpen(&v, "one\n\ntwo\n\nthree");
    gpui::TextViewState* s = RhState(&v);
    RhRenderScrollable(&v);
    s->scrollY = 120;
    s->PushStr(StrL("\n\nfour"), &v.app, v.win);
    RhRenderScrollable(&v);
    utassertnear(s->scrollY, 120.f);
    RhClose(&v);
}

#endif

// ─── text/state.rs window tests ───────────────────────────────────────────
//
// state.rs mod tests drive a TextViewState through TestAppContext: a parse
// lands when the background executor runs, and run_until_parked is what
// waits for it. Each state here is opened in a test-platform window
// (gpui/test_app.h) whose root renders it, and an update's flush runs until
// parked (TswFlush), so the parse has landed and the frame after it drawn.

// The painted text run containing text, or null. Outside the guard below:
// tests that need no full-markdown feature use it too.
static const TextHit* HitContaining(Window* win, const char* text) {
    Str want = Str(text);
    for (int i = 0; i < len(win->paint.texts); i++) {
        const TextHit& hit = win->paint.texts[i];
        if (StrContains(hit.text, want)) {
            return &hit;
        }
    }
    return nullptr;
}

// Where the view sits: state.rs reveal_range's Container.
enum class TswContainer : uint8_t {
    // The whole window, fit-content: what a state with no view is drawn in.
    Window,
    // A 200×100 scrollable view.
    Scrollable,
    // A 200×100 scrolling div around a fit-content view that follows
    // reveals through OnReveal.
    Div,
    // The same, with the view clamped to two lines.
    Clamped,
    // A 200×100 box that scrolls nothing.
    Fixed,
    // A 160px-wide column around the fit-content view, whose bounds land in
    // divBounds.
    Narrow,
    // A 200×100 list of two items, a 40px box and the fit-content view,
    // which follows a reveal through request_autoscroll.
    List,
    // A stateless TextView::markdown(source) over `source`, whose keyed
    // state is what the test reads.
    Element,
};

struct TswRoot {
    Entity<gpui::TextViewState> state = {};
    TswContainer container = TswContainer::Window;
    const MarkdownExtensions* extensions = nullptr;
    // Container::Div's ScrollHandle, positive down, and the scroll box last
    // frame painted.
    float divScrollY = 0;
    Bounds divBounds = {};
    // Container::Element's source string.
    Str source = {};
    // Container::List's ListState: the two items' heights, the view's
    // measured as it is first bound, and where the list has scrolled.
    float listSizes[2] = {40, 0};
    uint8_t listMeasure[2] = {0, 1};
    VirtualListScrollHandle listHandle = {};
    // Last frame's scroll box of a scrollable view and the document inside it,
    // for scroll_top. Frame-arena memory, read only between frames.
    El* scroller = nullptr;
    float scrollHeight = 100;
    float width = 0;
    bool shown = true;
    bool selectable = true;
    bool listenForLinks = false;
    int linkClicks = 0;
    int otherLinkClicks = 0;

    static void OnLink(TswRoot* self, Ctx*, const ClickEvent*, int64_t href) {
        if (StrEq(Str((const char*)(intptr_t)href), "https://example.test")) {
            self->linkClicks++;
        } else {
            self->otherLinkClicks++;
        }
    }

    // Container::Div's on_reveal: the scroll handle moved the least that
    // shows the line.
    static void OnReveal(TswRoot* self, Ctx*,
                         const gpui::TextViewRevealEvent* ev) {
        Bounds viewport = self->divBounds;
        Bounds line = ev->line;
        if (line.y + line.h > viewport.y + viewport.h) {
            self->divScrollY += line.y + line.h - (viewport.y + viewport.h);
        } else if (line.y < viewport.y) {
            self->divScrollY -= viewport.y - line.y;
        }
    }

    static El* ListRow(void* user, Ctx* cx, int ix) {
        auto* self = (TswRoot*)user;
        if (ix == 0) {
            return Div(cx->a)->H(40);
        }
        return gpui::TextView::New(cx, self->state)->IntoEl();
    }

    static El* Render(TswRoot* self, Ctx* cx) {
        Arena* a = cx->a;
        self->scroller = nullptr;
        if (!self->shown) return Div(a);
        if (self->container == TswContainer::List) {
            gpui::VirtualListOpts o;
            o.count = 2;
            o.sizes = self->listSizes;
            o.needsMeasure = self->listMeasure;
            o.handle = &self->listHandle;
            o.row = &TswRoot::ListRow;
            o.user = self;
            return Div(a)->W(200)->H(100)->Child(
                gpui::VirtualList::New(cx, StrL("list"), o));
        }
        if (self->container == TswContainer::Element) {
            gpui::TextView* view = gpui::TextView::New(cx, self->source);
            El* e = view->IntoEl();
            self->state = view->state;
            return Div(a)->SizeFull()->Child(e);
        }
        gpui::TextView* view = gpui::TextView::New(cx, self->state);
        view->Selectable(self->selectable);
        // The element hands its selection format to the state every frame,
        // as Rust's does; Rust's tests render no element, so the state's own
        // format stands, and the element here passes it through.
        if (gpui::TextViewState* s = self->state.Get(cx)) {
            view->SelFormat(s->selectionFormat);
        }
        if (self->extensions) {
            view->MarkdownExtensionsSet(*self->extensions);
        }
        if (self->listenForLinks) view->OnLink(Listen(cx, &TswRoot::OnLink));
        if (self->container == TswContainer::Window) {
            if (self->width > 0)
                return Div(a)->W(self->width)->Child(view->IntoEl());
            return Div(a)->SizeFull()->Child(view->IntoEl());
        }
        if (self->container == TswContainer::Narrow) {
            return Div(a)->W(160)->Child(
                Div(a)->BoundsOut(&self->divBounds)->Child(view->IntoEl()));
        }
        El* frame = Div(a)->W(200)->H(100);
        switch (self->container) {
            case TswContainer::Scrollable: {
                El* e = view->Scrollable()->IntoEl();
                self->scroller = e;
                return frame->H(self->scrollHeight)->Child(e);
            }
            case TswContainer::Div:
            case TswContainer::Clamped: {
                if (self->container == TswContainer::Clamped) {
                    view->MaxLines(2);
                }
                view->OnReveal(Listen(cx, &TswRoot::OnReveal));
                // OnReveal observes this frame's painted line; the updated
                // offset is read by the following layout.
                El* text = view->IntoEl();
                El* scroll = Div(a)
                                 ->PathId(StrL("scroll"))
                                 ->SizeFull()
                                 ->ScrollY(self->divScrollY)
                                 ->BoundsOut(&self->divBounds)
                                 ->Child(text);
                return frame->Child(scroll);
            }
            default:
                return frame->Child(view->IntoEl());
        }
    }
};

struct TswView {
    App* app = nullptr;
    Window* win = nullptr;
    Entity<TswRoot> root = {};
    bool wasReduced = false;

    TswRoot* Root() const { return root.Get(app); }
    gpui::TextViewState* State() const { return Root()->state.Get(app); }
};

static TswView TswOpen(const char* text, TswContainer container,
                       bool html = false) {
    TswView v;
    v.wasReduced = MotionReduced();
    MotionSetReduced(false);
    v.app = TestAppNew();
    v.root = EntityNew<TswRoot>(v.app);
    TswRoot* root = v.Root();
    root->container = container;
    if (container == TswContainer::Element) {
        root->source = Str(text);
    } else {
        root->state = html ? gpui::TextViewState::Html(v.app, Str(text))
                           : gpui::TextViewState::Markdown(v.app, Str(text));
    }
    v.win = TestWindowOpen(v.app, v.root);
    TestRunUntilParked(v.app);
    return v;
}

static void TswClose(TswView* v) {
    TestAppFree(v->app);
    MotionSetReduced(v->wasReduced);
    *v = TswView{};
}

#if GPUI_MARKDOWN_FULL

// The end of a `state.update(cx, ..)`: the state notified, and the flush
// draws the frame the parse lands in.
static void TswFlush(const TswView& v) {
    AppInvalidate(v.win);
    TestFlushEffects(v.app);
    // Rust's tests run until parked, which is when a background parse
    // lands.
    TestRunUntilParked(v.app);
}

static void TswPushStr(const TswView& v, const char* text) {
    v.State()->PushStr(Str(text), v.app, v.win);
    TswFlush(v);
}

// html.rs test_image_align.
static void HtmlImageVerticalAlignAttributes(Arena* a) {
    struct Fixture {
        const char* value;
        VerticalAlign expected;
    };
    const Fixture fixtures[] = {
        {"absmiddle", VerticalAlign::Middle},
        {"middle", VerticalAlign::Middle},
        {" TextTop ", VerticalAlign::TextTop},
        {"top", VerticalAlign::Top},
        {"bottom", VerticalAlign::Baseline},
        {"absbottom", VerticalAlign::Bottom},
        {"left", VerticalAlign::Baseline},
        {"center", VerticalAlign::Middle},
        {"abscenter", VerticalAlign::Middle},
    };
    for (const auto& fixture : fixtures) {
        Str img = fmt("<img src=\"a.png\" align=\"%s\">", Str(fixture.value));
        const auto* paragraph =
            Child(HtmlParse(a, fmt("<p>Hi %s</p>", img)), 0);
        const auto* image = paragraph && paragraph->runFirst
                                ? paragraph->runFirst->next
                                : nullptr;
        utassert(image && len(image->imgSrc) &&
                 image->imgAlign == fixture.expected);
        const auto* block = Child(HtmlParse(a, img), 0);
        utassert(block && block->runFirst &&
                 block->runFirst->imgAlign == fixture.expected);
        HtmlInlineTag tag = HtmlParseInlineTag(a, img);
        utassert(tag.isImage && tag.imgAlign == fixture.expected);
    }
}

struct InlineImageAlignmentGeometry {
    Bounds body;
    Bounds images[3];
    int count = 0;
    float baseline = 0;
};

static InlineImageAlignmentGeometry InlineImageAlignmentOf(
    Str html, TswContainer container = TswContainer::Window) {
    TswView view = TswOpen(html.s, container, true);
    InlineImageAlignmentGeometry result;
    for (const auto& hit : view.win->paint.texts) {
        if (hit.atom && result.count < (int)dimof(result.images)) {
            result.images[result.count++] = hit.bounds;
        } else if (StrStartsWith(hit.text, StrL("Hxy"))) {
            result.body = hit.bounds;
            TextLayout* layout = TextLayoutNew(
                &view.win->paint, hit.text, hit.font, hit.maxW, hit.wrap,
                hit.weight, hit.lineH, nullptr, hit.align);
            if (layout) {
                result.baseline = hit.bounds.y + TextLayoutBaseline(layout);
                TextLayoutRelease(layout);
            }
        }
    }
    TswClose(&view);
    return result;
}

// inline_flow.rs inline_image_vertical_align_places_it_against_the_text.
static void InlineImageVerticalAlignFollowsTheBodyLine() {
    auto place = [](const char* align) {
        return InlineImageAlignmentOf(
            fmt("<p>Hxy <img src=\"assets/icons/heart.svg\" width=\"6\" "
                "height=\"6\" align=\"%s\"></p>",
                Str(align)));
    };
    const auto top = place("top");
    const auto bottom = place("absbottom");
    const auto baseline = place("baseline");
    const auto middle = place("middle");
    const auto textTop = place("texttop");
    utassert(top.count == 1 && bottom.count == 1 && baseline.count == 1 &&
             middle.count == 1 && textTop.count == 1);
    utassert(TestNear(top.images[0].y, top.body.y));
    utassert(TestNear(bottom.images[0].Bottom(), bottom.body.Bottom()));
    utassert(fabsf(baseline.images[0].Bottom() - baseline.baseline) < 1.f);
    utassert(baseline.images[0].y < bottom.images[0].y);
    utassert(middle.images[0].y < baseline.images[0].y);
    utassert(textTop.images[0].y < middle.images[0].y);
    utassert(top.images[0].y <= textTop.images[0].y);
}

// inline_flow.rs top_and_bottom_images_align_with_the_line_box.
static void TallInlineImagesGrowTheLineAwayFromTheAlignedEdge() {
    const Str middle = StrL(
        "<img src=\"assets/icons/heart.svg\" width=\"6\" "
        "height=\"60\" align=\"middle\">");
    const Str top = StrL(
        "<img src=\"assets/icons/heart.svg\" width=\"6\" "
        "height=\"20\" align=\"top\">");
    const Str bottom = StrL(
        "<img src=\"assets/icons/heart.svg\" width=\"6\" "
        "height=\"20\" align=\"absbottom\">");
    auto alone = InlineImageAlignmentOf(fmt("<p>Hxy %s</p>", middle));
    auto together =
        InlineImageAlignmentOf(fmt("<p>Hxy %s%s%s</p>", middle, top, bottom));
    utassert(alone.count == 1 && together.count == 3);
    utassert(TestNear(alone.images[0].y, together.images[0].y));
    utassert(TestNear(together.images[1].y, together.images[0].y));
    utassert(
        TestNear(together.images[2].Bottom(), together.images[0].Bottom()));

    auto bodyOnly = InlineImageAlignmentOf(StrL("<p>Hxy </p>"));
    float tall = bodyOnly.body.h * 3;
    auto tallTop = InlineImageAlignmentOf(
        fmt("<p>Hxy <img src=\"assets/icons/heart.svg\" width=\"6\" "
            "height=\"%.2f\" align=\"top\"></p>",
            tall));
    utassert(tallTop.count == 1);
    utassert(TestNear(tallTop.images[0].y, bodyOnly.body.y));
    utassert(fabsf(tallTop.images[0].h - tall) < 1.f);
    utassert(TestNear(tallTop.body.y, bodyOnly.body.y));
    auto tallBottom = InlineImageAlignmentOf(
        fmt("<p>Hxy <img src=\"assets/icons/heart.svg\" width=\"6\" "
            "height=\"%.2f\" align=\"absbottom\"></p>",
            tall));
    utassert(tallBottom.count == 1);
    utassert(TestNear(tallBottom.images[0].y, bodyOnly.body.y));
    utassert(fabsf(tallBottom.body.Bottom() - tallBottom.images[0].Bottom()) <
             1.f);
    auto wrapped =
        InlineImageAlignmentOf(StrL("<p><img src=\"assets/icons/heart.svg\" "
                                    "width=\"120\" height=\"6\"> "
                                    "<img src=\"assets/icons/heart.svg\" "
                                    "width=\"120\" height=\"6\"></p>"),
                               TswContainer::Narrow);
    utassert(wrapped.count == 2);
    utassert(wrapped.images[1].y - wrapped.images[0].y >=
             bodyOnly.body.h - 1.f);
}

static void TswSetText(const TswView& v, Str text) {
    v.State()->SetText(text, v.app, v.win);
    TswFlush(v);
}

static Str TswJoin(Arena* a, const char* format, int count, const char* sep) {
    StrBuilder sb(a);
    for (int i = 0; i < count; i++) {
        if (i > 0) {
            sb.Append(Str(sep));
        }
        sb.Append(Str(fmt(format, i)));
    }
    return sb.TakeStr();
}

// reveal_range's paragraphs(count) and words(count).
static Str TswParagraphs(Arena* a, int count) {
    return TswJoin(a, "paragraph %d", count, "\n\n");
}

static Str TswWords(Arena* a, int count) {
    return TswJoin(a, "w%d", count, " ");
}

// ─── stream_fade ──────────────────────────────────────────────────────────

// stream_fade's FADE: long enough that the first frame is sampled before
// the fade gets anywhere.
static const float kTswFadeMs = 10000.f;

// fading_state: a view whose motion fades streamed text in over FADE,
// linearly.
static TswView TswFadingState(const char* markdown) {
    TswView v = TswOpen(markdown, TswContainer::Window);
    v.State()->SetMotion(TextViewMotion{}
                             .WithStreamFade(kTswFadeMs)
                             .WithStreamFadeEasing(Easing::Linear()),
                         v.app, v.win);
    TswFlush(v);
    TestRunUntilParked(v.app);
    return v;
}

// fades: the ranges leaf `key` fades over right now, every one of them
// still nearly transparent; false when nothing is fading in it.
static bool TswFades(const TswView& v, TextLeafKey key, Span* out, int* n,
                     double at = -1) {
    Arena* a = ArenaNew();
    gpui::StreamFadeRange* ranges = nullptr;
    int count = v.State()
                    ->StreamFadeFrame(a, at < 0 ? TestClockNow() : at, &ranges);
    *n = 0;
    for (int i = 0; i < count; i++) {
        if (!(ranges[i].key == key)) {
            continue;
        }
        // "a fade sampled right after it starts is still transparent"
        utassert(ranges[i].fadeOut > 0.9f);
        out[(*n)++] = ranges[i].range;
    }
    ArenaDelete(a);
    return *n > 0;
}

static bool TswFadesAre(const TswView& v, TextLeafKey key, const Span* want,
                        int count) {
    Span got[16];
    int n = 0;
    TswFades(v, key, got, &n);
    if (n != count) {
        return false;
    }
    for (int i = 0; i < n; i++) {
        if (got[i].start != want[i].start || got[i].end != want[i].end) {
            return false;
        }
    }
    return true;
}

static bool TswNothingFades(const TswView& v, double at = -1) {
    Arena* a = ArenaNew();
    gpui::StreamFadeRange* ranges = nullptr;
    int count = v.State()
                    ->StreamFadeFrame(a, at < 0 ? TestClockNow() : at, &ranges);
    ArenaDelete(a);
    return count == 0;
}

// state.rs stream_commits_a_parse_that_a_newer_chunk_overtook
static void StreamCommitsAParseThatANewerChunkOvertook() {
    App* app = TestAppNew();
    Entity<gpui::TextViewState> state =
        gpui::TextViewState::Markdown(app, StrL("# Answer\n\n"));
    TestRunUntilParked(app);
    gpui::TextViewState* s = state.Get(app);

    // Chunks arriving faster than they parse always push the next chunk
    // before the previous parse lands.
    s->PushStr(StrL("Streaming"), app, nullptr);
    gpui::TextViewParseJob* parsed = gpui::TextViewParseNowForTest(s, app);
    s->PushStr(StrL(" tokens"), app, nullptr);
    gpui::TextViewState::CommitParsedUpdate(parsed);
    utassert(StrEq(s->Source(), StrL("# Answer\n\nStreaming")));

    TestRunUntilParked(app);
    utassert(StrEq(s->Source(), StrL("# Answer\n\nStreaming tokens")));
    TestAppFree(app);
}

// state.rs a_parse_from_before_a_replacement_is_discarded
static void AParseFromBeforeAReplacementIsDiscarded() {
    App* app = TestAppNew();
    Entity<gpui::TextViewState> state =
        gpui::TextViewState::Markdown(app, StrL("old"));
    TestRunUntilParked(app);
    gpui::TextViewState* s = state.Get(app);

    s->PushStr(StrL(" text"), app, nullptr);
    gpui::TextViewParseJob* parsed = gpui::TextViewParseNowForTest(s, app);
    // Large enough to parse in the background, so the replacement is not
    // committed yet when the older parse lands.
    StrBuilder sb;
    for (int i = 0; i < kMaxSyncFullReplaceBytes + 1; i++) {
        sb.AppendChar('x');
    }
    Str replacement = sb.TakeStr();
    s->SetText(replacement, app, nullptr);
    gpui::TextViewState::CommitParsedUpdate(parsed);
    utassert(StrEq(s->Source(), StrL("old")));

    TestRunUntilParked(app);
    utassert(StrEq(s->Source(), replacement));
    StrFree(replacement);
    TestAppFree(app);
}

// state.rs push_str_fades_only_the_appended_text
static void PushStrFadesOnlyTheAppendedText() {
    TswView v = TswFadingState("hello");
    TswPushStr(v, " world");
    TestRunUntilParked(v.app);
    Span want = {5, 11};
    utassert(TswFadesAre(v, TextLeafKey::Block(0), &want, 1));

    double later = TestClockNow() + kTswFadeMs / 1000.0 + 1.0;
    utassert(TswNothingFades(v, later));
    utassert(TswNothingFades(v));
    TswClose(&v);
}

// push_and_parse: push `chunk` and parse it the way the background parser
// would, without running the parser, returning the update it would send.
static gpui::TextViewParseJob* TswPushAndParse(gpui::TextViewState* s, App* app,
                                               Window* win, const char* chunk) {
    s->PushStr(Str(chunk), app, win);
    return gpui::TextViewParseNowForTest(s, app);
}

// state.rs overtaken_parse_preserves_the_remaining_chunks_fade
static void OvertakenParsePreservesTheRemainingChunksFade() {
    TswView v = TswFadingState("hello");
    gpui::TextViewParseJob* parsed =
        TswPushAndParse(v.State(), v.app, v.win, " one");
    v.State()->PushStr(StrL(" two"), v.app, v.win);
    gpui::TextViewState::CommitParsedUpdate(parsed);
    Span first = {5, 9};
    utassert(TswFadesAre(v, TextLeafKey::Block(0), &first, 1));

    TestRunUntilParked(v.app);
    Span both[] = {{5, 9}, {9, 13}};
    utassert(TswFadesAre(v, TextLeafKey::Block(0), both, 2));
    TswClose(&v);
}

// state.rs overtaken_parse_preserves_a_remaining_blocks_fade
static void OvertakenParsePreservesARemainingBlocksFade() {
    TswView v = TswFadingState("hello");
    gpui::TextViewParseJob* parsed =
        TswPushAndParse(v.State(), v.app, v.win, " one");
    v.State()->PushStr(StrL("\n\nsecond"), v.app, v.win);
    gpui::TextViewState::CommitParsedUpdate(parsed);
    Span first = {5, 9};
    utassert(TswFadesAre(v, TextLeafKey::Block(0), &first, 1));

    // A third chunk arrives while the second is still uncommitted.
    v.State()->PushStr(StrL(" third"), v.app, v.win);
    TestRunUntilParked(v.app);
    Span got[16];
    int n = 0;
    // "new paragraph fades"
    utassert(TswFades(v, TextLeafKey::Block(11), got, &n));
    // The ranges, flattened, cover 0..12 in order.
    int at = 0;
    for (int i = 0; i < n; i++) {
        utassert(got[i].start == at);
        at = got[i].end;
    }
    utassert(at == 12);
    TswClose(&v);
}

// state.rs set_text_extending_the_text_fades_like_push_str
static void SetTextExtendingTheTextFadesLikePushStr() {
    TswView v = TswFadingState("hello");
    TswSetText(v, StrL("hello world"));
    TestRunUntilParked(v.app);
    Span want = {5, 11};
    utassert(TswFadesAre(v, TextLeafKey::Block(0), &want, 1));
    TswClose(&v);
}

// state.rs set_text_replacing_the_text_shows_it_at_once
static void SetTextReplacingTheTextShowsItAtOnce() {
    TswView v = TswFadingState("hello");
    TswPushStr(v, " world");
    TestRunUntilParked(v.app);
    Span got[4];
    int n = 0;
    utassert(TswFades(v, TextLeafKey::Block(0), got, &n));

    TswSetText(v, StrL("other"));
    TestRunUntilParked(v.app);
    utassert(!TswFades(v, TextLeafKey::Block(0), got, &n));
    TswClose(&v);
}

// state.rs completed_markup_refades_from_the_divergence
static void CompletedMarkupRefadesFromTheDivergence() {
    // The paragraph renders `text` (trailing space trimmed), then
    // `text **bo` literally.
    TswView v = TswFadingState("text ");
    TswPushStr(v, "**bo");
    TestRunUntilParked(v.app);
    Span first = {4, 9};
    utassert(TswFadesAre(v, TextLeafKey::Block(0), &first, 1));

    // `text **bold**` renders `text bold`: the space keeps its fade, the
    // glyphs from byte 5 on changed and fade again as one run.
    TswPushStr(v, "ld**");
    TestRunUntilParked(v.app);
    Span both[] = {{4, 5}, {5, 9}};
    utassert(TswFadesAre(v, TextLeafKey::Block(0), both, 2));
    TswClose(&v);
}

// state.rs without_stagger_an_update_fades_as_one_chunk
static void WithoutStaggerAnUpdateFadesAsOneChunk() {
    TswView v = TswFadingState("hello");
    TswPushStr(v, " one two three");
    TestRunUntilParked(v.app);
    Span want = {5, 19};
    utassert(TswFadesAre(v, TextLeafKey::Block(0), &want, 1));
    TswClose(&v);
}

// state.rs words_of_one_update_start_one_after_another
static void WordsOfOneUpdateStartOneAfterAnother() {
    const float stagger = 100.f;
    TswView v = TswFadingState("hello");
    v.State()->SetMotion(TextViewMotion{}
                             .WithStreamFade(kTswFadeMs)
                             .WithStreamFadeStagger(stagger)
                             .WithStreamFadeEasing(Easing::Linear()),
                         v.app, v.win);
    TswPushStr(v, " one two three");
    TestRunUntilParked(v.app);

    Arena* a = ArenaNew();
    gpui::StreamFadeRange* ranges = nullptr;
    int n = v.State()->StreamFadeFrame(
        a, TestClockNow() + 3.0 * stagger / 1000.0, &ranges);
    // "words still fading", "paragraph fades"
    utassert(n == 3);
    if (n == 3) {
        const int want[3][2] = {{5, 10}, {10, 14}, {14, 19}};
        for (int i = 0; i < 3; i++) {
            utassert(ranges[i].key == TextLeafKey::Block(0));
            utassert(ranges[i].range.start == want[i][0] &&
                     ranges[i].range.end == want[i][1]);
        }
        // A later word has faded less, so it is still more transparent.
        utassert(ranges[0].fadeOut < ranges[1].fadeOut &&
                 ranges[1].fadeOut < ranges[2].fadeOut);
    }
    ArenaDelete(a);
    TswClose(&v);
}

// state.rs large_update_compresses_stagger_instead_of_fading_as_one_chunk.
static void LargeUpdateCompressesTheStagger() {
    TswView v = TswFadingState("hello");
    v.State()->SetMotion(TextViewMotion{}
                             .WithStreamFade(kTswFadeMs)
                             .WithStreamFadeStagger(4000.f)
                             .WithStreamFadeEasing(Easing::Linear()),
                         v.app, v.win);
    TswPushStr(v, " one two three four");
    TestRunUntilParked(v.app);

    Arena* a = ArenaNew();
    StreamFadeRange* ranges = nullptr;
    double now = TestClockNow();
    double fade = kTswFadeMs / 1000.0;
    int n = v.State()->StreamFadeFrame(a, now + fade - 1, &ranges);
    utassert(n == 4);
    if (n == 4) {
        const int boundaries[] = {5, 10, 14, 20, 24};
        for (int i = 0; i < n; i++) {
            utassert(ranges[i].key == TextLeafKey::Block(0));
            utassert(ranges[i].range.start == boundaries[i] &&
                     ranges[i].range.end == boundaries[i + 1]);
            if (i > 0) utassert(ranges[i - 1].fadeOut < ranges[i].fadeOut);
        }
    }
    utassert(v.State()->StreamFadeFrame(a, now + 2 * fade + 1, &ranges) == 0);
    ArenaDelete(a);
    TswClose(&v);
}

// state.rs a_new_paragraph_fades_as_a_whole
static void ANewParagraphFadesAsAWhole() {
    TswView v = TswFadingState("first");
    TswPushStr(v, "\n\nsecond");
    TestRunUntilParked(v.app);
    Span got[4];
    int n = 0;
    utassert(!TswFades(v, TextLeafKey::Block(0), got, &n));
    Span want = {0, 6};
    utassert(TswFadesAre(v, TextLeafKey::Block(7), &want, 1));
    TswClose(&v);
}

// state.rs code_block_text_fades_by_block
static void CodeBlockTextFadesByBlock() {
    TswView v = TswFadingState("```rs\nlet");
    TswPushStr(v, " x");
    TestRunUntilParked(v.app);
    Span want = {3, 5};
    utassert(TswFadesAre(v, TextLeafKey::Block(0), &want, 1));
    TswClose(&v);
}

// state.rs table_cells_fade_by_ordinal
static void TableCellsFadeByOrdinal() {
    TswView v = TswFadingState("| a | b |\n|---|---|\n| c | d");
    TswPushStr(v, "e |");
    TestRunUntilParked(v.app);
    Span got[4];
    int n = 0;
    utassert(!TswFades(v, TextLeafKey::TableCell(0, 2), got, &n));
    Span want = {1, 2};
    utassert(TswFadesAre(v, TextLeafKey::TableCell(0, 3), &want, 1));
    TswClose(&v);
}

// state.rs zero_duration_records_nothing
static void ZeroDurationRecordsNothing() {
    TswView v = TswOpen("hello", TswContainer::Window);
    TswPushStr(v, " world");
    TestRunUntilParked(v.app);
    utassert(TswNothingFades(v));
    TswClose(&v);
}

// state.rs reduced_motion_drops_the_fade
static void ReducedMotionDropsTheFade() {
    TswView v = TswFadingState("hello");
    TswPushStr(v, " world");
    TestRunUntilParked(v.app);
    // Rust passes `reduce_motion` to frame(); here it is the process-wide
    // setting the frame reads.
    MotionSetReduced(true);
    utassert(TswNothingFades(v));
    MotionSetReduced(false);
    utassert(TswNothingFades(v));
    TswClose(&v);
}

// state.rs a_fade_repaints_on_a_timer_until_nothing_fades. Rust counts the
// state's notifies; each one here draws a frame, so the frames are counted.
static void AFadeRepaintsOnATimerUntilNothingFadesInAWindow() {
    // STREAM_FADE_TICK.
    const double tick = 33;
    TswView v = TswFadingState("hello");
    TswPushStr(v, " world");
    TestRunUntilParked(v.app);
    TestDraw(v.win);
    uint64_t before = v.win->frameSeq;

    TestAdvanceClock(v.app, tick / 2);
    TestRunUntilParked(v.app);
    utassert(v.win->frameSeq == before);

    // Each tick repaints once, and that frame schedules the next tick.
    for (uint64_t ticks = 1; ticks <= 3; ticks++) {
        TestAdvanceClock(v.app, tick);
        TestRunUntilParked(v.app);
        utassert(v.win->frameSeq == before + ticks);
    }

    // Replacing the text drops the fade, so the ticks stop.
    TswSetText(v, StrL("other"));
    TestRunUntilParked(v.app);
    TestAdvanceClock(v.app, tick);
    TestRunUntilParked(v.app);
    uint64_t after = v.win->frameSeq;
    TestAdvanceClock(v.app, tick * 10);
    TestRunUntilParked(v.app);
    utassert(v.win->frameSeq == after);
    utassert(v.State()->fadeTick == 0);
    TswClose(&v);
}

// ─── parsing ──────────────────────────────────────────────────────────────

// state.rs small_full_replace_parses_before_background_executor_runs.
static void SmallFullReplaceParsesBeforeBackgroundExecutorRuns() {
    App* app = TestAppNew();
    const char* markdown = "# ready";
    Entity<gpui::TextViewState> state =
        gpui::TextViewState::Markdown(app, Str(markdown));
    gpui::TextViewState* s = state.Get(app);
    utassert(StrEq(s->Source(), Str(markdown)));
    utassert(s->ParsedBlockCount() == 1);
    TestAppFree(app);
}

// state.rs large_markdown_and_html_full_replacements_wait_for_background_
// executor.
static void LargeMarkdownAndHtmlFullReplacementsWaitForBackgroundExecutor() {
    App* app = TestAppNew();
    StrBuilder markdown;
    for (int i = 0; i < kMaxSyncFullReplaceBytes / 5 + 1; i++) {
        markdown.Append(StrL("# x\n\n"));
    }
    StrBuilder html;
    html.Append(StrL("<p>"));
    for (int i = 0; i < kMaxSyncFullReplaceBytes + 1; i++) {
        html.AppendChar('x');
    }
    html.Append(StrL("</p>"));
    Str md = markdown.TakeStr();
    Str ht = html.TakeStr();
    utassert(len(md) > kMaxSyncFullReplaceBytes);
    utassert(len(ht) > kMaxSyncFullReplaceBytes);

    Entity<gpui::TextViewState> mdState =
        gpui::TextViewState::Markdown(app, md);
    Entity<gpui::TextViewState> htState = gpui::TextViewState::Html(app, ht);
    gpui::TextViewState* m = mdState.Get(app);
    gpui::TextViewState* h = htState.Get(app);
    utassert(m->IsParsing() && h->IsParsing());
    utassert(StrEq(m->text, md) && len(m->Source()) == 0);
    utassert(m->ParsedBlockCount() == 0);
    utassert(StrEq(h->text, ht) && len(h->Source()) == 0);
    utassert(h->ParsedBlockCount() == 0);

    TestRunUntilParked(app);

    utassert(!m->IsParsing() && !h->IsParsing());
    utassert(StrEq(m->Source(), md) && m->ParsedBlockCount() > 0);
    utassert(StrEq(h->Source(), ht) && h->ParsedBlockCount() > 0);
    StrFree(md);
    StrFree(ht);
    TestAppFree(app);
}

static bool ParseFormulaText(const markdown::Node* source,
                             const MarkdownParseContext* context, void*,
                             MarkdownNode* out) {
    if (source->kind != markdown::NodeKind::InlineMath) return false;
    *out = MarkdownNode::New(context->Copy(StrL("formula")))
               .Text(context->Copy(
                   context->Value(source, markdown::NodeStrKind::Value)));
    return true;
}

// state.rs inline_source_ranges_follow_streamed_tail_reparsing
static void InlineSourceRangesFollowStreamedTailReparsing() {
    // "中文 $a$\n\n尾 $x"
    TswView v = TswOpen("\xE4\xB8\xAD\xE6\x96\x87 $a$\n\n\xE5\xB0\xBE $x",
                        TswContainer::Window);
    Arena* ext = ArenaNew();
    MarkdownPlugin plugin;
    plugin.name = StrL("test");
    plugin.parse = &ParseFormulaText;
    plugin.renderInline = &RenderInlineMath;
    MarkdownExtensions extensions;
    extensions.Plugin(ext, plugin);
    v.Root()->extensions = &extensions;
    TswFlush(v);
    TestRunUntilParked(v.app);
    TswPushStr(v, "^2$ \xE5\x90\x8E");
    TestRunUntilParked(v.app);

    const char* source =
        "\xE4\xB8\xAD\xE6\x96\x87 $a$\n\n\xE5\xB0\xBE $x^2$ \xE5\x90\x8E";
    utassert(StrEq(v.State()->Source(), Str(source)));
    Arena* a = ArenaNew();
    Ctx cx = {v.app, v.win, a, {}};
    MdNode* doc =
        MdParseCachedForTest(&cx, a, v.State()->Source(), &extensions);
    const MarkdownNode* objects[4] = {};
    int n = 0;
    for (MdNode* block = doc ? doc->first : nullptr; block;
         block = block->next) {
        utassert(block->kind == MdKind::Paragraph);
        for (MdRun* r = block->runFirst; r; r = r->next) {
            if (r->hasCustom && n < 4) {
                objects[n++] = &r->custom;
            }
        }
    }
    utassert(n == 2);
    const char* markdowns[] = {"$a$", "$x^2$"};
    for (int i = 0; i < n && i < 2; i++) {
        int start = (int)(strstr(source, markdowns[i]) - source);
        int end = start + (int)strlen(markdowns[i]);
        utassert(objects[i]->hasSpan && objects[i]->span.start == start &&
                 objects[i]->span.end == end);
        utassert(StrEq(objects[i]->markdown, Str(markdowns[i])));
    }
    ArenaDelete(a);
    TswClose(&v);
    ArenaDelete(ext);
}

// state.rs async_full_replace_then_push_str_preserves_complete_source. Rust
// replaces with MAX_SYNC_FULL_REPLACE_BYTES + 1 bytes to go through its
// background parse; the same size goes through this tree's only parse.
static void AsyncFullReplaceThenPushStrPreservesCompleteSource() {
    TswView v = TswOpen("old", TswContainer::Window);
    Arena* a = ArenaNew();
    StrBuilder replacement(a);
    for (int i = 0; i < 512 + 1; i++) {
        replacement.AppendChar('x');
    }
    Str big = replacement.TakeStr();
    StrBuilder expected(a);
    expected.Append(big);
    expected.Append(StrL(" tail"));
    Str want = expected.TakeStr();
    v.State()->SetText(big, v.app, v.win);
    v.State()->PushStr(StrL(" tail"), v.app, v.win);
    TswFlush(v);
    TestRunUntilParked(v.app);
    utassert(StrEq(v.State()->text, want));
    utassert(StrEq(v.State()->Source(), want));
    ArenaDelete(a);
    TswClose(&v);
}

// state.rs html_push_str_keeps_earlier_blocks
static void HtmlPushStrKeepsEarlierBlocks() {
    TswView v = TswOpen("<p>first</p>", TswContainer::Window, true);
    TswPushStr(v, "<p>second</p>");
    TestRunUntilParked(v.app);
    utassert(StrEq(v.State()->Source(), StrL("<p>first</p><p>second</p>")));
    Str text = v.State()->RenderedText().AsStr();
    // "lost the first block", "lost the appended block"
    utassert(base::StrContains(text, StrL("first")));
    utassert(base::StrContains(text, StrL("second")));
    TswClose(&v);
}

// state.rs element_text_of_the_same_string_is_not_compared_again. Rust calls
// set_element_text on a state of its own; here the stateless element is what
// hands its string to the keyed state, so the element is rendered with it.
static void ElementTextOfTheSameStringIsNotComparedAgain() {
    static const char kHello[] = "hello";
    TswView v = TswOpen(kHello, TswContainer::Element);
    uint64_t parsed = v.State() ? v.State()->revision : 0;
    utassert(parsed > 0);

    // The same allocation again, and equal bytes in another allocation,
    // both leave the parsed text alone.
    TswFlush(v);
    utassert(v.State()->revision == parsed);
    char equal[] = "hello";
    v.Root()->source = Str(equal);
    TswFlush(v);
    utassert(v.State()->revision == parsed);

    // Once the state's text moved on, the element's string is set again.
    v.State()->PushStr(StrL(" world"), v.app, v.win);
    TswFlush(v);
    utassert(StrEq(v.State()->text, StrL("hello")));
    TswClose(&v);
}

// state.rs set_text_then_push_str_appends_to_replaced_content
static void SetTextThenPushStrAppendsToReplacedContent() {
    TswView v = TswOpen("old", TswContainer::Window);
    v.State()->SetText(Str{}, v.app, v.win);
    v.State()->PushStr(StrL("new"), v.app, v.win);
    v.State()->PushStr(StrL(" text"), v.app, v.win);
    TswFlush(v);
    TestRunUntilParked(v.app);
    utassert(StrEq(v.State()->text, StrL("new text")));
    utassert(StrEq(v.State()->Source(), StrL("new text")));

    TswSetText(v, Str{});
    TestRunUntilParked(v.app);
    utassert(len(v.State()->text) == 0);
    utassert(len(v.State()->Source()) == 0);
    TswClose(&v);
}

static bool TswSelectedTextIs(const TswView& v, const char* want) {
    char buf[256];
    int n = v.State()->SelectedText(v.win, buf, (int)sizeof(buf));
    if (n < 0 || n >= (int)sizeof(buf)) {
        return false;
    }
    Str got = StrTrimAscii(Str(buf, n));
    return StrEq(got, Str(want));
}

// state.rs set_text_extending_after_a_parse_error_parses_it_again: not
// ported — a parse here cannot fail, so there is no parsed_error to parse
// again after (port-status.md "A TextView's parser plugins are the view's").

// state.rs select_all_returns_rendered_text
static Str Trimmed(char* buf, int n);

static void RichTextTouchHandlesUseShapedCarets() {
    TswView v = TswOpen("**quick** select value", TswContainer::Window);
    const TextHit* hit = HitContaining(v.win, "quick");
    utassert(hit);
    if (hit) {
        Bounds caret = TextHitCaretBounds(&v.win->paint, *hit, 2, false);
        Point at = {caret.x, caret.CenterY()};
        PlatformInput press = InputLongPress(TouchPhase::Started, at, at);
        WindowDispatchInput(v.win, &press);
        PlatformInput release = InputLongPress(TouchPhase::Ended, at, at);
        WindowDispatchInput(v.win, &release);

        auto draw = [&]() {
            Bounds damage;
            scene::FrameBegin(&v.win->paint);
            TestDraw(v.win);
            scene::FrameEnd(&v.win->paint, &damage);
            return scene::Stats(&v.win->paint).prims;
        };
        int withHandles = draw();
        TouchSelectionSnapshot snapshot;
        bool hasTouch = WindowSelectionTouchSnapshot(v.win, &snapshot);
        utassert(hasTouch);
        hit = HitContaining(v.win, "quick");
        if (hasTouch && hit) {
            Bounds start = TextHitCaretBounds(&v.win->paint, *hit, 0, false);
            utassert(snapshot.IsEdgeVisible(SelectionEdge::Start));
            utassert(snapshot.IsEdgeVisible(SelectionEdge::End));
            utassertnear(snapshot.Edge(SelectionEdge::Start).y, start.y);
            utassertnear(snapshot.Edge(SelectionEdge::Start).h, start.h);
        }
        if (v.win->sel) {
            v.win->sel->touchActive = false;
            utassert(withHandles == draw() + 4);
        }
    }
    TswClose(&v);
}

static El* RenderSummaryPanel(Ctx* cx, void*) {
    return Div(cx->a)
        ->Bg(Rgba{10, 20, 30, 255})
        ->Pad(20)
        ->Child(Div(cx->a)->H(30)->Child(TextEl(cx->a, StrL("Summary"))));
}

// block_surface.rs: the marker is not text, a select-all copies the source,
// and a source copy of the surface quotes under the marker.
static void ARegisteredMarkerDrawsItsBlockquoteInAPanel() {
    const char* document =
        "before text\n\n> [!summary]\n> inside one\n>\n> inside two\n\n"
        "after text";
    TswView v = TswOpen(document, TswContainer::Window);
    Arena* ext = ArenaNew();
    MarkdownExtensions extensions;
    extensions.BlockSurface(ext, StrL("summary"), &RenderSummaryPanel);
    v.Root()->extensions = &extensions;
    TswFlush(v);
    utassert(StrEq(v.State()->RenderedText().AsStr(),
                   StrL("before text\ninside one\ninside two\nafter text\n")));
    v.State()->SetSelectionFormat(gpui::SelectionFormat::Source, v.app, v.win);
    v.State()->SelectAll(v.win, v.app);
    TswFlush(v);
    utassert(TswSelectedTextIs(v, document));

    const char* quoted = "> [!summary]\n> first *em*\n>\n> mid\n>\n> last";
    TswSetText(v, Str(quoted));
    TswFlush(v);
    TestDraw(v.win);
    const TextHit* mid = HitContaining(v.win, "mid");
    utassert(mid != nullptr);
    if (mid) {
        Point start = {mid->bounds.x + 0.1f,
                       mid->bounds.y + mid->bounds.h * 0.5f};
        Point end = {mid->bounds.x + mid->bounds.w - 0.1f,
                     mid->bounds.y + mid->bounds.h * 0.5f};
        TestSimulateMouseDown(v.win, start);
        TestSimulateMouseMove(v.win, end, true);
        TestDraw(v.win);
        char buf[512];
        int n = v.State()->SelectedText(v.win, buf, (int)sizeof(buf));
        Str selected = Trimmed(buf, n);
        utassert(StrEq(selected, StrL("> [!summary]\n> mid")));
    }
    // Between blocks the copy keeps the quoted blank line.
    const TextHit* first = HitContaining(v.win, "first");
    const TextHit* last = HitContaining(v.win, "last");
    utassert(first && last);
    if (first && last) {
        Point start = {first->bounds.x + 0.1f, first->bounds.CenterY()};
        Point end = {last->bounds.x + last->bounds.w - 0.1f, last->bounds
                                                                 .CenterY()};
        TestSimulateMouseDown(v.win, start);
        TestSimulateMouseMove(v.win, end, true);
        TestDraw(v.win);
        char buf[512];
        int n = v.State()->SelectedText(v.win, buf, (int)sizeof(buf));
        utassert(StrEq(Trimmed(buf, n), Str(quoted)));
    }
    TswClose(&v);
    ArenaDelete(ext);
}

static void SelectAllReturnsRenderedText() {
    TswView v = TswOpen("**quick** value", TswContainer::Window);
    v.State()->SelectAll(v.win, v.app);
    TswFlush(v);
    utassert(v.State()->HasSelection(v.win));
    utassert(TswSelectedTextIs(v, "quick value"));

    v.State()->ClearSelection(v.win, v.app);
    TswFlush(v);
    utassert(!v.State()->HasSelection(v.win));
    char buf[16];
    utassert(v.State()->SelectedText(v.win, buf, (int)sizeof(buf)) == 0);
    TswClose(&v);
}

// state.rs select_all_in_source_format_returns_source
static void SelectAllInSourceFormatReturnsSource() {
    const char* markdown = "**quick** value";
    TswView v = TswOpen(markdown, TswContainer::Window);
    v.State()->SelectAll(v.win, v.app);
    TswFlush(v);
    // The default (plain) mode strips the markup.
    utassert(TswSelectedTextIs(v, "quick value"));

    v.State()->SetSelectionFormat(gpui::SelectionFormat::Source, v.app, v.win);
    TswFlush(v);
    // Source mode yields the whole source verbatim.
    utassert(TswSelectedTextIs(v, markdown));
    utassert(WindowSelectionCopy(v.win));
    utassert(StrEq(TestReadFromClipboard(GetTempArena()), Str(markdown)));
    TswClose(&v);
}

static void SelectAllClipboardUsesTheCommittedDocument() {
    if (!TestMarkdownIsFull()) return;
    Arena* arena = ArenaNew();
    StrBuilder source(arena);
    source
        .Append(StrL("[ref]: https://example.com/\n\n**quick** value\n\n<!--"));
    for (int i = 0; i < 68 * 1024; i++) source.AppendChar('x');
    source.Append(StrL("-->\n"));
    Str markdown = source.TakeStr();
    TswView v = TswOpen(markdown.s, TswContainer::Window);
    TestRunUntilParked(v.app);
    TestDraw(v.win);
    v.State()->SelectAll(v.win, v.app);

    utassert(WindowSelectionCopy(v.win));
    utassert(StrEq(TestReadFromClipboard(arena), StrL("quick value\n")));
    for (SelectionFormat format :
         {SelectionFormat::Source, SelectionFormat::SourceAcrossStyles}) {
        v.State()->SetSelectionFormat(format, v.app, v.win);
        utassert(WindowSelectionCopy(v.win));
        utassert(StrEq(TestReadFromClipboard(arena), markdown));
    }
    v.State()->SetText(StrL("replacement"), v.app);
    utassert(!WindowSelectionCopy(v.win));
    utassert(StrEq(TestReadFromClipboard(arena), markdown));
    TswClose(&v);

    const char* definitions = "[ref]: https://example.com/\n";
    v = TswOpen(definitions, TswContainer::Window);
    v.State()->SetSelectionFormat(SelectionFormat::Source, v.app, v.win);
    v.State()->SelectAll(v.win, v.app);
    utassert(WindowSelectionCopy(v.win));
    utassert(StrEq(TestReadFromClipboard(arena), Str(definitions)));
    TswClose(&v);
    ArenaDelete(arena);
}

static void PartialSourceCopyKeepsLargeEnclosedBlocks() {
    if (!TestMarkdownIsFull()) return;
    Arena* arena = ArenaNew();
    StrBuilder source(arena);
    source.Append(StrL("abc\n\n<!--"));
    for (int i = 0; i < 68 * 1024; i++) source.AppendChar('x');
    source.Append(StrL("-->\n\ndef"));
    Str markdown = source.TakeStr();
    TswView v = TswOpen(markdown.s, TswContainer::Window);
    v.State()->SetSelectionFormat(SelectionFormat::Source, v.app, v.win);
    TswFlush(v);
    TestDraw(v.win);
    const TextHit* first = HitContaining(v.win, "abc");
    const TextHit* last = HitContaining(v.win, "def");
    utassert(first && last);
    if (first && last) {
        WindowSelection* selection = WindowSelectionOf(v.win);
        selection->anchor = first->docOff + 1;
        selection->cursor = last->docOff + 2;
        selection->scope = first->scope;
        TextSelectionBegin(&selection->gesture, true);
        TextSelectionEnd(&selection->gesture);
        char bounded[32];
        int n =
            TextSelection::SelectedText(v.win, v.app, bounded, dimofi(bounded));
        utassert(n == dimofi(bounded) - 1 && bounded[n] == 0);
        utassert(WindowSelectionCopy(v.win));
        utassert(StrEq(TestReadFromClipboard(arena),
                       Str(markdown.s + 1, len(markdown) - 2)));
    }
    TswClose(&v);
    ArenaDelete(arena);
}

struct TextViewCopyFormats {
    static El* Render(TextViewCopyFormats*, Ctx* cx) {
        return Div(cx->a)
            ->FlexCol()
            ->Child(TextView::New(cx, StrL("**alpha**"))
                        ->Selectable()
                        ->SelFormat(SelectionFormat::Source)
                        ->IntoEl())
            ->Child(TextView::NewHtml(cx, StrL("<strong>beta</strong>"))
                        ->Selectable()
                        ->SelFormat(SelectionFormat::Source)
                        ->IntoEl());
    }
};

static void PartialCopyUsesTheSelectedTextViewFormat() {
    App* app = TestAppNew();
    auto view = EntityNew<TextViewCopyFormats>(app);
    Window* win = TestWindowOpen(app, view);
    TestDraw(win);
    const TextHit* markdown = HitContaining(win, "alpha");
    const TextHit* html = HitContaining(win, "beta");
    utassert(markdown && html);
    if (markdown && html) {
        WindowSelection* selection = WindowSelectionOf(win);
        auto select = [&](const TextHit& hit) {
            selection->anchor = hit.docOff + 1;
            selection->cursor = hit.docOff + 3;
            selection->scope = hit.scope;
            TextSelectionBegin(&selection->gesture, true);
            TextSelectionEnd(&selection->gesture);
        };
        char bounded[64];
        select(*markdown);
        int n = WindowSelectionText(win, bounded, dimofi(bounded));
        utassert(StrEq(Str(bounded, n), StrL("**lp**")));
        utassert(WindowSelectionCopy(win));
        utassert(StrEq(TestReadFromClipboard(GetTempArena()), StrL("**lp**")));
        n = WindowSelectionTextAs(win, bounded, dimofi(bounded),
                                  SelectionFormat::Plain);
        utassert(StrEq(Str(bounded, n), StrL("lp")));

        WindowSelectionSetFormat(win, SelectionFormat::Source);
        select(*html);
        utassert(WindowSelectionFormat(win) == SelectionFormat::Plain);
        utassert(WindowSelectionCopy(win));
        utassert(StrEq(TestReadFromClipboard(GetTempArena()), StrL("et")));
    }
    TestAppFree(app);
}

static void PartialSourceSelectionSurvivesInlineObjectReflow() {
    if (!TestMarkdownIsFull()) return;
    TswView v = TswOpen(
        "prefix alpha beta ![preview](missing.png) "
        "gamma delta epsilon zeta",
        TswContainer::Window);
    v.State()->SetSelectionFormat(SelectionFormat::Source, v.app, v.win);
    TestDraw(v.win);
    const TextHit* beta = HitContaining(v.win, "beta");
    const TextHit* epsilon = HitContaining(v.win, "epsilon");
    utassert(beta && epsilon);
    if (beta && epsilon) {
        WindowSelection* selection = WindowSelectionOf(v.win);
        int start = beta->docOff + StrFind(beta->text, "beta") + 1;
        int end = epsilon->docOff + StrFind(epsilon->text, "epsilon") + 3;
        // Keep the backward drag direction across both successive resizes.
        selection->anchor = end;
        selection->cursor = start;
        selection->scope = beta->scope;
        selection->hasWindowPoints = true;
        selection->anchorPoint = {epsilon->bounds.CenterX(), epsilon->bounds
                                                                 .CenterY()};
        selection
            ->cursorPoint = {beta->bounds.CenterX(), beta->bounds.CenterY()};
        Point wideAnchor = selection->anchorPoint;
        TextSelectionBegin(&selection->gesture, true);
        TextSelectionEnd(&selection->gesture);
        Span before;
        utassert(v.State()->SelectedSourceRange(v.win, &before));
        char expected[256];
        int expectedSize =
            v.State()->SelectedText(v.win, expected, dimofi(expected));
        utassert(expectedSize > 0);

        v.win->paint.viewW = 112;
        TestDraw(v.win);
        Span narrow;
        utassert(v.State()->SelectedSourceRange(v.win, &narrow));
        utassert(narrow.start == before.start && narrow.end == before.end);
        utassert(selection->anchor != end || selection->cursor != start);
        utassert(selection->anchor > selection->cursor);
        utassert(selection->anchorPoint.y > wideAnchor.y);
        utassert(WindowSelectionCopy(v.win));
        utassert(StrEq(TestReadFromClipboard(GetTempArena()),
                       Str(expected, expectedSize)));

        v.win->paint.viewW = 800;
        TestDraw(v.win);
        utassert(selection->anchor == end && selection->cursor == start);

        v.State()
            ->SetText(StrL("other document with different content"), v.app);
        TestDraw(v.win);
        utassert(!v.State()->HasSelection(v.win));
    }
    TswClose(&v);
}

struct VirtualTextSelectionView {
    Entity<TextViewState> document;
    int top = 8;
    static constexpr float kRowHeight = 48;

    static El* Row(void* user, Ctx* cx, int index) {
        auto* self = (VirtualTextSelectionView*)user;
        if (index == 8)
            return TextView::New(cx, self->document)
                ->SelFormat(SelectionFormat::Source)
                ->IntoEl();
        return TextEl(cx->a, StrL("An unrelated selectable row"))->Selectable();
    }

    static El* Render(VirtualTextSelectionView* self, Ctx* cx) {
        VirtualListOpts options;
        options.count = 20;
        options.rowH = kRowHeight;
        options.viewH = 96;
        options.scrollY = self->top * kRowHeight;
        options.row = &Row;
        options.user = self;
        return gpui::VirtualList::New(cx, StrL("rows"), options);
    }
};

struct TextViewWrapWidthHost {
    Entity<TextViewState> date;
    Entity<TextViewState> notes;
    float width = 640;
    bool virtualized = false;
    float rowSize = 110;
    float measuredWidth = -1;
    uint8_t needsMeasure = 1;

    static El* Row(void* data, Ctx* cx, int) {
        auto* self = (TextViewWrapWidthHost*)data;
        auto item = [&](float width, Entity<TextViewState> state) {
            return Div(cx->a)
                ->W(width)
                ->Shrink0()
                ->FlexRow()
                ->Child(TextEl(cx->a, StrL("Label"))->W(80)->Shrink0())
                ->Child(Div(cx->a)->Flex1()->MinW(0)->Child(
                    TextView::New(cx, state)->Selectable()->IntoEl()));
        };
        return Div(cx->a)
            ->W(kFill)
            ->FlexRow()
            ->Child(item(self->width / 3.f, self->date))
            ->Child(item(self->width * (2.f / 3.f), self->notes));
    }

    static El* Render(TextViewWrapWidthHost* self, Ctx* cx) {
        El* root = Div(cx->a)->W(self->width)->H(200);
        if (!self->virtualized)
            return root->Child(Div(cx->a)->H(110)->Child(Row(self, cx, 0)));
        VirtualListOpts options;
        options.count = 1;
        options.rowH = 110;
        options.viewH = 110;
        options.sizes = &self->rowSize;
        options.needsMeasure = &self->needsMeasure;
        options.measureAllWidth = &self->measuredWidth;
        options.user = self;
        options.row = &Row;
        return root
            ->Child(gpui::VirtualList::New(cx, StrL("width-probe"), options));
    }
};

// text/inline.rs uniform_list_tests. Measure the virtual row before laying
// it out to paint, then inspect the geometry the two painted text runs use.
static void TextViewsWrapAtTheirOwnWidths() {
    for (bool virtualized : {false, true}) {
        App* app = TestAppNew();
        auto entity = EntityNew<TextViewWrapWidthHost>(app);
        auto* host = entity.Get(app);
        host->date = TextViewState::Markdown(app, StrL("12/04/2026"));
        host->notes = TextViewState::Markdown(app, StrL("Hello World"));
        host->virtualized = virtualized;
        Window* win = TestWindowOpen(app, entity, 850, 220);
        for (float width : {640.f, 640.f, 640.f, 800.f, 800.f, 520.f, 640.f}) {
            host->width = width;
            win->paint.dpi = width == 520.f ? 144.f : 96.f;
            TestDraw(win);
            int painted = 0;
            for (const TextHit& hit : win->paint.texts) {
                if (hit.owner != host->date.id && hit.owner != host->notes.id)
                    continue;
                painted++;
                Point start = TextHitCaretPoint(&win->paint, hit, 0, false);
                Point end =
                    TextHitCaretPoint(&win->paint, hit, len(hit.text), true);
                Size natural;
                TextLayout* layout =
                    TextLayoutNew(&win->paint, hit.text, hit.font, 0, false,
                                  hit.weight, hit.lineH, &natural, hit.align);
                utassert(layout);
                if (layout && natural.w <= hit.bounds.w + .01f)
                    utassertnear(end.y, start.y);
                TextLayoutRelease(layout);

                float wrapWidth = hit.maxW > 0 ? hit.maxW : hit.bounds.w;
                layout = TextLayoutNew(&win->paint, hit.text, hit.font,
                                       wrapWidth, hit.wrap, hit.weight,
                                       hit.lineH, nullptr, hit.align);
                float x = 0, y = 0, h = 0;
                bool measured = layout && TextLayoutPointAt(
                                              layout, hit.text, hit.wrap,
                                              len(hit.text), &x, &y, &h, true);
                utassert(measured);
                if (measured) {
                    utassertnear(end.x - hit.bounds.x, x);
                    utassertnear(end.y - hit.bounds.y, y + h * .5f);
                }
                TextLayoutRelease(layout);
            }
            utassert(painted == 2);
        }
        TestAppFree(app);
    }
}

struct VirtualTextBlockView {
    Entity<TextViewState> document;
    int tailBuilds = 0;

    static El* CodeActions(Ctx*, void* user, Str code, Str) {
        auto* view = (VirtualTextBlockView*)user;
        if (base::StrContains(code, StrL("tail"))) view->tailBuilds++;
        return nullptr;
    }

    static El* Render(VirtualTextBlockView* self, Ctx* cx) {
        return TextView::New(cx, self->document)
            ->Scrollable()
            ->Selectable(false)
            ->CodeBlockActions(&CodeActions, self)
            ->IntoEl();
    }
};

static void ScrollableTextMeasuresAllBlocksAndBuildsOnlyTheViewport() {
    App* app = TestAppNew();
    auto root = EntityNew<VirtualTextBlockView>(app);
    auto* view = root.Get(app);
    StrBuilder markdown;
    for (int i = 0; i < 48; i++) markdown.Append(StrL("A paragraph.\n\n"));
    markdown.Append(StrL("~~~\ntail\n~~~"));
    view->document =
        TextViewState::Markdown(app, Str(markdown.els, len(markdown)));
    Window* win = TestWindowOpen(app, root, 320, 100, 1);
    TestDraw(win);
    utassert(view->tailBuilds == 1);
    float content = 0;
    for (const ScrollRect& scroll : win->paint.scrolls)
        content = std::max(content, scroll.contentH);
    utassert(content > 1000);

    TestDraw(win);
    utassert(view->tailBuilds == 1);

    view->document.Get(app)->scrollY = content;
    TestDraw(win);
    utassert(view->tailBuilds == 2);
    utassertnear(view->document.Get(app)->scrollY, content - 100);
    TestAppFree(app);
}

struct InsetTextView {
    Entity<TextViewState> document;
    float maxW = 0;
    float line = 0;

    static El* Render(InsetTextView* self, Ctx* cx) {
        return TextView::New(cx, self->document)
            ->Scrollable()
            ->Selectable()
            ->ContentInset(Edges::New(30, 20, 40, 50), self->maxW)
            ->BodyLineHeight(self->line)
            ->IntoEl();
    }
};

static El* FindTextEl(El* e, const char* text);

struct DecimalListView {
    bool decimal = false;
    El* list = nullptr;

    static El* Render(DecimalListView* self, Ctx* cx) {
        self->list =
            TextView::New(cx, StrL("1. outer\n   1. inner\n   2. more"))
                ->Selectable()
                ->DecimalLists(self->decimal)
                ->IntoEl();
        return self->list;
    }
};

static void DecimalListsNumberNestedItems() {
    App* app = TestAppNew();
    auto root = EntityNew<DecimalListView>(app);
    Window* win = TestWindowOpen(app, root, 400, 200, 1);
    TestDraw(win);
    auto* view = root.Get(app);
    utassert(FindTextEl(view->list, "B."));
    view->decimal = true;
    TestDraw(win);
    utassert(!FindTextEl(view->list, "B."));
    utassert(FindTextEl(view->list, "2."));
    TestAppFree(app);
}

static void RevealRangeAtPlacesTheLine() {
    App* app = TestAppNew();
    auto root = EntityNew<InsetTextView>(app);
    auto* view = root.Get(app);
    StrBuilder markdown;
    for (int i = 0; i < 60; i++)
        markdown.Append(i == 30 ? StrL("# target\n\n") : StrL("Words.\n\n"));
    view->document =
        TextViewState::Markdown(app, Str(markdown.els, len(markdown)));
    Window* win = TestWindowOpen(app, root, 400, 200, 1);
    TestDraw(win);
    TextViewState* state = view->document.Get(app);
    int at = StrFind(state->RenderedText().text, "target");
    utassert(at > 0);
    Span target = {at, at + 6};
    auto drawnAt = [&](float want) {
        for (int i = 0; i < 8; i++) TestDraw(win);
        const TextHit* hit = HitContaining(win, "target");
        utassert(hit != nullptr);
        utassert(!state->reveal.pending);
        // the text box may start a little above its line's glyphs
        if (hit) utassert(fabsf(hit->bounds.y - want) < 8);
    };
    // from above and from below, to the top and a third down
    utassert(state->RevealRangeAt(target, 0, true, app, win).IsOk());
    drawnAt(0);
    utassert(state->RevealRangeAt(target, 1.f / 3, true, app, win).IsOk());
    drawnAt(200.f / 3);
    float was = state->scrollY;
    // in view already: only `always` moves it
    utassert(state->RevealRangeAt(target, 0, false, app, win).IsOk());
    drawnAt(200.f / 3);
    utassertnear(state->scrollY, was);
    state->scrollY = 1e6f;
    TestDraw(win);
    utassert(state->RevealRangeAt(target, 1.f / 3, false, app, win).IsOk());
    drawnAt(200.f / 3);
    // the last line cannot go to the top
    int end = len(state->RenderedText().text) - 1;
    utassert(state->RevealRangeAt(Span{end, end}, 0, true, app, win).IsOk());
    for (int i = 0; i < 8; i++) TestDraw(win);
    utassert(!state->reveal.pending);
    TestAppFree(app);
}

static void ContentInsetKeepsTheScrollBoxFullWidth() {
    App* app = TestAppNew();
    auto root = EntityNew<InsetTextView>(app);
    auto* view = root.Get(app);
    StrBuilder markdown;
    markdown.Append(StrL("first\n\n"));
    for (int i = 0; i < 40; i++) markdown.Append(StrL("A paragraph.\n\n"));
    markdown.Append(StrL("last"));
    view->document =
        TextViewState::Markdown(app, Str(markdown.els, len(markdown)));
    Window* win = TestWindowOpen(app, root, 400, 100, 1);
    TestDraw(win);
    const TextHit* first = HitContaining(win, "first");
    utassert(first != nullptr);
    if (first) {
        utassertnear(first->bounds.x, 30);
        utassert(first->bounds.y >= 40 && first->bounds.y < 60);
    }
    float content = 0;
    for (const ScrollRect& scroll : win->paint.scrolls)
        content = std::max(content, scroll.contentH);
    view->document.Get(app)->scrollY = content;
    TestDraw(win);
    const TextHit* last = HitContaining(win, "last");
    utassert(last != nullptr);
    if (last) {
        float gap = 100 - last->bounds.Bottom();
        utassert(gap >= 49.5f && gap < 70);
    }

    // a narrower page wraps its text and is taller
    view->maxW = 60;
    view->document.Get(app)->scrollY = 0;
    TestDraw(win);
    float narrow = 0;
    for (const ScrollRect& scroll : win->paint.scrolls)
        narrow = std::max(narrow, scroll.contentH);
    utassert(narrow > content + 100);

    // looser lines are taller, also in blocks measured before
    view->maxW = 0;
    view->line = 3;
    TestDraw(win);
    float loose = 0;
    for (const ScrollRect& scroll : win->paint.scrolls)
        loose = std::max(loose, scroll.contentH);
    utassert(loose > content + 500);
    TestAppFree(app);
}

// state.rs a_scrollable_view_scrolls_to_a_line_inside_a_long_paragraph,
// using a multi-line code block to exercise the precise line scroll.
static void VirtualTextRevealsALineWithoutRebuildingOtherBlocks() {
    App* app = TestAppNew();
    auto root = EntityNew<VirtualTextBlockView>(app);
    auto* view = root.Get(app);
    StrBuilder markdown;
    for (int i = 0; i < 25; i++) markdown.Append(StrL("A paragraph.\n\n"));
    markdown.Append(StrL("~~~\nfirst\nreveal this line\n"));
    for (int i = 0; i < 25; i++) markdown.Append(StrL("code below\n"));
    markdown.Append(StrL("~~~\n\n"));
    for (int i = 0; i < 25; i++) markdown.Append(StrL("More paragraphs.\n\n"));
    markdown.Append(StrL("~~~\ntail\n~~~"));
    view->document =
        TextViewState::Markdown(app, Str(markdown.els, len(markdown)));
    Window* win = TestWindowOpen(app, root, 320, 100, 1);
    TestDraw(win);
    utassert(view->tailBuilds == 1);

    auto* state = view->document.Get(app);
    Str needle = StrL("reveal this line");
    int start = StrFind(state->RenderedText().text, needle);
    utassert(start >= 0);
    utassert(state->RevealRange({start, start + len(needle)}, app, win).IsOk());
    for (int frame = 0; frame < 4 && state->reveal.pending; frame++)
        TestDraw(win);
    utassert(!state->reveal.pending);
    utassert(state->scrollY > 300);
    utassert(view->tailBuilds == 1);
    if (TestMarkdownIsFull()) {
        utassert(!state->reveal.block);
        Bounds line = state->reveal.line;
        utassert(line.h > 0 && line.y >= -0.5f && line.Bottom() <= 100.5f);
    }
    TestAppFree(app);
}

static void AJumpPastTheRowOfASelectedDocumentClearsIt() {
    if (!TestMarkdownIsFull()) return;
    App* app = TestAppNew();
    auto root = EntityNew<VirtualTextSelectionView>(app);
    auto* view = root.Get(app);
    view->document = TextViewState::Markdown(app, StrL("**alpha**"));
    Window* win = TestWindowOpen(app, root, 360, 160, 1);
    TestDraw(win);
    const TextHit* hit = HitContaining(win, "alpha");
    utassert(hit);
    if (hit) {
        WindowSelection* selection = WindowSelectionOf(win);
        selection->anchor = hit->docOff + 1;
        selection->cursor = hit->docOff + 4;
        selection->scope = hit->scope;
        TextSelectionBegin(&selection->gesture, true);
        TextSelectionEnd(&selection->gesture);
        utassert(WindowSelectionCopy(win));
        utassert(StrEq(TestReadFromClipboard(GetTempArena()), StrL("**lph**")));

        // Nothing drawn before is left to tell where the row went.
        view->top = 15;
        TestDraw(win);
        TestDraw(win);
        utassert(!HitContaining(win, "alpha"));
        auto* document = view->document.Get(app);
        Span range;
        utassert(!TextSelection::HasSelection(win, app));
        utassert(!WindowSelectionCopy(win));
        utassert(!document->SelectedSourceRange(win, &range));

        view->top = 7;
        TestDraw(win);
        utassert(HitContaining(win, "alpha"));
        utassert(!TextSelection::HasSelection(win, app));
    }
    TestAppFree(app);
}

static void ShapedTextCopiesAcrossMarkdownStyleBoundaries() {
    TswView v = TswOpen("Some words pre**fix**", TswContainer::Window);
    v.State()
        ->SetSelectionFormat(SelectionFormat::SourceAcrossStyles, v.app, v.win);
    TswFlush(v);
    TestDraw(v.win);
    const TextHit* hit = HitContaining(v.win, "Some words prefix");
    utassert(hit && hit->map && hit->map->spanCount == 2);
    if (hit) {
        char output[64];
        int pre = hit->docOff + 11;
        int fix = pre + 3;
        int end = fix + 3;
        auto copy = [&](int lo, int hi, SelectionFormat format) {
            int count = CopyTextHitsIn(&v.win->paint, lo, hi, hit->scope,
                                       output, (int)sizeof(output), format);
            return Str(output, count);
        };
        utassert(StrEq(copy(pre, end, SelectionFormat::Plain), "prefix"));
        utassert(StrEq(copy(pre, end, SelectionFormat::SourceAcrossStyles),
                       "pre**fix**"));
        utassert(
            StrEq(copy(fix, end, SelectionFormat::SourceAcrossStyles), "fix"));
        utassert(StrEq(copy(fix, fix + 2, SelectionFormat::Source), "**fi**"));
    }
    TswClose(&v);
}

static void WrappedLinksUseSharedTextGeometry() {
    TswView v = TswOpen(
        "start [the linked words span several rows in this example]"
        "(https://example.test) end",
        TswContainer::Narrow);
    v.Root()->listenForLinks = true;
    TestDraw(v.win);
    const TextHit* shaped = HitContaining(v.win, "start the linked words");
    utassert(shaped && StrEq(shaped->text,
                             "start the linked words span several rows in "
                             "this example end"));
    int regions = 0;
    Point last = {};
    for (const HitRect& hit : v.win->paint.hits) {
        if (hit.cursor == CursorKind::Pointer && hit.listener.IsValid()) {
            regions++;
            last = {hit.bounds.CenterX(), hit.bounds.CenterY()};
        }
    }
    utassert(regions > 1);
    if (regions) TestSimulateClick(v.win, last);
    utassert(v.Root()->linkClicks == 1);
    TswClose(&v);
}

static void InlineObjectsShareRowsWithShapedProse() {
    TswView v = TswOpen(
        "**Several words before** ![icon](assets/icons/heart.svg)"
        " [and several after](https://example.test)",
        TswContainer::Window);
    v.Root()->listenForLinks = true;
    TestDraw(v.win);
    const TextHit* before = HitContaining(v.win, "Several words before");
    const TextHit* after = HitContaining(v.win, "and several after");
    utassert(before && after);
    if (before && after) {
        utassertnear(before->bounds.y, after->bounds.y);
        utassert(after->bounds.x > before->bounds.Right());
        char output[64];
        int copied =
            CopyTextHitsIn(&v.win->paint, before->docOff + 8,
                           before->docOff + 20, before->scope, output,
                           (int)sizeof(output), SelectionFormat::Source);
        utassert(StrEq(Str(output, copied), "**words before**"));
        Point inside = {after->bounds.CenterX(), after->bounds.CenterY()};
        TestSimulateClick(v.win, inside);
        utassert(v.Root()->linkClicks == 1);
    }
    TswClose(&v);
}

static void MixedObjectProseSharesFontsLinksAndSourceRanges() {
    TswView v = TswOpen(
        "[linked](https://example.test) **heavier** *slanted* plain "
        "![icon](assets/icons/heart.svg)",
        TswContainer::Window);
    v.Root()->listenForLinks = true;
    TestDraw(v.win);
    const TextHit* hit = HitContaining(v.win, "linked heavier slanted plain");
    utassert(hit && hit->highlightedElement);
    if (hit && hit->highlightedElement) {
        const auto* element = hit->highlightedElement;
        TextFontRanges fonts = element->lifecycle->fontRanges;
        utassert(fonts.count == 2);
        if (fonts.count == 2) {
            utassert(fonts.ranges[0].lo == 7 && fonts.ranges[0].hi == 14 &&
                     fonts.ranges[0].weight == kFontWeightBold);
            utassert(fonts.ranges[1].lo == 15 && fonts.ranges[1].hi == 22 &&
                     fonts.ranges[1].style == HighlightFontStyle::Italic);
        }
        char output[96];
        int copied = CopyTextHitsIn(
            &v.win->paint, hit->docOff, hit->docOff + 28, hit->scope, output,
            (int)sizeof(output), SelectionFormat::SourceAcrossStyles);
        utassert(StrEq(
            Str(output, copied),
            "[linked](https://example.test) **heavier** *slanted* plain"));
        Bounds linked;
        Bounds plain;
        utassert(ElTextRangeRects(&v.win->paint, element, 1, 2, &linked, 1) ==
                 1);
        utassert(ElTextRangeRects(&v.win->paint, element, 24, 25, &plain, 1) ==
                 1);
        TestSimulateClick(v.win, {linked.CenterX(), linked.CenterY()});
        TestSimulateClick(v.win, {plain.CenterX(), plain.CenterY()});
        utassert(v.Root()->linkClicks == 1);
    }
    TswClose(&v);
}

static void InlineObjectsKeepBidiRunsTogether() {
    Str phrase = StrL("abc אבג דהו xyz");
    TswView v = TswOpen("**abc אבג דהו xyz** ![icon](assets/icons/heart.svg)",
                        TswContainer::Window);
    TestDraw(v.win);
    const TextHit* hit = HitContaining(v.win, phrase.s);
    utassert(hit != nullptr);
    if (hit) {
        if (GPUI_PAINT_CLUSTER_WIDTHS) {
            const El* el = hit->highlightedElement;
            const auto* fragment = el && el->lifecycle
                                       ? el->lifecycle->inlineTextFragment
                                       : nullptr;
            const auto* advance = fragment ? fragment->advances : nullptr;
            utassert(advance && advance->positions);
            if (advance && advance->positions) {
                PaintCtx& paint = v.win->paint;
                auto previousFonts = paint.textFontRanges;
                paint.textFontRanges = advance->fonts;
                Size native;
                TextLayout* layout = TextLayoutNew(
                    &paint, advance->text, hit->font, 0.f, false,
                    ElTextWeight(el), el->style.lineHeight, &native);
                paint.textFontRanges = previousFonts;
                utassert(layout &&
                         fabsf(advance->positions[len(advance->text)] -
                               native.w) <= 1.f);
                TextLayoutRelease(layout);
            }
        }
        char output[64];
        int count = CopyTextHitsIn(
            &v.win->paint, hit->docOff, hit->docOff + len(phrase), hit->scope,
            output, (int)sizeof(output), SelectionFormat::Plain);
        utassert(StrEq(Str(output, count), phrase));
    }
    TswClose(&v);
}

#if GPUI_OS_LINUX
static void InlineObjectAdvancesCanUseHostRangeGeometry() {
    TswView v = TswOpen("text", TswContainer::Window);
    // Latin followed by Hebrew alef + patah and bet. In visual order the
    // bet is left of the alef, but their advances belong to source order.
    constexpr Str text = StrL("abc \xd7\x90\xd6\xb7\xd7\x91 xyz");
    TextLayout* layout =
        TextLayoutNew(&v.win->paint, text, 18.f, 0, false, 0, 0, nullptr);
    utassert(layout);
    if (layout) {
        float widths[32] = {};
        utassert(TextLayoutRangeClusterWidths(layout, text, widths));
        Bounds alef = {}, bet = {};
        utassert(TextLayoutRangeRects(layout, text, 4, 8, &alef, 1) == 1);
        utassert(TextLayoutRangeRects(layout, text, 8, 10, &bet, 1) == 1);
        utassert(alef.w > 0 && bet.w > 0 && bet.x < alef.x);
        utassertnear(widths[4], alef.w);
        utassertnear(widths[6], 0.f);
        utassertnear(widths[8], bet.w);
        utassert(widths[3] > 0 && widths[10] > 0);
        float total = 0.f;
        for (int i = 0; i < len(text); i++) total += widths[i];
        utassert(fabsf(total - TextLayoutSize(layout).w) <= 1.f);
        TextLayoutRelease(layout);
    }
    TswClose(&v);
}
#endif

static void InlineObjectsWrapProseAtUnicodeBreaks() {
    constexpr Str prose = StrL(
        "漢字漢字漢字漢字漢字漢字漢字漢字"
        "漢字漢字漢字漢字漢字漢字漢字漢字");
    TswView v = TswOpen(fmt("**%s** ![icon](assets/icons/heart.svg)", prose).s,
                        TswContainer::Narrow);
    float firstY = -1.f;
    bool wraps = false;
    int rendered = 0;
    int start = 0;
    int end = 0;
    int scope = 0;
    for (const TextHit& hit : v.win->paint.texts) {
        if (rendered == len(prose)) break;
        if (!len(hit.text)) continue;
        if (!rendered) {
            start = hit.docOff;
            scope = hit.scope;
        }
        int count = std::min(len(hit.text), len(prose) - rendered);
        utassert(StrEq(Str(hit.text.s, count), Str(prose.s + rendered, count)));
        end = hit.docOff + count;
        rendered += count;
        if (firstY < 0) firstY = hit.bounds.y;
        if (hit.bounds.y > firstY) wraps = true;
    }
    utassert(rendered == len(prose) && wraps);
    char copy[128];
    int copied = CopyTextHitsIn(&v.win->paint, start, end, scope, copy,
                                (int)sizeof(copy), SelectionFormat::Plain);
    utassert(StrEq(Str(copy, copied), prose));
    TswClose(&v);
}

static void MixedObjectStrikesStayInsideTheSharedProse() {
    if (!TestMarkdownIsFull()) return;
    TswView v =
        TswOpen("**keep** ~~remove~~ end ![icon](assets/icons/heart.svg)",
                TswContainer::Window);
    const TextHit* hit = HitContaining(v.win, "keep remove end");
    utassert(hit && hit->highlightedElement);
    if (hit && hit->highlightedElement) {
        const auto* element = hit->highlightedElement;
        utassert(!element->style.strike && element->lifecycle
                                                   ->strikeCount == 1);
        if (element->lifecycle->strikeCount == 1) {
            const TextSpan& span = element->lifecycle->strikes[0];
            utassert(span.lo == 5 && span.hi == 11);
        }
        char output[64];
        int count = CopyTextHitsIn(&v.win->paint, hit->docOff,
                                   hit->docOff + len(StrL("keep remove end")),
                                   hit->scope, output, (int)sizeof(output),
                                   SelectionFormat::SourceAcrossStyles);
        utassert(StrEq(Str(output, count), "**keep** ~~remove~~ end"));
    }
    TswClose(&v);
}

static void MixedObjectMarkFollowsItsGlyphRange() {
    TswView v = TswOpen(
        "<p><strong>keep</strong> <mark>paint</mark> tail "
        "<img src='assets/icons/heart.svg'></p>",
        TswContainer::Window, true);
    const TextHit* hit = HitContaining(v.win, "keep paint tail");
    utassert(hit && hit->highlightedElement);
    if (hit && hit->highlightedElement) {
        const auto* element = hit->highlightedElement;
        utassert(!element->style.hasBg);
        int marks = 0;
        for (int i = 0; i < element->nSpans; i++) {
            const auto& span = element->spans[i];
            if (!span.bg.a) continue;
            marks++;
            utassert(span.lo == 5 && span.hi == 10 &&
                     RgbaEq(span.bg, Rgb(0xfe, 0xf0, 0x8a)));
        }
        utassert(marks == 1);
    }
    TswClose(&v);
}

static void RevealingProseBesideAnInlineObjectKeepsTheShapedRun() {
    const char* markdown =
        "**Several words before** ![icon](assets/icons/heart.svg) after";
    TswView v = TswOpen(markdown, TswContainer::Window);
    const TextHit* baseline = HitContaining(v.win, "Several words before");
    utassert(baseline);
    Bounds before = baseline ? baseline->bounds : Bounds{};
    int start = StrFind(Str(markdown), StrL("words"));
    utassert(v.State()->RevealRange({start, start + 5}, v.app, v.win).IsOk());
    utassert(v.State()->reveal.pending);
    TestDraw(v.win);
    const TextHit* hit = HitContaining(v.win, "Several words before");
    utassert(hit);
    if (hit) {
        utassertnear(hit->bounds.w, before.w);
        utassertnear(hit->bounds.y, before.y);
        const Bounds line = v.State()->reveal.line;
        utassert(line.w > 0 && line.x > hit->bounds.x &&
                 line.Right() <= hit->bounds.Right());
    }
    utassert(!v.State()->reveal.pending);
    TswClose(&v);
}

struct TswMention {
    const char* label = nullptr;
};

// TestInlinePlugin("test").parse_with(|node| Text => mention(label)).
static bool ParseMention(const markdown::Node* source,
                         const MarkdownParseContext* context, void* data,
                         MarkdownNode* out) {
    if (source->kind != markdown::NodeKind::Text) return false;
    const TswMention* mention = (const TswMention*)data;
    *out = MarkdownNode::New(context->Copy(StrL("mention")))
               .Text(context->Copy(Str(mention->label)));
    return true;
}

struct ParserScheduleProbe {
    bool ran = false;
    bool ranInBackground = false;
};

static bool ProbeParserSchedule(const markdown::Node*,
                                const MarkdownParseContext*, void* data,
                                MarkdownNode*) {
    auto* probe = (ParserScheduleProbe*)data;
    probe->ran = true;
    if (!ExecOnMainThread()) probe->ranInBackground = true;
    return false;
}

static void ParserPluginsKeepTheirConfigurationAcrossAsyncUpdates() {
    App* app = TestAppNew();
    auto state = gpui::TextViewState::Markdown(app, StrL("first"));
    ParserScheduleProbe probe;
    Arena* frame = ArenaNew();
    MarkdownPlugin plugin;
    plugin.name = StrDup(frame, StrL("schedule"));
    plugin.parse = &ProbeParserSchedule;
    plugin.renderInline = &RenderInlineMath;
    plugin.data = &probe;
    MarkdownExtensions extensions;
    extensions.Plugin(frame, plugin);
    Ctx cx = {app, nullptr, frame, {}};
    gpui::TextView::New(&cx, state)
        ->MarkdownExtensionsSet(extensions)
        ->IntoEl();
    ArenaDelete(frame);
    TestRunUntilParked(app);

    probe = {}; // Count only the queued append, not the initial parse.
    auto* managed = state.Get(app);
    managed->PushStr(StrL(" tail"), app);
    utassert(managed->parseFlight != nullptr);
    utassert(StrEq(managed->Source(), StrL("first")));
    TestRunUntilParked(app);
    utassert(probe.ran);
    // wasm queues background jobs on the main thread; hosted targets use a
    // pool.
    utassert(probe.ranInBackground == ExecHasThreads());
    utassert(StrEq(managed->Source(), StrL("first tail")));

    probe = {};
    StrBuilder large;
    for (int i = 0; i <= kMaxSyncFullReplaceBytes; i++) large.AppendChar('x');
    managed->SetText(Str(large.els, len(large)), app);
    utassert(managed->parseFlight != nullptr);
    TestRunUntilParked(app);
    utassert(probe.ran);
    // wasm queues background jobs on the main thread; hosted targets use a
    // pool.
    utassert(probe.ranInBackground == ExecHasThreads());
    utassert(StrEq(managed->Source(), Str(large.els, len(large))));
    TestAppFree(app);
}

static void SelectAllFollowsAnAppendedParse() {
    TswView v = TswOpen("**quick**", TswContainer::Window);
    v.State()->SelectAll(v.win, v.app);
    v.State()->PushStr(StrL(" value"), v.app, v.win);
    TestRunUntilParked(v.app);
    TswFlush(v);
    utassert(TswSelectedTextIs(v, "quick value"));
    Span range;
    utassert(v.State()->SelectedSourceRange(v.win, &range));
    utassert(range.start == 0 && range.end == 15);
    v.State()->SetSelectionFormat(gpui::SelectionFormat::Source, v.app, v.win);
    utassert(TswSelectedTextIs(v, "**quick** value"));
    utassert(WindowSelectionCopy(v.win));
    utassert(
        StrEq(TestReadFromClipboard(GetTempArena()), StrL("**quick** value")));
    TswClose(&v);
}

// state.rs parser_revision_reparses_same_name_inline_configuration
static void ParserRevisionReparsesSameNameInlineConfiguration() {
    TswView v = TswOpen("@member", TswContainer::Window);
    TswMention mentions[2] = {{"Alice"}, {"Bob"}};
    Arena* ext = ArenaNew();
    MarkdownExtensions extensions[2];
    for (int i = 0; i < 2; i++) {
        MarkdownPlugin plugin;
        plugin.name = StrL("test");
        plugin.parse = &ParseMention;
        plugin.renderInline = &RenderInlineMath;
        plugin.data = &mentions[i];
        extensions[i].ParserRevision((uint64_t)(i + 1)).Plugin(ext, plugin);
        v.Root()->extensions = &extensions[i];
        TswFlush(v);
        TestRunUntilParked(v.app);

        Arena* a = ArenaNew();
        Ctx cx = {v.app, v.win, a, {}};
        MdNode* doc =
            MdParseCachedForTest(&cx, a, v.State()->Source(), &extensions[i]);
        MdNode* paragraph = doc ? doc->first : nullptr;
        utassert(paragraph && paragraph->kind == MdKind::Paragraph);
        MdRun* first = paragraph ? paragraph->runFirst : nullptr;
        utassert(first && first->hasCustom &&
                 StrEq(first->custom.text, Str(mentions[i].label)));
        ArenaDelete(a);
    }
    TswClose(&v);
    ArenaDelete(ext);
}

// block_parser(|node| Paragraph [Text "$symbol"] => ticker(symbol)).
static bool ParseTicker(const markdown::Node* source,
                        const MarkdownParseContext* context, void*,
                        MarkdownNode* out) {
    if (source->kind != markdown::NodeKind::Paragraph) return false;
    if (markdown::NodeChildCount(context->arena, source) != 1) return false;
    const markdown::Node* text = markdown::NodeChild(context->arena, source, 0);
    if (!text || text->kind != markdown::NodeKind::Text) {
        return false;
    }
    Str value = context->Value(text, markdown::NodeStrKind::Value);
    if (len(value) == 0 || value.s[0] != '$') return false;
    Str symbol = context->Copy(Str(value.s + 1, len(value) - 1));
    Str* data = (Str*)Alloc(context->arena, (int)sizeof(Str));
    if (!data) return false;
    *data = symbol;
    *out = MarkdownNode::New(context->Copy(StrL("ticker")), data)
               .Text(context->Copy(value))
               .Markdown(context->Copy(context->NodeSource(source)));
    return true;
}

static bool ParseSourceHitMention(const markdown::Node* source,
                                  const MarkdownParseContext* context, void*,
                                  MarkdownNode* out) {
    if (source->kind != markdown::NodeKind::Link) return false;
    const Str prefix = StrL("mention:");
    Str url = context->Value(source, markdown::NodeStrKind::Url);
    if (!StrStartsWith(url, prefix)) return false;
    *out = MarkdownNode::New(StrL("mention"))
               .Text(context->Copy(fmt(
                   "@%s", Str(url.s + len(prefix), len(url) - len(prefix)))));
    return true;
}

static El* RenderSourceHitTicker(Ctx* cx, const MarkdownNode*, void*) {
    return Div(cx->a)->W(120)->H(40);
}

static void SetupSourceHitView(const TswView& view, float width,
                               const MarkdownExtensions* extensions = nullptr) {
    view.Root()->width = width;
    view.Root()->extensions = extensions;
    view.State()->SetHitTestable(true, view.app, view.win);
    TswFlush(view);
}

static Span FindSourceHitSpan(const char* markdown, const char* text) {
    const char* start = strstr(markdown, text);
    int index = start ? (int)(start - markdown) : -1;
    utassert(index >= 0);
    return {index, index + (int)strlen(text)};
}

static bool SourceHitAt(const TswView& view, Point point, int offset,
                        CaretAffinity affinity, const Span* atom = nullptr) {
    SourceHit hit;
    Span range;
    return view.State()->SourceOffsetForPoint(view.win, point, &hit) &&
           hit.Offset() == offset && hit.Affinity() == affinity &&
           (atom ? hit.Atom(&range) && range.start == atom->start &&
                       range.end == atom->end
                 : !hit.Atom(&range));
}

// hit_test.rs a_hit_is_on_the_side_of_the_caret_it_is_nearest.
static void SourceHitKeepsItsCaretSide() {
    const char* markdown = "hello **world**\n\nnext";
    TswView view = TswOpen(markdown, TswContainer::Window);
    SetupSourceHitView(view, 400);
    Span world = FindSourceHitSpan(markdown, "world");
    Bounds start = {}, end = {}, next = {}, closing = {};
    auto* state = view.State();
    utassert(state->BoundsForSourceOffset(view.win, world.start,
                                          CaretAffinity::Downstream, &start));
    utassert(SourceHitAt(view, {start.x + 1, start.CenterY()}, world.start,
                         CaretAffinity::Downstream));
    utassert(SourceHitAt(view, {390, start.CenterY()}, world.end,
                         CaretAffinity::Upstream));
    utassert(state->BoundsForSourceOffset(view.win, world.end,
                                          CaretAffinity::Upstream, &end));
    utassert(state->BoundsForSourceOffset(view.win, world.end + 1,
                                          CaretAffinity::Upstream, &closing));
    utassert(closing.x == end.x && closing.y == end.y);
    int nextOffset = FindSourceHitSpan(markdown, "next").start;
    utassert(state->BoundsForSourceOffset(view.win, nextOffset,
                                          CaretAffinity::Downstream, &next));
    utassert(state->BoundsForSourceOffset(view.win, world.end + 1,
                                          CaretAffinity::Downstream, &closing));
    utassert(closing.x == next.x && closing.y == next.y);
    SourceHit hit;
    utassert(
        !state->SourceOffsetForPoint(view.win, {410, start.CenterY()}, &hit));
    TswClose(&view);
}

// hit_test.rs a_hit_where_a_caret_showed_lands_on_it.
static void SourceCaretsRoundTripAcrossMarkdownBlocks() {
    const char* markdown =
        "# A **bold** title\n\n"
        "hello **world**, a [link](https://example.com) and `code` with "
        "\\*escapes\\* "
        "&amp; entities, then enough words to wrap onto another row or two.\n\n"
        "- one\n- two [@ann](mention:ann) too\n\n"
        "| a | b |\n|---|---|\n| c | d |\n\n"
        "```rust\nlet x = 1;\nlet y = 2;\n```\n\n"
        "$TSLA\n\na ![alt](image.png) b\n";
    Arena* arena = ArenaNew();
    MarkdownPlugin plugin;
    plugin.name = StrL("mention");
    plugin.parse = &ParseSourceHitMention;
    plugin.renderInline = &RenderInlineMath;
    MarkdownExtensions extensions;
    extensions.Plugin(arena, plugin)
        .BlockParser(arena, &ParseTicker)
        .BlockRenderer(arena, StrL("ticker"), &RenderSourceHitTicker);
    TswView view = TswOpen(markdown, TswContainer::Window);
    SetupSourceHitView(view, 240, &extensions);
    auto* state = view.State();
    int carets = 0;
    int length = (int)strlen(markdown);
    for (int offset = 0; offset <= length; ++offset) {
        for (auto affinity :
             {CaretAffinity::Downstream, CaretAffinity::Upstream}) {
            Bounds shown = {};
            if (!state->BoundsForSourceOffset(view.win, offset, affinity,
                                              &shown))
                continue;
            ++carets;
            SourceHit hit;
            if (!state->SourceOffsetForPoint(
                    view.win, {shown.x, shown.CenterY()}, &hit)) {
                utassert(false);
                continue;
            }
            Bounds again = {};
            utassert(state->BoundsForSourceOffset(view.win, hit.Offset(),
                                                  hit.Affinity(), &again));
            utassert(fabsf(again.x - shown.x) < 0.05f &&
                     again.y < shown.Bottom() && shown.y < again.Bottom());
        }
    }
    utassert(carets > length);
    TswClose(&view);
    ArenaDelete(arena);
}

// hit_test.rs a_soft_wrap_has_a_caret_on_each_row.
static void SourceCaretKeepsBothSoftWrapPositions() {
    const char* markdown = "alpha beta gamma delta epsilon zeta eta theta";
    TswView view = TswOpen(markdown, TswContainer::Window);
    SetupSourceHitView(view, 120);
    const auto* state = view.State();
    int wrap = -1;
    Bounds upper = {}, lower = {};
    for (int i = 1; i < (int)strlen(markdown); ++i) {
        if (state->BoundsForSourceOffset(view.win, i, CaretAffinity::Upstream,
                                         &upper) &&
            state->BoundsForSourceOffset(view.win, i, CaretAffinity::Downstream,
                                         &lower) &&
            upper.y < lower.y) {
            wrap = i;
            break;
        }
    }
    utassert(wrap >= 0 && upper.x > lower.x);
    utassert(SourceHitAt(view, {upper.x, upper.CenterY()}, wrap,
                         CaretAffinity::Upstream));
    utassert(SourceHitAt(view, {lower.x, lower.CenterY()}, wrap,
                         CaretAffinity::Downstream));
    TswClose(&view);
}

// hit_test.rs objects_drawn_whole_are_hit_whole.
static void SourceHitKeepsImagesAndCustomObjectsWhole() {
    const char* markdown =
        "hi [@ann](mention:ann) and ![alt](a.png) there\n\n"
        "![alt](b.png)\n\n$TSLA\n";
    Arena* arena = ArenaNew();
    MarkdownPlugin plugin;
    plugin.name = StrL("mention");
    plugin.parse = &ParseSourceHitMention;
    plugin.renderInline = &RenderInlineMath;
    MarkdownExtensions extensions;
    extensions.Plugin(arena, plugin)
        .BlockParser(arena, &ParseTicker)
        .BlockRenderer(arena, StrL("ticker"), &RenderSourceHitTicker);
    TswView view = TswOpen(markdown, TswContainer::Window);
    SetupSourceHitView(view, 400, &extensions);
    constexpr const char* atoms[] = {"[@ann](mention:ann)", "![alt](a.png)",
                                     "![alt](b.png)", "$TSLA"};
    for (bool selectable : {true, false}) {
        view.Root()->selectable = selectable;
        TswFlush(view);
        for (const char* text : atoms) {
            Span atom = FindSourceHitSpan(markdown, text);
            Bounds start = {}, end = {};
            utassert(view.State()->BoundsForSourceOffset(
                view.win, atom.start, CaretAffinity::Downstream, &start));
            utassert(view.State()->BoundsForSourceOffset(
                view.win, atom.end, CaretAffinity::Upstream, &end));
            utassert(start.x < end.x);
            utassert(SourceHitAt(view, {start.x + 1, start.CenterY()},
                                 atom.start, CaretAffinity::Downstream, &atom));
            utassert(SourceHitAt(view, {end.x - 1, end.CenterY()}, atom.end,
                                 CaretAffinity::Upstream, &atom));
        }
    }
    TswClose(&view);
    ArenaDelete(arena);
}

// hit_test.rs only_a_painted_hit_testable_view_answers.
static void SourceHitRequiresCurrentOptedInPaint() {
    const char* markdown = "hello world ![alt](a.png)";
    TswView view = TswOpen(markdown, TswContainer::Window);
    auto* state = view.State();
    Bounds caret = {};
    utassert(!state->BoundsForSourceOffset(view.win, 3,
                                           CaretAffinity::Downstream, &caret));
    SetupSourceHitView(view, 400);
    utassert(state->BoundsForSourceOffset(view.win, 3,
                                          CaretAffinity::Downstream, &caret));
    Point at = {caret.x, caret.CenterY()};
    utassert(SourceHitAt(view, at, 3, CaretAffinity::Downstream));
    state->SelectAll(view.win, view.app);
    state->SetHitTestable(false, view.app, view.win);
    utassert(state->HasSelection(view.win));
    state->SetHitTestable(true, view.app, view.win);
    state->ClearSelection(view.win, view.app);
    Span image = FindSourceHitSpan(markdown, "![alt](a.png)");
    utassert(state->BoundsForSourceOffset(view.win, image.start,
                                          CaretAffinity::Downstream, &caret));
    Point imageAt = {caret.x + 1, caret.y + 1};
    utassert(SourceHitAt(view, imageAt, image.start, CaretAffinity::Downstream,
                         &image));
    view.Root()->selectable = false;
    TswFlush(view);
    utassert(SourceHitAt(view, at, 3, CaretAffinity::Downstream));
    for (const auto& hit : view.win->paint.texts)
        utassert(hit.owner != state->self);
    state->SetText(StrL("élan words"), view.app, view.win);
    SourceHit hit;
    utassert(!state->SourceOffsetForPoint(view.win, at, &hit));
    utassert(!state->SourceOffsetForPoint(view.win, imageAt, &hit));
    TswFlush(view);
    utassert(!state->BoundsForSourceOffset(view.win, 1,
                                           CaretAffinity::Downstream, &caret));
    utassert(state->BoundsForSourceOffset(view.win, 3,
                                          CaretAffinity::Downstream, &caret));
    at = {caret.x, caret.CenterY()};
    utassert(SourceHitAt(view, at, 3, CaretAffinity::Downstream));
    view.Root()->shown = false;
    TswFlush(view);
    utassert(!state->SourceOffsetForPoint(view.win, at, &hit));
    TswClose(&view);
}

// state.rs set_markdown_extensions_reparses_existing_text
static void SetMarkdownExtensionsReparsesExistingText() {
    TswView v = TswOpen("$TSLA.US", TswContainer::Window);
    Arena* ext = ArenaNew();
    MarkdownExtensions extensions;
    extensions.BlockParser(ext, &ParseTicker);
    v.Root()->extensions = &extensions;
    TswFlush(v);
    TestRunUntilParked(v.app);

    Arena* a = ArenaNew();
    Ctx cx = {v.app, v.win, a, {}};
    MdNode* doc =
        MdParseCachedForTest(&cx, a, v.State()->Source(), &extensions);
    MdNode* node = doc ? doc->first : nullptr;
    // "expected custom markdown node"
    utassert(node && node->kind == MdKind::Custom);
    if (node && node->kind == MdKind::Custom) {
        utassert(StrEq(node->custom.name, StrL("ticker")));
        const Str* symbol = (const Str*)node->custom.data;
        utassert(symbol && StrEq(*symbol, StrL("TSLA.US")));
    }
    ArenaDelete(a);
    TswClose(&v);
    ArenaDelete(ext);
}

// ─── range_for_source ─────────────────────────────────────────────────────
//
// range_highlight.rs's RenderedText::range_for_source tests. Rust builds a
// RenderedText over a parsed document; the index is the same thing here.

struct RfsDoc {
    Arena* a = nullptr;
    MdNode* doc = nullptr;
    gpui::RenderedIndex* index = nullptr;
    Str markdown = {};

    Str Text() const { return gpui::RenderedIndexText(index); }
    bool Range(int start, int end, Span* out) const {
        return gpui::RenderedIndexRangeForSource(index, Span{start, end}, out);
    }
    // Whether [start, end) of the source converts to [ws, we) of the text.
    bool RangeIs(int start, int end, int ws, int we) const {
        Span got;
        return Range(start, end, &got) && got.start == ws && got.end == we;
    }
    bool None(int start, int end) const {
        Span got;
        return !Range(start, end, &got);
    }
};

static RfsDoc RfsParse(const char* markdown, bool html = false) {
    RfsDoc d;
    d.a = ArenaNew();
    d.markdown = Str(markdown);
    d.doc = html ? HtmlParse(d.a, d.markdown) : MdParse(d.a, d.markdown);
    d.index = gpui::RenderedIndexNew(d.doc, d.markdown);
    return d;
}

static void RfsFree(RfsDoc* d) {
    gpui::RenderedIndexFree(d->index);
    ArenaDelete(d->a);
    *d = RfsDoc{};
}

// `nth`: the range of `markdown` holding the nth (zero-based) occurrence of
// `needle`.
static Span RfsNth(const char* markdown, const char* needle, int nth) {
    size_t n = strlen(needle);
    const char* at = markdown;
    for (;;) {
        const char* found = strstr(at, needle);
        if (!found) {
            utassert(false);
            return Span{0, 0};
        }
        if (nth-- == 0) {
            int start = (int)(found - markdown);
            return Span{start, start + (int)n};
        }
        at = found + n;
    }
}

// `converted`: whether [start, end) of `markdown` renders `want`, or nothing
// when `want` is null.
static bool RfsConverted(const char* markdown, Span source, const char* want) {
    RfsDoc d = RfsParse(markdown);
    Span range;
    bool found = d.Range(source.start, source.end, &range);
    bool ok = want ? found && StrEq(Str(d.Text().s + range.start,
                                        range.end - range.start),
                                    Str(want))
                   : !found;
    RfsFree(&d);
    return ok;
}

// `converted_needle`: the same for the first occurrence of `needle`.
static bool RfsNeedle(const char* markdown, const char* needle,
                      const char* want) {
    return RfsConverted(markdown, RfsNth(markdown, needle, 0), want);
}

// source_rendering_nothing_converts_to_none.
static void SourceRenderingNothingConvertsToNone() {
    const char* table = "| a | b |\n|---|---|\n| c | d |";
    const char* cases[][2] = {
        {"# Title", "# "},
        {"hello **world**", "**"},
        {"a ~~b~~ c", "~~"},
        {"- item", "- "},
        {"1. item", "1. "},
        {"- [x] done", "[x] "},
        {"> quote", "> "},
        {"```rust\nlet x\n```", "```rust\n"},
        {"```rust\nlet x\n```", "\n```"},
        {table, "|---|---|"},
        {table, " | "},
        {"see [docs](https://example.com) now", "(https://example.com)"},
        {"a ![alt](image.png) b", "![alt](image.png)"},
        {"a\n\n---\n\nb", "---"},
        {"para\n\n[ref]: https://example.com", "[ref]: https://example.com"},
    };
    for (const auto& c : cases) {
        utassert(RfsNeedle(c[0], c[1], nullptr));
    }
}

// delimiters_in_a_range_add_nothing.
static void DelimitersInARangeAddNothing() {
    const char* markdown = "hello **world** and `code`";
    utassert(RfsConverted(markdown, Span{0, (int)strlen(markdown)},
                          "hello world and code"));
    utassert(RfsNeedle(markdown, "**world**", "world"));
    utassert(RfsNeedle(markdown, "o **wor", "o wor"));
    utassert(RfsNeedle(markdown, "`code`", "code"));
    utassert(RfsNeedle("# **Title**", "# **Title**", "Title"));
    utassert(RfsNeedle("see [the docs](https://x.y) now",
                       "[the docs](https://x.y)", "the docs"));
}

// repeated_text_converts_to_the_occurrence_addressed.
static void RepeatedTextConvertsToTheOccurrenceAddressed() {
    const char* markdown = "foo **foo** foo";
    RfsDoc d = RfsParse(markdown);
    utassert(StrEq(d.Text(), StrL("foo foo foo\n")));
    const int want[3][2] = {{0, 3}, {4, 7}, {8, 11}};
    for (int i = 0; i < 3; i++) {
        Span source = RfsNth(markdown, "foo", i);
        utassert(d.RangeIs(source.start, source.end, want[i][0], want[i][1]));
    }
    RfsFree(&d);
}

// fenced_code_backslashes_convert_individually.
static void FencedCodeBackslashesConvertIndividually() {
    RfsDoc d = RfsParse("```\na\\\\b\n```");
    utassert(d.RangeIs(5, 6, 1, 2));
    utassert(d.RangeIs(6, 7, 2, 3));
    utassert(d.RangeIs(5, 7, 1, 3));
    RfsFree(&d);
}

// literal_code_escapes_convert_individually.
static void LiteralCodeEscapesConvertIndividually() {
    struct Case {
        const char* markdown;
        int first;
        int second;
        int renderedStart;
    };
    const Case cases[] = {
        {"`a\\\\b`", 2, 3, 1},
        {"`a\\*b`", 2, 3, 1},
        {"    one\n    a\\\\b", 13, 14, 5},
        {"- ```\n  a\\\\b\n  ```", 9, 10, 1},
        {"> ```\n> a\\\\b\n> ```", 9, 10, 1},
        {"```\na\\*b\n```", 5, 6, 1},
        {"```\na\\\\b\r\n```", 5, 6, 1},
        {"```\na\\\\\nb\n```", 5, 6, 1},
    };
    for (const Case& c : cases) {
        RfsDoc d = RfsParse(c.markdown);
        utassert(d.RangeIs(c.first, c.first + 1, c.renderedStart,
                           c.renderedStart + 1));
        utassert(d.RangeIs(c.second, c.second + 1, c.renderedStart + 1,
                           c.renderedStart + 2));
        RfsFree(&d);
    }
    RfsDoc escape = RfsParse("a\\*b");
    utassert(escape.RangeIs(1, 2, 1, 2));
    utassert(escape.RangeIs(2, 3, 1, 2));
    RfsFree(&escape);
    RfsDoc lines = RfsParse("```\na\\\\\nb\n```");
    utassert(lines.RangeIs(7, 8, 3, 4));
    utassert(lines.RangeIs(8, 9, 4, 5));
    RfsFree(&lines);
}

// a_character_converts_when_any_of_its_source_is_in_the_range.
static void ACharacterConvertsWhenAnyOfItsSourceIsInTheRange() {
    // `&amp;` renders `&`: its name alone still renders that `&`.
    utassert(RfsNeedle("a &amp; b", "amp", "&"));
    utassert(RfsNeedle("a &amp; b", "&amp;", "&"));
    utassert(RfsNeedle("&#65;&#x42;", "&#x42;", "B"));
    // `\*` renders `*`, from either of its characters.
    utassert(RfsNeedle("a \\* b", "\\", "*"));
    utassert(RfsNeedle("a \\* b", "*", "*"));
    // Text after an escape that starts a text node still converts
    // character for character.
    utassert(RfsNeedle("\\*abc", "b", "b"));
    utassert(RfsNeedle("**\\*abc**", "*a", "*a"));
    // A soft line break renders a space from the newline.
    utassert(RfsNeedle("soft\nbreak", "\n", " "));
    utassert(RfsNeedle("soft\r\nbreak", "\r\n", " "));
    utassert(RfsNeedle("soft\r\nbreak", "\n", " "));
}

// a_decoded_entity_converts_only_as_a_whole: `&acE;` decodes to U+223E
// U+0333, whose two characters take as many bytes as the entity's source,
// but not character for character.
static void ADecodedEntityConvertsOnlyAsAWhole() {
    const char* markdown = "a &acE; b";
    const char* decoded = "\xE2\x88\xBE\xCC\xB3";
    RfsDoc d = RfsParse(markdown);
    utassert(StrEq(d.Text(), StrL("a \xE2\x88\xBE\xCC\xB3 b\n")));
    RfsFree(&d);
    utassert(RfsNeedle(markdown, "a", "a"));
    utassert(RfsNeedle(markdown, "b", "b"));
    utassert(RfsNeedle(markdown, "cE", decoded));
    utassert(RfsNeedle(markdown, "&acE;", decoded));
    utassert(RfsNeedle(markdown, "a &a", "a \xE2\x88\xBE\xCC\xB3"));
}

// multibyte_text_converts_on_character_boundaries: "中文 **粗体** 🎉 é".
static void MultibyteTextConvertsOnCharacterBoundaries() {
    const char* markdown =
        "\xE4\xB8\xAD\xE6\x96\x87 **\xE7\xB2\x97\xE4\xBD\x93** "
        "\xF0\x9F\x8E\x89 \xC3\xA9";
    utassert(RfsNeedle(markdown, "\xE7\xB2\x97", "\xE7\xB2\x97"));
    utassert(RfsNeedle(markdown, "\xE6\x96\x87 **\xE7\xB2\x97",
                       "\xE6\x96\x87 \xE7\xB2\x97"));
    utassert(RfsNeedle(markdown, "\xF0\x9F\x8E\x89", "\xF0\x9F\x8E\x89"));
    utassert(RfsNeedle(markdown, "\xC3\xA9", "\xC3\xA9"));
    // A range splitting a character is not a range of the source.
    Span split = RfsNth(markdown, "\xE7\xB2\x97", 0);
    utassert(
        RfsConverted(markdown, Span{split.start, split.start + 1}, nullptr));
    utassert(RfsConverted(markdown, Span{split.start + 1, split.end}, nullptr));
}

// ranges_that_are_not_ranges_of_the_source_convert_to_none.
static void RangesThatAreNotRangesOfTheSourceConvertToNone() {
    RfsDoc d = RfsParse("hello world");
    utassert(d.None(3, 3));
    utassert(d.None(5, 3));
    utassert(d.None(0, 12));
    utassert(d.None(20, 30));
    utassert(d.RangeIs(0, 11, 0, 11));
    RfsFree(&d);

    RfsDoc empty = RfsParse("");
    utassert(len(gpui::RenderedIndexSource(empty.index)) == 0);
    utassert(empty.None(0, 0));
    RfsFree(&empty);
}

// a_range_across_blocks_holds_the_separators_between_them.
static void ARangeAcrossBlocksHoldsTheSeparatorsBetweenThem() {
    // "ab\ncd\nef\n"
    utassert(RfsNeedle("ab\n\ncd\n\n# ef", "b\n\ncd\n\n# e", "b\ncd\ne"));

    const char* table = "| a | b |\n|---|---|\n| c | d |";
    utassert(RfsNeedle(table, "b |\n|---|---|\n| c", "b\nc"));
    utassert(RfsNeedle(table, "c | d", "c d"));

    utassert(RfsNeedle("- one\n- two\n  - three", "ne\n- two\n  - th",
                       "ne\ntwo\nth"));
}

// code_blocks_convert_their_body.
static void CodeBlocksConvertTheirBody() {
    const char* fenced = "```rust\nlet x = 1;\nlet y = 2;\n```";
    utassert(RfsNeedle(fenced, "x = 1;\nlet y", "x = 1;\nlet y"));
    utassert(RfsConverted(fenced, Span{0, (int)strlen(fenced)},
                          "let x = 1;\nlet y = 2;"));
    utassert(RfsNeedle("    let x = 1;\n    let y = 2;", "x = 1", "x = 1"));
    const char* tilde = "~~~\nwavy\n~~~";
    utassert(RfsConverted(tilde, Span{0, (int)strlen(tilde)}, "wavy"));
}

// an_image_between_texts_keeps_the_range_contiguous.
static void AnImageBetweenTextsKeepsTheRangeContiguous() {
    const char* markdown = "a ![alt](image.png) b";
    utassert(RfsConverted(markdown, Span{0, (int)strlen(markdown)}, "a  b"));
}

// html_text_converts_nothing.
static void HtmlTextConvertsNothing() {
    const char* html = "<p>one <b>two</b></p>";
    RfsDoc d = RfsParse(html, true);
    utassert(StrEq(gpui::RenderedIndexSource(d.index), Str(html)));
    utassert(len(d.Text()) > 0);
    int n = (int)strlen(html);
    for (int start = 0; start < n; start++) {
        for (int end = start + 1; end <= n; end++) {
            utassert(d.None(start, end));
        }
    }
    RfsFree(&d);
}

// custom_blocks_convert_whole. Rust parses with the block parser in the
// NodeContext; the extensions here are the view's, so the view parses.
static void CustomBlocksConvertWhole() {
    const char* markdown = "before\n\n$TSLA.US\n\nafter";
    TswView v = TswOpen(markdown, TswContainer::Window);
    Arena* ext = ArenaNew();
    MarkdownExtensions extensions;
    extensions.BlockParser(ext, &ParseTicker);
    v.Root()->extensions = &extensions;
    TswFlush(v);
    TestRunUntilParked(v.app);

    gpui::RenderedText text = v.State()->RenderedText();
    utassert(StrEq(text.AsStr(), StrL("before\n$TSLA.US\nafter\n")));
    Span ticker = RfsNth(markdown, "$TSLA.US", 0);
    Span range;
    utassert(text.RangeForSource(ticker, &range) && range.start == 7 &&
             range.end == 15);
    // Part of the block's source converts the whole block.
    utassert(
        text.RangeForSource(Span{ticker.start + 1, ticker.start + 3}, &range) &&
        range.start == 7 && range.end == 15);
    utassert(text.RangeForSource(RfsNth(markdown, "re\n\n$T", 0), &range) &&
             range.start == 4 && range.end == 15);
    TswClose(&v);
    ArenaDelete(ext);
}

// node.rs wraps fallback content in CustomBlockElement when a parser
// claims a block and supplies no renderer.
static void CustomBlockFallbackKeepsAtomicSelection() {
    TswView v = TswOpen("$TSLA.US", TswContainer::Window);
    Arena* ext = ArenaNew();
    MarkdownExtensions extensions;
    extensions.BlockParser(ext, &ParseTicker);
    v.Root()->extensions = &extensions;
    TswFlush(v);
    TestRunUntilParked(v.app);

    const TextHit* hit = HitContaining(v.win, "$TSLA.US");
    utassert(hit && hit->blockPlugin && hit->map && hit->map->atomic);
    if (hit) {
        char copy[64];
        int n = CopyTextHitsIn(&v.win->paint, hit->docOff, hit->docOff + 1,
                               hit->scope, copy, dimofi(copy),
                               SelectionFormat::Source);
        utassert(StrEq(Str(copy, n), "$TSLA.US"));
        n = CopyTextHitsIn(&v.win->paint, hit->docOff, hit->docOff + 1,
                           hit->scope, copy, dimofi(copy),
                           SelectionFormat::Plain);
        utassert(StrEq(Str(copy, n), "$TSLA.US\n"));
    }
    TswClose(&v);
    ArenaDelete(ext);
}

// node.rs document_selected_source_slices_covered_blocks_from_the_source.
static void EnclosedBlocksKeepTheirOriginalMarkdown() {
    TswView v = TswOpen("start\n\n3. _one_\n4. two\n\n---\n\nend",
                        TswContainer::Window);
    const TextHit* first = HitContaining(v.win, "start");
    const TextHit* last = HitContaining(v.win, "end");
    utassert(first && last);
    if (first && last) {
        char copy[96];
        int size = CopyTextHitsIn(&v.win->paint, first->docOff + 1,
                                  last->docOff + 2, first->scope, copy,
                                  dimofi(copy), SelectionFormat::Source);
        utassert(
            StrEq(Str(copy, size), "tart\n\n3. _one_\n4. two\n\n---\n\nen"));
        size = CopyTextHitsIn(
            &v.win->paint, first->docOff + 1, last->docOff + 2, first->scope,
            copy, dimofi(copy), SelectionFormat::SourceAcrossStyles);
        utassert(
            StrEq(Str(copy, size), "tart\n\n3. _one_\n4. two\n\n---\n\nen"));
    }
    TswClose(&v);
}

static void EnclosedLinkDefinitionsCopyWithoutTextHits() {
    TswView v = TswOpen(
        "before\n\n"
        "[guide]: https://example.com/guide \"Guide\"\n"
        "[api]: https://example.com/api\n\nafter",
        TswContainer::Window);
    const TextHit* before = HitContaining(v.win, "before");
    const TextHit* after = HitContaining(v.win, "after");
    utassert(before && after && !HitContaining(v.win, "https://example.com"));
    if (before && after) {
        char copy[160];
        int start = before->docOff + 1;
        int end = after->docOff + 2;
        int size = CopyTextHitsIn(&v.win->paint, start, end, before->scope,
                                  copy, dimofi(copy), SelectionFormat::Source);
        utassert(StrEq(Str(copy, size),
                       "efore\n\n"
                       "[guide]: https://example.com/guide \"Guide\"\n\n"
                       "[api]: https://example.com/api\n\naf"));
        size = CopyTextHitsIn(&v.win->paint, start, end, before->scope, copy,
                              dimofi(copy), SelectionFormat::Plain);
        utassert(StrEq(Str(copy, size), "efore\naf"));
    }
    TswClose(&v);
}

// `leaf_nodes`: the blocks holding text, the way the index builder walks
// them.
static void RfsLeafNodes(const MdNode* n, Vec<const MdNode*>& leaves) {
    for (const MdNode* c = n ? n->first : nullptr; c; c = c->next) {
        switch (c->kind) {
            case MdKind::Paragraph:
            case MdKind::Heading:
            case MdKind::Code:
            case MdKind::Cell: {
                int text = 0;
                for (const MdRun* r = c->runFirst; r; r = r->next) {
                    if (len(r->imgSrc) <= 0) {
                        text += len(r->text);
                    }
                }
                if (text > 0) {
                    VecAppend(leaves, c);
                }
                break;
            }
            case MdKind::Custom:
            case MdKind::Rule:
                break;
            default:
                RfsLeafNodes(c, leaves);
                break;
        }
    }
}

// assert_selections_round_trip: selecting any range of `markdown`'s rendered
// text that starts and ends inside text, and converting the source range the
// selection reports, gives the selected range back.
//
// The selection's source range comes from MdSelectedSourceRange, which maps
// the other way with code of its own, so the two check each other.
static void AssertSelectionsRoundTrip(const char* markdown) {
    RfsDoc d = RfsParse(markdown);
    Str text = d.Text();
    int mapCount = 0;
    const SourceSegment* map = gpui::RenderedIndexSourceMap(d.index, &mapCount);
    // Only a character maps as a whole, or the characters one entity decodes
    // to: a longer piece would widen every range inside it.
    for (int i = 0; i < mapCount; i++) {
        if (map[i].linear) {
            continue;
        }
        int chars = 0;
        for (int at = map[i].renderedStart; at < map[i].renderedEnd; at++) {
            if (((uint8_t)text.s[at] & 0xc0) != 0x80) {
                chars++;
            }
        }
        utassert(chars == 1 || (markdown[map[i].sourceStart] == '&' &&
                                markdown[map[i].sourceEnd - 1] == ';'));
    }
    Vec<const MdNode*> leaves;
    RfsLeafNodes(d.doc, leaves);
    int leafCount = gpui::RenderedIndexLeafCount(d.index);
    utassert(len(leaves) == leafCount);
    if (len(leaves) != leafCount) {
        RfsFree(&d);
        return;
    }

    // Every character boundary inside a leaf, as (leaf, offset in text).
    struct Boundary {
        int leaf = 0;
        int offset = 0;
    };
    Vec<Boundary> boundaries;
    for (int ix = 0; ix < leafCount; ix++) {
        Span range = gpui::RenderedIndexLeafRange(d.index, ix);
        for (int at = range.start; at <= range.end; at++) {
            if (at == range.end || ((uint8_t)text.s[at] & 0xc0) != 0x80) {
                VecAppend(boundaries, Boundary{ix, at});
            }
        }
    }

    bool ok = true;
    for (int si = 0; si < len(boundaries) && ok; si++) {
        int first = boundaries[si].leaf;
        int start = boundaries[si].offset;
        if (start == gpui::RenderedIndexLeafRange(d.index, first).end) {
            continue;
        }
        for (int ei = si + 1; ei < len(boundaries) && ok; ei++) {
            int last = boundaries[ei].leaf;
            int end = boundaries[ei].offset;
            if (end == gpui::RenderedIndexLeafRange(d.index, last).start ||
                end <= start) {
                continue;
            }
            SourceRangeSelection selected;
            for (int ix = first; ix <= last; ix++) {
                Span range = gpui::RenderedIndexLeafRange(d.index, ix);
                int lo = std::max(start, range.start) - range.start;
                int hi = std::min(end, range.end) - range.start;
                selected.Merge(MdSelectedSourceRange(leaves[ix], lo, hi));
            }
            Span source;
            // "selecting start..end maps to no source"
            if (!selected.IntoRange(&source)) {
                ok = false;
                break;
            }
            // Characters that share their source, like the two an entity can
            // decode to, are only selected together.
            Span expected = {start, end};
            for (int i = 0; i < mapCount; i++) {
                if (!map[i].linear && map[i].renderedStart < end &&
                    map[i].renderedEnd > start) {
                    expected
                        .start = std::min(expected.start, map[i].renderedStart);
                    expected.end = std::max(expected.end, map[i].renderedEnd);
                }
            }
            ok = d.RangeIs(source.start, source.end, expected.start,
                           expected.end);
        }
    }
    utassert(ok);
    RfsFree(&d);
}

// selections_round_trip_through_source_ranges, over ROUND_TRIP_CORPUS.
static void SelectionsRoundTripThroughSourceRanges() {
    const char* corpus[] = {
        "plain text",
        "hello **world** and *em* and ~~del~~ and `code`",
        "nested **bold *and italic* text** and ***both***",
        "`` code with ` backtick `` then text",
        "# Heading with **bold**",
        "Setext heading\n===",
        "> quoted **text**\n> continued\n>\n> second paragraph",
        "- item one\n- item **two**\n  - nested *item*\n\n  continued item",
        "3. third\n4. fourth",
        "- [x] done\n- [ ] todo",
        "| a | **b** |\n|---|:---:|\n| c `d` | e |\n| | f |",
        "```rust\nlet x = 1;\n\nlet y = 2;\n```",
        "    indented code\n    more",
        "~~~\ntilde fence\n~~~",
        "a [link](https://example.com \"title\") b",
        "a [reference] b\n\n[reference]: https://example.com",
        "<https://auto.example> and https://gfm.example",
        "soft\nbreak\nlines",
        "hard  \nbreak\\\nagain",
        "trailing spaces   \nnext line",
        "escapes \\* \\_ \\` \\\\ and \\[not a link\\]",
        "\\*starts escaped and **\\*bold** and *\\_em*",
        "entity &acE; as long as its characters",
        "entities &amp; &lt; &#65; &#x42; &copy; end",
        // "中文 **粗体** 和 `代码` 🎉 é and e\u{301}"
        "\xE4\xB8\xAD\xE6\x96\x87 **\xE7\xB2\x97\xE4\xBD\x93** \xE5\x92\x8C "
        "`\xE4\xBB\xA3\xE7\xA0\x81` \xF0\x9F\x8E\x89 \xC3\xA9 and e\xCC\x81",
        "crlf\r\nlines\r\n\r\nnext paragraph",
        "image ![alt](image.png) between",
        "one\n\ntwo\n\n---\n\nthree",
        "# Title\n\nIntro with **bold**.\n\n- first\n- second\n\n| a | b |\n"
        "|---|---|\n| c | d |\n\n```\ncode\n```\n\n> quote",
    };
    for (const char* markdown : corpus) {
        AssertSelectionsRoundTrip(markdown);
    }
}

// state.rs `mod range_highlights`, the range_for_source half.

static Span TswFind(Str haystack, const char* needle) {
    int n = (int)strlen(needle);
    for (int i = 0; i + n <= len(haystack); i++) {
        if (memcmp(haystack.s + i, needle, (size_t)n) == 0) {
            return Span{i, i + n};
        }
    }
    utassert(false);
    return Span{0, 0};
}

// Whether leaf `key` paints exactly `want`, in its own byte space.
static bool TswPainted(const TswView& v, gpui::TextLeafKey key,
                       const Span* want, int count) {
    const gpui::RangeHighlightFrame* frame = v.State()->rangeHighlights;
    int n = 0;
    const gpui::RangeBackground* bgs =
        frame ? frame->Backgrounds(key, &n) : nullptr;
    if (n != count) {
        return false;
    }
    for (int i = 0; i < n; i++) {
        if (bgs[i].range.start != want[i].start ||
            bgs[i].range.end != want[i].end) {
            return false;
        }
    }
    return true;
}

static RangeHighlightError TswSet(const TswView& v, const Span* ranges,
                                  int count) {
    RangeHighlight highlights[8];
    for (int i = 0; i < count && i < 8; i++) {
        highlights[i] =
            RangeHighlight::New(ranges[i], HslaNew(0.15f, 1.f, 0.5f, 0.4f));
    }
    RangeHighlightError err =
        v.State()->SetRangeHighlights(highlights, count, v.app, v.win);
    TswFlush(v);
    return err;
}

// Whether `source` of the view's current source converts to [ws, we).
static bool TswConverts(const TswView& v, Span source, int ws, int we) {
    Span got;
    return v.State()->RenderedText().RangeForSource(source, &got) &&
           got.start == ws && got.end == we;
}

// source_ranges_highlight_the_text_rendered_from_them.
static void SourceRangesHighlightTheTextRenderedFromThem() {
    const char* markdown =
        "In Rust, we use `u128` to handle **larger** numbers\n\n| a | **b** "
        "|\n|---|---|";
    TswView v = TswOpen(markdown, TswContainer::Window);
    gpui::RenderedText text = v.State()->RenderedText();
    utassert(StrEq(text.Source(), Str(markdown)));
    const char* needles[] = {"`u128` to handle **larger**", "**b**"};
    Span ranges[2] = {};
    for (int i = 0; i < 2; i++) {
        utassert(text.RangeForSource(TswFind(Str(markdown), needles[i]),
                                     &ranges[i]));
    }
    utassert(TswSet(v, ranges, 2).IsOk());
    Span want = TswFind(StrL("In Rust, we use u128 to handle larger numbers"),
                        "u128 to handle larger");
    utassert(TswPainted(v, TextLeafKey::Block(0), &want, 1));
    int table = TswFind(Str(markdown), "| a").start;
    Span cell = {0, 1};
    utassert(TswPainted(v, TextLeafKey::TableCell(table, 1), &cell, 1));
    TswClose(&v);
}

// select_all_converts_to_every_rendered_character.
static void SelectAllConvertsToEveryRenderedCharacter() {
    TswView v =
        TswOpen("# Title\n\nhello **world**\n\n- item", TswContainer::Window);
    v.State()->SelectAll(v.win, v.app);
    TswFlush(v);
    gpui::RenderedText text = v.State()->RenderedText();
    utassert(StrEq(text.AsStr(), StrL("Title\nhello world\nitem\n")));
    Span source;
    utassert(v.State()->SelectedSourceRange(v.win, &source));
    // All but the separator after the last block.
    utassert(TswConverts(v, source, 0, text.Len() - 1));
    TswClose(&v);
}

// a_snapshot_converts_against_its_own_source. Rust's snapshot owns its
// parsed document, so an earlier one keeps converting after the view moves
// on; a snapshot here reads the view's index (RenderedText in text.h), so
// that last part has nothing to pin.
static void ASnapshotConvertsAgainstItsOwnSource() {
    TswView v = TswOpen("first", TswContainer::Window);
    gpui::RenderedText before = v.State()->RenderedText();
    v.State()->PushStr(StrL("\n\nsecond **part**"), v.app, v.win);
    Str source = StrL("first\n\nsecond **part**");
    Span second = TswFind(source, "second **part**");

    // The append is parsed in the background, so until it lands the view
    // renders the source it had.
    {
        gpui::RenderedText text = v.State()->RenderedText();
        utassert(text == before);
        utassert(StrEq(text.Source(), StrL("first")));
        Span none;
        utassert(!text.RangeForSource(second, &none));
    }
    TswFlush(v);

    utassert(TswConverts(v, second, 6, 17));
    utassert(TswConverts(v, Span{0, 5}, 0, 5));
    gpui::RenderedText text = v.State()->RenderedText();
    utassert(text != before);
    utassert(StrEq(text.Source(), source));
    utassert(StrEq(Str(text.AsStr().s + 6, 11), StrL("second part")));
    TswClose(&v);
}

// appended_blocks_convert_at_their_place_in_the_whole_source.
static void AppendedBlocksConvertAtTheirPlaceInTheWholeSource() {
    TswView v = TswOpen("first\n\nsecond", TswContainer::Window);
    // The tail parse reparses from the last block, whose positions must
    // still count from the start of the whole source. "**écho** end".
    TswPushStr(v,
               " more\n\n**\xC3\xA9"
               "cho** end");
    Str source = StrL(
        "first\n\nsecond more\n\n**\xC3\xA9"
        "cho** end");
    gpui::RenderedText text = v.State()->RenderedText();
    utassert(StrEq(text.Source(), source));
    // Named apart from the arrays: the escape has to end before the `c`,
    // and a literal split inside an initializer list reads as a missing
    // comma.
    const char* boldNeedle =
        "**\xC3\xA9"
        "cho**";
    const char* boldWant =
        "\xC3\xA9"
        "cho";
    const char* needles[] = {"second more", boldNeedle, "end"};
    const char* wants[] = {"second more", boldWant, "end"};
    for (int i = 0; i < 3; i++) {
        Span range;
        utassert(text.RangeForSource(TswFind(source, needles[i]), &range));
        utassert(
            StrEq(Str(text.AsStr().s + range.start, range.end - range.start),
                  Str(wants[i])));
    }
    TswClose(&v);
}

// a_background_parse_converts_once_it_lands.
static void ABackgroundParseConvertsOnceItLands() {
    App* app = TestAppNew();
    StrBuilder sb;
    for (int i = 0; i < kMaxSyncFullReplaceBytes / 4; i++) {
        sb.Append(StrL("word "));
    }
    sb.Append(StrL("\n\n**tail**"));
    Str markdown = sb.TakeStr();
    Entity<gpui::TextViewState> state =
        gpui::TextViewState::Markdown(app, markdown);
    gpui::TextViewState* s = state.Get(app);
    Span tail = TswFind(markdown, "**tail**");
    {
        gpui::RenderedText text = s->RenderedText();
        Span none;
        utassert(len(text.Source()) == 0);
        utassert(text.IsEmpty());
        utassert(!text.RangeForSource(tail, &none));
    }
    TestRunUntilParked(app);
    {
        gpui::RenderedText text = s->RenderedText();
        utassert(StrEq(text.Source(), markdown));
        Span range = {};
        utassert(text.RangeForSource(tail, &range));
        utassert(
            StrEq(Str(text.AsStr().s + range.start, range.end - range.start),
                  StrL("tail")));
    }
    StrFree(markdown);
    TestAppFree(app);
}

// inline_objects_convert_whole_and_stay_unpainted.
static void InlineObjectsConvertWholeAndStayUnpainted() {
    const char* markdown = "x $ab$ y";
    TswView v = TswOpen(markdown, TswContainer::Window);
    Arena* ext = ArenaNew();
    MarkdownPlugin plugin;
    plugin.name = StrL("test");
    plugin.parse = &ParseFormulaText;
    plugin.renderInline = &RenderInlineMath;
    MarkdownExtensions extensions;
    extensions.Plugin(ext, plugin);
    v.Root()->extensions = &extensions;
    TswFlush(v);
    TestRunUntilParked(v.app);
    // "x ab y\n", where "ab" is the formula.
    Span formula = TswFind(Str(markdown), "$ab$");
    int n = (int)strlen(markdown);
    utassert(TswConverts(v, formula, 2, 4));
    utassert(TswConverts(v, Span{formula.start + 1, formula.start + 2}, 2, 4));
    utassert(TswConverts(v, Span{0, n}, 0, 6));
    utassert(TswConverts(v, TswFind(Str(markdown), "ab$ y"), 2, 6));

    Span object = {2, 4};
    utassert(TswSet(v, &object, 1).IsOk());
    utassert(TswPainted(v, TextLeafKey::Block(0), nullptr, 0));
    Span all = {0, 6};
    utassert(TswSet(v, &all, 1).IsOk());
    Span around[] = {{0, 2}, {4, 6}};
    utassert(TswPainted(v, TextLeafKey::Block(0), around, 2));
    TswClose(&v);
    ArenaDelete(ext);
}

static Str Trimmed(char* buf, int n) {
    Str selected(buf, n > 0 ? n : 0);
    while (len(selected) > 0 && (selected.s[len(selected) - 1] == '\n' ||
                                 selected.s[len(selected) - 1] == ' ')) {
        selected.len--;
    }
    return selected;
}

// table_drag_from_a_cell_stays_in_that_cell
// a_selection_in_one_table_cell_copies_only_that_cell
static void TableDragFromACellStaysInThatCell() {
    const char* markdown =
        "Intro\n\n| Header 1 | Header 2 |\n| --- | --- |\n| "
        "Cell A | Cell B |\n| Cell C | Cell D |\n\nAfter";
    TswView v = TswOpen(markdown, TswContainer::Window);
    TestDraw(v.win);
    const TextHit* cell = HitContaining(v.win, "Cell A");
    const TextHit* intro = HitContaining(v.win, "Intro");
    utassert(cell != nullptr && cell->inCell);
    utassert(intro != nullptr && !intro->inCell);
    if (cell && intro) {
        Point start = {cell->bounds.x + 1.f,
                       cell->bounds.y + cell->bounds.h * 0.5f};
        Point below = {cell->bounds.x + cell->bounds.w - 1.f,
                       cell->bounds.y + 400.f};
        TestSimulateMouseDown(v.win, start);
        TestDraw(v.win);
        TestSimulateMouseMove(v.win, below, true);
        char buf[512];
        int n = v.State()->SelectedText(v.win, buf, (int)sizeof(buf));
        Str selected = Trimmed(buf, n);
        utassert(StrEq(selected, StrL("Cell A")));
        utassert(!StrContains(Str(buf, n > 0 ? n : 0), StrL("After")));
        v.State()->SetSelectionFormat(SelectionFormat::Source, v.app, v.win);
        TestDraw(v.win);
        n = v.State()->SelectedText(v.win, buf, (int)sizeof(buf));
        Str source = Trimmed(buf, n);
        utassert(StrEq(source, StrL("Cell A")));
        v.State()->SetSelectionFormat(SelectionFormat::Plain, v.app, v.win);
        TestDraw(v.win);
        Point from = {intro->bounds.x + 1.f,
                      intro->bounds.y + intro->bounds.h * 0.5f};
        const TextHit* last = HitContaining(v.win, "Cell D");
        utassert(last != nullptr);
        if (last) {
            Point end = {last->bounds.x + last->bounds.w - 1.f,
                         last->bounds.y + last->bounds.h * 0.5f};
            TestSimulateMouseDown(v.win, from);
            TestSimulateMouseMove(v.win, end, true);
            n = v.State()->SelectedText(v.win, buf, (int)sizeof(buf));
            Str through = Trimmed(buf, n);
            utassert(StrContains(through, StrL("Intro")));
            utassert(StrContains(through, StrL("Header 1")));
            utassert(StrContains(through, StrL("Cell A")));
            utassert(StrContains(through, StrL("Cell D")));
        }
    }
    TswClose(&v);
}

// A drag that starts outside the table can take every cell. The source copy
// of that selection is the Markdown table, with a pipe inside a cell escaped.
// A drag that starts in the cell still copies only that cell's plain text.
static void ACopiedTableKeepsAPipeInsideItsCellInAWindow() {
    const char* markdown =
        "Intro\n\n| Type | Means |\n| --- | --- |\n| A \\| B | either |\n\n"
        "After";
    TswView v = TswOpen(markdown, TswContainer::Window);
    TestDraw(v.win);
    const TextHit* intro = HitContaining(v.win, "Intro");
    const TextHit* after = HitContaining(v.win, "After");
    const TextHit* piped = HitContaining(v.win, "A | B");
    utassert(intro && after && piped && piped->inCell);
    if (intro && after && piped) {
        Point from = {intro->bounds.x + 1.f, intro->bounds.CenterY()};
        Point to = {after->bounds.x + after->bounds.w - 1.f, after->bounds
                                                                 .CenterY()};
        TestSimulateMouseDown(v.win, from);
        TestSimulateMouseMove(v.win, to, true);
        v.State()->SetSelectionFormat(SelectionFormat::Source, v.app, v.win);
        TestDraw(v.win);
        char buf[512];
        int n = v.State()->SelectedText(v.win, buf, (int)sizeof(buf));
        Str source(buf, n > 0 ? n : 0);
        utassert(StrContains(source, StrL("| A \\| B | either |")));
        utassert(!StrContains(source, StrL("| A | B | either |")));

        Point cellStart = {piped->bounds.x + 1.f, piped->bounds.CenterY()};
        Point cellEnd = {piped->bounds.x + piped->bounds.w - 1.f,
                         piped->bounds.CenterY()};
        TestSimulateMouseDown(v.win, cellStart);
        TestSimulateMouseMove(v.win, cellEnd, true);
        TestDraw(v.win);
        n = v.State()->SelectedText(v.win, buf, (int)sizeof(buf));
        utassert(StrEq(Trimmed(buf, n), StrL("A | B")));
    }
    TswClose(&v);
}

// text_view.rs table_drag_selects_aligned_cell_text_where_it_is_painted.
// Rust reads painted underlines. The hit recorded for each run is the box
// the glyphs occupy once the cell aligns that box, which is the same place
// a drag has to land.
static void TableDragSelectsAlignedCellTextWhereItIsPainted() {
    const char* markdown =
        "| Quarterly revenue | Review status |\n| ---: | :---: |\n| 42 | ok |";
    TswView v = TswOpen(markdown, TswContainer::Window);
    TestDraw(v.win);
    const TextHit* rightHead = HitContaining(v.win, "Quarterly revenue");
    const TextHit* centerHead = HitContaining(v.win, "Review status");
    const TextHit* right = HitContaining(v.win, "42");
    const TextHit* center = HitContaining(v.win, "ok");
    utassert(rightHead && centerHead && right && center);
    if (rightHead && centerHead && right && center) {
        utassert(fabsf(right->bounds.Right() - rightHead->bounds.Right()) <
                 1.f);
        utassert(right->bounds.x > rightHead->bounds.x + 1.f);
        float centerX = center->bounds.x + center->bounds.w * 0.5f;
        float headX = centerHead->bounds.x + centerHead->bounds.w * 0.5f;
        utassert(fabsf(centerX - headX) < 1.f);
        utassert(center->bounds.x > centerHead->bounds.x + 1.f);

        const TextHit* hits[] = {right, center};
        const char* expect[] = {"42", "ok"};
        for (int i = 0; i < 2; i++) {
            float y = hits[i]->bounds.y + hits[i]->bounds.h * 0.5f;
            Point start = {hits[i]->bounds.x + 0.1f, y};
            Point end = {hits[i]->bounds.Right() - 0.1f, y};
            TestSimulateMouseDown(v.win, start);
            TestDraw(v.win);
            TestSimulateMouseMove(v.win, end, true);
            TestDraw(v.win);
            TestSimulateMouseUp(v.win, end);
            TestDraw(v.win);
            char buf[64];
            int n = v.State()->SelectedText(v.win, buf, (int)sizeof(buf));
            utassert(StrEq(Trimmed(buf, n), Str(expect[i])));
            n = TextSelection::SelectedText(v.win, v.app, buf,
                                            (int)sizeof(buf));
            utassert(StrEq(Trimmed(buf, n), Str(expect[i])));
        }
    }
    TswClose(&v);
}

// The painted run whose text is exactly `text`, skipping `skip` earlier
// matches, or null. Several HTML cells can hold the same short word.
static const TextHit* HitExact(Window* win, const char* text, int skip) {
    Str want = Str(text);
    for (int i = 0; i < len(win->paint.texts); i++) {
        const TextHit& hit = win->paint.texts[i];
        if (StrEq(hit.text, want) && skip-- == 0) {
            return &hit;
        }
    }
    return nullptr;
}

// text_view.rs html_table_cells_follow_their_own_align.
// Rust reads painted underlines. The hit recorded for each run is the box
// the glyphs occupy once the cell aligns that box.
static void HtmlTableCellsFollowTheirOwnAlign() {
    const char* html =
        "<table>"
        "<tr><th>A wide header cell</th></tr>"
        "<tr><td align=\"center\">ok</td></tr>"
        "<tr><td align=\"middle\">ok</td></tr>"
        "<tr><td align=\"RIGHT\">ok</td></tr>"
        "<tr><td align=\"left\">ok</td></tr>"
        "<tr><td>ok</td></tr>"
        "</table>";
    TswView v = TswOpen(html, TswContainer::Window, true);
    v.Root()->width = 520;
    TestDraw(v.win);
    const TextHit* head = HitContaining(v.win, "A wide header cell");
    const TextHit* center = HitExact(v.win, "ok", 0);
    const TextHit* middle = HitExact(v.win, "ok", 1);
    const TextHit* right = HitExact(v.win, "ok", 2);
    const TextHit* left = HitExact(v.win, "ok", 3);
    const TextHit* unset = HitExact(v.win, "ok", 4);
    utassert(head && center && middle && right && left && unset);
    if (head && center && middle && right && left && unset) {
        utassert(fabsf(left->bounds.x - head->bounds.x) < 1.f);
        utassert(fabsf(unset->bounds.x - head->bounds.x) < 1.f);
        utassert(center->bounds.x > left->bounds.x + 1.f);
        utassert(fabsf(middle->bounds.x - center->bounds.x) < 1.f);
        float half = center->bounds.x - left->bounds.x;
        float whole = right->bounds.x - left->bounds.x;
        utassert(fabsf(whole - half * 2.f) < 1.f);
        utassert(right->bounds.Right() > head->bounds.Right());
    }
    TswClose(&v);
}

// text_view.rs aligned_inline_flow_cells_place_and_select_each_line.
static void AlignedInlineFlowCellsPlaceAndSelectEachLine() {
    const char* aligns[] = {"center", "right"};
    const float shares[] = {0.5f, 1.f};
    for (int i = 0; i < 2; i++) {
        TempStr html =
            fmt("<table><tr><td align=\"%s\"><code>ab</code><br>a longer "
                "line</td></tr></table>",
                Str(aligns[i]));
        TswView v = TswOpen(html.s, TswContainer::Window, true);
        v.Root()->width = 520;
        TestDraw(v.win);
        const TextHit* shortHit = HitContaining(v.win, "ab");
        const TextHit* longHit = HitContaining(v.win, "a longer line");
        utassert(shortHit && longHit);
        if (shortHit && longHit) {
            float slack = longHit->bounds.w - shortHit->bounds.w;
            utassert(slack > 20.f);
            float offset = shortHit->bounds.x - longHit->bounds.x;
            utassert(fabsf(offset - slack * shares[i]) < 8.f);

            float y = shortHit->bounds.y + shortHit->bounds.h * 0.5f;
            Point start = {shortHit->bounds.x + 0.1f, y};
            Point end = {shortHit->bounds.Right() - 0.1f, y};
            TestSimulateMouseDown(v.win, start);
            TestDraw(v.win);
            TestSimulateMouseMove(v.win, end, true);
            TestDraw(v.win);
            TestSimulateMouseUp(v.win, end);
            TestDraw(v.win);
            char buf[64];
            int n = v.State()->SelectedText(v.win, buf, (int)sizeof(buf));
            utassert(StrEq(Trimmed(buf, n), StrL("ab")));
        }
        TswClose(&v);
    }
}

// a_dragged_selection_highlights_through_its_source_range.
static void ADraggedSelectionHighlightsThroughItsSourceRange() {
    const char* markdown = "hello **world** and `code` &amp; more";
    TswView v = TswOpen(markdown, TswContainer::Narrow);
    TestDraw(v.win);
    Bounds bounds = v.Root()->divBounds;
    // "the text wraps"
    utassert(bounds.h > 30.f);
    Point start = {bounds.x + 2.f, bounds.y + 4.f};
    Point end = {bounds.x + bounds.w - 2.f, bounds.y + bounds.h - 4.f};
    TestSimulateMouseDown(v.win, start);
    TestDraw(v.win);
    TestSimulateMouseMove(v.win, end, true);
    TestDraw(v.win);
    TestSimulateMouseUp(v.win, end);
    TestDraw(v.win);

    char buf[128];
    int n = v.State()->SelectedText(v.win, buf, (int)sizeof(buf));
    utassert(n > 0 && n < (int)sizeof(buf));
    Str selected(buf, n > 0 ? n : 0);
    while (len(selected) > 0 && selected.s[len(selected) - 1] == '\n') {
        selected.len--;
    }
    Span source;
    // "selection maps to source"
    utassert(v.State()->SelectedSourceRange(v.win, &source));
    gpui::RenderedText text = v.State()->RenderedText();
    Span range = {};
    // "source renders text"
    utassert(text.RangeForSource(source, &range));
    utassert(StrContains(selected, StrL("code &")));
    utassert(StrEq(Str(text.AsStr().s + range.start, range.end - range.start),
                   selected));
    v.State()->ClearSelection(v.win, v.app);
    utassert(TswSet(v, &range, 1).IsOk());
    TestDraw(v.win);
    utassert(TswPainted(v, TextLeafKey::Block(0), &range, 1));
    TswClose(&v);
}

// html_views_convert_no_source.
static void HtmlViewsConvertNoSource() {
    App* app = TestAppNew();
    Entity<gpui::TextViewState> html =
        gpui::TextViewState::Html(app, StrL("<p>one</p>"));
    TestRunUntilParked(app);
    gpui::RenderedText text = html.Get(app)->RenderedText();
    Span none;
    utassert(StrEq(text.Source(), StrL("<p>one</p>")));
    utassert(!text.RangeForSource(Span{0, 10}, &none));
    utassert(!text.RangeForSource(Span{3, 6}, &none));
    TestAppFree(app);
}

// ─── text_view.rs scrolling code blocks ───────────────────────────────────

// Height cap of the scrolling code block in ScrollingCodeRoot.
static const float kCodeHeight = 60.f;

struct ScrollingCodeRoot {
    Entity<gpui::TextViewState> textView = {};
    bool actions = false;
    // debug_bounds("code-action").
    Bounds actionBounds = {};

    static El* Actions(Ctx* cx, void* data, Str, Str) {
        ScrollingCodeRoot* self = (ScrollingCodeRoot*)data;
        return Div(cx->a)
            ->BoundsOut(&self->actionBounds)
            ->Child(TextEl(cx->a, StrL("Copy")));
    }

    static El* Render(ScrollingCodeRoot* self, Ctx* cx) {
        gpui::Style codeBlock;
        codeBlock.maxH = kCodeHeight;
        gpui::TextView* view = gpui::TextView::New(cx, self->textView);
        view->Style(gpui::TextViewStyle()
                        .WithCodeBlock(codeBlock, StyleFieldMaxHeight))
            ->CodeBlockScroll();
        if (self->actions) {
            view->CodeBlockActions(&ScrollingCodeRoot::Actions, self);
        }
        return Div(cx->a)->W(320)->H(200)->Child(view->Scrollable()->IntoEl());
    }
};

// The code block is first in the view. Rust reads the painted lines, which
// are clipped to the code's viewport: the first code line's bottom moves with
// the code, the first line below the viewport moves with the list. The code
// here is one text run, so its top moves with the code, and the first
// paragraph's run moves with the list.
static bool ScrollingCodeEdges(Window* win, float* codeTop,
                               float* paragraphTop) {
    bool code = false;
    bool paragraph = false;
    for (int i = 0; i < len(win->paint.texts); i++) {
        const TextHit& hit = win->paint.texts[i];
        if (!code && StrStartsWith(hit.text, StrL("line 0"))) {
            *codeTop = hit.bounds.y;
            code = true;
        } else if (!paragraph && StrStartsWith(hit.text, StrL("Paragraph"))) {
            *paragraphTop = hit.bounds.y;
            paragraph = true;
        }
    }
    return code && paragraph;
}

// scrolling_code_block_keeps_wheel_from_the_list.
static void ScrollingCodeBlockKeepsWheelFromTheList() {
    StrBuilder sb;
    sb.Append(StrL("```\n"));
    for (int i = 0; i < 50; i++) {
        sb.Append(fmt("line %d\n", i));
    }
    sb.Append(StrL("```\n\n"));
    for (int i = 0; i < 20; i++) {
        sb.Append(StrL("Paragraph after the code.\n\n"));
    }
    Str markdown = sb.TakeStr();

    // Scrolling must not depend on `code_block_actions`, which is what gives
    // a non-scrolling block its id.
    for (int actions = 0; actions < 2; actions++) {
        App* app = TestAppNew();
        Entity<ScrollingCodeRoot> root = EntityNew<ScrollingCodeRoot>(app);
        root.Get(app)->textView = gpui::TextViewState::Markdown(app, markdown);
        root.Get(app)->actions = actions != 0;
        Window* win = TestWindowOpen(app, root);
        auto draw = [&]() {
            TestRunUntilParked(app);
            TestDraw(win);
        };
        const float step = 20.f;
        draw();
        float codeTop = 0;
        float paragraphTop = 0;
        utassert(ScrollingCodeEdges(win, &codeTop, &paragraphTop));
        Bounds action = root.Get(app)->actionBounds;

        // Over the code block: the code scrolls, the list and the pinned
        // actions stay put.
        TestSimulateScrollWheel(win, Point{20.f, kCodeHeight / 2.f},
                                Point{0.f, -step});
        draw();
        float codeNow = 0;
        float paragraphNow = 0;
        utassert(ScrollingCodeEdges(win, &codeNow, &paragraphNow));
        utassert(codeNow == codeTop - step);
        utassert(paragraphNow == paragraphTop);
        Bounds actionNow = root.Get(app)->actionBounds;
        utassert(actionNow.x == action.x && actionNow.y == action.y &&
                 actionNow.w == action.w && actionNow.h == action.h);
        utassert(actions == 0 || action.w > 0);

        // Below the code block the list still scrolls.
        TestSimulateScrollWheel(win, Point{20.f, kCodeHeight * 2.5f},
                                Point{0.f, -step});
        draw();
        utassert(ScrollingCodeEdges(win, &codeNow, &paragraphNow));
        utassert(paragraphNow != paragraphTop);
        TestAppFree(app);
    }
    StrFree(markdown);
}

// ─── text_view.rs sideways code blocks ────────────────────────────────────

struct SidewaysCodeRoot {
    Entity<gpui::TextViewState> textView = {};
    bool actions = false;
    Bounds actionBounds = {};

    static El* Actions(Ctx* cx, void* data, Str, Str) {
        auto* self = (SidewaysCodeRoot*)data;
        return Div(cx->a)
            ->BoundsOut(&self->actionBounds)
            ->Child(TextEl(cx->a, StrL("Copy")));
    }

    static El* Render(SidewaysCodeRoot* self, Ctx* cx) {
        gpui::Style codeBlock;
        codeBlock.overflowX = Overflow::Scroll;
        codeBlock.whiteSpaceSet = true;
        codeBlock.wrap = false;
        gpui::TextView* view = gpui::TextView::New(cx, self->textView);
        view->Style(gpui::TextViewStyle().WithCodeBlock(codeBlock, 0));
        if (self->actions) {
            view->CodeBlockActions(&SidewaysCodeRoot::Actions, self);
        }
        return Div(cx->a)->W(320)->H(240)->Child(view->Scrollable()->IntoEl());
    }
};

static bool PaintedTextAt(Window* win, const char* prefix, float* x, float* y) {
    Str needle = Str(prefix);
    for (int i = 0; i < len(win->paint.texts); i++) {
        const TextHit& hit = win->paint.texts[i];
        if (StrStartsWith(hit.text, needle)) {
            *x = hit.bounds.x;
            *y = hit.bounds.y;
            return true;
        }
    }
    return false;
}

static Str SidewaysMarkdown(const char* code) {
    StrBuilder sb;
    sb.Append(StrL("```\n"));
    sb.Append(Str(code));
    sb.Append(StrL("\n```\n\n"));
    for (int i = 0; i < 12; i++) {
        sb.Append(StrL("Paragraph after the code.\n\n"));
    }
    return sb.TakeStr();
}

static void ShortCodeBlockDoesNotScrollSideways() {
    Str markdown = SidewaysMarkdown("hi");
    for (int actions = 0; actions < 2; actions++) {
        App* app = TestAppNew();
        Entity<SidewaysCodeRoot> root = EntityNew<SidewaysCodeRoot>(app);
        root.Get(app)->textView = gpui::TextViewState::Markdown(app, markdown);
        root.Get(app)->actions = actions != 0;
        Window* win = TestWindowOpen(app, root, 360, 280);
        TestRunUntilParked(app);
        TestDraw(win);
        float x = 0;
        float y = 0;
        utassert(PaintedTextAt(win, "hi", &x, &y));
        Bounds action = root.Get(app)->actionBounds;
        TestSimulateScrollWheel(win, Point{24.f, y}, Point{-40.f, 0.f});
        TestRunUntilParked(app);
        TestDraw(win);
        float nowX = 0;
        float nowY = 0;
        utassert(PaintedTextAt(win, "hi", &nowX, &nowY));
        utassertnear(nowX, x);
        Bounds actionNow = root.Get(app)->actionBounds;
        utassert(actionNow.x == action.x && actionNow.y == action.y);
        TestAppFree(app);
    }
    StrFree(markdown);
}

static void VerticalWheelOverACodeBlockScrollsTheView() {
    const char* codes[] = {
        "hi",
        "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz"
        "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz"
        "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz"
        "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuv"};
    for (const char* code : codes) {
        Str markdown = SidewaysMarkdown(code);
        App* app = TestAppNew();
        Entity<SidewaysCodeRoot> root = EntityNew<SidewaysCodeRoot>(app);
        root.Get(app)->textView = gpui::TextViewState::Markdown(app, markdown);
        Window* win = TestWindowOpen(app, root, 360, 280);
        TestRunUntilParked(app);
        TestDraw(win);
        float codeX = 0;
        float codeY = 0;
        float paraX = 0;
        float paraY = 0;
        utassert(PaintedTextAt(win, code, &codeX, &codeY));
        utassert(PaintedTextAt(win, "Paragraph", &paraX, &paraY));
        TestSimulateScrollWheel(win, Point{24.f, codeY}, Point{0.f, -20.f});
        TestRunUntilParked(app);
        TestDraw(win);
        float codeNow = 0;
        float codeYNow = 0;
        float paraNow = 0;
        float paraYNow = 0;
        utassert(PaintedTextAt(win, code, &codeNow, &codeYNow));
        utassert(PaintedTextAt(win, "Paragraph", &paraNow, &paraYNow));
        utassertnear(codeNow, codeX);
        utassert(paraYNow != paraY);
        TestAppFree(app);
        StrFree(markdown);
    }
}

static void HorizontalWheelScrollsAWideCodeBlock() {
    const char* code =
        "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz"
        "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz"
        "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz"
        "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuv";
    Str markdown = SidewaysMarkdown(code);
    for (int actions = 0; actions < 2; actions++) {
        App* app = TestAppNew();
        Entity<SidewaysCodeRoot> root = EntityNew<SidewaysCodeRoot>(app);
        root.Get(app)->textView = gpui::TextViewState::Markdown(app, markdown);
        root.Get(app)->actions = actions != 0;
        Window* win = TestWindowOpen(app, root, 360, 280);
        TestRunUntilParked(app);
        TestDraw(win);
        float x = 0;
        float y = 0;
        utassert(PaintedTextAt(win, code, &x, &y));
        Bounds action = root.Get(app)->actionBounds;
        TestSimulateScrollWheel(win, Point{24.f, y}, Point{-40.f, 0.f});
        TestRunUntilParked(app);
        TestDraw(win);
        float nowX = 0;
        float nowY = 0;
        utassert(PaintedTextAt(win, code, &nowX, &nowY));
        utassertnear(nowX, x - 40.f);
        Bounds actionNow = root.Get(app)->actionBounds;
        utassert(actionNow.x == action.x && actionNow.y == action.y);
        utassert(actions == 0 || action.w > 0);
        TestAppFree(app);
    }
    StrFree(markdown);
}

// ─── reveal_range ─────────────────────────────────────────────────────────

// Where a scrollable view is scrolled to, as gpui::ListOffset: the block at
// the top of the viewport and how far into it the viewport starts. A block
// runs to where the next one starts, gap included, the way a list item does.
struct TswScrollTop {
    int itemIx = 0;
    float offsetInItem = 0;
};

// A scrollable view's outer element is the bounce. The scroll box, and
// the document under it, are one step further in.
static El* TswScrollBox(El* scroller) {
    if (scroller && scroller->style.overflowY != Overflow::Scroll &&
        scroller->first &&
        scroller->first->style.overflowY == Overflow::Scroll) {
        return scroller->first;
    }
    return scroller;
}

static TswScrollTop TswScrollTopOf(const TswView& v) {
    TswScrollTop top;
    El* scroller = TswScrollBox(v.Root()->scroller);
    El* doc = scroller ? scroller->first : nullptr;
    if (doc && doc->lifecycle && doc->lifecycle->selectionBlockIndex >= 0) {
        top.itemIx = doc->lifecycle->selectionBlockIndex;
        top.offsetInItem = scroller->y - doc->y;
        return top;
    }
    float scroll = v.State()->scrollY;
    int ix = 0;
    for (El* b = doc ? doc->first : nullptr; b; b = b->next, ix++) {
        float start = b->y - doc->y;
        if (!b->next || scroll < b->next->y - doc->y) {
            top.itemIx = ix;
            top.offsetInItem = scroll - start;
            break;
        }
    }
    return top;
}

static int TswBlockCount(const TswView& v) {
    const MdNode* doc = v.State()->ParsedDocument();
    int n = 0;
    for (const MdNode* b = doc ? doc->first : nullptr; b; b = b->next) {
        n++;
    }
    return n;
}

static bool TswPending(const TswView& v) {
    return v.State()->reveal.pending;
}

// request: reveal [start, end) of the current rendered text, before
// anything is drawn.
static void TswRequestRange(const TswView& v, Span range) {
    utassert(v.State()->RevealRange(range, v.app, v.win).IsOk());
}

static Span TswFind(const TswView& v, const char* needle) {
    Str text = v.State()->RenderedText().AsStr();
    const char* at = strstr(text.s, needle);
    utassert(at != nullptr);
    int start = at ? (int)(at - text.s) : 0;
    return Span{start, start + (int)strlen(needle)};
}

// reveal: reveal the first occurrence of `needle` and draw a few frames.
static void TswDraws(const TswView& v) {
    for (int i = 0; i < 3; i++) {
        TestDraw(v.win);
    }
}

static void TswReveal(const TswView& v, const char* needle) {
    TswRequestRange(v, TswFind(v, needle));
    TswDraws(v);
}

static bool TswUnmoved(const TswView& v, TswScrollTop top) {
    TswScrollTop now = TswScrollTopOf(v);
    return !TswPending(v) && now.itemIx == top.itemIx &&
           now.offsetInItem == top.offsetInItem;
}

// state.rs streaming_footnotes_matches_a_full_parse.
static void StreamingFootnotesMatchAFullParse() {
    TswView v = TswOpen("Intro", TswContainer::Window);
    uint64_t full = v.State()->fullUpdateRevision;
    const char* chunks[] = {" with a note[^a",
                            "] and another[^b].\n\nA paragraph",
                            ".\n\n[^",
                            "a]: The first",
                            " note.\n\n[^b]: The second note.\n\n",
                            "After the notes[^a]."};
    for (const char* chunk : chunks) TswPushStr(v, chunk);
    utassert(v.State()->fullUpdateRevision == full);
    Arena* a = ArenaNew();
    Str source = v.State()->Source();
    const MdNode* parsed = MdParse(a, source);
    const MdNode* streamed = v.State()->ParsedDocument();
    RenderedIndex* index = RenderedIndexNew(parsed, source);
    utassert(
        StrEq(v.State()->RenderedText().AsStr(), RenderedIndexText(index)));
    utassert(StrContains(RenderedIndexText(index), StrL("After the notes1.")));
    utassert(streamed->footnotes && parsed->footnotes);
    if (streamed->footnotes && parsed->footnotes) {
        utassert(streamed->footnotes->count == parsed->footnotes->count);
        for (int i = 0;
             i < std::min(streamed->footnotes->count, parsed->footnotes->count);
             i++) {
            const auto& left = streamed->footnotes->targets[i];
            const auto& right = parsed->footnotes->targets[i];
            utassert(StrEq(left.href, right.href) &&
                     left.source.start == right.source.start &&
                     left.source.end == right.source.end);
        }
    }
    RenderedIndexFree(index);
    ArenaDelete(a);
    TswClose(&v);
}

// The next UTF-8 character boundary after `at`, or `len` at the end.
static int NextChar(const char* s, int at, int n) {
    if (at >= n) {
        return n;
    }
    at++;
    while (at < n && ((unsigned char)s[at] & 0xc0) == 0x80) {
        at++;
    }
    return at;
}

// The appended parse and a full parse of the same source agree.
static void ExpectSameTextParse(const TswView& left, const TswView& right) {
    const MdNode* aDoc = left.State()->ParsedDocument();
    const MdNode* bDoc = right.State()->ParsedDocument();
    utassert(aDoc && bDoc);
    utassert(StrEq(left.State()->Source(), right.State()->Source()));
    if (!aDoc || !bDoc) {
        return;
    }
    utassert(aDoc->definesLink == bDoc->definesLink);
    utassert((aDoc->footnotes != nullptr) == (bDoc->footnotes != nullptr));
    utassert(TswBlockCount(left) == TswBlockCount(right));
    Arena* a = ArenaNew();
    utassert(StrEq(MdToMarkdown(a, aDoc), MdToMarkdown(a, bDoc)));
    ArenaDelete(a);
}

// state.rs append_after_a_definition_matches_a_full_parse_at_each_split.
static void AppendAfterADefinitionMatchesAFullParseAtEachSplit() {
    struct Case {
        const char* prefix;
        const char* chunk;
        bool independent;
    };
    const Case cases[] = {
        {"[d]: /a\n\nFirst\n\n\xe7\xac\xac\xe4\xba\x8c\xe6\xae\xb5",
         " \xe5\xad\x97 **bold**.\n\nNext", true},
        {"[d]: /a\n\nText", "\n\nNext **paragraph**\n\nMore", true},
        {"[d]: /a\n\nText", "\n---\n\nBody", true},
        {"[d]: /a\n\nText", "\n\n~~~rs\nlet x = 0;\n~~~", true},
        {"[d]: /a\n\nText", " | B\n---|---\nx|y", true},
        {"[d]: /a\n\n- item\n\nText", " after list", false},
        {"[^f]: note\n\nText", " in a document with footnotes", false},
        {"[d]: /a\r\n\r\nText", " with `code`", true},
        {"[d]: /a\n\nText", "  \n\nmore", true},
        {"[d]: /a\n\nSee [the", " docs][d]", false},
        {"[d]: /a\n\nText", " and ![x][d]", false},
        {"[d]: /a\n\n[d]: /b\n\nText", "\n\nRead [d].", false},
        {"[a]: /x\n\nSee [b].\n\nTail", "\n\n[b]: /y", false},
        {"[d]: /a\n\nText", "\n\n[^f]: note\n\n[^f]", false},
        {"[d]: /a\n\n<div align=\"right\">\n\nText", " more", false},
    };
    for (const Case& test : cases) {
        TswView streamed = TswOpen(test.prefix, TswContainer::Window);
        int prefixLen = (int)strlen(test.prefix);
        int n = (int)strlen(test.chunk);
        int prev = 0;
        for (int end = NextChar(test.chunk, 0, n); end <= n;
             end = NextChar(test.chunk, end, n)) {
            char piece[64];
            char step[8];
            char grown[128];
            utassert(end > prev && end < (int)sizeof(piece) &&
                     end - prev < (int)sizeof(step) &&
                     prefixLen + end < (int)sizeof(grown));
            memcpy(piece, test.chunk, (size_t)end);
            piece[end] = 0;
            memcpy(step, test.chunk + prev, (size_t)(end - prev));
            step[end - prev] = 0;
            memcpy(grown, test.prefix, (size_t)prefixLen);
            memcpy(grown + prefixLen, test.chunk, (size_t)end);
            grown[prefixLen + end] = 0;

            if (end == n) {
                TswView old = TswOpen(test.prefix, TswContainer::Window);
                utassert(gpui::TextViewIndependentLinkTailForTest(
                             old.State(), Str(test.chunk)) == test.independent);
                TswClose(&old);
            }

            TswView appended = TswOpen(test.prefix, TswContainer::Window);
            TswPushStr(appended, piece);
            TswView full = TswOpen(grown, TswContainer::Window);
            ExpectSameTextParse(appended, full);
            TswClose(&appended);

            TswPushStr(streamed, step);
            ExpectSameTextParse(streamed, full);
            TswClose(&full);
            prev = end;
            if (end == n) {
                break;
            }
        }
        TswClose(&streamed);
    }
}

// state.rs streaming_link_definitions_matches_a_full_parse and
// parsed_content_keeps_link_definitions.
static void StreamingLinkDefinitionsMatchAFullParse() {
    struct Case {
        const char* first;
        const char* chunks[4];
    };
    const Case cases[] = {
        // The definition comes after the reference, split in its URL.
        {"See [the docs][d].\n\nMore",
         {" text.\n\n", "[d]: https://exa", "mple.com/guide"}},
        // The definition comes before the reference.
        {"[d]: https://example.com/guide\n\nText",
         {" first.\n\nSee [the", " docs][d]."}},
        // What looked like a definition turns out to be a paragraph.
        {"See [the docs][d].\n\n[d]: https://example.com",
         {" is where", " they are."}},
        // A later definition does not replace the first.
        {"see [a][first]",
         {"\n\n[first]: https://first.example",
          "\n\n[second]: https://second.example",
          "\n\n[first]: https://redefined.example\n\n[b][second]"}},
    };
    for (const Case& test : cases) {
        TswView v = TswOpen(test.first, TswContainer::Window);
        uint64_t full = v.State()->fullUpdateRevision;
        for (const char* chunk : test.chunks) {
            if (chunk) TswPushStr(v, chunk);
        }
        utassert(v.State()->fullUpdateRevision == full);
        Arena* a = ArenaNew();
        MdNode* parsed = MdParse(a, v.State()->Source());
        const MdNode* streamed = v.State()->ParsedDocument();
        utassert(streamed && streamed->definesLink == parsed->definesLink);
        utassert(StrEq(MdToMarkdown(a, streamed), MdToMarkdown(a, parsed)));
        utassert(TswBlockCount(v) == Children(parsed));
        ArenaDelete(a);
        TswClose(&v);
    }
}

// state.rs an_append_to_footnotes_keeps_the_scroll_position.
static void AppendingFootnotesKeepsTheScrollPosition() {
    Arena* a = ArenaNew();
    StrBuilder text(a);
    text.Append(TswParagraphs(a, 200));
    text.Append(StrL("\n\nnoted[^a] and[^b]\n\n[^a]: First."));
    TswView v = TswOpen(text.TakeStr().s, TswContainer::Scrollable);
    TswReveal(v, "paragraph 100");
    TswScrollTop top = TswScrollTopOf(v);
    int before = TswBlockCount(v);
    utassert(before == 202 && top.itemIx > 0);
    TswPushStr(v, "\n\n[^");
    TswDraws(v);
    utassert(TswBlockCount(v) == before + 1);
    utassert(TswUnmoved(v, top));
    TswPushStr(v, "b]: Second.");
    TswDraws(v);
    utassert(TswBlockCount(v) == before && TswUnmoved(v, top));
    utassert(
        StrContains(v.State()->RenderedText().AsStr(), StrL("noted1 and2")));
    TswClose(&v);
    ArenaDelete(a);
}

// state.rs click interception and the reference-to-definition round trip.
static void FootnoteClicksRevealTheirTargetAndReturn() {
    Arena* a = ArenaNew();
    StrBuilder text(a);
    text.Append(StrL("Intro.\n\nNoted[^n].\n\n"));
    text.Append(TswParagraphs(a, 200));
    text.Append(StrL("\n\n[^n]: The note."));
    TswView v = TswOpen(text.TakeStr().s, TswContainer::Scrollable);
    v.Root()->listenForLinks = true;
    TestDraw(v.win);
    auto clickLink = [&]() {
        for (const HitRect& hit : v.win->paint.hits) {
            if (hit.cursor == CursorKind::Pointer && hit.listener.IsValid()) {
                TestSimulateClick(v.win,
                                  {hit.bounds.CenterX(), hit.bounds.CenterY()});
                return true;
            }
        }
        return false;
    };
    utassert(clickLink());
    TswDraws(v);
    utassert(!TswPending(v) && TswScrollTopOf(v).itemIx > 190);
    utassert(clickLink());
    TswDraws(v);
    utassert(!TswPending(v) && TswScrollTopOf(v).itemIx <= 1);
    utassert(v.Root()->linkClicks == 0 && v.Root()->otherLinkClicks == 0);
    TswClose(&v);
    ArenaDelete(a);
}

// state.rs a_scrollable_view_scrolls_to_an_offscreen_block
static void AScrollableViewScrollsToAnOffscreenBlock() {
    Arena* a = ArenaNew();
    TswView v = TswOpen(TswParagraphs(a, 200).s, TswContainer::Scrollable);
    TswReveal(v, "paragraph 150");
    utassert(!TswPending(v));
    TswScrollTop top = TswScrollTopOf(v);
    utassert(top.itemIx >= 140 && top.itemIx <= 150);

    TswReveal(v, "paragraph 3");
    utassert(!TswPending(v));
    utassert(TswScrollTopOf(v).itemIx <= 3);
    TswClose(&v);
    ArenaDelete(a);
}

// state.rs an_append_adding_blocks_keeps_the_scroll_position
static void AnAppendAddingBlocksKeepsTheScrollPositionInAWindow() {
    Arena* a = ArenaNew();
    TswView v = TswOpen(TswParagraphs(a, 200).s, TswContainer::Scrollable);
    TswReveal(v, "paragraph 100");
    TswScrollTop top = TswScrollTopOf(v);
    utassert(top.itemIx > 0);

    TswPushStr(v, "\n\nparagraph 200");
    TestRunUntilParked(v.app);
    TestDraw(v.win);
    utassert(TswBlockCount(v) == 201);
    utassert(TswUnmoved(v, top));
    TswClose(&v);
    ArenaDelete(a);
}

// state.rs a_scrollable_view_scrolls_to_a_line_inside_a_long_paragraph
static void AScrollableViewScrollsToALineInsideALongParagraph() {
    Arena* a = ArenaNew();
    Str words = TswWords(a, 400);
    for (bool inheritColor : {false, true}) {
        TswView v = TswOpen(words.s, TswContainer::Scrollable);
        TextViewDefaults::New()
            .WithInheritTextColor(inheritColor)
            .Install(v.app);
        Span target = TswFind(v, "w390");
        TswRequestRange(v, target);
        TestDraw(v.win);
        utassert(!TswPending(v));
        TswScrollTop top = TswScrollTopOf(v);
        utassert(top.itemIx == 0);
        utassert(top.offsetInItem > 100.f);
        TswRequestRange(v, target);
        TestDraw(v.win);
        utassert(TswUnmoved(v, top));
        TswClose(&v);
    }
    ArenaDelete(a);
}

// state.rs revealing_a_visible_line_does_not_scroll
static void RevealingAVisibleLineDoesNotScroll() {
    Arena* a = ArenaNew();
    TswView v = TswOpen(TswWords(a, 400).s, TswContainer::Scrollable);
    TswReveal(v, "w200");
    TswScrollTop top = TswScrollTopOf(v);
    utassert(top.offsetInItem > 0.f);
    const char* words[] = {"w199", "w198", "w197", "w196"};
    for (const char* word : words) {
        TswReveal(v, word);
        utassert(TswUnmoved(v, top));
    }
    TswClose(&v);
    ArenaDelete(a);
}

// state.rs an_enclosing_list_scrolls_to_a_line_of_a_fit_content_view: the
// view asks for its line through request_autoscroll, and the list it is an
// item of scrolls to it.
static void AnEnclosingListScrollsToALineOfAFitContentView() {
    Arena* a = ArenaNew();
    TswView v = TswOpen(TswWords(a, 400).s, TswContainer::List);
    TswRequestRange(v, TswFind(v, "w390"));
    TestDraw(v.win);
    utassert(!TswPending(v));
    TswRoot* root = v.Root();
    int item = 0;
    float into = 0;
    VirtualListLogicalFromPixel(root->listSizes, 2, 0, root->listHandle.offset,
                                &item, &into);
    utassert(item == 1);
    utassert(into > 100.f);
    TswClose(&v);
    ArenaDelete(a);
}

// state.rs on_reveal_scrolls_a_container_that_ignores_scroll_requests
static void OnRevealScrollsAContainerThatIgnoresScrollRequests() {
    Arena* a = ArenaNew();
    TswView v = TswOpen(TswWords(a, 400).s, TswContainer::Div);
    TswReveal(v, "w390");
    utassert(!TswPending(v));
    // Rust's handle offset is negative-down: offset().y < -100.
    utassert(v.Root()->divScrollY > 100.f);
    TswClose(&v);
    ArenaDelete(a);
}

// state.rs a_reveal_that_cannot_be_shown_gives_up
static void ARevealThatCannotBeShownGivesUp() {
    Arena* a = ArenaNew();
    TswView v = TswOpen(TswWords(a, 4000).s, TswContainer::Fixed);
    TswReveal(v, "w3990");
    utassert(TswPending(v));
    for (int i = 0; i < 10; i++) {
        TestDraw(v.win);
    }
    utassert(!TswPending(v));
    TswClose(&v);
    ArenaDelete(a);
}

// state.rs a_reveal_not_carried_out_in_time_is_dropped
static void ARevealNotCarriedOutInTimeIsDropped() {
    Arena* a = ArenaNew();
    TswView v = TswOpen(TswParagraphs(a, 200).s, TswContainer::Scrollable);
    TswRequestRange(v, TswFind(v, "paragraph 150"));
    // The clock moves inside the update, before its flush draws the frame
    // the request asked for: the harness's advance runs until parked and
    // would draw it first, so the invalidation is held back across it.
    uint64_t held = v.win->invalidations;
    v.win->invalidations = 0;
    TestAdvanceClock(v.app, 2000);
    v.win->invalidations += held;
    TestFlushEffects(v.app);
    TestDraw(v.win);
    utassert(!TswPending(v));
    utassert(TswScrollTopOf(v).itemIx == 0);
    TswClose(&v);
    ArenaDelete(a);
}

// state.rs an_empty_range_reveals_its_line: not ported — it reveals w391 as
// a position on the line w390 was just scrolled onto, which is where Rust's
// font breaks the 200-pixel lines; with this platform's font w391 starts the
// next line, below the viewport, so the reveal scrolls by that line. The same
// rule, a position on a visible line, is the next test's end of the text.

// state.rs a_position_after_the_last_character_reveals_its_line
static void APositionAfterTheLastCharacterRevealsItsLine() {
    Arena* a = ArenaNew();
    TswView v = TswOpen(TswWords(a, 400).s, TswContainer::Scrollable);
    TswReveal(v, "w399");
    TswScrollTop top = TswScrollTopOf(v);
    utassert(top.offsetInItem > 1000.f);
    // The end of the text, on the visible last line.
    Span last = TswFind(v, "w399");
    TswRequestRange(v, Span{last.end, last.end});
    TswDraws(v);
    utassert(TswUnmoved(v, top));
    TswClose(&v);
    ArenaDelete(a);
}

// reveal_at: reveal `range` of the current text and draw a few frames.
static void TswRevealAt(const TswView& v, Span range) {
    TswRequestRange(v, range);
    TswDraws(v);
}

// state.rs the_end_of_the_text_and_its_separators_reveal_the_last_line
static void TheEndOfTheTextAndItsSeparatorsRevealTheLastLine() {
    Arena* a = ArenaNew();
    TswView v = TswOpen(TswWords(a, 400).s, TswContainer::Scrollable);
    TswReveal(v, "w399");
    TswScrollTop top = TswScrollTopOf(v);
    utassert(top.offsetInItem > 1000.f);
    // The end of the text, after the separator that ends the block.
    int n = v.State()->RenderedText().Len();
    TswRevealAt(v, Span{n, n});
    utassert(TswUnmoved(v, top));
    // Only that separator.
    TswRevealAt(v, Span{n - 1, n});
    utassert(TswUnmoved(v, top));

    StrBuilder code(a);
    code.Append(StrL("```\n"));
    code.Append(TswJoin(a, "line %d", 200, "\n"));
    code.Append(StrL("\n```"));
    TswSetText(v, code.TakeStr());
    TestRunUntilParked(v.app);
    TswReveal(v, "line 199");
    top = TswScrollTopOf(v);
    utassert(top.offsetInItem > 1000.f);
    n = v.State()->RenderedText().Len();
    TswRevealAt(v, Span{n, n});
    utassert(TswUnmoved(v, top));
    TswClose(&v);
    ArenaDelete(a);
}

// state.rs the_end_of_a_block_above_reveals_its_last_line
static void TheEndOfABlockAboveRevealsItsLastLine() {
    Arena* a = ArenaNew();
    StrBuilder markdown(a);
    markdown.Append(TswWords(a, 400));
    markdown.Append(StrL("\n\n"));
    markdown.Append(TswJoin(a, "v%d", 400, " "));
    TswView v = TswOpen(markdown.TakeStr().s, TswContainer::Scrollable);
    TswReveal(v, "v399");
    utassert(TswScrollTopOf(v).itemIx == 1);
    // The end of the first paragraph, on the separator after it.
    int end = TswFind(v, "w399").end;
    TswRevealAt(v, Span{end, end});
    utassert(!TswPending(v));
    TswScrollTop top = TswScrollTopOf(v);
    utassert(top.itemIx == 0);
    utassert(top.offsetInItem > 1000.f);
    TswClose(&v);
    ArenaDelete(a);
}

// state.rs an_empty_view_has_nothing_to_reveal
static void AnEmptyViewHasNothingToReveal() {
    TswView v = TswOpen("", TswContainer::Window);
    utassert(v.State()->RevealRange(Span{0, 0}, v.app, v.win).IsOk());
    utassert(!TswPending(v));
    TswClose(&v);
}

// state.rs revealing_a_visible_block_does_not_scroll
static void RevealingAVisibleBlockDoesNotScroll() {
    Arena* a = ArenaNew();
    StrBuilder markdown(a);
    markdown.Append(TswWords(a, 400));
    markdown.Append(StrL("\n\n<div>html</div>\n\n"));
    markdown.Append(TswWords(a, 400));
    TswView v = TswOpen(markdown.TakeStr().s, TswContainer::Scrollable);
    TswReveal(v, "html");
    // Still in view a little further down.
    v.State()->scrollY += 30.f;
    TestDraw(v.win);
    TswScrollTop top = TswScrollTopOf(v);
    TswReveal(v, "html");
    utassert(TswUnmoved(v, top));
    TswClose(&v);
    ArenaDelete(a);
}

// state.rs a_line_of_an_inline_flow_counts_as_shown_once_scrolled_to
static void ALineOfAnInlineFlowCountsAsShownOnceScrolledTo() {
    // Inline code every tenth word, so the rows are taller than the body
    // line and land between pixels.
    Arena* a = ArenaNew();
    StrBuilder markdown(a);
    for (int ix = 0; ix < 400; ix++) {
        if (ix > 0) {
            markdown.AppendChar(' ');
        }
        markdown.Append(Str(ix % 10 == 0 ? fmt("`c%d`", ix) : fmt("w%d", ix)));
    }
    TswView v = TswOpen(markdown.TakeStr().s, TswContainer::Scrollable);
    TswReveal(v, "c390");
    utassert(!TswPending(v));
    utassert(TswScrollTopOf(v).offsetInItem > 1000.f);
    TswClose(&v);
    ArenaDelete(a);
}

// state.rs a_range_starting_on_a_line_break_reveals_the_next_line
static void ARangeStartingOnALineBreakRevealsTheNextLine() {
    Arena* a = ArenaNew();
    StrBuilder code(a);
    code.Append(StrL("```\n"));
    code.Append(TswJoin(a, "line %d", 200, "\n"));
    code.Append(StrL("\n```"));
    TswView v = TswOpen(code.TakeStr().s, TswContainer::Scrollable);
    TswReveal(v, "\nline 190");
    utassert(!TswPending(v));
    utassert(TswScrollTopOf(v).offsetInItem > 1000.f);
    TswClose(&v);
    ArenaDelete(a);
}

// state.rs a_range_starting_on_a_line_break_in_an_inline_flow_reveals_the_
// next_line
static void ARangeStartingOnALineBreakInAnInlineFlowRevealsTheNextLine() {
    // Inline code lays the paragraph out as an inline flow.
    Arena* a = ArenaNew();
    TswView v = TswOpen(TswJoin(a, "line %d `code`", 200, "\\\n").s,
                        TswContainer::Scrollable);
    TswReveal(v, "\nline 190");
    utassert(!TswPending(v));
    utassert(TswScrollTopOf(v).offsetInItem > 1000.f);
    TswClose(&v);
    ArenaDelete(a);
}

// state.rs a_reveal_is_dropped_when_its_text_before_it_changes
static void ARevealIsDroppedWhenItsTextBeforeItChanges() {
    Arena* a = ArenaNew();
    TswView v = TswOpen(TswParagraphs(a, 200).s, TswContainer::Scrollable);
    const char* target = "first words then the target";
    StrBuilder markdown(a);
    markdown.Append(Str(target));
    markdown.Append(StrL("\n\n"));
    markdown.Append(TswParagraphs(a, 200));
    Str text = markdown.TakeStr();
    TswSetText(v, text);
    TestRunUntilParked(v.app);

    // Appending to its paragraph keeps it.
    TswRequestRange(v, TswFind(v, "target"));
    StrBuilder more(a);
    more.Append(StrL("first words then the target and more"));
    more.Append(Str(text.s + strlen(target), len(text) - (int)strlen(target)));
    v.State()->SetText(more.TakeStr(), v.app, v.win);
    utassert(TswPending(v));
    TswFlush(v);
    // An edit before it in its paragraph drops it.
    TswRequestRange(v, TswFind(v, "target"));
    StrBuilder edited(a);
    edited.Append(StrL("first WORDS then the target"));
    edited
        .Append(Str(text.s + strlen(target), len(text) - (int)strlen(target)));
    v.State()->SetText(edited.TakeStr(), v.app, v.win);
    // Rust drops it inside set_text; here the reveal is carried to the new
    // text when its parse lands, which is the render the update's flush
    // draws (port-status.md "TextView range highlights land with the
    // render").
    TswFlush(v);
    utassert(!TswPending(v));
    TswClose(&v);
    ArenaDelete(a);
}

// state.rs a_clamped_view_does_not_reveal. Rust's view is the second row of
// an application list it would scroll; this tree's container that follows a
// fit-content view is a scroller listening to OnReveal, which is what is
// checked to stay where it is.
static void AClampedViewDoesNotRevealInAWindow() {
    Arena* a = ArenaNew();
    TswView v = TswOpen(TswWords(a, 400).s, TswContainer::Clamped);
    TswReveal(v, "w390");
    utassert(!TswPending(v));
    utassert(v.Root()->divScrollY == 0.f);
    TswClose(&v);
    ArenaDelete(a);
}

// state.rs text_outside_every_block_reveals_its_block
static void TextOutsideEveryBlockRevealsItsBlock() {
    Arena* a = ArenaNew();
    StrBuilder markdown(a);
    markdown.Append(TswParagraphs(a, 100));
    markdown.Append(StrL("\n\n<div>html text</div>"));
    TswView v = TswOpen(markdown.TakeStr().s, TswContainer::Scrollable);
    TswReveal(v, "html text");
    utassert(!TswPending(v));
    utassert(TswScrollTopOf(v).itemIx >= 90);
    TswClose(&v);
    ArenaDelete(a);
}

// state.rs a_reveal_follows_its_text_past_an_edit_before_it
static void ARevealFollowsItsTextPastAnEditBeforeIt() {
    Arena* a = ArenaNew();
    TswView v = TswOpen(TswParagraphs(a, 200).s, TswContainer::Scrollable);
    // An inserted paragraph moves the target down one block.
    TswRequestRange(v, TswFind(v, "paragraph 150"));
    StrBuilder inserted(a);
    inserted.Append(StrL("inserted\n\n"));
    inserted.Append(TswParagraphs(a, 200));
    v.State()->SetText(inserted.TakeStr(), v.app, v.win);
    utassert(TswPending(v));
    TswFlush(v);
    TswDraws(v);
    utassert(!TswPending(v));
    TswScrollTop top = TswScrollTopOf(v);
    utassert(top.itemIx >= 141 && top.itemIx <= 151);

    // A reveal whose text changed is dropped.
    TswRequestRange(v, TswFind(v, "paragraph 150"));
    Str changed = TswParagraphs(a, 200);
    char* at = strstr((char*)changed.s, "paragraph 150");
    StrBuilder replaced(a);
    replaced.Append(Str(changed.s, (int)(at - changed.s)));
    replaced.Append(StrL("changed"));
    replaced.Append(Str(at + strlen("paragraph 150")));
    v.State()->SetText(replaced.TakeStr(), v.app, v.win);
    // Rust drops it inside set_text; here the reveal is carried to the new
    // text when its parse lands, which is the render the update's flush
    // draws (port-status.md "TextView range highlights land with the
    // render").
    TswFlush(v);
    utassert(!TswPending(v));
    TswClose(&v);
    ArenaDelete(a);
}

// state.rs malformed_ranges_and_html_views_are_rejected
static void MalformedRangesAndHtmlViewsAreRejectedInAWindow() {
    TswView v = TswOpen("first\n\nsecond", TswContainer::Window);
    utassert(v.State()->RevealRange(Span{5, 3}, v.app, v.win) ==
             RangeHighlightError::InvalidRange(0));
    utassert(v.State()->RevealRange(Span{0, 100}, v.app, v.win) ==
             RangeHighlightError::InvalidRange(0));
    utassert(v.State()->RevealRange(Span{0, 5}, v.app, v.win).IsOk());
    TswClose(&v);

    TswView html = TswOpen("<p>one</p>", TswContainer::Window, true);
    utassert(html.State()->RevealRange(Span{0, 3}, html.app, html.win) ==
             RangeHighlightError::Unsupported());
    TswClose(&html);
}

// text_view.rs copy_before_paint. The gesture updates the window selection
// against the last completed frame. Copy reads that, with no paint between
// the move and the read. A full replacement copies nothing until its parse
// commits, including a drag over the document still on screen.
static void RawMouse(Window* win, PlatformInputKind kind, Point p,
                     bool pressed) {
    PlatformInput in = {};
    in.kind = kind;
    if (kind == PlatformInputKind::MouseDown) {
        in.mouseDown.button = MouseButton::Left;
        in.mouseDown.x = p.x;
        in.mouseDown.y = p.y;
        in.mouseDown.clickCount = 1;
    } else if (kind == PlatformInputKind::MouseUp) {
        in.mouseUp.button = MouseButton::Left;
        in.mouseUp.x = p.x;
        in.mouseUp.y = p.y;
        in.mouseUp.clickCount = 1;
    } else {
        in.mouseMove.x = p.x;
        in.mouseMove.y = p.y;
        in.mouseMove.pressed = pressed;
        in.mouseMove.pressedButton = MouseButton::Left;
    }
    TestDispatchInputRaw(win, in);
}

struct TswEnds {
    Point start = {};
    Point firstEnd = {};
    Point last = {};
    bool ok = false;
};

static TswEnds TswRowEnds(Window* win) {
    TswEnds ends;
    const TextHit* first = nullptr;
    const TextHit* firstLine = nullptr;
    const TextHit* last = nullptr;
    for (int i = 0; i < len(win->paint.texts); i++) {
        const TextHit& hit = win->paint.texts[i];
        if (hit.atom || hit.blockPlugin || !hit.text.s || len(hit.text) <= 0) {
            continue;
        }
        if (!first) {
            first = &hit;
            firstLine = &hit;
        }
        if (hit.bounds.y < first->bounds.y + first->bounds.h) {
            firstLine = &hit;
        }
        last = &hit;
    }
    if (!first || !firstLine || !last) {
        return ends;
    }
    ends.ok = true;
    ends.start = {first->bounds.x + 0.1f,
                  first->bounds.y + first->bounds.h * 0.5f};
    ends.firstEnd = {firstLine->bounds.Right() - 0.1f,
                     firstLine->bounds.y + firstLine->bounds.h * 0.5f};
    ends.last = {last->bounds.Right() - 0.1f,
                 last->bounds.y + last->bounds.h * 0.5f};
    return ends;
}

static Str TswCopy(Arena* a, const TswView& v) {
    const int cap = 256 * 1024;
    char* buf = (char*)Alloc(a, cap);
    int n = TextSelection::SelectedText(v.win, v.app, buf, cap);
    if (n < 0) {
        n = 0;
    }
    return Str(buf, n);
}

static const char kCopyMd[] =
    "\u4e2d\u6587 **caf\u00e9**\n\n\u03b2eta `\u2009code\u2009`\n\n\u7d42\u308f"
    "\u308a";

static void ANewRangeCopiesBeforeItsFirstSelectionPaint() {
    TswView v = TswOpen(kCopyMd, TswContainer::Window);
    TestDraw(v.win);
    TswEnds ends = TswRowEnds(v.win);
    utassert(ends.ok);
    Arena* a = ArenaNew();
    RawMouse(v.win, PlatformInputKind::MouseDown, ends.start, false);
    RawMouse(v.win, PlatformInputKind::MouseMove, ends.last, true);
    Str got = StrTrimAscii(TswCopy(a, v));
    utassert(base::StrContains(got, StrL("\u4e2d\u6587")));
    utassert(base::StrContains(got, StrL("caf\u00e9")));
    utassert(base::StrContains(got, StrL("\u03b2eta")));
    utassert(base::StrContains(got, StrL("\u7d42\u308f\u308a")));
    char buf[4096];
    int n = v.State()->SelectedText(v.win, buf, (int)sizeof(buf));
    utassert(n > 0 &&
             base::StrContains(Str(buf, n), StrL("\u7d42\u308f\u308a")));
    ArenaDelete(a);
    TswClose(&v);
}

static void AnEstablishedRangeExtendsAndRetractsWithoutPaint() {
    TswView v = TswOpen(kCopyMd, TswContainer::Window);
    TestDraw(v.win);
    TswEnds ends = TswRowEnds(v.win);
    utassert(ends.ok);
    Arena* a = ArenaNew();
    RawMouse(v.win, PlatformInputKind::MouseDown, ends.start, false);
    RawMouse(v.win, PlatformInputKind::MouseMove, ends.firstEnd, true);
    TestDraw(v.win);
    Str first = StrTrimAscii(TswCopy(a, v));
    utassert(base::StrContains(first, StrL("caf\u00e9")));
    utassert(!base::StrContains(first, StrL("\u7d42\u308f\u308a")));
    RawMouse(v.win, PlatformInputKind::MouseMove, ends.last, true);
    Str full = StrTrimAscii(TswCopy(a, v));
    utassert(base::StrContains(full, StrL("\u7d42\u308f\u308a")));
    RawMouse(v.win, PlatformInputKind::MouseMove, ends.firstEnd, true);
    Str back = StrTrimAscii(TswCopy(a, v));
    utassert(base::StrContains(back, StrL("caf\u00e9")));
    utassert(!base::StrContains(back, StrL("\u7d42\u308f\u308a")));
    ArenaDelete(a);
    TswClose(&v);
}

static void SourceCopyProjectsTheCurrentRangeWithoutPaint() {
    TswView v = TswOpen(kCopyMd, TswContainer::Window);
    v.State()->SetSelectionFormat(gpui::SelectionFormat::Source, v.app, v.win);
    TestDraw(v.win);
    TswEnds ends = TswRowEnds(v.win);
    utassert(ends.ok);
    Arena* a = ArenaNew();
    RawMouse(v.win, PlatformInputKind::MouseDown, ends.start, false);
    RawMouse(v.win, PlatformInputKind::MouseMove, ends.firstEnd, true);
    Str first = TswCopy(a, v);
    utassert(base::StrContains(first, StrL("**caf\u00e9**")));
    utassert(!base::StrContains(first, StrL("\u7d42\u308f\u308a")));
    RawMouse(v.win, PlatformInputKind::MouseMove, ends.last, true);
    Str full = TswCopy(a, v);
    utassert(base::StrContains(full, StrL("**caf\u00e9**")));
    utassert(base::StrContains(full, StrL("`")));
    utassert(base::StrContains(full, StrL("\u7d42\u308f\u308a")));
    RawMouse(v.win, PlatformInputKind::MouseMove, ends.firstEnd, true);
    Str back = TswCopy(a, v);
    utassert(!base::StrContains(back, StrL("\u7d42\u308f\u308a")));
    ArenaDelete(a);
    TswClose(&v);
}

static void ABlankGestureDoesNotReuseThePreviousRange() {
    TswView v = TswOpen(kCopyMd, TswContainer::Window);
    TestDraw(v.win);
    TswEnds ends = TswRowEnds(v.win);
    utassert(ends.ok);
    Arena* a = ArenaNew();
    RawMouse(v.win, PlatformInputKind::MouseDown, ends.start, false);
    RawMouse(v.win, PlatformInputKind::MouseMove, ends.last, true);
    utassert(base::StrContains(TswCopy(a, v), StrL("\u7d42\u308f\u308a")));
    RawMouse(v.win, PlatformInputKind::MouseUp, ends.last, false);
    Point blank = {ends.firstEnd.x + 20.f, ends.firstEnd.y};
    RawMouse(v.win, PlatformInputKind::MouseDown, blank, false);
    RawMouse(v.win, PlatformInputKind::MouseMove,
             Point{blank.x + 40.f, blank.y}, true);
    utassert(!base::StrContains(TswCopy(a, v), StrL("\u7d42\u308f\u308a")));
    ArenaDelete(a);
    TswClose(&v);
}

static void ReplacingSourceCannotReprojectOldContent() {
    for (int large = 0; large < 2; large++) {
        TswView v = TswOpen(kCopyMd, TswContainer::Window);
        v.State()->SetSelectionFormat(large ? gpui::SelectionFormat::Source
                                            : gpui::SelectionFormat::Plain,
                                      v.app, v.win);
        TestDraw(v.win);
        TswEnds ends = TswRowEnds(v.win);
        utassert(ends.ok);
        Arena* a = ArenaNew();
        RawMouse(v.win, PlatformInputKind::MouseDown, ends.start, false);
        RawMouse(v.win, PlatformInputKind::MouseMove, ends.last, true);
        utassert(len(StrTrimAscii(TswCopy(a, v))) > 0);
        Str replacement = StrL("replacement");
        if (large) {
            StrBuilder sb(a);
            for (int i = 0; i < 500; i++) {
                sb.Append(StrL("replacement "));
            }
            replacement = sb.TakeStr();
        }
        v.State()->SetText(replacement, v.app, v.win);
        char buf[64];
        utassert(v.State()->SelectedText(v.win, buf, (int)sizeof(buf)) == 0);
        utassert(len(TswCopy(a, v)) == 0);
        // A large parse is still pending. The previous document is what a
        // hit test sees, and it must not come back onto the clipboard.
        if (large) {
            RawMouse(v.win, PlatformInputKind::MouseDown, ends.start, false);
            RawMouse(v.win, PlatformInputKind::MouseMove, ends.last, true);
            utassert(v.State()
                         ->SelectedText(v.win, buf, (int)sizeof(buf)) == 0);
            utassert(len(TswCopy(a, v)) == 0);
        }
        ArenaDelete(a);
        TswClose(&v);
    }
}

static void ScrollingBeforePaintKeepsTheCompletedFrame() {
    TswView v = TswOpen(
        "alpha beta gamma delta epsilon zeta "
        "alpha beta gamma delta epsilon zeta",
        TswContainer::Scrollable);
    TestDraw(v.win);
    utassert(len(v.win->paint.texts) > 0);
    const TextHit* hit = nullptr;
    for (int i = 0; i < len(v.win->paint.texts); i++) {
        const TextHit& h = v.win->paint.texts[i];
        if (h.text.s && len(h.text) >= 5 && !h.atom && !h.blockPlugin) {
            hit = &h;
            break;
        }
    }
    utassert(hit != nullptr);
    float ox = 0;
    float oy = 0;
    float oh = 0;
    utassert(TextPointAt(&v.win->paint, hit->text, hit->font,
                         hit->maxW > 0 ? hit->maxW : hit->bounds.w, hit->wrap,
                         5, &ox, &oy, &oh));
    Point start = {hit->bounds.x + 0.1f, hit->bounds.y + oh * 0.5f};
    Point end = {hit->bounds.x + ox, hit->bounds.y + oy + oh * 0.5f};
    RawMouse(v.win, PlatformInputKind::MouseDown, start, false);
    RawMouse(v.win, PlatformInputKind::MouseMove, end, true);
    TestDraw(v.win);
    Arena* a = ArenaNew();
    Str before = StrDup(StrTrimAscii(TswCopy(a, v)));
    utassert(base::StrContains(before, StrL("alpha")));
    utassert(!base::StrContains(before, StrL("gamma")));
    v.State()->scrollY = 80;
    Str after = StrTrimAscii(TswCopy(a, v));
    utassert(StrEq(after, before));
    StrFree(before);
    ArenaDelete(a);
    TswClose(&v);
}

// text_view.rs virtualized_flow_retains_its_source_owned_partial_anchor.
static void ScrollingKeepsAnInlineCodeSelectionAnchor() {
    Arena* a = ArenaNew();
    Str tail = TswJoin(a, "row %03d caf\u00e9", 180, "\n\n");
    Str middle = StrL("## Unseen *middle*\n\n---\n\n");
    Str markdown = StrDup(a, fmt("PREFIX `code` suffix\n\n%s%s", middle, tail));
    const gpui::SelectionFormat formats[] = {gpui::SelectionFormat::Plain,
                                             gpui::SelectionFormat::Source};
    for (gpui::SelectionFormat format : formats) {
        TswView v = TswOpen(markdown.s, TswContainer::Scrollable);
        v.State()->SetSelectionFormat(format, v.app, v.win);
        TestDraw(v.win);
        const TextHit* code = HitContaining(v.win, "code");
        const TextHit* suffix = HitContaining(v.win, "suffix");
        utassert(code && suffix);
        if (code && suffix) {
            Point start = TextHitCaretPoint(&v.win->paint, *code, 0, false);
            Point end = TextHitCaretPoint(&v.win->paint, *suffix,
                                          len(suffix->text), true);
            start.x += 0.1f;
            end.x -= 0.1f;
            RawMouse(v.win, PlatformInputKind::MouseDown, start, false);
            RawMouse(v.win, PlatformInputKind::MouseMove, end, true);
            TestDraw(v.win);
            utassert(!HitContaining(v.win, "row 179"));
            TswReveal(v, "row 179");
            code = HitContaining(v.win, "code");
            utassert(!code);
            utassert(!HitContaining(v.win, "row 090"));
            const TextHit* last = HitContaining(v.win, "row 179");
            utassert(last && last->contentMask
                                 .Contains({last->bounds.CenterX(),
                                            last->bounds.CenterY()}));
            if (last) {
                end = TextHitCaretPoint(&v.win->paint, *last, len(last->text),
                                        true);
                end.x -= 0.1f;
                RawMouse(v.win, PlatformInputKind::MouseMove, end, true);
                Str expected =
                    format == gpui::SelectionFormat::Source
                        ? Str(fmt("`code` suffix\n\n%s%s", middle, tail))
                        : Str(fmt("code suffix\nUnseen middle\n%s",
                                  TswJoin(a, "row %03d caf\u00e9", 180, "\n")));
                Str copy = StrTrimAscii(TswCopy(a, v));
                utassert(StrEq(copy, expected));
                TestDraw(v.win);
                utassert(!HitContaining(v.win, "row 090"));
                utassert(StrEq(StrTrimAscii(TswCopy(a, v)), expected));
                TswReveal(v, "PREFIX");
                suffix = HitContaining(v.win, "suffix");
                utassert(suffix && !HitContaining(v.win, "row 179"));
                if (suffix) {
                    end = TextHitCaretPoint(&v.win->paint, *suffix,
                                            len(suffix->text), true);
                    end.x -= 0.1f;
                    RawMouse(v.win, PlatformInputKind::MouseMove, end, true);
                    utassert(StrEq(StrTrimAscii(TswCopy(a, v)),
                                   format == gpui::SelectionFormat::Source
                                       ? StrL("`code` suffix")
                                       : StrL("code suffix")));
                }
            }
        }
        TswClose(&v);
    }
    ArenaDelete(a);
}

static void BackwardWordDragKeepsAnOffscreenAnchor() {
    Arena* a = ArenaNew();
    Str markdown = TswJoin(a, "item %03d suffix", 120, "\n\n");
    TswView view = TswOpen(markdown.s, TswContainer::Scrollable);
    TswReveal(view, "item 119");
    const TextHit* last = HitContaining(view.win, "item 119");
    utassert(last);
    if (last) {
        Point anchor = TextHitCaretPoint(&view.win->paint, *last,
                                         len(StrL("item 119 su")), false);
        anchor.x += 0.1f;
        TestSimulateMouseDown(view.win, anchor, MouseButton::Left, {}, 2);
        utassert(StrEq(StrTrimAscii(TswCopy(a, view)), "suffix"));
        TswReveal(view, "item 000");
        const TextHit* first = HitContaining(view.win, "item 000");
        utassert(first && !HitContaining(view.win, "item 119"));
        if (first) {
            Point end = TextHitCaretPoint(&view.win->paint, *first, 2, false);
            end.x += 0.1f;
            RawMouse(view.win, PlatformInputKind::MouseMove, end, true);
            Str expected = TswJoin(a, "item %03d suffix", 120, "\n");
            utassert(StrEq(StrTrimAscii(TswCopy(a, view)), expected));
            RawMouse(view.win, PlatformInputKind::MouseUp, end, false);
            TestDraw(view.win);
            utassert(!HitContaining(view.win, "item 060"));
            utassert(StrEq(StrTrimAscii(TswCopy(a, view)), expected));
        }
    }
    TswClose(&view);
    ArenaDelete(a);
}

static void CrossViewSelectionKeepsItsEndpointsAfterEarlierTextAppears() {
    struct View {
        Entity<TextViewState> first;
        Entity<TextViewState> last;
        bool showPrefix = false;

        static El* Render(View* self, Ctx* cx) {
            return Div(cx->a)
                ->FlexCol()
                ->Child(TextEl(cx->a, self->showPrefix
                                          ? StrL("Earlier selectable text")
                                          : Str{})
                            ->Selectable())
                ->Child(TextView::New(cx, self->first)->Selectable()->IntoEl())
                ->Child(TextView::New(cx, self->last)->Selectable()->IntoEl());
        }
    };
    App* app = TestAppNew();
    auto view = EntityNew<View>(app);
    View* host = view.Get(app);
    host->first = TextViewState::Markdown(app, StrL("**alpha one**"));
    host->last = TextViewState::Markdown(app, StrL("`beta two`"));
    Window* win = TestWindowOpen(app, view, 320, 200);
    TestRunUntilParked(app);
    TestDraw(win);
    const TextHit* first = HitContaining(win, "alpha");
    const TextHit* last = HitContaining(win, "beta");
    utassert(first && last);
    if (first && last) {
        Point start = TextHitCaretPoint(&win->paint, *first, 2, false);
        Point end = TextHitCaretPoint(&win->paint, *last, 4, true);
        start.x += 0.1f;
        end.x -= 0.1f;
        RawMouse(win, PlatformInputKind::MouseDown, start, false);
        RawMouse(win, PlatformInputKind::MouseMove, end, true);
        TestDraw(win);
        char text[128];
        int count = WindowSelectionText(win, text, dimofi(text));
        Str before = StrDup(Str(text, count));
        utassert(StrStartsWith(StrTrimAscii(before), "pha one"));
        utassert(StrEndsWith(StrTrimAscii(before), "beta"));

        host->showPrefix = true;
        TestDraw(win);
        count = WindowSelectionText(win, text, dimofi(text));
        utassert(StrEq(Str(text, count), before));
        RawMouse(win, PlatformInputKind::MouseUp, end, false);
        StrFree(before);
    }
    TestAppFree(app);
}

static void LocalSelectionKeepsTheNeighborVirtualizedUntilTheDragReachesIt() {
    struct View {
        Entity<TextViewState> first;
        Entity<TextViewState> neighbor;

        static El* Render(View* self, Ctx* cx) {
            return Div(cx->a)
                ->FlexCol()
                ->Child(TextView::New(cx, self->first)->Selectable()->IntoEl())
                ->Child(Div(cx->a)->W(220)->H(90)->Child(
                    TextView::New(cx, self->neighbor)
                        ->Selectable()
                        ->Scrollable()
                        ->IntoEl()));
        }
    };
    App* app = TestAppNew();
    Arena* arena = ArenaNew();
    auto view = EntityNew<View>(app);
    View* host = view.Get(app);
    host->first = TextViewState::Markdown(app, StrL("start local text"));
    host->neighbor = TextViewState::Markdown(
        app, TswJoin(arena, "neighbor %03d", 120, "\n\n"));
    Window* win = TestWindowOpen(app, view, 320, 200);
    TestRunUntilParked(app);
    TestDraw(win);
    const TextHit* first = HitContaining(win, "start local text");
    utassert(first && !HitContaining(win, "neighbor 119"));
    if (first) {
        Point start = TextHitCaretPoint(&win->paint, *first, 0, false);
        Point localEnd = TextHitCaretPoint(&win->paint, *first, 5, true);
        start.x += 0.1f;
        localEnd.x -= 0.1f;
        RawMouse(win, PlatformInputKind::MouseDown, start, false);
        TestDraw(win);
        utassert(!HitContaining(win, "neighbor 119"));
        RawMouse(win, PlatformInputKind::MouseMove, localEnd, true);
        TestDraw(win);
        utassert(!HitContaining(win, "neighbor 119"));
        char text[128];
        int count = WindowSelectionText(win, text, dimofi(text));
        utassert(StrEq(StrTrimAscii(Str(text, count)), StrL("start")));
        RawMouse(win, PlatformInputKind::MouseUp, localEnd, false);
        TestDraw(win);
        utassert(!HitContaining(win, "neighbor 119"));

        RawMouse(win, PlatformInputKind::MouseDown, start, false);
        TestDraw(win);
        const TextHit* neighbor = HitContaining(win, "neighbor 000");
        utassert(neighbor);
        if (neighbor) {
            Point end = TextHitCaretPoint(&win->paint, *neighbor,
                                          len(neighbor->text), true);
            end.x -= 0.1f;
            RawMouse(win, PlatformInputKind::MouseMove, end, true);
            TestDraw(win);
            count = WindowSelectionText(win, text, dimofi(text));
            utassert(StrEq(StrTrimAscii(Str(text, count)),
                           StrL("start local text\nneighbor 000")));
            RawMouse(win, PlatformInputKind::MouseUp, end, false);
        }
    }
    ArenaDelete(arena);
    TestAppFree(app);
}

static void SelectionStartsInAnIdleVirtualizedTextView() {
    Arena* a = ArenaNew();
    TswView view = TswOpen(TswParagraphs(a, 120).s, TswContainer::Scrollable);
    TswReveal(view, "paragraph 60");
    const TextHit* hit = HitContaining(view.win, "paragraph 60");
    utassert(hit && !HitContaining(view.win, "paragraph 119"));
    if (hit) {
        Point start = TextHitCaretPoint(&view.win->paint, *hit, 2, false);
        start.x += 0.1f;
        RawMouse(view.win, PlatformInputKind::MouseDown, start, false);
        TestDraw(view.win);
        hit = HitContaining(view.win, "paragraph 60");
        utassert(hit && !HitContaining(view.win, "paragraph 119"));
        if (hit) {
            Point end = TextHitCaretPoint(&view.win->paint, *hit, 9, true);
            end.x -= 0.1f;
            RawMouse(view.win, PlatformInputKind::MouseMove, end, true);
            utassert(StrEq(StrTrimAscii(TswCopy(a, view)), StrL("ragraph")));
            TestDraw(view.win);
            utassert(!HitContaining(view.win, "paragraph 119"));
            utassert(StrEq(StrTrimAscii(TswCopy(a, view)), StrL("ragraph")));
            RawMouse(view.win, PlatformInputKind::MouseUp, end, false);
            TestDraw(view.win);
            utassert(!HitContaining(view.win, "paragraph 119"));

            view.State()->scrollY = 0;
            TestDraw(view.win);
            utassert(!HitContaining(view.win, "paragraph 60"));
            utassert(StrEq(StrTrimAscii(TswCopy(a, view)), StrL("ragraph")));
            const TextHit* first = HitContaining(view.win, "paragraph 0");
            utassert(first);
            if (first) {
                Point firstCaret =
                    TextHitCaretPoint(&view.win->paint, *first, 0, false);
                WindowSelectionPress(view.win, firstCaret.x + 0.1f,
                                     firstCaret.y, 1, true);
                TestDraw(view.win);
                Str extended = StrTrimAscii(TswCopy(a, view));
                utassert(base::StrStartsWith(extended, StrL("paragraph 0")));
                utassert(base::StrEndsWith(extended, StrL("pa")));
            }
        }
    }
    TswClose(&view);
    ArenaDelete(a);
}

static void DragAfterViewportShrinksRestoresItsAnchor() {
    Arena* a = ArenaNew();
    TswView view = TswOpen(TswParagraphs(a, 120).s, TswContainer::Scrollable);
    const TextHit* hit = HitContaining(view.win, "paragraph 2");
    utassert(hit);
    if (hit) {
        Point start = TextHitCaretPoint(&view.win->paint, *hit, 2, false);
        Point end = TextHitCaretPoint(&view.win->paint, *hit, 9, true);
        start.x += 0.1f;
        end.x -= 0.1f;
        RawMouse(view.win, PlatformInputKind::MouseDown, start, false);
        RawMouse(view.win, PlatformInputKind::MouseMove, end, true);
        view.Root()->scrollHeight = 24;
        TestDraw(view.win);
        utassert(!HitContaining(view.win, "paragraph 2"));
        utassert(StrEq(StrTrimAscii(TswCopy(a, view)), StrL("ragraph")));
        hit = HitContaining(view.win, "paragraph 0");
        utassert(hit);
        if (hit) {
            Point cursor = TextHitCaretPoint(&view.win->paint, *hit, 0, false);
            cursor.x += 0.1f;
            RawMouse(view.win, PlatformInputKind::MouseMove, cursor, true);
            RawMouse(view.win, PlatformInputKind::MouseUp, cursor, false);
            TestDraw(view.win);
            TestDraw(view.win);
            utassert(!HitContaining(view.win, "paragraph 2"));
            utassert(StrEq(StrTrimAscii(TswCopy(a, view)),
                           StrL("paragraph 0\nparagraph 1\npa")));
        }
    }
    TswClose(&view);
    ArenaDelete(a);
}

static void FinishedMultiClickSelectionStaysVirtualized() {
    Arena* a = ArenaNew();
    Str paragraphs = TswParagraphs(a, 120);
    for (int clicks = 2; clicks <= 3; clicks++) {
        TswView v = TswOpen(paragraphs.s, TswContainer::Scrollable);
        TswReveal(v, "paragraph 60");
        const TextHit* hit = HitContaining(v.win, "paragraph 60");
        utassert(hit);
        if (hit) {
            Point start = TextHitCaretPoint(&v.win->paint, *hit, 3, false);
            TestSimulateMouseDown(v.win, start, MouseButton::Left, {}, clicks);
            TestSimulateMouseUp(v.win, start, MouseButton::Left, {}, clicks);
            TestDraw(v.win);
            utassert(!HitContaining(v.win, "paragraph 119"));
            Str unit = clicks == 2 ? StrL("paragraph") : StrL("paragraph 60");
            utassert(StrEq(StrTrimAscii(TswCopy(a, v)), unit));

            v.State()->scrollY = 0;
            TestDraw(v.win);
            utassert(!HitContaining(v.win, "paragraph 60"));
            utassert(StrEq(StrTrimAscii(TswCopy(a, v)), unit));
            const TextHit* first = HitContaining(v.win, "paragraph 0");
            utassert(first);
            if (first) {
                Point at = TextHitCaretPoint(&v.win->paint, *first, 10, false);
                WindowSelectionPress(v.win, at.x + 0.1f, at.y, 1, true);
                TestDraw(v.win);
                WindowSelectionRelease(v.win);
                TestDraw(v.win);
                Str extended = StrTrimAscii(TswCopy(a, v));
                Str prefix = clicks == 2 ? StrL("0\nparagraph 1")
                                         : StrL("paragraph 0\nparagraph 1");
                utassert(StrStartsWith(extended, prefix));
                utassert(StrEndsWith(extended, unit));
                utassert(!HitContaining(v.win, "paragraph 60"));
            }
        }
        TswClose(&v);
    }
    ArenaDelete(a);
}

static void FinishedTouchSelectionKeepsOnlyVisibleHandles() {
    Arena* a = ArenaNew();
    TswView v = TswOpen(TswParagraphs(a, 120).s, TswContainer::Scrollable);
    const TextHit* first = HitContaining(v.win, "paragraph 0");
    utassert(first);
    if (first) {
        Point start = TextHitCaretPoint(&v.win->paint, *first, 3, false);
        utassert(WindowSelectionLongPressStart(v.win, start.x, start.y));
        TestDraw(v.win);
        TswReveal(v, "paragraph 60");
        const TextHit* last = HitContaining(v.win, "paragraph 60");
        utassert(last);
        if (last) {
            Point end =
                TextHitCaretPoint(&v.win->paint, *last, len(last->text), true);
            WindowSelectionDrag(v.win, end.x - 0.1f, end.y);
            WindowSelectionRelease(v.win);
            TestDraw(v.win);
            utassert(!HitContaining(v.win, "paragraph 0"));
            TouchSelectionSnapshot selection;
            utassert(WindowSelectionTouchSnapshot(v.win, &selection));
            utassert(!selection.IsEdgeVisible(SelectionEdge::Start));
            utassert(selection.IsEdgeVisible(SelectionEdge::End));
            utassert(StrStartsWith(StrTrimAscii(TswCopy(a, v)),
                                   StrL("paragraph 0\n")));

            v.State()->scrollY = 0;
            TestDraw(v.win);
            utassert(!HitContaining(v.win, "paragraph 60"));
            utassert(WindowSelectionTouchSnapshot(v.win, &selection));
            utassert(selection.IsEdgeVisible(SelectionEdge::Start));
            utassert(!selection.IsEdgeVisible(SelectionEdge::End));
            first = HitContaining(v.win, "paragraph 0");
            utassert(first);
            if (first) {
                Bounds caret = selection.Edge(SelectionEdge::Start);
                Point finger = {caret.CenterX(), caret.CenterY()};
                PlatformInput down =
                    InputTouchDrag(TouchPhase::Started, finger, finger);
                WindowDispatchInput(v.win, &down);
                utassert(v.win->sel->hasTouchEdgeDrag);
                Point at = TextHitCaretPoint(&v.win->paint, *first, 3, false);
                at.x += 0.1f;
                PlatformInput move =
                    InputTouchDrag(TouchPhase::Moved, finger, at);
                PlatformInput up =
                    InputTouchDrag(TouchPhase::Ended, finger, at);
                WindowDispatchInput(v.win, &move);
                WindowDispatchInput(v.win, &up);
                TestDraw(v.win);
                TestDraw(v.win);
                Str copied = StrTrimAscii(TswCopy(a, v));
                utassert(StrStartsWith(copied, StrL("agraph 0\n")));
                utassert(StrEndsWith(copied, StrL("paragraph 60")));
                utassert(!HitContaining(v.win, "paragraph 60"));
                utassert(WindowSelectionTouchSnapshot(v.win, &selection));
                utassert(!selection.hasDragging && selection.menuOpen);
            }
        }
    }
    TswClose(&v);
    ArenaDelete(a);
}

static void FinishedTableCellSelectionStaysVirtualized() {
    Arena* a = ArenaNew();
    Str document = StrDup(a, fmt("| Header 1 | Header 2 |\n"
                                 "| --- | --- |\n"
                                 "| **Alpha** Beta | Unselected |\n\n%s",
                                 TswParagraphs(a, 120)));
    TswView v = TswOpen(document.s, TswContainer::Scrollable);
    v.State()->SetSelectionFormat(SelectionFormat::Source, v.app, v.win);
    TestDraw(v.win);
    const TextHit* cell = HitContaining(v.win, "Alpha");
    utassert(cell && cell->inCell);
    if (cell && cell->inCell) {
        Point start = TextHitCaretPoint(&v.win->paint, *cell, 2, false);
        Point end = TextHitCaretPoint(&v.win->paint, *cell, 4, true);
        RawMouse(v.win, PlatformInputKind::MouseDown, start, false);
        RawMouse(v.win, PlatformInputKind::MouseMove, end, true);
        RawMouse(v.win, PlatformInputKind::MouseUp, end, false);
        TestDraw(v.win);
        utassert(!HitContaining(v.win, "paragraph 119"));
        utassert(StrEq(StrTrimAscii(TswCopy(a, v)), StrL("**ph**")));

        TswReveal(v, "paragraph 60");
        utassert(!HitContaining(v.win, "Alpha"));
        utassert(StrEq(StrTrimAscii(TswCopy(a, v)), StrL("**ph**")));

        const TextHit* lower = HitContaining(v.win, "paragraph 60");
        utassert(lower);
        if (lower) {
            Point at = {lower->contentMask.Right() - 1, lower->bounds
                                                            .CenterY()};
            WindowSelectionPress(v.win, at.x, at.y, 1, true);
            WindowSelectionRelease(v.win);
            TestDraw(v.win);
            TestDraw(v.win);
            utassert(!HitContaining(v.win, "Alpha"));
            utassert(StrEq(StrTrimAscii(TswCopy(a, v)), StrL("**pha** Beta")));

            v.State()->scrollY = 0;
            TestDraw(v.win);
            cell = HitContaining(v.win, "Alpha");
            utassert(cell && cell->inCell && v.win->sel->hasAnchorCell);
            utassert(StrEq(StrTrimAscii(TswCopy(a, v)), StrL("**pha** Beta")));
        }
    }
    TswClose(&v);
    ArenaDelete(a);
}

static void UnicodeParagraphCopyExtendsBeforePaint() {
    Arena* built = ArenaNew();
    StrBuilder sb(built);
    for (int i = 0; i < 180; i++) {
        if (i > 0) {
            sb.Append(StrL("\n\n"));
        }
        sb.Append(Str(fmt("p%03d **caf\u00e9**", i)));
    }
    Str markdown = sb.TakeStr();
    TswView v = TswOpen(markdown.s, TswContainer::Window);
    ArenaDelete(built);
    TestSimulateResize(v.win, 800, 12000);
    TestDraw(v.win);
    TswEnds ends = TswRowEnds(v.win);
    utassert(ends.ok);
    utassert(ends.last.y > ends.start.y + 3000.f);
    Arena* a = ArenaNew();
    RawMouse(v.win, PlatformInputKind::MouseDown, ends.start, false);
    RawMouse(v.win, PlatformInputKind::MouseMove, ends.firstEnd, true);
    Str shortSel = StrTrimAscii(TswCopy(a, v));
    utassert(base::StrContains(shortSel, StrL("p000")));
    utassert(!base::StrContains(shortSel, StrL("p179")));
    TestDraw(v.win);
    RawMouse(v.win, PlatformInputKind::MouseMove, ends.last, true);
    Str full = StrTrimAscii(TswCopy(a, v));
    utassert(base::StrContains(full, StrL("p000")));
    utassert(base::StrContains(full, StrL("p179")));
    RawMouse(v.win, PlatformInputKind::MouseMove, ends.firstEnd, true);
    Str back = StrTrimAscii(TswCopy(a, v));
    utassert(base::StrContains(back, StrL("p000")));
    utassert(!base::StrContains(back, StrL("p179")));
    ArenaDelete(a);
    TswClose(&v);
}

// text_view.rs TextView::request_layout builds a themed vertical scrollbar.
static void ScrollableTextViewUsesTheBaseScrollbarTheme() {
    Arena* a = ArenaNew();
    TswView v = TswOpen(TswParagraphs(a, 20).s, TswContainer::Scrollable);
    BaseTheme theme = BaseTheme::Global(v.app);
    theme.scrollbar =
        theme.scrollbar.WithMode(ScrollbarMode::Always)
            .WithStyles(ScrollbarStyles{}
                            .Track(ScrollbarTrackStyle{}.Width(24))
                            .Thumb(ScrollbarThumbStyle{}.Width(11)));
    BaseThemeSet(v.app, theme);
    TestDraw(v.win);
    utassert(len(v.win->paint.scrolls) == 1);
    if (len(v.win->paint.scrolls) == 1) {
        ScrollRect bar = v.win->paint.scrolls[0];
        utassert(bar.barY && bar.barVisible);
        utassert(bar.mode == ScrollbarMode::Always);
        utassertnear(bar.trackWidth, 24.f);
        utassertnear(bar.thumbWidth, 11.f);
    }
    TswClose(&v);
    ArenaDelete(a);
}

// text_view.rs: triple_click_selects_a_wrapped_paragraph_*.
static void TripleClickSelectsTheWholeWrappedParagraph() {
    struct Case {
        const char* markdown;
        Str expected;
    };
    Case cases[] = {
        {"Call `foo` now, then keep typing until this paragraph wraps onto a "
         "few rows.\n\nNext paragraph.",
         StrL("Call foo now, then keep typing until this paragraph wraps onto "
              "a few rows.")},
        {"Call `foo` and **bold** then `bar` with $x2$ until this paragraph "
         "wraps onto rows.\n\nNext paragraph.",
         StrL("Call foo and bold then bar with x2 until this paragraph wraps "
              "onto rows.")},
        {"Plain words keep going until this paragraph wraps onto a few "
         "rows.\n\nNext paragraph.",
         StrL("Plain words keep going until this paragraph wraps onto a few "
              "rows.")},
    };
    Arena* extensionsArena = ArenaNew();
    MarkdownPlugin plugin;
    plugin.name = StrL("test");
    plugin.parse = &ParseFormulaText;
    plugin.renderInline = &RenderInlineMath;
    MarkdownExtensions extensions;
    extensions.Plugin(extensionsArena, plugin);
    for (const Case& test : cases) {
        TswView view = TswOpen(test.markdown, TswContainer::Narrow);
        view.Root()->extensions = &extensions;
        TswFlush(view);
        view.State()
            ->SetSelectionFormat(SelectionFormat::Plain, view.app, view.win);
        TestDraw(view.win);
        const auto& hits = view.win->paint.texts;
        utassert(len(hits) > 0);
        if (len(hits) > 0) {
            const TextHit& first = hits[0];
            Point at = {};
            if (first.paragraph) {
                for (const TextHit& run : hits) {
                    if (run.paragraph == first.paragraph &&
                        run.bounds.y > first.bounds.y + 4) {
                        at = {run.bounds.CenterX(), run.bounds.CenterY()};
                        break;
                    }
                }
            } else {
                float x = 0, y = 0, line = 0;
                for (int offset = 1; offset < len(first.text) && y <= 0;
                     offset++) {
                    if (!TextPointAt(&view.win->paint, first.text, first.font,
                                     first.maxW, true, offset, &x, &y, &line)) {
                        break;
                    }
                }
                utassert(y > 0);
                at = {first.bounds.x + x, first.bounds.y + y + line * 0.5f};
            }
            utassert(at.y > first.bounds.y + 4);
            TestSimulateMouseDown(view.win, at, MouseButton::Left, {}, 3);
            TestSimulateMouseUp(view.win, at, MouseButton::Left, {}, 3);
            TestDraw(view.win);
            Arena* a = ArenaNew();
            utassert(StrEq(StrTrimAscii(TswCopy(a, view)), test.expected));
            ArenaDelete(a);
        }
        TswClose(&view);
    }
    ArenaDelete(extensionsArena);
}

// text_view.rs: triple_click_selects_the_line_between_hard_breaks.
static void TripleClickSelectsTheLineBetweenHardBreaks() {
    const char* markdown =
        "Short first line\\\n"
        "A second line that keeps going until it wraps onto rows.\\\n"
        "Last line.";
    TswView view = TswOpen(markdown, TswContainer::Narrow);
    TswFlush(view);
    view.State()
        ->SetSelectionFormat(SelectionFormat::Plain, view.app, view.win);
    TestDraw(view.win);
    const TextHit* second = nullptr;
    for (const TextHit& hit : view.win->paint.texts) {
        if (StrContains(hit.text, StrL("second")) ||
            StrContains(hit.text, StrL("wraps"))) {
            second = &hit;
            break;
        }
    }
    utassert(second && second->hardLine);
    Point at = {second->bounds.CenterX(), second->bounds.CenterY()};
    TestSimulateMouseDown(view.win, at, MouseButton::Left, {}, 3);
    TestSimulateMouseUp(view.win, at, MouseButton::Left, {}, 3);
    TestDraw(view.win);
    Arena* a = ArenaNew();
    Str copied = StrTrimAscii(TswCopy(a, view));
    utassert(StrContains(copied, StrL("second")));
    utassert(StrContains(copied, StrL("wraps")));
    utassert(!StrContains(copied, StrL("Short")));
    utassert(!StrContains(copied, StrL("Last")));
    ArenaDelete(a);
    TswClose(&view);

    // Pieces of one hard line — code, bold, a link — select together, and
    // not the line on the other side of the break.
    TswView pieces = TswOpen(
        "first `code` line  \n"
        "second **bold** and [link](https://example.com) words",
        TswContainer::Window);
    TswFlush(pieces);
    pieces.State()
        ->SetSelectionFormat(SelectionFormat::Plain, pieces.app, pieces.win);
    TestDraw(pieces.win);
    const TextHit* code = nullptr;
    for (const TextHit& hit : pieces.win->paint.texts) {
        if (StrEq(hit.text, StrL("code"))) {
            code = &hit;
            break;
        }
    }
    utassert(code && code->hardLine);
    Point onCode = {code->bounds.CenterX(), code->bounds.CenterY()};
    TestSimulateMouseDown(pieces.win, onCode, MouseButton::Left, {}, 3);
    TestSimulateMouseUp(pieces.win, onCode, MouseButton::Left, {}, 3);
    TestDraw(pieces.win);
    Arena* pieceArena = ArenaNew();
    Str pieceText = StrTrimAscii(TswCopy(pieceArena, pieces));
    utassert(StrContains(pieceText, StrL("first")));
    utassert(StrContains(pieceText, StrL("code")));
    utassert(!StrContains(pieceText, StrL("bold")));
    utassert(!StrContains(pieceText, StrL("second")));
    ArenaDelete(pieceArena);
    TswClose(&pieces);
}

struct TextViewCursorProbe {
    bool useArrow = false;

    static El* Render(TextViewCursorProbe* self, Ctx* cx) {
        auto* text = gpui::TextView::New(
            cx, StrL("Alpha [link](https://example.org) beta"));
        if (self->useArrow) text->Cursor(CursorKind::Arrow);
        return Div(cx->a)->SizeFull()->Child(text->IntoEl());
    }
};

// inline.rs the_text_cursor_shows_over_the_text_only and
// the_text_cursor_stays_over_blank_space_during_a_drag.
static void TheTextCursorShowsOverTheTextOnly() {
    App* app = TestAppNew();
    auto view = EntityNew<TextViewCursorProbe>(app);
    Window* win = TestWindowOpen(app, view, 480, 160, 1);
    const TextHit* line = nullptr;
    for (const TextHit& hit : win->paint.texts) {
        if (StrContains(hit.text, StrL("Alpha"))) line = &hit;
    }
    utassert(line && line->bounds.w > 40.f);
    Point onText = {line->bounds.x + 4.f, line->bounds.CenterY()};
    Point pastEnd = {line->bounds.Right() - 8.f, line->bounds.CenterY()};
    // The line element is the view's width. The words are not.
    if (pastEnd.x < onText.x + 80.f) pastEnd.x = onText.x + 200.f;
    TestSimulateMouseMove(win, onText);
    utassert(win->cursor == CursorKind::IBeam);
    TestSimulateMouseMove(win, pastEnd);
    utassert(win->cursor == CursorKind::Arrow);
    TestSimulateMouseDown(win, onText);
    TestSimulateMouseMove(win, pastEnd, true);
    utassert(win->cursor == CursorKind::IBeam);
    TestSimulateMouseUp(win, pastEnd);
    utassert(win->cursor == CursorKind::Arrow);
    TestAppFree(app);
}

// text_view.rs cursor_on_text_view_replaces_hover_ibeam.
static void ATextViewMayReplaceTheHoverCursor() {
    App* app = TestAppNew();
    auto view = EntityNew<TextViewCursorProbe>(app);
    Window* win = TestWindowOpen(app, view, 300, 160, 1);
    Point alpha = {}, link = {};
    for (const TextHit& hit : win->paint.texts) {
        if (StrEq(hit.text, StrL("Alpha link beta"))) {
            alpha = {hit.bounds.x + 2.f, hit.bounds.CenterY()};
        }
    }
    for (const HitRect& hit : win->paint.hits) {
        if (hit.cursor == CursorKind::Pointer && hit.onClick.IsValid()) {
            link = {hit.bounds.CenterX(), hit.bounds.CenterY()};
        }
    }
    utassert(alpha.x > 0 && link.x > alpha.x);
    TestSimulateMouseMove(win, alpha);
    utassert(win->cursor == CursorKind::IBeam);
    view.Get(app)->useArrow = true;
    TestDraw(win);
    TestSimulateMouseMove(win, alpha);
    utassert(win->cursor == CursorKind::Arrow);
    TestSimulateMouseMove(win, link);
    utassert(win->cursor == CursorKind::Pointer);
    TestSimulateMouseDown(win, alpha);
    TestSimulateMouseMove(win, link, true);
    utassert(win->cursor == CursorKind::IBeam);
    TestSimulateMouseUp(win, alpha);
    TestAppFree(app);
}

struct InlineCodeCursorProbe {
    Str source;
    bool clipped = false;

    static El* Render(InlineCodeCursorProbe* self, Ctx* cx) {
        auto* text = gpui::TextView::New(cx, self->source)->Selectable(true);
        El* box = Div(cx->a)->W(600)->Child(text->IntoEl());
        if (self->clipped) box->H(30)->ClipX()->ClipY();
        return box;
    }
};

static Str InlineCodeCursorWords(int times) {
    Arena* a = GetTempArena();
    StrBuilder words(a);
    for (int i = 0; i < times; i++) {
        words.Append(StrL("some words then `code` and `more code` after it, "));
    }
    return StrDup(words.TakeStr());
}

// inline.rs the_text_cursor_has_no_gaps_around_inline_code.
// C++ has no ROWS hitbox recorder; the I-beam areas are the flow fragments'
// cursorBounds, which is what TextPointerOverText tests.
static void TheTextCursorHasNoGapsAroundInlineCode() {
    App* app = TestAppNew();
    auto view = EntityNew<InlineCodeCursorProbe>(app);
    view.Get(app)->source = InlineCodeCursorWords(6);
    Window* win = TestWindowOpen(app, view, 600, 400, 1);
    Bounds rows[512];
    int n = 0;
    for (const TextHit& hit : win->paint.texts) {
        if (hit.cursorBounds.w <= 0 || hit.cursorBounds.h <= 0) continue;
        utassert(n < 512);
        if (n < 512) rows[n++] = hit.cursorBounds;
    }
    utassert(n > 1);
    int lineStart[64];
    int lineCount = 0;
    lineStart[0] = 0;
    for (int i = 1; i < n; i++) {
        if (rows[i].x + 0.01f < rows[i - 1].x) {
            utassert(lineCount + 1 < 64);
            lineStart[++lineCount] = i;
        }
    }
    lineStart[++lineCount] = n;
    utassert(lineCount > 1);
    auto nearly = [](float a, float b) {
        return a - b < 0.01f && b - a < 0.01f;
    };
    for (int line = 0; line < lineCount; line++) {
        for (int i = lineStart[line]; i + 1 < lineStart[line + 1]; i++) {
            utassert(nearly(rows[i].Right(), rows[i + 1].x));
        }
    }
    for (int line = 0; line + 1 < lineCount; line++) {
        float below = rows[lineStart[line + 1]].y;
        for (int i = lineStart[line]; i < lineStart[line + 1]; i++) {
            utassert(nearly(rows[i].Bottom(), below));
        }
    }
    // Moving along a line with inline code, and onto the code's padding,
    // keeps the I-beam. The blank past the last line keeps the arrow.
    const TextHit* code = nullptr;
    for (const TextHit& hit : win->paint.texts) {
        if (StrEq(hit.text, StrL("code"))) {
            code = &hit;
            break;
        }
    }
    utassert(code && code->cursorBounds.w > code->bounds.w);
    Point onPad = {code->cursorBounds.x + 1.f, code->cursorBounds.CenterY()};
    TestSimulateMouseMove(win, onPad);
    utassert(win->cursor == CursorKind::IBeam);
    Point past = {rows[n - 1].Right() + 40.f, rows[n - 1].CenterY()};
    TestSimulateMouseMove(win, past);
    utassert(win->cursor == CursorKind::Arrow);
    StrFree(view.Get(app)->source);
    TestAppFree(app);
}

// inline.rs the_text_cursor_skips_clipped_lines_with_inline_code.
static void TheTextCursorSkipsClippedLinesWithInlineCode() {
    App* app = TestAppNew();
    auto view = EntityNew<InlineCodeCursorProbe>(app);
    view.Get(app)->source = InlineCodeCursorWords(20);
    view.Get(app)->clipped = true;
    Window* win = TestWindowOpen(app, view, 600, 200, 1);
    int visible = 0;
    for (const TextHit& hit : win->paint.texts) {
        if (hit.cursorBounds.w <= 0 || hit.cursorBounds.h <= 0) continue;
        Bounds row = BoundsIntersect(hit.cursorBounds, hit.contentMask);
        if (row.w <= 0 || row.h <= 0) continue;
        visible++;
        utassert(row.w > 0 && row.h > 0);
        utassert(row.y < 30.f);
    }
    utassert(visible > 0);
    TestSimulateMouseMove(win, {20.f, 80.f});
    utassert(win->cursor == CursorKind::Arrow);
    StrFree(view.Get(app)->source);
    TestAppFree(app);
}

static void TestTextStateWindow() {
    ANewRangeCopiesBeforeItsFirstSelectionPaint();
    AnEstablishedRangeExtendsAndRetractsWithoutPaint();
    SourceCopyProjectsTheCurrentRangeWithoutPaint();
    ABlankGestureDoesNotReuseThePreviousRange();
    ReplacingSourceCannotReprojectOldContent();
    ScrollingBeforePaintKeepsTheCompletedFrame();
    ScrollingKeepsAnInlineCodeSelectionAnchor();
    BackwardWordDragKeepsAnOffscreenAnchor();
    SelectionStartsInAnIdleVirtualizedTextView();
    CrossViewSelectionKeepsItsEndpointsAfterEarlierTextAppears();
    LocalSelectionKeepsTheNeighborVirtualizedUntilTheDragReachesIt();
    DragAfterViewportShrinksRestoresItsAnchor();
    FinishedMultiClickSelectionStaysVirtualized();
    FinishedTouchSelectionKeepsOnlyVisibleHandles();
    FinishedTableCellSelectionStaysVirtualized();
    UnicodeParagraphCopyExtendsBeforePaint();
    ScrollableTextViewUsesTheBaseScrollbarTheme();
    TripleClickSelectsTheWholeWrappedParagraph();
    TripleClickSelectsTheLineBetweenHardBreaks();
    TheTextCursorShowsOverTheTextOnly();
    ATextViewMayReplaceTheHoverCursor();
    TheTextCursorHasNoGapsAroundInlineCode();
    TheTextCursorSkipsClippedLinesWithInlineCode();
    PushStrFadesOnlyTheAppendedText();
    OvertakenParsePreservesTheRemainingChunksFade();
    OvertakenParsePreservesARemainingBlocksFade();
    StreamCommitsAParseThatANewerChunkOvertook();
    AParseFromBeforeAReplacementIsDiscarded();
    SetTextExtendingTheTextFadesLikePushStr();
    SetTextReplacingTheTextShowsItAtOnce();
    CompletedMarkupRefadesFromTheDivergence();
    WithoutStaggerAnUpdateFadesAsOneChunk();
    WordsOfOneUpdateStartOneAfterAnother();
    LargeUpdateCompressesTheStagger();
    ANewParagraphFadesAsAWhole();
    CodeBlockTextFadesByBlock();
    TableCellsFadeByOrdinal();
    ZeroDurationRecordsNothing();
    ReducedMotionDropsTheFade();
    AFadeRepaintsOnATimerUntilNothingFadesInAWindow();
    SmallFullReplaceParsesBeforeBackgroundExecutorRuns();
    LargeMarkdownAndHtmlFullReplacementsWaitForBackgroundExecutor();
    InlineSourceRangesFollowStreamedTailReparsing();
    AsyncFullReplaceThenPushStrPreservesCompleteSource();
    HtmlPushStrKeepsEarlierBlocks();
    ElementTextOfTheSameStringIsNotComparedAgain();
    SetTextThenPushStrAppendsToReplacedContent();
    ARegisteredMarkerDrawsItsBlockquoteInAPanel();
    SelectAllReturnsRenderedText();
    SelectAllInSourceFormatReturnsSource();
    SelectAllClipboardUsesTheCommittedDocument();
    PartialSourceCopyKeepsLargeEnclosedBlocks();
    PartialCopyUsesTheSelectedTextViewFormat();
    PartialSourceSelectionSurvivesInlineObjectReflow();
    AJumpPastTheRowOfASelectedDocumentClearsIt();
    ScrollableTextMeasuresAllBlocksAndBuildsOnlyTheViewport();
    ContentInsetKeepsTheScrollBoxFullWidth();
    RevealRangeAtPlacesTheLine();
    DecimalListsNumberNestedItems();
    VirtualTextRevealsALineWithoutRebuildingOtherBlocks();
    TextViewsWrapAtTheirOwnWidths();
    ShapedTextCopiesAcrossMarkdownStyleBoundaries();
    WrappedLinksUseSharedTextGeometry();
    InlineObjectsShareRowsWithShapedProse();
    MixedObjectProseSharesFontsLinksAndSourceRanges();
    InlineObjectsKeepBidiRunsTogether();
#if GPUI_OS_LINUX
    InlineObjectAdvancesCanUseHostRangeGeometry();
#endif
    InlineObjectsWrapProseAtUnicodeBreaks();
    MixedObjectStrikesStayInsideTheSharedProse();
    MixedObjectMarkFollowsItsGlyphRange();
    RevealingProseBesideAnInlineObjectKeepsTheShapedRun();
    ParserPluginsKeepTheirConfigurationAcrossAsyncUpdates();
    SelectAllFollowsAnAppendedParse();
    ParserRevisionReparsesSameNameInlineConfiguration();
    SetMarkdownExtensionsReparsesExistingText();
    SourceRenderingNothingConvertsToNone();
    DelimitersInARangeAddNothing();
    RepeatedTextConvertsToTheOccurrenceAddressed();
    FencedCodeBackslashesConvertIndividually();
    LiteralCodeEscapesConvertIndividually();
    ACharacterConvertsWhenAnyOfItsSourceIsInTheRange();
    ADecodedEntityConvertsOnlyAsAWhole();
    MultibyteTextConvertsOnCharacterBoundaries();
    RangesThatAreNotRangesOfTheSourceConvertToNone();
    ARangeAcrossBlocksHoldsTheSeparatorsBetweenThem();
    CodeBlocksConvertTheirBody();
    AnImageBetweenTextsKeepsTheRangeContiguous();
    HtmlTextConvertsNothing();
    CustomBlocksConvertWhole();
    CustomBlockFallbackKeepsAtomicSelection();
    EnclosedBlocksKeepTheirOriginalMarkdown();
    EnclosedLinkDefinitionsCopyWithoutTextHits();
    SelectionsRoundTripThroughSourceRanges();
    SourceRangesHighlightTheTextRenderedFromThem();
    SelectAllConvertsToEveryRenderedCharacter();
    ASnapshotConvertsAgainstItsOwnSource();
    AppendedBlocksConvertAtTheirPlaceInTheWholeSource();
    ABackgroundParseConvertsOnceItLands();
    InlineObjectsConvertWholeAndStayUnpainted();
    TableDragFromACellStaysInThatCell();
    ACopiedTableKeepsAPipeInsideItsCellInAWindow();
    TableDragSelectsAlignedCellTextWhereItIsPainted();
    HtmlTableCellsFollowTheirOwnAlign();
    AlignedInlineFlowCellsPlaceAndSelectEachLine();
    ADraggedSelectionHighlightsThroughItsSourceRange();
    HtmlViewsConvertNoSource();
    ScrollingCodeBlockKeepsWheelFromTheList();
    ShortCodeBlockDoesNotScrollSideways();
    VerticalWheelOverACodeBlockScrollsTheView();
    HorizontalWheelScrollsAWideCodeBlock();
    AScrollableViewScrollsToAnOffscreenBlock();
    AnAppendAddingBlocksKeepsTheScrollPositionInAWindow();
    AScrollableViewScrollsToALineInsideALongParagraph();
    RevealingAVisibleLineDoesNotScroll();
    AnEnclosingListScrollsToALineOfAFitContentView();
    OnRevealScrollsAContainerThatIgnoresScrollRequests();
    ARevealThatCannotBeShownGivesUp();
    ARevealNotCarriedOutInTimeIsDropped();
    APositionAfterTheLastCharacterRevealsItsLine();
    TheEndOfTheTextAndItsSeparatorsRevealTheLastLine();
    TheEndOfABlockAboveRevealsItsLastLine();
    AnEmptyViewHasNothingToReveal();
    RevealingAVisibleBlockDoesNotScroll();
    ALineOfAnInlineFlowCountsAsShownOnceScrolledTo();
    ARangeStartingOnALineBreakRevealsTheNextLine();
    ARangeStartingOnALineBreakInAnInlineFlowRevealsTheNextLine();
    ARevealIsDroppedWhenItsTextBeforeItChanges();
    AClampedViewDoesNotRevealInAWindow();
    TextOutsideEveryBlockRevealsItsBlock();
    if (TestMarkdownIsFull()) {
        StreamingFootnotesMatchAFullParse();
        AppendAfterADefinitionMatchesAFullParseAtEachSplit();
        StreamingLinkDefinitionsMatchAFullParse();
        AppendingFootnotesKeepsTheScrollPosition();
        FootnoteClicksRevealTheirTargetAndReturn();
    }
    ARevealFollowsItsTextPastAnEditBeforeIt();
    MalformedRangesAndHtmlViewsAreRejectedInAWindow();
}

#endif

struct TallTableRowView {
    Entity<TextViewState> textView;

    static El* Render(TallTableRowView* self, Ctx* cx) {
        return Div(cx->a)->W(260)->Underline()->Child(
            TextView::New(cx, self->textView)->Selectable()->IntoEl());
    }
};

// text_view.rs table_cell_content_is_vertically_centered_in_a_taller_row.
static void TableCellContentIsVerticallyCenteredInATallerRow() {
    App* app = TestAppNew();
    auto root = EntityNew<TallTableRowView>(app);
    auto textView = TextViewState::Markdown(
        app, StrL("| Name | Notes |\n| --- | --- |\n"
                  "| x | one two three four five six seven eight nine ten "
                  "eleven twelve |"));
    root.Get(app)->textView = textView;
    Window* win = TestWindowOpen(app, root, 320, 260, 1);
    TestRunUntilParked(app);
    TestDraw(win);

    const TextHit* shortCell = nullptr;
    const TextHit* notes = nullptr;
    for (const auto& hit : win->paint.texts) {
        if (StrEq(hit.text, StrL("x"))) shortCell = &hit;
        if (StrStartsWith(hit.text, StrL("one two three"))) notes = &hit;
    }
    utassert(shortCell && notes && shortCell->inCell && notes->inCell);
    if (shortCell && notes) {
        float x = 0;
        float firstY = 0;
        float lastY = 0;
        float height = 0;
        utassert(TextPointAt(&win->paint, notes->text, notes->font, notes->maxW,
                             notes->wrap, 0, &x, &firstY, &height,
                             notes->weight, notes->lineH));
        utassert(TextPointAt(&win->paint, notes->text, notes->font, notes->maxW,
                             notes->wrap, len(notes->text), &x, &lastY, &height,
                             notes->weight, notes->lineH));
        utassert(lastY > firstY + 10.f);
        float middle = notes->bounds.y + (firstY + lastY) * 0.5f;
        utassert(fabsf(shortCell->bounds.y - middle) < 2.f);

        float y = shortCell->bounds.y + shortCell->bounds.h * 0.5f;
        Point start = {shortCell->bounds.x + 0.1f, y};
        Point end = {shortCell->bounds.Right() - 0.1f, y};
        TestSimulateMouseDown(win, start);
        TestDraw(win);
        TestSimulateMouseMove(win, end, true);
        TestSimulateMouseUp(win, end);
        TestDraw(win);
        char copied[32];
        int n = textView.Get(app)->SelectedText(win, copied, dimofi(copied));
        utassert(StrEq(StrTrim(Str(copied, n > 0 ? n : 0)), StrL("x")));
    }
    TestAppFree(app);
}

// text_view.rs table_row_backgrounds_follow_the_frame_corner_radius.
// The window assertion reads painted quads. The radius itself is the seam.
static void TableRowBackgroundsFollowTheFrameCornerRadius() {
    Style table = {};
    table.radius = 8.f;
    float tl = 0, tr = 0, br = 0, bl = 0;
    TableRowCornerRadii(table, StyleFieldRadius, true, false, &tl, &tr, &br,
                        &bl);
    utassert(tl == 7.f && tr == 7.f && br == 0.f && bl == 0.f);
    TableRowCornerRadii(table, StyleFieldRadius, false, true, &tl, &tr, &br,
                        &bl);
    utassert(tl == 0.f && tr == 0.f && br == 7.f && bl == 7.f);
    TableRowCornerRadii(table, StyleFieldRadius, true, true, &tl, &tr, &br,
                        &bl);
    utassert(tl == 7.f && tr == 7.f && br == 7.f && bl == 7.f);
    table.radius = 0.5f;
    TableRowCornerRadii(table, StyleFieldRadius, true, true, &tl, &tr, &br,
                        &bl);
    utassert(tl == 0.f && tr == 0.f && br == 0.f && bl == 0.f);
    table.hasCorners = true;
    table.corners = {8.f, 6.f, 4.f, 2.f};
    TableRowCornerRadii(table, 0, true, true, &tl, &tr, &br, &bl);
    utassert(tl == 7.f && tr == 5.f && br == 3.f && bl == 1.f);
}

// node.rs block_plugin_geometry_selects_whole_blocks_in_both_drag_directions.
static void BlockPluginGeometrySelectsWholeBlocks() {
    Bounds bounds = {10.f, 20.f, 100.f, 40.f};
    Point inside = {60.f, 40.f};
    Point above = {0.f, 0.f};
    Point below = {0.f, 80.f};
    Point starts[] = {above, inside, above};
    Point ends[] = {inside, below, below};
    for (int i = 0; i < 3; i++) {
        utassert(CustomBlockIsSelected(bounds, starts[i], ends[i]));
        utassert(CustomBlockIsSelected(bounds, ends[i], starts[i]));
    }
    utassert(!CustomBlockIsSelected(bounds, inside, inside));
    Point nudge = {61.f, 40.f};
    Point corner = {bounds.x + bounds.w - 1.f, bounds.y + bounds.h - 1.f};
    Point insideStarts[] = {inside, {bounds.x, bounds.y}};
    Point insideEnds[] = {nudge, corner};
    for (int i = 0; i < 2; i++) {
        utassert(
            !CustomBlockIsSelected(bounds, insideStarts[i], insideEnds[i]));
        utassert(
            !CustomBlockIsSelected(bounds, insideEnds[i], insideStarts[i]));
    }
    utassert(!CustomBlockIsSelected(bounds, {150.f, 30.f}, {160.f, 40.f}));
}

// node.rs block_plugin_selection_copies_both_formats. Plain copies as_text
// with its trailing newline. Source copies to_markdown. A click copies
// nothing, and a drag that misses the box copies nothing either.
static void BlockPluginSelectionCopiesBothFormats() {
    PaintCtx ctx;
    SelSource source = {};
    source.pre = StrL("$$\nx\n$$");
    SourceSegment seg = {};
    seg.renderedEnd = 1;
    seg.sourceEnd = len(source.pre);
    SelSourceMap map = {};
    map.segments = &seg;
    map.count = 1;
    map.atomic = true;
    TextHit hit = {};
    hit.blockPlugin = true;
    hit.bounds = {10.f, 20.f, 100.f, 40.f};
    hit.text = StrL("x");
    hit.src = &source;
    hit.map = &map;
    hit.docOff = 0;
    VecAppend(ctx.texts, hit);
    ctx.selPoints = true;
    ctx.selX0 = 0.f;
    ctx.selY0 = 0.f;
    ctx.selX1 = 60.f;
    ctx.selY1 = 40.f;
    char buf[64];
    int n = CopyTextHitsIn(&ctx, 0, 1, -1, buf, 64, SelectionFormat::Plain);
    utassert(n == 2 && buf[0] == 'x' && buf[1] == '\n');
    n = CopyTextHitsIn(&ctx, 0, 1, -1, buf, 64, SelectionFormat::Source);
    utassert(StrEq(Str(buf, n), StrL("$$\nx\n$$")));
    Span span;
    utassert(TextHitsSourceRange(&ctx, 0, 1, 0, {}).IntoRange(&span) &&
             span.start == 0 && span.end == len(source.pre));
    n = CopyTextHitsIn(&ctx, 0, 0, -1, buf, 64, SelectionFormat::Plain);
    utassert(n == 0);
    utassert(TextHitsSourceRange(&ctx, 0, 0, 0, {})
                 .kind == SourceRangeSelection::Unselected);
    ctx.selX0 = 150.f;
    ctx.selY0 = 30.f;
    ctx.selX1 = 160.f;
    ctx.selY1 = 40.f;
    n = CopyTextHitsIn(&ctx, 0, 1, -1, buf, 64, SelectionFormat::Plain);
    utassert(n == 0);
    n = CopyTextHitsIn(&ctx, 0, 1, -1, buf, 64, SelectionFormat::Source);
    utassert(n == 0);
    utassert(TextHitsSourceRange(&ctx, 0, 1, 0, {})
                 .kind == SourceRangeSelection::Unselected);
    VecClear(ctx.texts);

    ctx.selPoints = false;
    TextHit before{};
    before.text = StrL("before");
    TextHit after{};
    after.text = StrL("after");
    hit.docOff = len(before.text) + 1;
    after.docOff = hit.docOff + 1;
    source.pre = StrL("$$\nx\n$$\n");
    VecAppend(ctx.texts, before);
    VecAppend(ctx.texts, hit);
    VecAppend(ctx.texts, after);
    int end = after.docOff + len(after.text);
    n = CopyTextHitsIn(&ctx, 0, end, -1, buf, dimofi(buf),
                       SelectionFormat::Source);
    utassert(StrEq(Str(buf, n), "before\n\n$$\nx\n$$\n\nafter"));
    n = CopyTextHitsIn(&ctx, 0, end, -1, buf, dimofi(buf),
                       SelectionFormat::Plain);
    utassert(StrEq(Str(buf, n), "before\nx\nafter"));
    VecReset(ctx.texts);
}

#if GPUI_MARKDOWN_FULL
// text_view.rs table_keeps_narrow_columns_on_one_line_while_wide_ones_wrap.
// A short column stays one line at 700px; the long column wraps.
struct TableFitView {
    Entity<gpui::TextViewState> state;
    bool scroll = false;
    float width = 700;

    static El* Render(TableFitView* self, Ctx* cx) {
        gpui::TextView* view = gpui::TextView::New(cx, self->state);
        if (self->scroll) {
            view->TableScroll();
        }
        return Div(cx->a)->W(self->width)->Child(view->IntoEl());
    }
};

static float TallestHit(Window* win, const char* needle) {
    float h = 0;
    for (int i = 0; i < len(win->paint.texts); i++) {
        if (!StrContains(win->paint.texts[i].text, Str(needle))) {
            continue;
        }
        if (win->paint.texts[i].bounds.h > h) {
            h = win->paint.texts[i].bounds.h;
        }
    }
    return h;
}

// A code word a little too wide for its column wraps, and its row has to be
// tall enough for that at every width. The word was measured with its padding
// as room for text, so over a few widths the row stayed one line tall.
static void TableRowIsAsTallAsAWrappedCodeWord() {
    App* app = TestAppNew();
    Entity<TableFitView> view = EntityNew<TableFitView>(app);
    view.Get(app)->state = gpui::TextViewState::Markdown(
        app, StrL("| A | B |\n| --- | --- |\n"
                  "| `AVeryLongNameThatIsOneWord` | `AVeryLongNameThatIsToo` |"
                  "\n| `last` | x |"));
    Window* win = TestWindowOpen(app, view, 800, 600);
    int wrapped = 0;
    for (float w = 300; w < 480; w += 3) {
        view.Get(app)->width = w;
        TestDraw(win);
        const TextHit* word = HitContaining(win, "AVeryLongNameThatIsOneWord");
        const TextHit* last = HitContaining(win, "last");
        utassert(word && last);
        if (!word || !last) break;
        wrapped += word->bounds.h > 30;
        utassert(word->bounds.y + word->bounds.h < last->bounds.y);
    }
    utassert(wrapped > 0);
    TestAppFree(app);
}

static void TableKeepsNarrowColumnsOnOneLine() {
    char words[256];
    int n = 0;
    for (int i = 0; i < 30 && n + 5 < (int)sizeof(words); i++) {
        memcpy(words + n, "word ", 5);
        n += 5;
    }
    words[n] = 0;
    for (int scroll = 0; scroll < 2; scroll++) {
        App* app = TestAppNew();
        // fmt lives on the temp arena, which TestAppNew resets.
        TempStr source =
            fmt("| Operating revenue (USD) | Note |\n| --- | --- |\n"
                "| Operating revenue (USD) | x |\n| 1 | %s |",
                Str(words, n));
        Entity<TableFitView> view = EntityNew<TableFitView>(app);
        view.Get(app)->state = gpui::TextViewState::Markdown(app, source);
        view.Get(app)->scroll = scroll != 0;
        Window* win = TestWindowOpen(app, view, 800, 600);
        TestDraw(win);
        float shortH = TallestHit(win, "Operating revenue");
        float longH = TallestHit(win, "word word");
        utassert(shortH > 0 && shortH < 30);
        utassert(longH > shortH * 1.5f);
        TestAppFree(app);
    }
}
#endif

struct EditorHostView {
    MdNode* doc = nullptr;

    static El* Render(EditorHostView* self, Ctx* cx) {
        return Div(cx->a)->W(kFill)->FlexCol()->Child(
            TextView::New(cx, StrL(""))->RenderDocument(self->doc));
    }
};

static MdRun* HostRun(Arena* a, const char* text) {
    MdRun* run = ArenaNew<MdRun>(a);
    run->text = Str(text, (int)strlen(text));
    return run;
}

static MdNode* HostNode(Arena* a, MdKind kind) {
    MdNode* n = ArenaNew<MdNode>(a);
    n->kind = kind;
    return n;
}

static void HostAdd(MdNode* parent, MdNode* child) {
    child->parent = parent;
    if (!parent->first) {
        parent->first = child;
    } else {
        parent->last->next = child;
    }
    parent->last = child;
}

static MdNode* HostPara(Arena* a, const char* text, bool keyed, uint64_t key) {
    MdNode* n = HostNode(a, MdKind::Paragraph);
    if (text && text[0]) {
        n->runFirst = n->runLast = HostRun(a, text);
    }
    if (keyed) {
        MdSetLeafKey(n, key);
    }
    return n;
}

static EditorHostView* OpenEditorHost(App* app, MdNode* doc, float width,
                                      Window** winOut) {
    Entity<EditorHostView> view = EntityNew<EditorHostView>(app);
    view.Get(app)->doc = doc;
    EditorHostBegin();
    *winOut = TestWindowOpen(app, view, width, 800);
    return view.Get(app);
}

static void EditorHostReportsScriptCaretGeometry() {
    App* app = TestAppNew();
    Arena* a = ArenaNew();
    MdNode* doc = HostNode(a, MdKind::Doc);
    MdNode* para = HostPara(a, "x", true, 1);
    MdRun* script = HostRun(a, "2");
    script->script = TextScript::Super;
    para->runLast->next = script;
    para->runLast = script;
    HostAdd(doc, para);
    Window* win = nullptr;
    OpenEditorHost(app, doc, 200, &win);
    const LeafGeometry* leaf = EditorHostLeaf(1);
    utassert(leaf && leaf->mixed && leaf->pieceCount == 2);
    if (leaf && leaf->pieceCount == 2) {
        utassertnear(leaf->pieces[1].font, leaf->pieces[0].font * 0.75f);
        Point scriptCaret = leaf->PositionForIndex(1);
        utassert(scriptCaret.y < leaf->PositionForIndex(0).y);
        scriptCaret.x += 0.1f;
        scriptCaret.y += leaf->pieces[1].bounds.h * 0.5f;
        utassert(leaf->CaretForPosition(scriptCaret).index == 1);
    }
    EditorHostEnd();
    ArenaDelete(a);
    TestAppFree(app);
}

static void KeyedLeavesReportGeometryAndUnkeyedLeavesDoNot() {
    App* app = TestAppNew();
    Arena* a = ArenaNew();
    MdNode* doc = HostNode(a, MdKind::Doc);
    MdNode* title = HostNode(a, MdKind::Heading);
    title->level = 1;
    title->runFirst = title->runLast = HostRun(a, "Title");
    MdSetLeafKey(title, 1);
    HostAdd(doc, title);
    HostAdd(doc, HostPara(a, "first", true, 2));
    HostAdd(doc, HostPara(a, "not an editor leaf", false, 0));
    MdNode* code = HostNode(a, MdKind::Code);
    code->lang = StrL("rust");
    code->runFirst = code->runLast = HostRun(a, "let x = 1;");
    MdSetLeafKey(code, 3);
    HostAdd(doc, code);
    MdNode* table = HostNode(a, MdKind::Table);
    const char* cells[] = {"a", "b", "c", "d"};
    uint64_t keys[] = {4, 5, 6, 7};
    uint8_t aligns[] = {MdAlignDefault, MdAlignRight, MdAlignDefault,
                        MdAlignRight};
    for (int row = 0; row < 2; row++) {
        MdNode* r = HostNode(a, MdKind::Row);
        r->head = row == 0;
        for (int col = 0; col < 2; col++) {
            MdNode* cell =
                HostPara(a, cells[row * 2 + col], true, keys[row * 2 + col]);
            cell->kind = MdKind::Cell;
            cell->align = aligns[col];
            HostAdd(r, cell);
        }
        HostAdd(table, r);
    }
    HostAdd(doc, table);
    MdNode* list = HostNode(a, MdKind::List);
    MdNode* item = HostNode(a, MdKind::Item);
    HostAdd(item, HostPara(a, "item", true, 8));
    HostAdd(list, item);
    HostAdd(doc, list);

    Window* win = nullptr;
    OpenEditorHost(app, doc, 300, &win);
    utassert(win != nullptr);
    utassert(EditorHostLeafCount() == 8);
    for (uint64_t key = 1; key <= 8; key++) {
        utassert(EditorHostLeaf(key) != nullptr);
    }
    utassert(EditorHostLeaf(1)->bounds.h > 0);
    utassert(EditorHostLeaf(2)->bounds.h > 0);
    utassert(EditorHostLeaf(3)->bounds.h > 0);
    utassert(EditorHostLeaf(8)->bounds.h > 0);
    utassert(EditorHostLeaf(1)->len() == 5);
    utassert(EditorHostLeaf(3)->len() == 10);
    float top1 = EditorHostLeaf(1)->bounds.y;
    float top2 = EditorHostLeaf(2)->bounds.y;
    float top3 = EditorHostLeaf(3)->bounds.y;
    float top4 = EditorHostLeaf(4)->bounds.y;
    float top7 = EditorHostLeaf(7)->bounds.y;
    float top8 = EditorHostLeaf(8)->bounds.y;
    utassert(top1 < top2 && top2 < top3 && top3 < top4 && top7 < top8);
    utassert(EditorHostLeaf(4)->bounds.y == EditorHostLeaf(5)->bounds.y);
    utassert(EditorHostLeaf(5)
                 ->bounds.x > EditorHostLeaf(4)->bounds.Right() - 1.f);
    EditorHostEnd();
    ArenaDelete(a);
    TestAppFree(app);
}

static void WrappedLeafMapsIndicesAndPositions() {
    const char* text =
        "the quick brown fox jumps over the lazy dog and keeps running far "
        "away";
    App* app = TestAppNew();
    Arena* a = ArenaNew();
    MdNode* doc = HostNode(a, MdKind::Doc);
    HostAdd(doc, HostPara(a, text, true, 1));
    Window* win = nullptr;
    OpenEditorHost(app, doc, 120, &win);
    utassert(win != nullptr);
    const LeafGeometry* leaf = EditorHostLeaf(1);
    utassert(leaf != nullptr);
    utassert(leaf->len() == (int)strlen(text));
    utassert(!leaf->isEmpty());
    utassert(leaf->lineHeight > 0 && leaf->caretHeight <= leaf->lineHeight);
    float lastY = -1;
    int lines = 0;
    float seenY = -1000;
    for (int index = 0; index <= leaf->len(); index++) {
        Point caret = leaf->PositionForIndex(index);
        utassert(caret.y >= lastY - 0.01f);
        lastY = caret.y;
        if (caret.y > seenY + 0.5f) {
            lines++;
            seenY = caret.y;
        }
        int hit =
            leaf->IndexForPosition({caret.x, caret.y + leaf->lineHeight / 2.f});
        Point back = leaf->PositionForIndex(hit);
        utassert(back.x == caret.x && back.y == caret.y);
    }
    utassert(lines >= 3);
    utassert(leaf->IndexForPosition({-500, -500}) == 0);
    utassert(leaf->IndexForPosition({5000, 5000}) == leaf->len());
    EditorHostEnd();
    ArenaDelete(a);
    TestAppFree(app);
}

// crates/base/src/text/editor_host.rs, wrapped whole and mixed leaves.
static void AssertCaretsKeepTheirLine(const LeafGeometry& leaf) {
    int rows = (int)(leaf.bounds.h / leaf.lineHeight + 0.5f);
    utassert(rows >= 3);
    int wraps = 0;
    for (int row = 0; row < rows; row++) {
        float top = leaf.bounds.y + row * leaf.lineHeight;
        for (float x : {leaf.bounds.x + 1, leaf.bounds.Right() - 1}) {
            Point hit = {x, top + leaf.lineHeight * 0.5f};
            auto caret = leaf.CaretForPosition(hit);
            utassert(caret.index == leaf.IndexForPosition(hit));
            Point pos = leaf.PositionForCaret(caret);
            utassert(fabsf(pos.y - top) <= leaf.lineHeight * 0.5f);
            wraps += leaf.PositionForIndex(caret.index).y != pos.y;
        }
    }
    utassert(wraps > 0);
}

static void WrappedWholeLeafCaretsKeepTheirLine() {
    App* app = TestAppNew();
    Arena* a = ArenaNew();
    MdNode* doc = HostNode(a, MdKind::Doc);
    HostAdd(doc, HostPara(a,
                          "the quick brown fox jumps over the lazy dog and "
                          "keeps running far away",
                          true, 1));
    Window* win = nullptr;
    OpenEditorHost(app, doc, 120, &win);
    const LeafGeometry* leaf = EditorHostLeaf(1);
    utassert(leaf && !leaf->mixed);
    if (leaf) {
        AssertCaretsKeepTheirLine(*leaf);
        for (int index : {0, 1, leaf->len()}) {
            Point old = leaf->PositionForIndex(index);
            for (auto caret : {editor_host::Caret::New(index),
                               editor_host::Caret::Upstream(index)}) {
                Point at = leaf->PositionForCaret(caret);
                utassert(at.x == old.x && at.y == old.y);
            }
        }
    }
    EditorHostEnd();
    ArenaDelete(a);
    TestAppFree(app);
}

static void WrappedMixedLeafCaretsKeepTheirLine() {
    const char* words = "the quick brown fox jumps over the lazy dog and ";
    App* app = TestAppNew();
    Arena* a = ArenaNew();
    MdNode* doc = HostNode(a, MdKind::Doc);
    MdNode* paragraph = HostPara(a, words, true, 1);
    MdRun* atom = HostRun(a, "");
    atom->hasCustom = true;
    atom->custom.text = StrL("atom");
    paragraph->runLast->next = atom;
    atom->next = HostRun(a, words);
    paragraph->runLast = atom->next;
    HostAdd(doc, paragraph);
    Window* win = nullptr;
    OpenEditorHost(app, doc, 120, &win);
    const LeafGeometry* leaf = EditorHostLeaf(1);
    utassert(leaf && leaf->mixed);
    if (leaf) {
        AssertCaretsKeepTheirLine(*leaf);
        int atoms = 0;
        for (int i = 0; i < leaf->pieceCount; i++) {
            const auto& piece = leaf->pieces[i];
            if (piece.atom) {
                atoms++;
                Point at = {piece.bounds.CenterX(), piece.bounds.CenterY()};
                utassert(leaf->AtomAt(at) == &piece);
                utassert(piece.start == (int)strlen(words));
                utassert(piece.end == piece.start + 3);
            }
        }
        utassert(atoms == 1);
    }
    EditorHostEnd();
    ArenaDelete(a);
    TestAppFree(app);
}

static void EmptyHardLinesInMixedEditorTextHaveCaretGeometry() {
    App* app = TestAppNew();
    Arena* a = ArenaNew();
    MdNode* doc = HostNode(a, MdKind::Doc);
    MdNode* paragraph = HostPara(a, "\nstart\n\n", true, 1);
    MdRun* atom = HostRun(a, "");
    atom->hasCustom = true;
    atom->custom.text = StrL("atom");
    paragraph->runLast->next = atom;
    atom->next = HostRun(a, "\n\n");
    paragraph->runLast = atom->next;
    HostAdd(doc, paragraph);
    Window* win = nullptr;
    OpenEditorHost(app, doc, 200, &win);
    const LeafGeometry* leaf = EditorHostLeaf(1);
    utassert(leaf && leaf->mixed);
    if (leaf) {
        const int offsets[] = {0, 1, 7, 8, 12, 13};
        float previousY = -1;
        for (int offset : offsets) {
            Point position = leaf->PositionForIndex(offset);
            utassert(position.y > previousY);
            previousY = position.y;
            Point center = {position.x + 1, position.y + leaf->lineHeight / 2};
            utassert(leaf->CaretForPosition(center).index == offset);
        }
        utassert(leaf->PositionForCaret(editor_host::Caret::Upstream(13))
                     .y == leaf->PositionForIndex(13).y);
    }
    for (uint8_t align : {(uint8_t)MdAlignCenter, (uint8_t)MdAlignRight}) {
        paragraph->align = align;
        TestDraw(win);
        leaf = EditorHostLeaf(1);
        utassert(leaf && leaf->mixed);
        if (!leaf) continue;
        float fraction = align == MdAlignCenter ? 0.5f : 1.f;
        float emptyX = leaf->bounds.x + leaf->bounds.w * fraction;
        for (int offset : {0, 7, 12, 13}) {
            Point caret = leaf->PositionForIndex(offset);
            utassertnear(caret.x, emptyX);
            caret.y += leaf->lineHeight / 2;
            utassert(leaf->CaretForPosition(caret).index == offset);
        }
        Point object = leaf->PositionForIndex(8);
        utassert(object.x > leaf->bounds.x);
    }
    EditorHostEnd();
    ArenaDelete(a);
    TestAppFree(app);
}

static void MixedEditorFontsUseTheSharedLayoutForCarets() {
    App* app = TestAppNew();
    Arena* a = ArenaNew();
    MdNode* doc = HostNode(a, MdKind::Doc);
    MdNode* paragraph = HostPara(a, "plain ", true, 1);
    MdRun* marked = HostRun(a, "marked");
    marked->marks = MdBold | MdItalic;
    paragraph->runLast->next = marked;
    MdRun* atom = HostRun(a, "");
    atom->hasCustom = true;
    atom->custom.text = StrL("atom");
    marked->next = atom;
    paragraph->runLast = atom;
    HostAdd(doc, paragraph);
    Window* win = nullptr;
    OpenEditorHost(app, doc, 250, &win);
    const LeafGeometry* leaf = EditorHostLeaf(1);
    utassert(leaf && leaf->mixed && leaf->pieceCount == 2);
    if (leaf && leaf->pieceCount == 2) {
        const auto& prose = leaf->pieces[0];
        utassert(prose.start == 0 && prose.end == 12 && prose.layout);
        if (prose.layout) {
            Vec<TextGlyphBox> boxes;
            TextGlyphBoxes(prose.layout, StrL("plain marked"), &boxes);
            for (const auto& box : boxes) {
                Point at = leaf->PositionForIndex(box.lo);
                utassertnear(at.x, prose.bounds.x + box.left);
                at.y += box.h / 2;
                utassert(leaf->IndexForPosition(at) == box.lo);
            }
        }
    }
    EditorHostEnd();
    ArenaDelete(a);
    TestAppFree(app);
}

static void MixedProseResumesSharedShapingAtAHardBreak() {
    App* app = TestAppNew();
    Arena* a = ArenaNew();
    MdNode* doc = HostNode(a, MdKind::Doc);
    MdNode* paragraph = HostPara(a, "lead\nagain ", true, 1);
    MdRun* marked = HostRun(a, "marked");
    marked->marks = MdBold;
    paragraph->runLast->next = marked;
    MdRun* atom = HostRun(a, "");
    atom->hasCustom = true;
    atom->custom.text = StrL("atom");
    marked->next = atom;
    paragraph->runLast = atom;
    HostAdd(doc, paragraph);
    Window* win = nullptr;
    OpenEditorHost(app, doc, 250, &win);
    const LeafGeometry* leaf = EditorHostLeaf(1);
    utassert(leaf && leaf->mixed && leaf->pieceCount == 3);
    if (leaf && leaf->pieceCount == 3) {
        const auto& before = leaf->pieces[0];
        const auto& after = leaf->pieces[1];
        utassert(before.start == 0 && before.end == 4);
        utassert(after.start == 5 && after.end == 17 && after.layout);
        utassert(leaf->PositionForIndex(5).y > leaf->PositionForIndex(0).y);
        utassertnear(leaf->PositionForIndex(5).y, leaf->PositionForIndex(11).y);
    }
    EditorHostEnd();
    ArenaDelete(a);
    TestAppFree(app);
}

static void RekeyingClonedLeavesPreservesEachIdentity() {
    App* app = TestAppNew();
    Arena* a = ArenaNew();
    MdNode* doc = HostNode(a, MdKind::Doc);
    HostAdd(doc, HostPara(a, "shared source", true, 1));
    HostAdd(doc, HostPara(a, "shared source", true, 2));
    MdNode* code = HostNode(a, MdKind::Code);
    code->runFirst = code->runLast = HostRun(a, "let x = 1;");
    MdSetLeafKey(code, 3);
    HostAdd(doc, code);
    MdNode* copy = HostNode(a, MdKind::Code);
    copy->runFirst = copy->runLast = HostRun(a, "let x = 1;");
    MdSetLeafKey(copy, 4);
    HostAdd(doc, copy);
    Window* win = nullptr;
    OpenEditorHost(app, doc, 300, &win);
    utassert(win != nullptr);
    utassert(EditorHostLeafCount() == 4);
    utassert(EditorHostLeaf(1)->len() == (int)strlen("shared source"));
    utassert(EditorHostLeaf(3)->len() == 10);
    utassert(EditorHostLeaf(1)->bounds.y < EditorHostLeaf(2)->bounds.y);
    utassert(EditorHostLeaf(3)->bounds.y < EditorHostLeaf(4)->bounds.y);
    EditorHostEnd();
    ArenaDelete(a);
    TestAppFree(app);
}

static void GeometryIsAnImmutableSnapshot() {
    const char* text =
        "a long sentence that wraps when the viewport gets narrower";
    App* app = TestAppNew();
    Arena* a = ArenaNew();
    MdNode* doc = HostNode(a, MdKind::Doc);
    HostAdd(doc, HostPara(a, text, true, 1));
    Window* win = nullptr;
    OpenEditorHost(app, doc, 600, &win);
    const LeafGeometry* live = EditorHostLeaf(1);
    utassert(live != nullptr);
    LeafGeometry old = *live;
    old.text = StrDup(live->text);
    Bounds before = old.bounds;
    EditorHostEnd();
    EditorHostBegin();
    TestSimulateResize(win, 80, 800);
    const LeafGeometry* next = EditorHostLeaf(1);
    utassert(next != nullptr);
    utassert(next->bounds.h > before.h);
    utassert(old.bounds.x == before.x && old.bounds.y == before.y &&
             old.bounds.w == before.w && old.bounds.h == before.h);
    Point origin = old.PositionForIndex(0);
    utassert(origin.x == before.x && origin.y == before.y);
    StrFree(old.text);
    EditorHostEnd();
    ArenaDelete(a);
    TestAppFree(app);
}

static void EmptyKeyedLeafHasALineBox() {
    App* app = TestAppNew();
    Arena* a = ArenaNew();
    MdNode* doc = HostNode(a, MdKind::Doc);
    HostAdd(doc, HostPara(a, "", false, 0));
    HostAdd(doc, HostPara(a, "", true, 9));
    Window* win = nullptr;
    OpenEditorHost(app, doc, 300, &win);
    utassert(win != nullptr);
    utassert(EditorHostLeafCount() == 1);
    const LeafGeometry* leaf = EditorHostLeaf(9);
    utassert(leaf != nullptr && leaf->isEmpty());
    utassert(leaf->bounds.h > 0);
    utassert(leaf->PositionForIndex(0).x == leaf->bounds.x);
    utassert(leaf->IndexForPosition({50, leaf->bounds.y}) == 0);
    EditorHostEnd();
    ArenaDelete(a);
    TestAppFree(app);
}

static void KeyedCodeKeepsTrailingNewlines() {
    App* app = TestAppNew();
    Arena* arena = ArenaNew();
    MdNode* doc = HostNode(arena, MdKind::Doc);
    MdNode* code = HostNode(arena, MdKind::Code);
    code->runFirst = code->runLast = HostRun(arena, "return;\n\n");
    MdSetLeafKey(code, 1);
    HostAdd(doc, code);
    Window* win = nullptr;
    OpenEditorHost(app, doc, 220, &win);
    const auto* leaf = EditorHostLeaf(1);
    utassert(leaf && StrEq(leaf->text, "return;\n\n"));
    if (leaf) {
        utassert(leaf->PositionForIndex(8).y > leaf->PositionForIndex(7).y);
        utassert(leaf->PositionForIndex(9).y > leaf->PositionForIndex(8).y);
    }
    utassert(StrEq(code->runFirst->text, "return;\n\n"));
    EditorHostEnd();
    TestAppFree(app);
    ArenaDelete(arena);
}

static void CollectLeafGeometryNestsAndRestores() {
    utassert(!EditorHostActive());
    EditorHostBegin();
    utassert(EditorHostActive());
    EditorHostBegin();
    utassert(EditorHostActive());
    EditorHostEnd();
    utassert(EditorHostActive());
    EditorHostEnd();
    utassert(!EditorHostActive());
}

#if GPUI_MARKDOWN_FULL
static MdNode* FindKind(MdNode* n, MdKind kind) {
    for (MdNode* c = n ? n->first : nullptr; c; c = c->next) {
        if (c->kind == kind) {
            return c;
        }
    }
    return nullptr;
}

static void ParseMarkdownReadsWhatAnEditorRoundTrips(Arena* a) {
    MdNode* doc = ParseMarkdown(
        a, StrL("```rust title=\"x\"\nfn main() {}\n```\n\n"
                "| a | b | c | d |\n|---|:--|:-:|--:|\n| 1 | 2 | 3 | 4 |\n\n"
                "[ref]: https://example.com \"Title\"\n"));
    utassert(doc != nullptr);
    MdNode* code = FindKind(doc, MdKind::Code);
    utassert(code != nullptr);
    utassert(StrEq(code->lang, "rust"));
    utassert(StrEq(code->meta, "title=\"x\""));
    MdNode* table = FindKind(doc, MdKind::Table);
    utassert(table != nullptr);
    MdNode* header = table->first;
    utassert(header != nullptr);
    MdNode* cell = header->first;
    uint8_t wantAlign[] = {MdAlignDefault, MdAlignLeft, MdAlignCenter,
                           MdAlignRight};
    const char* wantText[] = {"a", "b", "c", "d"};
    for (int i = 0; i < 4; i++) {
        utassert(cell != nullptr);
        utassert(cell->align == wantAlign[i]);
        utassert(TextIs(a, cell, wantText[i]));
        cell = cell->next;
    }
    MdNode* body = header->next;
    utassert(body != nullptr);
    cell = body->first;
    const char* wantBody[] = {"1", "2", "3", "4"};
    for (int i = 0; i < 4; i++) {
        utassert(cell != nullptr);
        utassert(TextIs(a, cell, wantBody[i]));
        cell = cell->next;
    }
    MdNode* def = FindKind(doc, MdKind::Definition);
    utassert(def != nullptr && StrEq(def->raw, "ref"));
    for (MdNode* c = doc->first; c; c = c->next) {
        utassert(c->blockStart >= 0);
    }
}
#endif

static void ParseMarkdownMatchesTextViewParse(Arena* a) {
    Str source = StrL(
        "# Title\n\nSome **bold** and `code` and ==mark==.\n\n- one\n- two\n");
    MdNode* parsed = ParseMarkdown(a, source);
    MdNode* direct = MdParse(a, source);
    utassert(parsed != nullptr && direct != nullptr);
    utassert(Children(parsed) == Children(direct));
    utassert(TextIs(a, Child(parsed, 0), "Title"));
    utassert(TextIs(a, Child(direct, 0), "Title"));
}

static void TableAndParagraphBuildersReadBack(Arena* a) {
    MdNode* paragraph = HostPara(a, "hi", false, 0);
    paragraph->runFirst->marks = MdBold;
    utassert(StrEq(paragraph->runFirst->text, "hi"));
    utassert(paragraph->runFirst->marks & MdBold);
    utassert(len(paragraph->runFirst->imgSrc) == 0);
    utassert(!paragraph->runFirst->hasCustom);
    MdNode* table = HostNode(a, MdKind::Table);
    MdNode* row = HostNode(a, MdKind::Row);
    MdNode* cell = HostPara(a, "hi", false, 0);
    cell->kind = MdKind::Cell;
    cell->align = MdAlignCenter;
    HostAdd(row, cell);
    HostAdd(table, row);
    int rows = 0;
    for (MdNode* r = table->first; r; r = r->next) {
        rows++;
    }
    utassert(rows == 1);
    utassert(table->first->first->align == MdAlignCenter);
}

static El* FindTableCell(El* e) {
    if (!e) {
        return nullptr;
    }
    if (e->selTableCell) {
        return e;
    }
    for (El* c = e->first; c; c = c->next) {
        if (El* found = FindTableCell(c)) {
            return found;
        }
    }
    return nullptr;
}

static El* BorderLEl(El* e, float width) {
    if (!e) {
        return nullptr;
    }
    if (e->style.borderL == width) {
        return e;
    }
    for (El* c = e->first; c; c = c->next) {
        if (El* found = BorderLEl(c, width)) {
            return found;
        }
    }
    return nullptr;
}

static El* BorderBoxEl(El* e, float width) {
    if (!e) {
        return nullptr;
    }
    if (e->style.border == width) {
        return e;
    }
    for (El* c = e->first; c; c = c->next) {
        if (El* found = BorderBoxEl(c, width)) {
            return found;
        }
    }
    return nullptr;
}

// list_and_blockquote_refinements_remain_explicit_on_an_inverted_surface
static void ListAndBlockquoteRefinementsStayExplicitOnAnInvertedSurface() {
    TextViewStyle plain = TextViewStyle::Default();
    utassert(plain.ListStyleFields() == 0);
    utassert(plain.BlockquoteStyleFields() == 0);
    gpui::Style marker = {};
    marker.color = Rgba{255, 0, 0, 255};
    marker.hasColor = true;
    marker.fontWeight = (uint16_t)FontWeight::Bold;
    marker.fontBold = true;
    gpui::Style quote = {};
    quote.borderL = 4.f;
    quote.borderColor = Rgba{0, 0, 255, 255};
    quote.bg = Background(Rgba{0, 255, 0, 255});
    uint32_t markerFields = StyleFieldColor | StyleFieldFontWeight;
    uint32_t quoteFields =
        StyleFieldBorderL | StyleFieldBorderColor | StyleFieldBg;
    TextViewStyle styled = plain;
    styled.WithListStyle(marker, markerFields)
        .WithBlockquoteStyle(quote, quoteFields);
    utassert(!plain.Equals(styled));
    utassert(styled.ListStyle().fontWeight == (uint16_t)FontWeight::Bold);
    utassert(styled.BlockquoteStyle().borderL == 4.f);
    Rgba white = {255, 255, 255, 255};
    utassert(styled.IsInvertedBy(white));
    TextViewStyle inverted = styled.OnTextColor(white);
    utassert(inverted.ListStyleFields() == markerFields);
    utassert(inverted.ListStyle().color.r == 255);
    utassert(inverted.ListStyle().fontWeight == (uint16_t)FontWeight::Bold);
    utassert(inverted.BlockquoteStyleFields() == quoteFields);
    utassert(inverted.BlockquoteStyle().borderL == 4.f);
    utassert(inverted.BlockquoteStyle().borderColor.b == 255);
    utassert(inverted.BlockquoteStyle().bg.color.g == 255);
}

struct StyledBlocksView {
    bool merged = false;

    static El* Render(StyledBlocksView* self, Ctx* cx) {
        gpui::Style marker = {};
        marker.color = Rgba{0, 0, 255, 255};
        marker.hasColor = true;
        marker.fontWeight = (uint16_t)FontWeight::Bold;
        marker.fontBold = true;
        gpui::Style quote = {};
        quote.borderColor = Rgba{0, 0, 255, 255};
        quote.borderL = 4.f;
        quote.fontSize = 30.f;
        quote.fontMono = true;
        quote.fontWeight = (uint16_t)FontWeight::Bold;
        quote.fontBold = true;
        uint32_t markerFields = StyleFieldColor | StyleFieldFontWeight;
        uint32_t quoteFields = StyleFieldBorderColor | StyleFieldBorderL |
                               StyleFieldFontSize | StyleFieldFontMono |
                               StyleFieldFontWeight;
        if (self->merged) {
            gpui::Style inheritedMarker = {};
            inheritedMarker.fontWeight = (uint16_t)FontWeight::Bold;
            inheritedMarker.fontBold = true;
            gpui::Style inheritedQuote = {};
            inheritedQuote.borderL = 4.f;
            TextViewDefaults defaults = TextViewDefaults::New().WithStyle(
                TextViewStyle::Default()
                    .WithListStyle(inheritedMarker, StyleFieldFontWeight)
                    .WithBlockquoteStyle(inheritedQuote, StyleFieldBorderL));
            defaults.Install(cx->app);
            gpui::Style overMarker = {};
            overMarker.color = marker.color;
            overMarker.hasColor = true;
            gpui::Style overQuote = {};
            overQuote.borderColor = quote.borderColor;
            return TextView::New(cx,
                                 StrL("1. First\n\n- [ ] todo\n\n> quoted\n\n> "
                                      "| 0123456789 |\n> | --- |\n"))
                ->Font(15.f)
                ->ListStyle(overMarker, StyleFieldColor)
                ->BlockquoteStyle(overQuote, StyleFieldBorderColor)
                ->IntoEl();
        }
        return TextView::New(cx, StrL("1. First\n\n- [ ] todo\n\n> quoted\n\n> "
                                      "| 0123456789 |\n> | --- |\n"))
            ->Font(15.f)
            ->Style(TextViewStyle::Default()
                        .WithListStyle(marker, markerFields)
                        .WithBlockquoteStyle(quote, quoteFields))
            ->IntoEl();
    }
};

static void DrawStyledBlocks(Window* win, Entity<StyledBlocksView> view,
                             El** root) {
    TestDraw(win);
    *root = EntityRender(win->app, win, win->frameArena, view.id);
    const RuntimeStyle& th = RuntimeStyleNow(win->app);
    LayoutEl(&win->paint, *root, 0, 0, 800, 400, th.fontSize, th.foreground);
}

#if GPUI_MARKDOWN_FULL
static int CountListMarker(El* el, Str marker) {
    int count = StrEq(el->text, marker) ? 1 : 0;
    for (El* child = el->first; child; child = child->next) {
        count += CountListMarker(child, marker);
    }
    return count;
}

// crates/kit/tests/integration/painted_text.rs
static void ParagraphAfterSublistUsesTheSameItemMarker() {
    constexpr const char* markdown =
        "1. Prepare:\n"
        "   - check\n"
        "\n"
        "   Then tag.\n"
        "2. Publish.\n"
        "\n"
        "   Then announce.\n";
    TswView v = TswOpen(markdown, TswContainer::Window);
    El* root = EntityRender(v.app, v.win, v.win->frameArena, v.root.id);
    const RuntimeStyle& theme = RuntimeStyleNow(v.app);
    LayoutEl(&v.win->paint, root, 0, 0, 600, 500, theme.fontSize,
             theme.foreground);
    El* first = StreamTextEl(root, StrL("Prepare:"));
    El* nestedMarker = StreamTextEl(root, StrL("\xe2\x97\xa6"));
    El* afterList = StreamTextEl(root, StrL("Then tag."));
    El* afterParagraph = StreamTextEl(root, StrL("Then announce."));
    utassert(first && nestedMarker && afterList && afterParagraph);
    utassert(CountListMarker(root, StrL("1.")) == 1);
    utassert(CountListMarker(root, StrL("2.")) == 1);
    if (first && nestedMarker && afterList && afterParagraph) {
        // Continuations use the fixed indent. The first paragraph follows
        // the marker column, which can widen to fit its label and padding.
        utassertnear(afterList->x, afterParagraph->x);
        utassertnear(nestedMarker->x, afterList->x);
        utassertnear(afterList->x, 16.f * 1.4f);
        utassert(first->x >= afterList->x || TestNear(first->x, afterList->x));
    }
    TswClose(&v);
}

// text_view.rs an ordered list's markers: an item without content keeps its
// number.
static void AnEmptyListItemKeepsItsMarker() {
    struct {
        const char* source;
        bool markdown;
    } const cases[] = {
        {"1. one\n2.\n3. three", true},
        {"<ol><li>one</li><li></li><li>three</li></ol>", false},
    };
    for (auto& test : cases) {
        App* app = TestAppNew();
        auto entity = EntityNew<ScriptTextView>(app);
        ScriptTextView* view = entity.Get(app);
        view->markdown = test.markdown;
        view->source = Str(test.source);
        Window* win = TestWindowOpen(app, entity, 480, 200);
        El* root = EntityRender(app, win, win->frameArena, entity.id);
        const RuntimeStyle& theme = RuntimeStyleNow(app);
        LayoutEl(&win->paint, root, 0, 0, 480, 200, theme.fontSize,
                 theme.foreground);
        float y[3] = {};
        const char* markers[] = {"1.", "2.", "3."};
        for (int i = 0; i < 3; i++) {
            utassert(CountListMarker(root, Str(markers[i])) == 1);
            El* marker = StreamTextEl(root, Str(markers[i]));
            y[i] = marker ? marker->y : 0;
        }
        // The empty item has a row of its own.
        utassert(y[0] < y[1] && y[1] < y[2]);
        TestAppFree(app);
    }
}
#endif

// list_and_blockquote_view_refinements_keep_unspecified_style_properties
static void ListAndBlockquoteViewRefinementsKeepUnspecifiedStyleProperties() {
    App* app = TestAppNew();
    Entity<StyledBlocksView> view = EntityNew<StyledBlocksView>(app);
    StyledBlocksView* harness = view.Get(app);
    harness->merged = true;
    Window* win = TestWindowOpen(app, view, 800, 400);
    WindowSetRemSize(win, 16.f);
    El* root = nullptr;
    DrawStyledBlocks(win, view, &root);
    El* marker = StreamTextEl(root, StrL("1."));
    El* quote = BorderLEl(root, 4.f);
    utassert(marker && quote);
    if (marker && quote) {
        utassert(marker->style.color.b == 255);
        utassert(marker->style.fontWeight == (uint16_t)FontWeight::Bold);
        utassertnear(quote->style.borderL, 4.f);
        utassert(quote->style.borderColor.b == 255);
    }
    TestAppFree(app);
}

// blockquote_typography_reaches_nested_table_measurement. The fake wide-mono
// text system is not here; the real shaper is. A quote that names a 30px
// bold mono face leaves the table at its 14px size and measures the cell
// in that face and weight.
static void BlockquoteTypographyReachesNestedTableMeasurement() {
    App* app = TestAppNew();
    Entity<StyledBlocksView> view = EntityNew<StyledBlocksView>(app);
    StyledBlocksView* harness = view.Get(app);
    harness->merged = false;
    Window* win = TestWindowOpen(app, view, 800, 400);
    WindowSetRemSize(win, 16.f);
    El* root = nullptr;
    DrawStyledBlocks(win, view, &root);
    El* quoted = StreamTextEl(root, StrL("quoted"));
    El* digits = StreamTextEl(root, StrL("0123456789"));
    El* cell = FindTableCell(root);
    utassert(quoted && digits && cell);
    if (quoted && digits && cell) {
        utassertnear(quoted->laidFont, 30.f);
        float tableSize = 15.f * (14.f / 15.f);
        utassertnear(digits->laidFont, tableSize);
        Size mono = MeasureText(&win->paint, StrL("0123456789"), tableSize, 0,
                                false, kFontWeightBold | kFontMono);
        Size plain = MeasureText(&win->paint, StrL("0123456789"), tableSize, 0,
                                 false, 0);
        float scale = win->paint.dpi > 0 ? win->paint.dpi / 96.f : 1.f;
        float px = (mono.w + 24.f) * scale;
        float whole = (float)(int)px;
        if (whole < px) {
            whole += 1.f;
        }
        utassertnear(cell->style.maxW, whole / scale);
        // The cell is measured in the quote's bold mono face. A shaper
        // whose bold mono is wider than the UI face has to follow that
        // measure. Canvas and some fallbacks give the two faces the same
        // advance for these digits, so the width cannot tell them apart.
        if (mono.w > plain.w + 0.01f) {
            utassert(cell->style.maxW > plain.w + 24.f);
        }
    }
    El* box = root ? BorderBoxEl(root, 1.5f) : nullptr;
    utassert(box && box->style.borderColor.b == 255);
    TestAppFree(app);
}

static El* RenderLargeSurface(Ctx* cx, void*) {
    return Div(cx->a)->Font(30.f)->Mono()->Bold();
}

struct SurfaceTableView {
    static El* Render(SurfaceTableView*, Ctx* cx) {
        MarkdownExtensions extensions;
        extensions.BlockSurface(cx->a, StrL("large"), &RenderLargeSurface);
        return TextView::New(cx,
                             StrL("> [!large]\n> | 0123456789 |\n> | --- |\n"))
            ->Font(15.f)
            ->MarkdownExtensionsSet(extensions)
            ->IntoEl();
    }
};

// block_surface_typography_reaches_nested_table_measurement. The real shaper
// stands in for Rust's wide mono: the surface's 30px bold mono reaches the
// cell the way a blockquote's text style does, and the table keeps its size.
static void BlockSurfaceTypographyReachesNestedTableMeasurement() {
    App* app = TestAppNew();
    Entity<SurfaceTableView> view = EntityNew<SurfaceTableView>(app);
    Window* win = TestWindowOpen(app, view, 800, 400);
    WindowSetRemSize(win, 16.f);
    TestDraw(win);
    El* root = EntityRender(win->app, win, win->frameArena, view.id);
    const RuntimeStyle& th = RuntimeStyleNow(win->app);
    LayoutEl(&win->paint, root, 0, 0, 800, 400, th.fontSize, th.foreground);
    El* digits = StreamTextEl(root, StrL("0123456789"));
    El* cell = FindTableCell(root);
    utassert(digits && cell);
    if (digits && cell) {
        float tableSize = 15.f * (14.f / 15.f);
        utassertnear(digits->laidFont, tableSize);
        Size mono = MeasureText(&win->paint, StrL("0123456789"), tableSize, 0,
                                false, kFontWeightBold | kFontMono);
        Size plain = MeasureText(&win->paint, StrL("0123456789"), tableSize, 0,
                                 false, 0);
        float scale = win->paint.dpi > 0 ? win->paint.dpi / 96.f : 1.f;
        float px = (mono.w + 24.f) * scale;
        float whole = (float)(int)px;
        if (whole < px) {
            whole += 1.f;
        }
        utassertnear(cell->style.maxW, whole / scale);
        if (mono.w > plain.w + 0.01f) {
            utassert(cell->style.maxW > plain.w + 24.f);
        }
    }
    TestAppFree(app);
}

// inline_code_refinements_remain_explicit_on_an_inverted_surface
static void InlineCodeRefinementsStayExplicitOnAnInvertedSurface() {
    TextViewStyle plain = TextViewStyle::Default();
    utassert(plain.InlineCodeStyleFields() == 0);
    // Computed at runtime: a constant 1e20*1e20 is a C4056 overflow.
    // One read of the volatile: two in one expression is unsequenced.
    volatile float bigSource = 1.0e20f;
    float big = bigSource;
    float inf = big * big;
    float bad[] = {inf, inf - inf, 0.f, -1.f};
    for (float size : bad) {
        gpui::Style named = {};
        named.fontSize = size;
        // WithInlineCodeStyle mutates and returns *this. Copy first so
        // `plain` stays the style with no box.
        TextViewStyle styled = plain;
        styled.WithInlineCodeStyle(named, StyleFieldFontSize);
        utassert((styled.InlineCodeStyleFields() & StyleFieldFontSize) == 0);
    }
    gpui::Style box = {};
    box.fontSize = 16.f;
    box.bg = Background(Rgba{255, 0, 0, 255});
    box.border = 1.f;
    box.borderColor = Rgba{0, 0, 255, 255};
    uint32_t fields = StyleFieldFontSize | StyleFieldBg | StyleFieldBorder |
                      StyleFieldBorderColor;
    TextViewStyle styled = plain;
    styled.WithInlineCodeStyle(box, fields);
    utassert(!plain.Equals(styled));
    utassert(styled.InlineCodeStyle().fontSize == 16.f);
    utassert(styled.InlineCodeStyle().bg.color.r == 255);
    utassert(styled.InlineCodeStyle().border == 1.f);
    Rgba white = {255, 255, 255, 255};
    utassert(styled.IsInvertedBy(white));
    TextViewStyle inverted = styled.OnTextColor(white);
    utassert(inverted.InlineCodeStyleFields() == fields);
    utassert(inverted.InlineCodeStyle().fontSize == 16.f);
    utassert(inverted.InlineCodeStyle().bg.color.r == 255);
    utassert(inverted.InlineCodeStyle().borderColor.b == 255);
}

struct InlineCodeBoxView {
    float rem = 16;
    bool viewBorder = false;

    static El* Render(InlineCodeBoxView* self, Ctx* cx) {
        float rem = self->rem;
        gpui::Style box = {};
        box.fontSize = rem;
        box.pad.left = rem * 0.25f;
        box.pad.right = rem * 0.25f;
        box.pad.top = rem * 0.125f;
        box.pad.bottom = rem * 0.125f;
        box.bg = Background(Rgba{255, 0, 0, 255});
        box.border = 1.f;
        box.borderColor = Rgba{0, 0, 255, 255};
        box.radius = rem * 0.25f;
        uint32_t fields = StyleFieldFontSize | StyleFieldPad | StyleFieldBg |
                          StyleFieldBorder | StyleFieldBorderColor |
                          StyleFieldRadius;
        if (self->viewBorder) {
            gpui::Style inherited = {};
            inherited.fontSize = rem;
            inherited.bg = box.bg;
            TextViewDefaults defaults =
                TextViewDefaults::New()
                    .WithStyle(TextViewStyle::Default().WithInlineCodeStyle(
                        inherited, StyleFieldFontSize | StyleFieldBg));
            defaults.Install(cx->app);
            gpui::Style over = {};
            over.border = 1.f;
            over.borderColor = box.borderColor;
            return TextView::New(cx, StrL("before `code` after"))
                ->Font(rem)
                ->InlineCodeStyle(over,
                                  StyleFieldBorder | StyleFieldBorderColor)
                ->IntoEl();
        }
        return TextView::New(cx, StrL("before `code` after"))
            ->Font(rem)
            ->Style(TextViewStyle::Default().WithInlineCodeStyle(box, fields))
            ->IntoEl();
    }
};

// inline_code_style_keeps_equal_size_prose_separate_and_measures_its_box
// and inline_code_view_refinement_keeps_unspecified_style_properties.
static void InlineCodeStyleKeepsEqualSizeProseSeparateAndMeasuresItsBox() {
    App* app = TestAppNew();
    for (float rem : {14.f, 28.f}) {
        Entity<InlineCodeBoxView> view = EntityNew<InlineCodeBoxView>(app);
        InlineCodeBoxView* harness = view.Get(app);
        harness->rem = rem;
        harness->viewBorder = false;
        Window* win = TestWindowOpen(app, view, 800, 200);
        WindowSetRemSize(win, rem);
        TestDraw(win);
        El* root = EntityRender(app, win, win->frameArena, view.id);
        const RuntimeStyle& th = RuntimeStyleNow(app);
        LayoutEl(&win->paint, root, 0, 0, 800, 200, th.fontSize, th.foreground);
        El* code = StreamTextEl(root, StrL("code"));
        El* before = StreamTextEl(root, StrL("before"));
        utassert(code && before);
        if (code && before) {
            utassertnear(code->laidFont, rem);
            utassert(code->style.hasBg && code->style.bg.color.r == 255);
            utassertnear(code->style.border, 1.f);
            utassert(code->style.borderColor.b == 255);
            utassertnear(code->style.radius, rem * 0.25f);
            utassertnear(code->style.pad.left, rem * 0.25f);
            utassert(!before->style.hasBg);
            Size text = MeasureText(&win->paint, StrL("code"), rem, 0, false,
                                    kFontMono);
            utassertnear(code->w, text.w + rem * 0.5f + 2.f);
        }
        // A view refinement keeps the style's font size and background and
        // adds the border it names.
        harness->viewBorder = true;
        TestDraw(win);
        root = EntityRender(app, win, win->frameArena, view.id);
        LayoutEl(&win->paint, root, 0, 0, 800, 200, th.fontSize, th.foreground);
        code = StreamTextEl(root, StrL("code"));
        utassert(code);
        if (code) {
            utassertnear(code->laidFont, rem);
            utassert(code->style.hasBg && code->style.bg.color.r == 255);
            utassertnear(code->style.border, 1.f);
            utassert(code->style.borderColor.b == 255);
        }
    }
    TestAppFree(app);
}

// fades_inline_code_style_background_and_border
static void FadesInlineCodeStyleBackgroundAndBorder() {
    bool wasReduced = MotionReduced();
    MotionSetReduced(false);
    App app;
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    Entity<TextViewState> entity =
        TextViewState::Markdown(&app, StrL("before "));
    TextViewState* state = entity.Get(&app);
    state->SetMotion(TextViewMotion{}.WithStreamFade(10000.f), &app, win);
    TextView::New(&cx, entity)->IntoEl();
    state->PushStr(StrL("`code`"), &app, win);
    gpui::Style box = {};
    box.bg = Background(Rgba{255, 0, 0, 255});
    box.border = 1.f;
    box.borderColor = Rgba{0, 0, 255, 255};
    El* root = TextView::New(&cx, entity)
                   ->InlineCodeStyle(box, StyleFieldBg | StyleFieldBorder |
                                              StyleFieldBorderColor)
                   ->IntoEl();
    El* code = StreamTextEl(root, StrL("code"));
    utassert(code && code->style.hasBg);
    if (code) {
        utassert(code->style.bg.color.a < 20);
        utassert(code->style.borderColor.a < 20);
    }
    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
    MotionSetReduced(wasReduced);
}

static El* FindTextEl(El* e, const char* text) {
    if (!e) {
        return nullptr;
    }
    if (e->text.s && StrEq(e->text, text)) {
        return e;
    }
    for (El* c = e->first; c; c = c->next) {
        if (El* hit = FindTextEl(c, text)) {
            return hit;
        }
    }
    return nullptr;
}

// node.rs gives continuation paragraphs a fixed indent even when an ordered
// marker needs a wider column for the first paragraph.
static void WideListMarkerLeavesTheContinuationIndentUnchanged() {
    InlineImageHost host;
    if (!InlineImageOpen(&host)) {
        InlineImageClose(&host);
        utassert(false);
        return;
    }
    El* root = TextView::New(&host.cx, StrL("12345. Lead paragraph\n\n"
                                            "       Continuation paragraph"))
                   ->Font(16)
                   ->IntoEl();
    LayoutEl(&host.win->paint, root, 0, 0, 420, 200, 16, Rgba{});
    const El* lead = FindTextEl(root, "Lead paragraph");
    const El* continued = FindTextEl(root, "Continuation paragraph");
    utassert(lead && continued);
    if (lead && continued) {
        utassert(lead->x > continued->x && lead->y < continued->y);
        utassertnear(continued->x, 16.f * 1.4f);
    }
    InlineImageClose(&host);
}

static void InlineStyleBoundariesKeepTheWordTogether() {
    InlineImageHost host;
    if (!InlineImageOpen(&host)) {
        InlineImageClose(&host);
        utassert(false);
        return;
    }
    MdRun lead, first, last;
    lead.text = StrL("Some words ");
    lead.next = &first;
    first.text = StrL("pre");
    first.marks = MdBold;
    first.next = &last;
    last.text = StrL("fix");
    MdNode paragraph, doc;
    paragraph.kind = MdKind::Paragraph;
    paragraph.runFirst = &lead;
    doc.kind = MdKind::Doc;
    doc.first = &paragraph;
    auto build = [&](float width) {
        El* root = TextView::New(&host.cx, Str{})->RenderDocument(&doc);
        LayoutEl(&host.win->paint, root, 0, 0, width, 200, 14, Rgba{});
        return root;
    };
    El* wide = build(400);
    El* shaped = FindTextEl(wide, "Some words prefix");
    utassert(shaped && shaped->laidLayout && shaped->lifecycle &&
             shaped->lifecycle->highlightCount == 1);
    if (shaped && shaped->laidLayout) {
        Vec<TextGlyphBox> glyphs;
        TextGlyphBoxes(shaped->laidLayout, shaped->text, &glyphs);
        float width = 0.f;
        for (const TextGlyphBox& glyph : glyphs) {
            if (glyph.lo == 14) width = (glyph.left + glyph.right) * 0.5f;
        }
        El* narrow = FindTextEl(build(width), "Some words prefix");
        utassert(width > 0 && narrow && narrow->laidLayout);
        if (narrow && narrow->laidLayout) {
            VecClear(glyphs);
            TextGlyphBoxes(narrow->laidLayout, narrow->text, &glyphs);
            int before = -1, prefix = -1, suffix = -1;
            for (const TextGlyphBox& glyph : glyphs) {
                if (glyph.lo == 5) before = glyph.row;
                if (glyph.lo == 11) prefix = glyph.row;
                if (glyph.lo == 14) suffix = glyph.row;
            }
            utassert(before >= 0 && prefix > before && suffix == prefix);
        }
    }
    InlineImageClose(&host);
}

static void InlineCodeRefinesItsFontAndDecorations() {
    InlineImageHost host;
    if (!InlineImageOpen(&host)) {
        InlineImageClose(&host);
        utassert(false);
        return;
    }
    Style style;
    style.fontFamily = FontFamilyIntern(StrL("Georgia"));
    char firstFamily[] = "Courier New";
    Str families[] = {Str(firstFamily), StrL("Arial")};
    style.fontFallbacks = FontFallbacksIntern(families, dimofi(families));
    firstFamily[0] = 'X';
    style.italic = true;
    style.underline = true;
    style.strike = true;
    style.fontFeatures = 1 + (uint8_t)FontFeatures::TabularFigures;
    El* root = TextView::New(&host.cx, StrL("Text `123`."))
                   ->InlineCodeStyle(
                       style, StyleFieldFontFamily | StyleFieldFontFeatures |
                                  StyleFieldItalic | StyleFieldUnderline |
                                  StyleFieldStrike | StyleFieldFontFallbacks)
                   ->IntoEl();
    LayoutEl(&host.win->paint, root, 0, 0, 320, 200, 14, Rgba{});
    const El* code = FindTextEl(root, "123");
    utassert(code && code->style.fontFamily == style.fontFamily &&
             code->style.italic && code->style.underline &&
             code->style.strike &&
             code->style.fontFeatures == style.fontFeatures);
    if (code) {
        uint8_t profile = FontFamilyOf(ElTextWeight(code));
        utassert(profile != style.fontFamily &&
                 StrEq(FontFamilyName(profile), "Georgia"));
        FontFallbackList listed = FontFamilyFallbacks(profile);
        utassert(listed.count == 2);
        if (listed.count == 2) {
            utassert(StrEq(listed.families[0], "Courier New") &&
                     StrEq(listed.families[1], "Arial"));
        }
        Style cleared = style;
        cleared.fontFallbacks = FontFallbacksIntern(nullptr, 0);
        El* child = TextEl(host.a, StrL("cleared"));
        StyleApplyFields(&child->style, cleared, StyleFieldFontFallbacks);
        El* holder = Div(host.a)->FontFamilyId(style.fontFamily)->Child(child);
        holder->style.fontFallbacks = style.fontFallbacks;
        LayoutEl(&host.win->paint, holder, 0, 0, 320, 200, 14, Rgba{});
        utassert(FontFamilyOf(ElTextWeight(child)) == style.fontFamily &&
                 child->style.fontFallbacks == cleared.fontFallbacks);
    }
    InlineImageClose(&host);
}

// inline_flow.rs a_word_that_fits_once_kerned_stays_on_the_line and
// a_paragraph_with_an_object_wraps_like_plain_text_when_kerned.
static void HardLineKeepsNativeWrappingBesideAnInlineObject() {
    InlineImageHost host;
    if (!InlineImageOpen(&host)) {
        InlineImageClose(&host);
        utassert(false);
        return;
    }
    host.photo = TestMakeSizedImage(host.app.paint, 16, 16);
    const char* texts[] = {"aa bb. cc", "aa (bb) cc",
                           "The quick brown fox jumps over the lazy dog."};
    for (const char* words : texts) {
        MdRun image;
        image.imgSrc = StrL("inline.png");
        MdRun paragraph;
        paragraph.text = StrDup(host.a, fmt("%s\n", Str(words)));
        paragraph.next = &image;
        MdNode block;
        block.kind = MdKind::Paragraph;
        block.runFirst = &paragraph;
        MdNode doc;
        doc.kind = MdKind::Doc;
        doc.first = &block;
        for (float width : {27.f, 48.f, 110.f}) {
            El* mixed = TextView::New(&host.cx, Str{})
                            ->ImageSource(TestSizedImageSource, host.photo)
                            ->RenderDocument(&doc)
                            ->W(width);
            El* plain = TextView::New(&host.cx, Str(words))->IntoEl()->W(width);
            LayoutEl(&host.win->paint, mixed, 0, 0, width, 200, 14, Rgba{});
            LayoutEl(&host.win->paint, plain, 0, 0, width, 200, 14, Rgba{});
            const El* inFlow = FindTextEl(mixed, words);
            const El* native = FindTextEl(plain, words);
            utassert(inFlow && native && inFlow->style.wrap);
            if (inFlow && native) {
                utassertnear(inFlow->h, native->h);
            }
        }
    }
    InlineImageClose(&host);
}

static El* FindKind(El* e, ElKind kind) {
    if (!e) {
        return nullptr;
    }
    if (e->kind == kind) {
        return e;
    }
    for (El* c = e->first; c; c = c->next) {
        if (El* hit = FindKind(c, kind)) {
            return hit;
        }
    }
    return nullptr;
}

static bool RgbaIs(Rgba c, Rgba color);

struct EditorHostGeometryView {
    static El* Render(EditorHostGeometryView*, Ctx* cx) { return Div(cx->a); }
};

// editor_host.rs: decorated_leaves_still_report_geometry and
// atom_decorations_are_painted_for_custom_nodes_and_images.
static void EditorHostDecorationsFollowLaidOutLeaves() {
    App* app = TestAppNew();
    Window* window =
        TestWindowOpen(app, EntityNew<EditorHostGeometryView>(app), 400, 200);
    Arena* arena = window->frameArena;
    Ctx cx{app, window, arena, {}};
    MdNode* doc = HostNode(arena, MdKind::Doc);
    HostAdd(doc,
            HostPara(arena, "plain wrap across the narrow viewport", true, 1));
    MdNode* mixed = HostPara(arena, "a", true, 2);
    MdRun* styled = HostRun(arena, "bold");
    styled->marks = MdBold;
    mixed->runLast->next = styled;
    MdRun* custom = HostRun(arena, "");
    custom->hasCustom = true;
    custom->custom.text = StrL("fallback");
    styled->next = custom;
    MdRun* image = HostRun(arena, "");
    image->imgSrc = StrL("pic.png");
    custom->next = image;
    mixed->runLast = image;
    HostAdd(doc, mixed);
    HostAdd(doc, HostPara(arena, "unkeyed", false, 1));
    MdNode* code = HostNode(arena, MdKind::Code);
    code->runFirst = code->runLast = HostRun(arena, "a = 1\nb = 2");
    MdSetLeafKey(code, 3);
    HostAdd(doc, code);

    auto draw = [&]() {
        El* root = TextView::New(&cx, Str{})
                       ->CodeBlockHighlighter(TestHighlighter)
                       ->RenderDocument(doc);
        LayoutEl(&window->paint, root, 0, 0, 150, 600, 14, Rgba{});
        return root;
    };
    Rgba blue{10, 20, 250, 111};
    Rgba red{250, 10, 20, 123};
    editor_host::LeafDecoration decorations[] = {
        {1, {4, 100}, blue}, {2, {0, 6}, blue}, {2, {7, 11}, red},
        {2, {8, 8}, blue},   {3, {4, 8}, red},  {42, {0, 7}, red},
    };
    EditorHostBegin(decorations, dimofi(decorations));
    EditorHostBegin();
    El* undecorated = draw();
    const auto* undecoratedLeaf = EditorHostLeaf(1);
    utassert(undecoratedLeaf && undecoratedLeaf->bounds.h > 0);
    Bounds plainBounds = undecoratedLeaf ? undecoratedLeaf->bounds : Bounds{};
    El* plain =
        FindTextEl(undecorated, "plain wrap across the narrow viewport");
    utassert(plain && plain->nWashes == 0);
    EditorHostEnd();

    El* decorated = draw();
    const auto* leaf = EditorHostLeaf(1);
    utassert(leaf && leaf->bounds.w == plainBounds.w &&
             leaf->bounds.h == plainBounds.h);
    plain = FindTextEl(decorated, "plain wrap across the narrow viewport");
    utassert(plain && plain->glyphWashes && plain->nWashes == 1 &&
             plain->washes[0].lo == 4 &&
             plain->washes[0].hi == gpui::len(plain->text));
    El* prose = FindTextEl(decorated, "abold");
    utassert(prose && prose->glyphWashes && prose->nWashes == 1 &&
             prose->washes[0].lo == 0 && prose->washes[0].hi == 5);
    El* atom = FindTextEl(decorated, "fallback");
    utassert(atom && atom->nWashes == 0 && atom->lifecycle &&
             atom->lifecycle->paintOverlayCount == 2 &&
             RgbaIs(atom->lifecycle->paintOverlays[0], blue) &&
             RgbaIs(atom->lifecycle->paintOverlays[1], red));
    if (atom && atom->lifecycle && atom->lifecycle->paintOverlayCount == 2) {
        PaintCtx* paint = &window->paint;
        auto record = [&]() {
            scene::FrameBegin(paint);
            PaintEl(paint, atom);
            Bounds damage;
            scene::FrameEnd(paint, &damage);
            return scene::Stats(paint).prims;
        };
        int decoratedPrimitives = record();
        atom->lifecycle->paintOverlayCount = 0;
        utassert(decoratedPrimitives == record() + 2);
    }
    El* picture = FindKind(decorated, ElKind::Image);
    utassert(picture && picture->lifecycle &&
             picture->lifecycle->paintOverlayCount == 1 &&
             RgbaIs(picture->lifecycle->paintOverlays[0], red));
    El* unkeyed = FindTextEl(decorated, "unkeyed");
    utassert(unkeyed && unkeyed->nWashes == 0);
    const auto* codeLeaf = EditorHostLeaf(3);
    utassert(codeLeaf && StrEq(codeLeaf->text, "a = 1\nb = 2"));
    El* codeText = FindTextEl(decorated, "a = 1\nb = 2");
    utassert(codeText && codeText->lifecycle &&
             codeText->lifecycle->highlightCount == 1 &&
             codeText->nWashes == 1 && codeText->washes[0].lo == 4 &&
             codeText->washes[0].hi == 8);
    EditorHostEnd();
    TestAppFree(app);
}

static bool SpanIs(El* e, Rgba color) {
    if (!e || e->nSpans <= 0) {
        return false;
    }
    for (int i = 0; i < e->nSpans; i++) {
        const Rgba c = e->spans[i].color;
        if (c.r != color.r || c.g != color.g || c.b != color.b ||
            c.a != color.a) {
            return false;
        }
    }
    return true;
}

static bool RgbaIs(Rgba c, Rgba color) {
    return c.r == color.r && c.g == color.g && c.b == color.b && c.a == color.a;
}

// A host foreground recolours the glyphs and nothing else: its span starts
// from a default TextSpan even when the arena it is carved from held other
// bytes (a span read from reused memory painted an opaque wash).
static void HostForegroundSpansOnlyRecolour() {
    App app;
    ThemeSet(&app, ThemeMode::Light);
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* a = ArenaNew();
    memset(Alloc(a, 64 * 1024), 0xff, 64 * 1024);
    a->Reset();
    Ctx cx = {&app, win, a, {}};

    MdNode* doc = ArenaNew<MdNode>(a);
    doc->kind = MdKind::Doc;
    MdNode* paragraph = ArenaNew<MdNode>(a);
    paragraph->kind = MdKind::Paragraph;
    paragraph->hasEditorKey = true;
    paragraph->editorKey = 3;
    MdRun* run = ArenaNew<MdRun>(a);
    run->text = StrL("see Ideas here");
    paragraph->runFirst = paragraph->runLast = run;
    doc->first = doc->last = paragraph;

    ForegroundRange missing = {4, 9, Rgba{194, 65, 12, 255}};
    RenderContext rcx =
        RenderContextWithForegroundRanges(a, RenderContext{}, 3, &missing, 1);
    El* root =
        TextView::New(&cx, Str{})->HostForegrounds(rcx)->RenderDocument(doc);
    El* text = FindTextEl(root, "see Ideas here");
    utassert(text && text->nSpans == 1);
    if (text && text->nSpans == 1) {
        const TextSpan& s = text->spans[0];
        utassert(s.lo == 4 && s.hi == 9);
        utassert(s.bg.a == 0);
        utassert(!s.underline && !s.wavy);
        utassert((int)s.fontWeight == 0);
    }
    ArenaDelete(a);
    delete win;
}

// node.rs
// host_foregrounds_follow_the_render_context_without_entering_the_paragraph_cache
// and host_foregrounds_override_mixed_links_and_preserve_atom_byte_coordinates.
// editor_host.rs render_local_foregrounds_keep_reused_leaf_geometry.
static void HostForegroundsFollowTheRenderContext() {
    App app;
    ThemeSet(&app, ThemeMode::Light);
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    const Rgba red = Rgba{255, 0, 0, 255};
    const Rgba blue = Rgba{0, 0, 255, 255};

    MdNode* doc = ArenaNew<MdNode>(a);
    doc->kind = MdKind::Doc;
    MdNode* paragraph = ArenaNew<MdNode>(a);
    paragraph->kind = MdKind::Paragraph;
    paragraph->hasEditorKey = true;
    paragraph->editorKey = 7;
    MdRun* run = ArenaNew<MdRun>(a);
    run->text = StrL("a中😀link");
    run->marks = (uint8_t)(MdBold | MdItalic | MdLink);
    run->href = StrL("https://example.com");
    paragraph->runFirst = paragraph->runLast = run;
    doc->first = doc->last = paragraph;

    auto paint = [&](const RenderContext& rcx) {
        return TextView::New(&cx, Str{})
            ->HostForegrounds(rcx)
            ->RenderDocument(doc);
    };

    ForegroundRange cover = {0, 12, red};
    RenderContext rcx =
        RenderContextWithForegroundRanges(a, RenderContext{}, 7, &cover, 1);
    El* text = FindTextEl(paint(rcx), "a中😀link");
    utassert(text && text->style.fontBold && text->style.italic);
    utassert(text && text->nUnderlines > 0);
    utassert(SpanIs(text, red));
    utassert(StrEq(run->text, "a中😀link"));
    utassert(run->marks == (uint8_t)(MdBold | MdItalic | MdLink));
    utassert(StrEq(run->href, "https://example.com"));

    ForegroundRange replaced = {0, 12, blue};
    rcx = RenderContextWithForegroundRanges(a, rcx, 7, &replaced, 1);
    utassert(rcx.nForegrounds == 1 && rcx.foregrounds[0].n == 1);
    utassert(RgbaIs(rcx.foregrounds[0].ranges[0].color, blue));
    text = FindTextEl(paint(rcx), "a中😀link");
    utassert(SpanIs(text, blue));

    rcx = RenderContextWithForegroundRanges(a, rcx, 7, nullptr, 0);
    text = FindTextEl(paint(rcx), "a中😀link");
    utassert(text && text->nSpans == 0);

    ForegroundRange split = {2, 3, red};
    rcx = RenderContextWithForegroundRanges(a, RenderContext{}, 7, &split, 1);
    text = FindTextEl(paint(rcx), "a中😀link");
    utassert(text && text->nSpans == 0);

    rcx = RenderContextWithForegroundRanges(a, RenderContext{}, 8, &cover, 1);
    text = FindTextEl(paint(rcx), "a中😀link");
    utassert(text && text->nSpans == 0);

    MdNode* mixed = ArenaNew<MdNode>(a);
    mixed->kind = MdKind::Doc;
    MdNode* leaf = ArenaNew<MdNode>(a);
    leaf->kind = MdKind::Paragraph;
    leaf->hasEditorKey = true;
    leaf->editorKey = 7;
    MdRun* head = ArenaNew<MdRun>(a);
    head->text = StrL("a中😀link");
    head->marks = (uint8_t)(MdBold | MdLink | MdCode);
    head->href = StrL("https://example.com");
    MdRun* atom = ArenaNew<MdRun>(a);
    atom->hasCustom = true;
    atom->custom.text = StrL("long fallback");
    atom->marks = (uint8_t)MdLink;
    atom->href = StrL("https://example.com");
    MdRun* tail = ArenaNew<MdRun>(a);
    tail->text = StrL("尾");
    MdRun* image = ArenaNew<MdRun>(a);
    image->imgSrc = StrL("pic.png");
    MdRun* zee = ArenaNew<MdRun>(a);
    zee->text = StrL("z");
    head->next = atom;
    atom->next = tail;
    tail->next = image;
    image->next = zee;
    leaf->runFirst = head;
    leaf->runLast = zee;
    mixed->first = mixed->last = leaf;
    ForegroundRange layers[3] = {
        {0, 22, red},
        {15, 18, blue},
        {21, 22, blue},
    };
    rcx = RenderContextWithForegroundRanges(a, RenderContext{}, 7, layers, 3);
    El* drawn =
        TextView::New(&cx, Str{})->HostForegrounds(rcx)->RenderDocument(mixed);
    text = FindTextEl(drawn, "a中😀link");
    utassert(SpanIs(text, red) && text->style.fontBold);
    utassert(text->nUnderlines > 0);
    El* object = FindTextEl(drawn, "long fallback");
    utassert(object && object->style.hasColor &&
             RgbaIs(object->style.color, red));
    utassert(object->nUnderlines > 0);
    utassert(SpanIs(FindTextEl(drawn, "尾"), blue));
    utassert(SpanIs(FindTextEl(drawn, "z"), blue));
    El* picture = FindKind(drawn, ElKind::Image);
    utassert(picture && picture->nSpans == 0);
    utassert(!picture->style.hasColor || (!RgbaIs(picture->style.color, red) &&
                                          !RgbaIs(picture->style.color, blue)));

    MdNode* fitted = ArenaNew<MdNode>(a);
    fitted->kind = MdKind::Doc;
    MdNode* first = ArenaNew<MdNode>(a);
    first->kind = MdKind::Paragraph;
    first->hasEditorKey = true;
    first->editorKey = 1;
    MdRun* firstRun = ArenaNew<MdRun>(a);
    firstRun->text = StrL("a中😀");
    first->runFirst = first->runLast = firstRun;
    MdNode* second = ArenaNew<MdNode>(a);
    second->kind = MdKind::Paragraph;
    second->hasEditorKey = true;
    second->editorKey = 2;
    MdRun* secondRun = ArenaNew<MdRun>(a);
    secondRun->text = StrL("a中😀tail");
    second->runFirst = second->runLast = secondRun;
    first->next = second;
    fitted->first = first;
    fitted->last = second;
    ForegroundRange wide = {0, 15, red};
    ForegroundRange narrow = {0, 8, red};
    RenderContext geo =
        RenderContextWithForegroundRanges(a, RenderContext{}, 1, &narrow, 1);
    geo = RenderContextWithForegroundRanges(a, geo, 2, &wide, 1);
    El* before =
        TextView::New(&cx, Str{})->HostForegrounds(geo)->RenderDocument(fitted);
    LayoutEl(&win->paint, before, 0, 0, 300, 400, 16, Rgba{});
    El* beforeA = FindTextEl(before, "a中😀");
    El* beforeB = FindTextEl(before, "a中😀tail");
    utassert(beforeA && beforeB);
    float aw = beforeA->w;
    float ah = beforeA->h;
    float bw = beforeB->w;
    float bh = beforeB->h;
    ForegroundRange again = {0, 15, blue};
    geo = RenderContextWithForegroundRanges(a, geo, 1, &again, 1);
    geo = RenderContextWithForegroundRanges(a, geo, 2, &again, 1);
    utassert(geo.nForegrounds == 2);
    utassert(geo.foregrounds[0].key == 1 && geo.foregrounds[0].n == 1);
    utassert(RgbaIs(geo.foregrounds[0].ranges[0].color, blue));
    El* after =
        TextView::New(&cx, Str{})->HostForegrounds(geo)->RenderDocument(fitted);
    LayoutEl(&win->paint, after, 0, 0, 300, 400, 16, Rgba{});
    El* afterA = FindTextEl(after, "a中😀");
    El* afterB = FindTextEl(after, "a中😀tail");
    utassert(afterA && afterA->w == aw && afterA->h == ah);
    utassert(afterB && afterB->w == bw && afterB->h == bh);
    utassert(SpanIs(afterA, blue) && SpanIs(afterB, blue));

    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

static void CollectLeafText(El* e, StrBuilder* out) {
    if (!e || !out) {
        return;
    }
    if (e->text.s) {
        out->Append(e->text);
    }
    for (El* c = e->first; c; c = c->next) {
        CollectLeafText(c, out);
    }
}

static bool TextHas(Str hay, const char* needle) {
    int n = 0;
    if (needle) {
        while (needle[n]) {
            n++;
        }
    }
    if (n == 0) {
        return true;
    }
    for (int i = 0; i + n <= len(hay); i++) {
        if (memcmp(hay.s + i, needle, (size_t)n) == 0) {
            return true;
        }
    }
    return false;
}

// html_paragraph_ids.rs html_paragraphs_paint_their_own_text. Span-less
// HTML paragraphs shared one element id upstream and then painted only the
// last paragraph. Layout here is by tree position, so each paragraph is
// its own elements; this checks their text is still in the tree.
static void HtmlParagraphsPaintTheirOwnText() {
    App app;
    ThemeSet(&app, ThemeMode::Light);
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};
    const char* html =
        "<p>1 at the end <code>y</code></p>\n"
        "<p>2 in the middle <code>y</code> z</p>\n"
        "<p>3 link <a href=\"#\">w <code>y</code> v</a> z</p>\n"
        "<p>4 link <a href=\"#\">w <code>y</code></a> z</p>\n"
        "<p>5 <code>y</code> at the start</p>\n"
        "<p>6 two <code>a</code> and <code>b</code> end</p>";
    El* view = TextView::NewHtml(&cx, Str(html))->IntoEl();
    LayoutEl(&win->paint, view, 0, 0, 600, 800, 16, Rgba{});
    StrBuilder built;
    CollectLeafText(view, &built);
    Str painted = built.TakeStr();
    const char* fragments[] = {
        "1 at the end", "2 in the middle", "3 link",
        "4 link",       "at the start",    "6 two",
    };
    for (const char* fragment : fragments) {
        utassert(TextHas(painted, fragment));
    }
    StrFree(painted);
    WindowKeyedFree(win);
    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
    AppGlobalClear(&app);
}

// format/markdown.rs
// task_marker_is_the_bracketed_check_wherever_the_item_text_starts.
static void CollectTaskMarkers(MdNode* n, Vec<Span>* out) {
    if (!n) {
        return;
    }
    if (n->kind == MdKind::Item && n->markerStart >= 0) {
        Span span;
        span.start = n->markerStart;
        span.end = n->markerEnd;
        VecAppend(*out, span);
    }
    for (MdNode* c = n->first; c; c = c->next) {
        CollectTaskMarkers(c, out);
    }
}

static int TaskRFind(Str hay, Str needle) {
    if (len(needle) <= 0 || len(needle) > len(hay)) {
        return -1;
    }
    for (int at = len(hay) - len(needle); at >= 0; at--) {
        if (memcmp(hay.s + at, needle.s, (size_t)len(needle)) == 0) {
            return at;
        }
    }
    return -1;
}

static void TaskMarkerIsTheBracketedCheckWhereverTheItemTextStarts(Arena* a) {
    const char* sources[] = {
        "- [ ] [link](https://example.com)",
        "> - [x] quoted",
        "- [X]\n  on the next line",
        "- [a]: https://example.com\n  [ ] after a definition",
    };
    const char* markers[] = {"[ ]", "[x]", "[X]", "[ ]"};
    for (int i = 0; i < 4; i++) {
        Str source = Str(sources[i]);
        MdNode* doc = ParseMarkdown(a, source);
        Vec<Span> found;
        CollectTaskMarkers(doc, &found);
        Str marker = Str(markers[i]);
        int start = TaskRFind(source, marker);
        utassert(len(found) == 1 && start >= 0);
        if (len(found) == 1) {
            utassert(found[0].start == start);
            utassert(found[0].end == start + len(marker));
        }
        VecReset(found);
    }
}

// text_view.rs task checkbox clicks. The source and the six expected
// ranges are the Rust test's; the checkbox is 16px before the label.
static const char* kTaskList =
    "- [ ] Open\n  - [x] Nested\n* [X] Star\n+ [ ] Plus\n1. [x] One\n2) [ ] "
    "Two\n";
static const char* kTaskLabels[] = {"Open", "Nested", "Star",
                                    "Plus", "One",    "Two"};

struct TaskListHost {
    App* app = nullptr;
    Entity<TextViewState> text;
    bool collect = false;
    int containerClicks = 0;
    TaskToggleEvent reported[8] = {};
    int nReported = 0;

    static void OnContainer(TaskListHost* self, Ctx*, const ClickEvent*) {
        if (self) {
            self->containerClicks++;
        }
    }

    static void OnToggle(TaskListHost* self, Ctx*, const TaskToggleEvent* ev) {
        if (!self || !ev || self->nReported >= 8) {
            return;
        }
        self->reported[self->nReported++] = *ev;
    }

    static El* Render(TaskListHost* self, Ctx* cx) {
        TextView* view = TextView::New(cx, self->text)->Font(16);
        if (self->collect) {
            view->OnTaskToggle(Listen(cx, &TaskListHost::OnToggle));
        }
        return Div(cx->a)
            ->PathClick(StrL("task-list-container"))
            ->W(300)
            ->Font(16)
            ->OnClick(Listen(cx, &TaskListHost::OnContainer))
            ->Child(TextSelectionLayer::New(cx))
            ->Child(view->IntoEl());
    }
};

static const TextHit* ExactLabel(Window* win, const char* label);

#if GPUI_MARKDOWN_FULL
// text_view.rs image_alone_in_a_paragraph_keeps_the_room_below_the_line.
static float NextParagraphTop(const char* markdown) {
    struct View {
        Entity<TextViewState> state;
        RenderImage* image = nullptr;

        static El* Render(View* self, Ctx* cx) {
            return TextView::New(cx, self->state)
                ->ImageSource(TestSizedImageSource, self->image)
                ->IntoEl();
        }
    };
    App* app = TestAppNew();
    auto entity = EntityNew<View>(app);
    View* view = entity.Get(app);
    view->image = TestMakeSizedImage(app->paint, 64, 64);
    view->state = TextViewState::Markdown(app, Str(markdown));
    Window* win = TestWindowOpen(app, entity, 320, 240, 1);
    TestRunUntilParked(app);
    TestDraw(win);
    const TextHit* next = ExactLabel(win, "Next");
    float top = next ? next->bounds.y : -1.f;
    TestAppFree(app);
    return top;
}

static void ImageAloneInAParagraphKeepsTheRoomBelowTheLine() {
    if (!TestMarkdownIsFull()) return;
    const char* alone[] = {
        "<img src=\"test://a\" height=\"40\">\n\nNext",
        "<img src=\"test://a\" height=\"20\">\n\nNext",
    };
    const char* beside[] = {
        "<img src=\"test://a\" height=\"40\"> a\n\nNext",
        "<img src=\"test://a\" height=\"20\"> a\n\nNext",
    };
    float heights[] = {40.f, 20.f};
    for (int i = 0; i < 2; i++) {
        float lone = NextParagraphTop(alone[i]);
        float withWord = NextParagraphTop(beside[i]);
        utassert(lone > 0 && lone == withWord);
        utassert(lone > heights[i]);
    }
}
#endif

static const TextHit* ExactLabel(Window* win, const char* label) {
    Str want = Str(label);
    for (int i = 0; i < len(win->paint.texts); i++) {
        if (StrEq(win->paint.texts[i].text, want)) {
            return &win->paint.texts[i];
        }
    }
    return nullptr;
}

// text_view.rs selection_change_tests.
static void TextViewReportsSettledSelections() {
    struct Root {
        Entity<TextViewState> state;
        TextViewSelection last;
        char text[64] = {};
        int reports = 0;
        bool hasSelection = false;

        static void OnSelection(Root* self, Ctx*, const TextViewSelection* ev) {
            ++self->reports;
            self->hasSelection = ev != nullptr;
            self->last = ev ? *ev : TextViewSelection{};
            StrCopyCapped(self->text, dimofi(self->text), self->last.text);
            self->last.text = Str(self->text);
        }

        static El* Render(Root* self, Ctx* cx) {
            return Div(cx->a)
                ->W(400)
                ->Child(TextSelectionLayer::New(cx))
                ->Child(TextView::New(cx, self->state)
                            ->OnSelectionChange(Listen(cx, &OnSelection))
                            ->IntoEl());
        }
    };
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<Root>(app);
    Root* root = entity.Get(app);
    root->state = TextViewState::Markdown(app, StrL("hello world again"));
    Window* win = TestWindowOpen(app, entity, 440, 100, 1);
    TextViewState* state = root->state.Get(app);
    const TextHit* hit = ExactLabel(win, "hello world again");
    utassert(hit != nullptr && root->reports == 0);
    if (!hit) {
        TestAppFree(app);
        return;
    }
    Point start = TextHitCaretPoint(&win->paint, *hit, 0, false);
    Point end = TextHitCaretPoint(&win->paint, *hit, 11, true);
    Point word = TextHitCaretPoint(&win->paint, *hit, 8, false);
    Point other = TextHitCaretPoint(&win->paint, *hit, 14, false);

    TestSimulateClick(win, other);
    TestDraw(win);
    utassert(root->reports == 0);
    TestSimulateMouseDown(win, start);
    TestSimulateMouseMove(win, end, true);
    TestDraw(win);
    utassert(root->reports == 0);
    TestSimulateMouseUp(win, end);
    TestDraw(win);
    utassert(root->reports == 1 && root->hasSelection);
    utassert(StrEq(root->last.text, StrL("hello world")));
    utassert(root->last.hasPosition && root->last.position.x == end.x &&
             root->last.position.y == end.y);
    if (TestMarkdownIsFull())
        utassert(root->last.hasSourceRange &&
                 root->last.sourceRange.start == 0 &&
                 root->last.sourceRange.end == 11);

    TestSimulateClick(win, other);
    TestDraw(win);
    utassert(root->reports == 2 && !root->hasSelection);
    TestSimulateMouseDown(win, word, MouseButton::Left, {}, 2);
    TestDraw(win);
    utassert(root->reports == 3 && root->hasSelection);
    utassert(StrEq(root->last.text, StrL("world")) && root->last.hasPosition);
    if (TestMarkdownIsFull())
        utassert(root->last.hasSourceRange &&
                 root->last.sourceRange.start == 6 &&
                 root->last.sourceRange.end == 11);
    TestSimulateMouseUp(win, word, MouseButton::Left, {}, 2);
    TestDraw(win);
    utassert(root->reports == 3);

    state->SetText(StrL("hello **world**"), app, win);
    TestDraw(win);
    utassert(root->reports == 4 && !root->hasSelection);
    state->SelectAll(win, app);
    TestDraw(win);
    utassert(root->reports == 5 && root->hasSelection);
    utassert(StrEq(root->last.text, StrL("hello world")) &&
             !root->last.hasPosition && root->last.hasSourceRange &&
             root->last.sourceRange.start == 0 &&
             root->last.sourceRange.end == 15);
    TestDraw(win);
    utassert(root->reports == 5);
    TextSelection::Clear(win, app);
    TestDraw(win);
    utassert(root->reports == 6 && !root->hasSelection);
    state->ClearSelection(win, app);
    TestDraw(win);
    utassert(root->reports == 6);
    utassert(len(win->focusEls) == 1);
    if (len(win->focusEls) == 1) {
        TestFocus(win, FocusHandle{win->focusEls[0].id});
        utassert(TestDispatchAction(win, input::SelectAll()));
    }
    utassert(root->reports == 7 && root->hasSelection &&
             !root->last.hasPosition);
    TestDraw(win);
    utassert(root->reports == 7);
    state->ClearSelection(win, app);
    TestDraw(win);
    utassert(root->reports == 8 && !root->hasSelection);
    TestAppFree(app);
}

// Clicks each checkbox, then the word Open. Returns container clicks.
static int ClickTaskList(bool collect, TaskListHost** hostOut) {
    App* app = TestAppNew();
    utassert(app);
    if (!app) {
        return -1;
    }
    Entity<TaskListHost> host = EntityNew<TaskListHost>(app);
    TaskListHost* h = host.Get(app);
    utassert(h);
    if (!h) {
        TestAppFree(app);
        return -1;
    }
    h->app = app;
    h->collect = collect;
    h->text = TextViewState::Markdown(app, Str(kTaskList));
    Window* win = TestWindowOpen(app, host, 800, 600, 1);
    utassert(win);
    if (!win) {
        TestAppFree(app);
        return -1;
    }
    TestRunUntilParked(app);
    TestDraw(win);
    for (const char* label : kTaskLabels) {
        const TextHit* hit = ExactLabel(win, label);
        utassert(hit);
        if (!hit) {
            continue;
        }
        // text_position(label, 0) is 1px inside the glyph, mid-line, then
        // 16px to the left where the checkbox sits.
        Point at = {hit->bounds.x + 1.f - 16.f,
                    hit->bounds.y + hit->bounds.h * 0.5f};
        TestSimulateClick(win, at);
        TestDraw(win);
    }
    const TextHit* open = ExactLabel(win, "Open");
    utassert(open);
    if (open) {
        Point at = {open->bounds.x + 1.f,
                    open->bounds.y + open->bounds.h * 0.5f};
        TestSimulateClick(win, at);
    }
    int clicks = h->containerClicks;
    if (hostOut) {
        *hostOut = h;
    }
    return clicks;
}

static void TaskCheckboxClickReportsItsNewStateItemAndMarker() {
    TaskListHost* host = nullptr;
    int clicks = ClickTaskList(true, &host);
    utassert(host && host->nReported == 6);
    struct Want {
        bool checked;
        const char* item;
        const char* marker;
    };
    Want want[] = {
        {true, "- [ ] Open\n  - [x] Nested", "[ ]"},
        {false, "- [x] Nested", "[x]"},
        {false, "* [X] Star", "[X]"},
        {true, "+ [ ] Plus", "[ ]"},
        {false, "1. [x] One", "[x]"},
        {true, "2) [ ] Two", "[ ]"},
    };
    if (host && host->nReported == 6) {
        for (int i = 0; i < 6; i++) {
            Str item = Str(want[i].item);
            Str marker = Str(want[i].marker);
            // find, not rfind: the nested item is also a suffix of the first.
            const char* at = strstr(kTaskList, want[i].item);
            int itemStart = at ? (int)(at - kTaskList) : -1;
            int markerAt = TaskRFind(item, marker);
            int markerStart = itemStart + markerAt;
            const TaskToggleEvent& ev = host->reported[i];
            utassert(ev.Checked() == want[i].checked);
            utassert(ev.ItemRange().start == itemStart);
            utassert(ev.ItemRange().end == itemStart + len(item));
            utassert(ev.MarkerRange().start == markerStart);
            utassert(ev.MarkerRange().end == markerStart + len(marker));
        }
    }
    utassert(clicks == 1);
    if (host && host->app) {
        TestAppFree(host->app);
    }
}

static void TaskCheckboxesWithoutAHandlerAreNotInteractive() {
    TaskListHost* host = nullptr;
    int clicks = ClickTaskList(false, &host);
    utassert(clicks == 7);
    if (host && host->app) {
        TestAppFree(host->app);
    }
}

struct LinkTooltipTestView {
    Entity<TextViewState> text;
    bool covered = true;
    bool twice = false;
    Bounds preview = {};

    static El* BuildPreview(Ctx* cx, Str url, void* data) {
        auto* self = (LinkTooltipTestView*)data;
        utassert(StrEq(url, StrL("file:///tmp/report.json")));
        return Div(cx->a)
            ->W(180)
            ->H(24)
            ->BoundsOut(&self->preview)
            ->Child(TextEl(cx->a, StrL("/tmp/report.json")));
    }

    static El* Render(LinkTooltipTestView* self, Ctx* cx) {
        self->preview = {};
        El* root = Div(cx->a)->FlexCol()->W(160);
        for (int i = 0; i < (self->twice ? 2 : 1); i++) {
            root->Child(TextView::New(cx, self->text)
                            ->LinkTooltip(BuildPreview, self)
                            ->IntoEl()
                            ->W(160));
        }
        if (self->covered) {
            root->Child(Div(cx->a)->Absolute()->Inset0()->StopMouseDown());
        }
        return root;
    }
};

struct LinkHoverProbe {
    Entity<TextViewState> text;
    int reports = 0;
    int urlLen = 0;
    char url[160] = {};

    static void OnHover(LinkHoverProbe* self, Ctx*,
                        const TextViewLinkHoverEvent* ev) {
        self->reports++;
        int n = len(ev->url);
        if (n > 159) n = 159;
        if (n > 0 && ev->url.s) memcpy(self->url, ev->url.s, (size_t)n);
        self->url[n] = 0;
        self->urlLen = n;
    }

    static El* Render(LinkHoverProbe* self, Ctx* cx) {
        return TextView::New(cx, self->text)
            ->OnLinkHover(Listen(cx, &LinkHoverProbe::OnHover))
            ->IntoEl()
            ->W(400);
    }
};

// text/text_view.rs link_hover_reports_entering_and_leaving_a_link.
static void LinkHoverReportsEnteringAndLeavingALink() {
    App* app = TestAppNew();
    auto view = EntityNew<LinkHoverProbe>(app);
    auto* self = view.Get(app);
    self->text = TextViewState::Markdown(
        app, StrL("[a link](https://example.com/a) and text"));
    Window* win = TestWindowOpen(app, view, 640, 320, 1);
    utassert(self->reports == 0);
    Bounds link = {};
    for (const HitRect& hit : win->paint.hits) {
        if (len(hit.linkHoverUrl) == 0) continue;
        link = hit.bounds;
        break;
    }
    utassert(link.w > 0);
    TestSimulateMouseMove(win, {link.x + 1, link.CenterY()});
    utassert(self->reports == 1);
    utassert(
        StrEq(Str(self->url, self->urlLen), StrL("https://example.com/a")));
    TestSimulateMouseMove(win, {link.CenterX(), link.CenterY()});
    utassert(self->reports == 1);
    TestSimulateMouseMove(win, {500, 300});
    utassert(self->reports == 2 && self->urlLen == 0);
    TestAppFree(app);
}

// text/text_view.rs link_tooltip_follows_the_pointer_and_clears_on_exit.
static void LinkTooltipFollowsThePointerAndClearsOnExit() {
    App* app = TestAppNew();
    auto view = EntityNew<LinkTooltipTestView>(app);
    auto* self = view.Get(app);
    self->text = TextViewState::Markdown(
        app, StrL("[preview destination with a label that wraps over several "
                  "lines](file:///tmp/report.json)"));
    Window* win = TestWindowOpen(app, view, 640, 320, 1);
    Bounds firstRow = {};
    Bounds secondRow = {};
    for (int i = 0; i < len(win->paint.hits); i++) {
        const HitRect& hit = win->paint.hits[i];
        if (!hit.linkTooltip) {
            continue;
        }
        if (firstRow.w == 0) {
            firstRow = hit.bounds;
        } else if (hit.bounds.y > firstRow.y) {
            secondRow = hit.bounds;
            break;
        }
    }
    utassert(firstRow.w > 22 && secondRow.w > 0);
    Point start = {firstRow.x + 2, firstRow.CenterY()};
    TestSimulateMouseMove(win, start);
    TestDraw(win);
    utassert(self->preview.w == 0);

    self->covered = false;
    TestDraw(win);
    utassert(win->animFrame);
    TestDraw(win);
    Bounds first = self->preview;
    utassert(first.w == 180 && !win->animFrame);
    TestSimulateMouseMove(win, {start.x + 20, start.y});
    TestDraw(win);
    utassertnear(self->preview.x - first.x, 20);
    utassertnear(self->preview.y, first.y);

    TestSimulateMouseMove(win, {secondRow.CenterX(), secondRow.CenterY()});
    TestDraw(win);
    utassert(self->preview.w == 180);
    self->covered = true;
    TestDraw(win);
    TestDraw(win);
    utassert(self->preview.w == 0);

    self->covered = false;
    TestDraw(win);
    TestSimulateMouseMove(win, {200, start.y});
    TestDraw(win);
    utassert(self->preview.w == 0);
    TestAppFree(app);
}

// text_view.rs link_tooltip_shows_on_one_of_two_renderings_of_a_document.
static void ALinkTooltipTracksOneRenderingOfASharedDocument() {
    App* app = TestAppNew();
    auto view = EntityNew<LinkTooltipTestView>(app);
    auto* self = view.Get(app);
    self->text = TextViewState::Markdown(
        app, StrL("[preview](file:///tmp/report.json)"));
    self->covered = false;
    self->twice = true;
    Window* win = TestWindowOpen(app, view, 640, 320, 1);
    Bounds first, second;
    for (const HitRect& hit : win->paint.hits) {
        if (!hit.linkTooltip) continue;
        if (first.w == 0)
            first = hit.bounds;
        else if (hit.bounds.y > first.y) {
            second = hit.bounds;
            break;
        }
    }
    utassert(first.w > 0 && second.w > 0);
    TestSimulateMouseMove(win, {first.CenterX(), first.CenterY()});
    TestDraw(win);
    TestDraw(win);
    utassert(self->preview.w == 180 && !win->animFrame);
    TestSimulateMouseMove(win, {second.CenterX(), second.CenterY()});
    TestDraw(win);
    TestDraw(win);
    utassert(self->preview.w == 180 && !win->animFrame);
    const TooltipOverlay* overlay = Entity<TooltipOverlay>{win->tooltip}
                                        .Get(app);
    utassert(overlay && overlay->content.linkRendering
                            .Contains({second.CenterX(), second.CenterY()}));
    utassert(overlay && !overlay->content.linkRendering
                             .Contains({first.CenterX(), first.CenterY()}));
    TestAppFree(app);
}

struct TextViewLinkRewriteProbe {
    Entity<TextViewState> state;
    bool rewrite = false;
    bool keepRemoved = false;
    bool sawReferenceTitle = false;
    char activated[64] = {};

    static bool Rewrite(TextViewLink* link, const App*, void* data) {
        auto* self = (TextViewLinkRewriteProbe*)data;
        if (StrEq(link->url, "app://deleted")) return self->keepRemoved;
        if (StrEq(link->url, "https://reference.example")) {
            self->sawReferenceTitle |= StrEq(link->title, "Reference title");
            Str decorated = fmt("https://%s.example/unused", StrL("moved"));
            link->Url(Str(decorated.s, len(StrL("https://moved.example"))));
        } else if (StrEq(link->url, "https://image.example")) {
            link->Url(StrL("https://moved-image.example"));
        }
        return true;
    }

    static void Activate(TextViewLinkRewriteProbe* self, Ctx*,
                         const ClickEvent*, int64_t url) {
        snprintf(self->activated, sizeof(self->activated), "%s",
                 (const char*)(intptr_t)url);
    }

    static El* Preview(Ctx*, Str, void*) { return nullptr; }

    static El* Render(TextViewLinkRewriteProbe* self, Ctx* cx) {
        auto* text =
            TextView::New(cx, self->state)
                ->OnLink(Listen(cx, &TextViewLinkRewriteProbe::Activate))
                ->LinkTooltip(&TextViewLinkRewriteProbe::Preview);
        if (self->rewrite) text->Link(&TextViewLinkRewriteProbe::Rewrite, self);
        return text->IntoEl();
    }
};

#if GPUI_MARKDOWN_FULL
static const HitRect* FindRewrittenLink(const Window* win, Str url) {
    for (const HitRect& hit : win->paint.hits) {
        if (hit.linkTooltip && StrEq(hit.linkTooltip->url, url)) return &hit;
    }
    return nullptr;
}

// text/node.rs link_hook_replaces_or_drops_links_and_the_cache_follows_it.
static void TextViewRewritesLinksOnEachFrame() {
    Str source = StrL(
        "[live](https://live.example) [dead](app://deleted) [cited][ref]\n\n"
        "[\x60inline\x60][ref] "
        "[![alt](assets/icons/heart.svg)](https://image.example)\n\n"
        "[ref]: https://reference.example \"Reference title\"");
    App* app = TestAppNew();
    auto view = EntityNew<TextViewLinkRewriteProbe>(app);
    auto* probe = view.Get(app);
    probe->state = TextViewState::Markdown(app, source);
    Window* win = TestWindowOpen(app, view, 500, 240);
    TestRunUntilParked(app);
    TestDraw(win);
    utassert(FindRewrittenLink(win, StrL("app://deleted")));
    utassert(FindRewrittenLink(win, StrL("https://reference.example")));
    utassert(FindRewrittenLink(win, StrL("https://image.example")));

    probe->rewrite = true;
    TestDraw(win);
    utassert(!FindRewrittenLink(win, StrL("app://deleted")));
    utassert(!FindRewrittenLink(win, StrL("https://reference.example")));
    utassert(FindRewrittenLink(win, StrL("https://live.example")));
    utassert(FindRewrittenLink(win, StrL("https://moved-image.example")));
    utassert(probe->sawReferenceTitle);
    const HitRect* rewritten =
        FindRewrittenLink(win, StrL("https://moved.example"));
    utassert(rewritten);
    if (rewritten) {
        Point point = {rewritten->bounds.CenterX(), rewritten->bounds
                                                        .CenterY()};
        TestSimulateClick(win, point);
        utassert(StrEq(Str(probe->activated), "https://moved.example"));
    }
    El* root = EntityRender(app, win, win->frameArena, view.id);
    El* shaped = FindTextEl(root, "live dead cited");
    utassert(shaped && shaped->lifecycle);
    if (shaped && shaped->lifecycle) {
        bool dead = false;
        bool cited = false;
        for (int i = 0; i < shaped->lifecycle->highlightCount; i++) {
            const TextHighlight& run = shaped->lifecycle->highlights[i];
            if (run.style.underline.thickness <= 0) continue;
            dead |= run.lo < 9 && run.hi > 5;
            cited |= run.lo == 10 && run.hi == 15;
        }
        utassert(!dead && cited);
    }
    utassert(StrEq(probe->state.Get(app)->Source(), source));

    probe->keepRemoved = true;
    TestDraw(win);
    utassert(FindRewrittenLink(win, StrL("app://deleted")));
    TestAppFree(app);
}
#endif

struct TextFlowBubbleView {
    Entity<TextViewState> text;
    float widths[2] = {300, 220};
    Bounds bubbles[2];
    int copies = 1;

    static El* Render(TextFlowBubbleView* self, Ctx* cx) {
        El* row = Div(cx->a)->FlexRow()->SizeFull()->ItemsStart();
        for (int i = 0; i < self->copies; i++) {
            row->Child(
                Div(cx->a)
                    ->FlexCol()
                    ->ItemsStart()
                    ->MaxW(self->widths[i])
                    ->BoundsOut(&self->bubbles[i])
                    ->Child(gpui::TextView::New(cx, self->text)->IntoEl()));
        }
        return row;
    }
};

// inline_flow.rs: a shrink-to-fit bubble can trigger several width probes.
// C++ reuses the measured leaves and the taffy nodes at both positions.
static void ShrinkToFitTextFlowKeepsItsMeasurements() {
    constexpr auto answer = StrL(
        "Call `foo` now, then **bold** the result and pass it to `bar` before "
        "the next frame lays the answer out once more.");
    for (int copies : {1, 2}) {
        App* app = TestAppNew();
        auto entity = EntityNew<TextFlowBubbleView>(app);
        auto* view = entity.Get(app);
        view->copies = copies;
        view->text = TextViewState::Markdown(app, answer);
        Window* win = TestWindowOpen(app, entity, 800, 400);
        TestRunUntilParked(app);
        for (int widthPass = 0; widthPass < 2; widthPass++) {
            TestDraw(win);
            for (int i = 0; i < copies; i++) {
                utassert(view->bubbles[i].w > 20 &&
                         view->bubbles[i].w <= view->widths[i] + 0.1f);
            }
            int shaped = win->paint.textCache.used;
            utassert(shaped > 0);
            for (int frame = 0; frame < 3; frame++) {
                TestDraw(win);
                LayoutCacheStats stats = LayoutCacheLastStats(win->layout);
                utassert(stats.nodes > 0 && stats.made == 0 &&
                         stats.remeasured == 0 && stats.restyled == 0);
                utassert(win->paint.textCache.used == shaped);
            }
            view->widths[0] -= 27;
        }
        TestAppFree(app);
    }
}

// text_view.rs inline_image_without_size_is_drawn_at_its_intrinsic_size
// and inline_image_wider_than_the_view_wraps_the_text_after_it.
static void FirstFrameShapesTextAroundTheDecodedInlineImage() {
    struct ImageSourceRoot {
        Entity<TextViewState> text;
        RenderImage* image = nullptr;

        static El* Render(ImageSourceRoot* self, Ctx* cx) {
            return Div(cx->a)
                ->W(420)
                ->Child(TextView::New(cx, self->text)
                            ->Selectable()
                            ->ImageSource(TestSizedImageSource, self->image)
                            ->IntoEl());
        }
    };

    for (int width : {200, 600}) {
        App* app = TestAppNew();
        component::Init(app);
        auto root = EntityNew<ImageSourceRoot>(app);
        ImageSourceRoot* self = root.Get(app);
        self->text = TextViewState::Markdown(
            app, StrL("Before ![dot](test://dot) after"));
        RenderImage* image = TestMakeSizedImage(app->paint, width, 60);
        self->image = image;
        utassert(image != nullptr);

        Window* win = TestWindowOpen(app, root, 520, 240, 1);
        const TextHit* before = ExactLabel(win, "Before ");
        const TextHit* after = ExactLabel(win, " after");
        if (!before) before = ExactLabel(win, "Before");
        if (!after) after = ExactLabel(win, "after");
        utassert(before && after);
        if (before && after) {
            if (width == 200) {
                utassertnear(before->bounds.y, after->bounds.y);
                utassert(after->bounds.x - before->bounds.Right() > 180);
                // inline.rs: a drag can start above the glyphs beside the
                // picture and keep the Markdown source mapping.
                for (const TextHit& hit : win->paint.texts) {
                    if (!hit.atom) continue;
                    Point start = {before->bounds.x + 1, hit.bounds.y + 2};
                    Point end = {after->bounds.Right(), after->bounds
                                                            .CenterY()};
                    utassert(start.y < before->bounds.y);
                    utassert(
                        TextSelectionIsSelectableAt(win, start.x, start.y));
                    utassert(!TextSelectionIsSelectableAt(
                        win, hit.bounds.CenterX(), start.y));
                    TestSimulateMouseDown(win, start);
                    TestSimulateMouseMove(win, end, true);
                    TestSimulateMouseUp(win, end);
                    TestDraw(win);
                    TextViewState* state = self->text.Get(app);
                    utassert(state->HasSelection(win));
                    if (TestMarkdownIsFull()) {
                        Span range;
                        utassert(state->SelectedSourceRange(win, &range));
                        utassert(range.start == 0 && range.end == 31);
                    }
                    break;
                }
            } else {
                utassert(after->bounds.y > before->bounds.y);
            }
        }
        TestAppFree(app);
        RenderImageRelease(image);
    }
}

static void LinkedImagesSharePrimaryAndAuxiliaryActivation() {
    struct View {
        Entity<TextViewState> text;
        RenderImage* image = nullptr;
        Vec<MouseButton> buttons;
        int parentClicks = 0;

        static void Activate(View* self, Ctx*, const ClickEvent* event,
                             int64_t href) {
            utassert(
                StrEq(Str((const char*)href), StrL("https://example.test")));
            VecAppend(self->buttons, event->button);
        }

        static void ParentClick(View* self, Ctx*, const ClickEvent*) {
            self->parentClicks++;
        }

        static El* Render(View* self, Ctx* cx) {
            return Div(cx->a)
                ->W(420)
                ->OnClick(Listen(cx, &ParentClick))
                ->Child(TextView::New(cx, self->text)
                            ->Selectable()
                            ->OnLink(Listen(cx, &Activate, 0))
                            ->ImageSource(TestSizedImageSource, self->image)
                            ->IntoEl());
        }
    };
    const Str docs[] = {
        StrL("[![dot](test://dot)](https://example.test)"),
        StrL("Before [![dot](test://dot)](https://example.test) after"),
        StrL("Before [![The build graph](test://dot)](https://example.test) "
             "after"),
    };
    for (int caseIndex = 0; caseIndex < dimofi(docs); caseIndex++) {
        Str doc = docs[caseIndex];
        App* app = TestAppNew();
        component::Init(app);
        auto root = EntityNew<View>(app);
        View* view = root.Get(app);
        view->text = TextViewState::Markdown(app, doc);
        RenderImage* image =
            caseIndex < 2 ? TestMakeSizedImage(app->paint, 100, 40) : nullptr;
        view->image = image;
        Window* win = TestWindowOpen(app, root, 480, 240, 1);
        Bounds target = {};
        for (const HitRect& hit : win->paint.hits) {
            if (hit.auxiliaryClick) {
                target = hit.bounds;
                break;
            }
        }
        utassert(target.w > 0 && target.h > 0);
        if (caseIndex == 2) {
            int atoms = 0;
            for (const TextHit& hit : win->paint.texts) {
                if (hit.atom) {
                    atoms++;
                    utassertnear(hit.bounds.w, target.w);
                    utassertnear(hit.bounds.h, target.h);
                }
            }
            utassert(atoms == 1 && target.w > 90);
            utassert(!ExactLabel(win, "The build graph"));
        }
        Point at = {target.CenterX(), target.CenterY()};
        const MouseButton buttons[] = {
            MouseButton::Left,
            MouseButton::Middle,
            MouseButton::Right,
        };
        for (MouseButton button : buttons) {
            TestSimulateMouseDown(win, at, button);
            TestSimulateMouseUp(win, at, button);
        }
        utassert(len(view->buttons) == 3);
        if (len(view->buttons) == 3) {
            for (int i = 0; i < 3; i++)
                utassert(view->buttons[i] == buttons[i]);
        }
        TestSimulateMouseDown(win, at, MouseButton::Middle);
        TestSimulateMouseUp(win, {470, 230}, MouseButton::Middle);
        utassert(len(view->buttons) == 3 && view->parentClicks == 0);
        TestAppFree(app);
        RenderImageRelease(image);
    }
}

// A view under a font family of its own: the run's weight bits carry that
// family, and a click measured without them landed against the default face's
// glyphs, words further along the line than the one under the pointer.
struct FamilyTextViewRoot {
    Entity<gpui::TextViewState> state = {};
    static El* Render(FamilyTextViewRoot* self, Ctx* cx) {
        El* view = gpui::TextView::New(cx, self->state)->IntoEl()->W(kFill);
        return Div(cx->a)
            ->SizeFull()
            ->FontFamily(StrL("Consolas"))
            ->Child(view);
    }
};

static void AClickLandsOnTheGlyphsOfTheRunsFontFamily() {
    App* app = TestAppNew();
    Entity<FamilyTextViewRoot> root = EntityNew<FamilyTextViewRoot>(app);
    root.Get(app)->state = gpui::TextViewState::Markdown(
        app, StrL("Audit all unstructured agent-facing text in this repo"));
    Window* win = TestWindowOpen(app, root);
    TestRunUntilParked(app);
    TestDraw(win);
    const TextHit* hit = HitContaining(win, "agent-facing");
    utassert(hit);
    if (hit) {
        uint16_t family = FontFamilyBits(FontFamilyIntern(StrL("Consolas")));
        utassert(hit->weight == family);
        int want = 23;
        utassert(
            base::StrStartsWith(Str(hit->text.s + want, len(hit->text) - want),
                                StrL("agent-facing")));
        float x = 0, y = 0, h = 0;
        utassert(TextPointAt(&win->paint, hit->text, hit->font, hit->maxW,
                             hit->wrap, want, &x, &y, &h, family, hit->lineH));
        int got = TextHitOffsetAt(&win->paint, hit->bounds.x + x + 1,
                                  hit->bounds.y + y + h * 0.5f, true);
        utassert(got == hit->docOff + want);
    }
    TestAppFree(app);
}

// text/style.rs a_hovered_link_keeps_the_link_color_until_given_its_own.
static void AHoveredLinkKeepsTheLinkColorUntilGivenItsOwn() {
    Rgba blue = RgbaHex(0x0000ff);
    Rgba red = RgbaHex(0xff0000);
    TextViewStyle plain = TextViewStyle::Default().WithLink(blue);
    utassert(RgbaEq(plain.LinkHover(), blue));

    TextViewStyle styled = plain;
    styled.WithLinkHover(red);
    utassert(RgbaEq(styled.LinkHover(), red));
    utassert(!styled.Equals(plain));

    TextViewStyle inverted =
        styled.OnTextColor(ColorTokens::Light().primaryForeground);
    utassert(RgbaEq(inverted.LinkHover(), inverted.link));
}

// text/inline.rs only_the_hovered_link_takes_the_hover_color.
static void OnlyTheHoveredLinkTakesTheHoverColor() {
    Arena* arena = ArenaNew();
    Rgba blue = RgbaHex(0x0000ff);
    Rgba red = RgbaHex(0xff0000);
    TextSpan original[] = {{0, 4, blue},
                           {6, 9, blue},
                           {9, 12, RgbaOpacity(blue, 0.5f)},
                           {14, 18, blue}};
    const TextSpan* spans = original;
    int count = dimofi(original);
    HoveredLinkSpans(arena, {6, 12, red}, blue, &spans, &count);
    utassert(count == 4);
    if (count == 4) {
        for (int i = 0; i < count; i++) {
            utassert(spans[i].lo == original[i].lo && spans[i].hi == original[i]
                                                                         .hi);
        }
        utassert(RgbaEq(spans[0].color, blue));
        utassert(RgbaEq(spans[1].color, red));
        utassert(RgbaEq(spans[2].color, RgbaOpacity(red, 0.5f)));
        utassert(RgbaEq(spans[3].color, blue));
    }
    ArenaDelete(arena);
}

struct LinkHoverTestView {
    float top = 16;
    bool single = false;

    static El* Render(LinkHoverTestView* self, Ctx* cx) {
        const Theme& theme = ThemeNow(cx->app);
        Str source =
            self->single
                ? StrL("[GPUI](https://gpui.rs)")
                : StrL(
                      "GPUI Kit is a set of [UI "
                      "components](https://github.com/longbridge/gpui-kit) "
                      "for building desktop apps with "
                      "[GPUI](https://gpui.rs). Read the "
                      "[documentation](https://longbridge.github.io/"
                      "gpui-kit) to get started.");
        return Div(cx->a)
            ->SizeFull()
            ->Bg(theme.background)
            ->Fg(theme.foreground)
            ->Pad(16)
            ->PadT(self->top)
            ->Child(component::Markdown(cx, source)->IntoEl());
    }
};

struct LinkStopView {
    Entity<TextViewState> text;
    float width = 400;
    bool activated = false;
    bool keyboard = false;
    int clicks = 0;
    char url[64] = {};

    static void Activate(LinkStopView* self, Ctx*, const ClickEvent* event,
                         int64_t href) {
        self->clicks++;
        self->keyboard = event->keyboard;
        snprintf(self->url, sizeof(self->url), "%s", (const char*)href);
    }

    static El* Render(LinkStopView* self, Ctx* cx) {
        return Div(cx->a)
            ->W(self->width)
            ->Child(TextView::New(cx, self->text)
                        ->Selectable()
                        ->OnLink(Listen(cx, &Activate, 0))
                        ->IntoEl());
    }
};

static void PressEnter(Window* win) {
    WindowKeyDown(win, KeyReturn, false, false, false);
    WindowKeyUp(win, KeyReturn, false, false, false);
    TestRunUntilParked(win->app);
}

// text/text_view.rs links_are_tab_stops_activated_by_enter.
static void LinksAreTabStopsActivatedByEnter() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<LinkStopView>(app);
    entity.Get(app)->text = TextViewState::Markdown(
        app, StrL("See [first](https://a.example) and "
                  "[second](https://b.example).\n\nThen "
                  "[third](https://c.example)."));
    Window* win = TestWindowOpen(app, entity);
    TestRunUntilParked(app);
    LinkStopView* view = entity.Get(app);

    const char* expected[] = {"https://a.example", "https://b.example",
                              "https://c.example"};
    for (const char* url : expected) {
        FocusNext(win, 0, false);
        TestRunUntilParked(app);
        PressEnter(win);
        utassert(view->clicks == 1 && view->keyboard);
        utassert(StrEq(Str(view->url), Str(url)));
        view->clicks = 0;
    }
    // The links are in the accessibility tree under their own text.
    int named = 0;
    for (const AccessibilityNode& node : win->accessibility) {
        if (node.info.role != AccessibilityRole::Link) continue;
        utassert(StrEq(node.info.label, named == 0   ? StrL("first")
                                        : named == 1 ? StrL("second")
                                                     : StrL("third")));
        utassert(node.bounds.w > 0 && node.bounds.h > 0);
        named++;
    }
    utassert(named == 3);

    // Shift-Tab walks back in reading order.
    FocusNext(win, 0, true);
    TestRunUntilParked(app);
    PressEnter(win);
    utassert(view->clicks == 1 && view->keyboard);
    utassert(StrEq(Str(view->url), StrL("https://b.example")));
    // A mouse click on a link still opens it once.
    view->clicks = 0;
    TestSimulateClick(win, {40, 10});
    utassert(view->clicks == 1 && !view->keyboard);
    utassert(StrEq(Str(view->url), StrL("https://a.example")));
    // The press keeps focus on the text, for selection and copy.
    EntityId text = view->text.id;
    utassert(win->focusId ==
             HashClickId(fmt("text-view-%d-%u", text.index, text.gen)));
    TestAppFree(app);
}

// text/text_view.rs link_starting_a_wrapped_row_is_a_tab_stop.
static void LinkStartingAWrappedRowIsATabStop() {
    App* app = TestAppNew();
    component::Init(app);
    // The second source has inline code, which lays out as a word flow.
    Str sources[] = {
        StrL("aa bbb [one](https://a.example) cc [two](https://b.example) d "
             "[three](https://c.example)"),
        StrL("aa `bbb` [one](https://a.example) cc [two](https://b.example) d "
             "[three](https://c.example)"),
    };
    for (Str source : sources) {
        auto entity = EntityNew<LinkStopView>(app);
        entity.Get(app)->text = TextViewState::Markdown(app, source);
        entity.Get(app)->width = 30;
        Window* win = TestWindowOpen(app, entity);
        // One of these widths wraps the text right before a link.
        for (int width = 30; width < 160; width += 3) {
            entity.Get(app)->width = (float)width;
            TestDraw(win);
            TestRunUntilParked(app);
            WindowSetFocusId(win, 0);
            int focused[3] = {};
            for (int& id : focused) {
                FocusNext(win, 0, false);
                id = win->focusId;
            }
            utassert(focused[0] && focused[1] && focused[2]);
            utassert(focused[0] != focused[1] && focused[1] != focused[2] &&
                     focused[0] != focused[2]);
        }
    }
    TestAppFree(app);
}

struct TextMeasureView {
    Entity<TextViewState> text;
    Bounds rendered = {};
    Bounds list = {};
    Size narrow, wide, plain, padded, blocks;

    static bool ParseEmpty(const markdown::Node* node,
                           const MarkdownParseContext*, void*,
                           MarkdownNode* out) {
        if (node->kind != markdown::NodeKind::Code) return false;
        out->name = StrL("empty");
        return true;
    }

    static El* RenderEmpty(Ctx* cx, const MarkdownNode*, void*) {
        return Div(cx->a);
    }

    static TextView* Blocks(Ctx* cx) {
        // The code block becomes a custom block that draws nothing, so its
        // gap goes once its height is known.
        return TextView::New(cx, StrL("one\n\n```\nx\n```\n\n- two\n- three\n\n"
                                      "| a | b |\n|---|---|\n| c | d |"))
            ->MarkdownBlockParser(&ParseEmpty)
            ->MarkdownBlockRenderer(StrL("empty"), &RenderEmpty);
    }

    static El* Render(TextMeasureView* self, Ctx* cx) {
        Str source = StrL(
            "A paragraph with enough words to wrap across several lines at a "
            "narrow width.");
        self->narrow = TextView::New(cx, source)->Measure(120);
        self->wide = TextView::New(cx, source)->Measure(600);
        self->plain = TextView::New(cx, StrL("hello"))->Measure(120);
        gpui::Style frame;
        frame.pad = {8, 8, 8, 8};
        frame.border = 1;
        self->padded = TextView::New(cx, StrL("hello"))
                           ->Refine(frame, StyleFieldPad | StyleFieldBorder)
                           ->Measure(120);
        self->blocks = Blocks(cx)->Measure(120);
        return Div(cx->a)
            ->FlexCol()
            ->W(120)
            ->Child(TextView::New(cx, self->text)
                        ->IntoEl()
                        ->BoundsOut(&self->rendered))
            ->Child(Blocks(cx)->IntoEl()->BoundsOut(&self->list));
    }
};

// text/text_view.rs measure_matches_layout_and_includes_padding.
static void MeasureMatchesLayoutAndIncludesPadding() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<TextMeasureView>(app);
    TextMeasureView* view = entity.Get(app);
    view->text = TextViewState::Markdown(
        app, StrL("A paragraph with enough words to wrap across several lines "
                  "at a narrow width."));
    Window* win = TestWindowOpen(app, entity);
    TestRunUntilParked(app);
    TestDraw(win);
    TestDraw(win);
    utassert(view->narrow.w == 120);
    utassert(view->narrow.h > 0 && view->narrow.h == view->rendered.h);
    utassert(view->narrow.h > view->wide.h);
    utassert(view->plain.w == 120);
    utassert(view->padded.h == view->plain.h + 18);
    utassert(view->padded.w == 120);
    utassert(view->blocks.h > 0 && view->blocks.h == view->list.h);
    TestAppFree(app);
}

static const HitRect* FirstLinkHoverHit(Window* win) {
    for (const HitRect& hit : win->paint.hits) {
        if (hit.linkHoverId) return &hit;
    }
    return nullptr;
}

// text/inline.rs a_changed_hover_asks_for_a_new_layout_once.
static void AChangedHoverAsksForANewLayoutOnce() {
    App* app = TestAppNew();
    component::Init(app);
    utassert(RgbaEq(ThemeLight(app).linkHover, RgbaHex(0x404040)));
    utassert(RgbaEq(ThemeDark(app).linkHover, RgbaHex(0xffffff)));
    auto entity = EntityNew<LinkHoverTestView>(app);
    entity.Get(app)->single = true;
    Window* win = TestWindowOpen(app, entity, 560, 120, 1);
    const HitRect* hit = FirstLinkHoverHit(win);
    utassert(hit);
    if (hit) {
        uint32_t link = hit->linkHoverId;
        Point pointer = {hit->bounds.CenterX(), hit->bounds.CenterY()};
        auto frame = win->frameSeq;
        // Inspect the link's immediate repaint before pumping queued effects.
        PlatformInput move =
            InputMouseMove(pointer.x, pointer.y, false, MouseButton::Left, {});
        WindowDispatchInput(win, &move);
        utassert(win->invalidations == 1);
        TestDraw(win);
        utassert(win->frameSeq == frame + 1);
        utassert(win->paint.hoveredTextLink == link);
        utassert(win->invalidations == 0);

        // Moving the paragraph leaves the pointer in place. The frame that
        // discovers the change asks once for the frame that clears the ink.
        entity.Get(app)->top = 50;
        TestDraw(win);
        utassert(win->invalidations == 1);
        TestDraw(win);
        utassert(win->paint.hoveredTextLink == 0);
        utassert(win->invalidations == 0);
    }
    TestAppFree(app);
}

// crates/kit/tests/rendering.rs hovering_a_link_takes_the_link_hover_color.
static void HoveringALinkTakesTheLinkHoverColor(ThemeMode mode) {
#if GPUI_OS_WASM || GPUI_OS_ANDROID || GPUI_OS_IOS
    (void)mode;
#else
    constexpr int width = 560;
    constexpr int height = 120;
    App* app = TestAppNew();
    component::Init(app);
    ThemeSet(app, mode);
    Rgba link = RgbaHsla(0.6f, 0.9f, 0.45f, 1);
    Rgba hover = RgbaHsla(0, 0.9f, 0.5f, 1);
    ThemeUpdate(app, [&](Theme* theme) {
        theme->link = link;
        theme->linkHover = hover;
    });
    auto entity = EntityNew<LinkHoverTestView>(app);
    Window* win = TestWindowOpen(app, entity, width, height, 1);
    uint8_t* pixels = (uint8_t*)malloc(width * height * 4);
    auto capture = [&](int* linkPixels, int* hoverPixels) {
        if (!PaintTargetBeginOffscreen(&win->paint, width, height)) {
            return false;
        }
        TestDraw(win);
        if (!PaintTargetEndOffscreen(&win->paint, pixels)) return false;
        auto similarColor = [](const uint8_t* pixel, Rgba color) {
            return abs(pixel[0] - color.b) + abs(pixel[1] - color.g) +
                       abs(pixel[2] - color.r) <
                   12;
        };
        for (int i = 0; i < width * height; i++) {
            *linkPixels += similarColor(pixels + i * 4, link);
            *hoverPixels += similarColor(pixels + i * 4, hover);
        }
        return true;
    };
    const HitRect* hit = FirstLinkHoverHit(win);
    utassert(hit && pixels);
    if (hit && pixels) {
        Point pointer = {hit->bounds.CenterX(), hit->bounds.CenterY()};
        int idleLink = 0;
        int idleHover = 0;
        utassert(capture(&idleLink, &idleHover));
        TestSimulateMouseMove(win, pointer);
        int hoveredLink = 0;
        int hoveredHover = 0;
        utassert(capture(&hoveredLink, &hoveredHover));
        utassert(hoveredHover > idleHover);
        utassert(hoveredLink > 0 && hoveredLink < idleLink);
    }
    free(pixels);
    TestAppFree(app);
#endif
}

// state.rs is_parsing_covers_only_pending_large_replacements.
static void IsParsingCoversOnlyPendingLargeReplacements() {
    App* app = TestAppNew();
    auto entity = TextViewState::Markdown(app, StrL("# small"));
    TextViewState* state = entity.Get(app);
    utassert(!state->IsParsing());
    state->PushStr(StrL("\n\nmore"), app, nullptr);
    utassert(!state->IsParsing());
    StrBuilder large;
    for (int i = 0; i < kMaxSyncFullReplaceBytes / 5 + 1; ++i)
        large.Append(StrL("# x\n\n"));
    Str source = large.TakeStr();
    state->SetText(source, app, nullptr);
    utassert(state->IsParsing());
    TestRunUntilParked(app);
    utassert(!state->IsParsing());
    StrFree(source);
    TestAppFree(app);
}

static bool ParseEmptyOrBox(const markdown::Node* node,
                            const MarkdownParseContext* ctx, void*,
                            MarkdownNode* out) {
    if (!node || !ctx || !out || node->kind != markdown::NodeKind::Html) {
        return false;
    }
    Str value = ctx->Value(node, markdown::NodeStrKind::Value);
    while (len(value) > 0 && (value.s[len(value) - 1] == '\n' ||
                              value.s[len(value) - 1] == '\r')) {
        value = Str(value.s, len(value) - 1);
    }
    if (StrEq(value, StrL("<Empty />"))) {
        *out = MarkdownNode::New(StrL("empty"));
        return true;
    }
    if (StrEq(value, StrL("<Box />"))) {
        *out = MarkdownNode::New(StrL("empty"));
        out->data = (void*)(intptr_t)40;
        return true;
    }
    return false;
}

static El* RenderEmptyOrBox(Ctx* cx, const MarkdownNode* node, void*) {
    float height = node ? (float)(intptr_t)node->data : 0;
    return Div(cx->a)->H(height);
}

struct BlockGapView {
    Arena* arena = nullptr;
    MarkdownExtensions extensions = {};
    const char* source = nullptr;
    bool useStyle = false;
    TextViewStyle style = {};
    Bounds doc = {};

    static El* Render(BlockGapView* self, Ctx* cx) {
        TextView* view = TextView::New(cx, Str(self->source));
        view->MarkdownExtensionsSet(self->extensions);
        if (self->useStyle) {
            view->Style(self->style);
        }
        El* el = view->IntoEl();
        el->BoundsOut(&self->doc);
        return Div(cx->a)->W(420)->Child(el);
    }
};

static float BlockDocHeight(const char* source, bool styled) {
    App* app = TestAppNew();
    auto entity = EntityNew<BlockGapView>(app);
    BlockGapView* view = entity.Get(app);
    view->arena = ArenaNew();
    view->source = source;
    MarkdownPlugin plugin;
    plugin.name = StrL("empty");
    plugin.isBlock = true;
    plugin.parse = &ParseEmptyOrBox;
    plugin.render = &RenderEmptyOrBox;
    view->extensions.Plugin(view->arena, plugin);
    if (styled) {
        gpui::Style refine;
        refine.pad.top = 4;
        view->style = TextViewStyle::Default()
                          .WithBlockStyle(StrL("empty"), refine, StyleFieldPad);
        view->useStyle = true;
    }
    Window* win = TestWindowOpen(app, entity, 480, 400);
    TestDraw(win);
    TestDraw(win);
    TestRunUntilParked(app);
    float height = view->doc.h;
    ArenaDelete(view->arena);
    TestAppFree(app);
    return height;
}

// block_surface.rs a_custom_block_that_draws_nothing_takes_no_gap and
// a_block_style_sets_the_space_around_a_custom_block.
static void EmptyCustomBlockTakesNoGapAndBlockStyleSetsItsSpace() {
    const char* plain = "before\n\nafter";
    float base = BlockDocHeight(plain, false);
    float empty = BlockDocHeight("before\n\n<Empty />\n\nafter", false);
    utassert(fabsf(empty - base) < 0.5f);
    float box = BlockDocHeight("before\n\n<Box />\n\nafter", false);
    utassert(fabsf((box - base) - 52.f) < 0.5f);
    float styled = BlockDocHeight("before\n\n<Box />\n\nafter", true);
    utassert(fabsf((styled - base) - 44.f) < 0.5f);
}

// No Rust twin: GPUI lays every paragraph out left to right. Here a
// paragraph goes by most of its words (MajorityBidi), so an Arabic sentence
// that opens with an English term still reads right to left.
static void MajorityBidiCountsWords() {
    // "ما هو" and one English word: two words to one
    utassert(MajorityBidi(
                 StrL("\xd9\x85\xd8\xa7 \xd9\x87\xd9\x88 virtualization")) ==
             ParagraphBidi::Right);
    // an English term first, then Arabic words
    utassert(
        MajorityBidi(StrL(
            "Resource (\xd9\x85\xd8\xb4\xd8\xa7\xd8\xb1\xd9\x83\xd8\xa9 "
            "\xd8\xa7\xd9\x84\xd9\x85\xd9\x88\xd8\xa7\xd8\xb1\xd8\xaf):")) ==
        ParagraphBidi::Right);
    utassert(
        MajorityBidi(StrL(
            "The word \xd9\x85\xd8\xb1\xd8\xad\xd8\xa8\xd8\xa7 means hello")) ==
        ParagraphBidi::Left);
    // a path does not outweigh the words around it
    utassert(
        MajorityBidi(StrL(
            "\xd8\xa8\xd8\xad\xd8\xb3\xd8\xa8 file:///C:/Users/a/b/c.pdf")) ==
        ParagraphBidi::Right);
    // a tie goes to the first word
    utassert(MajorityBidi(StrL("\xd7\xa9\xd7\x9c\xd7\x95\xd7\x9d hello")) ==
             ParagraphBidi::Right);
    utassert(MajorityBidi(StrL("hello \xd7\xa9\xd7\x9c\xd7\x95\xd7\x9d")) ==
             ParagraphBidi::Left);
    utassert(MajorityBidi(StrL("12 (!)")) == ParagraphBidi::Neutral);
    utassert(HasStrongRight(StrL("abc \xd7\x90")) &&
             !HasStrongRight(StrL("abc 12")));
}

// The bold English term would give the paragraph its direction by its first
// strong character. The run is laid out right to left, against its edge.
static void RtlParagraphStartsAtTheRight() {
    TswView v = TswOpen(
        "**Virtualization** \xd9\x87\xd9\x8a "
        "\xd8\xa5\xd9\x86\xd8\xb4\xd8\xa7\xd8\xa1 "
        "\xd9\x86\xd8\xb3\xd8\xae",
        TswContainer::Fixed);
    TestDraw(v.win);
    const TextHit* hit = HitContaining(v.win, "Virtualization");
    utassert(hit && hit->align == TextAlign::Right);
    const El* el = hit ? hit->highlightedElement : nullptr;
    utassert(el && el->lifecycle &&
             el->lifecycle->fontRanges.dir == TextDir::Rtl);
    TswClose(&v);
}

// Inline code keeps a paragraph's words in elements of their own. Their
// line is put in visual order: the Arabic words from the right, the English
// run between them left to right.
static void RtlWordFlowIsInVisualOrder() {
    // three Arabic words to three English ones: the first word decides
    TswView v = TswOpen(
        "\xd9\x87\xd9\x8a `code` \xd8\xa5\xd9\x86\xd8\xb4\xd8\xa7\xd8\xa1 Big "
        "Word "
        "\xd9\x86\xd8\xb3\xd8\xae",
        TswContainer::Window);
    for (int pass = 0; pass < 2; pass++) {
        // twice: a frame that reuses the layout reorders it the same way
        TestDraw(v.win);
        const TextHit* hi = HitContaining(v.win, "\xd9\x87\xd9\x8a");
        const TextHit* code = HitContaining(v.win, "code");
        const TextHit* word =
            HitContaining(v.win, "\xd8\xa5\xd9\x86\xd8\xb4\xd8\xa7\xd8\xa1");
        const TextHit* big = HitContaining(v.win, "Big");
        const TextHit* w2 = HitContaining(v.win, "Word");
        const TextHit* last = HitContaining(v.win, "\xd9\x86\xd8\xb3\xd8\xae");
        utassert(hi && code && word && big && w2 && last);
        if (hi && code && word && big && w2 && last) {
            utassert(hi->bounds.y == last->bounds.y);
            utassert(hi->bounds.x > code->bounds.x);
            utassert(code->bounds.x > word->bounds.x);
            utassert(word->bounds.x > w2->bounds.x);
            utassert(w2->bounds.x > big->bounds.x);
            utassert(big->bounds.x > last->bounds.x);
        }
    }
    TswClose(&v);
}

// A right-to-left list hangs its markers on the right, so the items' text
// starts at the box's left edge rather than after a marker column.
static void RtlListHangsMarkersOnTheRight() {
    TswView rtl = TswOpen(
        "- **Resource** \xd8\xaa\xd8\xb4\xd8\xba\xd9\x8a\xd9\x84 "
        "\xd8\xa3\xd9\x83\xd8\xab\xd8\xb1\n- "
        "\xd8\xa7\xd8\xab\xd9\x86\xd8\xa7\xd9\x86",
        TswContainer::Fixed);
    TestDraw(rtl.win);
    const TextHit* item =
        HitContaining(rtl.win, "\xd8\xa7\xd8\xab\xd9\x86\xd8\xa7\xd9\x86");
    utassert(item && item->bounds.x == 0 && item->bounds.w < 200.f &&
             item->align == TextAlign::Right);
    TswClose(&rtl);
    TswView ltr = TswOpen("- one\n- two", TswContainer::Fixed);
    TestDraw(ltr.win);
    item = HitContaining(ltr.win, "two");
    utassert(item && item->bounds.x > 0 && item->align == TextAlign::Left);
    TswClose(&ltr);
}

// Text without right-to-left characters is laid out as before.
static void LtrParagraphIsUnchanged() {
    TswView v = TswOpen("Plain **English** text", TswContainer::Fixed);
    TestDraw(v.win);
    const TextHit* plain = HitContaining(v.win, "Plain");
    const TextHit* text = HitContaining(v.win, "text");
    utassert(plain && text && plain->bounds.x == 0 &&
             text->bounds.x > plain->bounds.x &&
             plain->align == TextAlign::Left);
    const El* el = plain ? plain->highlightedElement : nullptr;
    utassert(!el || !el->lifecycle ||
             el->lifecycle->fontRanges.dir == TextDir::Auto);
    TswClose(&v);
}

// nesting_tests.rs: a block nested past MAX_NESTING_DEPTH shows as plain
// text, and Markdown nested up to it is drawn.
static const int kMaxNestingDepth = 32;
static const int kFarTooDeep = 2000;

static Str NestQuotes(Arena* a, int levels) {
    StrBuilder s(a);
    for (int i = 0; i < levels; i++) s.Append(StrL("> "));
    s.Append(StrL("leaf"));
    return s.TakeStr();
}

static Str NestLists(Arena* a, int levels) {
    StrBuilder s(a);
    for (int i = 0; i < levels; i++) s.Append(StrL("- "));
    s.Append(StrL("leaf"));
    return s.TakeStr();
}

static Str NestEmphasis(Arena* a, int levels) {
    StrBuilder s(a);
    for (int i = 0; i < levels; i++) s.Append(StrL("*a "));
    s.Append(StrL("leaf"));
    for (int i = 0; i < levels; i++) s.Append(StrL(" a*"));
    return s.TakeStr();
}

static Str NestTags(Arena* a, int levels, const char* open, const char* close) {
    StrBuilder s(a);
    s.Append(StrL("a "));
    for (int i = 0; i < levels; i++) s.Append(Str(open));
    s.Append(StrL("leaf"));
    for (int i = 0; i < levels; i++) s.Append(Str(close));
    return s.TakeStr();
}

static bool NestMarksEmpty(const MdNode* n) {
    for (const MdRun* r = n ? n->runFirst : nullptr; r; r = r->next) {
        if (r->marks != 0 || r->script != TextScript::None) return false;
    }
    for (const MdNode* c = n ? n->first : nullptr; c; c = c->next) {
        if (!NestMarksEmpty(c)) return false;
    }
    return true;
}

static bool NestBlockIsPlain(Arena* a, const MdNode* paragraph, Str source) {
    return paragraph && paragraph->kind == MdKind::Paragraph &&
           TextIs(a, (MdNode*)paragraph, source.s) && NestMarksEmpty(paragraph);
}

static bool NestIsPlain(Arena* a, const MdNode* blocks, Str source) {
    return Children((MdNode*)blocks) == 1 &&
           NestBlockIsPlain(a, Child((MdNode*)blocks, 0), source);
}

static bool NestSameBlocks(Arena* a, const MdNode* left, const MdNode* right) {
    if (Children((MdNode*)left) != Children((MdNode*)right)) return false;
    int n = Children((MdNode*)left);
    for (int i = 0; i < n; i++) {
        MdNode* aBlock = Child((MdNode*)left, i);
        MdNode* bBlock = Child((MdNode*)right, i);
        if (!aBlock || !bBlock || aBlock->kind != bBlock->kind) return false;
        if (!StrEq(NodeText(a, aBlock), NodeText(a, bBlock))) return false;
    }
    return true;
}

static void MarkdownNestedPastTheBoundIsPlainText(Arena* a) {
    const int fitting = kMaxNestingDepth - 2;
    struct Shape {
        const char* name;
        Str (*source)(Arena*, int);
        int fitting;
    };
    auto quotes = [](Arena* a, int n) { return NestQuotes(a, n); };
    auto lists = [](Arena* a, int n) { return NestLists(a, n); };
    auto emphasis = [](Arena* a, int n) { return NestEmphasis(a, n); };
    auto html = [](Arena* a, int n) { return NestTags(a, n, "<b>", "</b>"); };
    auto htmlBreaks = [](Arena* a, int n) {
        return NestTags(a, n, "<b>", "<br></b>");
    };
    auto quotesHtml = [](Arena* a, int n) {
        return NestTags(a, n, "<q>", "</q>");
    };
    const Shape shapes[] = {
        {"quotes", quotes, fitting},
        {"lists", lists, fitting / 2},
        {"emphasis", emphasis, fitting},
        {"inline HTML", html, fitting},
        {"inline HTML around line breaks", htmlBreaks, fitting},
        {"quotation marks", quotesHtml, fitting},
    };
    for (const Shape& shape : shapes) {
        auto parsePlain = [&](int levels) {
            Str source = shape.source(a, levels);
            MdNode* doc = MdParse(a, source);
            return NestIsPlain(a, doc, source);
        };
        utassert(parsePlain(kFarTooDeep));
        utassert(parsePlain(shape.fitting + 1));
        utassert(!parsePlain(shape.fitting));
        (void)shape.name;
    }
}

static void MathNestsInWhatIsAroundIt(Arena* a) {
    auto parse = [&](int levels, Str* math, Str* source) {
        Str emph = NestEmphasis(a, levels);
        StrBuilder m(a);
        m.AppendChar('$');
        m.Append(emph);
        m.AppendChar('$');
        *math = m.TakeStr();
        StrBuilder s(a);
        s.Append(StrL("> "));
        s.Append(*math);
        *source = s.TakeStr();
        return MdParse(a, *source);
    };

    Str math = {};
    Str source = {};
    MdNode* doc = parse(kFarTooDeep, &math, &source);
    MdNode* quote = Child(doc, 0);
    utassert(quote && quote->kind == MdKind::Quote);
    utassert(NestIsPlain(a, quote, math));

    doc = parse(kMaxNestingDepth - 2, &math, &source);
    utassert(NestIsPlain(a, doc, source));
}

static void EveryWayIntoTheViewIsBounded(Arena* a) {
    App* app = TestAppNew();
    auto assertPlain = [&](TextViewState* state, Str source) {
        utassert(state && StrEq(state->Source(), source));
        utassert(NestIsPlain(a, state->ParsedDocument(), source));
    };

    Str padding = {};
    {
        StrBuilder p(a);
        for (int i = 0; i < 4 * 1024; i++) p.AppendChar('a');
        padding = p.TakeStr();
    }
    Str deep = NestQuotes(a, kFarTooDeep);
    Str sources[2];
    sources[0] = deep;
    StrBuilder padded(a);
    padded.Append(deep);
    padded.Append(padding);
    sources[1] = padded.TakeStr();
    for (Str source : sources) {
        Entity<TextViewState> entity = TextViewState::Markdown(app, source);
        TestRunUntilParked(app);
        assertPlain(entity.Get(app), source);
    }

    Entity<TextViewState> entity =
        TextViewState::Markdown(app, StrL("**Before**\n\n> "));
    TextViewState* state = entity.Get(app);
    auto push = [&](Str text) {
        state->PushStr(text, app);
        TestRunUntilParked(app);
    };
    push(StrL("> "));
    const MdNode* blocks = state->ParsedDocument();
    utassert(Children((MdNode*)blocks) == 2);
    utassert(Child((MdNode*)blocks, 0)->kind == MdKind::Paragraph);
    utassert(Child((MdNode*)blocks, 1)->kind == MdKind::Quote);
    push(deep);
    push(StrL("\n> next line"));
    push(StrL("\n\n**After**"));

    StrBuilder quote(a);
    quote.Append(NestQuotes(a, kFarTooDeep + 2));
    quote.Append(StrL("\n> next line"));
    Str quoteText = quote.TakeStr();
    blocks = state->ParsedDocument();
    utassert(Children((MdNode*)blocks) == 3);
    MdNode* before = Child((MdNode*)blocks, 0);
    MdNode* middle = Child((MdNode*)blocks, 1);
    MdNode* after = Child((MdNode*)blocks, 2);
    utassert(before && !NestBlockIsPlain(a, before, StrL("**Before**")));
    utassert(middle && NestBlockIsPlain(a, middle, quoteText));
    utassert(after && !NestBlockIsPlain(a, after, StrL("**After**")));

    StrBuilder full(a);
    full.Append(StrL("**Before**\n\n"));
    full.Append(quoteText);
    full.Append(StrL("\n\n**After**"));
    Str source = full.TakeStr();
    utassert(NestSameBlocks(a, blocks, MdParse(a, source)));

    Str landed = state->Source();
    for (MdRun* r = middle->runFirst; r; r = r->next) {
        utassert(r->segmentCount > 0);
        for (int i = 0; i < r->segmentCount; i++) {
            const SourceSegment& seg = r->segments[i];
            utassert(seg.sourceStart >= 0 && seg.sourceEnd <= len(landed));
            utassert(seg.renderedEnd - seg.renderedStart ==
                     seg.sourceEnd - seg.sourceStart);
            utassert(memcmp(landed.s + seg.sourceStart,
                            r->text.s + seg.renderedStart,
                            (size_t)(seg.sourceEnd - seg.sourceStart)) == 0);
        }
    }
    TestAppFree(app);
}

static void MarkdownAtTheBoundIsDrawn(Arena* a) {
    const int fitting = kMaxNestingDepth - 2;
    Str sources[] = {
        NestQuotes(a, fitting),
        NestLists(a, fitting / 2),
        {},
        NestEmphasis(a, fitting),
    };
    StrBuilder mixed(a);
    for (int i = 0; i < fitting / 3; i++) mixed.Append(StrL("> - "));
    mixed.Append(StrL("leaf"));
    sources[2] = mixed.TakeStr();
    for (Str source : sources) {
        MdNode* doc = MdParse(a, source);
        utassert(!NestIsPlain(a, doc, source));
        TswView v = TswOpen(source.s, TswContainer::Window);
        TestDraw(v.win);
        const TextHit* hit = HitContaining(v.win, "leaf");
        utassert(hit && hit->bounds.h > 0);
        TswClose(&v);
    }
}

void TestTextView() {
    TestSuite("TextView bidi paragraphs");
    MajorityBidiCountsWords();
    RtlParagraphStartsAtTheRight();
    RtlWordFlowIsInVisualOrder();
    RtlListHangsMarkersOnTheRight();
    LtrParagraphIsUnchanged();
    TestSuite("TextView settled selection");
    // markdown-mini has no block plugins, so a custom block cannot change
    // the gap under it.
    if (TestMarkdownIsFull())
        EmptyCustomBlockTakesNoGapAndBlockStyleSetsItsSpace();
    TextViewReportsSettledSelections();
    TestSuite("TextView is parsing");
    IsParsingCoversOnlyPendingLargeReplacements();
    TestSuite("TextView link hover");
    AHoveredLinkKeepsTheLinkColorUntilGivenItsOwn();
    OnlyTheHoveredLinkTakesTheHoverColor();
    AChangedHoverAsksForANewLayoutOnce();
    HoveringALinkTakesTheLinkHoverColor(ThemeMode::Light);
    HoveringALinkTakesTheLinkHoverColor(ThemeMode::Dark);
    LinkedImagesSharePrimaryAndAuxiliaryActivation();
    LinksAreTabStopsActivatedByEnter();
    LinkStartingAWrappedRowIsATabStop();
    MeasureMatchesLayoutAndIncludesPadding();
    TestSuite("TextView");
    AClickLandsOnTheGlyphsOfTheRunsFontFamily();
    Arena* a = ArenaNew();
    TestNumberedMarkdownFootnotes(a);
    HtmlQuotesRenderAtTheirNestingDepth(a);
#if GPUI_MARKDOWN_FULL
    HtmlImageVerticalAlignAttributes(a);
    InlineImageVerticalAlignFollowsTheBodyLine();
    TallInlineImagesGrowTheLineAwayFromTheAlignedEdge();
    LoneImageUsesItsDeclaredHeight();
    ImageAloneInAParagraphKeepsTheRoomBelowTheLine();
    if (TestMarkdownIsFull()) {
        TestSuite("Markdown source hit testing");
        SourceHitKeepsItsCaretSide();
        SourceCaretsRoundTripAcrossMarkdownBlocks();
        SourceCaretKeepsBothSoftWrapPositions();
        SourceHitKeepsImagesAndCustomObjectsWhole();
        SourceHitRequiresCurrentOptedInPaint();
    }
#endif
    KeyedLeavesReportGeometryAndUnkeyedLeavesDoNot();
    EditorHostReportsScriptCaretGeometry();
    WrappedLeafMapsIndicesAndPositions();
    WrappedWholeLeafCaretsKeepTheirLine();
    WrappedMixedLeafCaretsKeepTheirLine();
    EmptyHardLinesInMixedEditorTextHaveCaretGeometry();
    MixedEditorFontsUseTheSharedLayoutForCarets();
    MixedProseResumesSharedShapingAtAHardBreak();
    LinkHoverReportsEnteringAndLeavingALink();
    LinkTooltipFollowsThePointerAndClearsOnExit();
    ALinkTooltipTracksOneRenderingOfASharedDocument();
#if GPUI_MARKDOWN_FULL
    TextViewRewritesLinksOnEachFrame();
#endif
    RekeyingClonedLeavesPreservesEachIdentity();
    GeometryIsAnImmutableSnapshot();
    EmptyKeyedLeafHasALineBox();
    KeyedCodeKeepsTrailingNewlines();
    HostForegroundsFollowTheRenderContext();
    HostForegroundSpansOnlyRecolour();
    HtmlParagraphsPaintTheirOwnText();
    CollectLeafGeometryNestsAndRestores();
    EditorHostDecorationsFollowLaidOutLeaves();
#if GPUI_MARKDOWN_FULL
    ParseMarkdownReadsWhatAnEditorRoundTrips(a);
#endif
    ParseMarkdownMatchesTextViewParse(a);
    TableAndParagraphBuildersReadBack(a);
    TestMarkdownBlocks(a);
    if (TestMarkdownIsFull()) {
        TestSuite("Markdown nesting bound");
        MarkdownNestedPastTheBoundIsPlainText(a);
        MathNestsInWhatIsAroundIt(a);
        EveryWayIntoTheViewIsBounded(a);
        MarkdownAtTheBoundIsDrawn(a);
    }
#if GPUI_MARKDOWN_FULL
    TestMarkdownTableAlign(a);
    TestMarkdownTableColumnCount(a);
    TestMarkdownSparseTableCellCount(a);
    TableKeepsNarrowColumnsOnOneLine();
    TableRowIsAsTallAsAWrappedCodeWord();
    TestTableToMarkdown(a);
    TestMarkdownInlineHtml(a);
    TestMarkdownHtmlBlock(a);
#endif
    TestMarkdownImage(a);
#if !GPUI_MARKDOWN_MINI
    InlineImageWithoutExplicitSizeIsDrawnAtItsIntrinsicSize();
#endif
    FirstFrameShapesTextAroundTheDecodedInlineImage();
#if !GPUI_MARKDOWN_MINI
    FailedInlineImagesHaveTheExpectedFallbackGeometry();
    FailedImageOnlyParagraphShowsItsAltText();
#endif
#if !GPUI_MARKDOWN_MINI
    InlineImageBeforeItLoadsKeepsACompactSquare();
#endif
#if !GPUI_MARKDOWN_MINI
    SeveralImagesShareAnInlineFlow();
#endif
    ShrinkToFitTextFlowKeepsItsMeasurements();
#if !GPUI_MARKDOWN_MINI
    InlineImageWiderThanTheWrapIsNarrowedToIt();
    InlineImageWidthInPercentIsOfTheWrapWidth();
#endif
#if GPUI_MARKDOWN_FULL
    TestMarkdownReferenceImages(a);
    TestMarkdownReferenceImageDefinitions(a);
#endif
    TestHtmlBlocks(a);
    TestHtmlBlockAlign(a);
    TestScriptMarks(a, false);
    TestScriptLayoutAndSelection();
    TestInlineTrailingSpaceHangs();
    if (TestMarkdownIsFull()) {
        TestScriptMarks(a, true);
        TestMarkdownSuperscriptPaint();
    } else {
        MdNode* literal = Child(MdParse(a, StrL("mc<sup>2</sup>")), 0);
        utassert(TextIs(a, literal, "mc<sup>2</sup>"));
    }
    TestHtmlDefinitionListBlocks(a);
    TestHtmlDefinitionDescriptionIndent(a);
    DefinitionDescriptionIndentUsesTheBodyFontOnTheLeft();
    if (TestMarkdownIsFull()) TestMarkdownAlignedDiv(a);
    HtmlBlockAlignmentMovesTheGlyphs();
    if (TestMarkdownIsFull()) InlineCodeParagraphFollowsAlignOfOpenDiv();
    TestHtmlInlineMarks(a);
    TestHtmlNestedMarks(a);
    TestParagraphHighlightRuns(a);
    TestHtmlWhitespace(a);
    TestHtmlEntities(a);
    TestHtmlNestingHasNoPortLimit(a);
    TestHtmlList(a);
    TestListItemPrefix(a);
    TestAlphabeticListItemPrefix(a);
    TestOrderedListStarts(a);
    TestHtmlPre(a);
    if (TestMarkdownIsFull()) HtmlPreIsAStandaloneCodeBlock(a);
    TestPreTextStaysText(a);
    TestPreKeepsWhitespaceInNestedElements(a);
    TestHtmlTable(a);
    TestHtmlImageAlt(a);
    TestHtmlUnbalanced(a);
    TestHtmlComments(a);
    TestHtmlBreak(a);
    TestHtmlBreakEndsInlineMarkup(a);
    TestHtmlTableFooterRowsAreKept(a);
    if (TestMarkdownIsFull()) InlineTagsAreMarkedAsInMarkdown(a);
    TitleStylesAndScriptsAreNotDrawn(a);
    BlocksInsideATableCellKeepTheirOwnLines(a);
    TestHtmlEmptyTableCellsKeepTheirColumn(a);
    TestHtmlOrderedListCountsFromItsStartAttribute(a);
    TestHtmlHrIsAHorizontalRule(a);
    TestHtmlTextBeforeAListOrAQuoteStaysBeforeIt(a);
    TestHtmlInlineContentOfABlockquoteIsOneParagraph(a);
    TestHtmlSpacesAtTheEdgesOfInlineElements(a);
    TestHtmlLiteralTrailingLineFeeds(a);
    TestHtmlTrailingBreaksAtTextBlocks(a);
    TestMarkdownHardBreak(a);
    TestMarkdownSoftBreak(a);
    EditorHostCanDistinguishSoftBreaksFromTypedSpaces(a);
    SoftBreakRangesFollowMarkedRunsAndCjkJoins(a);
    TestMarkdownCjkSoftBreak(a);
    if (TestMarkdownIsFull()) TestMarkdownWhitespaceFoldsLikeHtml(a);
    if (TestMarkdownIsFull()) TestMarkdownWhitespaceFoldsAfterAMarkedBreak(a);
    TestMarkdownWhitespaceKeepsLeadingCodeSpaces(a);
    TestHtmlImage(a);
    TestHtmlImageWithoutSrcKeepsSurroundingText(a);
    TestHtmlImagesStayInTheirLine(a);
    TestImageSrc();
    TestSourceMarks();
    // ~~ and raw <u> are both outside the mini markdown contract.
    if (TestMarkdownIsFull()) OverlappingMarksCopyOnce();
    QuoteSourceKeepsParagraphsApart();
    if (TestMarkdownIsFull()) CodeWithBackticksIsCopiedAsTheSameCode();
    TestSourceAcrossStyles();
    TestSourcePartialMark();
    TestSourceCodeAndLink();
    TestSourceHeading();
    TestSourceBlockquote();
    TestSourceCodeBlock();
    TestSourceTable();
    ACopiedTableKeepsAPipeInsideItsCell();
    TestSourceList();
    TestSourceTaskList();
    TestSourceImage();
    TestSourceImageAtTheEnds();
    TestSourceIgnoresPlainRuns();
    TestTextCollectionsGrowWithTheDocument(a);
    TestSourceShapedTextValues(a);
    TestHtmlMinifier(a);
    HtmlMinifierKeepsParagraphEndsBeforeContent(a);
    HtmlMinifierEscapesMarkupInUnquotedAttributes(a);
    HtmlMinifierKeepsTheSpaceAfterAnImage(a);
    TestTextViewKeys();
    TestEqualBlockCountReplacementRemeasures();
    TestTextViewStyleIsReadableWithoutATheme();
    TextColorOfAMatchingSurfaceOnlyReplacesTheBodyText();
    TextColorOfAnInvertedSurfaceDerivesEveryColorFromIt();
    TextViewFollowsTheTextColorOfItsContainer();
    TestTextViewBuilder();
    ImageSourceKeepsAnUnchangedDataUrlDecoded();
    if (TestMarkdownIsFull())
        TaskMarkerIsTheBracketedCheckWhereverTheItemTextStarts(a);
    if (TestMarkdownIsFull())
        TaskCheckboxClickReportsItsNewStateItemAndMarker();
    if (TestMarkdownIsFull()) TaskCheckboxesWithoutAHandlerAreNotInteractive();
    TestTextViewDefaultsAndOptInHighlighting();
    InheritedInvertedColorSuppressesTheDefaultHighlighter();
    TestTextViewRootNamesItsForeground();
    TestMarkdownExtensionsParserConfiguration(a);
#if !GPUI_MARKDOWN_MINI
    RawHtmlOffKeepsHtmlAsText(a);
#endif
    if (TestMarkdownIsFull()) TestBlockSurfaces(a);
    if (TestMarkdownIsFull()) ANewSurfaceContainerNeedsNoNewParse();
    if (TestMarkdownIsFull()) TestMarkdownFrontmatter();
    if (TestMarkdownIsFull()) TestMarkdownInlinePlugin();
    if (TestMarkdownIsFull()) InlineObjectWithoutTextTakesNoPartInSelection();
    if (TestMarkdownIsFull()) UnclaimedInlineMathParsesItsSpanAsProse();
    if (TestMarkdownIsFull()) ClaimedInlineMathSurvivesProseFlattening();
    if (TestMarkdownIsFull()) InlineHtmlFormattingTagsPairAcrossSiblings();
    if (TestMarkdownIsFull()) InlineHtmlCodeLinkAndUnderlineTagsAreMarked();
    if (TestMarkdownIsFull()) InlineHtmlLinkAttributesAreDecoded();
    if (TestMarkdownIsFull()) InlineHtmlMarkAppliesHighlightColors();
    MarkSetsAReadableTextColorWithItsBackground();
#if !GPUI_MARKDOWN_MINI
    StrongHighlightFollowsTheStyle();
#endif
    MarkedInlineCodeRetainsItsBoxAndFont();
    HeadingRefinementChangesRenderedHeadingGeometry();
    if (TestMarkdownIsFull()) FlowPositionSkipsBlocksThatRenderNothing();
    FlowPositionReportsThePreviousHeadingOrRule();
    AnUnchangedFlowIsNotLaidOutAgain();
    InlineFlowSharesCachedMarksAndLinks();
    HardLineKeepsNativeWrappingBesideAnInlineObject();
    InlineStyleBoundariesKeepTheWordTogether();
    WideListMarkerLeavesTheContinuationIndentUnchanged();
    InlineCodeRefinesItsFontAndDecorations();
    InlineCodeLineIsAsTallAsAPlainLine();
    OversizedInlineCodeWrapsWithOneInsetPerSide();
    InlineCodePaintsOneBoxPerBidiLine();
    ClosingMarkAndSpaceStayWithInlineCode();
    HangingBreaksKeepMultibyteCharactersWhole();
    HangingPunctuationKeepsInlineCodeWhole();
    FittedListsKeepTheirBodyWidth();
    AFlowWrapsTheSameAtTheWidthItMeasured();
    AShrinkToFitFlowNeverWrapsAgain();
    TestStatelessMarkdownSettles();
#if GPUI_MARKDOWN_FULL
    RichTextTouchHandlesUseShapedCarets();
#endif
    if (TestMarkdownIsFull()) TestStreamFadeTracksRenderedAppends();
    StreamFadeUnitsAreWordsOrCjkCharacters();
    FadesLayerOverHighlightsInsideTheirRange();
    FadesExplicitDecorationColorsWithTheText();
    BlockPluginGeometrySelectsWholeBlocks();
    TableRowBackgroundsFollowTheFrameCornerRadius();
    if (TestMarkdownIsFull())
        TableCellContentIsVerticallyCenteredInATallerRow();
    BlockPluginSelectionCopiesBothFormats();
    if (TestMarkdownIsFull()) StreamedWordsFadeInOneAfterAnother();
    SetTextExtendingMarkdownAppendsAndKeepsSelection();
    SetTextStreamingMarkdownMatchesAFullParse();
    SetTextExtendingHtmlParsesItAgain();
    if (TestMarkdownIsFull()) AFadeRepaintsOnATimerUntilNothingFades();
    TestStreamFadeStaggerStep();
    TestManagedTextViewAndParseTimePlugins(a);
    if (TestMarkdownIsFull()) TestMarkdownTableThemeTokens();
    TableColumnOfAnImageCellFitsTheImageWidth();
    if (TestMarkdownIsFull())
        TableBodyRowUnderThePointerTakesTheHoverBackground();
    TestTextViewMaxLines();
#if GPUI_MARKDOWN_FULL
    InvalidParserEventsKeepAllSourceText(a);
    TestMarkdownTaskList(a);
    TestSourceRangeStyled();
    TestSourceSegmentsCompact();
    TestSourceAlignmentCompactsLongWhitespaceRuns();
    TestSourceAlignmentPreservesMultilineCodeAndFinalNewline();
    TestSourceAlignmentKeepsSoftBreaksAndEntitiesAtomic();
    TestSourceAlignmentResumesAfterUnmappedCharacters();
    TestSourceAlignmentParsesLongTextAndCode();
    TestSourceRangeInlineCodeAndFootnote();
    TestSourceRangeCodeBlocks();
    TestSourceRangeEscapes();
    TestSourceSegmentsKeepAnEntityAsLongAsItsCharactersAtomic();
    TestSourceRangeLiteralBackslashes();
    TestSourceRangeImages();
    TestSourceRangeEntities();
    TestSourceRangeSoftBreaks();
    TestSourceRangesAcrossFoldedWhitespace();
    TestSourceRangeAfterAppend();
    TestSourceRangeOverPaintedRuns();
    PaintedImageMappingIncludesSelectedRunBoundaries();
    TestSourceRangeSelectAllAndHtml();
#endif
#if !GPUI_MARKDOWN_MINI
    RowsAlignTheWayGpuiPaintsThem();
    RangeBoxesJoinTheGlyphsOfARangeOnEachRow();
    RangeBoxesFollowRightToLeftGlyphs();
    RangeBoxesCoverAGlyphDrawingPartOfTheRange();
    AHighlightStartingAWrappedRowPaintsOnlyThatRow();
    HighlightsAfterAHardLineBreakStartOnItsRow();
    HighlightsFollowCenteredAndRightAlignedRows();
    SelectionPreservesSpacesAndSkipsEmptyRows();
    RangeHighlightRequiresABackground();
    RangeHighlightBuilder();
    ARangeHighlightWithAForegroundRecolorsOnlyItsRange();
    RenderedTextIsThePlainCopyText();
    AMatchAcrossMarksPaintsInItsParagraph();
    RepeatedTextMapsToTheOccurrenceAddressed();
    ARangeAcrossBlocksSkipsTheSeparator();
    TableCellsAndCodeBlocksAreLeaves();
    InvalidRangesRejectTheWholeSet();
    TextOutsideEveryBlockIsLeftUnpainted();
    ALaterHighlightPaintsOverAnEarlierOne();
    HtmlTextIsUnsupported();
    InlineObjectsAreSkipped();
    PushStrKeepsEarlierBlocksAndClipsTheChangedTail();
    PushStrKeepsABlockWhoseTextIsUnchanged();
    PushStrDropsHighlightsOfALeafThatIsGone();
    AnAppendAddingBlocksKeepsTheScrollPosition();
    ReplacingTextDropsHighlightsOnlyWhereItChanged();
    AHighlightFollowsItsBlockPastAnEarlierEdit();
    AppendingACopyOfTheLastBlockKeepsTheHighlightOnIt();
    DeletingATableRowDropsHighlightsInTheRowsItMoves();
    StreamingTableRowsKeepsTheHighlightsOfEarlierRows();
    LongAndWideTablesRemapHighlightsByWholeRows();
    AnEditInAnEarlierBlockKeepsLaterHighlights();
    StreamingThroughSetTextKeepsHighlights();
    AnAppendComparesEveryBlock();
    AFullUpdateBeforeAnAppendDropsReplacedHighlights();
    ReparsingUnchangedTextKeepsHighlights();
    HighlightsPaintAcrossInlineCodeTablesAndCodeBlocks();
    ClearRangeHighlightsRemovesThem();
    ARevealStartsOnTheLineOfItsRange();
    MalformedRangesAndHtmlViewsAreRejected();
    AScrollableViewScrollsToItsLine();
    OnRevealHearsAHiddenLine();
    ARevealGivesUp();
    ARevealFollowsItsText();
#endif
#if GPUI_MARKDOWN_FULL
    TestTextStateWindow();
#endif
    InlineCodeRefinementsStayExplicitOnAnInvertedSurface();
    InlineCodeStyleKeepsEqualSizeProseSeparateAndMeasuresItsBox();
    if (TestMarkdownIsFull()) FadesInlineCodeStyleBackgroundAndBorder();
    ListAndBlockquoteRefinementsStayExplicitOnAnInvertedSurface();
    ListAndBlockquoteViewRefinementsKeepUnspecifiedStyleProperties();
#if GPUI_MARKDOWN_FULL
    ParagraphAfterSublistUsesTheSameItemMarker();
    AnEmptyListItemKeepsItsMarker();
#endif
    if (TestMarkdownIsFull())
        BlockquoteTypographyReachesNestedTableMeasurement();
    if (TestMarkdownIsFull())
        BlockSurfaceTypographyReachesNestedTableMeasurement();
    ArenaDelete(a);
}
