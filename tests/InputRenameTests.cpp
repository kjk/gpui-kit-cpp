/* Port of the tests of crates/base/src/input/editor/lsp/rename.rs and of
   crates/kit/tests/integration/input/rename.rs. Rename: a field at the symbol
   takes the new name, which replaces every use in one undo step.

   A provider answers at once here, so the tests of an answer that is late, or
   that has to be cancelled, have nothing to test. */

#include "Test.h"

namespace {

const char kName[] =
    "gr\xC3\xB6\xC3\x9F"
    "e";
const int kNameLen = 7;
const char kText[] =
    "let gr\xC3\xB6\xC3\x9F"
    "e = \"\xF0\x9F\x93\x8F\" + gr\xC3\xB6\xC3\x9F"
    "e\r\nlet x = gr\xC3\xB6\xC3\x9F"
    "e";
const int kTextLen = (int)sizeof(kText) - 1;
// The caret is right after the last use, at the end of the text.
const int kLastUse = kTextLen - kNameLen;

// kText with every name replaced.
Str Renamed(Arena* a, Str text, Str name) {
    StrBuilder out;
    for (int at = 0; at < len(text);) {
        if (StrStartsWith(Str(text.s + at, len(text) - at), Str(kName))) {
            out.Append(name);
            at += kNameLen;
        } else {
            out.AppendChar(text.s[at++]);
        }
    }
    return StrDup(a, Str(out.els, len(out)));
}

struct RenameRequest {
    int offset = 0;
    char name[32] = {};
};

struct RenameEditorView {
    InputState editor;
    InputState other;
    bool readonly = false;
    Vec<RenameRequest> requests;
    // Changes the editor while it answers, as a provider may.
    void (*meanwhile)(RenameEditorView* self) = nullptr;
    El* popover = nullptr;
    El* error = nullptr;

    void Meanwhile() {
        auto change = meanwhile;
        meanwhile = nullptr;
        if (change) change(this);
    }

    // Renames every kName of the text, but not to `let`, and to `none`
    // without any edit.
    static bool Rename(void* data, Arena*, Str text, int offset, Str newName,
                       Vec<TextEditItem>* edits, Str* error) {
        auto* self = (RenameEditorView*)data;
        RenameRequest request;
        request.offset = offset;
        int n = std::min(len(newName), (int)sizeof(request.name) - 1);
        memcpy(request.name, newName.s, n);
        VecAppend(self->requests, request);
        self->Meanwhile();
        if (StrEq(newName, StrL("let"))) {
            *error = StrL("`let` is a keyword.");
            return false;
        }
        if (StrEq(newName, StrL("none"))) return true;
        for (int at = 0; at + kNameLen <= len(text); at++) {
            if (StrEq(Str(text.s + at, kNameLen), Str(kName))) {
                VecAppend(*edits, TextEditItem{{at, at + kNameLen}, newName});
            }
        }
        return true;
    }

    // Refuses the symbol at the start of the text.
    static bool Prepare(void* data, Arena*, Str, int offset,
                        PrepareRenameResponse*, Str*) {
        ((RenameEditorView*)data)->Meanwhile();
        return offset > 0;
    }

    static El* Find(El* root, const char* name) {
        if (!root) return nullptr;
        if (root->id.s && StrEq(root->id, Str(name))) return root;
        for (El* child = root->first; child; child = child->next) {
            if (El* hit = Find(child, name)) return hit;
        }
        return nullptr;
    }

    static El* Render(RenameEditorView* self, Ctx* cx) {
        El* root = Div(cx->a)->SizeFull()->FlexCol();
        root->Child(component::Input::New(cx, StrL("other"), &self->other)
                        ->IntoEl());
        // The editor takes every paste into it, and none into the field.
        root->Child(component::Editor::New(cx, StrL("editor"), &self->editor)
                        ->OnPaste([](void*, const ClipboardItem&, App*,
                                     Window*) { return true; })
                        ->Readonly(self->readonly)
                        ->H(420)
                        ->IntoEl());
        self->popover = Find(root, "rename-popover");
        self->error = Find(root, "rename-error");
        return root;
    }
};

struct RenameFixture {
    App* app = nullptr;
    Window* win = nullptr;
    RenameEditorView* view = nullptr;
    InputState* s = nullptr;
    Arena* arena = nullptr;

