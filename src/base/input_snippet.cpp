/* crates/base/src/input/editor/lsp/snippet.rs. */

#include "base/input_snippet.h"
#include "base/input.h"
#include "base/input_rope.h"
#include "base/text_boundary.h"

namespace gpui {

// How often the stops are filled in with each other's texts before giving up.
static constexpr int kSnippetMaxPasses = 4;

struct SnippetDefault {
    uint64_t stop = 0;
    Str text = {};
};

static const SnippetDefault* SnippetDefaultFind(const Vec<SnippetDefault>& in,
                                                uint64_t stop) {
    for (const SnippetDefault& one : in) {
        if (one.stop == stop) return &one;
    }
    return nullptr;
}

static bool SnippetDefaultsEq(const Vec<SnippetDefault>& a,
                              const Vec<SnippetDefault>& b) {
    if (len(a) != len(b)) return false;
    for (const SnippetDefault& one : a) {
        const SnippetDefault* other = SnippetDefaultFind(b, one.stop);
        if (!other || !StrEq(one.text, other->text)) return false;
    }
    return true;
}

static bool SnippetDigit(char c) {
    return c >= '0' && c <= '9';
}

static bool SnippetNameChar(char c) {
    return c == '_' || SnippetDigit(c) || (c >= 'a' && c <= 'z') ||
           (c >= 'A' && c <= 'Z');
}

// An opened `${…:` whose `}` has not been reached.
struct SnippetOpen {
    enum class Kind : uint8_t {
        Placeholder,
        // A variable that has a value. Its default is dropped, down to the
        // recorded lengths of the text and the fields.
        Variable,
        // A variable without a value, which leaves its default in the text.
        Default,
    };
    Kind kind = Kind::Default;
    int field = 0;
    Str value = {};
    int textLen = 0;
    int fieldsLen = 0;
};

struct SnippetParser {
    Str source;
    const SnippetSurroundings& surroundings;
    // Where the brace that closes the one at each offset is, or -1.
    const int* closingBraces;
    const Vec<SnippetDefault>& defaults;
    int at = 0;
    StrBuilder text;
    Vec<SnippetField> fields;
    Vec<SnippetOpen> open;
    // Whether the text ends in the leading whitespace of a further line.
    bool indenting = false;

    SnippetParser(Arena* a, Str source, const SnippetSurroundings& surroundings,
                  const int* closingBraces, const Vec<SnippetDefault>& defaults)
        : source(source),
          surroundings(surroundings),
          closingBraces(closingBraces),
          defaults(defaults),
          text(a) {
        VecAppend(fields, SnippetField{});
    }

    // The byte at an offset of the source, or 0 past its end.
    char Byte(int offset) const {
        return offset < len(source) ? source.s[offset] : 0;
    }

    void Push(Str pushed) {
        for (int i = 0; i < len(pushed); i++) {
            char ch = pushed.s[i];
            if (ch == '\n') {
                text.AppendChar(ch);
                text.Append(surroundings.indent);
                indenting = true;
            } else if (ch == '\t' && indenting) {
                text.Append(surroundings.tab);
            } else {
                indenting = indenting && ch == ' ';
                text.AppendChar(ch);
            }
        }
    }

    SnippetOpen OpenField(uint64_t stop) {
        SnippetField field;
        field.stop = stop;
        field.range = {len(text), len(text)};
        for (int i = len(open) - 1; i >= 0; i--) {
            if (open[i].kind == SnippetOpen::Kind::Placeholder) {
                field.parent = open[i].field;
                break;
            }
        }
        VecAppend(fields, field);
        SnippetOpen opened;
        opened.kind = SnippetOpen::Kind::Placeholder;
        opened.field = len(fields) - 1;
        return opened;
    }

