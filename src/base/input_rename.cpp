/* crates/base/src/input/editor/lsp/rename.rs. */

#include "base/input_rename.h"
#include "base/input.h"
#include "base/input_rope.h"

namespace gpui {

RenameSession::~RenameSession() {
    delete input;
    for (InputState* old : retired) delete old;
    StrFree(name);
    StrFree(message);
}

const RenameSession* InputRenameSession(const InputState* s) {
    return s && s->rename.open ? &s->rename : nullptr;
}

static bool IsRenameProvider(const InputState* s) {
    return s->renameProvider && s->renameProvider == s->rename.provider &&
           s->renameData == s->rename.data;
}

static bool SymbolTouches(Selection symbol, int offset) {
    return symbol.start <= offset && offset <= symbol.end;
}

// cursor_boundary: the caret stop at or before `offset`, which is never
// between the two characters of a CRLF.
static int RenameBoundary(const InputState* s, int offset) {
    Str text = InputValue(s);
    offset = RopeExt::Of(text).ClipOffset(offset, Bias::Left);
    bool inCrlf = offset > 0 && offset < len(text) &&
                  text.s[offset - 1] == '\r' && text.s[offset] == '\n';
    return inCrlf ? offset - 1 : offset;
}

// The snapped bytes of `range`. False when it ends before it starts.
static bool RenameRange(const InputState* s, Selection range, Selection* out) {
    if (range.start > range.end) return false;
    *out = {RenameBoundary(s, range.start), RenameBoundary(s, range.end)};
    return true;
}

// The word `offset` is in or right after, also at the end of the text, where
// RopeExt::WordRange finds none.
static bool WordTouching(Str text, int offset, Selection* out) {
    RopeExt rope = RopeExt::Of(text);
    if (rope.WordRange(offset, out)) return true;
    return offset > 0 &&
           rope.WordRange(rope.ClipOffset(offset - 1, Bias::Left), out) &&
           out->end == offset;
}

bool RenamePreparedSymbol(const InputState* s, int offset,
                          const PrepareRenameResponse& answer,
                          Selection* symbol, Str* name) {
    Str text = InputValue(s);
    Selection range;
    bool found = false;
    switch (answer.kind) {
        case PrepareRenameKind::Range:
        case PrepareRenameKind::RangeWithPlaceholder:
            found = RenameRange(s, answer.range, &range);
            break;
        case PrepareRenameKind::DefaultBehavior:
            found =
                answer.defaultBehavior && WordTouching(text, offset, &range);
            break;
    }
    if (!found || range.IsEmpty() || !SymbolTouches(range, offset)) {
        return false;
    }
    *symbol = range;
    *name = answer.kind == PrepareRenameKind::RangeWithPlaceholder
                ? answer.placeholder
                : Str(text.s + range.start, range.Len());
    return true;
}

bool RenameEdits(const InputState* s, Vec<TextEditItem>* edits,
                 Selection symbol) {
    Vec<TextEditItem>& all = *edits;
    for (TextEditItem& edit : all) {
        if (!RenameRange(s, edit.range, &edit.range)) {
            logf(
                "refused a rename: an edit of the provider ends before it "
                "starts\n");
            return false;
        }
    }
    // Stable, so two insertions at one place keep their order.
    for (int i = 1; i < len(all); i++) {
        TextEditItem edit = all[i];
        int at = i;
        while (at > 0 && (all[at - 1].range.start > edit.range.start ||
                          (all[at - 1].range.start == edit.range.start &&
                           all[at - 1].range.end > edit.range.end))) {
            all[at] = all[at - 1];
            at--;
        }
        all[at] = edit;
    }
    for (int i = 1; i < len(all); i++) {
        if (all[i - 1].range.end > all[i].range.start) {
            logf("refused a rename: two edits of the provider overlap\n");
            return false;
        }
    }

    Str text = InputValue(s);
    int kept = 0;
    bool touches = false;
    for (int i = 0; i < len(all); i++) {
        TextEditItem edit = all[i];
        Selection range = edit.range;
        if (StrEq(Str(text.s + range.start, range.Len()), edit.newText)) {
            continue;
        }
        touches = touches ||
                  (range.IsEmpty()
                       ? SymbolTouches(symbol, range.start)
                       : range.start < symbol.end && symbol.start < range.end);
        all[kept++] = edit;
    }
    VecRemoveAtN(all, kept, len(all) - kept);
    return touches;
}

int RenameCaretAfter(Selection symbol, const Vec<TextEditItem>& edits) {
    int end = symbol.end;
    int added = 0;
    int removed = 0;
    for (const TextEditItem& edit : edits) {
        Selection range = edit.range;
        if (range.start < symbol.end ||
            (range.start == symbol.end && range.end == symbol.end)) {
            end = std::max(end, range.end);
            added += len(edit.newText);
            removed += range.Len();
        }
    }
    return end + added - removed;
}

static void SetSessionError(RenameSession* session, RenameError error,
                            Str message) {
    session->error = error;
    StrFree(session->message);
    session->message = StrDup(message);
    if (session->window) AppInvalidate(session->window);
}

void InputRename(InputState* s, App* app, Window* win) {
    // Whatever draws the overlays says so. A field that nobody draws would
    // take the focus unseen.
    if (!s || !win || s->kind != InputKind::Editor || !InputIsEditable(s) ||
        s->imeMarking || !(s->drawsOverlays || s->overlayAction) ||
        !s->renameProvider) {
        return;
    }
    InputDismissLspOverlays(s);
    if (!FocusHandleIsFocused(win, s->focus)) InputFocus(s, app, win);

    int offset = InputCursor(s);
    uint64_t revision = s->docVersion;
    RenameFn provider = s->renameProvider;
    void* data = s->renameData;
    PrepareRenameResponse answer;
    Str error = {};
    bool found = true;
    Arena* arena = ArenaNew();
    if (s->prepareRename) {
        found = s->prepareRename(data, arena, InputValue(s), offset, &answer,
                                 &error);
    }
    if (!InputIsEditable(s) || !FocusHandleIsFocused(win, s->focus) ||
        s->docVersion != revision || InputCursor(s) != offset ||
        s->renameProvider != provider || s->renameData != data) {
        ArenaDelete(arena);
        return;
    }

    RenameSession& session = s->rename;
    session.open = true;
    session.closing = false;
    session.placed = false;
    session.provider = provider;
    session.data = data;
    session.symbolRange = {offset, offset};
    session.documentRevision = revision;
    session.window = win;
    SetSessionError(&session, RenameError::None, {});
    StrFree(session.name);
    session.name = {};
    InputState* input = nullptr;
    Str name = {};
    if (found &&
        RenamePreparedSymbol(s, offset, answer, &session.symbolRange, &name)) {
        input = new InputState();
        InputSetValue(input, name);
        // A field of one line leaves out line breaks and tabs.
        session.name = StrDup(InputValue(input));
        input->renameEditor = s;
        session.input = input;
    } else if (!found && len(error) > 0) {
        SetSessionError(&session, RenameError::Provider, error);
    } else {
        SetSessionError(&session, RenameError::Refused, {});
    }
    ArenaDelete(arena);
    // The field is drawn beside the caret, which comes into view first.
    // Sideways the next layout does it, which knows where that row is.
    InputUnfoldAt(s, app, win, InputOffsetToPoint(s, offset));
    InputScrollToOffset(s, offset, InputMoveDir::None);
    s->hasDeferredScroll = false;
    s->revealCaretX = !s->softWrap && s->align == 0;
    // The session has the field by now, so the blur of the editor keeps it.
    if (input) {
        InputSelectAll(input, app, win);
        InputFocus(input, app, win);
    }
    AppInvalidate(win);
}

void InputCloseRename(InputState* s) {
    if (!s || !s->rename.open) return;
    RenameSession& session = s->rename;
    session.open = false;
    InputState* input = session.input;
    Window* win = session.window;
    session.input = nullptr;
    session.window = nullptr;
    // One of the field's own events may be what closes it, and the last frame
    // still names it. The next frame of the editor lets go of it.
    if (input) VecAppend(session.retired, input);
    if (!win) return;
    AppInvalidate(win);
    if (input && FocusHandleIsFocused(win, input->focus)) {
        if (s->disabled) {
            InputBlur(input, win->app, win);
        } else {
            InputFocus(s, win->app, win);
        }
    }
}

void InputDismissRename(InputState* s) {
    const RenameSession& session = s->rename;
    if (session.open && !(InputIsEditable(s) && session.input &&
                          session.documentRevision == s->docVersion)) {
        InputCloseRename(s);
    }
}

bool InputEscapeRename(InputState* s) {
    bool shown = s->rename.open;
    InputCloseRename(s);
    return shown;
}

void InputRefreshRename(InputState* s, Window* win) {
    RenameSession& session = s->rename;
    for (InputState* old : session.retired) delete old;
    VecClear(session.retired);
    // Another window that draws the editor has no say about the field.
    if (!session.open || session.window != win) return;
    // The field would keep the keyboard where nobody sees it, or beside
    // another symbol. It can also lose the focus without a blur while its
    // window is inactive.
    bool lostFocus = win->active && session.input &&
                     !FocusHandleIsFocused(win, session.input->focus);
    int cursor = InputCursor(s);
    if (session.closing || lostFocus || !InputIsEditable(s) ||
        session.documentRevision != s->docVersion ||
        !SymbolTouches(session.symbolRange, cursor) ||
        !InputBufferLineDisplayRows(
            InputDisplayMap(s), InputOffsetToPoint(s, cursor).row, nullptr)) {
        InputCloseRename(s);
    }
}

void InputApplyRename(InputState* s, App* app, Window* win,
                      Vec<TextEditItem>* edits, bool failed, Str error) {
    RenameSession& session = s->rename;
    // Moved by code, the caret may be elsewhere before a frame shows it.
    if (!session.open || session.documentRevision != s->docVersion ||
        !SymbolTouches(session.symbolRange, InputCursor(s))) {
        InputCloseRename(s);
        return;
    }
    Selection symbol = session.symbolRange;
    if (failed) {
        SetSessionError(&session, RenameError::Provider, error);
        return;
    }
    if (!RenameEdits(s, edits, symbol)) {
        SetSessionError(&session, RenameError::Unchanged, {});
        return;
    }

    int caret = RenameCaretAfter(symbol, *edits);
    Vec<Selection> ranges;
    Vec<Str> texts;
    for (const TextEditItem& edit : *edits) {
        VecAppend(ranges, edit.range);
        VecAppend(texts, edit.newText);
    }
    // The group keeps all the cursors from before for undo, and for redo the
    // one caret left instead of one per edit.
    InputBeginUndoGroup(s);
    // Closes the field too, as any change of the text does.
    InputReplaceTextInRanges(s, app, win, ranges.els, texts.els, len(ranges));
    InputRemoveExtraCursors(s);
    s->selectedRange = SelectionAt(RenameBoundary(s, caret));
    s->selectionReversed = false;
    s->cursorLineEndAffinity = false;
    // Down looks for the column then: the layout is still the old text's.
    s->preferredColumn = -1;
    s->preferredX = -1;
    InputEndUndoGroup(s);
}

static void ConfirmRename(InputState* s) {
    RenameSession& session = s->rename;
    InputState* input = session.input;
    Window* win = session.window;
    if (input->loading || input->imeMarking) return;
    Str value = InputValue(input);
    if (len(StrTrim(value)) == 0 || StrEq(value, session.name) ||
        !IsRenameProvider(s)) {
        InputCloseRename(s);
        return;
    }
    Arena* arena = ArenaNew();
    Str newName = StrDup(arena, value);
    uint64_t fieldRevision = input->docVersion;
    Vec<TextEditItem> edits;
    Str error = {};
    bool answered =
        session.provider(session.data, arena, InputValue(s),
                         session.symbolRange.start, newName, &edits, &error);
    // The provider answers at once, but may have changed any of these.
    if (session.open && session.input == input) {
        if (!FocusHandleIsFocused(win, input->focus) || !IsRenameProvider(s)) {
            InputCloseRename(s);
        } else if (input->docVersion == fieldRevision) {
            InputApplyRename(s, win->app, win, &edits, !answered, error);
        }
    }
    ArenaDelete(arena);
}

void InputRenameFieldEvent(InputState* editor, InputState* input,
                           const InputEvent& event) {
    RenameSession& session = editor->rename;
    if (!session.open || session.input != input) return;
    switch (event.kind) {
        case InputEventKind::Change:
            // The error is about the name before this change.
            if (session.error != RenameError::None) {
                SetSessionError(&session, RenameError::None, {});
            }
            break;
        case InputEventKind::PressEnter:
            ConfirmRename(editor);
            break;
        case InputEventKind::Blur:
            // Activating another window may be reported as a blur too, but
            // the field has the focus again when this window comes back.
            if (session.window->active) InputCloseRename(editor);
            break;
        default:
            break;
    }
}

} // namespace gpui
