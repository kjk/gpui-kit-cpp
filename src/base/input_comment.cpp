/* crates/base/src/input/editor/comment.rs. Commenting lines in and out with the
   comment syntax of the language. */

#include "base/input_commands.h"
#include "base/input_editor.h"
#include "base/input_rope.h"

namespace gpui {

// The comment syntax of the languages the editor knows, by canonical name. JSON
// has it for JSONC, which shares its name.
static const struct {
    CommentSyntax syntax;
    const char* languages;
} kComments[] = {
    {{"//"},
     " c cpp csharp go java javascript json kotlin php proto rust scala swift "
     "tsx typescript zig "},
    {{"#"}, " bash cmake elixir graphql make python ruby toml yaml "},
    {{"--"}, " lua sql "},
    {{"/*", "*/"}, " css "},
    {{"<!--", "-->"}, " astro ejs erb html markdown svelte "},
};

static const CommentSyntax* CommentSyntaxOf(Str language) {
    if (len(language) == 0 || StrFind(language, StrL(" ")) >= 0) return nullptr;
    Str word = fmt(" %s ", language);
    for (const auto& entry : kComments) {
        if (StrFind(Str(entry.languages), word) >= 0) return &entry.syntax;
    }
    return nullptr;
}

// A line without its line break, split into its indentation and the rest.
struct CommentLine {
    int start = 0;
    Str indent = {};
    // Empty on a blank line. Whitespace at the end is kept.
    Str content = {};