    // Start a tab stop or a variable, and end it at once when it is bare.
    void Open(Str name, bool isStop, uint32_t stop, bool bare) {
        SnippetOpen opened;
        if (isStop) {
            opened = OpenField(stop == 0 ? kSnippetFinal : stop);
        } else {
            const SnippetVariable* variable = nullptr;
            for (int i = 0; i < surroundings.nVariables; i++) {
                if (StrEq(surroundings.variables[i].name, name)) {
                    variable = &surroundings.variables[i];
                    break;
                }
            }
            if (variable && len(variable->value) > 0) {
                opened.kind = SnippetOpen::Kind::Variable;
                opened.value = variable->value;
                opened.textLen = len(text);
                opened.fieldsLen = len(fields);
            } else if (!variable && bare) {
                // The protocol asks for the name of an unknown variable as a
                // placeholder. It comes after every stop that has a number.
                opened =
                    OpenField((uint64_t)UINT32_MAX + (uint64_t)len(fields));
                Push(name);
            }
        }
        VecAppend(open, opened);
        if (bare) Close();
    }

    void Close() {
        if (len(open) == 0) return;
        SnippetOpen closed = open[len(open) - 1];
        VecRemoveAt(open, len(open) - 1);
        if (closed.kind == SnippetOpen::Kind::Placeholder) {
            SnippetField& field = fields[closed.field];
            const SnippetDefault* fill =
                field.range.start == len(text)
                    ? SnippetDefaultFind(defaults, field.stop)
                    : nullptr;
            if (fill) {
                text.Append(fill->text);
                indenting = false;
                field.filledIn = true;
            }
            field.range.end = len(text);
        } else if (closed.kind == SnippetOpen::Kind::Variable) {
            text.len = closed.textLen;
            fields.len = closed.fieldsLen;
            Push(closed.value);
        }
    }

    // The first of the comma-separated choices at `from`. Returns the offset
    // after the `|}` that follows them, or -1.
    int FirstChoice(int from, StrBuilder* first) const {
        bool inFirst = true;
        for (int i = from; i < len(source); i++) {
            char ch = source.s[i];
            char next = Byte(i + 1);
            if (ch == '|') return next == '}' ? i + 2 : -1;
            if (ch == ',') {
                inFirst = false;
            } else if (ch == '\\' &&
                       (next == '\\' || next == ',' || next == '|' ||
                        next == '$' || next == '}')) {
                i++;
                ch = next;
            }
            if (inFirst) first->AppendChar(ch);
        }
        return -1;
    }

    // Read what follows a `$`. Returns the offset after it, or -1 when it is
    // not a tab stop or a variable and the `$` is plain text.
    int Reference(int from) {
        bool braced = Byte(from) == '{';
        int lo = braced ? from + 1 : from;
        bool isStop = SnippetDigit(Byte(lo));
        int hi = lo;
        while (hi < len(source) && (isStop ? SnippetDigit(source.s[hi])
                                           : SnippetNameChar(source.s[hi]))) {
            hi++;
        }
        if (hi == lo) return -1;
        Str name(source.s + lo, hi - lo);
        uint64_t stop = 0;
        for (int i = 0; isStop && i < len(name); i++) {
            stop = stop * 10 + (uint64_t)(name.s[i] - '0');
            if (stop > UINT32_MAX) return -1;
        }
        if (!braced) {
            Open(name, isStop, (uint32_t)stop, true);
            return hi;
        }
        char ch = Byte(hi);
        if (ch == '}') {
            Open(name, isStop, (uint32_t)stop, true);
            return hi + 1;
        }
        if (ch == ':') {
            Open(name, isStop, (uint32_t)stop, false);
            return hi + 1;
        }
        // The first choice is the default. There is no menu for the others.
        if (ch == '|' && isStop) {
            StrBuilder choice;
            int rest = FirstChoice(hi + 1, &choice);
            if (rest < 0) return -1;
            Open(name, isStop, (uint32_t)stop, false);
            Push(Str(choice.els, len(choice)));
            Close();
            return rest;
        }
        // A transform is dropped, and the text goes in as it is.
        if (ch == '/') {
            int close = closingBraces[from];
            if (close < 0) return -1;
            Open(name, isStop, (uint32_t)stop, true);
            return close + 1;
        }
        return -1;
    }

