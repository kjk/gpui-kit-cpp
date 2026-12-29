/* Port of crates/base/src/input/ — the text field and the editing engine
   behind it. Rust splits the module across input/input/mod.rs,
   input/textarea/mod.rs and input/base/{state,movement,selection,mode,
   mask_pattern,rope_ext,change,undo_manager}.rs; the directory is one file
   here. blink_cursor.rs stays in gpui/gpui.cpp beside the window timers it
   needs. */

#include "base/input.h"
#include "base/input_bracket_match.h"
#include "base/input_commands.h"
#include "base/input_highlights.h"
#include "base/input_rename.h"
#include "base/input_snippet.h"
#include "base/element_ext.h"
#include "base/global_state.h"
#include "base/input_keys.h"
#include "base/layout_direction.h"
#include "base/motion.h"
#include "base/number_input.h"
#include "base/regex.h"
#include "base/scroll_bounce.h"
#include "base/text_boundary.h"
#include "base/theme.h"
#include "gpui/bidi.h"
#include "gpui/paint.h"
#include "gpui/platform.h"
#include "gpui/svg.h"
#include "sys/executor.h"

#include <float.h>
#include <math.h>

namespace gpui {

static void Notify(App* app, Window* win);

Str MaskApplyWithCursor(Arena* a, const MaskPattern& p, Str text, int* cursor);

static TextAlign InputRowAlignment(const InputState* state, Str line,
                                   const int* starts, int rows) {
    if (state->kind != InputKind::Textarea ||
        state->mode.kind == LayoutModeKind::CodeEditor) {
        return (TextAlign)state->align;
    }
    for (int row = 0; row < rows; row++) {
        int lo = starts[row];
        int hi = row + 1 < rows ? starts[row + 1] : len(line);
        ParagraphBidi direction = FirstStrongBidi(Str(line.s + lo, hi - lo));
        if (direction == ParagraphBidi::Right) return TextAlign::Right;
        if (direction == ParagraphBidi::Left) break;
    }
    return TextAlign::Left;
}

InputEditorStyle InputEditorStyleResolve(const InputEditorStyle& projected,
                                         const SemanticThemeTokens& tokens) {
    InputEditorStyle out = projected;
    const ColorTokens& colors = tokens.colors;
    if (out.foreground.a == 0) out.foreground = colors.foreground;
    if (out.mutedForeground.a == 0) {
        out.mutedForeground = colors.mutedForeground;
    }
    if (out.background.a == 0) out.background = colors.surface;
    if (out.border.a == 0) out.border = colors.border;
    if (out.selection.a == 0) out.selection = colors.selection;
    if (out.caret.a == 0) out.caret = out.foreground;
    if (out.diagnostics.error.a == 0)
        out.diagnostics.error = colors.destructive;
    return out;
}

// input/base/spelling.rs. Results belong to the checker and text revision.
struct Spelling {
    SpellChecker checker;
    Vec<Selection> found;
    uint64_t revision = 0;
    bool checked = false;

    ~Spelling() {
        if (checker.drop && checker.data) checker.drop(checker.data);
    }
};

void InputSetSpellChecker(InputState* state, SpellChecker checker, Ctx* cx) {
    if (!state) return;
    Spelling* old = state->spelling;
    if (old && old->checker.data == checker.data && checker.misspelledWords) {
        old->checker = checker;
        old->checked = false;
    } else {
        state->spelling = checker.misspelledWords ? new Spelling() : nullptr;
        if (state->spelling) state->spelling->checker = checker;
        delete old;
    }
    if (cx) Notify(cx);
}

const Vec<Selection>* InputMisspelledWords(InputState* state, const App* app) {
    Spelling* spelling = state && !state->masked && !state->spellingMask
                             ? state->spelling
                             : nullptr;
    if (!spelling) return nullptr;
    if (spelling->checked && spelling->revision == state->docVersion)
        return &spelling->found;

    Str text = InputValue(state);
    VecClear(spelling->found);
    spelling->checker
        .misspelledWords(spelling->checker.data, text, app, &spelling->found);
    int kept = 0;
    int end = 0;
    for (Selection range : spelling->found) {
        if (range.start < end || range.end <= range.start ||
            range.end > len(text) || !Utf8IsCharBoundary(text, range.start) ||
            !Utf8IsCharBoundary(text, range.end)) {
            continue;
        }
        spelling->found[kept++] = range;
        end = range.end;
    }
    spelling->found.len = kept;
    spelling->revision = state->docVersion;
    spelling->checked = true;
    return &spelling->found;
}

void InputMisspellingsShown(InputState* state, const App* app,
                            Vec<Selection>* out) {
    VecClear(*out);
    const auto* found = InputMisspelledWords(state, app);
    if (!found) return;
    int cursor = InputCursor(state);
    for (Selection range : *found) {
        if (!state->selectedRange.IsEmpty() || range.end != cursor)
            VecAppend(*out, range);
    }
}

bool InputMisspellingAt(InputState* state, int offset, const App* app, Arena* a,
                        Misspelling* out) {
    if (!out || !a || offset < 0) return false;
    const auto* found = InputMisspelledWords(state, app);
    if (!found) return false;
    for (Selection range : *found) {
        if (range.start > offset) break;
        if (offset > range.end) continue;
        Str text = InputValue(state);
        out->range = range;
        out->word = StrDup(a, Str(text.s + range.start, range.Len()));
        out->guesses = {};
        SpellChecker checker = state->spelling->checker;
        if (checker.guesses)
            checker.guesses(checker.data, out->word, app, a, &out->guesses);
        return true;
    }
    return false;
}

bool InputContextMenuMisspelling(InputState* state, const App* app, Arena* a,
                                 Misspelling* out) {
    return state && InputMisspellingAt(state, InputContextMenuOffset(state),
                                       app, a, out);
}

static int SpellingActionOffset(const InputState* state) {
    int offset = InputContextMenuOffset(state);
    return offset >= 0 ? offset : InputCursor(state);
}

bool InputCorrectSpelling(InputState* state, App* app, Window* win,
                          const CorrectSpelling& action) {
    if (!state || !InputIsEditable(state)) return false;
    Misspelling word;
    if (!InputMisspellingAt(state, SpellingActionOffset(state), app,
                            GetTempArena(), &word)) {
        return false;
    }
    InputSetSelectedRange(state, app, win, word.range.start, word.range.end);
    return InputReplaceTextInRange(state, app, win, nullptr,
                                   action.replacement);
}

bool InputLearnSpelling(InputState* state, App* app, Window* win) {
    if (!state || !state->spelling || !state->spelling->checker.learn)
        return false;
    Misspelling word;
    if (!InputMisspellingAt(state, SpellingActionOffset(state), app,
                            GetTempArena(), &word)) {
        return false;
    }
    SpellChecker checker = state->spelling->checker;
    state->spelling->checked = false;
    checker.learn(checker.data, word.word, app);
    Notify(app, win);
    return true;
}

struct InputSpellingActions {
    InputState* state = nullptr;

    static void Handle(InputSpellingActions* self, Ctx* cx,
                       const ActionEvent* event) {
        bool handled = false;
        if (event->action == input::LearnSpelling()) {
            handled = InputLearnSpelling(self->state, cx->app, cx->win);
        } else if (event->arg) {
            const auto* correction = (const CorrectSpelling*)(intptr_t)event
                                         ->arg;
            handled = InputCorrectSpelling(self->state, cx->app, cx->win,
                                           *correction);
        }
        if (!handled) const_cast<ActionEvent*>(event)->propagate = true;
    }
};

static void BindSpellingActions(Ctx* cx, El* field, InputState* state) {
    if (!state->spelling || !cx->win || LayoutInScratchPass()) return;
    auto entity = ElementStateEntity<InputSpellingActions>(
        cx, fmt("spelling-%d", state->focus.id), StrL("InputSpellingActions"));
    if (auto* receiver = entity.Get(cx)) {
        receiver->state = state;
        Listener listener = ListenTo(entity, &InputSpellingActions::Handle);
        field->OnAction(input::CorrectSpelling(), listener)
            ->OnAction(input::LearnSpelling(), listener);
    }
}

InputAccessibility InputAccessibility::New(const AccessibilityRole* role) {
    InputAccessibility out;
    if (role && *role != AccessibilityRole::None) {
        out.hasRole = true;
        out.role = *role;
    }
    return out;
}

InputAccessibility InputAccessibility::WithLabel(Str value) const {
    InputAccessibility out = *this;
    out.label = value;
    return out;
}

InputAccessibility InputAccessibility::WithPlaceholder(Str value) const {
    InputAccessibility out = *this;
    out.placeholder = value;
    return out;
}

InputAccessibility InputAccessibility::WithAccessibilityId(Str value) const {
    InputAccessibility out = *this;
    out.accessibilityId = value;
    return out;
}

InputAccessibility InputAccessibility::WithExpanded(bool value) const {
    InputAccessibility out = *this;
    out.hasExpanded = true;
    out.expanded = value;
    return out;
}

InputAccessibility InputAccessibility::WithValueExposed(bool exposed) const {
    InputAccessibility out = *this;
    out.valueExposed = exposed;
    return out;
}

void InputSetAccessibility(InputState* state, const InputAccessibility& value) {
    if (!state) {
        return;
    }
    state->accessibilitySet = true;
    state->accessibilityHasRole = value.hasRole;
    state->accessibilityRole = value.role;
    state->accessibilityLabel = value.label;
    state->accessibilityPlaceholder = value.placeholder;
    state->accessibilityAuthorId = value.accessibilityId;
    state->accessibilityHasExpanded = value.hasExpanded;
    state->accessibilityExpanded = value.expanded;
    state->accessibilityValueExposed = value.valueExposed;
}

void InputAccessibilityFocus(InputState* state, Window* win) {
    if (!state || state->disabled || !win) {
        return;
    }
    FocusHandleFocus(win, state->focus);
}

bool InputExposesFullAccessibilityText(const InputState* state) {
    return state && (InputIsSingleLine(state) ||
                     len(state->text) <= kFullAccessibilityTextLimit);
}

// Hidden buffer bytes and the visible offset where that span starts.
struct InputA11yHidden {
    int start = 0;
    int end = 0;
    int visible = 0;
};

// The first and last lines of a fold stay visible.
static void InputA11yHiddenBytes(const InputState* state, const FoldRange& fold,
                                 int* start, int* end) {
    int first = fold.startLine + 1;
    *start = InputLineStartOffset(state, first);
    *end = InputLineStartOffset(state, fold.endLine);
}

static void InputA11yCollectHidden(const InputState* state,
                                   Vec<InputA11yHidden>* hidden) {
    if (!state || !hidden) {
        return;
    }
    int skipped = 0;
    for (const FoldRange& fold : state->folds.folded) {
        int start = 0;
        int end = 0;
        InputA11yHiddenBytes(state, fold, &start, &end);
        if (start >= end) {
            continue;
        }
        // Merge touching spans so a hidden caret goes back to a visible header.
        if (len(*hidden) > 0 && start <= (*hidden)[len(*hidden) - 1].end) {
            InputA11yHidden& last = (*hidden)[len(*hidden) - 1];
            if (end > last.end) {
                skipped += end - last.end;
                last.end = end;
            }
        } else {
            InputA11yHidden span;
            span.start = start;
            span.end = end;
            span.visible = start - skipped;
            VecAppend(*hidden, span);
            skipped += end - start;
        }
    }
}

static int InputA11yPartitionStart(const Vec<InputA11yHidden>& hidden,
                                   int offset) {
    int lo = 0;
    int hi = len(hidden);
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (hidden[mid].start <= offset) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

static int InputA11yPartitionVisible(const Vec<InputA11yHidden>& hidden,
                                     int offset) {
    int lo = 0;
    int hi = len(hidden);
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (hidden[mid].visible <= offset) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

bool InputAccessibilityHidesBytes(const InputState* state) {
    if (!state) {
        return false;
    }
    for (const FoldRange& fold : state->folds.folded) {
        int start = 0;
        int end = 0;
        InputA11yHiddenBytes(state, fold, &start, &end);
        if (start < end) {
            return true;
        }
    }
    return false;
}

int InputAccessibilityVisibleOffset(const InputState* state, int offset) {
    Vec<InputA11yHidden> hidden;
    InputA11yCollectHidden(state, &hidden);
    int ix = InputA11yPartitionStart(hidden, offset);
    if (ix == 0) {
        return offset;
    }
    const InputA11yHidden& last = hidden[ix - 1];
    if (offset < last.end) {
        Str text = InputValue(state);
        int header = TextPreviousGraphemeBoundary(text, last.start);
        return last.visible - (last.start - header);
    }
    return last.visible + (offset - last.end);
}

int InputAccessibilityBufferOffset(const InputState* state, int offset) {
    Vec<InputA11yHidden> hidden;
    InputA11yCollectHidden(state, &hidden);
    int ix = InputA11yPartitionVisible(hidden, offset);
    if (ix == 0) {
        return offset;
    }
    const InputA11yHidden& last = hidden[ix - 1];
    return last.end + (offset - last.visible);
}

Str InputAccessibilityVisibleSlice(Arena* a, const InputState* state, int start,
                                   int end) {
    if (!state || end < start) {
        return {};
    }
    Str text = InputValue(state);
    Vec<InputA11yHidden> hidden;
    InputA11yCollectHidden(state, &hidden);
    if (len(hidden) == 0) {
        if (start < 0) {
            start = 0;
        }
        if (end > len(text)) {
            end = len(text);
        }
        if (end <= start || !text.s) {
            return {};
        }
        return Str(text.s + start, end - start);
    }
    int at = InputAccessibilityBufferOffset(state, start);
    StrBuilder out(a);
    int ix = InputA11yPartitionVisible(hidden, start);
    for (int i = ix; i < len(hidden); i++) {
        const InputA11yHidden& span = hidden[i];
        if (span.visible >= end) {
            break;
        }
        if (span.start > at && text.s) {
            out.Append(Str(text.s + at, span.start - at));
        }
        at = span.end;
    }
    int stop = at + (end - start - len(out));
    if (stop > at && text.s) {
        if (stop > len(text)) {
            stop = len(text);
        }
        out.Append(Str(text.s + at, stop - at));
    }
    return out.TakeStr();
}

uint64_t InputAccessibilityFoldKey(const InputState* state) {
    uint64_t key = 0;
    if (!state) {
        return key;
    }
    for (const FoldRange& fold : state->folds.folded) {
        key = Fnv1a64(key, &fold.startLine, sizeof(fold.startLine));
        key = Fnv1a64(key, &fold.endLine, sizeof(fold.endLine));
    }
    return key;
}

bool InputAllowsAccessibilitySetValue(const InputState* state) {
    return state && InputIsEditable(state) &&
           InputExposesFullAccessibilityText(state) &&
           !InputAccessibilityHidesBytes(state);
}

bool InputAccessibilitySetValue(InputState* state, App* app, Window* win,
                                const Str* value) {
    // A fold may have closed or the field changed since the action was queued.
    if (!state || !value || !InputAllowsAccessibilitySetValue(state)) {
        return false;
    }
    InputReplaceAll(state, app, win, *value);
    return true;
}

static int AccessibilityGraphemeOffset(Str text, int offset) {
    int previous = TextPreviousGraphemeBoundary(text, offset);
    if (TextNextGraphemeBoundary(text, previous) == offset) {
        return offset;
    }
    return previous;
}

bool InputAccessibilitySetTextSelection(InputState* state, App* app,
                                        Window* win, int givenStart,
                                        int givenEnd, uint64_t givenRevision,
                                        uint64_t givenFoldKey, int anchor,
                                        int focus) {
    if (!state || !app || !win) {
        return false;
    }
    // The positions mean nothing in a text that changed after its runs were
    // given, and a composition has a caret of its own.
    if (state->docVersion != givenRevision || state->masked ||
        InputIsComposing(state) ||
        InputAccessibilityFoldKey(state) != givenFoldKey) {
        return false;
    }
    Str text = InputValue(state);
    int visibleLen = InputAccessibilityVisibleOffset(state, len(text));
    if (givenStart < 0 || givenEnd < givenStart || givenEnd > visibleLen ||
        anchor < givenStart || anchor > givenEnd || focus < givenStart ||
        focus > givenEnd) {
        return false;
    }
    anchor = InputAccessibilityBufferOffset(state, anchor);
    focus = InputAccessibilityBufferOffset(state, focus);
    // An excerpt can start or end inside a character.
    anchor = AccessibilityGraphemeOffset(text, anchor);
    focus = AccessibilityGraphemeOffset(text, focus);
    int start = std::min(anchor, focus);
    int end = std::max(anchor, focus);
    InputSetSelectedRangeWithDirection(state, app, win, start, end,
                                       focus < anchor);
    InputScrollToCursor(state, InputMoveDir::None);
    return true;
}

// The editor element is the one focus handle. Role, name, placeholder and
// value live here, not on the frame around it.
static void ApplyEditorAccessibility(El* el, const InputState* state,
                                     bool masked, Str value, Arena* a) {
    if (!el || !state || !state->accessibilitySet) {
        return;
    }
    el->Id(StrL("input-state"));
    if (state->accessibilityHasRole) {
        el->Role(state->accessibilityRole);
    }
    if (state->accessibilityLabel.s) {
        el->AriaLabel(state->accessibilityLabel);
    }
    if (state->accessibilityPlaceholder.s) {
        el->AriaPlaceholder(state->accessibilityPlaceholder);
    }
    if (state->accessibilityAuthorId.s) {
        el->AccessibilityId(state->accessibilityAuthorId);
    }
    if (state->accessibilityHasExpanded) {
        el->AriaExpanded(state->accessibilityExpanded);
    }
    // Without a role there is no node to hold the text. A combo box takes
    // the node later and fills the value then.
    if (state->accessibilityHasRole && state->accessibilityValueExposed &&
        !masked) {
        if (InputAccessibilityHidesBytes(state)) {
            int visible =
                InputAccessibilityVisibleOffset(state, len(InputValue(state)));
            value = InputAccessibilityVisibleSlice(a, state, 0, visible);
        }
        el->AriaValue(value.s ? value : StrL(""));
    }
    if (state->disabled) {
        el->AriaDisabled(true);
    }
}

El* InputBase::New(Ctx* cx, Str id, bool interactive, AccessibilityRole role) {
    Arena* a = cx->a;
    El* frame = (interactive ? Div(a)->PathId(id) : Div(a)->Id(id))
                    ->Role(role)
                    ->AriaDisabled(!interactive);
    frame->revealFrame = true;
    return frame;
}

El* InputBase::New(Ctx* cx, Str id, const InputPresentation& presentation,
                   const InputStyles& styles) {
    El* element = New(cx, id, presentation.IsEditable());
    element->TrackFocus(presentation.focus)->TabStop(!presentation.disabled);
    styles.Apply(&element->style,
                 FocusHandleIsFocused(cx->win, presentation.focus),
                 presentation.disabled);
    return element;
}

El* InputBase::WithSemanticOwner(Ctx* cx, Str id, bool interactive,
                                 const InputState* editor, RoleOverride role) {
    AccessibilityRole resolved = AccessibilityRole::None;
    role.Resolve(
        editor ? AccessibilityRole::None : AccessibilityRole::TextInput,
        &resolved);
    return New(cx, id, interactive, resolved);
}

// The washes one row carries: the search matches that fall inside it, and the
// colours a document colour provider found there — element.rs paints both as
// a quad behind the glyphs, the match from `layout_search_matches` and the
// colour from `layout_document_colors`. Both sets are in document order, so a
// walk over the rows carries on where the last one left off — `*at` is where
// that is for the matches, and the colours are walked from the front, there
// being a handful of them on a screen.
// Source byte to the byte in a tab-expanded display line. No map is identity.
static int MapTabOff(const int* map, int n, int src) {
    if (!map) {
        return src;
    }
    if (src < 0) {
        return 0;
    }
    if (src > n) {
        src = n;
    }
    return map[src];
}

// One wash over [lo, hi) of a row `len` bytes long, clipped to the row and
// mapped through the tab expansion; nothing when the clip leaves it empty.
static void AppendRowWash(TextSpan* w, int* n, int lo, int hi, int len,
                          const int* tabMap, Rgba bg) {
    if (lo < 0) {
        lo = 0;
    }
    if (hi > len) {
        hi = len;
    }
    if (hi <= lo) {
        return;
    }
    w[*n].lo = MapTabOff(tabMap, len, lo);
    w[*n].hi = MapTabOff(tabMap, len, hi);
    w[*n].bg = bg;
    (*n)++;
}

static El* RowMatchWashes(Arena* a, El* el, const InputEditorStyle& style,
                          const InputState* state, int start, int len, int* at,
                          const int* tabMap) {
    int nColors = 0;
    if (state) {
        for (int i = 0; i < state->documentColors.len; i++) {
            const DocumentColor& dc = state->documentColors[i];
            if (dc.range.end > start && dc.range.start < start + len) {
                nColors++;
            }
        }
    }
    if (style.nMatches <= 0 && nColors == 0) {
        return el;
    }
    int first = 0, count = 0;
    if (style.nMatches > 0) {
        while (*at < style.nMatches && style.matches[*at].end <= start) {
            (*at)++;
        }
        first = *at;
        while (first + count < style.nMatches && style.matches[first + count]
                                                         .start < start + len) {
            count++;
        }
        if (count <= 0) {
            return el;
        }
    }
    auto* w = (TextSpan*)Alloc(a, (int)sizeof(TextSpan) * (count + nColors));
    if (!w) {
        return el;
    }
    int n = 0;
    for (int k = 0; k < count; k++) {
        int ix = first + k;
        AppendRowWash(
            w, &n, style.matches[ix].start - start,
            style.matches[ix].end - start, len, tabMap,
            ix == style.currentMatch ? style.currentMatchBg : style.matchBg);
    }
    for (int i = 0; nColors > 0 && i < state->documentColors.len; i++) {
        const DocumentColor& dc = state->documentColors[i];
        AppendRowWash(w, &n, dc.range.start - start, dc.range.end - start, len,
                      tabMap, dc.color);
    }
    return n > 0 ? el->Washes(w, n) : el;
}

// Input::LINE_HEIGHT is 1.25rem — 20 px at the 16 px root, whatever the text
// size is, rather than the phi box every other line of text gets. A field
// that is built takes it from InputLineH at its window's rem size; this is
// what stands in for it before the first frame has said.
static const float kInputLineH = 20.f;

static float InputLineH(const Ctx* cx) {
    return Rems(cx, 1.25f);
}

// El::LineHeight is a multiple of the font, and layout scales the font by the
// window's rem over 16; FontPx takes a line height in DIPs back to that scale.
static float InputLineMult(const Ctx* cx, float lineH, float font) {
    return FontPx(cx, lineH) / font;
}
// element.rs RIGHT_MARGIN: what the text keeps clear on its right, which a
// soft-wrapping editor wraps short of and an inline token is measured within.
static const float kEditorRightMargin = 10.f;
// element.rs MAX_HIGHLIGHT_LINE_LENGTH, shared by wrapping and paint.
static constexpr int kMaxInputHighlightLineLen = 10000;

static double DisplayLineH(const InputState* s, int row, float lineH);
static double DisplayRowDocY(const InputState* s, int row, float lineH);
static double InputOffsetDisplayY(const InputState* s, int offset, float lineH);

static double EditorYWithoutCompletion(const InputState* s, double y,
                                       float lineH) {
    const InlineCompletion& preview = s->inlineCompletion;
    double start = (double)preview.layoutBoundary * lineH;
    return y - std::max(
                   0., std::min(y - start, (double)preview.layoutRows * lineH));
}
static double InputClampVerticalScrollOffsetF64(double scroll,
                                                double scrollHeight,
                                                float viewportH);
static double InputRevealRowF64(double scrollY, double rowTop, float lineH,
                                float viewH, float edge);
static float InputLayoutCursorEdge(const InputState* s, float lineH,
                                   float viewH);
static bool InputRangeIsWholeText(const InputState* s);
static bool InputApplyScrollOffset(InputState* s, App* app, Window* win,
                                   float wantX, double wantY);

// ─── soft wrap (display_map/text_wrapper.rs) ──────────────────────────────
//
// TextWrapper over the live document. Rust keeps a SumTree of LineItems and
// re-wraps the lines an edit touched. A width change reuses every line whose
// WidthRange still contains the new width, and the shaped widths of the
// slices it did measure. A font, tab size or indent change drops both.

// An indexed AVL sum tree: untouched lines keep their row storage after a
// splice.
struct InputWrapNode {
    InputWrapLine line;
    InputWrapNode* left = nullptr;
    InputWrapNode* right = nullptr;
    int height = 1;
    int lines = 1;
    int rows = 1;
    // Intersection of this line and both subtrees. A width inside it leaves
    // every stored break alone.
    WidthRange valid = {};
    // Lowest generation of this line and both subtrees, to find the lines
    // still waiting to be wrapped.
    uint32_t minGeneration = 0;
};
static int WrapHeight(InputWrapNode* n) {
    return n ? n->height : 0;
}
static int WrapLines(InputWrapNode* n) {
    return n ? n->lines : 0;
}
static int WrapRows(InputWrapNode* n) {
    return n ? n->rows : 0;
}
static void WrapSummarize(InputWrapNode* n) {
    n->height = 1 + std::max(WrapHeight(n->left), WrapHeight(n->right));
    n->lines = 1 + WrapLines(n->left) + WrapLines(n->right);
    n->rows = n->line.nRows + WrapRows(n->left) + WrapRows(n->right);
    n->valid = n->line.validWidths;
    n->minGeneration = n->line.generation;
    if (n->left) {
        n->valid.Intersect(n->left->valid);
        n->minGeneration = std::min(n->minGeneration, n->left->minGeneration);
    }
    if (n->right) {
        n->valid.Intersect(n->right->valid);
        n->minGeneration = std::min(n->minGeneration, n->right->minGeneration);
    }
}
static InputWrapNode* WrapRotateLeft(InputWrapNode* n) {
    auto* r = n->right;
    n->right = r->left;
    r->left = n;
    WrapSummarize(n);
    WrapSummarize(r);
    return r;
}
static InputWrapNode* WrapRotateRight(InputWrapNode* n) {
    auto* l = n->left;
    n->left = l->right;
    l->right = n;
    WrapSummarize(n);
    WrapSummarize(l);
    return l;
}
static InputWrapNode* WrapBalance(InputWrapNode* n) {
    WrapSummarize(n);
    if (WrapHeight(n->left) > WrapHeight(n->right) + 1) {
        if (WrapHeight(n->left->right) > WrapHeight(n->left->left))
            n->left = WrapRotateLeft(n->left);
        return WrapRotateRight(n);
    }
    if (WrapHeight(n->right) > WrapHeight(n->left) + 1) {
        if (WrapHeight(n->right->left) > WrapHeight(n->right->right))
            n->right = WrapRotateRight(n->right);
        return WrapRotateLeft(n);
    }
    return n;
}
static InputWrapNode* WrapInsert(InputWrapNode* n, int at,
                                 InputWrapNode* item) {
    // A new leaf is returned as-is. Its summary has to exist before a parent
    // intersects it, or a width the leaf rejected still looks reusable.
    if (!n) {
        WrapSummarize(item);
        return item;
    }
    int before = WrapLines(n->left);
    if (at <= before)
        n->left = WrapInsert(n->left, at, item);
    else
        n->right = WrapInsert(n->right, at - before - 1, item);
    return WrapBalance(n);
}
static InputWrapNode* WrapRemove(InputWrapNode* n, int at) {
    int before = WrapLines(n->left);
    if (at < before)
        n->left = WrapRemove(n->left, at);
    else if (at > before)
        n->right = WrapRemove(n->right, at - before - 1);
    else {
        if (!n->left || !n->right) {
            auto* child = n->left ? n->left : n->right;
            Free(nullptr, n->line.starts);
            delete n;
            return child;
        }
        auto* next = n->right;
        while (next->left) next = next->left;
        InputWrapLine old = n->line;
        n->line = next->line;
        next->line = old;
        n->right = WrapRemove(n->right, 0);
    }
    return WrapBalance(n);
}
static void WrapClear(InputWrapNode* n) {
    if (!n) return;
    WrapClear(n->left);
    WrapClear(n->right);
    Free(nullptr, n->line.starts);
    delete n;
}
InputWrapTree::~InputWrapTree() {
    Clear();
}
void InputWrapTree::Clear() {
    WrapClear(root);
    root = nullptr;
}
int InputWrapTree::LineCount() const {
    return WrapLines(root);
}
int InputWrapTree::RowCount() const {
    return WrapRows(root);
}
int InputWrapTree::Height() const {
    return WrapHeight(root);
}
const InputWrapLine* InputWrapTree::Line(int index) const {
    if (index < 0 || index >= LineCount()) return nullptr;
    auto* n = root;
    while (n) {
        int before = WrapLines(n->left);
        if (index < before)
            n = n->left;
        else if (index == before)
            return &n->line;
        else {
            index -= before + 1;
            n = n->right;
        }
    }
    return nullptr;
}
int InputWrapTree::RowsAbove(int index) const {
    int rows = 0;
    auto* n = root;
    while (n && index > 0) {
        int before = WrapLines(n->left);
        if (index <= before)
            n = n->left;
        else {
            rows += WrapRows(n->left) + n->line.nRows;
            index -= before + 1;
            n = n->right;
        }
    }
    return rows;
}
int InputWrapTree::LineAtRow(int row) const {
    row = std::max(0, std::min(row, RowCount() - 1));
    int index = 0;
    auto* n = root;
    while (n) {
        int before = WrapRows(n->left);
        if (row < before)
            n = n->left;
        else if (row < before + n->line.nRows)
            return index + WrapLines(n->left);
        else {
            row -= before + n->line.nRows;
            index += WrapLines(n->left) + 1;
            n = n->right;
        }
    }
    return index;
}
bool InputWrapTree::ContainsWidth(float width) const {
    return !root || root->valid.Contains(width);
}
void InputWrapTree::Insert(int index, const int* starts, int nRows,
                           float indent, WidthRange valid,
                           uint32_t generation) {
    auto* n = new InputWrapNode();
    n->line.starts = (int*)Alloc(nullptr, sizeof(int) * nRows);
    memcpy(n->line.starts, starts, sizeof(int) * nRows);
    n->line.nRows = nRows;
    n->line.indent = indent;
    n->line.validWidths = valid;
    n->line.generation = generation;
    n->rows = nRows;
    root = WrapInsert(root, std::max(0, std::min(index, LineCount())), n);
}
void InputWrapTree::Remove(int index, int count) {
    if (index < 0 || index >= LineCount()) return;
    count = std::min(count, LineCount() - index);
    while (count-- > 0) root = WrapRemove(root, index);
}

InputInlayHints::~InputInlayHints() {
    if (labels) ArenaDelete(labels);
}

struct InlayRange {
    const InputInlay* items = nullptr;
    int count = 0;
};

static int InlayLowerBound(const InputInlay* items, int count, int offset,
                           bool includeEnd = false) {
    int lo = 0;
    int hi = count;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (items[mid].offset < offset ||
            (includeEnd && items[mid].offset == offset)) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

static InlayRange InlaysIn(const InputState* s, int start, int end,
                           bool includeEnd) {
    if (!s->inlayHints || s->kind != InputKind::Editor ||
        len(s->inlayHints->items) == 0) {
        return {};
    }
    const Vec<InputInlay>& items = s->inlayHints->items;
    int first = InlayLowerBound(items.els, len(items), start);
    int count =
        InlayLowerBound(items.els + first, len(items) - first, end, includeEnd);
    return {items.els + first, count};
}

static void OrderInlays(Vec<InputInlay>& items) {
    if (len(items) < 2) return;
    // Keep source order within each side of the caret at a shared offset.
    qsort(items.els, (size_t)len(items), sizeof(InputInlay),
          [](const void* a, const void* b) {
              const auto& left = *(const InputInlay*)a;
              const auto& right = *(const InputInlay*)b;
              if (left.offset != right.offset)
                  return left.offset < right.offset ? -1 : 1;
              if (left.caretBefore != right.caretBefore)
                  return left.caretBefore ? 1 : -1;
              return left.order - right.order;
          });
}

static void ScheduleInlays(InputInlayHints* hints) {
    if (!hints || !hints->provider) return;
    hints->pending = true;
    hints->dueAt = TimeNow() + 0.1;
}

static void AdjustInlays(InputInlayHints* hints, int start, int end,
                         int newLength) {
    if (!hints) return;
    int n = 0;
    for (InputInlay item : hints->items) {
        if (start < item.offset && item.offset < end) continue;
        if (item.offset >= end && (item.offset > start || item.caretBefore)) {
            item.offset += newLength - (end - start);
        }
        item.order = n;
        hints->items[n++] = item;
    }
    hints->items.len = n;
    if (end > start) OrderInlays(hints->items);
    ScheduleInlays(hints);
}

struct WrapMonoFont;

struct WrapMeasure {
    InputWrapMap* map = nullptr;
    PaintCtx* ctx = nullptr;
    MeasuredWrapScratch scratch;
    Vec<double> prefix;
    Vec<int> tabs;
    Vec<int> rows;
    Vec<WrapBoundary> boundaries;
    WrapMonoFont* mono = nullptr;
    bool checkedMono = false;
    Str numericPrefix;
    float numericPrefixWidth = 0;
    int numericDigits = 0;
    // Test seams: a synthetic shaper instead of PaintCtx.
    float (*shapedFn)(void* user, Str text) = nullptr;
    int (*startsFn)(void* user, Str text, float* starts, int cap) = nullptr;
    void* shapedUser = nullptr;
    int uncertainTabs = 0;
};

// Shape these bytes in the wrap-map font, including trailing spaces.
static bool WrapAdvance(const WrapMeasure* wm, Str bytes, float* out) {
    const InputWrapMap* m = wm->map;
    return wm->ctx &&
           TextMeasureAdvance(wm->ctx, TextNoLineBreaks(GetTempArena(), bytes),
                              m->fontSize, m->fontWord, out);
}

// The slot holding `c`, or the empty one where it belongs. Null with no table.
static WrapCharWidthSlot* WrapOtherWidthFind(InputWrapMap* m, uint32_t c) {
    int cap = len(m->otherWidths);
    if (cap == 0) {
        return nullptr;
    }
    for (uint32_t at = c * 2654435761u;; at++) {
        WrapCharWidthSlot* slot =
            &m->otherWidths[(int)(at & (uint32_t)(cap - 1))];
        if (slot->c == c || slot->c == 0) {
            return slot;
        }
    }
}

// Past half full the table doubles, so every distinct character is shaped once.
static void WrapOtherWidthAdd(InputWrapMap* m, uint32_t c, float width) {
    int cap = len(m->otherWidths);
    if ((m->nOtherWidths + 1) * 2 > cap) {
        Vec<WrapCharWidthSlot> old;
        for (const WrapCharWidthSlot& slot : m->otherWidths) {
            VecAppend(old, slot);
        }
        VecClear(m->otherWidths);
        VecResize(m->otherWidths, cap > 0 ? cap * 2 : 256);
        for (const WrapCharWidthSlot& slot : old) {
            if (slot.c != 0) {
                *WrapOtherWidthFind(m, slot.c) = slot;
            }
        }
    }
    *WrapOtherWidthFind(m, c) = {c, width};
    m->nOtherWidths++;
}

// LineWrapper::width_for_char.
static float WrapCharWidthOf(void* user, uint32_t c) {
    WrapMeasure* wm = (WrapMeasure*)user;
    InputWrapMap* m = wm->map;
    if (m->charFont != m->fontSize || m->charWord != m->fontWord) {
        m->charFont = m->fontSize;
        m->charWord = m->fontWord;
        for (float& w : m->asciiWidths) {
            w = -1;
        }
        VecClear(m->otherWidths);
        m->nOtherWidths = 0;
    }
    if (c < 128) {
        if (m->asciiWidths[c] >= 0) {
            return m->asciiWidths[c];
        }
    } else if (const WrapCharWidthSlot* found = WrapOtherWidthFind(m, c);
               found && found->c == c) {
        return found->width;
    }
    char buf[4];
    int n = Utf8Encode(buf, c);
    float w = 0;
    if (!WrapAdvance(wm, Str(buf, n), &w)) {
        if (wm->shapedFn) {
            w = wm->shapedFn(wm->shapedUser, Str(buf, n));
        } else {
            // Nothing to shape against: an estimate, not kept, so the next
            // measure with a context replaces it.
            return m->fontSize * 0.6f;
        }
    }
    if (c < 128) {
        m->asciiWidths[c] = w;
    } else {
        WrapOtherWidthAdd(m, c, w);
    }
    return w;
}

// One line's fragments for the wrapper: the text between its inline tokens,
// and each token as an element of its measured width.
struct WrapLineUser {
    WrapMeasure* measure = nullptr;
    float width = 0;
    WrappingIndent wrappingIndent = WrappingIndent::None;
    int lineStart = 0;
    const InlineTokenSpan* spans = nullptr;
    const float* widths = nullptr;
    int nSpans = 0;
    InlayRange inlays;
    TextFontRanges fonts;
    // Intersected by every slice this line wraps. Inline chips force Empty.
    WidthRange* valid = nullptr;
};

static float WrapTokenWidth(WrapLineUser* u, int i) {
    if (u->widths) {
        return u->widths[i];
    }
    // Not measured: the label's own width, which is what a chip with no
    // renderer draws.
    Str label = u->spans[i].token.label;
    if (len(label) == 0) {
        label = u->spans[i].token.text;
    }
    float w = 0;
    for (int at = 0; at < len(label);) {
        uint32_t c = 0;
        int n = Utf8At(label, at, &c);
        w += WrapCharWidthOf(u->measure, c);
        at += n > 0 ? n : 1;
    }
    return w > 1 ? w : 1;
}

// The shaped width of `text` on its own: what the row it would make paints
// as. With nothing to shape against it is the sum of the characters'
// estimates, as the wrapper's widths are.
static float WrapMeasureSlice(void* user, Str text) {
    WrapMeasure* wm = (WrapMeasure*)user;
    float w = 0;
    if (WrapAdvance(wm, text, &w)) {
        return w;
    }
    for (int at = 0; at < len(text);) {
        uint32_t c = 0;
        int n = Utf8At(text, at, &c);
        w += WrapCharWidthOf(wm, c);
        at += n > 0 ? n : 1;
    }
    return w;
}

// measurements.rs. FIFO of exact slice widths: 32,768 entries and 4 MiB of
// text. A slice longer than the byte budget is measured and not stored.
struct WidthCache {
    struct Slot {
        char* text = nullptr;
        int len = 0;
        float width = 0;
        uint32_t hash = 0;
        uint8_t state = 0; // 0 empty, 1 live, 2 tombstone
    };
    Slot* slots = nullptr;
    int cap = 0;
    int live = 0;
    int tombs = 0;
    int textBytes = 0;
    int* fifo = nullptr;
    int fifoHead = 0;
    int fifoLen = 0;
};

static const int kWidthCacheMaxEntries = 32768;
static const int kWidthCacheMaxBytes = 4 * 1024 * 1024;

static uint32_t WidthCacheHash(Str text) {
    uint32_t hash = Fnv1a32(kFnv1aBasis32, text.s, (size_t)len(text));
    return hash ? hash : 1u;
}

static void WidthCacheFree(WidthCache* cache) {
    if (!cache) {
        return;
    }
    for (int i = 0; i < cache->cap; i++) {
        Free(nullptr, cache->slots[i].text);
    }
    Free(nullptr, cache->slots);
    Free(nullptr, cache->fifo);
    delete cache;
}

static void WidthCacheDrop(InputWrapMap* map) {
    if (!map) {
        return;
    }
    WidthCacheFree(map->widths);
    map->widths = nullptr;
}

static void WrapChecksDrop(InputWrapMap* map);

static int WidthCacheLookup(WidthCache* cache, Str text, uint32_t hash,
                            int* tomb) {
    int mask = cache->cap - 1;
    int at = (int)(hash & (uint32_t)mask);
    *tomb = -1;
    for (int n = 0; n < cache->cap; n++) {
        WidthCache::Slot& slot = cache->slots[at];
        if (slot.state == 0) {
            return at;
        }
        if (slot.state == 2) {
            if (*tomb < 0) {
                *tomb = at;
            }
        } else if (slot.hash == hash && slot.len == len(text) &&
                   memcmp(slot.text, text.s, (size_t)len(text)) == 0) {
            return at;
        }
        at = (at + 1) & mask;
    }
    return *tomb >= 0 ? *tomb : 0;
}

static bool WidthCacheGet(WidthCache* cache, Str text, float* out) {
    if (!cache || cache->cap == 0 || len(text) <= 0) {
        return false;
    }
    int tomb = -1;
    int at = WidthCacheLookup(cache, text, WidthCacheHash(text), &tomb);
    if (cache->slots[at].state != 1) {
        return false;
    }
    *out = cache->slots[at].width;
    return true;
}

static void WidthCacheEvictOne(WidthCache* cache) {
    if (cache->fifoLen <= 0) {
        return;
    }
    int at = cache->fifo[cache->fifoHead];
    cache->fifoHead++;
    if (cache->fifoHead == kWidthCacheMaxEntries) {
        cache->fifoHead = 0;
    }
    cache->fifoLen--;
    WidthCache::Slot& slot = cache->slots[at];
    if (slot.state == 1) {
        cache->textBytes -= slot.len;
        cache->live--;
        Free(nullptr, slot.text);
        slot.text = nullptr;
        slot.len = 0;
        slot.state = 2;
        cache->tombs++;
    }
}

static void WidthCachePut(InputWrapMap* map, Str text, float width) {
    if (!map || len(text) <= 0 || len(text) > kWidthCacheMaxBytes) {
        return;
    }
    if (!map->widths) {
        map->widths = new WidthCache();
    }
    WidthCache* cache = map->widths;
    uint32_t hash = WidthCacheHash(text);
    if (cache->cap > 0) {
        int tomb = -1;
        int at = WidthCacheLookup(cache, text, hash, &tomb);
        if (cache->slots[at].state == 1 && cache->slots[at].hash == hash &&
            cache->slots[at].len == len(text) &&
            memcmp(cache->slots[at].text, text.s, (size_t)len(text)) == 0) {
            cache->slots[at].width = width;
            return;
        }
    }
    if (cache->cap == 0) {
        cache->cap = kWidthCacheMaxEntries * 2;
        cache->slots = (WidthCache::Slot*)Alloc(
            nullptr, cache->cap * (int)sizeof(WidthCache::Slot));
        // Slot has a default member initializer, so g++ rejects memset.
        if (cache->slots) {
            for (int i = 0; i < cache->cap; i++) {
                cache->slots[i] = {};
            }
        }
        cache->fifo =
            (int*)Alloc(nullptr, kWidthCacheMaxEntries * (int)sizeof(int));
    }
    while (cache->live >= kWidthCacheMaxEntries ||
           cache->textBytes + len(text) > kWidthCacheMaxBytes) {
        if (cache->fifoLen <= 0) {
            break;
        }
        WidthCacheEvictOne(cache);
    }
    int tomb = -1;
    int at = WidthCacheLookup(cache, text, hash, &tomb);
    if (cache->slots[at].state == 0 && tomb >= 0) {
        at = tomb;
    }
    WidthCache::Slot& slot = cache->slots[at];
    if (slot.state == 2) {
        cache->tombs--;
    }
    char* copy = (char*)Alloc(nullptr, len(text));
    memcpy(copy, text.s, (size_t)len(text));
    slot.text = copy;
    slot.len = len(text);
    slot.width = width;
    slot.hash = hash;
    slot.state = 1;
    cache->live++;
    cache->textBytes += len(text);
    int tail = cache->fifoHead + cache->fifoLen;
    if (tail >= kWidthCacheMaxEntries) {
        tail -= kWidthCacheMaxEntries;
    }
    cache->fifo[tail] = at;
    cache->fifoLen++;
}

// The shaped width of `text` on its own: what the row it would make paints
// as. Tabs are widened to the editor's stops, and each candidate is measured
// from its own start, so a soft-wrapped row begins its stops over.
static float WrapShapedWidth(void* user, Str text) {
    WrapMeasure* wm = (WrapMeasure*)user;
    if (len(text) <= 0) {
        return 0;
    }
    if (wm->shapedFn) {
        return wm->shapedFn(wm->shapedUser, text);
    }
    float cached = 0;
    if (wm->map && WidthCacheGet(wm->map->widths, text, &cached)) {
        return cached;
    }
    float stop = 0;
    if (wm->map && wm->map->tabSize > 0 && wm->map->spaceWidth > 0) {
        stop = wm->map->spaceWidth * (float)wm->map->tabSize;
    }
    bool tab = false;
    for (int i = 0; i < len(text); i++) {
        if (text.s[i] == '\t') {
            tab = true;
            break;
        }
    }
    float width = tab && stop > 0
                      ? TabExpandedWidth(text, stop, &WrapMeasureSlice, wm)
                      : WrapMeasureSlice(wm, text);
    if (wm->map) {
        WidthCachePut(wm->map, text, width);
    }
    return width;
}

// The sorted, disjoint font spans touching these source bytes.
static TextFontRanges WrapFontsIn(TextFontRanges fonts, int start, int end) {
    if (start >= end) return {};
    int lo = 0, hi = fonts.count;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (fonts.ranges[mid].hi <= start) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    int first = lo;
    while (lo < fonts.count && fonts.ranges[lo].lo < end) lo++;
    return first < lo ? TextFontRanges{fonts.ranges + first, lo - first}
                      : TextFontRanges{};
}

struct StyledWrapSlice {
    WrapMeasure* measure = nullptr;
    const char* textStart = nullptr;
    int docStart = 0;
    TextFontRanges fonts;
    Vec<TextFontRange> clipped;

    float Advance(Str text) {
        WrapMeasure* wm = measure;
        if (!wm->ctx || !wm->ctx->pa) {
            wm->map->fontSpansEstimated = true;
            return WrapMeasureSlice(wm, text);
        }
        int start = docStart + (int)(text.s - textStart);
        int end = start + len(text);
        VecClear(clipped);
        TextFontRanges touching = WrapFontsIn(fonts, start, end);
        for (int i = 0; i < touching.count; i++) {
            TextFontRange span = touching.ranges[i];
            span.lo = std::max(span.lo - start, 0);
            span.hi = std::min(span.hi, end) - start;
            VecAppend(clipped, span);
        }
        float width = 0;
        if (TextMeasureAdvance(wm->ctx, TextNoLineBreaks(GetTempArena(), text),
                               wm->map->fontSize, wm->map->fontWord, &width,
                               {clipped.els, len(clipped)})) {
            return width;
        }
        return WrapMeasureSlice(wm, text);
    }

    static float Advance(void* user, Str text) {
        return ((StyledWrapSlice*)user)->Advance(text);
    }

    static float Width(void* user, Str text) {
        auto* slice = (StyledWrapSlice*)user;
        const InputWrapMap* m = slice->measure->map;
        return TabExpandedWidth(text, m->spaceWidth * m->tabSize,
                                &StyledWrapSlice::Advance, slice);
    }
};

struct InlayWrapSlice {
    StyledWrapSlice styled;
    InlayRange inlays;
    int lineEnd = 0;

    static float Width(void* user, Str text) {
        auto* slice = (InlayWrapSlice*)user;
        int start =
            slice->styled.docStart + (int)(text.s - slice->styled.textStart);
        int end = start + len(text);
        int first =
            InlayLowerBound(slice->inlays.items, slice->inlays.count, start);
        float width = 0;
        int at = start;
        auto advance = [&](int until) {
            Str piece(text.s + at - start, until - at);
            return slice->styled.fonts.count > 0
                       ? StyledWrapSlice::Width(&slice->styled, piece)
                       : WrapShapedWidth(slice->styled.measure, piece);
        };
        for (int i = first; i < slice->inlays.count; i++) {
            const InputInlay& hint = slice->inlays.items[i];
            // A hint on a soft break begins the next row. One at the end of
            // the logical line stays with its last row.
            if (hint.offset > end ||
                (hint.offset == end && end < slice->lineEnd)) {
                break;
            }
            if (hint.offset > at) width += advance(hint.offset);
            width += hint.width;
            at = hint.offset;
        }
        if (at < end) width += advance(end);
        return width;
    }
};

// Printable ASCII in a tested monospace face can use shaped widths by
// character count. Keep them in the app so sibling editors share the checks.
static constexpr int kWrapMonoMax = 4096;
struct WrapMonoFont {
    float size = 0;
    float dpi = 0;
    uint16_t word = 0;
    bool usable = false;
    // Set when the widths are multiples of one character's advance instead of
    // what a run of zeros shaped to.
    double advance = 0;
    float widths[kWrapMonoMax + 1] = {};
};

// The width a run shaped on its own reports, or a negative one when it could
// not be shaped.
struct WrapMonoMeasure {
    float (*fn)(void* user, Str text) = nullptr;
    void* user = nullptr;
};

struct WrapMonoCache {
    Vec<WrapMonoFont*> fonts;
    ~WrapMonoCache() {
        for (WrapMonoFont* font : fonts) delete font;
    }
};

static float WrapMonoCount(const WrapMonoMeasure& measure, WrapMonoFont* font,
                           int count) {
    if (count == 0) return 0;
    if (font->advance > 0) return (float)((double)count * font->advance);
    float& entry = font->widths[count];
    if (entry == 0) {
        char zeros[kWrapMonoMax];
        memset(zeros, '0', count);
        float width = measure.fn(measure.user, Str(zeros, count));
        entry = width > 0 ? width : -1;
    }
    return entry;
}

static float WrapMonoAdvance(void* user, Str text) {
    float width;
    return WrapAdvance((const WrapMeasure*)user, text, &width) ? width : -1;
}

static float WrapMonoCount(WrapMeasure* wm, WrapMonoFont* font, int count) {
    return WrapMonoCount(WrapMonoMeasure{&WrapMonoAdvance, wm}, font, count);
}

// Positions in a long run and widths of standalone runs accumulate rounding
// differently, even when both use the same cell advance.
static constexpr float kF32Steps = 16.f;

// Rounding allowed for a width that a shaper summed in f32 over `chars`
// advances.
//
// Each addition rounds by up to half a step. A shaper that adds up the
// letters of a word and then the words gives two lines of the same length
// different widths: 0.07px at 1000 characters of JetBrains Mono and 2px at
// 4096 of Liberation Mono, both at 14px. Up to 32 characters this is the
// strict allowance. The kerning and ligature samples are at most 190
// characters long, where it is about 0.02px, still much less than one kerned
// pair.
static float AccumulatedSteps(int chars) {
    return std::max(kF32Steps, (float)chars / 2.f);
}

static bool WrapMonoWithin(float table, float shaped, float steps) {
    return fabsf(table - shaped) <=
           std::max(1.f, fabsf(table)) * steps * FLT_EPSILON;
}

bool InputWrapMonospaceWidthsAgree(float table, float shaped) {
    return WrapMonoWithin(table, shaped, kF32Steps);
}

static bool WrapMonoSample(const WrapMonoMeasure& wm, WrapMonoFont* font,
                           Str text) {
    float width = wm.fn(wm.user, text);
    return width > 0 &&
           WrapMonoWithin(
               WrapMonoCount(wm, font, len(text)), width,
               font->advance > 0 ? AccumulatedSteps(len(text)) : kF32Steps);
}

static bool WrapMonoMatches(const WrapMonoMeasure& wm, WrapMonoFont* font) {
    if (!WrapMonoSample(wm, font, StrL(" W"))) return false;
    constexpr int count = '~' - ' ' + 1;
    char sample[kWrapMonoMax];
    for (int i = 0; i < kWrapMonoMax; i++) sample[i] = (char)(' ' + i % count);
    for (int length : {16, 31, 64, 100, 255, 256, 1000, 1023, kWrapMonoMax}) {
        if (!WrapMonoSample(wm, font, Str(sample, length))) return false;
    }
    for (int first = ' '; first <= '~'; first++) {
        char one = (char)first;
        if (!WrapMonoSample(wm, font, Str(&one, 1))) return false;
        char pairs[count * 2];
        for (int i = 0; i < count; i++) {
            pairs[i * 2] = one;
            pairs[i * 2 + 1] = (char)(' ' + i);
        }
        if (!WrapMonoSample(wm, font, Str(pairs, sizeof(pairs)))) return false;
    }
    return WrapMonoSample(
               wm, font,
               StrL("-> => <- <= >= != == === !== <> :: ::: ... "
                    ".. // /* */ /// <!-- --> && || ++ -- ** |> <|")) &&
           WrapMonoSample(
               wm, font,
               StrL("fi fl ffi ffl www 0x 0o 0b 1x #{ ${ #[ ]# ;; "
                    "?? ?. .= := =: =~ !~ ~> <~ ~~ ## ### __ <<= >>="));
}

static bool DetectWrapMonospace(const WrapMonoMeasure& measure,
                                WrapMonoFont* font) {
    if (WrapMonoMatches(measure, font)) return true;
    // A shaper that adds the advances of a run in f32 drifts from the true
    // width as the run grows, and by another amount for other text of the
    // same length. Multiples of the advance do not drift, so they stay the
    // closest to all of them.
    font->advance = measure.fn(measure.user, StrL("0"));
    return font->advance > 0 && WrapMonoMatches(measure, font);
}

bool InputDetectMonospace(float (*measure)(void* user, Str text), void* user,
                          const int* counts, float* widths, int n) {
    WrapMonoMeasure m = {measure, user};
    auto* font = new WrapMonoFont;
    bool usable = DetectWrapMonospace(m, font);
    for (int i = 0; usable && i < n; i++) {
        widths[i] = WrapMonoCount(m, font, counts[i]);
    }
    delete font;
    return usable;
}

static WrapMonoFont* WrapMonospaceFont(WrapMeasure* wm) {
    if (wm->checkedMono) return wm->mono;
    wm->checkedMono = true;
    if (!wm->ctx || !wm->ctx->app) return nullptr;
    auto* cache = AppGlobalEnsure<WrapMonoCache>(wm->ctx->app);
    float size = wm->map->fontSize;
    float dpi = wm->ctx->dpi;
    uint16_t word = wm->map->fontWord;
    for (WrapMonoFont* f : cache->fonts) {
        if (f->size == size && f->word == word && f->dpi == dpi) {
            wm->mono = f->usable ? f : nullptr;
            return wm->mono;
        }
    }
    auto* font = new WrapMonoFont;
    font->size = size;
    font->dpi = dpi;
    font->word = word;
    font->usable =
        DetectWrapMonospace(WrapMonoMeasure{&WrapMonoAdvance, wm}, font);
    if (len(cache->fonts) >= 16) {
        delete cache->fonts[0];
        VecRemoveAt(cache->fonts, 0);
    }
    VecAppend(cache->fonts, font);
    wm->mono = font->usable ? font : nullptr;
    return wm->mono;
}

static bool WrapPrintableAscii(Str text) {
    for (int i = 0; i < len(text); i++) {
        if (text.s[i] < ' ' || text.s[i] > '~') return false;
    }
    return true;
}

static float WrapAsciiWidth(void* user, Str text) {
    auto* wm = (WrapMeasure*)user;
    if (len(text) <= kWrapMonoMax) {
        float width = WrapMonoCount(wm, wm->mono, len(text));
        if (width >= 0) return width;
    }
    return WrapShapedWidth(wm, text);
}

// The scalar ranges in char_widths.rs exclude contextual shaping and control
// characters. Emoji, combining text, and scripts with ligatures use shaping.
bool InputWrapAdditiveCharacter(uint32_t c) {
    return (c >= 0x20 && c <= 0x7e) || c == '\t' || (c >= 0xa1 && c <= 0xac) ||
           (c >= 0xae && c <= 0x17f) || (c >= 0x391 && c <= 0x3a1) ||
           (c >= 0x3a3 && c <= 0x3c9) || c == 0x401 ||
           (c >= 0x410 && c <= 0x44f) || c == 0x451 ||
           (c >= 0x2010 && c <= 0x2027) || (c >= 0x2030 && c <= 0x203a) ||
           // Arrows, key symbols and geometric/box-drawing characters,
           // excluding the default emoji presentation characters.
           (c >= 0x2190 && c <= 0x22ff) || (c >= 0x2300 && c <= 0x2319) ||
           (c >= 0x231c && c <= 0x23e8) || (c >= 0x23f4 && c <= 0x23f7) ||
           (c >= 0x23fb && c <= 0x23ff) || (c >= 0x2500 && c <= 0x25fc) ||
           c == 0x25ff || (c >= 0x3000 && c <= 0x3029) ||
           (c >= 0x3030 && c <= 0x303f) || (c >= 0x3041 && c <= 0x3096) ||
           (c >= 0x30a1 && c <= 0x30fa) || c == 0x30fc ||
           (c >= 0x3400 && c <= 0x4dbf) || (c >= 0x4e00 && c <= 0x9fff) ||
           (c >= 0xac00 && c <= 0xd7a3) || (c >= 0xff01 && c <= 0xff60) ||
           (c >= 0xffe0 && c <= 0xffe6);
}

static bool WrapWidthsAgree(double a, double b) {
    return fabs(a - b) <= std::max(0.01, fabs(b) * 1e-5);
}

// char_widths.rs: a long line is compared with the shaper in pieces, so an
// edit shapes only the pieces it changes and rounding stays inside the
// tolerance.
static constexpr int kWrapMaxCheckedTexts = 1 << 20;
static constexpr int kWrapMaxWholeLineBytes = 1024;
static constexpr int kWrapMaxPieceBytes = 384;
static constexpr int kWrapMinPieceBytes = 128;
static constexpr uint64_t kWrapPieceChars = 128;
static constexpr int kWrapTabCheckBytes = 16;
static constexpr float kWrapLineTolerance = 0.01f;
static constexpr float kWrapLineToleranceRatio = 1e-5f;

struct WrapTextCheckSlot {
    uint64_t key = 0;
    float difference = 0;
    uint8_t state = 0; // 0 empty, 1 passed, 2 failed
};

struct WrapTextChecks {
    Vec<WrapTextCheckSlot> slots;
    int live = 0;
};

static void WrapChecksDrop(InputWrapMap* map) {
    if (!map) {
        return;
    }
    delete map->wrapChecks;
    map->wrapChecks = nullptr;
    map->wrapTabsMatch = false;
    map->asciiTabsCheck = 0;
}

static uint64_t WrapTextCheckKey(Str text, bool wholeLine) {
    uint64_t hash = Fnv1a64(kFnv1aBasis64, text.s, (size_t)len(text));
    hash = Fnv1a64(hash, &wholeLine, 1);
    return hash ? hash : 1;
}

static WrapTextCheckSlot* WrapTextCheckFind(WrapTextChecks* checks,
                                            uint64_t key) {
    int cap = len(checks->slots);
    if (cap == 0) {
        return nullptr;
    }
    for (uint64_t at = key;; at++) {
        WrapTextCheckSlot* slot = &checks
                                       ->slots[(int)(at & (uint64_t)(cap - 1))];
        if (slot->state == 0 || slot->key == key) {
            return slot;
        }
    }
}

static void WrapTextCheckGrow(WrapTextChecks* checks) {
    int cap = len(checks->slots);
    Vec<WrapTextCheckSlot> old;
    for (const WrapTextCheckSlot& slot : checks->slots) {
        VecAppend(old, slot);
    }
    VecClear(checks->slots);
    int next = cap > 0 ? cap * 2 : 256;
    VecResize(checks->slots, next);
    memset(checks->slots.els, 0, sizeof(WrapTextCheckSlot) * (size_t)next);
    checks->live = 0;
    for (const WrapTextCheckSlot& slot : old) {
        if (slot.state) {
            *WrapTextCheckFind(checks, slot.key) = slot;
            checks->live++;
        }
    }
}

// Result for `key`: 0 unknown, 1 passed, 2 failed. `difference` is set on a
// pass.
static int WrapTextCheckResult(WrapTextChecks* checks, uint64_t key,
                               float* difference) {
    if (!checks) {
        return 0;
    }
    WrapTextCheckSlot* slot = WrapTextCheckFind(checks, key);
    if (!slot || slot->state == 0 || slot->key != key) {
        return 0;
    }
    if (difference) {
        *difference = slot->difference;
    }
    return slot->state;
}

static void WrapTextCheckRecord(InputWrapMap* map, uint64_t key, bool passed,
                                float difference) {
    if (!map) {
        return;
    }
    if (!map->wrapChecks) {
        map->wrapChecks = new WrapTextChecks;
    }
    WrapTextChecks* checks = map->wrapChecks;
    if (checks->live >= kWrapMaxCheckedTexts) {
        VecClear(checks->slots);
        checks->live = 0;
    }
    if ((checks->live + 1) * 2 > len(checks->slots)) {
        WrapTextCheckGrow(checks);
    }
    WrapTextCheckSlot* slot = WrapTextCheckFind(checks, key);
    if (slot->state == 0) {
        checks->live++;
    }
    slot->key = key;
    slot->difference = difference;
    slot->state = passed ? 1 : 2;
}

static bool WrapMatchingDifference(float summed, float actual,
                                   float* difference) {
    float d = fabsf(summed - actual);
    if (d <= std::max(kWrapLineTolerance, actual * kWrapLineToleranceRatio)) {
        if (difference) {
            *difference = d;
        }
        return true;
    }
    return false;
}

static int WrapFloorChar(Str text, int at) {
    if (at <= 0) {
        return 0;
    }
    if (at >= len(text)) {
        return len(text);
    }
    while (at > 0 && !Utf8IsCharBoundary(text, at)) {
        at--;
    }
    return at;
}

// End of the piece of `line` that starts at `start`.
static int WrapPieceEnd(Str line, int start) {
    int n = len(line);
    if (n <= kWrapMaxPieceBytes) {
        return n;
    }
    int rest = n - start;
    int skip = std::min(kWrapMinPieceBytes - 64, rest);
    while (skip > 0 && !Utf8IsCharBoundary(line, start + skip)) {
        skip--;
    }
    uint64_t hash = 0;
    for (int at = start + skip; at < n;) {
        uint32_t c = 0;
        int size = Utf8At(line, at, &c);
        if (size <= 0) {
            size = 1;
        }
        int end = at + size - start;
        if (end > kWrapMaxPieceBytes) {
            int cut = at;
            int tab = -1;
            for (int i = start; i < cut; i++) {
                if (line.s[i] == '\t') {
                    tab = i;
                }
            }
            if (tab >= start + kWrapMinPieceBytes) {
                return tab + 1;
            }
            return cut;
        }
        hash = (hash << 4) + (uint64_t)c * 0x9E3779B97F4A7C15ull;
        if (end >= kWrapMinPieceBytes && (hash >> (64 - 7)) == 0 &&
            kWrapPieceChars == 128) {
            int limit = std::min(n, start + kWrapMaxPieceBytes);
            for (int i = at + size - 1; i < limit; i++) {
                if (line.s[i] == '\t') {
                    return i + 1;
                }
            }
            return at + size;
        }
        at += size;
    }
    return n;
}

static int WrapPieceOverlap(Str line, int end) {
    if (end <= 0 || end >= len(line) || line.s[end - 1] == '\t') {
        return 0;
    }
    uint32_t c = 0;
    int size = Utf8At(line, end, &c);
    return size > 0 ? size : 1;
}

int InputWrapPieces(Str line, int* starts, int* ends, int cap) {
    int n = 0;
    int start = 0;
    while (start < len(line)) {
        int end = WrapPieceEnd(line, start);
        int pieceEnd = end + WrapPieceOverlap(line, end);
        if (n < cap) {
            if (starts) {
                starts[n] = start;
            }
            if (ends) {
                ends[n] = pieceEnd;
            }
        }
        n++;
        if (end <= start) {
            break;
        }
        start = end;
    }
    return cap > 0 && n > cap ? 0 : n;
}

// cell_index.rs and long_lines.rs. UTF-8 lines store one byte offset every
// 64 columns; ASCII needs no index. The editor owns the cached text and keeps
// candidates across edits when the bytes of a row have not changed.
static constexpr int kInputWindowMinBytes = 2048;
static constexpr int kInputCellCheckpoint = 64;

static int InputCellNext(Str text, int byte) {
    uint32_t ch = 0;
    return byte + std::max(1, Utf8At(text, byte, &ch));
}

struct InputCellLine {
    Str text;
    Vec<int> checkpoints;
    int row = 0;
    int columns = 0;
    uint64_t revision = 0;
    uint64_t frame = 0;
    float advance = 0;
    Selection checked = {-1, -1};
    Vec<TextFontRange> checkedFonts;
    bool usable = false;

    ~InputCellLine() { StrFree(text); }

    int Byte(int column) const {
        column = ClampI(column, 0, columns);
        if (!len(checkpoints)) return column;
        if (column == columns) return len(text);
        int slot = column / kInputCellCheckpoint;
        int byte = checkpoints[slot];
        for (int i = slot * kInputCellCheckpoint; i < column; ++i)
            byte = InputCellNext(text, byte);
        return byte;
    }

    int Column(int byte) const {
        byte = ClampI(byte, 0, len(text));
        if (!len(checkpoints)) return byte;
        int lo = 0, hi = len(checkpoints);
        while (lo + 1 < hi) {
            int mid = lo + (hi - lo) / 2;
            if (checkpoints[mid] <= byte)
                lo = mid;
            else
                hi = mid;
        }
        int column = lo * kInputCellCheckpoint;
        for (int at = checkpoints[lo]; at < byte; at = InputCellNext(text, at))
            ++column;
        return column;
    }

    float X(int byte) const { return (float)Column(byte) * advance; }
    float Width() const { return (float)columns * advance; }
    int Hit(float x) const {
        double column = floor((double)x / advance + 0.5);
        if (column >= columns) return len(text);
        return column > 0 ? Byte((int)column) : 0;
    }

    bool Checked(Selection band, TextFontRanges fonts) const {
        if (checked.start != band.start || checked.end != band.end ||
            len(checkedFonts) != fonts.count)
            return false;
        for (int i = 0; i < fonts.count; ++i) {
            const TextFontRange& previous = checkedFonts[i];
            const TextFontRange& current = fonts.ranges[i];
            if (previous.lo != current.lo || previous.hi != current.hi ||
                previous.weight != current.weight ||
                previous.style != current.style)
                return false;
        }
        return true;
    }

    void Remember(Selection band, TextFontRanges fonts) {
        checked = band;
        if (VecResize(checkedFonts, fonts.count) && fonts.count)
            memcpy(checkedFonts.els, fonts.ranges,
                   (size_t)fonts.count * sizeof(TextFontRange));
    }
};

struct InputLongLineCache {
    Vec<InputCellLine*> lines;
    Vec<uint8_t> characters;
    float font = 0;
    float dpi = 0;
    uint16_t word = 0;
    float advance = 0;
    size_t bytes = 0;
    uint64_t frame = UINT64_MAX;

    ~InputLongLineCache() { Clear(); }
    void Clear() {
        for (InputCellLine* line : lines) delete line;
        VecClear(lines);
        VecClear(characters);
        bytes = 0;
    }
};

// Native glyph boxes come from the same layout as painting. Both edges are
// checked so missing glyphs, bidi, combining, ligatures and off-grid
// advances cannot turn into cell geometry.
static float InputCellGrid(PaintCtx* ctx, Str text, float font, uint16_t word,
                           float advance, TextFontRanges fonts = {}) {
    TextFontRanges previous = ctx->textFontRanges;
    ctx->textFontRanges = fonts;
    TextLayout* layout =
        TextLayoutNew(ctx, text, font, 0, false, word, 0, nullptr);
    ctx->textFontRanges = previous;
    if (!layout) return 0;
    Vec<TextGlyphBox> boxes;
    TextGlyphBoxes(layout, text, &boxes);
    float width = TextLayoutSize(layout).w;
    TextLayoutRelease(layout);
    if (advance <= 0 && len(boxes)) advance = boxes[0].right;
    constexpr float epsilon = 0.01f;
    if (advance <= 0 || !len(boxes) ||
        fabsf(width - advance * len(boxes)) > epsilon)
        return 0;
    int byte = 0;
    for (int i = 0; i < len(boxes); ++i) {
        const TextGlyphBox& glyph = boxes[i];
        int next = InputCellNext(text, byte);
        if (glyph.lo != byte || glyph.hi != next ||
            fabsf(glyph.left - advance * i) > epsilon ||
            fabsf(glyph.right - advance * (i + 1)) > epsilon)
            return 0;
        byte = next;
    }
    return byte == len(text) ? advance : 0;
}

static float DetectInputCellAdvance(PaintCtx* ctx, float font, uint16_t word) {
    char ascii[95];
    char pairs[dimofi(ascii) * 4];
    for (int i = 0; i < dimofi(ascii); ++i) {
        char ch = (char)(' ' + i);
        ascii[i] = ch;
        pairs[4 * i] = ch;
        pairs[4 * i + 1] = 'W';
        pairs[4 * i + 2] = ch;
        pairs[4 * i + 3] = 'i';
    }
    float advance =
        InputCellGrid(ctx, Str(ascii, dimofi(ascii)), font, word, 0);
    return advance > 0 ? InputCellGrid(ctx, Str(pairs, dimofi(pairs)), font,
                                       word, advance)
                       : 0;
}

static InputLongLineCache* InputCellCache(InputState* state, PaintCtx* ctx,
                                          float font, uint16_t word) {
    if (!ctx || !ctx->window || LayoutInScratchPass() || state->softWrap ||
        state->align != 0 || state->masked || InputTokensVisible(state))
        return nullptr;
    if (!state->longLines) state->longLines = new InputLongLineCache;
    auto* cache = state->longLines;
    if (cache->font != font || cache->word != word || cache->dpi != ctx->dpi) {
        cache->Clear();
        cache->font = font;
        cache->word = word;
        cache->dpi = ctx->dpi;
        cache->advance = DetectInputCellAdvance(ctx, font, word);
    }
    uint64_t frame = ctx->window->frameSeq;
    if (cache->frame != frame) {
        // Keep last frame's lines if the owned text exceeds Rust's cap.
        if (cache->bytes > 8 * 1024 * 1024) {
            int n = 0;
            for (InputCellLine* entry : cache->lines) {
                if (entry->frame == cache->frame) {
                    cache->lines[n++] = entry;
                } else {
                    cache->bytes -= len(entry->text);
                    delete entry;
                }
            }
            cache->lines.len = n;
        }
        cache->frame = frame;
    }
    return cache->advance > 0 ? cache : nullptr;
}

static bool InputCellCharacter(InputLongLineCache* cache, PaintCtx* ctx,
                               Str bytes, uint32_t ch) {
    if (ch >= ' ' && ch <= '~') return true;
    if (!((ch >= 0xa0 && ch <= 0xac) || (ch >= 0xae && ch <= 0x24f) ||
          (ch >= 0x370 && ch <= 0x4ff) || (ch >= 0x1e00 && ch <= 0x1eff) ||
          (ch >= 0x2010 && ch <= 0x2027) || (ch >= 0x2030 && ch <= 0x205e) ||
          (ch >= 0x20a0 && ch <= 0x20c0) || (ch >= 0x2190 && ch <= 0x21ff) ||
          (ch >= 0x2500 && ch <= 0x259f)))
        return false;
    if (!len(cache->characters) && !VecResize(cache->characters, 0x25a0))
        return false;
    uint8_t& known = cache->characters[(int)ch];
    if (!known) {
        int size = len(bytes);
        char sample[13];
        memcpy(sample, bytes.s, size);
        memcpy(sample + size, bytes.s, size);
        sample[size * 2] = 'x';
        memcpy(sample + size * 2 + 1, bytes.s, size);
        known = InputCellGrid(ctx, Str(sample, size * 3 + 1), cache->font,
                              cache->word, cache->advance)
                    ? 1
                    : 2;
    }
    return known == 1;
}

static InputCellLine* InputCellIndex(InputLongLineCache* cache, PaintCtx* ctx,
                                     int row, uint64_t revision, Str text) {
    if (!cache || len(text) < kInputWindowMinBytes) return nullptr;
    int lo = 0, hi = len(cache->lines);
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (cache->lines[mid]->row < row)
            lo = mid + 1;
        else
            hi = mid;
    }
    bool found = lo < len(cache->lines) && cache->lines[lo]->row == row;
    InputCellLine* line = found ? cache->lines[lo] : nullptr;
    if (line && (line->revision == revision || StrEq(text, line->text))) {
        line->revision = revision;
        line->frame = cache->frame;
        return line->usable ? line : nullptr;
    }
    if (line) {
        cache->bytes -= len(line->text);
        delete line;
    }
    line = new InputCellLine;
    if (found) {
        cache->lines[lo] = line;
    } else if (!VecInsertAt(cache->lines, lo, line)) {
        delete line;
        return nullptr;
    }
    line->text = StrDup(text);
    line->row = row;
    line->advance = cache->advance;
    line->revision = revision;
    line->frame = cache->frame;
    cache->bytes += len(line->text);
    if (len(line->text) != len(text)) return nullptr;
    if (WrapPrintableAscii(text)) {
        line->columns = len(text);
    } else {
        for (int at = 0; at < len(text);) {
            uint32_t ch = 0;
            int size = Utf8At(text, at, &ch);
            if (size <= 0 ||
                !InputCellCharacter(cache, ctx, Str(text.s + at, size), ch))
                return nullptr;
            if (line->columns % kInputCellCheckpoint == 0 &&
                !VecAppend(line->checkpoints, at))
                return nullptr;
            ++line->columns;
            at += size;
        }
    }
    line->usable = true;
    return line;
}

static Selection InputCellBand(float scroll, float width, float advance) {
    constexpr int margin = 128;
    constexpr int quantum = 256;
    constexpr int limit = INT_MAX - 2 * quantum;
    double left = floor((double)scroll / advance);
    double right = ceil(((double)scroll + width) / advance);
    int start = (int)std::min((double)limit, std::max(0., left - margin));
    int end = (int)std::min((double)limit, std::max(0., right + margin));
    return {start / quantum * quantum, (end + quantum - 1) / quantum * quantum};
}

static bool WrapAdditiveWidth(WrapMeasure* wm, Str bytes, uint32_t c,
                              float* width) {
    if (c < 128 && wm->mono) {
        *width = WrapMonoCount(wm, wm->mono, 1);
        return *width > 0;
    }
    *width = WrapCharWidthOf(wm, c);
    if (!wm->ctx) return true;
    auto* slot = WrapOtherWidthFind(wm->map, c);
    if (!slot || slot->c != c) return false;
    if (slot->additive == 0) {
        char repeat[32];
        for (int i = 0; i < 8; i++)
            memcpy(repeat + i * len(bytes), bytes.s, len(bytes));
        float repeated;
        slot->additive =
            *width > 0 &&
                    WrapAdvance(wm, Str(repeat, len(bytes) * 8), &repeated) &&
                    WrapWidthsAgree(repeated, 8.0 * *width)
                ? 1
                : 2;
    }
    return slot->additive == 1;
}

// char_widths.rs: shape up to 16 groups of eight copies, separated by spaces.
// A group whose advance depends on its neighbours falls back to shaping.
static constexpr int kWrapWidthBatch = 16;
static bool MeasureWrapWidthBatch(WrapMeasure* wm, const uint32_t* codes,
                                  int count) {
    constexpr int copies = 8;
    constexpr int stride = copies + 1;
    char sample[kWrapWidthBatch * (copies * 4 + 1)];
    int bytes = 0;
    for (int i = 0; i < count; i++) {
        if (i > 0) sample[bytes++] = ' ';
        for (int j = 0; j < copies; j++)
            bytes += Utf8Encode(sample + bytes, codes[i]);
    }
    Str text(sample, bytes);
    Size extent;
    TextLayout* layout = TextLayoutNew(wm->ctx, text, wm->map->fontSize, 0,
                                       false, wm->map->fontWord, 0, &extent);
    Vec<TextGlyphBox> boxes;
    int n = TextGlyphBoxes(layout, text, &boxes);
    if (layout) TextLayoutRelease(layout);
    bool valid = n == count * stride - 1;
    for (int i = 0; i < n; i++) {
        valid = valid && boxes[i].row == 0 &&
                (i == 0 || boxes[i].left >= boxes[i - 1].left);
    }
    for (int i = 0; i < count; i++) {
        int first = i * stride;
        int after = first + copies;
        if (valid) {
            double end = after == n ? boxes[n - 1].right : boxes[after].left;
            double one = end - boxes[after - 1].left;
            double run = end - boxes[first].left;
            if (one > 0 && WrapWidthsAgree(run, copies * one)) {
                WrapOtherWidthAdd(wm->map, codes[i], (float)(run / copies));
                WrapOtherWidthFind(wm->map, codes[i])->additive = 1;
                continue;
            }
        }
        char scalar[4];
        int size = Utf8Encode(scalar, codes[i]);
        float width;
        if (!WrapAdditiveWidth(wm, Str(scalar, size), codes[i], &width))
            return false;
    }
    return true;
}

static bool PrepareWrapWidthBatches(WrapMeasure* wm, Str text) {
    uint32_t codes[kWrapWidthBatch];
    int count = 0;
    for (int at = 0; at < len(text);) {
        uint32_t c;
        int size = Utf8At(text, at, &c);
        if (size <= 0 || !InputWrapAdditiveCharacter(c)) return false;
        at += size;
        if (c < 128) continue;
        const auto* found = WrapOtherWidthFind(wm->map, c);
        if (found && found->c == c) continue;
        int i = 0;
        while (i < count && codes[i] != c) i++;
        if (i != count) continue;
        codes[count++] = c;
        if (count == kWrapWidthBatch) {
            if (!MeasureWrapWidthBatch(wm, codes, count)) return false;
            count = 0;
        }
    }
    return count == 0 || MeasureWrapWidthBatch(wm, codes, count);
}

// A space separates a trailing ASCII integer from the Unicode shaping run.
// The tested monospace advances for those digits vary only with their count,
// so lines with different record numbers can share the shaped prefix.
static float WrapWholeLineWidth(WrapMeasure* wm, Str text, bool hasTabs) {
    if (!hasTabs) {
        int end = len(text);
        int digits = end;
        while (digits > 0 && text.s[digits - 1] >= '0' &&
               text.s[digits - 1] <= '9') {
            digits--;
        }
        if (digits > 1 && digits < end && text.s[digits - 1] == ' ' &&
            end - digits <= kWrapMonoMax) {
            float width = WrapMonoCount(wm, wm->mono, end - digits);
            if (width > 0) {
                Str prefix(text.s, digits);
                if (wm->numericDigits == end - digits &&
                    StrEq(prefix, wm->numericPrefix))
                    return wm->numericPrefixWidth + width;
                float shaped = WrapShapedWidth(wm, text);
                float leading = WrapShapedWidth(wm, prefix);
                if (WrapWidthsAgree(shaped, leading + width)) {
                    wm->numericPrefix = prefix;
                    wm->numericPrefixWidth = leading;
                    wm->numericDigits = end - digits;
                }
                return shaped;
            }
        }
    }
    return WrapShapedWidth(wm, text);
}

struct WrapPrefixLine {
    WrapMeasure* measure;
    Str line;
    float stop;
    float difference = 0;
    float available = 0;
};

static double WrapPrefixSum(const WrapPrefixLine& line, int start, int end,
                            bool certain, double* least) {
    const Vec<double>& prefix = line.measure->prefix;
    const Vec<int>& tabs = line.measure->tabs;
    int lo = 0, hi = len(tabs);
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (tabs[mid] < start)
            lo = mid + 1;
        else
            hi = mid;
    }
    double x = 0;
    int pos = start;
    for (int i = lo; i < len(tabs) && tabs[i] < end; i++) {
        int at = tabs[i];
        double width = prefix[at] - prefix[pos];
        x += width;
        if (certain) {
            int bytes = at - pos;
            double pieces = (double)(bytes / kWrapMinPieceBytes + 2);
            double error = pieces * (double)line.difference +
                           width * (double)kWrapLineToleranceRatio +
                           (double)bytes * x * (double)FLT_EPSILON;
            double next = 0;
            if (!TabCertainStop(x, error, line.stop, &next)) {
                if (least) {
                    *least = x - error;
                }
                return -1;
            }
            x = next;
        } else {
            x = TabNextStop(x, line.stop);
        }
        pos = at + 1;
    }
    return x + (prefix[end] - prefix[pos]);
}

static float WrapPrefixWidth(void* user, Str text) {
    const auto& line = *(const WrapPrefixLine*)user;
    int start = (int)(text.s - line.line.s);
    int end = start + len(text);
    return (float)WrapPrefixSum(line, start, end, false, nullptr);
}

static float WrapPrefixWidthWithoutTabs(const WrapPrefixLine& line) {
    const Vec<double>& prefix = line.measure->prefix;
    return len(prefix) ? (float)prefix[len(prefix) - 1] : 0;
}

// Width of a row slice, or the shaped width when a tab could end elsewhere.
static float WrapPrefixWidthInRow(void* user, Str text) {
    auto& line = *(WrapPrefixLine*)user;
    int start = (int)(text.s - line.line.s);
    int end = start + len(text);
    double least = 0;
    double x = WrapPrefixSum(line, start, end, true, &least);
    if (x >= 0) {
        return (float)x;
    }
    if ((float)least > line.available) {
        return (float)least;
    }
    if (line.measure) {
        line.measure->uncertainTabs++;
    }
    return WrapShapedWidth(line.measure, text);
}

static bool WrapGlyphStarts(WrapMeasure* wm, Str text, Vec<float>* starts) {
    VecClear(*starts);
    if (wm->startsFn) {
        float buf[4096];
        int n = wm->startsFn(wm->shapedUser, text, buf, 4096);
        if (n <= 0) {
            return false;
        }
        for (int i = 0; i < n; i++) {
            VecAppend(*starts, buf[i]);
        }
        return true;
    }
    if (!wm->ctx || len(text) <= 0) {
        return false;
    }
    Size extent;
    TextLayout* layout = TextLayoutNew(wm->ctx, text, wm->map->fontSize, 0,
                                       false, wm->map->fontWord, 0, &extent);
    Vec<TextGlyphBox> boxes;
    int n = TextGlyphBoxes(layout, text, &boxes);
    float width = layout ? TextLayoutSize(layout).w : 0;
    if (layout) {
        TextLayoutRelease(layout);
    }
    int chars = 0;
    for (int at = 0; at < len(text);) {
        uint32_t c = 0;
        int size = Utf8At(text, at, &c);
        at += size > 0 ? size : 1;
        chars++;
    }
    if (n != chars) {
        return false;
    }
    for (int i = 0; i < n; i++) {
        if (i > 0 && boxes[i].left < boxes[i - 1].left) {
            return false;
        }
        VecAppend(*starts, boxes[i].left);
    }
    VecAppend(*starts, width);
    return true;
}

static bool WrapRangeDifference(WrapPrefixLine* line, int start, int end,
                                float* difference) {
    float summed =
        WrapPrefixWidth(line, Str(line->line.s + start, end - start));
    float shaped = WrapWholeLineWidth(
        line->measure, Str(line->line.s + start, end - start), false);
    // A range with a tab still needs tab expansion.
    for (int i = start; i < end; i++) {
        if (line->line.s[i] == '\t') {
            shaped = WrapShapedWidth(line->measure,
                                     Str(line->line.s + start, end - start));
            break;
        }
    }
    return WrapMatchingDifference(summed, shaped, difference);
}

static bool WrapPieceDifference(WrapPrefixLine* line, int start, int end,
                                Vec<Str>* knownText, Vec<float>* knownDiff,
                                float* difference);

static bool WrapLineDifference(WrapPrefixLine* line, float* difference) {
    WrapMeasure* wm = line->measure;
    InputWrapMap* map = wm->map;
    uint64_t key = WrapTextCheckKey(line->line, true);
    float cached = 0;
    int known = map ? WrapTextCheckResult(map->wrapChecks, key, &cached) : 0;
    if (known) {
        if (difference) {
            *difference = cached;
        }
        return known == 1;
    }
    bool compareWhole = len(line->line) <= kWrapMaxWholeLineBytes;
    bool comparePieces = len(line->line) > kWrapMaxPieceBytes &&
                         (!compareWhole || len(wm->tabs) == 0);
    bool passed = false;
    float largest = 0;
    if (compareWhole) {
        passed = WrapRangeDifference(line, 0, len(line->line), &largest);
    }
    if (!passed && comparePieces) {
        Vec<Str> knownText;
        Vec<float> knownDiff;
        passed = true;
        largest = 0;
        int start = 0;
        while (start < len(line->line)) {
            int end = WrapPieceEnd(line->line, start);
            int pieceEnd = end + WrapPieceOverlap(line->line, end);
            uint64_t pieceKey = WrapTextCheckKey(
                Str(line->line.s + start, pieceEnd - start), false);
            float pieceDiff = 0;
            int pieceKnown =
                map ? WrapTextCheckResult(map->wrapChecks, pieceKey, &pieceDiff)
                    : 0;
            bool piecePassed = pieceKnown == 1;
            if (!pieceKnown) {
                piecePassed = WrapPieceDifference(
                    line, start, pieceEnd, &knownText, &knownDiff, &pieceDiff);
                WrapTextCheckRecord(map, pieceKey, piecePassed, pieceDiff);
            } else if (pieceKnown == 2) {
                piecePassed = false;
            }
            if (!piecePassed) {
                passed = false;
                break;
            }
            largest = std::max(largest, pieceDiff);
            start = end;
        }
    }
    WrapTextCheckRecord(map, key, passed, largest);
    if (difference) {
        *difference = largest;
    }
    return passed;
}

static int WrapFindKnown(const Vec<Str>& known, Str text) {
    for (int i = 0; i < len(known); i++) {
        if (StrEq(known[i], text)) {
            return i;
        }
    }
    return -1;
}

static bool WrapPieceDifference(WrapPrefixLine* line, int start, int end,
                                Vec<Str>* knownText, Vec<float>* knownDiff,
                                float* difference) {
    Str text(line->line.s + start, end - start);
    int tab = -1;
    for (int i = 0; i < len(text); i++) {
        if (text.s[i] == '\t') {
            tab = i;
            break;
        }
    }
    if (tab < 0) {
        return WrapRangeDifference(line, start, end, difference);
    }
    InputWrapMap* map = line->measure->map;
    if (map && !map->wrapTabsMatch) {
        int from = WrapFloorChar(text, std::max(0, tab - kWrapTabCheckBytes));
        int to =
            WrapFloorChar(text, std::min(len(text), tab + kWrapTabCheckBytes));
        for (int i = to - 1; i >= 0; i--) {
            if (text.s[i] == '\t') {
                to = i + 1;
                break;
            }
        }
        float ignored = 0;
        map->wrapTabsMatch =
            WrapRangeDifference(line, start + from, start + to, &ignored);
        if (!map->wrapTabsMatch) {
            return false;
        }
    }
    float largest = 0;
    Vec<int> runStarts;
    Vec<int> runEnds;
    int run = start;
    for (int i = start; i <= end; i++) {
        if (i == end || line->line.s[i] == '\t') {
            Str piece(line->line.s + run, i - run);
            if (!WrapPrintableAscii(piece) && len(piece) > 0) {
                int at = WrapFindKnown(*knownText, piece);
                if (at >= 0) {
                    largest = std::max(largest, (*knownDiff)[at]);
                } else {
                    VecAppend(runStarts, run);
                    VecAppend(runEnds, i);
                }
            }
            run = i + 1;
        }
    }
    Vec<float> starts;
    bool batched = false;
    if (len(runStarts) > 1) {
        StrBuilder joined;
        for (int i = 0; i < len(runStarts); i++) {
            if (i > 0) {
                joined.AppendChar(' ');
            }
            joined.Append(
                Str(line->line.s + runStarts[i], runEnds[i] - runStarts[i]));
        }
        batched = WrapGlyphStarts(line->measure, Str(joined.els, len(joined)),
                                  &starts);
    }
    int first = 0;
    for (int i = 0; i < len(runStarts); i++) {
        Str piece(line->line.s + runStarts[i], runEnds[i] - runStarts[i]);
        float d = 0;
        bool ok = false;
        if (batched) {
            int chars = 0;
            for (int at = 0; at < len(piece);) {
                uint32_t c = 0;
                int size = Utf8At(piece, at, &c);
                at += size > 0 ? size : 1;
                chars++;
            }
            int last = first + chars;
            if (last < len(starts)) {
                float actual = starts[last] - starts[first];
                float summed = (float)(line->measure->prefix[runEnds[i]] -
                                       line->measure->prefix[runStarts[i]]);
                ok = WrapMatchingDifference(summed, actual, &d);
            }
            first = last + 1;
        } else {
            ok = WrapRangeDifference(line, runStarts[i], runEnds[i], &d);
        }
        if (!ok) {
            return false;
        }
        VecAppend(*knownText, piece);
        VecAppend(*knownDiff, d);
        largest = std::max(largest, d);
    }
    if (difference) {
        *difference = largest;
    }
    return true;
}

static bool BuildWrapPrefix(WrapPrefixLine* line) {
    WrapMeasure* wm = line->measure;
    if (wm->ctx && !PrepareWrapWidthBatches(wm, line->line)) return false;
    VecResize(wm->prefix, len(line->line) + 1);
    VecClear(wm->tabs);
    wm->prefix[0] = 0;
    double total = 0;
    bool asciiAndTabs = true;
    for (int at = 0; at < len(line->line);) {
        uint32_t c;
        int size = Utf8At(line->line, at, &c);
        if (size <= 0 || !InputWrapAdditiveCharacter(c)) return false;
        if (c == '\t') {
            if (line->stop <= 0) return false;
            VecAppend(wm->tabs, at);
        } else {
            float width;
            if (!WrapAdditiveWidth(wm, Str(line->line.s + at, size), c, &width))
                return false;
            total += width;
            asciiAndTabs = asciiAndTabs && c < 128;
        }
        at += size;
        wm->prefix[at] = total;
    }
    // The sum can differ in a kerning pair even when each scalar tested alone
    // is additive. That line falls back to the same shaper used for painting.
    if (!wm->ctx && !wm->shapedFn) return true;
    InputWrapMap* map = wm->map;
    if (asciiAndTabs && map && map->asciiTabsCheck > 0) {
        return map->asciiTabsCheck == 1;
    }
    float difference = 0;
    bool valid = false;
    if (asciiAndTabs) {
        valid = true;
        int start = 0;
        while (start < len(line->line) && valid) {
            int end = WrapPieceEnd(line->line, start);
            int pieceEnd = end + WrapPieceOverlap(line->line, end);
            float summed = WrapPrefixWidth(
                line, Str(line->line.s + start, pieceEnd - start));
            float shaped = WrapShapedWidth(
                wm, Str(line->line.s + start, pieceEnd - start));
            valid = WrapMatchingDifference(summed, shaped, nullptr);
            start = end;
        }
        if (map) {
            map->asciiTabsCheck = valid ? 1 : 2;
        }
        line->difference = 0;
        return valid;
    }
    valid = WrapLineDifference(line, &difference);
    if (valid) {
        line->difference = difference;
    }
    return valid;
}

static bool WrapTestMeasure(InputWrapMap* map, WrapMeasure* wm, Str text,
                            float tabStop, float (*shaped)(void* user, Str),
                            int (*glyphStarts)(void* user, Str, float*, int),
                            void* user, WrapPrefixLine* line) {
    if (!map || !shaped || len(text) <= 0) {
        return false;
    }
    if (map->fontSize == 0) {
        map->fontSize = 1;
    }
    wm->map = map;
    wm->shapedFn = shaped;
    wm->startsFn = glyphStarts;
    wm->shapedUser = user;
    *line = {wm, text, tabStop};
    return BuildWrapPrefix(line);
}

bool InputWrapLineSumsMatchOn(InputWrapMap* map, Str text, float tabStop,
                              float (*shaped)(void* user, Str text),
                              int (*glyphStarts)(void* user, Str text,
                                                 float* starts, int cap),
                              void* user) {
    InputWrapMap local;
    bool owned = !map;
    if (owned) {
        map = &local;
    }
    WrapMeasure wm;
    WrapPrefixLine line;
    bool valid = WrapTestMeasure(map, &wm, text, tabStop, shaped, glyphStarts,
                                 user, &line);
    if (owned) {
        WrapChecksDrop(map);
    }
    return valid;
}

bool InputWrapLineSumsMatch(Str text, float tabStop,
                            float (*shaped)(void* user, Str text),
                            int (*glyphStarts)(void* user, Str text,
                                               float* starts, int cap),
                            void* user) {
    return InputWrapLineSumsMatchOn(nullptr, text, tabStop, shaped, glyphStarts,
                                    user);
}

void InputWrapMapDropChecks(InputWrapMap* map) {
    WrapChecksDrop(map);
}

void InputWrapMapKeepWholeLine(InputWrapMap* map, Str line) {
    if (!map || !map->wrapChecks) {
        return;
    }
    uint64_t key = WrapTextCheckKey(line, true);
    WrapTextChecks* checks = map->wrapChecks;
    WrapTextCheckSlot keep = {};
    WrapTextCheckSlot* slot = WrapTextCheckFind(checks, key);
    if (slot && slot->state && slot->key == key) {
        keep = *slot;
    }
    if (len(checks->slots) > 0) {
        memset(checks->slots.els, 0,
               sizeof(WrapTextCheckSlot) * (size_t)len(checks->slots));
    }
    checks->live = 0;
    if (keep.state) {
        if ((checks->live + 1) * 2 > len(checks->slots)) {
            WrapTextCheckGrow(checks);
        }
        WrapTextCheckSlot* again = WrapTextCheckFind(checks, key);
        if (again) {
            *again = keep;
            checks->live = 1;
        }
    }
}

int InputWrapSummedRows(
    InputWrapMap* map, Str text, float tabStop, float width,
    WrappingIndent indent, float (*shaped)(void* user, Str text),
    int (*glyphStarts)(void* user, Str text, float* starts, int cap),
    void* user, int* rowStarts, int cap, int* uncertainTabs) {
    InputWrapMap local;
    bool owned = !map;
    if (owned) {
        map = &local;
    }
    WrapMeasure wm;
    WrapPrefixLine line;
    int rows = 0;
    if (WrapTestMeasure(map, &wm, text, tabStop, shaped, glyphStarts, user,
                        &line)) {
        line.available = width;
        wm.uncertainTabs = 0;
        Vec<WrapBoundary> breaks;
        WidthRange valid;
        MeasuredWrap(text, width, indent, &WrapPrefixWidthInRow, &line, &breaks,
                     &valid, &wm.scratch, true);
        rows = len(breaks) + 1;
        if (rowStarts && cap > 0) {
            rowStarts[0] = 0;
            int n = std::min(len(breaks), cap - 1);
            for (int i = 0; i < n; i++) {
                rowStarts[i + 1] = breaks[i].ix;
            }
        }
        if (uncertainTabs) {
            *uncertainTabs = wm.uncertainTabs;
        }
    } else {
        rows = -1;
    }
    if (owned) {
        WrapChecksDrop(map);
    }
    return rows;
}

bool InputWrapRowSliceWidth(InputWrapMap* map, Str text, float tabStop,
                            int start, int end, float available,
                            float (*shaped)(void* user, Str text),
                            int (*glyphStarts)(void* user, Str text,
                                               float* starts, int cap),
                            void* user, float* width) {
    InputWrapMap local;
    bool owned = !map;
    if (owned) {
        map = &local;
    }
    WrapMeasure wm;
    WrapPrefixLine line;
    bool ok = false;
    if (WrapTestMeasure(map, &wm, text, tabStop, shaped, glyphStarts, user,
                        &line) &&
        start >= 0 && end >= start && end <= len(text)) {
        line.available = available;
        wm.uncertainTabs = 0;
        float w = WrapPrefixWidthInRow(&line, Str(text.s + start, end - start));
        if (width) {
            *width = w;
        }
        ok = wm.uncertainTabs == 0;
    }
    if (owned) {
        WrapChecksDrop(map);
    }
    return ok;
}

int InputWrapShapedRows(Str text, float width, WrappingIndent indent,
                        float (*shaped)(void* user, Str text), void* user,
                        int* rowStarts, int cap) {
    if (!shaped || len(text) <= 0) {
        return 0;
    }
    Vec<WrapBoundary> breaks;
    WidthRange valid;
    MeasuredWrap(text, width, indent, shaped, user, &breaks, &valid, nullptr,
                 false);
    if (rowStarts && cap > 0) {
        rowStarts[0] = 0;
        int n = std::min(len(breaks), cap - 1);
        for (int i = 0; i < n; i++) {
            rowStarts[i + 1] = breaks[i].ix;
        }
    }
    return len(breaks) + 1;
}

// A line with its tabs widened to spaces, plus the source-byte to display-byte
// map. No map means the line was left alone. The spaces are the stop, so a
// code font draws the indent the shaper would not.
struct TabShown {
    Str text = {};
    int* map = nullptr;
    int srcLen = 0;
};

static int MapTab(const TabShown& shown, int src) {
    if (!shown.map) {
        return src;
    }
    if (src < 0) {
        return 0;
    }
    if (src > shown.srcLen) {
        src = shown.srcLen;
    }
    return shown.map[src];
}

struct TabSliceMeasure {
    PaintCtx* ctx = nullptr;
    float font = 14;
    uint16_t word = 0;
};

static float TabSliceWidth(void* user, Str text) {
    TabSliceMeasure* m = (TabSliceMeasure*)user;
    if (m->ctx && len(text) > 0) {
        float x = 0;
        if (TextMeasureAdvance(m->ctx, TextNoLineBreaks(GetTempArena(), text),
                               m->font, m->word, &x)) {
            return x;
        }
    }
    float w = 0;
    float em = m->font > 0 ? m->font * 0.6f : 8.f;
    for (int i = 0; i < len(text);) {
        uint32_t c = 0;
        int n = Utf8At(text, i, &c);
        w += em;
        i += n > 0 ? n : 1;
    }
    return w;
}

// How a field's tabs measure: its font, the width of a space and the stop
// `tabSize` spaces make. A field with no state yet is two spaces of 14 px.
struct TabMetrics {
    TabSliceMeasure measure;
    float space = 0;
    float stop = 0;
    int tabSize = 2;
};

static TabMetrics TabMetricsFor(PaintCtx* ctx, const InputState* s) {
    TabMetrics m;
    m.tabSize = s && s->mode.tabSize > 0 ? s->mode.tabSize : 2;
    m.measure.ctx = ctx;
    m.measure.font = s && s->lastFont > 0 ? s->lastFont : 14.f;
    m.measure.word = s ? s->lastFontWord : 0;
    m.space = TabSliceWidth(&m.measure, StrL(" "));
    if (m.space <= 0) {
        m.space = m.measure.font * 0.6f;
    }
    m.stop = m.space * (float)m.tabSize;
    return m;
}

static TabShown ShowTabs(Arena* a, PaintCtx* ctx, const InputState* s,
                         Str line) {
    TabShown shown;
    shown.text = line;
    shown.srcLen = len(line);
    if (!a || !s || len(line) <= 0) {
        return shown;
    }
    line = TextNoLineBreaks(a, line);
    shown.text = line;
    bool tab = false;
    for (int i = 0; i < len(line); i++) {
        if (line.s[i] == '\t') {
            tab = true;
            break;
        }
    }
    if (!tab) {
        return shown;
    }
    TabMetrics tm = TabMetricsFor(ctx, s);
    int cap = len(line) * (tm.tabSize + 1) + 8;
    char* buf = (char*)Alloc(a, cap + 1);
    int* map = (int*)Alloc(a, (int)sizeof(int) * (len(line) + 1));
    if (!buf || !map) {
        return shown;
    }
    int di = 0;
    bool full = false;
    TabWalk(
        line, tm.stop,
        [&](Str slice) { return TabSliceWidth(&tm.measure, slice); },
        [&](const TabSegment& seg) {
            if (seg.tab) {
                int nsp =
                    (int)((seg.right - seg.left) / (double)tm.space + 0.5);
                if (nsp < 1) {
                    nsp = 1;
                }
                if (di + nsp > cap) {
                    full = true;
                    return false;
                }
                map[seg.start] = di;
                for (int k = 0; k < nsp; k++) {
                    buf[di++] = ' ';
                }
                return true;
            }
            int n = seg.end - seg.start;
            if (di + n > cap) {
                full = true;
                return false;
            }
            for (int k = 0; k < n; k++) {
                map[seg.start + k] = di + k;
                buf[di + k] = line.s[seg.start + k];
            }
            di += n;
            return true;
        });
    if (full) {
        return shown;
    }
    map[len(line)] = di;
    buf[di] = 0;
    shown.text = Str(buf, di);
    shown.map = map;
    return shown;
}

// The source byte a click at `x` lands on, once tabs occupy their stops.
static int TabSourceAtX(PaintCtx* ctx, const InputState* s, Str text, float x) {
    if (len(text) <= 0 || x <= 0) {
        return 0;
    }
    TabMetrics tm = TabMetricsFor(ctx, s);
    float font = tm.measure.font;
    uint16_t word = tm.measure.word;
    int hit = len(text);
    TabWalk(
        text, tm.stop,
        [&](Str slice) { return TabSliceWidth(&tm.measure, slice); },
        [&](const TabSegment& seg) {
            if (x >= (float)seg.right) {
                return true;
            }
            if (seg.tab) {
                hit = seg.start;
                return false;
            }
            Str run = Str(text.s + seg.start, seg.end - seg.start);
            int local =
                TextIndexAt(ctx, TextNoLineBreaks(GetTempArena(), run), font, 0,
                            false, x - (float)seg.left, 0, word);
            hit = seg.start + std::max(0, std::min(local, len(run)));
            return false;
        });
    return hit;
}

static void WrapLineFragments(void* user, Str slice, int base,
                              Vec<WrapBoundary>* out) {
    WrapLineUser* u = (WrapLineUser*)user;
    if (u->nSpans == 0) {
        if (len(slice) == 0) return;
        WrapMeasure* wm = u->measure;
        int start = u->lineStart + base;
        if (u->inlays.count > 0) {
            InlayWrapSlice measured = {
                {wm, slice.s, start, u->fonts, Vec<TextFontRange>()},
                u->inlays,
                start + len(slice)};
            WidthRange range;
            MeasuredWrap(slice, u->width, u->wrappingIndent,
                         &InlayWrapSlice::Width, &measured, out, &range,
                         &wm->scratch);
            u->valid->Intersect(range);
            return;
        }
        if (u->fonts.count > 0) {
            // The plain-width cache and monospace shortcuts only know the
            // wrapper's base font. Measure styled candidates as drawn.
            StyledWrapSlice styled = {wm, slice.s, start, u->fonts,
                                      Vec<TextFontRange>()};
            WidthRange range;
            MeasuredWrap(slice, u->width, u->wrappingIndent,
                         &StyledWrapSlice::Width, &styled, out, &range,
                         &wm->scratch);
            u->valid->Intersect(range);
            return;
        }
        WrapPrefixLine prefix = {wm, slice,
                                 wm->map->spaceWidth * wm->map->tabSize};
        prefix.available = u->width;
        WrapMeasureFn measure = &WrapShapedWidth;
        void* data = wm;
        WrapMonoFont* mono = WrapMonospaceFont(wm);
        bool summed = false;
        if (mono && WrapPrintableAscii(slice)) {
            measure = &WrapAsciiWidth;
        } else if ((mono || !wm->ctx) && BuildWrapPrefix(&prefix)) {
            measure = &WrapPrefixWidthInRow;
            data = &prefix;
            summed = true;
        }
        WidthRange range;
        bool fast = measure != &WrapShapedWidth;
        bool fits = false;
        if (fast) {
            float without = summed ? WrapPrefixWidthWithoutTabs(prefix)
                                   : measure(data, slice);
            fits = without <= u->width &&
                   range.Fits(measure(data, slice), u->width, 0);
        }
        if (!fast || !fits) {
            MeasuredWrap(slice, u->width, u->wrappingIndent, measure, data, out,
                         &range, &wm->scratch,
                         measure == &WrapAsciiWidth || summed);
        }
        if (u->valid) {
            u->valid->Intersect(range);
        }
        return;
    }
    Vec<LineFragment> frags;
    int from = u->lineStart + base;
    int end = from + len(slice);
    int at = from;
    for (int i = 0; i < u->nSpans; i++) {
        const InlineTokenSpan& span = u->spans[i];
        if (span.end <= from || span.start >= end) {
            continue;
        }
        int s0 = span.start < from ? from : span.start;
        if (s0 > at) {
            VecAppend(frags,
                      LineFragment::Text(Str(slice.s + (at - from), s0 - at)));
        }
        int e0 = span.end > end ? end : span.end;
        VecAppend(frags, LineFragment::Element(WrapTokenWidth(u, i), e0 - s0));
        at = e0;
    }
    if (at < end) {
        VecAppend(frags,
                  LineFragment::Text(Str(slice.s + (at - from), end - at)));
    }
    LineWrapperWrapLine(frags.els, len(frags), u->width, &WrapCharWidthOf,
                        u->measure, out);
    // An inline chip has no measured text interval that stays valid.
    if (u->valid) {
        u->valid->Intersect(WidthRange::Empty());
    }
}

// One logical line's rows, as byte offsets into it, and the continuation
// rows' indent: the body of TextWrapper::_update for a row.
static WidthRange WrapOneLine(InputState* s, WrapMeasure* wm, int line,
                              Vec<int>* rows, float* indentOut) {
    s->wrap.wrappedLines++;
    InputWrapMap* m = &s->wrap;
    const Vec<int>& lineStarts = InputLineStarts(s);
    Str text = InputValue(s);
    int nLines = len(lineStarts);
    int start = lineStarts[line];
    int end = line + 1 < nLines ? lineStarts[line + 1] - 1 : len(text);
    Str str = Str(text.s + start, end - start);
    WrapLineUser u;
    u.measure = wm;
    u.width = m->width;
    u.lineStart = start;
    u.inlays = InlaysIn(s, start, end, true);
    const auto& fonts = m->fontSpans;
    if (len(str) <= kMaxInputHighlightLineLen) {
        u.fonts = WrapFontsIn({fonts.els, len(fonts)}, start, end);
    }
    const Vec<InlineTokenSpan>* spans =
        InputTokensVisible(s) ? InputTokens(s) : nullptr;
    int nSpans = spans ? len(spans) : 0;
    if (nSpans > 0) {
        // The first span that ends inside or after the line, and how many
        // start before its end.
        int lo = 0, hi = nSpans;
        while (lo < hi) {
            int mid = (lo + hi) / 2;
            if ((*spans)[mid].end <= start) {
                lo = mid + 1;
            } else {
                hi = mid;
            }
        }
        int count = 0;
        while (lo + count < nSpans && (*spans)[lo + count].start < end) {
            count++;
        }
        if (count > 0) {
            const float* widths =
                len(m->tokenWidths) == nSpans ? m->tokenWidths.els : nullptr;
            u.spans = spans->els + lo;
            u.widths = widths ? widths + lo : nullptr;
            u.nSpans = count;
        }
    }
    WrappingIndent indent =
        m->wrappingIndent ? WrappingIndent::Same : WrappingIndent::None;
    u.wrappingIndent = indent;
    WidthRange valid = WidthRange::All();
    u.valid = &valid;
    int indentChars = 0;
    VecClear(*rows);
    TextWrapperWrapItem(str, m->width > 0, indent, &WrapLineFragments, &u, rows,
                        &indentChars, &wm->boundaries);
    *indentOut = 0;
    // Use the first visual row's indentation width for the rows after it:
    // x_for_index of the indent's byte length in that row.
    if (indentChars > 0 && len(rows) > 1) {
        int bytes = 0;
        for (int k = 0; k < indentChars && bytes < len(str); k++) {
            uint32_t c = 0;
            int n = Utf8At(str, bytes, &c);
            bytes += n > 0 ? n : 1;
        }
        float x = 0;
        Str leading = Str(str.s, bytes);
        if (u.inlays.count > 0) {
            InlayWrapSlice measured = {
                {wm, str.s, start, u.fonts, Vec<TextFontRange>()},
                u.inlays,
                end};
            x = InlayWrapSlice::Width(&measured, leading);
        } else if (u.fonts.count > 0 && u.nSpans == 0) {
            StyledWrapSlice styled = {wm, str.s, start, u.fonts,
                                      Vec<TextFontRange>()};
            x = StyledWrapSlice::Width(&styled, leading);
        } else if (!WrapAdvance(wm, leading, &x)) {
            x = m->spaceWidth * (float)indentChars;
        }
        *indentOut = x;
    }
    return valid;
}

// The rows are the current document's now: no edit is waiting on them.
static void WrapMapCaughtUp(InputState* s) {
    InputWrapMap* m = &s->wrap;
    m->docVersion = s->docVersion;
    m->hasEdit = false;
    m->editWhole = false;
    m->valid = true;
}

static void WrapMapRebuild(InputState* s, PaintCtx* ctx) {
    InputWrapMap* m = &s->wrap;
    m->tree.Clear();
    VecClear(m->dirtyLines);
    m->fontSpansEstimated = false;
    WrapMapCaughtUp(s);
    WrapMeasure wm;
    wm.map = m;
    wm.ctx = ctx;
    m->spaceWidth = WrapCharWidthOf(&wm, ' ');
    Vec<int>& rows = wm.rows;
    int lines = len(InputLineStarts(s));
    if (m->width <= 0) {
        // Every buffer line is one row, which the line starts already say,
        // so a large file does not keep an item per line.
        m->totalRows = lines;
        return;
    }
    for (int line = 0; line < lines; line++) {
        float indent = 0;
        WidthRange valid = WrapOneLine(s, &wm, line, &rows, &indent);
        m->tree.Insert(line, rows.els, len(rows), indent, valid, m->generation);
    }
    m->totalRows = m->tree.RowCount();
}

// Replace only affected leaves; suffix row counts live in tree summaries.
static void WrapMapReplaceLines(InputState* s, WrapMeasure* wm, int first,
                                int oldCount, int newCount) {
    InputWrapMap* m = &s->wrap;
    m->tree.Remove(first, oldCount);
    Vec<int>& rows = wm->rows;
    for (int i = 0; i < newCount; i++) {
        float indent = 0;
        WidthRange valid = WrapOneLine(s, wm, first + i, &rows, &indent);
        m->tree.Insert(first + i, rows.els, len(rows), indent, valid,
                       m->generation);
    }
    m->totalRows = m->tree.RowCount();
}

// The line holding byte `offset` of the current document.
static int WrapLineOfOffset(const Vec<int>& lineStarts, int offset) {
    int lo = 0, hi = len(lineStarts) - 1;
    while (lo < hi) {
        int mid = (lo + hi + 1) / 2;
        if (lineStarts[mid] <= offset) {
            lo = mid;
        } else {
            hi = mid - 1;
        }
    }
    return lo;
}

static void MarkInlayLines(InputState* state, const Vec<InputInlay>& items) {
    if ((!state->softWrap && !state->wrap.valid) || len(items) == 0) return;
    const Vec<int>& starts = InputLineStarts(state);
    int last = -1;
    for (const InputInlay& item : items) {
        int line = WrapLineOfOffset(starts, item.offset);
        if (line != last) {
            VecAppend(state->wrap.dirtyLines, line);
            last = line;
        }
    }
}

static void ClearInlays(InputState* state, bool invalidateWrap) {
    InputInlayHints* hints = state->inlayHints;
    if (!hints) return;
    if (invalidateWrap) MarkInlayLines(state, hints->items);
    if (len(hints->items) > 0) state->longestLineSet = false;
    VecClear(hints->items);
    if (hints->labels) ArenaDelete(hints->labels);
    hints->labels = nullptr;
    hints->pending = false;
    hints->generation++;
}

void InputRefreshInlayHints(InputState* state) {
    if (!state || !state->inlayHints) return;
    ScheduleInlays(state->inlayHints);
    AppInvalidate(state->focusWin);
}

void InputInstallInlayHints(InputState* state, InlayHintsFn provider,
                            void* data, InlayHintColorFn color) {
    if (!state) return;
    if (!state->inlayHints && provider) {
        state->inlayHints = new InputInlayHints();
    }
    InputInlayHints* hints = state->inlayHints;
    if (!hints) return;
    if (hints->provider == provider && hints->data == data) {
        hints->color = color;
        return;
    }
    // The hints go with the provider that answered, so one is only asked for
    // the colors of its own. Rust keeps them, in the muted color, until the
    // next answer.
    ClearInlays(state, true);
    hints->provider = provider;
    hints->data = data;
    hints->color = color;
    ScheduleInlays(hints);
    AppInvalidate(state->focusWin);
}

static InputInlay InputInlayFromHint(InputState* state, Arena* arena,
                                     const InlayHint& hint, int order) {
    StrBuilder label(arena);
    if (hint.paddingLeft) label.AppendChar(' ');
    if (hint.labelParts) {
        for (int i = 0; i < hint.nLabelParts; i++)
            label.Append(hint.labelParts[i]);
    } else {
        label.Append(hint.label);
    }
    if (hint.paddingRight) label.AppendChar(' ');
    Str text = label.TakeStr();
    for (int i = 0; i < len(text); i++) {
        if (text.s[i] == '\r' || text.s[i] == '\n') text.s[i] = ' ';
    }
    int row = ClampI(hint.position.row, 0, InputLinesLen(state));
    int offset = InputLineStartOffset(state, row);
    if (row < InputLinesLen(state)) {
        Str line = InputSliceLine(state, row);
        offset +=
            RopeCharIndexToOffset(line, std::max(0, hint.position.column));
    }
    InputInlay inlay = {offset, text, 0, order,
                        hint.kind != InlayHintKind::Parameter};
    inlay.hint = hint;
    inlay.hint.label = StrDup(arena, hint.label);
    if (hint.labelParts && hint.nLabelParts > 0) {
        auto* parts = (Str*)Alloc(arena, (int)sizeof(Str) * hint.nLabelParts);
        for (int i = 0; parts && i < hint.nLabelParts; i++) {
            parts[i] = StrDup(arena, hint.labelParts[i]);
        }
        inlay.hint.labelParts = parts;
        if (!parts) inlay.hint.nLabelParts = 0;
    }
    return inlay;
}

static void UpdateInlays(InputState* state, Window* win) {
    InputInlayHints* hints = state->inlayHints;
    if (!hints || !hints->provider || !hints->pending ||
        state->kind != InputKind::Editor) {
        return;
    }
    if (TimeNow() < hints->dueAt) {
        WindowRequestAnimationFrameAt(win, hints->dueAt);
        return;
    }
    hints->pending = false;
    uint64_t generation = hints->generation;
    uint64_t docVersion = state->docVersion;
    Str text = InputValue(state);
    Vec<InlayHint> response;
    int cap = 64;
    int count = 0;
    for (;;) {
        if (!VecReserve(response, cap)) return;
        count = hints->provider(hints->data, text, {0, len(text)}, response.els,
                                cap);
        if (count < 0 || state->docVersion != docVersion ||
            hints->generation != generation) {
            return;
        }
        if (count <= cap) break;
        cap = count;
    }
    response.len = count;

    Arena* labels = ArenaNew();
    if (!labels) return;
    Vec<InputInlay> next;
    if (count > 0 && !VecReserve(next, count)) {
        ArenaDelete(labels);
        return;
    }
    for (int i = 0; i < count; i++) {
        VecAppend(next, InputInlayFromHint(state, labels, response[i], i));
    }
    OrderInlays(next);
    bool changed = len(next) != len(hints->items);
    for (int i = 0; !changed && i < len(next); i++) {
        const InputInlay& a = next[i];
        const InputInlay& b = hints->items[i];
        changed = a.offset != b.offset || a.caretBefore != b.caretBefore ||
                  !StrEq(a.label, b.label);
    }
    if (!changed) {
        // The same labels in the same places take the same room, but can have
        // other colors.
        for (int i = 0; i < len(next); i++) {
            next[i].width = hints->items[i].width;
        }
    } else {
        MarkInlayLines(state, hints->items);
        MarkInlayLines(state, next);
    }
    if (hints->labels) ArenaDelete(hints->labels);
    hints->labels = labels;
    hints->items = std::move(next);
    if (!changed) return;
    hints->measuredFont = 0;
    state->longestLineSet = false;
}

static void MeasureInlayWidths(InputState* state, PaintCtx* ctx, float font,
                               uint16_t word) {
    InputInlayHints* hints = state->inlayHints;
    if (!hints || len(hints->items) == 0) return;
    float dpi = ctx ? ctx->dpi : 0;
    if (font == hints->measuredFont && word == hints->measuredWord &&
        dpi == hints->measuredDpi) {
        return;
    }
    hints->measuredFont = font;
    hints->measuredWord = word;
    hints->measuredDpi = dpi;
    MarkInlayLines(state, hints->items);
    for (InputInlay& hint : hints->items) {
        hint.width = 0;
        if (len(hint.label) > 0 &&
            (!ctx ||
             !TextMeasureAdvance(ctx, hint.label, font, word, &hint.width))) {
            hint.width =
                (float)RopeOffsetToCharIndex(hint.label, len(hint.label)) *
                font * 0.6f;
        }
    }
}

static void MarkFontSpanLines(InputState* s, const TextFontRange& span,
                              int* markedThrough) {
    const Vec<int>& starts = InputLineStarts(s);
    int first = std::max(WrapLineOfOffset(starts, span.lo), *markedThrough + 1);
    int last = WrapLineOfOffset(starts, span.hi - 1);
    for (int line = first; line <= last; line++) {
        VecAppend(s->wrap.dirtyLines, line);
    }
    *markedThrough = std::max(last, *markedThrough);
}

// sync_font_spans: compare the previous decoration ranges, already moved
// over document edits, with the current composition. Only changed ranges
// invalidate rows, and the cache of plain widths stays valid.
static void SyncFontSpans(InputState* s, PaintCtx* ctx) {
    InputWrapMap* m = &s->wrap;
    uint64_t revision = InputDecorationsRevision(s);
    bool changed = m->fontSpansDocVersion != s->docVersion ||
                   m->fontSpansDecorationRevision != revision ||
                   m->fontSpansMasked != s->masked;
    bool remeasure = m->fontSpansEstimated && ctx && ctx->pa;
    if (!changed && !remeasure) return;

    Vec<TextFontRange> next;
    if (changed && !s->masked && !InputDecorationFontSpans(s, &next)) return;

    if (m->valid && m->width > 0) {
        const auto& previous = m->fontSpans;
        const auto& current = changed ? next : previous;
        int markedThrough = -1;
        int old = 0, fresh = 0;
        while (old < len(previous) || fresh < len(current)) {
            if (old < len(previous) && fresh < len(current)) {
                const TextFontRange& a = previous[old];
                const TextFontRange& b = current[fresh];
                if (a.lo == b.lo && a.hi == b.hi && a.weight == b.weight &&
                    a.style == b.style) {
                    if (remeasure) MarkFontSpanLines(s, a, &markedThrough);
                    old++;
                    fresh++;
                    continue;
                }
            }
            if (old < len(previous) &&
                (fresh == len(current) || previous[old].lo <= current[fresh]
                                                                  .lo)) {
                MarkFontSpanLines(s, previous[old++], &markedThrough);
            } else {
                MarkFontSpanLines(s, current[fresh++], &markedThrough);
            }
        }
    }
    if (remeasure) m->fontSpansEstimated = false;
    if (changed) {
        m->fontSpans = std::move(next);
        m->fontSpansDocVersion = s->docVersion;
        m->fontSpansDecorationRevision = revision;
        m->fontSpansMasked = s->masked;
    }
}

// The first line from `start` on that still waits to be wrapped at the
// current width, or -1.
static int NextStaleWrapLine(InputWrapNode* node, uint32_t generation,
                             int start, int base) {
    if (!node || base + node->lines <= start ||
        node->minGeneration >= generation)
        return -1;
    int index = base + WrapLines(node->left);
    if (start < index) {
        int left = NextStaleWrapLine(node->left, generation, start, base);
        if (left >= 0) return left;
    }
    if (start <= index && node->line.generation < generation) return index;
    return NextStaleWrapLine(node->right, generation, start, index + 1);
}

// A line whose breaks stay the same is only marked as wrapped.
static void MarkWrapLine(InputWrapNode* node, int index, uint32_t generation) {
    int before = WrapLines(node->left);
    if (index < before) {
        MarkWrapLine(node->left, index, generation);
    } else if (index > before) {
        MarkWrapLine(node->right, index - before - 1, generation);
    } else {
        node->line.generation = generation;
    }
    WrapSummarize(node);
}

// Give the unwrapped lines rows of `bytesPerRow` bytes, cut at character
// boundaries, so that the text has about its height until they are wrapped.
// An unwrapped line fits every width; it must fit none to be wrapped.
static void EstimateWrapLines(InputWrapNode* node, Str text,
                              const Vec<int>& lineStarts, int base,
                              int bytesPerRow, Vec<int>* rows) {
    if (!node) return;
    int index = base + WrapLines(node->left);
    EstimateWrapLines(node->left, text, lineStarts, base, bytesPerRow, rows);
    EstimateWrapLines(node->right, text, lineStarts, index + 1, bytesPerRow,
                      rows);
    int start = lineStarts[index];
    int end =
        index + 1 < len(lineStarts) ? lineStarts[index + 1] - 1 : len(text);
    Str line(text.s + start, end - start);
    VecClear(*rows);
    VecAppend(*rows, 0);
    int at = 0;
    while (len(line) - at > bytesPerRow) {
        int next = RopeClipOffset(line, at + bytesPerRow, Bias::Left);
        if (next <= at) {
            // A character longer than a row.
            next = RopeClipOffset(line, at + 1, Bias::Right);
        }
        if (next >= len(line)) break;
        VecAppend(*rows, next);
        at = next;
    }
    InputWrapLine& item = node->line;
    Free(nullptr, item.starts);
    item.nRows = len(*rows);
    item.starts = (int*)Alloc(nullptr, (int)sizeof(int) * item.nRows);
    memcpy(item.starts, rows->els, sizeof(int) * (size_t)item.nRows);
    item.indent = 0;
    item.validWidths = WidthRange::Empty();
    WrapSummarize(node);
}

bool InputHasStaleWrapLines(const InputState* s) {
    const InputWrapNode* root = s ? s->wrap.tree.root : nullptr;
    return root && root->minGeneration < s->wrap.generation;
}

bool InputHasStaleWrapLinesIn(const InputState* s, Selection lines) {
    if (!InputHasStaleWrapLines(s)) return false;
    int line = NextStaleWrapLine(s->wrap.tree.root, s->wrap.generation,
                                 lines.start, 0);
    return line >= 0 && line < lines.end;
}

int InputWrapStaleLines(InputState* s, PaintCtx* ctx, Selection lines,
                        double deadline) {
    InputWrapMap* m = &s->wrap;
    int end = std::min(lines.end, m->tree.LineCount());
    if (m->width <= 0 || !InputHasStaleWrapLinesIn(s, {lines.start, end})) {
        return lines.end;
    }
    WrapMeasure wm;
    wm.map = m;
    wm.ctx = ctx;
    if (m->spaceWidth <= 0) {
        m->spaceWidth = WrapCharWidthOf(&wm, ' ');
    }
    bool started = false;
    int line = NextStaleWrapLine(m->tree.root, m->generation, lines.start, 0);
    while (line >= 0 && line < end) {
        if (started && deadline >= 0 && TimeNow() >= deadline) {
            return line;
        }
        started = true;
        const InputWrapLine* item = m->tree.Line(line);
        bool keepsBreaks = item->generation >= m->fontGeneration &&
                           item->validWidths.Contains(m->width);
        if (keepsBreaks) {
            MarkWrapLine(m->tree.root, line, m->generation);
        } else {
            WrapMapReplaceLines(s, &wm, line, 1, 1);
        }
        line = NextStaleWrapLine(m->tree.root, m->generation, line + 1, 0);
    }
    return lines.end;
}

// Bring a map wrapped at its own width and font up to the current document:
// the lines the edit envelope covers, then the lines whose chips measured
// another width. A map that cannot say what changed is wrapped whole.
static void WrapMapCatchUp(InputState* s, PaintCtx* ctx) {
    InputWrapMap* m = &s->wrap;
    bool edited = m->docVersion != s->docVersion;
    SyncFontSpans(s, ctx);
    if (!edited && len(m->dirtyLines) == 0) {
        return;
    }
    // Inlay widths affect rows, while cached plain slice measurements still
    // describe the same text and font.
    if (edited) WidthCacheDrop(m);
    if (m->width <= 0 || (edited && (!m->hasEdit || m->editWhole))) {
        WrapMapRebuild(s, ctx);
        return;
    }
    WrapMeasure wm;
    wm.map = m;
    wm.ctx = ctx;
    const Vec<int>& lineStarts = InputLineStarts(s);
    int nNew = len(lineStarts);
    int nOld = m->tree.LineCount();
    int firstEdited = 0, lastEdited = -1;
    if (edited) {
        // The lines after the one the envelope ends on are the same lines
        // in both documents, so the old line it ended on is as far from the
        // old end as the new one is from the new end.
        int first = WrapLineOfOffset(lineStarts, m->editStart);
        int lastNew = WrapLineOfOffset(lineStarts, m->editNewEnd);
        int lastOld = nOld - (nNew - lastNew);
        if (lastOld < first || lastNew < first || lastOld >= nOld) {
            WrapMapRebuild(s, ctx);
            return;
        }
        WrapMapReplaceLines(s, &wm, first, lastOld - first + 1,
                            lastNew - first + 1);
        firstEdited = first;
        lastEdited = lastNew;
        WrapMapCaughtUp(s);
    }
    if (len(m->dirtyLines) > 1) {
        qsort(m->dirtyLines.els, (size_t)len(m->dirtyLines), sizeof(int),
              [](const void* a, const void* b) {
                  return *(const int*)a - *(const int*)b;
              });
    }
    int last = -1;
    for (int line : m->dirtyLines) {
        if (line >= 0 && line < nNew && line != last &&
            (line < firstEdited || line > lastEdited)) {
            WrapMapReplaceLines(s, &wm, line, 1, 1);
            last = line;
        }
    }
    VecClear(m->dirtyLines);
}

// A layout has owned the wrap: the column was measured, or a row was
// painted. prewrap stops there, and a soft-wrap-off editor that never
// built the map still has a row per logical line.
static bool InputWrapLaidOut(const InputState* s) {
    return s->contentBox.w > 0 || s->wrap.measuredWidth > 0 ||
           s->lastBounds.w > 0;
}

// A prewrap measurement has no layout to keep in sync. A whole replacement
// drops its rows so readers cannot use them before the first real layout.
static void DropProspectiveWrap(InputState* s) {
    InputWrapMap& wrap = s->wrap;
    if (!wrap.prospective || InputWrapLaidOut(s)) return;
    wrap.prospective = false;
    wrap.tree.Clear();
    wrap.totalRows = 0;
    wrap.valid = false;
    WidthCacheDrop(&wrap);
    WrapChecksDrop(&wrap);
}

InputDisplayMapRef InputDisplayMap(const InputState* s) {
    InputDisplayMapRef map;
    map.state = s;
    return map;
}

int InputWrapRowCount(InputDisplayMapRef map) {
    const InputState* s = map.state;
    if (!s) {
        return 0;
    }
    if (s->wrap.valid) {
        return s->wrap.totalRows;
    }
    if (InputWrapLaidOut(s)) {
        return RopeLinesLen(InputValue(s));
    }
    return 0;
}

void InputPrewrap(InputState* s, PaintCtx* ctx, float fontSize,
                  uint16_t fontWord, float width) {
    if (!s || InputWrapLaidOut(s)) {
        return;
    }
    // on_layout_changed(soft_wrap.then_some(width - RIGHT_MARGIN)).
    float wrapWidth = 0;
    if (s->softWrap) {
        wrapWidth = width - kEditorRightMargin;
        if (wrapWidth < 1) {
            wrapWidth = 1;
        }
    }
    InputUpdateWrapMap(s, ctx, wrapWidth, fontSize, fontWord);
    s->wrap.prospective = true;
}

void InputUpdateWrapMap(InputState* s, PaintCtx* ctx, float width,
                        float fontSize, uint16_t fontWord) {
    if (!s) {
        return;
    }
    InputWrapMap* m = &s->wrap;
    bool sameWidth = m->valid && m->width == std::max(width, 0.f);
    int tabSize = s->mode.tabSize > 0 ? s->mode.tabSize : 2;
    bool sameFont = m->valid && m->fontSize == fontSize &&
                    m->fontWord == fontWord && m->tabSize == tabSize &&
                    m->wrappingIndent == s->wrappingIndent;
    InputBeginWrapWidth(s, ctx, width, fontSize, fontWord);
    // The same width and font leave the lines still waiting to wrap to the
    // frames that wrap them. A new font wraps every line now, as set_font
    // does: an auto-grow field needs those rows in this frame.
    if (!sameWidth || !sameFont) {
        InputWrapStaleLines(s, ctx, {0, m->tree.LineCount()});
    }
}

void InputBeginWrapWidth(InputState* s, PaintCtx* ctx, float width,
                         float fontSize, uint16_t fontWord) {
    if (!s) {
        return;
    }
    InputWrapMap* m = &s->wrap;
    m->prospective = false;
    if (width < 0) {
        width = 0;
    }
    MeasureInlayWidths(s, ctx, fontSize, fontWord);
    // set_wrapping_indent re-wraps every line. set_font and set_wrap_width
    // leave lines whose breaks may change to InputWrapStaleLines. An edit or
    // a chip re-measured re-wraps the lines it touched.
    int tabSize = s->mode.tabSize > 0 ? s->mode.tabSize : 2;
    bool fontSame =
        m->valid && m->fontSize == fontSize && m->fontWord == fontWord;
    bool indentSame = m->valid && m->tabSize == tabSize &&
                      m->wrappingIndent == s->wrappingIndent;
    if (fontSame && indentSame && m->width == width) {
        WrapMapCatchUp(s, ctx);
        return;
    }
    // Both the old and the new width wrap. Edits are applied at the width the
    // rows were built for, then lines whose range misses the new width wait
    // to be measured again.
    // A whole replacement and the new gutter width arrive together when
    // laying out the editor. Build that document once at the new width.
    if (fontSame && indentSame && m->width > 0 && width > 0 && !m->editWhole) {
        WrapMapCatchUp(s, ctx);
        m->width = width;
        if (!m->tree.ContainsWidth(width)) {
            m->generation++;
        }
        return;
    }
    // begin_font: a wrapped text that has been laid out keeps its rows as
    // estimates. Text that is not wrapped, or has had no layout yet, is
    // updated at once below.
    if (!fontSame && indentSame && m->valid && m->width > 0 && width > 0 &&
        m->tree.LineCount() > 0 && !m->editWhole) {
        WrapMapCatchUp(s, ctx);
        WidthCacheDrop(m);
        WrapChecksDrop(m);
        m->fontSize = fontSize;
        m->fontWord = fontWord;
        m->spaceWidth = 0;
        SyncFontSpans(s, ctx);
        m->generation++;
        m->fontGeneration = m->generation;
        if (m->width != width) {
            m->width = width;
            if (!m->tree.ContainsWidth(width)) {
                m->generation++;
            }
        }
        return;
    }
    // begin_wrap_width with the text prepared but never wrapped: its rows are
    // estimated from the length of each line until the line is wrapped.
    bool unwrapped =
        width > 0 && (m->valid ? fontSame && indentSame && m->width <= 0
                               : m->tree.LineCount() == 0);
    WidthCacheDrop(m);
    WrapChecksDrop(m);
    m->width = unwrapped ? 0 : width;
    m->fontSize = fontSize;
    m->fontWord = fontWord;
    m->tabSize = tabSize;
    m->wrappingIndent = s->wrappingIndent;
    m->spaceWidth = 0;
    SyncFontSpans(s, ctx);
    WrapMapRebuild(s, ctx);
    m->fontGeneration = m->generation;
    if (!unwrapped) {
        return;
    }
    // About how many bytes of text fill a row: the width of `0` stands for a
    // character's.
    WrapMeasure wm;
    wm.map = m;
    wm.ctx = ctx;
    float charWidth = WrapCharWidthOf(&wm, '0');
    int bytesPerRow = charWidth > 0 && width / charWidth < 1e9f
                          ? std::max(1, (int)(width / charWidth))
                          : INT_MAX;
    m->width = width;
    // The unwrapped text kept no line items, so they are made here.
    static const int kFirstRow = 0;
    int lines = len(InputLineStarts(s));
    for (int line = 0; line < lines; line++) {
        m->tree
            .Insert(line, &kFirstRow, 1, 0, WidthRange::Empty(), m->generation);
    }
    EstimateWrapLines(m->tree.root, InputValue(s), InputLineStarts(s), 0,
                      bytesPerRow, &wm.rows);
    m->totalRows = m->tree.RowCount();
    m->estimates++;
    m->generation++;
}

// How long a frame may spend wrapping after a wrap width or font change. The
// lines on screen are wrapped even past it, and the lines off screen one at
// least.
static double gWrapBudget = 0.004;

double InputSetWrapBudget(double seconds) {
    double was = gWrapBudget;
    gWrapBudget = seconds;
    return was;
}

// The text at the top of the viewport, to keep it there while rows above
// change.
struct ScrollAnchor {
    // Buffer line and byte offset where the first visible row starts.
    int line = 0;
    int offset = 0;
    // How far the viewport is scrolled past the top of that row.
    double pastRowTop = 0;
};

// False while an explicit scroll waits to be applied: that scroll decides
// where the viewport goes.
static bool InputScrollAnchor(const InputState* s, float lineH,
                              ScrollAnchor* out) {
    if (s->hasDeferredScroll || lineH <= 0) return false;
    InputDisplayMapRef map = InputDisplayMap(s);
    int rows = InputDisplayRowCount(map);
    if (rows == 0) return false;
    double top = std::max(0., s->scrollY);
    int row = (int)std::min(floor(top / lineH), (double)(rows - 1));
    BufferPoint point = InputDisplayToBufferPoint(map, {row, 0});
    out->line = point.line;
    out->offset = InputLineStartOffset(s, point.line) + point.col;
    out->pastRowTop = top - (double)row * lineH;
    return true;
}

// Scroll so that the anchor's text is at the top of the viewport again.
static void InputRestoreScrollAnchor(InputState* s, const ScrollAnchor& anchor,
                                     float lineH) {
    int row = InputOffsetToDisplayRow(InputDisplayMap(s), anchor.offset);
    double y = (double)row * lineH + anchor.pastRowTop;
    double delta = y - s->scrollY;
    if (fabs(delta) <= DBL_EPSILON) return;
    s->scrollY = y;
    // The text didn't move, so a resize that owned the scroll still owns it.
    s->caretGeomScrollY += delta;
    s->caretGeomY += delta;
}

static double InputOffsetDisplayY(const InputState* s, int offset, float lineH);
static void InputScrollToCaretWithPaddingF64(InputState* s, float caretX,
                                             double caretY, InputMoveDir dir,
                                             InputScrollPadding padding);

// Lines above a reveal's target that still wait to be wrapped hold their old
// row counts, and the frame that applies the scroll wraps more of them before
// it, so the row would be off by the difference. Wrap them now: the target's
// row is then exact (#5052). Rust does it when the scroll is asked for, where
// this port has no paint context to measure with.
static void InputRevealWrapped(InputState* s, PaintCtx* ctx, int offset,
                               float width, float fontSize, uint16_t fontWord,
                               float lineH) {
    ScrollAnchor anchor;
    bool anchored = InputScrollAnchor(s, lineH, &anchor);
    InputBeginWrapWidth(s, ctx, width, fontSize, fontWord);
    offset = std::min(offset, len(InputValue(s)));
    int row = InputOffsetToPoint(s, offset).row;
    InputWrapStaleLines(s, ctx, {0, row + 1});
    if (anchored) {
        InputRestoreScrollAnchor(s, anchor, lineH);
    }
    // The reveal is clamped to the document's height.
    s->contentH = DisplayRowDocY(s, InputLinesLen(s), lineH);
    InputScrollToCaretWithPaddingF64(
        s, -1, InputOffsetDisplayY(s, offset, lineH), InputMoveDir::None,
        s->revealAfterWrapEdge ? InputScrollPadding::SurroundingLines
                               : InputScrollPadding::Minimal);
}

// Wrap the text at `width` for this frame. The lines on screen are wrapped at
// once, the others while what they left of the budget lasts: first a screen
// below and above, then the rest. Lines not wrapped yet keep their old rows,
// and the text at the top of the viewport stays there while rows above it
// change.
//
// An auto grow field wraps every line at once: its height depends on their
// rows.
static void InputWrapForFrame(InputState* s, Window* win, float width,
                              float fontSize, uint16_t fontWord, float lineH,
                              float viewH) {
    PaintCtx* ctx = win ? &win->paint : nullptr;
    InputWrapMap* m = &s->wrap;
    int reveal = s->revealAfterWrap;
    s->revealAfterWrap = -1;
    if (s->mode.kind == LayoutModeKind::AutoGrow) {
        InputUpdateWrapMap(s, ctx, width, fontSize, fontWord);
        return;
    }
    if (reveal >= 0) {
        InputRevealWrapped(s, ctx, reveal, width, fontSize, fontWord, lineH);
    }
    InputBeginWrapWidth(s, ctx, width, fontSize, fontWord);
    if (!InputHasStaleWrapLines(s)) {
        return;
    }
    // The budget counts the lines on screen too, so that a frame's wrapping
    // stays near it.
    double deadline = TimeNow() + gWrapBudget;
    // The scroll offset was set for the last frame's line height, which a new
    // font size changes: find the anchor with that height, then scale how far
    // it is into its row. A font size of 0 leaves no height to scale from.
    float lastLineH =
        s->caretGeomValid && s->caretGeomLineH > 0 ? s->caretGeomLineH : lineH;
    if (lastLineH <= 0) {
        lastLineH = lineH;
    }
    ScrollAnchor anchor;
    bool anchored = InputScrollAnchor(s, lastLineH, &anchor);
    if (anchored && lastLineH > 0 && lineH > 0) {
        anchor.pastRowTop *= (double)(lineH / lastLineH);
    }
    InputDisplayMapRef map = InputDisplayMap(s);
    int lineCount = m->tree.LineCount();
    int first = anchored ? anchor.line : 0;
    // The anchor's line may start above the viewport.
    int rowsAbove =
        anchored ? std::max(0, InputOffsetToDisplayRow(map, anchor.offset) -
                                   InputBufferLineDisplayRow(map, first))
                 : 0;
    // Rows without a height would fit in any number.
    int screenRows = lineH > 0 ? (int)(viewH / lineH) + 1 : 1;
    int rows = 0;
    int end = first;
    while (end < lineCount && rows < rowsAbove + screenRows) {
        InputWrapStaleLines(s, ctx, {end, end + 1});
        Selection shown;
        if (InputBufferLineDisplayRows(map, end, &shown)) {
            rows += shown.end - shown.start;
        }
        // Lines hidden by a fold aren't on screen: they wait like the others.
        end = InputNextVisibleLine(map, end);
    }
    int margin = std::max(1, end - first);
    const Selection ranges[] = {{end, std::min(end + margin, lineCount)},
                                {std::max(0, first - margin), first},
                                {first, lineCount},
                                {0, first}};
    for (const Selection& lines : ranges) {
        // A range cut short by the deadline ends the frame's wrapping; a
        // range done gives way to the next. Every frame wraps a line at
        // least.
        if (InputWrapStaleLines(s, ctx, lines, deadline) < lines.end) {
            break;
        }
    }
    if (InputHasStaleWrapLines(s) && win) {
        WindowRequestAnimationFrame(win);
    }
    if (anchored) {
        InputRestoreScrollAnchor(s, anchor, lineH);
    }
}

// The map as of the current document. An edit since the element last built
// it re-wraps the lines it touched, at the width and font the map last had.
static const InputWrapMap* WrapMapOf(const InputState* s, PaintCtx* ctx) {
    if (!s || !s->softWrap || !InputIsMultiLine(s)) {
        return nullptr;
    }
    const InputWrapMap* m = &s->wrap;
    if (!m->valid || m->width <= 0) {
        return nullptr;
    }
    InputState* ms = const_cast<InputState*>(s);
    if (m->wrappingIndent != s->wrappingIndent) {
        ms->wrap.wrappingIndent = s->wrappingIndent;
        SyncFontSpans(ms, ctx);
        WrapMapRebuild(ms, ctx);
    } else {
        WrapMapCatchUp(ms, ctx);
    }
    return m;
}

int InputWrapRows(const InputState* s, int line, const int** starts,
                  float* indent) {
    static const int kZero = 0;
    const InputWrapMap* m = WrapMapOf(s, nullptr);
    if (!m || line < 0 || line >= m->tree.LineCount()) {
        if (starts) {
            *starts = &kZero;
        }
        if (indent) {
            *indent = 0;
        }
        return 1;
    }
    const InputWrapLine& item = *m->tree.Line(line);
    if (starts) {
        *starts = item.starts;
    }
    if (indent) {
        *indent = item.indent;
    }
    return item.nRows;
}

struct EditorSpacerRun {
    Spacer spacer;
    int ordinal = 0;
    int prefix = 0;
    int displayStart = 0;
};

struct EditorSpacers {
    SpacerProvider provider;
    Vec<EditorSpacerRun> runs;
    uint64_t askedAt = 0;
    uint64_t revision = 0;
    bool asked = false;
    int total = 0;
};

static uint64_t InputRowsVersion(InputDisplayMapRef map) {
    const InputState* s = map.state;
    if (!s) return 0;
    WrapMapOf(s, nullptr);
    uint64_t changes = s->docVersion + s->folds.version + s->wrap.wrappedLines +
                       s->wrap.estimates;
    return (changes << 2) | (s->softWrap ? 1u : 0u) |
           (LayoutModeIsFolding(s->mode) ? 2u : 0u);
}

uint64_t InputDisplayMapVersion(InputDisplayMapRef map) {
    return InputRowsVersion(map) +
           (map.state && map.state->spacers ? map.state->spacers->revision : 0);
}

void InputSetSpacerProvider(InputState* s, SpacerProvider provider, App* app,
                            Window* win) {
    if (!s || (!s->spacers && !provider.query)) return;
    if (!s->spacers) s->spacers = new (std::nothrow) EditorSpacers;
    if (!s->spacers) return;
    s->spacers->provider = provider;
    InputRefreshSpacers(s, app, win);
}

void InputRefreshSpacers(InputState* s, App* app, Window* win) {
    if (s && s->spacers) {
        s->spacers->asked = false;
        Notify(app, win);
    }
}

static int SpacerRowsTotal(const InputState* s) {
    return s && s->spacers ? s->spacers->total : 0;
}

static int SpacerRunAtLine(const EditorSpacers* data, int line) {
    int lo = 0;
    int hi = len(data->runs);
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (data->runs[mid].spacer.line < line)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

static int SpacerRowsBeforeLine(const InputState* s, int line) {
    const EditorSpacers* data = s->spacers;
    if (!data || data->total == 0) return 0;
    int at = SpacerRunAtLine(data, line);
    return at == len(data->runs) ? data->total : data->runs[at].prefix;
}

static int SpacerRowsAboveLine(const InputState* s, int line) {
    const EditorSpacers* data = s->spacers;
    if (!data || data->total == 0) return 0;
    int rows = 0;
    for (int i = SpacerRunAtLine(data, line); i < len(data->runs); i++) {
        const Spacer& spacer = data->runs[i].spacer;
        if (spacer.line != line || !spacer.above) break;
        rows += spacer.rows;
    }
    return rows;
}

static const EditorSpacerRun* SpacerRunAtRow(const InputState* s, int row) {
    const EditorSpacers* data = s ? s->spacers : nullptr;
    if (!data || data->total == 0) return nullptr;
    int lo = 0;
    int hi = len(data->runs);
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        const EditorSpacerRun& run = data->runs[mid];
        if (row < run.displayStart)
            hi = mid;
        else if (row >= run.displayStart + run.spacer.rows)
            lo = mid + 1;
        else
            return &run;
    }
    return nullptr;
}

bool InputIsSpacerRow(InputDisplayMapRef map, int row) {
    return SpacerRunAtRow(map.state, row) != nullptr;
}

static int InputPreparedBufferLines(const InputState* s) {
    // An unwrapped editor can ask its provider before its first frame has
    // published the viewport bounds.
    bool preparingSpacers = s && s->spacers && s->spacers->asked;
    return preparingSpacers || InputWrapRowCount(InputDisplayMap(s)) > 0
               ? InputLinesLen(s)
               : 0;
}

static int InputTextRowsAbove(const InputState* s, int line) {
    const InputWrapMap* wrap = WrapMapOf(s, nullptr);
    auto above = [wrap](int row) {
        return !wrap ? row
                     : (row >= wrap->tree.LineCount()
                            ? wrap->totalRows
                            : wrap->tree.RowsAbove(row));
    };
    int visible = above(line);
    if (!LayoutModeIsFolding(s->mode)) return visible;
    // Folds retain both endpoints. The closed ranges can overlap, so
    // subtract each hidden wrap row once, even before the next layout.
    int past = 0;
    for (const FoldRange& fold : s->folds.folded) {
        if (fold.startLine >= line - 1) break;
        int first = std::max(past, fold.startLine + 1);
        int end = std::min(line, fold.endLine);
        if (first < end) {
            visible -= above(end) - above(first);
            past = end;
        }
    }
    return visible;
}

static int InputDisplayBlockStart(const InputState* s, int line) {
    return InputTextRowsAbove(s, line) + SpacerRowsBeforeLine(s, line);
}

static void PrepareEditorSpacers(Ctx* cx, InputState* s, int lines) {
    EditorSpacers* data = s->spacers;
    if (!data) return;
    uint64_t version = InputRowsVersion(InputDisplayMap(s));
    if (data->asked && data->askedAt == version) return;
    data->asked = true;
    data->askedAt = version;
    ArenaVec<Spacer> requested;
    if (data->provider.query) {
        data->provider.query(s, {0, lines}, cx->app, cx->a, &requested,
                             data->provider.data);
    }
    Vec<EditorSpacerRun> runs;
    int rowLimit = INT_MAX - InputTextRowsAbove(s, lines);
    int total = 0;
    for (int i = 0; i < len(requested); i++) {
        Spacer spacer = requested[i];
        if (spacer.rows <= 0 || spacer.line < 0 || spacer.line >= lines ||
            (LayoutModeIsFolding(s->mode) &&
             FoldMapLineHidden(&s->folds, spacer.line)))
            continue;
        spacer.rows = std::min(spacer.rows, rowLimit - total);
        if (spacer.rows <= 0) break;
        VecAppend(runs, EditorSpacerRun{spacer, i});
        total += spacer.rows;
    }
    if (len(runs) > 1) {
        qsort(runs.els, (size_t)len(runs), sizeof(EditorSpacerRun),
              [](const void* lhs, const void* rhs) {
                  const auto& a = *(const EditorSpacerRun*)lhs;
                  const auto& b = *(const EditorSpacerRun*)rhs;
                  if (a.spacer.line != b.spacer.line)
                      return a.spacer.line < b.spacer.line ? -1 : 1;
                  if (a.spacer.above != b.spacer.above)
                      return a.spacer.above ? -1 : 1;
                  return a.ordinal - b.ordinal;
              });
    }
    int prefix = 0;
    bool equal = len(runs) == len(data->runs);
    for (int i = 0; i < len(runs); i++) {
        auto& run = runs[i];
        const auto& spacer = run.spacer;
        run.prefix = prefix;
        run.displayStart =
            InputTextRowsAbove(s, spacer.line + !spacer.above) + prefix;
        prefix += spacer.rows;
        if (equal) {
            const auto& old = data->runs[i];
            equal = old.displayStart == run.displayStart &&
                    old.spacer.line == spacer.line &&
                    old.spacer.above == spacer.above &&
                    old.spacer.rows == spacer.rows &&
                    old.spacer.hasBackground == spacer.hasBackground &&
                    (!spacer.hasBackground ||
                     RgbaEq(old.spacer.background, spacer.background));
        }
    }
    if (!equal) {
        data->runs = std::move(runs);
        data->total = total;
        data->revision += 4;
    }
}

static void AppendEditorSpacers(Ctx* cx, El* column, const InputState* s,
                                int line, bool above, float lineH) {
    const EditorSpacers* data = s->spacers;
    if (!data || data->total == 0) return;
    for (int i = SpacerRunAtLine(data, line); i < len(data->runs); i++) {
        const Spacer& sp = data->runs[i].spacer;
        if (sp.line != line) break;
        if (sp.above != above) continue;
        El* blank = Div(cx->a)->W(kFill)->Shrink0()->H(sp.rows * lineH);
        if (sp.hasBackground) blank->Bg(sp.background);
        column->Child(blank);
    }
}

int InputDisplayRowCount(InputDisplayMapRef map) {
    const InputState* s = map.state;
    int lines = InputPreparedBufferLines(s);
    return lines > 0 ? InputDisplayBlockStart(s, lines) : 0;
}

bool InputBufferLineDisplayRows(InputDisplayMapRef map, int line,
                                Selection* rows) {
    const InputState* s = map.state;
    if (line < 0 || line >= InputPreparedBufferLines(s)) return false;
    Selection span = {InputTextRowsAbove(s, line),
                      InputTextRowsAbove(s, line + 1)};
    if (span.IsEmpty()) return false;
    int offset = SpacerRowsBeforeLine(s, line) + SpacerRowsAboveLine(s, line);
    span.start += offset;
    span.end += offset;
    if (rows) *rows = span;
    return true;
}

int InputNextVisibleLine(InputDisplayMapRef map, int line) {
    const InputState* s = map.state;
    int count = InputPreparedBufferLines(s);
    int next = line + 1;
    if (!s || next >= count) {
        return count;
    }
    if (!LayoutModeIsFolding(s->mode)) {
        return next;
    }
    while (next < count && FoldMapLineHidden(&s->folds, next)) {
        next++;
    }
    return next;
}

int InputBufferLineDisplayRow(InputDisplayMapRef map, int line) {
    const InputState* s = map.state;
    if (line < 0 || line >= InputPreparedBufferLines(s)) return 0;
    Selection span = {};
    if (InputBufferLineDisplayRows(map, line, &span)) return span.start;
    if (SpacerRowsTotal(s) > 0) {
        FoldMapRebuild(const_cast<FoldMap*>(&s->folds), InputLinesLen(s));
        int visible = FoldMapNearestVisibleLine(&s->folds, line);
        if (InputBufferLineDisplayRows(map, visible, &span)) {
            return span.end - 1;
        }
    }
    return std::max(0, InputTextRowsAbove(s, line) - 1);
}

int InputDisplayRowBufferLine(InputDisplayMapRef map, int row) {
    if (row < 0 || row >= InputDisplayRowCount(map)) return 0;
    int lo = 0;
    int hi = InputPreparedBufferLines(map.state);
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (InputDisplayBlockStart(map.state, mid + 1) <= row) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

static int NearestTextDisplayRow(InputDisplayMapRef map, int row, bool down) {
    const int total = InputDisplayRowCount(map);
    auto walk = [&](int at, bool forward) {
        while (const auto* run = SpacerRunAtRow(map.state, at)) {
            at = forward ? run->displayStart + run->spacer.rows
                         : run->displayStart - 1;
        }
        return at;
    };
    int text = walk(row, down);
    return text >= 0 && text < total ? text : walk(row, !down);
}

void InputSetWrappingIndent(InputState* s, App* app, Window* win,
                            WrappingIndent indent) {
    if (!s) {
        return;
    }
    s->wrappingIndent = indent == WrappingIndent::Same ? 1 : 0;
    Notify(app, win);
}

// The visual row of a line holding `local`: the last row starting at or
// before it, or, at a soft-wrap boundary with the line-end affinity, the
// row that boundary ends.
static int WrapRowOfOffset(const int* starts, int nRows, int local,
                           bool lineEndAffinity) {
    int k = nRows - 1;
    while (k > 0 && starts[k] > local) {
        k--;
    }
    if (lineEndAffinity && k > 0 && starts[k] == local) {
        k--;
    }
    return k;
}

static DisplayPoint InputBufferToDisplayPointWithAffinity(
    InputDisplayMapRef map, BufferPoint point, bool lineEndAffinity) {
    int lines = InputPreparedBufferLines(map.state);
    if (lines <= 0) return {};
    int line = ClampI(point.line, 0, lines - 1);
    Selection display = {};
    if (!InputBufferLineDisplayRows(map, line, &display)) {
        return {InputBufferLineDisplayRow(map, line), 0};
    }
    const int* starts = nullptr;
    int count = InputWrapRows(map.state, line, &starts, nullptr);
    Str source = InputSliceLine(map.state, line);
    int col =
        RopeClipOffset(source, ClampI(point.col, 0, len(source)), Bias::Left);
    int row = WrapRowOfOffset(starts, count, col, lineEndAffinity);
    return {display.start + row, col - starts[row]};
}

DisplayPoint InputBufferToDisplayPoint(InputDisplayMapRef map,
                                       BufferPoint point) {
    return InputBufferToDisplayPointWithAffinity(map, point, false);
}

BufferPoint InputDisplayToBufferPoint(InputDisplayMapRef map,
                                      DisplayPoint point) {
    int line = InputDisplayRowBufferLine(map, point.row);
    Selection display = {};
    if (!InputBufferLineDisplayRows(map, line, &display)) return {};
    int row = ClampI(point.row, display.start, display.end - 1) - display.start;
    Str source = InputSliceLine(map.state, line);
    const int* starts = nullptr;
    int count = InputWrapRows(map.state, line, &starts, nullptr);
    int last = row + 1 < count ? starts[row + 1] : len(source);
    int col = starts[row] + ClampI(point.col, 0, last - starts[row]);
    return {line, RopeClipOffset(source, col, Bias::Left)};
}

int InputOffsetToDisplayRow(InputDisplayMapRef map, int offset,
                            bool lineEndAffinity) {
    if (!map.state) return 0;
    RopePoint point = InputOffsetToPoint(map.state, offset);
    return InputBufferToDisplayPointWithAffinity(map, {point.row, point.column},
                                                 lineEndAffinity)
        .row;
}

int InputDisplayRowColumnToOffset(InputDisplayMapRef map, int row, int column) {
    int rows = InputDisplayRowCount(map);
    if (rows == 0) return 0;
    if (row < 0 || row >= rows) {
        row = InputBufferLineDisplayRow(map, 0);
    }
    BufferPoint point = InputDisplayToBufferPoint(map, {row, column});
    return InputLineStartOffset(map.state, point.line) + point.col;
}

// layout_cursors, for the cursors other than the active one: the part of each
// selection that falls inside this row and each caret that lands on it, as
// offsets into the row. A caret on a soft-wrap boundary opens the next row
// unless this is its line's last. The lists live in the frame arena.
static void RowExtraCursors(Arena* a, El* el, const InputState* state,
                            const InputEditorStyle& style, int start, int len,
                            bool caret, bool lastRow, bool showSel,
                            const int* tabMap) {
    int n = state->extraCursors.len;
    auto* sels = (Selection*)Alloc(a, n * (int)sizeof(Selection));
    auto* carets = (int*)Alloc(a, n * (int)sizeof(int));
    if (!sels || !carets) {
        return;
    }
    int nSels = 0;
    int nCarets = 0;
    for (int i = 0; i < n; i++) {
        const CursorSelection& c = state->extraCursors[i];
        int lo = c.range.start - start;
        int hi = c.range.end - start;
        if (lo < 0) {
            lo = 0;
        }
        if (hi > len) {
            hi = len;
        }
        if (showSel && !c.IsEmpty() && lo < hi) {
            sels[nSels++] = Selection{MapTabOff(tabMap, len, lo),
                                      MapTabOff(tabMap, len, hi)};
        }
        int cur = c.Cursor();
        if (caret && cur >= start && cur <= start + len &&
            (lastRow || cur < start + len)) {
            carets[nCarets++] = MapTabOff(tabMap, len, cur - start);
        }
    }
    if (nSels > 0) {
        if (el->selLo < 0) {
            // No active selection on this row set the wash colour.
            el->SelRange(-1, -1, style.selection);
        }
        el->ExtraSelRanges(sels, nSels);
    }
    if (nCarets > 0) {
        el->ExtraCarets(carets, nCarets, style.caret);
    }
}

Str InputMaskedText(Arena* a, Str text) {
    int chars = Utf8CharCount(text);
    char* dots = (char*)Alloc(a, chars * 3 + 1);
    int n = 0;
    for (int i = 0; i < chars; i++) {
        memcpy(dots + n, "\xE2\x80\xA2", 3); // U+2022 BULLET
        n += 3;
    }
    dots[n] = 0;
    return Str(dots, n);
}

// A byte offset into the text, in the bullets that stand in for it: three
// bytes per character, so the caret and the selection land between bullets.
static int MaskedOffset(Str text, int off) {
    int n = off < len(text) ? off : len(text);
    return n > 0 ? Utf8CharCount(Str(text.s, n)) * 3 : 0;
}

// The way back, from the bullets to the text.
static int UnmaskedOffset(Str text, int off) {
    int hit = 0;
    for (int i = 0; i < off / 3 && hit < len(text); i++) {
        uint32_t cp = 0;
        int n = Utf8At(text, hit, &cp);
        hit += n > 0 ? n : 1;
    }
    return hit;
}

struct TokenClick {
    InputState* state = nullptr;
    App* app = nullptr;
    Window* win = nullptr;
    int start = 0;
    int end = 0;
};

static void OnTokenChipClick(TokenClick* p) {
    if (!p || !p->state) {
        return;
    }
    InputSetSelectedRange(p->state, p->app, p->win, p->start, p->end);
    InlineTokenStore* store = p->state->tokens;
    if (!store || !store->click || p->state->disabled) {
        return;
    }
    InlineTokenClickEvent ev = {};
    ev.span.start = p->start;
    ev.span.end = p->end;
    if (const Vec<InlineTokenSpan>* spans = InputTokens(p->state)) {
        for (int i = 0; i < len(spans); i++) {
            if ((*spans)[i].start == p->start) {
                ev.span = (*spans)[i];
                break;
            }
        }
    }
    Ctx cx = {};
    cx.app = p->app;
    cx.win = p->win;
    if (p->win) {
        cx.a = p->win->frameArena;
    }
    store->click(&ev, &cx, store->clickUser);
}

struct TokenHover {
    InputState* state = nullptr;
    int start = 0;
    // The chip's laid-out box, which is also the token_bounds slot.
    const Bounds* bounds = nullptr;
    InlineToken token = {};
};

// The chip's on_hover. Hover never selects or edits; it only reports
// presence so the application can show a tooltip or run custom logic.
static void OnTokenChipHover(void*, Ctx* cx, const void* event, int64_t arg) {
    TokenHover* p = (TokenHover*)(intptr_t)arg;
    const HoverEvent* ev = (const HoverEvent*)event;
    if (!p || !p->state || !ev) {
        return;
    }
    InlineTokenStore* store = p->state->tokens;
    if (!store || !store->hover) {
        return;
    }
    // Anchor to the real laid-out token rect, not the range-to-bounds guess:
    // a token at a soft-wrap boundary would otherwise report a zero or
    // negative width or a two-row height. Exits use entry geometry even if
    // an earlier callback removed the token and its current bounds.
    Bounds bounds = ev->hovered && p->bounds ? *p->bounds : Bounds{};
    InlineTokenHoverEvent hover;
    if (InputTokenHover(p->state, p->start, bounds, ev->hovered, &p->token,
                        &hover)) {
        // The listener may write the field, so the store is read first.
        InlineTokenHoverListener listener = store->hover;
        void* user = store->hoverUser;
        listener(&hover, cx, user);
    }
}

// The exits of tokens that are no longer where they were hovered: removed,
// replaced, scrolled out of the rows that were built, masked or disabled.
// Rust reconciles in prepaint_tokens against the rows it just placed; the
// rows here are elements built before layout, so this runs as a field starts
// building its rows and reads the ones the last build placed.
static void ReconcileTokenHovers(Ctx* cx, InputState* state) {
    InlineTokenStore* store = state->tokens;
    if (!store) {
        return;
    }
    InlineTokenHoverEvent exit;
    while (InputReconcileTokenHover(state, &exit)) {
        InlineTokenHoverListener listener = store->hover;
        void* user = store->hoverUser;
        if (!listener) {
            break;
        }
        listener(&exit, cx, user);
        store = state->tokens;
        if (!store) {
            return;
        }
    }
    InputTokenBoundsClear(state);
}

// What Input and Textarea both do before building rows: settle the token
// hovers the last build left, and resolve the projected style against the
// theme.
static InputEditorStyle InputBeginRender(Ctx* cx, InputState* state,
                                         const InputEditorStyle& projected) {
    ReconcileTokenHovers(cx, state);
    if (cx->win && cx->self.IsValid() && !LayoutInScratchPass()) {
        state->imeRenderOwner = cx->self;
    }
    const BaseTheme& theme = base_theme::Theme::Global(cx->app);
    InputEditorStyle style = InputEditorStyleResolve(projected, theme.tokens);
    // element.rs dim: a disabled field fades its own text, placeholder,
    // caret and selection. The UI frame fades the fill and the border.
    if (state && state->disabled) {
        style.foreground = RgbaOpacity(style.foreground, 0.5f);
        style.mutedForeground = RgbaOpacity(style.mutedForeground, 0.5f);
        style.caret = RgbaOpacity(style.caret, 0.5f);
        style.selection = RgbaOpacity(style.selection, 0.5f);
    }
    return style;
}

static El* TokenChip(Ctx* cx, InputState* state, const InlineTokenSpan& span,
                     const Selection& sel, float lineH,
                     const InputEditorStyle& style, float font,
                     bool placed = false) {
    Arena* a = cx->a;
    InlineTokenContext ctx = {};
    ctx.span = span;
    ctx.selected = sel.start < span.end && span.start < sel.end;
    ctx.disabled = state->disabled;
    ctx.readonly = state->readonly;
    ctx.lineHeight = lineH > 0 ? lineH : kInputLineH;
    // token_context's width: the text column, the bounds less RIGHT_MARGIN
    // (a wrapping editor's is its wrap width). Not the run the field last
    // bound, which in a token row is whichever text piece painted last.
    float avail = state->wrap.width > 0 && InputIsMultiLine(state)
                      ? state->wrap.width
                      : state->viewW - kEditorRightMargin;
    ctx.availableWidth = avail > 1 ? avail : kFill;
    El* chip = nullptr;
    InlineTokenStore* store = state->tokens;
    if (store && store->renderer) {
        chip = store->renderer(cx, &ctx, store->rendererUser);
    }
    if (!chip) {
        chip = Div(a)
                   ->FlexRow()
                   ->ItemsCenter()
                   ->H(ctx.lineHeight)
                   ->Child(TextEl(a, span.token.label));
    }
    chip->Shrink0();
    // The chip is drawn inside the editor, under the editor's text style:
    // what it names no size or colour of itself takes the editor's.
    if (chip->style.fontSize <= 0) {
        chip->Font(font);
    }
    if (!chip->style.hasColor) {
        chip->Fg(style.foreground);
    }
    if (state->disabled) {
        return chip;
    }
    TokenClick* click = ArenaNew<TokenClick>(a);
    click->state = state;
    click->app = cx->app;
    click->win = cx->win;
    click->start = span.start;
    click->end = span.end;
    chip->OnClick(MkFunc0(&OnTokenChipClick, click))->StopClick();
    if (!placed) {
        return chip;
    }
    Bounds* slot = InputTokenBoundsSlot(state, span.start);
    if (slot) {
        chip->BoundsOut(slot);
    }
    if (store && store->hover) {
        // Preserve interaction state only for the same token occurrence:
        // a replacement, or a token whose hover was dropped under a still
        // pointer, starts fresh.
        chip->PathClick(StrDup(
            a, fmt("inline-token-%d-%s-%s-%s-%u", span.start, span.token.id,
                   span.token.text, span.token.label, store->hoverEpoch)));
        TokenHover* hover = ArenaNew<TokenHover>(a);
        hover->state = state;
        hover->start = span.start;
        hover->bounds = slot;
        hover->token.id = StrDup(a, span.token.id);
        hover->token.text = StrDup(a, span.token.text);
        hover->token.label = StrDup(a, span.token.label);
        // Bound to the view that is rendering, which is what keeps the
        // listener from outliving the field; the payload is this frame's.
        Listener l;
        l.SetFn((ListenerArgFn)&OnTokenChipHover);
        l.view = cx->self;
        l.arg = (int64_t)(intptr_t)hover;
        l.SetArgBound();
        chip->OnHover(l);
    }
    return chip;
}

// measure_tokens: every inline token's chip laid out on its own at the line
// height, which is the width the wrapper reserves for it (at most the wrap
// width, at least a pixel). Rust keys its cache on the font, the width, the
// line height and the document revision and measures again when one moved;
// a new measure re-wraps the document.
static void MeasureTokenWidths(Ctx* cx, InputState* state,
                               const InputEditorStyle& style, float font,
                               float lineH, float width) {
    InputWrapMap* m = &state->wrap;
    const Vec<InlineTokenSpan>* spans =
        InputTokensVisible(state) ? InputTokens(state) : nullptr;
    int n = spans ? len(spans) : 0;
    if (n == 0) {
        if (len(m->tokenWidths) > 0) {
            VecClear(m->tokenWidths);
            m->valid = false;
        }
        return;
    }
    if (!cx->win) {
        return;
    }
    uint32_t fontBits = 0, widthBits = 0, lineBits = 0;
    memcpy(&fontBits, &font, sizeof(fontBits));
    memcpy(&widthBits, &width, sizeof(widthBits));
    memcpy(&lineBits, &lineH, sizeof(lineBits));
    uint64_t key = state->docVersion * 1000003u;
    key = (key ^ fontBits) * 1000003u;
    key = (key ^ widthBits) * 1000003u;
    key = (key ^ lineBits) * 1000003u;
    key ^= (uint64_t)n;
    // Everything when the key moved; otherwise the chips on the lines in
    // view, which is where a renderer drawing at another width shows.
    bool all = key != m->tokenKey || len(m->tokenWidths) != n;
    Selection visible = {0, 0};
    if (!all) {
        float viewH = state->viewH > 0 ? state->viewH : 600.f;
        double top = state->scrollY - viewH;
        double bottom = state->scrollY + 2 * viewH;
        int lines = InputLinesLen(state);
        double at = 0;
        visible = {-1, len(InputValue(state))};
        for (int i = 0; i < lines; i++) {
            double h = DisplayLineH(state, i, lineH);
            if (visible.start < 0 && at + h > top) {
                visible.start = InputLineStartOffset(state, i);
            }
            if (at > bottom) {
                visible.end = InputLineStartOffset(state, i);
                break;
            }
            at += h;
        }
        if (visible.start < 0) {
            visible.start = 0;
        }
    }
    // set_inline_metrics: only the lines whose chips came out another width
    // wrap again. When the chips are not the ones measured last -- one was
    // added or removed -- every chip's line does, which is a line per token.
    Vec<float> was;
    bool sameChips = len(m->tokenWidths) == n;
    bool wraps = state->softWrap && InputIsMultiLine(state);
    if (!sameChips && m->docVersion == state->docVersion) {
        // A token went or came with no edit to say where -- an association
        // undone, say -- so the line that lost a chip is not known.
        m->valid = false;
    }
    if (all) {
        if (sameChips) {
            VecAppendVec(was, m->tokenWidths);
        }
        VecClear(m->tokenWidths);
        if (VecAppendBlanks(m->tokenWidths, n)) {
            for (int i = 0; i < n; i++) {
                m->tokenWidths[i] = 0;
            }
        }
    }
    Selection none = {};
    for (int i = 0; i < n && i < len(m->tokenWidths); i++) {
        const InlineTokenSpan& span = (*spans)[i];
        if (!all && (span.end < visible.start || span.start > visible.end)) {
            continue;
        }
        El* chip = TokenChip(cx, state, span, none, lineH, style, font);
        Size size = MeasureEl(&cx->win->paint, chip, font);
        float w = size.w;
        if (width > 0 && w > width) {
            w = width;
        }
        w = w > 1 ? w : 1.f;
        float before = all ? (sameChips ? was[i] : -1.f) : m->tokenWidths[i];
        if (before != w && wraps) {
            int line = WrapLineOfOffset(InputLineStarts(state), span.start);
            if (len(m->dirtyLines) == 0 ||
                m->dirtyLines[len(m->dirtyLines) - 1] != line) {
                VecAppend(m->dirtyLines, line);
            }
        }
        m->tokenWidths[i] = w;
    }
    m->tokenKey = key;
}

static bool LineHasVisibleTokens(const InputState* state, int start, int end) {
    if (!InputTokensVisible(state)) {
        return false;
    }
    const Vec<InlineTokenSpan>* spans = InputTokens(state);
    if (!spans) {
        return false;
    }
    for (int i = 0; i < len(spans); i++) {
        if ((*spans)[i].start < end && start < (*spans)[i].end) {
            return true;
        }
    }
    return false;
}

// The face a row is drawn in: Editor::font_family's family, over the mono
// flag a code editor sets, the way `.font_family(..)` refines the text
// style the rows inherit.
static void InputFace(El* e, const InputEditorStyle& style) {
    if (style.mono) {
        e->Mono();
    }
    if (style.fontFamily) {
        e->FontFamilyId(style.fontFamily);
    }
}

static uint16_t InputFontWord(const InputEditorStyle& style) {
    return (uint16_t)((style.mono ? kFontMono : 0) |
                      FontFamilyBits(style.fontFamily));
}

// The word the bound run will paint with: the field's own (mono, family)
// over what last frame's PrepareEl found cascaded onto the run. A family the
// field names wins over an inherited one, as InputFace's FontFamilyId does;
// weight, italic and features come only from above. When the field's own
// style changes, PrepareEl sees a different word and asks for one more frame.
static uint16_t InputFontWordCascaded(const InputEditorStyle& style,
                                      uint16_t cascaded) {
    uint16_t own = InputFontWord(style);
    uint16_t w = (uint16_t)((cascaded & ~kFontFamilyMask) | own);
    if (!style.fontFamily) {
        w |= (uint16_t)(cascaded & kFontFamilyMask);
    }
    return w;
}

// The line height, font word and foreground this build used, kept on the
// state for what measures and paints it between frames.
static void InputRecordRenderMetrics(InputState* state,
                                     const InputEditorStyle& style,
                                     float lineH) {
    state->lastLineH = lineH;
    state->lastFontWord = InputFontWordCascaded(style, state->cascadeFontWord);
    state->editorForeground = style.foreground;
}

// What the single-line and the multi-line build start alike: the resolved
// style, its font and line height (recorded on the state), the line as a
// multiple of the font, the text, whether the caret shows (show_cursor:
// focused, not disabled, and this half of the blink is the lit one) and
// whether the selection does.
struct InputRenderBasics {
    InputEditorStyle style = {};
    float font = 12;
    float lineH = 0;
    float lineMult = 1;
    Str text = {};
    bool caret = false;
    bool showSel = false;
};

// change_masked: the mask and the text differ in width, so the caret moves
// when one is drawn for the other. If it is in view of the last layout, the
// one being built reveals it again; otherwise the scroll is kept. Rust asks
// as the mask changes. An element may bring the mask here, so it is asked for
// when the field is drawn with the other one.
static bool SingleLineCaretInView(Ctx* cx, const InputState* s) {
    Point caret = {};
    if (!InputIsSingleLine(s) || len(InputValue(s)) == 0 ||
        !InputLastCaretPoint(s, cx->win, InputCursor(s), &caret)) {
        return false;
    }
    float view = s->inputBounds.w;
    if (s->lastBounds.w <= view) {
        return true;
    }
    // From where the text starts, since the scroll may have changed since it
    // was drawn.
    float x = caret.x - s->lastBounds.x - s->scrollX;
    return x >= -0.01f && x <= view + 0.01f;
}

// `editorLeading` is the multi-line build's: EDITOR_LINE_HEIGHT, a code
// editor takes its rows from its own font, so a smaller or larger one keeps
// its leading in proportion. Every other field keeps Input::LINE_HEIGHT —
// 1.25rem whatever the text size is — which is what Rust sets on the input
// rather than on the editor. At the theme's 13px monospace the two are the
// same 20. The editor's is a multiple of its font, which layout scales by
// the rem as it does the font, so in DIPs it is that row at the window's
// rem.
static InputRenderBasics InputRenderBegin(Ctx* cx, InputState* state,
                                          const InputEditorStyle& projected,
                                          bool editorLeading) {
    InputRenderBasics b;
    b.style = InputBeginRender(cx, state, projected);
    if (!LayoutInScratchPass()) {
        state->spellingMask = b.style.mask;
        bool mask = state->masked || b.style.mask;
        if (mask != state->maskDrawn && SingleLineCaretInView(cx, state)) {
            state->revealSingleLineCaret = true;
        }
        state->maskDrawn = mask;
        UndoSetEnabled(&state->undo, InputIsEditable(state));
    }
    b.font = b.style.fontSize > 0 ? b.style.fontSize : 12.f;
    b.lineH = editorLeading && state->kind == InputKind::Editor
                  ? Rems(cx, roundf(b.font * 1.5f) / 16.f)
                  : InputLineH(cx);
    b.lineMult = InputLineMult(cx, b.lineH, b.font);
    InputRecordRenderMetrics(state, b.style, b.lineH);
    b.text = InputValue(state);
    b.showSel = state->HasSelectionFocus(cx->win);
    b.caret =
        state->focused && !state->disabled && BlinkVisible(cx, state->blink);
    return b;
}

// One text run between a row's chips: the whole gap, shaped as one fragment
// the way Rust shapes it. Where the row breaks is the wrap map's business.
struct InputTokenPiece {
    El* el;
    int start;
    int end;
    bool chip;
    bool caretBefore = false;
    int* tabMap = nullptr;

    int DisplayOffset(int offset) const {
        return MapTabOff(tabMap, end - start, offset - start);
    }

    TabShown Shown() const { return {el->text, tabMap, end - start}; }
};

static int SourceOffsetForTab(const int* tabMap, int length, int display) {
    if (!tabMap) return display;
    int lo = 0;
    int hi = length;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (tabMap[mid] < display)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo > 0 && display - tabMap[lo - 1] < tabMap[lo] - display) --lo;
    return lo;
}

static const InputTokenPiece* InputPieceAtCaret(const InputTokenPiece* pieces,
                                                int count, int offset) {
    for (int i = 0; i < count; i++) {
        const InputTokenPiece& piece = pieces[i];
        if (offset < piece.end ||
            (piece.caretBefore && offset == piece.start) || i + 1 == count) {
            return &piece;
        }
    }
    return nullptr;
}

static El* EmitTokenTextRun(El* row, Arena* a, const InputEditorStyle& style,
                            float font, float lineMult, Str slice, int docStart,
                            const Selection& sel, bool caret, int cursor,
                            const TabShown* shown = nullptr) {
    if (!row || len(slice) == 0) {
        return nullptr;
    }
    El* piece = TextEl(a, slice)
                    ->Font(font)
                    ->LineHeight(lineMult)
                    ->Fg(style.foreground)
                    // The wrap map already fit the row to the column; a run
                    // that shrank would slide under the chip beside it.
                    ->Shrink0();
    // Not bound to the field: a run beside a chip is not where the line
    // starts, so it must not be the box the field measures from. The row it
    // is in takes the press.
    InputFace(piece, style);
    int lo = sel.start - docStart;
    int hi = sel.end - docStart;
    int length = shown ? shown->srcLen : len(slice);
    const int* tabMap = shown ? shown->map : nullptr;
    if (lo < 0) {
        lo = 0;
    }
    if (hi > length) {
        hi = length;
    }
    if (!sel.IsEmpty() && lo < hi) {
        piece->SelRange(MapTabOff(tabMap, length, lo),
                        MapTabOff(tabMap, length, hi), style.selection);
    }
    if (caret && cursor >= docStart && cursor <= docStart + length) {
        piece->Caret(MapTabOff(tabMap, length, cursor - docStart), style.caret);
    }
    row->Child(piece);
    return piece;
}

// Split a document range into text runs and chips. Tokens cannot contain
// newlines, and a wrap never breaks inside one, so a visual row is a
// complete set of pieces.
static void AppendTokenPieces(El* row, Ctx* cx, InputState* state,
                              const InputEditorStyle& style, float font,
                              float lineMult, float lineH, Str run, int start,
                              const Selection& sel, bool caret, int cursor,
                              ArenaVec<InputTokenPiece>* pieces = nullptr) {
    if (!row) {
        return;
    }
    const Vec<InlineTokenSpan>* spans = InputTokens(state);
    int end = start + len(run);
    int at = start;
    auto text = [&](int lo, int hi) {
        El* el = EmitTokenTextRun(row, cx->a, style, font, lineMult,
                                  Str(run.s + lo - start, hi - lo), lo, sel,
                                  caret, cursor);
        if (pieces && el) pieces->Append(cx->a, {el, lo, hi, false});
    };
    if (spans) {
        for (int i = 0; i < len(spans); i++) {
            const InlineTokenSpan& span = (*spans)[i];
            if (span.end <= start) {
                continue;
            }
            if (span.start >= end) {
                break;
            }
            if (span.start > at) text(at, span.start);
            El* chip =
                TokenChip(cx, state, span, sel, lineH, style, font, true);
            row->Child(chip);
            if (pieces && chip)
                pieces->Append(cx->a, {chip, span.start, span.end, true});
            at = span.end;
        }
    }
    if (at < end) text(at, end);
}

static bool InputInlaySelected(Selection range, int offset, bool caretBefore) {
    if (range.IsEmpty()) return false;
    return (range.start < offset || (range.start == offset && caretBefore)) &&
           (offset < range.end || (offset == range.end && !caretBefore));
}

static void AppendInlayPieces(El* row, Ctx* cx, InputState* state,
                              const InputEditorStyle& style, float font,
                              float lineMult, Str run, int start,
                              Selection selection, InlayRange hints,
                              ArenaVec<InputTokenPiece>& pieces) {
    int at = start;
    auto text = [&](int end) {
        if (at >= end) return;
        TabShown shown = ShowTabs(cx->a, cx->win ? &cx->win->paint : nullptr,
                                  state, Str(run.s + at - start, end - at));
        El* el = EmitTokenTextRun(row, cx->a, style, font, lineMult, shown.text,
                                  at, selection, false, 0, &shown);
        if (el) pieces.Append(cx->a, {el, at, end, false, false, shown.map});
        at = end;
    };
    const InputInlayHints* provider = state->inlayHints;
    for (int i = 0; i < hints.count; i++) {
        const InputInlay& hint = hints.items[i];
        text(hint.offset);
        Rgba color = {};
        if (!provider->color ||
            !provider->color(provider->data, hint.hint, cx->app, &color)) {
            color = style.mutedForeground;
        } else if (state->disabled) {
            color = RgbaOpacity(color, 0.5f);
        }
        El* el = TextEl(cx->a, StrDup(cx->a, hint.label))
                     ->Font(font)
                     ->LineHeight(lineMult)
                     ->Fg(color)
                     ->Shrink0();
        InputFace(el, style);
        if (InputInlaySelected(selection, hint.offset, hint.caretBefore)) {
            el->SelRange(0, len(hint.label), style.selection);
        }
        row->Child(el);
        pieces.Append(cx->a,
                      {el, hint.offset, hint.offset, true, hint.caretBefore});
    }
    text(start + len(run));
}

static int InputPieceCaretIndex(const InputTokenPiece& piece, int offset) {
    if (!piece.chip) return piece.DisplayOffset(offset);
    return piece.caretBefore ? 0 : len(piece.el->text);
}

static void ApplyInlayCarets(Arena* a, const InputTokenPiece* pieces, int count,
                             InputState* state, const InputEditorStyle& style,
                             int start, int end, bool last, bool showSelection,
                             bool showCaret, bool primaryHere, int cursor) {
    if (primaryHere) {
        if (const InputTokenPiece* piece =
                InputPieceAtCaret(pieces, count, cursor)) {
            Rgba color = showCaret ? style.caret : Rgba{0, 0, 0, 0};
            piece->el
                ->Caret(InputPieceCaretIndex(*piece, cursor), color,
                        base::PlatCaretWidth(), state->cursorLineEndAffinity)
                ->CaretOut(&state->caretWinX, &state->caretWinY);
        }
    }
    int n = len(state->extraCursors);
    if (n == 0) return;
    for (int i = 0; i < count; i++) {
        const InputTokenPiece& piece = pieces[i];
        ArenaVec<Selection> selections;
        ArenaVec<int> carets;
        for (const CursorSelection& extra : state->extraCursors) {
            int lo = std::max(piece.start, extra.range.start);
            int hi = std::min(piece.end, extra.range.end);
            if (showSelection && !extra.IsEmpty()) {
                if (piece.chip && InputInlaySelected(extra.range, piece.start,
                                                     piece.caretBefore)) {
                    selections.Append(a, {0, len(piece.el->text)});
                } else if (lo < hi) {
                    selections.Append(
                        a, {piece.DisplayOffset(lo), piece.DisplayOffset(hi)});
                }
            }
            int at = extra.Cursor();
            if (showCaret && at >= start && (at < end || (last && at == end)) &&
                InputPieceAtCaret(pieces, count, at) == &piece) {
                carets.Append(a, InputPieceCaretIndex(piece, at));
            }
        }
        if (len(selections) > 0) {
            if (piece.el->selLo < 0)
                piece.el->SelRange(-1, -1, style.selection);
            piece.el->ExtraSelRanges(selections.Flatten(a), len(selections));
        }
        if (len(carets) > 0) {
            piece.el->ExtraCarets(carets.Flatten(a), len(carets), style.caret);
        }
    }
}

static float SingleLineTokenCaretX(PaintCtx* ctx, const InputState* s,
                                   int cursor);

// Clip spelling to the displayed run. An app decoration owns an underline
// where one was set, and spelling never changes the glyph color.
static void ApplySpellingUnderlines(El* el, const Vec<Selection>& ranges,
                                    int start, int end, const TabShown& shown,
                                    Rgba color) {
    if (!len(ranges) || !color.a) return;
    int lo = 0, hi = len(ranges);
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (ranges[mid].end <= start)
            lo = mid + 1;
        else
            hi = mid;
    }
    ArenaVec<TextSpan> runs;
    for (int i = lo; i < len(ranges) && ranges[i].start < end; i++) {
        int left = MapTab(shown, std::max(ranges[i].start, start) - start);
        int right = MapTab(shown, std::min(ranges[i].end, end) - start);
        auto append = [&](int a, int b) {
            if (a >= b) return;
            TextSpan run;
            run.lo = a;
            run.hi = b;
            run.color = color;
            run.underline = run.wavy = true;
            runs.Append(el->arena, run);
        };
        auto exclude = [&](int a, int b) {
            if (b <= left || a >= right) return;
            append(left, a);
            left = std::min(b, right);
        };
        if (el->lifecycle && el->lifecycle->highlights) {
            for (int j = 0; j < el->lifecycle->highlightCount; j++) {
                const TextHighlight& span = el->lifecycle->highlights[j];
                if (span.style.underline.thickness > 0)
                    exclude(span.lo, span.hi);
            }
        } else {
            for (int j = 0; j < el->nSpans; j++) {
                const TextSpan& span = el->spans[j];
                if (span.underline) exclude(span.lo, span.hi);
            }
        }
        append(left, right);
    }
    if (len(runs)) {
        if (const TextSpan* spans = runs.Flatten(el->arena))
            el->Underlines(spans, len(runs));
    }
}

struct RangeDecorationRow;
static Point ShapedInputRowCaretPoint(PaintCtx* ctx,
                                      const RangeDecorationRow& row, int offset,
                                      bool affinity);
static const RangeDecorationRow* ApplySingleLineDecorations(
    Ctx* cx, InputState* s, El* text, int length, const TabShown& shown,
    const ArenaVec<InputTokenPiece>* pieces = nullptr);

struct SingleLineCaret {
    int logical = 0;
    int displayed = 0;
    const RangeDecorationRow* shaped = nullptr;
};

// A single line cannot be shaped with line breaks. Each `\r\n`, `\n` or `\r`
// becomes one space, as pasted text does. The stored placeholder is unchanged.
static Str SingleLinePlaceholderShown(Arena* a, Str placeholder) {
    if (!a || len(placeholder) <= 0) {
        return placeholder;
    }
    bool hasBreak = false;
    for (int i = 0; i < len(placeholder); i++) {
        char c = placeholder.s[i];
        if (c == '\r' || c == '\n') {
            hasBreak = true;
            break;
        }
    }
    if (!hasBreak) {
        return placeholder;
    }
    char* out = (char*)Alloc(a, len(placeholder) + 1);
    if (!out) {
        return placeholder;
    }
    int n = 0;
    for (int i = 0; i < len(placeholder); i++) {
        char c = placeholder.s[i];
        if (c == '\r' && i + 1 < len(placeholder) &&
            placeholder.s[i + 1] == '\n') {
            out[n++] = ' ';
            i++;
        } else if (c == '\r' || c == '\n') {
            out[n++] = ' ';
        } else {
            out[n++] = c;
        }
    }
    out[n] = 0;
    return Str(out, n);
}

static void InputSingleLinePrepaint(PaintCtx* ctx, El* row, void* data) {
    InputState* s = row->input;
    El* text = row->first;
    if (!text || !s) return;
    if (!data) {
        float share = row->style.justify == Justify::Center ? 0.5f
                      : row->style.justify == Justify::End  ? 1.f
                                                            : 0.f;
        // The caret of an empty field stands where a row without text starts,
        // whatever the placeholder says.
        s->emptyCaretX = row->w * share;
        // A placeholder that does not fit ends in an ellipsis. A mask's is the
        // pattern to fill in, so it is not shortened and starts at the left of
        // the row.
        Str mask = MaskPlaceholder(GetTempArena(), s->maskPattern);
        if (len(mask) == 0 || !StrEq(mask, s->placeholder)) {
            float before = text->w;
            ElShortenLines(
                ctx, text,
                SingleLinePlaceholderShown(GetTempArena(), s->placeholder),
                row->w);
            if (text->w != before) {
                float room = std::max(0.f, row->w - text->w);
                text->x = row->x + room * share;
            }
        }
        if (row->w <= 0) return;
        float left = std::max(text->x, row->x);
        text->PaintOffset(left - text->x, 0);
    }
    if (row->w <= 0) return;
    auto* cursor = (SingleLineCaret*)data;
    float caretWidth = base::PlatCaretWidth();
    bool aligned = row->style.justify == Justify::Center ||
                   row->style.justify == Justify::End;
    s->contentW = cursor ? text->w + (aligned ? 0.f : caretWidth) : 0.f;
    float maxScroll = std::max(0.f, s->contentW - row->w);
    s->scrollX = InputClampHorizontalScrollOffset(s->scrollX, s->contentW,
                                                  row->w, aligned);
    if (s->revealSingleLineCaret && cursor && maxScroll > 0) {
        float x = 0, y = 0, h = 0;
        if (cursor->shaped) {
            Point point = ShapedInputRowCaretPoint(ctx, *cursor->shaped,
                                                   cursor->logical, false);
            x = point.x - text->x;
        } else if (s->chipLine) {
            x = SingleLineTokenCaretX(ctx, s, cursor->logical);
        } else {
            TextPointAt(ctx, text->text, text->laidFont, 0, false,
                        cursor->displayed, &x, &y, &h, ElTextWeight(text),
                        text->style.lineHeight);
        }
        if (x < s->scrollX) {
            s->scrollX = x;
        } else if (x + caretWidth > s->scrollX + row->w) {
            s->scrollX = x + caretWidth - row->w;
        }
        s->scrollX = InputClampHorizontalScrollOffset(s->scrollX, s->contentW,
                                                      row->w, aligned);
    }
    s->revealSingleLineCaret = false;
    if (s->hasDeferredScroll) {
        s->scrollX = InputClampHorizontalScrollOffset(
            s->deferredScrollX, s->contentW, row->w, aligned);
    }
    // Aligned text uses its natural alignment while it fits. Long content
    // scrolls from the leading edge of the row.
    if (maxScroll > 0) {
        text->PaintOffset(row->x - text->x - s->scrollX, 0);
    } else if (s->scrollX > 0.f) {
        text->PaintOffset(-s->scrollX, 0);
    }
}

El* Input::New(Ctx* cx, InputState* state) {
    return New(cx, state, InputEditorStyle{});
}

El* Input::New(Ctx* cx, InputState* state, const InputEditorStyle& projected) {
    Arena* a = cx->a;
    if (!state) {
        return TextEl(a, Str{});
    }
    InputRenderBasics basics = InputRenderBegin(cx, state, projected, false);
    const InputEditorStyle& style = basics.style;
    float font = basics.font;
    float lineH = basics.lineH;
    float lineMult = basics.lineMult;
    Str text = basics.text;
    bool masked = style.mask || state->masked;
    bool showSel = basics.showSel;
    bool caret = basics.caret;

    // The row fills its field, so a press to the right of the text still
    // lands on the editor — Rust's InputElement takes the whole content box.
    // A single line fills the frame and sits at its vertical center, so the
    // frame needs no layout of its own to hold it (state.rs `h_full()` and
    // `flex().items_center()`). The minimum is the line: Rust's TextElement
    // always asks for one, where an empty row here would collapse.
    El* row = Div(a)
                  ->FlexRow()
                  ->ItemsCenter()
                  ->H(kFill)
                  ->MinH(lineH)
                  ->MinW(0)
                  ->ClipX()
                  ->Flex1()
                  ->BindInput(state);
    row->prePaint = &InputSingleLinePrepaint;
    BindSpellingActions(cx, row, state);
    if (style.align == 1) {
        row->W(kFill)->JustifyCenter();
    } else if (style.align == 2) {
        row->W(kFill)->JustifyEnd();
    }
    ApplyEditorAccessibility(row, state, masked, text, a);

    if (len(text) == 0) {
        // The cue takes the muted color and the caret is drawn over the row
        // (emptyCaretX), so the placeholder is not pushed aside by it.
        if (caret) {
            row->Caret(0, style.caret);
        }
        Str cue = SingleLinePlaceholderShown(a, state->placeholder);
        return row->Child(TextEl(a, cue)->Font(font)->LineHeight(lineMult)->Fg(
            style.mutedForeground));
    }

    Str run = masked ? InputMaskedText(a, text) : text;
    bool decorate = !masked && state->textDecorations &&
                    len(run) <= kMaxInputHighlightLineLen;
    Vec<Selection> misspellings;
    if (!masked && len(run) <= kMaxInputHighlightLineLen)
        InputMisspellingsShown(state, cx->app, &misspellings);
    int cursor = InputCursor(state);
    Selection sel = showSel ? state->selectedRange : Selection{};
    Selection mark = {};
    bool marking = InputMarkedRange(state, &mark);
    if (marking) {
        // InputElement puts the caret at the end of the marked range and
        // shows no selection inside it: what the input method has staged is
        // one run being composed, not text the user has picked out.
        cursor = mark.end;
        sel = SelectionAt(mark.end);
    }
    auto* geometry = ArenaNew<SingleLineCaret>(a);
    row->customUser = geometry;
    geometry->logical = cursor;
    if (masked) {
        cursor = MaskedOffset(text, cursor);
        sel.start = MaskedOffset(text, sel.start);
        sel.end = MaskedOffset(text, sel.end);
        mark.start = MaskedOffset(text, mark.start);
        mark.end = MaskedOffset(text, mark.end);
    }
    // The token row's own box is the field's lastBounds, where the line
    // starts: the hit test and the caret walk its text runs and chips from
    // there, since no one run's box says where the line is.
    state->chipLine = false;
    if (InputTokensVisible(state) && !masked) {
        // The chips' widths, which the hit test and the caret step over.
        // One line does not wrap, so nothing caps them.
        MeasureTokenWidths(cx, state, style, font, lineH, 0);
        state->chipLine = true;
        state->lastFont = font;
        El* line = Div(a)->FlexRow()->ItemsCenter()->Shrink0();
        line->customUser = state;
        line->customPaint = [](PaintCtx*, El* el, void* user) {
            ((InputState*)user)->lastBounds = el->Bounds();
        };
        ArenaVec<InputTokenPiece> pieces;
        AppendTokenPieces(line, cx, state, style, font, lineMult, lineH, run, 0,
                          sel, caret, cursor,
                          decorate || len(misspellings) ? &pieces : nullptr);
        if (decorate) {
            geometry->shaped = ApplySingleLineDecorations(
                cx, state, line, len(run), {}, &pieces);
        }
        for (const InputTokenPiece& piece : pieces) {
            if (!piece.chip)
                ApplySpellingUnderlines(piece.el, misspellings, piece.start,
                                        piece.end, {}, style.diagnostics.error);
        }
        return row->Child(line);
    }
    TabShown shown;
    shown.text = run;
    shown.srcLen = len(run);
    if (!masked) {
        shown = ShowTabs(a, cx->win ? &cx->win->paint : nullptr, state, run);
    }
    geometry->displayed = MapTab(shown, cursor);
    El* el = TextEl(a, shown.text)
                 ->Font(font)
                 ->LineHeight(lineMult)
                 ->Fg(style.foreground)
                 ->Shrink(0)
                 ->BindInputText(state);
    if (decorate) {
        geometry->shaped =
            ApplySingleLineDecorations(cx, state, el, len(run), shown);
    }
    ApplySpellingUnderlines(el, misspellings, 0, len(run), shown,
                            style.diagnostics.error);
    // A single-line field is one row, so the whole document is its slice.
    // A masked one is not searched: what it holds is not what it shows.
    if (!masked) {
        int matchAt = 0;
        RowMatchWashes(a, el, style, state, 0, len(run), &matchAt, shown.map);
    }
    if (!sel.IsEmpty()) {
        el->SelRange(MapTab(shown, sel.start), MapTab(shown, sel.end),
                     style.selection);
    }
    if (marking) {
        el->MarkRange(MapTab(shown, mark.start), MapTab(shown, mark.end));
    }
    if (caret) {
        el->Caret(MapTab(shown, cursor), style.caret);
    }
    return row->Child(el);
}

// element.rs FOLD_ICON_WIDTH / FOLD_ICON_HITBOX_WIDTH.
static const float kFoldIcon = 14.f;
static const float kFoldIconHitbox = 18.f;
// element.rs LINE_NUMBER_RIGHT_MARGIN.
static const float kLineNumberRightMargin = 6.f;

// Whether the pointer is over the gutter, which is what decides if the
// chevrons show. Rust inserts one hitbox over the whole line-number column
// (fold icons included) at the editor's visible height; the column is the
// same x on every row, so last frame's gutter strip locates it, and the
// editor's clip is the vertical extent.
static bool GutterHovered(const InputState* s, Window* win) {
    if (!win || s->gutterBox.w <= 0) {
        return false;
    }
    float x = win->mouseX;
    if (x < s->gutterBox.x || x >= s->gutterBox.x + s->gutterBox.w) {
        return false;
    }
    const Bounds& clip = s->inputBounds.h > 0 ? s->inputBounds : s->contentBox;
    if (clip.h <= 0) {
        return false;
    }
    return win->mouseY >= clip.y && win->mouseY < clip.y + clip.h;
}

// One cell of the fold gutter: a chevron when the line opens a fold, and an
// empty box of the same width when it does not, so the text column starts at
// the same place on every row.
static El* FoldChevron(Arena* a, InputState* state,
                       const InputEditorStyle& style, int row, int caretRow,
                       float lineH, bool gutterHover) {
    // size(FOLD_ICON_HITBOX_WIDTH, line_height): the height is spelled out
    // because a wrapped row's band is items-start rather than stretch, so
    // a cell with no chevron in it would otherwise measure as nothing and
    // a press could not land on it.
    El* cell =
        Div(a)->W(kFoldIconHitbox)->H(lineH)->ItemsCenter()->JustifyCenter();
    if (!FoldMapIsCandidate(&state->folds, row)) {
        return cell;
    }
    bool folded = FoldMapIsFolded(&state->folds, row);
    // The box a press is matched against. Every candidate gets one, whether
    // or not its chevron is drawn: layout_fold_icons prepaints an icon for
    // each one and only paint_fold_icons skips the drawing, so a click lands
    // on a chevron that the same click is what makes visible. Reserved before
    // the rows were built, so appending here cannot move a box already handed
    // out.
    if (len(state->foldIcons) < state->foldIcons.cap) {
        FoldIconBox slot;
        slot.line = row;
        VecAppend(state->foldIcons, slot);
        cell->BoundsOut(&state->foldIcons[len(state->foldIcons) - 1].bounds);
    }
    // paint_fold_icons: hovered, on the caret's row, or closed. A closed fold
    // always shows, because nothing else on the row says its text is hidden.
    if (!gutterHover && !folded && row != caretRow) {
        return cell;
    }
    // crates/ui Input's fold_icon_renderer: a ghost xsmall button, 14px,
    // whose hover fill is what makes the chevron a target rather than a
    // glyph. PathClick gives it a hover id so the wash lands and so moving
    // onto the icon invalidates the frame.
    El* icon = Div(a)
                   ->W(kFoldIcon)
                   ->H(kFoldIcon)
                   ->Radius(4)
                   ->ItemsCenter()
                   ->JustifyCenter()
                   ->PathClick(ElementIdNamed(a, StrL("fold"), (uint64_t)row))
                   ->HoverBg(RgbaOpacity(style.mutedForeground, 0.25f))
                   ->Cursor(CursorKind::Pointer)
                   ->Role(AccessibilityRole::Button)
                   ->AriaLabel(folded ? style.unfoldLabel : style.foldLabel)
                   ->Child(IconEl(a,
                                  folded ? IconName::ChevronRight
                                         : IconName::ChevronDown,
                                  kFoldIcon)
                               ->Fg(style.mutedForeground));
    return cell->Child(icon);
}

// element.rs combine_highlights, one decoration at a time. A later
// decoration overrides the properties it sets over earlier runs. Empty
// ranges are dropped and the result stays in order.
int InputComposeSpans(TextSpan* spans, int n, const TextSpan* decs, int nDecs,
                      int cap, TextSpan* tmp) {
    if (!spans || !tmp || cap <= 0) return 0;
    int count = n < cap ? n : cap;
    if (nDecs <= 0 || !decs) return count;
    for (int d = 0; d < nDecs; d++) {
        const TextSpan& dec = decs[d];
        if (dec.hi <= dec.lo) continue;
        int m = 0;
        auto append = [&](TextSpan span, int lo, int hi) {
            if (lo >= hi || m == cap) return;
            if (m > 0) {
                TextSpan& previous = tmp[m - 1];
                if (previous.hi == lo && InputSpanStyleEqual(previous, span)) {
                    previous.hi = hi;
                    return;
                }
            }
            span.lo = lo;
            span.hi = hi;
            tmp[m++] = span;
        };
        int at = dec.lo;
        for (int i = 0; i < count; i++) {
            TextSpan sp = spans[i];
            if (sp.hi <= sp.lo) continue;
            if (sp.hi <= dec.lo) {
                append(sp, sp.lo, sp.hi);
                continue;
            }
            if (sp.lo >= dec.hi) {
                append(dec, at, dec.hi);
                at = dec.hi;
                append(sp, sp.lo, sp.hi);
                continue;
            }
            append(sp, sp.lo, dec.lo);
            append(dec, at, sp.lo);
            TextSpan combined = sp;
            if (dec.color.a != 0) combined.color = dec.color;
            if (dec.bg.a != 0) combined.bg = dec.bg;
            if (dec.underline) {
                combined.underline = true;
                combined.wavy = dec.wavy;
                combined.underlineColor = dec.underlineColor;
                combined.underlineThickness = dec.underlineThickness;
            }
            if (dec.strikeThickness > 0) {
                combined.strikeThickness = dec.strikeThickness;
            }
            if (dec.fadeOut > 0) {
                // GPUI HighlightStyle::highlight grows an existing fade by
                // the incoming factor. A single fade is used as supplied.
                combined.fadeOut =
                    sp.fadeOut > 0
                        ? ClampF(sp.fadeOut * (1.f + dec.fadeOut), 0.f, 1.f)
                        : dec.fadeOut;
            }
            if (dec.fontWeight != FontWeight{})
                combined.fontWeight = dec.fontWeight;
            if (dec.fontStyle != HighlightFontStyle::Inherit)
                combined.fontStyle = dec.fontStyle;
            at = std::min(sp.hi, dec.hi);
            append(combined, std::max(sp.lo, dec.lo), at);
            append(sp, dec.hi, sp.hi);
        }
        append(dec, at, dec.hi);
        for (int k = 0; k < m; k++) spans[k] = tmp[k];
        count = m;
    }
    return count;
}

static void ApplyInputRowSpans(El* el, const TextSpan* spans, int count,
                               bool dim = false) {
    const TextSpan* use = spans;
    if (dim && count > 0) {
        auto* faded =
            (TextSpan*)Alloc(el->arena, count * (int)sizeof(TextSpan));
        if (faded) {
            for (int i = 0; i < count; i++) {
                faded[i] = spans[i];
                // element.rs dim: a disabled field fades each highlight run.
                if (faded[i].color.a) {
                    faded[i].color = RgbaOpacity(faded[i].color, 0.5f);
                }
                if (faded[i].bg.a) {
                    faded[i].bg = RgbaOpacity(faded[i].bg, 0.5f);
                }
                if (faded[i].underlineColor.a) {
                    faded[i].underlineColor =
                        RgbaOpacity(faded[i].underlineColor, 0.5f);
                }
            }
            use = faded;
        }
    }
    bool needsHighlights = false;
    for (int i = 0; i < count; i++) {
        const TextSpan& span = use[i];
        needsHighlights |= span.fontWeight != FontWeight{} ||
                           span.fontStyle != HighlightFontStyle::Inherit ||
                           span.fadeOut > 0 || span.strikeThickness > 0 ||
                           (span.underline && (span.underlineColor.a != 0 ||
                                               span.underlineThickness != 1.f));
    }
    if (!needsHighlights) {
        el->Spans(use, count);
        return;
    }
    auto* highlights =
        (TextHighlight*)Alloc(el->arena, count * (int)sizeof(TextHighlight));
    if (!highlights) {
        el->Spans(use, count);
        return;
    }
    for (int i = 0; i < count; i++) {
        const TextSpan& span = use[i];
        HighlightStyle style;
        style.weight = span.fontWeight;
        style.fontStyle = span.fontStyle;
        style.hasColor = span.color.a != 0;
        style.color = span.color;
        style.background = span.bg;
        if (span.fadeOut > 0) {
            Rgba color = style.hasColor ? style.color : el->style.color;
            style.color = TextFadeColor(color, span.fadeOut);
            style.hasColor = true;
        }
        style.underline
            .thickness = span.underline ? span.underlineThickness : 0.f;
        style.underline.hasColor = span.underlineColor.a != 0;
        style.underline.color = span.underlineColor;
        style.strike.thickness = span.strikeThickness;
        style.wavy = span.wavy;
        highlights[i] = {span.lo, span.hi, style};
    }
    el->Highlights(highlights, count);
}

static void ApplyInputDocumentSpans(El* el, const TextSpan* spans, int count,
                                    int start, int end, const TabShown& shown,
                                    int* first,
                                    const TextSpan* overlay = nullptr,
                                    int nOverlay = 0, bool dim = false) {
    while (*first < count && spans[*first].hi <= start) ++*first;
    int last = *first;
    while (last < count && spans[last].lo < end) ++last;
    if (last == *first && nOverlay == 0) return;
    int cap = last - *first;
    if (nOverlay > 0) {
        if (cap > INT_MAX / (2 * (int)sizeof(TextSpan)) - nOverlay) return;
        cap = 2 * (cap + nOverlay);
    }
    auto* clipped = (TextSpan*)Alloc(el->arena, cap * (int)sizeof(TextSpan));
    if (!clipped) return;
    int n = 0;
    for (int i = *first; i < last; i++) {
        const TextSpan& span = spans[i];
        int lo = std::max(span.lo, start) - start;
        int hi = std::min(span.hi, end) - start;
        if (lo >= hi) continue;
        clipped[n] = span;
        clipped[n].lo = MapTab(shown, lo);
        clipped[n].hi = MapTab(shown, hi);
        n++;
    }
    if (nOverlay > 0) {
        auto* tmp = (TextSpan*)Alloc(el->arena, cap * (int)sizeof(TextSpan));
        if (tmp) {
            n = InputComposeSpans(clipped, n, overlay, nOverlay, cap, tmp);
        }
    }
    if (n > 0) ApplyInputRowSpans(el, clipped, n, dim);
}

static TextFontRanges InputCellWindowFonts(Arena* a, Str text,
                                           const TextSpan* spans, int count,
                                           int first, int start) {
    int end = start + len(text);
    for (int i = first; i < count && spans[i].lo < end; ++i) {
        const TextSpan& span = spans[i];
        if (span.hi <= start || (span.fontWeight == FontWeight{} &&
                                 span.fontStyle == HighlightFontStyle::Inherit))
            continue;
        // Use the same clipping and font-range construction as the real run.
        // Its colours and other paint metadata do not affect the check.
        El* probe = TextEl(a, text);
        ApplyInputDocumentSpans(probe, spans, count, start, end,
                                TabShown{text, nullptr, len(text)}, &first);
        return probe->lifecycle ? probe->lifecycle->fontRanges
                                : TextFontRanges{};
    }
    return {};
}

// element.rs layout_range_decorations and its paint. Rust builds one path per
// decoration in prepaint from the shaped lines and paints the fills, then the
// frames, below the selection. The rows here are elements the flex column
// lays out, so the geometry is built when the column paints, once per frame,
// from where every visual row's run landed, and the column paints every path
// before any row paints its own: after the active line, before the
// selection and the text, which is Rust's order.
struct RangeDecorationRow {
    El* text = nullptr; // the visual row's shaped run (a token row's box)
    const int* tabMap = nullptr;
    const InputTokenPiece* pieces = nullptr;
    int pieceCount = 0;
    int start = 0;     // the buffer offset of the row's first byte
    int len = 0;       // the row's length
    int lineStart = 0; // the logical line it belongs to
    int lineLen = 0;   // that line's length, without its newline
    bool first = true; // the line's first visual row
    bool last = true;  // the line's last visual row
    const InputCellLine* cells = nullptr;

    int DisplayOffset(int source) const {
        return tabMap ? tabMap[source] : source;
    }

    int SourceOffset(int display) const {
        return SourceOffsetForTab(tabMap, len, display);
    }

    bool HasShapedPieces() const {
        return cells || pieceCount > 0 ||
               (text && text->lifecycle && text->lifecycle->fontRanges.count);
    }
};

static int InputPieceHit(PaintCtx* ctx, const El* el, float x, float y) {
    TextLayout* layout = ElTextLayout(ctx, el);
    if (!layout) return -1;
    int offset = TextLayoutHitPoint(layout, el->text, x - el->x, y);
    TextLayoutRelease(layout);
    return ClampI(offset, 0, len(el->text));
}

static int ShapedInputRowHit(PaintCtx* ctx, const RangeDecorationRow& row,
                             float x, float y) {
    if (row.cells) return row.cells->Hit(x - row.text->x);
    if (row.pieceCount == 0) {
        int display = InputPieceHit(ctx, row.text, x, y);
        return display < 0 ? -1 : row.SourceOffset(display);
    }
    for (int i = 0; i < row.pieceCount; i++) {
        const InputTokenPiece& piece = row.pieces[i];
        if (x >= piece.el->Bounds().Right()) continue;
        if (piece.chip)
            return (x < piece.el->Bounds().CenterX() ? piece.start
                                                     : piece.end) -
                   row.start;
        int local = InputPieceHit(ctx, piece.el, x, piece.el->h * 0.5f);
        return local < 0
                   ? -1
                   : piece.start - row.start +
                         SourceOffsetForTab(piece.tabMap,
                                            piece.end - piece.start, local);
    }
    return row.len;
}

static Point ShapedInputRowCaretPoint(PaintCtx* ctx,
                                      const RangeDecorationRow& row, int offset,
                                      bool affinity) {
    if (row.cells) {
        return {row.text->x + row.cells->X(offset - row.start), row.text->y};
    }
    if (row.pieceCount == 0) {
        return ElTextCaretPoint(
            ctx, row.text, row.DisplayOffset(offset - row.start), affinity);
    }
    if (const InputTokenPiece* piece =
            InputPieceAtCaret(row.pieces, row.pieceCount, offset)) {
        if (piece->chip) {
            float x = (piece->caretBefore || offset < piece->end)
                          ? piece->el->x
                          : piece->el->Bounds().Right();
            return {x, row.text->y};
        }
        Point caret = ElTextCaretPoint(ctx, piece->el,
                                       piece->DisplayOffset(offset), affinity);
        return {caret.x, row.text->y};
    }
    return {row.text->x, row.text->y};
}

struct InputCellRowPaint {
    InputState* state;
    const InputCellLine* cells;
    El* run;
    int caret;
    bool firstRow;
};

static void InputCellRowPainted(PaintCtx*, El* box, void* data) {
    const auto& row = *static_cast<const InputCellRowPaint*>(data);
    if (row.firstRow) row.state->lastBounds = box->Bounds();
    if (row.caret >= 0) {
        row.state->caretX = row.cells->X(row.caret);
        if (row.run->caretOff < 0) {
            row.state->caretWinX = box->x + row.state->caretX;
            row.state->caretWinY = box->Bounds().Bottom();
        }
    }
}

struct InlineCompletionAnchor {
    const RangeDecorationRow* row;
    int offset;
    bool lineEndAffinity;
};

static void PositionInlineCompletion(PaintCtx* ctx, El* suffix, void* user) {
    const auto* anchor = static_cast<const InlineCompletionAnchor*>(user);
    Point caret = ShapedInputRowCaretPoint(ctx, *anchor->row, anchor->offset,
                                           anchor->lineEndAffinity);
    suffix->PaintOffset(caret.x + base::PlatCaretWidth() - suffix->x,
                        anchor->row->text->y - suffix->y);
}

static bool InputTokenRangeEdges(PaintCtx* ctx, const RangeDecorationRow& row,
                                 int start, int end, float* left,
                                 float* right) {
    bool found = false;
    for (int i = 0; i < row.pieceCount; i++) {
        const InputTokenPiece& piece = row.pieces[i];
        int lo = std::max(start, piece.start);
        int hi = std::min(end, piece.end);
        if (lo >= hi) continue;
        Bounds box = piece.el->Bounds();
        if (!piece.chip &&
            ElTextRangeRects(ctx, piece.el, piece.DisplayOffset(lo),
                             piece.DisplayOffset(hi), &box, 1) == 0) {
            continue;
        }
        *left = found ? std::min(*left, box.x) : box.x;
        *right = found ? std::max(*right, box.Right()) : box.Right();
        found = true;
    }
    return found;
}

struct RangeDecorationPath {
    Point* points = nullptr;
    int n = 0;
    Rgba color = {};
    float stroke = 0; // 0 fills
};

struct RangeDecorationPaint {
    const RangeDecoration** decorations = nullptr;
    int nDecorations = 0;
    // The document highlights in the visible lines, in order.
    const DocumentHighlightRange* highlights = nullptr;
    int nHighlights = 0;
    RangeDecorationRow* rows = nullptr;
    int nRows = 0;
    Rgba foreground = {};
    float lineH = 0;
    Arena* arena = nullptr;
    bool built = false;
    RangeDecorationPath* paths = nullptr;
    int nPaths = 0;
};

// layout_range_corners: a buffer range through the visible (non-folded)
// visual rows. Half-open intersections give soft-wrap ends their trailing
// affinity and keep a range on a later row from painting an earlier row's
// first glyph. A range that runs over a line's end gives the line's last
// visual row a one-space newline cell; a wrap boundary gets none.
static bool RangeDecorationRowCorners(PaintCtx* ctx,
                                      const RangeDecorationPaint* p,
                                      const RangeDecorationRow& row,
                                      Selection range, RangeCorners* out) {
    if (!row.text ||
        (row.text->kind != ElKind::Text && row.pieceCount == 0 && !row.cells)) {
        return false;
    }
    int rowEnd = row.start + row.len;
    int lineEnd = row.lineStart + row.lineLen;
    int startIx = std::max(range.start, row.start);
    int endIx = std::min(range.end, rowEnd);
    bool newline = row.last && range.start <= lineEnd && range.end > lineEnd;
    bool hasText = startIx < endIx;
    if (!hasText && !newline) {
        return false;
    }
    float left = row.text->x;
    float right = row.text->x;
    Bounds rect = {};
    if (hasText) {
        if (row.cells) {
            left += row.cells->X(startIx - row.start);
            right += row.cells->X(endIx - row.start);
        } else if (row.pieceCount > 0) {
            hasText =
                InputTokenRangeEdges(ctx, row, startIx, endIx, &left, &right);
        } else if (ElTextRangeRects(
                       ctx, row.text, row.DisplayOffset(startIx - row.start),
                       row.DisplayOffset(endIx - row.start), &rect, 1) > 0) {
            left = rect.x;
            right = rect.Right();
        } else {
            hasText = false;
        }
    }
    if (!hasText && !newline) {
        // Nothing shaped there (a lone '\r'): only a newline cell, if
        // the range has one, is left to draw.
        return false;
    }
    if (!hasText && row.len > 0) {
        // The newline cell alone, where the row's text ends.
        Bounds whole = {};
        if (row.cells) {
            left = right = row.text->x + row.cells->Width();
        } else if (row.pieceCount > 0) {
            left = right = row.pieces[row.pieceCount - 1].el->Bounds().Right();
        } else if (ElTextRangeRects(ctx, row.text, 0, len(row.text->text),
                                    &whole, 1) > 0) {
            left = right = whole.x + whole.w;
        }
    }
    if (newline) {
        right +=
            row.cells ? row.cells->advance : ElTextSpaceWidth(ctx, row.text);
    }
    float top = row.text->y;
    RangeCorners c;
    c.topLeft = {left, top};
    c.topRight = {right, top};
    c.bottomLeft = {left, top + p->lineH};
    c.bottomRight = {right, top + p->lineH};
    *out = c;
    return true;
}

static int RangeDecorationCorners(PaintCtx* ctx, const RangeDecorationPaint* p,
                                  Selection range, Vec<RangeCorners>* out) {
    int before = len(*out);
    for (int r = 0; r < p->nRows; r++) {
        RangeCorners corners;
        if (RangeDecorationRowCorners(ctx, p, p->rows[r], range, &corners)) {
            VecAppend(*out, corners);
        }
    }
    return len(*out) - before;
}

// What InputLastRangeCorners and its siblings read: every visual row the
// element built, whether or not a decoration lies over it, and the
// decorations' own paint when there was one.
struct InputPaintedRows {
    uint64_t docVersion = 0;
    RangeDecorationPaint geometry;
    RangeDecorationPaint* decorations = nullptr;
    bool hasShapedPieces = false;
    // What the column painted the active line from.
    const struct EditorUnderlay* underlay = nullptr;
};

static const RangeDecorationRow* ApplySingleLineDecorations(
    Ctx* cx, InputState* s, El* text, int length, const TabShown& shown,
    const ArenaVec<InputTokenPiece>* pieces) {
    int count = InputDecorationSpans(s, nullptr, 0);
    if (count <= 0 || count > INT_MAX / (int)sizeof(TextSpan)) return nullptr;
    Arena* a = cx->a;
    auto* spans = (TextSpan*)Alloc(a, count * (int)sizeof(TextSpan));
    if (!spans) return nullptr;
    count = InputDecorationSpans(s, spans, count);
    int first = 0;
    if (pieces) {
        for (const InputTokenPiece& piece : *pieces) {
            if (!piece.chip) {
                ApplyInputDocumentSpans(piece.el, spans, count, piece.start,
                                        piece.end, {}, &first, nullptr, 0,
                                        s && s->disabled);
            }
        }
    } else {
        ApplyInputDocumentSpans(text, spans, count, 0, length, shown, &first,
                                nullptr, 0, s && s->disabled);
        if (!text->lifecycle || !text->lifecycle->fontRanges.count)
            return nullptr;
    }

    auto* row = ArenaNew<RangeDecorationRow>(a);
    if (!row) return nullptr;
    row->text = text;
    row->len = row->lineLen = length;
    row->tabMap = shown.map;
    if (pieces) {
        row->pieces = pieces->Flatten(a);
        if (!row->pieces) return nullptr;
        row->pieceCount = len(*pieces);
    }
    if (cx->win) {
        auto* painted = ArenaNew<InputPaintedRows>(a);
        if (painted) {
            painted->docVersion = s->docVersion;
            painted->hasShapedPieces = true;
            painted->geometry.rows = row;
            painted->geometry.nRows = 1;
            painted->geometry.lineH = s->lastLineH;
            s->paintedRows = painted;
            s->paintedRowsFrame = cx->win->frameSeq;
        }
    }
    return row;
}

static const InputPaintedRows* LastPaintedRows(const InputState* s,
                                               const Window* win) {
    // The frame counter moves on as a frame ends, so the rows are the last
    // finished frame's exactly when it is one past the frame they were
    // built in.
    if (!s || !win || !s->paintedRows ||
        s->paintedRowsFrame + 1 != win->frameSeq) {
        return nullptr;
    }
    return s->paintedRows;
}

static const RangeDecorationRow* LastShapedInputRow(const InputState* s,
                                                    PaintCtx* ctx, int start,
                                                    int length) {
    const InputPaintedRows* painted =
        ctx ? LastPaintedRows(s, ctx->window) : nullptr;
    if (!painted || !painted->hasShapedPieces ||
        painted->docVersion != s->docVersion) {
        return nullptr;
    }
    for (int i = 0; i < painted->geometry.nRows; i++) {
        const RangeDecorationRow& row = painted->geometry.rows[i];
        if (row.start == start && row.len == length && row.HasShapedPieces()) {
            return &row;
        }
    }
    return nullptr;
}

bool InputLastWindowedLine(const InputState* s, const Window* win, int start,
                           Selection* shaped) {
    const InputPaintedRows* painted = LastPaintedRows(s, win);
    if (!painted || painted->docVersion != s->docVersion || !shaped)
        return false;
    for (int i = 0; i < painted->geometry.nRows; ++i) {
        const auto& row = painted->geometry.rows[i];
        if (row.start == start && row.cells) {
            *shaped = {row.cells->checked.start, row.cells->checked.end};
            return true;
        }
    }
    return false;
}

// Counts the rows last frame painted for which `want(row)` holds, handing
// each to `fill(row, n)` while it is under `cap` and `out` is set — the
// shape of every query on the painted rows. 0 when nothing was painted.
template <typename Want, typename Fill>
static int CountPaintedRows(const InputState* s, const Window* win, bool out,
                            int cap, Want want, Fill fill) {
    const InputPaintedRows* pr = LastPaintedRows(s, win);
    if (!pr) {
        return 0;
    }
    int n = 0;
    for (int i = 0; i < pr->geometry.nRows; i++) {
        const RangeDecorationRow& row = pr->geometry.rows[i];
        if (!want(row)) {
            continue;
        }
        if (n < cap && out) {
            fill(row, n);
        }
        n++;
    }
    return n;
}

int InputLastPaintedRows(const InputState* s, const Window* win, Selection* out,
                         int cap) {
    return CountPaintedRows(
        s, win, out != nullptr, cap,
        [](const RangeDecorationRow& row) { return row.first; },
        [&](const RangeDecorationRow& row, int n) {
            out[n] = Selection{row.lineStart, row.lineStart + row.lineLen};
        });
}

int InputLastVisualRows(const InputState* s, Window* win,
                        InputPaintedVisualRow* out, int cap) {
    return CountPaintedRows(
        s, win, out != nullptr, cap,
        [](const RangeDecorationRow&) { return true; },
        [&](const RangeDecorationRow& row, int n) {
            if (!row.text) {
                return;
            }
            InputPaintedVisualRow& v = out[n];
            v.start = row.start;
            v.len = row.len;
            v.lineStart = row.lineStart;
            v.lineLen = row.lineLen;
            v.lastOfLine = row.last;
            v.text = row.text->Bounds();
            v.width = 0;
            Bounds whole = {};
            if (row.len > 0 && row.text->kind == ElKind::Text &&
                ElTextRangeRects(&win->paint, row.text, 0, row.len, &whole, 1) >
                    0) {
                v.width = whole.x + whole.w - row.text->x;
            }
        });
}

int InputLastRangeCorners(const InputState* s, Window* win, Selection range,
                          Vec<RangeCorners>* out) {
    const InputPaintedRows* pr = LastPaintedRows(s, win);
    if (!pr || !out) {
        return 0;
    }
    return RangeDecorationCorners(&win->paint, &pr->geometry, range, out);
}

bool InputLastRangeDecorationPaths(const InputState* s, const Window* win,
                                   int* fills, int* frames) {
    int nFills = 0, nFrames = 0;
    const InputPaintedRows* pr = LastPaintedRows(s, win);
    const RangeDecorationPaint* p = pr ? pr->decorations : nullptr;
    for (int i = 0; p && i < p->nPaths; i++) {
        if (p->paths[i].stroke > 0) {
            nFrames++;
        } else {
            nFills++;
        }
    }
    if (fills) {
        *fills = nFills;
    }
    if (frames) {
        *frames = nFrames;
    }
    return pr != nullptr;
}

static void AddRangeDecorationPath(RangeDecorationPaint* p,
                                   RangeDecorationPath path,
                                   const Vec<Point>& points) {
    path.n = len(points);
    if (path.n == 0) return;
    path.points = (Point*)Alloc(p->arena, (int)sizeof(Point) * path.n);
    if (!path.points) return;
    memcpy(path.points, points.els, sizeof(Point) * (size_t)path.n);
    p->paths[p->nPaths++] = path;
}

// Whether the bytes of the row may not stand from left to right in their order.
static bool RowMayBeBidi(const InputState* s, const RangeDecorationRow& row) {
    Str text = Str(InputValue(s).s + row.start, row.len);
    for (int at = 0; at < len(text);) {
        uint32_t code = 0;
        at += std::max(1, Utf8At(text, at, &code));
        if (code >= 0x590 && (code < 0x900 || code == 0x200F ||
                              (code >= 0x202A && code < 0x206A) ||
                              (code >= 0xFB1D && code < 0xFF00) ||
                              (code >= 0x10800 && code < 0x11000) ||
                              (code >= 0x1E800 && code < 0x1F000))) {
            return true;
        }
    }
    return false;
}

// layout_document_highlights: the fills of the uses of the name at the caret,
// in one walk over the rows. Only the ones in view are measured: a long line is
// one visible line, but most of it can be out of view.
static void BuildDocumentHighlightPaths(PaintCtx* ctx, const InputState* s,
                                        RangeDecorationPaint* p, Bounds mask) {
    const DocumentHighlightRange* all = p->highlights;
    int count = p->nHighlights;
    int next = 0;
    Vec<RangeCorners> corners;
    auto finish = [&](bool isWrite) {
        if (len(corners) == 0) return;
        RangeDecorationPath path;
        // Without the hue of the selection, which the search matches share.
        // Both are painted above these fills.
        path.color = RgbaOpacity(p->foreground, isWrite ? 0.24f : 0.12f);
        Vec<Point> points;
        FrameOutlinePoints(corners.els, len(corners), &points);
        AddRangeDecorationPath(p, path, points);
        VecClear(corners);
    };
    for (int r = 0; r < p->nRows && next < count; r++) {
        const RangeDecorationRow& row = p->rows[r];
        int rowEnd = row.start + row.len;
        // The highlights that end in this row.
        int end = next;
        for (int hi = count; end < hi;) {
            int mid = end + (hi - end) / 2;
            if (all[mid].range.end <= rowEnd) {
                end = mid + 1;
            } else {
                hi = mid;
            }
        }
        bool inView = row.text && row.text->y < mask.Bottom() &&
                      row.text->y + p->lineH > mask.y;
        auto cornersOf = [&](int i, RangeCorners* out) {
            return RangeDecorationRowCorners(ctx, p, row, all[i].range, out);
        };
        RangeCorners one;
        // The one that began in a row above.
        if (len(corners) > 0 && next < end) {
            if (inView && cornersOf(next, &one)) VecAppend(corners, one);
            finish(all[next].isWrite);
            next++;
        }
        if (inView && end - next > 1 && !RowMayBeBidi(s, row)) {
            int hi = end;
            while (next < hi) {
                int mid = next + (hi - next) / 2;
                if (cornersOf(mid, &one) && one.topRight.x > mask.x) {
                    hi = mid;
                } else {
                    next = mid + 1;
                }
            }
            for (; next < end && cornersOf(next, &one) &&
                   one.topLeft.x < mask.Right();
                 next++) {
                VecAppend(corners, one);
                finish(all[next].isWrite);
            }
            next = end;
        }
        for (; next < end; next++) {
            if (inView && cornersOf(next, &one) && one.topRight.x > mask.x &&
                one.topLeft.x < mask.Right()) {
                VecAppend(corners, one);
            }
            finish(all[next].isWrite);
        }
        // The one that goes on in the row below.
        if (inView && next < count && all[next].range.start <= rowEnd &&
            cornersOf(next, &one)) {
            VecAppend(corners, one);
        }
    }
    if (next < count) finish(all[next].isWrite);
}

static void BuildRangeDecorationPaths(PaintCtx* ctx, const InputState* s,
                                      RangeDecorationPaint* p,
                                      Bounds contentMask) {
    p->built = true;
    p->paths = (RangeDecorationPath*)Alloc(
        p->arena,
        (int)sizeof(RangeDecorationPath) * (p->nDecorations + p->nHighlights));
    if (!p->paths) {
        return;
    }
    // Below the fills of the application, which can stand for more than a name.
    BuildDocumentHighlightPaths(ctx, s, p, contentMask);
    float scale = ctx->dpi > 0 ? ctx->dpi / 96.f : 1.f;
    // Fills first, then frames: Rust collects the two separately and paints
    // every fill before any frame.
    for (int pass = 0; pass < 2; pass++) {
        RangeDecorationStyle want = pass == 0 ? RangeDecorationStyle::Fill
                                              : RangeDecorationStyle::Frame;
        for (int i = 0; i < p->nDecorations; i++) {
            const RangeDecoration& d = *p->decorations[i];
            if (d.style != want) {
                continue;
            }
            Vec<RangeCorners> corners;
            if (RangeDecorationCorners(ctx, p, d.range, &corners) == 0) {
                continue;
            }
            RangeDecorationPath path;
            Vec<Point> points;
            if (want == RangeDecorationStyle::Fill) {
                path.color =
                    d.hasColor ? d.color : RgbaOpacity(p->foreground, 0.12f);
                FrameOutlinePoints(corners.els, len(corners), &points);
            } else {
                path.color = d.hasColor ? d.color : p->foreground;
                PadFrameCorners(corners.els, len(corners), 1.f);
                FrameOutlinePoints(corners.els, len(corners), &points);
                path.stroke =
                    SnapFrameOutline(points.els, len(points), 1.f, scale);
                if (!ClampFrameToContentMask(points.els, len(points),
                                             path.stroke, contentMask)) {
                    continue;
                }
            }
            AddRangeDecorationPath(p, path, points);
        }
    }
}

// What the editor's column paints before its rows: the active line's wash and
// then every range decoration, each path once for the whole editor. It also
// keeps what the column was built from so prepaint can build it again.
struct EditorLineIcon {
    Str path = {};
    float y = 0.f;
    Rgba color = {};
};

// The outlines of the brackets at the carets, over the rows of the column.
struct BracketOutlines {
    // The rows that were built.
    const RangeDecorationPaint* geometry = nullptr;
    const struct EditorUnderlay* underlay = nullptr;
    El* completion = nullptr; // the first line of an inline completion
    Rgba color = {};
    ArenaVec<Bounds> painted;
};

struct EditorUnderlay {
    InputState* state = nullptr;
    BracketOutlines* brackets = nullptr;
    RangeDecorationPaint* decorations = nullptr;
    El* placeholder = nullptr; // the cue of an empty editor
    El* activeLine = nullptr;  // the caret line's band, gutter and all
    Rgba activeColor = {};
    float activeBleedL = 0;
    Ctx cx = {};
    InputEditorStyle projected = {};
    float layoutViewH = 0;
    Selection cellBand = {};
    float cellAdvance = 0;
    float textReservation = 0;
    bool lineNumbers = false;
    float textOriginOffset = 0;
    ArenaVec<El*> gutters;
    ArenaVec<El*> gutterMarks;
    float gutterStrip = 0;
    float decorationsX = 0;
    float iconX = 0;
    float iconSize = 0;
    float iconTop = 0;
    bool mirrorMarks = false;
    float leftGutterInset = 0;
    float gutterGap = 0;
    float laneX[kGutterColumnCount] = {};
    float laneWidths[kGutterColumnCount] = {};
    float gutterOriginX = 0;
    Bounds gutterHit = {};
    double paintedScrollY = 0;
    Bounds textMask = {};
    El** lineBands = nullptr;
    Selection bandRows = {};
    const InputIndentGuideRow* indentGuides = nullptr;
    Rgba indentGuideColor = {};
    Rgba activeIndentGuideColor = {};
    float indentGuideStep = 0;
    ArenaVec<LineDecorationBackground> lineBackgrounds;
    ArenaVec<EditorLineIcon> lineIcons;
    // layout_folded_lines: one quad per folded line, painted under the text
    // and under the active-line wash. The bands are the lines themselves.
    El* foldBands[64] = {};
    int nFoldBands = 0;
    Rgba foldColor = {};
};

static int GuideIndent(Str text, const Vec<int>& starts, int row, TabSize tab) {
    int start = starts[row];
    int end = row + 1 < len(starts) ? starts[row + 1] - 1 : len(text);
    for (int i = start; i < end; i++) {
        char ch = text.s[i];
        if (ch != ' ' && ch != '\t' && ch != '\r') {
            return tab.IndentCount(Str(text.s + start, end - start));
        }
    }
    return -1;
}

InputIndentGuideRow* InputIndentGuideRows(Arena* a, const InputState* state,
                                          Selection rows, int tabWidth,
                                          int cursorRow) {
    const Vec<int>& starts = InputLineStarts(state);
    if (tabWidth <= 0 || rows.start < 0 || rows.end <= rows.start ||
        rows.end > len(starts)) {
        return nullptr;
    }
    int n = rows.end - rows.start;
    auto* guides =
        (InputIndentGuideRow*)Alloc(a, (int)sizeof(InputIndentGuideRow) * n);
    if (!guides) return nullptr;

    constexpr int kContextScanLines = 200;
    constexpr int kHidden = INT32_MIN;
    Str text = InputValue(state);
    TabSize tab = {tabWidth};
    bool folding = LayoutModeIsFolding(state->mode);
    auto hidden = [&](int row) {
        return folding && FoldMapLineHidden(&state->folds, row);
    };
    auto context = [&](int row, int stop, int step, bool visible) {
        for (; row != stop; row += step) {
            if (visible && hidden(row)) continue;
            int indent = GuideIndent(text, starts, row, tab);
            if (indent >= 0) return indent;
        }
        return -1;
    };
    int above =
        std::max(0, context(rows.start - 1,
                            std::max(-1, rows.start - 1 - kContextScanLines),
                            -1, false));
    int below = std::max(0, context(rows.end,
                                    rows.end + std::min(kContextScanLines,
                                                        len(starts) - rows.end),
                                    1, false));
    int previous = above;
    for (int i = 0; i < n; i++) {
        int row = rows.start + i;
        if (hidden(row)) {
            guides[i] = {kHidden, -1};
            continue;
        }
        int indent = GuideIndent(text, starts, row, tab);
        if (indent >= 0) previous = indent;
        // A negative entry stores the preceding nonblank indentation for
        // lookup during the reverse pass.
        guides[i] = {indent < 0 ? -1 - previous : indent, -1};
    }
    int next = below;
    auto guideCount = [&](int indent) {
        return indent / tabWidth + (indent % tabWidth != 0);
    };
    for (int i = n - 1; i >= 0; i--) {
        int indent = guides[i].count;
        if (indent == kHidden) {
            guides[i].count = 0;
            continue;
        }
        if (indent < 0) {
            previous = -1 - indent;
            int low = std::min(previous, next);
            int high = std::max(previous, next);
            indent = low + std::min(tabWidth, high - low);
        } else {
            next = indent;
        }
        guides[i].count = guideCount(indent);
    }

    if (cursorRow < rows.start || cursorRow >= rows.end || hidden(cursorRow)) {
        return guides;
    }
    int cursor = cursorRow - rows.start;
    int indent = GuideIndent(text, starts, cursorRow, tab);
    int last = context(cursorRow - 1, rows.start - 1, -1, true);
    int following = context(cursorRow + 1, rows.end, 1, true);
    int level = guides[cursor].count - 1;
    int start = cursor;
    int end = cursor;
    if (indent >= 0 && (following < 0 ? below : following) > indent) {
        // The cursor line opens a block immediately below it.
        level = guideCount(indent);
        start = end = cursor + 1;
    } else if (indent >= 0 && (last < 0 ? above : last) > indent) {
        // The cursor line closes the block above it.
        level = guideCount(indent);
    }
    if (level < 0) return guides;
    // Hidden lines do not interrupt a block, since they occupy no rows.
    if (start == cursor) {
        while (start > 0 && (guides[start - 1].count > level ||
                             hidden(rows.start + start - 1))) {
            start--;
        }
    }
    if (end != cursor || guides[cursor].count > level) {
        while (end < n &&
               (guides[end].count > level || hidden(rows.start + end))) {
            end++;
        }
    }
    for (int i = start; i < end; i++) {
        if (guides[i].count > level) guides[i].active = level;
    }
    return guides;
}

static void TrackEditorLineBands(EditorUnderlay* u, Arena* a, Selection rows) {
    int count = rows.end - rows.start;
    u->lineBands = (El**)Alloc(a, (int)sizeof(El*) * count);
    if (u->lineBands) {
        memset(u->lineBands, 0, sizeof(El*) * (size_t)count);
        u->bandRows = rows;
    }
}

static bool EditorLineBandVisible(const El* band, Bounds viewport) {
    return band && band->y < viewport.Bottom() &&
           band->Bounds().Bottom() > viewport.y;
}

static void PaintEditorLineBackgrounds(PaintCtx* ctx, EditorUnderlay* u,
                                       Bounds viewport) {
    if (!u->lineBands) {
        return;
    }
    u->lineBackgrounds.Truncate(0);
    u->lineIcons.Truncate(0);
    Selection visible = u->bandRows;
    while (visible.start < visible.end &&
           !EditorLineBandVisible(
               u->lineBands[visible.start - u->bandRows.start], viewport)) {
        visible.start++;
    }
    while (visible.end > visible.start &&
           !EditorLineBandVisible(
               u->lineBands[visible.end - 1 - u->bandRows.start], viewport)) {
        visible.end--;
    }
    ArenaVec<LineDecoration> decorations;
    InputLineDecorationsForRows(u->state, visible, &u->cx, &decorations);
    for (const auto& decoration : decorations) {
        const El* band = u->lineBands[decoration.row - u->bandRows.start];
        if (!EditorLineBandVisible(band, viewport)) {
            continue;
        }
        if (u->iconSize > 0 && len(decoration.gutterIcon)) {
            Rgba color = decoration.gutterIconColor;
            if (u->state->disabled) color = RgbaOpacity(color, 0.5f);
            u->lineIcons.Append(
                u->cx.a, {decoration.gutterIcon, band->y + u->iconTop, color});
        }
        if (!decoration.hasBackground) continue;
        Bounds bounds = {viewport.x, band->y, viewport.w, band->h};
        Rgba color = decoration.background;
        if (u->state->disabled) {
            color = RgbaOpacity(color, 0.5f);
        }
        u->lineBackgrounds.Append(u->cx.a, {decoration.row, bounds, color});
        FillRound(ctx, bounds.x, bounds.y, bounds.w, bounds.h, 0,
                  PaintFade(ctx, color));
    }
}

static float InputViewportHeight(Ctx* cx, const InputState* state);

struct AutoGrowTextareaMeasure {
    EditorUnderlay* column = nullptr;
    float font = 0;
    float wrapFont = 0;
    float lineHeight = 0;
    uint16_t fontWord = 0;
};

static Size MeasureAutoGrowTextarea(PaintCtx* paint, const El* leaf, Size known,
                                    Size available) {
    const auto* measure = (const AutoGrowTextareaMeasure*)leaf->customUser;
    EditorUnderlay* column = measure->column;
    InputState* state = column->state;
    float width = known.w >= 0 ? known.w : available.w;
    LayoutMode mode = state->mode;
    if (width >= 0) {
        float wrapWidth =
            std::max(1.f, width - column->textReservation - kEditorRightMargin);
        MeasureTokenWidths(&column->cx, state, column->projected, measure->font,
                           measure->lineHeight, wrapWidth);
        InputUpdateWrapMap(state, paint, wrapWidth, measure->wrapFont,
                           measure->fontWord);
        int rows =
            state->wrap.valid ? state->wrap.totalRows : InputLinesLen(state);
        LayoutModeSetRows(&mode, rows);
    }
    float height = LayoutModeRows(mode) * measure->lineHeight;
    return {std::max(0.f, width),
            InputCeilToDevicePixel(height, paint ? paint->dpi : 0.f)};
}

// element.rs prepaint: wrap and resolve the requested scroll using the
// bounds this frame laid out. A height change also asks for another frame
// so the containing auto-grow field can follow.
static void LayoutEditorRows(PaintCtx* ctx, El* e, void* user) {
    EditorUnderlay* u = (EditorUnderlay*)user;
    InputState* s = u ? u->state : nullptr;
    if (!s || e->w <= 0 || LayoutInScratchPass()) {
        return;
    }
    bool measured = e->first && e->first->lifecycle &&
                    e->first->lifecycle
                            ->layoutMeasureSize == &MeasureAutoGrowTextarea;
    if (measured) {
        float viewH =
            s->limitedViewH > 0 ? std::min(e->h, s->limitedViewH) : e->h;
        InputRevealCaretOnResize(s, e->w, viewH, s->lastLineH);
        s->viewH = viewH;
    }
    Selection finalBand =
        u->cellAdvance > 0
            ? InputCellBand(s->scrollX,
                            std::max(0.f, s->viewW - u->textReservation),
                            u->cellAdvance)
            : Selection{};
    bool sameBand = finalBand.start == u->cellBand.start &&
                    finalBand.end == u->cellBand.end;
    if (!s->softWrap && sameBand &&
        u->layoutViewH == InputViewportHeight(&u->cx, s)) {
        return;
    }
    s->contentBox = e->Bounds();
    float oldScroll = InputLayoutScrollY(s);
    Ctx cx = u->cx;
    s->wrap.buildingRows = true;
    El* fresh = Textarea::New(&cx, s, u->projected, u->lineNumbers);
    s->wrap.buildingRows = false;
    if (!fresh || !fresh->first) {
        return;
    }
    float was = e->h;
    e->prePaint = nullptr;
    e->first = fresh->first;
    e->last = fresh->last;
    e->customPaint = fresh->customPaint;
    e->customUser = fresh->customUser;
    // A band rebuilt for a taller viewport can discover a wider line.
    // Resolve X again before positioning the new runs and their carets.
    if (!s->softWrap && fresh->style.minW > e->w) {
        e->style.minW = fresh->style.minW;
        s->contentW = std::max(s->contentW, fresh->style.minW);
        float oldX = s->scrollX;
        s->scrollX = InputClampHorizontalScrollOffset(
            s->hasDeferredScroll ? s->deferredScrollX : oldX, s->contentW,
            s->viewW, s->align != 0);
        e->x += oldX - s->scrollX;
    }
    IdsCollectChildren(e);
    e->y += oldScroll - InputLayoutScrollY(s);
    LayoutEl(ctx, e, e->x, e->y, e->w, 0, e->laidFont, e->style.color);
    if (!measured && e->h != was && ctx->window) {
        AppInvalidate(ctx->window);
    }
}

static void LayoutEditorColumn(PaintCtx* ctx, El* e, void* user) {
    LayoutEditorRows(ctx, e, user);
    // The rows can be new ones, and their underlay with them.
    auto* u = (EditorUnderlay*)e->customUser;
    El* cue = u ? u->placeholder : nullptr;
    if (!cue) return;
    const InputState* s = u->state;
    float width = e->Bounds().Right() - cue->x;
    if (s->gutterSide == Side::Right) width -= s->gutterLaneW;
    ElShortenLines(ctx, cue, s->placeholder, std::max(0.f, width));
}

static void PaintEditorUnderlay(PaintCtx* ctx, El* e, void* user) {
    EditorUnderlay* u = (EditorUnderlay*)user;
    if (!u || !u->state) {
        return;
    }
    // LayoutEditorColumn has wrapped the rows to this column already, unless
    // the column was laid out inside a measure, which it leaves alone; the
    // frame after wraps to it then.
    InputState* s = u->state;
    s->textOriginOffset = u->textOriginOffset;
    Bounds viewport = ctx->hasHitMask ? ctx->hitMask : e->Bounds();
    bool rightGutter = s->gutterSide == Side::Right;
    float fixedX = e->x + s->scrollX;
    float gutterX = fixedX + u->leftGutterInset;
    float left = fixedX + (rightGutter ? u->textOriginOffset
                                       : gutterX - fixedX + s->gutterLaneW);
    float right = viewport.Right();
    if (rightGutter && s->gutterLaneW > 0) {
        if (s->viewW > 0) {
            right = std::min(right, fixedX + s->viewW);
        }
        right -= s->gutterLaneW;
        gutterX = right;
    }
    u->paintedScrollY = s->scrollY;
    u->gutterOriginX = gutterX;
    if (s->gutterLaneW > 0 || u->gutterGap > 0) {
        float x = gutterX - (rightGutter ? u->gutterGap : 0);
        float visibleLeft = std::max(x, viewport.x);
        float visibleRight =
            std::min(x + s->gutterLaneW + u->gutterGap, viewport.Right());
        u->gutterHit = {visibleLeft, viewport.y,
                        std::max(0.f, visibleRight - visibleLeft), viewport.h};
    }
    for (int i = 0; i < len(u->gutters); i++) {
        El* gutter = u->gutters[i];
        gutter->PaintOffset(gutterX - gutter->x, 0);
        if (i == 0) {
            s->gutterBox = {gutterX, gutter->y, gutter->w, gutter->h};
        }
    }
    for (int i = 0; i < len(u->gutterMarks); i++) {
        El* mark = u->gutterMarks[i];
        float x = mark->x - e->x;
        if (u->mirrorMarks) x = u->gutterStrip - x - mark->w;
        mark->PaintOffset(gutterX + u->decorationsX + x - mark->x, 0);
    }
    left = ClampF(left, viewport.x, viewport.x + viewport.w);
    u->textMask = {left, viewport.y, std::max(0.f, right - left), viewport.h};
    PaintEditorLineBackgrounds(ctx, u, viewport);
    if (s->softWrap && e->w > 0 && e->w != s->wrap.measuredWidth &&
        ctx->window) {
        AppInvalidate(ctx->window);
    }
    if (u->nFoldBands > 0 && u->foldColor.a != 0) {
        for (int i = 0; i < u->nFoldBands; i++) {
            const El* band = u->foldBands[i];
            if (!band || band->w <= 0 || band->h <= 0) {
                continue;
            }
            FillRound(ctx, band->x, band->y, band->w, band->h, 0,
                      PaintFade(ctx, u->foldColor));
            if (s && !s->lastFoldBackgroundSet) {
                s->lastFoldBackground = {band->x, band->y, band->w, band->h};
                s->lastFoldBackgroundSet = true;
            }
        }
    }
    if (u->activeLine && u->activeColor.a != 0) {
        const El* band = u->activeLine;
        FillRound(ctx, band->x - u->activeBleedL, band->y,
                  band->w + u->activeBleedL, band->h, 0,
                  PaintFade(ctx, u->activeColor));
    }
    for (const EditorLineIcon& icon : u->lineIcons) {
        SvgDraw(ctx, icon.path, gutterX + u->iconX, icon.y, u->iconSize,
                PaintFade(ctx, icon.color));
    }
    if (u->indentGuides && u->indentGuideStep > 0 && u->textMask.w > 0) {
        CanvasPushClip(ctx, u->textMask.x, u->textMask.y, u->textMask.w,
                       u->textMask.h);
        float origin = e->x + u->textOriginOffset;
        // Skip guides left of the visible text column in scrolled rows.
        float first =
            std::max(0.f, (u->textMask.x - origin) / u->indentGuideStep);
        for (int i = 0; i < u->bandRows.end - u->bandRows.start; i++) {
            const El* band = u->lineBands[i];
            if (!EditorLineBandVisible(band, u->textMask)) continue;
            const auto& guides = u->indentGuides[i];
            if (first >= (float)guides.count) continue;
            for (int level = (int)first; level < guides.count; level++) {
                float x = origin + u->indentGuideStep * (float)level;
                if (x >= u->textMask.Right()) break;
                Rgba color = level == guides.active && u->activeIndentGuideColor
                                                               .a != 0
                                 ? u->activeIndentGuideColor
                                 : u->indentGuideColor;
                CanvasFillRect(ctx, x, band->y, 1, band->h, color);
            }
        }
        CanvasPopClip(ctx);
    }
    RangeDecorationPaint* p = u->decorations;
    if (!p) {
        return;
    }
    if (!p->built) {
        BuildRangeDecorationPaths(ctx, u->state, p, u->textMask);
    }
    for (int i = 0; i < p->nPaths; i++) {
        const RangeDecorationPath& path = p->paths[i];
        Path* shape = PathNew(ctx, true);
        if (!shape) {
            continue;
        }
        PathMoveTo(shape, path.points[0].x, path.points[0].y);
        for (int k = 1; k < path.n; k++) {
            PathLineTo(shape, path.points[k].x, path.points[k].y);
        }
        PathClose(shape);
        Rgba c = PaintFade(ctx, path.color);
        if (path.stroke > 0) {
            PathStroke(ctx, shape, path.stroke, c);
        } else {
            PathFill(ctx, shape, c);
        }
        PathFree(shape);
    }
}

static void MaskEditorText(El* el, const EditorUnderlay* underlay) {
    if (underlay) {
        if (!el->lifecycle) {
            el->lifecycle = ArenaNew<ElLifecycle>(el->arena);
        }
        if (el->lifecycle) {
            el->lifecycle->paintMask = &underlay->textMask;
        }
    }
}

static void StrokeBracket(PaintCtx* ctx, Bounds box, Rgba color) {
    float scale = ctx->dpi > 0 ? ctx->dpi / 96.f : 1.f;
    auto snap = [scale](float v) { return roundf(v * scale) / scale; };
    float line = std::max(1.f, roundf(scale)) / scale;
    float left = snap(box.x);
    float top = snap(box.y);
    float w = snap(box.Right()) - left;
    float h = snap(box.Bottom()) - top;
    // The corners are not painted twice, because the color is translucent.
    CanvasFillRect(ctx, left, top, w, line, color);
    CanvasFillRect(ctx, left, top + h - line, w, line, color);
    CanvasFillRect(ctx, left, top + line, line, h - 2 * line, color);
    CanvasFillRect(ctx, left + w - line, top + line, line, h - 2 * line, color);
}

// layout_bracket_matches: the brackets at the carets and their partners, in the
// visible rows. Rust paints them under the text. Here the row that draws the
// text draws its selection too, which the outlines have to be over.
static void PaintBracketOutlines(PaintCtx* ctx, El*, void* user) {
    auto* p = (BracketOutlines*)user;
    const Vec<Selection>& matches = p->underlay->state->bracketMatches.ranges;
    const RangeDecorationPaint* geometry = p->geometry;
    p->painted.Truncate(0);
    for (int r = 0; r < geometry->nRows; r++) {
        const RangeDecorationRow& row = geometry->rows[r];
        int lo = 0;
        for (int hi = len(matches); lo < hi;) {
            int mid = lo + (hi - lo) / 2;
            if (matches[mid].end <= row.start) {
                lo = mid + 1;
            } else {
                hi = mid;
            }
        }
        for (; lo < len(matches) && matches[lo].start < row.start + row.len;
             lo++) {
            RangeCorners corners;
            if (!RangeDecorationRowCorners(ctx, geometry, row, matches[lo],
                                           &corners)) {
                continue;
            }
            Bounds box = {corners.topLeft.x, corners.topLeft.y,
                          corners.topRight.x - corners.topLeft.x,
                          geometry->lineH};
            if (box.w <= 0) continue;
            // An inline completion covers the text after the caret, and would
            // leave a piece of an outline that reaches into it.
            if (const El* cover = p->completion) {
                float x = cover->x + cover->paintDx;
                float y = cover->y + cover->paintDy;
                float overW =
                    std::min(box.Right(), x + cover->w) - std::max(box.x, x);
                float overH =
                    std::min(box.Bottom(), y + cover->h) - std::max(box.y, y);
                // Rows that only touch can overlap by a rounding error.
                if (overW > 0 && overH >= 1.f) continue;
            }
            StrokeBracket(ctx, box, PaintFade(ctx, p->color));
            p->painted.Append(p->underlay->cx.a, box);
        }
    }
}

struct InlineCompletionLine {
    const EditorUnderlay* underlay = nullptr;
    Rgba background = {};
};

Bounds InputInlineCompletionLineBounds(Bounds line, Bounds view) {
    return {view.x, line.y, view.w, line.h};
}

// The background of a completion's line below the caret. It is as wide as the
// view, however far the text is scrolled, because a mark that goes from the
// line above to the one below passes behind it.
static void PaintInlineCompletionLine(PaintCtx* ctx, El* line, void* user) {
    const auto* ghost = static_cast<const InlineCompletionLine*>(user);
    if (ghost->background.a == 0) return;
    Bounds view = ghost->underlay   ? ghost->underlay->textMask
                  : ctx->hasHitMask ? ctx->hitMask
                                    : line->Bounds();
    Bounds fill = InputInlineCompletionLineBounds(line->Bounds(), view);
    CanvasFillRect(ctx, fill.x, fill.y, fill.w, fill.h, ghost->background);
}

bool InputLastTextMask(const InputState* s, const Window* win, Bounds* out) {
    const InputPaintedRows* rows = LastPaintedRows(s, win);
    if (!rows || !rows->underlay) {
        return false;
    }
    if (out) {
        *out = rows->underlay->textMask;
    }
    return true;
}

int InputLastLineDecorationBackgrounds(const InputState* s, const Window* win,
                                       LineDecorationBackground* out, int cap) {
    const auto* rows = LastPaintedRows(s, win);
    if (!rows || !rows->underlay) {
        return 0;
    }
    const auto& backgrounds = rows->underlay->lineBackgrounds;
    int i = 0;
    for (const auto& background : backgrounds) {
        if (!out || i >= cap) break;
        out[i++] = background;
    }
    return len(backgrounds);
}

int InputLastBracketOutlines(const InputState* s, const Window* win,
                             Bounds* out, int cap) {
    const auto* rows = LastPaintedRows(s, win);
    if (!rows || !rows->underlay || !rows->underlay->brackets) return 0;
    int i = 0;
    for (const Bounds& outline : rows->underlay->brackets->painted) {
        if (!out || i >= cap) break;
        out[i++] = outline;
    }
    return len(rows->underlay->brackets->painted);
}

bool InputLastActiveLine(const InputState* s, const Window* win, Bounds* out) {
    const InputPaintedRows* pr = LastPaintedRows(s, win);
    const EditorUnderlay* u = pr ? pr->underlay : nullptr;
    if (!u || !u->activeLine || u->activeColor.a == 0) {
        return false;
    }
    if (out) {
        const El* band = u->activeLine;
        *out = {band->x - u->activeBleedL, band->y, band->w + u->activeBleedL,
                band->h};
    }
    return true;
}

void InputPushDiagnostic(InputState* s, const Diagnostic& diagnostic) {
    if (!s) return;
    // A server does not promise to report them in document order. Most come
    // in order, so the place is looked for from the end.
    int at = len(s->diagnostics);
    while (at > 0 && s->diagnostics[at - 1].range.start > diagnostic.range
                                                              .start) {
        at--;
    }
    VecInsertAt(s->diagnostics, at, diagnostic);
}

int InputLongestRow(const InputState* s) {
    if (!s) return 0;
    if (s->longestRow >= 0 && s->longestRowDoc == s->docVersion) {
        return s->longestRow;
    }
    // PlainLines keeps the longest line of every thousand rows, because Rust
    // has to walk the rope's text to measure a line. The line starts are an
    // index of the lengths already, so an edit scans that instead.
    const Vec<int>& starts = InputLineStarts(s);
    int n = len(starts);
    int row = 0;
    int longest = -1;
    for (int i = 0; i < n; i++) {
        int end = i + 1 < n ? starts[i + 1] - 1 : len(s->text);
        // Strictly longer, so a tie keeps the first row.
        if (end - starts[i] > longest) {
            longest = end - starts[i];
            row = i;
        }
    }
    s->longestRow = row;
    s->longestRowDoc = s->docVersion;
    return row;
}

// element.rs LongestLineKey. The byte-longest line is measured when the
// document or the font changes. Visible lines raise the stored width and
// never lower it, so scrolling the wide line away keeps the extent.
static void NoteUnwrappedExtent(InputState* state, PaintCtx* paint,
                                float laidFont, uint16_t word, int firstRow,
                                int endRow, InputLongLineCache* cells) {
    if (!state || state->softWrap) {
        return;
    }
    const Vec<int>& starts = InputLineStarts(state);
    int n = len(starts);
    int row = InputLongestRow(state);
    Str longest = InputSliceLine(state, row);
    int tab = state->mode.tabSize > 0 ? state->mode.tabSize : 2;
    bool same =
        state->longestLineSet && state->longestLineDoc == state->docVersion &&
        state->longestLineRow == row && state->longestLineLen == len(longest) &&
        state->longestLineFont == laidFont && state->longestLineWord == word &&
        state->longestLineTab == tab;
    struct ExtentMeasure {
        PaintCtx* paint;
        float font;
        uint16_t word;
    };
    ExtentMeasure em = {paint, laidFont, word};
    auto slice = [](void* user, Str text) -> float {
        ExtentMeasure* m = (ExtentMeasure*)user;
        return MeasureText(m->paint, text, m->font, 0, false, m->word).w;
    };
    float space = slice(&em, StrL(" "));
    float stop = space * (float)tab;
    auto widened = [&](Str line, int row) -> float {
        int start = starts[row];
        InlayRange hints = InlaysIn(state, start, start + len(line), true);
        if (!hints.count) {
            if (auto* index =
                    InputCellIndex(cells, paint, row, state->docVersion, line))
                return index->Width();
        }
        float width = 0;
        int at = 0;
        for (int i = 0; i < hints.count; i++) {
            const InputInlay& hint = hints.items[i];
            int offset = hint.offset - start;
            if (at < offset) {
                width += TabExpandedWidth(Str(line.s + at, offset - at), stop,
                                          slice, &em);
            }
            width += hint.width;
            at = offset;
        }
        return at < len(line)
                   ? width + TabExpandedWidth(Str(line.s + at, len(line) - at),
                                              stop, slice, &em)
                   : width;
    };
    float width = 0;
    if (same) {
        width = state->longestLineW;
    } else if (n > 0) {
        width = widened(longest, row);
    }
    if (len(state->text) > 0) {
        int lo = firstRow < 0 ? 0 : firstRow;
        int hi = endRow > n ? n : endRow;
        for (int i = lo; i < hi; i++) {
            if (LayoutModeIsFolding(state->mode) &&
                FoldMapLineHidden(&state->folds, i)) {
                continue;
            }
            Str line = InputSliceLine(state, i);
            float w = widened(line, i);
            if (w > width) {
                width = w;
            }
        }
    }
    state->longestLineSet = true;
    state->longestLineDoc = state->docVersion;
    state->longestLineRow = row;
    state->longestLineLen = len(longest);
    state->longestLineFont = laidFont;
    state->longestLineWord = word;
    state->longestLineTab = tab;
    state->longestLineW = width;
}

El* Textarea::New(Ctx* cx, InputState* state) {
    return New(cx, state, InputEditorStyle{});
}

// diagnostic_highlights. Normalize the diagnostic layer before applying it
// over syntax and application runs, so overlapping tags fade each byte once.
static const TextSpan* InputDiagnosticSpans(
    Arena* a, const Vec<Diagnostic>& diagnostics, int start, Str line,
    const TabShown& shown, DiagnosticColors colors, int* count) {
    constexpr float kUnnecessaryFade = 0.5f;
    ArenaVec<TextSpan> runs;
    for (const Diagnostic& diagnostic : diagnostics) {
        int lo = std::max(diagnostic.range.start - start, 0);
        int hi = std::min(diagnostic.range.end - start, len(line));
        if (hi <= lo) continue;

        bool unnecessary = false;
        bool deprecated = false;
        for (int i = 0; diagnostic.tags && i < diagnostic.nTags; i++) {
            unnecessary |= diagnostic.tags[i] == DiagnosticTag::Unnecessary;
            deprecated |= diagnostic.tags[i] == DiagnosticTag::Deprecated;
        }
        bool taggedHint = diagnostic.severity == DiagnosticSeverity::Hint &&
                          (unnecessary || deprecated);
        Rgba ink = colors.info;
        if (diagnostic.severity == DiagnosticSeverity::Error) {
            ink = colors.error;
        } else if (diagnostic.severity == DiagnosticSeverity::Warning) {
            ink = colors.warning;
        } else if (diagnostic.severity == DiagnosticSeverity::Hint) {
            ink = colors.hint;
        }

        TextSpan run;
        run.lo = MapTab(shown, RopeClipOffset(line, lo, Bias::Left));
        run.hi = MapTab(shown, RopeClipOffset(line, hi, Bias::Right));
        run.color = {0, 0, 0, 0};
        run.underline = !taggedHint && ink.a != 0;
        run.wavy = run.underline;
        if (run.underline) run.underlineColor = ink;
        if (deprecated) run.strikeThickness = 1.f;
        if (unnecessary) run.fadeOut = kUnnecessaryFade;
        if (run.underline || deprecated || unnecessary) runs.Append(a, run);
    }

    *count = 0;
    const TextSpan* spans = runs.Flatten(a);
    if (!spans) return nullptr;
    if (len(runs) <= 1) {
        *count = len(runs);
        return spans;
    }
    if (len(runs) > INT_MAX / (2 * (int)sizeof(TextSpan))) return nullptr;
    int cap = len(runs) * 2;
    auto* combined = (TextSpan*)Alloc(a, cap * (int)sizeof(TextSpan));
    auto* tmp = (TextSpan*)Alloc(a, cap * (int)sizeof(TextSpan));
    *count = InputComposeSpans(combined, 0, spans, len(runs), cap, tmp);
    for (int i = 0; i < *count; i++) {
        if (combined[i].fadeOut > 0) combined[i].fadeOut = kUnnecessaryFade;
    }
    return combined;
}

// The height the rows are virtualized against: what the field was laid out
// at, capped at the window (600 before there is one) so a mistaken content
// height still virtualizes, and the cap when nothing was laid out yet.
static float InputViewportHeight(Ctx* cx, const InputState* state) {
    float vh = state->viewH;
    float vhCap = 600.f;
    if (cx->win && cx->win->paint.viewH > 0) {
        vhCap = cx->win->paint.viewH;
    }
    if (vh <= 0 || vh > vhCap) {
        vh = vhCap;
    }
    return vh;
}

float InputCeilToDevicePixel(float height, float dpi) {
    float scale = dpi > 0 ? dpi / 96.f : 1.f;
    return ceilf(height * scale) / scale;
}

double InputFitContentHeightF64(double content, float viewport, float dpi) {
    double scale = dpi > 0 ? (double)dpi / 96. : 1.;
    return round(content * scale) <= round(viewport * scale) ? viewport
                                                             : content;
}

float InputFitContentHeight(float content, float viewport, float dpi) {
    return (float)InputFitContentHeightF64(content, viewport, dpi);
}

float InputLayoutScrollY(const InputState* s) {
    return s ? (float)std::max(0., s->scrollY - s->layoutOriginY) : 0.f;
}

Point InputScrollOffset(const InputState* s) {
    return s ? Point{s->scrollX, (float)s->scrollY} : Point{};
}

static void InputDeferScrollOffset(InputState* s, App* app, Window* win,
                                   float x, double y) {
    s->deferredScrollX = std::max(0.f, x);
    s->deferredScrollY = std::max(0., y);
    s->hasDeferredScroll = true;
    Notify(app, win);
}

void InputSetScrollOffset(InputState* s, App* app, Window* win, Point offset) {
    if (!s || !isfinite(offset.x) || !isfinite(offset.y)) return;
    InputDeferScrollOffset(s, app, win, offset.x,
                           InputIsMultiLine(s) ? offset.y : 0.);
}

double InputScrollYF64(const InputState* s) {
    return s ? s->scrollY : 0;
}

double InputContentHeightF64(const InputState* s) {
    return s ? s->contentH : 0;
}

void InputSetScrollYF64(InputState* s, App* app, Window* win, double y) {
    if (!s || !InputIsMultiLine(s) || !isfinite(y)) return;
    float x = s->hasDeferredScroll ? s->deferredScrollX : s->scrollX;
    InputDeferScrollOffset(s, app, win, x, y);
}

void InputScrollByYF64(InputState* s, App* app, Window* win, double deltaY) {
    if (!s || !InputIsMultiLine(s) || !isfinite(deltaY)) return;
    if (s->hasDeferredScroll || s->viewH <= 0 || s->contentH <= 0) {
        double current = s->hasDeferredScroll ? s->deferredScrollY : s->scrollY;
        InputSetScrollYF64(s, app, win, current + deltaY);
    } else {
        InputApplyScrollOffset(s, app, win, s->scrollX, s->scrollY + deltaY);
    }
}

float InputMeasureLineNumberLane(Ctx* cx, int digits, float font,
                                 uint16_t fontWord) {
    if (digits <= 0) return 0;
    PaintCtx* paint = cx->win ? &cx->win->paint : nullptr;
    float laidFont = Rems(cx, font / 16.f);
    float widest = 0;
    for (char digit = '0'; digit <= '9'; ++digit) {
        widest = std::max(
            widest,
            MeasureText(paint, Str(&digit, 1), laidFont, 0, false, fontWord).w);
    }
    return (widest > 0 ? widest : 7.f) * (float)digits;
}

float InputLineNumberBaseline(Ctx* cx, float font, uint16_t fontWord,
                              float lineH) {
    PaintCtx* paint = cx->win ? &cx->win->paint : nullptr;
    if (!paint || !paint->pa) return 0;
    TextLayout* text = TextLayoutNew(paint, StrL("0"), Rems(cx, font / 16.f), 0,
                                     false, fontWord, lineH, nullptr);
    if (!text) return 0;
    float baseline = TextLayoutBaseline(text);
    TextLayoutRelease(text);
    return baseline;
}

El* InputRenderLineNumber(Ctx* cx, int number, Rgba color,
                          const EditorLineNumberLayout& layout, float lineH) {
    El* label = TextEl(cx->a, StrDup(cx->a, fmt("%d", number)))
                    ->Font(layout.font)
                    ->LineHeight(InputLineMult(cx, lineH, layout.font))
                    ->Fg(color);
    if (layout.fontWord & kFontMono) label->Mono();
    if (uint8_t family = FontFamilyOf(layout.fontWord)) {
        label->FontFamilyId(family);
    }
    if (layout.baselineOffset != 0) {
        label->PaintOffset(0, layout.baselineOffset);
    }
    return label;
}

// Before wrapping is prepared, logical lines give the initial height.
// Once the editor column has its width, use its cached visual row count.
static bool UpdateAutoGrowRows(InputState* s) {
    if (!InputIsMultiLine(s) || s->mode.kind != LayoutModeKind::AutoGrow) {
        return false;
    }
    const InputWrapMap& wrap = s->wrap;
    int rows = s->softWrap && wrap.valid && wrap.width > 0 &&
                       wrap.docVersion == s->docVersion
                   ? wrap.totalRows
                   : InputLinesLen(s);
    int before = s->mode.rows;
    LayoutModeSetRows(&s->mode, rows);
    return s->mode.rows != before;
}

// Rust's TextWrapper rewraps on every edit. This port wraps in prepaint, so
// without catching up here an edited auto-grow field would size itself to its
// logical lines for a frame and then jump back to its wrapped rows. The
// content height follows too, so revealing the caret as the field grows is not
// clamped to last frame's height.
void InputAutoGrowCatchUp(InputState* s, PaintCtx* ctx) {
    if (!s || !s->softWrap || s->mode.kind != LayoutModeKind::AutoGrow) {
        return;
    }
    const InputWrapMap& wrap = s->wrap;
    if (!wrap.valid || wrap.width <= 0 ||
        (wrap.docVersion == s->docVersion && len(wrap.dirtyLines) == 0 &&
         wrap.fontSpansDecorationRevision == InputDecorationsRevision(s) &&
         wrap.fontSpansMasked == s->masked && !wrap.fontSpansEstimated)) {
        return;
    }
    WrapMapOf(s, ctx);
    UpdateAutoGrowRows(s);
    if (s->lastLineH > 0) {
        s->contentH = DisplayRowDocY(s, InputLinesLen(s), s->lastLineH);
    }
}

static float InputAutoGrowFontSize(const Ctx* cx, float font) {
    return font * (Rems(cx, 1.f) / 16.f);
}

void InputAutoGrowPrepare(Ctx* cx, InputState* s,
                          const InputEditorStyle& style) {
    if (!s || !cx->win || !s->softWrap ||
        s->mode.kind != LayoutModeKind::AutoGrow) {
        return;
    }
    const InputWrapMap& wrap = s->wrap;
    if (!wrap.valid || wrap.width <= 0) {
        return;
    }
    float font =
        InputAutoGrowFontSize(cx, style.fontSize > 0 ? style.fontSize : 12.f);
    uint16_t word = InputFontWordCascaded(style, s->cascadeFontWord);
    PaintCtx* paint = &cx->win->paint;
    if (wrap.fontSize == font && wrap.fontWord == word) {
        InputAutoGrowCatchUp(s, paint);
        return;
    }
    // The width is already known. Update the row budget before the themed
    // field chooses its height and let prepaint handle any later resize.
    InputUpdateWrapMap(s, paint, wrap.width, font, word);
    UpdateAutoGrowRows(s);
    s->contentH = DisplayRowDocY(s, InputLinesLen(s), InputLineH(cx));
}

static void PerformEditorAction(Ctx* cx, const void* event,
                                InputAction action) {
    InputState* input = cx->win ? cx->win->input : nullptr;
    if (!input || !input->focused ||
        !InputPerform(input, cx->app, cx->win, action, false)) {
        const_cast<ActionEvent*>(static_cast<const ActionEvent*>(event))
            ->propagate = true;
    }
}

static void DispatchEditorShowHover(void*, Ctx* cx, const void* event) {
    PerformEditorAction(cx, event, InputAction::ShowHover);
}

static void DispatchEditorShowSignatureHelp(void*, Ctx* cx, const void* event) {
    PerformEditorAction(cx, event, InputAction::ShowSignatureHelp);
}

static void DispatchEditorSignatureHelpPrevious(void*, Ctx* cx,
                                                const void* event) {
    PerformEditorAction(cx, event, InputAction::SignatureHelpPrevious);
}

static void DispatchEditorSignatureHelpNext(void*, Ctx* cx, const void* event) {
    PerformEditorAction(cx, event, InputAction::SignatureHelpNext);
}

template <InputAction action>
static void DispatchEditorCommand(void*, Ctx* cx, const void* event) {
    PerformEditorAction(cx, event, action);
}

template <InputAction action>
static void BindEditorCommand(Ctx* cx, El* column, uint32_t id) {
    Listener listener;
    listener.view = cx->self;
    listener.SetFn(&DispatchEditorCommand<action>);
    column->OnAction(id, listener);
}

// state.rs on_modifiers_changed: a stationary pointer can arm the same
// definition link as a mouse move. The focused input is resolved at dispatch.
static void DispatchInputModifiersChanged(void*, Ctx* cx, const void* event) {
    Window* win = cx->win;
    InputState* input = win->input;
    if (!input || input->disabled || !InputIsMultiLine(input)) {
        return;
    }
    AppInvalidate(win);
    Modifiers mods = static_cast<const ModifiersChangedEvent*>(event)
                         ->modifiers;
    Point at = {win->mouseX, win->mouseY};
    if (input->kind == InputKind::Editor && input->definitionProvider &&
        !input->selecting && !win->activeDrag.IsValid() &&
        win->pointerInWindow && mods.Secondary() && !mods.alt &&
        input->inputBounds.Contains(at)) {
        InputHoverDefinition(
            input, InputIndexForPosition(input, &win->paint, at.x, at.y));
    }
}

static void RefreshSignatureHelp(InputState* s, App* app, Window* win);
// The x of the byte `local` of a line laid out as one row.
static float MeasuredLineX(PaintCtx* ctx, const InputState* s, Str line,
                           int lineStart, int local);

// Two rows of slack at each end, so a scroll of a few pixels does not uncover
// an empty band before the next frame fills it.
static const int kEditorRowSlack = 2;

// calculate_visible_range: the buffer lines the viewport shows at the current
// scroll, with the slack the rows below are built with.
static Selection EditorLinesOnScreen(const InputState* s, int lines,
                                     float viewH, float lineH) {
    InputDisplayMapRef map = InputDisplayMap(s);
    int last = InputDisplayRowCount(map) - 1;
    auto lineAt = [&](double y) {
        double row = EditorYWithoutCompletion(s, y, lineH) / lineH;
        return InputDisplayRowBufferLine(
            map, (int)std::max(0., std::min(row, (double)last)));
    };
    // No slack above: new rows there would move the text on screen.
    int end = lineAt(s->scrollY + viewH) + 1 + kEditorRowSlack;
    return {lineAt(s->scrollY), std::min(lines, end)};
}

// An empty text area reads from one edge, and so stands its caret. Each line of
// the placeholder has the width to itself.
static void EmptyTextareaLeft(PaintCtx* ctx, El* column, void*) {
    InputState* s = column->input;
    s->emptyCaretX = 0;
    if (El* cue = column->first) {
        ElShortenLines(ctx, cue, s->placeholder, column->w);
    }
}

static void EmptyTextareaRight(PaintCtx* ctx, El* column, void*) {
    InputState* s = column->input;
    s->emptyCaretX = column->w;
    Str rest = s->placeholder;
    for (El* row = column->first; row; row = row->next) {
        El* cue = row->first;
        int newline = StrFind(rest, StrL("\n"));
        Str line = newline < 0 ? rest : Str(rest.s, newline);
        if (cue && len(line) > 0) {
            ElShortenLines(ctx, cue, line, column->w);
            cue->x = column->x + std::max(0.f, column->w - cue->w);
        }
        if (newline < 0) return;
        rest = Str(rest.s + newline + 1, len(rest) - newline - 1);
    }
}

// The multi-line editor. Rust lays every visible row out through the display
// map; without one, each logical line is its own run and the selection is
// clipped to it — which is the same picture as long as nothing soft-wraps.
El* Textarea::New(Ctx* cx, InputState* state, const InputEditorStyle& projected,
                  bool lineNumbers) {
    Arena* a = cx->a;
    if (!state) {
        return TextEl(a, Str{});
    }
    if (state->kind == InputKind::Editor && !LayoutInScratchPass()) {
        InputBindDecorationOwner(state, cx);
        UpdateInlays(state, cx->win);
        RefreshSignatureHelp(state, cx->app, cx->win);
        InputRefreshRename(state, cx->win);
        InputSyncBracketMatches(state, cx->app, cx->win);
        InputSyncDocumentHighlights(state, cx->win);
    }
    InputRenderBasics basics = InputRenderBegin(cx, state, projected, true);
    const InputEditorStyle& style = basics.style;
    float font = basics.font;
    float lineH = basics.lineH;
    float lineMult = basics.lineMult;
    Str text = basics.text;
    bool caret = basics.caret;
    int cursor = InputCursor(state);
    bool showSel = basics.showSel;
    Selection sel = showSel ? state->selectedRange : Selection{};

    El* col = Div(a)->FlexCol()->W(kFill)->BindInput(state);
    if (!state->disabled) {
        Listener modifiersChanged;
        modifiersChanged.view = cx->self;
        modifiersChanged.SetFn(&DispatchInputModifiersChanged);
        col->OnModifiersChanged(modifiersChanged);
    }
    if (state->kind == InputKind::Editor) {
        Listener showHover;
        showHover.view = cx->self;
        showHover.SetFn(&DispatchEditorShowHover);
        col->OnAction(input::ShowHover(), showHover);
        Listener showSignatureHelp;
        showSignatureHelp.view = cx->self;
        showSignatureHelp.SetFn(&DispatchEditorShowSignatureHelp);
        col->OnAction(input::ShowSignatureHelp(), showSignatureHelp);
        Listener previousSignature;
        previousSignature.view = cx->self;
        previousSignature.SetFn(&DispatchEditorSignatureHelpPrevious);
        col->OnAction(input::SignatureHelpPrevious(), previousSignature);
        Listener nextSignature;
        nextSignature.view = cx->self;
        nextSignature.SetFn(&DispatchEditorSignatureHelpNext);
        col->OnAction(input::SignatureHelpNext(), nextSignature);
        BindEditorCommand<InputAction::Rename>(cx, col, input::Rename());
        BindEditorCommand<InputAction::ToggleComments>(cx, col,
                                                       input::ToggleComments());
        BindEditorCommand<InputAction::MoveLineUp>(cx, col,
                                                   input::MoveLineUp());
        BindEditorCommand<InputAction::MoveLineDown>(cx, col,
                                                     input::MoveLineDown());
        BindEditorCommand<InputAction::CopyLineUp>(cx, col,
                                                   input::CopyLineUp());
        BindEditorCommand<InputAction::CopyLineDown>(cx, col,
                                                     input::CopyLineDown());
        BindEditorCommand<InputAction::DeleteLine>(cx, col,
                                                   input::DeleteLine());
        BindEditorCommand<InputAction::SelectNextOccurrence>(
            cx, col, input::SelectNextOccurrence());
        BindEditorCommand<InputAction::SelectAllOccurrences>(
            cx, col, input::SelectAllOccurrences());
    }
    BindSpellingActions(cx, col, state);
    col->BoundsOut(&state->contentBox);
    ApplyEditorAccessibility(col, state, style.mask || state->masked, text, a);
    // The debounce in front of an inline suggestion is driven by frames.
    if (!InputIsEditable(state)) {
        InputHideContextMenu(state);
        if (state->disabled &&
            (len(state->hoverText) > 0 || !state->hoverAsked)) {
            InputDismissHover(state);
        }
        InputClearInlineCompletion(state);
    } else if (InputUpdateInlineCompletion(state,
                                           InputIsContextMenuOpen(state))) {
        WindowRequestAnimationFrame(cx->win);
    }
    bool showPreview = state->focused && InputHasInlineCompletion(state);
    bool layoutSpacers = state->spacers && (state->spacers->provider.query ||
                                            state->spacers->total > 0);
    // Code editors lay out the first row and gutter even without text.
    if (state->mode.kind != LayoutModeKind::CodeEditor && len(text) == 0 &&
        !layoutSpacers && !showPreview) {
        state->inlineCompletion.layoutRows = 0;
        if (UpdateAutoGrowRows(state) && cx->win && !LayoutInScratchPass()) {
            AppInvalidate(cx->win);
        }
        state->scrollY = 0;
        state->layoutOriginY = 0;
        state->gutterLaneW = 0;
        state->gutterGap = 0;
        state->contentH = lineH;
        col->customPaint = [](PaintCtx*, El* element, void*) {
            element->input->textOriginOffset = 0;
        };
        if (InputHasLineDecorationProviders(state)) {
            auto* underlay = ArenaNew<EditorUnderlay>(a);
            if (underlay) {
                underlay->state = state;
                underlay->cx = *cx;
                TrackEditorLineBands(underlay, a, {0, 1});
                if (underlay->lineBands) {
                    underlay->lineBands[0] = col;
                    col->customPaint = &PaintEditorUnderlay;
                    col->customUser = underlay;
                }
            }
        }
        if (caret) {
            col->Caret(0, style.caret);
        }
        auto cueText = [&](Str line) {
            El* ph = TextEl(a, line)->Font(font)->LineHeight(lineMult)->Fg(
                style.mutedForeground);
            InputFace(ph, style);
            return ph;
        };
        // The first letter with a direction decides for the whole placeholder.
        Str cue = state->placeholder;
        bool right = false;
        for (int at = 0; at < len(cue);) {
            Str rest(cue.s + at, len(cue) - at);
            int newline = StrFind(rest, StrL("\n"));
            if (newline >= 0) rest.len = newline;
            ParagraphBidi direction = FirstStrongBidi(rest);
            if (direction != ParagraphBidi::Neutral) {
                right = direction == ParagraphBidi::Right;
                break;
            }
            at += len(rest) + 1;
        }
        if (right) {
            for (int at = 0; at <= len(cue);) {
                Str line(cue.s + at, len(cue) - at);
                int newline = StrFind(line, StrL("\n"));
                if (newline >= 0) line.len = newline;
                col->Child(Div(a)->FlexRow()->W(kFill)->JustifyEnd()->Child(
                    cueText(len(line) > 0 ? line : StrL(" "))->Shrink0()));
                at += len(line) + 1;
            }
        } else {
            col->Child(cueText(cue));
        }
        col->prePaint = right ? &EmptyTextareaRight : &EmptyTextareaLeft;
        return col;
    }
    // Code reads left to right in any layout.
    state->emptyCaretX = 0;

    int rows = InputLinesLen(state);
    if (len(text) == 0) text = StrL("");
    int digits = lineNumbers ? InputLineNumberLen(rows) : 0;
    uint16_t bodyWord = InputFontWordCascaded(style, state->cascadeFontWord);
    const EditorLineNumberRenderer& renderer = style.lineNumbers;
    EditorLineNumberLayout numberLayout;
    if (renderer.measure) {
        numberLayout =
            renderer.measure(cx, renderer.user, digits, font, bodyWord, lineH);
    } else {
        numberLayout.font = font;
        numberLayout.fontWord = bodyWord;
        numberLayout
            .width = InputMeasureLineNumberLane(cx, digits, font, bodyWord);
        numberLayout.gap = kLineNumberRightMargin;
    }
    float numW = numberLayout.width;
    // The fold gutter. Rust widens the line-number column by the hitbox and
    // lays the icons into the space it made; the column here is a flex row,
    // so the icons get a cell of their own that is the same width.
    bool folding = LayoutModeIsFolding(state->mode);
    float foldW = folding ? kFoldIconHitbox : 0.f;
    float numberGap =
        (lineNumbers || state->mode.kind == LayoutModeKind::CodeEditor)
            ? numberLayout.gap
            : 0.f;
    // An empty decoration collection still reserves its lane.
    float gutterStrip = InputGutterStripWidth(state);
    float iconSize =
        lineNumbers && InputHasLineDecorationIcons(state) ? lineH * 0.6f : 0.f;
    float iconGap = iconSize > 0 ? lineH * 0.2f : 0.f;
    float iconsW = iconSize + iconGap;
    const float laneWidths[] = {foldW, numW, iconsW, gutterStrip};
    state->gutterLaneW = gutterStrip + numW + foldW + iconsW;
    state->gutterGap = numberGap;
    bool rightGutter = state->gutterSide == Side::Right;
    GutterColumn order[kGutterColumnCount];
    float laneX[kGutterColumnCount];
    int laneIndex[kGutterColumnCount];
    float laneOffset = 0;
    for (int i = 0; i < kGutterColumnCount; i++) {
        GutterColumn lane =
            state->gutterOrder[rightGutter ? i : kGutterColumnCount - 1 - i];
        order[i] = lane;
        laneIndex[(int)lane] = i;
        laneX[(int)lane] = laneOffset;
        laneOffset += laneWidths[(int)lane];
    }
    float gutterWidth = state->gutterLaneW + numberGap;
    float textOriginOffset =
        std::max(rightGutter ? 0.f : gutterWidth, state->scrollbarClearance);
    float textReservation =
        rightGutter ? textOriginOffset + gutterWidth : textOriginOffset;
    // Build visual rows once, when layout has supplied this frame's width.
    if (state->softWrap && !state->wrap.buildingRows) {
        auto* underlay = ArenaNew<EditorUnderlay>(a);
        underlay->state = state;
        underlay->cx = *cx;
        underlay->projected = projected;
        underlay->lineNumbers = lineNumbers;
        col->customUser = underlay;
        col->prePaint = &LayoutEditorColumn;
        if (style.measureAutoGrow) {
            underlay->textReservation = textReservation;
            auto* measure = ArenaNew<AutoGrowTextareaMeasure>(a);
            measure->column = underlay;
            measure->font = font;
            measure->wrapFont = InputAutoGrowFontSize(cx, font);
            measure->lineHeight = lineH;
            measure->fontWord = bodyWord;
            El* leaf = Div(a)->W(kFill);
            leaf->customUser = measure;
            leaf->lifecycle = ArenaNew<ElLifecycle>(a);
            leaf->lifecycle->layoutMeasureSize = &MeasureAutoGrowTextarea;
            const uint64_t versions[] = {(uintptr_t)state, state->docVersion,
                                         InputDecorationsRevision(state)};
            const float size[] = {measure->font, measure->wrapFont, lineH,
                                  textReservation,
                                  cx->win ? cx->win->paint.dpi : 0.f};
            const int options[] = {bodyWord,
                                   state->mode.minRows,
                                   state->mode.maxRows,
                                   state->mode.tabSize,
                                   state->wrappingIndent,
                                   state->masked};
            uint64_t key = Fnv1a64(kFnv1aBasis64, versions, sizeof(versions));
            key = Fnv1a64(key, size, sizeof(size));
            leaf->lifecycle
                ->layoutMeasureKey = Fnv1a64(key, options, sizeof(options));
            return col->Child(leaf);
        }
        double height = state->contentH > 0
                            ? state->contentH
                            : (double)InputLinesLen(state) * lineH;
        // The placeholder frame scrolls too. An offset past the end would
        // slide this spacer out of the box for the frame before the rows
        // exist.
        float vh = InputViewportHeight(cx, state);
        float dpi = cx->win ? cx->win->paint.dpi : 0.f;
        state->scrollY = InputClampVerticalScrollOffsetF64(
            state->scrollY, InputFitContentHeightF64(height, vh, dpi), vh);
        return col->Child(Div(a)->H((float)height));
    }

    state->inlineCompletion.layoutRows = 0;
    state->inlineCompletion.layoutLine = -1;
    // The scrolled height, which is what scroll_to clamps against: one line
    // height per display row.
    state->contentH = (double)rows * lineH;
    if (LayoutModeIsFolding(state->mode)) {
        FoldMapRebuild(&state->folds, rows);
        state->contentH = (double)FoldMapDisplayRowCount(&state->folds) * lineH;
    }
    // soft_wrap: current column bounds less the gutter and RIGHT_MARGIN.
    // Wrapped visual rows enter here at prepaint, after layout supplies bounds.
    bool wrap = false;
    {
        float colW = state->contentBox.w;
        float textW = 0;
        if (colW > 0) {
            textW = colW - textReservation - kEditorRightMargin;
            if (textW < 1) {
                textW = 1;
            }
        }
        // The chips are measured whether or not the text wraps: the hit
        // test and the caret walk them as fragments of their own width.
        MeasureTokenWidths(cx, state, style, font, lineH, textW);
        if (state->softWrap) {
            // Rows break where paint will run out of room: measured with the
            // word paint uses, which includes a Mono() set on an ancestor.
            // Paint draws at the rem-scaled font, so wrap measures in that
            // size too. A rem change is then a font change.
            float wrapFont = InputAutoGrowFontSize(cx, font);
            InputWrapForFrame(state, cx->win, textW, wrapFont, bodyWord, lineH,
                              InputViewportHeight(cx, state));
            state->wrap.measuredWidth = colW;
            wrap = WrapMapOf(state, cx->win ? &cx->win->paint : nullptr) !=
                   nullptr;
            if (wrap) {
                state->contentH = DisplayRowDocY(state, rows, lineH);
            }
        } else {
            MeasureInlayWidths(state, cx->win ? &cx->win->paint : nullptr, font,
                               bodyWord);
        }
    }
    if (UpdateAutoGrowRows(state) && cx->win && !LayoutInScratchPass()) {
        AppInvalidate(cx->win);
    }
    // The chevrons are only on screen while the gutter is hovered, on the
    // caret's own row, or over a fold that is closed — a column of them on
    // every candidate line would read as noise. This is last frame's boxes,
    // which is one frame stale and is what Rust's hitbox is too.
    bool gutterHover = folding && GutterHovered(state, cx->win);
    VecClear(state->foldIcons);
    VecClear(state->foldPlaceholders);
    state->lastFoldBackgroundSet = false;
    if (folding) {
        VecReserve(state->foldIcons, len(state->folds.candidates));
        if (state->foldPlaceholder.render) {
            int slots = len(state->folds.candidates);
            VecReserve(state->foldPlaceholders, slots > 0 ? slots : 1);
        }
    }
    // The row the caret is on, which is the one the active-line wash covers
    // and the one the fold gutter keeps a chevron showing on. A caret inside
    // a closed fold reads as the fold's own line: display_map maps a folded
    // buffer position to column 0 of the nearest visible display row, so the
    // caret sits at the head of the line the fold collapsed into rather than
    // vanishing with the text it is in.
    int caretRow = -1;
    if (style.activeLine.a != 0 || folding || lineNumbers) {
        caretRow = InputOffsetToPoint(state, cursor).row;
        caretRow = FoldMapNearestVisibleLine(&state->folds, caretRow);
    }
    // prepaint's active_row: the caret row as the highlights see it — the
    // active line number, the wash and the caret's fold chevron. An editor
    // that opted in shows none without focus in it or a popup it owns. The
    // caret itself still follows caretRow.
    int activeRow = caretRow;
    if (LayoutModeIsActiveLineOnlyWhenFocused(state->mode) &&
        !state->HasSelectionFocus(cx->win)) {
        activeRow = -1;
    }
    bool caretFolded =
        folding && caret &&
        FoldMapLineHidden(&state->folds, InputOffsetToPoint(state, cursor).row);
    // Only the rows the box can show are built. Rust lays out the display
    // rows in the visible range and nothing else; without that, a document of
    // ten thousand lines is ten thousand elements a frame, which is more than
    // the frame arena holds and more than any of it is worth. The rows that
    // are skipped are stood in for by a spacer at each end, the way the list
    // and the table do it, so the scrolled height and the scrollbar are the
    // ones the whole document has.
    //
    // Without soft wrap every row is `lineH` and the range is
    // arithmetic. With it a row is as tall as its own text, so the range
    // comes off last frame's boxes — one frame stale, which is what the fold
    // gutter's hitbox already is — and a row with no box yet is estimated at
    // one line, which the next frame corrects.
    //
    if (layoutSpacers) {
        PrepareEditorSpacers(cx, state, rows);
        state->contentH = (double)InputDisplayBlockStart(state, rows) * lineH;
    }

    // viewH is the clip box, not the content column. BindInput can record
    // the inner column's laid-out height (the whole document) or nothing
    // yet on the first frame of a file; either would build every line.
    // Cap at the window so a mistaken content height still virtualizes.
    float vh = InputViewportHeight(cx, state);
    InlineCompletion& preview = state->inlineCompletion;
    if (showPreview) {
        int line = InputOffsetToPoint(state, cursor).row;
        double top = DisplayRowDocY(state, line, lineH) +
                     (double)SpacerRowsAboveLine(state, line) * lineH;
        int textRows = InputWrapRows(state, line, nullptr, nullptr);
        double bottom = top + (double)textRows * lineH;
        if ((!folding || !FoldMapLineHidden(&state->folds, line)) &&
            bottom > state->scrollY && top < state->scrollY + vh) {
            preview.layoutLine = line;
            preview.layoutBoundary = (int)round(bottom / lineH);
            preview.layoutRows = RopeLinesLen(preview.text) - 1;
        }
    }
    float ghostHeight = preview.layoutRows * lineH;
    // calculate_visible_range clamps before it picks rows, in every mode.
    // The room a code editor keeps below its last line is part of that
    // range. A target past the end used to paint an empty frame.
    float emptyBottom =
        InputEmptyBottomHeight(state->mode.kind == LayoutModeKind::CodeEditor,
                               state->scrollBeyondLastLine, vh, lineH);
    float dpi = cx->win ? cx->win->paint.dpi : 0.f;
    emptyBottom = std::max(0.f, emptyBottom - ghostHeight);
    state->contentH += ghostHeight + emptyBottom;
    // resolve_vertical_scroll: clamp, and keep a caret that was on screen
    // there when the line height or the viewport changed. Later wrap passes
    // call this again, so the owned reveal is tracked here rather than by
    // updating caret geometry before the frame ends.
    bool caretWasVisible = false;
    if (state->caretGeomValid) {
        double top = state->caretGeomY - state->scrollY;
        float left = state->caretGeomX - state->scrollX;
        caretWasVisible =
            top >= 0 && top + state->caretGeomH <= state->caretGeomViewH &&
            left >= 0 && left + state->caretGeomW <= state->caretGeomViewW;
    }
    bool lineHeightChanged =
        state->caretGeomValid && lineH != state->caretGeomLineH;
    bool revealOwned = false;
    double ownedScrollY = state->scrollY;
    auto resolveVerticalScroll = [&]() {
        double scrollHeight =
            InputFitContentHeightF64(state->contentH, vh, dpi);
        double requested =
            state->hasDeferredScroll ? state->deferredScrollY : state->scrollY;
        state->scrollY =
            InputClampVerticalScrollOffsetF64(requested, scrollHeight, vh);
        if (state->hasDeferredScroll || !state->focused ||
            state->autoScroll.IsActive() || vh <= 0 ||
            InputRangeIsWholeText(state) || !state->caretGeomValid) {
            return;
        }
        bool resized =
            lineHeightChanged ||
            (state->viewW > 0 && state->viewW != state->caretGeomViewW) ||
            vh != state->caretGeomViewH;
        if (!resized) {
            return;
        }
        bool same = state->scrollY == ownedScrollY &&
                    state->scrollX == state->caretGeomScrollX;
        if (revealOwned ? !same : !caretWasVisible) {
            return;
        }
        double y = InputOffsetDisplayY(state, cursor, lineH);
        float edge = InputLayoutCursorEdge(state, lineH, vh);
        float wasX = state->scrollX;
        state->scrollY = InputRevealRowF64(state->scrollY, y, lineH, vh, edge);
        state->scrollY = InputClampVerticalScrollOffsetF64(
            state->scrollY, InputFitContentHeightF64(state->contentH, vh, dpi),
            vh);
        state->scrollX = wasX;
        revealOwned = true;
        ownedScrollY = state->scrollY;
    };
    resolveVerticalScroll();
    // A scroll can land on lines still waiting to be wrapped: wrap them before
    // they are drawn. Their new rows can bring more lines into view, or push
    // the caret out of it, so look again, a few times at most: each pass wraps
    // every waiting line on screen.
    if (wrap && InputHasStaleWrapLines(state) && lineH > 0) {
        for (int pass = 0; pass < 4; pass++) {
            Selection lines = EditorLinesOnScreen(state, rows, vh, lineH);
            bool any = false;
            for (int line = lines.start; line < lines.end; line++) {
                if (FoldMapLineHidden(&state->folds, line) ||
                    !InputHasStaleWrapLinesIn(state, {line, line + 1})) {
                    continue;
                }
                InputWrapStaleLines(state, cx->win ? &cx->win->paint : nullptr,
                                    {line, line + 1});
                any = true;
            }
            if (!any) {
                break;
            }
            if (layoutSpacers) {
                PrepareEditorSpacers(cx, state, rows);
            }
            state->contentH =
                (double)InputDisplayBlockStart(state, rows) * lineH +
                ghostHeight + emptyBottom;
            resolveVerticalScroll();
        }
    }
    int firstRow = 0;
    int endRow = rows;
    double padTop = 0;
    double padBottom = 0;
    if (rows > 1) {
        const int kSlack = kEditorRowSlack;
        double top = EditorYWithoutCompletion(state, state->scrollY, lineH);
        double bottom =
            EditorYWithoutCompletion(state, state->scrollY + vh, lineH);
        bool folded = len(state->folds.folded) != 0;
        if (SpacerRowsTotal(state) > 0) {
            InputDisplayMapRef display = InputDisplayMap(state);
            int last = InputDisplayBlockStart(state, rows) - 1;
            int firstDisplay = (int)std::min(top / lineH, (double)last);
            int lastDisplay = (int)std::min(bottom / lineH, (double)last);
            firstRow = std::max(
                0, InputDisplayRowBufferLine(display, firstDisplay) - kSlack);
            endRow =
                std::min(rows, InputDisplayRowBufferLine(display, lastDisplay) +
                                   1 + kSlack);
            padTop = DisplayRowDocY(state, firstRow, lineH);
            padBottom = DisplayRowDocY(state, rows, lineH) -
                        DisplayRowDocY(state, endRow, lineH);
        } else if (!wrap && !folded) {
            int first = (int)std::min(top / lineH, (double)rows) - kSlack;
            int end = (int)std::min(bottom / lineH + 1 + kSlack, (double)rows);
            firstRow = first < 0 ? 0 : (first > rows ? rows : first);
            endRow = end < firstRow ? firstRow : (end > rows ? rows : end);
            padTop = DisplayRowDocY(state, firstRow, lineH);
            padBottom = DisplayRowDocY(state, rows, lineH) -
                        DisplayRowDocY(state, endRow, lineH);
        } else {
            // Heights only: a box's window y is last-painted and goes stale
            // the moment that row leaves the viewport. Subtracting it from
            // contentBox.y (which embeds this frame's scrollY) made firstRow
            // stick at the old band, so the viewport was empty (white) until
            // a click's scroll_to jumped back there.
            if (len(state->folds.folded) == 0) {
                const InputWrapTree& tree = state->wrap.tree;
                firstRow = tree.LineAtRow(
                    (int)std::min(top / lineH, (double)state->wrap.totalRows));
                endRow = tree.LineAtRow((int)std::min(
                             bottom / lineH, (double)state->wrap.totalRows)) +
                         1;
            } else {
                double at = 0;
                int first = -1;
                int end = rows;
                for (int i = 0; i < rows; i++) {
                    double h = DisplayLineH(state, i, lineH);
                    if (first < 0 && at + h > top) {
                        first = i;
                    }
                    if (at > bottom) {
                        end = i;
                        break;
                    }
                    at += h;
                }
                firstRow = first < 0 ? 0 : first;
                endRow = end < firstRow ? firstRow : end;
            }
            firstRow = firstRow > kSlack ? firstRow - kSlack : 0;
            endRow = std::min(rows, endRow + kSlack);
            padTop = DisplayRowDocY(state, firstRow, lineH);
            padBottom = DisplayRowDocY(state, rows, lineH) -
                        DisplayRowDocY(state, endRow, lineH);
            if (padBottom < 0) {
                padBottom = 0;
            }
        }
        // A wrap walk over empty boxes, or a viewH that is still the full
        // document, can ask for every row. Cap at a viewport band.
        int maxRows = (int)(vh / lineH) + 1 + 2 * kSlack;
        if (maxRows < 8) {
            maxRows = 8;
        }
        if (endRow - firstRow > maxRows && !folded) {
            endRow = firstRow + maxRows;
            if (endRow > rows) {
                endRow = rows;
            }
            padBottom = DisplayRowDocY(state, rows, lineH) -
                        DisplayRowDocY(state, endRow, lineH);
            if (padBottom < 0) {
                padBottom = 0;
            }
        }
    }
    // The unoccupied part of empty_bottom_height follows document rows.
    padBottom += emptyBottom;
    // Keep large document coordinates out of the float layout tree. The
    // viewport scrolls within the overscanned band by the remaining offset.
    state->layoutOriginY = padTop >= 65536. ? padTop : 0.;
    padTop -= state->layoutOriginY;
    if (padTop > 0) {
        col->Child(Div(a)->W(kFill)->Shrink0()->H((float)padTop));
    }

    // Which diagnostic the pointer is over, for the popover the component
    // draws. Rust works it out in the element's own mouse handling; the
    // pointer is the window's here, and this is the one place that has the
    // boxes to answer against.
    // What the document names in colour, asked for again when it changed.
    InputLspUpdate(state);
    if ((len(state->diagnostics) > 0 || state->hoverProvider ||
         state->definitionProvider) &&
        cx->win) {
        float mx = cx->win->mouseX;
        float my = cx->win->mouseY;
        bool inside = state->inputBounds.Contains({mx, my});
        Bounds popup = state->popoverBounds;
        bool overPopover = popup.Contains({mx, my});
        Bounds trigger = state->popoverTriggerBounds;
        if (!overPopover && state->hoverText.s && popup.w > 0 && popup.h > 0 &&
            trigger.w > 0 && trigger.h > 0) {
            float x = fminf(popup.x, trigger.x);
            float y = fminf(popup.y, trigger.y);
            Bounds region = {x, y, fmaxf(popup.Right(), trigger.Right()) - x,
                             fmaxf(popup.Bottom(), trigger.Bottom()) - y};
            overPopover = region.Contains({mx, my});
        }
        Point previousMouse = state->hoverMousePosition;
        if (mx != previousMouse.x || my != previousMouse.y) {
            state->hoverWaitForMouse = false;
            state->hoverMousePosition = {mx, my};
        }
        bool updateMousePopover =
            !state->hoverWaitForMouse && !WindowLastInputWasKeyboard(cx->win);
        if (updateMousePopover && !overPopover) {
            state->hoverDiagnostic = -1;
        }
        int at =
            inside ? InputIndexForPosition(state, &cx->win->paint, mx, my) : -1;
        // handle_mouse_move: with the shortcut modifier down the pointer is
        // asking what a symbol is defined as; without it, it is asking what
        // the symbol *is*, which is the hover popover below. The two are
        // exclusive, and a pointer outside the field clears both.
        // Alt is the multi-cursor modifier, so alt+secondary asks nothing.
        // The focused editor also hears keyboard modifier changes without a
        // new pointer event. Other inputs still use the last mouse packet.
        Modifiers hoverMods =
            state->kind == InputKind::Editor && cx->win->input == state
                ? cx->win->modifiers
                : cx->win->mouseModifiers;
        if (state->kind == InputKind::Editor) {
            hoverMods = WindowPointerModifiers(cx->win, hoverMods);
        }
        bool secondary = inside && cx->win->pointerInWindow &&
                         !state->disabled && !state->selecting &&
                         !cx->win->activeDrag.IsValid() &&
                         hoverMods.Secondary() && !hoverMods.alt;
        if (secondary && state->definitionProvider) {
            InputHoverDefinition(state, at);
        } else {
            InputClearHoverDefinition(state);
        }
        if (updateMousePopover && inside) {
            for (int d = 0; d < len(state->diagnostics); d++) {
                const Diagnostic& dg = state->diagnostics[d];
                if (at >= dg.range.start && at < dg.range.end) {
                    state->hoverDiagnostic = d;
                    state->hoverDiagnosticX = mx;
                    state->hoverDiagnosticY = my;
                    break;
                }
            }
        }
        // What the pointer is resting on, for the hover popover —
        // handle_hover_popover. The provider is asked once per word: while
        // the pointer stays inside the word it was asked about, what it said
        // stands. A diagnostic under the pointer wins, and so does a drag.
        if (!updateMousePopover || overPopover) {
            // A stationary pointer leaves a keyboard popover alone. The mouse
            // popover stays live over the union of trigger and popover.
        } else if (!state->hoverProvider || state->disabled || !inside ||
                   state->selecting || state->hoverDiagnostic >= 0 ||
                   secondary ||
                   (state->kind == InputKind::Editor && hoverMods.alt)) {
            state->hoverText = Str{};
            state->hoverRange = Selection{};
            state->hoverAsked = true;
        } else if (at < state->hoverRange.start ||
                   at >= state->hoverRange.end || state->hoverRange.IsEmpty()) {
            Str doc = InputValue(state);
            int a0 = at, b0 = at;
            if (!TextIdentifierWordRangeAt(doc, at, &a0, &b0)) {
                a0 = b0 = at;
            }
            Selection word = {a0, b0};
            // `should_delay = hover_popover.is_none()`: with nothing showing,
            // the pointer has to rest on the word for 150 ms before the
            // provider is asked; with a popover already up, moving from word
            // to word answers at once. A frame is the clock, so a wait asks
            // for the next one.
            bool showing = len(state->hoverText) > 0;
            bool pending = !state->hoverAsked &&
                           state->hoverPending.start == word.start &&
                           state->hoverPending.end == word.end;
            if (!showing && !pending) {
                state->hoverPending = word;
                state->hoverAsked = false;
                state->hoverDueAt = TimeNow() + 0.150;
                state->hoverText = Str{};
                state->hoverRange = Selection{};
                WindowRequestAnimationFrame(cx->win);
            } else if (!showing && TimeNow() < state->hoverDueAt) {
                WindowRequestAnimationFrame(cx->win);
            } else {
                state->hoverAsked = true;
                state->hoverRange = word;
                state->hoverText =
                    a0 < b0 ? state->hoverProvider(state->hoverData, doc, at)
                            : Str{};
                state->hoverX = mx;
                state->hoverY = my;
            }
        }
    }

    // The document's runs, sliced per row below, and the search matches
    // beside them.
    int spanAt = 0;
    int matchAt = 0;
    // Each row's start and end are lookups in the line index rather than
    // scans of the document — RopeSliceLine, three scans per row, was 13% of
    // a scroll frame in the editor example.
    const Vec<int>& lineStarts = InputLineStarts(state);
    // The style runs the rows slice out of. With a highlighter installed the
    // element asks it for the visible byte range only — element.rs groups
    // the visible lines and calls styles() per group — and lays the
    // decoration collection the caller projected (style.spans: semantic
    // tokens, document colours, caller runs) over what it answered. Without
    // one, style.spans is the whole collection, as it always was. Range
    // queries are what free the highlighter from any whole-document span
    // cap: a document of any size styles the band on screen.
    Vec<Selection> misspellings;
    if (state->mode.kind != LayoutModeKind::CodeEditor && !style.mask)
        InputMisspellingsShown(state, cx->app, &misspellings);
    const TextSpan* docSpans = style.spans;
    int nDocSpans = style.nSpans;
    if (state->highlighter.styles && firstRow < endRow &&
        firstRow < len(lineStarts)) {
        Selection vis = {lineStarts[firstRow], endRow < len(lineStarts)
                                                   ? lineStarts[endRow]
                                                   : len(text)};
        TextSpan* hl = nullptr;
        int nHl = state->highlighter
                      .Styles(vis, &style.highlightStyles, a, &hl);
        // decoration_layers: the editor's own text decorations go over what
        // the caller passed, as Rust composes the extras' layers last.
        int nOwn = InputDecorationSpans(state, nullptr, 0);
        TextSpan* own = nullptr;
        if (nOwn > 0) {
            own = (TextSpan*)Alloc(a, (int)sizeof(TextSpan) * nOwn);
            nOwn = own ? InputDecorationSpans(state, own, nOwn) : 0;
        }
        if (style.nSpans > 0 || nOwn > 0) {
            // Each endpoint may start a separate run, including the gaps
            // covered by a decoration between existing syntax runs.
            int cap = 2 * (nHl + style.nSpans + nOwn);
            auto* buf = (TextSpan*)Alloc(a, (int)sizeof(TextSpan) * cap);
            auto* tmp = (TextSpan*)Alloc(a, (int)sizeof(TextSpan) * cap);
            if (buf && tmp) {
                if (nHl > 0) {
                    memcpy(buf, hl, (size_t)nHl * sizeof(TextSpan));
                }
                nDocSpans = nHl;
                if (style.nSpans > 0) {
                    nDocSpans = InputComposeSpans(buf, nDocSpans, style.spans,
                                                  style.nSpans, cap, tmp);
                }
                if (nOwn > 0) {
                    nDocSpans =
                        InputComposeSpans(buf, nDocSpans, own, nOwn, cap, tmp);
                }
                docSpans = buf;
            }
        } else {
            docSpans = hl;
            nDocSpans = nHl;
        }
    } else if (state->textDecorations) {
        // Textarea marks and editor decorations compose over caller styles
        // even when there is no syntax highlighter.
        int nOwn = InputDecorationSpans(state, nullptr, 0);
        if (nOwn > 0) {
            TextSpan* own = (TextSpan*)Alloc(a, (int)sizeof(TextSpan) * nOwn);
            nOwn = own ? InputDecorationSpans(state, own, nOwn) : 0;
            int cap = 2 * (style.nSpans + nOwn);
            auto* buf = (TextSpan*)Alloc(a, (int)sizeof(TextSpan) * cap);
            auto* tmp = (TextSpan*)Alloc(a, (int)sizeof(TextSpan) * cap);
            if (own && buf && tmp && nOwn > 0) {
                int n = 0;
                if (style.nSpans > 0 && style.spans) {
                    memcpy(buf, style.spans,
                           (size_t)style.nSpans * sizeof(TextSpan));
                    n = style.nSpans;
                }
                nDocSpans = InputComposeSpans(buf, n, own, nOwn, cap, tmp);
                docSpans = buf;
            }
        }
    }
    // layout_range_decorations: query separate buffer spans across folds
    // instead of scanning annotations in the hidden text between the first
    // and last visible offsets. Each visible line's span takes its newline.
    RangeDecorationPaint* rangePaint = nullptr;
    bool hasHighlights = len(state->documentHighlights.ranges) > 0;
    if ((state->rangeDecorations || hasHighlights) && firstRow < endRow) {
        Vec<Selection> spans;
        for (int row = firstRow; row < endRow && row < len(lineStarts); row++) {
            if (folding && FoldMapLineHidden(&state->folds, row)) {
                continue;
            }
            int offset = lineStarts[row];
            int lineEnd =
                row + 1 < len(lineStarts) ? lineStarts[row + 1] - 1 : len(text);
            int end = std::min(lineEnd + 1, len(text));
            if (len(spans) > 0 && spans[len(spans) - 1].end == offset) {
                spans[len(spans) - 1].end = end;
            } else if (offset < end) {
                VecAppend(spans, Selection{offset, end});
            }
        }
        int n = InputRangeDecorations(state, spans.els, len(spans), nullptr, 0);
        Vec<DocumentHighlightRange> uses;
        InputDocumentHighlightsIn(state, cx->win, spans.els, len(spans), &uses);
        if (n > 0 || len(uses) > 0) {
            rangePaint = ArenaNew<RangeDecorationPaint>(a);
            if (n > 0) {
                rangePaint->decorations = (const RangeDecoration**)Alloc(
                    a, (int)sizeof(const RangeDecoration*) * n);
                rangePaint->nDecorations = InputRangeDecorations(
                    state, spans.els, len(spans), rangePaint->decorations, n);
            }
            int bytes = (int)sizeof(DocumentHighlightRange) * len(uses);
            if (auto* copy = (DocumentHighlightRange*)(bytes ? Alloc(a, bytes)
                                                             : nullptr)) {
                memcpy(copy, uses.els, (size_t)bytes);
                rangePaint->highlights = copy;
                rangePaint->nHighlights = len(uses);
            }
            rangePaint->foreground = style.foreground;
            rangePaint->lineH = lineH;
            rangePaint->arena = a;
        }
    }
    // Every visual row the lines in the band wrap to: each is one shaped
    // run, the way element.rs shapes `wrapped_lines` one ShapedLine apiece.
    int visualRows = 0;
    for (int row = firstRow; row < endRow; row++) {
        visualRows += InputWrapRows(state, row, nullptr, nullptr);
    }
    PaintCtx* inputPaint = cx->win ? &cx->win->paint : nullptr;
    float rem = cx->win ? WindowRemSize(cx->win) : 16.f;
    float laidFont = font * rem / 16.f;
    InputLongLineCache* cellCache =
        len(text) >= kInputWindowMinBytes
            ? InputCellCache(state, inputPaint, laidFont, bodyWord)
            : nullptr;
    float viewportW = state->viewW;
    if (viewportW <= 0 && inputPaint) viewportW = inputPaint->viewW;
    float cellViewportW = std::max(0.f, viewportW - textReservation);
    if ((state->revealCellCaret || state->revealCaretX) &&
        !LayoutInScratchPass()) {
        bool measure = state->revealCaretX;
        state->revealCellCaret = false;
        state->revealCaretX = false;
        if ((cellCache || measure) && !state->hasDeferredScroll &&
            cellViewportW > 0) {
            int row = InputOffsetToPoint(state, cursor).row;
            Str line = InputSliceLine(state, row);
            int start = lineStarts[row];
            if (measure || !InlaysIn(state, start, start + len(line), true)
                                .count) {
                auto* cells = cellCache
                                  ? InputCellIndex(cellCache, inputPaint, row,
                                                   state->docVersion, line)
                                  : nullptr;
                if (cells || measure) {
                    float x = cells ? cells->X(cursor - start)
                                    : MeasuredLineX(inputPaint, state, line,
                                                    start, cursor - start);
                    float offset = state->scrollX;
                    if (x < offset)
                        offset = x - kEditorRightMargin;
                    else if (x + kEditorRightMargin > offset + cellViewportW)
                        offset = x + kEditorRightMargin - cellViewportW;
                    offset = std::max(0.f, offset);
                    if (offset != state->scrollX) {
                        state->hasDeferredScroll = true;
                        state->deferredScrollX = offset;
                        state->deferredScrollY = state->scrollY;
                    }
                }
            }
        }
    }
    float cellScroll = state->hasDeferredScroll && !state->wrap.buildingRows
                           ? state->deferredScrollX
                           : state->scrollX;
    Selection cellBand =
        cellCache ? InputCellBand(cellScroll, cellViewportW, cellCache->advance)
                  : Selection{};
    InputPaintedRows* painted = ArenaNew<InputPaintedRows>(a);
    state->paintedRows = painted;
    state->paintedRowsFrame = cx->win ? cx->win->frameSeq : 0;
    if (painted) {
        painted->docVersion = state->docVersion;
        painted->decorations = rangePaint;
        painted->geometry.lineH = lineH;
        painted->geometry.arena = a;
        if (visualRows > 0) {
            painted->geometry.rows = (RangeDecorationRow*)Alloc(
                a, (int)sizeof(RangeDecorationRow) * visualRows);
        }
        if (rangePaint) {
            rangePaint->rows = painted->geometry.rows;
        }
    }
    // What the column paints under its rows, once for the whole editor: the
    // active line, then every decoration path, element.rs's paint order.
    EditorUnderlay* underlay = ArenaNew<EditorUnderlay>(a);
    if (underlay) {
        underlay->state = state;
        underlay->decorations = rangePaint;
        underlay->activeColor = style.activeLine;
        underlay->activeBleedL = style.activeLineBleedL;
        underlay->cx = *cx;
        underlay->projected = projected;
        underlay->lineNumbers = lineNumbers;
        underlay->textOriginOffset = textOriginOffset;
        underlay->gutterStrip = gutterStrip;
        underlay->decorationsX = laneX[(int)GutterColumn::Decorations];
        underlay->iconSize = iconSize;
        underlay->iconTop = (lineH - iconSize) * 0.5f;
        underlay->iconX = laneX[(int)GutterColumn::Icons];
        if (laneIndex[(int)GutterColumn::Icons] >
            laneIndex[(int)GutterColumn::LineNumbers]) {
            underlay->iconX += iconGap;
        }
        underlay->mirrorMarks = laneIndex[(int)GutterColumn::Decorations] >
                                laneIndex[(int)GutterColumn::LineNumbers];
        underlay->leftGutterInset =
            rightGutter ? 0 : textOriginOffset - gutterWidth;
        underlay->gutterGap = numberGap;
        memcpy(underlay->laneX, laneX, sizeof(laneX));
        memcpy(underlay->laneWidths, laneWidths, sizeof(laneWidths));
        bool guides = style.indentGuide.a != 0 && style.indentWidth > 0;
        if (guides || InputHasLineDecorationProviders(state)) {
            TrackEditorLineBands(underlay, a, {firstRow, endRow});
        }
        if (guides && underlay->lineBands) {
            int guideCursorRow = InputOffsetToPoint(state, cursor).row;
            underlay->indentGuides =
                InputIndentGuideRows(a, state, {firstRow, endRow},
                                     style.indentWidth, guideCursorRow);
            Str spaces = TabSize{style.indentWidth}.ToString(a);
            underlay->indentGuideColor = style.indentGuide;
            underlay->activeIndentGuideColor = style.activeIndentGuide;
            underlay->indentGuideStep =
                MeasureText(inputPaint, spaces, laidFont, 0, false, bodyWord).w;
        }
        col->customPaint = &PaintEditorUnderlay;
        col->customUser = underlay;
        if ((state->hasDeferredScroll || cellCache) && !state->wrap
                                                            .buildingRows) {
            underlay->layoutViewH = vh;
            underlay->cellBand = cellBand;
            underlay->cellAdvance = cellCache ? cellCache->advance : 0;
            underlay->textReservation = textReservation;
            col->prePaint = &LayoutEditorColumn;
        }
        if (painted) {
            painted->underlay = underlay;
        }
    }
    Str previewFirstLine;
    Str previewContinuation;
    const RangeDecorationRow* previewRow = nullptr;
    if (preview.layoutLine >= 0) {
        int newline = StrFind(preview.text, StrL("\n"));
        previewFirstLine =
            newline < 0 ? preview.text : Str(preview.text.s, newline);
        if (newline >= 0) {
            previewContinuation = Str(preview.text.s + newline + 1,
                                      len(preview.text) - newline - 1);
        }
    }
    Rgba ghostFg = RgbaOpacity(style.mutedForeground, 0.5f);
    auto appendPreviewRows = [&](int row) {
        if (row != preview.layoutLine || preview.layoutRows == 0) return;
        Str rest = previewContinuation;
        // Continuation rows are real layout children. Blank lines still
        // occupy height, and the next buffer row stays below the preview.
        for (int i = 0; i < preview.layoutRows; i++) {
            int newline = StrFind(rest, StrL("\n"));
            Str one = newline < 0 ? rest : Str(rest.s, newline);
            El* band = Div(a)->H(lineH)->Shrink0()->PadL(textOriginOffset);
            if (auto* ghost = ArenaNew<InlineCompletionLine>(a)) {
                *ghost = {underlay, style.background};
                band->customPaint = &PaintInlineCompletionLine;
                band->customUser = ghost;
            }
            if (len(one) > 0) {
                El* run = TextEl(a, one)->Font(font)->LineHeight(lineMult)->Fg(
                    ghostFg);
                InputFace(run, style);
                MaskEditorText(run, underlay);
                band->Child(run);
            }
            col->Child(band);
            if (newline >= 0)
                rest = Str(rest.s + newline + 1, len(rest) - newline - 1);
        }
    };
    for (int row = firstRow; row < endRow; row++) {
        int lineStart = lineStarts[row];
        int lineEnd =
            row + 1 < len(lineStarts) ? lineStarts[row + 1] - 1 : len(text);
        Str lineText = Str(text.s + lineStart, lineEnd - lineStart);
        // A line inside a closed fold is not built at all, which is what
        // makes the rows below it move up.
        if (folding && FoldMapLineHidden(&state->folds, row)) {
            continue;
        }
        AppendEditorSpacers(cx, col, state, row, true, lineH);
        // The spans and matches are in document order and the walk carries on
        // where the last row left off, so a range that does not start at the
        // top has to skip what came before it.
        if (row == firstRow) {
            while (spanAt < nDocSpans && docSpans[spanAt].hi <= lineStart) {
                spanAt++;
            }
            // layout_search_matches: partition_point over the sorted,
            // non-overlapping matches, so a document with thousands of them
            // does not walk every one above the viewport each frame.
            int lo = matchAt, hi = style.nMatches;
            while (lo < hi) {
                int mid = lo + (hi - lo) / 2;
                if (style.matches[mid].end <= lineStart) {
                    lo = mid + 1;
                } else {
                    hi = mid;
                }
            }
            matchAt = lo;
        }
        const int* wrapStarts = nullptr;
        float wrapIndent = 0;
        int nVis = InputWrapRows(state, row, &wrapStarts, &wrapIndent);
        TextAlign rowAlign =
            InputRowAlignment(state, lineText, wrapStarts, nVis);
        // A wrapped line's rows stack in a column of their own, each a whole
        // line height, the ones after the first shifted by the wrap indent.
        El* lineEl = nVis > 1 ? Div(a)->FlexCol()->W(kFill) : nullptr;
        El* single = nullptr;
        for (int vis = 0; vis < nVis; vis++) {
            int segLo = wrapStarts[vis];
            int segHi = vis + 1 < nVis ? wrapStarts[vis + 1] : len(lineText);
            int start = lineStart + segLo;
            Str line = Str(lineText.s + segLo, segHi - segLo);
            TabShown shown;
            shown.text = line;
            shown.srcLen = len(line);
            bool firstSeg = vis == 0;
            bool lastSeg = vis == nVis - 1;
            InlayRange hints =
                InlaysIn(state, start, start + len(line), lastSeg);
            bool hintLine = hints.count > 0;
            bool tokenLine = hintLine || LineHasVisibleTokens(
                                             state, start, start + len(line));
            InputCellLine* cells = nullptr;
            int runStart = start;
            int runLen = len(line);
            if (!tokenLine && nVis == 1 && rowAlign == TextAlign::Left &&
                painted && painted->geometry.rows) {
                cells = InputCellIndex(cellCache, inputPaint, row,
                                       state->docVersion, line);
                if (cells) {
                    int from = cells->Byte(cellBand.start);
                    int to = cells->Byte(cellBand.end);
                    Str part = Str(line.s + from, to - from);
                    // A font-changing highlight may still use the same
                    // cells. Check its shaped band against the native grid.
                    TextFontRanges fonts =
                        len(line) <= kMaxInputHighlightLineLen
                            ? InputCellWindowFonts(a, part, docSpans, nDocSpans,
                                                   spanAt, start + from)
                            : TextFontRanges{};
                    Selection bytes = {from, to};
                    if (!cells->Checked(bytes, fonts)) {
                        if (len(part) &&
                            !InputCellGrid(inputPaint, part, laidFont, bodyWord,
                                           cells->advance, fonts)) {
                            cells->usable = false;
                            cells = nullptr;
                        } else {
                            cells->Remember(bytes, fonts);
                        }
                    }
                    if (cells) {
                        runStart += from;
                        runLen = to - from;
                        shown.text = part;
                        shown.srcLen = runLen;
                    }
                }
            }
            El* el = nullptr;
            RangeDecorationRow* paintedRow = nullptr;
            if (painted && painted->geometry.rows &&
                painted->geometry.nRows < visualRows) {
                paintedRow = &painted->geometry.rows[painted->geometry.nRows++];
                *paintedRow = {};
                paintedRow->start = start;
                paintedRow->len = len(line);
                paintedRow->lineStart = lineStart;
                paintedRow->lineLen = len(lineText);
                paintedRow->first = firstSeg;
                paintedRow->last = lastSeg;
            }
            ArenaVec<InputTokenPiece> tokenPieces;
            if (tokenLine) {
                // Overlay chips instead of the raw token text, matching
                // Input::New: the row's text runs and its atomic chips, one
                // visual row of what the wrap map broke the line into.
                // Its runs are not bound to the field, so none of them says
                // what size the text is drawn at.
                state->lastFont = font;
                el = Div(a)->FlexRow()->ItemsCenter()->H(lineH);
                if (hintLine) {
                    AppendInlayPieces(el, cx, state, style, font, lineMult,
                                      line, start, sel, hints, tokenPieces);
                } else {
                    AppendTokenPieces(el, cx, state, style, font, lineMult,
                                      lineH, line, start, sel, caret, cursor,
                                      &tokenPieces);
                }
            } else {
                if (!cells) shown = ShowTabs(a, inputPaint, state, line);
                bool placeholder = len(text) == 0 && !showPreview;
                el = TextEl(a, placeholder ? state->placeholder : shown.text)
                         ->Font(font)
                         ->LineHeight(lineMult)
                         ->Fg(placeholder ? style.mutedForeground
                                          : style.foreground);
                InputFace(el, style);
                if (placeholder && underlay) underlay->placeholder = el;
            }
            const InputTokenPiece* flatPieces = tokenPieces.Flatten(a);
            int pieceCount = flatPieces ? len(tokenPieces) : 0;
            if (paintedRow) {
                paintedRow->text = el;
                paintedRow->tabMap = shown.map;
                paintedRow->pieces = flatPieces;
                paintedRow->pieceCount = pieceCount;
                paintedRow->cells = cells;
            }
            // element.rs MAX_HIGHLIGHT_LINE_LENGTH: a line longer than this --
            // minified output, generated code -- draws in the default style
            // rather than styled, which is Rust's guard against laying spans
            // over an enormous run. The cursor is not advanced here; the next
            // row's catch-up loop above skips whatever this one left behind.
            // A chip owns the paint for its bytes. Surrounding text receives
            // the same document spans as any other text in the field.
            if (!state->masked) {
                int rowSpanCount =
                    len(lineText) <= kMaxInputHighlightLineLen ? nDocSpans : 0;
                if (tokenLine) {
                    for (const InputTokenPiece& piece : tokenPieces) {
                        if (!piece.chip) {
                            int nDiagnosticRuns = 0;
                            const TextSpan* diagnostics = nullptr;
                            if (hintLine && len(state->diagnostics) > 0) {
                                diagnostics = InputDiagnosticSpans(
                                    a, state->diagnostics, piece.start,
                                    Str(text.s + piece.start,
                                        piece.end - piece.start),
                                    piece.Shown(), style.diagnostics,
                                    &nDiagnosticRuns);
                            }
                            ApplyInputDocumentSpans(
                                piece.el, docSpans, rowSpanCount, piece.start,
                                piece.end, piece.Shown(), &spanAt, diagnostics,
                                nDiagnosticRuns, state->disabled);
                        }
                    }
                } else {
                    int nDiagnosticRuns = 0;
                    const TextSpan* diagnostics = nullptr;
                    if (len(state->diagnostics) > 0) {
                        diagnostics = InputDiagnosticSpans(
                            a, state->diagnostics, runStart,
                            Str(text.s + runStart, runLen), shown,
                            style.diagnostics, &nDiagnosticRuns);
                    }
                    ApplyInputDocumentSpans(el, docSpans, rowSpanCount,
                                            runStart, runStart + runLen, shown,
                                            &spanAt, diagnostics,
                                            nDiagnosticRuns, state->disabled);
                }
            }
            if (paintedRow && paintedRow->HasShapedPieces())
                painted->hasShapedPieces = true;
            if (len(misspellings) &&
                len(lineText) <= kMaxInputHighlightLineLen) {
                if (tokenLine) {
                    for (const InputTokenPiece& piece : tokenPieces) {
                        if (!piece.chip)
                            ApplySpellingUnderlines(
                                piece.el, misspellings, piece.start, piece.end,
                                piece.Shown(), style.diagnostics.error);
                    }
                } else {
                    ApplySpellingUnderlines(el, misspellings, runStart,
                                            runStart + runLen, shown,
                                            style.diagnostics.error);
                }
            }
            auto eachTextRun = [&](auto&& apply) {
                if (!tokenLine) {
                    apply(el, runStart, runStart + runLen, shown);
                } else if (hintLine) {
                    for (const InputTokenPiece& piece : tokenPieces) {
                        if (!piece.chip)
                            apply(piece.el, piece.start, piece.end,
                                  piece.Shown());
                    }
                }
            };
            // hover_definition_style: the symbol a secondary-hover found is
            // underlined in the link colour, one hairline and not a wavy one.
            // Rust pushes it as another highlight style over the row.
            if (len(state->hoverDef.locations) > 0 && style.linkText.a != 0) {
                Selection sym = state->hoverDef.symbolRange;
                bool anchored = false;
                eachTextRun([&](El* target, int from, int to,
                                const TabShown& runText) {
                    int lo = std::max(sym.start, from) - from;
                    int hi = std::min(sym.end, to) - from;
                    if (hi <= lo) return;
                    auto* run = (TextSpan*)Alloc(a, (int)sizeof(TextSpan));
                    if (run) {
                        run->lo = MapTab(runText, lo);
                        run->hi = MapTab(runText, hi);
                        run->color = style.linkText;
                        run->bg = Rgba{0, 0, 0, 0};
                        run->underline = true;
                        run->wavy = false;
                        target->Underlines(run, 1);
                    }
                    // Where it landed, for the hand cursor: measured on the
                    // row the symbol starts in.
                    if (!anchored && (sym.start >= start || firstSeg)) {
                        target
                            ->RangeOut(MapTab(runText, lo), MapTab(runText, hi),
                                       &state->hoverDef.bounds);
                        anchored = true;
                    }
                });
            }
            // input/popovers::Popover::trigger_bounds: use the exact shaped
            // range, not the pointer that happened to ask for it, on the row
            // it starts in. Diagnostic and hover popovers are mutually
            // exclusive, as they are in the source.
            Selection popoverRange = state->hoverRange;
            if (state->hoverDiagnostic >= 0 &&
                state->hoverDiagnostic < len(state->diagnostics)) {
                popoverRange = state->diagnostics[state->hoverDiagnostic].range;
            }
            bool popoverHere = popoverRange.start >= start || firstSeg;
            if (popoverHere && !popoverRange.IsEmpty()) {
                bool anchored = false;
                eachTextRun([&](El* target, int from, int to,
                                const TabShown& runText) {
                    int lo = std::max(popoverRange.start, from) - from;
                    int hi = std::min(popoverRange.end, to) - from;
                    if (anchored || hi <= lo) return;
                    if (state->popoverTriggerRange.start != popoverRange
                                                                .start ||
                        state->popoverTriggerRange.end != popoverRange.end) {
                        state->popoverTriggerRange = popoverRange;
                        state->popoverTriggerBounds = {};
                        WindowRequestAnimationFrame(cx->win);
                    }
                    target->RangeOut(MapTab(runText, lo), MapTab(runText, hi),
                                     &state->popoverTriggerBounds);
                    anchored = true;
                });
            }
            if (!tokenLine) {
                RowMatchWashes(a, el, style, state, runStart, runLen, &matchAt,
                               shown.map);
            } else if (hintLine) {
                for (const InputTokenPiece& piece : tokenPieces) {
                    if (!piece.chip) {
                        RowMatchWashes(a, piece.el, style, state, piece.start,
                                       piece.end - piece.start, &matchAt,
                                       piece.tabMap);
                        if (state->showWhitespaces)
                            piece.el->Whitespaces(style.mutedForeground);
                    }
                }
            }
            // The first line's first row is the one the state measures
            // against; every row below it is a whole lastLineH further down.
            if (row == 0 && firstSeg) {
                el->BindInputText(state);
                if (tokenLine) {
                    // A token row draws no run of its own to measure from;
                    // its box starts where the text column does.
                    el->BoundsOut(&state->lastBounds);
                }
            }
            int lo = sel.start - runStart;
            int hi = sel.end - runStart;
            if (lo < 0) {
                lo = 0;
            }
            if (hi > runLen) {
                hi = runLen;
            }
            if (!tokenLine && !sel.IsEmpty() && lo < hi) {
                el->SelRange(MapTab(shown, lo), MapTab(shown, hi),
                             style.selection);
            }
            // The caret on a soft-wrap boundary stands at the end of the row
            // the boundary closes with the line-end affinity, and at the
            // start of the row it opens without.
            bool caretHere = cursor >= start && cursor <= start + len(line);
            if (caretHere && cursor == start + len(line) && !lastSeg &&
                !state->cursorLineEndAffinity) {
                caretHere = false;
            }
            if (caretHere && cursor == start && !firstSeg &&
                state->cursorLineEndAffinity) {
                caretHere = false;
            }
            if (caretHere && row == preview.layoutLine) {
                previewRow = paintedRow;
            }
            if (hintLine) {
                bool foldedHere = caretFolded && row == caretRow && firstSeg;
                ApplyInlayCarets(a, flatPieces, pieceCount, state, style, start,
                                 start + len(line), lastSeg, showSel, caret,
                                 caretFolded ? foldedHere : caretHere,
                                 foldedHere ? start : cursor);
            } else if (!tokenLine && caretFolded) {
                if (row == caretRow && firstSeg && runStart == start) {
                    el->Caret(0, style.caret);
                }
            } else if (!tokenLine && caret && caretHere && cursor >= runStart &&
                       cursor <= runStart + runLen) {
                el->Caret(MapTab(shown, cursor - runStart), style.caret,
                          base::PlatCaretWidth(), state->cursorLineEndAffinity);
                // Where it lands is the anchor a completion menu hangs off.
                el->CaretOut(&state->caretWinX, &state->caretWinY);
            } else if (!tokenLine && !caretFolded && caretHere &&
                       cursor >= runStart && cursor <= runStart + runLen) {
                // cursor_bounds is laid out whether or not the caret shows --
                // unfocused, or the dark half of the blink -- so
                // cursor_layout() follows the selection all the same.
                // Measured, not drawn.
                el->Caret(MapTab(shown, cursor - runStart), Rgba{0, 0, 0, 0},
                          base::PlatCaretWidth(), state->cursorLineEndAffinity);
                el->CaretOut(&state->caretWinX, &state->caretWinY);
            }
            if (!tokenLine && len(state->extraCursors) > 0) {
                RowExtraCursors(a, el, state, style, runStart, runLen, caret,
                                lastSeg, showSel, shown.map);
            }
            // show_whitespaces: the row's own run paints a mark over each
            // space and tab, measured against the glyphs it shaped (the same
            // x_for_index Rust uses). editor.invisible, when the theme names
            // it, otherwise the muted foreground.
            if (!tokenLine && state->showWhitespaces) {
                el->Whitespaces(style.hasWhitespace ? style.whitespace
                                                    : style.mutedForeground);
            }
            if (cells) {
                El* box = Div(a)->W(cells->Width())->H(lineH)->Shrink0();
                auto* paint = ArenaNew<InputCellRowPaint>(a);
                int cellCaret = caretFolded ? (row == caretRow ? 0 : -1)
                                            : (caretHere ? cursor - start : -1);
                *paint = {state, cells, el, cellCaret, row == 0};
                box->lifecycle = ArenaNew<ElLifecycle>(a);
                box->lifecycle->afterPaint = &InputCellRowPainted;
                box->lifecycle->user = paint;
                box->Child(
                    el->Absolute()->Left(cells->X(runStart - start))->Top(0));
                paintedRow->text = box;
                el = box;
            }
            float indent = vis > 0 ? wrapIndent : 0;
            if (rowAlign != TextAlign::Left) {
                // Flexible spacers give short rows their own alignment and
                // keep overflowing rows at their logical start.
                El* band = Div(a)->FlexRow()->W(kFill)->H(lineH);
                band->Child(Div(a)->Flex1());
                band->Child(el->Shrink0()->Left(indent));
                if (rowAlign == TextAlign::Center) band->Child(Div(a)->Flex1());
                el = band;
            } else if (indent > 0) {
                el = Div(a)->FlexRow()->H(lineH)->PadL(indent)->Child(el);
            }
            if (lineEl)
                lineEl->Child(el);
            else
                single = el;
        }
        El* el = lineEl ? lineEl : single;
        if (!el) {
            continue;
        }
        // layout_folded_lines: the placeholder sits after the last wrapped
        // row's text and is not part of the line's width, so it is absolute.
        // A left-aligned row's offset is 0; center and right add the slack
        // alignment_offset would, from the text column measured last frame.
        bool foldedLine = folding && FoldMapIsFolded(&state->folds, row);
        if (foldedLine && state->foldPlaceholder.render && nVis > 0) {
            int segLo = wrapStarts[nVis - 1];
            Str lastText = Str(lineText.s + segLo, len(lineText) - segLo);
            InputCellLine* cells =
                nVis == 1 ? InputCellIndex(cellCache, inputPaint, row,
                                           state->docVersion, lastText)
                          : nullptr;
            float end =
                cells
                    ? cells->Width()
                    : MeasureText(inputPaint,
                                  ShowTabs(a, inputPaint, state, lastText).text,
                                  font, 0, false, InputFontWord(style))
                          .w;
            float indent = nVis > 1 ? wrapIndent : 0;
            indent += TextAlignedRowLeft(
                rowAlign, state->contentBox.w - textReservation, end);
            El* mark = state->foldPlaceholder
                           .render(state->foldPlaceholder.data, cx, row);
            if (mark) {
                El* slot = Div(a)
                               ->Absolute()
                               ->Left(indent + end)
                               ->Top((nVis - 1) * lineH)
                               ->H(lineH)
                               ->FlexRow()
                               ->ItemsCenter()
                               ->Child(mark);
                if (len(state->foldPlaceholders) < state->foldPlaceholders
                                                       .cap) {
                    FoldIconBox box;
                    box.line = row;
                    VecAppend(state->foldPlaceholders, box);
                    mark->BoundsOut(
                        &state
                             ->foldPlaceholders[len(state->foldPlaceholders) -
                                                1]
                             .bounds);
                }
                if (lineEl) {
                    lineEl->Child(slot);
                } else {
                    el = Div(a)->W(kFill)->Child(el)->Child(slot);
                }
            }
        }
        MaskEditorText(el, underlay);
        if (state->gutterLaneW <= 0.f) {
            if (textReservation > 0) {
                // Offset the run itself so range geometry and hit testing
                // use the same origin as the painted text.
                el = Div(a)
                         ->W(kFill)
                         ->FlexCol()
                         ->PadL(textOriginOffset)
                         ->PadR(textReservation - textOriginOffset)
                         ->Child(el);
            }
            if (underlay && underlay->lineBands) {
                underlay->lineBands[row - firstRow] = el;
            }
            if (underlay && foldedLine && state->hasFoldBackground &&
                underlay->nFoldBands < (int)(sizeof(underlay->foldBands) /
                                             sizeof(underlay->foldBands[0]))) {
                underlay->foldBands[underlay->nFoldBands++] = el;
                underlay->foldColor = state->foldBackground;
            }
            col->Child(el);
            appendPreviewRows(row);
            AppendEditorSpacers(cx, col, state, row, false, lineH);
            continue;
        }
        // LINE_NUMBER_RIGHT_MARGIN: what separates the numbers from the text.
        // A wrapped line's band is as tall as its rows, and its number sits
        // on the first of them.
        El* band = Div(a)
                       ->FlexRow()
                       ->W(kFill)
                       ->Gap(numberGap)
                       ->H((float)nVis * lineH)
                       ->ItemsStart();
        if (rightGutter) {
            band->PadL(textOriginOffset);
            band->Child(el);
        } else {
            band->PadL(textOriginOffset - gutterWidth);
        }
        // active_line: the wash under the line the caret is on, gutter and
        // all, and the editor's padding left of the gutter. The column
        // paints it under every row, before the decorations.
        if (row == activeRow && style.activeLine.a != 0 && underlay) {
            underlay->activeLine = band;
        }
        if (underlay && foldedLine && state->hasFoldBackground &&
            underlay->nFoldBands < (int)(sizeof(underlay->foldBands) /
                                         sizeof(underlay->foldBands[0]))) {
            underlay->foldBands[underlay->nFoldBands++] = band;
            underlay->foldColor = state->foldBackground;
        }
        El* numCell = nullptr;
        if (lineNumbers) {
            int number = InputDisplayedLineNumber(row + 1);
            El* num = renderer.render
                          ? renderer
                                .render(cx, renderer.user, number,
                                        row == activeRow, numberLayout, lineH)
                          : InputRenderLineNumber(cx, number, style.foreground,
                                                  numberLayout, lineH);
            numCell = Div(a)->W(numW)->H(lineH)->Shrink0()->Child(num);
            if (!rightGutter) {
                numCell->JustifyEnd();
            }
        }
        El* gutter = Div(a)->FlexRow()->ItemsCenter()->H(lineH)->Shrink0();
        El* fold = nullptr;
        if (folding) {
            // The line-number column and the fold icons are one hit strip,
            // the way Rust's line_number_hitbox covers both. PathClick on
            // every row so entering the gutter from the text changes hover
            // id and rebuilds -- otherwise the editor already owns hover and
            // a move over the numbers would not show the chevrons.
            gutter->PathClick(StrDup(a, fmt("gutter-%d", row)));
            fold = FoldChevron(a, state, style, row, activeRow, lineH,
                               gutterHover);
        }
        El* decorations = gutterStrip > 0.f
                              ? Div(a)->W(gutterStrip)->H(lineH)->Shrink0()
                              : nullptr;
        El* icons =
            iconsW > 0 ? Div(a)->W(iconsW)->H(lineH)->Shrink0() : nullptr;
        El* lanes[] = {fold, numCell, icons, decorations};
        for (GutterColumn lane : order) {
            gutter->Child(lanes[(int)lane]);
        }
        if (underlay) {
            underlay->gutters.Append(a, gutter);
        } else if (row == firstRow) {
            gutter->BoundsOut(&state->gutterBox);
        }
        band->Child(gutter);
        if (wrap || rowAlign != TextAlign::Left) {
            // flex_1: the text column is what the gutter leaves, the width
            // the rows were wrapped to.
            el->Flex1();
        }
        if (!rightGutter) {
            band->Child(el);
        }
        if (underlay && underlay->lineBands) {
            underlay->lineBands[row - firstRow] = band;
        }
        col->Child(band);
        appendPreviewRows(row);
        AppendEditorSpacers(cx, col, state, row, false, lineH);
    }
    if (rangePaint && painted) {
        rangePaint->nRows = painted->geometry.nRows;
    }
    if (padBottom > 0) {
        col->Child(Div(a)->W(kFill)->Shrink0()->H((float)padBottom));
    }
    // element.rs: the unwrapped scroll extent is the wider of the
    // byte-longest line and the widest line laid out this frame. The
    // stored width does not shrink when the wide line scrolls away.
    // Soft wrap keeps the viewport width and does not come through here.
    if (!state->softWrap) {
        NoteUnwrappedExtent(state, inputPaint, laidFont, bodyWord, firstRow,
                            endRow, cellCache);
        if (state->longestLineW > 0) {
            // RIGHT_MARGIN rides along once the line overflows, which is
            // the scroll width element.rs publishes. A minimum on the
            // column keeps that width when the wide line is not built.
            col->MinW(state->longestLineW + textReservation +
                      kEditorRightMargin);
        }
    }

    if (underlay && painted && len(state->bracketMatches.ranges) > 0) {
        auto* outlines = ArenaNew<BracketOutlines>(a);
        outlines->geometry = &painted->geometry;
        outlines->underlay = underlay;
        // Half the text color, so an outline is quieter than the bracket in it.
        outlines->color = RgbaOpacity(style.foreground, 0.5f);
        underlay->brackets = outlines;
        El* layer = Div(a)->Absolute()->Inset0();
        layer->customPaint = &PaintBracketOutlines;
        layer->customUser = outlines;
        MaskEditorText(layer, underlay);
        col->Child(layer);
    }
    // element.rs paints the suffix after the current caret and covers the
    // existing text underneath it with the editor background.
    if (len(previewFirstLine) > 0 && previewRow) {
        auto* anchor = ArenaNew<InlineCompletionAnchor>(a);
        if (anchor) {
            *anchor = {previewRow, cursor, state->cursorLineEndAffinity};
            El* ghost =
                Div(a)->Absolute()->Left(0)->Top(0)->H(lineH)->PadR(4.f)->Bg(
                    style.background);
            ghost->prePaint = &PositionInlineCompletion;
            ghost->customUser = anchor;
            El* run = TextEl(a, previewFirstLine)
                          ->Font(font)
                          ->LineHeight(lineMult)
                          ->Fg(ghostFg);
            InputFace(run, style);
            MaskEditorText(ghost, underlay);
            if (underlay && underlay->brackets) {
                underlay->brackets->completion = ghost;
            }
            col->Child(ghost->Child(run));
        }
    }
    // Bars and boundary pills use the same preview displacement as the rows.
    if (InputGutterStripWidth(state) > 0.f && lineH > 0.f) {
        double viewTop = state->scrollY - state->layoutOriginY;
        // The component says how tall the rows are before the first paint.
        // A base frame that has not measured yet uses the window, the same
        // cap the row virtualizer uses, so a long document does not build a
        // mark for every line on that first frame.
        float viewH = state->viewH;
        if (viewH <= 0.f && cx->win && cx->win->paint.viewH > 0.f) {
            viewH = cx->win->paint.viewH;
        }
        double viewBottom = viewH > 0.f ? viewTop + viewH : viewTop - 1.f;
        int nMarks =
            InputLayoutGutterMarks(state, 0, -state->layoutOriginY, lineH,
                                   viewTop, viewBottom, nullptr, 0);
        if (nMarks > 0) {
            GutterMark* marks =
                (GutterMark*)Alloc(a, (int)sizeof(GutterMark) * nMarks);
            if (marks) {
                nMarks = InputLayoutGutterMarks(state, 0, -state->layoutOriginY,
                                                lineH, viewTop, viewBottom,
                                                marks, nMarks);
                float markW = state->gutterDecorationsWidth;
                for (int i = 0; i < nMarks; i++) {
                    El* mark = Div(a)
                                   ->Absolute()
                                   ->Left(marks[i].x)
                                   ->Top(marks[i].y)
                                   ->W(markW)
                                   ->H(marks[i].h)
                                   ->Bg(marks[i].color);
                    if (marks[i].pill && markW > 0.f) {
                        mark->Radius(markW * 0.5f);
                    }
                    col->Child(mark);
                    if (underlay) {
                        underlay->gutterMarks.Append(a, mark);
                    }
                }
            }
        }
    }
    return col;
}

El* Editor::New(Ctx* cx, InputState* state) {
    return New(cx, state, InputEditorStyle{});
}

El* Editor::New(Ctx* cx, InputState* state, const InputEditorStyle& style) {
    return Textarea::New(cx, state, style, state && state->mode.lineNumber);
}

/* Port of crates/base/src/input/base — state.rs, movement.rs, selection.rs and
   mode.rs. blink_cursor.rs is in Gpui.cpp beside the window timers it needs,
   rope_ext.rs is Rope.cpp, mask_pattern.rs is MaskPattern.cpp, and change.rs +
   undo_manager.rs are UndoManager.cpp.

   Rust's engine is `InputBaseState<M>`, generic over a mode marker so that a
   method which makes no sense for a single-line field does not exist on it.
   There is no such thing to bound on here, so the marker is a runtime
   `InputKind` and those methods return early — `InputMoveVertical` on an
   `InputKind::Input` is the compile error Rust would have raised.

   What is not ported is one thing: a language *server*. Every seam in
   `input/editor/lsp` is here — completion, hover, code actions, document
   colours, semantic tokens, definitions — but there is no JSON-RPC and no
   child process behind them, so a provider is a function pointer an
   application fills. Code folding, the search session and the display map
   came over in later passes; vertical movement walks display rows, and
   start_of_line / end_of_line take the wrapped row first and the logical line
   on a second press, the way Rust gates it on soft wrap in a code editor. */

// ─── the document ─────────────────────────────────────────────────────────
//
// Rust holds it in a `ropey::Rope`. Here it is a flat UTF-8 buffer, kept
// NUL-terminated past `len` so a `const char*` reader still works; the
// terminator is not counted in the length.

Str InputValue(const InputState* s) {
    if (!s || len(s->text) <= 0) {
        return {};
    }
    return Str(s->text.els, len(s->text));
}

const char* InputCStr(const InputState* s) {
    return s && s->text.els ? s->text.els : "";
}

// ─── the line index ───────────────────────────────────────────────────────
//
// ropey keeps a tree and answers line_to_byte_idx / byte_to_line_idx in
// O(log n); the flat buffer's equivalent is one Vec of line-start offsets,
// rebuilt in a single memchr pass when the document moved. Filling a lazy
// cache is a read as far as every caller is concerned, which is what the
// const_cast below says.

static void LineStartsEnsure(InputState* s) {
    if (s->lineStartsValid && s->lineStartsVersion == s->docVersion) {
        return;
    }
    VecClear(s->lineStarts);
    VecAppend(s->lineStarts, 0);
    Str t = InputValue(s);
    int at = 0;
    while (at < len(t)) {
        const char* nl =
            (const char*)memchr(t.s + at, '\n', (size_t)(len(t) - at));
        if (!nl) {
            break;
        }
        at = (int)(nl - t.s) + 1;
        VecAppend(s->lineStarts, at);
    }
    s->lineStartsValid = true;
    s->lineStartsVersion = s->docVersion;
}

const Vec<int>& InputLineStarts(const InputState* s) {
    LineStartsEnsure(const_cast<InputState*>(s));
    return s->lineStarts;
}

int InputLinesLen(const InputState* s) {
    return InputLineStarts(s).len;
}

int InputLineStartOffset(const InputState* s, int row) {
    const Vec<int>& starts = InputLineStarts(s);
    if (row <= 0) {
        return 0;
    }
    if (row >= len(starts)) {
        return len(s->text);
    }
    return starts[row];
}

Str InputSliceLine(const InputState* s, int row) {
    const Vec<int>& starts = InputLineStarts(s);
    if (row < 0 || row >= len(starts)) {
        return {};
    }
    int a = starts[row];
    int b = row + 1 < len(starts) ? starts[row + 1] - 1 : len(s->text);
    return Str(s->text.els + a, b - a);
}

RopePoint InputOffsetToPoint(const InputState* s, int offset) {
    const Vec<int>& starts = InputLineStarts(s);
    offset = RopeClipOffset(InputValue(s), offset, Bias::Left);
    // The last line whose start is at or before the offset.
    int lo = 0;
    int hi = len(starts) - 1;
    while (lo < hi) {
        int mid = lo + (hi - lo + 1) / 2;
        if (starts[mid] <= offset) {
            lo = mid;
        } else {
            hi = mid - 1;
        }
    }
    RopePoint p = {};
    p.row = lo;
    p.column = offset - starts[lo];
    return p;
}

// The one clipboard read a Paste has in flight, and what it was asked to
// replace. A browser has one user activation at a time, so one slot is enough.
static struct {
    InputState* state = nullptr;
    InputPasteTarget target;
} gPendingPaste;

static void CancelInputContextMenuJobs(InputState* s);

InputState::~InputState() {
    delete inlayHints;
    delete snippets;
    delete longLines;
    CancelInputContextMenuJobs(this);
    // A Paste still waiting on the clipboard must not land in freed memory;
    // Rust's weak handle simply fails to upgrade.
    if (gPendingPaste.state == this) {
        gPendingPaste.state = nullptr;
    }
    InputDecorationsFree(this);
    delete spelling;
    delete spacers;
    if (contextMenuDrop && contextMenuData) {
        contextMenuDrop(contextMenuData);
    }
    if (scrollbarRendererDrop && scrollbarRendererUser) {
        scrollbarRendererDrop(scrollbarRendererUser);
    }
    InputSyntaxCacheFree(this);
    WindowsForgetInput(this);
    // A field removed from the tree while it had the keyboard: the window
    // still points at it, and nothing would ever render it again to say
    // otherwise. Rust drops that registration the next time it is read; here
    // the field takes it with it, which also keeps the pointer from dangling.
    if (focusWin) {
        if (focusWin->input == this) {
            focusWin->input = nullptr;
        }
        if (focusWin->prevInput == this) {
            focusWin->prevInput = nullptr;
        }
    }
    StrFree(placeholder);
    StrFree(imeOriginal);
    MaskPatternFree(&maskPattern);
    VecReset(autoClosed);
    InlineTokenStoreFree(tokens);
    tokens = nullptr;
    if (highlighter.drop) {
        highlighter.drop(highlighter.data);
    }
    if (foldPlaceholder.drop) {
        foldPlaceholder.drop(foldPlaceholder.data);
    }
    delete overscroll;
    overscroll = nullptr;
    WidthCacheDrop(&wrap);
    WrapChecksDrop(&wrap);
}

static void TextReserve(InputState* s, int want) {
    VecReserve(s->text, want + 1);
}

// The wrap map's edit envelope, grown by one splice of [a, b) of the current
// text into `insLen` bytes. Before the envelope's start the two documents
// agree byte for byte, and past its new end they differ by a constant shift,
// so the merge is exact however many splices come before the rows are
// wrapped again.
static void WrapMapNoteEdit(InputWrapMap* m, int a, int b, int insLen) {
    if (m->editWhole) {
        return;
    }
    if (!m->hasEdit) {
        m->hasEdit = true;
        m->editStart = a;
        m->editOldEnd = b;
        m->editNewEnd = a + insLen;
        return;
    }
    if (a < m->editStart) {
        m->editStart = a;
    }
    if (b > m->editNewEnd) {
        m->editOldEnd += b - m->editNewEnd;
        m->editNewEnd = b;
    }
    m->editNewEnd += insLen - (b - a);
}

// How many edits the highlighter log keeps before it gives up and asks for a
// whole-document update: past this many bytes of reconstructed text, a large
// document edited at many places is handed over whole instead.
static const int64_t kMaxHighlightBatchBytes = 64ll << 20;

// Whether `n` edits of the text, each with a copy of the text after it, take
// too many bytes.
static bool EditBatchIsTooBig(const InputState* s, int n) {
    return (int64_t)n * (int64_t)len(s->text) > kMaxHighlightBatchBytes;
}

static void HighlightLogClear(InputState* s) {
    VecClear(s->highlightEdits);
    VecClear(s->highlightRemoved);
    s->highlightWhole = false;
}

static void HighlightLogWhole(InputState* s) {
    HighlightLogClear(s);
    s->highlightWhole = true;
}

// on_text_changed's envelope for one splice of [a, b) into `insLen` bytes,
// called before the splice so the bytes it removes can be kept. Only while
// a highlighter is installed: nothing else reads the log.
static void HighlightLogEdit(InputState* s, int a, int b, int insLen) {
    if (!s->highlighter.update || s->highlightWhole) {
        return;
    }
    if (EditBatchIsTooBig(s, len(s->highlightEdits))) {
        HighlightLogWhole(s);
        return;
    }
    InputHighlightEdit e;
    e.edit = InputEdit{a, b, a + insLen};
    e.removedAt = len(s->highlightRemoved);
    e.removedLen = b - a;
    if (e.removedLen > 0) {
        VecAppendN(s->highlightRemoved, s->text.els + a, e.removedLen);
    }
    VecAppend(s->highlightEdits, e);
}

void InputDriveHighlighter(InputState* s, bool folding) {
    if (!s) {
        return;
    }
    Str text = InputValue(s);
    int n = len(s->highlightEdits);
    if (s->highlightWhole || n == 0 || EditBatchIsTooBig(s, n - 1)) {
        // update(None): the text as a whole, the first time a highlighter
        // sees it or when the log could not say what moved.
        InputEdit whole = {};
        whole.oldEndByte = -1;
        whole.newEndByte = len(text);
        s->highlighter.Update(&whole, text, folding);
    } else if (n == 1) {
        s->highlighter.Update(&s->highlightEdits[0].edit, text, folding);
    } else {
        // The text after each edit, from the last back: the one after the
        // last is the document, and undoing edit k -- its inserted bytes
        // back to the ones it removed -- is the text after edit k - 1.
        Arena* a = GetTempArena();
        auto* batch =
            (InputEditWithText*)Alloc(a, (int)sizeof(InputEditWithText) * n);
        if (batch) {
            batch[n - 1].edit = s->highlightEdits[n - 1].edit;
            batch[n - 1].text = text;
            for (int k = n - 1; k > 0; k--) {
                const InputHighlightEdit& e = s->highlightEdits[k];
                Str after = batch[k].text;
                int ins = e.edit.newEndByte - e.edit.startByte;
                int outLen = len(after) - ins + e.removedLen;
                char* buf = (char*)Alloc(a, outLen + 1);
                if (!buf) {
                    batch = nullptr;
                    break;
                }
                memcpy(buf, after.s, (size_t)e.edit.startByte);
                memcpy(buf + e.edit.startByte,
                       s->highlightRemoved.els + e.removedAt,
                       (size_t)e.removedLen);
                memcpy(buf + e.edit.startByte + e.removedLen,
                       after.s + e.edit.newEndByte,
                       (size_t)(len(after) - e.edit.newEndByte));
                buf[outLen] = 0;
                batch[k - 1].edit = s->highlightEdits[k - 1].edit;
                batch[k - 1].text = Str(buf, outLen);
            }
        }
        if (batch) {
            s->highlighter.UpdateBatch(batch, n, folding);
        } else {
            InputEdit whole = {};
            whole.oldEndByte = -1;
            whole.newEndByte = len(text);
            s->highlighter.Update(&whole, text, folding);
        }
    }
    InputSkipHighlighterEdits(s);
}

void InputSkipHighlighterEdits(InputState* s) {
    if (!s) {
        return;
    }
    HighlightLogClear(s);
    s->hasPendingEdit = false;
}

static void ScheduleSignatureHelpRefresh(InputState* s);

// Rope::replace, over the flat buffer.
static void TextSplice(InputState* s, int a, int b, Str ins) {
    int n = len(s->text);
    a = ClampI(a, 0, n);
    if (b > n) {
        b = n;
    }
    if (b < a) {
        b = a;
    }
    int insLen = len(ins) > 0 ? len(ins) : 0;
    int out = n - (b - a) + insLen;
    TextReserve(s, out);
    if (!s->text.els) {
        return;
    }
    VecClear(s->folds.pendingInitialFolds);
    InputDismissHover(s);
    ScheduleSignatureHelpRefresh(s);
    HighlightLogEdit(s, a, b, insLen);
    memmove(s->text.els + a + insLen, s->text.els + b, (size_t)(n - b));
    if (insLen > 0) {
        memcpy(s->text.els + a, ins.s, (size_t)insLen);
    }
    s->text.len = out;
    s->text.els[out] = 0;
    s->docVersion++;
    AdjustInlays(s->inlayHints, a, b, insLen);
    InputAdjustSnippets(s, {a, b}, insLen);
    InputAdjustBracketMatches(s, {a, b}, insLen);
    if (a == 0 && b == n) DropProspectiveWrap(s);
    WrapMapNoteEdit(&s->wrap, a, b, insLen);
    s->hasPendingEdit = true;
    InputDismissRename(s);
}

static void TextSet(InputState* s, Str v) {
    int n = len(v) > 0 ? len(v) : 0;
    TextReserve(s, n);
    if (!s->text.els) {
        return;
    }
    VecClear(s->folds.pendingInitialFolds);
    VecClear(s->bracketMatches.ranges);
    InputDismissHover(s);
    ScheduleSignatureHelpRefresh(s);
    if (n > 0) {
        memmove(s->text.els, v.s, (size_t)n);
    }
    s->text.len = n;
    s->text.els[n] = 0;
    s->docVersion++;
    s->wrap.editWhole = true;
    DropProspectiveWrap(s);
    ClearInlays(s, false);
    if (s->snippets) s->snippets->Clear();
    ScheduleInlays(s->inlayHints);
    HighlightLogWhole(s);
    s->hasPendingEdit = true;
    InputDismissRename(s);
}

// ─── mode ─────────────────────────────────────────────────────────────────

void LayoutModeSetRows(LayoutMode* m, int rows) {
    if (m->kind == LayoutModeKind::AutoGrow) {
        int lo = m->minRows > 0 ? m->minRows : 1;
        int hi = m->maxRows > 0 ? m->maxRows : rows;
        m->rows = rows < lo ? lo : (rows > hi ? hi : rows);
        return;
    }
    m->rows = rows;
}

void TextareaSetAutoGrow(InputState* s, int minRows, int maxRows) {
    // LayoutMode::auto_grow(min_rows, max_rows.max(min_rows)).
    s->mode.kind = LayoutModeKind::AutoGrow;
    s->mode.rows = minRows;
    s->mode.minRows = minRows;
    s->mode.maxRows = maxRows > minRows ? maxRows : minRows;
    UpdateAutoGrowRows(s);
}

void TextareaSetRows(InputState* s, int rows) {
    s->mode.rows = rows;
    if (s->mode.kind == LayoutModeKind::AutoGrow) {
        s->mode.minRows = std::min(rows, s->mode.minRows);
        s->mode.maxRows = rows;
    }
}

int LayoutModeRows(const LayoutMode& m) {
    return m.rows > 1 ? m.rows : 1; // "At least 1 row be return."
}

int LayoutModeMinRows(const LayoutMode& m) {
    if (m.kind != LayoutModeKind::AutoGrow) {
        return 1;
    }
    return m.minRows > 1 ? m.minRows : 1;
}

bool LayoutModeIsFolding(const LayoutMode& m) {
    return m.kind == LayoutModeKind::CodeEditor && m.folding;
}

bool LayoutModeIsActiveLineOnlyWhenFocused(const LayoutMode& m) {
    return m.kind == LayoutModeKind::CodeEditor && m.activeLineOnlyWhenFocused;
}

int InputFoldPlaceholderAt(const InputState* s, float x, float y) {
    if (!s) {
        return -1;
    }
    for (int i = 0; i < len(s->foldPlaceholders); i++) {
        const Bounds& b = s->foldPlaceholders[i].bounds;
        if (b.w <= 0 || b.h <= 0) {
            continue;
        }
        if (x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h) {
            return s->foldPlaceholders[i].line;
        }
    }
    return -1;
}

bool InputLastFoldBackground(const InputState* s, Bounds* out) {
    if (!s || !s->lastFoldBackgroundSet) {
        return false;
    }
    if (out) {
        *out = s->lastFoldBackground;
    }
    return true;
}

void InputSetFoldPlaceholderRenderer(InputState* s,
                                     FoldPlaceholderRenderer renderer) {
    if (!s) {
        return;
    }
    if (s->foldPlaceholder.drop && s->foldPlaceholder.data &&
        s->foldPlaceholder.data != renderer.data) {
        s->foldPlaceholder.drop(s->foldPlaceholder.data);
    }
    if (!renderer.render) {
        renderer.data = nullptr;
        renderer.drop = nullptr;
    }
    s->foldPlaceholder = renderer;
    if (s->focusWin) {
        AppInvalidate(s->focusWin);
    }
}

void InputSetFoldBackground(InputState* s, const Rgba* color) {
    if (!s) {
        return;
    }
    if (!color) {
        s->hasFoldBackground = false;
        s->foldBackground = {};
    } else {
        s->hasFoldBackground = true;
        s->foldBackground = *color;
    }
    if (s->focusWin) {
        AppInvalidate(s->focusWin);
    }
}

int InputFoldIconAt(const InputState* s, float x, float y) {
    if (!s) {
        return -1;
    }
    for (int i = 0; i < len(s->foldIcons); i++) {
        const Bounds& b = s->foldIcons[i].bounds;
        if (b.w <= 0 || b.h <= 0) {
            continue;
        }
        if (x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h) {
            return s->foldIcons[i].line;
        }
    }
    return -1;
}

void InputToggleFold(InputState* s, App* app, Window* win, int line) {
    if (!s || !LayoutModeIsFolding(s->mode)) {
        return;
    }
    FoldMapToggle(&s->folds, line);
    AppInvalidate(win);
    (void)app;
}

bool InputUnfoldAt(InputState* s, App* app, Window* win, RopePoint position) {
    if (!s || !LayoutModeIsFolding(s->mode)) {
        return false;
    }
    // position_to_offset then offset_to_point: the row of the position once
    // it has been clipped to the document, which is what a column past the
    // end of a line or a row past the last line resolve to.
    int offset = RopePointToOffset(InputValue(s), position);
    int line = InputOffsetToPoint(s, offset).row;
    // A fold hides start_line + 1 ..= end_line - 1, so a line is hidden
    // exactly when some folded range strictly contains it. The start lines
    // are gathered first: opening a fold takes it out of `folded`, which is
    // the list being walked.
    const Vec<FoldRange>& folded = s->folds.folded;
    int* covering =
        (int*)Alloc(GetTempArena(), (int)sizeof(int) * (len(folded) + 1));
    int nCovering = 0;
    for (int i = 0; i < len(folded); i++) {
        if (line > folded[i].startLine && line < folded[i].endLine) {
            covering[nCovering++] = folded[i].startLine;
        }
    }
    if (nCovering == 0) {
        return false;
    }
    for (int i = 0; i < nCovering; i++) {
        FoldMapSetFolded(&s->folds, covering[i], false);
    }
    AppInvalidate(win);
    (void)app;
    return true;
}

static void ApplyInitialFolds(FoldMap* m);

void InputSetFoldCandidates(InputState* s, const FoldRange* ranges, int n) {
    if (!s || !LayoutModeIsFolding(s->mode)) {
        return;
    }
    FoldMapSetCandidates(&s->folds, ranges, n);
    ApplyInitialFolds(&s->folds);
}

// ─── fold map (display_map/fold_map.rs) ───────────────────────────────────
//
const FoldRange* InputFoldCandidates(const InputState* s, int* count) {
    if (count) *count = s ? len(s->folds.candidates) : 0;
    return s ? s->folds.candidates.els : nullptr;
}

void InputSetFolding(InputState* s, App* app, Window* win, bool enabled) {
    if (!s || s->mode.kind != LayoutModeKind::CodeEditor) return;
    s->mode.folding = enabled;
    if (!enabled) FoldMapClearFolds(&s->folds);
    Notify(app, win);
}

void InputSetInitialFoldedLines(InputState* s, App* app, Window* win,
                                const int* lines, int count) {
    if (!s || !LayoutModeIsFolding(s->mode)) return;
    VecClear(s->folds.pendingInitialFolds);
    int total = InputLinesLen(s);
    for (int i = 0; lines && i < count; i++) {
        int line = lines[i];
        if (line >= 0 && line < total) {
            VecAppend(s->folds.pendingInitialFolds, line);
        }
    }
    ApplyInitialFolds(&s->folds);
    Notify(app, win);
}

bool InputSetFolded(InputState* s, App* app, Window* win, int startLine,
                    bool folded) {
    if (!s || !LayoutModeIsFolding(s->mode) ||
        !FoldMapIsCandidate(&s->folds, startLine))
        return false;
    FoldMapSetFolded(&s->folds, startLine, folded);
    Notify(app, win);
    return true;
}

void InputFoldAll(InputState* s, App* app, Window* win) {
    if (!s || !LayoutModeIsFolding(s->mode)) return;
    Vec<int> lines;
    for (const FoldRange& range : s->folds.candidates)
        VecAppend(lines, range.startLine);
    FoldMapSetFoldedLines(&s->folds, lines.els, len(lines));
    Notify(app, win);
}

void InputUnfoldAll(InputState* s, App* app, Window* win) {
    if (!s || !LayoutModeIsFolding(s->mode)) return;
    FoldMapClearFolds(&s->folds);
    Notify(app, win);
}

void InputFoldAtLevel(InputState* s, App* app, Window* win, int level) {
    if (!s || !LayoutModeIsFolding(s->mode)) return;
    Vec<int> ends;
    Vec<int> lines;
    for (const FoldRange& range : s->folds.candidates) {
        while (len(ends) > 0 && ends[len(ends) - 1] < range.endLine)
            VecRemoveAt(ends, len(ends) - 1);
        if (len(ends) + 1 == level) VecAppend(lines, range.startLine);
        VecAppend(ends, range.endLine);
    }
    FoldMapSetFoldedLines(&s->folds, lines.els, len(lines));
    Notify(app, win);
}

// The projection that hides folded lines. Rust folds wrap rows; the rows here
// are logical lines, so this maps line <-> display row. See the header for
// why the two differ.

// The index of the range starting at `line`, or -1.
static int FoldFindAt(const Vec<FoldRange>& v, int line) {
    int lo = 0;
    int hi = len(v);
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (v[mid].startLine < line) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo < len(v) && v[lo].startLine == line ? lo : -1;
}

static void FoldRemoveAt(Vec<FoldRange>* v, int ix) {
    for (int i = ix; i + 1 < len(v); i++) {
        (*v)[i] = (*v)[i + 1];
    }
    v->len--;
}

// Sorted by startLine. An insertion sort: a document's candidate list is
// short and arrives nearly sorted, since the scanner walks it in order.
static void FoldSort(Vec<FoldRange>* v) {
    for (int i = 1; i < len(v); i++) {
        FoldRange cur = (*v)[i];
        int j = i - 1;
        for (; j >= 0 && (*v)[j].startLine > cur.startLine; j--) {
            (*v)[j + 1] = (*v)[j];
        }
        (*v)[j + 1] = cur;
    }
}

// dedup_by_key(start_line): of ranges sharing a start line, the first wins.
// Rust's tree walk emits the outermost node first, so the first is the widest
// fold at that line, which is the one worth offering.
static void FoldDedup(Vec<FoldRange>* v) {
    int out = 0;
    for (int i = 0; i < len(v); i++) {
        if (out > 0 && (*v)[out - 1].startLine == (*v)[i].startLine) {
            continue;
        }
        (*v)[out++] = (*v)[i];
    }
    v->len = out;
}

static void ApplyInitialFolds(FoldMap* m) {
    int pending = 0;
    int previous = len(m->folded);
    for (int line : m->pendingInitialFolds) {
        int candidate = FoldFindAt(m->candidates, line);
        if (candidate < 0) {
            m->pendingInitialFolds[pending++] = line;
        } else {
            VecAppend(m->folded, m->candidates[candidate]);
        }
    }
    m->pendingInitialFolds.len = pending;
    if (len(m->folded) == previous) return;
    FoldSort(&m->folded);
    FoldDedup(&m->folded);
    if (len(m->folded) != previous) {
        m->needsRebuild = true;
        m->version++;
    }
}

void FoldMapSetCandidates(FoldMap* m, const FoldRange* ranges, int n) {
    if (!m) {
        return;
    }
    VecClear(m->candidates);
    for (int i = 0; i < n; i++) {
        if (ranges[i].startLine <= ranges[i].endLine) {
            VecAppend(m->candidates, ranges[i]);
        }
    }
    FoldSort(&m->candidates);
    FoldDedup(&m->candidates);
    // Each folded range follows its candidate, or opens without one.
    bool changed = false;
    for (int i = len(m->folded) - 1; i >= 0; i--) {
        int at = FoldFindAt(m->candidates, m->folded[i].startLine);
        if (at < 0) {
            FoldRemoveAt(&m->folded, i);
            changed = true;
        } else if (m->folded[i].endLine != m->candidates[at].endLine) {
            m->folded[i] = m->candidates[at];
            changed = true;
        }
    }
    if (changed) {
        m->needsRebuild = true;
        m->version++;
    }
}

void FoldMapSetFolded(FoldMap* m, int startLine, bool folded) {
    if (!m) {
        return;
    }
    if (folded) {
        int ix = FoldFindAt(m->candidates, startLine);
        if (ix < 0 || FoldFindAt(m->folded, startLine) >= 0) {
            return;
        }
        VecAppend(m->folded, m->candidates[ix]);
        FoldSort(&m->folded);
        m->version++;
        m->needsRebuild = true;
        return;
    }
    int ix = FoldFindAt(m->folded, startLine);
    if (ix >= 0) {
        FoldRemoveAt(&m->folded, ix);
        m->version++;
        m->needsRebuild = true;
    }
}

void FoldMapSetFoldedLines(FoldMap* m, const int* starts, int count) {
    if (!m) return;
    VecClear(m->pendingInitialFolds);
    if (!starts || count <= 0) {
        FoldMapClearFolds(m);
        return;
    }
    Vec<int> sorted;
    for (int i = 1; i < count; i++) {
        if (starts[i] >= starts[i - 1]) continue;
        for (int j = 0; j < count; j++) VecAppend(sorted, starts[j]);
        qsort(sorted.els, (size_t)count, sizeof(int),
              [](const void* a, const void* b) {
                  int lhs = *(const int*)a;
                  int rhs = *(const int*)b;
                  return (lhs > rhs) - (lhs < rhs);
              });
        starts = sorted.els;
        break;
    }
    Vec<FoldRange> folded;
    int at = 0;
    for (const FoldRange& candidate : m->candidates) {
        while (at < count && starts[at] < candidate.startLine) at++;
        if (at == count) break;
        if (starts[at] == candidate.startLine) VecAppend(folded, candidate);
    }
    if (len(folded) != len(m->folded) ||
        (len(folded) > 0 && memcmp(folded.els, m->folded.els,
                                   sizeof(FoldRange) * (size_t)len(folded)))) {
        m->folded = std::move(folded);
        m->needsRebuild = true;
        m->version++;
    }
}

void FoldMapInsertFolds(FoldMap* m, const FoldRange* ranges, int n) {
    if (!m || n <= 0) return;
    Vec<FoldRange> inserted;
    for (int i = 0; i < n; i++) VecAppend(inserted, ranges[i]);
    FoldSort(&inserted);
    FoldDedup(&inserted);
    for (Vec<FoldRange>* list : {&m->candidates, &m->folded}) {
        // Both are in order. An inserted range leads its start line.
        Vec<FoldRange> merged;
        int at = 0;
        for (const FoldRange& range : inserted) {
            while (at < len(*list) && (*list)[at].startLine < range.startLine) {
                VecAppend(merged, (*list)[at++]);
            }
            VecAppend(merged, range);
            while (at < len(*list) && (*list)[at].startLine == range
                                                                   .startLine) {
                at++;
            }
        }
        while (at < len(*list)) VecAppend(merged, (*list)[at++]);
        *list = std::move(merged);
    }
    m->needsRebuild = true;
    m->version++;
}

void FoldMapToggle(FoldMap* m, int startLine) {
    FoldMapSetFolded(m, startLine, !FoldMapIsFolded(m, startLine));
}

bool FoldMapIsFolded(const FoldMap* m, int startLine) {
    return m && FoldFindAt(m->folded, startLine) >= 0;
}

bool FoldMapIsCandidate(const FoldMap* m, int startLine) {
    return m && FoldFindAt(m->candidates, startLine) >= 0;
}

void FoldMapClearFolds(FoldMap* m) {
    if (!m) return;
    VecClear(m->pendingInitialFolds);
    if (len(m->folded) > 0) {
        VecClear(m->folded);
        m->version++;
        m->needsRebuild = true;
    }
}

// A range that overlaps the edited lines describes text that is no longer
// there; one below the edit keeps its shape and only moves.
static void FoldShiftForEdit(Vec<FoldRange>* v, int editStartLine,
                             int editEndLine, int lineDelta) {
    for (int i = len(v) - 1; i >= 0; i--) {
        const FoldRange& r = (*v)[i];
        if (r.startLine <= editEndLine && r.endLine >= editStartLine) {
            FoldRemoveAt(v, i);
        }
    }
    if (lineDelta == 0) {
        return;
    }
    for (int i = 0; i < len(v); i++) {
        FoldRange& r = (*v)[i];
        if (r.startLine > editEndLine) {
            r.startLine = r.startLine + lineDelta;
            r.endLine = r.endLine + lineDelta;
            if (r.startLine < 0) {
                r.startLine = 0;
            }
            if (r.endLine < 0) {
                r.endLine = 0;
            }
        }
    }
}

void FoldMapAdjustForEdit(FoldMap* m, int editStartLine, int editEndLine,
                          int lineDelta) {
    if (!m || (len(m->folded) == 0 && len(m->candidates) == 0)) {
        return;
    }
    if (len(m->folded)) m->version++;
    FoldShiftForEdit(&m->folded, editStartLine, editEndLine, lineDelta);
    FoldShiftForEdit(&m->candidates, editStartLine, editEndLine, lineDelta);
    m->needsRebuild = true;
}

void FoldMapRebuild(FoldMap* m, int lineCount) {
    if (!m) {
        return;
    }
    if (lineCount < 0) {
        lineCount = 0;
    }
    if (!m->needsRebuild && lineCount == m->cachedLineCount) {
        return;
    }
    m->needsRebuild = false;
    // With nothing folded the projection is the identity and there are no
    // runs; every reader below answers from `cachedLineCount` in that case.
    if (len(m->folded) == 0) {
        m->cachedLineCount = lineCount;
        VecClear(m->hidden);
        m->totalHidden = 0;
        return;
    }
    // Which lines a closed fold hides: the ones *between* its ends. Both the
    // line the fold starts on and the one it ends on stay on screen, so a
    // folded block reads as its opening line and its closing brace.
    int n = len(m->folded);
    auto* ranges =
        (Selection*)Alloc(GetTempArena(), n * (int)sizeof(Selection));
    if (!ranges) {
        return;
    }
    for (int i = 0; i < n; i++) {
        ranges[i] = Selection{m->folded[i].startLine + 1, m->folded[i].endLine};
    }
    FoldMapSetHiddenRows(m, lineCount, ranges, n);
}

// set_hidden_rows: install the projection for `lineCount` lines with
// `ranges` hidden, merging overlapping and adjacent ranges.
void FoldMapSetHiddenRows(FoldMap* m, int lineCount, Selection* ranges, int n) {
    // Sorted by start; the folds arrive that way already, so this is a walk.
    for (int i = 1; i < n; i++) {
        Selection r = ranges[i];
        int j = i;
        while (j > 0 && ranges[j - 1].start > r.start) {
            ranges[j] = ranges[j - 1];
            j--;
        }
        ranges[j] = r;
    }
    m->cachedLineCount = lineCount;
    VecClear(m->hidden);
    m->totalHidden = 0;
    for (int i = 0; i < n; i++) {
        int start = ranges[i].start < 0 ? 0 : ranges[i].start;
        int end = ranges[i].end < lineCount ? ranges[i].end : lineCount;
        if (end <= start) {
            continue;
        }
        if (len(m->hidden) > 0) {
            FoldHiddenRows& last = m->hidden[len(m->hidden) - 1];
            if (start <= last.end) {
                if (end > last.end) {
                    m->totalHidden += end - last.end;
                    last.end = end;
                }
                continue;
            }
        }
        FoldHiddenRows run;
        run.start = start;
        run.end = end;
        run.hiddenBefore = m->totalHidden;
        VecAppend(m->hidden, run);
        m->totalHidden += end - start;
    }
}

// partition_point(|run| run.end <= line): the first run that ends after it.
static int FoldRunAfter(const FoldMap* m, int line) {
    int lo = 0, hi = len(m->hidden);
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (m->hidden[mid].end <= line) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

// hidden_before: how many lines the runs before `index` hide.
static int FoldHiddenBefore(const FoldMap* m, int index) {
    return index < len(m->hidden) ? m->hidden[index].hiddenBefore
                                  : m->totalHidden;
}

int FoldMapDisplayRowCount(const FoldMap* m) {
    if (!m || len(m->folded) == 0) {
        return m ? m->cachedLineCount : 0;
    }
    return m->cachedLineCount - m->totalHidden;
}

int FoldMapDisplayRow(const FoldMap* m, int line) {
    if (!m || len(m->folded) == 0) {
        return (m && line >= 0 && line < m->cachedLineCount) ? line : -1;
    }
    if (line < 0 || line >= m->cachedLineCount) {
        return -1;
    }
    int ix = FoldRunAfter(m, line);
    if (ix < len(m->hidden) && m->hidden[ix].start <= line) {
        return -1;
    }
    return line - FoldHiddenBefore(m, ix);
}

int FoldMapLineAt(const FoldMap* m, int displayRow) {
    if (!m || len(m->folded) == 0) {
        return (m && displayRow >= 0 && displayRow < m->cachedLineCount)
                   ? displayRow
                   : -1;
    }
    if (displayRow < 0 || displayRow >= FoldMapDisplayRowCount(m)) {
        return -1;
    }
    // partition_point(|run| run.display_start() <= display_row)
    int lo = 0, hi = len(m->hidden);
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        const FoldHiddenRows& run = m->hidden[mid];
        if (run.start - run.hiddenBefore <= displayRow) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return displayRow + FoldHiddenBefore(m, lo);
}

bool FoldMapLineHidden(const FoldMap* m, int line) {
    return m && len(m->folded) > 0 && FoldMapDisplayRow(m, line) < 0;
}

int FoldMapNearestVisibleLine(const FoldMap* m, int line) {
    if (!FoldMapLineHidden(m, line)) {
        return line;
    }
    if (line < 0) {
        return 0;
    }
    // Hidden means something above it is folded, so the line the fold starts
    // on is both visible and the row the hidden text now reads as: the last
    // visible line before the run, or before the end for a line past it.
    int at = line;
    if (at >= m->cachedLineCount) {
        at = m->cachedLineCount - 1;
        if (!FoldMapLineHidden(m, at)) {
            return at < 0 ? 0 : at;
        }
    }
    int ix = FoldRunAfter(m, at);
    int before = ix < len(m->hidden) ? m->hidden[ix].start - 1 : at;
    return before < 0 ? 0 : before;
}

bool InputIsMultiLine(const InputState* s) {
    // kind.rs MULTI_LINE. The kind decides this, not the layout: an
    // auto-growing textarea capped at one row is still multi-line.
    return s->kind != InputKind::Input;
}

bool InputIsSingleLine(const InputState* s) {
    return !InputIsMultiLine(s);
}

static bool InputHasSelection(const InputState* s) {
    if (!s->selectedRange.IsEmpty()) {
        return true;
    }
    for (int i = 0; i < len(s->extraCursors); i++) {
        if (!s->extraCursors[i].range.IsEmpty()) {
            return true;
        }
    }
    return false;
}

// Any non-empty cursor may leave the field unless its value is masked.
bool InputIsCopyable(const InputState* s) {
    return s && !s->masked && InputHasSelection(s);
}

bool InputIsEditable(const InputState* s) {
    return !s->disabled && !s->readonly;
}

void InputSetEditability(InputState* s, bool disabled, bool readonly) {
    if (!s) return;
    s->disabled = disabled;
    s->readonly = readonly;
    UndoSetEnabled(&s->undo, InputIsEditable(s));
    // A locked editor keeps no tab stops to go back to, and renames nothing.
    InputFollowSnippets(s);
    if (!InputIsEditable(s)) InputCloseRename(s);
}

// ─── cursor and selection ─────────────────────────────────────────────────

int InputCursor(const InputState* s) {
    return s->selectionReversed ? s->selectedRange.start : s->selectedRange.end;
}

int InputContextMenuOffset(const InputState* s) {
    return s ? s->contextMenuOffset : -1;
}

bool InputContextMenuHit(const InputState* s, InputHit* out) {
    if (!s || !out || !s->hasContextMenuHit) return false;
    *out = s->contextMenuHit;
    return true;
}

// RopeExt::offset_to_position: the row, and the column counted in
// characters rather than bytes.
RopePoint InputCursorPosition(const InputState* s) {
    RopePoint p = InputOffsetToPoint(s, InputCursor(s));
    Str line = InputSliceLine(s, p.row);
    int n = p.column < len(line) ? p.column : len(line);
    p.column = n > 0 ? Utf8CharCount(Str(line.s, n)) : 0;
    return p;
}

Str InputSelectedValue(const InputState* s) {
    Str t = InputValue(s);
    Selection r = s->selectedRange;
    if (r.IsEmpty() || r.start < 0 || r.end > len(t)) {
        return {};
    }
    return Str(t.s + r.start, r.end - r.start);
}

Str InputUnmaskValue(Arena* a, const InputState* s) {
    return MaskUnapply(a, s->maskPattern, InputValue(s));
}

static int InputCursorBoundary(const InputState* s, int offset, Bias bias) {
    Str t = InputValue(s);
    offset = RopeClipOffset(t, offset, bias);
    offset = InputTokenBoundary(s, offset, bias);
    if (offset > 0 && offset < len(t) && t.s[offset - 1] == '\r' &&
        t.s[offset] == '\n') {
        return bias == Bias::Left ? offset - 1 : offset + 1;
    }
    return offset;
}

int InputPreviousBoundary(const InputState* s, int offset) {
    return InputCursorBoundary(
        s, TextPreviousGraphemeBoundary(InputValue(s), offset), Bias::Left);
}

int InputNextBoundary(const InputState* s, int offset) {
    return InputCursorBoundary(
        s, TextNextGraphemeBoundary(InputValue(s), offset), Bias::Right);
}

// The visual row the caret is on, as a range of the logical line holding it:
// `display_map.line(row).wrapped_lines[wrap_point.local_row]`, the wrap
// point taken with the caret's affinity. False when the field does not wrap
// as a code editor, which is what leaves Home and End on the logical line.
static bool WrappedRowOfCaret(const InputState* s, Window* win, int line,
                              int rel, int* outLo, int* outHi) {
    // `soft_wrap && is_code_editor()`: a plain textarea keeps the logical
    // line even when it wraps, which is what Rust gates this on.
    if (s->kind != InputKind::Editor ||
        !WrapMapOf(s, win ? &win->paint : nullptr)) {
        return false;
    }
    const int* starts = nullptr;
    int nRows = InputWrapRows(s, line, &starts, nullptr);
    int k = WrapRowOfOffset(starts, nRows, rel, s->cursorLineEndAffinity);
    *outLo = starts[k];
    *outHi = k + 1 < nRows ? starts[k + 1] : len(InputSliceLine(s, line));
    return true;
}

int InputStartOfLine(const InputState* s, Window* win) {
    if (InputIsSingleLine(s)) {
        return 0;
    }
    Str t = InputValue(s);
    int cursor = InputCursor(s);
    int row = RopeOffsetToPoint(t, cursor).row;
    int start = RopeLineStartOffset(t, row);
    // The first press goes to the visual row's start; a second one, with the
    // caret already there, carries on to the logical line's.
    int lo = 0, hi = 0;
    if (WrappedRowOfCaret(s, win, row, cursor - start, &lo, &hi) &&
        cursor != start + lo) {
        return start + lo;
    }
    return start;
}

int InputEndOfLine(const InputState* s, Window* win) {
    Str t = InputValue(s);
    if (InputIsSingleLine(s)) {
        return len(t);
    }
    int cursor = InputCursor(s);
    int row = RopeOffsetToPoint(t, cursor).row;
    int start = RopeLineStartOffset(t, row);
    int lo = 0, hi = 0;
    if (WrappedRowOfCaret(s, win, row, cursor - start, &lo, &hi) &&
        cursor != start + hi) {
        return start + hi;
    }
    return RopeLineEndOffset(t, row);
}

// previous_start_of_word / next_end_of_word. Rust asks
// unicode-segmentation for the word bounds and takes the nearest one whose
// text is not all whitespace; the same answer falls out of walking the
// character classes text_boundary.rs already sorts characters into.
int InputPreviousStartOfWordAt(const InputState* s, int offset) {
    if (s->masked) {
        // Every character shows as the same bullet, so there are no word
        // boundaries on screen to move or delete by: the word is the whole
        // of it.
        return 0;
    }
    Str t = InputValue(s);
    int off = RopeClipOffset(t, offset, Bias::Left);
    while (off > 0) {
        int prev = Utf8Prev(t, off);
        uint32_t c = 0;
        Utf8At(t, prev, &c);
        CharKind k = CharKindOf(c);
        if (k != CharKind::Whitespace && k != CharKind::Newline) {
            break;
        }
        off = prev;
    }
    if (off <= 0) {
        return 0;
    }
    uint32_t first = 0;
    Utf8At(t, Utf8Prev(t, off), &first);
    CharKind kind = CharKindOf(first);
    while (off > 0) {
        int prev = Utf8Prev(t, off);
        uint32_t c = 0;
        Utf8At(t, prev, &c);
        if (CharKindOf(c) != kind) {
            break;
        }
        off = prev;
    }
    return InputTokenBoundary(s, off, Bias::Left);
}

int InputPreviousStartOfWord(const InputState* s) {
    return InputPreviousStartOfWordAt(s, s->selectedRange.start);
}

int InputNextEndOfWordAt(const InputState* s, int offset) {
    Str t = InputValue(s);
    if (s->masked) {
        // See InputPreviousStartOfWord.
        return len(t);
    }
    int off = RopeClipOffset(t, offset, Bias::Left);
    while (off < len(t)) {
        uint32_t c = 0;
        int n = Utf8At(t, off, &c);
        CharKind k = CharKindOf(c);
        if (k != CharKind::Whitespace && k != CharKind::Newline) {
            break;
        }
        off += n;
    }
    if (off >= len(t)) {
        return len(t);
    }
    uint32_t first = 0;
    Utf8At(t, off, &first);
    CharKind kind = CharKindOf(first);
    while (off < len(t)) {
        uint32_t c = 0;
        int n = Utf8At(t, off, &c);
        if (CharKindOf(c) != kind) {
            break;
        }
        off += n;
    }
    return InputTokenBoundary(s, off, Bias::Right);
}

// state.rs next_word_delete_end_at. Keep a CRLF together and stop a
// run of horizontal whitespace at the next line break.
int InputNextWordDeleteEndAt(const InputState* s, int offset,
                             bool stopAtWhitespace) {
    if (stopAtWhitespace && !s->masked) {
        Str text = InputValue(s);
        int start = RopeClipOffset(text, offset, Bias::Left);
        if (start < len(text)) {
            uint32_t cp = 0;
            int end = start + Utf8At(text, start, &cp);
            if (cp == '\r' || cp == '\n') {
                if (cp == '\r' && end < len(text) && text.s[end] == '\n') {
                    end++;
                }
                return end;
            }
            if (IsUnicodeWhitespace(cp)) {
                while (end < len(text)) {
                    int n = Utf8At(text, end, &cp);
                    if (cp == '\r' || cp == '\n' || !IsUnicodeWhitespace(cp)) {
                        break;
                    }
                    end += n;
                }
                return InputTokenBoundary(s, end, Bias::Right);
            }
        }
    }
    return InputNextEndOfWordAt(s, offset);
}

int InputNextEndOfWord(const InputState* s) {
    return InputNextEndOfWordAt(s, InputCursor(s));
}

static void Notify(App* app, Window* win) {
    if (win) {
        AppInvalidate(win);
    }
    (void)app;
}

static void Emit(InputState* s, App* app, Window* win, InputEvent ev) {
    if (!s->emitEvents) return;
    if (s->renameEditor) InputRenameFieldEvent(s->renameEditor, s, ev);
    if (s->onSuggestionEvent.IsValid()) {
        ListenerCall(app, win, s->onSuggestionEvent, &ev);
    }
    if (s->onChange.IsValid()) ListenerCall(app, win, s->onChange, &ev);
}

static void EditBatchClear(InputState* s) {
    VecClear(s->lastInputEdits);
    VecClear(s->lastInputEditBytes);
}

static void EditBatchPush(InputState* s, InputEdit edit) {
    if (!s->emitEvents && !s->holdEditBatch) {
        return;
    }
    Str text = InputValue(s);
    InputEditSnapshot snap;
    snap.edit = edit;
    snap.textOff = len(s->lastInputEditBytes);
    snap.textLen = len(text);
    if (snap.textLen > 0) {
        VecAppendN(s->lastInputEditBytes, text.s, snap.textLen);
    }
    VecAppend(s->lastInputEditBytes, '\0');
    VecAppend(s->lastInputEdits, snap);
}

// emit_change. A composition still holding its original text reports one
// replacement of that whole document. The edits event goes out first.
static void EmitEditsAndChange(InputState* s, App* app, Window* win) {
    if (!s->emitEvents) {
        return;
    }
    if (s->imeHaveOriginal) {
        Str original = s->imeOriginal;
        s->imeOriginal = {};
        s->imeHaveOriginal = false;
        Str old = original.s ? original : StrL("");
        InputEdit full =
            InputEdit::New(old, Selection{0, len(old)}, InputValue(s));
        StrFree(original);
        EditBatchClear(s);
        EditBatchPush(s, full);
    }
    if (s->onEdits.IsValid()) {
        InputEditsEvent ev;
        ev.edits = s->lastInputEdits.els;
        ev.count = len(s->lastInputEdits);
        ev.bytes = s->lastInputEditBytes.els;
        ListenerCall(app, win, s->onEdits, &ev);
    }
    Emit(s, app, win, InputEvent{InputEventKind::Change});
}

int InputLastEditCount(const InputState* s) {
    return s ? len(s->lastInputEdits) : 0;
}

const InputEditSnapshot* InputLastEditAt(const InputState* s, int index) {
    if (!s || index < 0 || index >= len(s->lastInputEdits)) {
        return nullptr;
    }
    return &s->lastInputEdits[index];
}

Str InputLastEditText(const InputState* s, int index) {
    const InputEditSnapshot* snap = InputLastEditAt(s, index);
    if (!snap || !s->lastInputEditBytes.els) {
        return {};
    }
    return Str(s->lastInputEditBytes.els + snap->textOff, snap->textLen);
}

// pause_blink_cursor: solid while the user is doing something, so the caret
// never blinks out under their hands.
static void PauseBlink(InputState* s, App* app, Window* win) {
    if (win) {
        BlinkPause(app, win, &s->blink);
    }
}

// update_preferred_column. Rust remembers the measured x as well and falls
// back to the column; without a display map there is only the column.
static void UpdatePreferredColumn(InputState* s) {
    s->preferredColumn = RopeOffsetToPoint(InputValue(s), InputCursor(s))
                             .column;
    // The x a display-row walk aims at only survives the walk, so any other
    // move drops it. MoveVertical puts its own back afterwards.
    s->preferredX = -1;
}

// RIGHT_MARGIN: how much of the run stays visible past the caret when the
// field scrolls sideways to reach it.
static const float kInputRightMargin = 5.f;

// BOTTOM_MARGIN_ROWS: the default trailing space and the default
// cursor-surrounding clearance, in line-heights.
static const int kBottomMarginRows = 3;

// element.rs MIN_LINE_NUMBER_DIGITS / MAX_LINE_NUMBER_DIGITS /
// MAX_DISPLAYED_LINE_NUMBER.
const int kMinLineNumberDigits = 3;
const int kMaxLineNumberDigits = 9;
const int kMaxDisplayedLineNumber = 999999999;

int InputLineNumberLen(int totalLines) {
    int digits = 1;
    for (int n = totalLines < 1 ? 1 : totalLines; n >= 10; n /= 10) {
        digits++;
    }
    return digits < kMinLineNumberDigits   ? kMinLineNumberDigits
           : digits > kMaxLineNumberDigits ? kMaxLineNumberDigits
                                           : digits;
}

int InputDisplayedLineNumber(int number) {
    return number > kMaxDisplayedLineNumber ? kMaxDisplayedLineNumber : number;
}

float InputLineNumberWidth(const InputState* s) {
    if (!s || s->lastBounds.w <= 0 || InputIsSingleLine(s)) {
        return 0;
    }
    return s->gutterLaneW + s->gutterGap;
}

static double InputClampVerticalScrollOffsetF64(double scroll,
                                                double scrollHeight,
                                                float viewportH) {
    double most = scrollHeight - viewportH;
    if (most < 0) {
        most = 0;
    }
    if (scroll < 0) {
        return 0;
    }
    if (scroll > most) {
        return most;
    }
    return scroll;
}

float InputClampVerticalScrollOffset(float scroll, float scrollHeight,
                                     float viewportH) {
    return (float)InputClampVerticalScrollOffsetF64(scroll, scrollHeight,
                                                    viewportH);
}

float InputEmptyBottomHeight(bool isCodeEditor, int overrideRows,
                             float viewportH, float lineH) {
    if (!isCodeEditor) {
        return 0;
    }
    if (overrideRows >= 0) {
        return (float)overrideRows * lineH;
    }
    float half = viewportH * 0.5f;
    float floor = (float)kBottomMarginRows * lineH;
    return half > floor ? half : floor;
}

float InputCursorSurroundingPadding(bool isAutoGrow, int overrideLines,
                                    int visibleLines, float lineH) {
    if (isAutoGrow) {
        return lineH;
    }
    float raw;
    if (overrideLines >= 0) {
        raw = (float)overrideLines * lineH;
    } else if (visibleLines < kBottomMarginRows * 8) {
        raw = lineH;
    } else {
        raw = (float)kBottomMarginRows * lineH;
    }
    float half = (float)visibleLines * lineH * 0.5f;
    return raw < half ? raw : half;
}

// reveal_row, positive-down. Rust clamps a negative-down offset into
// [top - rowTop, viewH - bottom - rowTop] and then to <= 0.
static double InputRevealRowF64(double scrollY, double rowTop, float lineH,
                                float viewH, float edge) {
    if (!(viewH > 0)) {
        return scrollY < 0 ? 0 : scrollY;
    }
    float rowH = lineH < viewH ? lineH : viewH;
    if (rowH < 0) {
        rowH = 0;
    }
    float bottom = edge > rowH ? edge : rowH;
    if (bottom > viewH) {
        bottom = viewH;
    }
    float room = viewH - bottom;
    if (room < 0) {
        room = 0;
    }
    float top = edge < room ? edge : room;
    double lo = rowTop - (viewH - bottom);
    double hi = rowTop - top;
    if (scrollY < lo) {
        scrollY = lo;
    }
    if (scrollY > hi) {
        scrollY = hi;
    }
    if (scrollY < 0) {
        scrollY = 0;
    }
    return scrollY;
}

float InputRevealRow(float scrollY, float rowTop, float lineH, float viewH,
                     float edge) {
    return (float)InputRevealRowF64(scrollY, rowTop, lineH, viewH, edge);
}

// Document y of `offset`: the visible line's start, plus the soft-wrap row
// the caret is on. A folded line is the fold header (this fold map is
// line-level, so it has no wrap-row hidden runs to project through).
// line_end_affinity_at: only the live caret carries the affinity.
static double InputOffsetDisplayY(const InputState* s, int offset,
                                  float lineH) {
    if (!s || lineH <= 0) {
        return 0;
    }
    int row = RopeOffsetToPoint(InputValue(s), offset).row;
    if (FoldMapLineHidden(&s->folds, row)) {
        row = FoldMapNearestVisibleLine(&s->folds, row);
        return DisplayRowDocY(s, row, lineH) +
               SpacerRowsAboveLine(s, row) * lineH;
    }
    double y =
        DisplayRowDocY(s, row, lineH) + SpacerRowsAboveLine(s, row) * lineH;
    // Read the rows the last layout stored. Catching the map up here would
    // rewrap during the edit, before the frame that owns the new width.
    const InputWrapMap* m = &s->wrap;
    if (!s->softWrap || !m->valid || m->width <= 0 || row < 0 ||
        row >= m->tree.LineCount()) {
        return y;
    }
    const InputWrapLine& item = *m->tree.Line(row);
    if (item.nRows > 1 && item.starts) {
        bool affinity = offset == InputCursor(s) && s->cursorLineEndAffinity;
        int lineStart = RopeLineStartOffset(InputValue(s), row);
        int local = offset - lineStart;
        if (local < 0) {
            local = 0;
        }
        y += (double)WrapRowOfOffset(item.starts, item.nRows, local, affinity) *
             lineH;
    }
    return y;
}

static float InputLayoutCursorEdge(const InputState* s, float lineH,
                                   float viewH) {
    int visible = lineH > 0 ? (int)(viewH / lineH) : 0;
    bool autoGrow = s->mode.kind == LayoutModeKind::AutoGrow;
    return InputCursorSurroundingPadding(autoGrow, s->cursorSurroundingLines,
                                         visible, lineH);
}

static bool InputRangeIsWholeText(const InputState* s) {
    int n = len(InputValue(s));
    return s->selectedRange.end - s->selectedRange.start == n;
}

static void InputClampScrollY(InputState* s, float viewH) {
    double mostY = s->contentH - viewH;
    if (mostY < 0) {
        mostY = 0;
    }
    if (s->scrollY > mostY) {
        s->scrollY = mostY;
    }
    if (s->scrollY < 0) {
        s->scrollY = 0;
    }
}

bool InputRevealCaretOnResize(InputState* s, float newViewW, float newViewH,
                              float lineH) {
    if (!s) {
        return false;
    }
    if (s->hasDeferredScroll) {
        s->resizeRevealOwned = false;
        return false;
    }
    if (lineH <= 0) {
        lineH = s->lastLineH > 0 ? s->lastLineH : kInputLineH;
    }
    bool resized = s->caretGeomValid && (newViewW != s->caretGeomViewW ||
                                         newViewH != s->caretGeomViewH ||
                                         lineH != s->caretGeomLineH);
    if (!resized) {
        return false;
    }
    bool revealed = false;
    if (s->focused && !s->autoScroll.IsActive() && newViewH > 0 &&
        !InputRangeIsWholeText(s)) {
        bool same = s->scrollX == s->caretGeomScrollX &&
                    s->scrollY == s->caretGeomScrollY;
        bool visible = false;
        if (!s->resizeRevealOwned) {
            double top = s->caretGeomY - s->scrollY;
            float left = s->caretGeomX - s->scrollX;
            visible = top >= 0 && top + s->caretGeomH <= s->caretGeomViewH &&
                      left >= 0 && left + s->caretGeomW <= s->caretGeomViewW;
        }
        if (s->resizeRevealOwned ? same : visible) {
            double y = InputOffsetDisplayY(s, InputCursor(s), lineH);
            float edge = InputLayoutCursorEdge(s, lineH, newViewH);
            float wasX = s->scrollX;
            s->scrollY =
                InputRevealRowF64(s->scrollY, y, lineH, newViewH, edge);
            InputClampScrollY(s, newViewH);
            s->scrollX = wasX;
            s->caretGeomScrollX = s->scrollX;
            s->caretGeomScrollY = s->scrollY;
            s->caretGeomViewW = newViewW;
            s->caretGeomViewH = newViewH;
            s->caretGeomLineH = lineH;
            revealed = true;
        }
    }
    s->resizeRevealOwned = revealed;
    return revealed;
}

void InputRememberCaretGeometry(InputState* s) {
    if (!s) {
        return;
    }
    float lineH = s->lastLineH > 0 ? s->lastLineH : kInputLineH;
    float caretH = 0.85f * lineH;
    double docY = InputOffsetDisplayY(s, InputCursor(s), lineH);
    s->caretGeomX = s->caretX;
    s->caretGeomY = docY + (lineH - caretH) * 0.5f;
    s->caretGeomW = base::PlatCaretWidth();
    s->caretGeomH = caretH;
    s->caretGeomScrollX = s->scrollX;
    s->caretGeomScrollY = s->scrollY;
    s->caretGeomViewW = s->viewW;
    s->caretGeomViewH = s->viewH;
    s->caretGeomLineH = lineH;
    s->caretGeomValid = true;
}

static bool RevealBoundsSame(Bounds a, Bounds b) {
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

void InputRequestReveal(InputState* s, Window* win) {
    if (!s || !win) {
        return;
    }
    // element.rs REVEAL_MARGIN / REVEAL_MAX_HEIGHT.
    const float kRevealMargin = 8.f;
    const float kRevealMaxH = 120.f;
    bool focused = s->focused && s->focusWin == win;
    Bounds viewport = WindowFullyVisibleBounds(win);
    bool changed = !s->hasRevealedViewport ||
                   !RevealBoundsSame(s->revealedViewport, viewport);
    if (focused) {
        s->hasRevealedViewport = true;
        s->revealedViewport = viewport;
    } else {
        s->hasRevealedViewport = false;
    }
    if (!focused || !changed || s->inputBounds.h <= 0.f) {
        return;
    }
    float top = s->inputBounds.y;
    float height = s->inputBounds.h;
    if (!InputIsSingleLine(s)) {
        float lineH = s->lastLineH > 0.f ? s->lastLineH : kInputLineH;
        if (s->caretGeomFrame == win->frameSeq && lineH > 0.f) {
            float caretTop = s->caretWinY - lineH;
            if (caretTop < s->inputBounds.y) {
                caretTop = s->inputBounds.y;
            }
            if (caretTop > s->inputBounds.Bottom()) {
                caretTop = s->inputBounds.Bottom();
            }
            float room = s->inputBounds.Bottom() - caretTop;
            if (room < 0.f) {
                room = 0.f;
            }
            top = caretTop;
            height = lineH < room ? lineH : room;
        } else {
            height =
                s->inputBounds.h < kRevealMaxH ? s->inputBounds.h : kRevealMaxH;
        }
    }
    Bounds request = {s->inputBounds.x, top, s->inputBounds.w, height};
    request.x -= kRevealMargin;
    request.y -= kRevealMargin;
    request.w += kRevealMargin * 2.f;
    request.h += kRevealMargin * 2.f;
    WindowRequestAutoscroll(win, request);
}

static void InputScrollToCaretWithPaddingF64(InputState* s, float caretX,
                                             double caretY, InputMoveDir dir,
                                             InputScrollPadding padding) {
    if (!s) {
        return;
    }
    double wasY = s->scrollY;
    float lineH = s->lastLineH > 0 ? s->lastLineH : kInputLineH;

    // Sideways: the caret keeps a margin from either edge of the box. A
    // negative x is "leave it where it is" — see InputScrollToOffset.
    if (s->viewW > 0 && caretX >= 0) {
        float rightGutter = s->gutterSide == Side::Right ? s->gutterLaneW : 0.f;
        if (caretX - kInputRightMargin < s->scrollX) {
            s->scrollX = caretX - kInputRightMargin;
        } else if (caretX + kInputRightMargin + rightGutter >
                   s->scrollX + s->viewW) {
            s->scrollX = caretX + kInputRightMargin + rightGutter - s->viewW;
        }
        float mostX = s->contentW - s->viewW;
        if (mostX < 0) {
            mostX = 0;
        }
        if (s->scrollX > mostX) {
            s->scrollX = mostX;
        }
        if (s->scrollX < 0) {
            s->scrollX = 0;
        }
    }

    // reveal_row, shared with layout_cursors. A code editor's directed move
    // keeps cursor_surrounding_lines; every other scroll_to reveals the row
    // itself, so a one-row viewport cannot be asked for a line of clearance
    // it does not have.
    if (s->viewH > 0) {
        float edge = 0;
        if (padding == InputScrollPadding::SurroundingLines &&
            s->mode.kind == LayoutModeKind::CodeEditor) {
            edge = InputLayoutCursorEdge(s, lineH, s->viewH);
        }
        s->scrollY =
            InputRevealRowF64(s->scrollY, caretY, lineH, s->viewH, edge);
        // A move that went up is never answered by scrolling down.
        if ((dir == InputMoveDir::Up && s->scrollY > wasY) ||
            (dir == InputMoveDir::Down && s->scrollY < wasY)) {
            s->scrollY = wasY;
        }
        InputClampScrollY(s, s->viewH);
    }
}

// The rows a reveal of `offset` reads are the last frame's while lines above
// it wait to be wrapped, so the next frame repeats it (InputRevealWrapped).
static void InputRevealAfterWrap(InputState* s, int offset,
                                 InputScrollPadding padding) {
    s->revealAfterWrap = -1;
    if (!s->softWrap || !s->wrap.valid ||
        !InputHasStaleWrapLinesIn(s,
                                  {0, InputOffsetToPoint(s, offset).row + 1})) {
        return;
    }
    s->revealAfterWrap = offset;
    s->revealAfterWrapEdge = padding == InputScrollPadding::SurroundingLines;
}

void InputScrollToCaretWithPadding(InputState* s, float caretX, float caretY,
                                   InputMoveDir dir,
                                   InputScrollPadding padding) {
    InputScrollToCaretWithPaddingF64(s, caretX, caretY, dir, padding);
}

static void InputScrollToCaretF64(InputState* s, float caretX, double caretY,
                                  InputMoveDir dir) {
    // scroll_to: a directed move asks for surrounding lines (a code editor
    // takes them; anything else reveals the row with no extra edge). A plain
    // reveal is minimal.
    InputScrollToCaretWithPaddingF64(s, caretX, caretY, dir,
                                     dir != InputMoveDir::None
                                         ? InputScrollPadding::SurroundingLines
                                         : InputScrollPadding::Minimal);
}

void InputScrollToCaret(InputState* s, float caretX, float caretY,
                        InputMoveDir dir) {
    InputScrollToCaretF64(s, caretX, caretY, dir);
}

void InputScrollToCursor(InputState* s, InputMoveDir dir) {
    if (!s) {
        return;
    }
    if (InputIsSingleLine(s)) {
        s->revealSingleLineCaret = true;
        return;
    }
    s->revealCellCaret = !s->softWrap && s->align == 0;
    float lineH = s->lastLineH > 0 ? s->lastLineH : kInputLineH;
    // offset_to_display_row: the soft-wrap row, with the caret's line-end
    // affinity, projected through a closed fold.
    double caretY = InputOffsetDisplayY(s, InputCursor(s), lineH);
    InputScrollToCaretF64(s, s->caretX, caretY, dir);
    InputRevealAfterWrap(s, InputCursor(s),
                         dir != InputMoveDir::None
                             ? InputScrollPadding::SurroundingLines
                             : InputScrollPadding::Minimal);
}

float InputClampHorizontalScrollOffset(float offset, float contentW,
                                       float viewW, bool aligned) {
    // Rust keeps the offset negative-down on its ScrollHandle; the state here
    // keeps it positive, so each range is Rust's negated.
    // A right- or centre-aligned run keeps a caret's width spare on the
    // right, which the left edge does not need.
    // blink_cursor.rs CURSOR_WIDTH: one logical pixel on every platform.
    // Paint snaps that width onto the device pixel grid.
    float safeX = aligned ? base::PlatCaretWidth() : 0.f;
    float mostX = std::max(0.f, contentW - viewW) + safeX;
    return std::max(0.f, std::min(offset, mostX));
}

static bool InputApplyScrollOffset(InputState* s, App* app, Window* win,
                                   float wantX, double wantY) {
    double y = InputIsSingleLine(s) ? 0.
                                    : InputClampVerticalScrollOffsetF64(
                                          wantY, s->contentH, s->viewH);
    float x = InputClampHorizontalScrollOffset(wantX, s->contentW, s->viewW,
                                               s->align != 0);
    if (x == s->scrollX && y == s->scrollY) {
        return false;
    }
    s->scrollX = x;
    s->scrollY = y;
    s->revealAfterWrap = -1;
    Notify(app, win);
    return true;
}

bool InputUpdateScrollOffset(InputState* s, App* app, Window* win,
                             const Point* offset) {
    if (!s) return false;
    return InputApplyScrollOffset(s, app, win, offset ? offset->x : s->scrollX,
                                  offset ? (double)offset->y : s->scrollY);
}

static ScrollOverscroll* InputOverscrollGet(InputState* s) {
    if (!s->overscroll) {
        s->overscroll = new ScrollOverscroll();
        s->overscroll->SetMotion(ScrollBounceMotion::Default());
    }
    return s->overscroll;
}

struct InputScrollUser {
    InputState* state = nullptr;
    App* app = nullptr;
    Window* win = nullptr;
};

// `dy` is negative-down. Positive moves toward the start, which lowers the
// positive-down offset this state stores.
static float InputScrollRust(void* user, float dy) {
    InputScrollUser* u = (InputScrollUser*)user;
    double before = u->state->scrollY;
    InputApplyScrollOffset(u->state, u->app, u->win, u->state->scrollX,
                           before - dy);
    return (float)(before - u->state->scrollY);
}

static bool InputOverflowsVertically(const InputState* s) {
    return InputIsMultiLine(s) && s->contentH > s->viewH;
}

bool InputOnScrollWheel(InputState* s, App* app, Window* win, float dx,
                        float dy, TouchPhase phase, bool precise,
                        bool mayStretch) {
    if (!s) {
        return false;
    }
    if (InputIsSingleLine(s) && fabsf(dy) >= fabsf(dx)) {
        dx = 0;
    }
    float oldX = s->scrollX;
    double oldY = s->scrollY;
    bool overflowsV = InputOverflowsVertically(s);
    bool reduced = MotionReduced(app);
    double now = TimeNow();
    if (phase == TouchPhase::Started && s->overscroll) {
        s->overscroll->wheelHeldAt = -1;
    }
    if (!precise || !s->scrollBounce || reduced || !overflowsV) {
        ScrollOverscroll* over = s->overscroll;
        if (over && over->Offset() != 0) {
            over->Reset();
            Notify(app, win);
        }
    }
    bool vertical = fabsf(dy) >= fabsf(dx);
    bool room = vertical ? ScrollWheelHasRoom(oldY, s->contentH - s->viewH, dy)
                         : ScrollWheelHasRoom(oldX, s->contentW - s->viewW, dx);
    bool held = s->overscroll && (s->overscroll->Offset() != 0 ||
                                  s->overscroll->HoldsWheel(phase, now));
    bool bounces = s->scrollBounce && precise && !reduced && overflowsV &&
                   (held || (vertical && (room || mayStretch)));
    if (bounces && phase == TouchPhase::Started && dx == 0 && dy == 0 &&
        (!s->overscroll || s->overscroll->Offset() == 0)) {
        // A resting start has no owner. Dispatch keeps it for the first
        // consumer that actually moves.
        if (s->overscroll) s->overscroll->Reset();
    } else if (bounces) {
        ScrollOverscroll* over = InputOverscrollGet(s);
        InputScrollUser user = {s, app, win};
        float extent = s->viewH > 1.f ? s->viewH : 1.f;
        if ((dx != 0 || dy != 0) && ScrollWheelTakeStart(win, phase)) {
            over->Packet(0, TouchPhase::Started, extent, now, nullptr, nullptr);
        }
        if (over->Packet(dy, phase, extent, now, InputScrollRust, &user)) {
            Notify(app, win);
        }
        // An existing edge can absorb an entire vertical packet without a
        // logical scroll call. The horizontal delta still moves once.
        if (dx != 0) {
            InputApplyScrollOffset(s, app, win, oldX - dx, s->scrollY);
        }
        over->HoldWheel(dx != 0 || dy != 0 || over->physics.IsDragging(), phase,
                        now);
        over->TrackWheel(win);
    } else {
        // A sideways packet never reaches Packet. Its phase still marks
        // the stream, or a swipe that turns vertical stops flat on macOS.
        if (s->overscroll || phase != TouchPhase::Moved) {
            InputOverscrollGet(s)->TouchPhase(phase, now);
        }
        if ((phase == TouchPhase::Ended || phase == TouchPhase::Cancelled) &&
            s->overscroll && s->overscroll->Offset() != 0) {
            InputScrollUser user = {s, app, win};
            float extent = s->viewH > 1.f ? s->viewH : 1.f;
            s->overscroll
                ->Packet(0, phase, extent, now, InputScrollRust, &user);
            Notify(app, win);
        }
        InputApplyScrollOffset(s, app, win, oldX - dx, oldY - dy);
    }
    bool moved = s->scrollX != oldX || s->scrollY != oldY;
    if (s->hoverDiagnostic >= 0) {
        s->hoverDiagnostic = -1;
        Notify(app, win);
    }
    InputEditMenuOnScroll(s, app, win, phase);
    return moved || room || bounces;
}

float InputBouncePaint(InputState* s, Window* win) {
    if (!s || !s->overscroll) return 0;
    if (!s->scrollBounce || MotionReduced(win ? win->app : nullptr) ||
        !InputOverflowsVertically(s)) {
        s->overscroll->Reset();
        return 0;
    }
    if (s->overscroll->Step(TimeNow()) && win) AppRequestAnim(win, true);
    if (!InputOverflowsVertically(s)) {
        s->overscroll->Reset();
        return 0;
    }
    return s->overscroll->Offset();
}

Point EditorScrollbarContext::Offset() const {
    if (!state) return {};
    return {-state->scrollX, (float)-state->scrollY};
}

void EditorScrollbarContext::SetOffset(Point value) const {
    if (!state) return;
    state->scrollX = -value.x;
    state->scrollY = -value.y;
}

double EditorScrollbarContext::ScrollYF64() const {
    return -InputScrollYF64(state);
}

double EditorScrollbarContext::ContentHeightF64() const {
    return state ? state->contentH + (viewport.h - scrollViewport.h) : 0.;
}

Size EditorScrollbarContext::ContentSize() const {
    return {content.w + (viewport.w - scrollViewport.w),
            content.h + (viewport.h - scrollViewport.h)};
}

void InputSetEditorPaddings(InputState* s, Edges paddings) {
    if (!s) return;
    s->editorPaddings = paddings;
    s->editorPaddingsSet = true;
}

void InputSetGutterSide(InputState* s, Side side, App* app, Window* win) {
    if (s && s->gutterSide != side) {
        s->gutterSide = side;
        Notify(app, win);
    }
}

void InputSetGutterOrder(InputState* s, const GutterColumn* columns, int count,
                         App* app, Window* win) {
    if (!s) return;
    GutterColumn order[kGutterColumnCount];
    unsigned seen = 0;
    int n = 0;
    auto add = [&](GutterColumn column) {
        unsigned index = (unsigned)column;
        if (index < kGutterColumnCount && !(seen & (1u << index))) {
            order[n++] = column;
            seen |= 1u << index;
        }
    };
    for (int i = 0; columns && i < count && n < kGutterColumnCount; i++)
        add(columns[i]);
    for (GutterColumn column : kDefaultGutterOrder) add(column);
    if (memcmp(s->gutterOrder, order, sizeof(order)) != 0) {
        memcpy(s->gutterOrder, order, sizeof(order));
        Notify(app, win);
    }
}

void InputSetScrollbarPlacement(InputState* s, ScrollbarPlacement placement,
                                App* app, Window* win) {
    if (s && s->scrollbarPlacement != placement) {
        s->scrollbarPlacement = placement;
        Notify(app, win);
    }
}

void SetScrollbarRenderer(InputState* s, EditorScrollbarRenderer renderer,
                          void* user, void (*drop)(void*)) {
    if (!s) return;
    if (s->scrollbarRendererDrop && s->scrollbarRendererUser &&
        s->scrollbarRendererUser != user) {
        s->scrollbarRendererDrop(s->scrollbarRendererUser);
    }
    if (!renderer) {
        user = nullptr;
        drop = nullptr;
    }
    s->scrollbarRenderer = renderer;
    s->scrollbarRendererUser = user;
    s->scrollbarRendererDrop = drop;
}

// EditorScrollbarLayout: the track grows by the padding, and the scroll
// viewport stays the text box. A renderer replaces the integrated bar.
void EditorScrollbarPrePaint(PaintCtx* ctx, El* e, void*) {
    if (!e || !e->input || !e->input->scrollbarRenderer) return;
    InputState* s = e->input;
    e->noScrollbar = true;
    Edges pad = s->editorPaddingsSet ? s->editorPaddings : Edges{};
    Bounds outer = e->Bounds();
    Bounds inputBounds = {outer.x + pad.left, outer.y + pad.top,
                          outer.w - pad.left - pad.right,
                          outer.h - pad.top - pad.bottom};
    if (inputBounds.w < 0) inputBounds.w = 0;
    if (inputBounds.h < 0) inputBounds.h = 0;
    EditorScrollbarContext presented;
    presented.state = s;
    presented.placement = s->scrollbarPlacement;
    float left = ScrollbarIsLeft(presented.placement)
                     ? -pad.left
                     : (s->gutterSide == Side::Left
                            ? std::min(s->gutterLaneW, inputBounds.w)
                            : 0.f);
    presented.viewport = {inputBounds.x + left, inputBounds.y - pad.top,
                          inputBounds.w + pad.right - left, outer.h};
    presented.scrollViewport = {presented.viewport.w, inputBounds.h};
    presented.content = {std::max(0.f, s->contentW - left), (float)s->contentH};
    presented
        .axis = s->softWrap ? ScrollbarAxis::Vertical : ScrollbarAxis::Both;
    if (!ctx || !ctx->window || !ctx->window->frameArena) return;
    Ctx cx = {ctx->app, ctx->window, ctx->window->frameArena, {}};
    El* bar = s->scrollbarRenderer(s->scrollbarRendererUser, &presented, &cx);
    if (!bar) return;
    e->Child(bar);
}

void InputPaintOverviewRuler(InputState* s, PaintCtx* ctx, float trackX,
                             float trackY, float trackW, float trackH,
                             double contentHeight, float paddingTop,
                             float lineHeight) {
    if (!s || !ctx || trackW <= 0.f || trackH <= 0.f) {
        return;
    }
    int n = InputLayoutOverviewRuler(s, trackX, trackY, trackW, trackH,
                                     contentHeight, paddingTop, lineHeight,
                                     nullptr, 0);
    if (n <= 0) {
        return;
    }
    OverviewRulerMark* marks = (OverviewRulerMark*)Alloc(
        GetTempArena(), (int)sizeof(OverviewRulerMark) * n);
    if (!marks) {
        return;
    }
    n = InputLayoutOverviewRuler(s, trackX, trackY, trackW, trackH,
                                 contentHeight, paddingTop, lineHeight, marks,
                                 n);
    for (int i = 0; i < n; i++) {
        FillRound(ctx, marks[i].x, marks[i].y, marks[i].w, marks[i].h, 0,
                  marks[i].color);
    }
}

void InputSetScrollBounce(InputState* s, bool on) {
    if (!s || s->scrollBounce == on) return;
    s->scrollBounce = on;
    if (s->overscroll) s->overscroll->Reset();
    if (s->focusWin) AppInvalidate(s->focusWin);
}

void InputScrollToOffset(InputState* s, int offset, InputMoveDir dir) {
    InputScrollToOffsetWithPadding(s, offset, dir,
                                   dir != InputMoveDir::None
                                       ? InputScrollPadding::SurroundingLines
                                       : InputScrollPadding::Minimal);
}

void InputScrollToOffsetWithPadding(InputState* s, int offset, InputMoveDir dir,
                                    InputScrollPadding padding) {
    if (!s) {
        return;
    }
    float lineH = s->lastLineH > 0 ? s->lastLineH : kInputLineH;
    double y = InputOffsetDisplayY(s, offset, lineH);
    InputScrollToCaretWithPaddingF64(s, -1, y, dir, padding);
    InputRevealAfterWrap(s, offset, padding);
}

static void InputScrollToSearchOffset(InputState* s, Window* win, int offset) {
    if (!s) {
        return;
    }
    // Shape the dirty lines against the paint context before reading a row.
    if (win) {
        WrapMapOf(s, &win->paint);
    }
    float lineH = s->lastLineH > 0 ? s->lastLineH : kInputLineH;
    double y = InputOffsetDisplayY(s, offset, lineH);
    InputScrollToCaretWithPaddingF64(s, -1, y, InputMoveDir::None,
                                     InputScrollPadding::SurroundingLines);
    InputRevealAfterWrap(s, offset, InputScrollPadding::SurroundingLines);
}

void InputMoveToWithAffinity(InputState* s, App* app, Window* win, int offset,
                             bool lineEndAffinity) {
    UndoBreakCoalescing(&s->undo);
    offset = InputCursorBoundary(s, offset, Bias::Left);
    s->cursorLineEndAffinity = lineEndAffinity;
    InputRemoveExtraCursors(s);
    s->selectedRange = SelectionAt(offset);
    s->hasSelectedWordRange = false;
    // What is selected from here is not the word that a search for its matches
    // selected.
    VecClear(s->selectedWords);
    PauseBlink(s, app, win);
    UpdatePreferredColumn(s);
    // scroll_to: the caret takes the view with it.
    InputScrollToCursor(s, InputMoveDir::None);
    InputDismissHover(s);
    InputFollowSnippets(s);
    ScheduleSignatureHelpRefresh(s);
    InputDismissRename(s);
    InputClearInlineCompletion(s);
    Notify(app, win);
}

void InputMoveTo(InputState* s, App* app, Window* win, int offset) {
    InputMoveToWithAffinity(s, app, win, offset, false);
}

// TextSelector::line_range. A CRLF line ends before its `\r`, so the selection
// never splits the newline.
static Selection InputLineRangeAt(Str text, int offset) {
    int start = 0;
    int end = 0;
    TextLineRangeAt(text, offset, &start, &end);
    // TextLineRangeAt also leaves out a lone `\r` that ends the text, which is
    // not a line break here.
    if (end < len(text) && text.s[end] == '\r' && end + 1 == len(text)) {
        end++;
    }
    return {start, end};
}

static int InputSnapToSelectedUnit(const InputState* s, int offset) {
    if (!s->hasSelectedWordRange) return offset;
    Selection unit = s->selectedWordRange;
    if (offset >= unit.start && offset <= unit.end) return offset;
    bool forward = offset > unit.end;
    Str text = InputValue(s);
    int start = 0;
    int end = 0;
    if (s->selectedRangeIsLine) {
        Selection line = InputLineRangeAt(text, offset);
        start = line.start;
        end = line.end;
    } else {
        // Moving forward has already passed the character before the caret.
        int at = forward ? Utf8Prev(text, offset) : offset;
        if (s->masked || !TextWordRangeAt(text, at, &start, &end))
            return offset;
    }
    return forward ? end : start;
}

void InputSelectToWithAffinity(InputState* s, App* app, Window* win, int offset,
                               bool lineEndAffinity) {
    InputDismissHover(s);
    InputFollowSnippets(s);
    ScheduleSignatureHelpRefresh(s);
    InputDismissRename(s);
    InputClearInlineCompletion(s);
    offset = InputCursorBoundary(s, offset, Bias::Left);
    offset = InputSnapToSelectedUnit(s, offset);
    s->cursorLineEndAffinity = lineEndAffinity;
    if (s->selectionReversed) {
        s->selectedRange.start = offset;
    } else {
        s->selectedRange.end = offset;
    }
    if (s->selectedRange.end < s->selectedRange.start) {
        s->selectionReversed = !s->selectionReversed;
        Selection flipped = {s->selectedRange.end, s->selectedRange.start};
        s->selectedRange = flipped;
    }
    // Keep the word or line that started a double- or triple-click drag
    // inside the selection in either direction.
    if (s->hasSelectedWordRange) {
        if (s->selectedRange.start > s->selectedWordRange.start) {
            s->selectedRange.start = s->selectedWordRange.start;
        }
        if (s->selectedRange.end < s->selectedWordRange.end) {
            s->selectedRange.end = s->selectedWordRange.end;
        }
    }
    if (s->selectedRange.IsEmpty()) {
        UpdatePreferredColumn(s);
    }
    // layout_cursor follows the end that moved, except where everything is
    // selected; a new mask asks for it whatever is selected.
    if (InputIsSingleLine(s) &&
        (s->selectedRange.end - s->selectedRange.start < len(InputValue(s)) ||
         s->masked != s->maskDrawn)) {
        s->revealSingleLineCaret = true;
    }
    Notify(app, win);
}

void InputSelectTo(InputState* s, App* app, Window* win, int offset) {
    InputSelectToWithAffinity(s, app, win, offset, false);
}

void InputSelectAll(InputState* s, App* app, Window* win) {
    InputDismissHover(s);
    InputFollowSnippets(s);
    ScheduleSignatureHelpRefresh(s);
    InputDismissRename(s);
    UndoBreakCoalescing(&s->undo);
    InputRemoveExtraCursors(s);
    s->cursorLineEndAffinity = false;
    // The caret is at the end, whichever way the previous selection ran.
    s->selectedRange = Selection{0, len(InputValue(s))};
    s->selectionReversed = false;
    s->hasSelectedWordRange = false;
    UpdatePreferredColumn(s);
    Notify(app, win);
}

void InputUnselect(InputState* s, App* app, Window* win) {
    InputDismissHover(s);
    InputFollowSnippets(s);
    ScheduleSignatureHelpRefresh(s);
    InputDismissRename(s);
    UndoBreakCoalescing(&s->undo);
    int offset = InputCursor(s);
    s->cursorLineEndAffinity = false;
    s->selectedRange = SelectionAt(offset);
    s->hasSelectedWordRange = false;
    Notify(app, win);
}

bool InputIsSelectionReversed(const InputState* s) {
    return s && !s->selectedRange.IsEmpty() && s->selectionReversed;
}

void InputSetSelectedRangeWithDirection(InputState* s, App* app, Window* win,
                                        int a, int b, bool reversed) {
    if (!s) {
        return;
    }
    // Rust's Range::is_empty is start >= end, so a backwards range is a
    // caret at the start rather than a selection.
    if (a > b) {
        b = a;
    }
    Str t = InputValue(s);
    s->cursorLineEndAffinity = false;
    InputNormalizeTokenRange(s, &a, &b);
    if (a > b) {
        b = a;
    }
    // A non-empty range grows out to character boundaries; an empty one stays
    // empty and clips to the boundary before it.
    Bias endBias = a == b ? Bias::Left : Bias::Right;
    int start = RopeClipOffset(t, a, Bias::Left);
    int end = RopeClipOffset(t, b, endBias);
    int anchor = reversed && start != end ? end : start;
    int head = reversed && start != end ? start : end;
    InputMoveTo(s, app, win, anchor);
    s->selectionReversed = false;
    s->hasSelectedWordRange = false;
    InputSelectTo(s, app, win, head);
}

void InputSetSelectedRange(InputState* s, App* app, Window* win, int a, int b) {
    InputSetSelectedRangeWithDirection(s, app, win, a, b, false);
}

void InputSetSelectedTextRangeUtf16(InputState* s, App* app, Window* win,
                                    int startUtf16, int endUtf16) {
    if (!s) {
        return;
    }
    if (startUtf16 < 0) {
        startUtf16 = 0;
    }
    if (endUtf16 < 0) {
        endUtf16 = 0;
    }
    Str text = InputValue(s);
    Selection previous = s->selectedRange;
    bool wasReversed = s->selectionReversed;
    int a = RopeOffsetUtf16ToOffset(text, startUtf16);
    int b = RopeOffsetUtf16ToOffset(text, endUtf16);
    if (b < a) {
        int swap = a;
        a = b;
        b = swap;
    }
    InputSetSelectedRange(s, app, win, a, b);
    Selection range = s->selectedRange;
    bool same = range.start == previous.start && range.end == previous.end;
    bool reversed = false;
    if (same) {
        reversed = wasReversed;
    } else if (!range.IsEmpty() && range.end == previous.start) {
        reversed = true;
    } else if (!range.IsEmpty() && range.start == previous.end) {
        reversed = false;
    } else {
        reversed = !range.IsEmpty() && range.start != previous.start &&
                   range.end == previous.end;
    }
    s->selectionReversed = reversed;
    InputScrollToCursor(s, InputMoveDir::None);
    Notify(app, win);
}

TempStr InputTextForRangeUtf16Temp(const InputState* s, int startUtf16,
                                   int endUtf16, int* adjustedStart,
                                   int* adjustedEnd) {
    Str text = s ? InputValue(s) : Str{};
    int a = RopeOffsetUtf16ToOffset(text, startUtf16 < 0 ? 0 : startUtf16);
    int b = RopeOffsetUtf16ToOffset(text, endUtf16 < 0 ? 0 : endUtf16);
    if (b < a) {
        b = a;
    }
    int a16 = RopeOffsetToOffsetUtf16(text, a);
    int b16 = RopeOffsetToOffsetUtf16(text, b);
    if (adjustedStart) {
        *adjustedStart = a16;
    }
    if (adjustedEnd) {
        *adjustedEnd = b16;
    }
    if (s && s->masked) {
        // Keep the redacted text aligned with the platform's UTF-16 range:
        // one MASK_CHAR per UTF-16 unit, not per character.
        int units = b16 - a16;
        char* dots = (char*)Alloc(GetTempArena(), units * 3 + 1);
        for (int i = 0; i < units; i++) {
            memcpy(dots + i * 3, "\xE2\x80\xA2", 3); // U+2022 BULLET
        }
        dots[units * 3] = 0;
        return Str(dots, units * 3);
    }
    return StrDupTemp(Str(text.s + a, b - a));
}

int InputTextLengthUtf16(const InputState* s) {
    Str text = s ? InputValue(s) : Str{};
    return RopeOffsetToOffsetUtf16(text, len(text));
}

// selection.rs: what a double and a triple click take.
void InputSelectWord(InputState* s, App* app, Window* win, int offset) {
    InputDismissHover(s);
    InputFollowSnippets(s);
    ScheduleSignatureHelpRefresh(s);
    InputDismissRename(s);
    int a = 0;
    int b = 0;
    // A masked value renders as one unbroken run of mask characters, so it
    // has no word boundaries to select by: take all of it, rather than let
    // the selection highlight reveal where the words are.
    if (s->masked) {
        b = len(InputValue(s));
    } else if (!TextWordRangeAt(InputValue(s), offset, &a, &b)) {
        return;
    }
    UndoBreakCoalescing(&s->undo);
    InputRemoveExtraCursors(s);
    s->cursorLineEndAffinity = false;
    s->selectedRange = Selection{a, b};
    s->selectionReversed = false;
    s->selectedWordRange = s->selectedRange;
    s->hasSelectedWordRange = true;
    s->selectedRangeIsLine = false;
    Notify(app, win);
}

void InputSelectLine(InputState* s, App* app, Window* win, int offset) {
    InputDismissHover(s);
    InputFollowSnippets(s);
    ScheduleSignatureHelpRefresh(s);
    InputDismissRename(s);
    UndoBreakCoalescing(&s->undo);
    InputRemoveExtraCursors(s);
    s->cursorLineEndAffinity = false;
    s->selectedRange = InputLineRangeAt(InputValue(s), offset);
    s->selectionReversed = false;
    s->selectedWordRange = s->selectedRange;
    s->hasSelectedWordRange = true;
    s->selectedRangeIsLine = true;
    Notify(app, win);
}

// ─── multiple cursors ─────────────────────────────────────────────────────
//
// selections.rs and cursor.rs Selections. The active cursor is the field's
// `selectedRange` and its neighbours; the rest are `extraCursors`. Anything
// that reads "the" cursor reads the active one, so a per-cursor evaluation
// stands each of the others in for it in turn (WithCursor) — Rust's `*_at`
// variants of the boundary helpers are the same code with the offset passed.

int InputCursorCount(const InputState* s) {
    return 1 + len(s->extraCursors);
}

void InputRemoveExtraCursors(InputState* s) {
    s->extraCursors.len = 0;
}

static CursorSelection ActiveCursor(const InputState* s) {
    CursorSelection c;
    c.range = s->selectedRange;
    c.reversed = s->selectionReversed;
    c.preferredColumn = s->preferredColumn;
    c.preferredX = s->preferredX;
    return c;
}

static void SetActiveCursor(InputState* s, const CursorSelection& c) {
    s->selectedRange = c.range;
    s->selectionReversed = c.reversed;
    s->preferredColumn = c.preferredColumn;
    s->preferredX = c.preferredX;
}

// Every cursor, the active one first, in the temp arena.
static CursorSelection* AllCursors(Arena* a, const InputState* s, int* n) {
    *n = InputCursorCount(s);
    auto* out = (CursorSelection*)Alloc(a, *n * (int)sizeof(CursorSelection));
    out[0] = ActiveCursor(s);
    for (int i = 0; i < len(s->extraCursors); i++) {
        out[i + 1] = s->extraCursors[i];
    }
    return out;
}

// The cursors' indices in start order. A stable sort keeps the active one
// (index 0) ahead of a cursor that starts where it does, the way Rust's
// sort_by_key does.
static int* CursorOrderByStart(Arena* a, const CursorSelection* all, int n) {
    auto* order = (int*)Alloc(a, n * (int)sizeof(int));
    for (int i = 0; i < n; i++) {
        int j = i;
        while (j > 0 && all[order[j - 1]].range.start > all[i].range.start) {
            order[j] = order[j - 1];
            j--;
        }
        order[j] = i;
    }
    return order;
}

void InputBeginUndoGroup(InputState* s) {
    if (!s) return;
    int n = 0;
    CursorSelection* all = AllCursors(GetTempArena(), s, &n);
    UndoBeginGroup(&s->undo, all, n);
}

void InputEndUndoGroup(InputState* s) {
    if (!s) return;
    int n = 0;
    CursorSelection* all = AllCursors(GetTempArena(), s, &n);
    UndoEndGroup(&s->undo, all, n);
}

Vec<InputSelection> InputSelections(const InputState* s) {
    Vec<InputSelection> selections;
    if (!s) return selections;
    VecAppend(selections,
              InputSelection{s->selectedRange, InputIsSelectionReversed(s)});
    int count = len(s->extraCursors);
    if (count > 0) {
        const int* order =
            CursorOrderByStart(GetTempArena(), s->extraCursors.els, count);
        for (int i = 0; i < count; i++) {
            const CursorSelection& cursor = s->extraCursors[order[i]];
            VecAppend(selections,
                      InputSelection{cursor.range,
                                     cursor.reversed && !cursor.IsEmpty()});
        }
    }
    return selections;
}

// replace_all: `sels[0]` becomes the active cursor.
static void SetAllCursors(InputState* s, const CursorSelection* sels, int n) {
    if (n <= 0) {
        return;
    }
    SetActiveCursor(s, sels[0]);
    s->extraCursors.len = 0;
    for (int i = 1; i < n; i++) {
        VecAppend(s->extraCursors, sels[i]);
    }
}

CursorSelection* InputAllCursors(Arena* a, const InputState* s, int* n) {
    return AllCursors(a, s, n);
}

Vec<Selection> InputSelectedRowBlocks(const InputState* s) {
    Arena* a = GetTempArena();
    int n = 0;
    CursorSelection* all = AllCursors(a, s, &n);
    const int* order = CursorOrderByStart(a, all, n);
    Vec<Selection> blocks;
    for (int i = 0; i < n; i++) {
        Selection selection = all[order[i]].range;
        int start = InputOffsetToPoint(s, selection.start).row;
        RopePoint end = InputOffsetToPoint(s, selection.end);
        // A selection that ends at the start of a line does not cover it.
        int endRow = end.column == 0 && end.row > start ? end.row : end.row + 1;
        Selection* last = len(blocks) > 0 ? &blocks[len(blocks) - 1] : nullptr;
        if (last && start < last->end) {
            last->end = std::max(last->end, endRow);
        } else {
            VecAppend(blocks, Selection{start, endRow});
        }
    }
    return blocks;
}

// Evaluate `f` with `c` standing in as the active cursor. Only the active
// cursor carries a line-end affinity (line_end_affinity_for).
template <class F>
static auto WithCursor(InputState* s, const CursorSelection& c, bool active,
                       F f) {
    CursorSelection saved = ActiveCursor(s);
    bool affinity = s->cursorLineEndAffinity;
    SetActiveCursor(s, c);
    if (!active) {
        s->cursorLineEndAffinity = false;
    }
    auto r = f();
    SetActiveCursor(s, saved);
    s->cursorLineEndAffinity = affinity;
    return r;
}

static bool HasCursorAt(const InputState* s, int offset) {
    if (InputCursor(s) == offset) {
        return true;
    }
    for (int i = 0; i < len(s->extraCursors); i++) {
        if (s->extraCursors[i].Cursor() == offset) {
            return true;
        }
    }
    return false;
}

void InputMergeOverlappingCursors(InputState* s) {
    if (len(s->extraCursors) == 0) {
        return;
    }
    Arena* a = GetTempArena();
    int n = 0;
    CursorSelection* all = AllCursors(a, s, &n);
    int* order = CursorOrderByStart(a, all, n);
    auto* merged = (CursorSelection*)Alloc(a, n * (int)sizeof(CursorSelection));
    int m = 0;
    int activeAt = -1;
    for (int k = 0; k < n; k++) {
        const CursorSelection& c = all[order[k]];
        bool isActive = order[k] == 0;
        const Selection* before = m > 0 ? &merged[m - 1].range : nullptr;
        bool isTouchingCaret = before && c.range.start == before->end &&
                               (c.IsEmpty() || before->IsEmpty());
        if (before && (c.range.start < before->end || isTouchingCaret)) {
            CursorSelection& last = merged[m - 1];
            bool didMerge = c.range.start != last.range.start ||
                            c.range.end != last.range.end;
            if (c.range.end > last.range.end) {
                last.range.end = c.range.end;
            }
            if (isActive) {
                activeAt = m - 1;
                last.reversed = c.reversed;
            }
            // Reset the column anchor on a real merge.
            if (didMerge) {
                last.preferredColumn = -1;
                last.preferredX = -1;
            }
            continue;
        }
        if (isActive) {
            activeAt = m;
        }
        merged[m++] = c;
    }
    // Re-front the active selection so it stays at index 0.
    if (activeAt > 0) {
        CursorSelection t = merged[0];
        merged[0] = merged[activeAt];
        merged[activeAt] = t;
    }
    SetAllCursors(s, merged, m);
}

void InputAddCursorAt(InputState* s, App* app, Window* win, int offset) {
    if (!InputIsMultiLine(s)) {
        return;
    }
    Arena* a = GetTempArena();
    int n = 0;
    CursorSelection* all = AllCursors(a, s, &n);
    for (int i = 0; i < n; i++) {
        if (all[i].range.Contains(offset)) {
            return;
        }
        if (all[i].IsEmpty() && all[i].Cursor() == offset) {
            return;
        }
    }
    UndoBreakCoalescing(&s->undo);
    CursorSelection c;
    c.range = SelectionAt(offset);
    VecAppend(s->extraCursors, c);
    Notify(app, win);
}

// Expand UTF-8 boundaries, then place each endpoint without splitting CRLF.
static Selection ClipAdditionalSelection(const InputState* s, int a, int b) {
    InputNormalizeTokenRange(s, &a, &b);
    Bias endBias = a == b ? Bias::Left : Bias::Right;
    int start = InputCursorBoundary(s, a, Bias::Left);
    int end = RopeClipOffset(InputValue(s), b, endBias);
    return {start, InputCursorBoundary(s, end, Bias::Left)};
}

void InputSetSelections(InputState* s, App* app, Window* win,
                        const InputSelection* selections, int count) {
    if (!s || !selections || count <= 0) return;
    const InputSelection& active = selections[0];
    InputSetSelectedRangeWithDirection(s, app, win, active.range.start,
                                       active.range.end, active.reversed);
    if (!InputIsMultiLine(s)) return;

    for (int i = 1; i < count; i++) {
        const InputSelection& selection = selections[i];
        int start = selection.range.start;
        int end = std::max(start, selection.range.end);
        CursorSelection cursor;
        cursor.range = ClipAdditionalSelection(s, start, end);
        cursor.reversed = selection.reversed && !cursor.IsEmpty();
        cursor.preferredColumn = InputOffsetToPoint(s, cursor.Cursor()).column;
        VecAppend(s->extraCursors, cursor);
    }
    InputMergeOverlappingCursors(s);
}

void InputAddSelection(InputState* s, App* app, Window* win, int a, int b) {
    if (!s) {
        return;
    }
    // A single-line field has nowhere to put a second cursor.
    if (!InputIsMultiLine(s)) {
        InputSetSelectedRange(s, app, win, a, b);
        return;
    }
    Selection range = ClipAdditionalSelection(s, a, b);
    Arena* arena = GetTempArena();
    int n = 0;
    CursorSelection* all = AllCursors(arena, s, &n);
    for (int i = 0; i < n; i++) {
        if (all[i].range.start <= range.start && range.end <= all[i]
                                                                  .range.end) {
            return;
        }
    }
    UndoBreakCoalescing(&s->undo);
    s->hasSelectedWordRange = false;
    PauseBlink(s, app, win);
    InputHideContextMenu(s);
    InputDismissHover(s);
    InputFollowSnippets(s);
    ScheduleSignatureHelpRefresh(s);
    InputDismissRename(s);
    InputClearInlineCompletion(s);
    CursorSelection added;
    added.range = range;
    added.preferredColumn = RopeOffsetToPoint(InputValue(s), range.end).column;
    VecAppend(s->extraCursors, added);
    InputMergeOverlappingCursors(s);
    InputScrollToOffset(s, range.end, InputMoveDir::None);
    Notify(app, win);
}

// The soft-wrapped rows of one line as byte offsets into it — the
// `wrapped_lines` of text_wrapper.rs, where row k is [starts[k], starts[k+1])
// and the last row runs to the end of the line.
static int WrappedRowStarts(const InputState* s, int line, const int** out) {
    return InputWrapRows(s, line, out, nullptr);
}

// offset_to_wrap_display_point, without affinity: the row of the line the
// offset falls in and its byte column within that row. An offset on a soft
// wrap boundary opens the next row.
struct WrapPoint {
    int line = 0;
    int row = 0;
    int column = 0;
};

static void WrapPointAt(const InputState* s, Str t, int offset,
                        WrapPoint* out) {
    RopePoint p = RopeOffsetToPoint(t, offset);
    const int* starts = nullptr;
    int rows = WrappedRowStarts(s, p.row, &starts);
    int local = offset - RopeLineStartOffset(t, p.row);
    int k = WrapRowOfOffset(starts, rows, local, false);
    out->line = p.row;
    out->row = k;
    out->column = local - starts[k];
}

// The paint context a display-row walk measures against, or null when the
// field is not soft-wrapping.
static PaintCtx* DisplayCtx(const InputState* s, Window* win) {
    if (!win || !WrapMapOf(s, &win->paint)) {
        return nullptr;
    }
    return &win->paint;
}

// build_columnar_selection over wrap display rows: one selection per visual
// row between the two offsets, at the same byte columns within each row,
// clipped to a short row (display_row_column_to_offset). Rows a closed fold
// hides are skipped. False when the run could not be measured.
static bool ColumnarRowsDisplay(const InputState* s, PaintCtx* ctx, Str t,
                                InputState::ColumnarPoint start,
                                InputState::ColumnarPoint end, Arena* a,
                                CursorSelection** outSels, int* outN) {
    if (start.offset > end.offset) {
        InputState::ColumnarPoint swap = start;
        start = end;
        end = swap;
    }
    WrapPoint ps, pe;
    (void)ctx;
    WrapPointAt(s, t, start.offset, &ps);
    WrapPointAt(s, t, end.offset, &pe);
    ps.column += start.columnsPastLineEnd;
    pe.column += end.columnsPastLineEnd;
    int col0 = ps.column <= pe.column ? ps.column : pe.column;
    int col1 = ps.column <= pe.column ? pe.column : ps.column;
    bool folding = LayoutModeIsFolding(s->mode);
    // The rows of every line spanned, measured once.
    int nLines = pe.line - ps.line + 1;
    auto* lineStarts = (const int**)Alloc(a, nLines * (int)sizeof(int*));
    int* lineRows = (int*)Alloc(a, nLines * (int)sizeof(int));
    int cap = 0;
    for (int i = 0; i < nLines; i++) {
        lineStarts[i] = nullptr;
        lineRows[i] = 0;
        if (folding && FoldMapLineHidden(&s->folds, ps.line + i)) {
            continue;
        }
        lineRows[i] = WrappedRowStarts(s, ps.line + i, &lineStarts[i]);
        if (lineRows[i] == 0) {
            return false;
        }
        cap += lineRows[i];
    }
    auto* sels = (CursorSelection*)Alloc(a, cap * (int)sizeof(CursorSelection));
    int m = 0;
    for (int i = 0; i < nLines; i++) {
        int rows = lineRows[i];
        if (rows == 0) {
            continue;
        }
        int line = ps.line + i;
        Str text = RopeSliceLine(t, line);
        int lineStart = RopeLineStartOffset(t, line);
        const int* starts = lineStarts[i];
        int kFrom = line == ps.line ? ps.row : 0;
        int kTo = line == pe.line ? pe.row : rows - 1;
        if (kTo > rows - 1) {
            kTo = rows - 1;
        }
        for (int k = kFrom; k <= kTo; k++) {
            int rs = starts[k];
            int re = k + 1 < rows ? starts[k + 1] : len(text);
            int a0 = lineStart + (rs + col0 < re ? rs + col0 : re);
            int a1 = lineStart + (rs + col1 < re ? rs + col1 : re);
            CursorSelection c;
            c.range = Selection{RopeClipOffset(t, a0, Bias::Left),
                                RopeClipOffset(t, a1, Bias::Left)};
            sels[m++] = c;
        }
    }
    *outSels = sels;
    *outN = m;
    return true;
}

void InputBuildColumnarSelection(InputState* s, App* app, Window* win,
                                 InputState::ColumnarPoint start,
                                 InputState::ColumnarPoint end) {
    if (!InputIsMultiLine(s)) {
        return;
    }
    UndoBreakCoalescing(&s->undo);
    Str t = InputValue(s);
    if (start.offset > end.offset) {
        InputState::ColumnarPoint swap = start;
        start = end;
        end = swap;
    }
    if (start.offset < 0) {
        start.offset = 0;
    }
    if (end.offset > len(t)) {
        end.offset = len(t);
    }
    Arena* a = GetTempArena();
    CursorSelection* sels = nullptr;
    int m = 0;
    PaintCtx* ctx = DisplayCtx(s, win);
    if (!ctx || !ColumnarRowsDisplay(s, ctx, t, start, end, a, &sels, &m)) {
        // Nothing laid out to measure against: document rows, which are the
        // wrap rows of a field that does not wrap.
        RopePoint ps = RopeOffsetToPoint(t, start.offset);
        RopePoint pe = RopeOffsetToPoint(t, end.offset);
        ps.column += start.columnsPastLineEnd;
        pe.column += end.columnsPastLineEnd;
        int col0 = ps.column <= pe.column ? ps.column : pe.column;
        int col1 = ps.column <= pe.column ? pe.column : ps.column;
        bool folding = LayoutModeIsFolding(s->mode);
        int rows = pe.row - ps.row + 1;
        sels = (CursorSelection*)Alloc(a, rows * (int)sizeof(CursorSelection));
        m = 0;
        for (int row = ps.row; row <= pe.row; row++) {
            if (folding && FoldMapLineHidden(&s->folds, row)) {
                continue;
            }
            int lineStart = RopeLineStartOffset(t, row);
            int lineLen = RopeLineLen(t, row);
            int a0 = lineStart + (col0 < lineLen ? col0 : lineLen);
            int a1 = lineStart + (col1 < lineLen ? col1 : lineLen);
            CursorSelection c;
            c.range = Selection{RopeClipOffset(t, a0, Bias::Left),
                                RopeClipOffset(t, a1, Bias::Left)};
            sels[m++] = c;
        }
    }
    if (m == 0) {
        sels = (CursorSelection*)Alloc(a, (int)sizeof(CursorSelection));
        CursorSelection c;
        c.range = SelectionAt(end.offset);
        sels[m++] = c;
    }
    SetAllCursors(s, sels, m);
    s->cursorLineEndAffinity = false;
    s->hasSelectedWordRange = false;
    Notify(app, win);
}

// selected_texts: what every non-empty selection holds, in document order,
// joined with newlines — one clipboard line per cursor.
static Str SelectedTexts(Arena* a, const InputState* s) {
    if (len(s->extraCursors) == 0) {
        return InputSelectedValue(s);
    }
    Str t = InputValue(s);
    int n = 0;
    CursorSelection* all = AllCursors(a, s, &n);
    int* order = CursorOrderByStart(a, all, n);
    int total = 0;
    int parts = 0;
    for (int k = 0; k < n; k++) {
        const CursorSelection& c = all[order[k]];
        if (!c.IsEmpty()) {
            total += c.range.Len();
            parts++;
        }
    }
    if (parts == 0) {
        return {};
    }
    total += parts - 1;
    char* buf = (char*)Alloc(a, total + 1);
    int w = 0;
    for (int k = 0; k < n; k++) {
        const CursorSelection& c = all[order[k]];
        if (c.IsEmpty()) {
            continue;
        }
        if (w > 0) {
            buf[w++] = '\n';
        }
        memcpy(buf + w, t.s + c.range.start, (size_t)c.range.Len());
        w += c.range.Len();
    }
    buf[w] = 0;
    return Str(buf, w);
}

// ─── the edit path ────────────────────────────────────────────────────────

static bool ReplaceAtEveryCursor(InputState* s, App* app, Window* win,
                                 Str newText, bool hasIntent,
                                 EditIntent requested);

// is_valid_input: the validator, the mask, and (in Rust) a regex we have no
// engine for.
static bool IsValidInput(const InputState* s, Str text) {
    if (len(text) == 0) {
        return true;
    }
    if (s->validate && !s->validate(text, s->validateArg)) {
        return false;
    }
    return MaskIsValid(s->maskPattern, text);
}

// normalize_input: a number mask folds full-width digits to ASCII, and a
// single-line field drops line breaks and tabs: a one-line field has no line
// to break and no column to indent, and a tab in it is invisible. Paste of
// a non-number field turns line breaks into spaces first (see
// SingleLinePasteBreaks); this pass still drops whatever remains, including
// a tab and a number field's line breaks.
static bool IsSingleLineDropped(char c) {
    return c == '\n' || c == '\r' || c == '\t';
}

// Paste into a one-line field: each line break becomes one space, as a
// browser does, so "12\n34" stays two words. A number mask keeps the raw
// text; normalize_input drops the breaks because a space is not a digit.
// "\r\n" is one break. Tabs stay for normalize_input.
static Str SingleLinePasteBreaks(Arena* a, const InputState* s, Str text) {
    if (!s || InputIsMultiLine(s) || s->maskPattern.kind == MaskKind::Number) {
        return text;
    }
    bool hasBreak = false;
    for (int i = 0; i < len(text) && !hasBreak; i++) {
        hasBreak = text.s[i] == '\n' || text.s[i] == '\r';
    }
    if (!hasBreak) {
        return text;
    }
    char* buf = (char*)Alloc(a, len(text) + 1);
    int n = 0;
    for (int i = 0; i < len(text); i++) {
        char c = text.s[i];
        if (c == '\r' && i + 1 < len(text) && text.s[i + 1] == '\n') {
            buf[n++] = ' ';
            i++;
        } else if (c == '\r' || c == '\n') {
            buf[n++] = ' ';
        } else {
            buf[n++] = c;
        }
    }
    buf[n] = 0;
    return Str(buf, n);
}

static Str NormalizeInput(Arena* a, const InputState* s, Str newText) {
    Str out = s->maskPattern.kind == MaskKind::Number
                  ? NormalizeNumberInput(a, newText)
                  : newText;
    if (!InputIsSingleLine(s)) {
        return out;
    }
    bool hasBreak = false;
    for (int i = 0; i < len(out) && !hasBreak; i++) {
        hasBreak = IsSingleLineDropped(out.s[i]);
    }
    if (!hasBreak) {
        return out;
    }
    char* buf = (char*)Alloc(a, len(out) + 1);
    int n = 0;
    for (int i = 0; i < len(out); i++) {
        if (!IsSingleLineDropped(out.s[i])) {
            buf[n++] = out.s[i];
        }
    }
    buf[n] = 0;
    return Str(buf, n);
}

// push_history. `oldAll` is the whole document as it was before the splice;
// `range` indexes into it.
static TokenDelta* EditTokens(InputState* s, int start, int end, int newLen) {
    InlineTokenStore* store = s->tokens;
    if (!store || store->replaying) {
        return nullptr;
    }
    InlineTokenSpan inserted = {};
    int n = 0;
    if (store->hasPending) {
        inserted.start = 0;
        inserted.end = newLen;
        inserted.token = store->pending;
        store->hasPending = false;
        store->pending = {};
        n = 1;
    }
    if (n == 0 && len(store->spans) == 0) {
        return nullptr;
    }
    TokenDelta* delta = TokenStoreReplace(&store->spans, start, end, newLen,
                                          n ? &inserted : nullptr, n);
    if (n) {
        InlineTokenFree(&inserted.token);
    }
    return delta;
}

static void ReplayTokens(InputState* s, int start, int end, int newLen,
                         const TokenDelta* delta, bool undo) {
    const InlineTokenSpan* inserted = nullptr;
    int n = 0;
    if (delta) {
        if (undo) {
            inserted = delta->removed.els;
            n = len(delta->removed);
        } else {
            inserted = delta->inserted.els;
            n = len(delta->inserted);
        }
    }
    if (n > 0) {
        InputTokenStore(s, true);
    }
    if (!s->tokens) {
        return;
    }
    TokenDelta* scratch =
        TokenStoreReplace(&s->tokens->spans, start, end, newLen, inserted, n);
    TokenDeltaFree(scratch);
}

// rewrites_typed_char: whether an edit rewrites the character before a
// collapsed cursor, as the macOS Korean IME does on each keystroke instead of
// marking text.
static bool RewritesTypedChar(const InputState* s, Selection selection,
                              Selection range, Str oldText, Str newText) {
    auto hasNewline = [](Str text) {
        for (int i = 0; i < len(text); i++) {
            if (text.s[i] == '\n' || text.s[i] == '\r') {
                return true;
            }
        }
        return false;
    };
    int chars = Utf8CharCount(oldText);
    return !s->silentReplace && selection.IsEmpty() &&
           selection.end == range.end && chars == 1 && !hasNewline(oldText) &&
           !hasNewline(newText);
}

static void PushHistory(InputState* s, Str oldAll, Selection range, Str newText,
                        bool hasIntent, EditIntent requested,
                        Selection selBefore, const Selection* selAfter) {
    TokenDelta* delta = EditTokens(s, range.start, range.end, len(newText));
    Selection r = {RopeClipOffset(oldAll, range.start, Bias::Left),
                   RopeClipOffset(oldAll, range.end, Bias::Right)};
    if (r.end < r.start) {
        r.end = r.start;
    }
    Str oldText = Str(oldAll.s + r.start, r.end - r.start);
    if (UndoHasSuspendedSteps(&s->undo) &&
        (delta || !base::StrEq(oldText, newText))) {
        // Nothing records this edit, so replaying the steps from before it
        // would change the wrong text.
        UndoDiscardSteps(&s->undo);
    }
    if (UndoIsIgnoring(&s->undo)) {
        TokenDeltaFree(delta);
        return;
    }
    Selection newRange = {r.start, r.start + len(newText)};

    EditIntent intent = requested;
    if (!hasIntent) {
        bool typed = r.IsEmpty() && len(oldText) == 0 && len(newText) > 0;
        for (int i = 0; typed && i < len(newText); i++) {
            typed = newText.s[i] != '\n' && newText.s[i] != '\r';
        }
        typed = typed || RewritesTypedChar(s, selBefore, r, oldText, newText);
        intent = typed ? EditIntent::Typing : EditIntent::Atomic;
    }
    // A delete's "before" is where the caret stood, which is the far end of
    // what it removed; that is what an undo has to put back.
    Selection before = selBefore;
    if (intent == EditIntent::Backspace) {
        before = SelectionAt(r.end);
    } else if (intent == EditIntent::DeleteForward) {
        before = SelectionAt(r.start);
    }

    Change c = {};
    c.oldRange = r;
    c.oldText = StrDup(oldText);
    c.newRange = newRange;
    c.newText = StrDup(newText);
    c.selBefore = before;
    c.selAfter = selAfter ? *selAfter : SelectionAt(newRange.end);
    c.tokenDelta = delta;
    UndoRecordTransaction(&s->undo, c, intent);
}

static AutoClosingPair InputClosingPairAt(const LanguageConfig& config,
                                          int index) {
    if (config.hasAutoClosingPairs) {
        return config.autoClosingPairs[index];
    }
    const BracketPair& pair = config.brackets[index];
    return AutoClosingPair::New(pair.open, pair.close);
}

static int InputClosingPairCount(const LanguageConfig& config) {
    return config.hasAutoClosingPairs ? config.nAutoClosingPairs
                                      : config.nBrackets;
}

static bool InputSliceEq(Str text, int at, Str part) {
    return at >= 0 && len(part) >= 0 && at + len(part) <= len(text) &&
           (len(part) == 0 ||
            memcmp(text.s + at, part.s, (size_t)len(part)) == 0);
}

static bool InputEscapedAt(Str text, int at) {
    int slashes = 0;
    while (at > 0 && text.s[at - 1] == '\\') {
        slashes++;
        at--;
    }
    return (slashes & 1) != 0;
}

static bool InputPairBlocked(const AutoClosingPair& pair,
                             SyntaxContext context) {
    for (int i = 0; i < pair.nNotIn; i++) {
        if (pair.notIn[i] == context) {
            return true;
        }
    }
    return false;
}

static bool InputOneCodepoint(Str text) {
    uint32_t c = 0;
    return len(text) > 0 && Utf8At(text, 0, &c) == len(text);
}

static bool InputAutoCloseBefore(const LanguageConfig& config, Str all,
                                 int at) {
    if (at >= len(all)) {
        return true;
    }
    uint32_t c = 0;
    int n = Utf8At(all, at, &c);
    if (n <= 0 || c == ' ' || c == '\t' || c == '\r' || c == '\n') {
        return true;
    }
    return InputSliceEq(config.autoCloseBefore, 0, Str(all.s + at, n)) ||
           [&]() {
               for (int i = 0; i + n <= len(config.autoCloseBefore); i++) {
                   if (memcmp(config.autoCloseBefore.s + i, all.s + at,
                              (size_t)n) == 0) {
                       return true;
                   }
               }
               return false;
           }();
}

static SyntaxContext InputEditingContext(InputState* s, App* app, int at) {
    return InputSyntaxContextAt(s, app, InputValue(s), at);
}

static bool AutoClosedContains(const Vec<AutoClosedPairRange>& pairs,
                               int openStart, int openEnd, int closeStart,
                               int closeEnd) {
    for (int i = 0; i < len(pairs); i++) {
        const AutoClosedPairRange& p = pairs[i];
        if (p.openStart == openStart && p.openEnd == openEnd &&
            p.closeStart == closeStart && p.closeEnd == closeEnd) {
            return true;
        }
    }
    return false;
}

static bool AutoClosedContainsCloser(const Vec<AutoClosedPairRange>& pairs,
                                     int cursor, int index, int closeLen) {
    for (int i = 0; i < len(pairs); i++) {
        const AutoClosedPairRange& p = pairs[i];
        if (p.closeStart + index == cursor &&
            p.closeEnd - p.closeStart == closeLen) {
            return true;
        }
    }
    return false;
}

static void AutoClosedAdjust(Vec<AutoClosedPairRange>& pairs, int editStart,
                             int editEnd, int newLen) {
    int delta = newLen - (editEnd - editStart);
    int keep = 0;
    for (int i = 0; i < len(pairs); i++) {
        AutoClosedPairRange p = pairs[i];
        if (editEnd <= p.openStart) {
            p.openStart += delta;
            p.openEnd += delta;
            p.closeStart += delta;
            p.closeEnd += delta;
            pairs[keep++] = p;
        } else if (editStart >= p.openEnd && editEnd <= p.closeStart) {
            p.closeStart += delta;
            p.closeEnd += delta;
            pairs[keep++] = p;
        } else if (editStart < p.closeEnd) {
            continue;
        } else {
            pairs[keep++] = p;
        }
    }
    pairs.len = keep;
}

static AutoClosedPairRange* AutoClosedDup(const Vec<AutoClosedPairRange>& pairs,
                                          int* n) {
    *n = pairs.len;
    if (len(pairs) <= 0) {
        return nullptr;
    }
    auto* out = (AutoClosedPairRange*)malloc((size_t)len(pairs) *
                                             sizeof(AutoClosedPairRange));
    if (!out) {
        *n = 0;
        return nullptr;
    }
    memcpy(out, pairs.els, (size_t)len(pairs) * sizeof(AutoClosedPairRange));
    return out;
}

static void AutoClosedRestore(Vec<AutoClosedPairRange>& pairs,
                              const AutoClosedPairRange* src, int n) {
    VecClear(pairs);
    for (int i = 0; i < n; i++) {
        VecAppend(pairs, src[i]);
    }
}

static void UndoRecordAutoClosedPairs(UndoManager* m,
                                      const AutoClosedPairRange* before,
                                      int nBefore,
                                      const AutoClosedPairRange* after,
                                      int nAfter);

static bool InputTrySkipCloser(InputState* s, App* app, Window* win, Str typed,
                               const LanguageConfig& config) {
    if (!InputOneCodepoint(typed) || !s->selectedRange.IsEmpty()) {
        return false;
    }
    Str all = InputValue(s);
    int cursor = InputCursor(s);
    int count = InputClosingPairCount(config);
    for (int p = 0; p < count; p++) {
        AutoClosingPair pair = InputClosingPairAt(config, p);
        if (!pair.open || !pair.close) {
            continue;
        }
        for (int i = 0; i < len(pair.close); i++) {
            if (!InputSliceEq(pair.close, i, typed) ||
                !InputSliceEq(all, cursor - i, Str(pair.close.s, i)) ||
                !InputSliceEq(all, cursor,
                              Str(pair.close.s + i, len(pair.close) - i)) ||
                InputEscapedAt(all, cursor - i)) {
                continue;
            }
            SyntaxContext context = InputEditingContext(s, app, cursor);
            bool generated = AutoClosedContainsCloser(s->autoClosed, cursor, i,
                                                      len(pair.close));
            if (!generated && InputPairBlocked(pair, context) &&
                !(context == SyntaxContext::String &&
                  StrEq(pair.open, pair.close))) {
                continue;
            }
            s->selectedRange = SelectionAt(cursor + len(typed));
            s->selectionReversed = false;
            UpdatePreferredColumn(s);
            PauseBlink(s, app, win);
            Notify(app, win);
            return true;
        }
    }
    return false;
}

static Str InputAutoCloseText(InputState* s, App* app, Arena* a, Str typed,
                              const LanguageConfig& config, int at, int* caret,
                              int* openLen, int* closeLen) {
    *caret = -1;
    *openLen = 0;
    *closeLen = 0;
    if (!InputOneCodepoint(typed) ||
        !InputAutoCloseBefore(config, InputValue(s), at)) {
        return typed;
    }
    Str all = InputValue(s);
    int count = InputClosingPairCount(config);
    for (int p = 0; p < count; p++) {
        AutoClosingPair pair = InputClosingPairAt(config, p);
        if (!pair.open || !pair.close || len(pair.open) < len(typed) ||
            !InputSliceEq(pair.open, len(pair.open) - len(typed), typed)) {
            continue;
        }
        int prefix = len(pair.open) - len(typed);
        int start = at - prefix;
        if (!InputSliceEq(all, start, Str(pair.open.s, prefix))) {
            continue;
        }
        if (StrEq(pair.open, pair.close)) {
            uint32_t previous = 0;
            int previousAt = Utf8Prev(all, start);
            if (previousAt < start) {
                Utf8At(all, previousAt, &previous);
            }
            bool word =
                previousAt < start &&
                (previous >= 128 || (previous >= 'a' && previous <= 'z') ||
                 (previous >= 'A' && previous <= 'Z') ||
                 (previous >= '0' && previous <= '9') || previous == '_');
            if (word || InputEscapedAt(all, start)) {
                continue;
            }
        }
        if (InputPairBlocked(pair, InputEditingContext(s, app, start))) {
            continue;
        }
        char* joined = (char*)Alloc(a, len(typed) + len(pair.close) + 1);
        if (!joined) {
            return typed;
        }
        memcpy(joined, typed.s, (size_t)len(typed));
        memcpy(joined + len(typed), pair.close.s, (size_t)len(pair.close));
        joined[len(typed) + len(pair.close)] = 0;
        *caret = at + len(typed);
        *openLen = pair.open.len;
        *closeLen = pair.close.len;
        return Str(joined, len(typed) + len(pair.close));
    }
    return typed;
}

static bool InputAutoCloseDeletion(InputState* s, App* app, Selection* out) {
    if (!s || s->kind != InputKind::Editor || !s->autoClose ||
        !s->selectedRange.IsEmpty() || len(s->extraCursors) > 0) {
        return false;
    }
    Str all = InputValue(s);
    int cursor = InputCursor(s);
    LanguageConfig config = InputLanguageConfig(app, s->highlighter.Language());
    int count = InputClosingPairCount(config);
    for (int i = 0; i < count; i++) {
        AutoClosingPair pair = InputClosingPairAt(config, i);
        int start = cursor - len(pair.open);
        if (!pair.open || !pair.close || !InputSliceEq(all, start, pair.open) ||
            !InputSliceEq(all, cursor, pair.close) ||
            InputEscapedAt(all, start)) {
            continue;
        }
        bool generated = AutoClosedContains(s->autoClosed, start, cursor,
                                            cursor, cursor + len(pair.close));
        if (!generated &&
            InputPairBlocked(pair, InputEditingContext(s, app, start))) {
            continue;
        }
        *out = {start, cursor + pair.close.len};
        return true;
    }
    return false;
}

struct HighlightChange {
    InputState* state;
    explicit HighlightChange(InputState* s) : state(s) {
        if (state) state->highlightChangeDepth++;
    }
    ~HighlightChange() { Finish(); }
    void Finish() {
        if (state && --state->highlightChangeDepth == 0 &&
            state->hasPendingEdit && state->highlighter.update) {
            InputDriveHighlighter(state, LayoutModeIsFolding(state->mode));
        }
        state = nullptr;
    }
};

// The range an edit replaces: the one it names, else the marked text (a
// commit replaces whatever the input method had provisionally put in, not
// the selection: the marked text is what the candidate was standing in for),
// else the selection. Token boundaries widen it unless the token store is
// replaying or has validated the edit, and range_from_utf16 clamps both ends
// into the document, so a stale or out-of-range edit lands at the end rather
// than past it.
static Selection ResolveEditRange(const InputState* s, const Selection* range) {
    Selection r = range           ? *range
                  : s->imeMarking ? s->imeMarked
                                  : s->selectedRange;
    if (!s->tokens || (!s->tokens->replaying && !s->tokens->validatedEdit)) {
        InputNormalizeTokenRange(s, &r.start, &r.end);
    }
    int n = len(InputValue(s));
    r.start = ClampI(r.start, 0, n);
    r.end = ClampI(r.end, r.start, n);
    return r;
}

// Open an undo step for an edit that reaches one cursor, when a snippet has the
// tab stop there in other places too. Returns whether it did;
// FinishRepeatedEdit brings the edit to those places.
static bool BeginRepeatedEdit(InputState* s) {
    if (!InputIsInRepeatedStop(s)) return false;
    int n = 0;
    CursorSelection* all = AllCursors(GetTempArena(), s, &n);
    UndoBeginTransaction(&s->undo);
    UndoRecordSelections(&s->undo, all, n, nullptr, 0);
    return true;
}

static void FinishRepeatedEdit(InputState* s, App* app, Window* win) {
    InputRepeatSnippetStop(s, app, win);
    UndoCommitTransaction(&s->undo);
}

static bool ReplaceTextInRange(InputState* s, App* app, Window* win,
                               const Selection* range, Str newText);

bool InputReplaceTextInRange(InputState* s, App* app, Window* win,
                             const Selection* range, Str newText) {
    // A batch and a replayed step name every place themselves, and so does an
    // edit that goes to several cursors.
    bool alone = !s->holdEditBatch && !UndoIsIgnoring(&s->undo) &&
                 (range || s->imeMarking || len(s->extraCursors) == 0);
    bool repeats = alone && BeginRepeatedEdit(s);
    bool ok = ReplaceTextInRange(s, app, win, range, newText);
    if (repeats) FinishRepeatedEdit(s, app, win);
    return ok;
}

static bool ReplaceTextInRange(InputState* s, App* app, Window* win,
                               const Selection* range, Str newText) {
    HighlightChange highlightChange(s);
    bool hasIntent = s->undo.hasPendingIntent;
    EditIntent requested = s->undo.pendingIntent;
    s->undo.hasPendingIntent = false;
    if (!InputIsEditable(s)) {
        return false;
    }
    // replace_text_in_ranges: "Every edit invalidates provider responses for
    // the previous document, including deletion and indentation which do not
    // trigger completion." Typing asks again once the edit is in.
    InputHideContextMenu(s);
    InputClearInlineCompletion(s);
    // pause_blink_cursor, for every edit and before the cursors fan out: a
    // caret caught in its dark half comes back lit, whichever path the text
    // arrives by (a keystroke, the input method, a direct call).
    PauseBlink(s, app, win);
    if (InputIsMultiLine(s)) {
        // A keystroke with several cursors goes to all of them. An edit that
        // names its range — the input method, an undo, a server's edit list
        // — is about the active one and drops the others.
        bool multiCursor = !range && !s->imeMarking && len(s->extraCursors) > 0;
        if (multiCursor) {
            return ReplaceAtEveryCursor(s, app, win, newText, hasIntent,
                                        requested);
        }
        if (range) {
            InputRemoveExtraCursors(s);
        }
    }
    Selection selBefore = s->selectedRange;

    Arena* tmp = GetTempArena();
    Str text = NormalizeInput(tmp, s, newText);
    Selection r = ResolveEditRange(s, range);
    Str before = InputValue(s);
    int pairedCaret = -1;
    int pairedOpenLen = 0;
    int pairedCloseLen = 0;
    LanguageConfig language = LanguageConfig::Default();
    bool languageEdit = s->kind == InputKind::Editor && s->autoClose &&
                        !range && !s->imeMarking && r.IsEmpty() &&
                        len(s->extraCursors) == 0;
    // Skip-over as a pure cursor move: Rust keys it on the range being the
    // caret, whether the platform named that range or left it to the
    // selection — not on a replay or a silent edit the editor made itself.
    bool skipEdit = s->kind == InputKind::Editor && s->autoClose &&
                    !s->imeMarking && r.IsEmpty() &&
                    r.start == InputCursor(s) && len(s->extraCursors) == 0 &&
                    !s->silentReplace && !UndoIsIgnoring(&s->undo);
    if (skipEdit) {
        language = InputLanguageConfig(app, s->highlighter.Language());
        if (InputTrySkipCloser(s, app, win, text, language)) {
            return true;
        }
    }
    if (languageEdit) {
        language = InputLanguageConfig(app, s->highlighter.Language());
        text =
            InputAutoCloseText(s, app, tmp, text, language, r.start,
                               &pairedCaret, &pairedOpenLen, &pairedCloseLen);
    }
    // The document as it was, which push_history indexes and an invalid edit
    // is rolled back to.
    Str oldAll = StrDup(tmp, before);

    // adjust_folds_for_edit, before the splice, because the line numbers a
    // fold is written in are the old document's. A fold or a candidate that
    // spans the edited lines is dropped — its text is not what it was — and
    // the ones below it move by however many lines the edit added or took.
    if (LayoutModeIsFolding(s->mode)) {
        int editStartLine = RopeOffsetToPoint(before, r.start).row;
        int editEndLine = RopeOffsetToPoint(before, r.end).row;
        int removed = editEndLine - editStartLine;
        int added = 0;
        for (int i = 0; i < len(text); i++) {
            if (text.s[i] == '\n') {
                added++;
            }
        }
        FoldMapAdjustForEdit(&s->folds, editStartLine, editEndLine,
                             added - removed);
    }

    int nPairsBefore = 0;
    AutoClosedPairRange* pairsBefore = nullptr;
    if (!UndoIsIgnoring(&s->undo)) {
        pairsBefore = AutoClosedDup(s->autoClosed, &nPairsBefore);
    }

    TextSplice(s, r.start, r.end, text);
    int newOffset = r.start + len(text);
    if (newOffset > len(s->text)) {
        newOffset = len(s->text);
    }
    bool maskChanged = false;

    if (InputIsSingleLine(s)) {
        Str pending = InputValue(s);
        // Only reject the edit if the old text was valid, so a default_value
        // that does not conform cannot trap the field: the user can still edit
        // their way out of it.
        if (!IsValidInput(s, pending) && IsValidInput(s, oldAll)) {
            TextSet(s, oldAll);
            if (pairsBefore) {
                AutoClosedRestore(s->autoClosed, pairsBefore, nPairsBefore);
                free(pairsBefore);
            }
            return false;
        }
        if (!MaskIsNone(s->maskPattern)) {
            Str maskText =
                MaskApplyWithCursor(tmp, s->maskPattern, pending, &newOffset);
            maskChanged = !base::StrEq(maskText, pending);
            TextSet(s, maskText);
        }
    }

    if (!UndoIsIgnoring(&s->undo)) {
        AutoClosedAdjust(s->autoClosed, r.start, r.end, len(text));
        if (pairedCaret >= 0 && pairedOpenLen > 0 && pairedCloseLen > 0) {
            AutoClosedPairRange rec;
            rec.openStart = pairedCaret - pairedOpenLen;
            rec.openEnd = pairedCaret;
            rec.closeStart = pairedCaret;
            rec.closeEnd = pairedCaret + pairedCloseLen;
            VecAppend(s->autoClosed, rec);
        }
    }

    // adjust_annotations, or reset_annotations when masking rewrote the
    // whole document and recorded ranges no longer point at anything.
    if (maskChanged) {
        InputDecorationsReset(s);
    } else {
        InputDecorationsAdjustForEdit(s, r, len(text));
    }
    if (maskChanged) {
        // Masking rewrites the whole document, so a segment-based entry no
        // longer matches it — record a whole-document change instead, and
        // undo/redo can restore the text exactly.
        Selection after = SelectionAt(newOffset);
        PushHistory(s, oldAll, Selection{0, len(oldAll)}, InputValue(s), true,
                    EditIntent::Atomic, selBefore, &after);
    } else {
        Selection after =
            SelectionAt(pairedCaret >= 0 ? pairedCaret : newOffset);
        PushHistory(s, oldAll, r, text, hasIntent, requested, selBefore,
                    after.end == r.start + len(text) ? nullptr : &after);
    }
    if (!UndoIsIgnoring(&s->undo)) {
        UndoRecordAutoClosedPairs(&s->undo, pairsBefore, nPairsBefore,
                                  s->autoClosed.els, len(s->autoClosed));
    }
    free(pairsBefore);

    s->cursorLineEndAffinity = false;
    s->selectedRange = SelectionAt(newOffset);
    if (pairedCaret >= 0) {
        s->selectedRange = SelectionAt(pairedCaret);
    }
    s->selectionReversed = false;
    s->hasSelectedWordRange = false;
    // The text went in for real, so there is nothing provisional left.
    bool wasComposing = s->imeMarking;
    s->imeMarking = false;
    s->imeMarked = {};
    // A commit ends the composition, and neither platform follows it with an
    // unmark: macOS delivers `insertText:` for the confirmed candidate, and
    // Windows a GCS_RESULTSTR. Leaving the transaction open would merge every
    // later edit into it, so an undo would take back the whole of what was
    // typed after the composition — and put the caret back where the first
    // candidate started.
    if (wasComposing) {
        UndoCommitTransaction(&s->undo);
    }
    UpdatePreferredColumn(s);
    // update_search: every edit goes through here, so a find bar left open
    // follows what is typed.
    InputUpdateSearch(s);
    InputDismissTouchSelection(s, app, win);
    UpdateAutoGrowRows(s);
    // The caret reveal below needs this edit's wrapped rows and height.
    if (win) {
        InputAutoGrowCatchUp(s, &win->paint);
    }
    // The colours the document names may have moved or changed, and so may
    // what a language server said about it, so the row builder asks both
    // again next frame — `Lsp::update`, which is the pair together.
    s->documentColorsDirty = true;
    s->semanticTokensDirty = true;
    InputClearDocumentHighlights(s);
    // on_text_typed, which a silent replace skips: an edit the editor made
    // on the reader's behalf is not typing, so it asks for no suggestion.
    if (!s->silentReplace) {
        InputScheduleInlineCompletion(s);
    }
    // element.rs layout_cursors follows the caret on the frame an edit moved
    // it. The edge is cursor_surrounding_padding — the same one resize reveal
    // uses — and reveal_row keeps the whole visual row inside even when that
    // padding is larger than the viewport. The new single-line advance is
    // available after shaping in prepaint.
    if (InputIsMultiLine(s)) {
        float lineH = s->lastLineH > 0 ? s->lastLineH : kInputLineH;
        double y = InputOffsetDisplayY(s, InputCursor(s), lineH);
        float edge = InputLayoutCursorEdge(s, lineH, s->viewH);
        float wasX = s->scrollX;
        if (s->viewH > 0) {
            s->scrollY =
                InputRevealRowF64(s->scrollY, y, lineH, s->viewH, edge);
            InputClampScrollY(s, s->viewH);
        }
        s->scrollX = wasX;
    } else {
        s->revealSingleLineCaret = true;
    }
    highlightChange.Finish();
    if (!s->holdEditBatch) {
        EditBatchClear(s);
    }
    if (!s->imeHaveOriginal) {
        InputEdit edit = maskChanged
                             ? InputEdit::New(oldAll, Selection{0, len(oldAll)},
                                              InputValue(s))
                             : InputEdit::New(oldAll, r, text);
        EditBatchPush(s, edit);
    }
    if (!s->holdEditBatch) {
        EmitEditsAndChange(s, app, win);
    }
    Notify(app, win);
    return true;
}

void InputSetAutoClose(InputState* s, bool enabled, App* app, Window* win) {
    if (!s || s->autoClose == enabled) {
        return;
    }
    s->autoClose = enabled;
    Notify(app, win);
}

void InputSetSmartIndent(InputState* s, bool enabled, App* app, Window* win) {
    if (!s || s->smartIndent == enabled) {
        return;
    }
    s->smartIndent = enabled;
    Notify(app, win);
}

void InputSetIndentWithTab(InputState* s, bool enabled, App* app, Window* win) {
    if (!s || s->indentWithTab == enabled) {
        return;
    }
    s->indentWithTab = enabled;
    Notify(app, win);
}

void InputSetLineNumber(InputState* s, bool lineNumber, App* app, Window* win) {
    // set_line_number: a code editor whose gutter is already as asked says
    // nothing, so an observer that sets it from the notify stops. Any other
    // layout mode still notifies, and changes nothing.
    if (!s) {
        return;
    }
    if (s->mode.kind == LayoutModeKind::CodeEditor) {
        if (s->mode.lineNumber == lineNumber) {
            return;
        }
        s->mode.lineNumber = lineNumber;
    }
    Notify(app, win);
}

void InputSetActiveLineOnlyWhenFocused(InputState* s, bool enabled, App* app,
                                       Window* win) {
    // Rust changes it only on a CodeEditor; the flag is kept for any kind
    // here (see LayoutMode) and LayoutModeIsActiveLineOnlyWhenFocused gates.
    if (!s || s->mode.activeLineOnlyWhenFocused == enabled) {
        return;
    }
    s->mode.activeLineOnlyWhenFocused = enabled;
    Notify(app, win);
}

// typing_intent: the intent of a batch the caller did not label. Inserting
// text at collapsed cursors is typing; anything else stands on its own.
static EditIntent TypingIntent(const Selection* ranges, int n, Str newText) {
    if (len(newText) == 0) {
        return EditIntent::Atomic;
    }
    for (int i = 0; i < len(newText); i++) {
        if (newText.s[i] == '\n' || newText.s[i] == '\r') {
            return EditIntent::Atomic;
        }
    }
    for (int i = 0; i < n; i++) {
        if (!ranges[i].IsEmpty()) {
            return EditIntent::Atomic;
        }
    }
    return EditIntent::Typing;
}

bool InputReplaceTextInRanges(InputState* s, App* app, Window* win,
                              const Selection* ranges, const Str* texts,
                              int n) {
    HighlightChange highlightChange(s);
    bool hasIntent = s->undo.hasPendingIntent;
    EditIntent requested = s->undo.pendingIntent;
    s->undo.hasPendingIntent = false;
    if (!InputIsEditable(s) || n <= 0) {
        return false;
    }
    Arena* a = GetTempArena();
    // Highest offset first, so each edit leaves the ones below it where they
    // were.
    auto* desc = (int*)Alloc(a, n * (int)sizeof(int));
    for (int i = 0; i < n; i++) {
        int j = i;
        // An empty range at the start of another edit goes after it, so the
        // insertion stays in front.
        while (j > 0 && (ranges[desc[j - 1]].start < ranges[i].start ||
                         (ranges[desc[j - 1]].start == ranges[i].start &&
                          ranges[desc[j - 1]].end < ranges[i].end))) {
            desc[j] = desc[j - 1];
            j--;
        }
        desc[j] = i;
    }
    // The cursors as the user left them, for an undo to put back. A delete
    // has already expanded them over the text it removes, so they collapse
    // back to the side they came from (collapse_for_intent).
    int nBefore = 0;
    CursorSelection* before = AllCursors(a, s, &nBefore);
    EditIntent collapse = hasIntent ? requested : EditIntent::Atomic;
    for (int i = 0; i < nBefore; i++) {
        if (collapse == EditIntent::Backspace) {
            before[i].range = SelectionAt(before[i].range.end);
            before[i].reversed = false;
        } else if (collapse == EditIntent::DeleteForward) {
            before[i].range = SelectionAt(before[i].range.start);
            before[i].reversed = false;
        }
    }
    // Several edits are one undo step; a single one records directly, which
    // keeps it eligible for the manager's typing coalescing.
    bool group = n > 1;
    if (group) {
        UndoBeginTransaction(&s->undo);
    }
    bool ownBatch = !s->holdEditBatch;
    if (ownBatch) {
        s->holdEditBatch = true;
        EditBatchClear(s);
    }
    bool ok = true;
    for (int k = 0; k < n; k++) {
        int i = desc[k];
        s->undo.hasPendingIntent = hasIntent;
        s->undo.pendingIntent = requested;
        Selection r = ranges[i];
        if (!InputReplaceTextInRange(s, app, win, &r, texts[i])) {
            ok = false;
        }
    }
    // The resulting cursors: one collapsed after each edit's inserted text,
    // read in ascending order with the growth of the edits before it.
    Str t = InputValue(s);
    auto* result = (int*)Alloc(a, n * (int)sizeof(int));
    int delta = 0;
    for (int k = n - 1; k >= 0; k--) {
        int i = desc[k];
        int off = ranges[i].start + delta + len(texts[i]);
        result[i] = off > len(t) ? len(t) : off;
        delta += len(texts[i]) - (ranges[i].end - ranges[i].start);
    }
    auto* out = (CursorSelection*)Alloc(a, n * (int)sizeof(CursorSelection));
    for (int i = 0; i < n; i++) {
        out[i] = CursorSelection{};
        out[i].range = SelectionAt(result[i]);
    }
    SetAllCursors(s, out, n);
    InputMergeOverlappingCursors(s);
    s->cursorLineEndAffinity = false;
    s->hasSelectedWordRange = false;
    UpdatePreferredColumn(s);
    if (group) {
        // Recorded before the bracket closes, so the cursors travel with the
        // step and not with whatever step happened to be on top.
        int nAfter = 0;
        CursorSelection* after = AllCursors(a, s, &nAfter);
        UndoRecordSelections(&s->undo, before, nBefore, after, nAfter);
        UndoCommitTransaction(&s->undo);
    }
    if (ownBatch) {
        s->holdEditBatch = false;
        if (InputLastEditCount(s) > 0) {
            EmitEditsAndChange(s, app, win);
        }
    }
    Notify(app, win);
    return ok;
}

// replace_text_in_range with several cursors: the same text at each of them,
// as one batch with the keystroke's intent, so a run of them coalesces into
// one undo just like single-cursor typing.
static bool ReplaceAtEveryCursor(InputState* s, App* app, Window* win,
                                 Str newText, bool hasIntent,
                                 EditIntent requested) {
    InputMergeOverlappingCursors(s);
    Arena* a = GetTempArena();
    int n = 0;
    CursorSelection* all = AllCursors(a, s, &n);
    auto* ranges = (Selection*)Alloc(a, n * (int)sizeof(Selection));
    auto* texts = (Str*)Alloc(a, n * (int)sizeof(Str));
    for (int i = 0; i < n; i++) {
        ranges[i] = all[i].range;
        texts[i] = newText;
    }
    EditIntent intent =
        hasIntent ? requested : TypingIntent(ranges, n, newText);
    UndoBeginTransactionWith(&s->undo, intent);
    s->undo.hasPendingIntent = true;
    s->undo.pendingIntent = intent;
    bool ok = InputReplaceTextInRanges(s, app, win, ranges, texts, n);
    UndoCommitTransaction(&s->undo);
    return ok;
}

bool InputIsComposing(const InputState* s) {
    return s && s->imeMarking;
}

bool InputMarkedRange(const InputState* s, Selection* out) {
    if (!InputIsComposing(s)) {
        return false;
    }
    if (out) {
        *out = s->imeMarked;
    }
    return true;
}

void InputUnmarkText(InputState* s, App* app, Window* win) {
    if (!s || (!s->imeMarking && !s->imeHaveOriginal)) {
        return;
    }
    const bool hadMarked = s->imeMarking;
    const EntityId owner = s->imeRenderOwner;
    s->imeMarking = false;
    s->imeMarked = {};
    // Keep all the candidates in one undo transaction. Only a composition has
    // one to close: committing without it would close a group the host opened.
    if (hadMarked) {
        FinishRepeatedEdit(s, app, win);
    }
    if (s->imeHaveOriginal) {
        if (StrEq(s->imeOriginal, InputValue(s))) {
            StrFree(s->imeOriginal);
            s->imeOriginal = {};
            s->imeHaveOriginal = false;
        } else if (s->emitEvents) {
            // Some keyboards finish a committed word with only unmark.
            EmitEditsAndChange(s, app, win);
        }
    }
    if (hadMarked && owner.IsValid() && app) {
        NotifyEntity(app, owner, win);
    } else {
        Notify(app, win);
    }
}

void InputReplaceAndMarkText(InputState* s, App* app, Window* win,
                             const Selection* range, Str newText,
                             const Selection* sel) {
    HighlightChange highlightChange(s);
    if (!s) return;
    bool editable = InputIsEditable(s);
    UndoSetEnabled(&s->undo, editable);
    if (!editable) {
        return;
    }
    bool hasIntent = s->undo.hasPendingIntent;
    EditIntent requested = s->undo.pendingIntent;
    s->undo.hasPendingIntent = false;
    Selection selBefore = s->selectedRange;
    bool startsComposition = !s->imeMarking;
    bool opensTransaction = startsComposition || s->undo.transactionDepth == 0;
    if (opensTransaction) {
        // "Even a canceled preedit separates the typing gestures on either
        // side; its no-op transaction must not reconnect those gestures."
        UndoBreakCoalescing(&s->undo);
        UndoBeginTransaction(&s->undo);
        // Undo brings back every cursor, not only the one composed at.
        int n = 0;
        CursorSelection* all = AllCursors(GetTempArena(), s, &n);
        UndoRecordSelections(&s->undo, all, n, nullptr, 0);
    }
    // Collapse any extra cursors so we never leave stale secondary cursors
    // behind.
    InputRemoveExtraCursors(s);
    if (win && BlinkVisible(app, s->blink)) {
        PauseBlink(s, app, win);
    }
    Arena* tmp = GetTempArena();
    Str text = NormalizeInput(tmp, s, newText);
    Selection r = ResolveEditRange(s, range);
    Str before = InputValue(s);
    Str oldAll = StrDup(tmp, before);
    // Marked text does not emit a change, so the batch waiting for the
    // next one is empty. The first candidate remembers the document it
    // replaced; a later candidate keeps that original.
    EditBatchClear(s);
    if (!s->imeHaveOriginal) {
        s->imeOriginal = StrDup(before);
        s->imeHaveOriginal = true;
    }
    // The pairs the editor inserted move with the composition, and the
    // transaction keeps them from before it, the way the committed path does.
    int nPairsBefore = 0;
    AutoClosedPairRange* pairsBefore = nullptr;
    if (!UndoIsIgnoring(&s->undo)) {
        pairsBefore = AutoClosedDup(s->autoClosed, &nPairsBefore);
    }
    TextSplice(s, r.start, r.end, text);
    if (InputIsSingleLine(s)) {
        // The same rule the committed path uses: only refuse the edit when it
        // is the edit that broke the field, so a value that never conformed
        // cannot trap it.
        Str pending = InputValue(s);
        if (!IsValidInput(s, pending) && IsValidInput(s, oldAll)) {
            TextSet(s, oldAll);
            free(pairsBefore);
            if (startsComposition) {
                StrFree(s->imeOriginal);
                s->imeOriginal = {};
                s->imeHaveOriginal = false;
            }
            if (opensTransaction) UndoCommitTransaction(&s->undo);
            return;
        }
    }
    if (!UndoIsIgnoring(&s->undo)) {
        AutoClosedAdjust(s->autoClosed, r.start, r.end, len(text));
    }
    InputDecorationsAdjustForEdit(s, r, len(text));
    InputClearDocumentHighlights(s);
    s->cursorLineEndAffinity = false;
    if (len(text) == 0) {
        // An empty insert is the composition being abandoned: the caret goes
        // back where it started and nothing is marked.
        s->selectedRange = SelectionAt(r.start);
        s->imeMarking = false;
        s->imeMarked = {};
    } else {
        s->imeMarking = true;
        s->imeMarked = Selection{r.start, r.start + len(text)};
        if (sel) {
            int lo = r.start + sel->start;
            int hi = r.start + sel->end;
            int end = r.start + len(text);
            s->selectedRange =
                Selection{lo < r.start ? r.start : (lo > end ? end : lo),
                          hi < r.start ? r.start : (hi > end ? end : hi)};
        } else {
            s->selectedRange = SelectionAt(r.start + len(text));
        }
    }
    s->selectionReversed = false;
    s->hasSelectedWordRange = false;
    // Every candidate is a change inside the open transaction, so an undo
    // after the composition takes the whole of it back rather than stepping
    // through the candidates one at a time.
    Selection after = s->selectedRange;
    PushHistory(s, oldAll, r, text, hasIntent, requested, selBefore, &after);
    if (!UndoIsIgnoring(&s->undo)) {
        UndoRecordAutoClosedPairs(&s->undo, pairsBefore, nPairsBefore,
                                  s->autoClosed.els, len(s->autoClosed));
    }
    free(pairsBefore);
    UpdatePreferredColumn(s);
    UpdateAutoGrowRows(s);
    if (len(text) == 0) {
        FinishRepeatedEdit(s, app, win);
    }
    Notify(app, win);
}

// with_edits_allowed: disabled and readonly reject what the *user* does; a
// programmatic write always goes through.
struct EditsAllowed {
    InputState* s;
    bool wasDisabled;
    bool wasReadonly;

    explicit EditsAllowed(InputState* state)
        : s(state), wasDisabled(state->disabled), wasReadonly(state->readonly) {
        UndoSetEnabled(&s->undo, !wasDisabled && !wasReadonly);
        s->disabled = false;
        s->readonly = false;
    }
    ~EditsAllowed() {
        s->disabled = wasDisabled;
        s->readonly = wasReadonly;
    }
};

void InputReplaceRanges(InputState* s, App* app, Window* win,
                        const Selection* ranges, const Str* texts, int n) {
    if (!s || !ranges || !texts || n <= 0) {
        return;
    }
    Str text = InputValue(s);
    Arena* a = GetTempArena();
    auto* sorted = (Selection*)Alloc(a, n * (int)sizeof(Selection));
    auto* parts = (Str*)Alloc(a, n * (int)sizeof(Str));
    // Taken back to front and sorted stably, so several insertions at one
    // offset are applied last to first and end up in the order given.
    for (int k = 0; k < n; k++) {
        const Selection& given = ranges[n - 1 - k];
        Selection r;
        r.start = RopeClipOffset(text, given.start, Bias::Left);
        r.end = given.start < given.end
                    ? RopeClipOffset(text, given.end, Bias::Right)
                    : r.start;
        int j = k;
        while (j > 0 && (sorted[j - 1].start < r.start ||
                         (sorted[j - 1].start == r.start &&
                          sorted[j - 1].end < r.end))) {
            sorted[j] = sorted[j - 1];
            parts[j] = parts[j - 1];
            j--;
        }
        sorted[j] = r;
        parts[j] = texts[n - 1 - k];
    }
    for (int i = 1; i < n; i++) {
        if (sorted[i].end > sorted[i - 1].start) {
            return;
        }
    }
    if (s->imeMarking) {
        s->imeMarking = false;
        UndoCommitTransaction(&s->undo);
    }
    PauseBlink(s, app, win);
    EditsAllowed allow(s);
    s->undo.hasPendingIntent = true;
    s->undo.pendingIntent = EditIntent::Atomic;
    InputReplaceTextInRanges(s, app, win, sorted, parts, n);
}

static void ReplaceText(InputState* s, App* app, Window* win, Str value) {
    EditsAllowed allow(s);
    s->undo.hasPendingIntent = true;
    s->undo.pendingIntent = EditIntent::Atomic;
    Selection all = {0, len(InputValue(s))};
    InputReplaceTextInRange(s, app, win, &all, value);
}

// reset_selection: a single-line field puts the caret at the end, matching an
// HTML <input>; a multi-line one goes back to 0..0.
static void ResetSelection(InputState* s) {
    InputRemoveExtraCursors(s);
    s->cursorLineEndAffinity = false;
    if (InputIsSingleLine(s)) {
        s->selectedRange = SelectionAt(len(InputValue(s)));
        s->scrollX = 0;
        s->revealSingleLineCaret = false;
    } else {
        s->selectedRange = {};
    }
    s->selectionReversed = false;
    s->hasSelectedWordRange = false;
}

// set_value(): the programmatic write, which is not an edit — it clears the
// undo history rather than becoming a step in it. Rust takes a window and a
// context because it emits and notifies; this one suppresses both, so seeding
// a field before the window exists is the same call as changing it later.
static void InstallTokens(InputState* s, const InputContent& content) {
    bool supported = s->kind != InputKind::Editor && MaskIsNone(s->maskPattern);
    bool textKept = StrEq(InputValue(s), content.text);
    InlineTokenStore* store = InputTokenStore(s, len(content.tokens) > 0);
    if (!store) {
        return;
    }
    InlineTokenSpansClear(&store->spans);
    if (!supported || !textKept) {
        return;
    }
    for (int i = 0; i < len(content.tokens); i++) {
        VecAppend(store->spans, InlineTokenSpanDup(content.tokens[i]));
    }
}

void InputSetUndoGroupInterval(InputState* s, double milliseconds) {
    UndoSetGroupInterval(&s->undo, milliseconds);
}

void InputSetValue(InputState* s, Str value) {
    App* app = nullptr;
    Window* win = nullptr;
    if (s->tokens) {
        InlineTokenSpansClear(&s->tokens->spans);
    }
    // reset_annotations: the text is replaced wholesale.
    InputDismissSignatureHelp(s);
    UndoSetIgnoring(&s->undo, true);
    s->emitEvents = false;
    ReplaceText(s, app, win, value);
    UndoSetIgnoring(&s->undo, false);
    s->emitEvents = true;
    // set_value stays silent and leaves nothing for the next change.
    EditBatchClear(s);
    StrFree(s->imeOriginal);
    s->imeOriginal = {};
    s->imeHaveOriginal = false;
    VecClear(s->autoClosed);
    ResetSelection(s);
    UndoClear(&s->undo);
    Notify(app, win);
}

void InputDefaultValue(InputState* s, Str value) {
    HighlightChange highlightChange(s);
    // `self.text = Rope::from(self.normalize_input(&text))`, and the
    // pending update that has the highlighter read it on the next render —
    // which TextSet's whole-document edit is here.
    TextSet(s, NormalizeInput(GetTempArena(), s, value));
    UpdateAutoGrowRows(s);
}

void InputSetValue(InputState* s, const InputContent& content) {
    InputSetValue(s, content.text);
    InstallTokens(s, content);
}

static InlineTokenError CheckTokenMode(const InputState* s) {
    if (s->imeMarking) {
        return InlineTokenError::CompositionActive;
    }
    const InlineTokenStore* store = InputTokenStore(s);
    if (s->kind == InputKind::Editor || s->masked || (store && store->secret) ||
        !MaskIsNone(s->maskPattern)) {
        return InlineTokenError::UnsupportedMode;
    }
    return InlineTokenError::Ok;
}

InlineTokenError InputSetTokens(InputState* s, App* app, Window* win,
                                const InputContent& content) {
    if (!s) return InlineTokenError::UnsupportedMode;
    InlineTokenError mode = CheckTokenMode(s);
    if (mode != InlineTokenError::Ok) return mode;
    if (!StrEq(InputValue(s), content.text))
        return InlineTokenError::TextMismatch;
    auto splits = [&](Selection range) {
        return TokenBoundary(content.tokens, range.start, Bias::Left) !=
                   range.start ||
               TokenBoundary(content.tokens, range.end, Bias::Left) != range
                                                                           .end;
    };
    if (splits(s->selectedRange)) return InlineTokenError::SplitsSelection;
    for (const CursorSelection& cursor : s->extraCursors) {
        if (splits(cursor.range)) return InlineTokenError::SplitsSelection;
    }
    const Vec<InlineTokenSpan>* old = InputTokens(s);
    bool same = (old ? len(old) : 0) == len(content.tokens);
    for (int i = 0; same && i < len(content.tokens); i++) {
        const auto& before = (*old)[i];
        const auto& after = content.tokens[i];
        same = before.start == after.start && before.end == after.end &&
               InlineTokenEq(before.token, after.token);
    }
    if (!same) {
        InstallTokens(s, content);
        s->docVersion++;
        Notify(app, win);
    }
    return InlineTokenError::Ok;
}

InlineTokenError InputReplaceRangeWithToken(InputState* s, App* app,
                                            Window* win, int start, int end,
                                            InlineToken token) {
    if (!s) {
        return InlineTokenError::InvalidRange;
    }
    InlineTokenError err = CheckTokenMode(s);
    if (err != InlineTokenError::Ok) {
        return err;
    }
    err = token.Validate();
    if (err != InlineTokenError::Ok) {
        return err;
    }
    Str text = InputValue(s);
    if (start < 0 || end < start || end > len(text)) {
        return InlineTokenError::InvalidRange;
    }
    if (start != end) {
        InputContent probe = InputContent::New(text);
        err = probe.WithToken(start, end, token);
        VecReset(probe.tokens);
        if (err != InlineTokenError::Ok &&
            err != InlineTokenError::OverlappingTokens) {
            return err;
        }
    }
    InputNormalizeTokenRange(s, &start, &end);
    if (start < 0) {
        start = 0;
    }
    if (end > len(text)) {
        end = len(text);
    }
    if (end < start) {
        end = start;
    }
    Arena* tmp = GetTempArena();
    StrBuilder next;
    next.Append(Str(text.s, start));
    next.Append(token.text);
    next.Append(Str(text.s + end, len(text) - end));
    Str built = next.TakeStr();
    Str normalized = NormalizeInput(tmp, s, built);
    if (!StrEq(normalized, built)) {
        StrFree(built);
        return InlineTokenError::TextMismatch;
    }
    if (!IsValidInput(s, normalized) && IsValidInput(s, text)) {
        StrFree(built);
        return InlineTokenError::ValidationRejected;
    }
    const Vec<InlineTokenSpan>* spans = InputTokens(s);
    if (spans) {
        for (int i = 0; i < len(spans); i++) {
            const InlineTokenSpan& span = (*spans)[i];
            if (span.start == start && span.end == end &&
                InlineTokenEq(span.token, token)) {
                StrFree(built);
                return InlineTokenError::Ok;
            }
        }
    }
    InlineTokenStore* store = InputTokenStore(s, true);
    if (store->hasPending) {
        InlineTokenFree(&store->pending);
    }
    store->pending = InlineTokenDup(token);
    store->hasPending = true;
    store->validatedEdit = true;
    UndoBreakCoalescing(&s->undo);
    s->undo.hasPendingIntent = true;
    s->undo.pendingIntent = EditIntent::Atomic;
    Selection range = {start, end};
    InputReplaceTextInRange(s, app, win, &range, token.text);
    store->validatedEdit = false;
    if (store->hasPending) {
        InlineTokenFree(&store->pending);
        store->hasPending = false;
    }
    StrFree(built);
    return InlineTokenError::Ok;
}

InlineTokenError InputReplaceWithToken(InputState* s, App* app, Window* win,
                                       InlineToken token) {
    if (!s) {
        return InlineTokenError::InvalidRange;
    }
    return InputReplaceRangeWithToken(s, app, win, s->selectedRange.start,
                                      s->selectedRange.end, token);
}

void InputReplaceAll(InputState* s, App* app, Window* win, Str value) {
    ReplaceText(s, app, win, value);
    ResetSelection(s);
    Notify(app, win);
}

void InputInsert(InputState* s, App* app, Window* win, Str value) {
    EditsAllowed allow(s);
    s->undo.hasPendingIntent = true;
    s->undo.pendingIntent = EditIntent::Atomic;
    Selection at = SelectionAt(InputCursor(s));
    InputReplaceTextInRange(s, app, win, &at, value);
    s->selectedRange = SelectionAt(s->selectedRange.end);
}

void InputReplace(InputState* s, App* app, Window* win, Str value) {
    EditsAllowed allow(s);
    s->undo.hasPendingIntent = true;
    s->undo.pendingIntent = EditIntent::Atomic;
    InputReplaceTextInRange(s, app, win, nullptr, value);
    s->selectedRange = SelectionAt(s->selectedRange.end);
}

void InputClean(InputState* s, App* app, Window* win) {
    ReplaceText(s, app, win, Str{});
    InputRemoveExtraCursors(s);
    s->selectedRange = {};
    s->selectionReversed = false;
    Notify(app, win);
}

void InputSetPlaceholder(InputState* s, Str value) {
    StrFree(s->placeholder);
    s->placeholder = StrDup(value);
}

void InputSetMaskPattern(InputState* s, MaskPattern pattern) {
    MaskPatternFree(&s->maskPattern);
    s->maskPattern = pattern;
    s->maskPatternSet = true;
    // Rust's `mask_pattern()` builder puts the derived cue in as well.
    Str cue = MaskPlaceholder(GetTempArena(), s->maskPattern);
    if (len(cue) > 0) {
        InputSetPlaceholder(s, cue);
    }
}

void InputSetInputAction(InputState* s, TextInputAction action) {
    s->hasInputAction = true;
    s->inputAction = action;
}

void InputSetAutocorrect(InputState* s, bool autocorrect) {
    s->hasAutocorrect = true;
    s->autocorrect = autocorrect;
}

void InputSetAutocapitalize(InputState* s, Autocapitalize mode) {
    s->hasAutocapitalize = true;
    s->autocapitalize = mode;
}

TextInputConfiguration InputTextInputConfiguration(const InputState* s) {
    // Masking is a presentation choice, not a content type: a revealed
    // password must not acquire text assistance. Assistance stays opt-in.
    TextInputConfiguration c;
    c.autocorrect = s->hasAutocorrect && s->autocorrect;
    c.suggestions = c.autocorrect;
    c.autocapitalize =
        s->hasAutocapitalize ? s->autocapitalize : Autocapitalize::None;
    if (s->hasInputAction) {
        c.inputAction = s->inputAction;
    } else if (InputIsMultiLine(s) && !s->submitOnEnter) {
        c.inputAction = TextInputAction::Enter;
    } else {
        c.inputAction = TextInputAction::Done;
    }
    return c;
}

// ─── completion ───────────────────────────────────────────────────────────

static bool CompletionWordChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_' || (unsigned char)c >= 0x80;
}

Str InputCompletionQuery(const InputState* s, int* startOut) {
    Str t = InputValue(s);
    int at = InputCursor(s);
    if (at > len(t)) {
        at = len(t);
    }
    int start = at;
    while (start > 0 && CompletionWordChar(t.s[start - 1])) {
        start--;
    }
    if (startOut) {
        *startOut = start;
    }
    return Str(t.s + start, at - start);
}

Str InputCompletionDocumentation(InputState* s) {
    if (!s || !s->completion.open) {
        return Str{};
    }
    int sel = s->completion.selected;
    if (sel < 0 || sel >= len(s->completion.items)) {
        return Str{};
    }
    CompletionItem& item = s->completion.items[sel];
    if (len(item.documentation) > 0 || !s->completionResolve) {
        return item.documentation;
    }
    // `resolve_completions`: asked once for the item being looked at, and the
    // answer is written back into the item so the next frame does not ask
    // again. Rust resolves a batch of indices and marks the list resolved;
    // one item is what a menu ever shows documentation for.
    if (item.resolved) {
        return item.documentation;
    }
    item.resolved = true;
    if (!s->completion.arena) {
        s->completion.arena = ArenaNew();
    }
    item.documentation =
        s->completionResolve(s->completionData, s->completion.arena, &item);
    return item.documentation;
}

CompletionSession::~CompletionSession() {
    VecReset(items);
    StrFree(query);
    if (arena) {
        ArenaDelete(arena);
    }
}

void InputDismissCompletion(InputState* s) {
    if (!s) {
        return;
    }
    if (s->completion.arena) {
        ArenaDelete(s->completion.arena);
        s->completion.arena = nullptr;
    }
    s->completion.open = false;
    s->completion.triggerStart = -1;
    s->completion.selected = 0;
    VecClear(s->completion.items);
    StrFree(s->completion.query);
    s->completion.query = {};
    s->completion.revision++;
}

void InputRequestCompletion(InputState* s, App* app, Window* win, bool force,
                            CompletionTriggerKind kind) {
    (void)app;
    if (!s || !s->completionProvider) {
        return;
    }
    int start = 0;
    Str query = InputCompletionQuery(s, &start);
    if (!force && len(query) == 0) {
        InputDismissCompletion(s);
        return;
    }
    int cursor = InputCursor(s);
    uint64_t revision = s->docVersion;
    CompletionContext context;
    context.triggerKind = kind;
    if (kind == CompletionTriggerKind::TriggerCharacter) {
        context.triggerCharacter = query;
    }
    // The items are the provider's own: it owns the strings, which outlive
    // the menu the way a decoration's do. A provider returns its total even
    // when the first buffer is short, so retry until the whole Rust Vec fits.
    Vec<CompletionItem> items;
    int cap = 32;
    if (!VecReserve(items, cap)) {
        return;
    }
    int n = 0;
    for (;;) {
        n = s->completionProvider(s->completionData, InputValue(s), cursor,
                                  query, &context, items.els, cap);
        if (n < 0) {
            n = 0;
        }
        if (n <= cap) {
            break;
        }
        cap = n;
        if (!VecReserve(items, cap)) {
            return;
        }
    }
    // The provider answers before this returns, so a later request cannot
    // outrun this one. A response that edited the document, moved the caret,
    // or left the field unfocused is still dropped, which is the check the
    // async path makes when its task lands.
    if (s->docVersion != revision || InputCursor(s) != cursor ||
        s->imeMarking || s->disabled || s->readonly ||
        (win && !FocusHandleIsFocused(win, s->focus))) {
        return;
    }
    VecClear(s->completion.items);
    for (int i = 0; i < n; i++) {
        VecAppend(s->completion.items, items.els[i]);
    }
    s->completion.open = n > 0;
    Str queryCopy = len(query) > 0 ? StrDup(query) : Str{};
    StrFree(s->completion.query);
    s->completion.query = queryCopy;
    s->completion.triggerStart = start;
    s->completion.offset = cursor;
    s->completion.selected = 0;
    s->completion.revision++;
    if (win) {
        AppInvalidate(win);
    }
}

void InputShowCompletions(InputState* s, App* app, Window* win) {
    // EditorMode only. The action handler propagates on any other kind.
    if (!s || s->kind != InputKind::Editor || s->disabled || s->readonly ||
        s->silentReplace || s->imeMarking || s->completion.open ||
        !s->completionProvider) {
        return;
    }
    // A code-action menu is the other context menu. The completion menu is
    // already known to be closed, so this leaves its selection alone.
    InputHideContextMenu(s);
    InputClearInlineCompletion(s);
    if (win && s->focus.IsValid()) {
        FocusHandleFocus(win, s->focus);
    }
    InputRequestCompletion(s, app, win, true, CompletionTriggerKind::Invoked);
}

// additional_completion_edits: the protocol forbids these ranges to overlap
// the completed word or each other. Touching at an endpoint is allowed.
static bool CompletionRangesOverlap(const Selection* ranges, int n) {
    if (n <= 1) {
        return false;
    }
    Arena* a = GetTempArena();
    auto* order = (int*)Alloc(a, n * (int)sizeof(int));
    for (int i = 0; i < n; i++) {
        int j = i;
        while (j > 0) {
            Selection prev = ranges[order[j - 1]];
            Selection cur = ranges[i];
            bool after = prev.start > cur.start ||
                         (prev.start == cur.start && prev.end > cur.end);
            if (!after) {
                break;
            }
            order[j] = order[j - 1];
            j--;
        }
        order[j] = i;
    }
    for (int i = 1; i < n; i++) {
        if (ranges[order[i - 1]].end > ranges[order[i]].start) {
            return true;
        }
    }
    return false;
}

// insert_completion's write: `text` over `range` and the item's
// `additionalTextEdits` with it — the import a name needs, at the top of the
// document, while the name goes in at the caret. With `dismiss`, the menu the
// item came from closes first; the item's strings and edits live in its arena,
// so they are copied out before that. The write is silent, so it opens no
// menu. Additional edits share one undo step with the word and leave a single
// caret after it. Overlapping edits insert only the word.
static void InsertCompletionEdits(InputState* s, App* app, Window* win,
                                  const CompletionItem& item, Selection range,
                                  Str text, bool dismiss) {
    int nAdditional = item.nAdditionalEdits;
    if (nAdditional < 0 || (nAdditional > 0 && !item.additionalEdits)) {
        return;
    }
    if (range.end < range.start) {
        range.end = range.start;
    }
    Arena* a = GetTempArena();
    Vec<TextEditItem> edits;
    if (!VecReserve(edits, nAdditional + 1)) {
        return;
    }
    TextEditItem primary = {};
    primary.range = range;
    primary.newText = StrDup(a, text);
    VecAppend(edits, primary);
    for (int i = 0; i < nAdditional; i++) {
        TextEditItem edit = item.additionalEdits[i];
        if (edit.range.end < edit.range.start) {
            edit.range.end = edit.range.start;
        }
        edit.newText = StrDup(a, edit.newText);
        VecAppend(edits, edit);
    }
    auto* spans = (Selection*)Alloc(a, len(edits) * (int)sizeof(Selection));
    for (int i = 0; i < len(edits); i++) {
        spans[i] = edits[i].range;
    }
    bool batch = len(edits) > 1 && !CompletionRangesOverlap(spans, len(edits));
    // The format applies to the text the item gives, not to its label.
    bool isSnippet = item.insertTextFormat == InsertTextFormat::Snippet &&
                     len(item.insertText) > 0;
    bool asIs = item.insertTextMode == InsertTextMode::AsIs;
    if (dismiss) {
        InputDismissCompletion(s);
    }
    if ((batch || isSnippet) && !InputIsEditable(s)) {
        return;
    }
    Snippet snippet;
    if (isSnippet) {
        InputParseSnippet(a, s, edits[0].newText, range.start, asIs, &snippet);
        edits[0].newText = snippet.text;
    }
    s->silentReplace = true;
    if (!batch && !isSnippet) {
        InputReplaceTextInRange(s, app, win, &edits[0].range, edits[0].newText);
        s->silentReplace = false;
        return;
    }
    // replace_completion. The batch applies the first of several edits at
    // one offset first, which leaves it after the others. Reversing the
    // additional edits keeps the order the protocol asked for. Text inserted
    // at the start of the word goes before it, and the caret stays after it.
    // So does one in every other place of a repeated tab stop.
    CursorSelection before = ActiveCursor(s);
    bool repeats = BeginRepeatedEdit(s);
    InputRemoveExtraCursors(s);
    int n = batch ? len(edits) : 1;
    auto* ranges = (Selection*)Alloc(a, n * (int)sizeof(Selection));
    auto* texts = (Str*)Alloc(a, n * (int)sizeof(Str));
    ranges[0] = edits[0].range;
    texts[0] = edits[0].newText;
    int cursor = ranges[0].start + len(texts[0]);
    int dst = 1;
    for (int i = n - 1; i >= 1; i--) {
        ranges[dst] = edits[i].range;
        texts[dst] = edits[i].newText;
        if (ranges[dst].start <= ranges[0].start) {
            cursor += len(texts[dst]) - (ranges[dst].end - ranges[dst].start);
        }
        dst++;
    }
    if (isSnippet) {
        s->undo.hasPendingIntent = true;
        s->undo.pendingIntent = EditIntent::Atomic;
    }
    InputReplaceTextInRanges(s, app, win, ranges, texts, n);
    int nText = len(InputValue(s));
    if (cursor < 0) {
        cursor = 0;
    }
    if (cursor > nText) {
        cursor = nText;
    }
    CursorSelection after = {};
    after.range = {cursor, cursor};
    SetAllCursors(s, &after, 1);
    UpdatePreferredColumn(s);
    UndoRecordSelections(&s->undo, &before, 1, &after, 1);
    if (repeats) FinishRepeatedEdit(s, app, win);
    if (isSnippet) InputActivateSnippet(s, app, win, snippet);
    s->silentReplace = false;
}

void InputAcceptCompletion(InputState* s, App* app, Window* win) {
    if (!s || !s->completion.open) {
        return;
    }
    int ix = s->completion.selected;
    if (ix < 0 || ix >= len(s->completion.items)) {
        return;
    }
    const CompletionItem& item = s->completion.items[ix];
    Str text = len(item.insertText) > 0 ? item.insertText : item.label;
    // insert_completion: the query is what the item replaces, from where the
    // word began to where the caret was when the menu came up.
    Selection range;
    range.start = s->completion.triggerStart >= 0 ? s->completion.triggerStart
                                                  : InputCursor(s);
    range.end = InputCursor(s);
    InsertCompletionEdits(s, app, win, item, range, text, true);
}

// ─── the overlay seam (lsp/overlay.rs) ───────────────────────────────────

void InputPresentCompletionItems(InputState* s, int triggerStart, Str query,
                                 const CompletionItem* items, int n) {
    if (!s) {
        return;
    }
    VecClear(s->completion.items);
    for (int i = 0; i < n; i++) {
        VecAppend(s->completion.items, items[i]);
    }
    s->completion.triggerStart = triggerStart;
    s->completion.offset = InputCursor(s);
    s->completion.selected = 0;
    s->completion.open = n > 0;
    Str queryCopy = len(query) > 0 ? StrDup(query) : Str{};
    StrFree(s->completion.query);
    s->completion.query = queryCopy;
    s->completion.revision++;
}

// The first action from `ix` on, going by `step`, that can be performed, or -1.
static int CodeActionEnabledFrom(const InputState* s, int ix, int step) {
    const Vec<CodeActionItem>& items = s->codeActions.items;
    for (; ix >= 0 && ix < len(items); ix += step) {
        if (!items[ix].disabled) return ix;
    }
    return -1;
}

void InputPresentCodeActions(InputState* s, const CodeActionItem* items,
                             int n) {
    if (!s) {
        return;
    }
    VecReset(s->codeActions.items);
    for (int i = 0; i < n; i++) {
        VecAppend(s->codeActions.items, items[i]);
    }
    s->codeActions.selected = CodeActionEnabledFrom(s, 0, 1);
    s->codeActions.open = n > 0;
    s->codeActions.revision++;
}

void InputPresentHover(InputState* s, Selection symbolRange, Str text) {
    if (!s) {
        return;
    }
    s->hoverRange = symbolRange;
    s->hoverText = text;
}

bool InputDismissHover(InputState* s) {
    if (!s || (!s->hoverProvider && !s->hoverText.s && s->hoverAsked)) {
        return false;
    }
    s->hoverRequestVersion++;
    bool wasOpen = len(s->hoverText) > 0;
    if (wasOpen || !s->hoverAsked) {
        s->hoverWaitForMouse = true;
        if (s->hoverDiagnostic < 0) {
            s->popoverBounds = {};
            s->popoverTriggerBounds = {};
            s->popoverTriggerRange = {};
        }
    }
    s->hoverText = {};
    s->hoverRange = {};
    s->hoverPending = {};
    s->hoverAsked = true;
    return wasOpen;
}

void InputShowHover(InputState* s, App* app, Window* win) {
    if (!s || s->kind != InputKind::Editor || s->disabled || s->imeMarking ||
        !s->hoverProvider) {
        return;
    }
    if (win && !FocusHandleIsFocused(win, s->focus)) {
        InputFocus(s, app, win);
        if (!FocusHandleIsFocused(win, s->focus) || s->disabled ||
            s->imeMarking || !s->hoverProvider) {
            return;
        }
    }
    int offset = InputCursor(s);
    if (len(s->hoverText) > 0 && s->hoverRange.Contains(offset)) {
        return;
    }

    Str text = InputValue(s);
    Selection word = {offset, offset};
    TextIdentifierWordRangeAt(text, offset, &word.start, &word.end);
    uint64_t version = s->docVersion;
    uint64_t request = ++s->hoverRequestVersion;
    s->hoverWaitForMouse = true;
    s->hoverAsked = true;
    if (win) {
        s->hoverMousePosition = {win->mouseX, win->mouseY};
    }
    Str docs = s->hoverProvider(s->hoverData, text, offset);
    // The provider answers synchronously, but may re-enter the editor. A
    // caret round trip still cancels the request, even at the same offset.
    if (s->hoverRequestVersion != request || s->docVersion != version ||
        InputCursor(s) != offset || s->disabled || s->imeMarking ||
        (win && !FocusHandleIsFocused(win, s->focus))) {
        return;
    }

    InputPresentHover(s, word, docs);
    s->hoverDiagnostic = -1;
    Point caret = {s->inputBounds.x, s->inputBounds.y};
    if (win) InputLastCaretPoint(s, win, offset, &caret);
    s->hoverX = caret.x;
    s->hoverY = caret.y;
    Notify(app, win);
}

// ─── signature help (lsp/signature_help.rs) ──────────────────────────────

SignatureHelpSession::~SignatureHelpSession() {
    if (arena) {
        ArenaDelete(arena);
    }
}

const SignatureHelp* InputSignatureHelp(const InputState* s) {
    return s && s->signatureHelp.shown ? &s->signatureHelp.help : nullptr;
}

// close_signature_help and the two cancelled tasks.
void InputDismissSignatureHelp(InputState* s) {
    if (!s) return;
    SignatureHelpSession& session = s->signatureHelp;
    session.request++;
    session.refresh = false;
    session.open = false;
    session.help = {};
    if (session.arena) {
        ArenaDelete(session.arena);
        session.arena = nullptr;
    }
    if (session.shown) {
        session.shown = false;
        if (s->focusWin) AppInvalidate(s->focusWin);
    }
}

// Asks again about the call around the caret, once the edit or caret move in
// progress is done. Does nothing while signature help is closed. Rust waits
// for the next turn of the event loop; the next frame is that turn here.
static void ScheduleSignatureHelpRefresh(InputState* s) {
    SignatureHelpSession& session = s->signatureHelp;
    if (!session.open) return;
    // An answer in flight is about the text and caret before this change.
    session.request++;
    session.refresh = true;
    if (s->focusWin) AppInvalidate(s->focusWin);
}

// escape_signature_help: true when it was on screen, so the Escape is
// consumed. A refresh that has not been asked yet is cancelled without
// consuming it.
static bool EscapeSignatureHelp(InputState* s, Window* win) {
    bool shown = s->signatureHelp.shown;
    InputDismissSignatureHelp(s);
    if (shown && win) AppInvalidate(win);
    return shown;
}

// cycle_signature_help: select the next or previous signature of the answer
// on screen, wrapping at both ends, without asking the provider again. False
// while no help is open or when the answer has fewer than two signatures.
static bool CycleSignatureHelp(InputState* s, App* app, Window* win,
                               bool forward) {
    SignatureHelpSession& session = s->signatureHelp;
    int count = session.shown ? session.help.nSignatures : 0;
    if (count < 2) return false;
    int requested = session.help.activeSignature;
    int current = requested >= 0 && requested < count ? requested : 0;
    session.help
        .activeSignature = (current + (forward ? 1 : count - 1)) % count;
    Notify(app, win);
    return true;
}

static void AskSignatureHelp(InputState* s, App* app, Window* win,
                             SignatureHelpTriggerKind kind, Str character) {
    SignatureHelpSession& session = s->signatureHelp;
    // The provider may close the session while it reads the answer on
    // screen, so that answer's arena is held here until it returns.
    SignatureHelp active = session.help;
    Arena* activeArena = session.arena;
    session.arena = nullptr;
    SignatureHelpContext context;
    context.triggerKind = kind;
    context.triggerCharacter = character;
    context.isRetrigger = session.shown;
    context.activeSignatureHelp = session.shown ? &active : nullptr;
    session.open = true;
    session.refresh = false;
    uint64_t request = ++session.request;

    int offset = InputCursor(s);
    uint64_t revision = s->docVersion;
    Arena* arena = ArenaNew();
    SignatureHelp help;
    bool answered = arena && s->signatureHelpProvider(s->signatureHelpData,
                                                      arena, InputValue(s),
                                                      offset, &context, &help);
    if (session.request == request) {
        // The change that made an answer stale has asked again.
        bool stale = s->docVersion != revision || InputCursor(s) != offset ||
                     s->imeMarking;
        if (s->disabled || (win && !FocusHandleIsFocused(win, s->focus))) {
            InputDismissSignatureHelp(s);
        } else if (!stale) {
            if (answered && help.signatures && help.nSignatures > 0) {
                session.help = help;
                session.shown = true;
                session.arena = arena;
                arena = nullptr;
            } else {
                InputDismissSignatureHelp(s);
            }
        }
        Notify(app, win);
    }
    if (arena) ArenaDelete(arena);
    if (session.shown && !session.arena) {
        // The answer on screen stays.
        session.arena = activeArena;
    } else if (activeArena) {
        ArenaDelete(activeArena);
    }
}

void InputShowSignatureHelp(InputState* s, App* app, Window* win) {
    if (!s || s->kind != InputKind::Editor || s->disabled || s->imeMarking ||
        !s->signatureHelpProvider) {
        return;
    }
    if (win && !FocusHandleIsFocused(win, s->focus)) {
        InputFocus(s, app, win);
        if (!FocusHandleIsFocused(win, s->focus) || s->disabled ||
            s->imeMarking || !s->signatureHelpProvider) {
            return;
        }
    }
    AskSignatureHelp(s, app, win, SignatureHelpTriggerKind::Invoked, Str{});
}

// Opens signature help, or asks again while it is open, when the provider
// takes the just typed `newText` for a trigger.
static void HandleSignatureHelpTrigger(InputState* s, App* app, Window* win,
                                       Str newText) {
    if (s->kind != InputKind::Editor || !s->signatureHelpProvider ||
        !s->signatureHelpTrigger || !InputIsEditable(s)) {
        return;
    }
    // The active caret ends right after the typed text, as for completion.
    int start = InputCursor(s) - len(newText);
    if (start < 0 ||
        !s->signatureHelpTrigger(s->signatureHelpData, start, newText)) {
        return;
    }
    // One character is typed at a time, so it is the one before the caret,
    // which servers match against their trigger characters.
    AskSignatureHelp(s, app, win, SignatureHelpTriggerKind::TriggerCharacter,
                     newText);
}

static void RefreshSignatureHelp(InputState* s, App* app, Window* win) {
    SignatureHelpSession& session = s->signatureHelp;
    if (!session.open) return;
    if (s->disabled || !s->signatureHelpProvider ||
        (win && !FocusHandleIsFocused(win, s->focus))) {
        InputDismissSignatureHelp(s);
        return;
    }
    if (!session.refresh) return;
    session.refresh = false;
    // The preedit is not text yet; committing it is an edit that asks again.
    if (s->imeMarking) return;
    AskSignatureHelp(s, app, win, SignatureHelpTriggerKind::ContentChange,
                     Str{});
}

void InputPresentDiagnostic(InputState* s, int index) {
    if (!s) {
        return;
    }
    s->hoverDiagnostic = index >= 0 && index < len(s->diagnostics) ? index : -1;
}

void InputClearDiagnosticPopover(InputState* s) {
    if (s) {
        s->hoverDiagnostic = -1;
    }
}

// hide_context_menu: closes the completion and the code-action menu alike.
// Rust also drops the request in flight; providers answer synchronously
// here, so there is only ever an open menu to put away.
void InputHideContextMenu(InputState* s) {
    if (!s) {
        return;
    }
    if (s->completion.open) {
        InputDismissCompletion(s);
    }
    if (s->codeActions.open) {
        InputDismissCodeActions(s);
    }
}

bool InputIsContextMenuOpen(const InputState* s) {
    return s && (s->completion.open || s->codeActions.open);
}

static bool EscapeSignatureHelp(InputState* s, Window* win);
static bool CycleSignatureHelp(InputState* s, App* app, Window* win,
                               bool forward);

bool InputRouteOverlayAction(InputState* s, App* app, Window* win,
                             InputAction action) {
    if (!s) {
        return false;
    }
    // The host's own popover, if it drew one, is asked first: it is the thing
    // on screen and the keys are its.
    if (s->overlayAction && InputIsContextMenuOpen(s)) {
        InputOverlayKind kind = s->completion.open
                                    ? InputOverlayKind::Completion
                                    : InputOverlayKind::CodeAction;
        if (s->overlayAction(s->overlayActionData, kind, action)) {
            // handle_action_for_context_menu: a handled Enter or Escape is
            // the host confirming or dismissing, so both menus close.
            if (action == InputAction::Enter || action == InputAction::Escape) {
                InputHideContextMenu(s);
            }
            AppInvalidate(win);
            return true;
        }
    }
    if (InputCompletionAction(s, app, win, action) ||
        InputCodeActionAction(s, app, win, action)) {
        return true;
    }
    // With no menu to take them, Up, Down and the signature navigation actions
    // switch overloads while the help offers more than one.
    if (action == InputAction::MoveUp ||
        action == InputAction::SignatureHelpPrevious) {
        return CycleSignatureHelp(s, app, win, false);
    }
    if (action == InputAction::MoveDown ||
        action == InputAction::SignatureHelpNext) {
        return CycleSignatureHelp(s, app, win, true);
    }
    // With no menu or overloads to take it, Escape closes signature help, or
    // the message of a refused rename.
    return action == InputAction::Escape &&
           (EscapeSignatureHelp(s, win) || InputEscapeRename(s));
}

void InputDismissLspOverlays(InputState* s) {
    if (!s) {
        return;
    }
    InputDismissCompletion(s);
    InputDismissCodeActions(s);
    InputClearHoverDefinition(s);
    InputDismissHover(s);
    InputDismissSignatureHelp(s);
    InputCloseRename(s);
    s->hoverDiagnostic = -1;
}

void InputInsertCompletion(InputState* s, App* app, Window* win,
                           const CompletionItem* item, Selection fallback) {
    if (!s || !item) {
        return;
    }
    Str text = len(item->insertText) > 0 ? item->insertText : item->label;
    Selection range = fallback;
    // `insert_text` with no `text_edit`: the item goes in *after* the range
    // the query occupied rather than over it, which is what Rust's
    // `range.end..range.end` says.
    if (len(item->insertText) > 0) {
        range.start = range.end;
    }
    InsertCompletionEdits(s, app, win, *item, range, text, false);
}

bool InputCompletionAction(InputState* s, App* app, Window* win,
                           InputAction action) {
    if (!s || !s->completion.open) {
        return false;
    }
    int n = len(s->completion.items);
    switch (action) {
        case InputAction::MoveUp:
            s->completion.selected =
                s->completion.selected > 0 ? s->completion.selected - 1 : 0;
            AppInvalidate(win);
            return true;
        case InputAction::MoveDown:
            s->completion.selected = s->completion.selected + 1 < n
                                         ? s->completion.selected + 1
                                         : n - 1;
            AppInvalidate(win);
            return true;
        case InputAction::Enter:
            InputAcceptCompletion(s, app, win);
            return true;
        case InputAction::Escape:
            InputDismissCompletion(s);
            AppInvalidate(win);
            return true;
        default:
            return false;
    }
}

// ─── document colours ─────────────────────────────────────────────────────
//
// document_colors.rs: the provider is asked what colours the document names
// and the ranges it answers are painted behind the text. Rust asks on a timer
// after each edit and keeps the answer only when it differs; there is nothing
// to await here, so the frame after an edit asks and the answer replaces what
// was there.

static int DocumentColorCompare(const void* va, const void* vb) {
    const DocumentColor* a = (const DocumentColor*)va;
    const DocumentColor* b = (const DocumentColor*)vb;
    if (a->range.start != b->range.start) {
        return a->range.start < b->range.start ? -1 : 1;
    }
    if (a->range.end != b->range.end) {
        return a->range.end < b->range.end ? -1 : 1;
    }
    return 0;
}

void InputUpdateDocumentColors(InputState* s) {
    if (!s || !s->documentColorProvider || !s->documentColorsDirty) {
        return;
    }
    s->documentColorsDirty = false;
    // MAX_DOCUMENT_COLORS is 10,000 in Rust. It rejects the whole response
    // above that number; it does not keep a prefix. Start small for ordinary
    // documents and retry when the provider reports a larger total.
    Vec<DocumentColor> buf;
    int cap = 256;
    if (!VecReserve(buf, cap)) {
        return;
    }
    int n = 0;
    for (;;) {
        n = s->documentColorProvider(s->documentColorData, InputValue(s),
                                     buf.els, cap);
        if (n < 0) {
            n = 0;
        }
        if (n > kMaxDocumentColors) {
            return;
        }
        if (n <= cap) {
            break;
        }
        cap = n;
        if (!VecReserve(buf, cap)) {
            return;
        }
    }
    // document_colors_from_response sorts by range start; an LSP response is
    // not required to arrive in document order.
    qsort(buf.els, (size_t)n, sizeof(DocumentColor), DocumentColorCompare);
    VecClear(s->documentColors);
    for (int i = 0; i < n; i++) {
        VecAppend(s->documentColors, buf[i]);
    }
}

// ─── code actions ─────────────────────────────────────────────────────────
//
// code_actions.rs and CodeActionMenu, which between them are: ask every
// provider about the selection, put what came back in a list under the
// caret, and let the same four keys walk it. Rust's providers answer tasks
// and the answers are gathered as they land; a provider here answers into a
// buffer, so the asking and the gathering are the one call.

// ─── inline completion (lsp/completions.rs) ──────────────────────────────
//
// The ghost text in front of the caret: the provider is asked once the typing
// has stopped for the debounce, what it says is drawn after the caret in a
// muted colour, and Tab writes it into the document. Rust spawns a debounced
// task and checks on the way out that the caret has not moved; the frame is
// the clock here, and the same check is what the frame does.

InlineCompletion::~InlineCompletion() {
    if (arena) {
        ArenaDelete(arena);
    }
}

bool InputHasInlineCompletion(const InputState* s) {
    return s && len(s->inlineCompletion.text) > 0;
}

void InputClearInlineCompletion(InputState* s) {
    if (!s) {
        return;
    }
    s->inlineCompletion.text = Str{};
    s->inlineCompletion.at = -1;
    s->inlineCompletion.layoutLine = -1;
    s->inlineCompletion.layoutRows = 0;
    s->inlineCompletion.asked = true;
    if (s->inlineCompletion.arena) {
        ArenaDelete(s->inlineCompletion.arena);
        s->inlineCompletion.arena = nullptr;
    }
}

void InputScheduleInlineCompletion(InputState* s) {
    if (!s) {
        return;
    }
    // "Clear any existing inline completion on text change" — the suggestion
    // was about the document as it was.
    InputClearInlineCompletion(s);
    // Tab goes to the next stop of a snippet, so a suggestion that would take
    // it waits until the snippet is over.
    if (!s->inlineCompletionProvider || InputIsInSnippet(s)) {
        return;
    }
    s->inlineCompletion
        .dueAt = TimeNow() +
                 (double)std::max(0.f, s->inlineCompletionDebounceMs) / 1000.0;
    s->inlineCompletion.asked = false;
    s->inlineCompletion.at = InputCursor(s);
}

bool InputUpdateInlineCompletion(InputState* s, bool menuOpen) {
    if (!s || !s->inlineCompletionProvider || s->inlineCompletion.asked) {
        return false;
    }
    if (TimeNow() < s->inlineCompletion.dueAt) {
        // Still waiting, and the window has to come back for the frame that
        // is not.
        return true;
    }
    // Check the caret and overlay once the debounce has expired. A menu
    // that was briefly open during the wait does not cancel the request.
    if (menuOpen || InputCursor(s) != s->inlineCompletion.at) {
        InputClearInlineCompletion(s);
        return false;
    }
    s->inlineCompletion.asked = true;
    if (s->inlineCompletion.arena) {
        ArenaDelete(s->inlineCompletion.arena);
    }
    s->inlineCompletion.arena = ArenaNew();
    Str text = s->inlineCompletionProvider(
        s->inlineCompletionData, s->inlineCompletion.arena, InputValue(s),
        s->inlineCompletion.at);
    s->inlineCompletion.text = text;
    return false;
}

bool InputAcceptInlineCompletion(InputState* s, App* app, Window* win) {
    if (!InputHasInlineCompletion(s)) {
        return false;
    }
    // The text is in the suggestion's own arena, which the insert below is
    // about to drop, so it is copied first.
    Str keep = StrDup(s->inlineCompletion.text);
    if (!keep.s && len(s->inlineCompletion.text) > 0) {
        return false;
    }
    InputClearInlineCompletion(s);
    if (InputIsEditable(s)) {
        bool wasSilent = s->silentReplace;
        s->silentReplace = true;
        InputInsert(s, app, win, keep);
        s->silentReplace = wasSilent;
    }
    StrFree(keep);
    return true;
}

// ─── range semantic tokens (lsp/semantic_tokens.rs) ──────────────────────

int SemanticTokensDecode(const SemanticToken* toks, int n, const Str* names,
                         int nNames, SemanticSpan* out, int cap) {
    if (!toks || !out || cap <= 0) {
        return 0;
    }
    int m = 0;
    uint32_t line = 0;
    uint32_t character = 0;
    for (int i = 0; i < n && m < cap; i++) {
        const SemanticToken& t = toks[i];
        // A new line resets the column; the same line carries on from the
        // token before it.
        if (t.deltaLine > 0) {
            line += t.deltaLine;
            character = t.deltaStart;
        } else {
            character += t.deltaStart;
        }
        if (!names || t.tokenType >= (uint32_t)nNames) {
            continue;
        }
        out[m].line = (int)line;
        out[m].col = (int)character;
        out[m].len = (int)t.length;
        out[m].name = names[t.tokenType];
        m++;
    }
    // The wire order is already document order — a delta is never negative —
    // so the sort Rust ends with has nothing to do here. It is written out
    // rather than skipped silently: an insertion sort over a list that is
    // already sorted is a walk.
    for (int i = 1; i < m; i++) {
        SemanticSpan v = out[i];
        int j = i - 1;
        while (j >= 0 && (out[j].line > v.line ||
                          (out[j].line == v.line && out[j].col > v.col))) {
            out[j + 1] = out[j];
            j--;
        }
        out[j + 1] = v;
    }
    return m;
}

int SemanticTokensForRange(const SemanticSpan* toks, int n, Str text,
                           Selection visible, SemanticRange* out, int cap) {
    if (!toks || !out || cap <= 0 || n <= 0) {
        return 0;
    }
    RopePoint first = RopeOffsetToPoint(text, visible.start);
    RopePoint last = RopeOffsetToPoint(text, visible.end);
    // The cache is sorted by start. A token can only touch the viewport if
    // its start is before the end of it (the upper bound), and it is not on a
    // line wholly above the first visible one (the lower bound — a token
    // never spans a line, so an earlier line cannot reach in).
    int lo = 0, hi = n;
    {
        int a = 0, b = n;
        while (a < b) {
            int mid = (a + b) / 2;
            bool before =
                toks[mid].line < last.row ||
                (toks[mid].line == last.row && toks[mid].col < last.column);
            if (before) {
                a = mid + 1;
            } else {
                b = mid;
            }
        }
        hi = a;
        a = 0;
        b = n;
        while (a < b) {
            int mid = (a + b) / 2;
            if (toks[mid].line < first.row) {
                a = mid + 1;
            } else {
                b = mid;
            }
        }
        lo = a;
    }
    int m = 0;
    for (int i = lo; i < hi && m < cap; i++) {
        const SemanticSpan& t = toks[i];
        int start = RopePointToOffset(text, RopePoint{t.line, t.col});
        int end = RopePointToOffset(text, RopePoint{t.line, t.col + t.len});
        if (start >= end || start >= visible.end || end <= visible.start) {
            continue;
        }
        out[m].range = Selection{start, end};
        out[m].name = t.name;
        m++;
    }
    return m;
}

void InputLspUpdate(InputState* s) {
    InputUpdateDocumentColors(s);
    InputUpdateSemanticTokens(s);
}

void InputLspReset(InputState* s) {
    if (!s) {
        return;
    }
    VecClear(s->documentColors);
    s->documentColorsDirty = true;
    VecClear(s->semanticTokens);
    s->semanticTokensDirty = true;
    InputClearDocumentHighlights(s);
    ClearInlays(s, true);
    InputClearInlineCompletion(s);
    InputDismissLspOverlays(s);
}

void InputUpdateSemanticTokens(InputState* s) {
    if (!s || !s->semanticTokensProvider || !s->semanticTokensDirty) {
        return;
    }
    s->semanticTokensDirty = false;
    // Rust fetches the whole document and windows the answer at paint, so a
    // scroll never refetches; the same here.
    Vec<SemanticToken> buf;
    int cap = 256;
    if (!VecReserve(buf, cap)) {
        return;
    }
    Str text = InputValue(s);
    int n = 0;
    for (;;) {
        n = s->semanticTokensProvider(s->semanticTokensData, text,
                                      Selection{0, len(text)}, buf.els, cap);
        if (n < 0) {
            n = 0;
        }
        if (n <= cap) {
            break;
        }
        cap = n;
        if (!VecReserve(buf, cap)) {
            return;
        }
    }
    Vec<SemanticSpan> decoded;
    if (n > 0 && !VecReserve(decoded, n)) {
        return;
    }
    int m = SemanticTokensDecode(buf.els, n, s->semanticLegend,
                                 s->nSemanticLegend, decoded.els, n);
    VecClear(s->semanticTokens);
    for (int i = 0; i < m; i++) {
        VecAppend(s->semanticTokens, decoded[i]);
    }
}

// ─── go to definition (input/editor/lsp/definitions.rs) ───────────────────

HoverDefinition::~HoverDefinition() {
    VecReset(locations);
    if (arena) {
        ArenaDelete(arena);
    }
}

bool InputCanGoToDefinition(const InputState* s) {
    return s && s->definitionProvider != nullptr;
}

void InputClearHoverDefinition(InputState* s) {
    if (!s || len(s->hoverDef.locations) == 0) {
        return;
    }
    s->hoverDef.symbolRange = Selection{};
    VecReset(s->hoverDef.locations);
    s->hoverDef.bounds = Bounds{};
}

void InputHoverDefinition(InputState* s, int offset) {
    if (!s || !s->definitionProvider) {
        return;
    }
    // `is_same`: while the pointer stays inside the symbol that was asked
    // about, what the provider said stands.
    if (len(s->hoverDef.locations) > 0 &&
        offset >= s->hoverDef.symbolRange.start &&
        offset < s->hoverDef.symbolRange.end) {
        return;
    }
    Str text = InputValue(s);
    if (!s->hoverDef.arena) {
        s->hoverDef.arena = ArenaNew();
    } else {
        // Last time's uris go with it: nothing is left pointing at them.
        ArenaDelete(s->hoverDef.arena);
        s->hoverDef.arena = ArenaNew();
    }
    Vec<DefinitionLink> buf;
    int cap = 8;
    if (!VecReserve(buf, cap)) {
        return;
    }
    int n = 0;
    for (;;) {
        n = s->definitionProvider(s->definitionData, s->hoverDef.arena, text,
                                  offset, buf.els, cap);
        if (n < 0) {
            n = 0;
        }
        if (n <= cap) {
            break;
        }
        cap = n;
        if (!VecReserve(buf, cap)) {
            return;
        }
    }
    InputClearHoverDefinition(s);
    if (n <= 0) {
        return;
    }
    // The word under the pointer is what is underlined, unless the first
    // location named a range of its own.
    int a0 = offset, b0 = offset;
    if (!TextIdentifierWordRangeAt(text, offset, &a0, &b0)) {
        a0 = b0 = offset;
    }
    Selection symbol = {a0, b0};
    if (!buf[0].origin.IsEmpty()) {
        symbol = buf[0].origin;
    }
    if (symbol.IsEmpty()) {
        return;
    }
    s->hoverDef.symbolRange = symbol;
    for (int i = 0; i < n; i++) {
        VecAppend(s->hoverDef.locations, buf[i]);
    }
}

void InputOnContextMenu(InputState* state, InputContextMenuFn handler,
                        void* data, void (*drop)(void* data)) {
    if (!state) {
        return;
    }
    if (state->contextMenuDrop && state->contextMenuData &&
        state->contextMenuData != data) {
        CancelInputContextMenuJobs(state);
        state->contextMenuDrop(state->contextMenuData);
    }
    state->contextMenuHandler = handler;
    state->contextMenuData = data;
    state->contextMenuDrop = drop;
}

// window.defer: the handler runs once this call returns, with the field
// released, so a builder can read the cursor, the selection and the text.
// The queued job is owned by the executor until it runs. The field tracks
// it across the callback so dropping the field during that call is safe too.
struct InputContextMenuJob {
    InputContextMenuJob* next = nullptr;
    InputContextMenuFn handler = nullptr;
    void* data = nullptr;
    InputContextMenuCapabilities caps = {};
    Point position = {};
    int offset = 0;
    InputHit hit = {};
    bool hasHit = false;
    App* app = nullptr;
    Window* win = nullptr;
    InputState* state = nullptr;
    FocusHandle previousFocus = {};
};

static void CancelInputContextMenuJobs(InputState* s) {
    for (auto* job = s->contextMenuJobs; job; job = job->next) {
        job->state = nullptr;
    }
    s->contextMenuJobs = nullptr;
}

static void RunContextMenuJob(InputContextMenuJob* job) {
    if (!job->state) {
        delete job;
        return;
    }
    job->state->contextMenuOffset = job->offset;
    job->state->contextMenuHit = job->hit;
    job->state->hasContextMenuHit = job->hasHit;
    NativeMenu menu;
    job->handler(job->data, &menu, job->caps, job->position, job->app,
                 job->win);
    // A drawn menu takes focus inside the handler. A native menu leaves it
    // on the field. Associate the new focus so the selection stays up, and
    // leave an already-associated popup alone when focus did not move.
    InputState* s = job->state;
    if (s) {
        auto** link = &s->contextMenuJobs;
        while (*link != job) {
            link = &(*link)->next;
        }
        *link = job->next;
    }
    if (s && job->win) {
        FocusHandle now = WindowFocused(job->win);
        // Record a popup that took focus inside the handler. Leaving the
        // field focused, or a menu that focuses on the next frame, keeps
        // whatever association the press already stored.
        if (now.IsValid() && now != job->previousFocus && now != s->focus) {
            s->SetSelectionFocus(now);
        }
    }
    delete job;
}

// open_context_menu: record what the menu was opened over and hand it to the
// handler.
static void OpenInputContextMenu(InputState* s, App* app, Window* win,
                                 Point position, int offset,
                                 const InputHit* hit) {
    s->contextMenuOffset = offset;
    s->hasContextMenuHit = hit != nullptr;
    if (hit) s->contextMenuHit = *hit;
    if (s->kind == InputKind::Editor) {
        InputHoverDefinition(s, offset);
    }
    if (!s->contextMenuHandler) {
        return;
    }
    auto* job = new InputContextMenuJob();
    job->handler = s->contextMenuHandler;
    job->data = s->contextMenuData;
    job->caps = InputContextMenuCapabilities::Of(s);
    job->position = position;
    job->offset = offset;
    job->hit = s->contextMenuHit;
    job->hasHit = s->hasContextMenuHit;
    job->app = app;
    job->win = win;
    job->state = s;
    job->previousFocus = WindowFocused(win);
    job->next = s->contextMenuJobs;
    s->contextMenuJobs = job;
    ExecPost(MkFunc0(&RunContextMenuJob, job));
}

void InputHandleRightClickMenu(InputState* s, App* app, Window* win,
                               Point position, int offset,
                               const InputHit* hit) {
    if (!s || s->disabled || BaseIsInDeferredContext(app)) {
        return;
    }
    if (!s->selectedRange.Contains(offset)) {
        InputMoveTo(s, app, win, offset);
    }
    OpenInputContextMenu(s, app, win, position, offset, hit);
}

bool InputShowContextMenu(InputState* s, App* app, Window* win) {
    if (!s || !win || s->disabled || !s->enableContextMenu ||
        !s->contextMenuHandler || BaseIsInDeferredContext(app)) {
        return false;
    }
    const Bounds& viewport = s->inputBounds;
    if (s->lastLineH <= 0 || viewport.w <= 0 || viewport.h <= 0) {
        return false;
    }
    int offset = InputCursor(s);
    float right = std::max(viewport.x, viewport.Right() - 1.f);
    float bottom = std::max(viewport.y, viewport.Bottom() - 1.f);
    Point at = {};
    if (InputLastCaretPoint(s, win, offset, &at)) {
        // The caret's bottom edge, as a right click on its line would open
        // there.
        at.y += s->lastLineH;
    } else {
        // Only the rows on screen know where their text is, so a caret
        // scrolled out of view opens at the field's near edge.
        const InputPaintedRows* rows = LastPaintedRows(s, win);
        bool above = rows && rows->geometry.nRows > 0 &&
                     offset < rows->geometry.rows[0].start;
        at = {viewport.x, above ? viewport.y : bottom};
    }
    at.x = ClampF(at.x, viewport.x, right);
    at.y = ClampF(at.y, viewport.y, bottom);
    OpenInputContextMenu(s, app, win, at, offset, nullptr);
    return true;
}

static bool DefinitionIsExternal(Str uri) {
    return base::StrStartsWithI(uri, "http://") ||
           base::StrStartsWithI(uri, "https://");
}

void InputFollowDefinition(InputState* s, App* app, Window* win,
                           const DefinitionLink& link) {
    if (!s) {
        return;
    }
    bool external = DefinitionIsExternal(link.uri);
    // window/showDocument: the host is asked first, so a virtual or external
    // uri can be opened the way the application wants — a docs pane of its
    // own, rather than the browser.
    if (s->showDocument &&
        s->showDocument(s->showDocumentData, link.uri, external, link.target)) {
        return;
    }
    if (external) {
        OpenUrl(link.uri);
        return;
    }
    // A uri that names another document is one this tree cannot open: there
    // is one buffer per field, and nothing to open it into.
    if (len(link.uri) > 0) {
        return;
    }
    InputMoveTo(s, app, win, link.target.start);
    InputSelectTo(s, app, win, link.target.end);
}

bool InputClickDefinition(InputState* s, App* app, Window* win, int offset,
                          bool secondary) {
    if (!s || !secondary || len(s->hoverDef.locations) == 0) {
        return false;
    }
    if (offset < s->hoverDef.symbolRange.start ||
        offset >= s->hoverDef.symbolRange.end) {
        return false;
    }
    InputFollowDefinition(s, app, win, s->hoverDef.locations[0]);
    return true;
}

void InputGoToDefinition(InputState* s, App* app, Window* win) {
    if (!s) {
        return;
    }
    // on_action_go_to_definition: "A keyboard action must also work before
    // the symbol has been hovered", so the provider is asked about the caret.
    // Rust awaits the answer and drops it when the text, the caret or the
    // focus moved meanwhile; the provider answers synchronously here, so
    // nothing can move in between.
    if (!s->definitionProvider) {
        return;
    }
    Arena* a = GetTempArena();
    int at = InputCursor(s);
    DefinitionLink first = {};
    int n = s->definitionProvider(s->definitionData, a, InputValue(s), at,
                                  &first, 1);
    if (n > 0) {
        InputFollowDefinition(s, app, win, first);
    }
}

CodeActionSession::~CodeActionSession() {
    VecReset(items);
    if (arena) {
        ArenaDelete(arena);
    }
}

void InputDismissCodeActions(InputState* s) {
    if (!s) {
        return;
    }
    s->codeActions.open = false;
    VecReset(s->codeActions.items);
    s->codeActions.selected = 0;
    s->codeActions.revision++;
}

void InputAddCodeActionProvider(InputState* s, CodeActionFn fn, void* data,
                                CodeActionPerformFn perform) {
    if (!s || !fn) {
        return;
    }
    bool hadDirectProvider = s->codeActionProvider != nullptr;
    if (len(s->codeActionProviders) == 0 && hadDirectProvider) {
        // A caller may have used the original one-provider field and then
        // added another. Preserve that first registration when the Vec is
        // materialized.
        VecAppend(s->codeActionProviders,
                  {s->codeActionProvider, s->codeActionData, nullptr});
    }
    if (!hadDirectProvider) {
        // The first one is the field the one-provider callers already write.
        s->codeActionProvider = fn;
        s->codeActionData = data;
    }
    VecAppend(s->codeActionProviders, {fn, data, perform});
}

// Every provider, in the order they were registered, with the field the
// one-provider callers write standing in for a first registration they never
// made.
static int CodeActionProviderCount(const InputState* s) {
    if (len(s->codeActionProviders) > 0) {
        return len(s->codeActionProviders);
    }
    return s->codeActionProvider ? 1 : 0;
}

static CodeActionFn CodeActionProviderAt(const InputState* s, int i,
                                         void** data) {
    if (len(s->codeActionProviders) > 0) {
        *data = s->codeActionProviders[i].data;
        return s->codeActionProviders[i].provide;
    }
    *data = s->codeActionData;
    return s->codeActionProvider;
}

void InputToggleCodeActions(InputState* s, App* app, Window* win) {
    if (!s || CodeActionProviderCount(s) == 0) {
        return;
    }
    // handle_code_action_trigger: the action always asks again, for the
    // selection as it is now, and a menu that is already up is replaced by
    // the answer — with a new revision, which is what rebuilds the overlay.
    if (!s->codeActions.arena) {
        s->codeActions.arena = ArenaNew();
    } else {
        // Last time's titles go with it: nothing is left pointing at them.
        ArenaDelete(s->codeActions.arena);
        s->codeActions.arena = ArenaNew();
    }
    VecReset(s->codeActions.items);
    // Every provider is asked and the answers go in one list, each item
    // remembering which one it came from.
    int nProviders = CodeActionProviderCount(s);
    for (int p = 0; p < nProviders; p++) {
        void* data = nullptr;
        CodeActionFn fn = CodeActionProviderAt(s, p, &data);
        if (!fn) {
            continue;
        }
        Vec<CodeActionItem> buf;
        int cap = 16;
        if (!VecReserve(buf, cap)) {
            continue;
        }
        int n = 0;
        for (;;) {
            n = fn(data, s->codeActions.arena, InputValue(s), s->selectedRange,
                   buf.els, cap);
            if (n < 0) {
                n = 0;
            }
            if (n <= cap) {
                break;
            }
            cap = n;
            if (!VecReserve(buf, cap)) {
                n = 0;
                break;
            }
        }
        for (int i = 0; i < n; i++) {
            buf[i].provider = p;
            VecAppend(s->codeActions.items, buf[i]);
        }
    }
    int n = len(s->codeActions.items);
    s->codeActions.selected = CodeActionEnabledFrom(s, 0, 1);
    s->codeActions.open = n > 0;
    s->codeActions.revision++;
    Notify(app, win);
}

void InputApplyEdits(InputState* s, App* app, Window* win,
                     const TextEditItem* edits, int n) {
    if (!s || !edits || n <= 0) {
        return;
    }
    // Each edit is its own undo step, which is what Rust's loop over
    // `replace_text_in_range_silent` records: `silent` suppresses the
    // completion trigger and says nothing about the history. The Atomic
    // intent is what keeps them from coalescing with the typing around them.
    for (int i = 0; i < n; i++) {
        s->undo.hasPendingIntent = true;
        s->undo.pendingIntent = EditIntent::Atomic;
        Str text = InputValue(s);
        Selection range = edits[i].range;
        if (range.start < 0) {
            range.start = 0;
        }
        if (range.end > len(text)) {
            range.end = len(text);
        }
        if (range.end < range.start) {
            range.end = range.start;
        }
        // The replacement is copied out: it may point into the document this
        // edit is about to rewrite.
        Str newText = StrDup(GetTempArena(), edits[i].newText);
        InputReplaceTextInRange(s, app, win, &range, newText);
    }
}

void InputPerformCodeAction(InputState* s, App* app, Window* win) {
    if (!s || !s->codeActions.open) {
        return;
    }
    int ix = s->codeActions.selected;
    // A disabled action is never performed.
    if (ix < 0 || ix >= len(s->codeActions.items) ||
        s->codeActions.items[ix].disabled) {
        return;
    }
    // The item is copied out: dismissing the menu is what frees the arena its
    // strings were written into.
    CodeActionItem item = s->codeActions.items[ix];
    // The edits are in the menu's arena, which dismissing it frees, so they
    // are copied out first.
    Vec<TextEditItem> edits;
    if (item.nEdits > 0 && item.edits) {
        if (!VecReserve(edits, item.nEdits)) {
            return;
        }
        for (int i = 0; i < item.nEdits; i++) {
            TextEditItem edit = item.edits[i];
            edit.newText = StrDup(GetTempArena(), edit.newText);
            VecAppend(edits, edit);
        }
    } else {
        if (!VecReserve(edits, 1)) {
            return;
        }
        TextEditItem edit = {};
        edit.range = item.range;
        edit.newText = StrDup(GetTempArena(), item.newText);
        VecAppend(edits, edit);
    }
    // perform_code_action: the provider that answered with it does it, if it
    // said it would. Its edits are what the editor applies otherwise.
    CodeActionPerformFn perform = nullptr;
    void* performData = nullptr;
    if (item.provider >= 0 && item.provider < len(s->codeActionProviders)) {
        const CodeActionProviderEntry& provider =
            s->codeActionProviders[item.provider];
        perform = provider.perform;
        performData = provider.data;
    }
    InputDismissCodeActions(s);
    if (perform && perform(performData, s, app, win, &item)) {
        Notify(app, win);
        return;
    }
    s->silentReplace = true;
    InputApplyEdits(s, app, win, edits.els, len(edits));
    s->silentReplace = false;
    Notify(app, win);
}

bool InputCodeActionAction(InputState* s, App* app, Window* win,
                           InputAction action) {
    if (!s || !s->codeActions.open) {
        return false;
    }
    // ListDelegate::is_item_disabled: the arrows pass over disabled actions,
    // and stay where they are when there is no other.
    int selected = s->codeActions.selected;
    int next = -1;
    switch (action) {
        case InputAction::MoveUp:
            next = CodeActionEnabledFrom(s, selected - 1, -1);
            if (next >= 0) s->codeActions.selected = next;
            AppInvalidate(win);
            return true;
        case InputAction::MoveDown:
            next = CodeActionEnabledFrom(s, selected + 1, 1);
            if (next >= 0) s->codeActions.selected = next;
            AppInvalidate(win);
            return true;
        case InputAction::Enter:
            InputPerformCodeAction(s, app, win);
            return true;
        case InputAction::Escape:
            InputDismissCodeActions(s);
            AppInvalidate(win);
            return true;
        default:
            return false;
    }
}

void InputTypeChar(InputState* s, App* app, Window* win, uint32_t ch) {
    char buf[4];
    int n = Utf8Encode(buf, ch);
    InputReplaceTextInRange(s, app, win, nullptr, Str(buf, n));
    PauseBlink(s, app, win);
    // A menu of actions on what was selected has nothing to say about a
    // document that has changed under it, so typing puts it away.
    InputDismissCodeActions(s);
    // is_completion_trigger. The provider decides where it has an opinion;
    // the rule underneath is the one every provider in this tree has wanted:
    // a word character carries a menu that is already up and opens one that
    // is not, `.` opens one where the caret stands, and anything else closes
    // it.
    if (s->completionProvider) {
        // n, not strlen: buf holds the UTF-8 bytes of one code point and is
        // not terminated, so strlen would read past the end of the array.
        Str typed = Str(buf, n);
        CompletionTrigger want;
        if (s->completionTrigger) {
            want = s->completionTrigger(s->completionData, InputValue(s),
                                        InputCursor(s), typed);
        } else if (CompletionWordChar(buf[0])) {
            want = CompletionTrigger::Continue;
        } else if (buf[0] == '.') {
            want = CompletionTrigger::Open;
        } else {
            want = CompletionTrigger::Close;
        }
        if (want == CompletionTrigger::Continue) {
            InputRequestCompletion(s, app, win, false);
        } else if (want == CompletionTrigger::Open) {
            InputRequestCompletion(s, app, win, true);
        } else {
            InputDismissCompletion(s);
        }
    }
    HandleSignatureHelpTrigger(s, app, win, Str(buf, n));
}

// ─── movement ─────────────────────────────────────────────────────────────

// How tall a logical line is: one line height per visual row the wrap map
// gives it.
static double DisplayLineH(const InputState* s, int row, float lineH) {
    // A folded-away line is worth no height at all, which is what makes the
    // walk below step straight over it: the row moves on and the y it is
    // carrying does not, so a closed fold costs one press to cross rather
    // than one per line inside it.
    if (FoldMapLineHidden(&s->folds, row)) {
        return 0;
    }
    int blanks =
        SpacerRowsBeforeLine(s, row + 1) - SpacerRowsBeforeLine(s, row);
    return ((double)InputWrapRows(s, row, nullptr, nullptr) + blanks) * lineH;
}

// Document y of `row`: the visual rows above it, less the ones a fold hides.
static double DocumentRowYWithoutCompletion(const InputState* s, int row,
                                            float lineH) {
    if (!s || row <= 0) {
        return 0;
    }
    if (SpacerRowsTotal(s) > 0) {
        return (double)InputDisplayBlockStart(s, row) * lineH;
    }
    const InputWrapMap* m = WrapMapOf(s, nullptr);
    bool folded = len(s->folds.folded) > 0;
    if (!folded) {
        if (!m) {
            return (double)row * lineH;
        }
        if (row < m->tree.LineCount()) {
            return (double)m->tree.RowsAbove(row) * lineH;
        }
        return (double)m->totalRows * lineH;
    }
    double y = 0;
    for (int i = 0; i < row; i++) {
        y += DisplayLineH(s, i, lineH);
    }
    return y;
}

static double DisplayRowDocY(const InputState* s, int row, float lineH) {
    double y = DocumentRowYWithoutCompletion(s, row, lineH);
    if (s && row > s->inlineCompletion.layoutLine) {
        y += (double)s->inlineCompletion.layoutRows * lineH;
    }
    return y;
}

// Where a vertical move of `lines` rows from `from` lands, and what to aim
// at on the next one — move_to and select_to both recompute the aim from
// where the caret ended up, and the whole point of a walk is to keep aiming
// at where it started. Exactly one of the two aims is set: the x when the
// display map answered, the column when it did not.
struct VerticalTarget {
    int offset = 0;
    float preferredX = -1;
    int preferredColumn = -1;
    bool lineEndAffinity = false;
    // The walk ran out of rows before it had moved "lines" of them: the caret
    // is already on the first (going up) or last (going down) visual row.
    bool noFurtherRow = false;
};

// One visual row of a line: its bytes [lo, hi), where its run starts from
// the text column's left edge, and the buffer offset of the line, which is
// what finds the inline tokens on it.
struct WrapRowSpan {
    int lo = 0;
    int hi = 0;
    float x = 0;
    int lineStart = 0;
};

static WrapRowSpan WrapRowSpanOf(const int* starts, int nRows, float indent,
                                 int lineLen, int k, int lineStart) {
    WrapRowSpan r;
    r.lo = starts[k];
    r.hi = k + 1 < nRows ? starts[k + 1] : lineLen;
    r.x = k > 0 ? indent : 0;
    r.lineStart = lineStart;
    return r;
}

static float WrapFontOf(const InputState* s) {
    if (s->lastFont > 0) {
        return s->lastFont;
    }
    return s->wrap.fontSize > 0 ? s->wrap.fontSize : 14.f;
}

// The advance of a run of the row's text, as its own shaped run.
static float WrapTextAdvance(PaintCtx* ctx, const InputState* s, Str text) {
    bool tab = false;
    for (int i = 0; i < len(text); i++) {
        if (text.s[i] == '\t') {
            tab = true;
            break;
        }
    }
    if (tab && s) {
        int tabSize = s->mode.tabSize > 0 ? s->mode.tabSize : 2;
        TabSliceMeasure measure = {ctx, WrapFontOf(s), s->lastFontWord};
        float space = TabSliceWidth(&measure, StrL(" "));
        if (space <= 0) {
            space = WrapFontOf(s) * 0.6f;
        }
        return TabExpandedWidth(text, space * (float)tabSize, &TabSliceWidth,
                                &measure);
    }
    float x = 0;
    if (len(text) > 0 && ctx) {
        TextMeasureAdvance(ctx, TextNoLineBreaks(GetTempArena(), text),
                           WrapFontOf(s), s->lastFontWord, &x);
    }
    return x;
}

// The row's fragments, as Rust's display map lays them: the text runs
// between inline tokens, and each token as its chip, `width` wide.
struct WrapFragment {
    int lo = 0; // into the line
    int hi = 0;
    bool chip = false;
    float width = 0; // a chip's
    bool caretBefore = false;
};

static InlayRange WrapRowInlays(const InputState* s, Str line, WrapRowSpan r) {
    return InlaysIn(s, r.lineStart + r.lo, r.lineStart + r.hi,
                    r.hi == len(line));
}

static int WrapRowFragments(const InputState* s, WrapRowSpan r,
                            WrapFragment* out, int cap, InlayRange hints) {
    int n = 0;
    int at = r.lo;
    if (hints.count > 0) {
        for (int i = 0; i < hints.count && n + 2 < cap; i++) {
            const InputInlay& hint = hints.items[i];
            int offset = hint.offset - r.lineStart;
            if (at < offset) out[n++] = {at, offset, false, 0};
            out[n++] = {offset, offset, true, hint.width, hint.caretBefore};
            at = offset;
        }
        if (at < r.hi) out[n++] = {at, r.hi, false, 0};
        return n;
    }
    const Vec<InlineTokenSpan>* spans =
        InputTokensVisible(s) ? InputTokens(s) : nullptr;
    int nSpans = spans ? len(spans) : 0;
    const Vec<float>& widths = s->wrap.tokenWidths;
    for (int i = 0; i < nSpans && n + 2 < cap; i++) {
        const InlineTokenSpan& span = (*spans)[i];
        int lo = span.start - r.lineStart;
        int hi = span.end - r.lineStart;
        if (hi <= r.lo || lo >= r.hi) {
            continue;
        }
        if (lo > at) {
            out[n++] = {at, lo, false, 0};
        }
        float w = len(widths) == nSpans ? widths[i] : 0;
        out[n++] = {lo, hi, true, w};
        at = hi;
    }
    if (at < r.hi || n == 0) {
        out[n++] = {at, r.hi, false, 0};
    }
    return n;
}

static int WrapGeometryPieces(const InputState* state, Str line, WrapRowSpan r,
                              WrapFragment** pieces, int cap) {
    InlayRange hints = WrapRowInlays(state, line, r);
    if (hints.count > cap / 2 - 1) {
        int size = 2 * hints.count + 1;
        auto* all = (WrapFragment*)Alloc(GetTempArena(),
                                         size * (int)sizeof(WrapFragment));
        if (all) {
            *pieces = all;
            cap = size;
        }
    }
    return WrapRowFragments(state, r, *pieces, cap, hints);
}

// x_for_index within the row, from the text column's left edge. An offset
// inside a chip stands at the chip's left edge.
static float WrapRowX(PaintCtx* ctx, const InputState* s, Str line,
                      WrapRowSpan r, int local) {
    if (const RangeDecorationRow* row =
            LastShapedInputRow(s, ctx, r.lineStart + r.lo, r.hi - r.lo)) {
        Point caret = ShapedInputRowCaretPoint(
            ctx, *row, r.lineStart + ClampI(local, r.lo, r.hi), true);
        return r.x + caret.x - row->text->x;
    }
    WrapFragment scratch[64];
    WrapFragment* frags = scratch;
    int n = WrapGeometryPieces(s, line, r, &frags, dimofi(scratch));
    float x = r.x;
    for (int i = 0; i < n; i++) {
        const WrapFragment& f = frags[i];
        if (f.chip && f.lo == f.hi) {
            if (local < f.lo || (local == f.lo && f.caretBefore)) break;
            x += f.width;
            continue;
        }
        if (local <= f.lo) {
            break;
        }
        if (f.chip) {
            if (local < f.hi) {
                break;
            }
            x += f.width;
            continue;
        }
        int end = local < f.hi ? local : f.hi;
        x += WrapTextAdvance(ctx, s, Str(line.s + f.lo, end - f.lo));
        if (local < f.hi) {
            break;
        }
    }
    return x;
}

static float MeasuredLineX(PaintCtx* ctx, const InputState* s, Str line,
                           int lineStart, int local) {
    WrapRowSpan whole;
    whole.hi = len(line);
    whole.lineStart = lineStart;
    return WrapRowX(ctx, s, line, whole, local);
}

static float InputTextColumnX(const InputState* state) {
    if (state->contentBox.w > 0 && state->textOriginOffset >= 0) {
        return state->contentBox.x + state->textOriginOffset;
    }
    return state->lastBounds.x;
}

static void AlignWrapRow(PaintCtx* ctx, const InputState* state, Str line,
                         const int* starts, int count, WrapRowSpan* row) {
    TextAlign align = InputRowAlignment(state, line, starts, count);
    if (align == TextAlign::Left) return;
    const InputPaintedRows* painted = LastPaintedRows(state, ctx->window);
    if (painted && painted->docVersion == state->docVersion) {
        for (int i = 0; i < painted->geometry.nRows; i++) {
            const RangeDecorationRow& visible = painted->geometry.rows[i];
            if (visible.text && visible.start == row->lineStart + row->lo &&
                visible.len == row->hi - row->lo) {
                row->x = visible.text->x - InputTextColumnX(state);
                return;
            }
        }
    }
    float width = WrapRowX(ctx, state, line, *row, row->hi) - row->x;
    float column = state->contentBox.w - std::max(0.f, state->textOriginOffset);
    if (state->gutterSide == Side::Right) {
        column -= state->gutterLaneW + state->gutterGap;
    }
    row->x += TextAlignedRowLeft(align, column, width);
}

static float SingleLineTokenCaretX(PaintCtx* ctx, const InputState* s,
                                   int cursor) {
    Str text = InputValue(s);
    WrapRowSpan row;
    row.hi = len(text);
    return WrapRowX(ctx, s, text, row, cursor);
}

// closest_index_for_x within the row: a byte offset into the line. A press on
// a chip lands before it on its left half and after it on its right half.
static int WrapRowIndexAt(PaintCtx* ctx, const InputState* s, Str line,
                          WrapRowSpan r, float x) {
    if (r.hi <= r.lo || !ctx || (x <= r.x && s->kind != InputKind::Textarea)) {
        return r.lo;
    }
    if (const RangeDecorationRow* row =
            LastShapedInputRow(s, ctx, r.lineStart + r.lo, r.hi - r.lo)) {
        int offset = ShapedInputRowHit(ctx, *row, row->text->x + x - r.x,
                                       row->text->h * 0.5f);
        if (offset >= 0) return r.lo + offset;
    }
    WrapFragment scratch[64];
    WrapFragment* frags = scratch;
    int n = WrapGeometryPieces(s, line, r, &frags, dimofi(scratch));
    float at = r.x;
    float font = WrapFontOf(s);
    for (int i = 0; i < n; i++) {
        const WrapFragment& f = frags[i];
        if (f.chip) {
            if (x < at + f.width) {
                return x < at + f.width * 0.5f ? f.lo : f.hi;
            }
            at += f.width;
            continue;
        }
        Str text = Str(line.s + f.lo, f.hi - f.lo);
        float w = WrapTextAdvance(ctx, s, text);
        if (x < at + w || i == n - 1) {
            bool tab = false;
            for (int k = 0; k < len(text); k++) {
                if (text.s[k] == '\t') {
                    tab = true;
                    break;
                }
            }
            if (tab) {
                return f.lo + TabSourceAtX(ctx, s, text, x - at);
            }
            return f.lo +
                   TextIndexAt(ctx, TextNoLineBreaks(GetTempArena(), text),
                               font, 0, false, x - at, 0, s->lastFontWord);
        }
        at += w;
    }
    return r.hi;
}

// display_map.rs: a vertical move walks *display* rows, so a wrapped line
// takes as many presses to cross as it has visual rows. The caret's row and x
// come off the wrap map, the walk steps a row at a time through the lines
// around it, skipping what a fold hides, and the x maps back to an offset in
// the row it lands on. False when the field does not wrap, which leaves the
// logical-line walk.
static bool VerticalTargetDisplay(const InputState* s, Window* win, int lines,
                                  Str t, int from, VerticalTarget* out) {
    if (!win) {
        return false;
    }
    PaintCtx* ctx = &win->paint;
    bool spaced = SpacerRowsTotal(s) > 0;
    if (!WrapMapOf(s, ctx) && !spaced) {
        return false;
    }
    RopePoint p = RopeOffsetToPoint(t, from);
    Str text = RopeSliceLine(t, p.row);
    int start = RopeLineStartOffset(t, p.row);
    const int* starts = nullptr;
    float indent = 0;
    int nRows = InputWrapRows(s, p.row, &starts, &indent);
    int k =
        WrapRowOfOffset(starts, nRows, from - start, s->cursorLineEndAffinity);
    WrapRowSpan source =
        WrapRowSpanOf(starts, nRows, indent, len(text), k, start);
    AlignWrapRow(ctx, s, text, starts, nRows, &source);
    float cx = WrapRowX(ctx, s, text, source, from - start);
    Point caret;
    if ((s->kind == InputKind::Textarea || s->align != 0) &&
        InputLastCaretPoint(s, win, from, &caret)) {
        cx = caret.x - InputTextColumnX(s);
    }
    // The x the whole walk aims at, so crossing a short row and coming back
    // lands where it started.
    float wantX = s->preferredX >= 0 ? s->preferredX : cx;
    int maxLine = RopeLinesLen(t) - 1;
    int line = p.row;
    int row = k;
    if (spaced) {
        InputDisplayMapRef map = InputDisplayMap(s);
        Selection current = {};
        int display = InputBufferLineDisplayRows(map, line, &current)
                          ? current.start + k
                          : InputBufferLineDisplayRow(map, line);
        int last = InputDisplayRowCount(map) - 1;
        int64_t shifted = (int64_t)display + lines;
        int targetRow =
            shifted < 0 ? 0 : (shifted > last ? last : (int)shifted);
        targetRow = NearestTextDisplayRow(map, targetRow, lines > 0);
        line = InputDisplayRowBufferLine(map, targetRow);
        Selection target = {};
        if (!InputBufferLineDisplayRows(map, line, &target)) return false;
        row = targetRow - target.start;
        lines = 0;
    }
    for (int step = lines; step < 0; step++) {
        if (row > 0) {
            row--;
            continue;
        }
        int prev = line - 1;
        while (prev >= 0 && FoldMapLineHidden(&s->folds, prev)) {
            prev--;
        }
        if (prev < 0) {
            break;
        }
        line = prev;
        row = InputWrapRows(s, line, nullptr, nullptr) - 1;
    }
    for (int step = lines; step > 0; step--) {
        if (row + 1 < InputWrapRows(s, line, nullptr, nullptr)) {
            row++;
            continue;
        }
        int next = line + 1;
        while (next <= maxLine && FoldMapLineHidden(&s->folds, next)) {
            next++;
        }
        if (next > maxLine) {
            break;
        }
        line = next;
        row = 0;
    }
    out->noFurtherRow = line == p.row && row == k;
    Str target = RopeSliceLine(t, line);
    nRows = InputWrapRows(s, line, &starts, &indent);
    WrapRowSpan r = WrapRowSpanOf(starts, nRows, indent, len(target), row,
                                  RopeLineStartOffset(t, line));
    AlignWrapRow(ctx, s, target, starts, nRows, &r);
    int local = WrapRowIndexAt(ctx, s, target, r, wantX);
    out->offset = RopeLineStartOffset(t, line) + local;
    // The end of a row that is not its line's last is the start of the next
    // one: the affinity keeps the caret on the row it was aimed at.
    out->lineEndAffinity = local == r.hi && row + 1 < nRows;
    out->preferredX = wantX;
    return true;
}

// The same move without a display map: whole lines, at the column the walk
// started from.
static VerticalTarget VerticalTargetFor(const InputState* s, Window* win,
                                        int lines, Str t, int from) {
    VerticalTarget out;
    if (VerticalTargetDisplay(s, win, lines, t, from, &out)) {
        return out;
    }
    RopePoint p = RopeOffsetToPoint(t, from);
    int column = s->preferredColumn >= 0 ? s->preferredColumn : p.column;
    int maxRow = RopeLinesLen(t) - 1;
    int row = p.row + lines;
    row = ClampI(row, 0, maxRow);
    out.noFurtherRow = row == p.row;
    int lineLen = RopeLineLen(t, row);
    int want = column < lineLen ? column : lineLen;
    out.offset =
        RopeClipOffset(t, RopeLineStartOffset(t, row) + want, Bias::Left);
    out.preferredColumn = column;
    return out;
}

// Where one cursor goes. `anchors` says the column and x are the walk's own
// and are kept as given, -1 included; otherwise the column is the offset's.
struct MoveTarget {
    int offset = 0;
    bool lineEndAffinity = false;
    bool anchors = false;
    int preferredColumn = -1;
    float preferredX = -1;
};

static MoveTarget TargetAt(int offset, bool lineEndAffinity = false) {
    MoveTarget t;
    t.offset = offset;
    t.lineEndAffinity = lineEndAffinity;
    return t;
}

static MoveTarget TargetOf(const VerticalTarget& v) {
    MoveTarget t;
    t.offset = v.offset;
    t.lineEndAffinity = v.lineEndAffinity;
    t.anchors = true;
    t.preferredColumn = v.preferredColumn;
    t.preferredX = v.preferredX;
    return t;
}

// movement.rs document_edge_past: keep the vertical column anchor through
// the edge so a move back to another row resumes at the original column.
static VerticalTarget VerticalDocumentEdge(const InputState* s, int lines,
                                           Str text, VerticalTarget target) {
    if (s->lastBounds.w > 0 && target.noFurtherRow) {
        target.offset = lines < 0 ? 0 : len(text);
        target.lineEndAffinity = false;
    }
    return target;
}

// The anchors a moved cursor ends up with.
static void ApplyAnchors(InputState* s, CursorSelection* c,
                         const MoveTarget& t) {
    if (t.anchors) {
        c->preferredColumn = t.preferredColumn;
        c->preferredX = t.preferredX;
    } else {
        c->preferredColumn = RopeOffsetToPoint(InputValue(s), c->Cursor())
                                 .column;
        c->preferredX = -1;
    }
}

// Where `f(cursor, isActive)` sends each caret, the active one first; n of
// them, in the temp arena.
template <class F>
static MoveTarget* CursorTargets(InputState* s, F f, int* n) {
    Arena* a = GetTempArena();
    CursorSelection* all = AllCursors(a, s, n);
    auto* targets = (MoveTarget*)Alloc(a, *n * (int)sizeof(MoveTarget));
    for (int i = 0; i < *n; i++) {
        targets[i] = f(all[i], i == 0);
    }
    return targets;
}

// A secondary caret's target snapped to a character boundary inside the text.
static int TargetBoundary(InputState* s, const MoveTarget& t, int textLen) {
    int off = InputCursorBoundary(s, t.offset, Bias::Left);
    return off < 0 ? 0 : (off > textLen ? textLen : off);
}

// move_all_cursors: `f(cursor, isActive)` says where each caret goes; each
// collapses there and overlapping ones merge. The active one's move is the
// single-cursor move_to — scroll, blink, the coalescing break — with the
// others put back after it.
template <class F>
static void MoveAllCursors(InputState* s, App* app, Window* win, F f) {
    int n = 0;
    MoveTarget* targets = CursorTargets(s, f, &n);
    InputMoveToWithAffinity(s, app, win, targets[0].offset,
                            targets[0].lineEndAffinity);
    CursorSelection active = ActiveCursor(s);
    ApplyAnchors(s, &active, targets[0]);
    SetActiveCursor(s, active);
    int textLen = len(InputValue(s));
    for (int i = 1; i < n; i++) {
        CursorSelection c;
        c.range = SelectionAt(TargetBoundary(s, targets[i], textLen));
        ApplyAnchors(s, &c, targets[i]);
        VecAppend(s->extraCursors, c);
    }
    InputMergeOverlappingCursors(s);
}

// extend_selection: the moving end follows the offset, and a selection
// dragged back through its anchor turns around.
static void ExtendSelection(CursorSelection* c, int offset) {
    if (c->reversed) {
        c->range.start = offset;
    } else {
        c->range.end = offset;
    }
    if (c->range.end < c->range.start) {
        c->reversed = !c->reversed;
        int t = c->range.start;
        c->range.start = c->range.end;
        c->range.end = t;
    }
}

// select_all_cursors_to: every selection extends to where `f` says, then the
// ones that now overlap merge. The active one goes through select_to, which
// is what keeps a double click's word whole.
template <class F>
static void SelectAllCursorsTo(InputState* s, App* app, Window* win, F f) {
    UndoBreakCoalescing(&s->undo);
    PauseBlink(s, app, win);
    int n = 0;
    MoveTarget* targets = CursorTargets(s, f, &n);
    InputSelectToWithAffinity(s, app, win, targets[0].offset,
                              targets[0].lineEndAffinity);
    if (targets[0].anchors) {
        s->preferredX = targets[0].preferredX;
        s->preferredColumn = targets[0].preferredColumn;
    }
    int textLen = len(InputValue(s));
    for (int i = 1; i < n; i++) {
        CursorSelection c = s->extraCursors[i - 1];
        ExtendSelection(&c, TargetBoundary(s, targets[i], textLen));
        if (c.IsEmpty() || targets[i].anchors) {
            ApplyAnchors(s, &c, targets[i]);
        }
        s->extraCursors[i - 1] = c;
    }
    InputMergeOverlappingCursors(s);
}

// page_up / page_down: how many display rows the box currently shows, which
// is `input_bounds.height / line_height` in Rust. LayoutModeRows is the
// textarea's configured height and is 1 on a code editor, so using it made
// PageDown a one-line move.
static int InputPageLines(const InputState* s) {
    float lineH = s->lastLineH > 0 ? s->lastLineH : kInputLineH;
    float h = s->inputBounds.h > 0 ? s->inputBounds.h : s->viewH;
    if (lineH <= 0) {
        return 1;
    }
    int lines = (int)(h / lineH);
    return lines > 1 ? lines : 1;
}

// move_vertical. With `collapse`, a selection first collapses to its start
// (up) or end (down) and walks from there at that column. Plain arrows on
// macOS also reach the document edge when there is no further visual row.
static void MoveVertical(InputState* s, App* app, Window* win, int lines,
                         bool collapse, bool reachDocumentEdge) {
    if (InputIsSingleLine(s)) {
        return;
    }
    Str t = InputValue(s);
    PauseBlink(s, app, win);
    MoveAllCursors(s, app, win, [&](const CursorSelection& c, bool active) {
        CursorSelection from = c;
        if (collapse && !c.IsEmpty()) {
            from.range = SelectionAt(lines < 0 ? c.range.start : c.range.end);
            from.reversed = false;
            from.preferredColumn = -1;
            from.preferredX = -1;
        }
        return WithCursor(s, from, active, [&] {
            VerticalTarget target =
                VerticalTargetFor(s, win, lines, t, from.Cursor());
            if (reachDocumentEdge) {
                target = VerticalDocumentEdge(s, lines, t, target);
            }
            return TargetOf(target);
        });
    });
}

// select_up / select_down: the caret goes where the arrow alone would have
// taken it and the selection follows, rather than swallowing the whole line
// either side of it. Same walk, same aim kept across it — so shift+Down over
// a wrapped line takes one visual row at a time, and holding it and coming
// back leaves the selection where it was.
static void SelectVertical(InputState* s, App* app, Window* win, int lines) {
    if (InputIsSingleLine(s)) {
        return;
    }
    Str t = InputValue(s);
    // vertical_selection_target: selection reaches the edges on every target.
    SelectAllCursorsTo(s, app, win, [&](const CursorSelection& c, bool active) {
        return WithCursor(s, c, active, [&] {
            VerticalTarget target =
                VerticalTargetFor(s, win, lines, t, c.Cursor());
            return TargetOf(VerticalDocumentEdge(s, lines, t, target));
        });
    });
    // scroll_to: the moving end of the selection takes the view with it, the
    // way move_to does for the caret.
    InputScrollToCursor(s, lines < 0 ? InputMoveDir::Up : InputMoveDir::Down);
}

// add_cursor_above / add_cursor_below: one more caret a row away from each
// existing one, at its column. A cursor that would not move — on the first
// or last row — or that would land on an existing caret adds nothing.
static void AddCursorVertical(InputState* s, App* app, Window* win, int lines) {
    if (!InputIsMultiLine(s)) {
        return;
    }
    PauseBlink(s, app, win);
    // Changing the cursor set ends the editing gesture that came before it.
    UndoBreakCoalescing(&s->undo);
    Str t = InputValue(s);
    Arena* a = GetTempArena();
    int n = 0;
    CursorSelection* all = AllCursors(a, s, &n);
    int newest = -1;
    for (int i = 0; i < n; i++) {
        const CursorSelection& c = all[i];
        int off = c.Cursor();
        VerticalTarget to = WithCursor(s, c, i == 0, [&] {
            return VerticalTargetFor(s, win, lines, t, off);
        });
        if (to.offset == off || HasCursorAt(s, to.offset)) {
            continue;
        }
        CursorSelection added;
        added.range = SelectionAt(to.offset);
        added.preferredColumn = to.preferredColumn;
        added.preferredX = to.preferredX;
        VecAppend(s->extraCursors, added);
        newest = to.offset;
    }
    // scroll_to the caret added last, so the row it went to comes into view.
    if (newest >= 0) {
        InputScrollToOffset(s, newest, InputMoveDir::None);
    }
    Notify(app, win);
}

// Nothing to delete, such as Delete at the end of the text. The empty edit
// would still report a change and clear the diagnostics.
static bool NothingToDelete(InputState* s, App* app, Window* win) {
    if (s->imeMarking) {
        return false;
    }
    UndoBreakCoalescing(&s->undo);
    PauseBlink(s, app, win);
    return true;
}

// delete_selections: what backspace and forward delete do with several
// cursors. A collapsed cursor takes the character beside it; a selection
// takes itself. The cursors the user had go into the step first, since the
// expanded ranges cannot say where the carets stood.
static void DeleteSelections(InputState* s, App* app, Window* win,
                             EditIntent collapsedIntent, bool forward) {
    if (!InputIsEditable(s)) {
        return;
    }
    Arena* a = GetTempArena();
    int n = 0;
    CursorSelection* cursors = AllCursors(a, s, &n);
    bool allEmpty = true;
    for (int i = 0; i < n; i++) {
        allEmpty = allEmpty && cursors[i].IsEmpty();
    }
    EditIntent intent = allEmpty ? collapsedIntent : EditIntent::Atomic;
    auto* targets =
        (CursorSelection*)Alloc(a, n * (int)sizeof(CursorSelection));
    for (int i = 0; i < n; i++) {
        CursorSelection c = cursors[i];
        if (c.IsEmpty()) {
            int off = c.Cursor();
            int other = WithCursor(s, c, i == 0, [&] {
                return forward ? InputNextBoundary(s, off)
                               : InputPreviousBoundary(s, off);
            });
            c.range =
                Selection{off < other ? off : other, off < other ? other : off};
            c.reversed = false;
        }
        targets[i] = c;
    }
    bool nothing = true;
    for (int i = 0; i < n; i++) {
        nothing = nothing && targets[i].range.IsEmpty();
    }
    if (nothing && NothingToDelete(s, app, win)) {
        return;
    }
    UndoBeginTransactionWith(&s->undo, intent);
    UndoRecordSelections(&s->undo, cursors, n, cursors, n);
    SetAllCursors(s, targets, n);
    s->undo.hasPendingIntent = true;
    s->undo.pendingIntent = intent;
    InputReplaceTextInRange(s, app, win, nullptr, Str{});
    int nAfter = 0;
    CursorSelection* after = AllCursors(a, s, &nAfter);
    UndoRecordSelections(&s->undo, cursors, n, after, nAfter);
    UndoCommitTransaction(&s->undo);
    PauseBlink(s, app, win);
}

// paste with several cursors: one clipboard line per selection when the
// counts match, in document order. False when they do not, and the whole
// text goes in at every cursor instead.
static bool PasteLinesToCursors(InputState* s, App* app, Window* win,
                                Str text) {
    InputMergeOverlappingCursors(s);
    int count = InputCursorCount(s);
    // split_terminator: a final newline ends the last line and is not an
    // extra empty one, so "x\ny\n" is two lines for two cursors.
    int lines = len(text) == 0 ? 0 : 1;
    for (int i = 0; i < len(text); i++) {
        if (text.s[i] == '\n') {
            lines++;
        }
    }
    if (len(text) > 0 && text.s[len(text) - 1] == '\n') {
        lines--;
    }
    if (count < 2 || lines != count) {
        return false;
    }
    Arena* a = GetTempArena();
    int n = 0;
    CursorSelection* all = AllCursors(a, s, &n);
    auto* ranges = (Selection*)Alloc(a, n * (int)sizeof(Selection));
    auto* texts = (Str*)Alloc(a, n * (int)sizeof(Str));
    auto* parts = (Str*)Alloc(a, n * (int)sizeof(Str));
    int at = 0;
    for (int k = 0; k < n; k++) {
        int end = at;
        while (end < len(text) && text.s[end] != '\n') {
            end++;
        }
        int contentEnd = end;
        if (contentEnd > at && text.s[contentEnd - 1] == '\r') {
            contentEnd--;
        }
        parts[k] = Str(text.s + at, contentEnd - at);
        at = end + 1;
    }
    for (int i = 0; i < n; i++) {
        // The cursor's rank in document order picks its line.
        int rank = 0;
        for (int j = 0; j < n; j++) {
            if (all[j].range.start < all[i].range.start ||
                (all[j].range.start == all[i].range.start && j < i)) {
                rank++;
            }
        }
        ranges[i] = all[i].range;
        texts[i] = parts[rank];
    }
    InputReplaceTextInRanges(s, app, win, ranges, texts, n);
    InputScrollToCursor(s, InputMoveDir::None);
    return true;
}

// restore_selections: the cursors a step recorded, clamped to the text as it
// is now.
static void RestoreCursors(InputState* s, const CursorSelection* sels, int n) {
    Arena* a = GetTempArena();
    int textLen = len(InputValue(s));
    auto* out = (CursorSelection*)Alloc(a, n * (int)sizeof(CursorSelection));
    for (int i = 0; i < n; i++) {
        out[i] = sels[i];
        if (out[i].range.start > textLen) {
            out[i].range.start = textLen;
        }
        if (out[i].range.end > textLen) {
            out[i].range.end = textLen;
        }
        if (s->tokens) {
            NormalizeTokenRange(s->tokens->spans, &out[i].range.start,
                                &out[i].range.end);
        }
    }
    SetAllCursors(s, out, n);
    InputMergeOverlappingCursors(s);
    s->cursorLineEndAffinity = false;
}

// ─── actions ──────────────────────────────────────────────────────────────

static void DeleteRange(InputState* s, App* app, Window* win, int a, int b) {
    if (a > b) {
        int t = a;
        a = b;
        b = t;
    }
    if (a == b && NothingToDelete(s, app, win)) {
        return;
    }
    Selection r = {a, b};
    InputReplaceTextInRange(s, app, win, &r, Str{});
    PauseBlink(s, app, win);
}

static void DoCopy(InputState* s, Window* win) {
    if (!InputIsCopyable(s) || !win) {
        return;
    }
    ClipboardSetText(win, SelectedTexts(GetTempArena(), s));
}

static bool TransactionHasTokenDelta(const UndoTransaction* t) {
    if (!t) {
        return false;
    }
    for (int i = 0; i < t->len; i++) {
        if (t->changes[i].tokenDelta) {
            return true;
        }
    }
    return false;
}

// The end of replaying a transaction either way: the cursors recorded on that
// side of it (or `sel` when none were), token replay off, and the auto-closed
// pairs as they were.
static void UndoRestoreState(InputState* s, const CursorSelection* sels,
                             int nSels, Selection sel,
                             const AutoClosedPairRange* pairs, int nPairs) {
    if (nSels > 0) {
        RestoreCursors(s, sels, nSels);
    } else {
        s->cursorLineEndAffinity = false;
        int textLen = len(InputValue(s));
        sel.start = std::min(sel.start, textLen);
        sel.end = std::min(sel.end, textLen);
        if (s->tokens) {
            NormalizeTokenRange(s->tokens->spans, &sel.start, &sel.end);
        }
        s->selectedRange = sel;
        s->selectionReversed = false;
    }
    if (s->tokens) {
        s->tokens->replaying = false;
    }
    AutoClosedRestore(s->autoClosed, pairs, nPairs);
}

static bool DoUndo(InputState* s, App* app, Window* win) {
    const UndoTransaction* t = UndoPopUndo(&s->undo);
    if (!t || t->len == 0) return false;

    HighlightChange highlightChange(s);
    UndoSetIgnoring(&s->undo, true);
    bool tokenAware =
        (s->tokens && len(s->tokens->spans) > 0) || TransactionHasTokenDelta(t);
    if (s->tokens) {
        s->tokens->replaying = tokenAware;
    }
    // The list is applied backwards, so the selection to restore is the
    // one recorded before the first change in it.
    Selection sel = t->changes[0].selBefore;
    for (int i = t->len - 1; i >= 0; i--) {
        Selection r = t->changes[i].newRange;
        InputReplaceTextInRange(s, app, win, &r, t->changes[i].oldText);
        if (tokenAware) {
            ReplayTokens(s, r.start, r.end, len(t->changes[i].oldText),
                         t->changes[i].tokenDelta, true);
        }
    }
    UndoRestoreState(s, t->selsBefore, t->nSelsBefore, sel, t->pairsBefore,
                     t->nPairsBefore);
    UndoSetIgnoring(&s->undo, false);
    return true;
}

static bool DoRedo(InputState* s, App* app, Window* win) {
    const UndoTransaction* t = UndoPopRedo(&s->undo);
    if (!t || t->len == 0) return false;

    HighlightChange highlightChange(s);
    UndoSetIgnoring(&s->undo, true);
    bool tokenAware =
        (s->tokens && len(s->tokens->spans) > 0) || TransactionHasTokenDelta(t);
    if (s->tokens) {
        s->tokens->replaying = tokenAware;
    }
    Selection sel = t->changes[t->len - 1].selAfter;
    for (int i = 0; i < t->len; i++) {
        Selection r = t->changes[i].oldRange;
        InputReplaceTextInRange(s, app, win, &r, t->changes[i].newText);
        if (tokenAware) {
            ReplayTokens(s, r.start, r.end, len(t->changes[i].newText),
                         t->changes[i].tokenDelta, false);
        }
    }
    UndoRestoreState(s, t->selsAfter, t->nSelsAfter, sel, t->pairsAfter,
                     t->nPairsAfter);
    UndoSetIgnoring(&s->undo, false);
    return true;
}

// ─── indent ───────────────────────────────────────────────────────────────
//
// indent.rs. Tab and shift-tab inside a field, which Rust binds to
// IndentInline / OutdentInline in the input's key context — innermost, so the
// window's focus ring only gets the keystroke when the field does not want it.

// LayoutMode::is_indentable. An auto-growing field has no blocks to indent;
// a plain textarea and a code editor do.
static bool ModeIsIndentable(const InputState* s) {
    return s->mode.kind == LayoutModeKind::PlainText ||
           s->mode.kind == LayoutModeKind::CodeEditor;
}

TabSize InputIndentTabSize(const InputState* s) {
    int n = s->mode.tabSize > 0 ? s->mode.tabSize : 2;
    return {n, s->mode.hardTabs};
}

// TabSize::to_string, shared by inline, block and automatic indentation.
static Str TabIndent(const InputState* s) {
    return InputIndentTabSize(s).ToString(GetTempArena());
}

// A field that has nothing to indent returns false, which is cx.propagate().
static bool IndentReady(const InputState* s) {
    return InputIsMultiLine(s) && ModeIsIndentable(s);
}

enum class IndentDirection {
    Indent,
    Outdent
};

static bool IsEmptyRow(Str t, int row) {
    int start = RopeLineStartOffset(t, row);
    return start >= len(t) || t.s[start] == '\n' || t.s[start] == '\r';
}

// How many bytes the removed ranges take before `offset`.
static int RemovedBefore(const Selection* edits, int n, int offset) {
    int removed = 0;
    for (int i = 0; i < n; i++) {
        removed +=
            std::min(edits[i].end, offset) - std::min(edits[i].start, offset);
    }
    return removed;
}

static int CountEditsWithStartAtOrBefore(const Selection* edits, int n,
                                         int offset) {
    int c = 0;
    for (int i = 0; i < n; i++) {
        if (edits[i].start <= offset) {
            c++;
        }
    }
    return c;
}

// compute_block_indent: one edit at the start of every line any selection
// touches, and each selection's ends mapped through the edits before them —
// all of them, other cursors' included. A point inside indentation an outdent
// removes stays on its line.
static void ComputeBlockIndent(Arena* a, const InputState* s,
                               IndentDirection dir, Str tab,
                               const CursorSelection* sels, int n,
                               Selection** outEdits, int* nEdits,
                               CursorSelection** outSels) {
    Str t = InputValue(s);
    int cap = 0;
    for (int i = 0; i < n; i++) {
        cap += RopeOffsetToPoint(t, sels[i].range.end).row -
               RopeOffsetToPoint(t, sels[i].range.start).row + 1;
    }
    int* rows = (int*)Alloc(a, cap * (int)sizeof(int));
    int nRows = 0;
    for (int i = 0; i < n; i++) {
        int r0 = RopeOffsetToPoint(t, sels[i].range.start).row;
        RopePoint end = RopeOffsetToPoint(t, sels[i].range.end);
        // A selection that ends at the start of a line does not cover that
        // line.
        int r1 = end.column == 0 && end.row > r0 ? end.row - 1 : end.row;
        for (int r = r0; r <= r1; r++) {
            // Indenting the empty lines inside a selection would only leave
            // trailing whitespace on them.
            if (dir == IndentDirection::Indent && r0 != r1 &&
                IsEmptyRow(t, r)) {
                continue;
            }
            // Sorted and unique as it fills, the set Rust sorts afterwards.
            int j = nRows;
            while (j > 0 && rows[j - 1] > r) {
                j--;
            }
            if (j > 0 && rows[j - 1] == r) {
                continue;
            }
            memmove(rows + j + 1, rows + j, (size_t)(nRows - j) * sizeof(int));
            rows[j] = r;
            nRows++;
        }
    }
    auto* edits = (Selection*)Alloc(a, nRows * (int)sizeof(Selection));
    int m = 0;
    for (int k = 0; k < nRows; k++) {
        int lineStart = RopeLineStartOffset(t, rows[k]);
        if (dir == IndentDirection::Indent) {
            edits[m++] = Selection{lineStart, lineStart};
        } else {
            int size =
                InputIndentTabSize(s)
                    .OutdentLen(Str(t.s + lineStart, len(t) - lineStart));
            if (size > 0) {
                edits[m++] = Selection{lineStart, lineStart + size};
            }
        }
    }
    auto mapOffset = [&](int offset) {
        if (dir == IndentDirection::Indent) {
            return offset +
                   CountEditsWithStartAtOrBefore(edits, m, offset) * len(tab);
        }
        return offset - RemovedBefore(edits, m, offset);
    };
    auto* out = (CursorSelection*)Alloc(a, n * (int)sizeof(CursorSelection));
    for (int i = 0; i < n; i++) {
        out[i] = sels[i];
        out[i].range.start = mapOffset(sels[i].range.start);
        out[i].range.end = mapOffset(sels[i].range.end);
        out[i].preferredColumn = -1;
        out[i].preferredX = -1;
    }
    *outEdits = edits;
    *nEdits = m;
    *outSels = out;
}

// compute_inline_indent: a tab at each collapsed caret, or the tab off the
// front of each caret's line if it has one. An edit that would overlap an
// earlier one is dropped; every caret then moves by the surviving edits at
// or before it, so one whose own edit was dropped stays where it is.
static void ComputeInlineIndent(Arena* a, const InputState* s,
                                IndentDirection dir, Str tab,
                                const CursorSelection* sels, int n,
                                Selection** outEdits, int* nEdits,
                                CursorSelection** outSels) {
    Str t = InputValue(s);
    auto* ranges = (Selection*)Alloc(a, n * (int)sizeof(Selection));
    int nRanges = 0;
    for (int i = 0; i < n; i++) {
        int cursor = sels[i].Cursor();
        Selection r;
        if (dir == IndentDirection::Indent) {
            r = Selection{cursor, cursor};
        } else {
            int start =
                RopeLineStartOffset(t, RopeOffsetToPoint(t, cursor).row);
            int size = InputIndentTabSize(s)
                           .OutdentLen(Str(t.s + start, len(t) - start));
            if (size == 0) {
                continue;
            }
            r = Selection{start, start + size};
        }
        int j = nRanges;
        while (j > 0 && ranges[j - 1].start > r.start) {
            ranges[j] = ranges[j - 1];
            j--;
        }
        ranges[j] = r;
        nRanges++;
    }
    auto* edits = (Selection*)Alloc(a, n * (int)sizeof(Selection));
    int m = 0;
    int lastEnd = -1;
    for (int i = 0; i < nRanges; i++) {
        if (lastEnd >= 0 && ranges[i].start < lastEnd) {
            continue;
        }
        lastEnd = ranges[i].end;
        edits[m++] = ranges[i];
    }
    auto* out = (CursorSelection*)Alloc(a, n * (int)sizeof(CursorSelection));
    for (int i = 0; i < n; i++) {
        int cursor = sels[i].Cursor();
        int at = cursor;
        if (dir == IndentDirection::Indent) {
            at += CountEditsWithStartAtOrBefore(edits, m, cursor) * len(tab);
        } else {
            at -= RemovedBefore(edits, m, cursor);
        }
        out[i] = CursorSelection{};
        out[i].range = SelectionAt(at);
    }
    *outEdits = edits;
    *nEdits = m;
    *outSels = out;
}

// apply_indent: an indent or outdent across every cursor as one batch edit,
// which keeps it a single undo step that puts every cursor back. A selection
// anywhere, or the block pair, moves whole lines; collapsed carets with the
// inline pair get the tab where they stand. A field with nothing to indent
// returns false, which is cx.propagate().
void InputReplaceCursors(InputState* s, const CursorSelection* all, int n) {
    SetAllCursors(s, all, n);
}

void InputBeginOccurrenceSelection(InputState* s, App* app, Window* win) {
    UndoBreakCoalescing(&s->undo);
    s->hasSelectedWordRange = false;
    PauseBlink(s, app, win);
    InputHideContextMenu(s);
    InputDismissHover(s);
    InputFollowSnippets(s);
    ScheduleSignatureHelpRefresh(s);
    InputDismissRename(s);
    InputClearInlineCompletion(s);
    Notify(app, win);
}

void InputBeginCommand(InputState* s) {
    UndoBeginTransaction(&s->undo);
    s->undo.hasPendingIntent = true;
    s->undo.pendingIntent = EditIntent::Atomic;
}

void InputEndCommand(InputState* s, App* app, Window* win,
                     const CursorSelection* before,
                     const CursorSelection* after, int n, bool merge) {
    SetAllCursors(s, after, n);
    if (merge) InputMergeOverlappingCursors(s);
    int nAfter = 0;
    CursorSelection* placed = AllCursors(GetTempArena(), s, &nAfter);
    UndoRecordSelections(&s->undo, before, n, placed, nAfter);
    UndoCommitTransaction(&s->undo);
    InputScrollToCursor(s, InputMoveDir::None);
    PauseBlink(s, app, win);
    Notify(app, win);
}

static bool ApplyIndent(InputState* s, App* app, Window* win,
                        IndentDirection dir, bool block) {
    if (!InputIsEditable(s) || !IndentReady(s)) {
        return false;
    }
    Str tab = TabIndent(s);
    Arena* a = GetTempArena();
    int n = 0;
    CursorSelection* before = AllCursors(a, s, &n);
    bool useBlock = block;
    for (int i = 0; i < n; i++) {
        useBlock = useBlock || !before[i].IsEmpty();
    }
    Selection* edits = nullptr;
    int nEdits = 0;
    CursorSelection* after = nullptr;
    if (useBlock) {
        ComputeBlockIndent(a, s, dir, tab, before, n, &edits, &nEdits, &after);
    } else {
        ComputeInlineIndent(a, s, dir, tab, before, n, &edits, &nEdits, &after);
    }
    if (nEdits == 0) {
        return true;
    }
    auto* texts = (Str*)Alloc(a, nEdits * (int)sizeof(Str));
    for (int i = 0; i < nEdits; i++) {
        texts[i] = dir == IndentDirection::Indent ? tab : Str{};
    }
    UndoBeginTransaction(&s->undo);
    s->undo.hasPendingIntent = true;
    s->undo.pendingIntent = EditIntent::Atomic;
    InputReplaceTextInRanges(s, app, win, edits, texts, nEdits);
    SetAllCursors(s, after, n);
    UndoRecordSelections(&s->undo, before, n, after, n);
    UndoCommitTransaction(&s->undo);
    InputScrollToCursor(s, InputMoveDir::None);
    PauseBlink(s, app, win);
    Notify(app, win);
    return true;
}

static Str InputNextLineIndent(InputState* s, App* app, Arena* a,
                               const CursorSelection& selection,
                               int* caretInText) {
    if (caretInText) *caretInText = -1;
    if (s->kind != InputKind::Editor) {
        return StrL("\n");
    }
    Str all = InputValue(s);
    int cursor = selection.Cursor();
    int lineStart = cursor;
    while (lineStart > 0 && all.s[lineStart - 1] != '\n' &&
           all.s[lineStart - 1] != '\r') {
        lineStart--;
    }
    auto leadingIndent = [all](int start) {
        int end = start;
        while (end < len(all) && (all.s[end] == ' ' || all.s[end] == '\t')) {
            end++;
        }
        return Str(all.s + start, end - start);
    };
    Str indent = leadingIndent(lineStart);
    // A caret inside the leading whitespace splits it: the whitespace after
    // the caret already moves down with the text, so the new line gets only
    // the part before the caret, or Enter would double it.
    if (cursor < lineStart + len(indent)) {
        StrBuilder part(a);
        part.AppendChar('\n');
        part.Append(Str(all.s + lineStart, cursor - lineStart));
        return part.TakeStr();
    }
    int lineEnd = cursor;
    while (lineEnd < len(all) && all.s[lineEnd] != '\n' &&
           all.s[lineEnd] != '\r') {
        lineEnd++;
    }
    int nextLineStart = lineEnd;
    if (nextLineStart < len(all) && all.s[nextLineStart] == '\r') {
        nextLineStart++;
    }
    if (nextLineStart < len(all) && all.s[nextLineStart] == '\n') {
        nextLineStart++;
    }
    LanguageConfig config = InputLanguageConfig(app, s->highlighter.Language());
    bool code = InputEditingContext(s, app, cursor) == SyntaxContext::Code;
    bool split = false;
    if (caretInText && s->smartIndent && code && selection.IsEmpty()) {
        for (int i = 0; i < config.nBrackets; i++) {
            const BracketPair& pair = config.brackets[i];
            if (pair.open && pair.close && !StrEq(pair.open, pair.close) &&
                InputSliceEq(all, cursor - len(pair.open), pair.open) &&
                InputSliceEq(all, cursor, pair.close)) {
                split = true;
                break;
            }
        }
    }
    TabSize tabSize = InputIndentTabSize(s);
    Str nextIndent = leadingIndent(nextLineStart);
    bool copyNextIndent =
        !split && tabSize.IndentCount(nextIndent) > tabSize.IndentCount(indent);
    if (copyNextIndent) {
        indent = nextIndent;
    }
    bool increase = false;
    if (!copyNextIndent && s->smartIndent && code) {
        Str before(all.s + lineStart, cursor - lineStart);
        before = StrTrimAscii(before);
        if (config.hasIndentationRules && config.indentation.increaseIndent) {
            increase = config.indentation
                           .increaseIndent(config.indentation.data, before);
        } else if (config.hasIndentationRules && config.indentation
                                                     .increasePattern.s) {
            increase =
                IndentPatternMatch(config.indentation.increasePattern, before);
        } else {
            for (int i = 0; i < config.nBrackets; i++) {
                Str open = config.brackets[i].open;
                if (open && len(before) >= len(open) &&
                    InputSliceEq(before, len(before) - len(open), open)) {
                    increase = true;
                    break;
                }
            }
        }
    }
    Str tab = TabIndent(s);
    if (!copyNextIndent && !increase && !split && s->smartIndent && code) {
        Str after(all.s + cursor, lineEnd - cursor);
        bool decrease = false;
        if (config.hasIndentationRules && config.indentation.decreaseIndent) {
            decrease = config.indentation
                           .decreaseIndent(config.indentation.data, after);
        } else if (config.hasIndentationRules && config.indentation
                                                     .decreasePattern.s) {
            decrease =
                IndentPatternMatch(config.indentation.decreasePattern, after);
        }
        if (decrease && len(indent) > 0) {
            if (indent.s[len(indent) - 1] == '\t') {
                indent = Str(indent.s, len(indent) - 1);
            } else {
                int tabN = len(tab);
                int end = len(indent);
                int n = 0;
                while (n < tabN && end > 0 && indent.s[end - 1] == ' ') {
                    end--;
                    n++;
                }
                indent = Str(indent.s, end);
            }
        }
    }
    int innerLen = len(indent) + (increase || split ? len(tab) : 0);
    int total = 1 + innerLen + (split ? 1 + len(indent) : 0);
    char* out = (char*)Alloc(a, total + 1);
    if (!out) {
        return StrL("\n");
    }
    int at = 0;
    out[at++] = '\n';
    if (len(indent) > 0) {
        memcpy(out + at, indent.s, (size_t)len(indent));
        at += len(indent);
    }
    if (increase || split) {
        memcpy(out + at, tab.s, (size_t)len(tab));
        at += len(tab);
    }
    if (split) {
        *caretInText = at;
        out[at++] = '\n';
        if (len(indent) > 0) {
            memcpy(out + at, indent.s, (size_t)len(indent));
            at += len(indent);
        }
    }
    out[at] = 0;
    return Str(out, at);
}

static void InsertNewlineAtEveryCursor(InputState* s, App* app, Window* win) {
    InputMergeOverlappingCursors(s);
    Arena* arena = GetTempArena();
    int count = 0;
    const CursorSelection* cursors = AllCursors(arena, s, &count);
    auto* ranges = (Selection*)Alloc(arena, count * (int)sizeof(Selection));
    auto* texts = (Str*)Alloc(arena, count * (int)sizeof(Str));
    if (!cursors || !ranges || !texts) return;
    for (int i = 0; i < count; i++) {
        ranges[i] = cursors[i].range;
        texts[i] = InputNextLineIndent(s, app, arena, cursors[i], nullptr);
    }
    InputReplaceTextInRanges(s, app, win, ranges, texts, count);
}

// paste_target: where a paste would go right now — the document as edited so
// far and the selections it would replace. Rust's document_revision is
// docVersion here, which every splice of the text moves.
InputPasteTarget InputPasteTargetOf(const InputState* s) {
    InputPasteTarget t;
    if (!s) {
        return t;
    }
    t.documentRevision = s->docVersion;
    t.active = s->selectedRange;
    t.reversed = s->selectionReversed;
    for (int i = 0; i < len(s->extraCursors); i++) {
        VecAppend(t.extra, s->extraCursors[i].range);
    }
    return t;
}

bool InputPasteTarget::operator==(const InputPasteTarget& o) const {
    if (documentRevision != o.documentRevision ||
        active.start != o.active.start || active.end != o.active.end ||
        reversed != o.reversed || len(extra) != len(o.extra)) {
        return false;
    }
    for (int i = 0; i < len(extra); i++) {
        if (extra[i].start != o.extra[i].start || extra[i].end != o.extra[i]
                                                                      .end) {
            return false;
        }
    }
    return true;
}

// insert_clipboard: the text the way Paste inserts it — one atomic edit, one
// line per cursor when the counts match on a multi-line field. A one-line
// field turns each line break into a space before that edit. A clipboard
// without text (an image, say) is left alone rather than replacing the
// selection with nothing.
void InputInsertClipboard(InputState* s, App* app, Window* win,
                          const ClipboardItem& item) {
    if (!s) {
        return;
    }
    Str text = item.text;
    if (len(text) == 0 && len(item.externalPaths) > 0) {
        text = item.externalPaths;
    }
    if (len(text) == 0) {
        return;
    }
    // A paste is one atomic edit, never part of a typing run.
    s->undo.hasPendingIntent = true;
    s->undo.pendingIntent = EditIntent::Atomic;
    if (InputIsMultiLine(s) && len(s->extraCursors) > 0 &&
        PasteLinesToCursors(s, app, win, text)) {
        return;
    }
    if (!InputIsMultiLine(s)) {
        text = SingleLinePasteBreaks(GetTempArena(), s, text);
    }
    InputReplaceTextInRange(s, app, win, nullptr, text);
}

static void PendingPasteResolved(void*, App* app, Window* win,
                                 const ClipboardItem& item) {
    InputState* s = gPendingPaste.state;
    gPendingPaste.state = nullptr;
    if (!s) {
        return;
    }
    // The read can sit behind a permission prompt for as long as the user
    // likes. If they edited, moved the caret or left the input meanwhile,
    // the paste would land where they no longer mean it to; drop it, as the
    // browser's own paste event only reaches the focused input too.
    bool focused = s->focused && s->focusWin == win;
    if (InputIsEditable(s) && focused &&
        InputPasteTargetOf(s) == gPendingPaste.target) {
        InputInsertClipboard(s, app, win, item);
        AppInvalidate(win);
    }
}

// Moves every cursor (or, with `select`, extends every selection) to what
// `target()` answers with that cursor made the active one: the shape of every
// line and word motion.
template <typename Target>
static void AllCursorsWith(InputState* s, App* app, Window* win, bool select,
                           Target target) {
    auto each = [&](const CursorSelection& c, bool active) {
        return WithCursor(s, c, active, target);
    };
    if (select) {
        SelectAllCursorsTo(s, app, win, each);
    } else {
        MoveAllCursors(s, app, win, each);
    }
}

// state.rs's ActivateToken listener: the token the selection is exactly,
// handed to on_token_click as a keyboard click on the box it was drawn in
// (token_activation). Nothing happens without one, or while the field is
// disabled or its tokens are not shown.
static void ActivateSelectedToken(InputState* s, App* app, Window* win) {
    InlineTokenStore* store = s->tokens;
    const Vec<InlineTokenSpan>* spans = InputTokens(s);
    if (!store || !store->click || !spans || s->disabled ||
        !InputTokensVisible(s)) {
        return;
    }
    Selection sel = s->selectedRange;
    if (sel.start > sel.end) {
        sel = {sel.end, sel.start};
    }
    for (int i = 0; i < len(spans); i++) {
        const InlineTokenSpan& span = (*spans)[i];
        if (span.start != sel.start || span.end != sel.end) {
            continue;
        }
        Bounds bounds = {};
        if (!InputRangeToBounds(s, win, {span.start, span.end}, &bounds)) {
            return;
        }
        InlineTokenClickEvent ev = {};
        ev.span = span;
        ev.bounds = bounds;
        ev.click.keyboard = true;
        ev.click.el = bounds;
        Ctx cx = {};
        cx.app = app;
        cx.win = win;
        cx.a = win ? win->frameArena : nullptr;
        // The listener may write the field — a reentrant activation — so
        // nothing of `s` is read after it.
        store->click(&ev, &cx, store->clickUser);
        return;
    }
}

// arrows_mirrored: Left and Right follow the caret's line, not the window.
// The line's direction is its first strong character (UAX #9 P2/P3), so a
// line of digits or Latin stays logical under a right-to-left layout.
// One decision for the line keeps a repeated arrow from bouncing at a run
// boundary. Source code stays left to right in any layout direction.
static bool InputLineIsRtlAt(const InputState* s, int offset) {
    if (!s) {
        return false;
    }
    if (offset < 0) {
        offset = 0;
    }
    if (offset > len(s->text)) {
        offset = len(s->text);
    }
    int row = InputOffsetToPoint(s, offset).row;
    return FirstStrongBidi(InputSliceLine(s, row)) == ParagraphBidi::Right;
}

static int ActiveCursorOffset(const InputState* s) {
    if (!s) {
        return 0;
    }
    return s->selectionReversed ? s->selectedRange.start : s->selectedRange.end;
}

static InputAction MirrorVisualInputAction(InputAction action) {
    switch (action) {
        case InputAction::MoveLeft:
            return InputAction::MoveRight;
        case InputAction::MoveRight:
            return InputAction::MoveLeft;
        case InputAction::MoveToPreviousWord:
            return InputAction::MoveToNextWord;
        case InputAction::MoveToNextWord:
            return InputAction::MoveToPreviousWord;
        case InputAction::SelectLeft:
            return InputAction::SelectRight;
        case InputAction::SelectRight:
            return InputAction::SelectLeft;
        case InputAction::SelectToPreviousWordStart:
            return InputAction::SelectToNextWordEnd;
        case InputAction::SelectToNextWordEnd:
            return InputAction::SelectToPreviousWordStart;
        default:
            return action;
    }
}

bool InputPerform(InputState* s, App* app, Window* win, InputAction action,
                  bool shift, bool secondary) {
    if (!s) {
        return false;
    }
    // handle_action_for_context_menu: while a menu is up it takes the four
    // keys that drive it before the field does — the host's own popover
    // first, if it drew one, and then the editor's.
    if (s->captureSuggestionAction.IsValid()) {
        bool consumed = false;
        InputActionCapture capture = {action, shift, secondary, consumed};
        ListenerCall(app, win, s->captureSuggestionAction, &capture);
        if (consumed) return true;
    }
    if (InputRouteOverlayAction(s, app, win, action)) {
        return true;
    }
    if (s->mode.kind != LayoutModeKind::CodeEditor && LayoutIsRtl(app) &&
        InputLineIsRtlAt(s, ActiveCursorOffset(s))) {
        action = MirrorVisualInputAction(action);
    }
    Str t = InputValue(s);
    switch (action) {
        case InputAction::None:
            return false;

        // Every move and select below runs over all the cursors
        // (move_all_cursors / select_all_cursors_to); the ones that place the
        // caret outright — the document ends, select all — keep only the
        // active one, the way move_to does.
        case InputAction::MoveLeft:
            PauseBlink(s, app, win);
            MoveAllCursors(s, app, win, [&](const CursorSelection& c, bool) {
                return TargetAt(c.IsEmpty()
                                    ? InputPreviousBoundary(s, c.Cursor())
                                    : c.range.start);
            });
            return true;
        case InputAction::MoveRight:
            PauseBlink(s, app, win);
            MoveAllCursors(s, app, win, [&](const CursorSelection& c, bool) {
                return TargetAt(c.IsEmpty() ? InputNextBoundary(s, c.range.end)
                                            : c.range.end);
            });
            return true;
        case InputAction::MoveUp:
            if (InputIsSingleLine(s)) {
                return false;
            }
            MoveVertical(s, app, win, -1, true,
                         PlatPlainVerticalMoveReachesEdge());
            return true;
        case InputAction::MoveDown:
            if (InputIsSingleLine(s)) {
                return false;
            }
            MoveVertical(s, app, win, 1, true,
                         PlatPlainVerticalMoveReachesEdge());
            return true;
        case InputAction::MovePageUp:
            if (InputIsSingleLine(s)) {
                return false;
            }
            MoveVertical(s, app, win, -InputPageLines(s), false, false);
            return true;
        case InputAction::MovePageDown:
            if (InputIsSingleLine(s)) {
                return false;
            }
            MoveVertical(s, app, win, InputPageLines(s), false, false);
            return true;
        case InputAction::ScrollLineUp:
        case InputAction::ScrollLineDown: {
            if (InputIsSingleLine(s)) {
                return false;
            }
            double lineH = s->lastLineH > 0 ? s->lastLineH : kInputLineH;
            InputScrollByYF64(
                s, app, win,
                action == InputAction::ScrollLineUp ? -lineH : lineH);
            return true;
        }
        case InputAction::MoveHome:
            PauseBlink(s, app, win);
            AllCursorsWith(s, app, win, false,
                           [&] { return TargetAt(InputStartOfLine(s, win)); });
            return true;
        case InputAction::MoveEnd:
            PauseBlink(s, app, win);
            AllCursorsWith(s, app, win, false, [&] {
                return TargetAt(InputEndOfLine(s, win), true);
            });
            return true;
        case InputAction::MoveToStart:
            InputMoveTo(s, app, win, 0);
            return true;
        case InputAction::MoveToEnd:
            InputMoveTo(s, app, win, len(t));
            return true;
        case InputAction::MoveToPreviousWord:
            AllCursorsWith(s, app, win, false, [&] {
                return TargetAt(InputPreviousStartOfWord(s));
            });
            return true;
        case InputAction::MoveToNextWord:
            AllCursorsWith(s, app, win, false,
                           [&] { return TargetAt(InputNextEndOfWord(s)); });
            return true;

        case InputAction::SelectLeft:
            SelectAllCursorsTo(
                s, app, win, [&](const CursorSelection& c, bool) {
                    return TargetAt(InputPreviousBoundary(s, c.Cursor()));
                });
            return true;
        case InputAction::SelectRight:
            SelectAllCursorsTo(
                s, app, win, [&](const CursorSelection& c, bool) {
                    return TargetAt(InputNextBoundary(s, c.Cursor()));
                });
            return true;
        case InputAction::SelectUp:
            SelectVertical(s, app, win, -1);
            return InputIsMultiLine(s);
        case InputAction::SelectDown:
            SelectVertical(s, app, win, 1);
            return InputIsMultiLine(s);
        case InputAction::SelectPageUp:
            if (InputIsSingleLine(s)) {
                return false;
            }
            SelectVertical(s, app, win, -InputPageLines(s));
            return true;
        case InputAction::SelectPageDown:
            if (InputIsSingleLine(s)) {
                return false;
            }
            SelectVertical(s, app, win, InputPageLines(s));
            return true;
        case InputAction::SelectAll:
            InputSelectAll(s, app, win);
            return true;
        case InputAction::SelectToStart:
            SelectAllCursorsTo(s, app, win, [&](const CursorSelection&, bool) {
                return TargetAt(0);
            });
            return true;
        case InputAction::SelectToEnd:
            SelectAllCursorsTo(s, app, win, [&](const CursorSelection&, bool) {
                return TargetAt(len(t));
            });
            return true;
        case InputAction::SelectToStartOfLine:
            AllCursorsWith(s, app, win, true,
                           [&] { return TargetAt(InputStartOfLine(s, win)); });
            return true;
        case InputAction::SelectToEndOfLine:
            AllCursorsWith(s, app, win, true, [&] {
                return TargetAt(InputEndOfLine(s, win), true);
            });
            return true;
        case InputAction::SelectToPreviousWordStart:
            AllCursorsWith(s, app, win, true, [&] {
                return TargetAt(InputPreviousStartOfWord(s));
            });
            return true;
        case InputAction::SelectToNextWordEnd:
            AllCursorsWith(s, app, win, true,
                           [&] { return TargetAt(InputNextEndOfWord(s)); });
            return true;
        case InputAction::AddCursorAbove:
            AddCursorVertical(s, app, win, -1);
            return InputIsMultiLine(s);
        case InputAction::AddCursorBelow:
            AddCursorVertical(s, app, win, 1);
            return InputIsMultiLine(s);

        case InputAction::Backspace: {
            if (len(s->extraCursors) > 0) {
                DeleteSelections(s, app, win, EditIntent::Backspace, false);
                return true;
            }
            Selection paired;
            if (InputAutoCloseDeletion(s, app, &paired)) {
                s->undo.hasPendingIntent = true;
                s->undo.pendingIntent = EditIntent::Atomic;
                InputReplaceTextInRange(s, app, win, &paired, Str{});
                PauseBlink(s, app, win);
                return true;
            }
            EditIntent intent = EditIntent::Atomic;
            if (s->selectedRange.IsEmpty()) {
                InputSelectTo(s, app, win,
                              InputPreviousBoundary(s, InputCursor(s)));
                intent = EditIntent::Backspace;
                if (s->selectedRange.IsEmpty() &&
                    NothingToDelete(s, app, win)) {
                    return true;
                }
            }
            s->undo.hasPendingIntent = true;
            s->undo.pendingIntent = intent;
            // The edit puts an open menu away (replace_text_in_ranges): a
            // deletion is no completion trigger, so nothing asks again.
            InputReplaceTextInRange(s, app, win, nullptr, Str{});
            PauseBlink(s, app, win);
            return true;
        }
        case InputAction::Delete: {
            if (len(s->extraCursors) > 0) {
                DeleteSelections(s, app, win, EditIntent::DeleteForward, true);
                return true;
            }
            EditIntent intent = EditIntent::Atomic;
            if (s->selectedRange.IsEmpty()) {
                InputSelectTo(s, app, win,
                              InputNextBoundary(s, InputCursor(s)));
                intent = EditIntent::DeleteForward;
                if (s->selectedRange.IsEmpty() &&
                    NothingToDelete(s, app, win)) {
                    return true;
                }
            }
            s->undo.hasPendingIntent = true;
            s->undo.pendingIntent = intent;
            InputReplaceTextInRange(s, app, win, nullptr, Str{});
            PauseBlink(s, app, win);
            return true;
        }
        case InputAction::DeleteToBeginningOfLine: {
            if (!s->selectedRange.IsEmpty()) {
                InputReplaceTextInRange(s, app, win, nullptr, Str{});
                PauseBlink(s, app, win);
                return true;
            }
            int offset = InputStartOfLine(s, win);
            if (offset == InputCursor(s) && offset > 0) {
                offset = InputCursorBoundary(s, offset - 1, Bias::Left);
            }
            DeleteRange(s, app, win, offset, InputCursor(s));
            return true;
        }
        case InputAction::DeleteToEndOfLine: {
            if (!s->selectedRange.IsEmpty()) {
                InputReplaceTextInRange(s, app, win, nullptr, Str{});
                PauseBlink(s, app, win);
                return true;
            }
            int cursor = InputCursor(s);
            int end = InputEndOfLine(s, win);
            if (end > cursor && end < len(t) && t.s[end] == '\n' &&
                t.s[end - 1] == '\r') {
                end--;
            }
            if (end == cursor && end < len(t)) {
                bool crlf = end + 1 < len(t) && t.s[end] == '\r' &&
                            t.s[end + 1] == '\n';
                end += crlf ? 2 : 1;
            }
            DeleteRange(s, app, win, cursor, end);
            return true;
        }
        case InputAction::DeleteToPreviousWordStart: {
            if (!s->selectedRange.IsEmpty()) {
                InputReplaceTextInRange(s, app, win, nullptr, Str{});
                PauseBlink(s, app, win);
                return true;
            }
            DeleteRange(s, app, win, InputPreviousStartOfWord(s),
                        InputCursor(s));
            return true;
        }
        case InputAction::DeleteToNextWordEnd: {
            if (!s->selectedRange.IsEmpty()) {
                InputReplaceTextInRange(s, app, win, nullptr, Str{});
                PauseBlink(s, app, win);
                return true;
            }
            int start = InputCursor(s);
            int end = InputNextWordDeleteEndAt(
                s, start, PlatWordDeleteStopsAtWhitespace());
            DeleteRange(s, app, win, start, end);
            return true;
        }

        case InputAction::Enter: {
            if (InputHasInlineCompletion(s)) {
                InputClearInlineCompletion(s);
                Notify(app, win);
            }
            // A multi-line input takes a newline, unless it submits on Enter —
            // then only Shift+Enter does. Secondary Enter always submits.
            bool insertNewline = InputIsMultiLine(s) && !secondary &&
                                 (!s->submitOnEnter || shift);
            bool handled = false;
            if (insertNewline) {
                bool wasSilent = s->silentReplace;
                s->silentReplace = true;
                int oldCursor = InputCursor(s);
                int caretInText = -1;
                if (len(s->extraCursors) > 0 && !s->imeMarking) {
                    InsertNewlineAtEveryCursor(s, app, win);
                } else {
                    Str newline = InputNextLineIndent(
                        s, app, GetTempArena(), ActiveCursor(s), &caretInText);
                    InputReplaceTextInRange(s, app, win, nullptr, newline);
                }
                s->silentReplace = wasSilent;
                if (caretInText >= 0) {
                    s->selectedRange = SelectionAt(oldCursor + caretInText);
                    s->selectionReversed = false;
                    UpdatePreferredColumn(s);
                    // record_selections(cursors, cursors): the split leaves
                    // the caret between the pair, and a redo puts it back
                    // there rather than after the inserted text. Rust's
                    // `before` only fills a gap the edit left, and the edit
                    // here already recorded where the caret stood.
                    int n = 0;
                    CursorSelection* cursors =
                        AllCursors(GetTempArena(), s, &n);
                    UndoRecordSelections(&s->undo, nullptr, 0, cursors, n);
                }
                PauseBlink(s, app, win);
                handled = true;
            } else {
                UndoBreakCoalescing(&s->undo);
            }
            InputEvent ev = {};
            ev.kind = InputEventKind::PressEnter;
            ev.secondary = secondary;
            ev.shift = shift;
            Emit(s, app, win, ev);
            return handled;
        }
        case InputAction::IndentInline:
            // Tab takes the item selected in an open completion menu, as Enter
            // does, then a pending inline completion, then goes to the next tab
            // stop of a snippet; otherwise it indents.
            if (s->completion.open &&
                InputRouteOverlayAction(s, app, win, InputAction::Enter)) {
                return true;
            }
            if (InputAcceptInlineCompletion(s, app, win)) {
                return true;
            }
            if (InputMoveToSnippetStop(s, app, win, true)) {
                return true;
            }
            if (!s->indentWithTab && InputIsMultiLine(s)) {
                if (!InputIsEditable(s)) {
                    return false;
                }
                s->undo.hasPendingIntent = true;
                s->undo.pendingIntent = EditIntent::Atomic;
                bool wasSilent = s->silentReplace;
                s->silentReplace = true;
                InputReplaceTextInRange(s, app, win, nullptr, StrL("\t"));
                s->silentReplace = wasSilent;
                return true;
            }
            return ApplyIndent(s, app, win, IndentDirection::Indent, false);
        case InputAction::Indent:
            return ApplyIndent(s, app, win, IndentDirection::Indent, true);
        case InputAction::OutdentInline:
            if (InputMoveToSnippetStop(s, app, win, false)) {
                return true;
            }
            return ApplyIndent(s, app, win, IndentDirection::Outdent, false);
        case InputAction::Outdent:
            return ApplyIndent(s, app, win, IndentDirection::Outdent, true);

        case InputAction::Escape:
            // "Escape also dismisses a request whose popup has not arrived
            // yet." An open menu took the key before it got here.
            InputHideContextMenu(s);
            if (InputDismissHover(s)) {
                Notify(app, win);
                return true;
            }
            if (InputLeaveSnippets(s)) {
                Notify(app, win);
                return true;
            }
            // Collapse extra cursors back to the active one first.
            if (len(s->extraCursors) > 0) {
                UndoBreakCoalescing(&s->undo);
                InputRemoveExtraCursors(s);
                Notify(app, win);
                return true;
            }
            // "Clear inline completion on escape", and consume the key: the
            // escape said no to the suggestion and nothing else.
            if (InputHasInlineCompletion(s)) {
                InputClearInlineCompletion(s);
                Notify(app, win);
                return true;
            }
            // A suggestion still being debounced is dropped too.
            InputClearInlineCompletion(s);
            // The handles and the edit menu are the topmost surface to
            // dismiss.
            if (win ? InputTouchSelection(s, win, nullptr) : s->touchLive) {
                InputDismissTouchSelection(s, app, win);
                return true;
            }
            // Android's back arrives as Escape and leaves the text alone, so
            // the app's own back handling can run. Other platforms clear a
            // field that still has text. An empty field has nothing to
            // clear, so Escape reaches whatever encloses it.
            if (s->cleanOnEscape && PlatCleanOnEscape() && len(s->text) > 0) {
                InputClean(s, app, win);
                return true;
            }
            return false;

        case InputAction::Copy:
            // The window selection gets the shortcut when the field has only
            // carets. A masked range still claims it without writing text.
            if (!InputHasSelection(s)) return false;
            DoCopy(s, win);
            return true;
        case InputAction::Cut:
            // A masked value stays where it is: a cut would put it on the
            // clipboard just as a copy would.
            if (!InputIsCopyable(s)) {
                return true;
            }
            DoCopy(s, win);
            s->undo.hasPendingIntent = true;
            s->undo.pendingIntent = EditIntent::Atomic;
            InputReplaceTextInRange(s, app, win, nullptr, Str{});
            return true;
        case InputAction::CutOrDelete:
            return InputPerform(
                s, app, win,
                InputHasSelection(s) ? InputAction::Cut : InputAction::Delete,
                shift, secondary);
        case InputAction::ShowContextMenu:
            return InputShowContextMenu(s, app, win);
        case InputAction::Paste: {
            if (!win || !InputIsEditable(s)) {
                return true;
            }
            ClipboardItem item = ClipboardGetItem(GetTempArena(), win);
            if (s->pasteHandler &&
                s->pasteHandler(s->pasteHandlerData, item, app, win)) {
                return true;
            }
            if (!item.IsEmpty()) {
                InputInsertClipboard(s, app, win, item);
                return true;
            }
            // The synchronous read is empty on platforms whose clipboard is
            // asynchronous and permission-gated (the web), so fall back to
            // the real read. It has to start here, still inside the user
            // activation that dispatched Paste, or the browser refuses it.
            // Rust's spawn_in holds the state weakly; here the one pending
            // read names the field, and ~InputState forgets it.
            gPendingPaste.state = s;
            gPendingPaste.target = InputPasteTargetOf(s);
            if (!ClipboardReadAsync(win, &PendingPasteResolved, nullptr)) {
                gPendingPaste.state = nullptr;
            }
            return true;
        }
        case InputAction::ToggleCodeActions:
            // on_action_toggle_code_actions. A field with no provider leaves
            // the chord alone, the way Rust propagates it.
            if (!s->codeActionProvider) {
                return false;
            }
            InputToggleCodeActions(s, app, win);
            return true;
        case InputAction::ShowCompletions:
            // on_action_show_completions. Registered on the editor only, so
            // any other field leaves the action to whoever is outside it.
            if (s->kind != InputKind::Editor) {
                return false;
            }
            InputShowCompletions(s, app, win);
            return true;
        case InputAction::ShowHover:
            if (s->kind != InputKind::Editor) {
                return false;
            }
            InputShowHover(s, app, win);
            return true;
        case InputAction::ShowSignatureHelp:
            if (s->kind != InputKind::Editor) {
                return false;
            }
            InputShowSignatureHelp(s, app, win);
            return true;
        case InputAction::Rename:
            if (s->kind != InputKind::Editor) {
                return false;
            }
            InputRename(s, app, win);
            return true;
        case InputAction::ToggleComments:
            return InputToggleComments(s, app, win);
        case InputAction::MoveLineUp:
        case InputAction::MoveLineDown:
            return InputMoveLines(s, app, win,
                                  action == InputAction::MoveLineDown);
        case InputAction::CopyLineUp:
        case InputAction::CopyLineDown:
            return InputCopyLines(s, app, win,
                                  action == InputAction::CopyLineDown);
        case InputAction::DeleteLine:
            return InputDeleteLine(s, app, win);
        case InputAction::SelectNextOccurrence:
        case InputAction::SelectAllOccurrences:
            if (s->kind != InputKind::Editor) return false;
            if (action == InputAction::SelectNextOccurrence) {
                InputSelectNextOccurrence(s, app, win);
            } else {
                InputSelectAllOccurrences(s, app, win);
            }
            return true;
        case InputAction::SignatureHelpPrevious:
        case InputAction::SignatureHelpNext:
            // InputRouteOverlayAction took it if there was one to switch to.
            return false;
        case InputAction::ActivateToken:
            ActivateSelectedToken(s, app, win);
            return true;
        case InputAction::Search:
        case InputAction::Replace:
            // on_action_search / on_action_replace. An input that is not
            // searchable leaves the shortcut to its ancestors, so a custom
            // search UI can take it — Rust's cx.propagate().
            if (!s->searchable) {
                return false;
            }
            InputOpenSearch(s, app, win, action == InputAction::Replace);
            return true;
        case InputAction::Undo:
        case InputAction::Redo:
            if (!InputIsEditable(s)) return false;
            if (!(action == InputAction::Undo ? DoUndo(s, app, win)
                                              : DoRedo(s, app, win))) {
                // Nothing to replay: let the enclosing view handle the action.
                return false;
            }
            Notify(app, win);
            return true;
    }
    return false;
}

// The keymap state.rs::init installs, folded into one function. GPUI resolves
// a chord against a bound action list; there is one input context here, so a
// switch says the same thing. The `cmd-` bindings are the macOS spelling of
// the `ctrl-` ones below them and land on the same actions.
InputAction InputActionForKey(const InputState* s, int vk, bool shift,
                              bool ctrl, bool alt, bool platform) {
    // The table is `input_keys.cpp` now — state.rs::init, chord for chord —
    // so this is the lookup and nothing else. It used to be a switch over the
    // key code, which had no way to say that ctrl-a and cmd-a are different
    // chords on a Mac and which no application could rebind.
    InputInitKeys();
    KeyChord c = {};
    c.vk = vk;
    c.shift = shift;
    c.ctrl = ctrl;
    c.alt = alt;
    c.platform = platform;
    uint32_t ctx = KeyContextOf(InputContext());
    KeyMatch m = KeymapMatch(c, &ctx, 1);
    InputAction act = InputActionOf(m.action, m.arg);
    (void)s;
    return act;
}

// ─── the find bar ─────────────────────────────────────────────────────────

bool InputIsReplaceable(const InputState* s) {
    return s && s->replaceable && InputIsEditable(s);
}

// sync_search_matcher: recompute the matches if the text changed since the
// last scan.
static void SyncSearchMatcher(InputState* s) {
    SearchMatcherUpdate(&s->search.matcher, InputValue(s));
}

// update_search: keep the matches in step with an edit. A closed search
// skips the scan — it copies and searches the whole document, and nothing
// reads the matches until the search is resumed or navigated, which sync
// first.
void InputUpdateSearch(InputState* s) {
    if (!s || !s->search.active) {
        return;
    }
    SyncSearchMatcher(s);
}

// last_layout.visible_range_offset.start. Rust knows which rows it laid out;
// this tree builds them all, so the first visible one is worked back out of
// how far the field has scrolled. Same answer, one frame stale.
static int FirstVisibleOffset(const InputState* s) {
    Str text = InputValue(s);
    if (s->scrollY <= 0) {
        return 0;
    }
    float lineH = s->lastLineH > 0 ? s->lastLineH : kInputLineH;
    double scroll = EditorYWithoutCompletion(s, s->scrollY, lineH);
    int rows = InputLinesLen(s);
    int row = rows - 1;
    const InputWrapMap* map = WrapMapOf(s, nullptr);
    if (SpacerRowsTotal(s) > 0) {
        InputDisplayMapRef display = InputDisplayMap(s);
        int last = InputDisplayRowCount(display) - 1;
        row = InputDisplayRowBufferLine(
            display, (int)std::min(scroll / lineH, (double)last));
    } else if (len(s->folds.folded) == 0) {
        row = map ? map->tree.LineAtRow(
                        (int)std::min(scroll / lineH, (double)map->totalRows))
                  : (int)std::min(scroll / lineH, (double)(rows - 1));
    } else {
        double at = 0;
        for (int i = 0; i < rows; i++) {
            double h = DisplayLineH(s, i, lineH);
            if (at + h > scroll) {
                row = i;
                break;
            }
            at += h;
        }
    }
    row = FoldMapNearestVisibleLine(&s->folds, row);
    return RopeLineStartOffset(text, row);
}

// change_search, around a change of the query or an option of the search. It
// starts at the current viewport, and the change recomputes the matches over
// the current text: a closed search still has the one it was closed with.
static void ChangeSearchBegin(InputState* s) {
    s->search.anchorOffset = FirstVisibleOffset(s);
    SearchMatcherSetText(&s->search.matcher, InputValue(s));
}

static void ChangeSearchEnd(InputState* s, App* app, Window* win) {
    SearchMatcherCursorByOffset(&s->search.matcher, s->search.anchorOffset);
    Notify(app, win);
}

void InputOpenSearch(InputState* s, App* app, Window* win, bool replaceMode) {
    if (!s || !s->searchable) {
        return;
    }
    s->searchActivationRevision++;
    s->search.open = true;
    s->search.active = true;
    s->search.replaceMode = replaceMode && InputIsReplaceable(s);
    // Whatever is selected becomes the query, which is what makes ctrl-f on
    // a word search for that word. An empty selection leaves the last one.
    Str selected = InputSelectedValue(s);
    StrBuilder escaped;
    Str query = selected;
    if (len(selected) == 0) {
        query = s->search.query;
    } else if (s->search.matcher.regex) {
        // The selection is the text to find, not a pattern. A one-line search
        // field can show its line breaks and tabs only as escapes.
        StrBuilder pattern;
        RegexEscape(&pattern, selected);
        for (int i = 0; i < len(pattern); i++) {
            char c = pattern.els[i];
            if (c == '\n') {
                escaped.Append(StrL("\\n"));
            } else if (c == '\r') {
                escaped.Append(StrL("\\r"));
            } else if (c == '\t') {
                escaped.Append(StrL("\\t"));
            } else {
                escaped.AppendChar(c);
            }
        }
        query = Str(escaped.els, len(escaped));
    }
    InputSetSearchQuery(s, app, win, query, s->search.caseInsensitive);
}

uint64_t InputSearchActivationRevision(const InputState* s) {
    return s ? s->searchActivationRevision : 0;
}

void InputCloseSearch(InputState* s, App* app, Window* win) {
    if (!s) {
        return;
    }
    s->search.open = false;
    s->search.active = false;
    Notify(app, win);
}

void InputSetSearchReplaceMode(InputState* s, App* app, Window* win, bool on) {
    if (!s) {
        return;
    }
    s->search.replaceMode = on && InputIsReplaceable(s);
    Notify(app, win);
}

void InputSetSearchQuery(InputState* s, App* app, Window* win, Str query,
                         bool insensitive) {
    if (!s) {
        return;
    }
    s->search.active = true;
    // A changed query or case mode starts at the viewport. The same query
    // and case again keep the occurrence the reader is already on.
    if (StrEq(query, s->search.query) && insensitive == s->search
                                                            .caseInsensitive) {
        s->search.anchorOffset = -1;
        SyncSearchMatcher(s);
        Notify(app, win);
        return;
    }
    ChangeSearchBegin(s);
    SearchSessionSetQuery(&s->search, query, insensitive);
    ChangeSearchEnd(s, app, win);
}

void InputSetSearchWholeWord(InputState* s, App* app, Window* win,
                             bool wholeWord) {
    if (!s || s->search.matcher.wholeWord == wholeWord) {
        return;
    }
    ChangeSearchBegin(s);
    SearchMatcherSetWholeWord(&s->search.matcher, wholeWord);
    ChangeSearchEnd(s, app, win);
}

void InputSetSearchRegex(InputState* s, App* app, Window* win, bool regex) {
    if (!s || s->search.matcher.regex == regex) {
        return;
    }
    ChangeSearchBegin(s);
    SearchMatcherSetRegex(&s->search.matcher, regex);
    ChangeSearchEnd(s, app, win);
}

bool InputSearchNext(InputState* s, App* app, Window* win, Selection* out) {
    if (!s) {
        return false;
    }
    SyncSearchMatcher(s);
    Selection r = {};
    if (!SearchMatcherNext(&s->search.matcher, &r)) {
        return false;
    }
    // Match order does not describe viewport direction after a manual
    // scroll. Always allow search navigation to reveal the active match, with
    // the surrounding lines a directed move would keep.
    InputScrollToSearchOffset(s, win, r.end);
    Notify(app, win);
    if (out) {
        *out = r;
    }
    return true;
}

bool InputSearchPrev(InputState* s, App* app, Window* win, Selection* out) {
    if (!s) {
        return false;
    }
    SyncSearchMatcher(s);
    Selection r = {};
    if (!SearchMatcherPrev(&s->search.matcher, &r)) {
        return false;
    }
    // Match order does not describe viewport direction after a manual
    // scroll. Always allow search navigation to reveal the active match.
    InputScrollToSearchOffset(s, win, r.start);
    Notify(app, win);
    if (out) {
        *out = r;
    }
    return true;
}

// delimit_group_numbers: `$1` becomes `${1}`, and a number ends at the last
// digit that still names one of `groups`. `$$` stays as it is.
static void DelimitGroupNumbers(StrBuilder* out, Str replacement, int groups) {
    int at = 0;
    while (at < len(replacement)) {
        int dollar = -1;
        for (int i = at; i < len(replacement); i++) {
            if (replacement.s[i] == '$') {
                dollar = i;
                break;
            }
        }
        if (dollar < 0) {
            out->Append(Str(replacement.s + at, len(replacement) - at));
            return;
        }
        out->Append(Str(replacement.s + at, dollar - at));
        out->AppendChar('$');
        at = dollar + 1;
        if (at < len(replacement) && replacement.s[at] == '$') {
            out->AppendChar('$');
            at++;
            continue;
        }
        int digits = 0;
        while (at + digits < len(replacement) &&
               replacement.s[at + digits] >= '0' &&
               replacement.s[at + digits] <= '9') {
            digits++;
        }
        int take = digits;
        for (int n = digits; n >= 1; n--) {
            int value = 0;
            bool ok = true;
            for (int i = 0; i < n; i++) {
                int digit = replacement.s[at + i] - '0';
                if (value > (2147483647 - digit) / 10) {
                    ok = false;
                    break;
                }
                value = value * 10 + digit;
            }
            if (ok && value < groups) {
                take = n;
                break;
            }
        }
        if (take > 0) {
            out->AppendChar('{');
            out->Append(Str(replacement.s + at, take));
            out->AppendChar('}');
        }
        at += take;
    }
}

static bool CapLetter(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
           (c >= 'A' && c <= 'Z') || c == '_';
}

static bool ParseCapNumber(Str s, int* out) {
    if (len(s) == 0) return false;
    int value = 0;
    for (int i = 0; i < len(s); i++) {
        if (s.s[i] < '0' || s.s[i] > '9') return false;
        int digit = s.s[i] - '0';
        if (value > (2147483647 - digit) / 10) return false;
        value = value * 10 + digit;
    }
    *out = value;
    return true;
}

static void AppendCapture(StrBuilder* out, Str text, const int* slots,
                          int groups, int index) {
    if (index < 0 || index >= groups) return;
    int start = slots[2 * index];
    int end = slots[2 * index + 1];
    if (start < 0 || end < start || end > len(text)) return;
    out->Append(Str(text.s + start, end - start));
}

// Captures::expand, after the group numbers have been braced.
static void ExpandCaptures(StrBuilder* out, Regex* re, Str text,
                           const int* slots, Str replacement) {
    int groups = RegexCapturesLen(re);
    int at = 0;
    while (at < len(replacement)) {
        int dollar = -1;
        for (int i = at; i < len(replacement); i++) {
            if (replacement.s[i] == '$') {
                dollar = i;
                break;
            }
        }
        if (dollar < 0) {
            out->Append(Str(replacement.s + at, len(replacement) - at));
            return;
        }
        out->Append(Str(replacement.s + at, dollar - at));
        at = dollar;
        if (at + 1 < len(replacement) && replacement.s[at + 1] == '$') {
            out->AppendChar('$');
            at += 2;
            continue;
        }
        int refStart = at + 1;
        int refEnd = refStart;
        bool braced = false;
        if (refStart < len(replacement) && replacement.s[refStart] == '{') {
            braced = true;
            refStart++;
            refEnd = refStart;
            while (refEnd < len(replacement) && replacement.s[refEnd] != '}') {
                refEnd++;
            }
            if (refEnd >= len(replacement)) {
                out->AppendChar('$');
                at++;
                continue;
            }
        } else {
            while (refEnd < len(replacement) &&
                   CapLetter(replacement.s[refEnd])) {
                refEnd++;
            }
            if (refEnd == refStart) {
                out->AppendChar('$');
                at++;
                continue;
            }
        }
        Str name = Str(replacement.s + refStart, refEnd - refStart);
        int index = -1;
        if (!ParseCapNumber(name, &index)) {
            index = RegexGroupIndex(re, name);
        }
        AppendCapture(out, text, slots, groups, index);
        at = braced ? refEnd + 1 : refEnd;
    }
}

// replacements: the text that replaces one match. A literal search, or a
// replacement with no `$`, inserts the replacement as typed.
static Str SearchReplacement(SearchMatcher* m, Selection range, Str with) {
    bool expand = m->regex && m->pattern && StrContains(with, StrL("$"));
    if (!expand) return StrDup(with);
    int groups = RegexCapturesLen(m->pattern);
    StrBuilder delimited;
    DelimitGroupNumbers(&delimited, with, groups);
    Str templ = delimited.TakeStr();
    int nSlots = 2 * groups;
    auto* slots = (int*)calloc((size_t)nSlots, sizeof(int));
    Str text = Str(m->text.els, len(m->text));
    StrBuilder expanded;
    if (slots &&
        RegexCapturesAt(m->pattern, text, range.start, slots, nSlots)) {
        ExpandCaptures(&expanded, m->pattern, text, slots, templ);
    } else {
        expanded.Append(templ);
    }
    free(slots);
    StrFree(templ);
    return expanded.TakeStr();
}

bool InputSearchReplaceOne(InputState* s, App* app, Window* win, Str with) {
    if (!InputIsReplaceable(s)) {
        return false;
    }
    SyncSearchMatcher(s);
    SearchMatcher* m = &s->search.matcher;
    Selection r = {};
    if (!SearchMatcherCurrent(m, &r)) {
        return false;
    }
    Str insert = SearchReplacement(m, r, with);
    // Where the view goes afterwards is the match *after* this one, so a run
    // of replacements walks down the document rather than standing still.
    Selection next = r;
    SearchMatcherPeek(m, &next);
    bool down = SearchMatcherHasNextWithoutWrap(m);
    SearchMatcherBeginReplacement(m);
    InputScrollToOffset(s, next.end,
                        down ? InputMoveDir::Down : InputMoveDir::None);
    // Rust calls the silent form, which only skips the LSP hook this port
    // does not have.
    Str before = StrDup(InputValue(s));
    InputReplaceTextInRange(s, app, win, &r, insert);
    StrFree(insert);
    // Single-line inputs strip newlines and tabs. Follow the caret unless
    // the field refused the edit and left the text as it was. The
    // replacement can match the query itself, as `Foo` for `foo` does, and
    // is not to be replaced again.
    int resume = StrEq(InputValue(s), before) ? r.end : InputCursor(s);
    StrFree(before);
    SyncSearchMatcher(s);
    SearchMatcherMoveToMatchFrom(m, resume);
    return true;
}

// replace_ranges_in_place: replaces each of the ascending `ranges` with its
// text as one undo step. The texts are inserted as they are.
//
// The text between them is not part of the edit, so the folds there stay
// closed. The cursor stays where it is in the text, after the replacement if it
// was inside of one.
static void ReplaceRangesInPlace(InputState* s, App* app, Window* win,
                                 const Vec<Selection>& ranges,
                                 const Str* inserts) {
    HighlightChange highlightChange(s);
    Arena* a = GetTempArena();
    int n = len(ranges);
    InputRemoveExtraCursors(s);
    CursorSelection before;
    before.range = s->selectedRange;
    before.reversed = s->selectionReversed;
    int cursor = InputCursor(s);
    for (int i = n - 1; i >= 0; i--) {
        if (ranges[i].start < cursor) {
            cursor = std::max(cursor, ranges[i].end) - ranges[i].Len() +
                     len(inserts[i]);
        }
    }

    // The ropes of Rust share what the edits leave alone. Each edit takes
    // copies of the flat text here, so past the limit all of them go in as one
    // edit of the text from the first range to the last, which opens the folds
    // there.
    const Selection* edits = ranges.els;
    int nEdits = n;
    Selection span = {ranges[0].start, ranges[n - 1].end};
    Str spanText;
    if (n > 1 && EditBatchIsTooBig(s, n)) {
        Str text = InputValue(s);
        StrBuilder joined;
        int at = span.start;
        for (int i = 0; i < n; i++) {
            joined.Append(Str(text.s + at, ranges[i].start - at));
            joined.Append(inserts[i]);
            at = ranges[i].end;
        }
        spanText = joined.TakeStr();
        edits = &span;
        nEdits = 1;
    }
    auto* texts = (Str*)Alloc(a, nEdits * (int)sizeof(Str));
    for (int i = 0; i < nEdits; i++) {
        texts[i] = spanText.s ? spanText : inserts[i];
    }

    // The matches are looked up once, for the text after all the edits, and a
    // listener of the change finds the cursor in its place.
    bool searches = s->search.active;
    s->search.active = false;
    s->holdEditBatch = true;
    EditBatchClear(s);
    UndoBeginTransactionWith(&s->undo, EditIntent::Atomic);
    s->undo.hasPendingIntent = true;
    s->undo.pendingIntent = EditIntent::Atomic;
    InputReplaceTextInRanges(s, app, win, edits, texts, nEdits);
    StrFree(spanText);

    InputRemoveExtraCursors(s);
    s->selectedRange = SelectionAt(cursor);
    s->selectionReversed = false;
    UpdatePreferredColumn(s);
    CursorSelection after;
    after.range = s->selectedRange;
    after.preferredColumn = s->preferredColumn;
    UndoRecordSelections(&s->undo, &before, 1, &after, 1);
    UndoCommitTransaction(&s->undo);
    s->holdEditBatch = false;
    s->search.active = searches;
    InputUpdateSearch(s);
    if (InputLastEditCount(s) > 0) {
        EmitEditsAndChange(s, app, win);
    }
    Notify(app, win);
}

int InputSearchReplaceAll(InputState* s, App* app, Window* win, Str with) {
    if (!InputIsReplaceable(s)) {
        return 0;
    }
    SyncSearchMatcher(s);
    SearchMatcher* m = &s->search.matcher;
    int count = SearchMatcherLen(m);
    if (count == 0) {
        return 0;
    }
    // Only the replacement is normalized, once: the text of a group is
    // already in the input.
    Str templ = NormalizeInput(GetTempArena(), s, with);
    auto* inserts = (Str*)calloc((size_t)count, sizeof(Str));
    if (!inserts) return 0;
    for (int i = 0; i < count; i++) {
        inserts[i] = SearchReplacement(m, m->ranges[i], templ);
    }
    if (InputIsMultiLine(s)) {
        Vec<Selection> ranges;
        VecAppendN(ranges, m->ranges.els, count);
        SearchMatcherBeginReplacement(m);
        ReplaceRangesInPlace(s, app, win, ranges, inserts);
        for (int i = 0; i < count; i++) StrFree(inserts[i]);
        free(inserts);
        InputScrollToOffset(s, 0, InputMoveDir::Down);
        return count;
    }
    // A single-line field checks the whole result against its mask or pattern.
    Str text = InputValue(s);
    StrBuilder sb;
    int at = 0;
    for (int i = 0; i < count; i++) {
        Selection r = m->ranges[i];
        sb.Append(Str(text.s + at, r.start - at));
        sb.Append(inserts[i]);
        at = r.end;
    }
    sb.Append(Str(text.s + at, len(text) - at));
    Str whole = sb.TakeStr();
    for (int i = 0; i < count; i++) StrFree(inserts[i]);
    free(inserts);
    SearchMatcherBeginReplacement(m);
    Selection all = {0, len(text)};
    InputReplaceTextInRange(s, app, win, &all, whole);
    StrFree(whole);
    InputScrollToOffset(s, 0, InputMoveDir::Down);
    return count;
}

// ─── focus ────────────────────────────────────────────────────────────────

void InputState::SetSelectionFocus(FocusHandle popup) {
    selectionFocus = popup;
}

bool InputState::HasSelectionFocus(const Window* win) const {
    if (focused && focusWin == win) {
        return true;
    }
    return selectionFocus.IsValid() && win &&
           FocusHandleContainsFocused(win, selectionFocus);
}

void InputFocus(InputState* s, App* app, Window* win) {
    if (!s || !win) {
        return;
    }
    if (win->input && win->input != s) {
        InputBlur(win->input, app, win);
    }
    if (!s->focus.IsValid()) {
        s->focus = FocusHandleNew(app);
    }
    // The field is the window's before the focus moves, so the move finds
    // it already there (WindowSetFocusId hands the field over otherwise).
    s->focused = true;
    s->focusWin = win;
    s->selectionFocus = {};
    win->input = s;
    win->prevInput = s;
    FocusHandleFocus(win, s->focus);
    BlinkStart(app, win, &s->blink);
    Emit(s, app, win, InputEvent{InputEventKind::Focus});
    Notify(app, win);
}

void InputCancelMouseGesture(InputState* s) {
    if (!s) return;
    if (s->selecting && s->selectedRange.IsEmpty()) {
        s->selectionReversed = false;
    }
    s->selecting = false;
    s->hasSelectedWordRange = false;
    s->columnSelectStart = {};
    s->autoScroll.Stop();
}

void InputBlur(InputState* s, App* app, Window* win) {
    if (!s) {
        return;
    }
    InputCancelMouseGesture(s);
    // on_blur clears the reveal cache before any early return, so a field
    // that loses focus, including while it is not mounted, asks again the
    // next time it gains it. A field that is merely not drawn does not blur:
    // the window's focus stays, and so does this cache (upstream 02f0ec75).
    s->hasRevealedViewport = false;
    // A composition still marked when focus leaves ends here: the platform
    // does not always follow a focus change with an unmark, and the
    // transaction the first candidate opened would otherwise stay open and
    // take every later edit into it. What is marked stays as typed, which
    // is what an unmark does.
    InputUnmarkText(s, app, win);
    // Blurring ends the typing session, so a later undo stops here rather than
    // swallowing everything typed before the field lost focus.
    UndoBreakCoalescing(&s->undo);
    // on_blur's overlays: the hover popover and the hovered definition, the
    // diagnostic popover and any inline suggestion go with the focus. Rust
    // skips all of on_blur while a context menu is open (the menu took the
    // focus); the focus bookkeeping below has to happen here regardless, so
    // only the overlays wait for the menu.
    InputDismissHover(s);
    InputFollowSnippets(s);
    ScheduleSignatureHelpRefresh(s);
    InputDismissRename(s);
    if (!InputIsContextMenuOpen(s)) {
        InputClearHoverDefinition(s);
        s->hoverDiagnostic = -1;
        InputClearInlineCompletion(s);
        InputDismissTouchSelection(s, app, win);
    }
    // NumberInput tolerates an out-of-range value while it is being typed —
    // otherwise entering "12" with a minimum of 6 would rewrite the first
    // keystroke to 6. A completed value is clamped only when editing ends.
    if (s->numberHasMin || s->numberHasMax) {
        double value = 0;
        if (NumberParseValue(InputValue(s), &value)) {
            double clamped = value;
            if (s->numberHasMin && clamped < s->numberMin) {
                clamped = s->numberMin;
            }
            if (s->numberHasMax && clamped > s->numberMax) {
                clamped = s->numberMax;
            }
            if (clamped != value) {
                InputSetValue(s, fmt("%g", clamped));
            }
        }
    }
    s->focused = false;
    // The window the field is focused in lets go of it here too, whether or
    // not it is the one the caller named: a blur against another window --
    // the caller's, when the field was focused elsewhere -- would otherwise
    // null focusWin and leave that window pointing at the field, which the
    // field's destructor could then no longer find to clear.
    Window* owner = s->focusWin;
    s->focusWin = nullptr;
    if (owner && owner != win) {
        BlinkStop(app, owner, &s->blink);
        if (owner->input == s) {
            owner->input = nullptr;
            owner->prevInput = nullptr;
        }
        if (FocusHandleIsFocused(owner, s->focus)) {
            WindowSetFocusId(owner, 0);
        }
        Notify(app, owner);
    }
    if (win) {
        BlinkStop(app, win, &s->blink);
        if (win->input == s) {
            win->input = nullptr;
            win->prevInput = nullptr;
        }
        if (FocusHandleIsFocused(win, s->focus)) {
            WindowSetFocusId(win, 0);
        }
    }
    Emit(s, app, win, InputEvent{InputEventKind::Blur});
    Notify(app, win);
}

// index_for_mouse_position. The element recorded the run it painted, so the
// press is measured against that rather than against the whole field. Rust
// asks the display map which visible row the y landed on and then the shaped
// row for the x; the logical line is found by walking the lines' heights in
// visual rows, the visual row inside it by the y left over, and the x is
// measured against that row's own run, past its wrap indent.
int InputIndexForPosition(const InputState* s, PaintCtx* ctx, float x, float y,
                          bool* lineEndAffinity, int* columnsPastLineEnd) {
    if (lineEndAffinity) {
        *lineEndAffinity = false;
    }
    if (columnsPastLineEnd) {
        *columnsPastLineEnd = 0;
    }
    Str t = InputValue(s);
    if (len(t) == 0 || !ctx) {
        return 0;
    }
    const Bounds& b = s->lastBounds;
    if (b.w <= 0 && b.h <= 0 && s->inputBounds.w <= 0 &&
        s->inputBounds.h <= 0 && s->contentBox.h <= 0) {
        return 0;
    }
    float font = s->lastFont > 0 ? s->lastFont : 14.f;
    if (InputIsSingleLine(s)) {
        // A line with chips in it: a press on a chip lands before it on its
        // left half and after it on its right, as in a wrapped row.
        if (s->chipLine || LastShapedInputRow(s, ctx, 0, len(t))) {
            WrapRowSpan r;
            r.hi = len(t);
            return WrapRowIndexAt(ctx, s, t, r, x - b.x);
        }
        if (x <= b.x) {
            return 0;
        }
        if (s->maskDrawn) {
            return UnmaskedOffset(
                t, TextIndexAt(ctx, InputMaskedText(GetTempArena(), t), font, 0,
                               false, x - b.x, 0, s->lastFontWord));
        }
        bool tab = false;
        for (int i = 0; i < len(t); i++) {
            if (t.s[i] == '\t') {
                tab = true;
                break;
            }
        }
        if (tab) {
            return TabSourceAtX(ctx, s, t, x - b.x);
        }
        return TextIndexAt(ctx, TextNoLineBreaks(GetTempArena(), t), font, 0,
                           false, x - b.x, 0, s->lastFontWord);
    }
    float lineH = s->lastLineH > 0 ? s->lastLineH : b.h;
    int rows = InputLinesLen(s);
    // lastBounds is the first row's text, which is only painted while that
    // row is on screen, and contentBox.y is the column's last *painted*
    // origin, which embeds that frame's scrollY — a click after scrolling
    // from line 700 to 900 would still map as if the top were 700, and
    // scroll_to would jump the view back. The clip box does not move; adding
    // the live scrollY is the document.
    double originY = b.y;
    if (s->inputBounds.h > 0) {
        originY = s->inputBounds.y - s->scrollY;
    }
    double docY = y - originY;
    const InlineCompletion& preview = s->inlineCompletion;
    double blankTop = (double)preview.layoutBoundary * lineH;
    if (preview.layoutRows > 0 && docY >= blankTop &&
        docY < blankTop + (double)preview.layoutRows * lineH) {
        // The ghost lines hit the last visual row of the line above them.
        docY = blankTop - lineH * 0.5;
    } else {
        docY = EditorYWithoutCompletion(s, docY, lineH);
    }
    int row = FoldMapNearestVisibleLine(&s->folds, rows - 1);
    // How far down its own line the press landed, which is which of a
    // wrapped line's visual rows it wanted.
    double relY = 0;
    const InputWrapMap* map = WrapMapOf(s, ctx);
    if (SpacerRowsTotal(s) > 0 && lineH > 0) {
        InputDisplayMapRef display = InputDisplayMap(s);
        int last = InputDisplayRowCount(display) - 1;
        int displayRow =
            (int)std::min(std::max(0., docY) / lineH, (double)last);
        const auto* spacer = SpacerRunAtRow(s, displayRow);
        row = spacer ? spacer->spacer.line
                     : InputDisplayRowBufferLine(display, displayRow);
        Selection range = {};
        InputBufferLineDisplayRows(display, row, &range);
        relY = std::max(0., docY - (double)range.start * lineH);
    } else if (len(s->folds.folded) == 0 && lineH > 0) {
        double displayRow = std::max(0., docY) / lineH;
        row = map ? map->tree.LineAtRow(
                        (int)std::min(displayRow, (double)map->totalRows))
                  : (int)std::min(displayRow, (double)(rows - 1));
        int above = map ? map->tree.RowsAbove(row) : row;
        relY = std::max(0., docY - (double)above * lineH);
    } else {
        double at = 0;
        for (int i = 0; i < rows; i++) {
            double h = DisplayLineH(s, i, lineH);
            if (h <= 0) {
                continue;
            }
            if (docY < at + h) {
                row = i;
                relY = docY - at;
                if (relY < 0) {
                    relY = 0;
                }
                break;
            }
            at += h;
            if (i == rows - 1) {
                relY = h - 1;
            }
        }
    }
    Str line = InputSliceLine(s, row);
    int start = InputLineStartOffset(s, row);
    const int* starts = nullptr;
    float indent = 0;
    int nRows = InputWrapRows(s, row, &starts, &indent);
    int k = lineH > 0 ? (int)std::min(relY / lineH, (double)(nRows - 1)) : 0;
    WrapRowSpan r = WrapRowSpanOf(starts, nRows, indent, len(line), k, start);
    if (const RangeDecorationRow* run =
            LastShapedInputRow(s, ctx, start + r.lo, r.hi - r.lo)) {
        int offset = ShapedInputRowHit(ctx, *run, x, lineH * 0.5f);
        if (offset >= 0) {
            if (lineEndAffinity && offset == run->len && !run->last)
                *lineEndAffinity = true;
            if (columnsPastLineEnd && offset == run->len && run->last) {
                float endX = ShapedInputRowCaretPoint(ctx, *run,
                                                      run->start + offset, true)
                                 .x;
                const El* fontRun =
                    run->pieceCount > 0 ? run->pieces[0].el : run->text;
                float spaceW = run->cells ? run->cells->advance
                                          : ElTextSpaceWidth(ctx, fontRun);
                if (x > endX && spaceW > 0)
                    *columnsPastLineEnd = (int)((x - endX) / spaceW + 0.5f);
            }
            return run->start + offset;
        }
    }
    float localX = x - b.x;
    if (s->kind == InputKind::Textarea || s->align != 0) {
        AlignWrapRow(ctx, s, line, starts, nRows, &r);
        localX = x - InputTextColumnX(s);
    }
    int local = WrapRowIndexAt(ctx, s, line, r, localX);
    // The end of a row that is not the line's last is where the next row
    // starts; a press past it wants the caret at the end of this one.
    if (lineEndAffinity && local == r.hi && k + 1 < nRows) {
        *lineEndAffinity = true;
    }
    if (columnsPastLineEnd && local == len(line) && k == nRows - 1) {
        float endX = WrapRowX(ctx, s, line, r, local);
        float spaceX = 0, spaceY = 0, spaceH = 0;
        if (localX > endX &&
            TextPointAt(ctx, StrL(" "), font, 0, false, 1, &spaceX, &spaceY,
                        &spaceH, s->lastFontWord, 0, true) &&
            spaceX > 0) {
            float columns = (localX - endX) / spaceX;
            *columnsPastLineEnd = (int)(columns + 0.5f);
        }
    }
    return start + local;
}

bool InputHitTest(const InputState* s, Window* win, Point position,
                  InputHit* out) {
    if (!s || !win || !out || s->lastLineH <= 0 ||
        !s->inputBounds.Contains(position)) {
        return false;
    }
    const InputPaintedRows* painted = LastPaintedRows(s, win);
    if (painted && painted->docVersion != s->docVersion) return false;
    if (!painted && !InputIsSingleLine(s) &&
        (len(InputValue(s)) > 0 || s->contentBox.h <= 0)) {
        return false;
    }
    const EditorUnderlay* underlay = painted ? painted->underlay : nullptr;
    double scroll = underlay ? underlay->paintedScrollY : s->scrollY;
    float lineH = s->lastLineH;
    double y = position.y - s->inputBounds.y + scroll;
    const InlineCompletion& preview = s->inlineCompletion;
    double ghostTop = (double)preview.layoutBoundary * lineH;
    bool ghost = preview.layoutRows > 0 && y >= ghostTop &&
                 y < ghostTop + (double)preview.layoutRows * lineH;
    InputHit hit;
    if (!ghost && SpacerRowsTotal(s) > 0 && y >= 0) {
        double display = EditorYWithoutCompletion(s, y, lineH) / lineH;
        if (display < InputDisplayRowCount(InputDisplayMap(s))) {
            if (const auto* run = SpacerRunAtRow(s, (int)display)) {
                hit.row = run->spacer.line;
                hit.spacer = true;
            }
        }
    }
    if (underlay && underlay->gutterHit.w > 0 &&
        underlay->gutterHit.Contains(position)) {
        hit.area = InputHitArea::Gutter;
        float x = position.x - underlay->gutterOriginX;
        for (int i = 0; i < kGutterColumnCount; i++) {
            float left = underlay->laneX[i];
            if (x >= left && x < left + underlay->laneWidths[i]) {
                hit.column = (GutterColumn)i;
                hit.hasColumn = true;
                break;
            }
        }
        if (!ghost && !hit.spacer) {
            for (int i = 0; i < painted->geometry.nRows; i++) {
                const RangeDecorationRow& row = painted->geometry.rows[i];
                if (row.text && position.y >= row.text->y &&
                    position.y < row.text->y + lineH) {
                    hit.row = InputOffsetToPoint(s, row.lineStart).row;
                    break;
                }
            }
        }
    } else {
        float adjustedY = position.y + (float)(scroll - s->scrollY);
        hit.offset =
            InputIndexForPosition(s, &win->paint, position.x, adjustedY);
        hit.row = InputOffsetToPoint(s, hit.offset).row;
    }
    *out = hit;
    return true;
}

/* Port of crates/base/src/input/editor/search.rs — the matcher behind the
   find bar. Rust builds an aho-corasick automaton over one literal pattern,
   which is a substring scan; the fold that comes with
   `ascii_case_insensitive(true)` is ASCII only, so this is too. A query that
   is not ASCII folds every letter, as the regex Rust builds for it does. */

static char FoldAscii(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

// The first occurrence of `needle` in `hay` at or after `from`, or -1.
static int FindFrom(Str hay, Str needle, int from, bool fold) {
    if (len(needle) <= 0 || len(needle) > len(hay)) {
        return -1;
    }
    for (int i = from; i + len(needle) <= len(hay); i++) {
        int k = 0;
        for (; k < len(needle); k++) {
            char a = hay.s[i + k], b = needle.s[k];
            if (fold) {
                a = FoldAscii(a);
                b = FoldAscii(b);
            }
            if (a != b) {
                break;
            }
        }
        if (k == len(needle)) {
            return i;
        }
    }
    return -1;
}

// Two characters that differ only in case fold to the same one. Rust builds a
// case-insensitive regex, which folds by Unicode's simple case folding. The
// lowercase of a character's uppercase is that for all but these: a dotless
// or dotted i is only itself, and two pairs of ligatures and accented letters
// have no single uppercase.
static uint32_t SearchFoldChar(uint32_t c) {
    switch (c) {
        case 0x0130:
        case 0x0131:
            return c;
        case 0xFB05:
            return 0xFB06;
        case 0x1FD3:
            return 0x0390;
        case 0x1FE3:
            return 0x03B0;
        default:
            break;
    }
    uint32_t upper[3];
    return CharLowerSimple(CharUpper(c, upper) == 1 ? upper[0] : c);
}

// The first match of `needle` in `hay` at or after `from` with the case of
// every letter ignored, or -1. A letter's cases can differ in byte length, so
// the match's end is not `needle`'s length away.
static int FindFolded(Str hay, Str needle, int from, int* end) {
    uint32_t c = 0;
    int firstLen = Utf8At(needle, 0, &c);
    uint32_t first = SearchFoldChar(c);
    for (int i = from; i < len(hay);) {
        int n = Utf8At(hay, i, &c);
        if (n <= 0) n = 1;
        if (SearchFoldChar(c) == first) {
            int h = i + n;
            int k = firstLen;
            while (k < len(needle) && h < len(hay)) {
                uint32_t a = 0, b = 0;
                int na = Utf8At(hay, h, &a);
                int nb = Utf8At(needle, k, &b);
                if (na <= 0 || nb <= 0 ||
                    SearchFoldChar(a) != SearchFoldChar(b)) {
                    break;
                }
                h += na;
                k += nb;
            }
            if (k >= len(needle)) {
                *end = h;
                return i;
            }
        }
        i += n;
    }
    return -1;
}

static bool IsAsciiText(Str s) {
    for (int i = 0; i < len(s); i++) {
        if ((uint8_t)s.s[i] >= 0x80) return false;
    }
    return true;
}

static Str MatcherText(const SearchMatcher* m) {
    return Str(m->text.els, len(m->text));
}

// A neighbour is a word character when it is a letter, digit or '_'.
// The identifier table also treats a nonspacing mark as one.
static bool SearchNeighbourIsWord(Str text, int at, bool before) {
    if (before) {
        if (at <= 0) {
            return false;
        }
        uint32_t c = 0;
        Utf8At(text, Utf8Prev(text, at), &c);
        return TextIsIdentifierWord(c);
    }
    if (at >= len(text)) {
        return false;
    }
    uint32_t c = 0;
    if (Utf8At(text, at, &c) <= 0) {
        return false;
    }
    return TextIsIdentifierWord(c);
}

static bool SearchHasWholeWordBoundaries(Str text, int start, int end) {
    return !SearchNeighbourIsWord(text, start, true) &&
           !SearchNeighbourIsWord(text, end, false);
}

bool InputHasWholeWordBoundaries(Str text, Selection range) {
    return SearchHasWholeWordBoundaries(text, range.start, range.end);
}

// compile_pattern: null when the query is not a valid one.
//
// The whole-word bounds are part of the pattern rather than a filter over its
// matches, so cat|catalog finds the whole word catalog.
static Regex* CompileSearchPattern(Str query, bool caseInsensitive,
                                   bool wholeWord) {
    RegexOptions options;
    options.caseInsensitive = caseInsensitive;
    options.multiLine = true;
    options.crlf = true;
    // The query has to be valid on its own: a)(b is not, but the group
    // around it below would make it so.
    Regex* pattern = RegexNew(query, options);
    if (!pattern || !wholeWord) return pattern;
    RegexFree(pattern);
    // A (?x) query can end in a comment, which takes the rest of the pattern
    // with it unless a line break ends it.
    const char* ends[] = {"", "\n"};
    for (const char* end : ends) {
        StrBuilder sb;
        sb.Append(StrL("\\b{start-half}(?:"));
        sb.Append(query);
        sb.Append(Str(end));
        sb.Append(StrL(")\\b{end-half}"));
        pattern = RegexNew(Str(sb.els, len(sb)), options);
        if (pattern) return pattern;
    }
    return nullptr;
}

// compile_query. A literal query needs nothing compiled here.
static void MatcherCompileQuery(SearchMatcher* m) {
    RegexFree(m->pattern);
    m->pattern = nullptr;
    if (m->regex && len(m->query) > 0) {
        m->pattern =
            CompileSearchPattern(m->query, m->caseInsensitive, m->wholeWord);
    }
}

// find_iter, without the matches of no characters: those have nothing to
// highlight or replace. They still say where the next search starts.
static void MatcherFindPattern(SearchMatcher* m) {
    if (!m->pattern) return;
    Str hay = MatcherText(m);
    int at = 0;
    int lastEnd = -1;
    Selection found = {};
    while (at <= len(hay) && RegexFindAt(m->pattern, hay, at, &found)) {
        if (found.start == found.end && found.end == lastEnd) {
            // The empty match right after another one is not a match.
            uint32_t c = 0;
            at = found.end + std::max(1, Utf8At(hay, found.end, &c));
            lastEnd = -1;
            continue;
        }
        at = lastEnd = found.end;
        if (found.start < found.end) VecAppend(m->ranges, found);
    }
}

// update_matches. `stream_find_iter` answers leftmost non-overlapping
// matches, which is what stepping past the end of each one comes to.
// Whole words use the overlapping scan first, so a rejected candidate
// cannot hide a later match that shares its bytes.
static void MatcherUpdateMatches(SearchMatcher* m) {
    VecClear(m->ranges);
    m->ranges.len = 0;
    if (m->regex) {
        MatcherFindPattern(m);
    } else if (len(m->query) > 0) {
        Str hay = MatcherText(m);
        // The ASCII fold leaves a query's other letters to their own case.
        bool folded = m->caseInsensitive && !IsAsciiText(m->query);
        int at = 0;
        int previousEnd = 0;
        for (;;) {
            int hi = 0;
            int lo = folded ? FindFolded(hay, m->query, at, &hi)
                            : FindFrom(hay, m->query, at, m->caseInsensitive);
            if (lo < 0) {
                break;
            }
            if (!folded) hi = lo + len(m->query);
            if (m->wholeWord) {
                at = lo + 1;
                if (lo < previousEnd ||
                    !SearchHasWholeWordBoundaries(hay, lo, hi)) {
                    continue;
                }
                previousEnd = hi;
            } else {
                at = hi;
            }
            VecAppend(m->ranges, Selection{lo, hi});
        }
    }
    if (!m->replacing || len(m->ranges) == 0) {
        m->current = 0;
    } else if (m->current > len(m->ranges) - 1) {
        m->current = len(m->ranges) - 1;
    }
    m->replacing = false;
}

void SearchMatcherReset(SearchMatcher* m) {
    m->ranges.len = 0;
    m->text.len = 0;
    StrFree(m->query);
    m->query = {};
    m->current = 0;
    m->replacing = false;
    m->wholeWord = false;
    m->regex = false;
    MatcherCompileQuery(m);
}

void SearchMatcherSetText(SearchMatcher* m, Str text) {
    m->text.len = 0;
    if (len(text) > 0) {
        char* dst = VecAppendBlanks(m->text, len(text));
        if (dst) {
            memcpy(dst, text.s, (size_t)len(text));
        }
    }
    m->replacing = false;
}

void SearchMatcherUpdate(SearchMatcher* m, Str text) {
    // The unchanged text is Rust's early return, and it clears `replacing`
    // on the way out — a replacement that did not move a byte still ends.
    if (StrEq(Str(m->text.els, len(m->text)), text)) {
        m->replacing = false;
        return;
    }
    bool replacing = m->replacing;
    SearchMatcherSetText(m, text);
    m->replacing = replacing;
    MatcherUpdateMatches(m);
}

void SearchMatcherUpdateQuery(SearchMatcher* m, Str query, bool insensitive) {
    StrFree(m->query);
    m->query = len(query) > 0 ? StrDup(query) : Str{};
    m->caseInsensitive = insensitive;
    MatcherCompileQuery(m);
    MatcherUpdateMatches(m);
}

void SearchMatcherSetWholeWord(SearchMatcher* m, bool wholeWord) {
    if (!m || m->wholeWord == wholeWord) {
        return;
    }
    m->wholeWord = wholeWord;
    MatcherCompileQuery(m);
    MatcherUpdateMatches(m);
}

void SearchMatcherSetRegex(SearchMatcher* m, bool regex) {
    if (!m || m->regex == regex) {
        return;
    }
    m->regex = regex;
    MatcherCompileQuery(m);
    MatcherUpdateMatches(m);
}

Str SearchMatcherLabel(Arena* a, const SearchMatcher* m) {
    int ix = SearchMatcherCurrentIndex(m);
    if (ix < 0) {
        return StrDup(a, StrL("0/0"));
    }
    return StrDup(a, fmt("%d/%d", ix + 1, len(m->ranges)));
}

void SearchMatcherSetIndex(SearchMatcher* m, int ix) {
    int most = len(m->ranges) > 0 ? len(m->ranges) - 1 : 0;
    if (ix > most) {
        ix = most;
    }
    m->current = ix < 0 ? 0 : ix;
}

void SearchMatcherMoveToMatchFrom(SearchMatcher* m, int offset) {
    m->current = 0;
    for (int i = 0; i < len(m->ranges); i++) {
        if (m->ranges[i].start >= offset) {
            m->current = i;
            return;
        }
    }
}

void SearchMatcherBeginReplacement(SearchMatcher* m) {
    m->replacing = true;
}

bool SearchMatcherHasNextWithoutWrap(const SearchMatcher* m) {
    return m->current < (len(m->ranges) > 0 ? len(m->ranges) - 1 : 0);
}

// next_index: the one after, or back to the top.
static int MatcherNextIndex(const SearchMatcher* m) {
    if (len(m->ranges) == 0) {
        return -1;
    }
    return SearchMatcherHasNextWithoutWrap(m) ? m->current + 1 : 0;
}

bool SearchMatcherPeek(const SearchMatcher* m, Selection* out) {
    int ix = MatcherNextIndex(m);
    if (ix < 0) {
        return false;
    }
    *out = m->ranges[ix];
    return true;
}

bool SearchMatcherCurrent(const SearchMatcher* m, Selection* out) {
    if (m->current < 0 || m->current >= len(m->ranges)) {
        return false;
    }
    *out = m->ranges[m->current];
    return true;
}

void SearchMatcherCursorByOffset(SearchMatcher* m, int offset) {
    for (int i = 0; i < len(m->ranges); i++) {
        m->current = i;
        // A match that takes a line break with it can end right at the
        // offset, and is before it then.
        if (m->ranges[i].end > offset) {
            return;
        }
    }
}

bool SearchMatcherNext(SearchMatcher* m, Selection* out) {
    int ix = MatcherNextIndex(m);
    if (ix < 0) {
        return false;
    }
    m->current = ix;
    *out = m->ranges[ix];
    return true;
}

bool SearchMatcherPrev(SearchMatcher* m, Selection* out) {
    if (len(m->ranges) == 0) {
        return false;
    }
    if (m->current == 0) {
        m->current = len(m->ranges);
    }
    m->current--;
    *out = m->ranges[m->current];
    return true;
}

void SearchSessionSetQuery(SearchSession* s, Str query, bool insensitive) {
    // update_query: the same query with the same case rule is the query the
    // matcher already has, and rebuilding it would throw away the occurrence
    // the reader is on. Reopening Find and the styled panel echoing its
    // retained query both come through here.
    if (StrEq(s->query, query) && s->caseInsensitive == insensitive) {
        return;
    }
    StrFree(s->query);
    s->query = len(query) > 0 ? StrDup(query) : Str{};
    s->caseInsensitive = insensitive;
    SearchMatcherUpdateQuery(&s->matcher, s->query, insensitive);
}

void SearchSessionSetReplacement(SearchSession* s, Str replacement) {
    StrFree(s->replacement);
    s->replacement = len(replacement) > 0 ? StrDup(replacement) : Str{};
}

/* Port of crates/base/src/input/base/mask_pattern.rs.

   Rust parses the pattern once into a `Vec<MaskToken>` and keeps it beside the
   pattern string. A token is a pure function of its character, so here the
   pattern string is the whole state and MaskTokenAt reads it — the patterns
   are a dozen characters long and every walk over them is already a walk over
   the text beside it.

   Rust indexes both the pattern and the text by *character*, not by byte, so
   everything below steps codepoints. */

static bool IsAsciiDigit(uint32_t c) {
    return c >= '0' && c <= '9';
}
static bool IsAsciiAlpha(uint32_t c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}
static bool IsAsciiAlnum(uint32_t c) {
    return IsAsciiDigit(c) || IsAsciiAlpha(c);
}
static bool IsSign(uint32_t c) {
    return c == '+' || c == '-';
}

// MaskToken::is_match. A separator matches only itself.
static bool TokenIsMatch(MaskToken tok, uint32_t sep, uint32_t ch) {
    switch (tok) {
        case MaskToken::Digit:
            return IsAsciiDigit(ch);
        case MaskToken::Letter:
            return IsAsciiAlpha(ch);
        case MaskToken::LetterOrDigit:
            return IsAsciiAlnum(ch);
        case MaskToken::Any:
            return true;
        case MaskToken::Sep:
            return sep == ch;
    }
    return false;
}

// MaskToken::mask_char.
static uint32_t TokenMaskChar(MaskToken tok, uint32_t sep, uint32_t ch) {
    return tok == MaskToken::Sep ? sep : ch;
}

// MaskToken::unmask_char. A separator contributes nothing — Rust's `None`.
static bool TokenUnmaskChar(MaskToken tok) {
    return tok != MaskToken::Sep;
}

static MaskToken TokenOf(uint32_t ch, uint32_t* sep) {
    *sep = 0;
    switch (ch) {
        case '9':
            return MaskToken::Digit;
        case 'A':
            return MaskToken::Letter;
        case '#':
            return MaskToken::LetterOrDigit;
        case '*':
            return MaskToken::Any;
        default:
            *sep = ch;
            return MaskToken::Sep;
    }
}

MaskPattern MaskPatternNew(Str pattern) {
    MaskPattern p = {};
    p.kind = MaskKind::Pattern;
    p.pattern = StrDup(pattern);
    return p;
}

MaskPattern MaskPatternNumber(uint32_t separator) {
    MaskPattern p = {};
    p.kind = MaskKind::Number;
    p.separator = separator;
    p.fraction = -1;
    return p;
}

void MaskPatternFree(MaskPattern* p) {
    if (!p) {
        return;
    }
    StrFree(p->pattern);
    p->pattern = {};
    p->kind = MaskKind::None;
}

bool MaskTokenAt(const MaskPattern& p, int pos, MaskToken* out, uint32_t* sep) {
    *out = MaskToken::Any;
    *sep = 0;
    if (p.kind != MaskKind::Pattern || pos < 0) {
        return false;
    }
    int i = RopeCharIndexToOffset(p.pattern, pos);
    uint32_t ch = 0;
    if (RopeCharAt(p.pattern, i, &ch) == 0) {
        return false;
    }
    *out = TokenOf(ch, sep);
    return true;
}

bool MaskIsNone(const MaskPattern& p) {
    switch (p.kind) {
        case MaskKind::Pattern:
            return len(p.pattern) == 0;
        case MaskKind::Number:
            return false;
        case MaskKind::None:
            return true;
    }
    return true;
}

// The number half of is_valid: at most one dot, at most one sign and only at
// the front, digits or the group separator everywhere else.
static bool NumberIsValid(const MaskPattern& p, Str text) {
    if (len(text) == 0) {
        return true;
    }
    int dot = -1;
    for (int i = 0; i < len(text); i++) {
        if (text.s[i] != '.') {
            continue;
        }
        if (dot >= 0) {
            return false; // only one dot is valid
        }
        dot = i;
    }
    int intEnd = dot < 0 ? len(text) : dot;
    int charPos = 0;
    for (int i = 0; i < intEnd;) {
        uint32_t c = 0;
        i += Utf8At(text, i, &c);
        if (IsSign(c)) {
            // Only one sign, and only at the beginning of the string.
            if (charPos != 0) {
                return false;
            }
        } else if (!IsAsciiDigit(c) && !(p.separator && c == p.separator)) {
            return false;
        }
        charPos++;
    }
    for (int i = intEnd + 1; i < len(text) && dot >= 0;) {
        uint32_t c = 0;
        i += Utf8At(text, i, &c);
        if (!IsAsciiDigit(c) && !(p.separator && c == p.separator)) {
            return false;
        }
    }
    return true;
}

bool MaskIsValid(const MaskPattern& p, Str maskText) {
    if (MaskIsNone(p)) {
        return true;
    }
    if (p.kind == MaskKind::Number) {
        return NumberIsValid(p, maskText);
    }
    // Rust walks the tokens, consuming a text character for each one that
    // matches, and calls the text valid when every character was consumed.
    int ti = 0;
    int tokens = RopeOffsetToCharIndex(p.pattern, len(p.pattern));
    for (int pos = 0; pos < tokens; pos++) {
        if (ti >= len(maskText)) {
            break;
        }
        MaskToken tok = MaskToken::Any;
        uint32_t sep = 0;
        MaskTokenAt(p, pos, &tok, &sep);
        uint32_t ch = 0;
        int n = Utf8At(maskText, ti, &ch);
        if (TokenIsMatch(tok, sep, ch)) {
            ti += n;
        }
    }
    return ti == len(maskText);
}

bool MaskIsValidAt(const MaskPattern& p, uint32_t ch, int pos) {
    if (MaskIsNone(p) || p.kind != MaskKind::Pattern) {
        return true;
    }
    MaskToken tok = MaskToken::Any;
    uint32_t sep = 0;
    if (!MaskTokenAt(p, pos, &tok, &sep)) {
        return false;
    }
    if (TokenIsMatch(tok, sep, ch)) {
        return true;
    }
    // A separator is skipped over: if the token after it takes the character,
    // typing it here is valid and the separator fills itself in.
    if (tok == MaskToken::Sep) {
        MaskToken next = MaskToken::Any;
        uint32_t nextSep = 0;
        if (MaskTokenAt(p, pos + 1, &next, &nextSep) &&
            TokenIsMatch(next, nextSep, ch)) {
            return true;
        }
    }
    return false;
}

// The Number arm of mask(): regroup the integer part in threes, keep at most
// `fraction` decimals, and put the sign back on the front.
static Str MaskNumber(Arena* a, const MaskPattern& p, Str text, int* cursor) {
    if (!p.separator) {
        // Without a separator nothing is regrouped, but the fraction limit
        // still applies.
        int end = len(text);
        for (int dot = 0; p.fraction >= 0 && dot < len(text); dot++) {
            if (text.s[dot] != '.') continue;
            end = dot;
            if (p.fraction > 0) {
                end++;
                for (int i = 0; i < p.fraction && end < len(text); i++) {
                    uint32_t ch = 0;
                    end += std::max(1, Utf8At(text, end, &ch));
                }
            }
            break;
        }
        end = std::min(end, len(text));
        if (cursor) *cursor = std::min(*cursor, end);
        return StrDup(a, Str(text.s, end));
    }
    // Remove group separators and count the input characters before the caret.
    StrBuilder bare;
    int dot = -1;
    int sign = -1;
    int integerChars = 0;
    int charsBefore = 0;
    for (int i = 0; i < len(text);) {
        uint32_t c = 0;
        int n = Utf8At(text, i, &c);
        if (c != p.separator) {
            if (dot < 0) {
                if (c == '.') {
                    dot = len(bare);
                } else {
                    if (IsSign(c)) sign = len(bare);
                    integerChars++;
                }
            }
            if (cursor && i < *cursor) charsBefore++;
            bare.Append(Str(text.s + i, n));
        }
        i += n;
    }
    Str flat(bare.els, len(bare));
    int intEnd = dot < 0 ? len(flat) : dot;

    // Emit groups of three characters from the right without reversing bytes.
    // The last sign in the integer part goes in front, outside the groups.
    StrBuilder out;
    if (sign >= 0) {
        out.AppendChar(flat.s[sign]);
        integerChars--;
    }
    for (int i = 0, written = 0; i < intEnd;) {
        uint32_t c = 0;
        int n = Utf8At(flat, i, &c);
        if (i != sign) {
            if (written > 0 && (integerChars - written) % 3 == 0) {
                out.AppendUtf8(p.separator);
            }
            out.Append(Str(flat.s + i, n));
            written++;
        }
        i += n;
    }
    if (dot >= 0 && p.fraction != 0) {
        out.AppendChar('.');
        int kept = 0;
        for (int i = intEnd + 1; i < len(flat);) {
            uint32_t c = 0;
            int n = Utf8At(flat, i, &c);
            if (p.fraction >= 0 && kept >= p.fraction) {
                break;
            }
            out.AppendUtf8(c);
            kept++;
            i += n;
        }
    }
    Str result(out.els, len(out));
    if (cursor) {
        int i = 0;
        while (i < len(result) && charsBefore > 0) {
            uint32_t c = 0;
            i += Utf8At(result, i, &c);
            if (c != p.separator) charsBefore--;
        }
        *cursor = i;
    }
    return StrDup(a, result);
}

static bool MaskHasSeparator(const MaskPattern& p, uint32_t wanted) {
    uint32_t sep = 0;
    if (TokenOf(wanted, &sep) != MaskToken::Sep) return false;
    for (int at = 0; at < len(p.pattern);) {
        uint32_t ch = 0;
        int n = RopeCharAt(p.pattern, at, &ch);
        if (n <= 0) break;
        if (ch == sep) return true;
        at += n;
    }
    return false;
}

// Map the edit's UTF-8 byte offset by counting the input characters that
// the mask keeps before it, without including newly inserted separators.
Str MaskApplyWithCursor(Arena* a, const MaskPattern& p, Str text, int* cursor) {
    if (cursor) *cursor = RopeClipOffset(text, *cursor, Bias::Right);
    if (MaskIsNone(p)) {
        return StrDup(a, text);
    }
    if (p.kind == MaskKind::Number) {
        return MaskNumber(a, p, text, cursor);
    }
    StrBuilder out;
    int ti = 0;
    int maskedCursor = cursor && *cursor == 0 ? 0 : -1;
    int tokens = RopeOffsetToCharIndex(p.pattern, len(p.pattern));
    for (int pos = 0; pos < tokens; pos++) {
        if (ti >= len(text)) {
            break;
        }
        MaskToken tok = MaskToken::Any;
        uint32_t sep = 0;
        MaskTokenAt(p, pos, &tok, &sep);
        uint32_t ch = 0;
        int n = Utf8At(text, ti, &ch);
        if (tok != MaskToken::Sep) {
            // An edit can leave a separator before the pattern expects it.
            // Skip the separator while retaining the rest of the text.
            while (n > 0 && !TokenIsMatch(tok, sep, ch) &&
                   MaskHasSeparator(p, ch)) {
                ti += n;
                if (cursor && ti == *cursor) maskedCursor = len(out);
                n = Utf8At(text, ti, &ch);
            }
            if (n <= 0 || !TokenIsMatch(tok, sep, ch)) break;
        }
        uint32_t masked = TokenMaskChar(tok, sep, ch);
        out.AppendUtf8(masked);
        // A separator the text did not supply is filled in without consuming
        // anything, so the next token sees the same character.
        if (ch == masked) {
            ti += n;
            if (cursor && ti == *cursor) maskedCursor = len(out);
        }
    }
    if (cursor) *cursor = maskedCursor < 0 ? len(out) : maskedCursor;
    return StrDup(a, Str(out.els, len(out)));
}

Str MaskApply(Arena* a, const MaskPattern& p, Str text) {
    return MaskApplyWithCursor(a, p, text, nullptr);
}

Str MaskUnapply(Arena* a, const MaskPattern& p, Str maskText) {
    if (p.kind == MaskKind::Number) {
        if (!p.separator) {
            return StrDup(a, maskText);
        }
        StrBuilder out;
        bool hasDot = false;
        for (int i = 0; i < len(maskText);) {
            uint32_t c = 0;
            int n = Utf8At(maskText, i, &c);
            if (c != p.separator) {
                out.AppendUtf8(c);
                hasDot = hasDot || c == '.';
            }
            i += n;
        }
        if (hasDot) {
            // Drop the fraction's insignificant zeros. A fraction of only
            // zeros leaves no digit after the point, and a lone point is
            // not part of the value: "1,000.00" is "1000". A leading-dot
            // number keeps one digit (".0"), so it still reads as a number.
            // A point with no fraction at all is left as typed.
            int full = out.len;
            while (out.len > 0 && out.els[out.len - 1] == '0') {
                out.len--;
            }
            if (out.len < full && out.len > 0 && out.els[out.len - 1] == '.') {
                bool digit = false;
                for (int i = 0; i + 1 < out.len; i++) {
                    if (IsAsciiDigit((uint32_t)out.els[i])) {
                        digit = true;
                        break;
                    }
                }
                if (digit) {
                    out.len--;
                } else {
                    out.AppendChar('0');
                }
            }
        }
        return StrDup(a, Str(out.els, out.len));
    }
    if (p.kind == MaskKind::None) {
        return StrDup(a, maskText);
    }
    // As in validation, an omitted separator leaves the current character
    // for the next pattern token.
    StrBuilder out;
    int tokens = RopeOffsetToCharIndex(p.pattern, len(p.pattern));
    int ti = 0;
    for (int pos = 0; pos < tokens; pos++) {
        uint32_t ch = 0;
        int n = RopeCharAt(maskText, ti, &ch);
        if (n == 0) {
            break;
        }
        MaskToken tok = MaskToken::Any;
        uint32_t sep = 0;
        MaskTokenAt(p, pos, &tok, &sep);
        if (!TokenIsMatch(tok, sep, ch)) continue;
        if (TokenUnmaskChar(tok)) out.AppendUtf8(ch);
        ti += n;
    }
    return StrDup(a, Str(out.els, len(out)));
}

Str MaskPlaceholder(Arena* a, const MaskPattern& p) {
    if (p.kind != MaskKind::Pattern) {
        return {};
    }
    StrBuilder out;
    int tokens = RopeOffsetToCharIndex(p.pattern, len(p.pattern));
    for (int pos = 0; pos < tokens; pos++) {
        MaskToken tok = MaskToken::Any;
        uint32_t sep = 0;
        MaskTokenAt(p, pos, &tok, &sep);
        // MaskToken::placeholder: a separator shows itself, everything else an
        // underscore.
        out.AppendUtf8(tok == MaskToken::Sep ? sep : (uint32_t)'_');
    }
    return StrDup(a, Str(out.els, len(out)));
}

// Every mapping is one character to one character with the same UTF-16 length,
// so IME marked-range offsets stay valid across it; the UTF-8 byte length may
// shrink from 3 to 1, which is why the caller must go on using the normalized
// string for its byte offsets.
static uint32_t NormalizeChar(uint32_t ch) {
    if (ch >= 0xFF10 && ch <= 0xFF19) { // full-width digits 0-9
        return ch - 0xFF10 + '0';
    }
    switch (ch) {
        case 0xFF0B: // ＋
            return '+';
        case 0xFF0D: // －
        case 0x2212: // −
            return '-';
        case 0xFF0E: // ．
        case 0x3002: // 。
            return '.';
        case 0xFF0C: // ，
            return ',';
        default:
            return ch;
    }
}

Str NormalizeNumberInput(Arena* a, Str text) {
    bool any = false;
    for (int i = 0; i < len(text) && !any;) {
        uint32_t c = 0;
        i += Utf8At(text, i, &c);
        any = NormalizeChar(c) != c;
    }
    if (!any) {
        return StrDup(a, text); // Rust's Cow::Borrowed
    }
    StrBuilder out;
    for (int i = 0; i < len(text);) {
        uint32_t c = 0;
        i += Utf8At(text, i, &c);
        out.AppendUtf8(NormalizeChar(c));
    }
    return StrDup(a, Str(out.els, len(out)));
}

/* Port of crates/base/src/input/base/rope_ext.rs.

   Rust implements `RopeExt` for `ropey::Rope`, whose own API is char-indexed;
   every method there converts to and from byte offsets around a char index.
   The document here is a flat UTF-8 `Str`, so a byte offset is the native
   unit and the conversions run the other way — `char_index_to_offset` and
   `offset_to_char_index` are the two that still have to walk.

   Lines are split on LF alone (`LineType::LF`), so a CRLF document keeps the
   CR at the end of the line: `slice_line` on "World\r\n" is "World\r", and
   `line_end_offset` points at the LF. `word_range` and `word_at` are not
   here — they belong to the language-server hover path, and the word range a
   double click uses is text_boundary.rs's, which is TextWordRangeAt. */

int RopeClipOffset(Str text, int offset, Bias bias) {
    if (offset <= 0 || !text.s) {
        return 0;
    }
    if (offset >= len(text)) {
        return len(text);
    }
    if (bias == Bias::Left) {
        return Utf8ClipLeft(text, offset);
    }
    // Bias::Right: forward to the next boundary instead.
    while (offset < len(text) && ((uint8_t)text.s[offset] & 0xC0) == 0x80) {
        offset++;
    }
    return offset;
}

int RopeCharAt(Str text, int offset, uint32_t* out) {
    *out = 0;
    if (!text.s || offset < 0 || offset >= len(text)) {
        return 0;
    }
    return Utf8At(text, offset, out);
}

int RopeLinesLen(Str text) {
    // len_lines(LineType::LF): one more than the number of LFs, and an empty
    // rope still has one line.
    int n = 1;
    for (int i = 0; i < len(text); i++) {
        if (text.s[i] == '\n') {
            n++;
        }
    }
    return n;
}

int RopeLineStartOffset(Str text, int row) {
    // point_to_offset(Point::new(row, 0)): a row past the end is the end.
    if (row <= 0) {
        return 0;
    }
    int seen = 0;
    for (int i = 0; i < len(text); i++) {
        if (text.s[i] != '\n') {
            continue;
        }
        seen++;
        if (seen == row) {
            return i + 1;
        }
    }
    return len(text);
}

Str RopeSliceLine(Str text, int row) {
    if (row < 0 || row >= RopeLinesLen(text)) {
        return {};
    }
    int a = RopeLineStartOffset(text, row);
    int b = a;
    while (b < len(text) && text.s[b] != '\n') {
        b++;
    }
    return Str(text.s + a, b - a);
}

int RopeLineLen(Str text, int row) {
    return len(RopeSliceLine(text, row));
}

int RopeLineEndOffset(Str text, int row) {
    return RopeLineStartOffset(text, row) + RopeLineLen(text, row);
}

RopePoint RopeOffsetToPoint(Str text, int offset) {
    offset = RopeClipOffset(text, offset, Bias::Left);
    RopePoint p = {};
    int lineStart = 0;
    for (int i = 0; i < offset; i++) {
        if (text.s[i] == '\n') {
            p.row++;
            lineStart = i + 1;
        }
    }
    p.column = offset - lineStart;
    return p;
}

int RopePointToOffset(Str text, RopePoint point) {
    // Rust does not clamp the column: the callers hand it one they measured
    // off a line, and a column past the end is their bug, not this one's.
    if (point.row < 0 || point.row >= RopeLinesLen(text)) {
        return len(text);
    }
    return RopeLineStartOffset(text, point.row) + point.column;
}

// The two UTF-16 conversions the IME and every `*_utf16` range in state.rs go
// through. A character outside the BMP is one UTF-16 surrogate pair, so it
// counts as two.
int RopeOffsetToOffsetUtf16(Str text, int offset) {
    if (offset > len(text)) {
        offset = len(text);
    }
    int n = 0;
    int i = 0;
    while (i < offset) {
        uint32_t c = 0;
        i += Utf8At(text, i, &c);
        n += c >= 0x10000 ? 2 : 1;
    }
    return n;
}

int RopeOffsetUtf16ToOffset(Str text, int offsetUtf16) {
    int n = 0;
    int i = 0;
    while (i < len(text) && n < offsetUtf16) {
        uint32_t c = 0;
        int len = Utf8At(text, i, &c);
        n += c >= 0x10000 ? 2 : 1;
        i += len;
    }
    return i;
}

int RopeCharIndexToOffset(Str text, int charIndex) {
    int i = 0;
    int n = 0;
    while (i < len(text) && n < charIndex) {
        uint32_t c = 0;
        i += Utf8At(text, i, &c);
        n++;
    }
    return i;
}

int RopeOffsetToCharIndex(Str text, int offset) {
    // Clips right, so an offset landing inside a character counts that whole
    // character.
    offset = RopeClipOffset(text, offset, Bias::Right);
    int i = 0;
    int n = 0;
    while (i < offset) {
        uint32_t c = 0;
        i += Utf8At(text, i, &c);
        n++;
    }
    return n;
}

/* Port of crates/base/src/input/base/undo_manager.rs and change.rs.

   Each edit first makes a transaction. Compatible adjacent transactions then
   coalesce until an explicit boundary — a cursor move, a paste, a blur — so a
   run of typing undoes as one step rather than a character at a time. A caller
   that performs one logical edit through several callbacks (IME composition)
   brackets them with UndoBeginTransaction / UndoCommitTransaction.

   Rust clones changes in and out of the stacks; ownership is explicit here, so
   a Change moves and the stack that holds it frees its two strings. */

static const int kMaxUndoTransactions = 1000;
static const int kMaxChangesPerTransaction = 1000;

static void ChangeFree(Change* c) {
    // Not a StrDup2 pair: UndoRecordTransaction can replace newText while
    // keeping oldText, so the two allocations have to be independent.
    StrFree(c->oldText);
    StrFree(c->newText);
    TokenDeltaFree(c->tokenDelta);
    c->oldText = {};
    c->newText = {};
    c->tokenDelta = nullptr;
}

static void TransactionFree(UndoTransaction* t) {
    for (int i = 0; i < t->len; i++) {
        ChangeFree(&t->changes[i]);
    }
    free(t->changes);
    free(t->selsBefore);
    free(t->selsAfter);
    free(t->pairsBefore);
    free(t->pairsAfter);
    *t = {};
}

static void TransactionPush(UndoTransaction* t, Change c) {
    if (t->len == t->cap) {
        int cap = t->cap ? t->cap * 2 : 4;
        auto* p = (Change*)realloc(t->changes, (size_t)cap * sizeof(Change));
        if (!p) {
            ChangeFree(&c);
            return;
        }
        t->changes = p;
        t->cap = cap;
    }
    t->changes[t->len++] = c;
}

// A heap copy of a cursor list, which is what a transaction owns.
static CursorSelection* SelsDup(const CursorSelection* sels, int n) {
    if (!sels || n <= 0) {
        return nullptr;
    }
    auto* p = (CursorSelection*)malloc((size_t)n * sizeof(CursorSelection));
    if (p) {
        memcpy(p, sels, (size_t)n * sizeof(CursorSelection));
    }
    return p;
}

static void StackClear(Vec<UndoTransaction>& v) {
    for (int i = 0; i < len(v); i++) {
        TransactionFree(&v[i]);
    }
    v.len = 0;
}

UndoManager::~UndoManager() {
    StackClear(undos);
    StackClear(redos);
    TransactionFree(&pending);
}

// is_adjacent: whether the change coming in continues the one before it, which
// is what lets a run of the same intent stay one undo step.
static bool IsAdjacent(EditIntent intent, const Change& prev,
                       const Change& cur) {
    auto hasNewline = [](Str s) {
        for (int i = 0; i < len(s); i++) {
            if (s.s[i] == '\n' || s.s[i] == '\r') {
                return true;
            }
        }
        return false;
    };
    switch (intent) {
        case EditIntent::Typing:
            // A plain append starts where the run ends; an IME's rewrite of
            // the character it just typed replaces the run's tail.
            return prev.oldRange.IsEmpty() && !hasNewline(prev.newText) &&
                   !hasNewline(cur.newText) &&
                   prev.newRange.start <= cur.oldRange.start &&
                   prev.newRange.end == cur.oldRange.end;
        case EditIntent::Backspace:
            return len(prev.newText) == 0 && len(cur.newText) == 0 &&
                   cur.oldRange.end == prev.oldRange.start;
        case EditIntent::DeleteForward:
            return len(prev.newText) == 0 && len(cur.newText) == 0 &&
                   cur.oldRange.start == prev.oldRange.start;
        case EditIntent::Atomic:
            return false;
    }
    return false;
}

// Change::shifted: the same edit as it reads once the text below it has
// moved by `by`. Shallow — the strings are only compared, never freed.
static Change Shifted(Change c, int by) {
    auto shift = [by](int off) {
        int v = off + by;
        return v < 0 ? 0 : v;
    };
    c.oldRange = Selection{shift(c.oldRange.start), shift(c.oldRange.end)};
    c.newRange = Selection{shift(c.newRange.start), shift(c.newRange.end)};
    return c;
}

// is_adjacent_batch: a batch continues the one before it when each of its
// changes continues the matching change of that batch, read where the change
// stands now. A batch is applied highest offset first, so the changes after
// one in the list sit below it and have moved it by their own growth.
static bool IsAdjacentBatch(EditIntent intent, const Change* prev,
                            const Change* cur, int n) {
    int shift = 0;
    for (int i = n - 1; i >= 0; i--) {
        if (!IsAdjacent(intent, Shifted(prev[i], shift), cur[i])) {
            return false;
        }
        shift += len(prev[i].newText) - len(prev[i].oldText);
    }
    return true;
}

static bool RangeSame(Selection a, Selection b) {
    return a.start == b.start && a.end == b.end;
}

// is_noop_batch: a bracket whose changes chain into one another and end where
// they began — a composition typed and then abandoned — puts nothing in the
// history. Rust compares the ranges; the text is compared too, so a bracket
// that swapped one word for another of the same length still records.
static bool IsNoopBatch(const UndoTransaction* t) {
    if (t->len == 0) {
        return true;
    }
    const Change* last = &t->changes[0];
    for (int i = 1; i < t->len; i++) {
        const Change* c = &t->changes[i];
        if (!RangeSame(last->newRange, c->oldRange)) {
            return false;
        }
        last = c;
    }
    return RangeSame(t->changes[0].oldRange, last->newRange) &&
           base::StrEq(t->changes[0].oldText, last->newText);
}

// push_batch. `batch` is owned: its changes and cursor records move onto the
// stack, or into the step before it when the batch continues that step.
static void PushBatch(UndoManager* m, UndoTransaction batch,
                      EditIntent intent) {
    if (batch.len == 0) {
        TransactionFree(&batch);
        return;
    }
    StackClear(m->redos);
    bool timed = m->groupIntervalMs >= 0;
    double changedAt = timed ? TimeNow() : -1;
    bool expired = timed && m->lastChangedAt >= 0 &&
                   (m->groupIntervalMs == 0 ||
                    changedAt - m->lastChangedAt > m->groupIntervalMs / 1000.0);
    m->lastChangedAt = changedAt;
    bool canCoalesce = false;
    if (!m->coalescingBoundary && !expired && intent != EditIntent::Atomic &&
        len(m->undos) > 0) {
        UndoTransaction& prev = m->undos[len(m->undos) - 1];
        canCoalesce =
            prev.intent == intent && prev.lastBatchLen == batch.len &&
            prev.recordedChanges + batch.len <= kMaxChangesPerTransaction &&
            IsAdjacentBatch(intent, prev.changes + prev.len - prev.lastBatchLen,
                            batch.changes, batch.len);
    }
    if (canCoalesce) {
        UndoTransaction& prev = m->undos[len(m->undos) - 1];
        prev.recordedChanges += batch.len;
        // "Adjacent single-cursor keystrokes form one contiguous insertion.
        // Keep it as one change so undo and redo replay it as a single edit
        // rather than once per keystroke." A change carrying a token delta
        // stays its own, since the delta describes that change alone.
        Change* last = prev.len > 0 ? &prev.changes[prev.len - 1] : nullptr;
        if (intent == EditIntent::Typing && batch.len == 1 && last &&
            !last->tokenDelta && !batch.changes[0].tokenDelta) {
            Change* c = &batch.changes[0];
            // The tail a rewrite replaces is truncated before the new text
            // is appended; for a plain append there is nothing to cut.
            int keep = c->oldRange.start - last->newRange.start;
            keep = keep < 0 ? 0
                            : (keep > len(last->newText) ? len(last->newText)
                                                         : keep);
            StrBuilder sb;
            sb.Append(Str(last->newText.s, keep));
            sb.Append(c->newText);
            StrFree(last->newText);
            last->newText = sb.TakeStr();
            last->newRange.end = c->newRange.end;
            last->selAfter = c->selAfter;
            ChangeFree(c);
        } else {
            for (int i = 0; i < batch.len; i++) {
                TransactionPush(&prev, batch.changes[i]);
            }
        }
        prev.lastBatchLen = batch.len;
        // The run keeps the cursors it began with and takes the latest after.
        if (batch.selsBefore && !prev.selsBefore) {
            prev.selsBefore = batch.selsBefore;
            prev.nSelsBefore = batch.nSelsBefore;
            batch.selsBefore = nullptr;
            batch.nSelsBefore = 0;
        }
        if (batch.selsAfter) {
            free(prev.selsAfter);
            prev.selsAfter = batch.selsAfter;
            prev.nSelsAfter = batch.nSelsAfter;
            batch.selsAfter = nullptr;
            batch.nSelsAfter = 0;
        }
        if (batch.pairsBefore && !prev.pairsBefore) {
            prev.pairsBefore = batch.pairsBefore;
            prev.nPairsBefore = batch.nPairsBefore;
            batch.pairsBefore = nullptr;
            batch.nPairsBefore = 0;
        }
        if (batch.pairsAfter) {
            free(prev.pairsAfter);
            prev.pairsAfter = batch.pairsAfter;
            prev.nPairsAfter = batch.nPairsAfter;
            batch.pairsAfter = nullptr;
            batch.nPairsAfter = 0;
        }
        // The changes moved; only the array and what was not taken remain.
        batch.len = 0;
        TransactionFree(&batch);
        return;
    }
    if (len(m->undos) >= kMaxUndoTransactions) {
        TransactionFree(&m->undos[0]);
        memmove(m->undos.els, m->undos.els + 1,
                (size_t)(len(m->undos) - 1) * sizeof(UndoTransaction));
        m->undos.len--;
    }
    batch.intent = intent;
    batch.lastBatchLen = batch.len;
    batch.recordedChanges = batch.len;
    VecAppend(m->undos, batch);
    m->coalescingBoundary = intent == EditIntent::Atomic;
}

void UndoRecordTransaction(UndoManager* m, Change change, EditIntent intent) {
    if (UndoIsIgnoring(m)) {
        ChangeFree(&change);
        return;
    }
    // A no-op edit records nothing, but still ends the run before it, so the
    // undo history keeps whatever it already had. An identity-only token
    // association changes no text and still has to be undoable.
    if (RangeSame(change.oldRange, change.newRange) &&
        base::StrEq(change.oldText, change.newText) && !change.tokenDelta) {
        ChangeFree(&change);
        UndoBreakCoalescing(m);
        return;
    }
    if (m->transactionDepth > 0) {
        TransactionPush(&m->pending, change);
        return;
    }
    UndoTransaction t = {};
    TransactionPush(&t, change);
    PushBatch(m, t, intent);
}

void UndoBeginTransactionWith(UndoManager* m, EditIntent intent) {
    if (!m->enabled) return;
    m->transactionDepth++;
    if (m->transactionDepth == 1) {
        TransactionFree(&m->pending);
        m->pending.intent = intent;
    }
}

void UndoBeginTransaction(UndoManager* m) {
    UndoBeginTransactionWith(m, EditIntent::Atomic);
}

void UndoCommitTransaction(UndoManager* m) {
    if (m->transactionDepth == 0) {
        return;
    }
    m->transactionDepth--;
    if (m->transactionDepth > 0) {
        return;
    }
    UndoTransaction t = m->pending;
    m->pending = {};
    if (t.len == 0 || IsNoopBatch(&t)) {
        TransactionFree(&t);
        return;
    }
    PushBatch(m, t, t.intent);
}

// commit_all_transactions: close every open bracket, committing what they
// collected.
static void CommitAllTransactions(UndoManager* m) {
    if (m->transactionDepth == 0) {
        return;
    }
    m->transactionDepth = 1;
    UndoCommitTransaction(m);
}

// The transaction what was just done belongs to: the open batch, else the
// last one recorded. None while undo is ignoring changes, or before anything
// was recorded.
static UndoTransaction* UndoRecordingTarget(UndoManager* m) {
    if (UndoIsIgnoring(m)) {
        return nullptr;
    }
    if (m->transactionDepth > 0) {
        return &m->pending;
    }
    if (len(m->undos) > 0) {
        return &m->undos[len(m->undos) - 1];
    }
    return nullptr;
}

static AutoClosedPairRange* PairsDup(const AutoClosedPairRange* src, int n) {
    if (!src || n <= 0) {
        return nullptr;
    }
    auto* out =
        (AutoClosedPairRange*)malloc((size_t)n * sizeof(AutoClosedPairRange));
    if (!out) {
        return nullptr;
    }
    memcpy(out, src, (size_t)n * sizeof(AutoClosedPairRange));
    return out;
}

static void UndoRecordAutoClosedPairs(UndoManager* m,
                                      const AutoClosedPairRange* before,
                                      int nBefore,
                                      const AutoClosedPairRange* after,
                                      int nAfter) {
    UndoTransaction* t = UndoRecordingTarget(m);
    if (!t) {
        return;
    }
    if (before && nBefore > 0 && !t->pairsBefore) {
        t->pairsBefore = PairsDup(before, nBefore);
        t->nPairsBefore = t->pairsBefore ? nBefore : 0;
    }
    if (after) {
        free(t->pairsAfter);
        t->pairsAfter = PairsDup(after, nAfter);
        t->nPairsAfter = t->pairsAfter ? nAfter : 0;
    } else if (nAfter == 0) {
        free(t->pairsAfter);
        t->pairsAfter = nullptr;
        t->nPairsAfter = 0;
    }
}

void UndoRecordSelections(UndoManager* m, const CursorSelection* before,
                          int nBefore, const CursorSelection* after,
                          int nAfter) {
    UndoTransaction* t = UndoRecordingTarget(m);
    if (!t) {
        return;
    }
    if (before && nBefore > 0 && !t->selsBefore) {
        t->selsBefore = SelsDup(before, nBefore);
        t->nSelsBefore = nBefore;
    }
    if (after && nAfter > 0) {
        free(t->selsAfter);
        t->selsAfter = SelsDup(after, nAfter);
        t->nSelsAfter = nAfter;
    }
}

void UndoBeginGroup(UndoManager* m, const CursorSelection* sels, int n) {
    bool outermost = m->transactionDepth == 0;
    UndoBeginTransaction(m);
    if (outermost) {
        UndoRecordSelections(m, sels, n, nullptr, 0);
    }
}

void UndoEndGroup(UndoManager* m, const CursorSelection* sels, int n) {
    if (m->transactionDepth == 1) {
        UndoRecordSelections(m, nullptr, 0, sels, n);
    }
    UndoCommitTransaction(m);
}

void UndoBreakCoalescing(UndoManager* m) {
    // While a batch is open the boundary applies to that batch, so never
    // close a bracket the caller still owns.
    m->coalescingBoundary = true;
}

void UndoSetGroupInterval(UndoManager* m, double milliseconds) {
    m->groupIntervalMs = milliseconds;
}

bool UndoIsIgnoring(const UndoManager* m) {
    return m->ignoring || !m->enabled;
}

void UndoSetEnabled(UndoManager* m, bool enabled) {
    if (m->enabled == enabled) return;
    if (!enabled) {
        CommitAllTransactions(m);
        m->hasPendingIntent = false;
        m->coalescingBoundary = true;
    }
    m->enabled = enabled;
}

bool UndoHasSuspendedSteps(const UndoManager* m) {
    return !m->enabled && (len(m->undos) > 0 || len(m->redos) > 0);
}

void UndoDiscardSteps(UndoManager* m) {
    StackClear(m->undos);
    StackClear(m->redos);
}

void UndoSetIgnoring(UndoManager* m, bool ignoring) {
    m->ignoring = ignoring;
    if (ignoring) {
        CommitAllTransactions(m);
    }
}

void UndoClear(UndoManager* m) {
    UndoDiscardSteps(m);
    m->transactionDepth = 0;
    TransactionFree(&m->pending);
    m->hasPendingIntent = false;
    m->coalescingBoundary = false;
    m->lastChangedAt = -1;
}

const UndoTransaction* UndoPopUndo(UndoManager* m) {
    CommitAllTransactions(m);
    if (len(m->undos) == 0) {
        return nullptr;
    }
    UndoTransaction t = m->undos[len(m->undos) - 1];
    m->undos.len--;
    VecAppend(m->redos, t);
    m->coalescingBoundary = true;
    m->lastChangedAt = -1;
    // The caller applies the changes in reverse, which is what Rust's
    // `.iter().rev()` hands it.
    return &m->redos[len(m->redos) - 1];
}

const UndoTransaction* UndoPopRedo(UndoManager* m) {
    CommitAllTransactions(m);
    if (len(m->redos) == 0) {
        return nullptr;
    }
    UndoTransaction t = m->redos[len(m->redos) - 1];
    m->redos.len--;
    VecAppend(m->undos, t);
    m->coalescingBoundary = true;
    m->lastChangedAt = -1;
    return &m->undos[len(m->undos) - 1];
}

// ─── touch selection (input/base/touch.rs) ────────────────────────────────

static bool PaintedRowsCaretPoint(const InputState* s, Window* win,
                                  const InputPaintedRows* pr, int offset,
                                  Point* out);

bool InputLastCaretPoint(const InputState* s, Window* win, int offset,
                         Point* out) {
    if (!s || !win || !out) {
        return false;
    }
    PaintCtx* ctx = &win->paint;
    float font = s->lastFont > 0 ? s->lastFont : 14.f;
    float lineH = s->lastLineH;
    if (lineH <= 0) {
        return false;
    }
    Str text = InputValue(s);
    offset = offset < 0 ? 0 : (offset > len(text) ? len(text) : offset);
    if (InputIsSingleLine(s)) {
        const Bounds& b = s->lastBounds;
        if (len(text) == 0) {
            // An empty field draws no run: the caret is centred in the field
            // the way the line would be.
            if (s->inputBounds.w <= 0 && s->inputBounds.h <= 0) {
                return false;
            }
            *out = {s->inputBounds.x + s->emptyCaretX,
                    s->inputBounds.y + (s->inputBounds.h - lineH) * 0.5f};
            return true;
        }
        if (b.w <= 0 && b.h <= 0) {
            return false;
        }
        if (const RangeDecorationRow* row =
                LastShapedInputRow(s, ctx, 0, len(text))) {
            Point caret = ShapedInputRowCaretPoint(ctx, *row, offset, false);
            *out = {b.x + caret.x - row->text->x, b.y + caret.y - row->text->y};
            return true;
        }
        if (s->chipLine) {
            float x = SingleLineTokenCaretX(ctx, s, offset);
            *out = {b.x + x, b.y + (b.h - lineH) * 0.5f};
            return true;
        }
        Str run = text;
        int at = offset;
        if (s->maskDrawn) {
            run = InputMaskedText(GetTempArena(), text);
            at = MaskedOffset(text, offset);
        }
        float x = 0, y = 0, h = 0;
        if (!TextPointAt(ctx, TextNoLineBreaks(GetTempArena(), run), font, 0,
                         false, at, &x, &y, &h, s->lastFontWord)) {
            return false;
        }
        *out = {b.x + x, b.y + y};
        return true;
    }
    if (len(text) == 0 && s->mode.kind != LayoutModeKind::CodeEditor) {
        // Nor does an empty text area, whose caret is on its first line.
        if (s->contentBox.w <= 0) return false;
        *out = {InputTextColumnX(s) + s->emptyCaretX, s->contentBox.y};
        return true;
    }
    return PaintedRowsCaretPoint(s, win, LastPaintedRows(s, win), offset, out);
}

// A multi-line field: the row the offset is on, if the frame of `pr` built it,
// measured from where its run landed.
static bool PaintedRowsCaretPoint(const InputState* s, Window* win,
                                  const InputPaintedRows* pr, int offset,
                                  Point* out) {
    if (!pr || pr->docVersion != s->docVersion) {
        return false;
    }
    PaintCtx* ctx = &win->paint;
    float font = s->lastFont > 0 ? s->lastFont : 14.f;
    float lineH = s->lastLineH;
    Str text = InputValue(s);
    for (int i = 0; i < pr->geometry.nRows; i++) {
        const RangeDecorationRow& row = pr->geometry.rows[i];
        if (offset < row.start || offset > row.start + row.len || !row.text) {
            continue;
        }
        // A soft-wrap boundary is the end of one visual row and the start of
        // the next; the affinity says which the caret is drawn on.
        bool affinity = s->cursorLineEndAffinity;
        if (offset == row.start + row.len && !row.last && !affinity) {
            continue;
        }
        if (offset == row.start && !row.first && affinity) {
            continue;
        }
        if (row.HasShapedPieces()) {
            *out = ShapedInputRowCaretPoint(ctx, row, offset, affinity);
            return true;
        }
        if (row.text->kind != ElKind::Text) {
            // A row with chips in it is a row of fragments, walked the way
            // the hit test walks it.
            WrapRowSpan r;
            r.lo = row.start - row.lineStart;
            r.hi = r.lo + row.len;
            r.lineStart = row.lineStart;
            float x = WrapRowX(ctx, s, Str(text.s + row.lineStart, row.lineLen),
                               r, offset - row.lineStart);
            *out = {row.text->x + x, row.text->y};
            return true;
        }
        Str line = Str(text.s + row.start, row.len);
        // The multiple of the font layout gave the row (InputLineMult).
        float lineMult = lineH * 16.f / WindowRemSize(win) / font;
        float x = 0, y = 0, h = 0;
        if (!TextPointAt(ctx, TextNoLineBreaks(GetTempArena(), line), font, 0,
                         false, offset - row.start, &x, &y, &h, s->lastFontWord,
                         lineMult, affinity)) {
            return false;
        }
        *out = {row.text->x + x, row.text->y + y};
        return true;
    }
    return false;
}

bool InputPrepaintCaretPoint(const InputState* s, Window* win, int offset,
                             Point* out) {
    if (!s || !win || !out || s->lastLineH <= 0 || !s->paintedRows ||
        s->paintedRowsFrame != win->frameSeq) {
        return false;
    }
    return PaintedRowsCaretPoint(s, win, s->paintedRows, offset, out);
}

bool InputPrepaintTextVisible(const InputState* s, Point position) {
    if (!s->inputBounds.Contains(position)) return false;
    // The gutter stays put while the text scrolls under it.
    float left = s->contentBox.x + s->scrollX;
    if (s->gutterSide == Side::Right) {
        return position.x < s->inputBounds.Right() - s->gutterLaneW;
    }
    return position.x >= left + s->textOriginOffset;
}

bool InputRangeToBounds(const InputState* s, Window* win, Selection range,
                        Bounds* out) {
    Point start = {}, end = {};
    if (!s || !out || !InputLastCaretPoint(s, win, range.start, &start) ||
        !InputLastCaretPoint(s, win, range.end, &end)) {
        return false;
    }
    *out = {start.x, start.y, end.x - start.x, end.y + s->lastLineH - start.y};
    return true;
}

bool InputImeCandidateBounds(const InputState* s, Window* win, Selection range,
                             Bounds* out) {
    if (!s || !win || !out || s->lastLineH <= 0) {
        return false;
    }
    Point start = {}, end = {};
    if (!InputLastCaretPoint(s, win, range.start, &start)) {
        const InputPaintedRows* painted = LastPaintedRows(s, win);
        if (range.start != InputCursor(s) ||
            (painted && painted->docVersion == s->docVersion)) {
            return false;
        }
        // An edit may ask for the live caret before the next layout. Reuse
        // the frame's text origin and the current caret's document row.
        start = {s->lastBounds.x + s->caretX - s->scrollX,
                 (float)(s->lastBounds.y - s->scrollY)};
        if (!InputIsSingleLine(s)) {
            double local =
                InputOffsetDisplayY(s, range.start, s->lastLineH) - s->scrollY;
            start.y = s->inputBounds.y + (float)local;
        }
        *out = {start.x, start.y, 1.f, s->lastLineH};
        return true;
    }
    float width = 1.f;
    if (InputLastCaretPoint(s, win, range.end, &end) && end.y == start.y) {
        width = std::max(width, end.x - start.x);
    }
    *out = {start.x, start.y, width, s->lastLineH};
    return true;
}

// The layout hit returns the nearest caret, which can be on either side
// of a glyph. Check the glyph at that caret and the one immediately before it.
static int InputCharacterInVisualRow(PaintCtx* ctx, const InputState* s,
                                     Str line, WrapRowSpan row, float x) {
    if (row.lo >= row.hi) {
        return -1;
    }
    int at = WrapRowIndexAt(ctx, s, line, row, x);
    auto covers = [&](int lo, int hi) {
        float left = WrapRowX(ctx, s, line, row, lo);
        float right = WrapRowX(ctx, s, line, row, hi);
        return x >= std::min(left, right) && x < std::max(left, right);
    };
    int next = TextNextGraphemeBoundary(line, at);
    if (at < row.hi && covers(at, std::min(next, row.hi))) {
        return at;
    }
    int previous = TextPreviousGraphemeBoundary(line, at);
    if (at > row.lo && covers(std::max(previous, row.lo), at)) {
        return std::max(previous, row.lo);
    }
    return -1;
}

int InputCharacterIndexForPoint(const InputState* s, Window* win, Point at) {
    if (!s || !win || !s->inputBounds.Contains(at) || s->lastLineH <= 0) {
        return -1;
    }
    Str text = InputValue(s);
    PaintCtx* ctx = &win->paint;
    if (InputIsSingleLine(s)) {
        const Bounds& bounds = s->lastBounds;
        if (at.y < bounds.y || at.y >= bounds.y + s->lastLineH) {
            return -1;
        }
        Str line = s->maskDrawn ? InputMaskedText(GetTempArena(), text) : text;
        WrapRowSpan row;
        row.hi = len(line);
        int hit = InputCharacterInVisualRow(ctx, s, line, row, at.x - bounds.x);
        if (hit < 0) {
            return -1;
        }
        if (s->maskDrawn) {
            hit = UnmaskedOffset(text, hit);
        }
        return Utf8OffsetToUtf16(text, InputCursorBoundary(s, hit, Bias::Left));
    }
    const InputPaintedRows* painted = LastPaintedRows(s, win);
    if (!painted || painted->docVersion != s->docVersion) {
        return -1;
    }
    for (int i = 0; i < painted->geometry.nRows; i++) {
        const RangeDecorationRow& row = painted->geometry.rows[i];
        const El* run = row.text;
        if (!run || at.y < run->y || at.y >= run->y + s->lastLineH) {
            continue;
        }
        if (row.cells) {
            float x = at.x - run->x;
            if (x < 0 || x >= row.cells->Width()) return -1;
            int column = (int)floorf(x / row.cells->advance);
            return Utf8OffsetToUtf16(text, row.start + row.cells->Byte(column));
        }
        if (row.HasShapedPieces()) {
            int hit = ShapedInputRowHit(ctx, row, at.x, at.y - run->y);
            if (hit < 0) return -1;
            Str source(text.s + row.start, row.len);
            auto covers = [&](int lo, int hi) {
                if (row.pieceCount > 0) {
                    float left = 0.f, right = 0.f;
                    return InputTokenRangeEdges(ctx, row, row.start + lo,
                                                row.start + hi, &left,
                                                &right) &&
                           at.x >= left && at.x < right;
                }
                Bounds glyph;
                return ElTextRangeRects(ctx, run, row.DisplayOffset(lo),
                                        row.DisplayOffset(hi), &glyph, 1) > 0 &&
                       at.x >= glyph.x && at.x < glyph.Right();
            };
            int edge = ClampI(
                InputCursorBoundary(s, row.start + hit, Bias::Left) - row.start,
                0, row.len);
            if (edge < row.len &&
                covers(edge, TextNextGraphemeBoundary(source, edge))) {
                return Utf8OffsetToUtf16(text, row.start + edge);
            }
            int prev = TextPreviousGraphemeBoundary(source, edge);
            return prev < edge && covers(prev, edge)
                       ? Utf8OffsetToUtf16(text, row.start + prev)
                       : -1;
        }
        Str line(text.s + row.lineStart, row.lineLen);
        WrapRowSpan span;
        span.lineStart = row.lineStart;
        span.lo = row.start - row.lineStart;
        span.hi = span.lo + row.len;
        int hit = InputCharacterInVisualRow(ctx, s, line, span, at.x - run->x);
        if (hit < 0) {
            return -1;
        }
        int source = InputCursorBoundary(s, row.lineStart + hit, Bias::Left);
        return Utf8OffsetToUtf16(text, source);
    }
    return -1;
}

bool InputTextOriginOffset(const InputState* s, float* out) {
    if (!s || !out || s->textOriginOffset < 0.f) {
        return false;
    }
    *out = s->textOriginOffset;
    return true;
}

// The active selection as the range a touch selection is matched against.
static Selection ActiveTouchRange(const InputState* s) {
    Selection r = s->selectedRange;
    if (r.start > r.end) {
        int t = r.start;
        r.start = r.end;
        r.end = t;
    }
    return r;
}

// retain_touch_selection: the current selection is the one the gesture made.
static void RetainTouchSelection(InputState* s) {
    s->touchLive = true;
    s->touchRange = ActiveTouchRange(s);
}

// The edge drag is over: which handle was held and where the finger sat on
// it go together with the flag, so a snapshot taken later does not report
// a drag off a stale edge.
static void EndTouchDrag(InputState* s) {
    s->touchDragging = false;
    s->touchDragEdge = 0;
    s->touchDragOffset = {};
}

static void ResetTouchSelection(InputState* s) {
    s->touchLive = false;
    s->touchRange = {};
    s->touchMenuOpen = false;
    EndTouchDrag(s);
}

bool InputTouchSelection(const InputState* s, Window* win,
                         TouchSelectionSnapshot* out) {
    if (!s || !s->touchLive) {
        return false;
    }
    Selection selection = ActiveTouchRange(s);
    if (selection.start != s->touchRange.start || selection.end != s->touchRange
                                                                       .end) {
        return false;
    }
    float lineH = s->lastLineH;
    if (!win || lineH <= 0) {
        return false;
    }
    Bounds viewport = s->inputBounds;
    // An end scrolled out of the input gets no handle. Its line may not even
    // be laid out; it then stands just outside the viewport on its side,
    // which is all the other end's drag needs to know about it.
    auto caretBox = [&](int offset, float standInY) {
        Point at = {};
        if (InputLastCaretPoint(s, win, offset, &at)) {
            return TouchCaretLineBox(at, lineH);
        }
        return TouchCaretLineBox({viewport.x, standInY}, lineH);
    };
    Bounds start = caretBox(s->touchRange.start, viewport.y - lineH);
    Bounds end = caretBox(s->touchRange.end, viewport.y + viewport.h);
    TouchSelectionSnapshot snapshot =
        TouchSelectionSnapshot::New(start, end)
            .WithEdgeVisible(SelectionEdge::Start,
                             TouchCaretInView(start, viewport))
            .WithEdgeVisible(SelectionEdge::End,
                             TouchCaretInView(end, viewport))
            .WithMenuOpen(s->touchMenuOpen);
    if (s->touchDragging) {
        snapshot = snapshot.WithDragging((SelectionEdge)s->touchDragEdge);
    }
    if (out) {
        *out = snapshot;
    }
    return true;
}

void InputKeepTouchSelection(InputState* s, App* app, Window* win) {
    if (!s) {
        return;
    }
    RetainTouchSelection(s);
    s->touchMenuOpen = true;
    EndTouchDrag(s);
    Notify(app, win);
}

void InputDismissTouchSelection(InputState* s, App* app, Window* win) {
    if (!s || !s->touchLive) {
        return;
    }
    ResetTouchSelection(s);
    Notify(app, win);
}

void InputCloseEditMenu(InputState* s, App* app, Window* win) {
    if (!s || !s->touchMenuOpen) {
        return;
    }
    s->touchMenuOpen = false;
    Notify(app, win);
}

bool InputReopenEditMenuAt(InputState* s, App* app, Window* win, Point at) {
    TouchSelectionSnapshot snapshot;
    if (!s || !win || !InputTouchSelection(s, win, &snapshot) ||
        snapshot.IsEmpty()) {
        return false;
    }
    int offset = InputIndexForPosition(s, &win->paint, at.x, at.y);
    Selection selection = ActiveTouchRange(s);
    if (offset <= selection.start || offset >= selection.end) {
        return false;
    }
    s->touchMenuOpen = true;
    Notify(app, win);
    return true;
}

void InputEditMenuOnScroll(InputState* s, App* app, Window* win,
                           TouchPhase phase) {
    if (!s || !s->touchLive) {
        return;
    }
    if (phase == TouchPhase::Ended || phase == TouchPhase::Cancelled) {
        if (!s->touchMenuOpen) {
            s->touchMenuOpen = true;
            Notify(app, win);
        }
        return;
    }
    InputCloseEditMenu(s, app, win);
}

void InputSelectAllFromEditMenu(InputState* s, App* app, Window* win) {
    if (!s) {
        return;
    }
    bool touch = s->touchLive;
    InputSelectAll(s, app, win);
    if (touch) {
        RetainTouchSelection(s);
        s->touchMenuOpen = true;
        Notify(app, win);
    }
}

static bool AllWhitespace(Str text) {
    for (int i = 0; i < len(text); i++) {
        char c = text.s[i];
        if (c != ' ' && c != '\t' && c != '\n' && c != '\r' && c != '\f' &&
            c != '\v') {
            return false;
        }
    }
    return true;
}

bool InputOnLongPress(InputState* s, App* app, Window* win,
                      const LongPressEvent& event) {
    if (!s || !win) {
        return false;
    }
    switch (event.phase) {
        case TouchPhase::Started: {
            if (s->disabled) {
                return false;
            }
            if (!s->focused) {
                InputFocus(s, app, win);
            }
            // The input selects on its own; keep the window text selection
            // from starting a drag under it.
            BaseSuppressTextSelection(app);
            UndoBreakCoalescing(&s->undo);
            InputClearInlineCompletion(s);
            ResetTouchSelection(s);

            bool affinity = false;
            int offset =
                InputIndexForPosition(s, &win->paint, event.startPosition.x,
                                      event.startPosition.y, &affinity);
            InputRemoveExtraCursors(s);
            // set_cursor_to: the caret where the finger went down, which is
            // what stays when there is no word there to select.
            s->selectedRange = {offset, offset};
            s->selectionReversed = false;
            InputSelectWord(s, app, win, offset);
            Selection selected = ActiveTouchRange(s);
            bool pressedWord =
                !selected.IsEmpty() && !AllWhitespace(InputSelectedValue(s));
            if (!pressedWord) {
                // Whitespace or an empty field: the press places the caret,
                // and the menu offers Paste and Select All.
                InputMoveToWithAffinity(s, app, win, offset, affinity);
                s->hasSelectedWordRange = false;
            }
            s->selecting = true;
            RetainTouchSelection(s);
            Notify(app, win);
            return true;
        }
        case TouchPhase::Moved: {
            bool affinity = false;
            int offset = InputIndexForPosition(s, &win->paint, event.position.x,
                                               event.position.y, &affinity);
            if (s->hasSelectedWordRange) {
                // The press took a word; the sweep grows it a word at a time.
                InputSelectToWithAffinity(s, app, win, offset, affinity);
            } else {
                // The press placed the caret; the sweep carries it.
                InputMoveToWithAffinity(s, app, win, offset, affinity);
            }
            RetainTouchSelection(s);
            return true;
        }
        case TouchPhase::Ended:
        case TouchPhase::Cancelled:
            s->selecting = false;
            s->hasSelectedWordRange = false;
            if (s->touchLive) {
                s->touchMenuOpen = true;
            }
            Notify(app, win);
            return true;
    }
    return false;
}

void InputBeginEdgeDrag(InputState* s, App* app, Window* win,
                        SelectionEdge edge, Point finger) {
    TouchSelectionSnapshot snapshot;
    if (!s || !InputTouchSelection(s, win, &snapshot)) {
        return;
    }
    UndoBreakCoalescing(&s->undo);
    s->hasSelectedWordRange = false;
    s->selectionReversed = edge == SelectionEdge::Start;
    TouchEdgeDrag drag =
        TouchEdgeDrag::Begin(edge, snapshot.Edge(edge), finger);
    s->touchDragging = true;
    s->touchDragEdge = (uint8_t)drag.edge;
    s->touchDragOffset = drag.offset;
    s->touchMenuOpen = false;
    Notify(app, win);
}

void InputExtendEdgeDragTo(InputState* s, App* app, Window* win,
                           Point position) {
    if (!s->touchDragging || !win) {
        return;
    }
    bool affinity = false;
    int offset = InputIndexForPosition(s, &win->paint, position.x, position.y,
                                       &affinity);
    Selection before = s->selectedRange;
    bool beforeReversed = s->selectionReversed;
    InputSelectToWithAffinity(s, app, win, offset, affinity);
    // A handle never collapses the selection: at the other end it stops, and
    // the finger has to pass that end to swap the two.
    if (s->selectedRange.IsEmpty()) {
        s->selectedRange = before;
        s->selectionReversed = beforeReversed;
        return;
    }
    // Dragging one end past the other swaps them: the selection now runs the
    // other way and the finger holds what became the other handle.
    SelectionEdge edge =
        s->selectionReversed ? SelectionEdge::Start : SelectionEdge::End;
    s->touchDragEdge = (uint8_t)edge;
    RetainTouchSelection(s);
    Notify(app, win);
}

void InputUpdateEdgeDrag(InputState* s, App* app, Window* win, Point finger) {
    if (!s || !s->touchDragging) {
        return;
    }
    TouchEdgeDrag drag;
    drag.edge = (SelectionEdge)s->touchDragEdge;
    drag.offset = s->touchDragOffset;
    Point position = drag.TextPosition(finger);
    InputExtendEdgeDragTo(s, app, win, position);
    if (InputIsSingleLine(s)) {
        return;
    }
    // Past the top or bottom of a multi-line input the content scrolls under
    // the finger. The frame is this tree's auto-scroll clock (see
    // WindowDrawFrame), which re-runs the selection at the last position.
    s->autoScroll.lastDrag = position;
    s->autoScroll.hasLastDrag = true;
    float delta = 0;
    if (AutoScrollComputeDelta(position.y, s->inputBounds, &delta)) {
        s->autoScroll.Set(delta);
        WindowRequestAnimationFrame(win);
    } else {
        s->autoScroll.SetNone();
    }
}

void InputEndEdgeDrag(InputState* s, App* app, Window* win) {
    if (!s || !s->touchDragging) {
        return;
    }
    EndTouchDrag(s);
    s->columnSelectStart = {};
    s->autoScroll.Stop();
    if (s->selectedRange.IsEmpty()) {
        s->selectionReversed = false;
    }
    s->touchMenuOpen = true;
    Notify(app, win);
}

bool InputIsEditMenuOpen(const InputState* s) {
    return s && s->touchMenuOpen;
}

bool InputTouchSelectionRange(const InputState* s, Selection* out) {
    if (!s || !s->touchLive) {
        return false;
    }
    if (out) {
        *out = s->touchRange;
    }
    return true;
}

} // namespace gpui