    bool IsBlank() const { return len(content) == 0; }
    int ContentStart() const { return start + len(indent); }
};

// str::trim_start.
static Str TrimStart(Str s) {
    Str trimmed = StrTrim(s);
    if (len(trimmed) == 0) return Str(s.s + len(s), 0);
    return Str(trimmed.s, (int)(s.s + len(s) - trimmed.s));
}

static CommentLine CommentLineAt(const InputState* s, int row) {
    Str line = InputSliceLine(s, row);
    if (StrEndsWith(line, StrL("\r"))) line.len--;
    CommentLine out;
    out.start = InputLineStartOffset(s, row);
    out.content = TrimStart(line);
    out.indent = Str(line.s, len(line) - len(out.content));
    return out;
}

static int CommonPrefix(Str a, Str b) {
    int n = std::min(len(a), len(b));
    int i = 0;
    while (i < n && a.s[i] == b.s[i]) i++;
    return Utf8ClipLeft(a, i);
}

static void ToggleLineComments(Arena* a, const Vec<CommentLine>& all, Str token,
                               Vec<CommentEdit>* out) {
    // Blank lines between commented ones stay blank, unless there is nothing
    // else.
    bool allBlank = true;
    for (const CommentLine& line : all) allBlank = allBlank && line.IsBlank();
    Vec<CommentLine> lines;
    bool commented = true;
    for (const CommentLine& line : all) {
        if (!allBlank && line.IsBlank()) continue;
        VecAppend(lines, line);
        commented = commented && StrStartsWith(line.content, token);
    }
    if (len(lines) == 0) return;

    if (commented) {
        for (const CommentLine& line : lines) {
            bool space = len(line.content) > len(token) &&
                         line.content.s[len(token)] == ' ';
            int start = line.ContentStart();
            VecAppend(*out, CommentEdit{{start, start + len(token) + space}});
        }
        return;
    }

    // The comments line up at the indentation that all lines share.
    Str shared = lines[0].indent;
    for (const CommentLine& line : lines) {
        shared.len = CommonPrefix(shared, line.indent);
    }
    Str comment = StrDup(a, fmt("%s ", token));
    for (const CommentLine& line : lines) {
        int at = line.start + len(shared);
        VecAppend(*out, CommentEdit{{at, at}, comment, len(comment)});
    }
}

// Whether the comment that opens before `inner` is still open at its end.
//
// A comment around other ones, as commenting out lines with comments makes it,
// is one too, so that toggling again takes it away.
static bool IsOneComment(Str inner, Str open, Str close) {
    int depth = 1;
    for (int at = 0; at < len(inner);) {
        Str rest = Str(inner.s + at, len(inner) - at);
        if (StrStartsWith(rest, close)) {
            depth--;
            at += len(close);
        } else if (StrStartsWith(rest, open)) {
            depth++;
            at += len(open);
        } else {
            at++;
        }
        if (depth == 0) return false;
    }
    return true;
}

static void ToggleBlockComment(Arena* a, Str text,
                               const Vec<CommentLine>& lines, Str open,
                               Str close, Vec<CommentEdit>* out) {
    const CommentLine* first = nullptr;
    const CommentLine* last = nullptr;
    for (const CommentLine& line : lines) {
        if (line.IsBlank()) continue;
        if (!first) first = &line;
        last = &line;
    }
    if (!first) {
        // On a blank line, the caret goes into an empty comment.
        if (len(lines) == 0) return;
        int at = lines[0].ContentStart();
        VecAppend(*out, CommentEdit{{at, at},
                                    StrDup(a, fmt("%s  %s", open, close)),
                                    len(open) + 1});
        return;
    }
    int start = first->ContentStart();
    int end = last->ContentStart() + len(StrTrim(last->content));

    Str content = Str(text.s + start, end - start);
    if (len(content) >= len(open) + len(close) &&
        StrStartsWith(content, open) && StrEndsWith(content, close)) {
        Str inner =
            Str(content.s + len(open), len(content) - len(open) - len(close));
        if (IsOneComment(inner, open, close)) {
            int leading = StrStartsWith(inner, StrL(" "));
            int trailing =
                len(inner) > leading && StrEndsWith(inner, StrL(" "));
            VecAppend(*out, CommentEdit{{start, start + len(open) + leading}});
            VecAppend(*out, CommentEdit{{end - len(close) - trailing, end}});
            return;
        }
    }

    VecAppend(*out,
              CommentEdit{
                  {start, start}, StrDup(a, fmt("%s ", open)), len(open) + 1});
    // A caret at the end of the text stays in the comment.
    VecAppend(*out, CommentEdit{{end, end}, StrDup(a, fmt(" %s", close)), 0});
}

void InputToggleComment(Arena* a, const InputState* s, Selection rows,
                        const CommentSyntax& syntax, Vec<CommentEdit>* out) {
    Vec<CommentLine> lines;
    for (int row = rows.start; row < rows.end; row++) {
        VecAppend(lines, CommentLineAt(s, row));
    }
    if (syntax.close) {
        ToggleBlockComment(a, InputValue(s), lines, Str(syntax.open),
                           Str(syntax.close), out);
    } else {
        ToggleLineComments(a, lines, Str(syntax.open), out);
    }
}

// offsets_after: where an offset is after `edits`, which are disjoint and in
// order. `totals` is what the edits before each one, and before the end, add.
static int OffsetAfter(const Vec<CommentEdit>& edits, const Vec<int>& totals,
                       int offset) {
    int lo = 0;
    int hi = len(edits);
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        Selection range = edits[mid].range;
        if (range.end < offset || (range.end == offset && !range.IsEmpty())) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    int moved = offset + totals[lo];
    if (lo < len(edits) && edits[lo].range.start <= offset) {
        return moved - (offset - edits[lo].range.start) + edits[lo].caret;
    }
    return moved;
}

bool InputToggleComments(InputState* s, App* app, Window* win) {
    if (s->kind != InputKind::Editor || !InputIsEditable(s)) return false;
    Arena* a = ArenaNew();
    const CommentSyntax* syntax = CommentSyntaxOf(
        InputCanonicalLanguage(app, a, s->highlighter.Language()));
    if (!syntax) {
        ArenaDelete(a);
        return false;
    }

    Vec<CommentEdit> edits;
    for (Selection rows : InputSelectedRowBlocks(s)) {
        InputToggleComment(a, s, rows, *syntax, &edits);
    }
    if (len(edits) > 0) {
        Vec<int> totals;
        Vec<Selection> ranges;
        Vec<Str> texts;
        VecAppend(totals, 0);
        for (const CommentEdit& edit : edits) {
            VecAppend(totals, totals[len(totals) - 1] + len(edit.text) -
                                  edit.range.Len());
            VecAppend(ranges, edit.range);
            VecAppend(texts, edit.text);
        }
        int n = 0;
        CursorSelection* before = InputAllCursors(a, s, &n);
        CursorSelection* after = InputAllCursors(a, s, &n);
        for (int i = 0; i < n; i++) {
            Selection range = before[i].range;
            after[i] = CursorSelection{};
            after[i].range = {OffsetAfter(edits, totals, range.start),
                              OffsetAfter(edits, totals, range.end)};
            after[i].reversed = before[i].reversed;
        }
        InputBeginCommand(s);
        InputReplaceTextInRanges(s, app, win, ranges.els, texts.els,
                                 len(ranges));
        // Carets on either side of a removed token end up in one place.
        InputEndCommand(s, app, win, before, after, n, true);
    }
    ArenaDelete(a);
    return true;
}

} // namespace gpui