    // Leaves the snippet in `text` and `fields`, and gives the text that each
    // stop is given somewhere in it.
    void Run(Vec<SnippetDefault>* texts) {
        while (at < len(source)) {
            char ch = source.s[at];
            if (ch == '$') {
                int rest = Reference(at + 1);
                if (rest >= 0) {
                    at = rest;
                    continue;
                }
            }
            at++;
            char next = Byte(at);
            if (ch == '}' && len(open) > 0) {
                Close();
            } else if (ch == '\\' &&
                       (next == '$' || next == '}' || next == '\\')) {
                Push(Str(source.s + at, 1));
                at++;
            } else {
                Push(Str(source.s + at - 1, 1));
            }
        }
        // A brace the snippet forgot to close ends with it.
        while (len(open) > 0) Close();

        int end = len(text);
        fields[0].range = {0, end};
        bool hasFinal = false;
        for (const SnippetField& field : fields) {
            hasFinal = hasFinal || field.stop == kSnippetFinal;
        }
        if (!hasFinal) {
            SnippetField last;
            last.stop = kSnippetFinal;
            last.range = {end, end};
            VecAppend(fields, last);
        }
        for (const SnippetField& field : fields) {
            if (field.stop == kSnippetWhole || field.range.IsEmpty() ||
                field.filledIn || SnippetDefaultFind(*texts, field.stop)) {
                continue;
            }
            VecAppend(*texts,
                      {field.stop, Str(text.els + field.range.start,
                                       field.range.end - field.range.start)});
        }
    }
};

static int* SnippetClosingBraces(Arena* a, Str source) {
    int n = len(source) + 1;
    int* closing = (int*)Alloc(a, n * (int)sizeof(int));
    for (int i = 0; i < n; i++) closing[i] = -1;
    Vec<int> open;
    for (int i = 0; i < len(source); i++) {
        char ch = source.s[i];
        if (ch == '\\') {
            i++;
        } else if (ch == '{') {
            VecAppend(open, i);
        } else if (ch == '}' && len(open) > 0) {
            closing[open[len(open) - 1]] = i;
            VecRemoveAt(open, len(open) - 1);
        }
    }
    return closing;
}

void SnippetParse(Arena* a, Str source, const SnippetSurroundings& surroundings,
                  Snippet* out) {
    const int* closingBraces = SnippetClosingBraces(a, source);
    // `$1` takes the text another `${1:text}` gives the same stop, which may
    // come later, and may hold such stops itself. Each pass finds the texts for
    // the next one, until they stay the same.
    Vec<SnippetDefault> defaults;
    for (int pass = 0; pass <= kSnippetMaxPasses; pass++) {
        // Stops that hold each other have no end, and stay empty.
        bool last = pass == kSnippetMaxPasses;
        if (last) VecClear(defaults);
        SnippetParser parser(a, source, surroundings, closingBraces, defaults);
        Vec<SnippetDefault> texts;
        parser.Run(&texts);
        if (last || SnippetDefaultsEq(texts, defaults)) {
            out->text = StrDup(a, Str(parser.text.els, len(parser.text)));
            VecClear(out->fields);
            for (const SnippetField& field : parser.fields) {
                VecAppend(out->fields, field);
            }
            return;
        }
        VecClear(defaults);
        for (const SnippetDefault& one : texts) {
            VecAppend(defaults, {one.stop, StrDup(a, one.text)});
        }
    }
}

int ActiveSnippet::Ranges(uint64_t of, Vec<Selection>* out) const {
    int n = 0;
    for (const SnippetField& field : fields) {
        if (field.stop != of || field.gone) continue;
        if (out) VecAppend(*out, field.range);
        n++;
    }
    return n;
}

bool ActiveSnippet::Neighbor(bool forward, uint64_t* out) const {
    bool found = false;
    for (const SnippetField& field : fields) {
        if (field.gone) continue;
        uint64_t to = field.stop;
        bool fits = forward ? to > stop : to != kSnippetWhole && to < stop;
        if (!fits || (found && (forward ? to >= *out : to <= *out))) continue;
        *out = to;
        found = true;
    }
    return found;
}

static bool SnippetStopHolds(const ActiveSnippet* snippet, uint64_t stop,
                             const Selection* selections, int n) {
    for (int i = 0; i < n; i++) {
        bool held = false;
        for (const SnippetField& field : snippet->fields) {
            if (field.stop == stop && !field.gone &&
                field.range.start <= selections[i].start &&
                selections[i].end <= field.range.end) {
                held = true;
                break;
            }
        }
        if (!held) return false;
    }
    return true;
}

bool ActiveSnippet::Follow(const Selection* selections, int n) {
    if (SnippetStopHolds(this, stop, selections, n)) return true;
    for (const SnippetField& field : fields) {
        if (field.stop != kSnippetWhole && field.stop != kSnippetFinal &&
            SnippetStopHolds(this, field.stop, selections, n)) {
            stop = field.stop;
            return true;
        }
    }
    return false;
}

bool ActiveSnippet::Adjust(Selection edit, int insertedLen) {
    for (const SnippetField& field : fields) {
        if (field.stop == kSnippetWhole && !field.gone &&
            !field.range.IsEmpty() && edit.start <= field.range.start &&
            field.range.end <= edit.end) {
            return false;
        }
    }

    // Text typed at the edge of the current field belongs to it, and to the
    // fields around it. The others move away or stay where they are.
    int typedIn = -1;
    for (int i = len(fields) - 1; i >= 0 && typedIn < 0; i--) {
        const SnippetField& field = fields[i];
        if (field.stop == stop && !field.gone &&
            field.range.start <= edit.start && edit.end <= field.range.end) {
            typedIn = i;
        }
    }
    Vec<int> growing;
    for (int i = typedIn; i >= 0;) {
        VecAppend(growing, i);
        int parent = fields[i].parent;
        i = parent == i ? -1 : parent;
    }

    int delta = insertedLen - (edit.end - edit.start);
    for (int i = 0; i < len(fields); i++) {
        SnippetField& field = fields[i];
        if (field.gone) continue;
        Selection& range = field.range;
        bool grows = false;
        for (int one : growing) grows = grows || one == i;
        if (grows) {
            range.end += delta;
        } else if (typedIn >= 0 && i < typedIn) {
            // Ends before the field that was typed in.
        } else if (edit.end <= range.start) {
            range.start += delta;
            range.end += delta;
        } else if (range.end <= edit.start) {
            // Ends before the edit.
        } else if (range.start <= edit.start && edit.end <= range.end &&
                   (typedIn < 0 || range.start != edit.start ||
                    range.end != edit.end)) {
            range.end += delta;
        } else {
            field.gone = true;
        }
    }
    return true;
}

void InputSnippets::Clear() {
    while (len(items) > 0) Pop();
}

void InputSnippets::Pop() {
    delete items[len(items) - 1];
    VecRemoveAt(items, len(items) - 1);
}

static ActiveSnippet* InnermostSnippet(const InputState* s) {
    if (!s->snippets || len(s->snippets->items) == 0) return nullptr;
    return s->snippets->items[len(s->snippets->items) - 1];
}

// Every selection, the active one first.
static void SnippetSelections(const InputState* s, Vec<CursorSelection>* out) {
    CursorSelection active;
    active.range = s->selectedRange;
    active.reversed = s->selectionReversed;
    active.preferredColumn = s->preferredColumn;
    active.preferredX = s->preferredX;
    VecAppend(*out, active);
    for (const CursorSelection& extra : s->extraCursors) {
        VecAppend(*out, extra);
    }
}

void InputParseSnippet(Arena* a, const InputState* s, Str source, int offset,
                       bool asIs, Snippet* out) {
    Str text = InputValue(s);
    auto position = RopeOffsetToPoint(text, offset);
    int start = offset - position.column;
    int end = start;
    while (end < len(text) && text.s[end] != '\n') end++;
    while (end > start && text.s[end - 1] == '\r') end--;
    Str line(text.s + start, end - start);
    int column = std::min(position.column, len(line));

    int wordLo = column, wordHi = column;
    while (wordLo > 0) {
        int prev = Utf8Prev(line, wordLo);
        uint32_t ch = 0;
        Utf8At(line, prev, &ch);
        if (!TextIsIdentifierWord(ch)) break;
        wordLo = prev;
    }
    while (wordHi < len(line)) {
        uint32_t ch = 0;
        int n = Utf8At(line, wordHi, &ch);
        if (!TextIsIdentifierWord(ch)) break;
        wordHi += std::max(1, n);
    }
    int indent = 0;
    while (!asIs && indent < column &&
           (line.s[indent] == ' ' || line.s[indent] == '\t')) {
        indent++;
    }

    const SnippetVariable variables[] = {
        {StrL("TM_CURRENT_LINE"), line},
        {StrL("TM_CURRENT_WORD"), Str(line.s + wordLo, wordHi - wordLo)},
        {StrL("TM_LINE_INDEX"), StrDup(a, fmt("%d", position.row))},
        {StrL("TM_LINE_NUMBER"), StrDup(a, fmt("%d", position.row + 1))},
        // Accepting a completion replaces the selection, and the editor does
        // not know its file.
        {StrL("TM_SELECTED_TEXT"), {}},
        {StrL("TM_FILENAME"), {}},
        {StrL("TM_FILENAME_BASE"), {}},
        {StrL("TM_DIRECTORY"), {}},
        {StrL("TM_FILEPATH"), {}},
    };
    SnippetSurroundings surroundings;
    surroundings.indent = Str(line.s, indent);
    surroundings.tab = asIs ? StrL("\t") : InputIndentTabSize(s).ToString(a);
    surroundings.variables = variables;
    surroundings.nVariables = dimofi(variables);
    SnippetParse(a, source, surroundings, out);
}

void InputActivateSnippet(InputState* s, App* app, Window* win,
                          const Snippet& snippet) {
    Vec<CursorSelection> cursors;
    SnippetSelections(s, &cursors);
    // In a repeated stop of another snippet, every place has got the text, and
    // the stops in it are repeated too.
    Vec<int> ends;
    for (const CursorSelection& cursor : cursors) {
        int at = len(ends);
        while (at > 0 && ends[at - 1] > cursor.range.end) at--;
        VecInsertAt(ends, at, cursor.range.end);
    }
    auto* active = new ActiveSnippet();
    for (int copy = 0; copy < len(ends); copy++) {
        int start = ends[copy] - len(snippet.text);
        for (const SnippetField& from : snippet.fields) {
            SnippetField field = from;
            field.range.start += start;
            field.range.end += start;
            field.parent += copy * len(snippet.fields);
            VecAppend(active->fields, field);
        }
    }
    if (!s->snippets) s->snippets = new InputSnippets();
    VecAppend(s->snippets->items, active);
    InputMoveToSnippetStop(s, app, win, true);
    Vec<CursorSelection> after;
    SnippetSelections(s, &after);
    UndoRecordSelections(&s->undo, nullptr, 0, after.els, len(after));
}

bool InputMoveToSnippetStop(InputState* s, App* app, Window* win,
                            bool forward) {
    InputFollowSnippets(s);
    ActiveSnippet* snippet = InnermostSnippet(s);
    uint64_t stop = 0;
    if (!snippet || !snippet->Neighbor(forward, &stop)) return false;
    snippet->stop = stop;
    Vec<Selection> ranges;
    snippet->Ranges(stop, &ranges);
    if (stop == kSnippetFinal) s->snippets->Pop();
    Vec<InputSelection> selections;
    for (Selection range : ranges) VecAppend(selections, {range, false});
    InputSetSelections(s, app, win, selections.els, len(selections));
    return true;
}

bool InputIsInRepeatedStop(InputState* s) {
    if (!InputIsInSnippet(s)) return false;
    ActiveSnippet* snippet = InnermostSnippet(s);
    return snippet->Ranges(snippet->stop, nullptr) > 1;
}

void InputRepeatSnippetStop(InputState* s, App* app, Window* win) {
    if (!InputIsInRepeatedStop(s)) return;
    ActiveSnippet* snippet = InnermostSnippet(s);
    Selection cursor = s->selectedRange;
    bool reversed = s->selectionReversed;
    Vec<Selection> all;
    snippet->Ranges(snippet->stop, &all);
    int sourceAt = -1;
    for (int i = 0; i < len(all) && sourceAt < 0; i++) {
        if (all[i].start <= cursor.start && cursor.end <= all[i].end) {
            sourceAt = i;
        }
    }
    if (sourceAt < 0) return;
    const Selection source = all[sourceAt];
    Str value = InputValue(s);
    Str text = StrDup(GetTempArena(),
                      Str(value.s + source.start, source.end - source.start));

    // A place inside another one, as in `${1:a$1}`, goes with that.
    Vec<Selection> places;
    Vec<Selection> edits;
    Vec<Str> texts;
    int lastEnd = 0;
    int activeAt = -1;
    for (Selection place : all) {
        bool isSource = place.start == source.start && place.end == source.end;
        bool isApart = lastEnd <= place.start &&
                       (place.end <= source.start || source.end <= place.start);
        if (!isSource && !isApart) continue;
        lastEnd = std::max(lastEnd, place.end);
        if (isSource && activeAt < 0) activeAt = len(places);
        VecAppend(places, place);
        if (!isSource &&
            !StrEq(Str(value.s + place.start, place.end - place.start), text)) {
            VecAppend(edits, place);
            VecAppend(texts, text);
        }
    }
    InputReplaceTextInRanges(s, app, win, edits.els, texts.els, len(edits));

    Vec<InputSelection> selections;
    // Each place moves by what the ones before it have grown.
    int growth = 0;
    for (Selection place : places) {
        int start = place.start + growth;
        InputSelection selection;
        selection.range = {start + cursor.start - source.start,
                           start + cursor.end - source.start};
        selection.reversed = reversed;
        VecAppend(selections, selection);
        growth += len(text) - (place.end - place.start);
    }
    // The cursor that was active stays it.
    if (activeAt > 0) std::swap(selections[0], selections[activeAt]);
    InputSetSelections(s, app, win, selections.els, len(selections));
    Vec<CursorSelection> now;
    SnippetSelections(s, &now);
    UndoRecordSelections(&s->undo, now.els, len(now), now.els, len(now));
}

bool InputIsInSnippet(InputState* s) {
    InputFollowSnippets(s);
    return InnermostSnippet(s) != nullptr;
}

bool InputLeaveSnippets(InputState* s) {
    if (!InputIsInSnippet(s)) return false;
    s->snippets->Clear();
    UndoBreakCoalescing(&s->undo);
    InputRemoveExtraCursors(s);
    return true;
}

void InputFollowSnippets(InputState* s) {
    if (!InnermostSnippet(s)) return;
    if (!InputIsEditable(s)) {
        s->snippets->Clear();
        return;
    }
    Vec<Selection> selections;
    VecAppend(selections, s->selectedRange);
    for (const CursorSelection& extra : s->extraCursors) {
        VecAppend(selections, extra.range);
    }
    while (ActiveSnippet* snippet = InnermostSnippet(s)) {
        if (snippet->Follow(selections.els, len(selections))) return;
        s->snippets->Pop();
    }
}

void InputAdjustSnippets(InputState* s, Selection edit, int insertedLen) {
    if (!s->snippets) return;
    Vec<ActiveSnippet*>& items = s->snippets->items;
    for (int i = len(items) - 1; i >= 0; i--) {
        if (!items[i]->Adjust(edit, insertedLen)) {
            delete items[i];
            VecRemoveAt(items, i);
        }
    }
}

} // namespace gpui