    RenameFixture() {
        arena = ArenaNew();
        app = TestAppNew();
        component::Init(app);
        auto entity = EntityNew<RenameEditorView>(app);
        view = entity.Get(app);
        s = &view->editor;
        s->kind = InputKind::Editor;
        s->mode.kind = LayoutModeKind::CodeEditor;
        KeyBinding key = {"f2", input::Rename(), "Input && mode == editor"};
        KeymapBind(&key, 1);
        win = TestWindowOpen(app, entity, 800, 480, 1);
        Reset(Str(kText), kTextLen);
    }
    ~RenameFixture() {
        TestAppFree(app);
        ArenaDelete(arena);
    }

    // The frame that finds the field out of place is the one before the one
    // without it.
    void Draw() {
        TestRunUntilParked(app);
        TestDraw(win);
        TestDraw(win);
    }
    // The editor with `text`, its provider and the focus, in an active window.
    void Reset(Str text, int caret) {
        view->readonly = false;
        WindowSetActive(win, true);
        RenameProvider{view, &RenameEditorView::Rename,
                       &RenameEditorView::Prepare}
            .Install(s);
        InputSetValue(s, text);
        InputSetSelectedRange(s, app, win, caret, caret);
        InputFocus(s, app, win);
        Draw();
    }
    void Press(const char* keys) {
        TestSimulateKeystrokes(win, keys);
        Draw();
    }
    void Type(const char* text) {
        TestSimulateInput(win, Str(text));
        Draw();
    }
    // Opens the field and types `name` over the old one.
    void TypeName(const char* name) {
        Press("f2");
        utassert(Field());
        Type(name);
    }
    // The field, when it is open and has the focus.
    InputState* Field() const {
        const RenameSession* session = InputRenameSession(s);
        InputState* field = session ? session->input : nullptr;
        return field && view->popover && win->input == field &&
                       FocusHandleIsFocused(win, field->focus)
                   ? field
                   : nullptr;
    }
    // Whether `text` is drawn, as the messages under the field are.
    bool Shows(Str text) const {
        return view->error && StrEq(view->error->first->text, text);
    }
    // The rename is over, with nothing drawn.
    bool IsOver(Str value) const {
        return !view->popover && !InputRenameSession(s) &&
               StrEq(InputValue(s), value);
    }
    // The rename is over, and the editor has the focus with one caret.
    bool IsClosed(Str value, int caret) const {
        return IsOver(value) && FocusHandleIsFocused(win, s->focus) &&
               len(s->extraCursors) == 0 && s->selectedRange.start == caret &&
               s->selectedRange.end == caret;
    }
};

bool NoNames(void*, Arena*, Str, int, Str, Vec<TextEditItem>*, Str*) {
    return true;
}

// ─── rename.rs mod tests ─────────────────────────────────────────────────

void AFieldOpensOnlyWhereItCanBeDrawnAndUsed() {
    RenameFixture fixture;
    InputState* s = fixture.s;
    App* app = fixture.app;
    Window* win = fixture.win;
    fixture.Reset(StrL("foo bar"), 0);
    s->renameProvider = &NoNames;
    s->prepareRename = nullptr;
    auto opens = [&] {
        InputBlur(s, app, win);
        InputRename(s, app, win);
        bool opened = InputRenameSession(s) != nullptr;
        // It takes the focus to ask the provider.
        utassert(opened == (win->input != nullptr));
        return opened;
    };

    s->drawsOverlays = false;
    utassert(!opens()); // Nothing draws the overlays.
    s->drawsOverlays = true;
    InputSetEditability(s, true, false);
    utassert(!opens());
    InputSetEditability(s, false, true);
    utassert(!opens());
    InputSetEditability(s, false, false);
    InputReplaceAndMarkText(s, app, win, nullptr, StrL("a"), nullptr);
    s->imeMarking = true;
    InputRename(s, app, win);
    utassert(!InputRenameSession(s));
    InputUnmarkText(s, app, win);
    s->renameProvider = nullptr;
    utassert(!opens());
    s->renameProvider = &NoNames;
    utassert(opens());

    // An answer is dropped once the caret left its symbol.
    InputSetSelectedRange(s, app, win, 6, 6);
    Vec<TextEditItem> edits;
    VecAppend(edits, TextEditItem{{0, 4}, StrL("baz")});
    InputApplyRename(s, app, win, &edits, false, {});
    utassert(!InputRenameSession(s));
    utassert(StrEq(InputValue(s), StrL("afoo bar")));

    // Disabling the editor takes the focus from the field, and gets none.
    utassert(opens());
    InputState* field = InputRenameSession(s)->input;
    FocusHandle focus = field->focus;
    utassert(FocusHandleIsFocused(win, focus));
    InputSetEditability(s, true, false);
    utassert(!InputRenameSession(s));
    utassert(!FocusHandleIsFocused(win, focus));
    utassert(!FocusHandleIsFocused(win, s->focus));
}

void TheSymbolToRenameTouchesTheCaret() {
    InputState s;
    s.kind = InputKind::Editor;
    // größe;\r\n$end
    InputSetValue(&s, StrL("gr\xC3\xB6\xC3\x9F"
                           "e;\r\n$end"));
    auto symbol = [](int start, int end) {
        PrepareRenameResponse answer;
        answer.kind = PrepareRenameKind::Range;
        answer.range = {start, end};
        return answer;
    };
    auto word = [](bool defaultBehavior) {
        PrepareRenameResponse answer;
        answer.defaultBehavior = defaultBehavior;
        return answer;
    };
    PrepareRenameResponse named = symbol(0, 7);
    named.kind = PrepareRenameKind::RangeWithPlaceholder;
    named.placeholder = StrL("size");
    const struct {
        int caret;
        PrepareRenameResponse answer;
        int start, end;
        Str name;
    } cases[] = {
        {2, symbol(0, 7), 0, 7, Str(kName)},
        {7, symbol(0, 7), 0, 7, Str(kName)},
        {8, symbol(0, 7), -1, -1, {}},
        {0, symbol(7, 8), -1, -1, {}},
        {0, symbol(0, 0), -1, -1, {}},
        {0, symbol(7, 0), -1, -1, {}},
        // Between the two of a CRLF is before it.
        {8, symbol(7, 9), 7, 8, StrL(";")},
        {0, named, 0, 7, StrL("size")},
        {14, word(true), 11, 14, StrL("end")},
        {14, word(false), -1, -1, {}},
    };
    for (const auto& one : cases) {
        Selection range = {-1, -1};
        Str name = {};
        bool found =
            RenamePreparedSymbol(&s, one.caret, one.answer, &range, &name);
        utassert(found == (one.start >= 0));
        utassert(range.start == one.start && range.end == one.end);
        utassert(StrEq(name, one.name));
    }
}

void TheCaretEndsAfterTheEditsThatTouchTheSymbol() {
    InputState s;
    s.kind = InputKind::Editor;
    struct Edit {
        int start, end;
        const char* text;
    };
    const struct {
        Edit edits[2];
        int n;
        const char* text;
        int caret;
    } cases[] = {
        {{{0, 3, "size"}}, 1, "size;!\r\n", 4},
        {{{3, 3, "bar"}}, 1, "foobar;!\r\n", 6},
        {{{0, 0, "bar"}}, 1, "barfoo;!\r\n", 6},
        {{{1, 3, ""}}, 1, "f;!\r\n", 1},
        // After all of a replacement that is more than the name.
        {{{0, 3, "bar: foo"}}, 1, "bar: foo;!\r\n", 8},
        {{{0, 4, "bar,"}}, 1, "bar,!\r\n", 4},
        {{{4, 6, "?"}, {0, 3, "a"}}, 2, "a;?\r\n", 1},
        {{}, 0, nullptr, 0},
        {{{0, 3, "foo"}}, 1, nullptr, 0},
        {{{3, 4, ","}}, 1, nullptr, 0},
        {{{3, 0, "bar"}}, 1, nullptr, 0},
        {{{0, 3, "bar"}, {2, 4, "bar"}}, 2, nullptr, 0},
        // It overlaps an edit that changes nothing.
        {{{0, 3, "foo"}, {0, 1, "b"}}, 2, nullptr, 0},
    };
    for (const auto& one : cases) {
        InputSetValue(&s, StrL("foo;!\r\n"));
        Vec<TextEditItem> edits;
        for (int i = 0; i < one.n; i++) {
            VecAppend(edits,
                      TextEditItem{{one.edits[i].start, one.edits[i].end},
                                   Str(one.edits[i].text)});
        }
        bool renames = RenameEdits(&s, &edits, {0, 3});
        utassert(renames == (one.text != nullptr));
        if (!renames || !one.text) continue;
        utassert(RenameCaretAfter({0, 3}, edits) == one.caret);
        for (int i = len(edits) - 1; i >= 0; i--) {
            InputReplaceTextInRange(&s, nullptr, nullptr, &edits[i].range,
                                    edits[i].newText);
        }
        utassert(StrEq(InputValue(&s), Str(one.text)));
    }
}

// ─── integration/input/rename.rs ─────────────────────────────────────────

void ANewNameReplacesEveryUseInOneUndoStep() {
    RenameFixture fixture;
    InputState* s = fixture.s;
    fixture.Press("f2");

    // The field starts where the name does, not at the caret after it.
    InputState* field = fixture.Field();
    utassert(field);
    if (!field) return;
    utassert(StrEq(InputValue(field), Str(kName)));
    utassert(field->selectedRange.start == 0 && field->selectedRange
                                                        .end == kNameLen);
    Bounds name;
    utassert(InputRangeToBounds(s, fixture.win, {kLastUse, kLastUse}, &name));
    El* popover = fixture.view->popover;
    utassert(fabsf(popover->x - name.x) < 8);
    utassert(popover->y >= name.Bottom());
    // 尺寸
    Str typed = StrL("\xE5\xB0\xBA\xE5\xAF\xB8");
    TestWriteToClipboard(typed);
    fixture.Press("secondary-v");
    fixture.Press("enter");

    Str renamed = Renamed(fixture.arena, Str(kText), typed);
    utassert(fixture.IsClosed(renamed, len(renamed)));
    utassert(len(fixture.view->requests) == 1);
    utassert(fixture.view->requests[0].offset == kLastUse);
    utassert(StrEq(Str(fixture.view->requests[0].name), typed));

    TestDispatchAction(fixture.win, input::Undo());
    utassert(fixture.IsClosed(Str(kText), kTextLen));
    TestDispatchAction(fixture.win, input::Redo());
    utassert(fixture.IsClosed(renamed, len(renamed)));
}

void TheFieldOpensAfterFindWasClosed() {
    RenameFixture fixture;
    fixture.Press("secondary-f");
    utassert(fixture.s->search.open);
    fixture.Press("escape");
    utassert(fixture.IsClosed(Str(kText), kTextLen));
    fixture.Press("f2");
    utassert(fixture.Field());
}

void UndoBringsBackEveryCursorAndRedoASingleOne() {
    RenameFixture fixture;
    InputState* s = fixture.s;
    // One use is one edit, which history records on its own path.
    Str text = StrDup(fixture.arena, fmt("%s = 0\n123456789", Str(kName)));
    fixture.Reset(text, 0);
    const InputSelection cursors[] = {{{2, 2}, false}, {{14, 14}, false}};
    InputSetSelections(s, fixture.app, fixture.win, cursors, 2);
    TestDraw(fixture.win);

    // As many bytes as before, but more characters.
    fixture.TypeName("letters");
    fixture.Press("enter");
    Str renamed = StrL("letters = 0\n123456789");
    utassert(fixture.IsClosed(renamed, 7));
    // Down keeps the column of the new name.
    fixture.Press("down");
    utassert(fixture.IsClosed(renamed, 12 + 7));

    TestDispatchAction(fixture.win, input::Undo());
    utassert(StrEq(InputValue(s), text));
    utassert(s->selectedRange.start == 2 && s->selectedRange.end == 2);
    utassert(len(s->extraCursors) == 1);
    if (len(s->extraCursors) == 1) {
        utassert(s->extraCursors[0].range.start == 14 &&
                 s->extraCursors[0].range.end == 14);
    }
    TestDispatchAction(fixture.win, input::Redo());
    utassert(fixture.IsClosed(renamed, 7));
}

void AMessageSaysWhyNothingWasRenamed() {
    RenameFixture fixture;
    fixture.Reset(Str(kText), 0);
    fixture.Press("f2");
    utassert(fixture.Shows(component::Tr("Rename.Refused")));
    utassert(!fixture.Field());
    fixture.Press("escape");
    utassert(fixture.IsClosed(Str(kText), 0));

    // The field stays open to correct the name.
    fixture.Reset(Str(kText), kTextLen);
    const struct {
        const char* name;
        Str message;
    } cases[] = {
        {"let", StrL("`let` is a keyword.")},
        {"none", component::Tr("Rename.Unchanged")},
    };
    for (const auto& one : cases) {
        fixture.TypeName(one.name);
        fixture.Press("enter");
        utassert(fixture.Shows(one.message));
        utassert(fixture.Field());
        fixture.Type("s");
        utassert(!fixture.view->error);
        fixture.Press("enter");
        Str renamed =
            Renamed(fixture.arena, Str(kText), fmt("%ss", Str(one.name)));
        utassert(fixture.IsClosed(renamed, len(renamed)));

        // The refused answer left nothing to undo.
        TestDispatchAction(fixture.win, input::Undo());
        utassert(fixture.IsClosed(Str(kText), kTextLen));
    }
}

void GivingUpLeavesEverythingAsItWas() {
    RenameFixture fixture;
    const struct {
        const char* typed;
        const char* key;
    } cases[] = {{"size", "escape"}, {kName, "enter"}, {"  ", "enter"}};
    for (const auto& one : cases) {
        fixture.TypeName(one.typed);
        fixture.Press(one.key);
        utassert(fixture.IsClosed(Str(kText), kTextLen));
    }
    utassert(len(fixture.view->requests) == 0);

    fixture.TypeName("size");
    const Bounds& other = fixture.view->other.inputBounds;
    TestSimulateClick(fixture.win, {other.CenterX(), other.CenterY()});
    fixture.Draw();
    utassert(fixture.IsOver(Str(kText)));
    utassert(FocusHandleIsFocused(fixture.win, fixture.view->other.focus));
}

// Only the changes a provider can make before it returns.
void AnAnswerAboutAnotherStateIsDropped() {
    using Change = void (*)(RenameEditorView*);
    const Change changes[] = {
        [](RenameEditorView* view) { view->editor.renameProvider = &NoNames; },
        // The same text and caret, but another revision.
        [](RenameEditorView* view) {
            Window* win = view->editor.focusWin ? view->editor.focusWin
                                                : view->editor.rename.window;
            Selection range = {0, 3};
            InputReplaceTextInRange(&view->editor, win->app, win, &range,
                                    StrL("let"));
            InputSetSelectedRange(&view->editor, win->app, win, kTextLen,
                                  kTextLen);
        },
        [](RenameEditorView* view) {
            Window* win = view->editor.focusWin ? view->editor.focusWin
                                                : view->editor.rename.window;
            InputSetSelectedRange(&view->editor, win->app, win, 0, 0);
        },
        [](RenameEditorView* view) {
            view->readonly = true;
            InputSetEditability(&view->editor, false, true);
        },
    };
    RenameFixture fixture;
    for (Change change : changes) {
        for (int submitted = 0; submitted < 2; submitted++) {
            fixture.Reset(Str(kText), kTextLen);
            VecClear(fixture.view->requests);
            if (submitted) {
                fixture.TypeName("size");
                fixture.view->meanwhile = change;
                fixture.Press("enter");
            } else {
                fixture.view->meanwhile = change;
                fixture.Press("f2");
            }
            utassert(fixture.IsOver(Str(kText)));
            utassert(len(fixture.view->requests) == submitted);
        }
    }

    // An inactive window reports no blur of the field, which closes when its
    // window is back.
    fixture.Reset(Str(kText), kTextLen);
    fixture.Press("f2");
    WindowSetActive(fixture.win, false);
    InputFocus(&fixture.view->other, fixture.app, fixture.win);
    fixture.Draw();
    utassert(InputRenameSession(fixture.s));
    WindowSetActive(fixture.win, true);
    fixture.Draw();
    utassert(fixture.IsOver(Str(kText)));
}

void ACompositionThatGoesOnIsNoNameToConfirm() {
    RenameFixture fixture;
    fixture.TypeName("size");
    InputState* field = fixture.Field();
    if (!field) return;
    Selection all = {0, 4};
    InputReplaceAndMarkText(field, fixture.app, fixture.win, &all, StrL("s"),
                            nullptr);
    InputEvent enter;
    enter.kind = InputEventKind::PressEnter;
    InputRenameFieldEvent(fixture.s, field, enter);
    utassert(len(fixture.view->requests) == 0);
    utassert(fixture.Field() == field);
}

void TheFieldOpensBesideAFoldedOrWrappedSymbol() {
    RenameFixture fixture;
    InputState* s = fixture.s;
    // The second fold is longer than the view.
    for (int row : {1, 200}) {
        StrBuilder text;
        text.AppendChar('{');
        for (int i = 0; i < row; i++) text.AppendChar('\n');
        text.Append(StrL("  "));
        text.Append(Str(kName));
        text.Append(StrL("\n}\n"));
        fixture.Reset(Str(text.els, len(text)), row + 3);
        FoldRange fold = {0, row + 1};
        InputSetFoldCandidates(s, &fold, 1);
        InputSetFolded(s, fixture.app, fixture.win, 0, true);
        utassert(!InputBufferLineDisplayRows(InputDisplayMap(s), row, nullptr));
        fixture.Press("f2");
        utassert(fixture.Field());
        utassert(InputBufferLineDisplayRows(InputDisplayMap(s), row, nullptr));
    }

    // The start of the name is on another row, or scrolled out of the editor.
    const int end = 200;
    char wide[end];
    memset(wide, 'x', end);
    for (bool wraps : {true, false}) {
        s->softWrap = wraps;
        fixture.Reset(Str(wide, end), end);
        fixture.Press("f2");
        Bounds start, caret;
        utassert(InputRangeToBounds(s, fixture.win, {0, 0}, &start));
        utassert(InputRangeToBounds(s, fixture.win, {end, end}, &caret));
        if (wraps) {
            utassert(start.Bottom() <= caret.y);
        } else {
            utassert(start.x < 0);
        }
        El* popover = fixture.view->popover;
        utassert(popover);
        if (!popover) continue;
        utassert(popover->y >= caret.Bottom());
        float left = std::min(caret.x, 800 - popover->w);
        utassert(fabsf(popover->x - left) < 8);
    }
}

void TheFieldOpensAtACaretThatWasScrolledAway() {
    RenameFixture fixture;
    InputState* s = fixture.s;
    s->softWrap = false;
    // The caret is far down, and far right in its line.
    char text[400];
    memset(text, '\n', 200);
    memset(text + 200, 'x', 200);
    const int caret = 400;
    // Also with everything selected, which no layout scrolls to by itself.
    for (int start : {caret, 0}) {
        fixture.Reset(Str(text, caret), caret);
        InputSetSelectedRange(s, fixture.app, fixture.win, start, caret);
        InputSetScrollOffset(s, fixture.app, fixture.win, {0, 0});
        TestDraw(fixture.win);
        Bounds bounds;
        utassert(!InputRangeToBounds(s, fixture.win, {caret, caret}, &bounds));
        fixture.Press("f2");
        utassert(fixture.Field());
    }
}

void TheFieldClosesWhenItsSymbolIsOutOfView() {
    RenameFixture fixture;
    InputState* s = fixture.s;
    s->softWrap = false;
    StrBuilder lines;
    int lineLen = kNameLen + 400 + 1;
    for (int i = 0; i < 60; i++) {
        lines.Append(Str(kName));
        for (int x = 0; x < 200; x++) lines.Append(StrL(" x"));
        lines.AppendChar('\n');
    }
    Str text = Str(lines.els, len(lines));
    int caret = lineLen * 5 + 1;
    fixture.Reset(text, caret);

    // The last one takes the caret behind the line numbers.
    const struct {
        Point delta;
        bool stays;
    } cases[] = {{{0, -5}, true}, {{0, -900}, false}, {{-30, 0}, false}};
    for (const auto& one : cases) {
        fixture.Press("f2");
        utassert(fixture.Field());
        const Bounds& at = s->inputBounds;
        TestSimulateScrollWheel(fixture.win, {at.CenterX(), at.Bottom() - 20},
                                one.delta);
        fixture.Draw();
        utassert((fixture.Field() != nullptr) == one.stays);
        fixture.Press("escape");
        utassert(fixture.IsClosed(text, caret));
    }

    // Nor does it follow the caret to other text of the same line.
    int moved = caret + 10;
    fixture.Press("f2");
    InputSetSelectedRange(s, fixture.app, fixture.win, moved, moved);
    fixture.Draw();
    utassert(fixture.IsClosed(text, moved));

    // Nor does it stay beside the fold that hides its symbol.
    Str folded = StrDup(fixture.arena, fmt("{\n  %s\n}", Str(kName)));
    fixture.Reset(folded, 4);
    fixture.Press("f2");
    utassert(fixture.Field());
    FoldRange fold = {0, 2};
    InputSetFoldCandidates(s, &fold, 1);
    InputSetFolded(s, fixture.app, fixture.win, 0, true);
    utassert(!InputBufferLineDisplayRows(InputDisplayMap(s), 1, nullptr));
    fixture.Draw();
    utassert(fixture.IsClosed(folded, 4));
}

} // namespace

void TestInputRename() {
    AFieldOpensOnlyWhereItCanBeDrawnAndUsed();
    TheSymbolToRenameTouchesTheCaret();
    TheCaretEndsAfterTheEditsThatTouchTheSymbol();
    ANewNameReplacesEveryUseInOneUndoStep();
    TheFieldOpensAfterFindWasClosed();
    UndoBringsBackEveryCursorAndRedoASingleOne();
    AMessageSaysWhyNothingWasRenamed();
    GivingUpLeavesEverythingAsItWas();
    AnAnswerAboutAnotherStateIsDropped();
    ACompositionThatGoesOnIsNoNameToConfirm();
    TheFieldOpensBesideAFoldedOrWrappedSymbol();
    TheFieldOpensAtACaretThatWasScrolledAway();
    TheFieldClosesWhenItsSymbolIsOutOfView();
}
